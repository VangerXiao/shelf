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
                  std::string & favicon_out,
                  int & favicon_prio,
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
    if (el.tag == GUMBO_TAG_LINK) {
        const GumboAttribute * rel_a = gumbo_get_attribute(&el.attributes, "rel");
        const GumboAttribute * href_a = gumbo_get_attribute(&el.attributes, "href");
        if (rel_a && rel_a->value && href_a && href_a->value && href_a->value[0]) {
            std::string rel = to_lower_ascii(rel_a->value);
            std::string href = href_a->value;
            std::string hlow = to_lower_ascii(href.c_str());
            const GumboAttribute * type_a = gumbo_get_attribute(&el.attributes, "type");
            std::string tlow = (type_a && type_a->value) ? to_lower_ascii(type_a->value) : "";
            /* Skip SVG / WebP icons (no SVG/WebP decoder linked) */
            bool unsupported = (tlow.find("svg") != std::string::npos ||
                                tlow.find("webp") != std::string::npos ||
                                hlow.find(".svg") != std::string::npos ||
                                hlow.find(".webp") != std::string::npos);
            if (!unsupported) {
                int prio = 0;
                if (rel.find("apple-touch-icon") != std::string::npos) {
                    prio = 3;
                } else if (rel.find("icon") != std::string::npos) {
                    if (tlow.find("png") != std::string::npos || hlow.find(".png") != std::string::npos)
                        prio = 2;
                    else
                        prio = 1;
                }
                if (prio > favicon_prio) {
                    favicon_prio = prio;
                    favicon_out = href;
                }
            }
        }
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
                     title_out, favicon_out, favicon_prio,
                     script_count, total_nodes, best_node, best_score, body_node);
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
                                             bool build_reader_html,
                                             bool dark_mode,
                                             const char * empty_fallback_msg)
{
    shelf_reader_result res;
    if (raw_html.empty()) return res;

    GumboOutput * output = gumbo_parse_with_options(&kGumboDefaultOptions,
                                                    raw_html.data(), raw_html.size());
    if (!output) return res;

    const GumboNode * best_node = nullptr;
    const GumboNode * body_node = nullptr;
    double best_score = 0.0;
    int fav_prio = 0;

    analyze_tree(output->root, res.title, res.favicon_href, fav_prio,
                 res.script_count, res.total_nodes, best_node, best_score, body_node);
    res.title = trim_copy(res.title);
    res.favicon_href = trim_copy(res.favicon_href);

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

        const char * c_bg     = dark_mode ? "#141318" : "#FAF8FF";
        const char * c_ink    = dark_mode ? "#E6E1E5" : "#1D1B20";
        const char * c_h2     = dark_mode ? "#EADDFF" : "#21005D";
        const char * c_h3     = dark_mode ? "#D0BCFF" : "#4F378B";
        const char * c_muted  = dark_mode ? "#A69FB2" : "#625B71";
        const char * c_link   = dark_mode ? "#D0BCFF" : "#6750A4";
        const char * c_border = dark_mode ? "#2F2C38" : "#E7E0EC";
        const char * c_qbg    = dark_mode ? "#1F1D26" : "#F3EDF7";
        const char * c_qink   = dark_mode ? "#CAC4D0" : "#49454F";
        const char * c_prebg  = dark_mode ? "#1C1B22" : "#2B2930";
        const char * c_codebg = dark_mode ? "#2D2740" : "#EADDFF";
        const char * c_codein = dark_mode ? "#EADDFF" : "#21005D";
        const char * c_thbg   = dark_mode ? "#24212E" : "#F3EDF7";

        std::ostringstream doc;
        doc << "<!DOCTYPE html><html><head><meta charset=\"utf-8\">"
            << "<title>" << html_escape(res.title.empty() ? "Reader" : res.title) << "</title>"
            << "<style>"
            << "html,body{margin:0;padding:0;background:" << c_bg << ";color:" << c_ink << ";"
               "font-size:18px;line-height:1.72;}"
            << ".r-wrap{padding:18px 20px 44px 20px;}"
            << "h1.r-title{font-size:23px;line-height:1.38;color:" << c_ink << ";margin:4px 0 8px 0;}"
            << ".r-url{font-size:12px;color:" << c_muted << ";margin:0 0 16px 0;padding-bottom:12px;"
               "border-bottom:1px solid " << c_border << ";}"
            << "h2{font-size:20px;line-height:1.4;color:" << c_h2 << ";margin:20px 0 8px 0;}"
            << "h3{font-size:18px;line-height:1.4;color:" << c_h3 << ";margin:16px 0 6px 0;}"
            << "h4{font-size:17px;color:" << c_qink << ";margin:14px 0 6px 0;}"
            << "p{margin:0 0 14px 0;color:" << c_ink << ";}"
            << "a{color:" << c_link << ";text-decoration:underline;}"
            << "blockquote{margin:14px 0;padding:12px 16px;background:" << c_qbg << ";"
               "border-left:4px solid " << c_link << ";color:" << c_qink << ";border-radius:0 12px 12px 0;}"
            << "pre{margin:12px 0;padding:12px;background:" << c_prebg << ";color:#F3EDF7;"
               "font-size:14px;line-height:1.5;border-radius:10px;}"
            << "code{background:" << c_codebg << ";color:" << c_codein << ";padding:1px 4px;border-radius:4px;font-size:15px;}"
            << "pre code{background:transparent;color:#F3EDF7;padding:0;}"
            << "ul,ol{margin:10px 0 14px 0;padding-left:24px;}"
            << "li{margin:6px 0;}"
            << "img{max-width:436px;height:auto;border-radius:12px;margin:8px 0;}"
            << ".r-img{text-align:center;margin:12px 0;}"
            << "hr{border:none;border-top:1px solid " << c_border << ";margin:18px 0;}"
            << "table{border-collapse:collapse;width:100%;margin:12px 0;font-size:15px;}"
            << "th,td{border:1px solid " << c_border << ";padding:6px 8px;}"
            << "th{background:" << c_thbg << ";color:" << c_h2 << ";}"
            << "figcaption{font-size:13px;color:" << c_muted << ";text-align:center;margin-top:4px;}"
            << "</style></head><body><div class=\"r-wrap\">";
        if (!res.title.empty()) {
            doc << "<h1 class=\"r-title\">" << html_escape(res.title) << "</h1>";
        }
        if (!base_url.empty()) {
            doc << "<div class=\"r-url\">" << html_escape(base_url) << "</div>";
        }
        if (res.extracted) {
            doc << "<div class=\"r-body\">" << body_clean << "</div>";
        } else {
            const char * fb = (empty_fallback_msg && empty_fallback_msg[0])
                                  ? empty_fallback_msg
                                  : "未在此页面检测到长正文内容，可点击顶部阅读按钮切回原网页。";
            doc << "<p>" << html_escape(fb) << "</p>";
        }
        doc << "</div></body></html>";
        res.html = doc.str();
    }

    gumbo_destroy_output(&kGumboDefaultOptions, output);
    return res;
}

namespace {

std::string trim_collapse_ws(const std::string & in)
{
    std::string out;
    out.reserve(in.size());
    bool sp = true;
    for (unsigned char c : in) {
        if (c == ' ' || c == '\t' || c == '\r' || c == '\n') {
            if (!sp) { out.push_back(' '); sp = true; }
        } else {
            out.push_back((char) c);
            sp = false;
        }
    }
    while (!out.empty() && out.back() == ' ') out.pop_back();
    return out;
}

void collect_plain_text(const GumboNode * node, std::string & out, int depth, size_t max_len)
{
    if (!node || depth > 24 || out.size() >= max_len) return;
    if (node->type == GUMBO_NODE_TEXT || node->type == GUMBO_NODE_WHITESPACE) {
        if (node->v.text.text) {
            out.append(node->v.text.text);
            out.push_back(' ');
        }
        return;
    }
    if (node->type != GUMBO_NODE_ELEMENT) return;
    GumboTag t = node->v.element.tag;
    if (t == GUMBO_TAG_SCRIPT || t == GUMBO_TAG_STYLE || t == GUMBO_TAG_NOSCRIPT ||
        t == GUMBO_TAG_SVG || t == GUMBO_TAG_TEMPLATE || t == GUMBO_TAG_IFRAME) return;
    const GumboVector & ch = node->v.element.children;
    for (unsigned i = 0; i < ch.length && out.size() < max_len; ++i) {
        collect_plain_text(static_cast<const GumboNode *>(ch.data[i]), out, depth + 1, max_len);
    }
}

struct lite_collector {
    std::ostringstream body;
    std::string last_href;
    std::string last_text;
    int items = 0;
    size_t approx_bytes = 0;
    static constexpr int kMaxItems = 240;
    static constexpr size_t kMaxBytes = 44 * 1024;

    void walk(const GumboNode * node, int depth)
    {
        if (!node || depth > 48 || items >= kMaxItems || approx_bytes >= kMaxBytes) return;
        if (node->type != GUMBO_NODE_ELEMENT) return;
        const GumboElement & el = node->v.element;
        GumboTag t = el.tag;
        if (t == GUMBO_TAG_SCRIPT || t == GUMBO_TAG_STYLE || t == GUMBO_TAG_NOSCRIPT ||
            t == GUMBO_TAG_SVG || t == GUMBO_TAG_CANVAS || t == GUMBO_TAG_IFRAME ||
            t == GUMBO_TAG_TEMPLATE || t == GUMBO_TAG_HEAD) {
            return;
        }
        if (t == GUMBO_TAG_H1 || t == GUMBO_TAG_H2 || t == GUMBO_TAG_H3 || t == GUMBO_TAG_H4) {
            std::string raw;
            collect_plain_text(node, raw, 0, 200);
            std::string txt = trim_collapse_ws(raw);
            if (txt.size() >= 2 && txt != last_text) {
                std::string esc = html_escape(txt);
                body << "<h3>" << esc << "</h3>";
                last_text = txt;
                items++;
                approx_bytes += esc.size() + 12;
            }
            return;
        }
        if (t == GUMBO_TAG_A) {
            const GumboAttribute * href = gumbo_get_attribute(&el.attributes, "href");
            if (href && href->value && href->value[0]) {
                std::string u = trim_collapse_ws(href->value);
                std::string low = to_lower_ascii(u.c_str());
                if (!u.empty() && u[0] != '#' &&
                    low.rfind("javascript:", 0) != 0 &&
                    low.rfind("mailto:", 0) != 0) {
                    std::string raw;
                    collect_plain_text(node, raw, 0, 180);
                    std::string txt = trim_collapse_ws(raw);
                    if (txt.size() >= 2 && (u != last_href || txt != last_text)) {
                        std::string eu = html_escape(u);
                        std::string et = html_escape(txt);
                        body << "<a class=\"l-row\" href=\"" << eu << "\">" << et << "</a>";
                        last_href = u;
                        last_text = txt;
                        items++;
                        approx_bytes += eu.size() + et.size() + 36;
                    }
                    return;
                }
            }
        }
        if (t == GUMBO_TAG_P) {
            std::string raw;
            collect_plain_text(node, raw, 0, 480);
            std::string txt = trim_collapse_ws(raw);
            if (txt.size() >= 12 && txt != last_text) {
                std::string esc = html_escape(txt);
                body << "<p>" << esc << "</p>";
                last_text = txt;
                items++;
                approx_bytes += esc.size() + 10;
            }
            return;
        }
        const GumboVector & ch = el.children;
        for (unsigned i = 0; i < ch.length && items < kMaxItems && approx_bytes < kMaxBytes; ++i) {
            walk(static_cast<const GumboNode *>(ch.data[i]), depth + 1);
        }
    }
};

} /* namespace */

std::string shelf_web_extract_lite_html(const std::string & raw_html,
                                        const std::string & base_url,
                                        bool dark_mode,
                                        const char * mode_badge,
                                        const char * back_label)
{
    GumboOutput * output = gumbo_parse_with_options(
        &kGumboDefaultOptions, raw_html.data(), raw_html.size());
    std::string page_title;
    lite_collector col;
    if (output && output->root) {
        /* Quick title scan inside <head> */
        const GumboVector & rch = output->root->v.element.children;
        for (unsigned i = 0; i < rch.length; ++i) {
            const GumboNode * n = static_cast<const GumboNode *>(rch.data[i]);
            if (n->type == GUMBO_NODE_ELEMENT && n->v.element.tag == GUMBO_TAG_HEAD) {
                const GumboVector & hch = n->v.element.children;
                for (unsigned j = 0; j < hch.length; ++j) {
                    const GumboNode * hn = static_cast<const GumboNode *>(hch.data[j]);
                    if (hn->type == GUMBO_NODE_ELEMENT && hn->v.element.tag == GUMBO_TAG_TITLE) {
                        std::string raw;
                        collect_plain_text(hn, raw, 0, 160);
                        page_title = trim_collapse_ws(raw);
                        break;
                    }
                }
            }
        }
        col.walk(output->root, 0);
    }
    if (output) gumbo_destroy_output(&kGumboDefaultOptions, output);

    const char * c_bg    = dark_mode ? "#141218" : "#FFFFFF";
    const char * c_surf  = dark_mode ? "#24212B" : "#F3EDF7";
    const char * c_sel   = dark_mode ? "#3E3254" : "#E8DEF8";
    const char * c_ink   = dark_mode ? "#E8E2EC" : "#1D1B20";
    const char * c_muted = dark_mode ? "#AEA7B8" : "#49454F";
    const char * c_pri   = dark_mode ? "#CBB6FF" : "#67508C";
    const char * c_bdr   = dark_mode ? "#363140" : "#E6E0F0";

    std::ostringstream doc;
    doc << "<!DOCTYPE html><html><head><meta charset=\"utf-8\">"
        << "<style>"
        << "html,body{margin:0;padding:0;background:" << c_bg << ";color:" << c_ink << ";font-size:17px;line-height:1.55;}"
        << ".wrap{padding:16px 18px 44px 18px;}"
        << ".bar{display:flex;justify-content:space-between;align-items:center;margin-bottom:12px;}"
        << ".badge{display:inline-block;padding:5px 12px;border-radius:14px;background:" << c_sel << ";color:" << c_pri << ";font-size:13px;}"
        << ".back{display:inline-block;padding:6px 14px;border-radius:16px;background:" << c_surf << ";color:" << c_ink << ";text-decoration:none;font-size:14px;}"
        << "h1{font-size:21px;line-height:1.35;margin:4px 0 6px 0;color:" << c_ink << ";}"
        << ".url{font-size:12px;color:" << c_muted << ";margin:0 0 14px 0;padding-bottom:10px;border-bottom:1px solid " << c_bdr << ";}"
        << "h3{font-size:18px;color:" << c_pri << ";margin:18px 0 8px 0;}"
        << "p{margin:0 0 12px 0;color:" << c_ink << ";}"
        << "a.l-row{display:block;padding:11px 14px;margin:7px 0;border-radius:14px;background:" << c_surf << ";color:" << c_ink << ";text-decoration:none;font-size:16px;}"
        << "</style></head><body><div class=\"wrap\">"
        << "<div class=\"bar\"><span class=\"badge\">"
        << html_escape(mode_badge && mode_badge[0] ? mode_badge : "极简文字模式")
        << "</span><a class=\"back\" href=\"ariaweb://back\">"
        << html_escape(back_label && back_label[0] ? back_label : "返回上一页")
        << "</a></div>";
    if (!page_title.empty()) {
        doc << "<h1>" << html_escape(page_title) << "</h1>";
    }
    if (!base_url.empty()) {
        doc << "<div class=\"url\">" << html_escape(base_url) << "</div>";
    }
    doc << col.body.str();
    doc << "</div></body></html>";
    return doc.str();
}
