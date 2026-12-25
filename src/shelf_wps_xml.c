#define _GNU_SOURCE
#include "shelf_wps_xml.h"
#include "shelf.h"
#include "shelf_audio.h"

#include "lv_xml.h"
#include "lv_xml_compat.h"
#include "lvgl/src/misc/lv_anim_timeline.h"

#include <dirent.h>
#include <errno.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#define XML_COMPONENT "compas_player_layout"
#define XML_MAX_LAYOUTS 48
#define XML_LYRIC_SLOTS 7
#define XML_LYRIC_STEP 46

typedef struct {
    char path[640];
    char title[96];
} xml_layout_t;

static bool g_xml_ready;
static xml_layout_t g_layouts[XML_MAX_LAYOUTS];
static int g_layout_count;
static bool g_layouts_scanned;
static char g_selected[640];
static bool g_selected_loaded;
static bool g_component_registered;

static void xml_cover_size_cb(lv_event_t * e);

typedef struct {
    lv_obj_t * card;
    lv_obj_t * cover;
    lv_obj_t * title;
    lv_obj_t * artist;
    lv_obj_t * album;
    lv_obj_t * play;
    lv_obj_t * prev;
    lv_obj_t * next;
    lv_obj_t * order;
    lv_obj_t * more;
    lv_obj_t * dismiss;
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
    lv_obj_t * lyrics_toggle;
    lv_obj_t * cover_thumbnail;
    lv_obj_t * background;
    lv_obj_t * overlay;
    lv_obj_t * play_circle;
    lv_obj_t * lyrics_labels[XML_LYRIC_SLOTS];
    lv_obj_t * lyrics_msg;
    bool lyrics_owned;
    char lyrics_key[800];
    int lyrics_start;
    int lyrics_active_idx;
    bool lyrics_open;
    char title_cache[256];
    char artist_cache[160];
    char album_cache[160];
    char format_cache[16];
    char pos_cache[16];
    char dur_cache[16];
    char song_cache[24];
    char cover_key[900];
    int progress_cache;
    int play_state;
    bool progress_valid;
    bool quality_valid;
    bool quality_hidden;
} xml_roles_t;

struct shelf_wps_xml {
    lv_obj_t * root;
    lv_obj_t * xml_root;
    lv_obj_t * bg_img;
    uint16_t * bg_pixels;
    lv_image_dsc_t bg_dsc;
    uint16_t * full_pixels;
    lv_image_dsc_t full_dsc;
    bool full_active;
    bool lyrics_enabled;
    bool full_lyrics;
    shelf_wps_xml_ops_t ops;
    xml_roles_t roles;
    lv_anim_timeline_t * open_tl;
    lv_anim_timeline_t * close_tl;
    char path[640];
};

static void xml_action_noop(lv_event_t * e)
{
    (void) e;
}

static void xml_add_layout(const char * path, const char * plugin)
{
    if (g_layout_count >= XML_MAX_LAYOUTS) return;
    for (int i = 0; i < g_layout_count; i++)
        if (strcmp(g_layouts[i].path, path) == 0) return;
    xml_layout_t * l = &g_layouts[g_layout_count];
    snprintf(l->path, sizeof(l->path), "%s", path);
    snprintf(l->title, sizeof(l->title), "%s", plugin && plugin[0] ? plugin : "Compas");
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
    lv_xml_init();
    lv_font_t * f14 = g_font_14 ? g_font_14 : g_font_12;
    lv_font_t * f18 = g_font_18 ? g_font_18 : f14;
    lv_font_t * f24 = g_font_24 ? g_font_24 : f18;
    lv_font_t * f30 = g_font_30 ? g_font_30 : f24;
    lv_xml_register_font(NULL, "player_title", f30);
    lv_xml_register_font(NULL, "player_meta", f14);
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
        snprintf(opt, sizeof(opt), "%s/.plugins", root);
        xml_scan_plugins(opt);
    }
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
        {"collect_out", "thumb_up"}, {"collect_out_s", "thumb_up"},
        {"collect_in", "thumb_up_fill"},
        {"quality_waveform", "waves"}, {"order", "repeat"},
        {"order_s", "repeat"}, {"loop", "repeat"}, {"loop_s", "repeat"},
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
    char * dot = strrchr(xml_path, '.');
    const char * base = xml_path;
    if (slash) base = slash + 1;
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
    (void) dot;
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
    shelf_wps_xml_t * x = (shelf_wps_xml_t *) lv_event_get_user_data(e);
    if (x && x->ops.cover_clicked) x->ops.cover_clicked(x->ops.user);
}

static void xml_play_cb(lv_event_t * e)
{
    shelf_wps_xml_t * x = (shelf_wps_xml_t *) lv_event_get_user_data(e);
    if (x && x->ops.play) x->ops.play(x->ops.user);
}

static void xml_prev_cb(lv_event_t * e)
{
    shelf_wps_xml_t * x = (shelf_wps_xml_t *) lv_event_get_user_data(e);
    if (x && x->ops.prev) x->ops.prev(x->ops.user);
}

static void xml_next_cb(lv_event_t * e)
{
    shelf_wps_xml_t * x = (shelf_wps_xml_t *) lv_event_get_user_data(e);
    if (x && x->ops.next) x->ops.next(x->ops.user);
}

static void xml_order_cb(lv_event_t * e)
{
    shelf_wps_xml_t * x = (shelf_wps_xml_t *) lv_event_get_user_data(e);
    if (x && x->ops.order) x->ops.order(x->ops.user);
}

static void xml_more_cb(lv_event_t * e)
{
    shelf_wps_xml_t * x = (shelf_wps_xml_t *) lv_event_get_user_data(e);
    if (x && x->ops.more) x->ops.more(x->ops.user);
}

static void xml_dismiss_cb(lv_event_t * e)
{
    shelf_wps_xml_t * x = (shelf_wps_xml_t *) lv_event_get_user_data(e);
    if (x && x->ops.dismiss) x->ops.dismiss(x->ops.user);
}

static void xml_seek_cb(lv_event_t * e)
{
    shelf_wps_xml_t * x = (shelf_wps_xml_t *) lv_event_get_user_data(e);
    if (!x || !x->ops.seek) return;
    lv_obj_t * slider = (lv_obj_t *) lv_event_get_target(e);
    int v = 0;
    if (lv_obj_check_type(slider, &lv_arc_class))
        v = (int) lv_arc_get_value(slider);
    else
        v = (int) lv_slider_get_value(slider);
    if (v < 0) v = 0;
    if (v > 100) v = 100;
    uint64_t dur = 0;
    /* The duration is refreshed by update(); read it from the XML state's
     * cached handle through the title label's user_data is not available, so
     * use the current audio state. */
    shelf_audio_state_t st;
    if (shelf_audio_read_state(&st)) dur = st.duration_ms;
    if (dur > 0) x->ops.seek(x->ops.user, dur * (uint64_t) v / 100u);
}

static void xml_scroll_event_cb(lv_event_t * e)
{
    xml_cover_cb(e);
}

static void xml_lyrics_reset(xml_roles_t * r)
{
    r->lyrics_start = -1;
    r->lyrics_active_idx = -2;
    r->lyrics_key[0] = '\0';
}

static void xml_label_if_changed(lv_obj_t * label, const char * text);

static void xml_lyrics_set_text(xml_roles_t * r, const shelf_lyrics_t * lyrics,
                                int start, int active)
{
    if (!r->lyrics_area) return;
    for (int i = 0; i < XML_LYRIC_SLOTS; i++) {
        lv_obj_t * l = r->lyrics_labels[i];
        if (!l) continue;
        int idx = start + i;
        if (!lyrics || idx < 0 || idx >= lyrics->count) {
            if (!lv_obj_has_flag(l, LV_OBJ_FLAG_HIDDEN))
                lv_obj_add_flag(l, LV_OBJ_FLAG_HIDDEN);
            continue;
        }
        if (lv_obj_has_flag(l, LV_OBJ_FLAG_HIDDEN))
            lv_obj_remove_flag(l, LV_OBJ_FLAG_HIDDEN);
        xml_label_if_changed(l, lyrics->lines[idx].text);
        bool cur = idx == active;
        lv_obj_set_style_text_font(l, cur && g_font_18 ? g_font_18 : g_font_14, 0);
        lv_obj_set_style_text_color(l, cur ? lv_color_white() : lv_color_hex(0x9AA6B8), 0);
        lv_obj_set_style_text_opa(l, cur ? LV_OPA_COVER : 190, 0);
    }
    if (r->lyrics_msg) {
        if (!lyrics || lyrics->count == 0) {
            xml_label_if_changed(r->lyrics_msg, lyrics && lyrics->count == 0 ? "暂无歌词" : "暂无播放歌曲");
            if (lv_obj_has_flag(r->lyrics_msg, LV_OBJ_FLAG_HIDDEN))
                lv_obj_remove_flag(r->lyrics_msg, LV_OBJ_FLAG_HIDDEN);
        } else if (!lv_obj_has_flag(r->lyrics_msg, LV_OBJ_FLAG_HIDDEN)) {
            lv_obj_add_flag(r->lyrics_msg, LV_OBJ_FLAG_HIDDEN);
        }
    }
    if (r->lyrics_active) {
        const char * text = "";
        if (lyrics && active >= 0 && active < lyrics->count)
            text = lyrics->lines[active].text;
        xml_label_if_changed(r->lyrics_active, text);
    }
}

static void xml_lyrics_refresh(xml_roles_t * r, const shelf_wps_xml_state_t * state)
{
    if (!r->lyrics_area) return;
    const shelf_lyrics_t * lyrics = state->lyrics;
    const char * key = state->lyrics_key ? state->lyrics_key : "";
    if (strcmp(r->lyrics_key, key) != 0) {
        snprintf(r->lyrics_key, sizeof(r->lyrics_key), "%s", key);
        r->lyrics_start = -1;
        r->lyrics_active_idx = -2;
    }
    if (!lyrics || lyrics->count == 0) {
        xml_lyrics_set_text(r, lyrics, 0, -1);
        return;
    }
    int active = lyrics->synced ? shelf_lyrics_line_at(lyrics, state->position_ms) : -1;
    int start = active >= 0 ? active - XML_LYRIC_SLOTS / 2 : 0;
    if (start < 0) start = 0;
    int max_start = lyrics->count - XML_LYRIC_SLOTS;
    if (max_start < 0) max_start = 0;
    if (start > max_start) start = max_start;
    if (start == r->lyrics_start && active == r->lyrics_active_idx) return;
    r->lyrics_start = start;
    r->lyrics_active_idx = active;
    xml_lyrics_set_text(r, lyrics, start, active);
}

static bool xml_create_lyrics_area(xml_roles_t * r, lv_obj_t * parent)
{
    if (!r->lyrics_area) {
        r->lyrics_area = lv_obj_create(parent);
        lv_obj_remove_style_all(r->lyrics_area);
        lv_obj_set_pos(r->lyrics_area, 30, 140);
        lv_obj_set_size(r->lyrics_area, 420, 480);
        lv_obj_set_style_bg_opa(r->lyrics_area, LV_OPA_TRANSP, 0);
        lv_obj_clear_flag(r->lyrics_area, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_clear_flag(r->lyrics_area, LV_OBJ_FLAG_SCROLLABLE);
        r->lyrics_owned = true;
    }
    int h = (int) lv_obj_get_height(r->lyrics_area);
    if (h <= 0) h = 400;
    int cy = h / 2;
    for (int i = 0; i < XML_LYRIC_SLOTS; i++) {
        lv_obj_t * l = lv_label_create(r->lyrics_area);
        lv_label_set_text(l, "");
        lv_obj_set_style_text_font(l, g_font_14, 0);
        lv_label_set_long_mode(l, LV_LABEL_LONG_MODE_DOTS);
        lv_obj_set_style_text_align(l, LV_TEXT_ALIGN_CENTER, 0);
        lv_obj_set_style_text_color(l, lv_color_hex(0x9AA6B8), 0);
        lv_obj_set_pos(l, 0, cy + (i - XML_LYRIC_SLOTS / 2) * XML_LYRIC_STEP - 18);
        lv_obj_set_size(l, lv_pct(100), 36);
        lv_obj_clear_flag(l, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_add_flag(l, LV_OBJ_FLAG_HIDDEN);
        r->lyrics_labels[i] = l;
    }
    r->lyrics_msg = lv_label_create(r->lyrics_area);
    lv_label_set_text(r->lyrics_msg, "暂无歌词");
    lv_obj_set_style_text_font(r->lyrics_msg, g_font_14, 0);
    lv_label_set_long_mode(r->lyrics_msg, LV_LABEL_LONG_MODE_WRAP);
    lv_obj_set_style_text_align(r->lyrics_msg, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_style_text_color(r->lyrics_msg, lv_color_hex(0xB9C2D2), 0);
    lv_obj_set_pos(r->lyrics_msg, 20, cy - 30);
    lv_obj_set_size(r->lyrics_msg, lv_pct(100) - 40, 60);
    lv_obj_add_flag(r->lyrics_msg, LV_OBJ_FLAG_HIDDEN);
    lv_obj_add_flag(r->lyrics_area, LV_OBJ_FLAG_HIDDEN);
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

static bool xml_has_local_prop(lv_obj_t * obj, lv_style_prop_t prop)
{
    lv_style_value_t v;
    return lv_obj_get_local_style_prop(obj, prop, &v, 0) == LV_STYLE_RES_FOUND;
}

/* Compas runs a dark theme, so XML widgets that omit colors expect light text
 * and a dark/transparent backdrop. Shelf does not install that theme; apply
 * the same defaults only to the XML tree so the rest of the UI is untouched. */
static void xml_prepare_children(lv_obj_t * parent)
{
    uint32_t n = lv_obj_get_child_count(parent);
    for (uint32_t i = 0; i < n; i++) {
        lv_obj_t * child = lv_obj_get_child(parent, (int32_t) i);
        if (!child) continue;
        if (!xml_has_local_prop(child, LV_STYLE_BG_COLOR)) {
            lv_opa_t opa = lv_obj_get_style_bg_opa(child, 0);
            if (opa > LV_OPA_TRANSP)
                lv_obj_set_style_bg_color(child, lv_color_hex(0x090d11), 0);
        }
        xml_prepare_children(child);
    }
}

static void xml_prepare_root(shelf_wps_xml_t * x)
{
    if (!x || !x->root || !x->xml_root) return;
    lv_obj_set_style_text_color(x->root, lv_color_hex(0xf2f3f4), 0);
    if (!xml_has_local_prop(x->xml_root, LV_STYLE_TEXT_COLOR))
        lv_obj_set_style_text_color(x->xml_root, lv_color_hex(0xf2f3f4), 0);

    lv_opa_t opa = lv_obj_get_style_bg_opa(x->xml_root, 0);
    if (opa > LV_OPA_TRANSP) {
        bool transparent = false;
        if (!xml_has_local_prop(x->xml_root, LV_STYLE_BG_COLOR)) {
            transparent = true;
        } else {
            lv_color_t bg = lv_obj_get_style_bg_color(x->xml_root, 0);
            if ((lv_color_to_u32(bg) & 0xffffffu) == 0x090d11u) transparent = true;
        }
        if (transparent)
            lv_obj_set_style_bg_opa(x->xml_root, LV_OPA_TRANSP, 0);
    }
    xml_prepare_children(x->xml_root);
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
    shelf_log("wps xml: component ok scope=%p", (void *) scope);
    register_layout_folder_images(scope, path);
    register_builtin_images(scope);
    shelf_log("wps xml: images registered");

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

    x->root = lv_obj_create(parent);
    lv_obj_remove_style_all(x->root);
    lv_obj_set_pos(x->root, 0, 0);
    lv_obj_set_size(x->root, 480, 800);
    lv_obj_set_style_bg_color(x->root, lv_color_hex(0x000000), 0);
    lv_obj_set_style_bg_opa(x->root, LV_OPA_COVER, 0);
    lv_obj_clear_flag(x->root, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_flag(x->root, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(x->root, LV_OBJ_FLAG_GESTURE_BUBBLE);
    x->bg_img = lv_image_create(x->root);
    lv_obj_set_pos(x->bg_img, 0, 0);
    lv_obj_set_size(x->bg_img, 480, 800);
    lv_obj_clear_flag(x->bg_img, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_flag(x->bg_img, LV_OBJ_FLAG_HIDDEN);

    x->xml_root = lv_xml_create(x->root, XML_COMPONENT, NULL);
    shelf_log("wps xml: create ret=%p", (void *) x->xml_root);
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
    xml_prepare_root(x);

    r->card = role(x->xml_root, "cover_card");
    r->cover = role(x->xml_root, "cover_img");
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
    r->lyrics_toggle = role(x->xml_root, "lyrics_toggle");
    r->cover_thumbnail = role(x->xml_root, "cover_thumbnail");
    r->background = role(x->xml_root, "background_img");
    r->overlay = role(x->xml_root, "overlay_panel");
    if (r->overlay) {
        lv_obj_set_style_bg_color(r->overlay, lv_color_hex(0x000000), 0);
        lv_obj_set_style_bg_opa(r->overlay, LV_OPA_TRANSP, 0);
    }
    shelf_log("wps xml: roles card=%p cover=%p title=%p lyrics=%p",
              (void *) r->card, (void *) r->cover, (void *) r->title,
              (void *) r->lyrics_area);

    bind_click(r->cover, xml_cover_cb, x);
    bind_click(r->card, xml_cover_cb, x);
    if (r->card)
        lv_obj_add_event_cb(r->card, xml_cover_size_cb, LV_EVENT_SIZE_CHANGED, x);
    bind_click(r->lyrics_toggle, xml_cover_cb, x);
    bind_click(r->play, xml_play_cb, x);
    bind_click(r->play_circle, xml_play_cb, x);
    bind_click(r->prev, xml_prev_cb, x);
    bind_click(r->next, xml_next_cb, x);
    bind_click(r->order, xml_order_cb, x);
    bind_click(r->more, xml_more_cb, x);
    bind_click(r->dismiss, xml_dismiss_cb, x);
    if (r->progress) {
        /* A full-screen arc (Orbit/Gallery) sits above the cover. Respect its
         * XML clickable flag instead of forcing it to steal cover taps. */
        if (lv_obj_check_type(r->progress, &lv_arc_class))
            lv_obj_clear_flag(r->progress, LV_OBJ_FLAG_CLICKABLE);
        if (lv_obj_has_flag(r->progress, LV_OBJ_FLAG_CLICKABLE)) {
            lv_obj_clear_flag(r->progress, LV_OBJ_FLAG_GESTURE_BUBBLE);
            lv_obj_add_event_cb(r->progress, xml_seek_cb, LV_EVENT_VALUE_CHANGED, x);
        }
    }
    lv_obj_t * one_line[] = { r->title, r->artist, r->album };
    for (size_t i = 0; i < sizeof(one_line) / sizeof(one_line[0]); i++) {
        if (!one_line[i]) continue;
        const lv_font_t * font = lv_obj_get_style_text_font(one_line[i], 0);
        if (font) lv_obj_set_height(one_line[i], lv_font_get_line_height(font));
        lv_label_set_long_mode(one_line[i], LV_LABEL_LONG_MODE_DOTS);
    }

    if (r->lyrics_area) {
        lv_obj_add_flag(r->lyrics_area, LV_OBJ_FLAG_HIDDEN);
        lv_obj_add_flag(r->lyrics_area, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_clear_flag(r->lyrics_area, LV_OBJ_FLAG_GESTURE_BUBBLE);
        lv_obj_add_event_cb(r->lyrics_area, xml_scroll_event_cb, LV_EVENT_CLICKED, x);
    }
    shelf_log("wps xml: clicks bound");
    xml_create_lyrics_area(r, x->root);
    if (r->lyrics_owned && r->lyrics_area) {
        lv_obj_add_flag(r->lyrics_area, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_clear_flag(r->lyrics_area, LV_OBJ_FLAG_GESTURE_BUBBLE);
        lv_obj_add_event_cb(r->lyrics_area, xml_scroll_event_cb, LV_EVENT_CLICKED, x);
    }
    shelf_log("wps xml: lyrics area built");

    (void) scope;
    x->open_tl = xml_find_timeline(x->xml_root, "lyrics_open");
    x->close_tl = xml_find_timeline(x->xml_root, "lyrics_close");
    if (x->open_tl) lv_anim_timeline_set_progress(x->open_tl, 0);
    if (x->close_tl) lv_anim_timeline_set_progress(x->close_tl, 0xFFFF);
    shelf_log("wps xml: timelines open=%p close=%p", (void *) x->open_tl,
              (void *) x->close_tl);
    shelf_log("wps xml: layout=%s open_tl=%d close_tl=%d lyrics_area=%s",
              path, x->open_tl ? 1 : 0, x->close_tl ? 1 : 0,
              r->lyrics_area ? "yes" : "no");
    return x;
}

void shelf_wps_xml_destroy(shelf_wps_xml_t * x)
{
    if (!x) return;
    if (g_component_registered) {
        lv_xml_component_unregister(XML_COMPONENT);
        g_component_registered = false;
    }
    free(x->bg_pixels);
    x->bg_pixels = NULL;
    free(x->full_pixels);
    x->full_pixels = NULL;
    free(x);
}

lv_obj_t * shelf_wps_xml_root(shelf_wps_xml_t * x)
{
    return x ? x->root : NULL;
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

static void xml_fit_cover(shelf_wps_xml_t * x)
{
    if (!x || !x->roles.cover || !x->roles.card) return;
    lv_obj_t * cover = x->roles.cover;
    lv_obj_t * card = x->roles.card;
    /* Only auto-sized cover images need explicit scaling. Layouts that set a
     * percentage/fixed size on cover_img already track the card themselves. */
    if (lv_obj_get_style_width(cover, LV_PART_MAIN) != LV_SIZE_CONTENT ||
        lv_obj_get_style_height(cover, LV_PART_MAIN) != LV_SIZE_CONTENT)
        return;
    int32_t sw = lv_image_get_src_width(cover);
    int32_t sh = lv_image_get_src_height(cover);
    int32_t cw = lv_obj_get_width(card);
    int32_t ch = lv_obj_get_height(card);
    if (sw <= 0 || sh <= 0 || cw <= 0 || ch <= 0) return;
    int32_t scale_w = (cw * LV_SCALE_NONE + sw - 1) / sw;
    int32_t scale_h = (ch * LV_SCALE_NONE + sh - 1) / sh;
    int32_t scale = scale_w > scale_h ? scale_w : scale_h;
    if (scale < 1) scale = 1;
    lv_image_set_scale(cover, scale);
    lv_obj_align(cover, LV_ALIGN_CENTER, 0, 0);
}

static void xml_cover_size_cb(lv_event_t * e)
{
    shelf_wps_xml_t * x = (shelf_wps_xml_t *) lv_event_get_user_data(e);
    xml_fit_cover(x);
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
            int r = (((p00 >> 11) & 31) * w00 + ((p01 >> 11) & 31) * w01 +
                     ((p10 >> 11) & 31) * w10 + ((p11 >> 11) & 31) * w11) >> 16;
            int g = (((p00 >> 5) & 63) * w00 + ((p01 >> 5) & 63) * w01 +
                     ((p10 >> 5) & 63) * w10 + ((p11 >> 5) & 63) * w11) >> 16;
            int b = ((p00 & 31) * w00 + (p01 & 31) * w01 +
                     (p10 & 31) * w10 + (p11 & 31) * w11) >> 16;
            out[(size_t) y * 480 + (size_t) x] =
                (uint16_t) ((r << 11) | (g << 5) | b);
        }
    }
    return true;
}

/* Fullbleed stacks 24 full-width black scrim layers over the screen-size
 * cover. Baking their combined alpha into the pre-scaled cover turns every
 * full-screen redraw into one image blit instead of 25 alpha blends. */
static void xml_bake_full_scrims(shelf_wps_xml_t * x)
{
    if (!x || !x->full_pixels || !x->xml_root) return;
    uint8_t alpha[800];
    memset(alpha, 0, sizeof(alpha));
    lv_area_t root_area;
    lv_obj_get_coords(x->xml_root, &root_area);
    uint32_t count = lv_obj_get_child_count(x->xml_root);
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
    }
    for (int y = 0; y < 800; y++) {
        if (!alpha[y]) continue;
        uint32_t f = 255u - alpha[y];
        uint16_t * row = x->full_pixels + (size_t) y * 480;
        for (int px = 0; px < 480; px++) {
            uint16_t p = row[px];
            uint32_t r = ((p >> 11) & 31) * f / 255u;
            uint32_t g = ((p >> 5) & 63) * f / 255u;
            uint32_t b = (p & 31) * f / 255u;
            row[px] = (uint16_t) ((r << 11) | (g << 5) | b);
        }
    }
}

static bool xml_set_cover(shelf_wps_xml_t * x, const shelf_wps_xml_state_t * st)
{
    xml_roles_t * r = &x->roles;
    char src[920];
    char key[900];
    const char * fallback = NULL;
    if (st->cover_valid && st->cover_pixels && st->cover_dsc) {
        snprintf(key, sizeof(key), "dsc:%s:%dx%d:%p", st->cover_id ? st->cover_id : "",
                 (int) st->cover_dsc->header.w, (int) st->cover_dsc->header.h,
                 st->cover_dsc->data);
        if (strcmp(key, r->cover_key) == 0) return false;
        snprintf(r->cover_key, sizeof(r->cover_key), "%s", key);
        bool full = r->card &&
                    lv_obj_get_width(r->card) >= 479 &&
                    lv_obj_get_height(r->card) >= 799;
        if (full) {
            if (!x->full_pixels)
                x->full_pixels = (uint16_t *) malloc(480u * 800u * 2u);
            if (x->full_pixels && xml_make_full_cover(st->cover_dsc, x->full_pixels)) {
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
                if (r->cover_thumbnail) lv_image_set_src(r->cover_thumbnail, st->cover_dsc);
                return true;
            }
        }
        x->full_active = false;
        if (r->cover) lv_image_set_src(r->cover, st->cover_dsc);
        if (r->cover_thumbnail) lv_image_set_src(r->cover_thumbnail, st->cover_dsc);
        return true;
    }
    if (st->cover_valid && st->cover_path && st->cover_path[0]) {
        snprintf(src, sizeof(src), "S:%s", st->cover_path);
        snprintf(key, sizeof(key), "path:%s:%s", st->cover_id ? st->cover_id : "",
                 st->cover_path);
        if (strcmp(key, r->cover_key) == 0) return false;
        snprintf(r->cover_key, sizeof(r->cover_key), "%s", key);
        if (r->cover) lv_image_set_src(r->cover, src);
        if (r->cover_thumbnail) lv_image_set_src(r->cover_thumbnail, src);
        return true;
    }
    if (strcmp(r->cover_key, "fallback") == 0) return false;
    snprintf(r->cover_key, sizeof(r->cover_key), "fallback");
    icon_src("music_note", src, sizeof(src));
    fallback = src;
    if (r->cover) lv_image_set_src(r->cover, fallback);
    if (r->cover_thumbnail) lv_image_set_src(r->cover_thumbnail, fallback);
    return true;
}

#define BG_WORK_W 60
#define BG_WORK_H 100

static void bg_box_blur(uint8_t * plane, uint8_t * tmp, int w, int h,
                        int radius, int passes)
{
    for (int p = 0; p < passes; p++) {
        for (int y = 0; y < h; y++) {
            uint8_t * row = plane + (size_t) y * w;
            uint8_t * out = tmp + (size_t) y * w;
            int sum = 0;
            for (int i = -radius; i <= radius; i++) {
                int x = i < 0 ? 0 : (i >= w ? w - 1 : i);
                sum += row[x];
            }
            int window = radius * 2 + 1;
            for (int x = 0; x < w; x++) {
                out[x] = (uint8_t) (sum / window);
                int add = x + radius + 1;
                if (add >= w) add = w - 1;
                int rem = x - radius;
                if (rem < 0) rem = 0;
                sum += row[add] - row[rem];
            }
        }
        memcpy(plane, tmp, (size_t) w * h);
        for (int x = 0; x < w; x++) {
            int sum = 0;
            for (int i = -radius; i <= radius; i++) {
                int y = i < 0 ? 0 : (i >= h ? h - 1 : i);
                sum += plane[(size_t) y * w + x];
            }
            int window = radius * 2 + 1;
            for (int y = 0; y < h; y++) {
                tmp[(size_t) y * w + x] = (uint8_t) (sum / window);
                int add = y + radius + 1;
                if (add >= h) add = h - 1;
                int rem = y - radius;
                if (rem < 0) rem = 0;
                sum += plane[(size_t) add * w + x] - plane[(size_t) rem * w + x];
            }
        }
        memcpy(plane, tmp, (size_t) w * h);
    }
}

/* Build a dark, heavily blurred 480x800 backdrop directly from the decoded
 * RGB565 cover. Unlike a screen/object snapshot this does not depend on the
 * target's framebuffer snapshot path. */
static bool xml_make_backdrop(const lv_image_dsc_t * dsc, uint16_t * out)
{
    if (!dsc || !dsc->data || dsc->header.cf != LV_COLOR_FORMAT_RGB565) return false;
    int sw = (int) dsc->header.w;
    int sh = (int) dsc->header.h;
    uint32_t stride = dsc->header.stride;
    if (sw <= 0 || sh <= 0 || stride < (uint32_t) sw * 2u) return false;
    uint8_t * planes = (uint8_t *) malloc((size_t) BG_WORK_W * BG_WORK_H * 4u);
    if (!planes) return false;
    size_t n = (size_t) BG_WORK_W * BG_WORK_H;
    uint8_t * rp = planes;
    uint8_t * gp = planes + n;
    uint8_t * bp = planes + n * 2u;
    uint8_t * tmp = planes + n * 3u;
    for (int y = 0; y < BG_WORK_H; y++) {
        int sy0 = y * sh / BG_WORK_H;
        int sy1 = (y + 1) * sh / BG_WORK_H;
        if (sy1 <= sy0) sy1 = sy0 + 1;
        if (sy1 > sh) sy1 = sh;
        for (int x = 0; x < BG_WORK_W; x++) {
            int sx0 = x * sw / BG_WORK_W;
            int sx1 = (x + 1) * sw / BG_WORK_W;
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
            rp[o] = (uint8_t) ((tr * 255u) / (cnt * 31u));
            gp[o] = (uint8_t) ((tg * 255u) / (cnt * 63u));
            bp[o] = (uint8_t) ((tb * 255u) / (cnt * 31u));
        }
    }
    bg_box_blur(rp, tmp, BG_WORK_W, BG_WORK_H, 8, 3);
    bg_box_blur(gp, tmp, BG_WORK_W, BG_WORK_H, 8, 3);
    bg_box_blur(bp, tmp, BG_WORK_W, BG_WORK_H, 8, 3);
    for (int y = 0; y < 800; y++) {
        int fy = y * (BG_WORK_H - 1) / 799;
        for (int x = 0; x < 480; x++) {
            int fx = x * (BG_WORK_W - 1) / 479;
            size_t o = (size_t) fy * BG_WORK_W + fx;
            int r = rp[o] * 58 / 100;
            int g = gp[o] * 58 / 100;
            int b = bp[o] * 58 / 100;
            out[(size_t) y * 480 + (size_t) x] =
                (uint16_t) (((r >> 3) << 11) | ((g >> 2) << 5) | (b >> 3));
        }
    }
    free(planes);
    return true;
}

static void xml_set_backdrop(shelf_wps_xml_t * x, const shelf_wps_xml_state_t * st)
{
    if (!x || !x->bg_img) return;
    if (x->roles.card &&
        lv_obj_get_width(x->roles.card) >= 479 &&
        lv_obj_get_height(x->roles.card) >= 799) {
        if (!lv_obj_has_flag(x->bg_img, LV_OBJ_FLAG_HIDDEN))
            lv_obj_add_flag(x->bg_img, LV_OBJ_FLAG_HIDDEN);
        return;
    }
    uint16_t * pixels = NULL;
    if (st && st->cover_valid && st->cover_pixels && st->cover_dsc) {
        pixels = (uint16_t *) malloc(480u * 800u * 2u);
        if (pixels && !xml_make_backdrop(st->cover_dsc, pixels)) {
            free(pixels);
            pixels = NULL;
        }
    }
    if (pixels) {
        free(x->bg_pixels);
        x->bg_pixels = pixels;
        memset(&x->bg_dsc, 0, sizeof(x->bg_dsc));
        x->bg_dsc.header.magic = LV_IMAGE_HEADER_MAGIC;
        x->bg_dsc.header.cf = LV_COLOR_FORMAT_RGB565;
        x->bg_dsc.header.w = 480;
        x->bg_dsc.header.h = 800;
        x->bg_dsc.header.stride = 480 * 2;
        x->bg_dsc.data_size = 480 * 800 * 2;
        x->bg_dsc.data = (const uint8_t *) pixels;
        lv_image_set_src(x->bg_img, &x->bg_dsc);
        lv_obj_remove_flag(x->bg_img, LV_OBJ_FLAG_HIDDEN);
        if (x->roles.background) {
            lv_image_set_src(x->roles.background, &x->bg_dsc);
            lv_obj_set_style_image_recolor_opa(x->roles.background, 0, 0);
        }
        return;
    }
    if (!lv_obj_has_flag(x->bg_img, LV_OBJ_FLAG_HIDDEN))
        lv_obj_add_flag(x->bg_img, LV_OBJ_FLAG_HIDDEN);
    if (st && st->cover_valid && st->cover_path && st->cover_path[0]) {
        if (x->roles.background) {
            char src[920];
            snprintf(src, sizeof(src), "S:%s", st->cover_path);
            lv_image_set_src(x->roles.background, src);
            lv_obj_set_style_image_recolor_opa(x->roles.background, 0, 0);
        }
    } else if (x->roles.background) {
        lv_image_set_src(x->roles.background, NULL);
    }
}

void shelf_wps_xml_update(shelf_wps_xml_t * x, const shelf_wps_xml_state_t * st)
{
    if (!x || !st) return;
    xml_roles_t * r = &x->roles;
    xml_label_cached(r->title, r->title_cache, sizeof(r->title_cache),
                     st->have_track && st->title ? st->title : "未播放");
    xml_label_cached(r->artist, r->artist_cache, sizeof(r->artist_cache),
                     st->have_track && st->artist && st->artist[0] ? st->artist : "Shelf 音乐");
    xml_label_cached(r->album, r->album_cache, sizeof(r->album_cache),
                     st->have_track && st->album ? st->album : "");
    xml_label_cached(r->format, r->format_cache, sizeof(r->format_cache),
                     st->have_track && st->format ? st->format : "");
    if (r->quality) {
        bool hide = r->lyrics_open || !(st->have_track && st->format && st->format[0]);
        if (!r->quality_valid || r->quality_hidden != hide) {
            r->quality_valid = true;
            r->quality_hidden = hide;
            lv_obj_set_flag(r->quality, LV_OBJ_FLAG_HIDDEN, hide);
        }
    }
    if (r->song_count) {
        char b[32];
        if (st->have_track && st->total > 0)
            snprintf(b, sizeof(b), "%02d/%02d", st->track_no + 1, st->total);
        else
            b[0] = '\0';
        xml_label_cached(r->song_count, r->song_cache, sizeof(r->song_cache), b);
    }
    bool cover_changed = xml_set_cover(x, st);
    if (cover_changed) {
        xml_fit_cover(x);
        xml_set_backdrop(x, st);
    }
    if (r->lyrics_dim && !x->open_tl) {
        /* Layouts without a timeline get a simple dim. */
        lv_obj_set_style_opa(r->lyrics_dim, r->lyrics_open ? 170 : 0, 0);
    }
    xml_lyrics_refresh(r, st);
    if (r->progress) {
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
}

static void xml_set_main_visible(xml_roles_t * r, bool visible)
{
    lv_obj_t * main_objs[] = { r->card, r->title, r->artist, r->album };
    for (size_t i = 0; i < sizeof(main_objs) / sizeof(main_objs[0]); i++) {
        if (!main_objs[i]) continue;
        if (visible) lv_obj_remove_flag(main_objs[i], LV_OBJ_FLAG_HIDDEN);
        else lv_obj_add_flag(main_objs[i], LV_OBJ_FLAG_HIDDEN);
    }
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

bool shelf_wps_xml_lyrics_enabled(shelf_wps_xml_t * x)
{
    return x && x->lyrics_enabled;
}

void shelf_wps_xml_set_lyrics(shelf_wps_xml_t * x, bool open, bool animate)
{
    if (!x) return;
    xml_roles_t * r = &x->roles;
    r->lyrics_open = open;
    bool full_lyrics = open && r->lyrics_owned && !x->open_tl;
    x->full_lyrics = full_lyrics;
    xml_set_main_visible(r, !full_lyrics);
    xml_set_controls_visible(r, !open);
    if (r->lyrics_area) {
        if (open) lv_obj_remove_flag(r->lyrics_area, LV_OBJ_FLAG_HIDDEN);
        else lv_obj_add_flag(r->lyrics_area, LV_OBJ_FLAG_HIDDEN);
    }
    /* Stop any in-flight open/close animation before snapping or starting a
     * new transition. Otherwise reopening WPS while a previous timeline is
     * still running can leave the layout at the lyrics position while the
     * lyrics area is hidden. */
    if (x->open_tl) lv_anim_timeline_pause(x->open_tl);
    if (x->close_tl) lv_anim_timeline_pause(x->close_tl);
    lv_anim_timeline_t * tl = open ? x->open_tl : x->close_tl;
    if (animate && open && x->open_tl) {
        /* lyrics_close ends in the normal state; snap it first so every
         * early_apply=false animation starts from normal too. */
        if (x->close_tl) lv_anim_timeline_set_progress(x->close_tl, 0xFFFF);
        lv_anim_timeline_set_reverse(x->open_tl, false);
        lv_anim_timeline_set_progress(x->open_tl, 0);
        lv_anim_timeline_start(x->open_tl);
    } else if (animate && !open && x->close_tl) {
        if (x->open_tl) lv_anim_timeline_set_progress(x->open_tl, 0xFFFF);
        lv_anim_timeline_set_reverse(x->close_tl, false);
        lv_anim_timeline_set_progress(x->close_tl, 0);
        lv_anim_timeline_start(x->close_tl);
    } else if (animate && !open && x->open_tl) {
        lv_anim_timeline_set_progress(x->open_tl, 0xFFFF);
        lv_anim_timeline_set_reverse(x->open_tl, true);
        lv_anim_timeline_start(x->open_tl);
    } else {
        /* Normal state is the END of lyrics_close and the START of
         * lyrics_open. Snapping both ends avoids early_apply=false animations
         * keeping the old lyrics geometry. */
        if (x->open_tl) lv_anim_timeline_set_progress(x->open_tl, open ? 0xFFFF : 0);
        if (x->close_tl) lv_anim_timeline_set_progress(x->close_tl, open ? 0 : 0xFFFF);
    }
    if (r->lyrics_dim && !tl)
        lv_obj_set_style_opa(r->lyrics_dim, open ? 170 : 0, 0);
}
