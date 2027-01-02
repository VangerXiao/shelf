#include "shelf_webview.h"
#include "shelf_web_reader.h"

extern "C" {
#include "shelf.h"
#include "shelf_i18n.h"
#include "shelf_ui_config.h"
#include <curl/curl.h>
#include <gumbo.h>
#include <jpeglib.h>
#include <png.h>
#include <pthread.h>
#include <quickjs.h>
#include <ft2build.h>
#include FT_FREETYPE_H
#include FT_SYNTHESIS_H
}

#include <litehtml.h>

#include <algorithm>
#include <atomic>
#include <cctype>
#include <cmath>
#include <condition_variable>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <fstream>
#include <list>
#include <map>
#include <memory>
#include <mutex>
#include <set>
#include <sstream>
#include <string>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>
#include <unordered_map>
#include <vector>

namespace {

static uint64_t now_ms()
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint64_t) ts.tv_sec * 1000ULL + (uint64_t) (ts.tv_nsec / 1000000ULL);
}

static std::string shelf_root_dir()
{
    const char * r = std::getenv("SHELF_ROOT");
    if (r && r[0]) return std::string(r);
    if (access("/opt/shelf/assets/fonts/ui.ttf", R_OK) == 0) return "/opt/shelf";
    if (access("./assets/fonts/ui.ttf", R_OK) == 0) return ".";
    return "/opt/shelf";
}

static std::string find_ca_bundle()
{
    std::string root = shelf_root_dir();
    std::string p1 = root + "/assets/cacert.pem";
    if (access(p1.c_str(), R_OK) == 0) return p1;
    if (access("/opt/shelf/assets/cacert.pem", R_OK) == 0) return "/opt/shelf/assets/cacert.pem";
    if (access("/etc/ssl/certs/ca-certificates.crt", R_OK) == 0) return "/etc/ssl/certs/ca-certificates.crt";
    return {};
}

static std::string trim_str(const std::string & s)
{
    size_t a = 0;
    while (a < s.size() && std::isspace((unsigned char) s[a])) a++;
    size_t b = s.size();
    while (b > a && std::isspace((unsigned char) s[b - 1])) b--;
    return s.substr(a, b - a);
}

static std::string lower_ascii(const std::string & s)
{
    std::string out = s;
    for (char & c : out) c = (char) std::tolower((unsigned char) c);
    return out;
}

static std::string url_encode(const std::string & s)
{
    static const char hex[] = "0123456789ABCDEF";
    std::string out;
    out.reserve(s.size() * 2);
    for (unsigned char c : s) {
        if (std::isalnum(c) || c == '-' || c == '_' || c == '.' || c == '~') {
            out.push_back((char) c);
        } else if (c == ' ') {
            out.push_back('+');
        } else {
            out.push_back('%');
            out.push_back(hex[c >> 4]);
            out.push_back(hex[c & 0x0F]);
        }
    }
    return out;
}

static std::string resolve_url(const std::string & base, const std::string & rel_in)
{
    std::string rel = trim_str(rel_in);
    if (rel.empty()) return base;
    if (rel.rfind("http://", 0) == 0 || rel.rfind("https://", 0) == 0 ||
        rel.rfind("file://", 0) == 0 || rel.rfind("data:", 0) == 0 ||
        rel.rfind("javascript:", 0) == 0 || rel.rfind("about:", 0) == 0) {
        return rel;
    }
    if (rel[0] == '#') {
        size_t h = base.find('#');
        return (h == std::string::npos ? base : base.substr(0, h)) + rel;
    }
    size_t scheme_pos = base.find("://");
    if (scheme_pos == std::string::npos) return rel;
    std::string scheme = base.substr(0, scheme_pos);
    if (rel.rfind("//", 0) == 0) {
        return scheme + ":" + rel;
    }
    size_t host_start = scheme_pos + 3;
    size_t path_start = base.find('/', host_start);
    std::string origin = (path_start == std::string::npos) ? base : base.substr(0, path_start);
    if (rel[0] == '/') {
        return origin + rel;
    }
    if (rel[0] == '?') {
        size_t q = base.find('?');
        size_t h = base.find('#');
        size_t cut = std::min(q, h);
        return (cut == std::string::npos ? base : base.substr(0, cut)) + rel;
    }
    std::string base_path = (path_start == std::string::npos) ? "/" : base.substr(path_start);
    size_t q = base_path.find_first_of("?#");
    if (q != std::string::npos) base_path = base_path.substr(0, q);
    size_t slash = base_path.rfind('/');
    std::string dir = (slash == std::string::npos) ? "/" : base_path.substr(0, slash + 1);
    return origin + dir + rel;
}

static std::string extract_origin_key(const std::string & url)
{
    size_t p = url.find("://");
    if (p == std::string::npos) return "local";
    size_t hs = p + 3;
    size_t pe = url.find('/', hs);
    std::string host = (pe == std::string::npos) ? url.substr(hs) : url.substr(hs, pe - hs);
    std::string safe;
    for (char c : host) {
        if (std::isalnum((unsigned char) c) || c == '.' || c == '-' || c == '_') safe.push_back(c);
        else safe.push_back('_');
    }
    return safe.empty() ? "local" : safe;
}

static std::string html_escape_attr(const std::string & s)
{
    std::string out;
    out.reserve(s.size() + 8);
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

static bool is_void_tag(const std::string & t)
{
    return t == "area" || t == "base" || t == "br" || t == "col" || t == "embed" ||
           t == "hr" || t == "img" || t == "input" || t == "link" || t == "meta" ||
           t == "param" || t == "source" || t == "track" || t == "wbr";
}

/* ==================== UTF-8 & CJK Helpers ==================== */

static size_t utf8_decode(const char * s, size_t len, uint32_t * cp_out)
{
    if (!s || len == 0) return 0;
    const unsigned char * p = (const unsigned char *) s;
    if (p[0] < 0x80) { *cp_out = p[0]; return 1; }
    if ((p[0] & 0xE0) == 0xC0 && len >= 2) {
        *cp_out = ((uint32_t)(p[0] & 0x1F) << 6) | (p[1] & 0x3F);
        return 2;
    }
    if ((p[0] & 0xF0) == 0xE0 && len >= 3) {
        *cp_out = ((uint32_t)(p[0] & 0x0F) << 12) | ((uint32_t)(p[1] & 0x3F) << 6) | (p[2] & 0x3F);
        return 3;
    }
    if ((p[0] & 0xF8) == 0xF0 && len >= 4) {
        *cp_out = ((uint32_t)(p[0] & 0x07) << 18) | ((uint32_t)(p[1] & 0x3F) << 12) |
                  ((uint32_t)(p[2] & 0x3F) << 6) | (p[3] & 0x3F);
        return 4;
    }
    *cp_out = '?';
    return 1;
}

static bool is_cjk_cp(uint32_t cp)
{
    return (cp >= 0x2E80 && cp <= 0x9FFF) ||
           (cp >= 0xAC00 && cp <= 0xD7AF) ||
           (cp >= 0xF900 && cp <= 0xFAFF) ||
           (cp >= 0xFE30 && cp <= 0xFE6F) ||
           (cp >= 0xFF00 && cp <= 0xFFEF) ||
           (cp >= 0x20000 && cp <= 0x2FA1F);
}

/* ==================== Base64 Decoder ==================== */

static std::vector<uint8_t> base64_decode(const std::string & in)
{
    static const int8_t T[256] = {
        -1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,
        -1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,
        -1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,62,-1,-1,-1,63,
        52,53,54,55,56,57,58,59,60,61,-1,-1,-1,-1,-1,-1,
        -1, 0, 1, 2, 3, 4, 5, 6, 7, 8, 9,10,11,12,13,14,
        15,16,17,18,19,20,21,22,23,24,25,-1,-1,-1,-1,-1,
        -1,26,27,28,29,30,31,32,33,34,35,36,37,38,39,40,
        41,42,43,44,45,46,47,48,49,50,51,-1,-1,-1,-1,-1,
        -1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,
        -1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,
        -1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,
        -1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,
        -1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,
        -1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,
        -1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,
        -1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1
    };
    std::vector<uint8_t> out;
    out.reserve((in.size() * 3) / 4);
    int val = 0, valb = -8;
    for (unsigned char c : in) {
        if (c == '=') break;
        int8_t d = T[c];
        if (d < 0) continue;
        val = (val << 6) + d;
        valb += 6;
        if (valb >= 0) {
            out.push_back((uint8_t)((val >> valb) & 0xFF));
            valb -= 8;
        }
    }
    return out;
}

/* ==================== Decoded Image & 4 MB LRU Cache ==================== */

struct decoded_image {
    int width = 0;
    int height = 0;
    int orig_w = 0;
    int orig_h = 0;
    bool opaque = true;
    std::vector<uint8_t> rgba;
};

static bool decode_jpeg_mem(const uint8_t * data, size_t len, decoded_image & out)
{
    if (!data || len < 4) return false;
    struct jpeg_decompress_struct cinfo;
    struct safe_jerr {
        struct jpeg_error_mgr pub;
    } sj;
    cinfo.err = jpeg_std_error(&sj.pub);
    sj.pub.error_exit = [](j_common_ptr) { throw std::runtime_error("jpeg"); };
    try {
        jpeg_create_decompress(&cinfo);
        jpeg_mem_src(&cinfo, data, (unsigned long) len);
        if (jpeg_read_header(&cinfo, TRUE) != JPEG_HEADER_OK) {
            jpeg_destroy_decompress(&cinfo);
            return false;
        }
        out.orig_w = (int) cinfo.image_width;
        out.orig_h = (int) cinfo.image_height;
        cinfo.scale_num = 1;
        if (cinfo.image_width > 3840) cinfo.scale_denom = 8;
        else if (cinfo.image_width > 1920) cinfo.scale_denom = 4;
        else if (cinfo.image_width > 960) cinfo.scale_denom = 2;
        else cinfo.scale_denom = 1;
        cinfo.out_color_space = JCS_RGB;
        jpeg_start_decompress(&cinfo);

        int dw = (int) cinfo.output_width;
        int dh = (int) cinfo.output_height;
        if (dw <= 0 || dh <= 0 || dw > 1600 || dh > 1600 ||
            (uint64_t) dw * dh > 1400ULL * 1400ULL) {
            jpeg_destroy_decompress(&cinfo);
            return false;
        }
        std::vector<uint8_t> rgb((size_t) dw * dh * 3);
        while (cinfo.output_scanline < cinfo.output_height) {
            JSAMPROW row = rgb.data() + (size_t) cinfo.output_scanline * dw * 3;
            jpeg_read_scanlines(&cinfo, &row, 1);
        }
        jpeg_finish_decompress(&cinfo);
        jpeg_destroy_decompress(&cinfo);

        int tw = dw, th = dh;
        if (tw > 480) { th = std::max(1, (int)((int64_t) dh * 480 / tw)); tw = 480; }
        if (th > 960) { tw = std::max(1, (int)((int64_t) tw * 960 / th)); th = 960; }
        out.width = tw;
        out.height = th;
        out.opaque = true;
        out.rgba.resize((size_t) tw * th * 4);
        for (int y = 0; y < th; ++y) {
            int sy = (int)((int64_t) y * dh / th);
            for (int x = 0; x < tw; ++x) {
                int sx = (int)((int64_t) x * dw / tw);
                const uint8_t * sp = &rgb[((size_t) sy * dw + sx) * 3];
                uint8_t * dp = &out.rgba[((size_t) y * tw + x) * 4];
                dp[0] = sp[0]; dp[1] = sp[1]; dp[2] = sp[2]; dp[3] = 255;
            }
        }
        return true;
    } catch (...) {
        jpeg_destroy_decompress(&cinfo);
        return false;
    }
}

static bool decode_png_mem(const uint8_t * data, size_t len, decoded_image & out)
{
    if (!data || len < 8 || png_sig_cmp(data, 0, 8) != 0) return false;
    png_image image;
    std::memset(&image, 0, sizeof(image));
    image.version = PNG_IMAGE_VERSION;
    if (!png_image_begin_read_from_memory(&image, data, len)) return false;
    if (image.width == 0 || image.height == 0 ||
        (uint64_t) image.width * image.height > 1400ULL * 1400ULL) {
        png_image_free(&image);
        return false;
    }
    image.format = PNG_FORMAT_RGBA;
    out.orig_w = (int) image.width;
    out.orig_h = (int) image.height;
    std::vector<uint8_t> raw(PNG_IMAGE_SIZE(image));
    if (!png_image_finish_read(&image, nullptr, raw.data(), 0, nullptr)) {
        png_image_free(&image);
        return false;
    }
    int dw = (int) image.width;
    int dh = (int) image.height;
    int tw = dw, th = dh;
    if (tw > 480) { th = std::max(1, (int)((int64_t) dh * 480 / tw)); tw = 480; }
    if (th > 960) { tw = std::max(1, (int)((int64_t) tw * 960 / th)); th = 960; }
    out.width = tw;
    out.height = th;
    out.opaque = true;
    out.rgba.resize((size_t) tw * th * 4);
    for (int y = 0; y < th; ++y) {
        int sy = (int)((int64_t) y * dh / th);
        for (int x = 0; x < tw; ++x) {
            int sx = (int)((int64_t) x * dw / tw);
            const uint8_t * sp = &raw[((size_t) sy * dw + sx) * 4];
            uint8_t * dp = &out.rgba[((size_t) y * tw + x) * 4];
            dp[0] = sp[0]; dp[1] = sp[1]; dp[2] = sp[2]; dp[3] = sp[3];
            if (sp[3] < 255) out.opaque = false;
        }
    }
    return true;
}

static bool decode_ico_mem(const uint8_t * data, size_t len, decoded_image & out)
{
    if (!data || len < 22) return false;
    auto rd16 = [&](size_t o) -> uint16_t { return (uint16_t)(data[o] | ((uint16_t) data[o + 1] << 8)); };
    auto rd32 = [&](size_t o) -> uint32_t {
        return (uint32_t) data[o] | ((uint32_t) data[o + 1] << 8) |
               ((uint32_t) data[o + 2] << 16) | ((uint32_t) data[o + 3] << 24);
    };
    if (rd16(0) != 0 || rd16(2) != 1) return false;
    uint16_t cnt = rd16(4);
    if (cnt == 0 || cnt > 32 || 6u + (size_t) cnt * 16u > len) return false;

    int best_idx = -1;
    int best_score = -1;
    for (int i = 0; i < (int) cnt; ++i) {
        size_t eo = 6u + (size_t) i * 16u;
        int w = data[eo] ? (int) data[eo] : 256;
        int h = data[eo + 1] ? (int) data[eo + 1] : 256;
        int bpp = (int) rd16(eo + 6);
        uint32_t esz = rd32(eo + 8);
        uint32_t eoff = rd32(eo + 12);
        if (esz < 16 || eoff >= len || esz > len - eoff) continue;
        if (w > 256 || h > 256) continue;
        int sz_score = (w >= 32 && w <= 128) ? (1000 - std::abs(w - 64)) : w;
        int sc = sz_score * 10 + (bpp >= 32 ? 50 : bpp);
        if (sc > best_score) { best_score = sc; best_idx = i; }
    }
    if (best_idx < 0) return false;

    size_t eo = 6u + (size_t) best_idx * 16u;
    uint32_t esz = rd32(eo + 8);
    uint32_t eoff = rd32(eo + 12);
    const uint8_t * p = data + eoff;

    /* Embedded PNG inside ICO (very common on modern sites) */
    if (esz >= 8 && p[0] == 0x89 && p[1] == 'P' && p[2] == 'N' && p[3] == 'G') {
        return decode_png_mem(p, esz, out);
    }

    /* Classic BMP DIB inside ICO */
    if (esz < 40) return false;
    auto drd32 = [&](size_t o) -> uint32_t {
        return (uint32_t) p[o] | ((uint32_t) p[o + 1] << 8) |
               ((uint32_t) p[o + 2] << 16) | ((uint32_t) p[o + 3] << 24);
    };
    auto drd16 = [&](size_t o) -> uint16_t { return (uint16_t)(p[o] | ((uint16_t) p[o + 1] << 8)); };
    uint32_t hdr_sz = drd32(0);
    if (hdr_sz < 40 || hdr_sz > esz) return false;
    int32_t bw = (int32_t) drd32(4);
    int32_t bh_raw = (int32_t) drd32(8);
    int bh = std::abs(bh_raw) / 2;
    uint16_t bpp = drd16(14);
    uint32_t comp = drd32(16);
    if (bw <= 0 || bh <= 0 || bw > 256 || bh > 256 || comp != 0) return false;
    if (bpp != 32 && bpp != 24 && bpp != 8 && bpp != 4) return false;

    uint32_t clr_used = drd32(32);
    size_t pal_entries = (bpp <= 8) ? (clr_used ? clr_used : (1u << bpp)) : 0;
    size_t pal_bytes = pal_entries * 4u;
    if (hdr_sz + pal_bytes > esz) return false;
    const uint8_t * pal = p + hdr_sz;
    const uint8_t * xor_bits = pal + pal_bytes;
    size_t xor_stride = (((size_t) bw * bpp + 31u) / 32u) * 4u;
    size_t and_stride = (((size_t) bw + 31u) / 32u) * 4u;
    if (hdr_sz + pal_bytes + xor_stride * (size_t) bh > esz) return false;
    const uint8_t * and_bits = nullptr;
    if (hdr_sz + pal_bytes + xor_stride * (size_t) bh + and_stride * (size_t) bh <= esz) {
        and_bits = xor_bits + xor_stride * (size_t) bh;
    }

    out.orig_w = out.width = bw;
    out.orig_h = out.height = bh;
    out.opaque = false;
    out.rgba.assign((size_t) bw * bh * 4u, 0);

    bool any_alpha = false;
    for (int y = 0; y < bh; ++y) {
        int sy = (bh_raw > 0) ? (bh - 1 - y) : y;
        const uint8_t * row = xor_bits + (size_t) sy * xor_stride;
        const uint8_t * arow = and_bits ? (and_bits + (size_t) sy * and_stride) : nullptr;
        for (int x = 0; x < bw; ++x) {
            uint8_t r = 0, g = 0, b = 0, a = 255;
            if (bpp == 32) {
                b = row[x * 4 + 0]; g = row[x * 4 + 1]; r = row[x * 4 + 2]; a = row[x * 4 + 3];
                if (a > 0) any_alpha = true;
            } else if (bpp == 24) {
                b = row[x * 3 + 0]; g = row[x * 3 + 1]; r = row[x * 3 + 2];
            } else if (bpp == 8) {
                uint8_t idx = row[x];
                if (idx < pal_entries) { b = pal[idx * 4 + 0]; g = pal[idx * 4 + 1]; r = pal[idx * 4 + 2]; }
            } else if (bpp == 4) {
                uint8_t byte = row[x >> 1];
                uint8_t idx = (x & 1) ? (byte & 0x0F) : (byte >> 4);
                if (idx < pal_entries) { b = pal[idx * 4 + 0]; g = pal[idx * 4 + 1]; r = pal[idx * 4 + 2]; }
            }
            if (bpp < 32 && arow) {
                bool masked = ((arow[x >> 3] >> (7 - (x & 7))) & 1) != 0;
                if (masked) a = 0;
            }
            uint8_t * dp = &out.rgba[((size_t) y * bw + x) * 4u];
            dp[0] = r; dp[1] = g; dp[2] = b; dp[3] = a;
        }
    }
    if (bpp == 32 && !any_alpha) {
        for (int y = 0; y < bh; ++y) {
            int sy = (bh_raw > 0) ? (bh - 1 - y) : y;
            const uint8_t * arow = and_bits ? (and_bits + (size_t) sy * and_stride) : nullptr;
            for (int x = 0; x < bw; ++x) {
                bool masked = arow ? (((arow[x >> 3] >> (7 - (x & 7))) & 1) != 0) : false;
                out.rgba[((size_t) y * bw + x) * 4u + 3] = masked ? 0 : 255;
            }
        }
    }
    return true;
}

static bool decode_image_bytes(const uint8_t * data, size_t len, decoded_image & out)
{
    if (!data || len < 8) return false;
    if (data[0] == 0x89 && data[1] == 'P' && data[2] == 'N' && data[3] == 'G')
        return decode_png_mem(data, len, out);
    if (data[0] == 0xFF && data[1] == 0xD8)
        return decode_jpeg_mem(data, len, out);
    if (data[0] == 0x00 && data[1] == 0x00 && data[2] == 0x01 && data[3] == 0x00)
        return decode_ico_mem(data, len, out);
    return false;
}

static uint64_t web_mono_ms(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint64_t) ts.tv_sec * 1000ull + (uint64_t) ts.tv_nsec / 1000000ull;
}

static std::string extract_host_only(const std::string & url)
{
    size_t p = url.find("://");
    if (p == std::string::npos) return {};
    auto to_low = [](std::string s) {
        for (char & c : s) c = (char) std::tolower((unsigned char) c);
        return s;
    };
    std::string scheme = to_low(url.substr(0, p));
    if (scheme != "http" && scheme != "https") return {};
    size_t s = p + 3;
    size_t e = url.find_first_of("/?#:@", s);
    /* Handle userinfo if '@' appeared before '/' */
    if (e != std::string::npos && url[e] == '@') {
        s = e + 1;
        e = url.find_first_of("/?:#", s);
    }
    std::string host = (e == std::string::npos) ? url.substr(s) : url.substr(s, e - s);
    return to_low(host);
}

static std::string favicon_cache_path_for_host(const std::string & host)
{
    if (host.empty()) return {};
    uint64_t h = 14695981039346656037ULL;
    for (unsigned char c : host) {
        h ^= (uint64_t) c;
        h *= 1099511628211ULL;
    }
    char hex[32];
    std::snprintf(hex, sizeof(hex), "%016llx.png", (unsigned long long) h);
    return shelf_root_dir() + "/data/web/favicons/" + hex;
}

static bool save_favicon_png48(const decoded_image & src, const std::string & dst_path)
{
    if (src.width <= 0 || src.height <= 0 || src.rgba.empty() || dst_path.empty()) return false;
    const int kSz = 48;
    std::vector<uint8_t> out(kSz * kSz * 4u, 0);
    /* Bilinear resample to 48x48 */
    for (int y = 0; y < kSz; ++y) {
        float fy = ((float) y + 0.5f) * (float) src.height / (float) kSz - 0.5f;
        int y0 = std::clamp((int) std::floor(fy), 0, src.height - 1);
        int y1 = std::min(src.height - 1, y0 + 1);
        float wy = std::clamp(fy - (float) y0, 0.0f, 1.0f);
        for (int x = 0; x < kSz; ++x) {
            float fx = ((float) x + 0.5f) * (float) src.width / (float) kSz - 0.5f;
            int x0 = std::clamp((int) std::floor(fx), 0, src.width - 1);
            int x1 = std::min(src.width - 1, x0 + 1);
            float wx = std::clamp(fx - (float) x0, 0.0f, 1.0f);
            const uint8_t * p00 = &src.rgba[((size_t) y0 * src.width + x0) * 4u];
            const uint8_t * p10 = &src.rgba[((size_t) y0 * src.width + x1) * 4u];
            const uint8_t * p01 = &src.rgba[((size_t) y1 * src.width + x0) * 4u];
            const uint8_t * p11 = &src.rgba[((size_t) y1 * src.width + x1) * 4u];
            uint8_t * dp = &out[((size_t) y * kSz + x) * 4u];
            for (int c = 0; c < 4; ++c) {
                float v0 = p00[c] * (1.0f - wx) + p10[c] * wx;
                float v1 = p01[c] * (1.0f - wx) + p11[c] * wx;
                int v = (int) std::lround(v0 * (1.0f - wy) + v1 * wy);
                dp[c] = (uint8_t) std::clamp(v, 0, 255);
            }
        }
    }

    std::string root = shelf_root_dir();
    mkdir((root + "/data").c_str(), 0755);
    mkdir((root + "/data/web").c_str(), 0755);
    mkdir((root + "/data/web/favicons").c_str(), 0755);

    std::string tmp = dst_path + ".tmp";
    png_image pi;
    std::memset(&pi, 0, sizeof(pi));
    pi.version = PNG_IMAGE_VERSION;
    pi.width = kSz;
    pi.height = kSz;
    pi.format = PNG_FORMAT_RGBA;
    if (!png_image_write_to_file(&pi, tmp.c_str(), 0, out.data(), kSz * 4, nullptr)) {
        unlink(tmp.c_str());
        return false;
    }
    if (rename(tmp.c_str(), dst_path.c_str()) != 0) {
        unlink(tmp.c_str());
        return false;
    }
    return true;
}

/* ==================== HTTP/HTTPS Fetcher (Keep-Alive libcurl + mbedTLS) ==================== */

struct http_response {
    long status = 0;
    std::string final_url;
    std::string content_type;
    std::string body;
    std::string error;
    bool ok = false;
};

struct curl_ctx {
    std::string * buf = nullptr;
    size_t max_bytes = 768 * 1024;
    std::atomic<bool> * cancel = nullptr;
    std::atomic<int> * progress = nullptr;
};

static size_t curl_write_cb(char * ptr, size_t size, size_t nmemb, void * ud)
{
    curl_ctx * ctx = (curl_ctx *) ud;
    if (ctx->cancel && ctx->cancel->load()) return 0;
    size_t n = size * nmemb;
    if (ctx->buf->size() + n > ctx->max_bytes) {
        n = ctx->max_bytes - ctx->buf->size();
    }
    if (n > 0) ctx->buf->append(ptr, n);
    return size * nmemb;
}

static int curl_xfer_cb(void * ud, curl_off_t dltotal, curl_off_t dlnow,
                        curl_off_t, curl_off_t)
{
    curl_ctx * ctx = (curl_ctx *) ud;
    if (ctx->cancel && ctx->cancel->load()) return 1;
    if (ctx->progress) {
        if (dltotal > 0) {
            int pct = 15 + (int)((dlnow * 65) / dltotal);
            if (pct > 80) pct = 80;
            ctx->progress->store(pct);
        } else if (dlnow > 0) {
            int pct = 20 + (int) std::min<curl_off_t>(55, dlnow / 4096);
            ctx->progress->store(pct);
        }
    }
    return 0;
}

static const char * build_accept_language_hdr()
{
    const char * l = shelf_ui_lang();
    if (!l || !l[0] || std::strncmp(l, "zh-CN", 5) == 0)
        return "Accept-Language: zh-CN,zh;q=0.9,en;q=0.8";
    if (std::strncmp(l, "zh-TW", 5) == 0 || std::strncmp(l, "zh-HK", 5) == 0)
        return "Accept-Language: zh-TW,zh;q=0.9,en;q=0.8";
    if (std::strncmp(l, "ja", 2) == 0)
        return "Accept-Language: ja-JP,ja;q=0.9,en;q=0.8";
    if (std::strncmp(l, "ko", 2) == 0)
        return "Accept-Language: ko-KR,ko;q=0.9,en;q=0.8";
    if (std::strncmp(l, "fr", 2) == 0)
        return "Accept-Language: fr-FR,fr;q=0.9,en;q=0.8";
    if (std::strncmp(l, "de", 2) == 0)
        return "Accept-Language: de-DE,de;q=0.9,en;q=0.8";
    if (std::strncmp(l, "ru", 2) == 0)
        return "Accept-Language: ru-RU,ru;q=0.9,en;q=0.8";
    return "Accept-Language: en-US,en;q=0.9";
}

static bool is_baike_desktop_url(const std::string & url, std::string & wap_out)
{
    const std::string p1 = "https://baike.baidu.com/";
    const std::string p2 = "http://baike.baidu.com/";
    if (url.rfind(p1, 0) == 0) {
        wap_out = "https://wapbaike.baidu.com/" + url.substr(p1.size());
        return true;
    }
    if (url.rfind(p2, 0) == 0) {
        wap_out = "https://wapbaike.baidu.com/" + url.substr(p2.size());
        return true;
    }
    return false;
}

static http_response http_fetch_with_handle(CURL * reuse_handle,
                                            const std::string & url,
                                            size_t max_bytes,
                                            long timeout_sec,
                                            std::atomic<bool> * cancel = nullptr,
                                            std::atomic<int> * progress = nullptr)
{
    http_response resp;
    resp.final_url = url;

    if (url.rfind("file://", 0) == 0) {
        std::string path = url.substr(7);
        size_t q = path.find_first_of("?#");
        if (q != std::string::npos) path = path.substr(0, q);
        std::ifstream ifs(path, std::ios::binary);
        if (!ifs) { resp.error = "无法打开本地文件"; return resp; }
        std::ostringstream ss;
        ss << ifs.rdbuf();
        resp.body = ss.str();
        if (resp.body.size() > max_bytes) resp.body.resize(max_bytes);
        resp.status = 200;
        resp.ok = true;
        return resp;
    }

    bool owned = (reuse_handle == nullptr);
    CURL * curl = owned ? curl_easy_init() : reuse_handle;
    if (!curl) { resp.error = "CURL 初始化失败"; return resp; }

    curl_ctx ctx;
    ctx.buf = &resp.body;
    ctx.max_bytes = max_bytes;
    ctx.cancel = cancel;
    ctx.progress = progress;

    static const std::string kCaBundle = find_ca_bundle();
    curl_easy_setopt(curl, CURLOPT_URL, url.c_str());
    /* Clean lightweight mobile UA so search engines (e.g. Bing) return full SSR HTML
     * with complete results, related searches & pagination instead of JS infinite-scroll. */
    curl_easy_setopt(curl, CURLOPT_USERAGENT, "Mozilla/5.0 (Linux; Mobile) AriaWeb/1.0");
    curl_easy_setopt(curl, CURLOPT_FOLLOWLOCATION, 1L);
    curl_easy_setopt(curl, CURLOPT_MAXREDIRS, 6L);
    curl_easy_setopt(curl, CURLOPT_CONNECTTIMEOUT, 8L);
    curl_easy_setopt(curl, CURLOPT_TIMEOUT, timeout_sec);
    curl_easy_setopt(curl, CURLOPT_NOSIGNAL, 1L);
    curl_easy_setopt(curl, CURLOPT_ACCEPT_ENCODING, "");
    curl_easy_setopt(curl, CURLOPT_COOKIEFILE, "");
    curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, curl_write_cb);
    curl_easy_setopt(curl, CURLOPT_WRITEDATA, &ctx);
    curl_easy_setopt(curl, CURLOPT_NOPROGRESS, (cancel || progress) ? 0L : 1L);
    if (cancel || progress) {
        curl_easy_setopt(curl, CURLOPT_XFERINFOFUNCTION, curl_xfer_cb);
        curl_easy_setopt(curl, CURLOPT_XFERINFODATA, &ctx);
    }

    if (!kCaBundle.empty()) {
        curl_easy_setopt(curl, CURLOPT_CAINFO, kCaBundle.c_str());
    } else {
        curl_easy_setopt(curl, CURLOPT_SSL_VERIFYPEER, 0L);
    }

    struct curl_slist * hdrs = nullptr;
    hdrs = curl_slist_append(hdrs, "Accept: text/html,application/xhtml+xml,application/xml;q=0.9,*/*;q=0.8");
    hdrs = curl_slist_append(hdrs, build_accept_language_hdr());
    curl_easy_setopt(curl, CURLOPT_HTTPHEADER, hdrs);

    CURLcode rc = curl_easy_perform(curl);
    if (rc == CURLE_OK) {
        curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &resp.status);
        char * eff = nullptr;
        if (curl_easy_getinfo(curl, CURLINFO_EFFECTIVE_URL, &eff) == CURLE_OK && eff) {
            resp.final_url = eff;
        }
        char * ct = nullptr;
        if (curl_easy_getinfo(curl, CURLINFO_CONTENT_TYPE, &ct) == CURLE_OK && ct) {
            resp.content_type = ct;
        }
        resp.ok = (resp.status >= 200 && resp.status < 400);
        if (!resp.ok) {
            char buf[64];
            std::snprintf(buf, sizeof(buf), "HTTP %ld", resp.status);
            resp.error = buf;
        }
    } else {
        resp.error = curl_easy_strerror(rc);
    }

    curl_easy_setopt(curl, CURLOPT_HTTPHEADER, nullptr);
    curl_slist_free_all(hdrs);
    if (owned) curl_easy_cleanup(curl);
    return resp;
}

static http_response http_fetch(const std::string & url, size_t max_bytes, long timeout_sec,
                                std::atomic<bool> * cancel = nullptr,
                                std::atomic<int> * progress = nullptr)
{
    return http_fetch_with_handle(nullptr, url, max_bytes, timeout_sec, cancel, progress);
}

/* ==================== RGB565 Anti-Aliased Software Rasterizer + FreeType ==================== */

static inline uint16_t rgb_to_565(uint8_t r, uint8_t g, uint8_t b)
{
    return (uint16_t)(((uint32_t)(r >> 3) << 11) |
                      ((uint32_t)(g >> 2) << 5) |
                      ((uint32_t)(b >> 3)));
}

static inline uint16_t blend_565(uint16_t dst, uint8_t sr, uint8_t sg, uint8_t sb, uint8_t a)
{
    if (a == 0) return dst;
    if (a == 255) return rgb_to_565(sr, sg, sb);
    uint32_t dr = ((dst >> 11) & 0x1F) * 255 / 31;
    uint32_t dg = ((dst >> 5) & 0x3F) * 255 / 63;
    uint32_t db = (dst & 0x1F) * 255 / 31;
    uint32_t ia = 255 - a;
    uint8_t r = (uint8_t)((sr * a + dr * ia + 127) / 255);
    uint8_t g = (uint8_t)((sg * a + dg * ia + 127) / 255);
    uint8_t b = (uint8_t)((sb * a + db * ia + 127) / 255);
    return rgb_to_565(r, g, b);
}

struct web_font_handle {
    int px = 16;
    bool bold = false;
    bool italic = false;
    int decoration_line = 0;
};

struct glyph_slot {
    uint64_t key = 0;
    uint32_t stamp = 0;
    int16_t w = 0, h = 0, left = 0, top = 0, adv = 0;
    std::vector<uint8_t> alpha;
};

struct clip_rect {
    int x0, y0, x1, y1;
};

class WebRasterizer {
public:
    int w = 480;
    int h = 672;
    std::vector<uint16_t> fb;
    std::vector<clip_rect> clips;

    FT_Library ft_lib = nullptr;
    FT_Face ft_latin = nullptr;
    FT_Face ft_cjk = nullptr;
    int ft_latin_px = 0;
    int ft_cjk_px = 0;

    static constexpr size_t kGlyphCacheSize = 1024;
    std::vector<glyph_slot> gcache;
    uint32_t gstamp = 1;

    WebRasterizer(int vw, int vh) : w(vw), h(vh), fb((size_t) vw * vh, 0xFFFF), gcache(kGlyphCacheSize)
    {
        clips.push_back({0, 0, w, h});
        if (FT_Init_FreeType(&ft_lib) == 0) {
            std::string root = shelf_root_dir();
            std::string ui_p = root + "/assets/fonts/ui.ttf";
            std::string cjk_p = root + "/assets/fonts/cjk.ttf";
            if (access(ui_p.c_str(), R_OK) != 0) ui_p = "/opt/shelf/assets/fonts/ui.ttf";
            if (access(cjk_p.c_str(), R_OK) != 0) cjk_p = "/opt/shelf/assets/fonts/cjk.ttf";
            if (access(ui_p.c_str(), R_OK) == 0) FT_New_Face(ft_lib, ui_p.c_str(), 0, &ft_latin);
            if (access(cjk_p.c_str(), R_OK) == 0) FT_New_Face(ft_lib, cjk_p.c_str(), 0, &ft_cjk);
            if (!ft_latin && ft_cjk) ft_latin = ft_cjk;
            if (!ft_cjk && ft_latin) ft_cjk = ft_latin;
        }
    }

    ~WebRasterizer()
    {
        if (ft_cjk && ft_cjk != ft_latin) FT_Done_Face(ft_cjk);
        if (ft_latin) FT_Done_Face(ft_latin);
        if (ft_lib) FT_Done_FreeType(ft_lib);
    }

    clip_rect cur_clip() const { return clips.empty() ? clip_rect{0, 0, w, h} : clips.back(); }

    void reset_clip()
    {
        clips.clear();
        clips.push_back({0, 0, w, h});
    }

    void push_clip(int x, int y, int cw, int ch)
    {
        clip_rect c = cur_clip();
        clip_rect n = {
            std::max(c.x0, x), std::max(c.y0, y),
            std::min(c.x1, x + cw), std::min(c.y1, y + ch)
        };
        if (n.x1 < n.x0) n.x1 = n.x0;
        if (n.y1 < n.y0) n.y1 = n.y0;
        clips.push_back(n);
    }

    void pop_clip() { if (clips.size() > 1) clips.pop_back(); }

    void apply_lh_clip(const litehtml::clipping * clip, int & pushed)
    {
        pushed = 0;
        litehtml::clipping::apply(clip, [&](const litehtml::clipping & c) {
            const auto & p = c.pos();
            clip_rect cur = cur_clip();
            int x0 = c.clips_x() ? (int) std::floor((float) p.x) : cur.x0;
            int y0 = c.clips_y() ? (int) std::floor((float) p.y) : cur.y0;
            int x1 = c.clips_x() ? (int) std::ceil((float)(p.x + p.width)) : cur.x1;
            int y1 = c.clips_y() ? (int) std::ceil((float)(p.y + p.height)) : cur.y1;
            push_clip(x0, y0, std::max(0, x1 - x0), std::max(0, y1 - y0));
            pushed++;
        });
    }

    void pop_clips(int n) { while (n-- > 0) pop_clip(); }

    void clear(uint8_t r, uint8_t g, uint8_t b)
    {
        uint16_t px = rgb_to_565(r, g, b);
        std::fill(fb.begin(), fb.end(), px);
    }

    void fill_rect(int x, int y, int rw, int rh, uint8_t r, uint8_t g, uint8_t b, uint8_t a)
    {
        if (a == 0 || rw <= 0 || rh <= 0) return;
        clip_rect c = cur_clip();
        int x0 = std::max(x, c.x0), y0 = std::max(y, c.y0);
        int x1 = std::min(x + rw, c.x1), y1 = std::min(y + rh, c.y1);
        if (x0 >= x1 || y0 >= y1) return;
        if (a == 255) {
            uint16_t px = rgb_to_565(r, g, b);
            for (int py = y0; py < y1; ++py) {
                uint16_t * row = fb.data() + py * w + x0;
                for (int px_i = 0; px_i < x1 - x0; ++px_i) row[px_i] = px;
            }
        } else {
            for (int py = y0; py < y1; ++py) {
                uint16_t * row = fb.data() + py * w;
                for (int px_i = x0; px_i < x1; ++px_i)
                    row[px_i] = blend_565(row[px_i], r, g, b, a);
            }
        }
    }

    /* Smooth anti-aliased SDF rounded rectangle */
    void fill_rounded_rect(int x, int y, int rw, int rh, int rad,
                           uint8_t r, uint8_t g, uint8_t b, uint8_t a)
    {
        if (a == 0 || rw <= 0 || rh <= 0) return;
        if (rad <= 1) { fill_rect(x, y, rw, rh, r, g, b, a); return; }
        int max_r = std::min(rw / 2, rh / 2);
        if (rad > max_r) rad = max_r;
        clip_rect c = cur_clip();
        int x0 = std::max(x, c.x0), y0 = std::max(y, c.y0);
        int x1 = std::min(x + rw, c.x1), y1 = std::min(y + rh, c.y1);
        if (x0 >= x1 || y0 >= y1) return;

        float rf = (float) rad;
        float cx = x + rw * 0.5f;
        float cy = y + rh * 0.5f;
        float bx = rw * 0.5f - rf;
        float by = rh * 0.5f - rf;

        for (int py = y0; py < y1; ++py) {
            uint16_t * row = fb.data() + py * w;
            bool in_corner_y = (py < y + rad + 1) || (py >= y + rh - rad - 1);
            if (!in_corner_y) {
                if (a == 255) {
                    uint16_t px = rgb_to_565(r, g, b);
                    for (int px_i = x0; px_i < x1; ++px_i) row[px_i] = px;
                } else {
                    for (int px_i = x0; px_i < x1; ++px_i) row[px_i] = blend_565(row[px_i], r, g, b, a);
                }
                continue;
            }
            float qy = std::max(0.0f, std::fabs((py + 0.5f) - cy) - by);
            for (int px_i = x0; px_i < x1; ++px_i) {
                float qx = std::max(0.0f, std::fabs((px_i + 0.5f) - cx) - bx);
                if (qx == 0.0f) {
                    row[px_i] = (a == 255) ? rgb_to_565(r, g, b) : blend_565(row[px_i], r, g, b, a);
                } else {
                    float d = std::hypot(qx, qy) - rf;
                    if (d <= -0.5f) {
                        row[px_i] = (a == 255) ? rgb_to_565(r, g, b) : blend_565(row[px_i], r, g, b, a);
                    } else if (d < 0.5f) {
                        uint8_t cov = (uint8_t) std::clamp((int)((0.5f - d) * a), 0, 255);
                        if (cov > 0) row[px_i] = blend_565(row[px_i], r, g, b, cov);
                    }
                }
            }
        }
    }

    void draw_rounded_border(int x, int y, int rw, int rh, int rad, int bw,
                             uint8_t r, uint8_t g, uint8_t b, uint8_t a)
    {
        if (a == 0 || bw <= 0 || rw <= 0 || rh <= 0) return;
        if (rad <= 1) {
            fill_rect(x, y, rw, bw, r, g, b, a);
            fill_rect(x, y + rh - bw, rw, bw, r, g, b, a);
            fill_rect(x, y, bw, rh, r, g, b, a);
            fill_rect(x + rw - bw, y, bw, rh, r, g, b, a);
            return;
        }
        int max_r = std::min(rw / 2, rh / 2);
        if (rad > max_r) rad = max_r;
        clip_rect c = cur_clip();
        int x0 = std::max(x, c.x0), y0 = std::max(y, c.y0);
        int x1 = std::min(x + rw, c.x1), y1 = std::min(y + rh, c.y1);
        if (x0 >= x1 || y0 >= y1) return;

        float rf = (float) rad;
        float cx = x + rw * 0.5f;
        float cy = y + rh * 0.5f;
        float bx = rw * 0.5f - rf;
        float by = rh * 0.5f - rf;
        float bwf = (float) bw;

        for (int py = y0; py < y1; ++py) {
            uint16_t * row = fb.data() + py * w;
            bool in_corner_y = (py < y + rad + 1) || (py >= y + rh - rad - 1);
            if (!in_corner_y) {
                for (int px_i = std::max(x0, x); px_i < std::min(x1, x + bw); ++px_i)
                    row[px_i] = blend_565(row[px_i], r, g, b, a);
                for (int px_i = std::max(x0, x + rw - bw); px_i < std::min(x1, x + rw); ++px_i)
                    row[px_i] = blend_565(row[px_i], r, g, b, a);
                continue;
            }
            float qy = std::max(0.0f, std::fabs((py + 0.5f) - cy) - by);
            for (int px_i = x0; px_i < x1; ++px_i) {
                float qx = std::max(0.0f, std::fabs((px_i + 0.5f) - cx) - bx);
                float d_outer = (qx == 0.0f && qy == 0.0f)
                                    ? -rf
                                    : (std::hypot(qx, qy) - rf);
                if (qx == 0.0f) {
                    if (py < y + bw || py >= y + rh - bw)
                        row[px_i] = blend_565(row[px_i], r, g, b, a);
                } else if (d_outer < 0.5f && d_outer > -(bwf + 0.5f)) {
                    float cov_o = std::clamp(0.5f - d_outer, 0.0f, 1.0f);
                    float cov_i = std::clamp(d_outer + bwf + 0.5f, 0.0f, 1.0f);
                    uint8_t eff = (uint8_t) std::clamp((int)(cov_o * cov_i * a), 0, 255);
                    if (eff > 0) row[px_i] = blend_565(row[px_i], r, g, b, eff);
                }
            }
        }
    }

    /* Soft layered outset box-shadow (for Bing pill search box & M3 cards!) */
    void draw_box_shadow_soft(int x, int y, int rw, int rh, int rad,
                              int ox, int oy, int blur, int spread,
                              uint8_t r, uint8_t g, uint8_t b, uint8_t a)
    {
        if (a == 0 || rw <= 0 || rh <= 0) return;
        int steps = std::clamp(blur / 3, 1, 5);
        for (int s = steps; s >= 1; --s) {
            int pad = spread + (blur * s) / (steps + 1);
            uint8_t sa = (uint8_t) std::max(4, (int) a / (steps + 1));
            fill_rounded_rect(x + ox - pad, y + oy - pad, rw + pad * 2, rh + pad * 2,
                              rad + pad / 2, r, g, b, sa);
        }
    }

    void fill_linear_gradient(int x, int y, int rw, int rh, int rad,
                              const litehtml::background_layer::linear_gradient & grad)
    {
        if (rw <= 0 || rh <= 0 || grad.color_points.empty()) return;
        if (grad.color_points.size() == 1) {
            const auto & c = grad.color_points[0].color;
            fill_rounded_rect(x, y, rw, rh, rad, c.red, c.green, c.blue, c.alpha);
            return;
        }
        clip_rect cl = cur_clip();
        int x0 = std::max(x, cl.x0), y0 = std::max(y, cl.y0);
        int x1 = std::min(x + rw, cl.x1), y1 = std::min(y + rh, cl.y1);
        if (x0 >= x1 || y0 >= y1) return;

        float dx = grad.end.x - grad.start.x;
        float dy = grad.end.y - grad.start.y;
        float len2 = dx * dx + dy * dy;
        if (len2 < 1e-4f) {
            const auto & c = grad.color_points[0].color;
            fill_rounded_rect(x, y, rw, rh, rad, c.red, c.green, c.blue, c.alpha);
            return;
        }
        float max_r = (float) std::min({rad, rw / 2, rh / 2});
        float cx = x + rw * 0.5f, cy = y + rh * 0.5f;
        float bx = rw * 0.5f - max_r, by = rh * 0.5f - max_r;

        for (int py = y0; py < y1; ++py) {
            uint16_t * row = fb.data() + py * w;
            float qy = (max_r > 1.0f) ? std::max(0.0f, std::fabs((py + 0.5f) - cy) - by) : 0.0f;
            for (int px_i = x0; px_i < x1; ++px_i) {
                float cov = 1.0f;
                if (max_r > 1.0f && qy > 0.0f) {
                    float qx = std::max(0.0f, std::fabs((px_i + 0.5f) - cx) - bx);
                    if (qx > 0.0f) {
                        float d = std::hypot(qx, qy) - max_r;
                        if (d >= 0.5f) continue;
                        if (d > -0.5f) cov = 0.5f - d;
                    }
                }
                float t = ((px_i - grad.start.x) * dx + (py - grad.start.y) * dy) / len2;
                t = std::clamp(t, 0.0f, 1.0f);
                const auto & pts = grad.color_points;
                size_t seg = 0;
                while (seg + 1 < pts.size() && pts[seg + 1].offset < t) seg++;
                litehtml::web_color col = pts[seg].color;
                if (seg + 1 < pts.size()) {
                    float span = pts[seg + 1].offset - pts[seg].offset;
                    float f = (span > 1e-4f) ? std::clamp((t - pts[seg].offset) / span, 0.0f, 1.0f) : 0.0f;
                    col.red   = (uint8_t)(pts[seg].color.red   * (1.0f - f) + pts[seg + 1].color.red   * f);
                    col.green = (uint8_t)(pts[seg].color.green * (1.0f - f) + pts[seg + 1].color.green * f);
                    col.blue  = (uint8_t)(pts[seg].color.blue  * (1.0f - f) + pts[seg + 1].color.blue  * f);
                    col.alpha = (uint8_t)(pts[seg].color.alpha * (1.0f - f) + pts[seg + 1].color.alpha * f);
                }
                uint8_t ea = (uint8_t)(col.alpha * cov);
                if (ea > 0) row[px_i] = blend_565(row[px_i], col.red, col.green, col.blue, ea);
            }
        }
    }

    void blit_image(const decoded_image & img, int dx, int dy, int dw, int dh)
    {
        if (img.width <= 0 || img.height <= 0 || dw <= 0 || dh <= 0 || img.rgba.empty()) return;
        clip_rect c = cur_clip();
        int x0 = std::max(dx, c.x0), y0 = std::max(dy, c.y0);
        int x1 = std::min(dx + dw, c.x1), y1 = std::min(dy + dh, c.y1);
        if (x0 >= x1 || y0 >= y1) return;

        for (int py = y0; py < y1; ++py) {
            int sy = (int)(((int64_t)(py - dy) * img.height) / dh);
            sy = std::clamp(sy, 0, img.height - 1);
            const uint8_t * srow = img.rgba.data() + (size_t) sy * img.width * 4;
            uint16_t * drow = fb.data() + py * w;
            for (int px_i = x0; px_i < x1; ++px_i) {
                int sx = (int)(((int64_t)(px_i - dx) * img.width) / dw);
                sx = std::clamp(sx, 0, img.width - 1);
                const uint8_t * sp = srow + sx * 4;
                if (img.opaque || sp[3] == 255) {
                    drow[px_i] = rgb_to_565(sp[0], sp[1], sp[2]);
                } else if (sp[3] > 0) {
                    drow[px_i] = blend_565(drow[px_i], sp[0], sp[1], sp[2], sp[3]);
                }
            }
        }
    }

    const glyph_slot * get_glyph(uint32_t cp, int px, bool bold)
    {
        px = std::clamp(px, 8, 72);
        uint64_t key = ((uint64_t) cp << 16) | ((uint64_t) px << 1) | (bold ? 1ULL : 0ULL);
        uint32_t idx = (uint32_t)((key * 2654435761ULL) >> 22) & (kGlyphCacheSize - 1);
        for (size_t probe = 0; probe < 8; ++probe) {
            glyph_slot & s = gcache[(idx + probe) & (kGlyphCacheSize - 1)];
            if (s.key == key && s.stamp != 0) { s.stamp = ++gstamp; return &s; }
        }
        glyph_slot * victim = &gcache[idx];
        for (size_t probe = 1; probe < 8; ++probe) {
            glyph_slot & s = gcache[(idx + probe) & (kGlyphCacheSize - 1)];
            if (s.stamp < victim->stamp) victim = &s;
        }
        victim->key = key;
        victim->stamp = ++gstamp;
        victim->w = victim->h = victim->left = victim->top = 0;
        victim->adv = (int16_t)(is_cjk_cp(cp) ? px : (px / 2));
        victim->alpha.clear();

        FT_Face face = nullptr;
        if (cp < 0x250 && ft_latin && FT_Get_Char_Index(ft_latin, cp) != 0) face = ft_latin;
        else if (ft_cjk && FT_Get_Char_Index(ft_cjk, cp) != 0) face = ft_cjk;
        else if (ft_latin && FT_Get_Char_Index(ft_latin, cp) != 0) face = ft_latin;
        if (!face) return victim;

        if (face == ft_latin && ft_latin_px != px) {
            FT_Set_Pixel_Sizes(ft_latin, 0, (FT_UInt) px);
            ft_latin_px = px;
        } else if (face == ft_cjk && ft_cjk_px != px) {
            FT_Set_Pixel_Sizes(ft_cjk, 0, (FT_UInt) px);
            ft_cjk_px = px;
        }
        if (FT_Load_Char(face, cp, FT_LOAD_DEFAULT) == 0) {
            if (bold) FT_GlyphSlot_Embolden(face->glyph);
            if (FT_Render_Glyph(face->glyph, FT_RENDER_MODE_NORMAL) == 0) {
                FT_Bitmap & bm = face->glyph->bitmap;
                victim->w = (int16_t) bm.width;
                victim->h = (int16_t) bm.rows;
                victim->left = (int16_t) face->glyph->bitmap_left;
                victim->top = (int16_t) face->glyph->bitmap_top;
                victim->adv = (int16_t)((face->glyph->advance.x + 32) >> 6);
                if (bm.width > 0 && bm.rows > 0 && bm.buffer) {
                    victim->alpha.resize((size_t) bm.width * bm.rows);
                    for (unsigned int r = 0; r < bm.rows; ++r) {
                        std::memcpy(victim->alpha.data() + (size_t) r * bm.width,
                                    bm.buffer + (size_t) r * std::abs(bm.pitch), bm.width);
                    }
                }
            }
        }
        return victim;
    }

    int measure_text(const char * text, int px, bool bold)
    {
        if (!text) return 0;
        size_t len = std::strlen(text);
        size_t pos = 0;
        int total = 0;
        while (pos < len) {
            uint32_t cp = 0;
            size_t step = utf8_decode(text + pos, len - pos, &cp);
            if (step == 0) break;
            const glyph_slot * g = get_glyph(cp, px, bold);
            total += g ? g->adv : (px / 2);
            pos += step;
        }
        return total;
    }

    void draw_text(int x, int baseline_y, const char * text, int px, bool bold,
                   uint8_t r, uint8_t g, uint8_t b, uint8_t a)
    {
        if (!text || a == 0) return;
        clip_rect c = cur_clip();
        size_t len = std::strlen(text);
        size_t pos = 0;
        int pen_x = x;
        while (pos < len) {
            uint32_t cp = 0;
            size_t step = utf8_decode(text + pos, len - pos, &cp);
            if (step == 0) break;
            const glyph_slot * gs = get_glyph(cp, px, bold);
            if (gs) {
                if (!gs->alpha.empty() && gs->w > 0 && gs->h > 0) {
                    int gx0 = pen_x + gs->left;
                    int gy0 = baseline_y - gs->top;
                    if (gx0 + gs->w > c.x0 && gx0 < c.x1 && gy0 + gs->h > c.y0 && gy0 < c.y1) {
                        int y_start = std::max(0, c.y0 - gy0);
                        int y_end = std::min((int) gs->h, c.y1 - gy0);
                        int x_start = std::max(0, c.x0 - gx0);
                        int x_end = std::min((int) gs->w, c.x1 - gx0);
                        for (int gy = y_start; gy < y_end; ++gy) {
                            const uint8_t * srow = gs->alpha.data() + (size_t) gy * gs->w;
                            uint16_t * drow = fb.data() + (gy0 + gy) * w;
                            for (int gx = x_start; gx < x_end; ++gx) {
                                uint8_t ga = srow[gx];
                                if (ga == 0) continue;
                                uint8_t eff_a = (a == 255) ? ga : (uint8_t)(((uint32_t) ga * a) / 255);
                                drow[gx0 + gx] = blend_565(drow[gx0 + gx], r, g, b, eff_a);
                            }
                        }
                    }
                }
                pen_x += gs->adv;
            }
            pos += step;
        }
    }
};

/* ==================== Async Task & DOM Structures ==================== */

struct fetch_job_result {
    uint64_t nav_id = 0;
    std::string url;
    std::string html;
    std::string error;
    bool ok = false;
};

struct image_job_result {
    std::string url;
    decoded_image img;
    bool ok = false;
};

struct js_timer_item {
    int id = 0;
    uint64_t fire_at_ms = 0;
    JSValue fn = JS_UNDEFINED;
};

class ShelfWebEngine;
static JSClassID g_js_el_class_id = 0;

struct js_el_wrap {
    std::string sid;
    std::weak_ptr<litehtml::element> el;
    ShelfWebEngine * engine = nullptr;
};

struct dom_patch {
    bool has_inner = false;
    std::string inner_html;
    bool removed = false;
    std::map<std::string, std::string> attrs;
    std::string style_extra;
    std::string appended_html;
};

struct simple_dom_node {
    bool is_text = false;
    std::string tag;
    std::string sid;
    std::string text;
    std::vector<std::pair<std::string, std::string>> attrs;
    std::vector<simple_dom_node> children;
};

static void js_el_finalizer(JSRuntime *, JSValue val)
{
    auto * w = (js_el_wrap *) JS_GetOpaque(val, g_js_el_class_id);
    delete w;
}

static JSClassDef g_js_el_class_def = {
    "ShelfElement",
    js_el_finalizer,
    nullptr,
    nullptr,
    nullptr
};

/* ==================== Core LiteHTML master + QuickJS Engine ==================== */

class ShelfWebEngine : public litehtml::document_container {
public:
    int view_w = SHELF_WEB_VIEW_W;
    int view_h = SHELF_WEB_VIEW_H;
    shelf_webview_callbacks_t cbs{};
    WebRasterizer rast;

    /* Settings */
    bool js_enabled = true;
    bool reader_mode = false;
    bool lite_mode = false;
    bool reader_recommended = false;
    bool dark_mode = false;
    bool showing_error = false;
    int zoom_pct = 100;
    uint64_t css_deadline_ms = 0;

    /* Current document state */
    std::string cur_url;
    std::string cur_title;
    std::string raw_html;
    std::string status_text;
    int scroll_x = 0;
    int scroll_y = 0;
    int content_w = SHELF_WEB_VIEW_W;
    int content_h = SHELF_WEB_VIEW_H;

    /* Navigation history */
    std::vector<std::string> history;
    int history_idx = -1;

    /* LiteHTML document & font handles */
    litehtml::document::ptr doc;
    std::vector<std::unique_ptr<web_font_handle>> font_pool;

    /* Image registry (image_id -> URL) & 4 MB LRU cache */
    static constexpr size_t kMaxImgCacheBytes = 3u * 1024u * 1024u;
    std::vector<std::string> id_to_img_url; /* index 0 unused; id = 1..N */
    std::unordered_map<std::string, litehtml::uint_ptr> img_url_to_id;
    std::list<std::string> img_lru;
    struct img_entry {
        decoded_image img;
        std::list<std::string>::iterator lru_it;
        size_t bytes = 0;
    };
    std::unordered_map<std::string, img_entry> img_cache;
    std::set<std::string> img_pending;
    std::set<std::string> img_failed;
    size_t img_cache_bytes = 0;

    /* Persistent Keep-Alive CURL handle & CSS cache for fast multi-stylesheet loading */
    CURL * css_curl = nullptr;
    std::unordered_map<std::string, std::string> css_cache;
    size_t css_cache_bytes = 0;
    int css_fetch_count = 0;
    size_t css_page_bytes = 0;

    /* Async network worker with 512 KB stack (prevents musl 128 KB stack overflow!) */
    pthread_t net_tid{};
    bool net_started = false;
    std::mutex net_mtx;
    std::condition_variable net_cv;
    bool net_quit = false;

    std::atomic<uint64_t> nav_gen{0};
    std::atomic<bool> nav_cancel{false};
    std::atomic<bool> is_loading{false};
    std::atomic<int> load_progress{0};

    std::string pending_nav_url;
    uint64_t pending_nav_id = 0;
    std::deque<std::string> pending_img_urls;
    struct favicon_job {
        std::string host;
        std::string url_primary;
        std::string url_fallback;
        std::string cache_path;
    };
    std::deque<favicon_job> pending_favicon_jobs;
    std::set<std::string> favicon_tried_hosts;

    std::mutex done_mtx;
    std::vector<fetch_job_result> done_fetches;
    std::vector<image_job_result> done_images;
    std::vector<std::string> done_favicons;

    /* QuickJS runtime (per-document sandbox) */
    JSRuntime * js_rt = nullptr;
    JSContext * js_ctx = nullptr;
    uint64_t js_deadline_ms = 0;
    bool js_dom_dirty = false;
    bool fb_dirty = true;
    int next_timer_id = 1;
    std::vector<js_timer_item> js_timers;
    std::unordered_map<std::string, std::vector<JSValue>> js_click_listeners;
    std::vector<JSValue> js_dom_ready_cbs;
    std::unordered_map<std::string, std::string> storage_kv;
    std::string storage_origin;
    std::vector<std::string> page_scripts;

    /* Lightweight DOM tree kept ONLY for interactive light-apps (<= 800 nodes) */
    bool dom_tree_active = false;
    simple_dom_node dom_tree;
    std::unordered_map<std::string, dom_patch> dom_patches;
    std::unordered_map<std::string, litehtml::element::ptr> sid_to_el;
    int next_sid = 1;

    ShelfWebEngine(int vw, int vh, const shelf_webview_callbacks_t * callbacks)
        : view_w(vw), view_h(vh), rast(vw, vh)
    {
        if (callbacks) cbs = *callbacks;
        id_to_img_url.emplace_back(); /* slot 0 reserved */
        css_curl = curl_easy_init();

        pthread_attr_t attr;
        pthread_attr_init(&attr);
        pthread_attr_setstacksize(&attr, 512 * 1024);
        if (pthread_create(&net_tid, &attr, &ShelfWebEngine::worker_trampoline, this) == 0) {
            net_started = true;
        }
        pthread_attr_destroy(&attr);
    }

    ~ShelfWebEngine()
    {
        nav_cancel.store(true);
        {
            std::lock_guard<std::mutex> lk(net_mtx);
            net_quit = true;
        }
        net_cv.notify_all();
        if (net_started) pthread_join(net_tid, nullptr);
        destroy_js();
        if (css_curl) { curl_easy_cleanup(css_curl); css_curl = nullptr; }
    }

    static void * worker_trampoline(void * arg)
    {
        ((ShelfWebEngine *) arg)->worker_loop();
        return nullptr;
    }

    /* -------- Background Worker Thread (512 KB stack + Keep-Alive CURL) -------- */

    void worker_loop()
    {
        CURL * worker_curl = curl_easy_init();
        while (true) {
            std::string nav_u;
            uint64_t nav_i = 0;
            std::string img_u;
            favicon_job fav_j;
            bool has_fav = false;

            {
                std::unique_lock<std::mutex> lk(net_mtx);
                net_cv.wait(lk, [this]() {
                    return net_quit || !pending_nav_url.empty() || !pending_img_urls.empty() ||
                           !pending_favicon_jobs.empty();
                });
                if (net_quit) break;
                if (!pending_nav_url.empty()) {
                    nav_u = std::move(pending_nav_url);
                    nav_i = pending_nav_id;
                    pending_nav_url.clear();
                } else if (!pending_img_urls.empty()) {
                    img_u = std::move(pending_img_urls.front());
                    pending_img_urls.pop_front();
                } else if (!pending_favicon_jobs.empty()) {
                    fav_j = std::move(pending_favicon_jobs.front());
                    pending_favicon_jobs.pop_front();
                    has_fav = true;
                }
            }

            if (!nav_u.empty()) {
                load_progress.store(15);
                /* Baidu Baike desktop URL (baike.baidu.com/item/...) returns a JS-only React SPA shell
                 * or 403 WAF; wapbaike.baidu.com/item/... serves full SSR HTML for the exact same entry! */
                std::string fetch_u = nav_u;
                std::string wap_u;
                if (is_baike_desktop_url(nav_u, wap_u)) {
                    fetch_u = wap_u;
                }
                http_response r = http_fetch_with_handle(worker_curl, fetch_u, 768 * 1024, 18,
                                                         &nav_cancel, &load_progress);
                if (nav_i == nav_gen.load() && !nav_cancel.load()) {
                    fetch_job_result fr;
                    fr.nav_id = nav_i;
                    fr.url = r.final_url.empty() ? nav_u : r.final_url;
                    fr.html = std::move(r.body);
                    fr.error = std::move(r.error);
                    fr.ok = r.ok;
                    std::lock_guard<std::mutex> dlk(done_mtx);
                    done_fetches.push_back(std::move(fr));
                }
            } else if (!img_u.empty()) {
                http_response r = http_fetch_with_handle(worker_curl, img_u, 1024 * 1024, 10);
                image_job_result ir;
                ir.url = img_u;
                if (r.ok && !r.body.empty()) {
                    ir.ok = decode_image_bytes((const uint8_t *) r.body.data(), r.body.size(), ir.img);
                }
                std::lock_guard<std::mutex> dlk(done_mtx);
                done_images.push_back(std::move(ir));
            } else if (has_fav) {
                decoded_image di;
                bool ok = false;
                if (!fav_j.url_primary.empty()) {
                    http_response r = http_fetch_with_handle(worker_curl, fav_j.url_primary, 256 * 1024, 5);
                    if (r.ok && !r.body.empty()) {
                        ok = decode_image_bytes((const uint8_t *) r.body.data(), r.body.size(), di);
                    }
                }
                if (!ok && !fav_j.url_fallback.empty() && fav_j.url_fallback != fav_j.url_primary) {
                    http_response r = http_fetch_with_handle(worker_curl, fav_j.url_fallback, 256 * 1024, 5);
                    if (r.ok && !r.body.empty()) {
                        ok = decode_image_bytes((const uint8_t *) r.body.data(), r.body.size(), di);
                    }
                }
                if (ok && save_favicon_png48(di, fav_j.cache_path)) {
                    std::lock_guard<std::mutex> dlk(done_mtx);
                    done_favicons.push_back(std::move(fav_j.host));
                }
            }
        }
        if (worker_curl) curl_easy_cleanup(worker_curl);
    }

    /* -------- Image Cache Management (4 MB LRU) -------- */

    void cache_put_image(const std::string & url, decoded_image && img)
    {
        size_t sz = img.rgba.size();
        if (sz == 0 || sz > kMaxImgCacheBytes) return;
        auto it = img_cache.find(url);
        if (it != img_cache.end()) {
            img_cache_bytes -= it->second.bytes;
            img_lru.erase(it->second.lru_it);
            img_cache.erase(it);
        }
        while (img_cache_bytes + sz > kMaxImgCacheBytes && !img_lru.empty()) {
            std::string oldest = img_lru.back();
            img_lru.pop_back();
            auto oit = img_cache.find(oldest);
            if (oit != img_cache.end()) {
                img_cache_bytes -= oit->second.bytes;
                img_cache.erase(oit);
            }
        }
        img_lru.push_front(url);
        img_entry e;
        e.img = std::move(img);
        e.lru_it = img_lru.begin();
        e.bytes = sz;
        img_cache_bytes += sz;
        img_cache[url] = std::move(e);
    }

    const decoded_image * cache_get_image(const std::string & url)
    {
        auto it = img_cache.find(url);
        if (it == img_cache.end()) return nullptr;
        img_lru.splice(img_lru.begin(), img_lru, it->second.lru_it);
        return &it->second.img;
    }

    /* -------- localStorage Persistence -------- */

    void load_storage_for_url(const std::string & url)
    {
        std::string orig = extract_origin_key(url);
        if (orig == storage_origin) return;
        storage_origin = orig;
        storage_kv.clear();
        std::string path = shelf_root_dir() + "/data/web/storage/" + orig + ".kv";
        std::ifstream ifs(path);
        if (!ifs) return;
        std::string line;
        while (std::getline(ifs, line)) {
            size_t tab = line.find('\t');
            if (tab != std::string::npos) storage_kv[line.substr(0, tab)] = line.substr(tab + 1);
        }
    }

    void save_storage()
    {
        if (storage_origin.empty()) return;
        std::string d1 = shelf_root_dir() + "/data";
        std::string d2 = d1 + "/web";
        std::string d3 = d2 + "/storage";
        mkdir(d1.c_str(), 0755);
        mkdir(d2.c_str(), 0755);
        mkdir(d3.c_str(), 0755);
        std::ofstream ofs(d3 + "/" + storage_origin + ".kv", std::ios::trunc);
        if (!ofs) return;
        for (const auto & kv : storage_kv) {
            std::string k = kv.first, v = kv.second;
            for (char & c : k) if (c == '\t' || c == '\n' || c == '\r') c = ' ';
            for (char & c : v) if (c == '\n' || c == '\r') c = ' ';
            ofs << k << '\t' << v << '\n';
        }
    }

    /* -------- QuickJS Runtime & DOM Bridge -------- */

    static int js_interrupt_handler(JSContext *, void * ud)
    {
        auto * self = (ShelfWebEngine *) ud;
        return (self->js_deadline_ms > 0 && now_ms() > self->js_deadline_ms) ? 1 : 0;
    }

    void destroy_js()
    {
        if (js_ctx) {
            for (auto & kv : js_click_listeners)
                for (JSValue fn : kv.second) JS_FreeValue(js_ctx, fn);
            js_click_listeners.clear();
            for (JSValue fn : js_dom_ready_cbs) JS_FreeValue(js_ctx, fn);
            js_dom_ready_cbs.clear();
            for (auto & t : js_timers) JS_FreeValue(js_ctx, t.fn);
            js_timers.clear();
            JS_FreeContext(js_ctx);
            js_ctx = nullptr;
        }
        if (js_rt) {
            JS_FreeRuntime(js_rt);
            js_rt = nullptr;
        }
    }

    /* Depth-guarded Gumbo walker (max depth 48 prevents stack overflow on Baidu Baike!) */
    void build_simple_dom(const GumboNode * gn, simple_dom_node & out, bool collect_js, int depth)
    {
        if (!gn || depth >= 48 || next_sid > 1600) return;
        if (gn->type == GUMBO_NODE_TEXT || gn->type == GUMBO_NODE_CDATA || gn->type == GUMBO_NODE_WHITESPACE) {
            out.is_text = true;
            if (gn->v.text.text) out.text = gn->v.text.text;
            return;
        }
        if (gn->type != GUMBO_NODE_ELEMENT) return;
        const GumboElement & el = gn->v.element;
        if (el.tag == GUMBO_TAG_NOSCRIPT || el.tag == GUMBO_TAG_TEMPLATE ||
            el.tag == GUMBO_TAG_IFRAME || el.tag == GUMBO_TAG_CANVAS) {
            return;
        }
        const char * tname = gumbo_normalized_tagname(el.tag);
        out.is_text = false;
        out.tag = (tname && tname[0]) ? tname : "div";

        char sid_buf[24];
        std::snprintf(sid_buf, sizeof(sid_buf), "s%d", next_sid++);
        out.sid = sid_buf;

        if (el.tag == GUMBO_TAG_SCRIPT && collect_js) {
            const GumboAttribute * type_a = gumbo_get_attribute(&el.attributes, "type");
            std::string tlow = lower_ascii((type_a && type_a->value) ? type_a->value : "");
            if (tlow.empty() || tlow.find("javascript") != std::string::npos) {
                const GumboAttribute * src_a = gumbo_get_attribute(&el.attributes, "src");
                if (!src_a) {
                    std::string code;
                    for (unsigned int i = 0; i < el.children.length; ++i) {
                        const GumboNode * c = (const GumboNode *) el.children.data[i];
                        if (c && (c->type == GUMBO_NODE_TEXT || c->type == GUMBO_NODE_CDATA) && c->v.text.text) {
                            code += c->v.text.text;
                        }
                    }
                    if (!code.empty() && code.size() < 64 * 1024 && page_scripts.size() < 6) {
                        page_scripts.push_back(std::move(code));
                    }
                }
            }
            return;
        }

        for (unsigned int i = 0; i < el.attributes.length; ++i) {
            const GumboAttribute * a = (const GumboAttribute *) el.attributes.data[i];
            if (!a || !a->name) continue;
            out.attrs.emplace_back(a->name, a->value ? a->value : "");
        }
        for (unsigned int i = 0; i < el.children.length; ++i) {
            const GumboNode * ch = (const GumboNode *) el.children.data[i];
            if (!ch || ch->type == GUMBO_NODE_COMMENT) continue;
            simple_dom_node child_node;
            build_simple_dom(ch, child_node, collect_js, depth + 1);
            if (child_node.is_text || !child_node.tag.empty()) {
                out.children.push_back(std::move(child_node));
            }
        }
    }

    void serialize_dom_node(const simple_dom_node & n, std::string & out, int depth) const
    {
        if (depth >= 48) return;
        if (n.is_text) { out += html_escape_attr(n.text); return; }
        if (n.tag.empty()) return;
        const dom_patch * patch = nullptr;
        auto pit = dom_patches.find(n.sid);
        if (pit != dom_patches.end()) {
            if (pit->second.removed) return;
            patch = &pit->second;
        }

        out += '<';
        out += n.tag;
        if (!n.sid.empty()) {
            out += " data-sid=\"";
            out += n.sid;
            out += '"';
        }
        std::map<std::string, std::string> merged;
        for (const auto & kv : n.attrs) merged[kv.first] = kv.second;
        if (patch) {
            for (const auto & kv : patch->attrs) merged[kv.first] = kv.second;
            if (!patch->style_extra.empty()) merged["style"] += ";" + patch->style_extra;
        }
        for (const auto & kv : merged) {
            if (kv.first == "data-sid") continue;
            out += ' ';
            out += kv.first;
            out += "=\"";
            out += html_escape_attr(kv.second);
            out += '"';
        }
        out += '>';

        if (is_void_tag(n.tag)) return;

        if (n.tag == "style") {
            size_t total = 0;
            for (const auto & ch : n.children) if (ch.is_text) total += ch.text.size();
            if (total <= 128 * 1024) {
                for (const auto & ch : n.children) if (ch.is_text) out += ch.text;
            }
        } else if (patch && patch->has_inner) {
            out += patch->inner_html;
        } else {
            for (const auto & ch : n.children) serialize_dom_node(ch, out, depth + 1);
        }
        if (patch && !patch->appended_html.empty()) out += patch->appended_html;
        out += "</";
        out += n.tag;
        out += '>';
    }

    void index_sids(const litehtml::element::ptr & el, int depth)
    {
        if (!el || depth >= 48) return;
        const char * sid = el->get_attr("data-sid", nullptr);
        if (sid && sid[0]) sid_to_el[sid] = el;
        for (const auto & ch : el->children()) index_sids(ch, depth + 1);
    }

    litehtml::element::ptr resolve_wrap_el(js_el_wrap * w)
    {
        if (!w) return nullptr;
        if (!w->sid.empty()) {
            auto it = sid_to_el.find(w->sid);
            if (it != sid_to_el.end()) return it->second;
        }
        return w->el.lock();
    }

    void create_litehtml_doc(const std::string & html_str, bool reset_scroll)
    {
        /* CRITICAL for 64MB RAM: destroy previous LiteHTML DOM + CSS tree BEFORE
         * parsing the new document so two full DOM trees NEVER coexist in RAM! */
        doc.reset();
        font_pool.clear();
        sid_to_el.clear();
        css_fetch_count = 0;
        css_page_bytes = 0;
        css_deadline_ms = web_mono_ms() + 2500ull;
        /* Trim decoded image cache before heavy CSS/DOM allocation */
        while (img_cache_bytes > 1024u * 1024u && !img_lru.empty()) {
            std::string oldest = img_lru.back();
            img_lru.pop_back();
            auto oit = img_cache.find(oldest);
            if (oit != img_cache.end()) {
                img_cache_bytes -= oit->second.bytes;
                img_cache.erase(oit);
            }
        }

        /* Keep user CSS minimal so webpage stylesheets win.
         * Also polyfill mobile rem root font-size (e.g. Baidu Baike / flexible.js)
         * when the page bootstraps documentElement.style.fontSize in JS! */
        std::string ucss_str;
        if (reader_mode || lite_mode || showing_error) {
            ucss_str = "script,style,noscript,template{display:none;}";
        } else {
            ucss_str = "img,svg{max-width:100%;height:auto;}"
                       "script,style,noscript,template{display:none;}";
            if (html_str.find("documentElement.style.fontSize") != std::string::npos ||
                html_str.find("setRootFontSize") != std::string::npos) {
                int root_px = 100;
                size_t dw_pos = html_str.find("designWidth");
                size_t bf_pos = html_str.find("baseFontSize");
                if (dw_pos != std::string::npos && bf_pos != std::string::npos) {
                    int dw = 0, bf = 0;
                    const char * p1 = html_str.c_str() + dw_pos;
                    while (*p1 && !std::isdigit((unsigned char) *p1)) p1++;
                    if (*p1) dw = std::atoi(p1);
                    const char * p2 = html_str.c_str() + bf_pos;
                    while (*p2 && !std::isdigit((unsigned char) *p2)) p2++;
                    if (*p2) bf = std::atoi(p2);
                    if (dw >= 300 && dw <= 1080 && bf >= 10 && bf <= 200) {
                        root_px = std::clamp((view_w * bf) / dw, 36, 120);
                    }
                } else if (html_str.find("/ 10") != std::string::npos ||
                           html_str.find("/10") != std::string::npos) {
                    root_px = view_w / 10; /* classic lib-flexible (48px on 480w) */
                }
                char rem_css[64];
                std::snprintf(rem_css, sizeof(rem_css), "html{font-size:%dpx;}", root_px);
                ucss_str = std::string(rem_css) + ucss_str;
            }
            /* Fit Bing SSR search pages cleanly into 480px mobile viewport without desktop sprite clutter */
            if (cur_url.find("bing.com/search") != std::string::npos) {
                ucss_str +=
                    "html,body{max-width:480px!important;overflow-x:hidden!important;margin:0!important;}"
                    "#b_skip_to_content,#b_a11y_feedback,#id_h,#vkeyIcon,#sb_clt,#sb_search,"
                    "#est_switch,#est_switch_keepH,.b_logoArea,.sb_icon,.sw_close,"
                    ".b_searchboxSubmit,#sb_mic,#sb_cam,.mic_cont,.cam_cont,.b_scopebar_icon,"
                    "#b_header img,#b_header svg,#b_header [class*='icon'],#b_header [id*='rh_']{display:none!important;}"
                    "#b_header{max-width:480px!important;width:480px!important;height:auto!important;min-height:0!important;"
                    "padding:10px 12px 4px 12px!important;margin:0!important;box-sizing:border-box!important;"
                    "border-bottom:1px solid #e6e8ec!important;background:#ffffff!important;position:static!important;}"
                    "#sb_form{margin:0!important;padding:0!important;width:100%!important;position:static!important;}"
                    "#b_header .b_searchboxForm{display:block!important;width:456px!important;max-width:456px!important;"
                    "height:auto!important;margin:0 0 8px 0!important;padding:0!important;border:none!important;"
                    "box-shadow:none!important;background:transparent!important;position:static!important;}"
                    "#b_header .b_searchbox{display:block!important;width:456px!important;max-width:456px!important;"
                    "height:40px!important;padding:6px 14px!important;margin:0!important;font-size:16px!important;"
                    "border:1px solid #d0d5dd!important;border-radius:20px!important;box-sizing:border-box!important;"
                    "background:#f5f6f8!important;color:#111111!important;position:static!important;}"
                    "#b_header .b_scopebar{margin:4px 0 0 0!important;padding:0!important;position:static!important;}"
                    "#b_header .b_scopebar ul{display:flex!important;flex-wrap:nowrap!important;margin:0!important;padding:0!important;list-style:none!important;}"
                    "#b_header .b_scopebar li{margin:0 16px 0 0!important;padding:0!important;}"
                    "#b_header .b_scopebar a{font-size:14px!important;padding:6px 0!important;}"
                    "#b_content{width:480px!important;max-width:480px!important;min-width:0!important;padding:8px 12px!important;margin:0!important;box-sizing:border-box!important;}"
                    "#b_results{width:456px!important;max-width:456px!important;margin:0!important;padding:0!important;}"
                    "#b_results>li,#b_results .b_algo,#b_results .b_ans,#b_results .b_rs{width:456px!important;max-width:456px!important;box-sizing:border-box!important;}"
                    "#b_context,.b_ad,.sb_feedback,.b_scopebar li:nth-child(n+6){display:none!important;}"
                    ".b_pag ul{display:flex!important;flex-wrap:wrap!important;padding:8px 0!important;}"
                    ".b_pag li{margin-right:10px!important;}"
                    ".b_pag a{padding:6px 12px!important;font-size:16px!important;}";
            }
        }

        try {
            doc = litehtml::document::createFromString(
                html_str, this, litehtml::master_css, ucss_str.c_str());
        } catch (const std::bad_alloc &) {
            doc.reset();
            font_pool.clear();
            sid_to_el.clear();
            css_cache.clear();
            css_cache_bytes = 0;
            shelf_log("shelf-web: OOM during DOM parse (len=%zu, reader=%d)",
                      html_str.size(), (int) reader_mode);
            if (!reader_mode && !raw_html.empty()) {
                reader_mode = true;
                shelf_reader_result rr = shelf_web_reader_extract(
                    raw_html, cur_url, true, dark_mode,
                    TR("页面占用内存过高，已自动切换为阅读模式。"));
                if (!rr.html.empty()) {
                    try {
                        doc = litehtml::document::createFromString(
                            rr.html, this, litehtml::master_css,
                            "script,style,noscript,template{display:none;}");
                    } catch (const std::bad_alloc &) {
                        doc.reset();
                    }
                }
            }
        }
        if (doc && doc->root() && dom_tree_active) index_sids(doc->root(), 0);
        if (reset_scroll) { scroll_x = 0; scroll_y = 0; }
        relayout_and_render();
    }

    void commit_dom_if_dirty()
    {
        if (!js_dom_dirty) return;
        js_dom_dirty = false;
        if (!dom_tree_active) return;
        std::string html_out = "<!DOCTYPE html>";
        serialize_dom_node(dom_tree, html_out, 0);
        create_litehtml_doc(html_out, false);
    }

    JSValue wrap_element(const litehtml::element::ptr & el)
    {
        if (!el || !js_ctx) return JS_NULL;
        JSValue obj = JS_NewObjectClass(js_ctx, g_js_el_class_id);
        if (JS_IsException(obj)) return obj;
        auto * w = new js_el_wrap();
        const char * sid = el->get_attr("data-sid", nullptr);
        if (sid && sid[0]) w->sid = sid;
        w->el = el;
        w->engine = this;
        JS_SetOpaque(obj, w);

        JSValue global = JS_GetGlobalObject(js_ctx);
        JSValue style_fn = JS_GetPropertyStr(js_ctx, global, "__shelfMakeStyle");
        if (JS_IsFunction(js_ctx, style_fn)) {
            JSValue st = JS_Call(js_ctx, style_fn, JS_UNDEFINED, 1, &obj);
            if (!JS_IsException(st)) JS_SetPropertyStr(js_ctx, obj, "style", st);
        }
        JS_FreeValue(js_ctx, style_fn);

        JSValue cl_fn = JS_GetPropertyStr(js_ctx, global, "__shelfMakeClassList");
        if (JS_IsFunction(js_ctx, cl_fn)) {
            JSValue cl = JS_Call(js_ctx, cl_fn, JS_UNDEFINED, 1, &obj);
            if (!JS_IsException(cl)) JS_SetPropertyStr(js_ctx, obj, "classList", cl);
        }
        JS_FreeValue(js_ctx, cl_fn);
        JS_FreeValue(js_ctx, global);
        return obj;
    }

    static js_el_wrap * unwrap_el(JSContext * ctx, JSValueConst this_val)
    {
        return (js_el_wrap *) JS_GetOpaque2(ctx, this_val, g_js_el_class_id);
    }

    static ShelfWebEngine * engine_from_ctx(JSContext * ctx)
    {
        return (ShelfWebEngine *) JS_GetContextOpaque(ctx);
    }

    /* --- Element JS Methods --- */

    static JSValue js_el_get_id(JSContext * ctx, JSValueConst this_val)
    {
        auto * w = unwrap_el(ctx, this_val);
        auto el = (w && w->engine) ? w->engine->resolve_wrap_el(w) : nullptr;
        if (!el) return JS_NewString(ctx, "");
        const char * id = el->get_attr("id", "");
        return JS_NewString(ctx, id ? id : "");
    }

    static JSValue js_el_get_tag(JSContext * ctx, JSValueConst this_val)
    {
        auto * w = unwrap_el(ctx, this_val);
        auto el = (w && w->engine) ? w->engine->resolve_wrap_el(w) : nullptr;
        if (!el) return JS_NewString(ctx, "");
        std::string t = el->get_tagName() ? el->get_tagName() : "";
        for (char & c : t) c = (char) std::toupper((unsigned char) c);
        return JS_NewString(ctx, t.c_str());
    }

    static JSValue js_el_get_text(JSContext * ctx, JSValueConst this_val)
    {
        auto * w = unwrap_el(ctx, this_val);
        if (!w || !w->engine) return JS_NewString(ctx, "");
        if (!w->sid.empty()) {
            auto pit = w->engine->dom_patches.find(w->sid);
            if (pit != w->engine->dom_patches.end() && pit->second.has_inner)
                return JS_NewString(ctx, pit->second.inner_html.c_str());
        }
        auto el = w->engine->resolve_wrap_el(w);
        if (!el) return JS_NewString(ctx, "");
        std::string txt;
        el->get_text(txt);
        return JS_NewString(ctx, txt.c_str());
    }

    static JSValue js_el_set_text(JSContext * ctx, JSValueConst this_val, JSValueConst val)
    {
        auto * w = unwrap_el(ctx, this_val);
        if (!w || !w->engine) return JS_UNDEFINED;
        const char * s = JS_ToCString(ctx, val);
        if (!s) return JS_UNDEFINED;
        if (!w->sid.empty() && w->engine->dom_tree_active) {
            dom_patch & p = w->engine->dom_patches[w->sid];
            p.has_inner = true;
            p.inner_html = html_escape_attr(s);
            w->engine->js_dom_dirty = true;
        }
        JS_FreeCString(ctx, s);
        return JS_UNDEFINED;
    }

    static JSValue js_el_set_inner_html(JSContext * ctx, JSValueConst this_val, JSValueConst val)
    {
        auto * w = unwrap_el(ctx, this_val);
        if (!w || !w->engine) return JS_UNDEFINED;
        const char * s = JS_ToCString(ctx, val);
        if (!s) return JS_UNDEFINED;
        if (!w->sid.empty() && w->engine->dom_tree_active) {
            dom_patch & p = w->engine->dom_patches[w->sid];
            p.has_inner = true;
            p.inner_html = s;
            w->engine->js_dom_dirty = true;
        }
        JS_FreeCString(ctx, s);
        return JS_UNDEFINED;
    }

    static JSValue js_el_get_value(JSContext * ctx, JSValueConst this_val)
    {
        auto * w = unwrap_el(ctx, this_val);
        auto el = (w && w->engine) ? w->engine->resolve_wrap_el(w) : nullptr;
        if (!el) return JS_NewString(ctx, "");
        const char * v = el->get_attr("value", "");
        return JS_NewString(ctx, v ? v : "");
    }

    static JSValue js_el_set_value(JSContext * ctx, JSValueConst this_val, JSValueConst val)
    {
        auto * w = unwrap_el(ctx, this_val);
        if (!w || !w->engine) return JS_UNDEFINED;
        const char * s = JS_ToCString(ctx, val);
        if (!s) return JS_UNDEFINED;
        if (!w->sid.empty() && w->engine->dom_tree_active) {
            w->engine->dom_patches[w->sid].attrs["value"] = s;
            w->engine->js_dom_dirty = true;
        }
        JS_FreeCString(ctx, s);
        return JS_UNDEFINED;
    }

    static JSValue js_el_get_classname(JSContext * ctx, JSValueConst this_val)
    {
        auto * w = unwrap_el(ctx, this_val);
        auto el = (w && w->engine) ? w->engine->resolve_wrap_el(w) : nullptr;
        if (!el) return JS_NewString(ctx, "");
        const char * c = el->get_attr("class", "");
        return JS_NewString(ctx, c ? c : "");
    }

    static JSValue js_el_set_classname(JSContext * ctx, JSValueConst this_val, JSValueConst val)
    {
        auto * w = unwrap_el(ctx, this_val);
        if (!w || !w->engine) return JS_UNDEFINED;
        const char * s = JS_ToCString(ctx, val);
        if (!s) return JS_UNDEFINED;
        if (!w->sid.empty() && w->engine->dom_tree_active) {
            w->engine->dom_patches[w->sid].attrs["class"] = s;
            w->engine->js_dom_dirty = true;
        }
        JS_FreeCString(ctx, s);
        return JS_UNDEFINED;
    }

    static JSValue js_el_get_attr(JSContext * ctx, JSValueConst this_val, int argc, JSValueConst * argv)
    {
        if (argc < 1) return JS_NULL;
        auto * w = unwrap_el(ctx, this_val);
        auto el = (w && w->engine) ? w->engine->resolve_wrap_el(w) : nullptr;
        if (!el) return JS_NULL;
        const char * k = JS_ToCString(ctx, argv[0]);
        if (!k) return JS_NULL;
        const char * v = el->get_attr(k, nullptr);
        JS_FreeCString(ctx, k);
        return v ? JS_NewString(ctx, v) : JS_NULL;
    }

    static JSValue js_el_set_attr(JSContext * ctx, JSValueConst this_val, int argc, JSValueConst * argv)
    {
        if (argc < 2) return JS_UNDEFINED;
        auto * w = unwrap_el(ctx, this_val);
        if (!w || !w->engine) return JS_UNDEFINED;
        const char * k = JS_ToCString(ctx, argv[0]);
        const char * v = JS_ToCString(ctx, argv[1]);
        if (k && v && !w->sid.empty() && w->engine->dom_tree_active) {
            w->engine->dom_patches[w->sid].attrs[k] = v;
            w->engine->js_dom_dirty = true;
        }
        if (k) JS_FreeCString(ctx, k);
        if (v) JS_FreeCString(ctx, v);
        return JS_UNDEFINED;
    }

    static JSValue js_el_set_style_prop(JSContext * ctx, JSValueConst this_val, int argc, JSValueConst * argv)
    {
        if (argc < 2) return JS_UNDEFINED;
        auto * w = unwrap_el(ctx, this_val);
        if (!w || !w->engine) return JS_UNDEFINED;
        const char * k = JS_ToCString(ctx, argv[0]);
        const char * v = JS_ToCString(ctx, argv[1]);
        if (k && v && !w->sid.empty() && w->engine->dom_tree_active) {
            w->engine->dom_patches[w->sid].style_extra += std::string(k) + ":" + std::string(v) + ";";
            w->engine->js_dom_dirty = true;
        }
        if (k) JS_FreeCString(ctx, k);
        if (v) JS_FreeCString(ctx, v);
        return JS_UNDEFINED;
    }

    static JSValue js_el_add_event_listener(JSContext * ctx, JSValueConst this_val, int argc, JSValueConst * argv)
    {
        if (argc < 2 || !JS_IsFunction(ctx, argv[1])) return JS_UNDEFINED;
        auto * w = unwrap_el(ctx, this_val);
        if (!w || !w->engine || w->sid.empty()) return JS_UNDEFINED;
        const char * ev = JS_ToCString(ctx, argv[0]);
        if (ev && std::strcmp(ev, "click") == 0) {
            w->engine->js_click_listeners[w->sid].push_back(JS_DupValue(ctx, argv[1]));
        }
        if (ev) JS_FreeCString(ctx, ev);
        return JS_UNDEFINED;
    }

    static JSValue js_el_trigger_click(JSContext * ctx, JSValueConst this_val, int, JSValueConst *)
    {
        auto * w = unwrap_el(ctx, this_val);
        if (!w || !w->engine || w->sid.empty()) return JS_UNDEFINED;
        auto lit = w->engine->js_click_listeners.find(w->sid);
        if (lit != w->engine->js_click_listeners.end()) {
            auto cbs_copy = lit->second;
            for (JSValue fn : cbs_copy) {
                JSValue r = JS_Call(ctx, fn, this_val, 0, nullptr);
                JS_FreeValue(ctx, r);
            }
        }
        return JS_UNDEFINED;
    }

    static JSValue js_el_query_one(JSContext * ctx, JSValueConst this_val, int argc, JSValueConst * argv)
    {
        if (argc < 1) return JS_NULL;
        auto * w = unwrap_el(ctx, this_val);
        auto el = (w && w->engine) ? w->engine->resolve_wrap_el(w) : nullptr;
        if (!el) return JS_NULL;
        const char * sel = JS_ToCString(ctx, argv[0]);
        if (!sel) return JS_NULL;
        auto found = el->select_one(sel);
        JS_FreeCString(ctx, sel);
        return w->engine->wrap_element(found);
    }

    static JSValue js_el_append_child(JSContext * ctx, JSValueConst this_val, int argc, JSValueConst * argv)
    {
        if (argc < 1) return JS_UNDEFINED;
        auto * pw = unwrap_el(ctx, this_val);
        auto * cw = unwrap_el(ctx, argv[0]);
        if (pw && cw && pw->engine && !pw->sid.empty() && pw->engine->dom_tree_active) {
            auto cel = pw->engine->resolve_wrap_el(cw);
            if (cel) {
                std::string t = cel->get_tagName() ? cel->get_tagName() : "div";
                std::string inner;
                cel->get_text(inner);
                pw->engine->dom_patches[pw->sid].appended_html +=
                    "<" + t + ">" + html_escape_attr(inner) + "</" + t + ">";
                pw->engine->js_dom_dirty = true;
            }
        }
        return JS_DupValue(ctx, argv[0]);
    }

    static JSValue js_el_remove(JSContext * ctx, JSValueConst this_val, int, JSValueConst *)
    {
        auto * w = unwrap_el(ctx, this_val);
        if (w && w->engine && !w->sid.empty() && w->engine->dom_tree_active) {
            w->engine->dom_patches[w->sid].removed = true;
            w->engine->js_dom_dirty = true;
        }
        return JS_UNDEFINED;
    }

    /* --- Global / Document / Shelf Native JS Functions --- */

    static JSValue js_console_log(JSContext * ctx, JSValueConst, int argc, JSValueConst * argv)
    {
        std::string msg;
        for (int i = 0; i < argc; ++i) {
            if (i > 0) msg += ' ';
            const char * s = JS_ToCString(ctx, argv[i]);
            if (s) { msg += s; JS_FreeCString(ctx, s); }
        }
        shelf_log("web-js: %s", msg.c_str());
        return JS_UNDEFINED;
    }

    static JSValue js_doc_get_by_id(JSContext * ctx, JSValueConst, int argc, JSValueConst * argv)
    {
        auto * eng = engine_from_ctx(ctx);
        if (!eng || !eng->doc || !eng->doc->root() || argc < 1) return JS_NULL;
        const char * id = JS_ToCString(ctx, argv[0]);
        if (!id) return JS_NULL;
        std::string sel = std::string("#") + id;
        JS_FreeCString(ctx, id);
        return eng->wrap_element(eng->doc->root()->select_one(sel));
    }

    static JSValue js_doc_query_one(JSContext * ctx, JSValueConst, int argc, JSValueConst * argv)
    {
        auto * eng = engine_from_ctx(ctx);
        if (!eng || !eng->doc || !eng->doc->root() || argc < 1) return JS_NULL;
        const char * sel = JS_ToCString(ctx, argv[0]);
        if (!sel) return JS_NULL;
        auto el = eng->doc->root()->select_one(sel);
        JS_FreeCString(ctx, sel);
        return eng->wrap_element(el);
    }

    static JSValue js_doc_query_all(JSContext * ctx, JSValueConst, int argc, JSValueConst * argv)
    {
        auto * eng = engine_from_ctx(ctx);
        JSValue arr = JS_NewArray(ctx);
        if (!eng || !eng->doc || !eng->doc->root() || argc < 1) return arr;
        const char * sel = JS_ToCString(ctx, argv[0]);
        if (!sel) return arr;
        auto list = eng->doc->root()->select_all(sel);
        JS_FreeCString(ctx, sel);
        uint32_t i = 0;
        for (const auto & el : list) JS_SetPropertyUint32(ctx, arr, i++, eng->wrap_element(el));
        return arr;
    }

    static JSValue js_doc_create_element(JSContext * ctx, JSValueConst, int argc, JSValueConst * argv)
    {
        auto * eng = engine_from_ctx(ctx);
        if (!eng || !eng->doc || argc < 1) return JS_NULL;
        const char * tag = JS_ToCString(ctx, argv[0]);
        if (!tag) return JS_NULL;
        litehtml::string_map attrs;
        auto el = eng->doc->create_element(tag, attrs);
        JS_FreeCString(ctx, tag);
        return eng->wrap_element(el);
    }

    static JSValue js_doc_add_event_listener(JSContext * ctx, JSValueConst, int argc, JSValueConst * argv)
    {
        auto * eng = engine_from_ctx(ctx);
        if (!eng || argc < 2 || !JS_IsFunction(ctx, argv[1])) return JS_UNDEFINED;
        const char * ev = JS_ToCString(ctx, argv[0]);
        if (ev && (std::strcmp(ev, "DOMContentLoaded") == 0 || std::strcmp(ev, "load") == 0))
            eng->js_dom_ready_cbs.push_back(JS_DupValue(ctx, argv[1]));
        if (ev) JS_FreeCString(ctx, ev);
        return JS_UNDEFINED;
    }

    static JSValue js_doc_get_title(JSContext * ctx, JSValueConst)
    {
        auto * eng = engine_from_ctx(ctx);
        return JS_NewString(ctx, eng ? eng->cur_title.c_str() : "");
    }

    static JSValue js_doc_set_title(JSContext * ctx, JSValueConst, JSValueConst val)
    {
        auto * eng = engine_from_ctx(ctx);
        if (!eng) return JS_UNDEFINED;
        const char * s = JS_ToCString(ctx, val);
        if (s) {
            eng->cur_title = s;
            JS_FreeCString(ctx, s);
            if (eng->cbs.on_state_change) eng->cbs.on_state_change(eng->cbs.user_data);
        }
        return JS_UNDEFINED;
    }

    static JSValue js_doc_get_body(JSContext * ctx, JSValueConst)
    {
        auto * eng = engine_from_ctx(ctx);
        if (!eng || !eng->doc || !eng->doc->root()) return JS_NULL;
        auto b = eng->doc->root()->select_one("body");
        return eng->wrap_element(b ? b : eng->doc->root());
    }

    static JSValue js_set_timeout(JSContext * ctx, JSValueConst, int argc, JSValueConst * argv)
    {
        auto * eng = engine_from_ctx(ctx);
        if (!eng || argc < 1 || !JS_IsFunction(ctx, argv[0]) || eng->js_timers.size() >= 32)
            return JS_NewInt32(ctx, 0);
        int32_t delay = 0;
        if (argc >= 2) JS_ToInt32(ctx, &delay, argv[1]);
        delay = std::clamp(delay, 0, 60000);
        js_timer_item t;
        t.id = eng->next_timer_id++;
        t.fire_at_ms = now_ms() + (uint64_t) delay;
        t.fn = JS_DupValue(ctx, argv[0]);
        eng->js_timers.push_back(t);
        return JS_NewInt32(ctx, t.id);
    }

    static JSValue js_clear_timeout(JSContext * ctx, JSValueConst, int argc, JSValueConst * argv)
    {
        auto * eng = engine_from_ctx(ctx);
        if (!eng || argc < 1) return JS_UNDEFINED;
        int32_t id = 0;
        JS_ToInt32(ctx, &id, argv[0]);
        for (auto it = eng->js_timers.begin(); it != eng->js_timers.end(); ++it) {
            if (it->id == id) {
                JS_FreeValue(ctx, it->fn);
                eng->js_timers.erase(it);
                break;
            }
        }
        return JS_UNDEFINED;
    }

    static JSValue js_storage_get(JSContext * ctx, JSValueConst, int argc, JSValueConst * argv)
    {
        auto * eng = engine_from_ctx(ctx);
        if (!eng || argc < 1) return JS_NULL;
        const char * k = JS_ToCString(ctx, argv[0]);
        if (!k) return JS_NULL;
        auto it = eng->storage_kv.find(k);
        JS_FreeCString(ctx, k);
        return (it == eng->storage_kv.end()) ? JS_NULL : JS_NewString(ctx, it->second.c_str());
    }

    static JSValue js_storage_set(JSContext * ctx, JSValueConst, int argc, JSValueConst * argv)
    {
        auto * eng = engine_from_ctx(ctx);
        if (!eng || argc < 2) return JS_UNDEFINED;
        const char * k = JS_ToCString(ctx, argv[0]);
        const char * v = JS_ToCString(ctx, argv[1]);
        if (k && v && eng->storage_kv.size() < 128) {
            eng->storage_kv[k] = v;
            eng->save_storage();
        }
        if (k) JS_FreeCString(ctx, k);
        if (v) JS_FreeCString(ctx, v);
        return JS_UNDEFINED;
    }

    static JSValue js_storage_remove(JSContext * ctx, JSValueConst, int argc, JSValueConst * argv)
    {
        auto * eng = engine_from_ctx(ctx);
        if (!eng || argc < 1) return JS_UNDEFINED;
        const char * k = JS_ToCString(ctx, argv[0]);
        if (k) { eng->storage_kv.erase(k); eng->save_storage(); JS_FreeCString(ctx, k); }
        return JS_UNDEFINED;
    }

    static JSValue js_storage_clear(JSContext * ctx, JSValueConst, int, JSValueConst *)
    {
        auto * eng = engine_from_ctx(ctx);
        if (eng) { eng->storage_kv.clear(); eng->save_storage(); }
        return JS_UNDEFINED;
    }

    static JSValue js_fetch_sync_helper(JSContext * ctx, JSValueConst, int argc, JSValueConst * argv)
    {
        auto * eng = engine_from_ctx(ctx);
        if (!eng || argc < 1) return JS_NULL;
        const char * u = JS_ToCString(ctx, argv[0]);
        if (!u) return JS_NULL;
        std::string resolved = resolve_url(eng->cur_url, u);
        JS_FreeCString(ctx, u);
        http_response r = http_fetch(resolved, 512 * 1024, 8);
        JSValue obj = JS_NewObject(ctx);
        JS_SetPropertyStr(ctx, obj, "ok", JS_NewBool(ctx, r.ok));
        JS_SetPropertyStr(ctx, obj, "status", JS_NewInt32(ctx, (int32_t) r.status));
        JS_SetPropertyStr(ctx, obj, "body", JS_NewStringLen(ctx, r.body.data(), r.body.size()));
        return obj;
    }

    static JSValue js_shelf_toast(JSContext * ctx, JSValueConst, int argc, JSValueConst * argv)
    {
        auto * eng = engine_from_ctx(ctx);
        if (!eng || argc < 1) return JS_UNDEFINED;
        const char * m = JS_ToCString(ctx, argv[0]);
        if (m) {
            if (eng->cbs.on_toast) eng->cbs.on_toast(m, eng->cbs.user_data);
            JS_FreeCString(ctx, m);
        }
        return JS_UNDEFINED;
    }

    static JSValue js_shelf_open_url(JSContext * ctx, JSValueConst, int argc, JSValueConst * argv)
    {
        auto * eng = engine_from_ctx(ctx);
        if (!eng || argc < 1) return JS_UNDEFINED;
        const char * u = JS_ToCString(ctx, argv[0]);
        if (u) {
            std::string target = resolve_url(eng->cur_url, u);
            JS_FreeCString(ctx, u);
            eng->load_url(target);
        }
        return JS_UNDEFINED;
    }

    static JSValue js_shelf_set_reader(JSContext * ctx, JSValueConst, int argc, JSValueConst * argv)
    {
        auto * eng = engine_from_ctx(ctx);
        if (!eng || argc < 1) return JS_UNDEFINED;
        eng->set_reader_mode(JS_ToBool(ctx, argv[0]) != 0);
        return JS_UNDEFINED;
    }

    static JSValue js_shelf_mem_kb(JSContext * ctx, JSValueConst, int, JSValueConst *)
    {
        auto * eng = engine_from_ctx(ctx);
        return JS_NewInt32(ctx, eng ? (int32_t)(eng->img_cache_bytes / 1024) : 0);
    }

    void init_js()
    {
        destroy_js();
        if (!js_enabled || reader_mode) return;

        js_rt = JS_NewRuntime();
        if (!js_rt) return;
        JS_SetMemoryLimit(js_rt, 4u * 1024u * 1024u);
        JS_SetMaxStackSize(js_rt, 192u * 1024u);
        JS_SetInterruptHandler(js_rt, js_interrupt_handler, this);

        if (g_js_el_class_id == 0) JS_NewClassID(js_rt, &g_js_el_class_id);
        JS_NewClass(js_rt, g_js_el_class_id, &g_js_el_class_def);

        js_ctx = JS_NewContext(js_rt);
        if (!js_ctx) { destroy_js(); return; }
        JS_SetContextOpaque(js_ctx, this);

        JSValue proto = JS_NewObject(js_ctx);
        static const JSCFunctionListEntry el_funcs[] = {
            JS_CGETSET_DEF("id", js_el_get_id, nullptr),
            JS_CGETSET_DEF("tagName", js_el_get_tag, nullptr),
            JS_CGETSET_DEF("textContent", js_el_get_text, js_el_set_text),
            JS_CGETSET_DEF("innerText", js_el_get_text, js_el_set_text),
            JS_CGETSET_DEF("innerHTML", js_el_get_text, js_el_set_inner_html),
            JS_CGETSET_DEF("value", js_el_get_value, js_el_set_value),
            JS_CGETSET_DEF("className", js_el_get_classname, js_el_set_classname),
            JS_CFUNC_DEF("getAttribute", 1, js_el_get_attr),
            JS_CFUNC_DEF("setAttribute", 2, js_el_set_attr),
            JS_CFUNC_DEF("__setStyleProp", 2, js_el_set_style_prop),
            JS_CFUNC_DEF("addEventListener", 2, js_el_add_event_listener),
            JS_CFUNC_DEF("click", 0, js_el_trigger_click),
            JS_CFUNC_DEF("__triggerClick", 0, js_el_trigger_click),
            JS_CFUNC_DEF("querySelector", 1, js_el_query_one),
            JS_CFUNC_DEF("appendChild", 1, js_el_append_child),
            JS_CFUNC_DEF("remove", 0, js_el_remove),
        };
        JS_SetPropertyFunctionList(js_ctx, proto, el_funcs, sizeof(el_funcs) / sizeof(el_funcs[0]));
        JS_SetClassProto(js_ctx, g_js_el_class_id, proto);

        JSValue global = JS_GetGlobalObject(js_ctx);
        JS_SetPropertyStr(js_ctx, global, "window", JS_DupValue(js_ctx, global));
        JS_SetPropertyStr(js_ctx, global, "self", JS_DupValue(js_ctx, global));

        JSValue cons = JS_NewObject(js_ctx);
        JS_SetPropertyStr(js_ctx, cons, "log", JS_NewCFunction(js_ctx, js_console_log, "log", 1));
        JS_SetPropertyStr(js_ctx, cons, "warn", JS_NewCFunction(js_ctx, js_console_log, "warn", 1));
        JS_SetPropertyStr(js_ctx, cons, "error", JS_NewCFunction(js_ctx, js_console_log, "error", 1));
        JS_SetPropertyStr(js_ctx, global, "console", cons);

        JSValue doc_obj = JS_NewObject(js_ctx);
        static const JSCFunctionListEntry doc_funcs[] = {
            JS_CGETSET_DEF("title", js_doc_get_title, js_doc_set_title),
            JS_CGETSET_DEF("body", js_doc_get_body, nullptr),
            JS_CFUNC_DEF("getElementById", 1, js_doc_get_by_id),
            JS_CFUNC_DEF("querySelector", 1, js_doc_query_one),
            JS_CFUNC_DEF("querySelectorAll", 1, js_doc_query_all),
            JS_CFUNC_DEF("createElement", 1, js_doc_create_element),
            JS_CFUNC_DEF("addEventListener", 2, js_doc_add_event_listener),
        };
        JS_SetPropertyFunctionList(js_ctx, doc_obj, doc_funcs, sizeof(doc_funcs) / sizeof(doc_funcs[0]));
        JS_SetPropertyStr(js_ctx, doc_obj, "URL", JS_NewString(js_ctx, cur_url.c_str()));
        JS_SetPropertyStr(js_ctx, global, "document", doc_obj);

        JS_SetPropertyStr(js_ctx, global, "setTimeout", JS_NewCFunction(js_ctx, js_set_timeout, "setTimeout", 2));
        JS_SetPropertyStr(js_ctx, global, "clearTimeout", JS_NewCFunction(js_ctx, js_clear_timeout, "clearTimeout", 1));
        JS_SetPropertyStr(js_ctx, global, "__shelfFetchSync", JS_NewCFunction(js_ctx, js_fetch_sync_helper, "__shelfFetchSync", 1));

        load_storage_for_url(cur_url);
        JSValue ls = JS_NewObject(js_ctx);
        JS_SetPropertyStr(js_ctx, ls, "getItem", JS_NewCFunction(js_ctx, js_storage_get, "getItem", 1));
        JS_SetPropertyStr(js_ctx, ls, "setItem", JS_NewCFunction(js_ctx, js_storage_set, "setItem", 2));
        JS_SetPropertyStr(js_ctx, ls, "removeItem", JS_NewCFunction(js_ctx, js_storage_remove, "removeItem", 1));
        JS_SetPropertyStr(js_ctx, ls, "clear", JS_NewCFunction(js_ctx, js_storage_clear, "clear", 0));
        JS_SetPropertyStr(js_ctx, global, "localStorage", ls);

        JSValue nav = JS_NewObject(js_ctx);
        JS_SetPropertyStr(js_ctx, nav, "userAgent", JS_NewString(js_ctx, "ShelfWeb/1.5 (LiteHTML+QuickJS; HiBy R1)"));
        JS_SetPropertyStr(js_ctx, nav, "language", JS_NewString(js_ctx, "zh-CN"));
        JS_SetPropertyStr(js_ctx, nav, "platform", JS_NewString(js_ctx, "Linux mipsel"));
        JS_SetPropertyStr(js_ctx, global, "navigator", nav);

        JSValue loc = JS_NewObject(js_ctx);
        JS_SetPropertyStr(js_ctx, loc, "href", JS_NewString(js_ctx, cur_url.c_str()));
        JS_SetPropertyStr(js_ctx, loc, "assign", JS_NewCFunction(js_ctx, js_shelf_open_url, "assign", 1));
        JS_SetPropertyStr(js_ctx, global, "location", loc);

        JSValue sh = JS_NewObject(js_ctx);
        JS_SetPropertyStr(js_ctx, sh, "version", JS_NewString(js_ctx, "ShelfWeb/1.5 (LiteHTML+QuickJS)"));
        JS_SetPropertyStr(js_ctx, sh, "platform", JS_NewString(js_ctx, "hiby-r1"));
        JS_SetPropertyStr(js_ctx, sh, "toast", JS_NewCFunction(js_ctx, js_shelf_toast, "toast", 1));
        JS_SetPropertyStr(js_ctx, sh, "openUrl", JS_NewCFunction(js_ctx, js_shelf_open_url, "openUrl", 1));
        JS_SetPropertyStr(js_ctx, sh, "setReaderMode", JS_NewCFunction(js_ctx, js_shelf_set_reader, "setReaderMode", 1));
        JS_SetPropertyStr(js_ctx, sh, "getMemoryKB", JS_NewCFunction(js_ctx, js_shelf_mem_kb, "getMemoryKB", 0));
        JS_SetPropertyStr(js_ctx, global, "shelf", sh);

        static const char * kBootstrapJs = R"JS(
            function __shelfMakeStyle(el) {
                return new Proxy({
                    setProperty: function(k, v) { el.__setStyleProp(String(k), String(v)); }
                }, {
                    set: function(t, prop, val) {
                        var cssKey = String(prop).replace(/([A-Z])/g, '-$1').toLowerCase();
                        el.__setStyleProp(cssKey, String(val));
                        return true;
                    }
                });
            }
            function __shelfMakeClassList(el) {
                function list() {
                    var c = (el.className || '').trim();
                    return c ? c.split(/\s+/) : [];
                }
                return {
                    contains: function(name) { return list().indexOf(name) >= 0; },
                    add: function(name) {
                        var arr = list();
                        if (arr.indexOf(name) < 0) { arr.push(name); el.className = arr.join(' '); }
                    },
                    remove: function(name) {
                        var arr = list().filter(function(x) { return x !== name; });
                        el.className = arr.join(' ');
                    },
                    toggle: function(name) {
                        if (this.contains(name)) { this.remove(name); return false; }
                        this.add(name); return true;
                    }
                };
            }
            function fetch(url) {
                return new Promise(function(resolve, reject) {
                    var r = __shelfFetchSync(String(url));
                    if (!r) { reject(new Error('fetch failed')); return; }
                    resolve({
                        ok: !!r.ok,
                        status: r.status || 0,
                        text: function() { return Promise.resolve(r.body || ''); },
                        json: function() { return Promise.resolve(JSON.parse(r.body || '{}')); }
                    });
                });
            }
            function alert(msg) { shelf.toast(String(msg)); }
        )JS";
        eval_js_internal(kBootstrapJs, "<bootstrap>", nullptr);
        JS_FreeValue(js_ctx, global);
    }

    void pump_js_jobs()
    {
        if (!js_rt || !js_ctx) return;
        JSContext * pctx = nullptr;
        int guard = 0;
        while (guard++ < 32) {
            if (JS_ExecutePendingJob(js_rt, &pctx) <= 0) break;
        }
    }

    bool eval_js_internal(const std::string & code, const char * filename, std::string * out)
    {
        if (!js_ctx || code.empty()) return false;
        js_deadline_ms = now_ms() + 350ULL;
        JSValue val = JS_Eval(js_ctx, code.c_str(), code.size(), filename, JS_EVAL_TYPE_GLOBAL);
        bool ok = !JS_IsException(val);
        if (!ok) {
            JSValue ex = JS_GetException(js_ctx);
            const char * es = JS_ToCString(js_ctx, ex);
            if (es) {
                shelf_log("web-js err (%s): %s", filename, es);
                if (out) *out = es;
                JS_FreeCString(js_ctx, es);
            }
            JS_FreeValue(js_ctx, ex);
        } else if (out && !JS_IsUndefined(val)) {
            const char * s = JS_ToCString(js_ctx, val);
            if (s) { *out = s; JS_FreeCString(js_ctx, s); }
        }
        JS_FreeValue(js_ctx, val);
        pump_js_jobs();
        js_deadline_ms = 0;
        return ok;
    }

    void run_page_scripts()
    {
        if (!js_enabled || reader_mode || !doc || !doc->root() || page_scripts.empty()) return;
        init_js();
        if (!js_ctx) return;
        for (size_t i = 0; i < page_scripts.size(); ++i) {
            char fn[32];
            std::snprintf(fn, sizeof(fn), "<script#%zu>", i + 1);
            eval_js_internal(page_scripts[i], fn, nullptr);
        }
        for (JSValue cb : js_dom_ready_cbs) {
            js_deadline_ms = now_ms() + 350ULL;
            JSValue r = JS_Call(js_ctx, cb, JS_UNDEFINED, 0, nullptr);
            JS_FreeValue(js_ctx, r);
            pump_js_jobs();
            js_deadline_ms = 0;
        }
        commit_dom_if_dirty();
    }

    /* -------- Document Loading & Layout -------- */

    void queue_favicon_fetch(const std::string & page_url, const std::string & href)
    {
        std::string host = extract_host_only(page_url);
        if (host.empty()) return;
        std::string path = favicon_cache_path_for_host(host);
        if (path.empty() || access(path.c_str(), R_OK) == 0) return;
        if (favicon_tried_hosts.count(host)) return;
        favicon_tried_hosts.insert(host);

        size_t sp = page_url.find("://");
        std::string scheme = (sp != std::string::npos) ? page_url.substr(0, sp) : "https";
        favicon_job j;
        j.host = host;
        j.url_fallback = scheme + "://" + host + "/favicon.ico";
        j.url_primary = href.empty() ? j.url_fallback : resolve_url(page_url, href);
        j.cache_path = path;

        {
            std::lock_guard<std::mutex> lk(net_mtx);
            if (pending_favicon_jobs.size() < 12) {
                pending_favicon_jobs.push_back(std::move(j));
            }
        }
        net_cv.notify_all();
    }

    std::string build_oversized_guard_html(int total_nodes, size_t html_bytes)
    {
        const char * c_bg   = dark_mode ? "#141218" : "#FFFFFF";
        const char * c_card = dark_mode ? "#24212B" : "#F3EDF7";
        const char * c_ink  = dark_mode ? "#E8E2EC" : "#1D1B20";
        const char * c_mut  = dark_mode ? "#AEA7B8" : "#49454F";
        const char * c_pri  = dark_mode ? "#8E74D1" : "#67508C";
        const char * c_sec  = dark_mode ? "#2D2938" : "#E8DEF8";

        char detail[320];
        std::snprintf(detail, sizeof(detail),
                      TR("检测到约 %d 个页面元素（%.0f KB），超出设备完整排版限制，已主动拦截以防止卡顿或影响后台播放。"),
                      total_nodes, (double) html_bytes / 1024.0);

        std::ostringstream h;
        h << "<!DOCTYPE html><html><head><meta charset=\"utf-8\">"
          << "<style>"
          << "html,body{margin:0;padding:0;background:" << c_bg << ";color:" << c_ink << ";font-size:16px;}"
          << ".wrap{padding:36px 22px 44px 22px;}"
          << ".card{background:" << c_card << ";border-radius:24px;padding:24px 22px;}"
          << "h2{margin:0 0 12px 0;font-size:22px;line-height:1.35;color:" << c_ink << ";}"
          << "p{margin:0 0 14px 0;font-size:15px;line-height:1.62;color:" << c_mut << ";}"
          << ".url{font-size:12px;color:" << c_mut << ";margin:0 0 22px 0;word-break:break-all;}"
          << ".btn-pri{display:block;text-align:center;padding:14px 18px;border-radius:24px;"
             "background:" << c_pri << ";color:#FFFFFF;text-decoration:none;font-size:17px;margin-bottom:12px;}"
          << ".btn-sec{display:block;text-align:center;padding:14px 18px;border-radius:24px;"
             "background:" << c_sec << ";color:" << c_ink << ";text-decoration:none;font-size:17px;}"
          << "</style></head><body><div class=\"wrap\"><div class=\"card\">"
          << "<h2>" << TR("该网页过大，Aria Web 无法完整加载") << "</h2>"
          << "<p>" << detail << "</p>"
          << "<div class=\"url\">" << cur_url << "</div>"
          << "<a class=\"btn-pri\" href=\"ariaweb://lite\">" << TR("极简文字模式浏览") << "</a>"
          << "<a class=\"btn-sec\" href=\"ariaweb://back\">" << TR("返回上一页") << "</a>"
          << "</div></div></body></html>";
        return h.str();
    }

    void build_document_from_raw(bool reset_scroll)
    {
        /* Free previous LiteHTML DOM BEFORE Gumbo parses the new page so both
         * trees never coexist in 64MB RAM. */
        doc.reset();
        sid_to_el.clear();
        destroy_js();
        font_pool.clear();
        dom_patches.clear();
        page_scripts.clear();
        dom_tree = simple_dom_node{};
        dom_tree_active = false;
        next_sid = 1;

        if (lite_mode) {
            showing_error = false;
            std::string lite_html = shelf_web_extract_lite_html(
                raw_html, cur_url, dark_mode, TR("极简文字模式"), TR("返回上一页"));
            create_litehtml_doc(lite_html, reset_scroll);
            if (cbs.on_state_change) cbs.on_state_change(cbs.user_data);
            return;
        }

        shelf_reader_result rr = shelf_web_reader_extract(
            raw_html, cur_url, reader_mode || raw_html.size() > 140 * 1024, dark_mode,
            TR("未在此页面检测到长正文内容，可点击顶部阅读按钮切回原网页。"));
        reader_recommended = rr.recommended;
        if (!rr.title.empty()) cur_title = rr.title;
        if (!showing_error) {
            queue_favicon_fetch(cur_url, rr.favicon_href);
        }

        /* Pre-parse DOM complexity gate: protect 64MB RAM & background audio from
         * heavy PC portals (e.g. 4000+ DOM nodes) BEFORE LiteHTML allocates. */
        if (!reader_mode && !showing_error) {
            bool ultra_heavy = (rr.total_nodes > 3600 || raw_html.size() > 420 * 1024);
            bool medium_article = (!ultra_heavy && rr.total_nodes > 2200 &&
                                   rr.recommended && rr.extracted && !rr.html.empty());
            if (medium_article) {
                shelf_log("shelf-web: auto reader mode (nodes=%d len=%zu)",
                          rr.total_nodes, raw_html.size());
                reader_mode = true;
            } else if (ultra_heavy) {
                shelf_log("shelf-web: blocked oversized page (nodes=%d len=%zu url=%s)",
                          rr.total_nodes, raw_html.size(), cur_url.c_str());
                showing_error = true;
                std::string guard = build_oversized_guard_html(rr.total_nodes, raw_html.size());
                create_litehtml_doc(guard, reset_scroll);
                if (cbs.on_state_change) cbs.on_state_change(cbs.user_data);
                return;
            }
        }

        const std::string & html_to_use = (reader_mode && !rr.html.empty()) ? rr.html : raw_html;

        /* Only keep a mirror DOM tree for compact interactive pages/light apps (saves RAM on Baidu Baike!) */
        if (js_enabled && !reader_mode && html_to_use.size() <= 96 * 1024 && rr.total_nodes <= 800) {
            GumboOutput * gout = gumbo_parse_with_options(&kGumboDefaultOptions,
                                                          html_to_use.data(), html_to_use.size());
            if (gout && gout->root) {
                build_simple_dom(gout->root, dom_tree, true, 0);
            }
            if (gout) gumbo_destroy_output(&kGumboDefaultOptions, gout);
            if (!page_scripts.empty()) {
                dom_tree_active = true;
                std::string annotated = "<!DOCTYPE html>";
                serialize_dom_node(dom_tree, annotated, 0);
                create_litehtml_doc(annotated, reset_scroll);
                run_page_scripts();
            } else {
                dom_tree = simple_dom_node{};
                create_litehtml_doc(html_to_use, reset_scroll);
            }
        } else {
            create_litehtml_doc(html_to_use, reset_scroll);
        }

        if (cbs.on_state_change) cbs.on_state_change(cbs.user_data);
    }

    void relayout_and_render()
    {
        if (!doc) {
            rast.reset_clip();
            rast.clear(0xFA, 0xF8, 0xFF);
            fb_dirty = true;
            return;
        }
        /* Font sizes are already scaled by zoom_pct in create_font() while the
         * rasterizer draws 1:1 in viewport pixels, so always lay out to full
         * view_w (480px) to reflow text across the entire screen without leaving
         * empty space on the right when zoomed in. */
        doc->render(litehtml::pixel_t(view_w));
        content_w = std::max(view_w, (int) doc->width());
        content_h = std::max(view_h, (int) doc->height());
        if (content_w > view_w + 180) reader_recommended = true;
        clamp_scroll();
        render_now();
    }

    void clamp_scroll()
    {
        int max_x = std::max(0, content_w - view_w);
        int max_y = std::max(0, content_h - view_h);
        scroll_x = std::clamp(scroll_x, 0, max_x);
        scroll_y = std::clamp(scroll_y, 0, max_y);
    }

    void render_now()
    {
        rast.reset_clip();
        if (dark_mode && (reader_mode || lite_mode || showing_error)) rast.clear(0x14, 0x12, 0x18);
        else rast.clear(0xFF, 0xFF, 0xFF);
        if (doc) {
            litehtml::position clip(0, 0, view_w, view_h);
            doc->draw(0, litehtml::pixel_t(-scroll_x), litehtml::pixel_t(-scroll_y), &clip);
        }
        fb_dirty = true;
    }

    void load_url(const std::string & url, bool push_history = true)
    {
        if (url.empty()) return;
        if (url.rfind("javascript:", 0) == 0) {
            eval_js_internal(url.substr(11), "<href-js>", nullptr);
            commit_dom_if_dirty();
            return;
        }

        lite_mode = false;
        cur_url = url;
        status_text = "正在连接...";
        is_loading.store(true);
        load_progress.store(10);
        nav_cancel.store(false);
        uint64_t gid = ++nav_gen;

        if (push_history) {
            if (history_idx >= 0 && history_idx + 1 < (int) history.size()) {
                history.resize((size_t) history_idx + 1);
            }
            if (history.empty() || history.back() != url) {
                history.push_back(url);
                history_idx = (int) history.size() - 1;
            }
        }

        {
            std::lock_guard<std::mutex> lk(net_mtx);
            pending_nav_url = url;
            pending_nav_id = gid;
            pending_img_urls.clear();
        }
        img_pending.clear();
        net_cv.notify_all();
        if (cbs.on_state_change) cbs.on_state_change(cbs.user_data);
    }

    void load_html(const std::string & html, const std::string & base_url)
    {
        nav_cancel.store(true);
        ++nav_gen;
        is_loading.store(false);
        load_progress.store(100);
        showing_error = false;
        cur_url = base_url;
        cur_title.clear();
        raw_html = html;
        status_text.clear();
        build_document_from_raw(true);
    }

    void set_reader_mode(bool on)
    {
        if (reader_mode == on && !lite_mode) return;
        lite_mode = false;
        showing_error = false;
        reader_mode = on;
        if (!raw_html.empty()) build_document_from_raw(true);
        else if (cbs.on_state_change) cbs.on_state_change(cbs.user_data);
    }

    void set_dark_mode(bool on)
    {
        if (dark_mode == on) return;
        dark_mode = on;
        if ((reader_mode || lite_mode || showing_error) && !raw_html.empty())
            build_document_from_raw(false);
    }

    bool poll()
    {
        bool changed = false;
        std::vector<fetch_job_result> fetches;
        std::vector<image_job_result> images;
        std::vector<std::string> favs;
        {
            std::lock_guard<std::mutex> lk(done_mtx);
            fetches.swap(done_fetches);
            images.swap(done_images);
            favs.swap(done_favicons);
        }

        for (auto & fr : fetches) {
            if (fr.nav_id != nav_gen.load()) continue;
            is_loading.store(false);
            load_progress.store(100);
            cur_url = fr.url;
            if (fr.ok) {
                showing_error = false;
                raw_html = std::move(fr.html);
                status_text.clear();
                cur_title.clear();
                build_document_from_raw(true);
            } else {
                showing_error = true;
                status_text = fr.error;
                const char * ebg   = dark_mode ? "#141318" : "#FAF8FF";
                const char * ecard = dark_mode ? "#1E1C26" : "#FFFFFF";
                const char * ebdr  = dark_mode ? "#312D3C" : "#E7E0EC";
                const char * eerr  = dark_mode ? "#F2B8B5" : "#B3261E";
                const char * eink  = dark_mode ? "#E6E1E5" : "#49454F";
                const char * emut  = dark_mode ? "#A69FB2" : "#79747E";
                std::ostringstream err_html;
                err_html << "<!DOCTYPE html><html><head><meta charset=\"utf-8\">"
                         << "<style>body{margin:0;padding:28px 20px;background:" << ebg << ";color:" << eink << ";font-size:16px;}"
                         << ".card{background:" << ecard << ";border-radius:20px;padding:22px;border:1px solid " << ebdr << ";}"
                         << "h2{color:" << eerr << ";margin:0 0 10px 0;font-size:20px;}"
                         << "p{color:" << eink << ";line-height:1.6;margin:6px 0;}</style></head><body>"
                         << "<div class=\"card\"><h2>" << TR("页面加载失败") << "</h2><p>" << fr.error
                         << "</p><p style=\"font-size:13px;color:" << emut << ";\">" << cur_url
                         << "</p></div></body></html>";
                raw_html = err_html.str();
                cur_title = TR("加载失败");
                build_document_from_raw(true);
            }
            changed = true;
        }

        for (auto & fh : favs) {
            if (cbs.on_favicon_ready) cbs.on_favicon_ready(fh.c_str(), cbs.user_data);
            changed = true;
        }

        bool any_img = false;
        for (auto & ir : images) {
            img_pending.erase(ir.url);
            if (ir.ok) { cache_put_image(ir.url, std::move(ir.img)); any_img = true; }
            else { img_failed.insert(ir.url); }
        }
        if (any_img && doc) {
            doc->invalidate_layout_cache();
            relayout_and_render();
            changed = true;
        }

        if (js_ctx && !js_timers.empty()) {
            uint64_t now = now_ms();
            std::vector<JSValue> due;
            for (auto it = js_timers.begin(); it != js_timers.end(); ) {
                if (now >= it->fire_at_ms) { due.push_back(it->fn); it = js_timers.erase(it); }
                else ++it;
            }
            for (JSValue fn : due) {
                js_deadline_ms = now_ms() + 350ULL;
                JSValue r = JS_Call(js_ctx, fn, JS_UNDEFINED, 0, nullptr);
                JS_FreeValue(js_ctx, r);
                JS_FreeValue(js_ctx, fn);
                pump_js_jobs();
                js_deadline_ms = 0;
            }
            if (js_dom_dirty) { commit_dom_if_dirty(); changed = true; }
        }

        if (fb_dirty) { fb_dirty = false; changed = true; }
        return changed;
    }

    /* -------- Native LiteHTML + QuickJS Click / Form Handling -------- */

    void find_hit_element(const litehtml::element::ptr & el, int doc_x, int doc_y,
                          litehtml::element::ptr & best, int depth)
    {
        if (!el || depth >= 48) return;
        if (el->css().get_display() == litehtml::display_none) return;
        litehtml::position pos = el->get_placement();
        if ((int) pos.width > 0 && (int) pos.height > 0 &&
            doc_x >= (int) pos.x && doc_x < (int)(pos.x + pos.width) &&
            doc_y >= (int) pos.y && doc_y < (int)(pos.y + pos.height)) {
            best = el;
        }
        for (const auto & ch : el->children()) find_hit_element(ch, doc_x, doc_y, best, depth + 1);
    }

    bool handle_click(int view_x, int view_y)
    {
        if (!doc || !doc->root()) return false;
        int doc_x = view_x + scroll_x;
        int doc_y = view_y + scroll_y;

        /* 1. Fire QuickJS click listeners if active */
        bool js_handled = false;
        if (js_ctx && (!js_click_listeners.empty() || dom_tree_active)) {
            litehtml::element::ptr hit;
            find_hit_element(doc->root(), doc_x, doc_y, hit, 0);
            for (litehtml::element::ptr cur = hit; cur; cur = cur->parent()) {
                const char * csid = cur->get_attr("data-sid", nullptr);
                if (csid && csid[0]) {
                    auto lit = js_click_listeners.find(csid);
                    if (lit != js_click_listeners.end()) {
                        JSValue el_val = wrap_element(cur);
                        auto cbs_copy = lit->second;
                        for (JSValue fn : cbs_copy) {
                            js_deadline_ms = now_ms() + 350ULL;
                            JSValue r = JS_Call(js_ctx, fn, el_val, 0, nullptr);
                            JS_FreeValue(js_ctx, r);
                            pump_js_jobs();
                            js_deadline_ms = 0;
                            js_handled = true;
                        }
                        JS_FreeValue(js_ctx, el_val);
                    }
                }
                const char * onclick = cur->get_attr("onclick", nullptr);
                if (onclick && onclick[0]) {
                    eval_js_internal(onclick, "<onclick>", nullptr);
                    js_handled = true;
                }
            }
            if (js_dom_dirty) commit_dom_if_dirty();
        }

        /* 2. Dispatch native LiteHTML mouse click (anchors, <input>, <button>, <checkbox>, forms!) */
        bool need_redraw = false;
        auto on_redraw = [&](const litehtml::position &) { need_redraw = true; };
        doc->on_lbutton_down(litehtml::pixel_t(doc_x), litehtml::pixel_t(doc_y),
                             litehtml::pixel_t(view_x), litehtml::pixel_t(view_y), on_redraw);
        doc->on_lbutton_up(litehtml::pixel_t(doc_x), litehtml::pixel_t(doc_y),
                           litehtml::pixel_t(view_x), litehtml::pixel_t(view_y), on_redraw);
        if (need_redraw) render_now();
        return js_handled || need_redraw;
    }

    void set_input_value(const char * text, bool submit)
    {
        if (!doc) return;
        litehtml::text_control_data tcd;
        tcd.text = text ? text : "";
        tcd.caret = tcd.text.size();
        tcd.selection_start = tcd.caret;
        tcd.selection_end = tcd.caret;
        auto noop = [](const litehtml::position &) {};
        doc->update_focused(tcd, noop);
        render_now();
        if (submit) {
            doc->submit_focused_form(noop);
        }
    }

    /* ==================== litehtml master document_container Overrides ==================== */

    litehtml::uint_ptr create_font(const litehtml::font_description & descr, const litehtml::document *,
                                   litehtml::font_metrics * fm) override
    {
        int scaled = (int) std::round(((float) descr.size * zoom_pct) / 100.0f);
        scaled = std::clamp(scaled, 11, 56);
        auto fh = std::make_unique<web_font_handle>();
        fh->px = scaled;
        fh->bold = (descr.weight >= 600);
        fh->italic = (descr.style == litehtml::font_style_italic);
        fh->decoration_line = descr.decoration_line;
        if (fm) {
            fm->font_size = litehtml::pixel_t(scaled);
            fm->ascent = litehtml::pixel_t(std::round(scaled * 0.85f));
            fm->descent = litehtml::pixel_t(std::round(scaled * 0.22f));
            fm->height = fm->ascent + fm->descent;
            fm->x_height = litehtml::pixel_t(std::round(scaled * 0.55f));
            fm->ch_width = litehtml::pixel_t(std::round(scaled * 0.52f));
            fm->draw_spaces = true;
        }
        litehtml::uint_ptr ptr = (litehtml::uint_ptr) fh.get();
        font_pool.push_back(std::move(fh));
        return ptr;
    }

    void delete_font(litehtml::uint_ptr) override {}

    litehtml::pixel_t text_width(const char * text, litehtml::uint_ptr hFont) override
    {
        auto * fh = (const web_font_handle *) hFont;
        return litehtml::pixel_t(rast.measure_text(text, fh ? fh->px : 16, fh ? fh->bold : false));
    }

    void draw_text(litehtml::uint_ptr, const char * text, const litehtml::draw_text_opt & opt) override
    {
        int pushed = 0;
        rast.apply_lh_clip(opt.clip, pushed);
        auto * fh = (const web_font_handle *) opt.font;
        int px = fh ? fh->px : 16;
        bool bold = fh ? fh->bold : false;
        int x = (int) std::round((float) opt.pos.x);
        int y = (int) std::round((float) opt.pos.y);
        int baseline = y + (int) std::round(px * 0.85f);
        rast.draw_text(x, baseline, text, px, bold,
                       opt.color.red, opt.color.green, opt.color.blue, opt.color.alpha);
        if (fh && (fh->decoration_line & litehtml::text_decoration_line_underline)) {
            rast.fill_rect(x, baseline + 2, (int) opt.pos.width, 1,
                           opt.color.red, opt.color.green, opt.color.blue, opt.color.alpha);
        }
        if (fh && (fh->decoration_line & litehtml::text_decoration_line_line_through)) {
            rast.fill_rect(x, y + (int) opt.pos.height / 2, (int) opt.pos.width, 1,
                           opt.color.red, opt.color.green, opt.color.blue, opt.color.alpha);
        }
        rast.pop_clips(pushed);
    }

    litehtml::pixel_t pt_to_px(float pt) const override
    {
        return litehtml::pixel_t(pt * 96.0f / 72.0f);
    }

    litehtml::pixel_t get_default_font_size() const override { return litehtml::pixel_t(16); }
    const char * get_default_font_name() const override { return "sans-serif"; }

    void draw_list_marker(litehtml::uint_ptr, const litehtml::list_marker & marker,
                          const litehtml::clipping * clip) override
    {
        int pushed = 0;
        rast.apply_lh_clip(clip, pushed);
        int mx = (int) marker.pos.x, my = (int) marker.pos.y;
        int mw = (int) marker.pos.width, mh = (int) marker.pos.height;
        int r = std::max(3, mh / 4);
        int cx = mx + mw / 2, cy = my + mh / 2;
        if (marker.marker_type == litehtml::list_style_type_disc ||
            marker.marker_type == litehtml::list_style_type_circle ||
            marker.marker_type == litehtml::list_style_type_square) {
            rast.fill_rounded_rect(cx - r, cy - r, r * 2, r * 2,
                                   marker.marker_type == litehtml::list_style_type_square ? 0 : r,
                                   marker.color.red, marker.color.green, marker.color.blue, marker.color.alpha);
        } else if (marker.marker_type == litehtml::list_style_type_decimal) {
            char buf[24];
            std::snprintf(buf, sizeof(buf), "%d.", marker.index);
            auto * fh = (const web_font_handle *) marker.font;
            int px = fh ? fh->px : 15;
            rast.draw_text(mx - 16, my + (int)(px * 0.85f), buf, px, false,
                           marker.color.red, marker.color.green, marker.color.blue, marker.color.alpha);
        }
        rast.pop_clips(pushed);
    }

    litehtml::uint_ptr load_image(const std::string & src, const std::string & baseurl, bool) override
    {
        if (src.empty()) return 0;
        std::string b = baseurl.empty() ? cur_url : baseurl;
        std::string full = resolve_url(b, src);

        auto id_it = img_url_to_id.find(full);
        litehtml::uint_ptr id = 0;
        if (id_it != img_url_to_id.end()) {
            id = id_it->second;
        } else {
            id = (litehtml::uint_ptr) id_to_img_url.size();
            id_to_img_url.push_back(full);
            img_url_to_id[full] = id;
        }

        if (img_cache.count(full) || img_pending.count(full) || img_failed.count(full)) return id;

        if (full.rfind("data:image/", 0) == 0) {
            size_t comma = full.find(',');
            if (comma != std::string::npos) {
                std::vector<uint8_t> bytes = base64_decode(full.substr(comma + 1));
                decoded_image di;
                if (decode_image_bytes(bytes.data(), bytes.size(), di)) {
                    cache_put_image(full, std::move(di));
                    return id;
                }
            }
            img_failed.insert(full);
            return id;
        }

        if (full.rfind("http://", 0) != 0 && full.rfind("https://", 0) != 0 &&
            full.rfind("file://", 0) != 0) {
            return id;
        }
        if (img_pending.size() >= 14) return id;
        img_pending.insert(full);
        {
            std::lock_guard<std::mutex> lk(net_mtx);
            pending_img_urls.push_back(full);
        }
        net_cv.notify_all();
        return id;
    }

    void get_image_size(litehtml::uint_ptr image_id, litehtml::size & sz) override
    {
        sz.width = litehtml::pixel_t(0);
        sz.height = litehtml::pixel_t(0);
        if (image_id == 0 || image_id >= id_to_img_url.size()) return;
        const decoded_image * img = cache_get_image(id_to_img_url[image_id]);
        if (img) {
            sz.width = litehtml::pixel_t(img->width);
            sz.height = litehtml::pixel_t(img->height);
        }
    }

    void draw_image(litehtml::uint_ptr, const litehtml::background_layer & layer,
                    litehtml::uint_ptr image_id, const litehtml::clipping * clip) override
    {
        if (image_id == 0 || image_id >= id_to_img_url.size()) return;
        const decoded_image * img = cache_get_image(id_to_img_url[image_id]);
        if (!img) return;
        int pushed = 0;
        rast.apply_lh_clip(clip, pushed);
        int extra_clips = 0;
        if ((int) layer.border_box.width > 0 && (int) layer.border_box.height > 0) {
            rast.push_clip((int) layer.border_box.x, (int) layer.border_box.y,
                           (int) layer.border_box.width, (int) layer.border_box.height);
            extra_clips++;
        }
        if ((int) layer.clip_box.width > 0 && (int) layer.clip_box.height > 0) {
            rast.push_clip((int) layer.clip_box.x, (int) layer.clip_box.y,
                           (int) layer.clip_box.width, (int) layer.clip_box.height);
            extra_clips++;
        }
        int dw = (int) layer.origin_box.width > 0 ? (int) layer.origin_box.width : img->width;
        int dh = (int) layer.origin_box.height > 0 ? (int) layer.origin_box.height : img->height;
        rast.blit_image(*img, (int) layer.origin_box.x, (int) layer.origin_box.y, dw, dh);
        rast.pop_clips(extra_clips);
        rast.pop_clips(pushed);
    }

    void draw_solid_fill(litehtml::uint_ptr, const litehtml::background_layer & layer,
                         const litehtml::web_color & color, const litehtml::clipping * clip) override
    {
        if (color.alpha == 0) return;
        int pushed = 0;
        rast.apply_lh_clip(clip, pushed);
        if (layer.is_root) {
            rast.fill_rect(0, 0, view_w, view_h, color.red, color.green, color.blue, color.alpha);
        } else {
            int rad = std::max({(int) layer.border_radius.top_left_x, (int) layer.border_radius.top_right_x,
                                (int) layer.border_radius.bottom_left_x, (int) layer.border_radius.bottom_right_x});
            rast.fill_rounded_rect((int) std::round((float) layer.border_box.x),
                                   (int) std::round((float) layer.border_box.y),
                                   (int) std::round((float) layer.border_box.width),
                                   (int) std::round((float) layer.border_box.height),
                                   rad, color.red, color.green, color.blue, color.alpha);
        }
        rast.pop_clips(pushed);
    }

    void draw_linear_gradient(litehtml::uint_ptr, const litehtml::background_layer & layer,
                              const litehtml::background_layer::linear_gradient & gradient,
                              const litehtml::clipping * clip) override
    {
        int pushed = 0;
        rast.apply_lh_clip(clip, pushed);
        int rad = std::max({(int) layer.border_radius.top_left_x, (int) layer.border_radius.top_right_x,
                            (int) layer.border_radius.bottom_left_x, (int) layer.border_radius.bottom_right_x});
        rast.fill_linear_gradient((int) std::round((float) layer.border_box.x),
                                  (int) std::round((float) layer.border_box.y),
                                  (int) std::round((float) layer.border_box.width),
                                  (int) std::round((float) layer.border_box.height),
                                  rad, gradient);
        rast.pop_clips(pushed);
    }

    void draw_radial_gradient(litehtml::uint_ptr, const litehtml::background_layer & layer,
                              const litehtml::background_layer::radial_gradient & gradient,
                              const litehtml::clipping * clip) override
    {
        if (!gradient.color_points.empty()) {
            draw_solid_fill(0, layer, gradient.color_points[0].color, clip);
        }
    }

    void draw_conic_gradient(litehtml::uint_ptr, const litehtml::background_layer & layer,
                             const litehtml::background_layer::conic_gradient & gradient,
                             const litehtml::clipping * clip) override
    {
        if (!gradient.color_points.empty()) {
            draw_solid_fill(0, layer, gradient.color_points[0].color, clip);
        }
    }

    void draw_box_shadow(litehtml::uint_ptr, const litehtml::position & box,
                         const litehtml::border_radiuses & radius,
                         const litehtml::shadow_paint & shadow,
                         const litehtml::clipping * clip) override
    {
        if (shadow.inset || shadow.color.alpha == 0) return;
        int pushed = 0;
        rast.apply_lh_clip(clip, pushed);
        int rad = std::max({(int) radius.top_left_x, (int) radius.top_right_x,
                            (int) radius.bottom_left_x, (int) radius.bottom_right_x});
        rast.draw_box_shadow_soft((int) box.x, (int) box.y, (int) box.width, (int) box.height,
                                  rad, (int) shadow.x, (int) shadow.y,
                                  std::max(1, (int) shadow.blur), (int) shadow.spread,
                                  shadow.color.red, shadow.color.green, shadow.color.blue,
                                  shadow.color.alpha);
        rast.pop_clips(pushed);
    }

    void draw_borders(litehtml::uint_ptr, const litehtml::borders & borders,
                      const litehtml::position & draw_pos, bool,
                      const litehtml::clipping * clip) override
    {
        int pushed = 0;
        rast.apply_lh_clip(clip, pushed);
        int x = (int) std::round((float) draw_pos.x);
        int y = (int) std::round((float) draw_pos.y);
        int rw = (int) std::round((float) draw_pos.width);
        int rh = (int) std::round((float) draw_pos.height);
        int rad = std::max({(int) borders.radius.top_left_x, (int) borders.radius.top_right_x,
                            (int) borders.radius.bottom_left_x, (int) borders.radius.bottom_right_x});
        int tw = (int) std::round((float) borders.top.width);
        int bw = (int) std::round((float) borders.bottom.width);
        int lw = (int) std::round((float) borders.left.width);
        int riw = (int) std::round((float) borders.right.width);

        bool uniform = (tw > 0 && tw == bw && tw == lw && tw == riw &&
                        borders.top.color == borders.bottom.color &&
                        borders.top.color == borders.left.color &&
                        borders.top.color == borders.right.color);
        if (uniform && rad > 1) {
            rast.draw_rounded_border(x, y, rw, rh, rad, tw,
                                     borders.top.color.red, borders.top.color.green,
                                     borders.top.color.blue, borders.top.color.alpha);
            rast.pop_clips(pushed);
            return;
        }
        if (tw > 0 && borders.top.style != litehtml::border_style_none)
            rast.fill_rect(x, y, rw, tw, borders.top.color.red, borders.top.color.green,
                           borders.top.color.blue, borders.top.color.alpha);
        if (bw > 0 && borders.bottom.style != litehtml::border_style_none)
            rast.fill_rect(x, y + rh - bw, rw, bw, borders.bottom.color.red, borders.bottom.color.green,
                           borders.bottom.color.blue, borders.bottom.color.alpha);
        if (lw > 0 && borders.left.style != litehtml::border_style_none)
            rast.fill_rect(x, y, lw, rh, borders.left.color.red, borders.left.color.green,
                           borders.left.color.blue, borders.left.color.alpha);
        if (riw > 0 && borders.right.style != litehtml::border_style_none)
            rast.fill_rect(x + rw - riw, y, riw, rh, borders.right.color.red, borders.right.color.green,
                           borders.right.color.blue, borders.right.color.alpha);
        rast.pop_clips(pushed);
    }

    void draw_combobox_marker(litehtml::uint_ptr, const litehtml::position & pos,
                              const litehtml::web_color & color, const litehtml::clipping * clip) override
    {
        int pushed = 0;
        rast.apply_lh_clip(clip, pushed);
        int cx = (int)(pos.x + pos.width / 2);
        int cy = (int)(pos.y + pos.height / 2);
        for (int r = 0; r < 5; ++r)
            rast.fill_rect(cx - (4 - r), cy - 2 + r, (4 - r) * 2 + 1, 1,
                           color.red, color.green, color.blue, color.alpha);
        rast.pop_clips(pushed);
    }

    void draw_checkbox(litehtml::uint_ptr, const litehtml::position & pos, bool checked, bool,
                       const litehtml::clipping * clip) override
    {
        int pushed = 0;
        rast.apply_lh_clip(clip, pushed);
        int s = std::max(12, std::min((int) pos.width, (int) pos.height));
        int x = (int) pos.x + ((int) pos.width - s) / 2;
        int y = (int) pos.y + ((int) pos.height - s) / 2;
        if (checked) {
            rast.fill_rounded_rect(x, y, s, s, 3, 0x67, 0x50, 0xA4, 255);
            rast.fill_rect(x + 3, y + s / 2, s - 6, 2, 255, 255, 255, 255);
        } else {
            rast.fill_rounded_rect(x, y, s, s, 3, 255, 255, 255, 255);
            rast.draw_rounded_border(x, y, s, s, 3, 1, 0x79, 0x74, 0x7E, 255);
        }
        rast.pop_clips(pushed);
    }

    void draw_radio(litehtml::uint_ptr, const litehtml::position & pos, bool checked, bool,
                    const litehtml::clipping * clip) override
    {
        int pushed = 0;
        rast.apply_lh_clip(clip, pushed);
        int s = std::max(12, std::min((int) pos.width, (int) pos.height));
        int x = (int) pos.x + ((int) pos.width - s) / 2;
        int y = (int) pos.y + ((int) pos.height - s) / 2;
        rast.fill_rounded_rect(x, y, s, s, s / 2, 255, 255, 255, 255);
        rast.draw_rounded_border(x, y, s, s, s / 2, 1, checked ? 0x67 : 0x79,
                                 checked ? 0x50 : 0x74, checked ? 0xA4 : 0x7E, 255);
        if (checked) rast.fill_rounded_rect(x + 3, y + 3, s - 6, s - 6, (s - 6) / 2, 0x67, 0x50, 0xA4, 255);
        rast.pop_clips(pushed);
    }

    void set_caption(const char * caption) override
    {
        if (caption && caption[0]) cur_title = caption;
    }

    void set_base_url(const char * base_url) override
    {
        if (base_url && base_url[0]) cur_url = base_url;
    }

    void link(const std::shared_ptr<litehtml::document> &, const litehtml::element::ptr &) override {}

    void on_anchor_click(const char * url, const litehtml::element::ptr &) override
    {
        if (!url || !url[0]) return;
        if (std::strcmp(url, "ariaweb://lite") == 0) {
            lite_mode = true;
            showing_error = false;
            if (!raw_html.empty()) build_document_from_raw(true);
            return;
        }
        if (std::strcmp(url, "ariaweb://back") == 0) {
            if (history_idx > 0) {
                history_idx--;
                load_url(history[(size_t) history_idx], false);
            } else {
                lite_mode = false;
                showing_error = false;
                history.clear();
                history_idx = -1;
                cur_url.clear();
                cur_title.clear();
                raw_html.clear();
                doc.reset();
                render_now();
                if (cbs.on_state_change) cbs.on_state_change(cbs.user_data);
            }
            return;
        }
        load_url(resolve_url(cur_url, url));
    }

    void on_mouse_event(const litehtml::element::ptr &, litehtml::mouse_event) override {}
    void set_cursor(const char *) override {}

    void on_focus_change(const litehtml::element::ptr & el, const char *,
                         litehtml::control_type type, const litehtml::control_data & data) override
    {
        if (!el || !cbs.on_input_focus) return;
        if (type == litehtml::control_type::text || type == litehtml::control_type::search ||
            type == litehtml::control_type::password || type == litehtml::control_type::number ||
            type == litehtml::control_type::textarea) {
            std::string val;
            if (const auto * t = std::get_if<litehtml::text_control_data>(&data)) val = t->text;
            const char * ph = el->get_attr("placeholder", "");
            cbs.on_input_focus(val.c_str(), ph ? ph : "",
                               type == litehtml::control_type::password, cbs.user_data);
        }
    }

    void on_submit(const litehtml::form_data & fd) override
    {
        std::string target = resolve_url(cur_url, fd.action);
        std::string qs;
        for (const auto & f : fd.fields) {
            if (f.name.empty()) continue;
            if (!qs.empty()) qs += '&';
            qs += url_encode(f.name);
            qs += '=';
            qs += url_encode(f.value);
        }
        if (!qs.empty()) {
            target += (target.find('?') == std::string::npos) ? "?" : "&";
            target += qs;
        }
        load_url(target);
    }

    void transform_text(std::string & text, litehtml::text_transform tt) override
    {
        if (tt == litehtml::text_transform_uppercase) {
            for (char & c : text) c = (char) std::toupper((unsigned char) c);
        } else if (tt == litehtml::text_transform_lowercase) {
            for (char & c : text) c = (char) std::tolower((unsigned char) c);
        }
    }

    /* Full external CSS loader with Keep-Alive connection reuse, 200 KB budget & 2.5 s total cap! */
    void import_css(std::string & text, const std::string & url, std::string & baseurl) override
    {
        if (reader_mode || lite_mode || showing_error ||
            css_fetch_count >= 20 || css_page_bytes >= 200 * 1024) return;
        if (css_deadline_ms && web_mono_ms() >= css_deadline_ms) return;
        std::string b = baseurl.empty() ? cur_url : baseurl;
        std::string full = resolve_url(b, url);
        if (full.rfind("http://", 0) != 0 && full.rfind("https://", 0) != 0 &&
            full.rfind("file://", 0) != 0) {
            return;
        }
        css_fetch_count++;

        auto cit = css_cache.find(full);
        if (cit != css_cache.end()) {
            text = cit->second;
            baseurl = full;
            css_page_bytes += text.size();
            return;
        }

        http_response r = http_fetch_with_handle(css_curl, full, 160 * 1024, 2);
        if (r.ok && !r.body.empty()) {
            css_page_bytes += r.body.size();
            /* Keep CSS cache bounded under 384 KB total across session */
            if (css_cache_bytes + r.body.size() > 384 * 1024) {
                css_cache.clear();
                css_cache_bytes = 0;
            }
            css_cache[full] = r.body;
            css_cache_bytes += r.body.size();
            text = std::move(r.body);
            baseurl = full;
        }
    }

    void get_viewport(litehtml::position & viewport) const override
    {
        viewport.x = litehtml::pixel_t(0);
        viewport.y = litehtml::pixel_t(0);
        viewport.width = litehtml::pixel_t(view_w);
        viewport.height = litehtml::pixel_t(view_h);
    }

    litehtml::element::ptr create_element(const char *, const litehtml::string_map &,
                                          const std::shared_ptr<litehtml::document> &) override
    {
        /* Let LiteHTML master use its native HTML5 form controls (<input>, <button>, <select>...) */
        return nullptr;
    }

    void get_media_features(litehtml::media_features & media) const override
    {
        media.type = litehtml::media_type_screen;
        media.width = litehtml::pixel_t(view_w);
        media.height = litehtml::pixel_t(view_h);
        media.device_width = litehtml::pixel_t(view_w);
        media.device_height = litehtml::pixel_t(view_h);
        media.color = 8;
        media.monochrome = 0;
        media.color_index = 256;
        media.resolution = 96;
    }

    void get_language(std::string & language, std::string & culture) const override
    {
        language = "zh";
        culture = "CN";
    }

    void split_text(const char * text,
                    const std::function<void(const char *)> & on_word,
                    const std::function<void(const char *)> & on_space) override
    {
        if (!text || !text[0]) return;
        size_t len = std::strlen(text);
        size_t pos = 0;
        std::string buf;

        auto flush_word = [&]() {
            if (!buf.empty()) { on_word(buf.c_str()); buf.clear(); }
        };

        while (pos < len) {
            uint32_t cp = 0;
            size_t step = utf8_decode(text + pos, len - pos, &cp);
            if (step == 0) break;
            if (cp == ' ' || cp == '\t' || cp == '\r' || cp == '\n') {
                flush_word();
                std::string sp(text + pos, step);
                on_space(sp.c_str());
            } else if (is_cjk_cp(cp)) {
                flush_word();
                std::string ch(text + pos, step);
                on_word(ch.c_str());
            } else {
                buf.append(text + pos, step);
            }
            pos += step;
        }
        flush_word();
    }
};

} // namespace

/* ==================== C Public API Implementation ==================== */

struct shelf_webview {
    std::unique_ptr<ShelfWebEngine> eng;
};

extern "C" {

shelf_webview_t * shelf_webview_create(int view_w, int view_h,
                                       const shelf_webview_callbacks_t * cbs)
{
    static bool curl_init_done = false;
    if (!curl_init_done) {
        curl_global_init(CURL_GLOBAL_DEFAULT);
        curl_init_done = true;
    }
    auto * wv = new shelf_webview();
    wv->eng = std::make_unique<ShelfWebEngine>(view_w, view_h, cbs);
    return wv;
}

void shelf_webview_destroy(shelf_webview_t * wv) { delete wv; }

void shelf_webview_set_js_enabled(shelf_webview_t * wv, bool enabled)
{
    if (!wv || !wv->eng || wv->eng->js_enabled == enabled) return;
    wv->eng->js_enabled = enabled;
    if (!wv->eng->raw_html.empty()) wv->eng->build_document_from_raw(false);
}

bool shelf_webview_get_js_enabled(const shelf_webview_t * wv)
{
    return (wv && wv->eng) ? wv->eng->js_enabled : false;
}

void shelf_webview_set_reader_mode(shelf_webview_t * wv, bool enabled)
{
    if (wv && wv->eng) wv->eng->set_reader_mode(enabled);
}

bool shelf_webview_get_reader_mode(const shelf_webview_t * wv)
{
    return (wv && wv->eng) ? wv->eng->reader_mode : false;
}

bool shelf_webview_reader_recommended(const shelf_webview_t * wv)
{
    return (wv && wv->eng) ? wv->eng->reader_recommended : false;
}

void shelf_webview_set_dark_mode(shelf_webview_t * wv, bool dark)
{
    if (wv && wv->eng) wv->eng->set_dark_mode(dark);
}

void shelf_webview_prefetch_favicon(shelf_webview_t * wv, const char * url)
{
    if (!wv || !wv->eng || !url || !url[0]) return;
    wv->eng->queue_favicon_fetch(url, "");
}

bool shelf_webview_load_favicon_bgra(const char * url, uint8_t * out_bgra, int size)
{
    if (!url || !url[0] || !out_bgra || size <= 0 || size > 96) return false;
    std::string host = extract_host_only(url);
    if (host.empty()) return false;
    std::string path = favicon_cache_path_for_host(host);
    if (path.empty() || access(path.c_str(), R_OK) != 0) return false;

    png_image pi;
    std::memset(&pi, 0, sizeof(pi));
    pi.version = PNG_IMAGE_VERSION;
    if (!png_image_begin_read_from_file(&pi, path.c_str())) return false;
    if (pi.width == 0 || pi.height == 0 || pi.width > 256 || pi.height > 256) {
        png_image_free(&pi);
        return false;
    }
    pi.format = PNG_FORMAT_BGRA;
    std::vector<uint8_t> buf(PNG_IMAGE_SIZE(pi));
    if (!png_image_finish_read(&pi, nullptr, buf.data(), 0, nullptr)) {
        png_image_free(&pi);
        return false;
    }
    int sw = (int) pi.width, sh = (int) pi.height;
    if (sw == size && sh == size) {
        std::memcpy(out_bgra, buf.data(), (size_t) size * size * 4u);
        return true;
    }
    for (int y = 0; y < size; ++y) {
        float fy = ((float) y + 0.5f) * (float) sh / (float) size - 0.5f;
        int y0 = std::clamp((int) std::floor(fy), 0, sh - 1);
        int y1 = std::min(sh - 1, y0 + 1);
        float wy = std::clamp(fy - (float) y0, 0.0f, 1.0f);
        for (int x = 0; x < size; ++x) {
            float fx = ((float) x + 0.5f) * (float) sw / (float) size - 0.5f;
            int x0 = std::clamp((int) std::floor(fx), 0, sw - 1);
            int x1 = std::min(sw - 1, x0 + 1);
            float wx = std::clamp(fx - (float) x0, 0.0f, 1.0f);
            const uint8_t * p00 = &buf[((size_t) y0 * sw + x0) * 4u];
            const uint8_t * p10 = &buf[((size_t) y0 * sw + x1) * 4u];
            const uint8_t * p01 = &buf[((size_t) y1 * sw + x0) * 4u];
            const uint8_t * p11 = &buf[((size_t) y1 * sw + x1) * 4u];
            uint8_t * dp = &out_bgra[((size_t) y * size + x) * 4u];
            for (int c = 0; c < 4; ++c) {
                float v0 = p00[c] * (1.0f - wx) + p10[c] * wx;
                float v1 = p01[c] * (1.0f - wx) + p11[c] * wx;
                dp[c] = (uint8_t) std::clamp((int) std::lround(v0 * (1.0f - wy) + v1 * wy), 0, 255);
            }
        }
    }
    return true;
}

void shelf_webview_set_zoom(shelf_webview_t * wv, int pct)
{
    if (!wv || !wv->eng) return;
    pct = std::clamp(pct, 80, 150);
    if (wv->eng->zoom_pct == pct) return;
    wv->eng->zoom_pct = pct;
    if (!wv->eng->raw_html.empty()) wv->eng->build_document_from_raw(false);
}

int shelf_webview_get_zoom(const shelf_webview_t * wv)
{
    return (wv && wv->eng) ? wv->eng->zoom_pct : 100;
}

void shelf_webview_load_url(shelf_webview_t * wv, const char * url)
{
    if (wv && wv->eng && url) wv->eng->load_url(url, true);
}

void shelf_webview_load_html(shelf_webview_t * wv, const char * html, const char * base_url)
{
    if (wv && wv->eng && html) wv->eng->load_html(html, base_url ? base_url : "");
}

void shelf_webview_reload(shelf_webview_t * wv)
{
    if (wv && wv->eng && !wv->eng->cur_url.empty()) wv->eng->load_url(wv->eng->cur_url, false);
}

void shelf_webview_stop(shelf_webview_t * wv)
{
    if (!wv || !wv->eng) return;
    wv->eng->nav_cancel.store(true);
    wv->eng->is_loading.store(false);
    wv->eng->load_progress.store(100);
}

bool shelf_webview_can_back(const shelf_webview_t * wv)
{
    return (wv && wv->eng) && wv->eng->history_idx > 0;
}

bool shelf_webview_can_forward(const shelf_webview_t * wv)
{
    return (wv && wv->eng) && wv->eng->history_idx >= 0 &&
           wv->eng->history_idx + 1 < (int) wv->eng->history.size();
}

void shelf_webview_back(shelf_webview_t * wv)
{
    if (!shelf_webview_can_back(wv)) return;
    wv->eng->history_idx--;
    wv->eng->load_url(wv->eng->history[(size_t) wv->eng->history_idx], false);
}

void shelf_webview_forward(shelf_webview_t * wv)
{
    if (!shelf_webview_can_forward(wv)) return;
    wv->eng->history_idx++;
    wv->eng->load_url(wv->eng->history[(size_t) wv->eng->history_idx], false);
}

bool shelf_webview_poll(shelf_webview_t * wv)
{
    return (wv && wv->eng) ? wv->eng->poll() : false;
}

void shelf_webview_scroll_by(shelf_webview_t * wv, int dx, int dy)
{
    if (!wv || !wv->eng) return;
    int ox = wv->eng->scroll_x, oy = wv->eng->scroll_y;
    wv->eng->scroll_x += dx;
    wv->eng->scroll_y += dy;
    wv->eng->clamp_scroll();
    if (wv->eng->scroll_x != ox || wv->eng->scroll_y != oy) wv->eng->render_now();
}

void shelf_webview_scroll_to(shelf_webview_t * wv, int x, int y)
{
    if (!wv || !wv->eng) return;
    wv->eng->scroll_x = x;
    wv->eng->scroll_y = y;
    wv->eng->clamp_scroll();
    wv->eng->render_now();
}

void shelf_webview_get_scroll(const shelf_webview_t * wv,
                              int * x, int * y, int * content_w, int * content_h)
{
    if (!wv || !wv->eng) return;
    if (x) *x = wv->eng->scroll_x;
    if (y) *y = wv->eng->scroll_y;
    if (content_w) *content_w = wv->eng->content_w;
    if (content_h) *content_h = wv->eng->content_h;
}

bool shelf_webview_click(shelf_webview_t * wv, int view_x, int view_y)
{
    return (wv && wv->eng) ? wv->eng->handle_click(view_x, view_y) : false;
}

void shelf_webview_set_input_value(shelf_webview_t * wv, const char * text, bool submit)
{
    if (wv && wv->eng) wv->eng->set_input_value(text, submit);
}

bool shelf_webview_eval_js(shelf_webview_t * wv, const char * code,
                           char * out_buf, size_t out_sz)
{
    if (!wv || !wv->eng || !code) return false;
    std::string out;
    bool ok = wv->eng->eval_js_internal(code, "<eval>", &out);
    wv->eng->commit_dom_if_dirty();
    if (out_buf && out_sz > 0) std::snprintf(out_buf, out_sz, "%s", out.c_str());
    return ok;
}

const uint16_t * shelf_webview_framebuffer(const shelf_webview_t * wv)
{
    return (wv && wv->eng) ? wv->eng->rast.fb.data() : nullptr;
}

void shelf_webview_render_now(shelf_webview_t * wv)
{
    if (wv && wv->eng) wv->eng->render_now();
}

const char * shelf_webview_get_url(const shelf_webview_t * wv)
{
    return (wv && wv->eng) ? wv->eng->cur_url.c_str() : "";
}

const char * shelf_webview_get_title(const shelf_webview_t * wv)
{
    return (wv && wv->eng) ? wv->eng->cur_title.c_str() : "";
}

bool shelf_webview_is_loading(const shelf_webview_t * wv)
{
    return (wv && wv->eng) ? wv->eng->is_loading.load() : false;
}

int shelf_webview_get_progress(const shelf_webview_t * wv)
{
    return (wv && wv->eng) ? wv->eng->load_progress.load() : 0;
}

const char * shelf_webview_get_status(const shelf_webview_t * wv)
{
    return (wv && wv->eng) ? wv->eng->status_text.c_str() : "";
}

size_t shelf_webview_get_image_cache_bytes(const shelf_webview_t * wv)
{
    return (wv && wv->eng) ? wv->eng->img_cache_bytes : 0;
}

} // extern "C"
