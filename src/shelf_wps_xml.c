#define _GNU_SOURCE
#include "shelf_wps_xml.h"
#include "shelf_lyrics_view.h"
#include "shelf_ui_config.h"
#include "shelf.h"
#include "shelf_audio.h"
#include "shelf_image.h"

#include "lv_xml.h"
#include "lv_xml_compat.h"
#include "lvgl/src/misc/lv_anim_timeline.h"
#include "lvgl/src/misc/lv_anim_timeline_private.h"
#include "misc/cache/instance/lv_image_cache.h"

#include <dirent.h>
#include <errno.h>
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#define XML_COMPONENT "compas_player_layout"
#define XML_MAX_LAYOUTS 48
#define XML_LYRIC_SLOTS 7
#define XML_LYRIC_STEP 48

typedef struct {
    char path[640];
    char title[96];
    char preview[640];
} xml_layout_t;

static bool g_xml_ready;
static xml_layout_t g_layouts[XML_MAX_LAYOUTS];
static int g_layout_count;
static bool g_layouts_scanned;
static char g_selected[640];
static bool g_selected_loaded;
static bool g_component_registered;

/* Shared Compas-equivalent non-local styles. Because they are non-local, any
 * XML inline style attribute automatically outranks them while preventing
 * LVGL's light-theme defaults from bleeding into Compas layouts. */
static lv_style_t s_text_primary;
static lv_style_t s_text_muted;
static lv_style_t s_icon_tint;
static lv_style_t s_surface;
static lv_style_t s_slider_main;
static lv_style_t s_slider_ind;
static lv_style_t s_slider_knob;
static lv_style_t s_arc_main;
static lv_style_t s_arc_ind;
static lv_style_t s_arc_knob;
static bool s_styles_ready;
static bool s_styles_dark_backdrop = true;

typedef struct {
    lv_obj_t * obj;
    bool saved;
    int32_t x, y, w, h;
    int32_t tx, ty;
    int32_t cx, cy, cw, ch;
    int32_t pad_left, pad_right;
    int32_t text_w;
    lv_text_align_t align;
    lv_text_align_t resolved_align;
    bool has_align;
} xml_saved_geom_t;

#define XML_MAX_ALIGN_ANIMS 8

typedef struct {
    lv_obj_t * target;
    lv_style_selector_t selector;
    lv_text_align_t initial_align;
    lv_text_align_t target_align;
    int32_t normal_pad_left;
    int32_t pad_right;
    uint32_t delay;
    uint32_t duration;
    bool has_width_anim;
    int32_t w_start;
    int32_t w_end;
    /* Per-run runtime state */
    bool in_flight;
    bool run_from_is_align;
    lv_text_align_t run_from_align;
    int32_t run_from_off;
    lv_text_align_t run_to_align;
    int32_t run_text_w;
    int32_t run_w_start;
    int32_t run_w_end;
} xml_align_anim_t;

typedef enum {
    XML_SEEK_NONE = 0,
    XML_SEEK_BARS,
    XML_SEEK_ENVELOPE,
    XML_SEEK_HALF,
    XML_SEEK_GRADIENT,
} xml_seek_style_t;

typedef struct {
    lv_obj_t * card;
    lv_obj_t * cover;
    lv_obj_t * cover_fade;
    lv_obj_t * title;
    lv_obj_t * artist;
    lv_obj_t * album;
    lv_obj_t * play;
    lv_obj_t * prev;
    lv_obj_t * next;
    lv_obj_t * order;
    lv_obj_t * more;
    lv_obj_t * dismiss;
    lv_obj_t * dismiss_icon;
    lv_obj_t * progress;
    lv_obj_t * pos;
    lv_obj_t * dur;
    lv_obj_t * song_count;
    lv_obj_t * format;
    lv_obj_t * quality;
    lv_obj_t * favorite;
    lv_obj_t * favorite_icon;
    lv_obj_t * lyrics_area;
    lv_obj_t * lyrics_active;
    lv_obj_t * lyrics_dim;
    lv_obj_t * lyrics_backdrop;
    lv_obj_t * lyrics_toggle;
    lv_obj_t * cover_thumbnail;
    lv_obj_t * background;
    lv_obj_t * overlay;
    lv_obj_t * play_circle;
    lv_obj_t * transport_color;
    shelf_lyrics_view_t * lyrics_view;
    bool lyrics_owned;
    bool lyrics_has_normal_color;
    lv_color_t lyrics_normal_color;
    bool lyrics_has_active_color;
    lv_color_t lyrics_active_color;
    lv_text_align_t lyrics_align;
    char lyrics_key[800];
    int lyrics_start;
    int lyrics_active_idx;
    bool lyrics_open;
    bool lyrics_animating;
    bool lyrics_content_hidden;
    int compact_progress;
    xml_seek_style_t seek_style;
    uint8_t seek_bins[72];
    uint32_t seek_seed;
    char title_cache[256];
    char artist_cache[160];
    char album_cache[160];
    char format_cache[32];
    char mode_cache[24];
    char pos_cache[16];
    char dur_cache[16];
    char song_cache[24];
    char cover_key[900];
    int progress_cache;
    int play_state;
    int fav_state;
    uint64_t last_dur_ms;
    uint32_t quality_color_cache;
    bool quality_filled_cache;
    bool quality_dark_cache;
    bool quality_styled;
    bool progress_valid;
    bool quality_valid;
    bool quality_hidden;
    xml_saved_geom_t compact_saved[4];
    bool compact_applied;
} xml_roles_t;

struct shelf_wps_xml {
    lv_obj_t * root;
    lv_obj_t * xml_root;
    lv_obj_t * bg_img;
    uint16_t * bg_pixels;
    lv_image_dsc_t bg_dsc;
    uint16_t * full_pixels;
    lv_image_dsc_t full_dsc;
    uint8_t * fade_pixels;
    lv_image_dsc_t fade_dsc;
    lv_obj_t * fade_overlay;
    bool root_deleted;
    bool full_active;
    bool root_is_opaque_flat;
    lv_color_t root_flat_color;
    bool lyrics_enabled;
    shelf_wps_xml_ops_t ops;
    xml_roles_t roles;
    lv_anim_timeline_t * open_tl;
    lv_anim_timeline_t * close_tl;
    xml_align_anim_t open_aligns[XML_MAX_ALIGN_ANIMS];
    int open_align_cnt;
    xml_align_anim_t close_aligns[XML_MAX_ALIGN_ANIMS];
    int close_align_cnt;
    lv_timer_t * lyrics_finish_timer;
    char path[640];
};

static void xml_styles_apply_polarity(bool dark_backdrop, bool force)
{
    if (!force && s_styles_dark_backdrop == dark_backdrop) return;
    lv_color_t primary = lv_color_hex(dark_backdrop ? 0xF2F3F4 : 0x1D1B20);
    lv_color_t muted = lv_color_hex(dark_backdrop ? 0xB8C0CC : 0x49454F);
    lv_color_t track = lv_color_hex(dark_backdrop ? 0xFFFFFF : 0x1D1B20);
    lv_color_t accent = lv_color_hex(dark_backdrop ? 0xFFFFFF : 0x67508C);

    lv_style_set_text_color(&s_text_primary, primary);
    lv_style_set_text_color(&s_text_muted, muted);
    lv_style_set_image_recolor(&s_icon_tint, primary);
    lv_style_set_image_recolor_opa(&s_icon_tint, dark_backdrop ? LV_OPA_TRANSP : LV_OPA_COVER);
    lv_style_set_bg_color(&s_slider_main, track);
    lv_style_set_bg_opa(&s_slider_main, LV_OPA_40);
    lv_style_set_bg_color(&s_slider_ind, accent);
    lv_style_set_bg_opa(&s_slider_ind, LV_OPA_COVER);
    lv_style_set_bg_color(&s_slider_knob, accent);
    lv_style_set_bg_opa(&s_slider_knob, LV_OPA_COVER);
    lv_style_set_arc_color(&s_arc_main, track);
    lv_style_set_arc_opa(&s_arc_main, LV_OPA_40);
    lv_style_set_arc_color(&s_arc_ind, accent);
    lv_style_set_arc_opa(&s_arc_ind, LV_OPA_COVER);
    lv_style_set_bg_color(&s_arc_knob, accent);
    lv_style_set_bg_opa(&s_arc_knob, LV_OPA_COVER);

    s_styles_dark_backdrop = dark_backdrop;
    lv_obj_report_style_change(&s_text_primary);
    lv_obj_report_style_change(&s_text_muted);
    lv_obj_report_style_change(&s_icon_tint);
    lv_obj_report_style_change(&s_slider_main);
    lv_obj_report_style_change(&s_slider_ind);
    lv_obj_report_style_change(&s_slider_knob);
    lv_obj_report_style_change(&s_arc_main);
    lv_obj_report_style_change(&s_arc_ind);
    lv_obj_report_style_change(&s_arc_knob);
}

static void xml_styles_init(void)
{
    if (s_styles_ready) return;
    s_styles_ready = true;
    lv_style_init(&s_text_primary);
    lv_style_init(&s_text_muted);
    lv_style_init(&s_icon_tint);
    lv_style_init(&s_surface);
    lv_style_init(&s_slider_main);
    lv_style_init(&s_slider_ind);
    lv_style_init(&s_slider_knob);
    lv_style_init(&s_arc_main);
    lv_style_init(&s_arc_ind);
    lv_style_init(&s_arc_knob);

    lv_style_set_bg_color(&s_surface, lv_color_hex(0x090D11));
    lv_style_set_pad_all(&s_slider_knob, 2);
    lv_style_set_radius(&s_slider_knob, LV_RADIUS_CIRCLE);
    lv_style_set_arc_rounded(&s_arc_ind, true);
    lv_style_set_border_width(&s_arc_knob, 0);
    lv_style_set_pad_all(&s_arc_knob, 4);

    xml_styles_apply_polarity(true, true);
}

static bool xml_color_is_dark(lv_color_t c)
{
    uint32_t rgb = lv_color_to_u32(c);
    uint32_t r = (rgb >> 16) & 0xFFu;
    uint32_t g = (rgb >> 8) & 0xFFu;
    uint32_t b = rgb & 0xFFu;
    uint32_t lum = (r * 299u + g * 587u + b * 114u) / 1000u;
    return lum < 145u;
}

static void xml_action_noop(lv_event_t * e)
{
    (void) e;
}

static void xml_find_preview_file(const char * xml_path, char * out, size_t cap)
{
    out[0] = '\0';
    if (!xml_path || !xml_path[0]) return;
    size_t len = strlen(xml_path);
    char cand[700];
    struct stat st;

    /* 1. Compas standard: <stem>.png or <stem>.jpg alongside <stem>.xml */
    if (len > 4 && strcasecmp(xml_path + len - 4, ".xml") == 0) {
        size_t stem = len - 4;
        if (stem + 5 < sizeof(cand)) {
            static const char * const exts[] = { ".png", ".jpg", ".jpeg" };
            for (int i = 0; i < 3; i++) {
                memcpy(cand, xml_path, stem);
                snprintf(cand + stem, sizeof(cand) - stem, "%s", exts[i]);
                if (stat(cand, &st) == 0 && S_ISREG(st.st_mode)) {
                    snprintf(out, cap, "%s", cand);
                    return;
                }
            }
        }
    }

    /* 2. Fallback: preview.png / preview.jpg in layout dir or plugin parent dir */
    const char * slash = strrchr(xml_path, '/');
    if (slash && slash > xml_path) {
        size_t dlen = (size_t) (slash - xml_path);
        static const char * const names[] = { "preview.png", "preview.jpg" };
        for (int i = 0; i < 2; i++) {
            snprintf(cand, sizeof(cand), "%.*s/%s", (int) dlen, xml_path, names[i]);
            if (stat(cand, &st) == 0 && S_ISREG(st.st_mode)) {
                snprintf(out, cap, "%s", cand);
                return;
            }
        }
        /* Check parent plugin directory */
        const char * pslash = NULL;
        for (const char * q = slash - 1; q >= xml_path; q--) {
            if (*q == '/') { pslash = q; break; }
        }
        if (pslash && pslash > xml_path) {
            size_t pdlen = (size_t) (pslash - xml_path);
            for (int i = 0; i < 2; i++) {
                snprintf(cand, sizeof(cand), "%.*s/%s", (int) pdlen, xml_path, names[i]);
                if (stat(cand, &st) == 0 && S_ISREG(st.st_mode)) {
                    snprintf(out, cap, "%s", cand);
                    return;
                }
            }
        }
    }
}

static void xml_add_layout(const char * path, const char * plugin)
{
    if (g_layout_count >= XML_MAX_LAYOUTS) return;
    for (int i = 0; i < g_layout_count; i++)
        if (strcmp(g_layouts[i].path, path) == 0) return;
    xml_layout_t * l = &g_layouts[g_layout_count];
    snprintf(l->path, sizeof(l->path), "%s", path);
    snprintf(l->title, sizeof(l->title), "%s", plugin && plugin[0] ? plugin : "Compas");
    xml_find_preview_file(path, l->preview, sizeof(l->preview));
    g_layout_count++;
}

static bool xml_is_variant(const char * name)
{
    size_t n = strlen(name);
    for (size_t i = 0; i + 5 < n; i++) {
        if ((name[i] == '_' || name[i] == '@') && name[i + 1] >= '0' &&
            name[i + 1] <= '9') {
            const char * p = name + i + 1;
            while (*p >= '0' && *p <= '9') p++;
            if (*p == 'x') return true;
        }
    }
    return false;
}

static void xml_scan_plugins(const char * root)
{
    if (!root || !root[0]) return;
    DIR * d = opendir(root);
    if (!d) return;
    struct dirent * e;
    while ((e = readdir(d)) != NULL) {
        if (e->d_name[0] == '.') continue;
        char pdir[768], ldir[812];
        snprintf(pdir, sizeof(pdir), "%s/%s", root, e->d_name);
        snprintf(ldir, sizeof(ldir), "%s/player_layouts", pdir);
        DIR * ld = opendir(ldir);
        if (!ld) continue;
        struct dirent * le;
        while ((le = readdir(ld)) != NULL) {
            size_t n = strlen(le->d_name);
            if (n < 5 || strcasecmp(le->d_name + n - 4, ".xml") != 0) continue;
            if (xml_is_variant(le->d_name)) continue;
            char full[1024];
            snprintf(full, sizeof(full), "%s/%s", ldir, le->d_name);
            struct stat st;
            if (stat(full, &st) != 0 || !S_ISREG(st.st_mode)) continue;
            xml_add_layout(full, e->d_name);
        }
        closedir(ld);
    }
    closedir(d);
}

void shelf_wps_xml_init(void)
{
    if (g_xml_ready) return;
    g_xml_ready = true;
    xml_styles_init();
    lv_xml_init();
    lv_font_t * f14 = g_font_14 ? g_font_14 : g_font_12;
    lv_font_t * f18 = g_font_18 ? g_font_18 : f14;
    lv_font_t * f24 = g_font_24 ? g_font_24 : f18;
    lv_font_t * f30 = g_font_30 ? g_font_30 : f24;
    lv_xml_register_font(NULL, "player_title", f30);
    lv_xml_register_font(NULL, "player_meta", f18);
    lv_xml_register_font(NULL, "font_16", f14);
    lv_xml_register_font(NULL, "font_20", f18);
    lv_xml_register_font(NULL, "font_22", f24);
    lv_xml_register_font(NULL, "font_28", f30);
    lv_xml_register_font(NULL, "lv_font_default", f14);
    lv_xml_register_const(NULL, "screen_w", "480");
    lv_xml_register_const(NULL, "screen_h", "800");
    lv_xml_register_const(NULL, "compas_lyrics_enabled", "true");
    lv_xml_register_const(NULL, "compas_artist_action", "library");
    lv_xml_register_const(NULL, "compas_album_action", "library");
    lv_xml_register_const(NULL, "compas_scrim_top_end", "150");
    lv_xml_register_const(NULL, "compas_scrim_top_opa", "139");
    lv_xml_register_const(NULL, "compas_scrim_bottom_start", "311");
    lv_xml_register_const(NULL, "compas_scrim_bottom_end", "609");
    lv_xml_register_const(NULL, "compas_scrim_bottom_opa", "225");
    lv_xml_register_const(NULL, "compas_scrim_color", "0x000000");
    lv_xml_register_const(NULL, "compas_scrim_base_fade", "false");
    lv_xml_register_event_cb(NULL, "compas_action", xml_action_noop);
}

int shelf_wps_xml_scan(void)
{
    if (g_layouts_scanned) return g_layout_count;
    g_layouts_scanned = true;
    g_layout_count = 0;
    const char * root = getenv("SHELF_ROOT");
    char card[640] = "";
    char opt[768] = "";
    if (root && root[0]) {
        snprintf(opt, sizeof(opt), "%s/Themes", root);
        xml_scan_plugins(opt);
        snprintf(opt, sizeof(opt), "%s/.plugins", root);
        xml_scan_plugins(opt);
    }
    xml_scan_plugins("/card/Themes");
    xml_scan_plugins("/card/.plugins");
    if (root && root[0]) {
        snprintf(card, sizeof(card), "%s/player_layouts", root);
        DIR * d = opendir(card);
        if (d) {
            struct dirent * e;
            while ((e = readdir(d)) != NULL) {
                size_t n = strlen(e->d_name);
                if (n < 5 || strcasecmp(e->d_name + n - 4, ".xml") != 0) continue;
                if (xml_is_variant(e->d_name)) continue;
                char full[1024];
                snprintf(full, sizeof(full), "%s/%s", card, e->d_name);
                xml_add_layout(full, "Shelf");
            }
            closedir(d);
        }
    }
    return g_layout_count;
}

int shelf_wps_xml_count(void)
{
    return shelf_wps_xml_scan();
}

const char * shelf_wps_xml_layout_path(int index)
{
    shelf_wps_xml_scan();
    if (index < 0 || index >= g_layout_count) return "";
    return g_layouts[index].path;
}

const char * shelf_wps_xml_layout_title(int index)
{
    shelf_wps_xml_scan();
    if (index < 0 || index >= g_layout_count) return "";
    return g_layouts[index].title;
}

const char * shelf_wps_xml_layout_preview(int index)
{
    shelf_wps_xml_scan();
    if (index < 0 || index >= g_layout_count) return "";
    return g_layouts[index].preview;
}

const char * shelf_wps_xml_find_title(const char * xml_path)
{
    shelf_wps_xml_scan();
    if (!xml_path || !xml_path[0]) return "";
    for (int i = 0; i < g_layout_count; i++) {
        if (strcmp(g_layouts[i].path, xml_path) == 0)
            return g_layouts[i].title;
    }
    return "";
}

const char * shelf_wps_xml_find_preview(const char * xml_path)
{
    shelf_wps_xml_scan();
    if (!xml_path || !xml_path[0]) return "";
    for (int i = 0; i < g_layout_count; i++) {
        if (strcmp(g_layouts[i].path, xml_path) == 0)
            return g_layouts[i].preview;
    }
    return "";
}

static void xml_selected_load(void)
{
    if (g_selected_loaded) return;
    g_selected_loaded = true;
    g_selected[0] = '\0';
    char path[512];
    shelf_path(path, sizeof(path), "/wps_xml.cfg");
    FILE * f = fopen(path, "r");
    if (!f) return;
    char line[768];
    while (fgets(line, sizeof(line), f)) {
        char * nl = strpbrk(line, "\r\n");
        if (nl) *nl = '\0';
        if (strncmp(line, "layout=", 7) == 0)
            snprintf(g_selected, sizeof(g_selected), "%s", line + 7);
    }
    fclose(f);
}

const char * shelf_wps_xml_selected(void)
{
    xml_selected_load();
    return g_selected;
}

void shelf_wps_xml_select(const char * path)
{
    xml_selected_load();
    g_selected[0] = '\0';
    if (path && path[0]) snprintf(g_selected, sizeof(g_selected), "%s", path);
    char cfg[512], tmp[540];
    shelf_path(cfg, sizeof(cfg), "/wps_xml.cfg");
    snprintf(tmp, sizeof(tmp), "%s.tmp", cfg);
    FILE * f = fopen(tmp, "w");
    if (!f) return;
    if (g_selected[0]) fprintf(f, "layout=%s\n", g_selected);
    fclose(f);
    rename(tmp, cfg);
}

static lv_obj_t * role(lv_obj_t * root, const char * name)
{
    return lv_obj_find_by_name(root, name);
}

static void icon_src(const char * name, char * out, size_t cap)
{
    char p[512];
    shelf_path(p, sizeof(p), "/assets/icons");
    snprintf(out, cap, "S:%s/%s.png", p, name);
}

static void register_xml_image(lv_xml_component_scope_t * scope, const char * alias,
                               const char * icon)
{
    char src[640];
    icon_src(icon, src, sizeof(src));
    lv_xml_register_image(scope, alias, src);
}

static void register_builtin_images(lv_xml_component_scope_t * scope)
{
    static const struct { const char * alias; const char * icon; } map[] = {
        {"default_cover", "music_note"},
        {"btn_play", "play_arrow_fill"}, {"btn_play_s", "play_arrow_fill"},
        {"btn_pause", "pause_fill"}, {"btn_pause_s", "pause_fill"},
        {"btn_prev", "skip_previous_fill"}, {"btn_prev_s", "skip_previous_fill"},
        {"btn_next", "skip_next_fill"}, {"btn_next_s", "skip_next_fill"},
        {"ic_more", "more_vert"}, {"ic_more_s", "more_vert"},
        {"collect_out", "favorite"}, {"collect_out_s", "favorite"},
        {"collect_in", "favorite_fill"},
        {"quality_waveform", "waves"},
        {"order", "list"}, {"order_s", "list"},
        {"loop", "repeat"}, {"loop_s", "repeat"},
        {"single", "repeat_one"}, {"single_s", "repeat_one"},
        {"random", "shuffle"}, {"random_s", "shuffle"},
        {"btn_back", "arrow_back"},
        {"speed", "graphic_eq"}, {"speed_s", "graphic_eq"},
        {"topbar_bg", "album"}, {"bottom_panel", "album"},
        {"progress", "album"}, {"progress_bg", "album"},
        {"dlna", "album"},
    };
    for (size_t i = 0; i < sizeof(map) / sizeof(map[0]); i++)
        register_xml_image(scope, map[i].alias, map[i].icon);
}

static void register_layout_folder_images(lv_xml_component_scope_t * scope,
                                          const char * xml_path)
{
    char dir[768];
    snprintf(dir, sizeof(dir), "%s", xml_path);
    char * slash = strrchr(dir, '/');
    if (slash) *slash = '\0';
    const char * base = xml_path;
    if (slash) base = xml_path + (slash - dir) + 1;
    char stem[256];
    snprintf(stem, sizeof(stem), "%s", base);
    char * sdot = strrchr(stem, '.');
    if (sdot) *sdot = '\0';
    char folder[832];
    snprintf(folder, sizeof(folder), "%s/%s", dir, stem);
    DIR * d = opendir(folder);
    if (!d) return;
    struct dirent * e;
    while ((e = readdir(d)) != NULL) {
        size_t n = strlen(e->d_name);
        if (n < 5 || strcasecmp(e->d_name + n - 4, ".png") != 0) continue;
        char name[256], src[900];
        snprintf(name, sizeof(name), "%.*s", (int) (n - 4), e->d_name);
        snprintf(src, sizeof(src), "S:%s/%s", folder, e->d_name);
        lv_xml_register_image(scope, name, src);
    }
    closedir(d);
}

static void bind_click(lv_obj_t * obj, lv_event_cb_t cb, void * user)
{
    if (!obj) return;
    lv_obj_add_flag(obj, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(obj, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_add_event_cb(obj, cb, LV_EVENT_SHORT_CLICKED, user);
}

static void xml_cover_cb(lv_event_t * e)
{
    lv_event_stop_bubbling(e);
    shelf_wps_xml_t * x = (shelf_wps_xml_t *) lv_event_get_user_data(e);
    if (x && !x->root_deleted && x->ops.cover_clicked)
        x->ops.cover_clicked(x->ops.user);
}

static void xml_play_cb(lv_event_t * e)
{
    lv_event_stop_bubbling(e);
    shelf_wps_xml_t * x = (shelf_wps_xml_t *) lv_event_get_user_data(e);
    if (x && !x->root_deleted && x->ops.play) x->ops.play(x->ops.user);
}

static void xml_prev_cb(lv_event_t * e)
{
    lv_event_stop_bubbling(e);
    shelf_wps_xml_t * x = (shelf_wps_xml_t *) lv_event_get_user_data(e);
    if (x && !x->root_deleted && x->ops.prev) x->ops.prev(x->ops.user);
}

static void xml_next_cb(lv_event_t * e)
{
    lv_event_stop_bubbling(e);
    shelf_wps_xml_t * x = (shelf_wps_xml_t *) lv_event_get_user_data(e);
    if (x && !x->root_deleted && x->ops.next) x->ops.next(x->ops.user);
}

static void xml_order_cb(lv_event_t * e)
{
    lv_event_stop_bubbling(e);
    shelf_wps_xml_t * x = (shelf_wps_xml_t *) lv_event_get_user_data(e);
    if (x && !x->root_deleted && x->ops.order) x->ops.order(x->ops.user);
}

static void xml_favorite_cb(lv_event_t * e)
{
    lv_event_stop_bubbling(e);
    shelf_wps_xml_t * x = (shelf_wps_xml_t *) lv_event_get_user_data(e);
    if (x && !x->root_deleted && x->ops.favorite) x->ops.favorite(x->ops.user);
}

static void xml_more_cb(lv_event_t * e)
{
    lv_event_stop_bubbling(e);
    shelf_wps_xml_t * x = (shelf_wps_xml_t *) lv_event_get_user_data(e);
    if (x && !x->root_deleted && x->ops.more) x->ops.more(x->ops.user);
}

static void xml_dismiss_cb(lv_event_t * e)
{
    lv_event_stop_bubbling(e);
    shelf_wps_xml_t * x = (shelf_wps_xml_t *) lv_event_get_user_data(e);
    if (!x || x->root_deleted) return;
    if (x->roles.lyrics_open) {
        if (x->ops.cover_clicked) x->ops.cover_clicked(x->ops.user);
        return;
    }
    if (x->ops.dismiss) x->ops.dismiss(x->ops.user);
}

static void xml_seek_cb(lv_event_t * e)
{
    shelf_wps_xml_t * x = (shelf_wps_xml_t *) lv_event_get_user_data(e);
    if (!x || x->root_deleted) return;
    lv_event_code_t code = lv_event_get_code(e);
    lv_obj_t * slider = (lv_obj_t *) lv_event_get_target(e);
    int v = 0;
    if (lv_obj_check_type(slider, &lv_arc_class))
        v = (int) lv_arc_get_value(slider);
    else
        v = (int) lv_slider_get_value(slider);
    if (v < 0) v = 0;
    if (v > 100) v = 100;
    uint64_t dur = x->roles.last_dur_ms;
    if (dur == 0) {
        shelf_audio_state_t st;
        if (shelf_audio_read_state(&st)) dur = st.duration_ms;
    }
    if (dur == 0) return;
    uint64_t target_ms = dur * (uint64_t) v / 100u;
    if (code == LV_EVENT_VALUE_CHANGED) {
        if (x->roles.pos) {
            char tbuf[16];
            shelf_audio_format_time(target_ms, tbuf, sizeof(tbuf));
            lv_label_set_text(x->roles.pos, tbuf);
            snprintf(x->roles.pos_cache, sizeof(x->roles.pos_cache), "%s", tbuf);
        }
        return;
    }
    if (x->ops.seek) x->ops.seek(x->ops.user, target_ms);
}

static void xml_compact_anim_exec(void * var, int32_t v);
static void xml_align_anim_exec(void * var, int32_t v);

static void xml_align_anims_cancel(shelf_wps_xml_t * x)
{
    if (!x) return;
    for (int i = 0; i < x->open_align_cnt; i++) {
        lv_anim_delete(&x->open_aligns[i], xml_align_anim_exec);
        x->open_aligns[i].in_flight = false;
    }
    for (int i = 0; i < x->close_align_cnt; i++) {
        lv_anim_delete(&x->close_aligns[i], xml_align_anim_exec);
        x->close_aligns[i].in_flight = false;
    }
}

static void xml_detach_runtime_before_delete(shelf_wps_xml_t * x)
{
    if (!x || x->root_deleted) return;
    lv_anim_delete(x, xml_compact_anim_exec);
    xml_align_anims_cancel(x);
    if (x->lyrics_finish_timer) {
        lv_timer_delete(x->lyrics_finish_timer);
        x->lyrics_finish_timer = NULL;
    }
    if (x->open_tl) lv_anim_timeline_pause(x->open_tl);
    if (x->close_tl) lv_anim_timeline_pause(x->close_tl);

    /* Remove ALL event callbacks referencing `x` BEFORE `x` is freed!
     * Otherwise LVGL fires xml_root_delete_cb or xml_waveform_draw_cb with a
     * dangling `x` pointer during app-close / lv_obj_delete -> SIGSEGV! */
    if (x->root)
        lv_obj_remove_event_cb_with_user_data(x->root, NULL, x);
    lv_obj_t * cbs[] = {
        x->roles.card, x->roles.cover_thumbnail, x->roles.lyrics_toggle,
        x->roles.lyrics_area, x->roles.play, x->roles.play_circle,
        x->roles.prev, x->roles.next, x->roles.order, x->roles.more,
        x->roles.dismiss, x->roles.progress,
    };
    for (size_t i = 0; i < sizeof(cbs) / sizeof(cbs[0]); i++) {
        if (cbs[i]) lv_obj_remove_event_cb_with_user_data(cbs[i], NULL, x);
    }

    if (x->roles.lyrics_view) {
        shelf_lyrics_view_destroy(x->roles.lyrics_view);
        x->roles.lyrics_view = NULL;
    }
    if (x->bg_img) lv_image_set_src(x->bg_img, NULL);
    if (x->roles.background) lv_image_set_src(x->roles.background, NULL);
    if (x->roles.cover) lv_image_set_src(x->roles.cover, NULL);
    if (x->roles.cover_thumbnail) lv_image_set_src(x->roles.cover_thumbnail, NULL);
    if (x->fade_overlay) lv_image_set_src(x->fade_overlay, NULL);
    lv_image_cache_drop(&x->bg_dsc);
    lv_image_cache_drop(&x->full_dsc);
    lv_image_cache_drop(&x->fade_dsc);
    x->root_deleted = true;
    x->root = NULL;
    x->xml_root = NULL;
    x->bg_img = NULL;
    x->fade_overlay = NULL;
    x->open_tl = NULL;
    x->close_tl = NULL;
    memset(&x->roles, 0, sizeof(x->roles));
}

static void xml_root_delete_cb(lv_event_t * e)
{
    if (lv_event_get_code(e) != LV_EVENT_DELETE) return;
    shelf_wps_xml_t * x = (shelf_wps_xml_t *) lv_event_get_user_data(e);
    if (!x || x->root_deleted) return;
    /* In LVGL 9, all children and XML timelines attached to x->xml_root are
     * ALREADY deleted before parent LV_EVENT_DELETE fires. Never touch child
     * widgets or open_tl/close_tl here! */
    lv_anim_delete(x, xml_compact_anim_exec);
    xml_align_anims_cancel(x);
    if (x->lyrics_finish_timer) {
        lv_timer_delete(x->lyrics_finish_timer);
        x->lyrics_finish_timer = NULL;
    }
    if (x->roles.lyrics_view) {
        shelf_lyrics_view_destroy(x->roles.lyrics_view);
        x->roles.lyrics_view = NULL;
    }
    lv_image_cache_drop(&x->bg_dsc);
    lv_image_cache_drop(&x->full_dsc);
    lv_image_cache_drop(&x->fade_dsc);
    x->root_deleted = true;
    x->root = NULL;
    x->xml_root = NULL;
    x->bg_img = NULL;
    x->fade_overlay = NULL;
    x->open_tl = NULL;
    x->close_tl = NULL;
    memset(&x->roles, 0, sizeof(x->roles));
}

static void xml_lyrics_reset(xml_roles_t * r)
{
    r->lyrics_start = -1;
    r->lyrics_active_idx = -2;
    r->lyrics_key[0] = '\0';
}

static void xml_label_if_changed(lv_obj_t * label, const char * text);

static void xml_lyrics_set_content_visible(xml_roles_t * r, bool visible)
{
    if (!r) return;
    r->lyrics_content_hidden = !visible;
    lv_obj_t * vo = shelf_lyrics_view_obj(r->lyrics_view);
    if (vo) {
        if (visible) lv_obj_remove_flag(vo, LV_OBJ_FLAG_HIDDEN);
        else lv_obj_add_flag(vo, LV_OBJ_FLAG_HIDDEN);
    }
}

static void xml_lyrics_layout_slots(xml_roles_t * r)
{
    if (!r->lyrics_area || !r->lyrics_view) return;
    lv_obj_update_layout(r->lyrics_area);
    int w = (int) lv_obj_get_width(r->lyrics_area);
    int h = (int) lv_obj_get_height(r->lyrics_area);
    if (w <= 80) w = 432;
    if (h <= 80) h = 420;
    shelf_lyrics_view_set_geometry(r->lyrics_view, 0, 0, w, h);
    shelf_lyrics_view_recenter(r->lyrics_view, false);
}

static void xml_lyrics_refresh(xml_roles_t * r, const shelf_wps_xml_state_t * state)
{
    if (!r->lyrics_area) return;
    const shelf_lyrics_t * lyrics = state->lyrics;
    const char * key = state->lyrics_key ? state->lyrics_key : "";

    lv_color_t active_c = r->lyrics_has_active_color
        ? r->lyrics_active_color
        : lv_color_hex(s_styles_dark_backdrop ? 0xFFFFFF : 0x1D1B20);
    lv_color_t normal_c = r->lyrics_has_normal_color
        ? r->lyrics_normal_color
        : lv_color_hex(s_styles_dark_backdrop ? 0xD0D6E0 : 0x49454F);
    int area_h = (int) lv_obj_get_height(r->lyrics_area);

    if (r->lyrics_view) {
        shelf_lyrics_view_set_style(r->lyrics_view, active_c, normal_c,
                                    r->lyrics_align, area_h >= 420);
        shelf_lyrics_view_set_lyrics(r->lyrics_view, lyrics, key,
                                     (lyrics && lyrics->count == 0) ? "暂无歌词" : "暂无歌词");
        if (lyrics && lyrics->count > 0)
            shelf_lyrics_view_update_pos(r->lyrics_view, lyrics, state->position_ms, true);
    }

    if (r->lyrics_active) {
        int active = (lyrics && lyrics->synced) ? shelf_lyrics_line_at(lyrics, state->position_ms) : -1;
        char buf[384] = "";
        if (lyrics && active >= 0 && active < lyrics->count) {
            const shelf_lyric_line_t * ln = &lyrics->lines[active];
            if (ln->sub_count >= 2 && ln->sub[0] && ln->sub[1])
                snprintf(buf, sizeof(buf), "%s\n%s", ln->sub[0], ln->sub[1]);
            else if (ln->text)
                snprintf(buf, sizeof(buf), "%s", ln->text);
        }
        xml_label_if_changed(r->lyrics_active, buf);
    }
}

static int32_t xml_align_offset(lv_text_align_t align, int32_t w, int32_t text_w,
                                int32_t pad_l, int32_t pad_r)
{
    int32_t avail = w - pad_l - pad_r - text_w;
    if (avail < 0) avail = 0;
    if (align == LV_TEXT_ALIGN_CENTER) return avail / 2;
    if (align == LV_TEXT_ALIGN_RIGHT) return avail;
    return 0;
}

static int32_t xml_measure_label_text_w(lv_obj_t * lbl)
{
    if (!lbl || !lv_obj_check_type(lbl, &lv_label_class)) return 0;
    const char * txt = lv_label_get_text(lbl);
    if (!txt || !txt[0]) return 0;
    const lv_font_t * font = lv_obj_get_style_text_font(lbl, 0);
    if (!font) return 0;
    lv_point_t sz;
    lv_text_get_size(&sz, txt, font,
                     lv_obj_get_style_text_letter_space(lbl, 0),
                     lv_obj_get_style_text_line_space(lbl, 0),
                     LV_COORD_MAX, LV_TEXT_FLAG_EXPAND);
    return sz.x;
}

static void xml_noop_custom_exec_cb(lv_anim_t * a, int32_t v)
{
    (void) a;
    (void) v;
}

static void xml_align_anim_exec(void * var, int32_t v)
{
    xml_align_anim_t * aa = (xml_align_anim_t *) var;
    if (!aa || !aa->target) return;
    int32_t w_t = aa->run_w_start + (aa->run_w_end - aa->run_w_start) * v / 1000;
    int32_t from_off = aa->run_from_is_align
        ? xml_align_offset(aa->run_from_align, w_t, aa->run_text_w,
                           aa->normal_pad_left, aa->pad_right)
        : aa->run_from_off;
    int32_t to_off = xml_align_offset(aa->run_to_align, w_t, aa->run_text_w,
                                      aa->normal_pad_left, aa->pad_right);
    int32_t off = from_off + (to_off - from_off) * v / 1000;
    lv_obj_set_style_pad_left(aa->target, aa->normal_pad_left + off, aa->selector);
}

static void xml_align_anims_start(shelf_wps_xml_t * x, bool open)
{
    if (!x) return;
    bool reverse_open = (!open && !x->close_tl);
    xml_align_anim_t * arr = (open || reverse_open) ? x->open_aligns : x->close_aligns;
    int cnt = (open || reverse_open) ? x->open_align_cnt : x->close_align_cnt;
    for (int i = 0; i < cnt; i++) {
        xml_align_anim_t * aa = &arr[i];
        if (!aa->target) continue;
        bool was_in_flight = aa->in_flight;
        /* Also check the counterpart timeline array in case an open was
         * interrupted by a close (or vice versa) on the same target label. */
        xml_align_anim_t * other = (arr == x->open_aligns) ? x->close_aligns : x->open_aligns;
        int other_cnt = (arr == x->open_aligns) ? x->close_align_cnt : x->open_align_cnt;
        for (int j = 0; j < other_cnt; j++) {
            if (other[j].target == aa->target) {
                if (other[j].in_flight) was_in_flight = true;
                lv_anim_delete(&other[j], xml_align_anim_exec);
                other[j].in_flight = false;
            }
        }
        lv_anim_delete(aa, xml_align_anim_exec);

        aa->run_text_w = xml_measure_label_text_w(aa->target);
        int32_t cur_w = lv_obj_get_width(aa->target);
        if (aa->has_width_anim) {
            aa->run_w_start = reverse_open ? aa->w_end : aa->w_start;
            aa->run_w_end = reverse_open ? aa->w_start : aa->w_end;
        } else {
            aa->run_w_start = cur_w;
            aa->run_w_end = cur_w;
        }
        aa->run_to_align = reverse_open ? aa->initial_align : aa->target_align;
        if (was_in_flight) {
            aa->run_from_is_align = false;
            aa->run_from_off = lv_obj_get_style_pad_left(aa->target, aa->selector) - aa->normal_pad_left;
        } else {
            aa->run_from_is_align = true;
            aa->run_from_align = (lv_text_align_t) lv_obj_get_style_text_align(aa->target, aa->selector);
        }

        lv_obj_set_style_text_align(aa->target, LV_TEXT_ALIGN_LEFT, aa->selector);
        xml_align_anim_exec(aa, 0);
        aa->in_flight = true;

        lv_anim_t a;
        lv_anim_init(&a);
        lv_anim_set_var(&a, aa);
        lv_anim_set_values(&a, 0, 1000);
        lv_anim_set_delay(&a, aa->delay);
        lv_anim_set_time(&a, aa->duration > 0 ? aa->duration : 260);
        lv_anim_set_path_cb(&a, lv_anim_path_ease_in_out);
        lv_anim_set_exec_cb(&a, xml_align_anim_exec);
        lv_anim_start(&a);
    }
}

static void xml_align_anims_finish(shelf_wps_xml_t * x, bool open)
{
    if (!x) return;
    xml_align_anims_cancel(x);
    bool reverse_open = (!open && !x->close_tl);
    xml_align_anim_t * arr = (open || reverse_open) ? x->open_aligns : x->close_aligns;
    int cnt = (open || reverse_open) ? x->open_align_cnt : x->close_align_cnt;
    for (int i = 0; i < cnt; i++) {
        xml_align_anim_t * aa = &arr[i];
        if (!aa->target) continue;
        lv_obj_set_style_pad_left(aa->target, aa->normal_pad_left, aa->selector);
        lv_obj_set_style_text_align(aa->target,
                                    reverse_open ? aa->initial_align : aa->target_align,
                                    aa->selector);
    }
}

static void xml_prepare_timeline(lv_anim_timeline_t * tl,
                                 xml_align_anim_t * aligns, int * align_cnt)
{
    if (align_cnt) *align_cnt = 0;
    if (!tl) return;
    /* 1. Apply smooth ease-in-out curve to XML spatial/opacity animations that
     *    defaulted to linear in lv_xml_component.c, matching Compas motion.
     * 2. Intercept discrete LV_STYLE_TEXT_ALIGN snaps (e.g. duration=1
     *    center<->left in GalleryPlayer/HibysPlayer and any future Compas
     *    theme) so we smoothly interpolate text inset via pad_left in lockstep
     *    with the label's motion instead of jumping horizontally at t=1ms. */
    for (uint32_t i = 0; i < tl->anim_dsc_cnt; i++) {
        lv_anim_t * a = &tl->anim_dsc[i].anim;
        if (a->duration >= 80 && a->path_cb == lv_anim_path_linear) {
            a->path_cb = lv_anim_path_ease_in_out;
        }
        if (!aligns || !align_cnt || *align_cnt >= XML_MAX_ALIGN_ANIMS) continue;
        if (!a->custom_exec_cb || !a->var) continue;
        uintptr_t sp = (uintptr_t) a->user_data;
        lv_style_prop_t prop = (lv_style_prop_t) ((sp >> 24) & 0xFFu);
        lv_style_selector_t sel = (lv_style_selector_t) (sp & 0x00FFFFFFu);
        if (prop != LV_STYLE_TEXT_ALIGN) continue;
        lv_obj_t * target = (lv_obj_t *) a->var;
        if (!lv_obj_check_type(target, &lv_label_class)) continue;

        xml_align_anim_t * aa = &aligns[*align_cnt];
        memset(aa, 0, sizeof(*aa));
        aa->target = target;
        aa->selector = sel;
        aa->initial_align = (lv_text_align_t) lv_obj_get_style_text_align(target, sel);
        aa->target_align = (lv_text_align_t) a->end_value;
        aa->normal_pad_left = lv_obj_get_style_pad_left(target, sel);
        aa->pad_right = lv_obj_get_style_pad_right(target, sel);
        aa->duration = 260;

        uint32_t best_dur = 0;
        for (uint32_t j = 0; j < tl->anim_dsc_cnt; j++) {
            lv_anim_t * b = &tl->anim_dsc[j].anim;
            if (b->var != target || !b->custom_exec_cb) continue;
            lv_style_prop_t bprop = (lv_style_prop_t) ((((uintptr_t) b->user_data) >> 24) & 0xFFu);
            if (bprop == LV_STYLE_WIDTH && b->duration >= 20) {
                aa->has_width_anim = true;
                aa->w_start = b->start_value;
                aa->w_end = b->end_value;
            }
            if ((bprop == LV_STYLE_TRANSLATE_Y || bprop == LV_STYLE_TRANSLATE_X ||
                 bprop == LV_STYLE_WIDTH || bprop == LV_STYLE_Y || bprop == LV_STYLE_X) &&
                b->duration >= 20 && b->duration >= best_dur) {
                best_dur = b->duration;
                aa->duration = b->duration;
                aa->delay = tl->anim_dsc[j].start_time;
            }
        }
        a->custom_exec_cb = xml_noop_custom_exec_cb;
        (*align_cnt)++;
    }
}

static void xml_seed_waveform_bins(xml_roles_t * r, const char * title)
{
    uint32_t h = 2166136261u;
    if (title) {
        for (const char * p = title; *p; p++) {
            h ^= (uint32_t) (unsigned char) *p;
            h *= 16777619u;
        }
    }
    if (h == r->seek_seed && r->seek_seed != 0) return;
    r->seek_seed = h ? h : 1u;
    uint32_t s = r->seek_seed;
    for (int i = 0; i < 72; i++) {
        s = s * 1664525u + 1013904223u;
        /* Musical envelope: gentler intro/outro, rich dynamic body. */
        double pos = (double) i / 71.0;
        double env = sin(pos * 3.14159265);
        double wave = 0.55 + 0.45 * sin(pos * 19.0 + (double) (r->seek_seed & 15u));
        double rnd = 0.35 + 0.65 * ((double) ((s >> 16) & 0xFFu) / 255.0);
        int amp = (int) lround(255.0 * (0.14 + 0.86 * env * wave * rnd));
        if (amp < 28) amp = 28;
        if (amp > 250) amp = 250;
        r->seek_bins[i] = (uint8_t) amp;
    }
}

static void xml_waveform_draw_cb(lv_event_t * e)
{
    if (lv_event_get_code(e) != LV_EVENT_DRAW_MAIN_END) return;
    shelf_wps_xml_t * x = (shelf_wps_xml_t *) lv_event_get_user_data(e);
    lv_obj_t * slider = (lv_obj_t *) lv_event_get_target(e);
    if (!x || x->root_deleted || !slider) return;
    xml_roles_t * r = &x->roles;
    if (r->seek_style == XML_SEEK_NONE) return;

    lv_area_t bounds;
    lv_obj_get_coords(slider, &bounds);
    int32_t width = lv_area_get_width(&bounds);
    int32_t height = lv_area_get_height(&bounds);
    if (width < 8 || height < 6) return;

    lv_layer_t * layer = lv_event_get_layer(e);
    lv_opa_t obj_opa = layer ? layer->opa : LV_OPA_COVER;
    int32_t min_v = lv_slider_get_min_value(slider);
    int32_t max_v = lv_slider_get_max_value(slider);
    int32_t span = max_v - min_v;
    int32_t val = span > 0 ? lv_slider_get_value(slider) - min_v : 0;
    if (val < 0) val = 0;
    if (val > span) val = span;
    int32_t progress_x = span > 0
        ? bounds.x1 + (int32_t) ((int64_t) (width - 1) * val / span)
        : bounds.x1;

    lv_color_t accent = s_styles_dark_backdrop ? lv_color_hex(0xF5D06B) : lv_color_hex(0x67508C);
    lv_color_t neutral = s_styles_dark_backdrop ? lv_color_hex(0x88909C) : lv_color_hex(0x9A92A8);
    int32_t count = width / 6;
    if (count > 72) count = 72;
    if (count < 8) count = 8;
    int32_t max_h = height - 2;
    int32_t mid_y = bounds.y1 + (height - 1) / 2;
    int32_t baseline = bounds.y2 - 1;

    lv_draw_rect_dsc_t dsc;
    lv_draw_rect_dsc_init(&dsc);
    dsc.radius = (r->seek_style == XML_SEEK_ENVELOPE) ? 1 : 2;
    dsc.bg_opa = obj_opa;

    for (int32_t i = 0; i < count; i++) {
        int bin_idx = (int) (i * 72 / count);
        uint8_t amp = r->seek_bins[bin_idx];
        int32_t bar_h = (max_h * amp + 254) / 255;
        if (bar_h < 3) bar_h = 3;
        if (bar_h > max_h) bar_h = max_h;
        int32_t x1 = bounds.x1 + (int32_t) ((int64_t) i * width / count);
        int32_t x2 = bounds.x1 + (int32_t) ((int64_t) (i + 1) * width / count) - 1;
        int32_t inset = (r->seek_style == XML_SEEK_ENVELOPE) ? 0 : 1;
        x1 += inset;
        x2 -= inset;
        if (x1 > x2) x1 = x2;

        lv_area_t bar;
        if (r->seek_style == XML_SEEK_HALF) {
            bar.x1 = x1; bar.y1 = baseline - bar_h + 1;
            bar.x2 = x2; bar.y2 = baseline;
        } else {
            int32_t top_h = (bar_h + 1) / 2;
            int32_t bot_h = bar_h / 2;
            bar.x1 = x1; bar.y1 = mid_y - top_h + 1;
            bar.x2 = x2; bar.y2 = mid_y + bot_h;
        }
        if (bar.y1 < bounds.y1) bar.y1 = bounds.y1;
        if (bar.y2 > bounds.y2) bar.y2 = bounds.y2;

        bool played = (bar.x2 <= progress_x);
        dsc.bg_color = played ? accent : neutral;
        dsc.bg_opa = played ? obj_opa : (lv_opa_t) ((uint16_t) obj_opa * 150u / 255u);
        lv_draw_rect(layer, &dsc, &bar);
    }

    lv_area_t head = { progress_x - 1, bounds.y1, progress_x + 1, bounds.y2 };
    if (head.x1 < bounds.x1) head.x1 = bounds.x1;
    if (head.x2 > bounds.x2) head.x2 = bounds.x2;
    dsc.bg_color = accent;
    dsc.bg_opa = obj_opa;
    dsc.radius = LV_RADIUS_CIRCLE;
    lv_draw_rect(layer, &dsc, &head);
}

static void xml_attach_waveform_seekbar(shelf_wps_xml_t * x)
{
    if (!x || !x->roles.progress || !x->xml_root) return;
    if (!lv_obj_check_type(x->roles.progress, &lv_slider_class)) return;
    lv_obj_t * style_lbl = role(x->xml_root, "seek_style");
    if (!style_lbl || !lv_obj_check_type(style_lbl, &lv_label_class)) return;
    const char * txt = lv_label_get_text(style_lbl);
    if (!txt) return;
    xml_seek_style_t st = XML_SEEK_NONE;
    if (strcmp(txt, "waveform_bars") == 0) st = XML_SEEK_BARS;
    else if (strcmp(txt, "waveform_envelope") == 0) st = XML_SEEK_ENVELOPE;
    else if (strcmp(txt, "waveform_half") == 0) st = XML_SEEK_HALF;
    else if (strcmp(txt, "waveform_gradient") == 0) st = XML_SEEK_GRADIENT;
    if (st == XML_SEEK_NONE) return;

    x->roles.seek_style = st;
    xml_seed_waveform_bins(&x->roles, "default");
    lv_obj_set_style_bg_opa(x->roles.progress, LV_OPA_TRANSP, LV_PART_MAIN);
    lv_obj_set_style_bg_opa(x->roles.progress, LV_OPA_TRANSP, LV_PART_INDICATOR);
    lv_obj_set_style_bg_opa(x->roles.progress, LV_OPA_TRANSP, LV_PART_KNOB);
    lv_obj_set_style_opa(x->roles.progress, LV_OPA_TRANSP, LV_PART_KNOB);
    lv_obj_add_event_cb(x->roles.progress, xml_waveform_draw_cb, LV_EVENT_DRAW_MAIN_END, x);
}

static void xml_lyrics_seek_cb(void * user, uint64_t time_ms)
{
    shelf_wps_xml_t * x = (shelf_wps_xml_t *) user;
    if (x && !x->root_deleted && x->ops.seek)
        x->ops.seek(x->ops.user, time_ms);
}

static bool xml_create_lyrics_area(shelf_wps_xml_t * x, lv_obj_t * parent)
{
    xml_roles_t * r = &x->roles;
    r->lyrics_align = LV_TEXT_ALIGN_CENTER;
    if (r->lyrics_area) {
        lv_style_value_t val;
        if (lv_obj_get_local_style_prop(r->lyrics_area, LV_STYLE_TEXT_COLOR, &val, 0) == LV_STYLE_RES_FOUND) {
            r->lyrics_has_normal_color = true;
            r->lyrics_normal_color = val.color;
        }
        if (lv_obj_get_local_style_prop(r->lyrics_area, LV_STYLE_TEXT_ALIGN, &val, 0) == LV_STYLE_RES_FOUND) {
            r->lyrics_align = (lv_text_align_t) val.num;
        }
    } else {
        r->lyrics_area = lv_obj_create(parent);
        lv_obj_remove_style_all(r->lyrics_area);
        lv_obj_set_pos(r->lyrics_area, 24, 176);
        lv_obj_set_size(r->lyrics_area, 432, 592);
        lv_obj_set_style_bg_opa(r->lyrics_area, LV_OPA_TRANSP, 0);
        lv_obj_clear_flag(r->lyrics_area, LV_OBJ_FLAG_SCROLLABLE);
        r->lyrics_owned = true;
    }
    if (r->lyrics_active) {
        r->lyrics_has_active_color = true;
        r->lyrics_active_color = lv_obj_get_style_text_color(r->lyrics_active, 0);
    }

    lv_obj_update_layout(r->lyrics_area);
    int aw = (int) lv_obj_get_width(r->lyrics_area);
    int ah = (int) lv_obj_get_height(r->lyrics_area);
    if (aw <= 80) aw = 432;
    if (ah <= 80) ah = 420;
    r->lyrics_view = shelf_lyrics_view_create(r->lyrics_area, 0, 0, aw, ah,
                                              xml_lyrics_seek_cb, x);
    lv_obj_add_flag(r->lyrics_area, LV_OBJ_FLAG_HIDDEN);
    xml_lyrics_layout_slots(r);
    return true;
}

static lv_anim_timeline_t * xml_find_timeline(lv_obj_t * root, const char * name)
{
    if (!root || !name) return NULL;
    lv_anim_timeline_t ** timelines = NULL;
    lv_obj_send_event(root, (lv_event_code_t) lv_xml_compat_globals.lv_event_xml_store_timeline,
                      &timelines);
    if (!timelines) return NULL;
    for (uint32_t i = 0; timelines[i]; i++) {
        const char * n = lv_anim_timeline_get_user_data(timelines[i]);
        if (n && strcmp(n, name) == 0) return timelines[i];
    }
    return NULL;
}

/* Standard 8x8 Ordered Bayer Matrix (values 0..63) for smooth, zero-banding,
 * zero-grain RGB565 quantization on dark Gaussian blurs and gradients. */
static const uint8_t k_bayer8x8[8][8] = {
    {  0, 32,  8, 40,  2, 34, 10, 42 },
    { 48, 16, 56, 24, 50, 18, 58, 26 },
    { 12, 44,  4, 36, 14, 46,  6, 38 },
    { 60, 28, 52, 20, 62, 30, 54, 22 },
    {  3, 35, 11, 43,  1, 33,  9, 41 },
    { 51, 19, 59, 27, 49, 17, 57, 25 },
    { 15, 47,  7, 39, 13, 45,  5, 37 },
    { 63, 31, 55, 23, 61, 29, 53, 21 },
};

/* Quantize 16-bit fixed-point RGB (0..65280 = 8-bit << 8) to RGB565 with
 * full fractional 8x8 ordered Bayer dithering (eliminates contour banding). */
static inline uint16_t xml_rgb16_to_565_bayer(int r16, int g16, int b16, int x, int y)
{
    int bayer = (int) k_bayer8x8[y & 7][x & 7]; /* 0..63 */
    /* R5 step = 2048 (8 << 8), G6 step = 1024 (4 << 8), B5 step = 2048 */
    int r = (r16 + bayer * 32) >> 11;
    int g = (g16 + bayer * 16) >> 10;
    int b = (b16 + bayer * 32) >> 11;
    if (r < 0) r = 0; else if (r > 31) r = 31;
    if (g < 0) g = 0; else if (g > 63) g = 63;
    if (b < 0) b = 0; else if (b > 31) b = 31;
    return (uint16_t) ((r << 11) | (g << 5) | b);
}

/* Compas player_cover_fade_attach() equivalent: smooth t * sqrt(t) vertical
 * dithered A8 alpha mask fading cover_card smoothly into xml_root's bg_color. */
static void xml_attach_cover_fade(shelf_wps_xml_t * x)
{
    if (!x || !x->roles.cover_fade || !x->xml_root) return;
    lv_obj_t * cf = x->roles.cover_fade;
    lv_obj_update_layout(cf);
    int w = (int) lv_obj_get_width(cf);
    int h = (int) lv_obj_get_height(cf);
    if (w <= 0 || h <= 0 || w > 480 || h > 800) return;
    uint8_t * px = (uint8_t *) malloc((size_t) w * (size_t) h);
    if (!px) return;
    for (int y = 0; y < h; y++) {
        uint8_t * row = px + (size_t) y * (size_t) w;
        if (h <= 4 || y >= h - 4) {
            memset(row, LV_OPA_COVER, (size_t) w);
            continue;
        }
        if (y == 0) {
            memset(row, LV_OPA_TRANSP, (size_t) w);
            continue;
        }
        double t = (double) y / (double) (h - 1);
        double base = 255.0 * t * sqrt(t);
        double edge = base < 255.0 - base ? base : 255.0 - base;
        double mod = edge / 8.0;
        if (mod > 1.0) mod = 1.0;
        for (int xx = 0; xx < w; xx++) {
            double noise = ((double) k_bayer8x8[y & 7][xx & 7] / 8.0) - 4.0;
            long a = lround(base + noise * mod);
            if (a < 0) a = 0;
            if (a > 255) a = 255;
            row[xx] = (uint8_t) a;
        }
    }
    x->fade_pixels = px;
    memset(&x->fade_dsc, 0, sizeof(x->fade_dsc));
    x->fade_dsc.header.magic = LV_IMAGE_HEADER_MAGIC;
    x->fade_dsc.header.cf = LV_COLOR_FORMAT_A8;
    x->fade_dsc.header.w = (uint32_t) w;
    x->fade_dsc.header.h = (uint32_t) h;
    x->fade_dsc.header.stride = (uint32_t) w;
    x->fade_dsc.data_size = (uint32_t) ((size_t) w * (size_t) h);
    x->fade_dsc.data = px;

    lv_color_t fade_color = lv_obj_get_style_bg_color(x->xml_root, 0);
    lv_obj_t * ov = lv_image_create(cf);
    lv_obj_clear_flag(ov, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_style_pad_all(ov, 0, 0);
    lv_obj_set_style_border_width(ov, 0, 0);
    lv_obj_set_style_image_recolor(ov, fade_color, 0);
    lv_obj_set_style_image_recolor_opa(ov, LV_OPA_COVER, 0);
    lv_obj_set_style_image_opa(ov, LV_OPA_COVER, 0);
    lv_image_set_inner_align(ov, LV_IMAGE_ALIGN_STRETCH);
    lv_image_set_src(ov, &x->fade_dsc);
    lv_obj_set_pos(ov, 0, 0);
    lv_obj_set_size(ov, lv_pct(100), lv_pct(100));
    x->fade_overlay = ov;
}

static void xml_style_named_extras(lv_obj_t * obj)
{
    uint32_t n = lv_obj_get_child_count(obj);
    for (uint32_t i = 0; i < n; i++) {
        lv_obj_t * child = lv_obj_get_child(obj, (int32_t) i);
        const char * name = lv_obj_get_name(child);
        if (name && strncmp(name, "glyph_", 6) == 0 && lv_obj_check_type(child, &lv_image_class))
            lv_obj_add_style(child, &s_icon_tint, 0);
        else if (name && strncmp(name, "caption_", 8) == 0 && lv_obj_check_type(child, &lv_label_class))
            lv_obj_add_style(child, &s_text_muted, 0);
        xml_style_named_extras(child);
    }
}

/* Match Compas player_style_custom_layout(): attach non-local styles so XML
 * local attributes win while LVGL's light default theme never leaks through. */
static void xml_style_layout(shelf_wps_xml_t * x)
{
    xml_roles_t * r = &x->roles;
    xml_styles_init();

    lv_obj_t * surfaces[] = {
        x->xml_root, r->card, r->overlay, r->lyrics_backdrop,
        r->lyrics_dim, r->lyrics_area, r->favorite, r->quality, r->song_count,
    };
    for (size_t i = 0; i < sizeof(surfaces) / sizeof(surfaces[0]); i++)
        if (surfaces[i]) lv_obj_add_style(surfaces[i], &s_surface, 0);

    /* Exact Compas root background rule:
     * - bg_opa > 0 on <view> (FullbleedPano, PanoramaPlayer, ReadingRoom, W595)
     *   means solid opaque background (local bg_color if given, else s_surface
     *   #090D11) — keep opaque and do NOT force transparent!
     * - bg_opa == 0 on <view> (Gallery, Hibys, Orbit, Vinyl, DefaultWaveform,
     *   W595Blur, S736F, Fullbleed) lets frosted cover backdrop show through. */
    lv_opa_t root_opa = lv_obj_get_style_bg_opa(x->xml_root, 0);
    if (root_opa > LV_OPA_TRANSP) {
        x->root_is_opaque_flat = true;
        x->root_flat_color = lv_obj_get_style_bg_color(x->xml_root, 0);
    } else {
        x->root_is_opaque_flat = false;
    }

    lv_obj_t * primary[] = { r->title, r->song_count };
    for (size_t i = 0; i < sizeof(primary) / sizeof(primary[0]); i++)
        if (primary[i]) lv_obj_add_style(primary[i], &s_text_primary, 0);

    lv_obj_t * muted[] = { r->artist, r->album, r->format, r->pos, r->dur };
    for (size_t i = 0; i < sizeof(muted) / sizeof(muted[0]); i++)
        if (muted[i]) lv_obj_add_style(muted[i], &s_text_muted, 0);

    lv_obj_t * glyphs[] = { r->order, r->prev, r->next, r->more, r->play, r->dismiss_icon, r->favorite_icon };
    for (size_t i = 0; i < sizeof(glyphs) / sizeof(glyphs[0]); i++)
        if (glyphs[i]) lv_obj_add_style(glyphs[i], &s_icon_tint, 0);

    if (r->transport_color) {
        lv_color_t c = lv_obj_get_style_text_color(r->transport_color, 0);
        lv_obj_t * icons[] = {
            r->order, r->play, r->prev, r->next, r->more,
            role(x->xml_root, "lyrics_icon"),
            (r->lyrics_toggle && lv_obj_check_type(r->lyrics_toggle, &lv_image_class)) ? r->lyrics_toggle : NULL,
        };
        for (size_t i = 0; i < sizeof(icons) / sizeof(icons[0]); i++) {
            if (!icons[i]) continue;
            lv_obj_set_style_image_recolor(icons[i], c, 0);
            lv_obj_set_style_image_recolor_opa(icons[i], LV_OPA_COVER, 0);
        }
    }

    if (r->progress) {
        if (lv_obj_check_type(r->progress, &lv_arc_class)) {
            lv_obj_add_style(r->progress, &s_arc_main, LV_PART_MAIN);
            lv_obj_add_style(r->progress, &s_arc_ind, LV_PART_INDICATOR);
            lv_obj_add_style(r->progress, &s_arc_knob, LV_PART_KNOB);
            int32_t aw = lv_obj_get_style_arc_width(r->progress, LV_PART_MAIN);
            if (aw > 0) lv_obj_set_style_arc_width(r->progress, aw, LV_PART_INDICATOR);
        } else {
            lv_obj_add_style(r->progress, &s_slider_main, LV_PART_MAIN);
            lv_obj_add_style(r->progress, &s_slider_ind, LV_PART_INDICATOR);
            lv_obj_add_style(r->progress, &s_slider_knob, LV_PART_KNOB);
        }
    }

    xml_style_named_extras(x->xml_root);

    bool dark = x->root_is_opaque_flat ? xml_color_is_dark(x->root_flat_color) : true;
    xml_styles_apply_polarity(dark, true);
}

static void xml_update_thumbnail_clickable(xml_roles_t * r)
{
    if (!r || !r->cover_thumbnail) return;
    /* Exact Compas semantics: cover_thumbnail sits at (24,64) overlapping
     * dismiss_btn (0,48) in PanoramaPlayer. It MUST NOT be clickable (or steal
     * touches) while lyrics are closed! */
    if (r->lyrics_open) {
        lv_obj_remove_flag(r->cover_thumbnail, LV_OBJ_FLAG_HIDDEN);
        lv_obj_add_flag(r->cover_thumbnail, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_move_foreground(r->cover_thumbnail);
    } else {
        lv_obj_clear_flag(r->cover_thumbnail, LV_OBJ_FLAG_CLICKABLE);
        if (lv_obj_get_style_opa(r->cover_thumbnail, 0) == 0)
            lv_obj_add_flag(r->cover_thumbnail, LV_OBJ_FLAG_HIDDEN);
    }
}

shelf_wps_xml_t * shelf_wps_xml_create(lv_obj_t * parent, const char * path,
                                       const shelf_wps_xml_ops_t * ops)
{
    if (!parent || !path || !path[0]) return NULL;
    shelf_wps_xml_init();
    shelf_log("wps xml: create start %s", path);
    if (g_component_registered) {
        lv_xml_component_unregister(XML_COMPONENT);
        g_component_registered = false;
    }
    FILE * f = fopen(path, "rb");
    if (!f) {
        shelf_log("wps xml: cannot open %s: %s", path, strerror(errno));
        return NULL;
    }
    fseek(f, 0, SEEK_END);
    long len = ftell(f);
    if (len <= 0 || len > 256 * 1024) {
        fclose(f);
        shelf_log("wps xml: invalid size %ld for %s", len, path);
        return NULL;
    }
    fseek(f, 0, SEEK_SET);
    char * xml = (char *) malloc((size_t) len + 1);
    if (!xml) {
        fclose(f);
        return NULL;
    }
    if (fread(xml, 1, (size_t) len, f) != (size_t) len) {
        free(xml);
        fclose(f);
        return NULL;
    }
    xml[len] = '\0';
    fclose(f);

    lv_result_t res = lv_xml_register_component_from_data(XML_COMPONENT, xml);
    free(xml);
    if (res != LV_RESULT_OK) {
        shelf_log("wps xml: invalid component %s", path);
        return NULL;
    }
    g_component_registered = true;
    lv_xml_component_scope_t * scope = lv_xml_component_get_scope(XML_COMPONENT);
    register_layout_folder_images(scope, path);
    register_builtin_images(scope);

    shelf_wps_xml_t * x = (shelf_wps_xml_t *) calloc(1, sizeof(*x));
    if (!x) {
        lv_xml_component_unregister(XML_COMPONENT);
        g_component_registered = false;
        return NULL;
    }
    x->ops = ops ? *ops : (shelf_wps_xml_ops_t) {0};
    x->lyrics_enabled = true;
    const char * lyrics_const = scope ? lv_xml_get_const(scope, "compas_lyrics_enabled") : NULL;
    if (lyrics_const && strcmp(lyrics_const, "false") == 0) x->lyrics_enabled = false;
    snprintf(x->path, sizeof(x->path), "%s", path);
    xml_roles_t * r = &x->roles;
    xml_lyrics_reset(r);
    r->play_state = -1;
    r->fav_state = -1;

    x->root = lv_obj_create(parent);
    lv_obj_remove_style_all(x->root);
    lv_obj_set_pos(x->root, 0, 0);
    lv_obj_set_size(x->root, 480, 800);
    lv_obj_set_style_bg_color(x->root, lv_color_hex(0x090D11), 0);
    lv_obj_set_style_bg_opa(x->root, LV_OPA_COVER, 0);
    lv_obj_clear_flag(x->root, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_flag(x->root, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(x->root, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_add_event_cb(x->root, xml_root_delete_cb, LV_EVENT_DELETE, x);

    x->bg_img = lv_image_create(x->root);
    lv_obj_set_pos(x->bg_img, 0, 0);
    lv_obj_set_size(x->bg_img, 480, 800);
    lv_obj_clear_flag(x->bg_img, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_flag(x->bg_img, LV_OBJ_FLAG_HIDDEN);

    x->xml_root = lv_xml_create(x->root, XML_COMPONENT, NULL);
    if (!x->xml_root) {
        shelf_log("wps xml: create failed %s", path);
        lv_obj_delete(x->root);
        x->root = NULL;
        lv_xml_component_unregister(XML_COMPONENT);
        g_component_registered = false;
        free(x);
        return NULL;
    }
    lv_obj_set_pos(x->xml_root, 0, 0);
    lv_obj_set_size(x->xml_root, 480, 800);
    lv_obj_clear_flag(x->xml_root, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_move_foreground(x->xml_root);

    r->card = role(x->xml_root, "cover_card");
    r->cover = role(x->xml_root, "cover_img");
    r->cover_fade = role(x->xml_root, "cover_fade");
    r->title = role(x->xml_root, "title");
    r->artist = role(x->xml_root, "artist");
    r->album = role(x->xml_root, "album");
    r->play = role(x->xml_root, "play_btn");
    r->play_circle = role(x->xml_root, "play_circle");
    r->prev = role(x->xml_root, "prev_btn");
    r->next = role(x->xml_root, "next_btn");
    r->order = role(x->xml_root, "order_btn");
    r->more = role(x->xml_root, "more_btn");
    r->dismiss = role(x->xml_root, "dismiss_btn");
    r->dismiss_icon = role(x->xml_root, "dismiss_icon");
    r->progress = role(x->xml_root, "progress_slider");
    r->pos = role(x->xml_root, "pos_label");
    r->dur = role(x->xml_root, "dur_label");
    r->song_count = role(x->xml_root, "song_count");
    r->format = role(x->xml_root, "format_badge");
    r->quality = role(x->xml_root, "quality_pill");
    r->favorite = role(x->xml_root, "favorite_circle");
    r->favorite_icon = role(x->xml_root, "favorite_icon");
    r->lyrics_area = role(x->xml_root, "lyrics_area");
    r->lyrics_active = role(x->xml_root, "lyrics_active");
    r->lyrics_dim = role(x->xml_root, "lyrics_dim");
    if (!r->lyrics_dim) r->lyrics_dim = role(x->xml_root, "panorama_lyrics_dim");
    r->lyrics_backdrop = role(x->xml_root, "lyrics_backdrop");
    r->lyrics_toggle = role(x->xml_root, "lyrics_toggle");
    r->cover_thumbnail = role(x->xml_root, "cover_thumbnail");
    r->background = role(x->xml_root, "background_img");
    r->overlay = role(x->xml_root, "overlay_panel");
    r->transport_color = role(x->xml_root, "transport_color");

    xml_style_layout(x);

    /* Keep cover_img strictly 100%x100% inside cover_card with COVER inner
     * alignment! This prevents unscaled LV_SIZE_CONTENT cover_img hitboxes
     * from overflowing cover_card and stealing touches from dismiss_btn, and
     * automatically scales the cover cleanly as cover_card shrinks to 72x72
     * or 76x76 during lyrics_open without layout thrashing. */
    if (r->cover && r->card) {
        lv_obj_clear_flag(r->cover, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_set_size(r->cover, lv_pct(100), lv_pct(100));
        lv_obj_align(r->cover, LV_ALIGN_CENTER, 0, 0);
        lv_image_set_scale(r->cover, LV_SCALE_NONE);
        lv_image_set_inner_align(r->cover, LV_IMAGE_ALIGN_COVER);
    }
    bind_click(r->card, xml_cover_cb, x);
    if (r->cover_thumbnail) {
        lv_obj_clear_flag(r->cover_thumbnail, LV_OBJ_FLAG_GESTURE_BUBBLE);
        lv_obj_add_event_cb(r->cover_thumbnail, xml_cover_cb, LV_EVENT_SHORT_CLICKED, x);
        lv_image_set_inner_align(r->cover_thumbnail, LV_IMAGE_ALIGN_COVER);
        lv_obj_set_style_radius(r->cover_thumbnail, 6, 0);
        lv_obj_set_style_clip_corner(r->cover_thumbnail, true, 0);
        xml_update_thumbnail_clickable(r);
    }
    bind_click(r->lyrics_toggle, xml_cover_cb, x);
    bind_click(r->play, xml_play_cb, x);
    bind_click(r->play_circle, xml_play_cb, x);
    bind_click(r->prev, xml_prev_cb, x);
    bind_click(r->next, xml_next_cb, x);
    bind_click(r->order, xml_order_cb, x);
    if (r->order) lv_obj_set_ext_click_area(r->order, 10);
    if (r->favorite) {
        bind_click(r->favorite, xml_favorite_cb, x);
        lv_obj_clear_flag(r->favorite, LV_OBJ_FLAG_EVENT_BUBBLE);
        lv_obj_set_ext_click_area(r->favorite, 8);
        if (r->favorite_icon) lv_obj_clear_flag(r->favorite_icon, LV_OBJ_FLAG_CLICKABLE);
        if (r->card && lv_obj_get_parent(r->favorite) == r->card)
            lv_obj_move_foreground(r->favorite);
    } else if (r->favorite_icon) {
        bind_click(r->favorite_icon, xml_favorite_cb, x);
        lv_obj_clear_flag(r->favorite_icon, LV_OBJ_FLAG_EVENT_BUBBLE);
        lv_obj_set_ext_click_area(r->favorite_icon, 8);
    }
    bind_click(r->more, xml_more_cb, x);
    bind_click(r->dismiss, xml_dismiss_cb, x);
    if (r->dismiss) lv_obj_move_foreground(r->dismiss);

    if (r->progress) {
        if (lv_obj_check_type(r->progress, &lv_arc_class)) {
            /* Enable native LVGL 9 annular ring hit-testing so dragging the
             * circular progress rim seeks cleanly while taps inside the cover
             * pass straight through to cover_card (fullscreen lyrics). */
            lv_obj_add_flag(r->progress, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_ADV_HITTEST);
            lv_obj_set_ext_click_area(r->progress, 18);
        }
        if (lv_obj_has_flag(r->progress, LV_OBJ_FLAG_CLICKABLE)) {
            lv_obj_clear_flag(r->progress, LV_OBJ_FLAG_GESTURE_BUBBLE);
            lv_obj_add_event_cb(r->progress, xml_seek_cb, LV_EVENT_VALUE_CHANGED, x);
            lv_obj_add_event_cb(r->progress, xml_seek_cb, LV_EVENT_RELEASED, x);
        }
    }

    if (r->song_count) {
        lv_label_set_long_mode(r->song_count, LV_LABEL_LONG_MODE_CLIP);
        lv_obj_set_width(r->song_count, LV_SIZE_CONTENT);
    }

    lv_obj_t * one_line[] = { r->title, r->artist, r->album };
    for (size_t i = 0; i < sizeof(one_line) / sizeof(one_line[0]); i++) {
        if (!one_line[i]) continue;
        const lv_font_t * font = lv_obj_get_style_text_font(one_line[i], 0);
        if (font) lv_obj_set_height(one_line[i], lv_font_get_line_height(font));
        lv_label_set_long_mode(one_line[i], LV_LABEL_LONG_MODE_DOTS);
    }

    lv_obj_update_layout(x->root);
    xml_attach_cover_fade(x);
    xml_attach_waveform_seekbar(x);
    xml_create_lyrics_area(x, x->root);
    if (r->lyrics_area) {
        lv_obj_clear_flag(r->lyrics_area, LV_OBJ_FLAG_GESTURE_BUBBLE);
    }

    x->open_tl = xml_find_timeline(x->xml_root, "lyrics_open");
    x->close_tl = xml_find_timeline(x->xml_root, "lyrics_close");
    xml_prepare_timeline(x->open_tl, x->open_aligns, &x->open_align_cnt);
    xml_prepare_timeline(x->close_tl, x->close_aligns, &x->close_align_cnt);
    shelf_log("wps xml: layout=%s open_tl=%d close_tl=%d align_anims=%d/%d lyrics_area=%s flat=%d fade=%d thumb=%d",
              path, x->open_tl ? 1 : 0, x->close_tl ? 1 : 0,
              x->open_align_cnt, x->close_align_cnt,
              r->lyrics_owned ? "owned" : "xml",
              x->root_is_opaque_flat ? 1 : 0,
              r->cover_fade ? 1 : 0,
              r->cover_thumbnail ? 1 : 0);
    return x;
}

void shelf_wps_xml_destroy(shelf_wps_xml_t * x)
{
    if (!x) return;
    lv_obj_t * root = (!x->root_deleted) ? x->root : NULL;
    xml_detach_runtime_before_delete(x);
    /* Delete the XML widget subtree BEFORE unregistering the XML component
     * scope so no widget ever references freed lv_xml_style_t / image /
     * subject definitions during lv_obj_delete! */
    if (root) lv_obj_delete(root);
    if (g_component_registered) {
        lv_xml_component_unregister(XML_COMPONENT);
        g_component_registered = false;
    }
    free(x->bg_pixels);
    x->bg_pixels = NULL;
    free(x->full_pixels);
    x->full_pixels = NULL;
    free(x->fade_pixels);
    x->fade_pixels = NULL;
    free(x);
}

lv_obj_t * shelf_wps_xml_root(shelf_wps_xml_t * x)
{
    return (x && !x->root_deleted) ? x->root : NULL;
}

static void xml_label_cached(lv_obj_t * label, char * cache, size_t cap,
                             const char * text)
{
    if (!label) return;
    if (!text) text = "";
    if (strcmp(cache, text) == 0) return;
    snprintf(cache, cap, "%s", text);
    lv_label_set_text(label, text);
}

static void xml_label_if_changed(lv_obj_t * label, const char * text)
{
    if (!label) return;
    if (!text) text = "";
    if (strcmp(lv_label_get_text(label), text) == 0) return;
    lv_label_set_text(label, text);
}

static bool xml_make_full_cover(const lv_image_dsc_t * dsc, uint16_t * out)
{
    if (!dsc || !dsc->data || dsc->header.cf != LV_COLOR_FORMAT_RGB565) return false;
    int sw = (int) dsc->header.w;
    int sh = (int) dsc->header.h;
    uint32_t stride = dsc->header.stride;
    if (sw <= 0 || sh <= 0 || stride < (uint32_t) sw * 2u) return false;
    int sq = sw < sh ? sw : sh;
    int cx = (sw - sq) / 2;
    int cy = (sh - sq) / 2;
    int crop_w = sq * 3 / 5;
    int crop_x = cx + (sq - crop_w) / 2;
    if (crop_w <= 0) crop_w = 1;
    for (int y = 0; y < 800; y++) {
        int y_fp = (cy << 8) + (int) ((long long) y * (sq - 1) * 256 / 799);
        int y0 = y_fp >> 8;
        int y1 = y0 + 1;
        if (y1 >= sh) y1 = sh - 1;
        int fy = y_fp & 255;
        for (int x = 0; x < 480; x++) {
            int x_fp = (crop_x << 8) + (int) ((long long) x * (crop_w - 1) * 256 / 479);
            int x0 = x_fp >> 8;
            int x1 = x0 + 1;
            if (x1 >= sw) x1 = sw - 1;
            int fx = x_fp & 255;
            const uint16_t * r0 = (const uint16_t *) (dsc->data + (size_t) y0 * stride);
            const uint16_t * r1 = (const uint16_t *) (dsc->data + (size_t) y1 * stride);
            uint16_t p00 = r0[x0], p01 = r0[x1], p10 = r1[x0], p11 = r1[x1];
            int w00 = (256 - fx) * (256 - fy);
            int w01 = fx * (256 - fy);
            int w10 = (256 - fx) * fy;
            int w11 = fx * fy;
            int r16 = (((p00 >> 11) & 31) * w00 + ((p01 >> 11) & 31) * w01 +
                       ((p10 >> 11) & 31) * w10 + ((p11 >> 11) & 31) * w11) >> 5;
            int g16 = (((p00 >> 5) & 63) * w00 + ((p01 >> 5) & 63) * w01 +
                       ((p10 >> 5) & 63) * w10 + ((p11 >> 5) & 63) * w11) >> 6;
            int b16 = ((p00 & 31) * w00 + (p01 & 31) * w01 +
                       (p10 & 31) * w10 + (p11 & 31) * w11) >> 5;
            out[(size_t) y * 480 + (size_t) x] = xml_rgb16_to_565_bayer(r16, g16, b16, x, y);
        }
    }
    return true;
}

static void xml_bake_full_scrims(shelf_wps_xml_t * x)
{
    if (!x || !x->full_pixels || !x->xml_root) return;
    lv_obj_update_layout(x->xml_root);
    uint8_t alpha[800];
    memset(alpha, 0, sizeof(alpha));
    lv_area_t root_area;
    lv_obj_get_coords(x->xml_root, &root_area);
    uint32_t count = lv_obj_get_child_count(x->xml_root);
    int baked = 0;
    for (uint32_t i = 0; i < count; i++) {
        lv_obj_t * child = lv_obj_get_child(x->xml_root, (int32_t) i);
        if (!child) continue;
        const char * name = lv_obj_get_name(child);
        if (!name || strncmp(name, "scrim_", 6) != 0) continue;
        lv_opa_t opa = lv_obj_get_style_bg_opa(child, 0);
        if (opa == LV_OPA_TRANSP) continue;
        lv_area_t a;
        lv_obj_get_coords(child, &a);
        int y1 = (int) a.y1 - (int) root_area.y1;
        int y2 = (int) a.y2 - (int) root_area.y1;
        if (y2 < 0 || y1 >= 800) continue;
        if (y1 < 0) y1 = 0;
        if (y2 > 799) y2 = 799;
        for (int y = y1; y <= y2; y++) {
            uint32_t inv = 255u - alpha[y];
            alpha[y] = (uint8_t) (255u - (inv * (255u - opa)) / 255u);
        }
        lv_obj_add_flag(child, LV_OBJ_FLAG_HIDDEN);
        baked++;
    }
    if (!baked) return;
    for (int y = 0; y < 800; y++) {
        if (!alpha[y]) continue;
        uint32_t f = 255u - alpha[y];
        uint16_t * row = x->full_pixels + (size_t) y * 480;
        for (int px = 0; px < 480; px++) {
            uint16_t p = row[px];
            int r16 = (int) (((uint32_t) ((p >> 11) & 31) * f * 2048u) / 255u);
            int g16 = (int) (((uint32_t) ((p >> 5) & 63) * f * 1024u) / 255u);
            int b16 = (int) (((uint32_t) (p & 31) * f * 2048u) / 255u);
            row[px] = xml_rgb16_to_565_bayer(r16, g16, b16, px, y);
        }
    }
    shelf_log("wps xml: baked %d scrim layers into fullbleed cover", baked);
}

static bool xml_apply_full_cover_from_dsc(shelf_wps_xml_t * x,
                                          const lv_image_dsc_t * src_dsc,
                                          const void * thumb_src)
{
    xml_roles_t * r = &x->roles;
    if (r->cover) lv_image_set_src(r->cover, NULL);
    lv_image_cache_drop(&x->full_dsc);
    if (!x->full_pixels)
        x->full_pixels = (uint16_t *) malloc(480u * 800u * 2u);
    if (!x->full_pixels || !xml_make_full_cover(src_dsc, x->full_pixels))
        return false;
    xml_bake_full_scrims(x);
    memset(&x->full_dsc, 0, sizeof(x->full_dsc));
    x->full_dsc.header.magic = LV_IMAGE_HEADER_MAGIC;
    x->full_dsc.header.cf = LV_COLOR_FORMAT_RGB565;
    x->full_dsc.header.w = 480;
    x->full_dsc.header.h = 800;
    x->full_dsc.header.stride = 480 * 2;
    x->full_dsc.data_size = 480 * 800 * 2;
    x->full_dsc.data = (const uint8_t *) x->full_pixels;
    x->full_active = true;
    if (r->cover) {
        lv_image_set_src(r->cover, &x->full_dsc);
        lv_image_set_inner_align(r->cover, LV_IMAGE_ALIGN_STRETCH);
    }
    if (r->cover_thumbnail && thumb_src) {
        lv_image_set_src(r->cover_thumbnail, thumb_src);
        lv_image_set_inner_align(r->cover_thumbnail, LV_IMAGE_ALIGN_COVER);
    }
    return true;
}

static uint16_t * g_xml_fb_px;
static lv_image_dsc_t g_xml_fb_dsc;
static int g_xml_fb_style = -1;
static uint32_t g_xml_fb_seed;

static uint32_t xml_hash_str(const char * s)
{
    uint32_t h = 2166136261u;
    if (!s) return h;
    while (*s) {
        h ^= (unsigned char) *s++;
        h *= 16777619u;
    }
    return h;
}

static inline uint16_t xml_rgb565(int r, int g, int b)
{
    if (r < 0) r = 0; else if (r > 255) r = 255;
    if (g < 0) g = 0; else if (g > 255) g = 255;
    if (b < 0) b = 0; else if (b > 255) b = 255;
    return (uint16_t) ((((unsigned) r >> 3) << 11) |
                       (((unsigned) g >> 2) << 5) |
                       ((unsigned) b >> 3));
}

static const lv_image_dsc_t * xml_get_fallback_cover_dsc(const char * title)
{
    const int S = 280;
    int style = shelf_ui_cover_placeholder();
    uint32_t seed = (style == SHELF_COVER_PLACEHOLDER_GRAY_MINIMAL) ? 0u : xml_hash_str(title);
    if (g_xml_fb_px && g_xml_fb_style == style && g_xml_fb_seed == seed)
        return &g_xml_fb_dsc;

    lv_image_cache_drop(&g_xml_fb_dsc);
    if (!g_xml_fb_px)
        g_xml_fb_px = (uint16_t *) malloc((size_t) S * (size_t) S * 2u);
    if (!g_xml_fb_px) return NULL;
    g_xml_fb_style = style;
    g_xml_fb_seed = seed;

    int top_r, top_g, top_b, bot_r, bot_g, bot_b;
    int ring_r, ring_g, ring_b, disc_r, disc_g, disc_b, note_r, note_g, note_b;
    if (style == SHELF_COVER_PLACEHOLDER_GRAY_MINIMAL) {
        top_r = 0xEC; top_g = 0xEA; top_b = 0xF2;
        bot_r = 0xDC; bot_g = 0xD8; bot_b = 0xE8;
        ring_r = 0xD2; ring_g = 0xCC; ring_b = 0xE0;
        disc_r = 0xF5; disc_g = 0xF3; disc_b = 0xFA;
        note_r = 0x8D; note_g = 0x86; note_b = 0x9E;
    } else {
        static const uint32_t pal[] = {
            0x67508C, 0x3E6B89, 0x4E7A65, 0x8C5675, 0x5B609A, 0x876A45
        };
        uint32_t c = pal[seed % (sizeof(pal) / sizeof(pal[0]))];
        top_r = (int) ((c >> 16) & 0xFF);
        top_g = (int) ((c >> 8) & 0xFF);
        top_b = (int) (c & 0xFF);
        bot_r = top_r * 45 / 100;
        bot_g = top_g * 45 / 100;
        bot_b = top_b * 45 / 100;
        ring_r = (top_r + 255) / 2;
        ring_g = (top_g + 255) / 2;
        ring_b = (top_b + 255) / 2;
        disc_r = top_r * 75 / 100 + 36;
        disc_g = top_g * 75 / 100 + 36;
        disc_b = top_b * 75 / 100 + 36;
        note_r = 248; note_g = 247; note_b = 252;
    }

    float cx = S * 0.5f, cy = S * 0.5f;
    for (int y = 0; y < S; y++) {
        int br = top_r + (bot_r - top_r) * y / (S - 1);
        int bg = top_g + (bot_g - top_g) * y / (S - 1);
        int bb = top_b + (bot_b - top_b) * y / (S - 1);
        uint16_t * row = g_xml_fb_px + (size_t) y * (size_t) S;
        for (int x = 0; x < S; x++) {
            float dx = (float) x - cx;
            float dy = (float) y - cy;
            float d = sqrtf(dx * dx + dy * dy);
            int r = br, g = bg, b = bb;
            /* Outer soft tonal ring (r = 76) */
            if (d < 78.0f) {
                float a = d > 76.0f ? (78.0f - d) * 0.5f : 1.0f;
                int mr = (br * 6 + ring_r * 4) / 10;
                int mg = (bg * 6 + ring_g * 4) / 10;
                int mb = (bb * 6 + ring_b * 4) / 10;
                r = (int) (r + (mr - r) * a);
                g = (int) (g + (mg - g) * a);
                b = (int) (b + (mb - b) * a);
            }
            /* Inner elevated center disc (r = 48) */
            if (d < 49.5f) {
                float a = d > 47.5f ? (49.5f - d) * 0.5f : 1.0f;
                r = (int) (r + (disc_r - r) * a);
                g = (int) (g + (disc_g - g) * a);
                b = (int) (b + (disc_b - b) * a);
            }
            /* Crisp geometric beamed eighth-note vector inside center disc */
            bool in_note = false;
            /* Left note head: ellipse centered (-10, +13), rx=8.5, ry=6.5 */
            float lx = (dx + 10.0f) / 8.5f, ly = (dy - 13.0f) / 6.5f;
            if (lx * lx + ly * ly <= 1.0f) in_note = true;
            /* Right note head: ellipse centered (+11, +9), rx=8.5, ry=6.5 */
            float rx = (dx - 11.0f) / 8.5f, ry = (dy - 9.0f) / 6.5f;
            if (rx * rx + ry * ry <= 1.0f) in_note = true;
            /* Left stem */
            if (dx >= -4.5f && dx <= -1.2f && dy >= -14.0f && dy <= 13.0f) in_note = true;
            /* Right stem */
            if (dx >= 16.5f && dx <= 19.8f && dy >= -18.5f && dy <= 9.0f) in_note = true;
            /* Slanted top beam connecting stems */
            if (dx >= -4.5f && dx <= 19.8f) {
                float beam_y = -14.0f - (dx + 4.5f) * (4.5f / 24.3f);
                if (dy >= beam_y && dy <= beam_y + 6.0f) in_note = true;
            }
            if (in_note) {
                r = note_r; g = note_g; b = note_b;
            }
            row[x] = xml_rgb16_to_565_bayer(r << 8, g << 8, b << 8, x, y);
        }
    }

    memset(&g_xml_fb_dsc, 0, sizeof(g_xml_fb_dsc));
    g_xml_fb_dsc.header.magic = LV_IMAGE_HEADER_MAGIC;
    g_xml_fb_dsc.header.cf = LV_COLOR_FORMAT_RGB565;
    g_xml_fb_dsc.header.w = (uint32_t) S;
    g_xml_fb_dsc.header.h = (uint32_t) S;
    g_xml_fb_dsc.header.stride = (uint32_t) S * 2u;
    g_xml_fb_dsc.data_size = (uint32_t) S * (uint32_t) S * 2u;
    g_xml_fb_dsc.data = (const uint8_t *) g_xml_fb_px;
    return &g_xml_fb_dsc;
}

static bool xml_set_cover(shelf_wps_xml_t * x, const shelf_wps_xml_state_t * st)
{
    xml_roles_t * r = &x->roles;
    char src[920];
    char key[900];
    if (st->cover_valid && st->cover_pixels && st->cover_dsc) {
        snprintf(key, sizeof(key), "dsc:%s:%dx%d:%p", st->cover_id ? st->cover_id : "",
                 (int) st->cover_dsc->header.w, (int) st->cover_dsc->header.h,
                 st->cover_dsc->data);
        if (strcmp(key, r->cover_key) == 0) return false;
        snprintf(r->cover_key, sizeof(r->cover_key), "%s", key);
        if (r->card) lv_obj_update_layout(r->card);
        bool full = r->card &&
                    lv_obj_get_width(r->card) >= 479 &&
                    lv_obj_get_height(r->card) >= 799;
        if (full && xml_apply_full_cover_from_dsc(x, st->cover_dsc, st->cover_dsc))
            return true;
        x->full_active = false;
        if (r->cover) {
            lv_image_set_src(r->cover, NULL);
            lv_image_set_src(r->cover, st->cover_dsc);
            lv_image_set_inner_align(r->cover, LV_IMAGE_ALIGN_COVER);
        }
        if (r->cover_thumbnail) {
            lv_image_set_src(r->cover_thumbnail, NULL);
            lv_image_set_src(r->cover_thumbnail, st->cover_dsc);
            lv_image_set_inner_align(r->cover_thumbnail, LV_IMAGE_ALIGN_COVER);
        }
        return true;
    }
    if (st->cover_valid && st->cover_path && st->cover_path[0]) {
        snprintf(src, sizeof(src), "S:%s", st->cover_path);
        snprintf(key, sizeof(key), "path:%s:%s", st->cover_id ? st->cover_id : "",
                 st->cover_path);
        if (strcmp(key, r->cover_key) == 0) return false;
        snprintf(r->cover_key, sizeof(r->cover_key), "%s", key);
        if (r->card) lv_obj_update_layout(r->card);
        bool full = r->card &&
                    lv_obj_get_width(r->card) >= 479 &&
                    lv_obj_get_height(r->card) >= 799;
        if (full) {
            uint16_t * dec = NULL;
            int dw = 0, dh = 0;
            if (shelf_image_decode_fit(st->cover_path, 480, 480, &dec, &dw, &dh) && dec) {
                lv_image_dsc_t tmp;
                memset(&tmp, 0, sizeof(tmp));
                tmp.header.magic = LV_IMAGE_HEADER_MAGIC;
                tmp.header.cf = LV_COLOR_FORMAT_RGB565;
                tmp.header.w = (uint32_t) dw;
                tmp.header.h = (uint32_t) dh;
                tmp.header.stride = (uint32_t) dw * 2u;
                tmp.data_size = (uint32_t) dw * (uint32_t) dh * 2u;
                tmp.data = (const uint8_t *) dec;
                bool ok = xml_apply_full_cover_from_dsc(x, &tmp, src);
                free(dec);
                if (ok) return true;
            } else {
                free(dec);
            }
        }
        x->full_active = false;
        if (r->cover) {
            lv_image_set_src(r->cover, src);
            lv_image_set_inner_align(r->cover, LV_IMAGE_ALIGN_COVER);
        }
        if (r->cover_thumbnail) {
            lv_image_set_src(r->cover_thumbnail, src);
            lv_image_set_inner_align(r->cover_thumbnail, LV_IMAGE_ALIGN_COVER);
        }
        return true;
    }
    int ph_style = shelf_ui_cover_placeholder();
    const char * fb_title = (ph_style == SHELF_COVER_PLACEHOLDER_GRAY_MINIMAL)
        ? "gray" : (st->title && st->title[0] ? st->title : "default");
    snprintf(key, sizeof(key), "fallback:%d:%s", ph_style, fb_title);
    if (strcmp(r->cover_key, key) == 0) return false;
    snprintf(r->cover_key, sizeof(r->cover_key), "%s", key);
    x->full_active = false;
    const lv_image_dsc_t * fb = xml_get_fallback_cover_dsc(fb_title);
    if (fb) {
        if (r->cover) {
            lv_image_set_src(r->cover, fb);
            lv_image_set_inner_align(r->cover, LV_IMAGE_ALIGN_COVER);
        }
        if (r->cover_thumbnail) {
            lv_image_set_src(r->cover_thumbnail, fb);
            lv_image_set_inner_align(r->cover_thumbnail, LV_IMAGE_ALIGN_COVER);
        }
        return true;
    }
    icon_src("music_note", src, sizeof(src));
    if (r->cover) {
        lv_image_set_src(r->cover, src);
        lv_image_set_inner_align(r->cover, LV_IMAGE_ALIGN_CONTAIN);
    }
    if (r->cover_thumbnail) {
        lv_image_set_src(r->cover_thumbnail, src);
        lv_image_set_inner_align(r->cover_thumbnail, LV_IMAGE_ALIGN_CONTAIN);
    }
    return true;
}

#define BG_WORK_W 60
#define BG_WORK_H 100

static void bg_box_blur16(uint16_t * plane, uint16_t * tmp, int w, int h,
                          int radius, int passes)
{
    int window = radius * 2 + 1;
    int half = window / 2;
    for (int p = 0; p < passes; p++) {
        for (int y = 0; y < h; y++) {
            uint16_t * row = plane + (size_t) y * w;
            uint16_t * out = tmp + (size_t) y * w;
            uint32_t sum = 0;
            for (int i = -radius; i <= radius; i++) {
                int x = i < 0 ? 0 : (i >= w ? w - 1 : i);
                sum += row[x];
            }
            for (int x = 0; x < w; x++) {
                out[x] = (uint16_t) ((sum + (uint32_t) half) / (uint32_t) window);
                int add = x + radius + 1;
                if (add >= w) add = w - 1;
                int rem = x - radius;
                if (rem < 0) rem = 0;
                sum += row[add] - row[rem];
            }
        }
        memcpy(plane, tmp, (size_t) w * h * sizeof(uint16_t));
        for (int x = 0; x < w; x++) {
            uint32_t sum = 0;
            for (int i = -radius; i <= radius; i++) {
                int y = i < 0 ? 0 : (i >= h ? h - 1 : i);
                sum += plane[(size_t) y * w + x];
            }
            for (int y = 0; y < h; y++) {
                tmp[(size_t) y * w + x] = (uint16_t) ((sum + (uint32_t) half) / (uint32_t) window);
                int add = y + radius + 1;
                if (add >= h) add = h - 1;
                int rem = y - radius;
                if (rem < 0) rem = 0;
                sum += plane[(size_t) add * w + x] - plane[(size_t) rem * w + x];
            }
        }
        memcpy(plane, tmp, (size_t) w * h * sizeof(uint16_t));
    }
}

static void bg_upscale16_bayer(const uint16_t * rp, const uint16_t * gp,
                               const uint16_t * bp, int darken_shift,
                               uint16_t * out)
{
    for (int y = 0; y < 800; y++) {
        int y_fp = y * (BG_WORK_H - 1) * 256 / 799;
        int y0 = y_fp >> 8;
        int y1 = y0 + 1 < BG_WORK_H ? y0 + 1 : BG_WORK_H - 1;
        int fy = y_fp & 255;
        uint16_t * dst = out + (size_t) y * 480;
        for (int x = 0; x < 480; x++) {
            int x_fp = x * (BG_WORK_W - 1) * 256 / 479;
            int x0 = x_fp >> 8;
            int x1 = x0 + 1 < BG_WORK_W ? x0 + 1 : BG_WORK_W - 1;
            int fx = x_fp & 255;
            size_t o00 = (size_t) y0 * BG_WORK_W + x0;
            size_t o01 = (size_t) y0 * BG_WORK_W + x1;
            size_t o10 = (size_t) y1 * BG_WORK_W + x0;
            size_t o11 = (size_t) y1 * BG_WORK_W + x1;
            uint32_t w00 = (uint32_t) ((256 - fx) * (256 - fy));
            uint32_t w01 = (uint32_t) (fx * (256 - fy));
            uint32_t w10 = (uint32_t) ((256 - fx) * fy);
            uint32_t w11 = (uint32_t) (fx * fy);
            int r16 = (int) (((uint64_t) rp[o00] * w00 + (uint64_t) rp[o01] * w01 +
                              (uint64_t) rp[o10] * w10 + (uint64_t) rp[o11] * w11) >> (16 + darken_shift));
            int g16 = (int) (((uint64_t) gp[o00] * w00 + (uint64_t) gp[o01] * w01 +
                              (uint64_t) gp[o10] * w10 + (uint64_t) gp[o11] * w11) >> (16 + darken_shift));
            int b16 = (int) (((uint64_t) bp[o00] * w00 + (uint64_t) bp[o01] * w01 +
                              (uint64_t) bp[o10] * w10 + (uint64_t) bp[o11] * w11) >> (16 + darken_shift));
            dst[x] = xml_rgb16_to_565_bayer(r16, g16, b16, x, y);
        }
    }
}

/* High-precision 16-bit frosted glass algorithm: center-crop to 480:800,
 * downsample to 60x100 in 16-bit fixed-point, 3x box blur r=5, darken 1/2,
 * bilinear upscale with 8x8 ordered Bayer dithering (zero RGB565 banding). */
static bool xml_make_backdrop(const lv_image_dsc_t * dsc, uint16_t * out)
{
    if (!dsc || !dsc->data || dsc->header.cf != LV_COLOR_FORMAT_RGB565) return false;
    int sw = (int) dsc->header.w;
    int sh = (int) dsc->header.h;
    uint32_t stride = dsc->header.stride;
    if (sw <= 0 || sh <= 0 || stride < (uint32_t) sw * 2u) return false;

    int crop_x = 0, crop_y = 0, crop_w = sw, crop_h = sh;
    if ((int64_t) sw * 800 > (int64_t) sh * 480) {
        crop_w = (int) ((int64_t) sh * 480 / 800);
        if (crop_w < 1) crop_w = 1;
        crop_x = (sw - crop_w) / 2;
    } else if ((int64_t) sh * 480 > (int64_t) sw * 800) {
        crop_h = (int) ((int64_t) sw * 800 / 480);
        if (crop_h < 1) crop_h = 1;
        crop_y = (sh - crop_h) / 2;
    }

    size_t n = (size_t) BG_WORK_W * BG_WORK_H;
    uint16_t * planes = (uint16_t *) malloc(n * 4u * sizeof(uint16_t));
    if (!planes) return false;
    uint16_t * rp = planes;
    uint16_t * gp = planes + n;
    uint16_t * bp = planes + n * 2u;
    uint16_t * tmp = planes + n * 3u;
    for (int y = 0; y < BG_WORK_H; y++) {
        int sy0 = crop_y + y * crop_h / BG_WORK_H;
        int sy1 = crop_y + (y + 1) * crop_h / BG_WORK_H;
        if (sy1 <= sy0) sy1 = sy0 + 1;
        if (sy1 > sh) sy1 = sh;
        for (int x = 0; x < BG_WORK_W; x++) {
            int sx0 = crop_x + x * crop_w / BG_WORK_W;
            int sx1 = crop_x + (x + 1) * crop_w / BG_WORK_W;
            if (sx1 <= sx0) sx1 = sx0 + 1;
            if (sx1 > sw) sx1 = sw;
            uint32_t tr = 0, tg = 0, tb = 0, cnt = 0;
            for (int sy = sy0; sy < sy1; sy++) {
                const uint16_t * row = (const uint16_t *) (dsc->data + (size_t) sy * stride);
                for (int sx = sx0; sx < sx1; sx++) {
                    uint16_t px = row[sx];
                    tr += (px >> 11) & 0x1f;
                    tg += (px >> 5) & 0x3f;
                    tb += px & 0x1f;
                    cnt++;
                }
            }
            if (!cnt) cnt = 1;
            size_t o = (size_t) y * BG_WORK_W + x;
            rp[o] = (uint16_t) ((tr * 65280ull) / ((uint64_t) cnt * 31ull));
            gp[o] = (uint16_t) ((tg * 65280ull) / ((uint64_t) cnt * 63ull));
            bp[o] = (uint16_t) ((tb * 65280ull) / ((uint64_t) cnt * 31ull));
        }
    }
    bg_box_blur16(rp, tmp, BG_WORK_W, BG_WORK_H, 5, 3);
    bg_box_blur16(gp, tmp, BG_WORK_W, BG_WORK_H, 5, 3);
    bg_box_blur16(bp, tmp, BG_WORK_W, BG_WORK_H, 5, 3);
    bg_upscale16_bayer(rp, gp, bp, 1, out);
    free(planes);
    return true;
}

/* Dreamy Gaussian-blurred Aurora Borealis (极光) 480x800 backdrop with
 * 16-bit box blur + 8x8 Bayer dithering for Bluetooth DAC default background. */
bool shelf_wps_make_aurora_backdrop(uint16_t * out_480x800)
{
    if (!out_480x800) return false;
    size_t n = (size_t) BG_WORK_W * BG_WORK_H;
    uint16_t * planes = (uint16_t *) malloc(n * 4u * sizeof(uint16_t));
    if (!planes) return false;
    uint16_t * rp = planes;
    uint16_t * gp = planes + n;
    uint16_t * bp = planes + n * 2u;
    uint16_t * tmp = planes + n * 3u;

    for (int y = 0; y < BG_WORK_H; y++) {
        float ny = (float) y / (float) (BG_WORK_H - 1);
        for (int x = 0; x < BG_WORK_W; x++) {
            float nx = (float) x / (float) (BG_WORK_W - 1);

            /* Deep nocturnal arctic sky base */
            float r = 10.0f + 10.0f * (1.0f - ny);
            float g = 18.0f + 16.0f * (1.0f - ny);
            float b = 42.0f + 24.0f * (1.0f - ny);

            /* Flowing emerald-turquoise aurora curtain sweeping diagonally */
            float wave1 = 0.28f + 0.14f * sinf(nx * 3.8f + 0.4f) + 0.10f * nx;
            float d1 = (ny - wave1) / 0.16f;
            float a1 = expf(-d1 * d1) * (0.72f + 0.28f * cosf(nx * 2.4f - 0.6f));
            r += 16.0f * a1;
            g += 138.0f * a1;
            b += 116.0f * a1;

            /* Luminous cyan-sapphire mid-ribbon intertwining below */
            float wave2 = 0.48f + 0.12f * cosf(nx * 3.2f - 0.8f) - 0.08f * nx;
            float d2 = (ny - wave2) / 0.18f;
            float a2 = expf(-d2 * d2) * (0.65f + 0.35f * sinf(nx * 2.8f + 1.0f));
            r += 34.0f * a2;
            g += 74.0f * a2;
            b += 156.0f * a2;

            /* Soft violet-magenta aurora shimmer (upper-left & lower-right) */
            float dx3 = (nx - 0.82f) / 0.55f, dy3 = (ny - 0.66f) / 0.32f;
            float a3 = expf(-(dx3 * dx3 + dy3 * dy3));
            float dx4 = (nx - 0.18f) / 0.50f, dy4 = (ny - 0.14f) / 0.26f;
            float a4 = expf(-(dx4 * dx4 + dy4 * dy4)) * 0.7f;
            float av = a3 + a4;
            r += 108.0f * av;
            g += 32.0f * av;
            b += 136.0f * av;

            /* Gentle darkening & vignette so white/dimmed lyrics pop crisply */
            float vig = 0.78f * (1.0f - 0.36f * (ny * ny));
            r *= vig; g *= vig; b *= vig;
            if (r > 255.0f) r = 255.0f;
            if (g > 255.0f) g = 255.0f;
            if (b > 255.0f) b = 255.0f;

            size_t o = (size_t) y * BG_WORK_W + x;
            rp[o] = (uint16_t) (r * 256.0f);
            gp[o] = (uint16_t) (g * 256.0f);
            bp[o] = (uint16_t) (b * 256.0f);
        }
    }
    bg_box_blur16(rp, tmp, BG_WORK_W, BG_WORK_H, 5, 3);
    bg_box_blur16(gp, tmp, BG_WORK_W, BG_WORK_H, 5, 3);
    bg_box_blur16(bp, tmp, BG_WORK_W, BG_WORK_H, 5, 3);
    bg_upscale16_bayer(rp, gp, bp, 0, out_480x800);
    free(planes);
    return true;
}

/* Dreamy Gaussian-blurred Emerald-Jade Green Aurora (绿色极光) 480x800 backdrop
 * with 16-bit box blur + 8x8 Bayer dithering for local coverless tracks. */
bool shelf_wps_make_green_aurora_backdrop(uint16_t * out_480x800)
{
    if (!out_480x800) return false;
    size_t n = (size_t) BG_WORK_W * BG_WORK_H;
    uint16_t * planes = (uint16_t *) malloc(n * 4u * sizeof(uint16_t));
    if (!planes) return false;
    uint16_t * rp = planes;
    uint16_t * gp = planes + n;
    uint16_t * bp = planes + n * 2u;
    uint16_t * tmp = planes + n * 3u;

    for (int y = 0; y < BG_WORK_H; y++) {
        float ny = (float) y / (float) (BG_WORK_H - 1);
        for (int x = 0; x < BG_WORK_W; x++) {
            float nx = (float) x / (float) (BG_WORK_W - 1);

            /* Deep nocturnal pine-slate arctic sky base */
            float r = 6.0f + 8.0f * (1.0f - ny);
            float g = 22.0f + 18.0f * (1.0f - ny);
            float b = 26.0f + 16.0f * (1.0f - ny);

            /* Primary luminous northern-lights emerald-jade ribbon */
            float wave1 = 0.26f + 0.13f * sinf(nx * 3.5f + 0.7f) + 0.09f * nx;
            float d1 = (ny - wave1) / 0.17f;
            float a1 = expf(-d1 * d1) * (0.74f + 0.26f * cosf(nx * 2.2f - 0.4f));
            r += 24.0f * a1;
            g += 162.0f * a1;
            b += 92.0f * a1;

            /* Secondary soft mint-teal curtain weaving below */
            float wave2 = 0.49f + 0.11f * cosf(nx * 3.0f - 0.5f) - 0.08f * nx;
            float d2 = (ny - wave2) / 0.19f;
            float a2 = expf(-d2 * d2) * (0.68f + 0.32f * sinf(nx * 2.6f + 0.8f));
            r += 14.0f * a2;
            g += 118.0f * a2;
            b += 108.0f * a2;

            /* Subtle warm chartreuse / deep forest glow pockets */
            float dx3 = (nx - 0.78f) / 0.52f, dy3 = (ny - 0.64f) / 0.30f;
            float a3 = expf(-(dx3 * dx3 + dy3 * dy3));
            float dx4 = (nx - 0.22f) / 0.48f, dy4 = (ny - 0.16f) / 0.25f;
            float a4 = expf(-(dx4 * dx4 + dy4 * dy4)) * 0.75f;
            float av = a3 + a4;
            r += 48.0f * av;
            g += 126.0f * av;
            b += 54.0f * av;

            /* Gentle darkening & vignette so white/dimmed lyrics stay super legible */
            float vig = 0.76f * (1.0f - 0.36f * (ny * ny));
            r *= vig; g *= vig; b *= vig;
            if (r > 255.0f) r = 255.0f;
            if (g > 255.0f) g = 255.0f;
            if (b > 255.0f) b = 255.0f;

            size_t o = (size_t) y * BG_WORK_W + x;
            rp[o] = (uint16_t) (r * 256.0f);
            gp[o] = (uint16_t) (g * 256.0f);
            bp[o] = (uint16_t) (b * 256.0f);
        }
    }
    bg_box_blur16(rp, tmp, BG_WORK_W, BG_WORK_H, 5, 3);
    bg_box_blur16(gp, tmp, BG_WORK_W, BG_WORK_H, 5, 3);
    bg_box_blur16(bp, tmp, BG_WORK_W, BG_WORK_H, 5, 3);
    bg_upscale16_bayer(rp, gp, bp, 0, out_480x800);
    free(planes);
    return true;
}

/* Smooth Bayer-dithered dark indigo-violet ambient backdrop (zero banding). */
bool shelf_wps_make_ambient_backdrop(uint16_t * out_480x800)
{
    if (!out_480x800) return false;
    for (int y = 0; y < 800; y++) {
        int r16 = (0x2A << 8) + ((0x0E - 0x2A) * 256 * y) / 799;
        int g16 = (0x22 << 8) + ((0x0B - 0x22) * 256 * y) / 799;
        int b16 = (0x42 << 8) + ((0x1A - 0x42) * 256 * y) / 799;
        uint16_t * row = out_480x800 + (size_t) y * 480;
        for (int x = 0; x < 480; x++)
            row[x] = xml_rgb16_to_565_bayer(r16, g16, b16, x, y);
    }
    return true;
}

bool shelf_wps_make_blur_backdrop(const lv_image_dsc_t * src_dsc, uint16_t * out_480x800)
{
    return xml_make_backdrop(src_dsc, out_480x800);
}

static void xml_set_backdrop(shelf_wps_xml_t * x, const shelf_wps_xml_state_t * st)
{
    if (!x || x->root_deleted || !x->bg_img) return;
    xml_roles_t * r = &x->roles;

    if (x->full_active || x->root_is_opaque_flat) {
        if (!lv_obj_has_flag(x->bg_img, LV_OBJ_FLAG_HIDDEN))
            lv_obj_add_flag(x->bg_img, LV_OBJ_FLAG_HIDDEN);
        return;
    }

    const lv_image_dsc_t * src_dsc = NULL;
    uint16_t * tmp_dec = NULL;
    lv_image_dsc_t tmp_dsc;
    if (st && st->cover_valid && st->cover_pixels && st->cover_dsc) {
        src_dsc = st->cover_dsc;
    } else if (st && st->cover_valid && st->cover_path && st->cover_path[0]) {
        /* PNG / BMP covers also get the exact same frosted glass backdrop! */
        int dw = 0, dh = 0;
        if (shelf_image_decode_fit(st->cover_path, 160, 160, &tmp_dec, &dw, &dh) && tmp_dec) {
            memset(&tmp_dsc, 0, sizeof(tmp_dsc));
            tmp_dsc.header.magic = LV_IMAGE_HEADER_MAGIC;
            tmp_dsc.header.cf = LV_COLOR_FORMAT_RGB565;
            tmp_dsc.header.w = (uint32_t) dw;
            tmp_dsc.header.h = (uint32_t) dh;
            tmp_dsc.header.stride = (uint32_t) dw * 2u;
            tmp_dsc.data_size = (uint32_t) dw * (uint32_t) dh * 2u;
            tmp_dsc.data = (const uint8_t *) tmp_dec;
            src_dsc = &tmp_dsc;
        } else {
            free(tmp_dec);
            tmp_dec = NULL;
        }
    }

    bool use_bt_aurora = (!src_dsc && st && st->format && strcmp(st->format, "BT DAC") == 0);
    bool use_local_aurora = (!src_dsc && !use_bt_aurora && st && st->have_track);
    if (src_dsc || use_bt_aurora || use_local_aurora) {
        /* Detach & drop cache BEFORE modifying x->bg_pixels to prevent UAF! */
        lv_image_set_src(x->bg_img, NULL);
        if (r->background) lv_image_set_src(r->background, NULL);
        lv_image_cache_drop(&x->bg_dsc);

        if (!x->bg_pixels)
            x->bg_pixels = (uint16_t *) malloc(480u * 800u * 2u);
        bool ok = x->bg_pixels && (src_dsc ? xml_make_backdrop(src_dsc, x->bg_pixels)
                                           : (use_bt_aurora ? shelf_wps_make_aurora_backdrop(x->bg_pixels)
                                                            : shelf_wps_make_green_aurora_backdrop(x->bg_pixels)));
        free(tmp_dec);
        if (ok) {
            memset(&x->bg_dsc, 0, sizeof(x->bg_dsc));
            x->bg_dsc.header.magic = LV_IMAGE_HEADER_MAGIC;
            x->bg_dsc.header.cf = LV_COLOR_FORMAT_RGB565;
            x->bg_dsc.header.w = 480;
            x->bg_dsc.header.h = 800;
            x->bg_dsc.header.stride = 480 * 2;
            x->bg_dsc.data_size = 480 * 800 * 2;
            x->bg_dsc.data = (const uint8_t *) x->bg_pixels;

            if (r->background) {
                lv_image_set_src(r->background, &x->bg_dsc);
                lv_obj_set_pos(r->background, 0, 0);
                lv_obj_set_size(r->background, 480, 800);
                lv_image_set_scale_x(r->background, LV_SCALE_NONE);
                lv_image_set_scale_y(r->background, LV_SCALE_NONE);
                lv_obj_remove_flag(r->background, LV_OBJ_FLAG_HIDDEN);
                if (r->overlay)
                    lv_obj_set_style_bg_opa(r->overlay, LV_OPA_TRANSP, 0);
                lv_obj_add_flag(x->bg_img, LV_OBJ_FLAG_HIDDEN);
            } else {
                lv_image_set_src(x->bg_img, &x->bg_dsc);
                lv_obj_remove_flag(x->bg_img, LV_OBJ_FLAG_HIDDEN);
                if (r->overlay)
                    lv_obj_set_style_bg_opa(r->overlay, LV_OPA_TRANSP, 0);
            }
            xml_styles_apply_polarity(true, false);
            return;
        }
    }
    free(tmp_dec);

    if (!lv_obj_has_flag(x->bg_img, LV_OBJ_FLAG_HIDDEN))
        lv_obj_add_flag(x->bg_img, LV_OBJ_FLAG_HIDDEN);
    if (r->background) {
        lv_image_set_src(r->background, NULL);
        lv_obj_add_flag(r->background, LV_OBJ_FLAG_HIDDEN);
    }
    if (r->overlay)
        lv_obj_set_style_bg_opa(r->overlay, LV_OPA_COVER, 0);
}

static const char * xml_mode_icon_name(const char * mode)
{
    if (!mode || !mode[0]) return "repeat";
    if (strcmp(mode, "shuffle") == 0) return "shuffle";
    if (strcmp(mode, "repeat_one") == 0) return "repeat_one";
    if (strcmp(mode, "sequential") == 0) return "list";
    return "repeat";
}

void shelf_wps_xml_set_mode(shelf_wps_xml_t * x, const char * mode)
{
    if (!x || x->root_deleted) return;
    xml_roles_t * r = &x->roles;
    if (!r->order || !lv_obj_check_type(r->order, &lv_image_class)) return;
    const char * m = (mode && mode[0]) ? mode : "repeat_all";
    if (strcmp(r->mode_cache, m) == 0) return;
    snprintf(r->mode_cache, sizeof(r->mode_cache), "%s", m);
    char src[640];
    icon_src(xml_mode_icon_name(m), src, sizeof(src));
    lv_image_set_src(r->order, src);
}

void shelf_wps_xml_set_favorite(shelf_wps_xml_t * x, bool favorite)
{
    if (!x || x->root_deleted) return;
    xml_roles_t * r = &x->roles;
    lv_obj_t * target = r->favorite_icon;
    if (!target && r->favorite && lv_obj_check_type(r->favorite, &lv_image_class))
        target = r->favorite;
    if (!target) return;
    int fs = favorite ? 1 : 0;
    if (r->fav_state == fs) return;
    r->fav_state = fs;
    char src[640];
    icon_src(favorite ? "favorite_fill" : "favorite", src, sizeof(src));
    lv_image_set_src(target, src);
    if (favorite) {
        lv_obj_set_style_image_recolor(target, lv_color_hex(0xFF4D6D), 0);
        lv_obj_set_style_image_recolor_opa(target, LV_OPA_COVER, 0);
    } else {
        /* If favorite_circle has a dark translucent backing, always keep white
         * heart even on light flat layouts; otherwise let s_icon_tint rule. */
        bool dark_bg = s_styles_dark_backdrop ||
                       (r->favorite && lv_obj_get_style_bg_opa(r->favorite, 0) > 40);
        if (dark_bg) {
            lv_obj_set_style_image_recolor(target, lv_color_white(), 0);
            lv_obj_set_style_image_recolor_opa(target, LV_OPA_COVER, 0);
        } else {
            lv_obj_remove_local_style_prop(target, LV_STYLE_IMAGE_RECOLOR, 0);
            lv_obj_remove_local_style_prop(target, LV_STYLE_IMAGE_RECOLOR_OPA, 0);
        }
    }
}

static void xml_apply_quality_badge(shelf_wps_xml_t * x, const shelf_wps_xml_state_t * st)
{
    xml_roles_t * r = &x->roles;
    const char * txt = (st->have_track && st->quality_label && st->quality_label[0])
                       ? st->quality_label
                       : (st->have_track && st->format ? st->format : "");
    bool has_badge = (st->have_track && txt[0] != '\0');
    bool dark = s_styles_dark_backdrop;
    uint32_t dark_fg = st->quality_color ? st->quality_color : 0xD0CCD8;
    uint32_t fg = dark ? (st->quality_filled ? 0xFFFFFF : dark_fg)
                       : (st->quality_filled ? 0xFFFFFF : (st->quality_light_fg ? st->quality_light_fg : 0x787482));
    uint32_t bd = dark ? dark_fg
                       : (st->quality_filled ? dark_fg : (st->quality_light_bd ? st->quality_light_bd : 0xC5C0D0));
    uint32_t bg = dark ? dark_fg
                       : (st->quality_filled ? dark_fg : (st->quality_light_bg ? st->quality_light_bg : 0xECEAF0));
    lv_opa_t bg_opa = st->quality_filled ? 215 : (dark ? 32 : LV_OPA_COVER);

    if (r->quality) {
        if (!r->quality_styled) {
            lv_obj_t * qic = role(r->quality, "quality_icon");
            if (qic) lv_obj_add_flag(qic, LV_OBJ_FLAG_HIDDEN);
            lv_obj_set_style_bg_opa(r->quality, LV_OPA_TRANSP, 0);
            lv_obj_set_style_border_width(r->quality, 0, 0);
            lv_obj_set_style_pad_all(r->quality, 0, 0);
            lv_obj_set_style_clip_corner(r->quality, false, 0);
        }
        bool hide = (r->lyrics_open && r->lyrics_owned) || !has_badge;
        if (!r->quality_valid || r->quality_hidden != hide) {
            r->quality_valid = true;
            r->quality_hidden = hide;
            lv_obj_set_flag(r->quality, LV_OBJ_FLAG_HIDDEN, hide);
        }
    }
    if (r->format) {
        xml_label_cached(r->format, r->format_cache, sizeof(r->format_cache), has_badge ? txt : "");
        if (!r->quality_styled || r->quality_color_cache != dark_fg ||
            r->quality_filled_cache != st->quality_filled ||
            r->quality_dark_cache != dark) {
            r->quality_styled = true;
            r->quality_color_cache = dark_fg;
            r->quality_filled_cache = st->quality_filled;
            r->quality_dark_cache = dark;
            lv_obj_set_width(r->format, LV_SIZE_CONTENT);
            lv_obj_set_height(r->format, LV_SIZE_CONTENT);
            lv_obj_set_style_pad_hor(r->format, 9, 0);
            lv_obj_set_style_pad_ver(r->format, 2, 0);
            lv_obj_set_style_radius(r->format, 6, 0);
            lv_obj_set_style_border_width(r->format, 1, 0);
            lv_obj_set_style_border_opa(r->format, 230, 0);
            lv_obj_set_style_border_color(r->format, lv_color_hex(bd), 0);
            lv_obj_set_style_bg_color(r->format, lv_color_hex(bg), 0);
            lv_obj_set_style_bg_opa(r->format, bg_opa, 0);
            lv_obj_set_style_text_color(r->format, lv_color_hex(fg), 0);
            if (r->quality && lv_obj_get_style_layout(r->quality, 0) == LV_LAYOUT_NONE) {
                lv_obj_align(r->format, LV_ALIGN_CENTER, 0, 0);
            }
        }
        lv_obj_set_flag(r->format, LV_OBJ_FLAG_HIDDEN, !has_badge);
    }
}

void shelf_wps_xml_update(shelf_wps_xml_t * x, const shelf_wps_xml_state_t * st)
{
    if (!x || x->root_deleted || !st) return;
    xml_roles_t * r = &x->roles;
    xml_label_cached(r->title, r->title_cache, sizeof(r->title_cache),
                     st->have_track && st->title ? st->title : "未播放");
    if (r->seek_style != XML_SEEK_NONE)
        xml_seed_waveform_bins(r, st->have_track && st->title ? st->title : "default");
    xml_label_cached(r->artist, r->artist_cache, sizeof(r->artist_cache),
                     st->have_track && st->artist && st->artist[0] ? st->artist : "Shelf 音乐");
    xml_label_cached(r->album, r->album_cache, sizeof(r->album_cache),
                     st->have_track && st->album ? st->album : "");
    xml_apply_quality_badge(x, st);
    if (r->song_count) {
        char b[32];
        if (st->have_track && st->total > 0)
            snprintf(b, sizeof(b), "%02d/%02d", st->track_no + 1, st->total);
        else
            b[0] = '\0';
        xml_label_cached(r->song_count, r->song_cache, sizeof(r->song_cache), b);
    }
    if (!r->lyrics_animating) {
        bool cover_changed = xml_set_cover(x, st);
        if (cover_changed) {
            xml_set_backdrop(x, st);
        }
    }
    if (r->lyrics_dim && !x->open_tl) {
        lv_obj_set_style_opa(r->lyrics_dim, r->lyrics_open ? 170 : 0, 0);
    }
    xml_lyrics_refresh(r, st);
    r->last_dur_ms = st->have_track ? st->duration_ms : 0;
    if (r->progress && !lv_obj_has_state(r->progress, LV_STATE_PRESSED)) {
        int v = 0;
        if (st->have_track && st->duration_ms > 0) {
            uint64_t pos = st->position_ms > st->duration_ms ? st->duration_ms : st->position_ms;
            v = (int) ((uint64_t) 100 * pos / st->duration_ms);
        }
        if (!r->progress_valid || r->progress_cache != v) {
            r->progress_valid = true;
            r->progress_cache = v;
            if (lv_obj_check_type(r->progress, &lv_arc_class))
                lv_arc_set_value(r->progress, v);
            else
                lv_slider_set_value(r->progress, v, LV_ANIM_OFF);
        }
    }
    char tbuf[32];
    if (st->have_track && st->duration_ms > 0) {
        shelf_audio_format_time(st->position_ms, tbuf, sizeof(tbuf));
        xml_label_cached(r->pos, r->pos_cache, sizeof(r->pos_cache), tbuf);
        shelf_audio_format_time(st->duration_ms, tbuf, sizeof(tbuf));
        xml_label_cached(r->dur, r->dur_cache, sizeof(r->dur_cache), tbuf);
    } else {
        xml_label_cached(r->pos, r->pos_cache, sizeof(r->pos_cache), "--:--");
        xml_label_cached(r->dur, r->dur_cache, sizeof(r->dur_cache), "--:--");
    }
    if (r->play) {
        int ps = st->playing ? 1 : 0;
        if (r->play_state != ps) {
            r->play_state = ps;
            char src[640];
            icon_src(ps ? "pause_fill" : "play_arrow_fill", src, sizeof(src));
            lv_image_set_src(r->play, src);
        }
    }
    shelf_wps_xml_set_mode(x, st->mode);
    shelf_wps_xml_set_favorite(x, st->have_track && st->favorite);
}

static void xml_set_controls_visible(xml_roles_t * r, bool visible)
{
    lv_obj_t * controls[] = {
        r->order, r->prev, r->play, r->play_circle, r->next, r->more,
        r->progress, r->pos, r->dur, r->quality, r->favorite, r->dismiss,
        r->song_count, r->format,
    };
    for (size_t i = 0; i < sizeof(controls) / sizeof(controls[0]); i++) {
        if (!controls[i]) continue;
        if (visible) lv_obj_remove_flag(controls[i], LV_OBJ_FLAG_HIDDEN);
        else lv_obj_add_flag(controls[i], LV_OBJ_FLAG_HIDDEN);
    }
}

static void xml_position_owned_lyrics(shelf_wps_xml_t * x);

static void xml_capture_compact_geom(shelf_wps_xml_t * x)
{
    xml_roles_t * r = &x->roles;
    if (r->compact_applied) return;
    lv_obj_t * objs[4] = { r->card, r->title, r->artist, r->album };
    lv_obj_update_layout(x->root);
    int cover_sz = 112;
    int left = 24, top = 48;
    int text_x = left + cover_sz + 16;
    int text_w = 480 - text_x - left;
    int text_y = top + 4;
    for (int i = 0; i < 4; i++) {
        xml_saved_geom_t * s = &r->compact_saved[i];
        memset(s, 0, sizeof(*s));
        s->obj = objs[i];
        s->saved = objs[i] != NULL;
        if (!objs[i]) continue;
        s->x = lv_obj_get_x(objs[i]);
        s->y = lv_obj_get_y(objs[i]);
        s->w = lv_obj_get_width(objs[i]);
        s->h = lv_obj_get_height(objs[i]);
        s->tx = lv_obj_get_style_translate_x(objs[i], 0);
        s->ty = lv_obj_get_style_translate_y(objs[i], 0);
        s->pad_left = lv_obj_get_style_pad_left(objs[i], 0);
        s->pad_right = lv_obj_get_style_pad_right(objs[i], 0);
        s->resolved_align = (lv_text_align_t) lv_obj_get_style_text_align(objs[i], 0);
        lv_style_value_t av;
        s->has_align = lv_obj_get_local_style_prop(objs[i], LV_STYLE_TEXT_ALIGN, &av, 0) == LV_STYLE_RES_FOUND;
        s->align = s->has_align ? (lv_text_align_t) av.num : LV_TEXT_ALIGN_LEFT;
        if (i == 0) {
            s->cx = left;
            s->cy = top;
            s->cw = cover_sz;
            s->ch = cover_sz;
        } else {
            int h = s->h > 0 ? s->h : (i == 1 ? 34 : 24);
            s->cx = text_x;
            s->cy = text_y;
            s->cw = text_w;
            s->ch = h;
            text_y += h + 6;
        }
    }
    r->compact_applied = true;
}

static void xml_compact_anim_exec(void * var, int32_t v)
{
    shelf_wps_xml_t * x = (shelf_wps_xml_t *) var;
    if (!x || x->root_deleted) return;
    xml_roles_t * r = &x->roles;
    r->compact_progress = v;
    for (int i = 0; i < 4; i++) {
        xml_saved_geom_t * s = &r->compact_saved[i];
        if (!s->saved || !s->obj) continue;
        int32_t nx = s->x + (s->cx - s->x) * v / 1000;
        int32_t ny = s->y + (s->cy - s->y) * v / 1000;
        int32_t nw = s->w + (s->cw - s->w) * v / 1000;
        int32_t nh = s->h + (s->ch - s->h) * v / 1000;
        int32_t ntx = s->tx * (1000 - v) / 1000;
        int32_t nty = s->ty * (1000 - v) / 1000;
        lv_obj_set_pos(s->obj, nx, ny);
        lv_obj_set_size(s->obj, nw, nh);
        lv_obj_set_style_translate_x(s->obj, ntx, 0);
        lv_obj_set_style_translate_y(s->obj, nty, 0);
        if (i > 0) {
            int32_t orig_off = xml_align_offset(s->resolved_align, nw, s->text_w,
                                                s->pad_left, s->pad_right);
            int32_t cur_off = orig_off * (1000 - v) / 1000;
            lv_obj_set_style_pad_left(s->obj, s->pad_left + cur_off, 0);
        }
    }
}

static void xml_compact_anim_done(lv_anim_t * a)
{
    shelf_wps_xml_t * x = (shelf_wps_xml_t *) a->var;
    if (!x || x->root_deleted) return;
    xml_roles_t * r = &x->roles;
    r->lyrics_animating = false;
    if (r->cover) lv_image_set_antialias(r->cover, true);
    if (r->lyrics_open) {
        xml_compact_anim_exec(x, 1000);
        lv_obj_update_layout(x->root);
        xml_position_owned_lyrics(x);
        xml_lyrics_set_content_visible(r, true);
        r->lyrics_start = -1;
        r->lyrics_active_idx = -2;
        if (r->lyrics_area) {
            lv_obj_remove_flag(r->lyrics_area, LV_OBJ_FLAG_HIDDEN);
            lv_obj_move_foreground(r->lyrics_area);
        }
    } else {
        xml_compact_anim_exec(x, 0);
        for (int i = 1; i < 4; i++) {
            xml_saved_geom_t * s = &r->compact_saved[i];
            if (!s->saved || !s->obj) continue;
            lv_obj_set_style_pad_left(s->obj, s->pad_left, 0);
            if (s->has_align) lv_obj_set_style_text_align(s->obj, s->align, 0);
            else lv_obj_remove_local_style_prop(s->obj, LV_STYLE_TEXT_ALIGN, 0);
        }
        r->compact_applied = false;
        xml_set_controls_visible(r, true);
        if (r->dismiss) lv_obj_move_foreground(r->dismiss);
        lv_obj_update_layout(x->root);
    }
}

static void xml_apply_compact_header(shelf_wps_xml_t * x, bool open, bool animate)
{
    xml_roles_t * r = &x->roles;
    lv_anim_delete(x, xml_compact_anim_exec);
    if (open) {
        xml_capture_compact_geom(x);
        for (int i = 1; i < 4; i++) {
            xml_saved_geom_t * s = &r->compact_saved[i];
            if (!s->saved || !s->obj) continue;
            s->text_w = xml_measure_label_text_w(s->obj);
            lv_obj_set_style_text_align(s->obj, LV_TEXT_ALIGN_LEFT, 0);
        }
        /* Apply current progress immediately so pad_left matches the visual
         * centered position at frame 0 (zero horizontal snap before motion). */
        xml_compact_anim_exec(x, r->compact_progress);
        xml_set_controls_visible(r, false);
        if (animate) {
            r->lyrics_animating = true;
            if (r->cover) lv_image_set_antialias(r->cover, false);
            lv_anim_t a;
            lv_anim_init(&a);
            lv_anim_set_var(&a, x);
            lv_anim_set_values(&a, r->compact_progress, 1000);
            lv_anim_set_time(&a, 240);
            lv_anim_set_path_cb(&a, lv_anim_path_ease_in_out);
            lv_anim_set_exec_cb(&a, xml_compact_anim_exec);
            lv_anim_set_completed_cb(&a, xml_compact_anim_done);
            lv_anim_start(&a);
        } else {
            r->lyrics_animating = false;
            xml_compact_anim_exec(x, 1000);
            lv_obj_update_layout(x->root);
            xml_position_owned_lyrics(x);
            xml_lyrics_set_content_visible(r, true);
            if (r->lyrics_area) {
                lv_obj_remove_flag(r->lyrics_area, LV_OBJ_FLAG_HIDDEN);
                lv_obj_move_foreground(r->lyrics_area);
            }
        }
    } else if (r->compact_applied) {
        xml_lyrics_set_content_visible(r, false);
        if (r->lyrics_area) lv_obj_add_flag(r->lyrics_area, LV_OBJ_FLAG_HIDDEN);
        for (int i = 1; i < 4; i++) {
            xml_saved_geom_t * s = &r->compact_saved[i];
            if (!s->saved || !s->obj) continue;
            s->text_w = xml_measure_label_text_w(s->obj);
            lv_obj_set_style_text_align(s->obj, LV_TEXT_ALIGN_LEFT, 0);
        }
        if (animate) {
            r->lyrics_animating = true;
            if (r->cover) lv_image_set_antialias(r->cover, false);
            lv_anim_t a;
            lv_anim_init(&a);
            lv_anim_set_var(&a, x);
            lv_anim_set_values(&a, r->compact_progress, 0);
            lv_anim_set_time(&a, 240);
            lv_anim_set_path_cb(&a, lv_anim_path_ease_in_out);
            lv_anim_set_exec_cb(&a, xml_compact_anim_exec);
            lv_anim_set_completed_cb(&a, xml_compact_anim_done);
            lv_anim_start(&a);
        } else {
            r->lyrics_animating = false;
            xml_compact_anim_exec(x, 0);
            for (int i = 1; i < 4; i++) {
                xml_saved_geom_t * s = &r->compact_saved[i];
                if (!s->saved || !s->obj) continue;
                lv_obj_set_style_pad_left(s->obj, s->pad_left, 0);
                if (s->has_align) lv_obj_set_style_text_align(s->obj, s->align, 0);
                else lv_obj_remove_local_style_prop(s->obj, LV_STYLE_TEXT_ALIGN, 0);
            }
            r->compact_applied = false;
            xml_set_controls_visible(r, true);
            if (r->dismiss) lv_obj_move_foreground(r->dismiss);
            lv_obj_update_layout(x->root);
        }
    }
}

static void xml_position_owned_lyrics(shelf_wps_xml_t * x)
{
    xml_roles_t * r = &x->roles;
    if (!r->lyrics_owned || !r->lyrics_area) return;
    lv_obj_update_layout(x->root);
    int32_t bottom = 156;
    lv_obj_t * kept[] = { r->card, r->title, r->artist, r->album };
    for (size_t i = 0; i < sizeof(kept) / sizeof(kept[0]); i++) {
        if (!kept[i] || lv_obj_has_flag(kept[i], LV_OBJ_FLAG_HIDDEN)) continue;
        if (lv_obj_get_style_opa(kept[i], 0) < 16) continue;
        lv_area_t a;
        lv_obj_get_coords(kept[i], &a);
        if (a.y2 + 1 > bottom) bottom = a.y2 + 1;
    }
    int32_t top = bottom + 16;
    if (top > 360) top = 176;
    int32_t h = 800 - top - 32;
    if (h < 220) h = 220;
    lv_obj_set_pos(r->lyrics_area, 24, top);
    lv_obj_set_size(r->lyrics_area, 432, h);
    xml_lyrics_layout_slots(r);
}

static void xml_lyrics_finish_timer_cb(lv_timer_t * t)
{
    shelf_wps_xml_t * x = (shelf_wps_xml_t *) lv_timer_get_user_data(t);
    if (!x) return;
    x->lyrics_finish_timer = NULL;
    if (x->root_deleted) return;
    xml_roles_t * r = &x->roles;
    r->lyrics_animating = false;
    if (r->cover) lv_image_set_antialias(r->cover, true);
    lv_anim_timeline_t * done_tl = r->lyrics_open ? x->open_tl : x->close_tl;
    if (done_tl) {
        lv_anim_timeline_pause(done_tl);
        lv_anim_timeline_set_progress(done_tl, LV_ANIM_TIMELINE_PROGRESS_MAX);
    } else if (!r->lyrics_open && x->open_tl) {
        lv_anim_timeline_pause(x->open_tl);
        lv_anim_timeline_set_progress(x->open_tl, 0);
    }
    xml_align_anims_finish(x, r->lyrics_open);
    xml_update_thumbnail_clickable(r);
    if (r->lyrics_open) {
        if (r->lyrics_owned) xml_position_owned_lyrics(x);
        else xml_lyrics_layout_slots(r);
        xml_lyrics_set_content_visible(r, true);
        r->lyrics_start = -1;
        r->lyrics_active_idx = -2;
        if (r->lyrics_area) {
            lv_obj_remove_flag(r->lyrics_area, LV_OBJ_FLAG_HIDDEN);
            if (r->lyrics_owned) lv_obj_move_foreground(r->lyrics_area);
        }
    } else {
        xml_lyrics_set_content_visible(r, false);
        if (r->lyrics_area) lv_obj_add_flag(r->lyrics_area, LV_OBJ_FLAG_HIDDEN);
        if (r->lyrics_owned) xml_set_controls_visible(r, true);
        if (r->dismiss) {
            lv_obj_remove_flag(r->dismiss, LV_OBJ_FLAG_HIDDEN);
            lv_obj_move_foreground(r->dismiss);
        }
    }
}

bool shelf_wps_xml_lyrics_enabled(shelf_wps_xml_t * x)
{
    return x && !x->root_deleted && x->lyrics_enabled;
}

void shelf_wps_xml_set_lyrics(shelf_wps_xml_t * x, bool open, bool animate)
{
    if (!x || x->root_deleted) return;
    xml_roles_t * r = &x->roles;
    if (open && !x->lyrics_enabled) return;

    lv_anim_delete(x, xml_compact_anim_exec);
    if (x->lyrics_finish_timer) {
        lv_timer_delete(x->lyrics_finish_timer);
        x->lyrics_finish_timer = NULL;
    }

    bool was_open = r->lyrics_open;
    r->lyrics_open = open;

    if (!open && !was_open && !animate) {
        r->lyrics_animating = false;
        xml_lyrics_set_content_visible(r, false);
        if (r->lyrics_area) lv_obj_add_flag(r->lyrics_area, LV_OBJ_FLAG_HIDDEN);
        xml_update_thumbnail_clickable(r);
        if (r->dismiss) {
            lv_obj_remove_flag(r->dismiss, LV_OBJ_FLAG_HIDDEN);
            lv_obj_move_foreground(r->dismiss);
        }
        return;
    }

    if (x->open_tl) lv_anim_timeline_pause(x->open_tl);
    if (x->close_tl) lv_anim_timeline_pause(x->close_tl);

    bool has_tl = x->open_tl != NULL;
    if (!has_tl && r->lyrics_owned) {
        xml_apply_compact_header(x, open, animate);
        return;
    }

    if (r->lyrics_owned) {
        if (open) xml_set_controls_visible(r, false);
        else if (!animate) xml_set_controls_visible(r, true);
    } else {
        if (r->dismiss) {
            if (open) lv_obj_add_flag(r->dismiss, LV_OBJ_FLAG_HIDDEN);
            else if (!animate) {
                lv_obj_remove_flag(r->dismiss, LV_OBJ_FLAG_HIDDEN);
                lv_obj_move_foreground(r->dismiss);
            }
        }
    }

    /* Hide lyric text during transition so lyrics never overlap the shrinking
     * cover mid-flight; reveal cleanly in xml_lyrics_finish_timer_cb. Keep
     * XML-authored lyrics_area visible while opening/closing so its bg_opa
     * backdrop fade (e.g. PanoramaPlayer) animates smoothly. */
    if (animate && has_tl) {
        xml_lyrics_set_content_visible(r, false);
        if (r->lyrics_area) {
            if (!r->lyrics_owned) lv_obj_remove_flag(r->lyrics_area, LV_OBJ_FLAG_HIDDEN);
            else lv_obj_add_flag(r->lyrics_area, LV_OBJ_FLAG_HIDDEN);
        }
    } else {
        xml_lyrics_set_content_visible(r, open);
        if (r->lyrics_area) {
            if (open) {
                lv_obj_remove_flag(r->lyrics_area, LV_OBJ_FLAG_HIDDEN);
                if (r->lyrics_owned) lv_obj_move_foreground(r->lyrics_area);
            } else {
                lv_obj_add_flag(r->lyrics_area, LV_OBJ_FLAG_HIDDEN);
            }
        }
    }

    /* Unhide cover_thumbnail before lyrics_open animates its opa 0->255, and
     * disable its clickable flag immediately when closing so dismiss_btn is
     * never blocked. */
    if (r->cover_thumbnail) {
        if (open) {
            lv_obj_remove_flag(r->cover_thumbnail, LV_OBJ_FLAG_HIDDEN);
            lv_obj_add_flag(r->cover_thumbnail, LV_OBJ_FLAG_CLICKABLE);
            lv_obj_move_foreground(r->cover_thumbnail);
        } else {
            lv_obj_clear_flag(r->cover_thumbnail, LV_OBJ_FLAG_CLICKABLE);
            if (!animate) lv_obj_add_flag(r->cover_thumbnail, LV_OBJ_FLAG_HIDDEN);
        }
    }

    lv_anim_timeline_t * tl = open ? x->open_tl : x->close_tl;
    if (animate && open && x->open_tl) {
        r->lyrics_animating = true;
        if (r->cover) lv_image_set_antialias(r->cover, false);
        lv_anim_timeline_set_reverse(x->open_tl, false);
        lv_anim_timeline_set_progress(x->open_tl, 0);
        xml_align_anims_start(x, true);
        uint32_t ms = lv_anim_timeline_start(x->open_tl);
        x->lyrics_finish_timer = lv_timer_create(xml_lyrics_finish_timer_cb,
                                                 ms > 0 ? ms + 20 : 300, x);
        if (x->lyrics_finish_timer) lv_timer_set_repeat_count(x->lyrics_finish_timer, 1);
    } else if (animate && !open && x->close_tl) {
        r->lyrics_animating = true;
        if (r->cover) lv_image_set_antialias(r->cover, false);
        lv_anim_timeline_set_reverse(x->close_tl, false);
        lv_anim_timeline_set_progress(x->close_tl, 0);
        xml_align_anims_start(x, false);
        uint32_t ms = lv_anim_timeline_start(x->close_tl);
        x->lyrics_finish_timer = lv_timer_create(xml_lyrics_finish_timer_cb,
                                                 ms > 0 ? ms + 20 : 300, x);
        if (x->lyrics_finish_timer) lv_timer_set_repeat_count(x->lyrics_finish_timer, 1);
    } else if (animate && !open && x->open_tl) {
        r->lyrics_animating = true;
        if (r->cover) lv_image_set_antialias(r->cover, false);
        lv_anim_timeline_set_progress(x->open_tl, 0xFFFF);
        lv_anim_timeline_set_reverse(x->open_tl, true);
        xml_align_anims_start(x, false);
        uint32_t ms = lv_anim_timeline_start(x->open_tl);
        x->lyrics_finish_timer = lv_timer_create(xml_lyrics_finish_timer_cb,
                                                 ms > 0 ? ms + 20 : 300, x);
        if (x->lyrics_finish_timer) lv_timer_set_repeat_count(x->lyrics_finish_timer, 1);
    } else if (has_tl) {
        r->lyrics_animating = false;
        if (r->cover) lv_image_set_antialias(r->cover, true);
        lv_anim_timeline_t * jump_tl = open ? x->open_tl : (x->close_tl ? x->close_tl : x->open_tl);
        if (jump_tl) {
            lv_anim_timeline_set_reverse(jump_tl, false);
            if (!open && jump_tl == x->open_tl) {
                lv_anim_timeline_set_progress(jump_tl, 0);
            } else {
                lv_anim_timeline_set_progress(jump_tl, 0);
                lv_anim_timeline_set_progress(jump_tl, 0xFFFF);
            }
        }
        xml_align_anims_finish(x, open);
        lv_obj_update_layout(x->root);
        xml_update_thumbnail_clickable(r);
        if (open) {
            if (r->lyrics_owned) xml_position_owned_lyrics(x);
            else xml_lyrics_layout_slots(r);
            r->lyrics_start = -1;
            r->lyrics_active_idx = -2;
        }
    }

    if (r->lyrics_dim && !tl)
        lv_obj_set_style_opa(r->lyrics_dim, open ? 170 : 0, 0);
}
