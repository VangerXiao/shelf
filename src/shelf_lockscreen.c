#include "shelf_lockscreen.h"
#include "shelf_oobe.h"
#include "shelf_i18n.h"
#include "shelf_audio.h"
#include "shelf_bt.h"
#include "shelf_airplay.h"
#include "shelf_dlna.h"
#include "shelf_media.h"
#include "shelf_cover.h"
#include "shelf_cover_pak.h"
#include "shelf_icon.h"
#include "shelf_ui_config.h"
#include "shelf_wallpaper.h"
#include "shelf.h"
#include "misc/cache/instance/lv_image_cache.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <time.h>

static lv_obj_t * g_ls_root;
static lv_obj_t * g_ls_wallpaper;
static lv_obj_t * g_ls_time;
static lv_obj_t * g_ls_time2;
static lv_obj_t * g_ls_date;
static lv_obj_t * g_ls_batt;
static lv_obj_t * g_ls_hint;
static lv_obj_t * g_ls_hint_lbl;

/* Music card widgets */
static lv_obj_t * g_ls_mcard;
static lv_obj_t * g_ls_mbg_img;
static lv_obj_t * g_ls_mscrim;
static lv_obj_t * g_ls_mthumb;
static lv_obj_t * g_ls_mtitle;
static lv_obj_t * g_ls_martist;
static lv_obj_t * g_ls_mplay_ic;
static lv_obj_t * g_ls_mprog_bg;
static lv_obj_t * g_ls_mprog_fill;
static uint16_t * g_ls_cover_px;
static lv_image_dsc_t g_ls_cover_dsc;
static char g_ls_cover_key[512];
static char g_ls_bt_art_src[200];

static bool g_ls_locked;
static bool g_ls_visible;
static bool g_ls_inited;
static bool g_ls_master = true;
static bool g_ls_enabled = true;
static int g_ls_clock_style = SHELF_LS_CLOCK_CENTER_BOLD;
static bool g_ls_music_on = true;
static int g_ls_music_style = SHELF_LS_MUSIC_COVER;
static int g_ls_built_mstyle = -1;

static shelf_battery_state_t g_ls_bst;
static bool g_ls_have_bst;
static bool g_ls_dragging;
static int g_ls_drag_start_y;

static lv_obj_t * ls_obj(lv_obj_t * parent, int x, int y, int w, int h)
{
    lv_obj_t * o = lv_obj_create(parent);
    lv_obj_remove_style_all(o);
    lv_obj_set_pos(o, x, y);
    lv_obj_set_size(o, w, h);
    lv_obj_clear_flag(o, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
    return o;
}

static void set_font(lv_obj_t * l, lv_font_t * f)
{
    if (f) lv_obj_set_style_text_font(l, f, 0);
}

static void load_cfg(void)
{
    g_ls_master = true;
    g_ls_enabled = true;
    g_ls_clock_style = SHELF_LS_CLOCK_CENTER_BOLD;
    g_ls_music_on = true;
    g_ls_music_style = SHELF_LS_MUSIC_COVER;
    char path[512];
    shelf_path(path, sizeof(path), "/lockscreen.cfg");
    FILE * f = fopen(path, "r");
    if (!f) return;
    char line[128];
    while (fgets(line, sizeof(line), f)) {
        char * nl = strpbrk(line, "\r\n");
        if (nl) *nl = '\0';
        if (strncmp(line, "master_enabled=", 15) == 0)
            g_ls_master = atoi(line + 15) != 0;
        else if (strncmp(line, "lock_on_sleep=", 14) == 0)
            g_ls_enabled = atoi(line + 14) != 0;
        else if (strncmp(line, "clock_style=", 12) == 0) {
            int v = atoi(line + 12);
            if (v >= 0 && v < SHELF_LS_CLOCK_STYLE_COUNT) g_ls_clock_style = v;
        } else if (strncmp(line, "music_card=", 11) == 0)
            g_ls_music_on = atoi(line + 11) != 0;
        else if (strncmp(line, "music_style=", 12) == 0) {
            int v = atoi(line + 12);
            if (v >= 0 && v < SHELF_LS_MUSIC_STYLE_COUNT) g_ls_music_style = v;
        }
    }
    fclose(f);
}

static void save_cfg(void)
{
    char path[512], tmp[540];
    shelf_path(path, sizeof(path), "/lockscreen.cfg");
    snprintf(tmp, sizeof(tmp), "%s.tmp", path);
    FILE * f = fopen(tmp, "w");
    if (!f) return;
    fprintf(f, "# shelf lock screen\n");
    fprintf(f, "master_enabled=%d\n", g_ls_master ? 1 : 0);
    fprintf(f, "lock_on_sleep=%d\n", g_ls_enabled ? 1 : 0);
    fprintf(f, "clock_style=%d\n", g_ls_clock_style);
    fprintf(f, "music_card=%d\n", g_ls_music_on ? 1 : 0);
    fprintf(f, "music_style=%d\n", g_ls_music_style);
    fflush(f);
    fclose(f);
    rename(tmp, path);
}

static void apply_clock_layout(void);
static void rebuild_music_card(void);
static void update_labels(void);

bool shelf_lockscreen_master_get(void) { return g_ls_master; }
void shelf_lockscreen_master_set(bool on)
{
    g_ls_master = on;
    save_cfg();
}

bool shelf_lockscreen_enabled_get(void) { return g_ls_master && g_ls_enabled; }
void shelf_lockscreen_set_enabled(bool enabled)
{
    g_ls_enabled = enabled;
    save_cfg();
    shelf_log("lockscreen: lock_on_sleep=%d", enabled ? 1 : 0);
}

int shelf_lockscreen_clock_style_get(void) { return g_ls_clock_style; }
void shelf_lockscreen_clock_style_set(int style)
{
    if (style < 0 || style >= SHELF_LS_CLOCK_STYLE_COUNT) style = 0;
    g_ls_clock_style = style;
    save_cfg();
    if (g_ls_inited) { apply_clock_layout(); update_labels(); }
}

bool shelf_lockscreen_music_enabled_get(void) { return g_ls_music_on; }
void shelf_lockscreen_music_enabled_set(bool on)
{
    g_ls_music_on = on;
    save_cfg();
    if (g_ls_inited) { rebuild_music_card(); update_labels(); }
}

int shelf_lockscreen_music_style_get(void) { return g_ls_music_style; }
void shelf_lockscreen_music_style_set(int style)
{
    if (style < 0 || style >= SHELF_LS_MUSIC_STYLE_COUNT) style = 0;
    g_ls_music_style = style;
    save_cfg();
    if (g_ls_inited) { rebuild_music_card(); update_labels(); }
}

static bool ls_bt_active(shelf_bt_state_t * out_bt)
{
    memset(out_bt, 0, sizeof(*out_bt));
    if (!shelf_ui_bt_dac_show_np()) return false;
    shelf_bt_get_state(out_bt);
    return out_bt->dac_mode && !out_bt->dac_audio_suspended &&
           (out_bt->dac_receiving || out_bt->dac_phone_control || out_bt->dac_title[0]);
}

static void ls_prev_cb(lv_event_t * e)
{
    lv_event_stop_bubbling(e);
    if (shelf_media_is_active()) { shelf_media_prev(); return; }
    if (shelf_airplay_is_streaming() || shelf_dlna_is_playing()) return;
    shelf_bt_state_t bt;
    if (ls_bt_active(&bt)) shelf_bt_dac_control(-1);
    else shelf_audio_command("prev");
}

static void ls_play_cb(lv_event_t * e)
{
    lv_event_stop_bubbling(e);
    if (shelf_media_is_active()) { shelf_media_toggle_pause(); return; }
    if (shelf_airplay_is_streaming()) return;
    if (shelf_dlna_is_playing()) { shelf_dlna_toggle_pause(); return; }
    shelf_bt_state_t bt;
    if (ls_bt_active(&bt)) shelf_bt_dac_control(0);
    else shelf_audio_command("toggle");
}

static void ls_next_cb(lv_event_t * e)
{
    lv_event_stop_bubbling(e);
    if (shelf_media_is_active()) { shelf_media_next(); return; }
    if (shelf_airplay_is_streaming() || shelf_dlna_is_playing()) return;
    shelf_bt_state_t bt;
    if (ls_bt_active(&bt)) shelf_bt_dac_control(1);
    else shelf_audio_command("next");
}

static void ls_free_cover(void)
{
    if (g_ls_mbg_img) lv_image_set_src(g_ls_mbg_img, NULL);
    if (g_ls_mthumb) lv_image_set_src(g_ls_mthumb, NULL);
    if (g_ls_cover_px) {
        lv_image_cache_drop(&g_ls_cover_dsc);
        free(g_ls_cover_px);
        g_ls_cover_px = NULL;
    }
    memset(&g_ls_cover_dsc, 0, sizeof(g_ls_cover_dsc));
    g_ls_cover_key[0] = '\0';
}

static void ls_sync_cover(const char * key, bool is_bt_file, const char * path)
{
    if (!g_ls_mbg_img && !g_ls_mthumb) return;
    if (!key || !key[0]) {
        ls_free_cover();
        if (g_ls_mbg_img) lv_obj_add_flag(g_ls_mbg_img, LV_OBJ_FLAG_HIDDEN);
        if (g_ls_mthumb) lv_obj_add_flag(g_ls_mthumb, LV_OBJ_FLAG_HIDDEN);
        return;
    }
    if (strcmp(key, g_ls_cover_key) == 0) return;
    ls_free_cover();
    snprintf(g_ls_cover_key, sizeof(g_ls_cover_key), "%s", key);

    if (is_bt_file && path && path[0]) {
        snprintf(g_ls_bt_art_src, sizeof(g_ls_bt_art_src), "S:%s", path);
        if (g_ls_mbg_img) {
            lv_image_set_src(g_ls_mbg_img, g_ls_bt_art_src);
            lv_obj_remove_flag(g_ls_mbg_img, LV_OBJ_FLAG_HIDDEN);
        }
        if (g_ls_mthumb) {
            lv_image_set_src(g_ls_mthumb, g_ls_bt_art_src);
            lv_obj_remove_flag(g_ls_mthumb, LV_OBJ_FLAG_HIDDEN);
        }
        return;
    }

    if (!path || !path[0]) return;
    int side = g_ls_mbg_img ? 200 : 88;
    uint16_t * px = NULL;
    int pw = 0, ph = 0;
    if (!shelf_cover_pak_get_by_path(path, side, &px, &pw, &ph) || !px) return;
    g_ls_cover_px = px;
    memset(&g_ls_cover_dsc, 0, sizeof(g_ls_cover_dsc));
    g_ls_cover_dsc.header.magic = LV_IMAGE_HEADER_MAGIC;
    g_ls_cover_dsc.header.cf = LV_COLOR_FORMAT_RGB565;
    g_ls_cover_dsc.header.w = (uint32_t) pw;
    g_ls_cover_dsc.header.h = (uint32_t) ph;
    g_ls_cover_dsc.header.stride = (uint32_t) pw * 2;
    g_ls_cover_dsc.data_size = (uint32_t) pw * (uint32_t) ph * 2;
    g_ls_cover_dsc.data = (const uint8_t *) px;
    if (g_ls_mbg_img) {
        lv_image_set_src(g_ls_mbg_img, &g_ls_cover_dsc);
        lv_obj_remove_flag(g_ls_mbg_img, LV_OBJ_FLAG_HIDDEN);
    }
    if (g_ls_mthumb) {
        lv_image_set_src(g_ls_mthumb, &g_ls_cover_dsc);
        lv_obj_remove_flag(g_ls_mthumb, LV_OBJ_FLAG_HIDDEN);
    }
}

static void apply_clock_layout(void)
{
    if (!g_ls_time || !g_ls_date) return;
    if (g_ls_time2) lv_obj_add_flag(g_ls_time2, LV_OBJ_FLAG_HIDDEN);

    if (g_ls_clock_style == SHELF_LS_CLOCK_CENTER_LIGHT) {
        set_font(g_ls_time, g_font_48 ? g_font_48 : g_font_40);
        lv_obj_set_style_text_opa(g_ls_time, 238, 0);
        lv_obj_set_style_text_align(g_ls_time, LV_TEXT_ALIGN_CENTER, 0);
        lv_obj_set_pos(g_ls_time, 0, 148);
        lv_obj_set_size(g_ls_time, SHELF_W, 74);

        set_font(g_ls_date, g_font_14);
        lv_obj_set_style_text_align(g_ls_date, LV_TEXT_ALIGN_CENTER, 0);
        lv_obj_set_pos(g_ls_date, 0, 224);
        lv_obj_set_size(g_ls_date, SHELF_W, 24);
    } else if (g_ls_clock_style == SHELF_LS_CLOCK_CENTER_STACKED) {
        set_font(g_ls_time, g_font_72 ? g_font_72 : g_font_48);
        lv_obj_set_style_text_opa(g_ls_time, LV_OPA_COVER, 0);
        lv_obj_set_style_text_align(g_ls_time, LV_TEXT_ALIGN_CENTER, 0);
        lv_obj_set_pos(g_ls_time, 0, 108);
        lv_obj_set_size(g_ls_time, SHELF_W, 86);
        if (g_ls_time2) {
            lv_obj_remove_flag(g_ls_time2, LV_OBJ_FLAG_HIDDEN);
            set_font(g_ls_time2, g_font_72 ? g_font_72 : g_font_48);
            lv_obj_set_style_text_align(g_ls_time2, LV_TEXT_ALIGN_CENTER, 0);
            lv_obj_set_pos(g_ls_time2, 0, 188);
            lv_obj_set_size(g_ls_time2, SHELF_W, 86);
        }
        set_font(g_ls_date, g_font_18 ? g_font_18 : g_font_14);
        lv_obj_set_style_text_align(g_ls_date, LV_TEXT_ALIGN_CENTER, 0);
        lv_obj_set_pos(g_ls_date, 0, 286);
        lv_obj_set_size(g_ls_date, SHELF_W, 28);
    } else if (g_ls_clock_style == SHELF_LS_CLOCK_BOTTOM_LEFT) {
        int base_y = g_ls_music_on ? 540 : 600;
        set_font(g_ls_time, g_font_72 ? g_font_72 : g_font_48);
        lv_obj_set_style_text_opa(g_ls_time, LV_OPA_COVER, 0);
        lv_obj_set_style_text_align(g_ls_time, LV_TEXT_ALIGN_LEFT, 0);
        lv_obj_set_pos(g_ls_time, 28, base_y);
        lv_obj_set_size(g_ls_time, SHELF_W - 56, 86);

        set_font(g_ls_date, g_font_18 ? g_font_18 : g_font_14);
        lv_obj_set_style_text_align(g_ls_date, LV_TEXT_ALIGN_LEFT, 0);
        lv_obj_set_pos(g_ls_date, 30, base_y + 88);
        lv_obj_set_size(g_ls_date, SHELF_W - 60, 28);
    } else {
        /* SHELF_LS_CLOCK_CENTER_BOLD */
        set_font(g_ls_time, g_font_72 ? g_font_72 : g_font_40);
        lv_obj_set_style_text_opa(g_ls_time, LV_OPA_COVER, 0);
        lv_obj_set_style_text_align(g_ls_time, LV_TEXT_ALIGN_CENTER, 0);
        lv_obj_set_pos(g_ls_time, 0, 146);
        lv_obj_set_size(g_ls_time, SHELF_W, 96);

        set_font(g_ls_date, g_font_18 ? g_font_18 : g_font_14);
        lv_obj_set_style_text_align(g_ls_date, LV_TEXT_ALIGN_CENTER, 0);
        lv_obj_set_pos(g_ls_date, 0, 248);
        lv_obj_set_size(g_ls_date, SHELF_W, 28);
    }
}

static lv_obj_t * ls_ctrl_btn(lv_obj_t * parent, int x, int y, int sz,
                              const char * icon, lv_event_cb_t cb, bool pill,
                              lv_obj_t ** out_ic)
{
    lv_obj_t * b = ls_obj(parent, x, y, pill ? sz + 14 : sz, sz);
    lv_obj_add_flag(b, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(b, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_set_style_radius(b, pill ? sz / 2 : 16, 0);
    if (pill) {
        lv_obj_set_style_bg_color(b, lv_color_hex(0xF6DCE6), 0);
        lv_obj_set_style_bg_opa(b, LV_OPA_COVER, 0);
    } else {
        lv_obj_set_style_bg_color(b, lv_color_white(), 0);
        lv_obj_set_style_bg_opa(b, 0, 0);
        lv_obj_set_style_bg_opa(b, 36, LV_PART_MAIN | LV_STATE_PRESSED);
    }
    lv_obj_add_event_cb(b, cb, LV_EVENT_SHORT_CLICKED, NULL);
    int isz = pill ? 28 : 26;
    lv_obj_t * ic = shelf_icon_create(b, icon, ((pill ? sz + 14 : sz) - isz) / 2,
                                      (sz - isz) / 2, isz);
    lv_obj_set_style_image_recolor(ic, pill ? lv_color_hex(0x462234) : lv_color_white(), 0);
    lv_obj_set_style_image_recolor_opa(ic, LV_OPA_COVER, 0);
    if (out_ic) *out_ic = ic;
    return b;
}

static void rebuild_music_card(void)
{
    if (!g_ls_root) return;
    ls_free_cover();
    if (g_ls_mcard) {
        lv_obj_delete(g_ls_mcard);
        g_ls_mcard = NULL;
    }
    g_ls_mbg_img = NULL;
    g_ls_mscrim = NULL;
    g_ls_mthumb = NULL;
    g_ls_mtitle = NULL;
    g_ls_martist = NULL;
    g_ls_mplay_ic = NULL;
    g_ls_mprog_bg = NULL;
    g_ls_mprog_fill = NULL;
    g_ls_built_mstyle = g_ls_music_style;
    if (!g_ls_music_on) return;

    int top_y = (g_ls_clock_style == SHELF_LS_CLOCK_BOTTOM_LEFT) ? 280 : 410;

    if (g_ls_music_style == SHELF_LS_MUSIC_COVER ||
        g_ls_music_style == SHELF_LS_MUSIC_COVER_WIDE) {
        bool wide = (g_ls_music_style == SHELF_LS_MUSIC_COVER_WIDE);
        int cw = wide ? 448 : 416;
        int ch = wide ? 196 : 164;
        int cx = (SHELF_W - cw) / 2;
        g_ls_mcard = ls_obj(g_ls_root, cx, top_y, cw, ch);
        lv_obj_add_flag(g_ls_mcard, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_clear_flag(g_ls_mcard, LV_OBJ_FLAG_GESTURE_BUBBLE);
        lv_obj_set_style_bg_color(g_ls_mcard, lv_color_hex(0x282342), 0);
        lv_obj_set_style_bg_grad_color(g_ls_mcard, lv_color_hex(0x110E1E), 0);
        lv_obj_set_style_bg_grad_dir(g_ls_mcard, LV_GRAD_DIR_VER, 0);
        lv_obj_set_style_bg_opa(g_ls_mcard, LV_OPA_COVER, 0);
        lv_obj_set_style_radius(g_ls_mcard, 28, 0);
        lv_obj_set_style_clip_corner(g_ls_mcard, true, 0);

        g_ls_mbg_img = lv_image_create(g_ls_mcard);
        lv_obj_set_pos(g_ls_mbg_img, 0, 0);
        lv_obj_set_size(g_ls_mbg_img, cw, ch);
        lv_image_set_inner_align(g_ls_mbg_img, LV_IMAGE_ALIGN_COVER);
        lv_obj_clear_flag(g_ls_mbg_img, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_add_flag(g_ls_mbg_img, LV_OBJ_FLAG_HIDDEN);

        g_ls_mscrim = ls_obj(g_ls_mcard, 0, 0, cw, ch);
        lv_obj_set_style_bg_color(g_ls_mscrim, lv_color_hex(0x0B0C14), 0);
        lv_obj_set_style_bg_opa(g_ls_mscrim, 145, 0);

        g_ls_mtitle = lv_label_create(g_ls_mcard);
        set_font(g_ls_mtitle, wide ? (g_font_24 ? g_font_24 : g_font_18)
                                   : (g_font_18 ? g_font_18 : g_font_14));
        lv_obj_set_style_text_color(g_ls_mtitle, lv_color_white(), 0);
        lv_label_set_long_mode(g_ls_mtitle, LV_LABEL_LONG_MODE_DOTS);
        lv_obj_set_pos(g_ls_mtitle, 22, wide ? 36 : 26);
        lv_obj_set_size(g_ls_mtitle, cw - 124, wide ? 32 : 26);

        g_ls_martist = lv_label_create(g_ls_mcard);
        set_font(g_ls_martist, wide ? (g_font_18 ? g_font_18 : g_font_14) : g_font_14);
        lv_obj_set_style_text_color(g_ls_martist, lv_color_hex(0xD8D2E8), 0);
        lv_label_set_long_mode(g_ls_martist, LV_LABEL_LONG_MODE_DOTS);
        lv_obj_set_pos(g_ls_martist, 22, wide ? 74 : 56);
        lv_obj_set_size(g_ls_martist, cw - 124, 24);

        /* Play pill on right (NO queue button on lockscreen) */
        ls_ctrl_btn(g_ls_mcard, cw - 86, wide ? 44 : 32, 50,
                    "play_arrow_fill", ls_play_cb, true, &g_ls_mplay_ic);

        int bar_y = wide ? 142 : 114;
        ls_ctrl_btn(g_ls_mcard, 16, bar_y - 12, 40, "skip_previous_fill", ls_prev_cb, false, NULL);
        ls_ctrl_btn(g_ls_mcard, cw - 56, bar_y - 12, 40, "skip_next_fill", ls_next_cb, false, NULL);

        g_ls_mprog_bg = ls_obj(g_ls_mcard, 66, bar_y + 6, cw - 132, 4);
        lv_obj_set_style_bg_color(g_ls_mprog_bg, lv_color_white(), 0);
        lv_obj_set_style_bg_opa(g_ls_mprog_bg, 68, 0);
        lv_obj_set_style_radius(g_ls_mprog_bg, 2, 0);
        g_ls_mprog_fill = ls_obj(g_ls_mprog_bg, 0, 0, 0, 4);
        lv_obj_set_style_bg_color(g_ls_mprog_fill, lv_color_hex(0xF6DCE6), 0);
        lv_obj_set_style_bg_opa(g_ls_mprog_fill, LV_OPA_COVER, 0);
        lv_obj_set_style_radius(g_ls_mprog_fill, 2, 0);
    } else if (g_ls_music_style == SHELF_LS_MUSIC_GLASS_BAR) {
        /* Translucent pill bar matching former "上滑解锁" glass texture */
        g_ls_mcard = ls_obj(g_ls_root, 24, top_y + 34, 432, 82);
        lv_obj_add_flag(g_ls_mcard, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_clear_flag(g_ls_mcard, LV_OBJ_FLAG_GESTURE_BUBBLE);
        lv_obj_set_style_bg_color(g_ls_mcard, lv_color_white(), 0);
        lv_obj_set_style_bg_opa(g_ls_mcard, 24, 0);
        lv_obj_set_style_border_width(g_ls_mcard, 1, 0);
        lv_obj_set_style_border_color(g_ls_mcard, lv_color_white(), 0);
        lv_obj_set_style_border_opa(g_ls_mcard, 48, 0);
        lv_obj_set_style_radius(g_ls_mcard, 41, 0);

        g_ls_mtitle = lv_label_create(g_ls_mcard);
        set_font(g_ls_mtitle, g_font_18 ? g_font_18 : g_font_14);
        lv_obj_set_style_text_color(g_ls_mtitle, lv_color_white(), 0);
        lv_label_set_long_mode(g_ls_mtitle, LV_LABEL_LONG_MODE_DOTS);
        lv_obj_set_pos(g_ls_mtitle, 26, 18);
        lv_obj_set_size(g_ls_mtitle, 224, 24);

        g_ls_martist = lv_label_create(g_ls_mcard);
        set_font(g_ls_martist, g_font_12);
        lv_obj_set_style_text_color(g_ls_martist, lv_color_hex(0xDDE4F4), 0);
        lv_label_set_long_mode(g_ls_martist, LV_LABEL_LONG_MODE_DOTS);
        lv_obj_set_pos(g_ls_martist, 26, 46);
        lv_obj_set_size(g_ls_martist, 224, 18);

        ls_ctrl_btn(g_ls_mcard, 262, 19, 44, "skip_previous_fill", ls_prev_cb, false, NULL);
        ls_ctrl_btn(g_ls_mcard, 314, 19, 44, "play_arrow_fill", ls_play_cb, false, &g_ls_mplay_ic);
        ls_ctrl_btn(g_ls_mcard, 366, 19, 44, "skip_next_fill", ls_next_cb, false, NULL);
    } else if (g_ls_music_style == SHELF_LS_MUSIC_BLUR_COVER) {
        /* Higher-opacity frosted glass card with square album thumbnail */
        g_ls_mcard = ls_obj(g_ls_root, 24, top_y + 10, 432, 148);
        lv_obj_add_flag(g_ls_mcard, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_clear_flag(g_ls_mcard, LV_OBJ_FLAG_GESTURE_BUBBLE);
        lv_obj_set_style_bg_color(g_ls_mcard, lv_color_hex(0x231E34), 0);
        lv_obj_set_style_bg_opa(g_ls_mcard, 196, 0);
        lv_obj_set_style_border_width(g_ls_mcard, 1, 0);
        lv_obj_set_style_border_color(g_ls_mcard, lv_color_white(), 0);
        lv_obj_set_style_border_opa(g_ls_mcard, 56, 0);
        lv_obj_set_style_radius(g_ls_mcard, 28, 0);

        lv_obj_t * tbox = ls_obj(g_ls_mcard, 18, 22, 104, 104);
        lv_obj_set_style_bg_color(tbox, lv_color_hex(0x3B3354), 0);
        lv_obj_set_style_bg_opa(tbox, LV_OPA_COVER, 0);
        lv_obj_set_style_radius(tbox, 18, 0);
        lv_obj_set_style_clip_corner(tbox, true, 0);
        lv_obj_t * mic = shelf_icon_create(tbox, "music_note", 34, 34, 36);
        lv_obj_set_style_image_recolor(mic, lv_color_hex(0xD0C5E8), 0);
        lv_obj_set_style_image_recolor_opa(mic, LV_OPA_COVER, 0);

        g_ls_mthumb = lv_image_create(tbox);
        lv_obj_set_pos(g_ls_mthumb, 0, 0);
        lv_obj_set_size(g_ls_mthumb, 104, 104);
        lv_image_set_inner_align(g_ls_mthumb, LV_IMAGE_ALIGN_COVER);
        lv_obj_clear_flag(g_ls_mthumb, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_add_flag(g_ls_mthumb, LV_OBJ_FLAG_HIDDEN);

        g_ls_mtitle = lv_label_create(g_ls_mcard);
        set_font(g_ls_mtitle, g_font_18 ? g_font_18 : g_font_14);
        lv_obj_set_style_text_color(g_ls_mtitle, lv_color_white(), 0);
        lv_label_set_long_mode(g_ls_mtitle, LV_LABEL_LONG_MODE_DOTS);
        lv_obj_set_pos(g_ls_mtitle, 138, 22);
        lv_obj_set_size(g_ls_mtitle, 274, 26);

        g_ls_martist = lv_label_create(g_ls_mcard);
        set_font(g_ls_martist, g_font_14);
        lv_obj_set_style_text_color(g_ls_martist, lv_color_hex(0xC9C2DC), 0);
        lv_label_set_long_mode(g_ls_martist, LV_LABEL_LONG_MODE_DOTS);
        lv_obj_set_pos(g_ls_martist, 138, 52);
        lv_obj_set_size(g_ls_martist, 274, 22);

        ls_ctrl_btn(g_ls_mcard, 148, 86, 44, "skip_previous_fill", ls_prev_cb, false, NULL);
        ls_ctrl_btn(g_ls_mcard, 214, 86, 44, "play_arrow_fill", ls_play_cb, true, &g_ls_mplay_ic);
        ls_ctrl_btn(g_ls_mcard, 294, 86, 44, "skip_next_fill", ls_next_cb, false, NULL);
    } else {
        /* SHELF_LS_MUSIC_BLUR_CLEAN: Higher-opacity frosted glass without cover */
        g_ls_mcard = ls_obj(g_ls_root, 24, top_y + 16, 432, 136);
        lv_obj_add_flag(g_ls_mcard, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_clear_flag(g_ls_mcard, LV_OBJ_FLAG_GESTURE_BUBBLE);
        lv_obj_set_style_bg_color(g_ls_mcard, lv_color_hex(0x231E34), 0);
        lv_obj_set_style_bg_opa(g_ls_mcard, 204, 0);
        lv_obj_set_style_border_width(g_ls_mcard, 1, 0);
        lv_obj_set_style_border_color(g_ls_mcard, lv_color_white(), 0);
        lv_obj_set_style_border_opa(g_ls_mcard, 56, 0);
        lv_obj_set_style_radius(g_ls_mcard, 28, 0);

        g_ls_mtitle = lv_label_create(g_ls_mcard);
        set_font(g_ls_mtitle, g_font_18 ? g_font_18 : g_font_14);
        lv_obj_set_style_text_color(g_ls_mtitle, lv_color_white(), 0);
        lv_obj_set_style_text_align(g_ls_mtitle, LV_TEXT_ALIGN_CENTER, 0);
        lv_label_set_long_mode(g_ls_mtitle, LV_LABEL_LONG_MODE_DOTS);
        lv_obj_set_pos(g_ls_mtitle, 24, 18);
        lv_obj_set_size(g_ls_mtitle, 384, 26);

        g_ls_martist = lv_label_create(g_ls_mcard);
        set_font(g_ls_martist, g_font_14);
        lv_obj_set_style_text_color(g_ls_martist, lv_color_hex(0xC9C2DC), 0);
        lv_obj_set_style_text_align(g_ls_martist, LV_TEXT_ALIGN_CENTER, 0);
        lv_label_set_long_mode(g_ls_martist, LV_LABEL_LONG_MODE_DOTS);
        lv_obj_set_pos(g_ls_martist, 24, 48);
        lv_obj_set_size(g_ls_martist, 384, 22);

        ls_ctrl_btn(g_ls_mcard, 106, 78, 44, "skip_previous_fill", ls_prev_cb, false, NULL);
        ls_ctrl_btn(g_ls_mcard, 187, 78, 44, "play_arrow_fill", ls_play_cb, true, &g_ls_mplay_ic);
        ls_ctrl_btn(g_ls_mcard, 282, 78, 44, "skip_next_fill", ls_next_cb, false, NULL);
    }
    lv_obj_add_flag(g_ls_mcard, LV_OBJ_FLAG_HIDDEN);
}

static void update_labels(void)
{
    time_t now = time(NULL);
    struct tm tm;
    localtime_r(&now, &tm);
    char buf[64];
    bool valid_time = (tm.tm_year + 1900 >= 2020);
    if (g_ls_clock_style == SHELF_LS_CLOCK_CENTER_STACKED) {
        if (g_ls_time) {
            snprintf(buf, sizeof(buf), valid_time ? "%02d" : "--", tm.tm_hour);
            lv_label_set_text(g_ls_time, buf);
        }
        if (g_ls_time2) {
            snprintf(buf, sizeof(buf), valid_time ? "%02d" : "--", tm.tm_min);
            lv_label_set_text(g_ls_time2, buf);
        }
    } else {
        if (g_ls_time) {
            if (!valid_time) lv_label_set_text(g_ls_time, "--:--");
            else {
                snprintf(buf, sizeof(buf), "%02d:%02d", tm.tm_hour, tm.tm_min);
                lv_label_set_text(g_ls_time, buf);
            }
        }
    }
    if (g_ls_hint_lbl) {
        lv_label_set_text(g_ls_hint_lbl, TR("上滑解锁"));
    }
    if (g_ls_date) {
        if (!valid_time) {
            lv_label_set_text(g_ls_date, TR("等待系统时间"));
        } else {
            int lang = shelf_i18n_lang_index();
            int wday = tm.tm_wday % 7;
            int mon = tm.tm_mon % 12;
            if (lang == 0 || lang == 1) {
                static const char * const wd_zh[7] = { "日", "一", "二", "三", "四", "五", "六" };
                snprintf(buf, sizeof(buf), "%d年%d月%d日 星期%s",
                         tm.tm_year + 1900, tm.tm_mon + 1, tm.tm_mday, wd_zh[wday]);
            } else if (lang == 3) {
                static const char * const wd_ja[7] = { "日", "月", "火", "水", "木", "金", "土" };
                snprintf(buf, sizeof(buf), "%d年%d月%d日 (%s)",
                         tm.tm_year + 1900, tm.tm_mon + 1, tm.tm_mday, wd_ja[wday]);
            } else if (lang == 4) {
                static const char * const wd_ko[7] = { "일", "월", "화", "수", "목", "금", "토" };
                snprintf(buf, sizeof(buf), "%d년 %d월 %d일 %s요일",
                         tm.tm_year + 1900, tm.tm_mon + 1, tm.tm_mday, wd_ko[wday]);
            } else if (lang == 5) {
                static const char * const wd_fr[7] = { "Dimanche", "Lundi", "Mardi", "Mercredi", "Jeudi", "Vendredi", "Samedi" };
                static const char * const mo_fr[12] = { "janv.", "févr.", "mars", "avr.", "mai", "juin", "juil.", "août", "sept.", "oct.", "nov.", "déc." };
                snprintf(buf, sizeof(buf), "%s %d %s", wd_fr[wday], tm.tm_mday, mo_fr[mon]);
            } else if (lang == 6) {
                static const char * const wd_de[7] = { "Sonntag", "Montag", "Dienstag", "Mittwoch", "Donnerstag", "Freitag", "Samstag" };
                static const char * const mo_de[12] = { "Jan.", "Feb.", "März", "Apr.", "Mai", "Juni", "Juli", "Aug.", "Sept.", "Okt.", "Nov.", "Dez." };
                snprintf(buf, sizeof(buf), "%s, %d. %s", wd_de[wday], tm.tm_mday, mo_de[mon]);
            } else if (lang == 7) {
                static const char * const wd_ru[7] = { "Воскресенье", "Понедельник", "Вторник", "Среда", "Четверг", "Пятница", "Суббота" };
                static const char * const mo_ru[12] = { "янв.", "февр.", "мар.", "апр.", "мая", "июн.", "июл.", "авг.", "сент.", "окт.", "нояб.", "дек." };
                snprintf(buf, sizeof(buf), "%s, %d %s", wd_ru[wday], tm.tm_mday, mo_ru[mon]);
            } else {
                static const char * const wd_en[7] = { "Sunday", "Monday", "Tuesday", "Wednesday", "Thursday", "Friday", "Saturday" };
                static const char * const mo_en[12] = { "Jan", "Feb", "Mar", "Apr", "May", "Jun", "Jul", "Aug", "Sep", "Oct", "Nov", "Dec" };
                snprintf(buf, sizeof(buf), "%s, %s %d", wd_en[wday], mo_en[mon], tm.tm_mday);
            }
            lv_label_set_text(g_ls_date, buf);
        }
    }
    if (g_ls_batt) {
        char text[64] = "";
        uint32_t col = 0xE8ECF5;
        if (g_ls_have_bst && g_ls_bst.present && g_ls_bst.percent >= 0) {
            if (g_ls_bst.full) {
                snprintf(text, sizeof(text), "%s %d%%", TR("已充满"), g_ls_bst.percent);
                col = 0x34C759;
            } else if (g_ls_bst.charging) {
                snprintf(text, sizeof(text), "%d%%  %s", g_ls_bst.percent, TR("充电中"));
                col = 0x34C759;
            } else {
                snprintf(text, sizeof(text), "%s %d%%", TR("电量"), g_ls_bst.percent);
                col = g_ls_bst.percent < 10 ? 0xE5484D : 0xE8ECF5;
            }
        }
        lv_label_set_text(g_ls_batt, text);
        lv_obj_set_style_text_color(g_ls_batt, lv_color_hex(col), 0);
    }

    if (!g_ls_music_on) {
        if (g_ls_mcard) lv_obj_add_flag(g_ls_mcard, LV_OBJ_FLAG_HIDDEN);
        return;
    }
    if (!g_ls_mcard || g_ls_built_mstyle != g_ls_music_style) rebuild_music_card();
    if (!g_ls_mcard) return;

    shelf_media_state_t ms;
    shelf_media_get_state(&ms);
    bool ms_np = ms.active;

    shelf_airplay_state_t ap;
    shelf_dlna_state_t dl;
    shelf_airplay_get_state(&ap);
    shelf_dlna_get_state(&dl);
    bool ap_np = !ms_np && ap.streaming;
    bool dl_np = !ms_np && !ap_np && dl.playing;

    shelf_bt_state_t bt;
    bool bt_np = !ms_np && !ap_np && !dl_np && ls_bt_active(&bt);
    shelf_audio_state_t st;
    memset(&st, 0, sizeof(st));
    bool local_np = !ms_np && !ap_np && !dl_np && !bt_np && shelf_audio_read_state(&st) &&
                    (st.state == SHELF_AUDIO_PLAYING || st.state == SHELF_AUDIO_PAUSED) &&
                    st.title[0];
    if (!ms_np && !ap_np && !dl_np && !bt_np && !local_np) {
        lv_obj_add_flag(g_ls_mcard, LV_OBJ_FLAG_HIDDEN);
        return;
    }
    lv_obj_remove_flag(g_ls_mcard, LV_OBJ_FLAG_HIDDEN);

    const char * title = st.title;
    const char * artist = st.artist[0] ? st.artist : "Aria Music";
    bool playing = (st.state == SHELF_AUDIO_PLAYING);
    uint64_t dur = st.duration_ms;
    uint64_t pos = st.position_ms;
    const char * ext_cover = NULL;
    bool is_ext = false;

    if (ms_np) {
        title = ms.title[0] ? ms.title : TR("在线音频");
        artist = ms.artist[0] ? ms.artist : (ms.badge[0] ? ms.badge : TR("在线播放"));
        playing = ms.playing;
        dur = ms.duration_ms;
        pos = ms.position_ms;
        ext_cover = ms.cover_path;
        is_ext = true;
    } else if (ap_np) {
        title = ap.title[0] ? ap.title : TR("AirPlay 音频");
        artist = ap.artist[0] ? ap.artist : TR("隔空投送");
        playing = true;
        dur = ap.duration_ms;
        pos = ap.position_ms;
        ext_cover = ap.cover_path;
        is_ext = true;
    } else if (dl_np) {
        title = dl.title[0] ? dl.title : TR("DLNA 音频");
        artist = dl.artist[0] ? dl.artist : (dl.buffering ? TR("正在缓冲…") : TR("DLNA 投送"));
        playing = !dl.paused;
        dur = dl.duration_ms;
        pos = dl.position_ms;
        ext_cover = dl.cover_path;
        is_ext = true;
    } else if (bt_np) {
        title = bt.dac_title[0] ? bt.dac_title : TR("蓝牙音频");
        artist = bt.dac_artist[0] ? bt.dac_artist :
                 (bt.conn_name[0] ? bt.conn_name : TR("蓝牙DAC"));
        playing = (strcasecmp(bt.dac_status, "playing") == 0);
        dur = bt.dac_duration_ms;
        pos = bt.dac_position_ms;
        ext_cover = bt.dac_art_path;
        is_ext = true;
    }

    if (g_ls_mtitle) lv_label_set_text(g_ls_mtitle, title);
    if (g_ls_martist) lv_label_set_text(g_ls_martist, artist);
    if (g_ls_mplay_ic) shelf_icon_set(g_ls_mplay_ic, playing ? "pause_fill" : "play_arrow_fill");
    if (g_ls_mprog_bg && g_ls_mprog_fill) {
        int bw = (int) lv_obj_get_width(g_ls_mprog_bg);
        int pw = (dur > 0) ? (int) (pos * (uint64_t) bw / dur) : 0;
        if (pw < 0) pw = 0;
        if (pw > bw) pw = bw;
        lv_obj_set_width(g_ls_mprog_fill, pw);
    }
    if (is_ext) ls_sync_cover(ext_cover && ext_cover[0] ? ext_cover : NULL, true, ext_cover);
    else ls_sync_cover(st.path[0] ? st.path : NULL, false, st.path);
}

void shelf_lockscreen_update(const shelf_battery_state_t * bst)
{
    if (bst) {
        g_ls_bst = *bst;
        g_ls_have_bst = true;
    }
    if (g_ls_inited && g_ls_visible) update_labels();
}

static void anim_y_cb(void * var, int32_t v)
{
    lv_obj_set_y((lv_obj_t *) var, v);
}

static void unlock_anim_done(lv_anim_t * a)
{
    (void) a;
    if (g_ls_locked) return;
    g_ls_visible = false;
    if (g_ls_root) {
        lv_obj_add_flag(g_ls_root, LV_OBJ_FLAG_HIDDEN);
        lv_obj_set_y(g_ls_root, 0);
    }
}

static void show_immediate(bool show)
{
    if (!g_ls_root) return;
    if (show) {
        lv_anim_delete(g_ls_root, anim_y_cb);
        g_ls_dragging = false;
        lv_obj_set_y(g_ls_root, 0);
        lv_obj_remove_flag(g_ls_root, LV_OBJ_FLAG_HIDDEN);
        lv_obj_move_foreground(g_ls_root);
        g_ls_visible = true;
        apply_clock_layout();
        update_labels();
    } else {
        lv_anim_delete(g_ls_root, anim_y_cb);
        g_ls_dragging = false;
        lv_obj_set_y(g_ls_root, 0);
        lv_obj_add_flag(g_ls_root, LV_OBJ_FLAG_HIDDEN);
        g_ls_visible = false;
    }
}

static void begin_unlock(void)
{
    if (!g_ls_inited || !g_ls_visible) return;
    g_ls_locked = false;
    if (!g_ls_root) return;
    lv_anim_delete(g_ls_root, anim_y_cb);
    int y = (int) lv_obj_get_y(g_ls_root);
    lv_anim_t a;
    lv_anim_init(&a);
    lv_anim_set_var(&a, g_ls_root);
    lv_anim_set_values(&a, y, -SHELF_H);
    lv_anim_set_duration(&a, 220);
    lv_anim_set_path_cb(&a, lv_anim_path_ease_in);
    lv_anim_set_exec_cb(&a, anim_y_cb);
    lv_anim_set_completed_cb(&a, unlock_anim_done);
    lv_anim_start(&a);
}

static void lock_snap_back(void)
{
    if (!g_ls_root) return;
    lv_anim_delete(g_ls_root, anim_y_cb);
    lv_anim_t a;
    lv_anim_init(&a);
    lv_anim_set_var(&a, g_ls_root);
    lv_anim_set_values(&a, (int) lv_obj_get_y(g_ls_root), 0);
    lv_anim_set_duration(&a, 180);
    lv_anim_set_path_cb(&a, lv_anim_path_ease_out);
    lv_anim_set_exec_cb(&a, anim_y_cb);
    lv_anim_start(&a);
}

static void unlock_clicked_cb(lv_event_t * e)
{
    lv_event_stop_bubbling(e);
    begin_unlock();
}

static void lock_drag_cb(lv_event_t * e)
{
    lv_event_code_t code = lv_event_get_code(e);
    lv_indev_t * indev = lv_event_get_indev(e);
    if (!indev || !g_ls_root) return;
    lv_point_t p;
    lv_indev_get_point(indev, &p);
    if (code == LV_EVENT_PRESSED) {
        g_ls_dragging = true;
        g_ls_drag_start_y = p.y;
        lv_anim_delete(g_ls_root, anim_y_cb);
    } else if (code == LV_EVENT_PRESSING) {
        if (!g_ls_dragging) return;
        int dy = p.y - g_ls_drag_start_y;
        if (dy > 0) dy = 0;
        if (dy < -SHELF_H) dy = -SHELF_H;
        lv_obj_set_y(g_ls_root, dy);
    } else if (code == LV_EVENT_RELEASED || code == LV_EVENT_PRESS_LOST) {
        if (!g_ls_dragging) return;
        g_ls_dragging = false;
        int y = (int) lv_obj_get_y(g_ls_root);
        if (y <= -140) begin_unlock();
        else lock_snap_back();
    }
}

static void lock_backdrop_cb(lv_event_t * e)
{
    lv_event_stop_bubbling(e);
}

void shelf_lockscreen_refresh_wallpaper(void)
{
    if (!g_ls_root) return;
    if (g_ls_wallpaper) {
        lv_obj_delete(g_ls_wallpaper);
        g_ls_wallpaper = NULL;
    }
    const lv_image_dsc_t * dsc = shelf_wallpaper_get(SHELF_WALLPAPER_LOCK);
    if (!dsc) return;
    g_ls_wallpaper = lv_image_create(g_ls_root);
    lv_obj_clear_flag(g_ls_wallpaper, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_pos(g_ls_wallpaper, 0, 0);
    lv_obj_set_size(g_ls_wallpaper, SHELF_W, SHELF_H);
    lv_image_set_src(g_ls_wallpaper, dsc);
    lv_obj_move_to_index(g_ls_wallpaper, 0);
}

void shelf_lockscreen_init(void)
{
    if (g_ls_inited) return;
    g_ls_inited = true;
    g_ls_locked = false;
    g_ls_visible = false;
    load_cfg();

    g_ls_root = ls_obj(lv_layer_top(), 0, 0, SHELF_W, SHELF_H);
    lv_obj_add_flag(g_ls_root, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(g_ls_root, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_set_style_bg_color(g_ls_root, lv_color_hex(0x11284E), 0);
    lv_obj_set_style_bg_grad_color(g_ls_root, lv_color_hex(0x05070F), 0);
    lv_obj_set_style_bg_grad_dir(g_ls_root, LV_GRAD_DIR_VER, 0);
    lv_obj_set_style_bg_opa(g_ls_root, LV_OPA_COVER, 0);
    lv_obj_add_event_cb(g_ls_root, lock_drag_cb, LV_EVENT_PRESSED, NULL);
    lv_obj_add_event_cb(g_ls_root, lock_drag_cb, LV_EVENT_PRESSING, NULL);
    lv_obj_add_event_cb(g_ls_root, lock_drag_cb, LV_EVENT_RELEASED, NULL);
    lv_obj_add_event_cb(g_ls_root, lock_drag_cb, LV_EVENT_PRESS_LOST, NULL);
    lv_obj_add_event_cb(g_ls_root, lock_backdrop_cb, LV_EVENT_SHORT_CLICKED, NULL);

    g_ls_batt = lv_label_create(g_ls_root);
    lv_label_set_text(g_ls_batt, "");
    set_font(g_ls_batt, g_font_12);
    lv_obj_set_style_text_color(g_ls_batt, lv_color_hex(0xE8ECF5), 0);
    lv_obj_set_style_text_align(g_ls_batt, LV_TEXT_ALIGN_RIGHT, 0);
    lv_obj_set_pos(g_ls_batt, 300, 34);
    lv_obj_set_size(g_ls_batt, 156, 22);

    g_ls_time = lv_label_create(g_ls_root);
    lv_label_set_text(g_ls_time, "--:--");
    lv_obj_set_style_text_color(g_ls_time, lv_color_white(), 0);

    g_ls_time2 = lv_label_create(g_ls_root);
    lv_label_set_text(g_ls_time2, "");
    lv_obj_set_style_text_color(g_ls_time2, lv_color_hex(0xE6DCFF), 0);
    lv_obj_add_flag(g_ls_time2, LV_OBJ_FLAG_HIDDEN);

    g_ls_date = lv_label_create(g_ls_root);
    lv_label_set_text(g_ls_date, "");
    lv_obj_set_style_text_color(g_ls_date, lv_color_hex(0xDDE4F4), 0);

    /* Clean borderless floating "上滑解锁" text (no translucent pill box). */
    g_ls_hint = ls_obj(g_ls_root, 120, 722, 240, 40);
    lv_obj_add_flag(g_ls_hint, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(g_ls_hint, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_set_style_bg_opa(g_ls_hint, LV_OPA_TRANSP, 0);
    lv_obj_add_event_cb(g_ls_hint, unlock_clicked_cb, LV_EVENT_SHORT_CLICKED, NULL);
    lv_obj_add_event_cb(g_ls_hint, lock_drag_cb, LV_EVENT_PRESSED, NULL);
    lv_obj_add_event_cb(g_ls_hint, lock_drag_cb, LV_EVENT_PRESSING, NULL);
    lv_obj_add_event_cb(g_ls_hint, lock_drag_cb, LV_EVENT_RELEASED, NULL);
    lv_obj_add_event_cb(g_ls_hint, lock_drag_cb, LV_EVENT_PRESS_LOST, NULL);
    lv_obj_t * hl = lv_label_create(g_ls_hint);
    lv_label_set_text(hl, TR("上滑解锁"));
    set_font(hl, g_font_14);
    lv_obj_set_style_text_color(hl, lv_color_white(), 0);
    lv_obj_set_style_text_opa(hl, 180, 0);
    lv_obj_center(hl);
    g_ls_hint_lbl = hl;

    lv_obj_t * bar = ls_obj(g_ls_root, (SHELF_W - 130) / 2, 774, 130, 5);
    lv_obj_set_style_bg_color(bar, lv_color_white(), 0);
    lv_obj_set_style_bg_opa(bar, 150, 0);
    lv_obj_set_style_radius(bar, 3, 0);

    apply_clock_layout();
    rebuild_music_card();
    shelf_lockscreen_refresh_wallpaper();
    show_immediate(false);
}

void shelf_lockscreen_set_locked(bool locked)
{
    if (locked && shelf_oobe_is_active()) locked = false;
    g_ls_locked = locked && g_ls_master;
    if (!g_ls_locked && g_ls_visible) show_immediate(false);
}

bool shelf_lockscreen_is_locked(void)
{
    return g_ls_locked;
}

void shelf_lockscreen_show(bool show)
{
    if (!g_ls_inited) return;
    if (show && (!g_ls_master || shelf_oobe_is_active())) return;
    if (show) show_immediate(true);
    else show_immediate(false);
}

void shelf_lockscreen_lock_now(void)
{
    if (!g_ls_inited || !g_ls_master || shelf_oobe_is_active()) return;
    g_ls_locked = true;
    show_immediate(true);
    shelf_log("lockscreen: locked");
}
