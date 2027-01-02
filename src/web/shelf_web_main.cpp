#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif
#include "shelf_webview.h"
#include "shelf_web_art.h"

extern "C" {
#include "shelf.h"
#include "shelf_audio.h"
#include "shelf_audioc.h"
#include "shelf_i18n.h"
#include "shelf_ime.h"
#include "shelf_icon.h"
#include "shelf_keys.h"
#include "shelf_light.h"
#include "shelf_ui_config.h"
#include "shelf_vol_hud.h"
#ifndef HOST_PREVIEW
#include "src/drivers/display/fb/lv_linux_fbdev.h"
#include "src/drivers/evdev/lv_evdev.h"
#endif
}

#include <ctype.h>
#include <errno.h>
#include <fcntl.h>
#include <math.h>
#include <signal.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#include <algorithm>
#include <fstream>
#include <memory>
#include <sstream>
#include <string>
#include <vector>

/* ---------------- Globals expected by shelf_ime.c & shelf_icon.c ---------------- */

extern "C" {
lv_font_t * g_font_12;
lv_font_t * g_font_14;
lv_font_t * g_font_18;
lv_font_t * g_font_24;
lv_font_t * g_font_30;
lv_font_t * g_font_40;
lv_font_t * g_font_48;
lv_font_t * g_font_72;
shelf_app_t g_apps[SHELF_MAX_APPS];
int g_app_count;

void shelf_ui_raise_home_bar(void) { }
}

static void show_toast(const char * text, uint32_t ms);
extern "C" void shelf_ui_toast(const char * text, uint32_t ms)
{
    show_toast(text, ms);
}

/* ---------------- Layout & Dynamic Theme ---------------- */

#define TOP_BAR_H    76
#define BOT_BAR_H    52
#define VIEW_Y       TOP_BAR_H
#define VIEW_W       SHELF_WEB_VIEW_W
#define VIEW_H       SHELF_WEB_VIEW_H /* 800 - 76 - 52 = 672 */
#define START_H      (SHELF_H - BOT_BAR_H) /* 748 */

struct web_theme_t {
    uint32_t bg;
    uint32_t bar_bg;
    uint32_t card_bg;
    uint32_t field_bg;
    uint32_t tonal;
    uint32_t primary;
    uint32_t on_primary;
    uint32_t indigo;
    uint32_t ink;
    uint32_t muted;
    uint32_t border;
    uint32_t danger_bg;
    uint32_t danger_ink;
    uint32_t toast_bg;
    uint32_t toast_ink;
};

static bool g_dark = false;
static web_theme_t g_th;

static void init_theme(bool dark)
{
    g_dark = dark;
    if (dark) {
        g_th.bg         = 0x111015;
        g_th.bar_bg     = 0x18171E;
        g_th.card_bg    = 0x1E1C26;
        g_th.field_bg   = 0x262430;
        g_th.tonal      = 0x2E2940;
        g_th.primary    = 0xD0BCFF;
        g_th.on_primary = 0x21005D;
        g_th.indigo     = 0xEADDFF;
        g_th.ink        = 0xEAE6F2;
        g_th.muted      = 0x9E98AD;
        g_th.border     = 0x2E2B3A;
        g_th.danger_bg  = 0x3B1D24;
        g_th.danger_ink = 0xF2B8B5;
        g_th.toast_bg   = 0xEAE6F2;
        g_th.toast_ink  = 0x1C1B1F;
    } else {
        g_th.bg         = 0xF7F5FA;
        g_th.bar_bg     = 0xF5F1FA;
        g_th.card_bg    = 0xFFFFFF;
        g_th.field_bg   = 0xFFFFFF;
        g_th.tonal      = 0xE8DEF8;
        g_th.primary    = 0x6750A4;
        g_th.on_primary = 0xFFFFFF;
        g_th.indigo     = 0x4F378B;
        g_th.ink        = 0x1C1B1F;
        g_th.muted      = 0x6E6A75;
        g_th.border     = 0xE4DDF0;
        g_th.danger_bg  = 0xF6E6EA;
        g_th.danger_ink = 0xB3261E;
        g_th.toast_bg   = 0x313033;
        g_th.toast_ink  = 0xF4EFF4;
    }
}

static int64_t now_ms(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (int64_t) ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}

static uint32_t lv_tick_cb(void)
{
    return (uint32_t) now_ms();
}

static const char * shelf_root_str(void)
{
    const char * r = getenv("SHELF_ROOT");
    if (r && r[0]) return r;
    if (access("/opt/shelf/assets/fonts/ui.ttf", R_OK) == 0) return "/opt/shelf";
    if (access("./assets/fonts/ui.ttf", R_OK) == 0) return ".";
    return "/opt/shelf";
}

static void shelf_path_local(char * out, size_t sz, const char * rel)
{
    snprintf(out, sz, "%s%s", shelf_root_str(), rel);
}

static void ensure_web_data_dir(void)
{
    char p[512];
    shelf_path_local(p, sizeof(p), "/data");
    mkdir(p, 0755);
    shelf_path_local(p, sizeof(p), "/data/web");
    mkdir(p, 0755);
    shelf_path_local(p, sizeof(p), "/data/web/favicons");
    mkdir(p, 0755);
}

typedef struct {
    const void * data;
    size_t size;
} mmap_font_buf_t;

static mmap_font_buf_t g_ui_ttf_buf;
static mmap_font_buf_t g_cjk_ttf_buf;

static void load_ttf_once(const char * rel, mmap_font_buf_t * dst)
{
    if (dst->data) return;
    char p[512];
    shelf_path_local(p, sizeof(p), rel);
    int fd = open(p, O_RDONLY);
    if (fd < 0) return;
    struct stat st;
    if (fstat(fd, &st) == 0 && st.st_size > 0) {
        void * m = mmap(NULL, (size_t) st.st_size, PROT_READ, MAP_PRIVATE, fd, 0);
        if (m != MAP_FAILED) {
            dst->data = m;
            dst->size = (size_t) st.st_size;
        }
    }
    close(fd);
}

static lv_font_t * load_lv_font(int px)
{
    load_ttf_once("/assets/fonts/ui.ttf", &g_ui_ttf_buf);
    load_ttf_once("/assets/fonts/cjk.ttf", &g_cjk_ttf_buf);
    lv_font_t * f1 = g_ui_ttf_buf.data ? lv_tiny_ttf_create_data(g_ui_ttf_buf.data, g_ui_ttf_buf.size, px) : NULL;
    lv_font_t * f2 = g_cjk_ttf_buf.data ? lv_tiny_ttf_create_data(g_cjk_ttf_buf.data, g_cjk_ttf_buf.size, px) : NULL;
    if (f1 && f2) {
        f1->fallback = f2;
        return f1;
    }
    if (f1) return f1;
    if (f2) return f2;
    return (lv_font_t *) &lv_font_montserrat_14;
}

static bool is_zh_lang(void)
{
    const char * l = shelf_ui_lang();
    return (!l || !l[0] || strncmp(l, "zh", 2) == 0);
}

/* ---------------- Search Engines ---------------- */

struct search_engine_t {
    const char * id;
    const char * name_key;
    const char * query_fmt;
    const lv_image_dsc_t * icon;
};

static const search_engine_t g_engines[] = {
    { "bing",  "必应",       "https://cn.bing.com/search?q=%s",                    &k_web_eng_bing_dsc  },
    { "ddg",   "DuckDuckGo", "https://lite.duckduckgo.com/lite/?q=%s",             &k_web_eng_ddg_dsc   },
    { "wiki",  "维基百科",   "https://zh.m.wikipedia.org/w/index.php?search=%s",   &k_web_eng_wiki_dsc  },
    { "baidu", "百度",       "https://m.baidu.com/s?word=%s",                      &k_web_eng_baidu_dsc },
};
static constexpr int kEngineCount = (int)(sizeof(g_engines) / sizeof(g_engines[0]));
static int g_engine_idx = 0;

static void load_web_config(void)
{
    g_engine_idx = is_zh_lang() ? 0 : 1;
    char p[512];
    shelf_path_local(p, sizeof(p), "/data/web/config.kv");
    std::ifstream ifs(p);
    if (!ifs) return;
    std::string line;
    while (std::getline(ifs, line)) {
        if (line.rfind("engine=", 0) == 0) {
            std::string val = line.substr(7);
            while (!val.empty() && (val.back() == '\r' || val.back() == '\n' || val.back() == ' '))
                val.pop_back();
            for (int i = 0; i < kEngineCount; ++i) {
                if (val == g_engines[i].id) { g_engine_idx = i; break; }
            }
        }
    }
}

static void save_web_config(void)
{
    ensure_web_data_dir();
    char p[512];
    shelf_path_local(p, sizeof(p), "/data/web/config.kv");
    std::ofstream ofs(p, std::ios::trunc);
    if (!ofs) return;
    ofs << "engine=" << g_engines[g_engine_idx].id << "\n";
}

/* ---------------- Bookmarks & Pinned Quick Access ---------------- */

struct bookmark_item_t {
    std::string folder; /* "" = Favorites, "__demos__" = Demos */
    std::string title;
    std::string url;
};

struct pin_item_t {
    std::string title;
    std::string url;
};

static std::vector<bookmark_item_t> g_bookmarks;
static std::vector<pin_item_t> g_pins;

static std::string sanitize_tsv(const std::string & s)
{
    std::string o;
    o.reserve(s.size());
    for (char c : s) {
        if (c == '\t' || c == '\r' || c == '\n') o.push_back(' ');
        else o.push_back(c);
    }
    return o;
}

static std::string extract_display_host(const std::string & url)
{
    if (url.rfind("shelf:", 0) == 0) return url;
    size_t p = url.find("://");
    size_t s = (p == std::string::npos) ? 0 : p + 3;
    size_t e = url.find_first_of("/?#", s);
    std::string h = (e == std::string::npos) ? url.substr(s) : url.substr(s, e - s);
    if (h.rfind("www.", 0) == 0 && h.size() > 4) h = h.substr(4);
    return h.empty() ? url : h;
}

static void save_bookmarks(void)
{
    ensure_web_data_dir();
    char p[512];
    shelf_path_local(p, sizeof(p), "/data/web/bookmarks.tsv");
    std::ofstream ofs(p, std::ios::trunc);
    if (!ofs) return;
    for (const auto & b : g_bookmarks) {
        ofs << sanitize_tsv(b.folder) << "\t"
            << sanitize_tsv(b.title) << "\t"
            << sanitize_tsv(b.url) << "\n";
    }
}

static void load_bookmarks(void)
{
    g_bookmarks.clear();
    char p[512];
    shelf_path_local(p, sizeof(p), "/data/web/bookmarks.tsv");
    std::ifstream ifs(p);
    if (!ifs) {
        /* First run: seed the "Demos" folder cleanly */
        g_bookmarks.push_back({ "__demos__", "阅读模式测试", "shelf:readerdemo" });
        g_bookmarks.push_back({ "__demos__", "JS 轻应用",    "shelf:jsdemo"     });
        save_bookmarks();
        return;
    }
    std::string line;
    while (std::getline(ifs, line)) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        if (line.empty()) continue;
        size_t t1 = line.find('\t');
        if (t1 == std::string::npos) continue;
        size_t t2 = line.find('\t', t1 + 1);
        if (t2 == std::string::npos) continue;
        bookmark_item_t b;
        b.folder = line.substr(0, t1);
        b.title  = line.substr(t1 + 1, t2 - t1 - 1);
        b.url    = line.substr(t2 + 1);
        if (!b.url.empty()) g_bookmarks.push_back(std::move(b));
    }
}

static int find_bookmark_by_url(const char * url)
{
    if (!url || !url[0]) return -1;
    for (int i = 0; i < (int) g_bookmarks.size(); ++i) {
        if (g_bookmarks[i].url == url) return i;
    }
    return -1;
}

static void save_pins(void)
{
    ensure_web_data_dir();
    char p[512];
    shelf_path_local(p, sizeof(p), "/data/web/pins_v2.tsv");
    std::ofstream ofs(p, std::ios::trunc);
    if (!ofs) return;
    for (const auto & pin : g_pins) {
        ofs << sanitize_tsv(pin.title) << "\t" << sanitize_tsv(pin.url) << "\n";
    }
}

static void load_pins(void)
{
    g_pins.clear();
    char p[512];
    shelf_path_local(p, sizeof(p), "/data/web/pins_v2.tsv");
    std::ifstream ifs(p);
    if (!ifs) {
        /* Curated 11 LiteHTML-verified sites (+1 Add tile = symmetrical 4x3 grid) */
        bool zh = is_zh_lang();
        g_pins.push_back({ "维基百科",    zh ? "https://zh.m.wikipedia.org/" : "https://en.m.wikipedia.org/" });
        g_pins.push_back({ "GitHub",      "https://github.com/VangerXiao/AriaOS" });
        g_pins.push_back({ "少数派",      "https://sspai.com/" });
        g_pins.push_back({ "IT之家",      "https://m.ithome.com/" });
        g_pins.push_back({ "V2EX",        "https://www.v2ex.com/" });
        g_pins.push_back({ "Solidot",     "https://www.solidot.org/" });
        g_pins.push_back({ "Hacker News", "https://news.ycombinator.com/" });
        g_pins.push_back({ "68k News",    "http://68k.news/" });
        g_pins.push_back({ "MusicBrainz", "https://musicbrainz.org/" });
        g_pins.push_back({ "NPR Text",    "https://text.npr.org/" });
        g_pins.push_back({ "Lobsters",    "https://lobste.rs/" });
        save_pins();
        return;
    }
    std::string line;
    while (std::getline(ifs, line)) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        if (line.empty()) continue;
        size_t t1 = line.find('\t');
        if (t1 == std::string::npos) continue;
        pin_item_t pi;
        pi.title = line.substr(0, t1);
        pi.url   = line.substr(t1 + 1);
        if (!pi.url.empty()) g_pins.push_back(std::move(pi));
    }
}

static int find_pin_by_url(const char * url)
{
    if (!url || !url[0]) return -1;
    for (int i = 0; i < (int) g_pins.size(); ++i) {
        if (g_pins[i].url == url) return i;
    }
    return -1;
}

/* ---------------- Favicon & Site Icon Resolver ---------------- */

struct fav_img_slot {
    lv_image_dsc_t dsc;
    std::vector<uint8_t> bgra;
};

static std::vector<std::unique_ptr<fav_img_slot>> g_start_fav_slots;
static std::vector<std::unique_ptr<fav_img_slot>> g_bm_fav_slots;

static const lv_image_dsc_t * match_builtin_site_icon(const std::string & url)
{
    std::string u = url;
    for (char & c : u) c = (char) tolower((unsigned char) c);
    if (u.find("wikipedia.org") != std::string::npos) return &k_web_site_wiki_dsc;
    if (u.find("github.com") != std::string::npos)    return &k_web_site_github_dsc;
    if (u.find("sspai.com") != std::string::npos)     return &k_web_site_sspai_dsc;
    if (u.find("ithome.com") != std::string::npos)    return &k_web_site_ithome_dsc;
    if (u.find("v2ex.com") != std::string::npos)      return &k_web_site_v2ex_dsc;
    if (u.find("solidot.org") != std::string::npos)   return &k_web_site_solidot_dsc;
    if (u.find("ycombinator.com") != std::string::npos) return &k_web_site_hn_dsc;
    if (u.find("68k.news") != std::string::npos)      return &k_web_site_n68k_dsc;
    if (u.find("musicbrainz.org") != std::string::npos) return &k_web_site_mb_dsc;
    if (u.find("npr.org") != std::string::npos)       return &k_web_site_npr_dsc;
    if (u.find("lobste.rs") != std::string::npos)     return &k_web_site_lobsters_dsc;
    if (u.find("bing.com") != std::string::npos)      return &k_web_eng_bing_dsc;
    if (u.find("duckduckgo.com") != std::string::npos) return &k_web_eng_ddg_dsc;
    if (u.find("baidu.com") != std::string::npos)     return &k_web_eng_baidu_dsc;
    return nullptr;
}

static uint32_t fallback_badge_color(const std::string & key)
{
    static const uint32_t kPal[] = {
        0x6750A4, 0x3D6BB3, 0x008373, 0xC25B43,
        0x8A4F9E, 0x4E8799, 0xB86B2B, 0x4F6D9A,
    };
    uint32_t h = 2166136261u;
    for (unsigned char c : key) { h ^= c; h *= 16777619u; }
    return kPal[h % (sizeof(kPal) / sizeof(kPal[0]))];
}

static std::string first_glyph_str(const std::string & title, const std::string & url)
{
    const std::string & s = !title.empty() ? title : extract_display_host(url);
    if (s.empty()) return "W";
    unsigned char c = (unsigned char) s[0];
    if (c < 0x80) {
        char buf[2] = { (char) toupper(c), '\0' };
        return buf;
    }
    size_t len = 1;
    if ((c & 0xE0) == 0xC0) len = 2;
    else if ((c & 0xF0) == 0xE0) len = 3;
    else if ((c & 0xF8) == 0xF0) len = 4;
    if (len > s.size()) len = s.size();
    return s.substr(0, len);
}

/* Creates a crisp site icon widget (size x size) inside parent:
 * 1. Real cached disk favicon PNG (preferred!)
 * 2. Pre-baked curated site art
 * 3. Harmonious rounded monogram badge fallback */
static void attach_site_icon(lv_obj_t * box, int sz, int radius,
                             const std::string & title, const std::string & url,
                             std::vector<std::unique_ptr<fav_img_slot>> & slot_pool)
{
    lv_obj_set_style_radius(box, radius, 0);
    lv_obj_set_style_clip_corner(box, true, 0);

    /* 1. Try cached real website favicon from /data/web/favicons/ */
    auto slot = std::make_unique<fav_img_slot>();
    slot->bgra.resize((size_t) sz * sz * 4u);
    if (shelf_webview_load_favicon_bgra(url.c_str(), slot->bgra.data(), sz)) {
        memset(&slot->dsc, 0, sizeof(slot->dsc));
        slot->dsc.header.magic = LV_IMAGE_HEADER_MAGIC;
        slot->dsc.header.cf = LV_COLOR_FORMAT_ARGB8888;
        slot->dsc.header.w = (uint32_t) sz;
        slot->dsc.header.h = (uint32_t) sz;
        slot->dsc.header.stride = (uint32_t)(sz * 4);
        slot->dsc.data_size = (uint32_t) slot->bgra.size();
        slot->dsc.data = slot->bgra.data();

        lv_obj_set_style_bg_color(box, lv_color_hex(g_dark ? 0x2A2834 : 0xFFFFFF), 0);
        lv_obj_set_style_bg_opa(box, LV_OPA_COVER, 0);

        lv_obj_t * im = lv_image_create(box);
        lv_obj_remove_style_all(im);
        lv_image_set_src(im, &slot->dsc);
        lv_obj_set_size(im, sz, sz);
        lv_obj_center(im);
        lv_obj_clear_flag(im, LV_OBJ_FLAG_CLICKABLE);
        slot_pool.push_back(std::move(slot));
        return;
    }

    /* 2. Built-in pre-baked crisp icon (48x48 or 28x28) */
    const lv_image_dsc_t * builtin = match_builtin_site_icon(url);
    if (builtin) {
        lv_obj_set_style_bg_opa(box, LV_OPA_TRANSP, 0);
        lv_obj_t * im = lv_image_create(box);
        lv_obj_remove_style_all(im);
        lv_image_set_src(im, builtin);
        if ((int) builtin->header.w != sz) {
            lv_image_set_scale(im, (uint32_t)(sz * 256 / (int) builtin->header.w));
        }
        lv_obj_center(im);
        lv_obj_clear_flag(im, LV_OBJ_FLAG_CLICKABLE);
        return;
    }

    /* 3. Special icon for built-in Demos */
    if (url == "shelf:readerdemo") {
        lv_obj_set_style_bg_color(box, lv_color_hex(0x8C4A7E), 0);
        lv_obj_set_style_bg_opa(box, LV_OPA_COVER, 0);
        lv_obj_t * im = lv_image_create(box);
        lv_obj_remove_style_all(im);
        lv_image_set_src(im, &k_web_ic_reader_dsc);
        lv_obj_set_style_image_recolor(im, lv_color_hex(0xFFFFFF), 0);
        lv_obj_set_style_image_recolor_opa(im, LV_OPA_COVER, 0);
        lv_obj_center(im);
        lv_obj_clear_flag(im, LV_OBJ_FLAG_CLICKABLE);
        return;
    }

    /* 4. Monogram badge fallback */
    lv_obj_set_style_bg_color(box, lv_color_hex(fallback_badge_color(url)), 0);
    lv_obj_set_style_bg_opa(box, LV_OPA_COVER, 0);
    lv_obj_t * lbl = lv_label_create(box);
    std::string glyph = (url == "shelf:jsdemo") ? "JS" : first_glyph_str(title, url);
    lv_label_set_text(lbl, glyph.c_str());
    lv_obj_set_style_text_font(lbl, (sz >= 44) ? g_font_18 : g_font_14, 0);
    lv_obj_set_style_text_color(lbl, lv_color_hex(0xFFFFFF), 0);
    lv_obj_center(lbl);
}

/* ---------------- App State & Widgets ---------------- */

static shelf_webview_t * g_wv = NULL;
static bool g_quit_req = false;
static bool g_show_start = true;
static bool g_menu_open = false;
static bool g_bm_open = false;
static bool g_eng_open = false;
static bool g_add_open = false;
static bool g_fav_dirty = false;
static int g_bm_tab = 0; /* 0=All, 1=Favorites, 2=Demos */

static lv_obj_t * g_top_bar = NULL;
static lv_obj_t * g_url_ta = NULL;
static lv_obj_t * g_reader_pill = NULL;
static lv_obj_t * g_reader_ic = NULL;
static lv_obj_t * g_reload_btn = NULL;
static lv_obj_t * g_reload_ic = NULL;
static lv_obj_t * g_prog_bar = NULL;

static lv_obj_t * g_view_img = NULL;
static lv_image_dsc_t g_view_dsc;

static lv_obj_t * g_start_layer = NULL;
static lv_obj_t * g_start_ta = NULL;
static lv_obj_t * g_start_eng_ic = NULL;
static lv_obj_t * g_start_grid_wrap = NULL;
static lv_obj_t * g_eng_layer = NULL;

static lv_obj_t * g_bm_layer = NULL;
static lv_obj_t * g_bm_content = NULL;

static lv_obj_t * g_add_layer = NULL;
static lv_obj_t * g_add_url_ta = NULL;
static lv_obj_t * g_add_title_ta = NULL;

static lv_obj_t * g_menu_layer = NULL;
static lv_obj_t * g_menu_mem_lbl = NULL;
static lv_obj_t * g_menu_reader_sw = NULL;
static lv_obj_t * g_menu_js_sw = NULL;
static lv_obj_t * g_zoom_pills[4];

static lv_obj_t * g_bot_bar = NULL;
static lv_obj_t * g_btn_back = NULL;
static lv_obj_t * g_btn_fwd = NULL;
static lv_obj_t * g_btn_bm = NULL;
static lv_obj_t * g_btn_bm_ic = NULL;

static lv_obj_t * g_input_bar = NULL;
static lv_obj_t * g_input_ta = NULL;
static lv_obj_t * g_toast_box = NULL;
static lv_obj_t * g_toast_lbl = NULL;
static int64_t g_toast_hide_at = 0;

/* Touch scrolling & inertia */
static bool g_touch_down = false;
static bool g_touch_dragged = false;
static int g_touch_start_x = 0, g_touch_start_y = 0;
static int g_touch_last_x = 0, g_touch_last_y = 0;
static float g_vel_x = 0.0f, g_vel_y = 0.0f;
static int64_t g_last_touch_ms = 0;
static float g_prog_vis = 0.0f;

static lv_obj_t * ui_box(lv_obj_t * parent, int x, int y, int w, int h)
{
    lv_obj_t * o = lv_obj_create(parent);
    lv_obj_remove_style_all(o);
    lv_obj_set_pos(o, x, y);
    lv_obj_set_size(o, w, h);
    lv_obj_clear_flag(o, LV_OBJ_FLAG_SCROLLABLE);
    return o;
}

static void show_toast(const char * text, uint32_t ms)
{
    if (!g_toast_box || !g_toast_lbl || !text) return;
    lv_label_set_text(g_toast_lbl, text);
    lv_obj_clear_flag(g_toast_box, LV_OBJ_FLAG_HIDDEN);
    lv_obj_move_foreground(g_toast_box);
    g_toast_hide_at = now_ms() + (int64_t)(ms > 0 ? ms : 2000);
}

static void show_menu_sheet(bool show);
static void show_bm_sheet(bool show);
static void show_eng_picker(bool show);
static void show_add_dialog(bool show);
static void show_start_page(bool show);
static void rebuild_start_grid(void);
static void rebuild_bm_sheet(void);
static void update_chrome_ui(void);

/* ---------------- Built-in Demo HTML Pages (Moved into Bookmarks -> Demos) ---------------- */

static void open_js_demo_page(void)
{
    static const char * kJsDemoHtml = R"HTML(<!DOCTYPE html>
<html>
<head>
<meta charset="utf-8">
<title>QuickJS Light App · Aria Web</title>
<style>
  body { margin: 0; padding: 16px; background: #FAF8FF; color: #1D1B20; font-size: 15px; }
  .hero { background: #6750A4; color: #FFFFFF; padding: 18px; border-radius: 20px; margin-bottom: 14px; }
  .hero h1 { margin: 0 0 6px 0; font-size: 21px; }
  .hero p { margin: 0; font-size: 13px; color: #EADDFF; }
  .row { display: flex; flex-direction: row; justify-content: space-between; margin-bottom: 12px; }
  .stat { width: 47%; background: #FFFFFF; border: 1px solid #E4DDF0; border-radius: 16px; padding: 12px; }
  .stat .num { font-size: 24px; font-weight: bold; color: #6750A4; margin-bottom: 2px; }
  .stat .cap { font-size: 12px; color: #625B71; }
  .card { background: #FFFFFF; border: 1px solid #E4DDF0; border-radius: 18px; padding: 16px; margin-bottom: 14px; }
  .card h2 { margin: 0 0 8px 0; font-size: 17px; color: #21005D; }
  .btn-row { display: flex; flex-direction: row; margin-top: 10px; }
  .btn { display: inline-block; background: #6750A4; color: #FFFFFF; padding: 10px 18px;
         border-radius: 18px; font-size: 14px; font-weight: bold; margin-right: 10px; }
  .btn-tonal { display: inline-block; background: #EADDFF; color: #21005D; padding: 10px 16px;
               border-radius: 18px; font-size: 14px; font-weight: bold; }
  .pill { display: inline-block; background: #E8DEF8; color: #4F378B; padding: 3px 10px;
          border-radius: 10px; font-size: 12px; margin-right: 6px; margin-bottom: 6px; }
  #log { background: #F3EDF7; border-radius: 12px; padding: 10px 12px; font-size: 13px;
         color: #49454F; margin-top: 10px; line-height: 1.5; }
</style>
</head>
<body>
  <div class="hero">
    <h1>Aria Web · QuickJS Sandbox</h1>
    <p id="env">Detecting runtime...</p>
  </div>
  <div class="row">
    <div class="stat">
      <div class="num" id="cnt">0</div>
      <div class="cap">Counter (localStorage)</div>
    </div>
    <div class="stat">
      <div class="num" id="mem">--</div>
      <div class="cap">Image Cache (KB)</div>
    </div>
  </div>
  <div class="card">
    <h2>QuickJS DOM &amp; Native Bridge</h2>
    <div>
      <span class="pill">CSS3 Flexbox</span>
      <span class="pill">border-radius</span>
      <span class="pill">ES2023</span>
      <span class="pill">shelf.*</span>
    </div>
    <div class="btn-row">
      <span class="btn" id="btnAdd">+1 Count</span>
      <span class="btn-tonal" id="btnToast">Native Toast</span>
    </div>
    <div id="log">Ready...</div>
  </div>
<script>
  document.getElementById('env').textContent = shelf.version + '  ' + shelf.platform;
  document.getElementById('mem').textContent = String(shelf.getMemoryKB());
  var saved = parseInt(localStorage.getItem('demo_count') || '0', 10);
  if (isNaN(saved)) saved = 0;
  var cntEl = document.getElementById('cnt');
  var logEl = document.getElementById('log');
  cntEl.textContent = String(saved);
  document.getElementById('btnAdd').addEventListener('click', function() {
    saved += 1;
    cntEl.textContent = String(saved);
    localStorage.setItem('demo_count', String(saved));
    logEl.textContent = 'Clicked! count = ' + saved;
  });
  document.getElementById('btnToast').addEventListener('click', function() {
    shelf.toast('Hello from QuickJS!');
    logEl.textContent = 'Called window.shelf.toast()';
  });
</script>
</body>
</html>)HTML";

    show_bm_sheet(false);
    show_menu_sheet(false);
    show_start_page(false);
    shelf_webview_set_reader_mode(g_wv, false);
    shelf_webview_load_html(g_wv, kJsDemoHtml, "shelf:jsdemo");
    update_chrome_ui();
}

static void open_reader_demo_page(void)
{
    static const char * kReaderDemoHtml = R"HTML(<!DOCTYPE html>
<html>
<head>
<meta charset="utf-8">
<title>在 64MB 内存的 HiBy R1 上构建轻量级 Web 容器</title>
<style>
  body { margin: 0; padding: 0; background: #EFEFEF; color: #222; font-size: 14px; }
  .navbar { background: #1A1A2E; color: #FFF; padding: 10px 12px; font-size: 12px; }
  .navbar a { color: #FFD369; margin-right: 10px; text-decoration: none; }
  .ad-banner { background: #FFEBEE; border: 2px solid #E53935; color: #B71C1C;
               padding: 12px; margin: 10px; font-size: 13px; text-align: center; font-weight: bold; }
  .sidebar { background: #FFF8E1; border: 1px solid #FFE082; padding: 10px; margin: 10px; font-size: 12px; }
  article { background: #FFFFFF; margin: 10px; padding: 16px; border: 1px solid #DDD; line-height: 1.65; }
  article h1 { font-size: 20px; margin: 0 0 10px 0; }
  article h2 { font-size: 17px; margin: 16px 0 8px 0; color: #333; }
  article p { margin: 0 0 10px 0; }
  blockquote { background: #F5F5F5; border-left: 3px solid #999; padding: 8px 12px; margin: 10px 0; }
  footer { background: #263238; color: #B0BEC5; padding: 14px; font-size: 12px; margin-top: 12px; }
</style>
</head>
<body>
  <nav class="navbar">
    <a href="#">首页</a> <a href="#">数码评测</a> <a href="#">音频硬件</a> <a href="#">固件开发</a>
  </nav>
  <div class="ad-banner">【推广广告】限时秒杀！横幅占位区 · 点击顶部阅读图标一键净化</div>
  <aside class="sidebar">
    <b>推荐栏：</b> 1. 推广链接一  2. 推广链接二  3. 猜你喜欢
  </aside>
  <article class="post-content">
    <h1>在 64MB 内存的 HiBy R1 上构建轻量级 Web 容器</h1>
    <p>对于搭载君正 X1600E 处理器与 64MB 内存的便携 HiFi 播放器而言，传统基于 Chromium 或 WebKit 的完整浏览器内核动辄消耗数百兆内存，几乎不可能稳定运行。</p>
    <h2>为什么选择 LiteHTML + QuickJS？</h2>
    <p>通过将轻量级 C++17 排版引擎 LiteHTML 与仅数百 KB 大小的 QuickJS 脚本引擎组合，我们可以在十几兆内存预算内实现现代 Flexbox 卡片排版、圆角边框与受控的 JavaScript 交互。</p>
    <blockquote>端侧本地阅读模式完全无需云端中转服务器：它使用 Gumbo HTML5 解析器直接对 DOM 树进行正文文本密度打分，剔除导航栏、侧边栏与广告横幅，并以纯净排版重新渲染正文，并自动跟随系统深色模式。</blockquote>
    <h2>Aria Web 的轻量化设计</h2>
    <ul>
      <li>所有解码图片按 480px 屏幕宽度等比缩放，总缓存严格限制在 6 MB 以内。</li>
      <li>QuickJS 沙箱具备 6 MB 堆上限与 400 ms 超时中断保护，杜绝页面脚本卡死系统。</li>
      <li>独立子进程架构确保退出即 100% 释放内存，且后台无损音乐播放全程不中断。</li>
    </ul>
  </article>
  <footer>Copyright 2026 示例门户网站</footer>
</body>
</html>)HTML";

    show_bm_sheet(false);
    show_menu_sheet(false);
    show_start_page(false);
    shelf_webview_set_reader_mode(g_wv, false);
    shelf_webview_load_html(g_wv, kReaderDemoHtml, "shelf:readerdemo");
    update_chrome_ui();
}

/* ---------------- Navigation Helpers ---------------- */

static bool looks_like_url(const char * s)
{
    if (!s || !s[0]) return false;
    if (strncmp(s, "http://", 7) == 0 || strncmp(s, "https://", 8) == 0 ||
        strncmp(s, "file://", 7) == 0 || strncmp(s, "shelf:", 6) == 0) {
        return true;
    }
    if (strchr(s, ' ')) return false;
    const char * dot = strchr(s, '.');
    return dot && dot > s && dot[1] != '\0';
}

static std::string normalize_url_input(const char * raw)
{
    if (!raw) return {};
    while (*raw && isspace((unsigned char) *raw)) raw++;
    std::string s(raw);
    while (!s.empty() && isspace((unsigned char) s.back())) s.pop_back();
    if (s.empty()) return {};
    if (s.rfind("http://", 0) == 0 || s.rfind("https://", 0) == 0 ||
        s.rfind("file://", 0) == 0 || s.rfind("shelf:", 0) == 0) {
        return s;
    }
    return "https://" + s;
}

static void navigate_input_string(const char * raw)
{
    if (!raw) return;
    while (*raw && isspace((unsigned char) *raw)) raw++;
    if (!*raw) return;

    if (strcmp(raw, "shelf:jsdemo") == 0) { open_js_demo_page(); return; }
    if (strcmp(raw, "shelf:readerdemo") == 0) { open_reader_demo_page(); return; }

    char url[1024];
    if (looks_like_url(raw)) {
        std::string u = normalize_url_input(raw);
        snprintf(url, sizeof(url), "%s", u.c_str());
    } else {
        char enc[512];
        size_t o = 0;
        static const char hex[] = "0123456789ABCDEF";
        for (const unsigned char * p = (const unsigned char *) raw; *p && o + 4 < sizeof(enc); ++p) {
            if (isalnum(*p) || *p == '-' || *p == '_' || *p == '.') enc[o++] = (char) *p;
            else if (*p == ' ') enc[o++] = '+';
            else {
                enc[o++] = '%';
                enc[o++] = hex[*p >> 4];
                enc[o++] = hex[*p & 0x0F];
            }
        }
        enc[o] = '\0';
        const char * lang = shelf_ui_lang();
        if (g_engine_idx == 0) {
            /* Bing: honor active AriaOS language (cn.bing.com supports setlang + ensearch=1
             * so international searches work cleanly even on Mainland China networks!) */
            if (!lang || !lang[0] || strncmp(lang, "zh-CN", 5) == 0) {
                snprintf(url, sizeof(url), "https://cn.bing.com/search?q=%s", enc);
            } else if (strncmp(lang, "zh-TW", 5) == 0) {
                snprintf(url, sizeof(url), "https://cn.bing.com/search?q=%s&setlang=zh-Hant", enc);
            } else {
                snprintf(url, sizeof(url), "https://cn.bing.com/search?q=%s&ensearch=1&setlang=%s", enc, lang);
            }
        } else if (g_engine_idx == 2 && !is_zh_lang()) {
            snprintf(url, sizeof(url), "https://en.m.wikipedia.org/w/index.php?search=%s", enc);
        } else {
            snprintf(url, sizeof(url), g_engines[g_engine_idx].query_fmt, enc);
        }
    }

    show_eng_picker(false);
    show_bm_sheet(false);
    show_menu_sheet(false);
    show_add_dialog(false);
    show_start_page(false);
    shelf_webview_load_url(g_wv, url);
    update_chrome_ui();
}

/* ---------------- WebView Callbacks ---------------- */

static void on_wv_toast(const char * msg, void *)
{
    show_toast(msg, 2400);
}

static void show_input_bar(bool show, const char * init_val, const char * placeholder, bool is_pwd)
{
    if (!g_input_bar || !g_input_ta) return;
    if (!show) {
        lv_obj_add_flag(g_input_bar, LV_OBJ_FLAG_HIDDEN);
        return;
    }
    lv_textarea_set_password_mode(g_input_ta, is_pwd);
    lv_textarea_set_placeholder_text(g_input_ta, (placeholder && placeholder[0]) ? placeholder : TR("输入网页表单内容…"));
    lv_textarea_set_text(g_input_ta, init_val ? init_val : "");
    lv_obj_clear_flag(g_input_bar, LV_OBJ_FLAG_HIDDEN);
    lv_obj_move_foreground(g_input_bar);
    shelf_ime_show(g_input_ta);
}

static void on_wv_input_focus(const char * init_val, const char * placeholder, bool is_pwd, void *)
{
    show_input_bar(true, init_val, placeholder, is_pwd);
}

static void on_wv_state_change(void *)
{
    if (g_wv && !g_show_start && !shelf_webview_is_loading(g_wv)) {
        const char * u = shelf_webview_get_url(g_wv);
        if (!u || !u[0]) {
            show_start_page(true);
            return;
        }
    }
    update_chrome_ui();
}

static void on_wv_favicon_ready(const char *, void *)
{
    g_fav_dirty = true;
}

/* ---------------- UI Refresh Helpers ---------------- */

static void refresh_zoom_pills(void)
{
    static const int zs[4] = { 80, 100, 125, 150 };
    int cur = g_wv ? shelf_webview_get_zoom(g_wv) : 100;
    for (int i = 0; i < 4; i++) {
        if (!g_zoom_pills[i]) continue;
        bool act = (cur == zs[i]);
        lv_obj_set_style_bg_color(g_zoom_pills[i], lv_color_hex(act ? g_th.primary : g_th.tonal), 0);
        lv_obj_t * lbl = lv_obj_get_child(g_zoom_pills[i], 0);
        if (lbl) lv_obj_set_style_text_color(lbl, lv_color_hex(act ? g_th.on_primary : g_th.ink), 0);
    }
}

static void update_chrome_ui(void)
{
    if (!g_wv) return;
    bool loading = shelf_webview_is_loading(g_wv);
    bool reader = shelf_webview_get_reader_mode(g_wv);
    bool rec = shelf_webview_reader_recommended(g_wv);
    bool js_on = shelf_webview_get_js_enabled(g_wv);
    const char * u = shelf_webview_get_url(g_wv);
    bool bookmarked = (!g_show_start && u && u[0] && find_bookmark_by_url(u) >= 0);

    if (g_top_bar) {
        if (g_show_start) lv_obj_add_flag(g_top_bar, LV_OBJ_FLAG_HIDDEN);
        else lv_obj_clear_flag(g_top_bar, LV_OBJ_FLAG_HIDDEN);
    }

    if (g_url_ta && !shelf_ime_is_open()) {
        if (g_show_start || !u || !u[0]) {
            lv_textarea_set_text(g_url_ta, "");
        } else {
            lv_textarea_set_text(g_url_ta, u);
        }
    }

    if (g_reader_pill && g_reader_ic) {
        if (reader) {
            lv_obj_set_style_bg_color(g_reader_pill, lv_color_hex(g_th.primary), 0);
            lv_obj_set_style_border_width(g_reader_pill, 0, 0);
            lv_obj_set_style_image_recolor(g_reader_ic, lv_color_hex(g_th.on_primary), 0);
        } else {
            lv_obj_set_style_bg_color(g_reader_pill, lv_color_hex(g_th.tonal), 0);
            lv_obj_set_style_border_width(g_reader_pill, (!g_show_start && rec) ? 2 : 0, 0);
            lv_obj_set_style_border_color(g_reader_pill, lv_color_hex(g_th.primary), 0);
            lv_obj_set_style_image_recolor(g_reader_ic, lv_color_hex(g_th.indigo), 0);
        }
    }

    if (g_reload_ic) {
        lv_label_set_text(g_reload_ic, loading ? LV_SYMBOL_CLOSE : LV_SYMBOL_REFRESH);
    }

    if (g_btn_back) {
        lv_obj_set_style_opa(g_btn_back, (!g_show_start) ? LV_OPA_COVER : LV_OPA_40, 0);
    }
    if (g_btn_fwd) {
        lv_obj_set_style_opa(g_btn_fwd, (!g_show_start && shelf_webview_can_forward(g_wv)) ? LV_OPA_COVER : LV_OPA_40, 0);
    }
    if (g_btn_bm_ic) {
        lv_image_set_src(g_btn_bm_ic, bookmarked ? &k_web_ic_bookmark_fill_dsc : &k_web_ic_bookmark_dsc);
        lv_obj_set_style_image_recolor(g_btn_bm_ic, lv_color_hex(bookmarked ? g_th.primary : g_th.ink), 0);
    }

    if (g_start_eng_ic) {
        lv_image_set_src(g_start_eng_ic, g_engines[g_engine_idx].icon);
    }

    if (g_menu_reader_sw) {
        if (reader) lv_obj_add_state(g_menu_reader_sw, LV_STATE_CHECKED);
        else lv_obj_clear_state(g_menu_reader_sw, LV_STATE_CHECKED);
    }
    if (g_menu_js_sw) {
        if (js_on) lv_obj_add_state(g_menu_js_sw, LV_STATE_CHECKED);
        else lv_obj_clear_state(g_menu_js_sw, LV_STATE_CHECKED);
    }
    if (g_menu_mem_lbl) {
        char buf[96];
        size_t kb = shelf_webview_get_image_cache_bytes(g_wv) / 1024;
        snprintf(buf, sizeof(buf), TR("图片缓存 %zu KB / 6144 KB"), kb);
        lv_label_set_text(g_menu_mem_lbl, buf);
    }
    refresh_zoom_pills();
}

static void show_start_page(bool show)
{
    g_show_start = show;
    if (g_start_layer) {
        if (show) {
            if (g_fav_dirty) { g_fav_dirty = false; rebuild_start_grid(); }
            if (g_start_ta && !shelf_ime_is_open()) lv_textarea_set_text(g_start_ta, "");
            lv_obj_clear_flag(g_start_layer, LV_OBJ_FLAG_HIDDEN);
            lv_obj_move_foreground(g_start_layer);
            if (g_bot_bar) lv_obj_move_foreground(g_bot_bar);
        } else {
            lv_obj_add_flag(g_start_layer, LV_OBJ_FLAG_HIDDEN);
        }
    }
    update_chrome_ui();
}

static void show_menu_sheet(bool show)
{
    g_menu_open = show;
    if (!g_menu_layer) return;
    if (show) {
        show_bm_sheet(false);
        show_eng_picker(false);
        show_add_dialog(false);
        update_chrome_ui();
        lv_obj_clear_flag(g_menu_layer, LV_OBJ_FLAG_HIDDEN);
        lv_obj_move_foreground(g_menu_layer);
    } else {
        lv_obj_add_flag(g_menu_layer, LV_OBJ_FLAG_HIDDEN);
    }
}

static void show_eng_picker(bool show)
{
    g_eng_open = show;
    if (!g_eng_layer) return;
    if (show) {
        lv_obj_clear_flag(g_eng_layer, LV_OBJ_FLAG_HIDDEN);
        lv_obj_move_foreground(g_eng_layer);
    } else {
        lv_obj_add_flag(g_eng_layer, LV_OBJ_FLAG_HIDDEN);
    }
}

static void show_bm_sheet(bool show)
{
    g_bm_open = show;
    if (!g_bm_layer) return;
    if (show) {
        show_menu_sheet(false);
        show_eng_picker(false);
        show_add_dialog(false);
        rebuild_bm_sheet();
        lv_obj_clear_flag(g_bm_layer, LV_OBJ_FLAG_HIDDEN);
        lv_obj_move_foreground(g_bm_layer);
    } else {
        lv_obj_add_flag(g_bm_layer, LV_OBJ_FLAG_HIDDEN);
    }
}

static void show_add_dialog(bool show)
{
    g_add_open = show;
    if (!g_add_layer) return;
    if (show) {
        show_eng_picker(false);
        show_menu_sheet(false);
        show_bm_sheet(false);
        if (g_add_url_ta) lv_textarea_set_text(g_add_url_ta, "");
        if (g_add_title_ta) lv_textarea_set_text(g_add_title_ta, "");
        lv_obj_clear_flag(g_add_layer, LV_OBJ_FLAG_HIDDEN);
        lv_obj_move_foreground(g_add_layer);
    } else {
        shelf_ime_hide();
        lv_obj_add_flag(g_add_layer, LV_OBJ_FLAG_HIDDEN);
    }
}

/* ---------------- Event Handlers ---------------- */

static void url_ta_event_cb(lv_event_t * e)
{
    lv_event_code_t code = lv_event_get_code(e);
    if (code == LV_EVENT_CLICKED || code == LV_EVENT_FOCUSED) {
        show_menu_sheet(false);
        show_bm_sheet(false);
        shelf_ime_show(g_url_ta);
    } else if (code == LV_EVENT_READY) {
        const char * txt = lv_textarea_get_text(g_url_ta);
        shelf_ime_hide();
        navigate_input_string(txt);
    }
}

static void start_ta_event_cb(lv_event_t * e)
{
    lv_event_code_t code = lv_event_get_code(e);
    if (code == LV_EVENT_CLICKED || code == LV_EVENT_FOCUSED) {
        show_eng_picker(false);
        shelf_ime_show(g_start_ta);
    } else if (code == LV_EVENT_READY) {
        const char * txt = lv_textarea_get_text(g_start_ta);
        shelf_ime_hide();
        navigate_input_string(txt);
    }
}

static void start_search_btn_cb(lv_event_t *)
{
    if (!g_start_ta) return;
    const char * txt = lv_textarea_get_text(g_start_ta);
    if (txt && txt[0]) {
        shelf_ime_hide();
        navigate_input_string(txt);
    } else {
        shelf_ime_show(g_start_ta);
    }
}

static void eng_btn_cb(lv_event_t *)
{
    shelf_ime_hide();
    show_eng_picker(!g_eng_open);
}

static void eng_backdrop_cb(lv_event_t *)
{
    show_eng_picker(false);
}

static void eng_pick_cb(lv_event_t * e)
{
    int idx = (int)(intptr_t) lv_event_get_user_data(e);
    if (idx < 0 || idx >= kEngineCount) return;
    g_engine_idx = idx;
    save_web_config();
    show_eng_picker(false);
    update_chrome_ui();
}

static void reader_toggle_cb(lv_event_t *)
{
    if (!g_wv || g_show_start) return;
    bool next = !shelf_webview_get_reader_mode(g_wv);
    shelf_webview_set_reader_mode(g_wv, next);
    show_toast(next ? TR("已开启阅读模式") : TR("已退出阅读模式"), 1600);
    if (g_view_img) lv_obj_invalidate(g_view_img);
    update_chrome_ui();
}

static void reload_btn_cb(lv_event_t *)
{
    if (!g_wv || g_show_start) return;
    if (shelf_webview_is_loading(g_wv)) {
        shelf_webview_stop(g_wv);
    } else {
        shelf_webview_reload(g_wv);
    }
    update_chrome_ui();
}

static void menu_btn_cb(lv_event_t *)
{
    show_menu_sheet(!g_menu_open);
}

static void menu_backdrop_cb(lv_event_t *)
{
    show_menu_sheet(false);
}

static void nav_back_cb(lv_event_t *)
{
    if (!g_wv) return;
    show_bm_sheet(false);
    show_menu_sheet(false);
    if (!g_show_start && shelf_webview_can_back(g_wv)) {
        shelf_webview_back(g_wv);
    } else if (!g_show_start) {
        show_start_page(true);
    }
    update_chrome_ui();
}

static void nav_fwd_cb(lv_event_t *)
{
    if (g_wv && !g_show_start && shelf_webview_can_forward(g_wv)) {
        show_bm_sheet(false);
        show_menu_sheet(false);
        shelf_webview_forward(g_wv);
        update_chrome_ui();
    }
}

static void nav_home_cb(lv_event_t *)
{
    show_menu_sheet(false);
    show_bm_sheet(false);
    show_eng_picker(false);
    show_add_dialog(false);
    show_start_page(true);
}

static void nav_bm_cb(lv_event_t *)
{
    show_bm_sheet(!g_bm_open);
}

static void nav_exit_cb(lv_event_t *)
{
    g_quit_req = true;
}

static void menu_reader_sw_cb(lv_event_t *)
{
    if (!g_wv || !g_menu_reader_sw) return;
    bool on = lv_obj_has_state(g_menu_reader_sw, LV_STATE_CHECKED);
    shelf_webview_set_reader_mode(g_wv, on);
    if (g_view_img) lv_obj_invalidate(g_view_img);
    update_chrome_ui();
}

static void menu_js_sw_cb(lv_event_t *)
{
    if (!g_wv || !g_menu_js_sw) return;
    bool on = lv_obj_has_state(g_menu_js_sw, LV_STATE_CHECKED);
    shelf_webview_set_js_enabled(g_wv, on);
    if (g_view_img) lv_obj_invalidate(g_view_img);
    update_chrome_ui();
}

static void zoom_btn_cb(lv_event_t * e)
{
    static const int zs[4] = { 80, 100, 125, 150 };
    int idx = (int)(intptr_t) lv_event_get_user_data(e);
    if (idx < 0 || idx > 3 || !g_wv) return;
    shelf_webview_set_zoom(g_wv, zs[idx]);
    if (g_view_img) lv_obj_invalidate(g_view_img);
    update_chrome_ui();
}

static void input_ready_cb(lv_event_t *)
{
    const char * txt = g_input_ta ? lv_textarea_get_text(g_input_ta) : "";
    shelf_ime_hide();
    show_input_bar(false, "", "", false);
    if (g_wv) {
        shelf_webview_set_input_value(g_wv, txt, true);
        if (g_view_img) lv_obj_invalidate(g_view_img);
    }
}

/* ---------------- Pin & Bookmark Callbacks ---------------- */

static void pin_click_cb(lv_event_t * e)
{
    int idx = (int)(intptr_t) lv_event_get_user_data(e);
    if (idx < 0 || idx >= (int) g_pins.size()) return;
    navigate_input_string(g_pins[idx].url.c_str());
}

static void pin_long_cb(lv_event_t * e)
{
    int idx = (int)(intptr_t) lv_event_get_user_data(e);
    if (idx < 0 || idx >= (int) g_pins.size()) return;
    g_pins.erase(g_pins.begin() + idx);
    save_pins();
    rebuild_start_grid();
    show_toast(TR("已从首页移除"), 1600);
}

static void pin_add_tile_cb(lv_event_t *)
{
    show_add_dialog(true);
}

static void add_backdrop_cb(lv_event_t *)
{
    show_add_dialog(false);
}

static void add_ta_click_cb(lv_event_t * e)
{
    lv_obj_t * ta = (lv_obj_t *) lv_event_get_target(e);
    if (ta) shelf_ime_show(ta);
}

static void add_confirm_cb(lv_event_t *)
{
    const char * raw_u = g_add_url_ta ? lv_textarea_get_text(g_add_url_ta) : "";
    const char * raw_t = g_add_title_ta ? lv_textarea_get_text(g_add_title_ta) : "";
    std::string u = normalize_url_input(raw_u);
    if (u.empty()) {
        show_add_dialog(false);
        return;
    }
    std::string t = (raw_t && raw_t[0]) ? std::string(raw_t) : extract_display_host(u);
    if (find_pin_by_url(u.c_str()) < 0) {
        g_pins.push_back({ t, u });
        save_pins();
        if (g_wv) shelf_webview_prefetch_favicon(g_wv, u.c_str());
        rebuild_start_grid();
        show_toast(TR("已固定到首页"), 1600);
    } else {
        show_toast(TR("已在首页中"), 1600);
    }
    show_add_dialog(false);
}

static void bm_backdrop_cb(lv_event_t *)
{
    show_bm_sheet(false);
}

static void bm_tab_cb(lv_event_t * e)
{
    int tab = (int)(intptr_t) lv_event_get_user_data(e);
    if (tab < 0 || tab > 2) return;
    g_bm_tab = tab;
    rebuild_bm_sheet();
}

static void bm_toggle_current_cb(lv_event_t *)
{
    if (!g_wv || g_show_start) return;
    const char * u = shelf_webview_get_url(g_wv);
    if (!u || !u[0]) return;
    int idx = find_bookmark_by_url(u);
    if (idx >= 0) {
        g_bookmarks.erase(g_bookmarks.begin() + idx);
        save_bookmarks();
        show_toast(TR("已移除书签"), 1500);
    } else {
        const char * t = shelf_webview_get_title(g_wv);
        std::string title = (t && t[0]) ? std::string(t) : extract_display_host(u);
        g_bookmarks.insert(g_bookmarks.begin(), { "", title, u });
        save_bookmarks();
        shelf_webview_prefetch_favicon(g_wv, u);
        show_toast(TR("已添加书签"), 1500);
    }
    rebuild_bm_sheet();
    rebuild_start_grid();
    update_chrome_ui();
}

static void bm_pin_current_cb(lv_event_t *)
{
    if (!g_wv || g_show_start) return;
    const char * u = shelf_webview_get_url(g_wv);
    if (!u || !u[0]) return;
    if (find_pin_by_url(u) >= 0) {
        show_toast(TR("已在首页中"), 1500);
        return;
    }
    const char * t = shelf_webview_get_title(g_wv);
    std::string title = (t && t[0]) ? std::string(t) : extract_display_host(u);
    if (title.size() > 24) title = extract_display_host(u);
    g_pins.push_back({ title, u });
    save_pins();
    shelf_webview_prefetch_favicon(g_wv, u);
    rebuild_start_grid();
    show_toast(TR("已固定到首页"), 1600);
}

static void bm_open_item_cb(lv_event_t * e)
{
    int idx = (int)(intptr_t) lv_event_get_user_data(e);
    if (idx < 0 || idx >= (int) g_bookmarks.size()) return;
    navigate_input_string(g_bookmarks[idx].url.c_str());
}

static void bm_delete_item_cb(lv_event_t * e)
{
    lv_event_stop_bubbling(e);
    int idx = (int)(intptr_t) lv_event_get_user_data(e);
    if (idx < 0 || idx >= (int) g_bookmarks.size()) return;
    g_bookmarks.erase(g_bookmarks.begin() + idx);
    save_bookmarks();
    rebuild_bm_sheet();
    rebuild_start_grid();
    update_chrome_ui();
    show_toast(TR("已移除书签"), 1400);
}

/* ---------------- Viewport Touch Handler ---------------- */

static void viewport_touch_cb(lv_event_t * e)
{
    lv_event_code_t code = lv_event_get_code(e);
    if (g_show_start || !g_wv) return;

    lv_indev_t * indev = lv_indev_active();
    lv_point_t pt = {0, 0};
    if (indev) lv_indev_get_point(indev, &pt);
    int vx = pt.x;
    int vy = pt.y - VIEW_Y;

    if (code == LV_EVENT_PRESSED) {
        if (shelf_ime_is_open()) {
            shelf_ime_hide();
            show_input_bar(false, "", "", false);
        }
        if (g_menu_open) show_menu_sheet(false);
        if (g_bm_open) show_bm_sheet(false);
        g_touch_down = true;
        g_touch_dragged = false;
        g_touch_start_x = g_touch_last_x = vx;
        g_touch_start_y = g_touch_last_y = vy;
        g_vel_x = g_vel_y = 0.0f;
        g_last_touch_ms = now_ms();
    } else if (code == LV_EVENT_PRESSING && g_touch_down) {
        int dx = vx - g_touch_last_x;
        int dy = vy - g_touch_last_y;
        if (!g_touch_dragged && (abs(vx - g_touch_start_x) > 10 || abs(vy - g_touch_start_y) > 10)) {
            g_touch_dragged = true;
        }
        if (g_touch_dragged && (dx != 0 || dy != 0)) {
            shelf_webview_scroll_by(g_wv, -dx, -dy);
            if (g_view_img) lv_obj_invalidate(g_view_img);
            g_vel_x = g_vel_x * 0.5f - (float) dx * 0.5f;
            g_vel_y = g_vel_y * 0.5f - (float) dy * 0.5f;
            g_last_touch_ms = now_ms();
        }
        g_touch_last_x = vx;
        g_touch_last_y = vy;
    } else if (code == LV_EVENT_RELEASED && g_touch_down) {
        g_touch_down = false;
        if (!g_touch_dragged) {
            if (shelf_webview_click(g_wv, vx, vy)) {
                if (g_view_img) lv_obj_invalidate(g_view_img);
                update_chrome_ui();
            }
        } else if (now_ms() - g_last_touch_ms > 90) {
            g_vel_x = g_vel_y = 0.0f;
        }
    }
}

/* ---------------- Dynamic Start Page Grid & Bookmarks Preview ---------------- */

static void rebuild_start_grid(void)
{
    if (!g_start_grid_wrap) return;
    /* Clean LVGL children BEFORE freeing backing BGRA pixel buffers! */
    lv_obj_clean(g_start_grid_wrap);
    g_start_fav_slots.clear();

    int y = 0;

    /* Section header */
    lv_obj_t * sh = lv_label_create(g_start_grid_wrap);
    lv_label_set_text(sh, TR("快捷入口"));
    lv_obj_set_style_text_font(sh, g_font_14, 0);
    lv_obj_set_style_text_color(sh, lv_color_hex(g_th.muted), 0);
    lv_obj_set_pos(sh, 26, y);

    lv_obj_t * sh_hint = lv_label_create(g_start_grid_wrap);
    lv_label_set_text(sh_hint, TR("长按图标可移除"));
    lv_obj_set_style_text_font(sh_hint, g_font_12, 0);
    lv_obj_set_style_text_color(sh_hint, lv_color_hex(g_th.muted), 0);
    lv_obj_set_style_opa(sh_hint, 170, 0);
    lv_obj_set_style_text_align(sh_hint, LV_TEXT_ALIGN_RIGHT, 0);
    lv_obj_set_pos(sh_hint, 230, y + 2);
    lv_obj_set_width(sh_hint, 224);

    y += 30;

    /* 4-column refined icon grid (+1 final tile for Add Shortcut) */
    int total_tiles = (int) g_pins.size() + 1;
    const int kCols = 4;
    const int kPitchX = 108;
    const int kStartX = 24;
    const int kRowH = 98;

    for (int i = 0; i < total_tiles; ++i) {
        int col = i % kCols;
        int row = i / kCols;
        int tx = kStartX + col * kPitchX;
        int ty = y + row * kRowH;

        lv_obj_t * cell = ui_box(g_start_grid_wrap, tx, ty, 100, 92);
        lv_obj_set_style_radius(cell, 18, 0);
        lv_obj_set_style_bg_color(cell, lv_color_hex(g_th.ink), LV_PART_MAIN | LV_STATE_PRESSED);
        lv_obj_set_style_bg_opa(cell, 18, LV_PART_MAIN | LV_STATE_PRESSED);
        lv_obj_add_flag(cell, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_add_flag(cell, LV_OBJ_FLAG_EVENT_BUBBLE);

        lv_obj_t * tile = ui_box(cell, 21, 4, 58, 58);
        lv_obj_clear_flag(tile, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_set_style_radius(tile, 16, 0);
        lv_obj_set_style_border_color(tile, lv_color_hex(g_th.border), 0);
        lv_obj_set_style_border_width(tile, 1, 0);

        lv_obj_t * lbl = lv_label_create(cell);
        lv_obj_set_style_text_font(lbl, g_font_12, 0);
        lv_obj_set_style_text_color(lbl, lv_color_hex(g_th.ink), 0);
        lv_obj_set_style_text_align(lbl, LV_TEXT_ALIGN_CENTER, 0);
        lv_label_set_long_mode(lbl, LV_LABEL_LONG_MODE_DOTS);
        lv_obj_set_pos(lbl, 2, 68);
        lv_obj_set_size(lbl, 96, 18);

        if (i < (int) g_pins.size()) {
            lv_obj_set_style_bg_color(tile, lv_color_hex(g_th.card_bg), 0);
            lv_obj_set_style_bg_opa(tile, LV_OPA_COVER, 0);

            lv_obj_t * ico_holder = ui_box(tile, 5, 5, 48, 48);
            lv_obj_clear_flag(ico_holder, LV_OBJ_FLAG_CLICKABLE);
            attach_site_icon(ico_holder, 48, 12, TR(g_pins[i].title.c_str()), g_pins[i].url, g_start_fav_slots);

            lv_label_set_text(lbl, TR(g_pins[i].title.c_str()));
            lv_obj_add_event_cb(cell, pin_click_cb, LV_EVENT_SHORT_CLICKED, (void *)(intptr_t) i);
            lv_obj_add_event_cb(cell, pin_long_cb, LV_EVENT_LONG_PRESSED, (void *)(intptr_t) i);
        } else {
            /* "+" Add Shortcut tile */
            lv_obj_set_style_bg_color(tile, lv_color_hex(g_th.tonal), 0);
            lv_obj_set_style_bg_opa(tile, LV_OPA_COVER, 0);
            lv_obj_set_style_border_width(tile, 0, 0);
            lv_obj_t * plus = lv_image_create(tile);
            lv_obj_remove_style_all(plus);
            lv_image_set_src(plus, &k_web_ic_add_dsc);
            lv_obj_set_style_image_recolor(plus, lv_color_hex(g_th.indigo), 0);
            lv_obj_set_style_image_recolor_opa(plus, LV_OPA_COVER, 0);
            lv_obj_center(plus);
            lv_obj_clear_flag(plus, LV_OBJ_FLAG_CLICKABLE);

            lv_label_set_text(lbl, TR("添加"));
            lv_obj_set_style_text_color(lbl, lv_color_hex(g_th.muted), 0);
            lv_obj_add_event_cb(cell, pin_add_tile_cb, LV_EVENT_SHORT_CLICKED, NULL);
        }
    }

    int rows = (total_tiles + kCols - 1) / kCols;
    y += rows * kRowH + 28;
    lv_obj_set_height(g_start_grid_wrap, y);
}

/* ---------------- Dynamic Bookmarks Overlay ---------------- */

static void rebuild_bm_sheet(void)
{
    if (!g_bm_content) return;
    lv_obj_clean(g_bm_content);
    g_bm_fav_slots.clear();

    int y = 0;

    /* Current page quick Bookmark + Pin bar when browsing a webpage */
    const char * cur_u = g_wv ? shelf_webview_get_url(g_wv) : "";
    if (!g_show_start && cur_u && cur_u[0]) {
        bool is_bm = (find_bookmark_by_url(cur_u) >= 0);
        const char * cur_t = shelf_webview_get_title(g_wv);
        std::string title = (cur_t && cur_t[0]) ? std::string(cur_t) : extract_display_host(cur_u);

        lv_obj_t * cur_card = ui_box(g_bm_content, 16, y, 416, 108);
        lv_obj_set_style_bg_color(cur_card, lv_color_hex(g_th.bg), 0);
        lv_obj_set_style_bg_opa(cur_card, LV_OPA_COVER, 0);
        lv_obj_set_style_radius(cur_card, 18, 0);
        lv_obj_set_style_border_color(cur_card, lv_color_hex(g_th.border), 0);
        lv_obj_set_style_border_width(cur_card, 1, 0);

        lv_obj_t * ibox = ui_box(cur_card, 14, 14, 36, 36);
        lv_obj_clear_flag(ibox, LV_OBJ_FLAG_CLICKABLE);
        attach_site_icon(ibox, 36, 10, title, cur_u, g_bm_fav_slots);

        lv_obj_t * tl = lv_label_create(cur_card);
        lv_label_set_text(tl, title.c_str());
        lv_obj_set_style_text_font(tl, g_font_14, 0);
        lv_obj_set_style_text_color(tl, lv_color_hex(g_th.ink), 0);
        lv_label_set_long_mode(tl, LV_LABEL_LONG_MODE_DOTS);
        lv_obj_set_pos(tl, 60, 12);
        lv_obj_set_size(tl, 342, 20);

        lv_obj_t * ul = lv_label_create(cur_card);
        lv_label_set_text(ul, extract_display_host(cur_u).c_str());
        lv_obj_set_style_text_font(ul, g_font_12, 0);
        lv_obj_set_style_text_color(ul, lv_color_hex(g_th.muted), 0);
        lv_label_set_long_mode(ul, LV_LABEL_LONG_MODE_DOTS);
        lv_obj_set_pos(ul, 60, 34);
        lv_obj_set_size(ul, 342, 16);

        /* Bookmark Toggle Button */
        lv_obj_t * btn_save = ui_box(cur_card, 14, 60, 190, 36);
        lv_obj_set_style_bg_color(btn_save, lv_color_hex(is_bm ? g_th.primary : g_th.tonal), 0);
        lv_obj_set_style_bg_opa(btn_save, LV_OPA_COVER, 0);
        lv_obj_set_style_radius(btn_save, 18, 0);
        lv_obj_add_flag(btn_save, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_add_event_cb(btn_save, bm_toggle_current_cb, LV_EVENT_SHORT_CLICKED, NULL);
        lv_obj_t * sl = lv_label_create(btn_save);
        lv_label_set_text(sl, is_bm ? TR("已收藏") : TR("收藏此页"));
        lv_obj_set_style_text_font(sl, g_font_14, 0);
        lv_obj_set_style_text_color(sl, lv_color_hex(is_bm ? g_th.on_primary : g_th.indigo), 0);
        lv_obj_center(sl);

        /* Pin to Home Button */
        lv_obj_t * btn_pin = ui_box(cur_card, 212, 60, 190, 36);
        lv_obj_set_style_bg_color(btn_pin, lv_color_hex(g_th.tonal), 0);
        lv_obj_set_style_bg_opa(btn_pin, LV_OPA_COVER, 0);
        lv_obj_set_style_radius(btn_pin, 18, 0);
        lv_obj_add_flag(btn_pin, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_add_event_cb(btn_pin, bm_pin_current_cb, LV_EVENT_SHORT_CLICKED, NULL);
        lv_obj_t * pl = lv_label_create(btn_pin);
        lv_label_set_text(pl, TR("固定到首页"));
        lv_obj_set_style_text_font(pl, g_font_14, 0);
        lv_obj_set_style_text_color(pl, lv_color_hex(g_th.indigo), 0);
        lv_obj_center(pl);

        y += 120;
    }

    /* Folder filter tabs: All / Favorites / Demos */
    static const char * kTabs[3] = { "全部", "收藏", "演示" };
    for (int t = 0; t < 3; ++t) {
        bool act = (g_bm_tab == t);
        lv_obj_t * pill = ui_box(g_bm_content, 16 + t * 140, y, 132, 36);
        lv_obj_set_style_bg_color(pill, lv_color_hex(act ? g_th.primary : g_th.tonal), 0);
        lv_obj_set_style_bg_opa(pill, LV_OPA_COVER, 0);
        lv_obj_set_style_radius(pill, 18, 0);
        lv_obj_add_flag(pill, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_add_event_cb(pill, bm_tab_cb, LV_EVENT_SHORT_CLICKED, (void *)(intptr_t) t);
        lv_obj_t * tl = lv_label_create(pill);
        lv_label_set_text(tl, TR(kTabs[t]));
        lv_obj_set_style_text_font(tl, g_font_14, 0);
        lv_obj_set_style_text_color(tl, lv_color_hex(act ? g_th.on_primary : g_th.indigo), 0);
        lv_obj_center(tl);
    }
    y += 48;

    /* Scrollable Bookmark List */
    int list_h = 590 - y;
    if (list_h < 220) list_h = 220;
    lv_obj_t * list = ui_box(g_bm_content, 0, y, 448, list_h);
    lv_obj_add_flag(list, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_scroll_dir(list, LV_DIR_VER);
    lv_obj_set_scrollbar_mode(list, LV_SCROLLBAR_MODE_OFF);

    int ly = 0;
    int shown = 0;
    for (int i = 0; i < (int) g_bookmarks.size(); ++i) {
        const auto & bm = g_bookmarks[i];
        bool is_demo = (bm.folder == "__demos__");
        if (g_bm_tab == 1 && is_demo) continue;
        if (g_bm_tab == 2 && !is_demo) continue;

        lv_obj_t * row = ui_box(list, 16, ly, 416, 66);
        lv_obj_set_style_bg_color(row, lv_color_hex(g_th.bg), 0);
        lv_obj_set_style_bg_opa(row, LV_OPA_COVER, 0);
        lv_obj_set_style_radius(row, 16, 0);
        lv_obj_set_style_border_color(row, lv_color_hex(g_th.border), 0);
        lv_obj_set_style_border_width(row, 1, 0);
        lv_obj_add_flag(row, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_add_event_cb(row, bm_open_item_cb, LV_EVENT_SHORT_CLICKED, (void *)(intptr_t) i);

        lv_obj_t * ibox = ui_box(row, 14, 15, 36, 36);
        lv_obj_clear_flag(ibox, LV_OBJ_FLAG_CLICKABLE);
        std::string dtitle = is_demo ? TR(bm.title.c_str()) : bm.title;
        attach_site_icon(ibox, 36, 10, dtitle, bm.url, g_bm_fav_slots);

        lv_obj_t * tl = lv_label_create(row);
        lv_label_set_text(tl, dtitle.c_str());
        lv_obj_set_style_text_font(tl, g_font_14, 0);
        lv_obj_set_style_text_color(tl, lv_color_hex(g_th.ink), 0);
        lv_label_set_long_mode(tl, LV_LABEL_LONG_MODE_DOTS);
        lv_obj_set_pos(tl, 60, 12);
        lv_obj_set_size(tl, 304, 20);

        lv_obj_t * ul = lv_label_create(row);
        std::string sub = is_demo ? std::string(TR("演示")) : extract_display_host(bm.url);
        lv_label_set_text(ul, sub.c_str());
        lv_obj_set_style_text_font(ul, g_font_12, 0);
        lv_obj_set_style_text_color(ul, lv_color_hex(g_th.muted), 0);
        lv_label_set_long_mode(ul, LV_LABEL_LONG_MODE_DOTS);
        lv_obj_set_pos(ul, 60, 36);
        lv_obj_set_size(ul, 304, 18);

        lv_obj_t * del = ui_box(row, 372, 15, 36, 36);
        lv_obj_set_style_radius(del, 18, 0);
        lv_obj_add_flag(del, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_add_event_cb(del, bm_delete_item_cb, LV_EVENT_SHORT_CLICKED, (void *)(intptr_t) i);
        lv_obj_t * di = shelf_icon_create(del, "close", 0, 0, 18);
        if (di) {
            lv_obj_center(di);
            lv_obj_set_style_image_recolor(di, lv_color_hex(g_th.muted), 0);
            lv_obj_set_style_image_recolor_opa(di, LV_OPA_COVER, 0);
        }

        ly += 74;
        shown++;
    }

    if (shown == 0) {
        lv_obj_t * emp = lv_label_create(list);
        lv_label_set_text(emp, TR("暂无书签"));
        lv_obj_set_style_text_font(emp, g_font_14, 0);
        lv_obj_set_style_text_color(emp, lv_color_hex(g_th.muted), 0);
        lv_obj_align(emp, LV_ALIGN_TOP_MID, 0, 64);
    }
}

/* ---------------- Build LVGL Material 3 UI ---------------- */

static void build_ui(void)
{
    lv_obj_t * scr = lv_screen_active();
    lv_obj_set_style_bg_color(scr, lv_color_hex(g_th.bg), 0);
    lv_obj_set_style_bg_opa(scr, LV_OPA_COVER, 0);
    lv_obj_clear_flag(scr, LV_OBJ_FLAG_SCROLLABLE);

    /* ---- Top Bar (76px, shown when viewing webpages) ---- */
    g_top_bar = ui_box(scr, 0, 0, SHELF_W, TOP_BAR_H);
    lv_obj_set_style_bg_color(g_top_bar, lv_color_hex(g_th.bar_bg), 0);
    lv_obj_set_style_bg_opa(g_top_bar, LV_OPA_COVER, 0);
    lv_obj_set_style_border_color(g_top_bar, lv_color_hex(g_th.border), 0);
    lv_obj_set_style_border_width(g_top_bar, 1, 0);
    lv_obj_set_style_border_side(g_top_bar, LV_BORDER_SIDE_BOTTOM, 0);

    /* URL pill textarea (widened to 304px thanks to compact Reader icon!) */
    g_url_ta = lv_textarea_create(g_top_bar);
    lv_obj_set_pos(g_url_ta, 12, 14);
    lv_obj_set_size(g_url_ta, 304, 48);
    lv_textarea_set_one_line(g_url_ta, true);
    lv_textarea_set_placeholder_text(g_url_ta, TR("输入网址或搜索…"));
    lv_obj_set_style_bg_color(g_url_ta, lv_color_hex(g_th.field_bg), 0);
    lv_obj_set_style_bg_opa(g_url_ta, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(g_url_ta, 24, 0);
    lv_obj_set_style_border_color(g_url_ta, lv_color_hex(g_th.border), 0);
    lv_obj_set_style_border_width(g_url_ta, 1, 0);
    lv_obj_set_style_pad_left(g_url_ta, 16, 0);
    lv_obj_set_style_pad_right(g_url_ta, 12, 0);
    lv_obj_set_style_pad_top(g_url_ta, 12, 0);
    lv_obj_set_style_text_font(g_url_ta, g_font_14, 0);
    lv_obj_set_style_text_color(g_url_ta, lv_color_hex(g_th.ink), 0);
    lv_obj_set_style_text_color(g_url_ta, lv_color_hex(g_th.muted), LV_PART_TEXTAREA_PLACEHOLDER);
    lv_obj_set_scrollbar_mode(g_url_ta, LV_SCROLLBAR_MODE_OFF);
    lv_obj_add_event_cb(g_url_ta, url_ta_event_cb, LV_EVENT_CLICKED, NULL);
    lv_obj_add_event_cb(g_url_ta, url_ta_event_cb, LV_EVENT_READY, NULL);

    /* Reader Mode circular icon button (44x44, no text!) */
    g_reader_pill = ui_box(g_top_bar, 324, 16, 44, 44);
    lv_obj_set_style_bg_color(g_reader_pill, lv_color_hex(g_th.tonal), 0);
    lv_obj_set_style_bg_opa(g_reader_pill, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(g_reader_pill, 22, 0);
    lv_obj_add_flag(g_reader_pill, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(g_reader_pill, reader_toggle_cb, LV_EVENT_SHORT_CLICKED, NULL);
    g_reader_ic = lv_image_create(g_reader_pill);
    lv_obj_remove_style_all(g_reader_ic);
    lv_image_set_src(g_reader_ic, &k_web_ic_reader_dsc);
    lv_obj_set_style_image_recolor(g_reader_ic, lv_color_hex(g_th.indigo), 0);
    lv_obj_set_style_image_recolor_opa(g_reader_ic, LV_OPA_COVER, 0);
    lv_obj_center(g_reader_ic);
    lv_obj_clear_flag(g_reader_ic, LV_OBJ_FLAG_CLICKABLE);

    /* Reload / Stop button (44x44) */
    g_reload_btn = ui_box(g_top_bar, 374, 16, 44, 44);
    lv_obj_set_style_bg_color(g_reload_btn, lv_color_hex(g_th.tonal), 0);
    lv_obj_set_style_bg_opa(g_reload_btn, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(g_reload_btn, 22, 0);
    lv_obj_add_flag(g_reload_btn, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(g_reload_btn, reload_btn_cb, LV_EVENT_SHORT_CLICKED, NULL);
    g_reload_ic = lv_label_create(g_reload_btn);
    lv_label_set_text(g_reload_ic, LV_SYMBOL_REFRESH);
    lv_obj_set_style_text_font(g_reload_ic, &lv_font_montserrat_14, 0);
    lv_obj_set_style_text_color(g_reload_ic, lv_color_hex(g_th.indigo), 0);
    lv_obj_center(g_reload_ic);

    /* More button (44x44) */
    lv_obj_t * menu_btn = ui_box(g_top_bar, 424, 16, 44, 44);
    lv_obj_set_style_bg_color(menu_btn, lv_color_hex(g_th.tonal), 0);
    lv_obj_set_style_bg_opa(menu_btn, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(menu_btn, 22, 0);
    lv_obj_add_flag(menu_btn, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(menu_btn, menu_btn_cb, LV_EVENT_SHORT_CLICKED, NULL);
    lv_obj_t * mi = shelf_icon_create(menu_btn, "more_vert", 0, 0, 22);
    if (mi) {
        lv_obj_center(mi);
        lv_obj_set_style_image_recolor(mi, lv_color_hex(g_th.indigo), 0);
        lv_obj_set_style_image_recolor_opa(mi, LV_OPA_COVER, 0);
    }

    /* ---- Progress Bar (3px) ---- */
    g_prog_bar = ui_box(scr, 0, TOP_BAR_H - 3, 0, 3);
    lv_obj_set_style_bg_color(g_prog_bar, lv_color_hex(g_th.primary), 0);
    lv_obj_set_style_bg_opa(g_prog_bar, LV_OPA_COVER, 0);
    lv_obj_add_flag(g_prog_bar, LV_OBJ_FLAG_HIDDEN);

    /* ---- WebView Framebuffer Image ---- */
    memset(&g_view_dsc, 0, sizeof(g_view_dsc));
    g_view_dsc.header.magic = LV_IMAGE_HEADER_MAGIC;
    g_view_dsc.header.cf = LV_COLOR_FORMAT_RGB565;
    g_view_dsc.header.w = VIEW_W;
    g_view_dsc.header.h = VIEW_H;
    g_view_dsc.header.stride = VIEW_W * 2;
    g_view_dsc.data_size = VIEW_W * VIEW_H * 2;
    g_view_dsc.data = (const uint8_t *) shelf_webview_framebuffer(g_wv);

    g_view_img = lv_image_create(scr);
    lv_image_set_src(g_view_img, &g_view_dsc);
    lv_obj_set_pos(g_view_img, 0, VIEW_Y);
    lv_obj_set_size(g_view_img, VIEW_W, VIEW_H);
    lv_obj_add_flag(g_view_img, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(g_view_img, viewport_touch_cb, LV_EVENT_PRESSED, NULL);
    lv_obj_add_event_cb(g_view_img, viewport_touch_cb, LV_EVENT_PRESSING, NULL);
    lv_obj_add_event_cb(g_view_img, viewport_touch_cb, LV_EVENT_RELEASED, NULL);

    /* ---- Redesigned Scrollable Start Page (full 480x748, no redundant top bar) ---- */
    g_start_layer = ui_box(scr, 0, 0, SHELF_W, START_H);
    lv_obj_set_style_bg_color(g_start_layer, lv_color_hex(g_th.bg), 0);
    lv_obj_set_style_bg_opa(g_start_layer, LV_OPA_COVER, 0);
    lv_obj_add_flag(g_start_layer, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_scroll_dir(g_start_layer, LV_DIR_VER);
    lv_obj_set_scrollbar_mode(g_start_layer, LV_SCROLLBAR_MODE_OFF);

    /* Subtle top-right More button on Start Page */
    lv_obj_t * smenu = ui_box(g_start_layer, 422, 18, 42, 42);
    lv_obj_set_style_bg_color(smenu, lv_color_hex(g_th.card_bg), 0);
    lv_obj_set_style_bg_opa(smenu, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(smenu, 21, 0);
    lv_obj_set_style_border_color(smenu, lv_color_hex(g_th.border), 0);
    lv_obj_set_style_border_width(smenu, 1, 0);
    lv_obj_add_flag(smenu, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(smenu, menu_btn_cb, LV_EVENT_SHORT_CLICKED, NULL);
    lv_obj_t * smi = shelf_icon_create(smenu, "more_vert", 0, 0, 20);
    if (smi) {
        lv_obj_center(smi);
        lv_obj_set_style_image_recolor(smi, lv_color_hex(g_th.muted), 0);
        lv_obj_set_style_image_recolor_opa(smi, LV_OPA_COVER, 0);
    }

    /* Enlarged centered "Aria Web" wordmark + centered Search Bar in visual focus center */
    int wm_w = WEB_ARIA_W + WEB_WORD_W + 6;
    lv_obj_t * wm_wrap = ui_box(g_start_layer, (SHELF_W - wm_w) / 2, 154, wm_w, WEB_ARIA_H);
    lv_obj_t * w_aria = lv_image_create(wm_wrap);
    lv_obj_remove_style_all(w_aria);
    lv_image_set_src(w_aria, &k_web_aria_dsc);
    lv_obj_set_pos(w_aria, 0, 0);
    lv_obj_set_size(w_aria, WEB_ARIA_W, WEB_ARIA_H);

    lv_obj_t * w_web = lv_image_create(wm_wrap);
    lv_obj_remove_style_all(w_web);
    lv_image_set_src(w_web, &k_web_word_dsc);
    lv_obj_set_pos(w_web, WEB_ARIA_W + 6, 0);
    lv_obj_set_size(w_web, WEB_WORD_W, WEB_WORD_H);
    lv_obj_set_style_image_recolor(w_web, lv_color_hex(g_th.ink), 0);
    lv_obj_set_style_image_recolor_opa(w_web, LV_OPA_COVER, 0);
    lv_obj_set_style_opa(w_web, g_dark ? 228 : 238, 0);

    /* Centered Search Bar Pill with Left Search-Engine Switcher */
    lv_obj_t * sbar = ui_box(g_start_layer, 22, 234, 436, 58);
    lv_obj_set_style_bg_color(sbar, lv_color_hex(g_th.card_bg), 0);
    lv_obj_set_style_bg_opa(sbar, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(sbar, 29, 0);
    lv_obj_set_style_border_color(sbar, lv_color_hex(g_th.border), 0);
    lv_obj_set_style_border_width(sbar, 1, 0);

    /* Left: Search engine icon + tiny chevron */
    lv_obj_t * eng_btn = ui_box(sbar, 6, 7, 54, 44);
    lv_obj_set_style_bg_color(eng_btn, lv_color_hex(g_th.tonal), LV_PART_MAIN | LV_STATE_PRESSED);
    lv_obj_set_style_bg_opa(eng_btn, LV_OPA_60, LV_PART_MAIN | LV_STATE_PRESSED);
    lv_obj_set_style_radius(eng_btn, 22, 0);
    lv_obj_add_flag(eng_btn, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(eng_btn, eng_btn_cb, LV_EVENT_SHORT_CLICKED, NULL);

    g_start_eng_ic = lv_image_create(eng_btn);
    lv_obj_remove_style_all(g_start_eng_ic);
    lv_image_set_src(g_start_eng_ic, g_engines[g_engine_idx].icon);
    lv_obj_set_pos(g_start_eng_ic, 8, 8);
    lv_obj_set_size(g_start_eng_ic, 28, 28);
    lv_obj_clear_flag(g_start_eng_ic, LV_OBJ_FLAG_CLICKABLE);

    lv_obj_t * eng_chev = shelf_icon_create(eng_btn, "expand_more", 36, 15, 14);
    if (eng_chev) {
        lv_obj_set_style_image_recolor(eng_chev, lv_color_hex(g_th.muted), 0);
        lv_obj_set_style_image_recolor_opa(eng_chev, LV_OPA_COVER, 0);
    }

    /* Subtle divider inside search bar */
    lv_obj_t * sdiv = ui_box(sbar, 63, 16, 1, 26);
    lv_obj_set_style_bg_color(sdiv, lv_color_hex(g_th.border), 0);
    lv_obj_set_style_bg_opa(sdiv, LV_OPA_COVER, 0);

    /* Center textarea */
    g_start_ta = lv_textarea_create(sbar);
    lv_obj_set_pos(g_start_ta, 68, 7);
    lv_obj_set_size(g_start_ta, 316, 44);
    lv_textarea_set_one_line(g_start_ta, true);
    lv_textarea_set_placeholder_text(g_start_ta, TR("搜索或输入网址…"));
    lv_obj_set_style_bg_opa(g_start_ta, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(g_start_ta, 0, 0);
    lv_obj_set_style_pad_left(g_start_ta, 6, 0);
    lv_obj_set_style_pad_right(g_start_ta, 6, 0);
    lv_obj_set_style_pad_top(g_start_ta, 11, 0);
    lv_obj_set_style_text_font(g_start_ta, g_font_14, 0);
    lv_obj_set_style_text_color(g_start_ta, lv_color_hex(g_th.ink), 0);
    lv_obj_set_style_text_color(g_start_ta, lv_color_hex(g_th.muted), LV_PART_TEXTAREA_PLACEHOLDER);
    lv_obj_set_scrollbar_mode(g_start_ta, LV_SCROLLBAR_MODE_OFF);
    lv_obj_add_event_cb(g_start_ta, start_ta_event_cb, LV_EVENT_CLICKED, NULL);
    lv_obj_add_event_cb(g_start_ta, start_ta_event_cb, LV_EVENT_READY, NULL);

    /* Right search submit button */
    lv_obj_t * sgo = ui_box(sbar, 388, 9, 40, 40);
    lv_obj_set_style_bg_color(sgo, lv_color_hex(g_th.tonal), 0);
    lv_obj_set_style_bg_opa(sgo, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(sgo, 20, 0);
    lv_obj_add_flag(sgo, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(sgo, start_search_btn_cb, LV_EVENT_SHORT_CLICKED, NULL);
    lv_obj_t * sgo_ic = shelf_icon_create(sgo, "search", 0, 0, 20);
    if (sgo_ic) {
        lv_obj_center(sgo_ic);
        lv_obj_set_style_image_recolor(sgo_ic, lv_color_hex(g_th.indigo), 0);
        lv_obj_set_style_image_recolor_opa(sgo_ic, LV_OPA_COVER, 0);
    }

    /* Dynamic container below search bar (clean 4-column icon grid only; Bookmarks live on bottom bar) */
    g_start_grid_wrap = ui_box(g_start_layer, 0, 332, SHELF_W, 420);
    rebuild_start_grid();

    /* ---- Bottom Navigation Bar (52px, 5 clean icon buttons) ---- */
    g_bot_bar = ui_box(scr, 0, SHELF_H - BOT_BAR_H, SHELF_W, BOT_BAR_H);
    lv_obj_set_style_bg_color(g_bot_bar, lv_color_hex(g_th.bar_bg), 0);
    lv_obj_set_style_bg_opa(g_bot_bar, LV_OPA_COVER, 0);
    lv_obj_set_style_border_color(g_bot_bar, lv_color_hex(g_th.border), 0);
    lv_obj_set_style_border_width(g_bot_bar, 1, 0);
    lv_obj_set_style_border_side(g_bot_bar, LV_BORDER_SIDE_TOP, 0);

    auto make_nav_icon = [&](int slot, const char * icon, lv_event_cb_t cb) {
        lv_obj_t * b = ui_box(g_bot_bar, 8 + slot * 93, 4, 92, 44);
        lv_obj_add_flag(b, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_add_event_cb(b, cb, LV_EVENT_SHORT_CLICKED, NULL);
        lv_obj_t * ic = shelf_icon_create(b, icon, 0, 0, 24);
        if (ic) {
            lv_obj_center(ic);
            lv_obj_set_style_image_recolor(ic, lv_color_hex(g_th.ink), 0);
            lv_obj_set_style_image_recolor_opa(ic, LV_OPA_COVER, 0);
        }
        return b;
    };

    g_btn_back = make_nav_icon(0, "chevron_left", nav_back_cb);
    g_btn_fwd  = make_nav_icon(1, "chevron_right", nav_fwd_cb);
    make_nav_icon(2, "home", nav_home_cb);

    /* Slot 3: Bookmarks Icon Button (replaces old JS pill!) */
    g_btn_bm = ui_box(g_bot_bar, 8 + 3 * 93, 4, 92, 44);
    lv_obj_add_flag(g_btn_bm, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(g_btn_bm, nav_bm_cb, LV_EVENT_SHORT_CLICKED, NULL);
    g_btn_bm_ic = lv_image_create(g_btn_bm);
    lv_obj_remove_style_all(g_btn_bm_ic);
    lv_image_set_src(g_btn_bm_ic, &k_web_ic_bookmark_dsc);
    lv_obj_set_style_image_recolor(g_btn_bm_ic, lv_color_hex(g_th.ink), 0);
    lv_obj_set_style_image_recolor_opa(g_btn_bm_ic, LV_OPA_COVER, 0);
    lv_obj_center(g_btn_bm_ic);
    lv_obj_clear_flag(g_btn_bm_ic, LV_OBJ_FLAG_CLICKABLE);

    make_nav_icon(4, "close", nav_exit_cb);

    /* ---- Search Engine Picker Overlay ---- */
    g_eng_layer = ui_box(scr, 0, 0, SHELF_W, SHELF_H);
    lv_obj_set_style_bg_color(g_eng_layer, lv_color_hex(0x000000), 0);
    lv_obj_set_style_bg_opa(g_eng_layer, LV_OPA_30, 0);
    lv_obj_add_flag(g_eng_layer, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(g_eng_layer, eng_backdrop_cb, LV_EVENT_SHORT_CLICKED, NULL);

    lv_obj_t * epanel = ui_box(g_eng_layer, 22, 300, 240, 44 + kEngineCount * 54);
    lv_obj_set_style_bg_color(epanel, lv_color_hex(g_th.card_bg), 0);
    lv_obj_set_style_bg_opa(epanel, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(epanel, 22, 0);
    lv_obj_set_style_border_color(epanel, lv_color_hex(g_th.border), 0);
    lv_obj_set_style_border_width(epanel, 1, 0);

    lv_obj_t * et = lv_label_create(epanel);
    lv_label_set_text(et, TR("搜索引擎"));
    lv_obj_set_style_text_font(et, g_font_12, 0);
    lv_obj_set_style_text_color(et, lv_color_hex(g_th.muted), 0);
    lv_obj_set_pos(et, 18, 14);

    for (int i = 0; i < kEngineCount; ++i) {
        lv_obj_t * er = ui_box(epanel, 8, 38 + i * 54, 224, 48);
        lv_obj_set_style_radius(er, 14, 0);
        lv_obj_set_style_bg_color(er, lv_color_hex(g_th.tonal), LV_PART_MAIN | LV_STATE_PRESSED);
        lv_obj_set_style_bg_opa(er, LV_OPA_60, LV_PART_MAIN | LV_STATE_PRESSED);
        lv_obj_add_flag(er, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_add_event_cb(er, eng_pick_cb, LV_EVENT_SHORT_CLICKED, (void *)(intptr_t) i);

        lv_obj_t * eic = lv_image_create(er);
        lv_obj_remove_style_all(eic);
        lv_image_set_src(eic, g_engines[i].icon);
        lv_obj_set_pos(eic, 12, 10);
        lv_obj_set_size(eic, 28, 28);
        lv_obj_clear_flag(eic, LV_OBJ_FLAG_CLICKABLE);

        lv_obj_t * el = lv_label_create(er);
        lv_label_set_text(el, TR(g_engines[i].name_key));
        lv_obj_set_style_text_font(el, g_font_14, 0);
        lv_obj_set_style_text_color(el, lv_color_hex(g_th.ink), 0);
        lv_obj_set_pos(el, 52, 15);
    }
    lv_obj_add_flag(g_eng_layer, LV_OBJ_FLAG_HIDDEN);

    /* ---- Bookmarks Overlay ---- */
    g_bm_layer = ui_box(scr, 0, 0, SHELF_W, SHELF_H);
    lv_obj_set_style_bg_color(g_bm_layer, lv_color_hex(0x000000), 0);
    lv_obj_set_style_bg_opa(g_bm_layer, LV_OPA_40, 0);
    lv_obj_add_flag(g_bm_layer, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(g_bm_layer, bm_backdrop_cb, LV_EVENT_SHORT_CLICKED, NULL);

    lv_obj_t * bpanel = ui_box(g_bm_layer, 16, 62, 448, 672);
    lv_obj_set_style_bg_color(bpanel, lv_color_hex(g_th.card_bg), 0);
    lv_obj_set_style_bg_opa(bpanel, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(bpanel, 26, 0);
    lv_obj_set_style_border_color(bpanel, lv_color_hex(g_th.border), 0);
    lv_obj_set_style_border_width(bpanel, 1, 0);
    lv_obj_add_flag(bpanel, LV_OBJ_FLAG_CLICKABLE); /* swallow clicks on panel */

    lv_obj_t * bm_hdr = lv_label_create(bpanel);
    lv_label_set_text(bm_hdr, TR("书签"));
    lv_obj_set_style_text_font(bm_hdr, g_font_24, 0);
    lv_obj_set_style_text_color(bm_hdr, lv_color_hex(g_th.ink), 0);
    lv_obj_set_pos(bm_hdr, 22, 18);

    lv_obj_t * bm_close = ui_box(bpanel, 392, 14, 40, 40);
    lv_obj_set_style_bg_color(bm_close, lv_color_hex(g_th.tonal), 0);
    lv_obj_set_style_bg_opa(bm_close, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(bm_close, 20, 0);
    lv_obj_add_flag(bm_close, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(bm_close, bm_backdrop_cb, LV_EVENT_SHORT_CLICKED, NULL);
    lv_obj_t * bci = shelf_icon_create(bm_close, "close", 0, 0, 20);
    if (bci) {
        lv_obj_center(bci);
        lv_obj_set_style_image_recolor(bci, lv_color_hex(g_th.indigo), 0);
        lv_obj_set_style_image_recolor_opa(bci, LV_OPA_COVER, 0);
    }

    g_bm_content = ui_box(bpanel, 0, 66, 448, 598);
    lv_obj_add_flag(g_bm_layer, LV_OBJ_FLAG_HIDDEN);

    /* ---- Add Shortcut Modal ---- */
    g_add_layer = ui_box(scr, 0, 0, SHELF_W, SHELF_H);
    lv_obj_set_style_bg_color(g_add_layer, lv_color_hex(0x000000), 0);
    lv_obj_set_style_bg_opa(g_add_layer, LV_OPA_40, 0);
    lv_obj_add_flag(g_add_layer, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(g_add_layer, add_backdrop_cb, LV_EVENT_SHORT_CLICKED, NULL);

    lv_obj_t * apanel = ui_box(g_add_layer, 24, 140, 432, 248);
    lv_obj_set_style_bg_color(apanel, lv_color_hex(g_th.card_bg), 0);
    lv_obj_set_style_bg_opa(apanel, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(apanel, 24, 0);
    lv_obj_set_style_border_color(apanel, lv_color_hex(g_th.border), 0);
    lv_obj_set_style_border_width(apanel, 1, 0);
    lv_obj_add_flag(apanel, LV_OBJ_FLAG_CLICKABLE);

    lv_obj_t * at = lv_label_create(apanel);
    lv_label_set_text(at, TR("添加快捷入口"));
    lv_obj_set_style_text_font(at, g_font_18, 0);
    lv_obj_set_style_text_color(at, lv_color_hex(g_th.ink), 0);
    lv_obj_set_pos(at, 20, 18);

    g_add_url_ta = lv_textarea_create(apanel);
    lv_obj_set_pos(g_add_url_ta, 20, 58);
    lv_obj_set_size(g_add_url_ta, 392, 46);
    lv_textarea_set_one_line(g_add_url_ta, true);
    lv_textarea_set_placeholder_text(g_add_url_ta, TR("输入网址（如 example.com）"));
    lv_obj_set_style_bg_color(g_add_url_ta, lv_color_hex(g_th.field_bg), 0);
    lv_obj_set_style_bg_opa(g_add_url_ta, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(g_add_url_ta, 14, 0);
    lv_obj_set_style_border_color(g_add_url_ta, lv_color_hex(g_th.border), 0);
    lv_obj_set_style_border_width(g_add_url_ta, 1, 0);
    lv_obj_set_style_text_font(g_add_url_ta, g_font_14, 0);
    lv_obj_set_style_text_color(g_add_url_ta, lv_color_hex(g_th.ink), 0);
    lv_obj_set_style_text_color(g_add_url_ta, lv_color_hex(g_th.muted), LV_PART_TEXTAREA_PLACEHOLDER);
    lv_obj_set_style_pad_top(g_add_url_ta, 11, 0);
    lv_obj_add_event_cb(g_add_url_ta, add_ta_click_cb, LV_EVENT_CLICKED, NULL);
    lv_obj_add_event_cb(g_add_url_ta, add_confirm_cb, LV_EVENT_READY, NULL);

    g_add_title_ta = lv_textarea_create(apanel);
    lv_obj_set_pos(g_add_title_ta, 20, 116);
    lv_obj_set_size(g_add_title_ta, 392, 46);
    lv_textarea_set_one_line(g_add_title_ta, true);
    lv_textarea_set_placeholder_text(g_add_title_ta, TR("名称（可选）"));
    lv_obj_set_style_bg_color(g_add_title_ta, lv_color_hex(g_th.field_bg), 0);
    lv_obj_set_style_bg_opa(g_add_title_ta, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(g_add_title_ta, 14, 0);
    lv_obj_set_style_border_color(g_add_title_ta, lv_color_hex(g_th.border), 0);
    lv_obj_set_style_border_width(g_add_title_ta, 1, 0);
    lv_obj_set_style_text_font(g_add_title_ta, g_font_14, 0);
    lv_obj_set_style_text_color(g_add_title_ta, lv_color_hex(g_th.ink), 0);
    lv_obj_set_style_text_color(g_add_title_ta, lv_color_hex(g_th.muted), LV_PART_TEXTAREA_PLACEHOLDER);
    lv_obj_set_style_pad_top(g_add_title_ta, 11, 0);
    lv_obj_add_event_cb(g_add_title_ta, add_ta_click_cb, LV_EVENT_CLICKED, NULL);
    lv_obj_add_event_cb(g_add_title_ta, add_confirm_cb, LV_EVENT_READY, NULL);

    lv_obj_t * acancel = ui_box(apanel, 20, 180, 188, 46);
    lv_obj_set_style_bg_color(acancel, lv_color_hex(g_th.tonal), 0);
    lv_obj_set_style_bg_opa(acancel, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(acancel, 23, 0);
    lv_obj_add_flag(acancel, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(acancel, add_backdrop_cb, LV_EVENT_SHORT_CLICKED, NULL);
    lv_obj_t * acl = lv_label_create(acancel);
    lv_label_set_text(acl, TR("取消"));
    lv_obj_set_style_text_font(acl, g_font_14, 0);
    lv_obj_set_style_text_color(acl, lv_color_hex(g_th.indigo), 0);
    lv_obj_center(acl);

    lv_obj_t * aok = ui_box(apanel, 224, 180, 188, 46);
    lv_obj_set_style_bg_color(aok, lv_color_hex(g_th.primary), 0);
    lv_obj_set_style_bg_opa(aok, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(aok, 23, 0);
    lv_obj_add_flag(aok, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(aok, add_confirm_cb, LV_EVENT_SHORT_CLICKED, NULL);
    lv_obj_t * aol = lv_label_create(aok);
    lv_label_set_text(aol, TR("确定"));
    lv_obj_set_style_text_font(aol, g_font_14, 0);
    lv_obj_set_style_text_color(aol, lv_color_hex(g_th.on_primary), 0);
    lv_obj_center(aol);
    lv_obj_add_flag(g_add_layer, LV_OBJ_FLAG_HIDDEN);

    /* ---- Menu Sheet Overlay ---- */
    g_menu_layer = ui_box(scr, 0, 0, SHELF_W, SHELF_H);
    lv_obj_set_style_bg_color(g_menu_layer, lv_color_hex(0x000000), 0);
    lv_obj_set_style_bg_opa(g_menu_layer, LV_OPA_30, 0);
    lv_obj_add_flag(g_menu_layer, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(g_menu_layer, menu_backdrop_cb, LV_EVENT_SHORT_CLICKED, NULL);

    lv_obj_t * panel = ui_box(g_menu_layer, 116, TOP_BAR_H + 6, 352, 336);
    lv_obj_set_style_bg_color(panel, lv_color_hex(g_th.card_bg), 0);
    lv_obj_set_style_bg_opa(panel, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(panel, 22, 0);
    lv_obj_set_style_border_color(panel, lv_color_hex(g_th.border), 0);
    lv_obj_set_style_border_width(panel, 1, 0);
    lv_obj_add_flag(panel, LV_OBJ_FLAG_CLICKABLE);

    lv_obj_t * zt = lv_label_create(panel);
    lv_label_set_text(zt, TR("页面缩放"));
    lv_obj_set_style_text_font(zt, g_font_14, 0);
    lv_obj_set_style_text_color(zt, lv_color_hex(g_th.muted), 0);
    lv_obj_set_pos(zt, 18, 16);

    static const char * kZoomTxt[4] = { "80%", "100%", "125%", "150%" };
    for (int i = 0; i < 4; i++) {
        lv_obj_t * zp = ui_box(panel, 18 + i * 80, 44, 72, 38);
        lv_obj_set_style_bg_color(zp, lv_color_hex(g_th.tonal), 0);
        lv_obj_set_style_bg_opa(zp, LV_OPA_COVER, 0);
        lv_obj_set_style_radius(zp, 19, 0);
        lv_obj_add_flag(zp, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_add_event_cb(zp, zoom_btn_cb, LV_EVENT_SHORT_CLICKED, (void *)(intptr_t) i);
        lv_obj_t * zl = lv_label_create(zp);
        lv_label_set_text(zl, kZoomTxt[i]);
        lv_obj_set_style_text_font(zl, g_font_14, 0);
        lv_obj_center(zl);
        g_zoom_pills[i] = zp;
    }

    /* Reader Mode switch row */
    lv_obj_t * rrow = ui_box(panel, 18, 98, 316, 52);
    lv_obj_set_style_bg_color(rrow, lv_color_hex(g_th.bg), 0);
    lv_obj_set_style_bg_opa(rrow, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(rrow, 16, 0);
    lv_obj_t * rl = lv_label_create(rrow);
    lv_label_set_text(rl, TR("阅读模式"));
    lv_obj_set_style_text_font(rl, g_font_18, 0);
    lv_obj_set_style_text_color(rl, lv_color_hex(g_th.ink), 0);
    lv_obj_align(rl, LV_ALIGN_LEFT_MID, 14, 0);
    g_menu_reader_sw = lv_switch_create(rrow);
    lv_obj_set_size(g_menu_reader_sw, 54, 30);
    lv_obj_align(g_menu_reader_sw, LV_ALIGN_RIGHT_MID, -14, 0);
    lv_obj_set_style_bg_color(g_menu_reader_sw, lv_color_hex(g_th.tonal), LV_PART_MAIN);
    lv_obj_set_style_bg_color(g_menu_reader_sw, lv_color_hex(g_th.primary), LV_PART_INDICATOR | LV_STATE_CHECKED);
    lv_obj_add_event_cb(g_menu_reader_sw, menu_reader_sw_cb, LV_EVENT_VALUE_CHANGED, NULL);

    /* QuickJS switch row */
    lv_obj_t * jrow = ui_box(panel, 18, 160, 316, 52);
    lv_obj_set_style_bg_color(jrow, lv_color_hex(g_th.bg), 0);
    lv_obj_set_style_bg_opa(jrow, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(jrow, 16, 0);
    lv_obj_t * jl = lv_label_create(jrow);
    lv_label_set_text(jl, TR("QuickJS 脚本引擎"));
    lv_obj_set_style_text_font(jl, g_font_18, 0);
    lv_obj_set_style_text_color(jl, lv_color_hex(g_th.ink), 0);
    lv_obj_align(jl, LV_ALIGN_LEFT_MID, 14, 0);
    g_menu_js_sw = lv_switch_create(jrow);
    lv_obj_set_size(g_menu_js_sw, 54, 30);
    lv_obj_align(g_menu_js_sw, LV_ALIGN_RIGHT_MID, -14, 0);
    lv_obj_set_style_bg_color(g_menu_js_sw, lv_color_hex(g_th.tonal), LV_PART_MAIN);
    lv_obj_set_style_bg_color(g_menu_js_sw, lv_color_hex(g_th.primary), LV_PART_INDICATOR | LV_STATE_CHECKED);
    lv_obj_add_event_cb(g_menu_js_sw, menu_js_sw_cb, LV_EVENT_VALUE_CHANGED, NULL);

    /* Memory status caption */
    g_menu_mem_lbl = lv_label_create(panel);
    lv_label_set_text(g_menu_mem_lbl, "");
    lv_obj_set_style_text_font(g_menu_mem_lbl, g_font_12, 0);
    lv_obj_set_style_text_color(g_menu_mem_lbl, lv_color_hex(g_th.muted), 0);
    lv_obj_set_pos(g_menu_mem_lbl, 22, 226);

    /* Exit button */
    lv_obj_t * exit_btn = ui_box(panel, 18, 264, 316, 52);
    lv_obj_set_style_bg_color(exit_btn, lv_color_hex(g_th.danger_bg), 0);
    lv_obj_set_style_bg_opa(exit_btn, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(exit_btn, 16, 0);
    lv_obj_add_flag(exit_btn, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(exit_btn, nav_exit_cb, LV_EVENT_SHORT_CLICKED, NULL);
    lv_obj_t * el = lv_label_create(exit_btn);
    lv_label_set_text(el, TR("退出 Aria Web 返回桌面"));
    lv_obj_set_style_text_font(el, g_font_18, 0);
    lv_obj_set_style_text_color(el, lv_color_hex(g_th.danger_ink), 0);
    lv_obj_center(el);

    lv_obj_add_flag(g_menu_layer, LV_OBJ_FLAG_HIDDEN);

    /* ---- Floating HTML Form Input Bar ---- */
    g_input_bar = ui_box(scr, 0, TOP_BAR_H, SHELF_W, 64);
    lv_obj_set_style_bg_color(g_input_bar, lv_color_hex(g_th.bar_bg), 0);
    lv_obj_set_style_bg_opa(g_input_bar, LV_OPA_COVER, 0);
    lv_obj_set_style_border_color(g_input_bar, lv_color_hex(g_th.primary), 0);
    lv_obj_set_style_border_width(g_input_bar, 2, 0);
    lv_obj_set_style_border_side(g_input_bar, LV_BORDER_SIDE_BOTTOM, 0);

    g_input_ta = lv_textarea_create(g_input_bar);
    lv_obj_set_pos(g_input_ta, 12, 10);
    lv_obj_set_size(g_input_ta, 370, 44);
    lv_textarea_set_one_line(g_input_ta, true);
    lv_obj_set_style_bg_color(g_input_ta, lv_color_hex(g_th.field_bg), 0);
    lv_obj_set_style_bg_opa(g_input_ta, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(g_input_ta, 16, 0);
    lv_obj_set_style_text_font(g_input_ta, g_font_14, 0);
    lv_obj_set_style_text_color(g_input_ta, lv_color_hex(g_th.ink), 0);
    lv_obj_set_style_pad_top(g_input_ta, 10, 0);
    lv_obj_add_event_cb(g_input_ta, input_ready_cb, LV_EVENT_READY, NULL);

    lv_obj_t * in_ok = ui_box(g_input_bar, 390, 10, 78, 44);
    lv_obj_set_style_bg_color(in_ok, lv_color_hex(g_th.primary), 0);
    lv_obj_set_style_bg_opa(in_ok, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(in_ok, 16, 0);
    lv_obj_add_flag(in_ok, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(in_ok, input_ready_cb, LV_EVENT_SHORT_CLICKED, NULL);
    lv_obj_t * iol = lv_label_create(in_ok);
    lv_label_set_text(iol, TR("确定"));
    lv_obj_set_style_text_font(iol, g_font_14, 0);
    lv_obj_set_style_text_color(iol, lv_color_hex(g_th.on_primary), 0);
    lv_obj_center(iol);
    lv_obj_add_flag(g_input_bar, LV_OBJ_FLAG_HIDDEN);

    /* ---- Toast Pill ---- */
    g_toast_box = ui_box(scr, 40, SHELF_H - BOT_BAR_H - 64, 400, 44);
    lv_obj_set_style_bg_color(g_toast_box, lv_color_hex(g_th.toast_bg), 0);
    lv_obj_set_style_bg_opa(g_toast_box, LV_OPA_90, 0);
    lv_obj_set_style_radius(g_toast_box, 22, 0);
    g_toast_lbl = lv_label_create(g_toast_box);
    lv_label_set_text(g_toast_lbl, "");
    lv_obj_set_style_text_font(g_toast_lbl, g_font_14, 0);
    lv_obj_set_style_text_color(g_toast_lbl, lv_color_hex(g_th.toast_ink), 0);
    lv_obj_center(g_toast_lbl);
    lv_obj_add_flag(g_toast_box, LV_OBJ_FLAG_HIDDEN);

    show_start_page(true);
}

/* ---------------- Physical Media & Volume Keys ---------------- */

#ifndef HOST_PREVIEW
static void send_musicd_cmd(const char * line)
{
    if (!line || !line[0]) return;
    int fd = open(SHELFD_FIFO, O_WRONLY | O_NONBLOCK | O_CLOEXEC);
    if (fd < 0) return;
    size_t len = strlen(line);
    size_t done = 0;
    while (done < len) {
        ssize_t w = write(fd, line + done, len - done);
        if (w < 0) {
            if (errno == EINTR) continue;
            break;
        }
        done += (size_t) w;
    }
    close(fd);
}

static void web_key_event_cb(const shelf_key_event_t * ev, void *)
{
    if (!ev) return;
    switch (ev->action) {
    case SHELF_ACT_PLAY_PAUSE:
        send_musicd_cmd("toggle\n");
        break;
    case SHELF_ACT_NEXT:
        send_musicd_cmd("next\n");
        break;
    case SHELF_ACT_PREV:
        send_musicd_cmd("prev\n");
        break;
    case SHELF_ACT_SEEK_FWD:
    case SHELF_ACT_SEEK_BACK: {
        int steps = ev->repeat > 0 ? ev->repeat : 1;
        int delta = 3000 * steps * (ev->action == SHELF_ACT_SEEK_FWD ? 1 : -1);
        char cmd[48];
        snprintf(cmd, sizeof(cmd), "seek_rel %d\n", delta);
        send_musicd_cmd(cmd);
        show_toast(TR(ev->action == SHELF_ACT_SEEK_FWD ? "快进" : "快退"), 900);
        break;
    }
    case SHELF_ACT_VOL_UP:
    case SHELF_ACT_VOL_DOWN: {
        shelf_audioc_state_t st;
        int cur = 60;
        int max = 100;
        int key_step = 5;
        if (shelf_audioc_read_state(&st)) {
            if (st.volume >= 0 && st.volume <= 100) cur = st.volume;
            if (st.max_volume >= 0 && st.max_volume <= 100) max = st.max_volume;
            if (st.volume_step >= 1 && st.volume_step <= 5) key_step = st.volume_step;
        }
        int step = ev->hold ? (ev->repeat > 0 ? ev->repeat * 2 : 2) : key_step;
        int nv = cur + (ev->action == SHELF_ACT_VOL_UP ? step : -step);
        if (nv < 0) nv = 0;
        if (nv > max) nv = max;
        shelf_audioc_command("set_volume %d", nv);
        shelf_vol_hud_on_key(nv);
        break;
    }
    default:
        break;
    }
}
#endif

/* ---------------- Main Tick ---------------- */

static void app_tick_cb(lv_timer_t *)
{
#ifndef HOST_PREVIEW
    shelf_keys_poll((uint32_t) now_ms(), web_key_event_cb, NULL);
#endif
    if (!g_wv) return;
    if (shelf_webview_poll(g_wv)) {
        if (g_view_img && !g_show_start) lv_obj_invalidate(g_view_img);
        update_chrome_ui();
    }

    if (g_fav_dirty) {
        g_fav_dirty = false;
        if (g_show_start) rebuild_start_grid();
        if (g_bm_open) rebuild_bm_sheet();
    }

    /* Inertial scrolling */
    if (!g_touch_down && !g_show_start && (fabsf(g_vel_x) > 0.6f || fabsf(g_vel_y) > 0.6f)) {
        shelf_webview_scroll_by(g_wv, (int) lroundf(g_vel_x), (int) lroundf(g_vel_y));
        if (g_view_img) lv_obj_invalidate(g_view_img);
        g_vel_x *= 0.88f;
        g_vel_y *= 0.88f;
    }

    /* Animated progress bar */
    bool loading = shelf_webview_is_loading(g_wv);
    if (loading && !g_show_start) {
        int target = shelf_webview_get_progress(g_wv);
        if (target < 12) target = 12;
        if (g_prog_vis < (float) target) g_prog_vis += ((float) target - g_prog_vis) * 0.25f + 0.5f;
        lv_obj_clear_flag(g_prog_bar, LV_OBJ_FLAG_HIDDEN);
        lv_obj_set_width(g_prog_bar, (int)(SHELF_W * g_prog_vis / 100.0f));
        lv_obj_move_foreground(g_prog_bar);
    } else if (g_prog_vis > 0.1f) {
        g_prog_vis = 0.0f;
        lv_obj_add_flag(g_prog_bar, LV_OBJ_FLAG_HIDDEN);
    }

    /* Toast auto-dismiss */
    if (g_toast_hide_at > 0 && now_ms() >= g_toast_hide_at) {
        g_toast_hide_at = 0;
        if (g_toast_box) lv_obj_add_flag(g_toast_box, LV_OBJ_FLAG_HIDDEN);
    }
}

/* ---------------- Display / Host Preview Harness ---------------- */

#ifdef HOST_PREVIEW
static uint16_t g_host_fb[SHELF_W * SHELF_H];

static void host_flush_cb(lv_display_t * disp, const lv_area_t * area, uint8_t * px_map)
{
    uint16_t * src = (uint16_t *) px_map;
    for (int y = area->y1; y <= area->y2; y++) {
        int w = area->x2 - area->x1 + 1;
        memcpy(&g_host_fb[y * SHELF_W + area->x1], src, (size_t) w * 2);
        src += w;
    }
    lv_display_flush_ready(disp);
}

static void host_save_raw(const char * dir, const char * name)
{
    char path[512];
    snprintf(path, sizeof(path), "%s/%s", dir, name);
    FILE * f = fopen(path, "wb");
    if (!f) return;
    fwrite(g_host_fb, 2, SHELF_W * SHELF_H, f);
    fclose(f);
    fprintf(stderr, "wrote %s\n", path);
}

static void host_advance(int ms)
{
    for (int t = 0; t < ms; t += 16) {
        app_tick_cb(NULL);
        lv_timer_handler();
        usleep(2000);
    }
}
#else
static void find_touch(char * out, size_t size)
{
    out[0] = '\0';
    for (int i = 0; i < 8; i++) {
        char name_path[96];
        snprintf(name_path, sizeof(name_path), "/sys/class/input/event%d/device/name", i);
        FILE * f = fopen(name_path, "r");
        if (!f) continue;
        char name[64] = "";
        if (fgets(name, sizeof(name), f)) {
            if (strstr(name, "hyn") || strstr(name, "goodix")) {
                snprintf(out, size, "/dev/input/event%d", i);
                fclose(f);
                return;
            }
        }
        fclose(f);
    }
    for (int i = 0; i < 2; i++) {
        char path[32];
        snprintf(path, sizeof(path), "/dev/input/event%d", i);
        if (access(path, R_OK) == 0) {
            snprintf(out, size, "%s", path);
            return;
        }
    }
}
#endif

int main(int argc, char ** argv)
{
    signal(SIGPIPE, SIG_IGN);

    const char * preview_dir = NULL;
    const char * initial_url = NULL;
    for (int i = 1; i < argc; i++) {
        if (strcmp(argv[i], "--preview") == 0 && i + 1 < argc) {
            preview_dir = argv[++i];
        } else if (argv[i][0] != '-') {
            initial_url = argv[i];
        }
    }
    (void) preview_dir;

    /* Sync system Dark Mode and Language (8-language i18n) from AriaOS config */
    shelf_ui_config_load();
    shelf_i18n_init();
    init_theme(shelf_ui_dark_mode());

    load_web_config();
    load_bookmarks();
    load_pins();

    lv_init();
    lv_tick_set_cb(lv_tick_cb);

    lv_display_t * disp = NULL;
#ifdef HOST_PREVIEW
    disp = lv_display_create(SHELF_W, SHELF_H);
    static uint16_t draw_buf[SHELF_W * 80];
    lv_display_set_buffers(disp, draw_buf, NULL, sizeof(draw_buf), LV_DISPLAY_RENDER_MODE_PARTIAL);
    lv_display_set_flush_cb(disp, host_flush_cb);
#else
    disp = lv_linux_fbdev_create();
    if (!disp || lv_linux_fbdev_set_file(disp, "/dev/fb0") != LV_RESULT_OK) {
        fprintf(stderr, "shelf-web: cannot open /dev/fb0\n");
        return 1;
    }
    char rot[512];
    shelf_path_local(rot, sizeof(rot), "/rotate180");
    if (access(rot, F_OK) == 0) lv_display_set_rotation(disp, LV_DISPLAY_ROTATION_180);

    char touch[64];
    find_touch(touch, sizeof(touch));
    if (touch[0]) {
        lv_indev_t * indev = lv_evdev_create(LV_INDEV_TYPE_POINTER, touch);
        if (indev) lv_indev_set_display(indev, disp);
    }
#endif

    g_font_12 = load_lv_font(12);
    g_font_14 = load_lv_font(14);
    g_font_18 = load_lv_font(18);
    g_font_24 = load_lv_font(24);
    g_font_30 = g_font_24;
    g_font_40 = g_font_24;
    g_font_48 = g_font_24;
    g_font_72 = g_font_24;

    shelf_webview_callbacks_t cbs;
    memset(&cbs, 0, sizeof(cbs));
    cbs.on_toast = on_wv_toast;
    cbs.on_input_focus = on_wv_input_focus;
    cbs.on_state_change = on_wv_state_change;
    cbs.on_favicon_ready = on_wv_favicon_ready;

    g_wv = shelf_webview_create(VIEW_W, VIEW_H, &cbs);
    shelf_webview_set_dark_mode(g_wv, g_dark);
    shelf_ime_init();
    build_ui();
    shelf_vol_hud_init();
#ifndef HOST_PREVIEW
    shelf_keys_init();
#endif

    if (initial_url && initial_url[0]) {
        navigate_input_string(initial_url);
    }

    lv_timer_create(app_tick_cb, 16, NULL);

#ifdef HOST_PREVIEW
    if (preview_dir) {
        host_advance(160);
        host_save_raw(preview_dir, "web_start.raw");

        /* Live Bing search test (check full results + bottom pagination) */
        navigate_input_string("HiBy R1");
        int64_t t0 = now_ms();
        while (now_ms() - t0 < 8000) {
            app_tick_cb(NULL);
            lv_timer_handler();
            usleep(16000);
            if (now_ms() - t0 > 600 && !shelf_webview_is_loading(g_wv)) break;
        }
        host_advance(250);
        int sx = 0, sy = 0, cw = 0, ch = 0;
        shelf_webview_get_scroll(g_wv, &sx, &sy, &cw, &ch);
        fprintf(stderr, "PREVIEW Bing: url=%s title=%s content=%dx%d\n",
                shelf_webview_get_url(g_wv), shelf_webview_get_title(g_wv), cw, ch);
        host_save_raw(preview_dir, "web_bing_top.raw");
        if (ch > VIEW_H) {
            shelf_webview_scroll_to(g_wv, 0, ch - VIEW_H);
            if (g_view_img) lv_obj_invalidate(g_view_img);
            host_advance(120);
            host_save_raw(preview_dir, "web_bing_bot.raw");
        }

        /* Live Baidu Baike test (tests automatic wapbaike fallback + rem polyfill!) */
        navigate_input_string("https://baike.baidu.com/item/Linux");
        t0 = now_ms();
        while (now_ms() - t0 < 10000) {
            app_tick_cb(NULL);
            lv_timer_handler();
            usleep(16000);
            if (now_ms() - t0 > 600 && !shelf_webview_is_loading(g_wv)) break;
        }
        host_advance(300);
        shelf_webview_get_scroll(g_wv, &sx, &sy, &cw, &ch);
        fprintf(stderr, "PREVIEW Baike: url=%s title=%s content=%dx%d\n",
                shelf_webview_get_url(g_wv), shelf_webview_get_title(g_wv), cw, ch);
        host_save_raw(preview_dir, "web_baike.raw");

        g_quit_req = true;
    }
#endif

    while (!g_quit_req) {
        lv_timer_handler();
        usleep(3000);
    }

    shelf_webview_destroy(g_wv);
    return 0;
}
