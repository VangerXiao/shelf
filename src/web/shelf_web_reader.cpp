#include "shelf_web_reader.h"

#include <gumbo.h>

#include <algorithm>
#include <cctype>
#include <cstring>
#include <sstream>
#include <unordered_map>
#include <vector>

namespace {

std::string to_lower_ascii(const char * s)
{
    if (!s) return {};
    std::string out;
    out.reserve(std::strlen(s));
    for (; *s; ++s) out.push_back((char) std::tolower((unsigned char) *s));
    return out;
}

std::string html_escape(const std::string & s)
{
    std::string out;
    out.reserve(s.size() + 16);
    for (char c : s) {
        switch (c) {
            case '&': out += "&amp;"; break;
            case '<': out += "&lt;"; break;
            case '>': out += "&gt;"; break;
            case '"': out += "&quot;"; break;
            default: out.push_back(c); break;
        }
    }
    return out;
}

bool contains_any(const std::string & hay, const char * const * needles, size_t n)
{
    for (size_t i = 0; i < n; ++i) {
        if (hay.find(needles[i]) != std::string::npos) return true;
    }
    return false;
}

bool is_unlikely_candidate(const GumboElement & el)
{
    GumboTag t = el.tag;
    if (t == GUMBO_TAG_SCRIPT || t == GUMBO_TAG_STYLE || t == GUMBO_TAG_NOSCRIPT ||
        t == GUMBO_TAG_IFRAME || t == GUMBO_TAG_SVG || t == GUMBO_TAG_CANVAS ||
        t == GUMBO_TAG_NAV || t == GUMBO_TAG_FOOTER || t == GUMBO_TAG_ASIDE ||
        t == GUMBO_TAG_FORM || t == GUMBO_TAG_BUTTON || t == GUMBO_TAG_SELECT ||
        t == GUMBO_TAG_INPUT || t == GUMBO_TAG_TEXTAREA || t == GUMBO_TAG_TEMPLATE) {
        return true;
    }

    const GumboAttribute * hidden = gumbo_get_attribute(&el.attributes, "hidden");
    if (hidden) return true;
    const GumboAttribute * style_attr = gumbo_get_attribute(&el.attributes, "style");
    if (style_attr && style_attr->value) {
        std::string st = to_lower_ascii(style_attr->value);
        if (st.find("display:none") != std::string::npos ||
            st.find("display: none") != std::string::npos ||
            st.find("visibility:hidden") != std::string::npos) {
            return true;
        }
    }

    std::string id_cls;
    const GumboAttribute * id = gumbo_get_attribute(&el.attributes, "id");
    const GumboAttribute * cls = gumbo_get_attribute(&el.attributes, "class");
    if (id && id->value) { id_cls += to_lower_ascii(id->value); id_cls += ' '; }
    if (cls && cls->value) { id_cls += to_lower_ascii(cls->value); }
    if (id_cls.empty()) return false;

    static const char * const kPositive[] = {
        "article", "content", "entry", "main", "post", "body", "text", "story", "markdown", "prose"
    };
    static const char * const kNegative[] = {
        "sidebar", "comment", "footer", "navbar", "nav-", "menu", "banner", "promo",
        "advert", "ad-", "ads-", "sponsor", "popup", "modal", "cookie", "share",
        "social", "related", "recommend", "breadcrumb", "pagination", "toolbar", "login", "signup"
    };
    if (contains_any(id_cls, kNegative, sizeof(kNegative) / sizeof(kNegative[0])) &&
        !contains_any(id_cls, kPositive, sizeof(kPositive) / sizeof(kPositive[0]))) {
        return true;
    }
    return false;
}

struct text_stats {
    int total_weight = 0;
    int link_weight = 0;
    int punctuation = 0;
    int para_count = 0;
};

int utf8_text_weight(const char * s, int & punct_out)
{
    if (!s) return 0;
    int w = 0;
    const unsigned char * p = (const unsigned char *) s;
    while (*p) {
        if (*p < 0x80) {
            if (!std::isspace(*p)) {
                w += 1;
                if (*p == '.' || *p == ',' || *p == '!' || *p == '?' || *p == ';') punct_out++;
            }
            p++;
        } else if ((*p & 0xE0) == 0xC0 && p[1]) {
            w += 2;
            p += 2;
        } else if ((*p & 0xF0) == 0xE0 && p[1] && p[2]) {
            /* CJK ideographs & CJK punctuation (U+3000..U+9FFF, U+FF00..U+FFEF) */
            uint32_t cp = ((uint32_t)(p[0] & 0x0F) << 12) |
                          ((uint32_t)(p[1] & 0x3F) << 6) |
                          (uint32_t)(p[2] & 0x3F);
            if (cp == 0x3002 || cp == 0xFF0C || cp == 0xFF01 || cp == 0xFF1F || cp == 0xFF1B) {
                punct_out++;
            }
            w += 3;
            p += 3;
        } else if ((*p & 0xF8) == 0xF0 && p[1] && p[2] && p[3]) {
            w += 3;
            p += 4;
        } else {
            p++;
        }
    }
    return w;
}

void collect_stats(const GumboNode * node, bool inside_link, text_stats & out)
{
    if (!node) return;
    if (node->type == GUMBO_NODE_TEXT || node->type == GUMBO_NODE_CDATA) {
        int punct = 0;
        int w = utf8_text_weight(node->v.text.text, punct);
        out.total_weight += w;
        if (inside_link) out.link_weight += w;
        out.punctuation += punct;
        return;
    }
    if (node->type != GUMBO_NODE_ELEMENT) return;
    const GumboElement & el = node->v.element;
    if (is_unlikely_candidate(el)) return;
    if (el.tag == GUMBO_TAG_P || el.tag == GUMBO_TAG_BLOCKQUOTE || el.tag == GUMBO_TAG_PRE) {
        out.para_count++;
    }
    bool link = inside_link || (el.tag == GUMBO_TAG_A);
    const GumboVector & ch = el.children;
    for (unsigned int i = 0; i < ch.length; ++i) {
        collect_stats((const GumboNode *) ch.data[i], link, out);
    }
}

void analyze_tree(const GumboNode * node,
                  std::string & title_out,
                  int & script_count,
                  int & total_nodes,
                  const GumboNode * & best_node,
                  double & best_score,
                  const GumboNode * & body_node)
{
    if (!node) return;
    total_nodes++;
    if (node->type != GUMBO_NODE_ELEMENT) return;
    const GumboElement & el = node->v.element;

    if (el.tag == GUMBO_TAG_SCRIPT) {
        script_count++;
        return;
    }
    if (el.tag == GUMBO_TAG_TITLE && title_out.empty()) {
        for (unsigned int i = 0; i < el.children.length; ++i) {
            const GumboNode * c = (const GumboNode *) el.children.data[i];
            if (c && c->type == GUMBO_NODE_TEXT && c->v.text.text) {
                title_out += c->v.text.text;
            }
        }
        return;
    }
    if (el.tag == GUMBO_TAG_BODY) {
        body_node = node;
    }

    if (is_unlikely_candidate(el)) return;

    if (el.tag == GUMBO_TAG_ARTICLE || el.tag == GUMBO_TAG_MAIN ||
        el.tag == GUMBO_TAG_SECTION || el.tag == GUMBO_TAG_DIV) {
        text_stats st;
        collect_stats(node, false, st);
        if (st.total_weight >= 80) {
            double link_ratio = (st.total_weight > 0)
                                    ? ((double) st.link_weight / (double) st.total_weight)
                                    : 1.0;
            double score = (double) st.total_weight * (1.0 - link_ratio * 0.85) +
                           (double) st.punctuation * 18.0 +
                           (double) st.para_count * 28.0;
            if (el.tag == GUMBO_TAG_ARTICLE) score *= 1.45;
            else if (el.tag == GUMBO_TAG_MAIN) score *= 1.35;

            const GumboAttribute * cls = gumbo_get_attribute(&el.attributes, "class");
            const GumboAttribute * id = gumbo_get_attribute(&el.attributes, "id");
            std::string id_cls;
            if (id && id->value) id_cls += to_lower_ascii(id->value) + " ";
            if (cls && cls->value) id_cls += to_lower_ascii(cls->value);
            static const char * const kBoost[] = {
                "article", "post-content", "entry-content", "markdown", "prose", "detail", "content"
            };
            if (contains_any(id_cls, kBoost, sizeof(kBoost) / sizeof(kBoost[0]))) {
                score *= 1.25;
            }

            if (score > best_score) {
                best_score = score;
                best_node = node;
            }
        }
    }

    for (unsigned int i = 0; i < el.children.length; ++i) {
        analyze_tree((const GumboNode *) el.children.data[i],
                     title_out, script_count, total_nodes, best_node, best_score, body_node);
    }
}

void serialize_clean_node(const GumboNode * node, std::string & out, int depth,
                          const std::string & skip_h1_title, bool & skipped_h1)
{
    if (!node || depth > 40) return;
    if (node->type == GUMBO_NODE_TEXT || node->type == GUMBO_NODE_CDATA) {
        if (node->v.text.text) out += html_escape(node->v.text.text);
        return;
    }
    if (node->type != GUMBO_NODE_ELEMENT) return;

    const GumboElement & el = node->v.element;
    if (is_unlikely_candidate(el)) return;
    if (el.tag == GUMBO_TAG_HEADER && depth > 1) return;

    /* Avoid duplicating the main article <h1> when already rendered in .r-title */
    if (el.tag == GUMBO_TAG_H1 && !skipped_h1 && !skip_h1_title.empty()) {
        std::string h1_txt;
        for (unsigned int i = 0; i < el.children.length; ++i) {
            const GumboNode * c = (const GumboNode *) el.children.data[i];
            if (c && c->type == GUMBO_NODE_TEXT && c->v.text.text) h1_txt += c->v.text.text;
        }
        size_t a = 0; while (a < h1_txt.size() && std::isspace((unsigned char) h1_txt[a])) a++;
        size_t b = h1_txt.size(); while (b > a && std::isspace((unsigned char) h1_txt[b - 1])) b--;
        std::string trimmed_h1 = h1_txt.substr(a, b - a);
        if (!trimmed_h1.empty() &&
            (trimmed_h1 == skip_h1_title || skip_h1_title.find(trimmed_h1) != std::string::npos)) {
            skipped_h1 = true;
            return;
        }
    }

    switch (el.tag) {
        case GUMBO_TAG_BR:
            out += "<br/>";
            return;
        case GUMBO_TAG_HR:
            out += "<hr/>";
            return;
        case GUMBO_TAG_IMG: {
            const GumboAttribute * src = gumbo_get_attribute(&el.attributes, "src");
            if (!src || !src->value || !src->value[0]) {
                src = gumbo_get_attribute(&el.attributes, "data-src");
            }
            if (!src || !src->value || !src->value[0]) {
                src = gumbo_get_attribute(&el.attributes, "data-original");
            }
            if (src && src->value && src->value[0]) {
                /* Skip tiny tracking pixels if explicit width/height < 32 */
                const GumboAttribute * wa = gumbo_get_attribute(&el.attributes, "width");
                const GumboAttribute * ha = gumbo_get_attribute(&el.attributes, "height");
                int wv = (wa && wa->value) ? std::atoi(wa->value) : 0;
                int hv = (ha && ha->value) ? std::atoi(ha->value) : 0;
                if ((wv > 0 && wv < 24) || (hv > 0 && hv < 24)) return;
                out += "<p class=\"r-img\"><img src=\"";
                out += html_escape(src->value);
                out += "\"/></p>";
            }
            return;
        }
        default:
            break;
    }

    const char * tag_out = nullptr;
    switch (el.tag) {
        case GUMBO_TAG_H1: tag_out = "h2"; break;
        case GUMBO_TAG_H2: tag_out = "h2"; break;
        case GUMBO_TAG_H3: tag_out = "h3"; break;
        case GUMBO_TAG_H4:
        case GUMBO_TAG_H5:
        case GUMBO_TAG_H6: tag_out = "h4"; break;
        case GUMBO_TAG_P: tag_out = "p"; break;
        case GUMBO_TAG_BLOCKQUOTE: tag_out = "blockquote"; break;
        case GUMBO_TAG_PRE: tag_out = "pre"; break;
        case GUMBO_TAG_CODE: tag_out = "code"; break;
        case GUMBO_TAG_UL: tag_out = "ul"; break;
        case GUMBO_TAG_OL: tag_out = "ol"; break;
        case GUMBO_TAG_LI: tag_out = "li"; break;
        case GUMBO_TAG_STRONG:
        case GUMBO_TAG_B: tag_out = "strong"; break;
        case GUMBO_TAG_EM:
        case GUMBO_TAG_I: tag_out = "em"; break;
        case GUMBO_TAG_A: tag_out = "a"; break;
        case GUMBO_TAG_TABLE: tag_out = "table"; break;
        case GUMBO_TAG_TR: tag_out = "tr"; break;
        case GUMBO_TAG_TH: tag_out = "th"; break;
        case GUMBO_TAG_TD: tag_out = "td"; break;
        case GUMBO_TAG_FIGCAPTION: tag_out = "figcaption"; break;
        default: tag_out = nullptr; break;
    }

    if (tag_out) {
        out += '<';
        out += tag_out;
        if (el.tag == GUMBO_TAG_A) {
            const GumboAttribute * href = gumbo_get_attribute(&el.attributes, "href");
            if (href && href->value && href->value[0]) {
                out += " href=\"";
                out += html_escape(href->value);
                out += "\"";
            }
        }
        out += '>';
    }

    for (unsigned int i = 0; i < el.children.length; ++i) {
        serialize_clean_node((const GumboNode *) el.children.data[i], out, depth + 1,
                             skip_h1_title, skipped_h1);
    }

    if (tag_out) {
        out += "</";
        out += tag_out;
        out += '>';
    } else if (el.tag == GUMBO_TAG_DIV || el.tag == GUMBO_TAG_SECTION || el.tag == GUMBO_TAG_ARTICLE) {
        out += "\n";
    }
}

std::string trim_copy(const std::string & s)
{
    size_t a = 0;
    while (a < s.size() && std::isspace((unsigned char) s[a])) a++;
    size_t b = s.size();
    while (b > a && std::isspace((unsigned char) s[b - 1])) b--;
    return s.substr(a, b - a);
}

} // namespace

shelf_reader_result shelf_web_reader_extract(const std::string & raw_html,
                                             const std::string & base_url,
                                             bool build_reader_html)
{
    shelf_reader_result res;
    if (raw_html.empty()) return res;

    GumboOutput * output = gumbo_parse_with_options(&kGumboDefaultOptions,
                                                    raw_html.data(), raw_html.size());
    if (!output) return res;

    const GumboNode * best_node = nullptr;
    const GumboNode * body_node = nullptr;
    double best_score = 0.0;

    analyze_tree(output->root, res.title, res.script_count, res.total_nodes,
                 best_node, best_score, body_node);
    res.title = trim_copy(res.title);

    /* Recommend Reader Mode if page looks like a heavy modern site or long article */
    if (res.script_count >= 5 || res.total_nodes >= 600 || best_score >= 450.0) {
        res.recommended = true;
    }

    if (build_reader_html) {
        const GumboNode * target = best_node ? best_node : body_node;
        std::string body_clean;
        bool skipped_h1 = false;
        if (target) {
            serialize_clean_node(target, body_clean, 0, res.title, skipped_h1);
        }
        std::string trimmed = trim_copy(body_clean);
        res.extracted = !trimmed.empty();

        std::ostringstream doc;
        doc << "<!DOCTYPE html><html><head><meta charset=\"utf-8\">"
            << "<title>" << html_escape(res.title.empty() ? "阅读模式" : res.title) << "</title>"
            << "<style>"
            << "html,body{margin:0;padding:0;background:#FAF8FF;color:#1D1B20;"
               "font-size:18px;line-height:1.72;}"
            << ".r-wrap{padding:18px 20px 44px 20px;}"
            << ".r-badge{display:inline-block;background:#EADDFF;color:#4F378B;font-size:12px;"
               "padding:4px 12px;border-radius:12px;margin-bottom:10px;font-weight:bold;}"
            << "h1.r-title{font-size:23px;line-height:1.38;color:#1D1B20;margin:4px 0 8px 0;}"
            << ".r-url{font-size:12px;color:#625B71;margin:0 0 16px 0;padding-bottom:12px;"
               "border-bottom:1px solid #E7E0EC;}"
            << "h2{font-size:20px;line-height:1.4;color:#21005D;margin:20px 0 8px 0;}"
            << "h3{font-size:18px;line-height:1.4;color:#4F378B;margin:16px 0 6px 0;}"
            << "h4{font-size:17px;color:#49454F;margin:14px 0 6px 0;}"
            << "p{margin:0 0 14px 0;color:#1D1B20;}"
            << "a{color:#6750A4;text-decoration:underline;}"
            << "blockquote{margin:14px 0;padding:12px 16px;background:#F3EDF7;"
               "border-left:4px solid #6750A4;color:#49454F;border-radius:0 12px 12px 0;}"
            << "pre{margin:12px 0;padding:12px;background:#2B2930;color:#F3EDF7;"
               "font-size:14px;line-height:1.5;border-radius:10px;}"
            << "code{background:#EADDFF;color:#21005D;padding:1px 4px;border-radius:4px;font-size:15px;}"
            << "pre code{background:transparent;color:#F3EDF7;padding:0;}"
            << "ul,ol{margin:10px 0 14px 0;padding-left:24px;}"
            << "li{margin:6px 0;}"
            << "img{max-width:436px;height:auto;border-radius:12px;margin:8px 0;}"
            << ".r-img{text-align:center;margin:12px 0;}"
            << "hr{border:none;border-top:1px solid #CAC4D0;margin:18px 0;}"
            << "table{border-collapse:collapse;width:100%;margin:12px 0;font-size:15px;}"
            << "th,td{border:1px solid #CAC4D0;padding:6px 8px;}"
            << "th{background:#F3EDF7;color:#21005D;}"
            << "figcaption{font-size:13px;color:#625B71;text-align:center;margin-top:4px;}"
            << "</style></head><body><div class=\"r-wrap\">"
            << "<div class=\"r-badge\">本地阅读模式 · 已净化排版</div>";
        if (!res.title.empty()) {
            doc << "<h1 class=\"r-title\">" << html_escape(res.title) << "</h1>";
        }
        if (!base_url.empty()) {
            doc << "<div class=\"r-url\">" << html_escape(base_url) << "</div>";
        }
        if (res.extracted) {
            doc << "<div class=\"r-body\">" << body_clean << "</div>";
        } else {
            doc << "<p>未在此页面检测到长正文内容，已保留原始文本或可点击顶部“阅读”按钮切回原网页。</p>";
        }
        doc << "</div></body></html>";
        res.html = doc.str();
    }

    gumbo_destroy_output(&kGumboDefaultOptions, output);
    return res;
}
