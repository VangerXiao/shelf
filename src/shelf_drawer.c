/* Refactored Material 3 Control Center:
 * - Two styles (Personalize > 控制中心样式):
 *   1. Merged (default): Half-expanded (4 tiles + brightness + notifications) ->
 *      pull down to expand to Full-screen paged Control Center (brightness glides
 *      to bottom, edit pencil appears in top-right).
 *   2. Split: Pull down on right half opens Full Control Center directly; pull
 *      down on left half opens Notifications directly.
 * - 16 functional 2x1 capsule tiles across horizontal swipe pages (8 per page).
 * - Long-press any tile (non-edit) jumps directly to its Settings subpage.
 * - Edit mode (top-right pencil): elastic squeeze-displacement dragging,
 *   cross-page drag, and bottom Hidden Pool with tap/drag add & remove.
 * - Peek-through brightness slider: dragging brightness hides the drawer/blur
 *   and floats only the brightness bar at the top to preview real brightness.
 */
#include "shelf_drawer.h"
#include "shelf_oobe.h"
#include "shelf_adb.h"
#include "shelf_airplay.h"
#include "shelf_audio.h"
#include "shelf_audioc.h"
#include "shelf_blur.h"
#include "shelf_bt.h"
#include "shelf_cover.h"
#include "shelf_cover_pak.h"
#include "shelf_dlna.h"
#include "shelf_eq.h"
#include "shelf_icon.h"
#include "shelf_image.h"
#include "shelf_light.h"
#include "shelf_media.h"
#include "shelf_mtp.h"
#include "shelf_notify_ui.h"
#include "shelf_power.h"
#include "shelf_receivers.h"
#include "shelf_services.h"
#include "shelf_ui_config.h"
#include "shelf_wifi.h"
#include "misc/cache/instance/lv_image_cache.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#define BUILTIN_TILE_COUNT SHELF_DRAWER_BUILTIN_MAX /* 16 */
#define TILE_COUNT SHELF_DRAWER_TILE_MAX            /* 24 (16 built-in + 8 third-party) */
#define TILES_PER_PAGE 8
#define MIN_ACTIVE_TILES 4

#define PANEL_X 16
#define PANEL_Y 20
#define PANEL_W 448
#define PANEL_H 696
#define PANEL_EDIT_Y 14
#define PANEL_EDIT_H 744

#define TILE_W 206
#define TILE_GAP_X 12
#define PAGE_W 424

/* Unified tile dimensions in BOTH Half and Full modes so tiles NEVER resize! */
#define NORM_TILE_H 72
#define NORM_GAP_Y 12
#define NORM_CLIP_Y 72
#define HALF_CLIP_H (NORM_TILE_H * 2 + NORM_GAP_Y + 4) /* 160 */
#define HALF_BRIGHT_Y 242
#define HALF_EXPAND_Y 302
#define HALF_MUSIC_Y 324
#define HALF_NOTIF_Y 488
#define HALF_NOTIF_H 194

#define NOTIF_EXP_MUSIC_Y 72
#define NOTIF_EXP_CARD_Y  236
#define NOTIF_EXP_CARD_H  446

#define FULL_CLIP_H (NORM_TILE_H * 4 + NORM_GAP_Y * 3 + 4) /* 328 */
#define FULL_DOTS_Y 408
#define FULL_BRIGHT_Y 440
#define FULL_MUSIC_Y 514

#define MUSIC_CARD_H 152

#define EDIT_TILE_H 64
#define EDIT_GAP_Y 10
#define EDIT_CLIP_Y 68
#define EDIT_CLIP_H (EDIT_TILE_H * 4 + EDIT_GAP_Y * 3 + 4) /* 290 */
#define EDIT_DOTS_Y 366
#define EDIT_DIV_Y 392
#define EDIT_HID_LBL_Y 404
#define EDIT_HID_Y 432
#define EDIT_HID_H 298

#define BRIGHT_H 56

enum {
    MODE_HALF = 0,
    MODE_FULL,
    MODE_NOTIF_ONLY,
    MODE_NOTIF_EXPANDED,
    MODE_EDIT,
};

enum {
    TILE_WIFI = 0,
    TILE_BT,
    TILE_BT_DAC,
    TILE_EQ,
    TILE_RGAIN,
    TILE_BASS,
    TILE_CROSSFEED,
    TILE_HAAS,
    TILE_KEEP_ON,
    TILE_DLNA,
    TILE_AIRPLAY,
    TILE_SCREENSHOT,
    TILE_USB_DAC,
    TILE_MTP,
    TILE_DARK_MODE,
    TILE_ADB,
};

typedef struct {
    lv_obj_t * box;
    lv_obj_t * icon_bg;
    lv_obj_t * icon;
    lv_obj_t * title;
    lv_obj_t * state;
    lv_obj_t * spinner;
    lv_obj_t * badge;
    lv_obj_t * badge_lbl;
} drawer_tile_t;

static shelf_drawer_open_app_cb g_open_app;
static bool g_open;
static int g_mode = MODE_HALF;
static int g_prev_mode = MODE_HALF;
static int g_page = 0;
static uint32_t g_open_tick;
static bool g_block_expand_until_release;

static lv_obj_t * g_root;
static lv_obj_t * g_bg_img;
static lv_obj_t * g_scrim;
static lv_obj_t * g_panel;
static lv_obj_t * g_slide_img;
static lv_draw_buf_t * g_slide_snap;
static bool g_slide_opening;
static bool g_slide_closing;
static lv_obj_t * g_header_title;
static lv_obj_t * g_edit_btn;
static lv_obj_t * g_edit_icon;
static lv_obj_t * g_done_btn;
static lv_obj_t * g_done_lbl;
static lv_obj_t * g_panel_handle;
static lv_obj_t * g_expand_pill;
static lv_obj_t * g_tile_clip;
static lv_obj_t * g_tile_track;
static lv_obj_t * g_dots_wrap;
static lv_obj_t * g_expand_bar;
static lv_obj_t * g_notif_card;
static lv_obj_t * g_notif_handle_bar;
static lv_obj_t * g_notif_handle_pill;
static lv_obj_t * g_notif_hdr;
static lv_obj_t * g_notif_ic;
static lv_obj_t * g_notif_empty;
static lv_obj_t * g_notif_list;
static bool g_notif_embedded;
static int g_nh_x0, g_nh_y0;
static bool g_nh_fired;

/* Album-cover Music Media Control Card (retained in both Half and Full modes!) */
static lv_obj_t * g_music_card;
static lv_obj_t * g_mc_cover_img;
static lv_obj_t * g_mc_badge_lbl;
static lv_obj_t * g_mc_title;
static lv_obj_t * g_mc_artist;
static lv_obj_t * g_mc_play_icon;
static lv_obj_t * g_mc_prog_fill;
static uint16_t * g_mc_cover_px;
static lv_image_dsc_t g_mc_cover_dsc;
static char g_mc_cover_key[600];
static int g_mc_source; /* 0=local, 1=media3p, 2=bt, 3=dlna, 4=airplay */
static char g_mc_cached_path[512];
static char g_mc_cached_artist[192];
static int g_mc_cached_track = -2;
static int g_mc_cached_total = -1;

/* Edit mode hidden pool */
static lv_obj_t * g_hid_div;
static lv_obj_t * g_hid_hdr;
static lv_obj_t * g_hid_cnt_lbl;
static lv_obj_t * g_hid_scroll;
static lv_obj_t * g_hid_empty_lbl;

/* Floating brightness bar sibling on g_root for zero-cost peek-through */
static lv_obj_t * g_bright_wrap;
static lv_obj_t * g_bright_slider;
static lv_obj_t * g_bright_value;
static lv_obj_t * g_bright_icon;
static lv_obj_t * g_bright_title;
static bool g_bright_peeking;
static int g_br_press_x0;
static int g_br_press_y0;
static int g_br_drag_mode; /* 0 undecided, 1 brightness, 2 pull-expand */
static int g_br_saved_val;
static int g_br_pending_val;
static bool g_br_blocked;
static uint32_t g_br_press_ms;

static drawer_tile_t g_tiles[TILE_COUNT];
static int g_active_ids[TILE_COUNT];
static int g_active_count = 12;
static int g_hidden_ids[TILE_COUNT];
static int g_hidden_count = 4;

/* Touch gesture & edit drag state */
static bool g_skip_next_click;
static int g_panel_press_x0;
static int g_panel_press_y0;
static bool g_panel_gesture_fired;
static bool g_panel_swiping_page;
static bool g_mc_dragged;

static int g_tile_press_id = -1;
static int g_tile_press_x0;
static int g_tile_press_y0;
static bool g_tile_dragging;
static bool g_tile_drag_from_hidden;
static int g_tile_drag_slot = -1;
static bool g_tile_drag_over_hidden;
static int g_edge_dir;
static uint32_t g_edge_since;

/* Async busy guards for Wi-Fi / BT */
static bool g_wifi_pending;
static bool g_wifi_pending_target;
static uint32_t g_wifi_pending_ms;
static bool g_bt_pending;
static bool g_bt_pending_target;
static uint32_t g_bt_pending_ms;

static lv_image_dsc_t g_blur_dsc;
static uint16_t * g_blur_pixels;
static bool g_syncing;
static uint32_t g_last_refresh;

static const char * const tile_titles[BUILTIN_TILE_COUNT] = {
    "WLAN", "蓝牙", "蓝牙 DAC", "音效",
    "回放增益", "低音增强", "交叉馈送", "哈斯环绕",
    "保持常亮", "DLNA", "AirPlay", "截屏",
    "USB 声卡", "MTP 传输", "深色模式", "ADB 调试",
};

static const char * const tile_icons[BUILTIN_TILE_COUNT] = {
    "wifi", "bluetooth", "headphones", "graphic_eq",
    "tune", "speaker", "swap_horiz", "spatial_audio",
    "brightness_6", "devices", "explore", "image",
    "usb", "folder", "brightness_6", "settings",
};

static const char * const tile_settings_keys[BUILTIN_TILE_COUNT] = {
    "wifi", "bt", "bt-dac", "eq-menu",
    "play", "fx-bass", "fx-cf", "fx-haas",
    "display", "more-conn", "more-conn", "root",
    "mtp", "mtp", "display", "dev-adb",
};

static bool tile_is_available(int id)
{
    if (id < 0 || id >= TILE_COUNT) return false;
    if (id < BUILTIN_TILE_COUNT) return true;
    return shelf_ext_tile_get_slot(id - BUILTIN_TILE_COUNT) != NULL;
}

static lv_obj_t * ui_obj(lv_obj_t * parent, int x, int y, int w, int h)
{
    lv_obj_t * o = lv_obj_create(parent);
    lv_obj_remove_style_all(o);
    lv_obj_set_pos(o, x, y);
    lv_obj_set_size(o, w, h);
    lv_obj_clear_flag(o, LV_OBJ_FLAG_SCROLLABLE);
    return o;
}

static void set_font(lv_obj_t * label, lv_font_t * font)
{
    if (font) lv_obj_set_style_text_font(label, font, 0);
}

static void anim_x_cb(void * var, int32_t v) { lv_obj_set_x((lv_obj_t *) var, v); }
static void anim_y_cb(void * var, int32_t v) { lv_obj_set_y((lv_obj_t *) var, v); }
static void anim_h_cb(void * var, int32_t v) { lv_obj_set_height((lv_obj_t *) var, v); }
static void anim_opa_cb(void * var, int32_t v) { lv_obj_set_style_opa((lv_obj_t *) var, (lv_opa_t) v, 0); }
static void spin_exec(void * var, int32_t v) { lv_arc_set_rotation((lv_obj_t *) var, v); }

static void notif_hide_anim_done(lv_anim_t * a)
{
    (void) a;
    if (g_notif_card && g_mode != MODE_HALF &&
        g_mode != MODE_NOTIF_ONLY && g_mode != MODE_NOTIF_EXPANDED)
        lv_obj_add_flag(g_notif_card, LV_OBJ_FLAG_HIDDEN);
}

static void anim_pos_to(lv_obj_t * obj, int x, int y, uint32_t ms, lv_anim_path_cb_t path)
{
    if (!obj) return;
    int cx = (int) lv_obj_get_x(obj);
    int cy = (int) lv_obj_get_y(obj);
    lv_anim_delete(obj, anim_x_cb);
    lv_anim_delete(obj, anim_y_cb);
    if (ms == 0 || (cx == x && cy == y)) {
        lv_obj_set_pos(obj, x, y);
        return;
    }
    if (cx != x) {
        lv_anim_t ax;
        lv_anim_init(&ax);
        lv_anim_set_var(&ax, obj);
        lv_anim_set_values(&ax, cx, x);
        lv_anim_set_duration(&ax, ms);
        lv_anim_set_path_cb(&ax, path ? path : lv_anim_path_ease_out);
        lv_anim_set_exec_cb(&ax, anim_x_cb);
        lv_anim_start(&ax);
    }
    if (cy != y) {
        lv_anim_t ay;
        lv_anim_init(&ay);
        lv_anim_set_var(&ay, obj);
        lv_anim_set_values(&ay, cy, y);
        lv_anim_set_duration(&ay, ms);
        lv_anim_set_path_cb(&ay, path ? path : lv_anim_path_ease_out);
        lv_anim_set_exec_cb(&ay, anim_y_cb);
        lv_anim_start(&ay);
    }
}

static lv_obj_t * make_spinner(lv_obj_t * parent, int x, int y, int size)
{
    lv_obj_t * arc = lv_arc_create(parent);
    lv_obj_remove_style_all(arc);
    lv_obj_set_pos(arc, x, y);
    lv_obj_set_size(arc, size, size);
    lv_arc_set_bg_angles(arc, 0, 360);
    lv_arc_set_angles(arc, 0, 100);
    lv_obj_set_style_arc_width(arc, 3, LV_PART_MAIN);
    lv_obj_set_style_arc_color(arc, lv_color_hex(0x6750A4), LV_PART_MAIN);
    lv_obj_set_style_arc_opa(arc, 45, LV_PART_MAIN);
    lv_obj_set_style_arc_width(arc, 3, LV_PART_INDICATOR);
    lv_obj_set_style_arc_color(arc, lv_color_hex(LIGHT_PRIMARY), LV_PART_INDICATOR);
    lv_obj_set_style_arc_opa(arc, LV_OPA_COVER, LV_PART_INDICATOR);
    lv_obj_set_style_arc_rounded(arc, true, LV_PART_INDICATOR);
    lv_obj_clear_flag(arc, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_flag(arc, LV_OBJ_FLAG_HIDDEN);
    return arc;
}

static void spinner_set_active(lv_obj_t * arc, bool active)
{
    if (!arc) return;
    if (active) {
        if (lv_obj_has_flag(arc, LV_OBJ_FLAG_HIDDEN)) {
            lv_obj_remove_flag(arc, LV_OBJ_FLAG_HIDDEN);
            lv_anim_delete(arc, spin_exec);
            lv_anim_t a;
            lv_anim_init(&a);
            lv_anim_set_var(&a, arc);
            lv_anim_set_values(&a, 0, 360);
            lv_anim_set_duration(&a, 900);
            lv_anim_set_repeat_count(&a, LV_ANIM_REPEAT_INFINITE);
            lv_anim_set_exec_cb(&a, spin_exec);
            lv_anim_start(&a);
        }
    } else {
        lv_anim_delete(arc, spin_exec);
        lv_obj_add_flag(arc, LV_OBJ_FLAG_HIDDEN);
    }
}

static void drawer_free_slide_snap(void)
{
    if (g_slide_img) {
        lv_anim_delete(g_slide_img, anim_y_cb);
        lv_image_set_src(g_slide_img, NULL);
        lv_obj_add_flag(g_slide_img, LV_OBJ_FLAG_HIDDEN);
    }
    if (g_slide_snap) {
        lv_image_cache_drop(g_slide_snap);
        lv_draw_buf_destroy(g_slide_snap);
        g_slide_snap = NULL;
    }
    g_slide_opening = false;
    g_slide_closing = false;
}

static int bright_slot_y_for_mode(int mode);

static void finish_open_slide_now(void)
{
    if (!g_slide_opening) return;
    drawer_free_slide_snap();
    if (g_open && g_panel) {
        lv_obj_set_y(g_panel, (g_mode == MODE_EDIT) ? PANEL_EDIT_Y : PANEL_Y);
        lv_obj_remove_flag(g_panel, LV_OBJ_FLAG_HIDDEN);
        if (g_bright_wrap && (g_mode == MODE_HALF || g_mode == MODE_FULL)) {
            lv_obj_set_pos(g_bright_wrap, PANEL_X + 12, bright_slot_y_for_mode(g_mode));
            lv_obj_remove_flag(g_bright_wrap, LV_OBJ_FLAG_HIDDEN);
            lv_obj_move_foreground(g_bright_wrap);
        }
    }
}

static bool drawer_capture_panel_snap(void)
{
    drawer_free_slide_snap();
    if (!g_panel || !g_slide_img) return false;

    bool show_br = g_bright_wrap && !lv_obj_has_flag(g_bright_wrap, LV_OBJ_FLAG_HIDDEN);
    int br_y_root = 0;
    int py = (int) lv_obj_get_y(g_panel);
    if (show_br) {
        br_y_root = (int) lv_obj_get_y(g_bright_wrap);
        lv_obj_set_parent(g_bright_wrap, g_panel);
        lv_obj_set_pos(g_bright_wrap, 12, br_y_root - py);
        lv_obj_move_foreground(g_bright_wrap);
    }

    lv_obj_remove_flag(g_panel, LV_OBJ_FLAG_HIDDEN);
    lv_obj_update_layout(g_panel);
    lv_draw_buf_t * snap = lv_snapshot_take(g_panel, LV_COLOR_FORMAT_RGB565);

    if (show_br) {
        lv_obj_set_parent(g_bright_wrap, g_root);
        lv_obj_set_pos(g_bright_wrap, PANEL_X + 12, br_y_root);
        lv_obj_move_foreground(g_bright_wrap);
    }

    if (!snap) return false;
    g_slide_snap = snap;
    lv_obj_set_size(g_slide_img, (int) snap->header.w, (int) snap->header.h);
    lv_image_set_src(g_slide_img, g_slide_snap);
    return true;
}

static void drawer_free_blur(void)
{
    if (g_bg_img) lv_image_set_src(g_bg_img, NULL);
    lv_image_cache_drop(&g_blur_dsc);
    free(g_blur_pixels);
    g_blur_pixels = NULL;
    memset(&g_blur_dsc, 0, sizeof(g_blur_dsc));
}

static void drawer_build_blur(void)
{
    drawer_free_blur();
    if (!g_bg_img) return;
    bool dark = shelf_ui_dark_mode();
    /* Bake the scrim tint & darkening directly into the blurred backdrop so
     * LVGL doesn't alpha-blend a separate 480x800 scrim layer on every frame. */
    uint16_t * px = shelf_blur_screen_rgb565(lv_screen_active(), SHELF_W, SHELF_H,
                                             8, 3,
                                             dark ? 46 : 38,
                                             dark ? 0x100C1Au : 0x231B36u,
                                             dark ? 30 : 26);
    if (!px) {
        lv_obj_add_flag(g_bg_img, LV_OBJ_FLAG_HIDDEN);
        return;
    }
    g_blur_pixels = px;
    memset(&g_blur_dsc, 0, sizeof(g_blur_dsc));
    g_blur_dsc.header.magic = LV_IMAGE_HEADER_MAGIC;
    g_blur_dsc.header.cf = LV_COLOR_FORMAT_RGB565;
    g_blur_dsc.header.w = SHELF_W;
    g_blur_dsc.header.h = SHELF_H;
    g_blur_dsc.header.stride = SHELF_W * 2;
    g_blur_dsc.data_size = SHELF_W * SHELF_H * 2;
    g_blur_dsc.data = (const uint8_t *) px;
    lv_image_set_src(g_bg_img, &g_blur_dsc);
    lv_obj_remove_flag(g_bg_img, LV_OBJ_FLAG_HIDDEN);
}

/* ----------------------------------------------------- active / hidden lists */

static void rebuild_hidden_from_active(void)
{
    /* Strip any removed/uninstalled third-party tile IDs from active list. */
    int kept = 0;
    uint32_t seen = 0;
    for (int i = 0; i < g_active_count; i++) {
        int id = g_active_ids[i];
        if (!tile_is_available(id) || (seen & (1u << id))) continue;
        seen |= (1u << id);
        g_active_ids[kept++] = id;
    }
    g_active_count = kept;

    g_hidden_count = 0;
    for (int id = 0; id < TILE_COUNT; id++) {
        if (!tile_is_available(id)) continue;
        if (!(seen & (1u << id))) g_hidden_ids[g_hidden_count++] = id;
    }
}

static void load_tile_lists(void)
{
    g_active_count = shelf_ui_drawer_active(g_active_ids);
    if (g_active_count < MIN_ACTIVE_TILES) {
        g_active_count = 12;
        for (int i = 0; i < 12; i++) g_active_ids[i] = i;
    }
    rebuild_hidden_from_active();
}

static int active_page_count(void)
{
    if (g_mode == MODE_HALF) return 1;
    int p = (g_active_count + TILES_PER_PAGE - 1) / TILES_PER_PAGE;
    return p < 1 ? 1 : p;
}

static int find_active_slot(int id)
{
    for (int i = 0; i < g_active_count; i++)
        if (g_active_ids[i] == id) return i;
    return -1;
}

static int find_hidden_slot(int id)
{
    for (int i = 0; i < g_hidden_count; i++)
        if (g_hidden_ids[i] == id) return i;
    return -1;
}

static void active_tile_metrics(int * out_h, int * out_gy)
{
    if (g_mode == MODE_EDIT) { *out_h = EDIT_TILE_H; *out_gy = EDIT_GAP_Y; }
    else { *out_h = NORM_TILE_H; *out_gy = NORM_GAP_Y; }
}

static void tile_resize_contents(drawer_tile_t * t, int h)
{
    if (!t || !t->box) return;
    lv_obj_set_size(t->box, TILE_W, h);
    int rad = h >= 80 ? 28 : (h >= 68 ? 26 : 22);
    lv_obj_set_style_radius(t->box, rad, 0);
    int ib_sz = h <= 66 ? 36 : 40;
    int ib_y = (h - ib_sz) / 2;
    lv_obj_set_pos(t->icon_bg, 12, ib_y);
    lv_obj_set_size(t->icon_bg, ib_sz, ib_sz);
    lv_obj_set_style_radius(t->icon_bg, ib_sz / 2, 0);
    int ic_sz = h <= 66 ? 20 : 22;
    lv_obj_set_pos(t->icon, (ib_sz - ic_sz) / 2, (ib_sz - ic_sz) / 2);
    lv_obj_set_size(t->icon, ic_sz, ic_sz);
    int tx = 12 + ib_sz + 10;
    int ty = (h - 38) / 2;
    if (ty < 8) ty = 8;
    lv_obj_set_pos(t->title, tx, ty);
    lv_obj_set_size(t->title, TILE_W - tx - 28, 20);
    lv_obj_set_pos(t->state, tx, ty + 20);
    lv_obj_set_size(t->state, TILE_W - tx - 28, 18);
    lv_obj_set_pos(t->spinner, TILE_W - 34, (h - 22) / 2);
    if (t->badge) lv_obj_set_pos(t->badge, TILE_W - 28, 6);
}

static void update_page_dots(void)
{
    if (!g_dots_wrap) return;
    int pages = active_page_count();
    if (g_mode == MODE_HALF || g_mode == MODE_NOTIF_ONLY || pages <= 1) {
        lv_obj_add_flag(g_dots_wrap, LV_OBJ_FLAG_HIDDEN);
        return;
    }
    lv_obj_clean(g_dots_wrap);
    int total_w = 0;
    for (int i = 0; i < pages; i++) total_w += (i == g_page ? 18 : 6) + (i + 1 < pages ? 8 : 0);
    int x = (PANEL_W - total_w) / 2;
    for (int i = 0; i < pages; i++) {
        int dw = (i == g_page) ? 18 : 6;
        lv_obj_t * d = ui_obj(g_dots_wrap, x, 6, dw, 6);
        lv_obj_set_style_bg_color(d, lv_color_hex(i == g_page ? LIGHT_PRIMARY : shelf_theme_surface_color(0xC4BCD4)), 0);
        lv_obj_set_style_bg_opa(d, LV_OPA_COVER, 0);
        lv_obj_set_style_radius(d, 3, 0);
        x += dw + 8;
    }
    lv_obj_set_y(g_dots_wrap, g_mode == MODE_EDIT ? EDIT_DOTS_Y : FULL_DOTS_Y);
    lv_obj_remove_flag(g_dots_wrap, LV_OBJ_FLAG_HIDDEN);
}

static void set_active_page(int page, bool animate)
{
    int pages = active_page_count();
    if (page < 0) page = 0;
    if (page >= pages) page = pages - 1;
    g_page = page;
    if (g_tile_track) {
        int tx = -g_page * PAGE_W;
        lv_anim_delete(g_tile_track, anim_x_cb);
        if (animate) {
            lv_anim_t a;
            lv_anim_init(&a);
            lv_anim_set_var(&a, g_tile_track);
            lv_anim_set_values(&a, lv_obj_get_x(g_tile_track), tx);
            lv_anim_set_duration(&a, 220);
            lv_anim_set_path_cb(&a, lv_anim_path_ease_out);
            lv_anim_set_exec_cb(&a, anim_x_cb);
            lv_anim_start(&a);
        } else {
            lv_obj_set_x(g_tile_track, tx);
        }
    }
    update_page_dots();
}

static void layout_active_tiles(bool animate)
{
    if (!g_tile_track) return;
    int th = 0, gy = 0;
    active_tile_metrics(&th, &gy);
    int pages = active_page_count();
    lv_obj_set_size(g_tile_track, pages * PAGE_W, (g_mode == MODE_HALF ? HALF_CLIP_H :
                                                   g_mode == MODE_EDIT ? EDIT_CLIP_H : FULL_CLIP_H));

    for (int slot = 0; slot < g_active_count; slot++) {
        int id = g_active_ids[slot];
        if (id < 0 || id >= TILE_COUNT) continue;
        if (g_tile_dragging && id == g_tile_press_id) continue;
        drawer_tile_t * t = &g_tiles[id];
        if (!t->box) continue;
        if (lv_obj_get_parent(t->box) != g_tile_track)
            lv_obj_set_parent(t->box, g_tile_track);
        tile_resize_contents(t, th);
        if (g_mode == MODE_HALF && slot >= 4) {
            lv_obj_add_flag(t->box, LV_OBJ_FLAG_HIDDEN);
            continue;
        }
        lv_obj_remove_flag(t->box, LV_OBJ_FLAG_HIDDEN);
        int pg = slot / TILES_PER_PAGE;
        int rem = slot % TILES_PER_PAGE;
        int col = rem % 2;
        int row = rem / 2;
        int x = pg * PAGE_W + col * (TILE_W + TILE_GAP_X);
        int y = row * (th + gy);
        anim_pos_to(t->box, x, y, animate ? 190 : 0, lv_anim_path_overshoot);
    }
}

static void layout_hidden_tiles(bool animate)
{
    if (!g_hid_scroll) return;
    int rows = (g_hidden_count + 1) / 2;
    for (int i = 0; i < g_hidden_count; i++) {
        int id = g_hidden_ids[i];
        if (id < 0 || id >= TILE_COUNT) continue;
        if (g_tile_dragging && id == g_tile_press_id) continue;
        drawer_tile_t * t = &g_tiles[id];
        if (!t->box) continue;
        if (lv_obj_get_parent(t->box) != g_hid_scroll)
            lv_obj_set_parent(t->box, g_hid_scroll);
        tile_resize_contents(t, EDIT_TILE_H);
        if (g_mode == MODE_EDIT) lv_obj_remove_flag(t->box, LV_OBJ_FLAG_HIDDEN);
        else lv_obj_add_flag(t->box, LV_OBJ_FLAG_HIDDEN);
        int col = i % 2;
        int row = i / 2;
        int x = col * (TILE_W + TILE_GAP_X);
        int y = row * (EDIT_TILE_H + EDIT_GAP_Y);
        anim_pos_to(t->box, x, y, animate ? 180 : 0, lv_anim_path_ease_out);
    }
    if (g_hid_empty_lbl) {
        if (g_mode == MODE_EDIT && g_hidden_count == 0)
            lv_obj_remove_flag(g_hid_empty_lbl, LV_OBJ_FLAG_HIDDEN);
        else
            lv_obj_add_flag(g_hid_empty_lbl, LV_OBJ_FLAG_HIDDEN);
    }
    if (g_hid_cnt_lbl) {
        char buf[24];
        snprintf(buf, sizeof(buf), "%d 项", g_hidden_count);
        lv_label_set_text(g_hid_cnt_lbl, buf);
    }
    (void) rows;
}

static void drawer_notif_close_cb(void)
{
    shelf_drawer_close();
}

static void sync_notifications_view(void)
{
    if (!g_notif_list) return;
    bool show_mode = g_open && (g_mode == MODE_HALF || g_mode == MODE_NOTIF_ONLY ||
                                g_mode == MODE_NOTIF_EXPANDED);
    if (show_mode) {
        if (!g_notif_embedded) {
            shelf_notify_ui_embed(g_notif_list, drawer_notif_close_cb);
            g_notif_embedded = true;
        }
        bool has_items = shelf_notify_ui_count() > 0;
        if (has_items) {
            lv_obj_remove_flag(g_notif_list, LV_OBJ_FLAG_HIDDEN);
            if (g_notif_ic) lv_obj_add_flag(g_notif_ic, LV_OBJ_FLAG_HIDDEN);
            if (g_notif_empty) lv_obj_add_flag(g_notif_empty, LV_OBJ_FLAG_HIDDEN);
        } else {
            lv_obj_add_flag(g_notif_list, LV_OBJ_FLAG_HIDDEN);
            if (g_notif_ic) lv_obj_remove_flag(g_notif_ic, LV_OBJ_FLAG_HIDDEN);
            if (g_notif_empty) lv_obj_remove_flag(g_notif_empty, LV_OBJ_FLAG_HIDDEN);
        }
    } else if (g_notif_embedded) {
        shelf_notify_ui_embed_close();
        g_notif_embedded = false;
    }
}

static int bright_slot_y_for_mode(int mode)
{
    if (mode == MODE_HALF) return PANEL_Y + HALF_BRIGHT_Y;
    return PANEL_Y + FULL_BRIGHT_Y;
}

static void apply_mode_layout(bool animate)
{
    if (!g_panel) return;
    if (g_slide_opening) finish_open_slide_now();
    bool from_notif_exp = (g_prev_mode == MODE_NOTIF_EXPANDED);
    int py = (g_mode == MODE_EDIT) ? PANEL_EDIT_Y : PANEL_Y;
    int ph = (g_mode == MODE_EDIT) ? PANEL_EDIT_H : PANEL_H;
    lv_obj_set_pos(g_panel, PANEL_X, py);
    lv_obj_set_size(g_panel, PANEL_W, ph);

    if (g_header_title) {
        const char * title = (g_mode == MODE_EDIT) ? TR("编辑控制中心") :
                             (g_mode == MODE_NOTIF_ONLY || g_mode == MODE_NOTIF_EXPANDED) ? TR("通知") : TR("控制中心");
        lv_label_set_text(g_header_title, title);
        lv_obj_set_y(g_header_title, g_mode == MODE_EDIT ? 22 : 28);
    }
    /* Per user spec: no close X in unexpanded state; show edit pencil in full state. */
    if (g_edit_btn) {
        if (g_mode == MODE_FULL) lv_obj_remove_flag(g_edit_btn, LV_OBJ_FLAG_HIDDEN);
        else lv_obj_add_flag(g_edit_btn, LV_OBJ_FLAG_HIDDEN);
    }
    if (g_done_btn) {
        if (g_mode == MODE_EDIT) lv_obj_remove_flag(g_done_btn, LV_OBJ_FLAG_HIDDEN);
        else lv_obj_add_flag(g_done_btn, LV_OBJ_FLAG_HIDDEN);
    }

    if (g_tile_clip) {
        lv_anim_delete(g_tile_clip, anim_opa_cb);
        if (g_mode == MODE_NOTIF_ONLY || g_mode == MODE_NOTIF_EXPANDED) {
            lv_obj_add_flag(g_tile_clip, LV_OBJ_FLAG_HIDDEN);
            lv_obj_set_style_opa(g_tile_clip, LV_OPA_COVER, 0);
        } else {
            lv_obj_remove_flag(g_tile_clip, LV_OBJ_FLAG_HIDDEN);
            int cy = (g_mode == MODE_EDIT) ? EDIT_CLIP_Y : NORM_CLIP_Y;
            int ch = (g_mode == MODE_HALF) ? HALF_CLIP_H :
                     (g_mode == MODE_EDIT) ? EDIT_CLIP_H : FULL_CLIP_H;
            if (animate && g_mode == MODE_HALF && from_notif_exp) {
                /* Wait until g_music_card glides down before fading/sliding top tiles in. */
                lv_anim_delete(g_tile_clip, anim_x_cb);
                lv_anim_delete(g_tile_clip, anim_y_cb);
                lv_anim_delete(g_tile_clip, anim_h_cb);
                lv_obj_set_pos(g_tile_clip, 12, cy - 22);
                lv_obj_set_size(g_tile_clip, PAGE_W, ch);
                lv_obj_set_style_opa(g_tile_clip, 0, 0);
                lv_anim_t ay;
                lv_anim_init(&ay);
                lv_anim_set_var(&ay, g_tile_clip);
                lv_anim_set_values(&ay, cy - 22, cy);
                lv_anim_set_delay(&ay, 110);
                lv_anim_set_duration(&ay, 160);
                lv_anim_set_path_cb(&ay, lv_anim_path_ease_out);
                lv_anim_set_exec_cb(&ay, anim_y_cb);
                lv_anim_start(&ay);
                lv_anim_t ao;
                lv_anim_init(&ao);
                lv_anim_set_var(&ao, g_tile_clip);
                lv_anim_set_values(&ao, 0, LV_OPA_COVER);
                lv_anim_set_delay(&ao, 110);
                lv_anim_set_duration(&ao, 160);
                lv_anim_set_path_cb(&ao, lv_anim_path_ease_out);
                lv_anim_set_exec_cb(&ao, anim_opa_cb);
                lv_anim_start(&ao);
            } else if (animate) {
                lv_obj_set_style_opa(g_tile_clip, LV_OPA_COVER, 0);
                anim_pos_to(g_tile_clip, 12, cy, 220, lv_anim_path_ease_out);
                lv_anim_delete(g_tile_clip, anim_h_cb);
                lv_anim_t ah;
                lv_anim_init(&ah);
                lv_anim_set_var(&ah, g_tile_clip);
                lv_anim_set_values(&ah, lv_obj_get_height(g_tile_clip), ch);
                lv_anim_set_duration(&ah, 220);
                lv_anim_set_path_cb(&ah, lv_anim_path_ease_out);
                lv_anim_set_exec_cb(&ah, anim_h_cb);
                lv_anim_start(&ah);
            } else {
                lv_obj_set_style_opa(g_tile_clip, LV_OPA_COVER, 0);
                lv_obj_set_pos(g_tile_clip, 12, cy);
                lv_obj_set_size(g_tile_clip, PAGE_W, ch);
            }
        }
    }

    if (g_expand_bar) {
        lv_anim_delete(g_expand_bar, anim_opa_cb);
        if (g_mode == MODE_HALF) {
            lv_obj_remove_flag(g_expand_bar, LV_OBJ_FLAG_HIDDEN);
            if (animate && from_notif_exp) {
                lv_obj_set_style_opa(g_expand_bar, 0, 0);
                lv_anim_t ao;
                lv_anim_init(&ao);
                lv_anim_set_var(&ao, g_expand_bar);
                lv_anim_set_values(&ao, 0, LV_OPA_COVER);
                lv_anim_set_delay(&ao, 120);
                lv_anim_set_duration(&ao, 150);
                lv_anim_set_path_cb(&ao, lv_anim_path_ease_out);
                lv_anim_set_exec_cb(&ao, anim_opa_cb);
                lv_anim_start(&ao);
            } else {
                lv_obj_set_style_opa(g_expand_bar, LV_OPA_COVER, 0);
            }
        } else {
            lv_obj_add_flag(g_expand_bar, LV_OBJ_FLAG_HIDDEN);
            lv_obj_set_style_opa(g_expand_bar, LV_OPA_COVER, 0);
        }
    }

    if (g_music_card) {
        if (g_mode == MODE_HALF || g_mode == MODE_FULL || g_mode == MODE_NOTIF_EXPANDED) {
            int my = (g_mode == MODE_HALF) ? HALF_MUSIC_Y :
                     (g_mode == MODE_NOTIF_EXPANDED) ? NOTIF_EXP_MUSIC_Y : FULL_MUSIC_Y;
            lv_obj_remove_flag(g_music_card, LV_OBJ_FLAG_HIDDEN);
            anim_pos_to(g_music_card, 12, my, animate ? 220 : 0, lv_anim_path_ease_out);
        } else {
            lv_obj_add_flag(g_music_card, LV_OBJ_FLAG_HIDDEN);
        }
    }

    if (g_notif_card) {
        lv_anim_delete(g_notif_card, anim_y_cb);
        lv_anim_delete(g_notif_card, anim_h_cb);
        lv_anim_delete(g_notif_card, anim_opa_cb);
        if (g_mode == MODE_HALF) {
            bool was_hidden = lv_obj_has_flag(g_notif_card, LV_OBJ_FLAG_HIDDEN);
            lv_obj_remove_flag(g_notif_card, LV_OBJ_FLAG_HIDDEN);
            if (g_notif_handle_bar) lv_obj_remove_flag(g_notif_handle_bar, LV_OBJ_FLAG_HIDDEN);
            if (g_notif_hdr) lv_obj_remove_flag(g_notif_hdr, LV_OBJ_FLAG_HIDDEN);
            if (g_notif_ic) lv_obj_set_pos(g_notif_ic, 196, 78);
            if (g_notif_empty) lv_obj_set_pos(g_notif_empty, 0, 122);
            if (animate && was_hidden) {
                lv_obj_set_pos(g_notif_card, 12, HALF_NOTIF_Y + HALF_NOTIF_H);
                lv_obj_set_size(g_notif_card, PAGE_W, 0);
                lv_obj_set_style_opa(g_notif_card, 0, 0);
                lv_anim_t ay, ah, ao;
                lv_anim_init(&ay); lv_anim_set_var(&ay, g_notif_card);
                lv_anim_set_values(&ay, HALF_NOTIF_Y + HALF_NOTIF_H, HALF_NOTIF_Y);
                lv_anim_set_duration(&ay, 220); lv_anim_set_path_cb(&ay, lv_anim_path_ease_out);
                lv_anim_set_exec_cb(&ay, anim_y_cb); lv_anim_start(&ay);
                lv_anim_init(&ah); lv_anim_set_var(&ah, g_notif_card);
                lv_anim_set_values(&ah, 0, HALF_NOTIF_H);
                lv_anim_set_duration(&ah, 220); lv_anim_set_path_cb(&ah, lv_anim_path_ease_out);
                lv_anim_set_exec_cb(&ah, anim_h_cb); lv_anim_start(&ah);
                lv_anim_init(&ao); lv_anim_set_var(&ao, g_notif_card);
                lv_anim_set_values(&ao, 0, LV_OPA_COVER);
                lv_anim_set_duration(&ao, 200); lv_anim_set_path_cb(&ao, lv_anim_path_ease_out);
                lv_anim_set_exec_cb(&ao, anim_opa_cb); lv_anim_start(&ao);
            } else if (animate) {
                lv_obj_set_style_opa(g_notif_card, LV_OPA_COVER, 0);
                lv_anim_t ay, ah;
                lv_anim_init(&ay); lv_anim_set_var(&ay, g_notif_card);
                lv_anim_set_values(&ay, lv_obj_get_y(g_notif_card), HALF_NOTIF_Y);
                lv_anim_set_duration(&ay, 220); lv_anim_set_path_cb(&ay, lv_anim_path_ease_out);
                lv_anim_set_exec_cb(&ay, anim_y_cb); lv_anim_start(&ay);
                lv_anim_init(&ah); lv_anim_set_var(&ah, g_notif_card);
                lv_anim_set_values(&ah, lv_obj_get_height(g_notif_card), HALF_NOTIF_H);
                lv_anim_set_duration(&ah, 220); lv_anim_set_path_cb(&ah, lv_anim_path_ease_out);
                lv_anim_set_exec_cb(&ah, anim_h_cb); lv_anim_start(&ah);
            } else {
                lv_obj_set_pos(g_notif_card, 12, HALF_NOTIF_Y);
                lv_obj_set_size(g_notif_card, PAGE_W, HALF_NOTIF_H);
                lv_obj_set_style_opa(g_notif_card, LV_OPA_COVER, 0);
            }
        } else if (g_mode == MODE_NOTIF_EXPANDED) {
            lv_obj_remove_flag(g_notif_card, LV_OBJ_FLAG_HIDDEN);
            lv_obj_set_style_opa(g_notif_card, LV_OPA_COVER, 0);
            if (g_notif_handle_bar) lv_obj_remove_flag(g_notif_handle_bar, LV_OBJ_FLAG_HIDDEN);
            if (g_notif_hdr) lv_obj_remove_flag(g_notif_hdr, LV_OBJ_FLAG_HIDDEN);
            if (g_notif_ic) lv_obj_set_pos(g_notif_ic, 196, 178);
            if (g_notif_empty) lv_obj_set_pos(g_notif_empty, 0, 222);
            if (animate) {
                lv_anim_t ay, ah;
                lv_anim_init(&ay); lv_anim_set_var(&ay, g_notif_card);
                lv_anim_set_values(&ay, lv_obj_get_y(g_notif_card), NOTIF_EXP_CARD_Y);
                lv_anim_set_duration(&ay, 220); lv_anim_set_path_cb(&ay, lv_anim_path_ease_out);
                lv_anim_set_exec_cb(&ay, anim_y_cb); lv_anim_start(&ay);
                lv_anim_init(&ah); lv_anim_set_var(&ah, g_notif_card);
                lv_anim_set_values(&ah, lv_obj_get_height(g_notif_card), NOTIF_EXP_CARD_H);
                lv_anim_set_duration(&ah, 220); lv_anim_set_path_cb(&ah, lv_anim_path_ease_out);
                lv_anim_set_exec_cb(&ah, anim_h_cb); lv_anim_start(&ah);
            } else {
                lv_obj_set_pos(g_notif_card, 12, NOTIF_EXP_CARD_Y);
                lv_obj_set_size(g_notif_card, PAGE_W, NOTIF_EXP_CARD_H);
            }
        } else if (g_mode == MODE_NOTIF_ONLY) {
            lv_obj_remove_flag(g_notif_card, LV_OBJ_FLAG_HIDDEN);
            lv_obj_set_style_opa(g_notif_card, LV_OPA_COVER, 0);
            lv_obj_set_pos(g_notif_card, 12, 78);
            lv_obj_set_size(g_notif_card, PAGE_W, 602);
            if (g_notif_handle_bar) lv_obj_add_flag(g_notif_handle_bar, LV_OBJ_FLAG_HIDDEN);
            if (g_notif_hdr) lv_obj_add_flag(g_notif_hdr, LV_OBJ_FLAG_HIDDEN);
            if (g_notif_ic) lv_obj_set_pos(g_notif_ic, 196, 236);
            if (g_notif_empty) lv_obj_set_pos(g_notif_empty, 0, 282);
        } else if (animate && g_mode == MODE_FULL &&
                   !lv_obj_has_flag(g_notif_card, LV_OBJ_FLAG_HIDDEN)) {
            int cy = lv_obj_get_y(g_notif_card);
            int ch = lv_obj_get_height(g_notif_card);
            lv_anim_t ay, ah, ao;
            lv_anim_init(&ay); lv_anim_set_var(&ay, g_notif_card);
            lv_anim_set_values(&ay, cy, HALF_NOTIF_Y + HALF_NOTIF_H);
            lv_anim_set_duration(&ay, 190); lv_anim_set_path_cb(&ay, lv_anim_path_ease_in);
            lv_anim_set_exec_cb(&ay, anim_y_cb); lv_anim_start(&ay);
            lv_anim_init(&ah); lv_anim_set_var(&ah, g_notif_card);
            lv_anim_set_values(&ah, ch, 0);
            lv_anim_set_duration(&ah, 190); lv_anim_set_path_cb(&ah, lv_anim_path_ease_in);
            lv_anim_set_exec_cb(&ah, anim_h_cb);
            lv_anim_set_completed_cb(&ah, notif_hide_anim_done);
            lv_anim_start(&ah);
            lv_anim_init(&ao); lv_anim_set_var(&ao, g_notif_card);
            lv_anim_set_values(&ao, LV_OPA_COVER, 0);
            lv_anim_set_duration(&ao, 150); lv_anim_set_path_cb(&ao, lv_anim_path_ease_in);
            lv_anim_set_exec_cb(&ao, anim_opa_cb); lv_anim_start(&ao);
        } else {
            lv_obj_add_flag(g_notif_card, LV_OBJ_FLAG_HIDDEN);
            lv_obj_set_style_opa(g_notif_card, LV_OPA_COVER, 0);
        }
    }
    if (g_notif_list) {
        if (g_mode == MODE_HALF) {
            lv_obj_set_pos(g_notif_list, 8, 52);
            lv_obj_set_size(g_notif_list, PAGE_W - 16, HALF_NOTIF_H - 60);
        } else if (g_mode == MODE_NOTIF_EXPANDED) {
            lv_obj_set_pos(g_notif_list, 8, 52);
            lv_obj_set_size(g_notif_list, PAGE_W - 16, NOTIF_EXP_CARD_H - 60);
        } else if (g_mode == MODE_NOTIF_ONLY) {
            lv_obj_set_pos(g_notif_list, 8, 10);
            lv_obj_set_size(g_notif_list, PAGE_W - 16, 582);
        }
    }
    sync_notifications_view();
    if (g_music_card && !lv_obj_has_flag(g_music_card, LV_OBJ_FLAG_HIDDEN))
        lv_obj_move_foreground(g_music_card);

    bool show_hid = (g_mode == MODE_EDIT);
    if (g_hid_div) { if (show_hid) lv_obj_remove_flag(g_hid_div, LV_OBJ_FLAG_HIDDEN); else lv_obj_add_flag(g_hid_div, LV_OBJ_FLAG_HIDDEN); }
    if (g_hid_hdr) { if (show_hid) lv_obj_remove_flag(g_hid_hdr, LV_OBJ_FLAG_HIDDEN); else lv_obj_add_flag(g_hid_hdr, LV_OBJ_FLAG_HIDDEN); }
    if (g_hid_cnt_lbl) { if (show_hid) lv_obj_remove_flag(g_hid_cnt_lbl, LV_OBJ_FLAG_HIDDEN); else lv_obj_add_flag(g_hid_cnt_lbl, LV_OBJ_FLAG_HIDDEN); }
    if (g_hid_scroll) {
        if (show_hid) {
            lv_obj_remove_flag(g_hid_scroll, LV_OBJ_FLAG_HIDDEN);
            lv_obj_set_style_border_color(g_hid_scroll, lv_color_hex(0xDDD6EA), 0);
            lv_obj_set_style_border_width(g_hid_scroll, 1, 0);
        } else {
            lv_obj_add_flag(g_hid_scroll, LV_OBJ_FLAG_HIDDEN);
        }
    }

    if (g_bright_wrap) {
        bool show_br = (g_mode == MODE_HALF || g_mode == MODE_FULL);
        lv_anim_delete(g_bright_wrap, anim_opa_cb);
        if (show_br) {
            lv_obj_remove_flag(g_bright_wrap, LV_OBJ_FLAG_HIDDEN);
            if (!g_bright_peeking) {
                int by = bright_slot_y_for_mode(g_mode);
                if (animate && g_mode == MODE_HALF && from_notif_exp) {
                    lv_anim_delete(g_bright_wrap, anim_x_cb);
                    lv_anim_delete(g_bright_wrap, anim_y_cb);
                    lv_obj_set_pos(g_bright_wrap, PANEL_X + 12, by - 18);
                    lv_obj_set_style_opa(g_bright_wrap, 0, 0);
                    lv_anim_t ay;
                    lv_anim_init(&ay);
                    lv_anim_set_var(&ay, g_bright_wrap);
                    lv_anim_set_values(&ay, by - 18, by);
                    lv_anim_set_delay(&ay, 110);
                    lv_anim_set_duration(&ay, 160);
                    lv_anim_set_path_cb(&ay, lv_anim_path_ease_out);
                    lv_anim_set_exec_cb(&ay, anim_y_cb);
                    lv_anim_start(&ay);
                    lv_anim_t ao;
                    lv_anim_init(&ao);
                    lv_anim_set_var(&ao, g_bright_wrap);
                    lv_anim_set_values(&ao, 0, LV_OPA_COVER);
                    lv_anim_set_delay(&ao, 110);
                    lv_anim_set_duration(&ao, 160);
                    lv_anim_set_path_cb(&ao, lv_anim_path_ease_out);
                    lv_anim_set_exec_cb(&ao, anim_opa_cb);
                    lv_anim_start(&ao);
                } else {
                    lv_obj_set_style_opa(g_bright_wrap, LV_OPA_COVER, 0);
                    anim_pos_to(g_bright_wrap, PANEL_X + 12, by, animate ? 220 : 0, lv_anim_path_ease_out);
                }
            }
            lv_obj_move_foreground(g_bright_wrap);
        } else {
            lv_obj_add_flag(g_bright_wrap, LV_OBJ_FLAG_HIDDEN);
            lv_obj_set_style_opa(g_bright_wrap, LV_OPA_COVER, 0);
        }
    }

    if (g_mode == MODE_HALF) g_page = 0;
    set_active_page(g_page, false);
    layout_active_tiles(animate && !from_notif_exp);
    layout_hidden_tiles(false);
    g_prev_mode = g_mode;
}

/* ----------------------------------------------------- music card */

static uint16_t * mc_crop_scale_rgb565(const uint16_t * src, int sw, int sh, int dw, int dh)
{
    if (!src || sw <= 0 || sh <= 0 || dw <= 0 || dh <= 0) return NULL;
    uint16_t * dst = (uint16_t *) malloc((size_t) dw * (size_t) dh * sizeof(uint16_t));
    if (!dst) return NULL;
    int cw = sw, ch = sh;
    if ((int64_t) sw * dh > (int64_t) dw * sh) {
        cw = (int) (((int64_t) sh * dw) / dh);
        if (cw < 1) cw = 1;
    } else {
        ch = (int) (((int64_t) sw * dh) / dw);
        if (ch < 1) ch = 1;
    }
    int cx = (sw - cw) / 2;
    int cy = (sh - ch) / 2;
    for (int y = 0; y < dh; y++) {
        int sy = cy + (int) (((int64_t) y * ch) / dh);
        if (sy >= sh) sy = sh - 1;
        const uint16_t * srow = src + (size_t) sy * (size_t) sw;
        uint16_t * drow = dst + (size_t) y * (size_t) dw;
        for (int x = 0; x < dw; x++) {
            int sx = cx + (int) (((int64_t) x * cw) / dw);
            if (sx >= sw) sx = sw - 1;
            drow[x] = srow[sx];
        }
    }
    return dst;
}

static uint16_t * mc_decode_cover(const char * img_path, const char * audio_path)
{
    uint16_t * px = NULL;
    int pw = 0, ph = 0;
    if (img_path && img_path[0]) {
        if (!shelf_image_decode_fit(img_path, 320, 320, &px, &pw, &ph)) {
            free(px); px = NULL;
        }
    }
    if (!px && audio_path && audio_path[0]) {
        if (!shelf_cover_pak_get_by_path(audio_path, 240, &px, &pw, &ph)) {
            free(px);
            px = NULL;
        }
    }
    if (!px) return NULL;
    if (pw == PAGE_W && ph == MUSIC_CARD_H) return px;
    uint16_t * exact = mc_crop_scale_rgb565(px, pw, ph, PAGE_W, MUSIC_CARD_H);
    free(px);
    return exact;
}

static void mc_free_cover(void)
{
    if (g_mc_cover_img) lv_image_set_src(g_mc_cover_img, NULL);
    lv_image_cache_drop(&g_mc_cover_dsc);
    free(g_mc_cover_px);
    g_mc_cover_px = NULL;
    memset(&g_mc_cover_dsc, 0, sizeof(g_mc_cover_dsc));
    g_mc_cover_key[0] = '\0';
}

static void refresh_music_card(const shelf_audio_state_t * mst, const shelf_bt_state_t * bt)
{
    if (!g_music_card || (g_mode != MODE_HALF && g_mode != MODE_FULL && g_mode != MODE_NOTIF_EXPANDED)) return;

    int src = 0;
    const char * badge = "本地音乐";
    const char * title = "未在播放";
    const char * artist = "轻触打开音乐";
    bool playing = false;
    uint64_t pos_ms = 0, dur_ms = 0;
    const char * img_path = "";
    const char * audio_path = "";
    char title_buf[192] = "";
    char artist_buf[192] = "";
    char img_buf[512] = "";

    if (shelf_media_is_active()) {
        shelf_media_state_t ms;
        shelf_media_get_state(&ms);
        if (ms.title[0]) {
            src = 1;
            badge = "在线音乐";
            snprintf(title_buf, sizeof(title_buf), "%s", ms.title);
            snprintf(artist_buf, sizeof(artist_buf), "%s", ms.artist[0] ? ms.artist : "第三方音乐");
            snprintf(img_buf, sizeof(img_buf), "%s", ms.cover_path);
            title = title_buf; artist = artist_buf; img_path = img_buf;
            playing = ms.playing;
            pos_ms = ms.position_ms; dur_ms = ms.duration_ms;
        }
    }
    if (src == 0 && bt && bt->dac_mode && bt->dac_receiving && !bt->dac_audio_suspended &&
        shelf_ui_bt_dac_show_np() && bt->dac_title[0]) {
        src = 2;
        badge = "蓝牙 DAC";
        snprintf(title_buf, sizeof(title_buf), "%s", bt->dac_title);
        snprintf(artist_buf, sizeof(artist_buf), "%s", bt->dac_artist[0] ? bt->dac_artist : "蓝牙音频");
        title = title_buf; artist = artist_buf;
        playing = (strcasecmp(bt->dac_status, "playing") == 0);
        pos_ms = bt->dac_position_ms; dur_ms = bt->dac_duration_ms;
    }
    if (src == 0) {
        shelf_dlna_state_t dl;
        shelf_dlna_get_state(&dl);
        if (dl.active && (dl.playing || dl.title[0])) {
            src = 3;
            badge = "DLNA";
            snprintf(title_buf, sizeof(title_buf), "%s", dl.title[0] ? dl.title : "DLNA 音频");
            snprintf(artist_buf, sizeof(artist_buf), "%s", dl.artist[0] ? dl.artist : "DLNA 投送");
            snprintf(img_buf, sizeof(img_buf), "%s", dl.cover_path);
            title = title_buf; artist = artist_buf; img_path = img_buf;
            playing = dl.playing && !dl.paused;
            pos_ms = dl.position_ms; dur_ms = dl.duration_ms;
        }
    }
    if (src == 0) {
        shelf_airplay_state_t ap;
        shelf_airplay_get_state(&ap);
        if (ap.active && (ap.streaming || ap.title[0])) {
            src = 4;
            badge = "AirPlay";
            snprintf(title_buf, sizeof(title_buf), "%s", ap.title[0] ? ap.title : "AirPlay 音频");
            snprintf(artist_buf, sizeof(artist_buf), "%s", ap.artist[0] ? ap.artist : "AirPlay 投送");
            snprintf(img_buf, sizeof(img_buf), "%s", ap.cover_path);
            title = title_buf; artist = artist_buf; img_path = img_buf;
            playing = ap.streaming;
            pos_ms = ap.position_ms; dur_ms = ap.duration_ms;
        }
    }
    if (src == 0 && mst && mst->track >= 0 && mst->total > 0) {
        if (mst->track != g_mc_cached_track || mst->total != g_mc_cached_total) {
            g_mc_cached_track = mst->track;
            g_mc_cached_total = mst->total;
            g_mc_cached_path[0] = '\0';
            g_mc_cached_artist[0] = '\0';
            if (mst->path[0]) snprintf(g_mc_cached_path, sizeof(g_mc_cached_path), "%s", mst->path);
            if (mst->artist[0]) snprintf(g_mc_cached_artist, sizeof(g_mc_cached_artist), "%s", mst->artist);
            if (!g_mc_cached_path[0] || !g_mc_cached_artist[0]) {
                shelf_audio_track_t tr;
                if (shelf_audio_read_track(mst->track, &tr)) {
                    if (!g_mc_cached_path[0])
                        snprintf(g_mc_cached_path, sizeof(g_mc_cached_path), "%s", tr.path);
                    if (!g_mc_cached_artist[0])
                        snprintf(g_mc_cached_artist, sizeof(g_mc_cached_artist), "%s",
                                 tr.artist[0] ? tr.artist : "本地音乐");
                }
            }
        }
        title = mst->title[0] ? mst->title : TR("未知曲目");
        artist = g_mc_cached_artist[0] ? g_mc_cached_artist : TR("本地音乐");
        audio_path = g_mc_cached_path;
        playing = (mst->state == SHELF_AUDIO_PLAYING);
        badge = playing ? TR("正在播放") : (mst->played ? TR("已暂停") : TR("上一次播放"));
        pos_ms = mst->position_ms; dur_ms = mst->duration_ms;
    }

    g_mc_source = src;
    if (g_mc_badge_lbl) lv_label_set_text(g_mc_badge_lbl, badge);
    if (g_mc_title) lv_label_set_text(g_mc_title, title);
    if (g_mc_artist) lv_label_set_text(g_mc_artist, artist);
    if (g_mc_play_icon)
        shelf_icon_set(g_mc_play_icon, playing ? "pause_fill" : "play_arrow_fill");
    if (g_mc_prog_fill) {
        int pw = 0;
        if (dur_ms > 0) {
            if (pos_ms > dur_ms) pos_ms = dur_ms;
            pw = (int) ((uint64_t) 296 * pos_ms / dur_ms);
        }
        lv_obj_set_width(g_mc_prog_fill, pw);
    }

    char key[600];
    snprintf(key, sizeof(key), "%d|%s|%s", src, img_path, audio_path);
    if (strcmp(key, g_mc_cover_key) != 0) {
        mc_free_cover();
        snprintf(g_mc_cover_key, sizeof(g_mc_cover_key), "%s", key);
        uint16_t * px = mc_decode_cover(img_path, audio_path);
        if (px && g_mc_cover_img) {
            g_mc_cover_px = px;
            memset(&g_mc_cover_dsc, 0, sizeof(g_mc_cover_dsc));
            g_mc_cover_dsc.header.magic = LV_IMAGE_HEADER_MAGIC;
            g_mc_cover_dsc.header.cf = LV_COLOR_FORMAT_RGB565;
            g_mc_cover_dsc.header.w = PAGE_W;
            g_mc_cover_dsc.header.h = MUSIC_CARD_H;
            g_mc_cover_dsc.header.stride = PAGE_W * 2;
            g_mc_cover_dsc.data_size = PAGE_W * MUSIC_CARD_H * 2;
            g_mc_cover_dsc.data = (const uint8_t *) px;
            lv_image_set_src(g_mc_cover_img, &g_mc_cover_dsc);
            lv_obj_remove_flag(g_mc_cover_img, LV_OBJ_FLAG_HIDDEN);
        } else {
            free(px);
            if (g_mc_cover_img) lv_obj_add_flag(g_mc_cover_img, LV_OBJ_FLAG_HIDDEN);
            /* Aurora fallback matching WPS: blue for BT DAC, deep emerald for local */
            uint32_t c1 = (src == 2) ? 0x1D3B6E : 0x13423C;
            uint32_t c2 = (src == 2) ? 0x0B152C : 0x0B1F22;
            lv_obj_set_style_bg_color(g_music_card, lv_color_hex(c1), 0);
            lv_obj_set_style_bg_grad_color(g_music_card, lv_color_hex(c2), 0);
        }
    }
}

static void mc_open_cb(lv_event_t * e)
{
    lv_event_stop_bubbling(e);
    if (g_mc_dragged || g_panel_gesture_fired) return;
    shelf_drawer_close();
    shelf_ui_open_wps_overlay();
}

static void mc_prev_cb(lv_event_t * e)
{
    lv_event_stop_bubbling(e);
    if (g_mc_source == 1) shelf_media_prev();
    else if (g_mc_source == 2) shelf_bt_dac_control(-1);
    else if (g_mc_source == 0) shelf_audio_command("prev");
}

static void mc_play_cb(lv_event_t * e)
{
    lv_event_stop_bubbling(e);
    if (g_mc_source == 1) shelf_media_toggle_pause();
    else if (g_mc_source == 2) shelf_bt_dac_control(0);
    else if (g_mc_source == 3) shelf_dlna_toggle_pause();
    else if (g_mc_source == 0) shelf_audio_command("toggle");
}

static void mc_next_cb(lv_event_t * e)
{
    lv_event_stop_bubbling(e);
    if (g_mc_source == 1) shelf_media_next();
    else if (g_mc_source == 2) shelf_bt_dac_control(1);
    else if (g_mc_source == 0) shelf_audio_command("next");
}

/* ----------------------------------------------------- state refresh */

static void refresh_states(void)
{
    uint32_t now = lv_tick_get();
    g_last_refresh = now;

    shelf_wifi_state_t wifi;
    shelf_wifi_get_state(&wifi);
    if (g_wifi_pending && !wifi.busy &&
        (wifi.enabled == g_wifi_pending_target || now - g_wifi_pending_ms > 3500))
        g_wifi_pending = false;
    bool wifi_busy = wifi.busy || g_wifi_pending;
    bool wifi_on = g_wifi_pending ? g_wifi_pending_target : wifi.enabled;

    shelf_bt_state_t bt;
    shelf_bt_get_state(&bt);
    if (g_bt_pending && !bt.busy &&
        (bt.enabled == g_bt_pending_target || now - g_bt_pending_ms > 3500))
        g_bt_pending = false;
    bool bt_busy = bt.busy || g_bt_pending;
    bool bt_on = g_bt_pending ? g_bt_pending_target : bt.enabled;

    shelf_audioc_state_t st;
    memset(&st, 0, sizeof(st));
    shelf_audioc_read_state(&st);

    shelf_audio_state_t mst;
    memset(&mst, 0, sizeof(mst));
    shelf_audio_read_state(&mst);

    shelf_mtp_state_t mtp;
    memset(&mtp, 0, sizeof(mtp));
    shelf_mtp_get_state(&mtp);

    shelf_adb_state_t adb;
    memset(&adb, 0, sizeof(adb));
    shelf_adb_get_state(&adb);

    bool on[TILE_COUNT];
    bool busy[TILE_COUNT];
    char state_text[TILE_COUNT][48];
    memset(on, 0, sizeof(on));
    memset(busy, 0, sizeof(busy));

    on[TILE_WIFI] = wifi_on;
    busy[TILE_WIFI] = wifi_busy;
    if (wifi_busy) snprintf(state_text[TILE_WIFI], sizeof(state_text[0]), "%s", TR("切换中…"));
    else if (wifi.associated && wifi.ssid[0]) snprintf(state_text[TILE_WIFI], sizeof(state_text[0]), "%s", wifi.ssid);
    else snprintf(state_text[TILE_WIFI], sizeof(state_text[0]), "%s", TR(wifi_on ? "已开启" : "已关闭"));

    on[TILE_BT] = bt_on;
    busy[TILE_BT] = bt_busy;
    if (bt_busy) snprintf(state_text[TILE_BT], sizeof(state_text[0]), "%s", TR("切换中…"));
    else if (bt.connected && bt.conn_name[0]) snprintf(state_text[TILE_BT], sizeof(state_text[0]), "%s", bt.conn_name);
    else snprintf(state_text[TILE_BT], sizeof(state_text[0]), "%s", TR(bt_on ? "已开启" : "已关闭"));

    on[TILE_BT_DAC] = bt.dac_mode;
    snprintf(state_text[TILE_BT_DAC], sizeof(state_text[0]), "%s",
             TR(bt.dac_mode ? (bt.dac_receiving ? "接收中" : "已开启") : "已关闭"));

    bool tone_on = st.tone_mode == SHELF_TONE_PEQ ? st.peq_enabled :
                   st.tone_mode == SHELF_TONE_MSEB ? st.mseb_enabled : st.eq_enabled;
    on[TILE_EQ] = tone_on;
    snprintf(state_text[TILE_EQ], sizeof(state_text[0]), "%s", TR(tone_on ? "已开启" : "已关闭"));

    bool rg_track = strcmp(mst.rgain, "track") == 0;
    bool rg_album = strcmp(mst.rgain, "album") == 0;
    on[TILE_RGAIN] = rg_track || rg_album;
    snprintf(state_text[TILE_RGAIN], sizeof(state_text[0]), "%s",
             TR(rg_track ? "单曲增益" : (rg_album ? "专辑增益" : "已关闭")));

    on[TILE_BASS] = st.bass_enabled;
    if (st.bass_enabled) snprintf(state_text[TILE_BASS], sizeof(state_text[0]), "%d%%", st.bass_level);
    else snprintf(state_text[TILE_BASS], sizeof(state_text[0]), "%s", TR("已关闭"));

    on[TILE_CROSSFEED] = st.crossfeed_enabled;
    if (st.crossfeed_enabled) snprintf(state_text[TILE_CROSSFEED], sizeof(state_text[0]), "%d%%", st.crossfeed);
    else snprintf(state_text[TILE_CROSSFEED], sizeof(state_text[0]), "%s", TR("已关闭"));

    on[TILE_HAAS] = st.haas_enabled;
    if (st.haas_enabled) snprintf(state_text[TILE_HAAS], sizeof(state_text[0]), "%d%%", st.haas_level);
    else snprintf(state_text[TILE_HAAS], sizeof(state_text[0]), "%s", TR("已关闭"));

    on[TILE_KEEP_ON] = shelf_power_keep_on_get();
    snprintf(state_text[TILE_KEEP_ON], sizeof(state_text[0]), "%s", TR(on[TILE_KEEP_ON] ? "已开启" : "自动熄屏"));

    on[TILE_DLNA] = shelf_dlna_is_active();
    snprintf(state_text[TILE_DLNA], sizeof(state_text[0]), "%s",
             TR(on[TILE_DLNA] ? (shelf_dlna_is_ready() ? "已就绪" : "等待网络") : "已关闭"));

    on[TILE_AIRPLAY] = shelf_airplay_is_active();
    snprintf(state_text[TILE_AIRPLAY], sizeof(state_text[0]), "%s",
             TR(on[TILE_AIRPLAY] ? (shelf_airplay_is_ready() ? "已就绪" : "启动中") : "已关闭"));

    on[TILE_SCREENSHOT] = false;
    snprintf(state_text[TILE_SCREENSHOT], sizeof(state_text[0]), "%s", TR("轻触保存"));

    on[TILE_USB_DAC] = mtp.dac;
    busy[TILE_USB_DAC] = mtp.busy;
    snprintf(state_text[TILE_USB_DAC], sizeof(state_text[0]), "%s",
             TR(mtp.busy ? "切换中…" : (on[TILE_USB_DAC] ? "已开启" : "已关闭")));

    on[TILE_MTP] = mtp.mtp;
    busy[TILE_MTP] = mtp.busy;
    snprintf(state_text[TILE_MTP], sizeof(state_text[0]), "%s",
             TR(mtp.busy ? "切换中…" : (on[TILE_MTP] ? "已开启" : "已关闭")));

    on[TILE_DARK_MODE] = shelf_ui_dark_mode();
    snprintf(state_text[TILE_DARK_MODE], sizeof(state_text[0]), "%s",
             TR(on[TILE_DARK_MODE] ? "已开启" : "已关闭"));

    on[TILE_ADB] = adb.enabled || adb.active;
    busy[TILE_ADB] = adb.busy;
    snprintf(state_text[TILE_ADB], sizeof(state_text[0]), "%s",
             TR(adb.busy ? "切换中…" : (on[TILE_ADB] ? "已开启" : "已关闭")));

    for (int s = 0; s < SHELF_EXT_TILE_MAX; s++) {
        int id = BUILTIN_TILE_COUNT + s;
        const shelf_ext_tile_t * et = shelf_ext_tile_get_slot(s);
        if (!et) {
            on[id] = false;
            busy[id] = false;
            state_text[id][0] = '\0';
            continue;
        }
        on[id] = et->active;
        busy[id] = false;
        if (et->state_text[0])
            snprintf(state_text[id], sizeof(state_text[0]), "%s", et->state_text);
        else
            snprintf(state_text[id], sizeof(state_text[0]), "%s",
                     TR(et->active ? "已开启" : "已关闭"));
    }

    bool dark = shelf_ui_dark_mode();
    bool editing = (g_mode == MODE_EDIT);
    for (int i = 0; i < TILE_COUNT; i++) {
        drawer_tile_t * t = &g_tiles[i];
        if (!t->box) continue;
        const shelf_ext_tile_t * et = (i >= BUILTIN_TILE_COUNT)
            ? shelf_ext_tile_get_slot(i - BUILTIN_TILE_COUNT) : NULL;
        if (i >= BUILTIN_TILE_COUNT && !et) {
            lv_obj_add_flag(t->box, LV_OBJ_FLAG_HIDDEN);
            continue;
        }
        bool is_hidden = (find_hidden_slot(i) >= 0);
        bool dragged = g_tile_dragging && g_tile_press_id == i;
        uint32_t act_col = (et && et->accent_color) ? et->accent_color : LIGHT_PRIMARY;
        uint32_t bg = (editing && is_hidden) ? (dark ? 0x221F2B : 0xEFEAF6) :
                      busy[i] ? (dark ? 0x342F40 : 0xD2CCD9) :
                      on[i] ? act_col : (dark ? 0x2B2736 : 0xE6E0F0);
        uint32_t fg = (editing && is_hidden) ? LIGHT_INK :
                      on[i] && !busy[i] ? 0xFFFFFF :
                      busy[i] ? (dark ? 0xAAA3B8 : 0x5B5566) : LIGHT_INK;
        uint32_t sub = (editing && is_hidden) ? LIGHT_MUTED :
                       on[i] && !busy[i] ? (dark ? 0xEFE8FF : 0xE8DEF8) :
                       busy[i] ? LIGHT_MUTED : LIGHT_MUTED;
        uint32_t ibg = (editing && is_hidden) ? (dark ? 0x302B3D : 0xE1D9EE) :
                       on[i] && !busy[i] ? (et ? 0xFFFFFF : (dark ? 0x765CB8 : 0x7D67B8)) : (dark ? 0x3A3449 : 0xD7D0E4);

        lv_obj_set_style_bg_color(t->box, lv_color_hex(bg), 0);
        lv_obj_set_style_bg_opa(t->box, LV_OPA_COVER, 0);
        lv_obj_set_style_border_width(t->box, dragged ? 2 : (editing ? 1 : 0), 0);
        lv_obj_set_style_border_color(t->box, lv_color_hex(dragged ? LIGHT_PRIMARY : LIGHT_BORDER), 0);
        lv_obj_set_style_border_opa(t->box, dragged ? LV_OPA_COVER : 130, 0);
        lv_obj_set_style_shadow_width(t->box, dragged ? 20 : 0, 0);
        lv_obj_set_style_shadow_color(t->box, lv_color_hex(0x0D0A14), 0);
        lv_obj_set_style_shadow_opa(t->box, dragged ? 70 : 0, 0);

        lv_obj_set_style_bg_color(t->icon_bg, lv_color_hex(ibg), 0);
        lv_obj_set_style_bg_opa(t->icon_bg, (et && on[i] && !(editing && is_hidden)) ? 54 : LV_OPA_COVER, 0);
        if (et && et->icon[0]) shelf_icon_set(t->icon, et->icon);
        lv_obj_set_style_image_recolor(t->icon, lv_color_hex(fg), 0);
        lv_obj_set_style_image_recolor_opa(t->icon, LV_OPA_COVER, 0);
        lv_obj_set_style_text_color(t->title, lv_color_hex(fg), 0);
        lv_label_set_text(t->title, et ? et->title : TR(tile_titles[i]));
        lv_obj_set_style_text_color(t->state, lv_color_hex(sub), 0);
        lv_label_set_text(t->state, state_text[i]);
        spinner_set_active(t->spinner, !editing && busy[i]);

        if (t->badge && t->badge_lbl) {
            if (editing && !dragged) {
                lv_obj_remove_flag(t->badge, LV_OBJ_FLAG_HIDDEN);
                if (is_hidden) {
                    lv_obj_set_style_bg_color(t->badge, lv_color_hex(LIGHT_PRIMARY), 0);
                    lv_obj_set_style_bg_opa(t->badge, LV_OPA_COVER, 0);
                    lv_obj_set_style_text_color(t->badge_lbl, lv_color_white(), 0);
                    lv_label_set_text(t->badge_lbl, "+");
                } else {
                    bool can_rm = g_active_count > MIN_ACTIVE_TILES;
                    lv_obj_set_style_bg_color(t->badge, lv_color_hex(on[i] ? 0xFFFFFF : (dark ? 0x453E56 : 0xD2C8E2)), 0);
                    lv_obj_set_style_bg_opa(t->badge, can_rm ? (on[i] ? 64 : 220) : 70, 0);
                    lv_obj_set_style_text_color(t->badge_lbl,
                        lv_color_hex(on[i] ? 0xFFFFFF : LIGHT_INK), 0);
                    lv_label_set_text(t->badge_lbl, "-");
                }
            } else {
                lv_obj_add_flag(t->badge, LV_OBJ_FLAG_HIDDEN);
            }
        }
    }

    g_syncing = true;
    if (g_bright_slider) {
        int bright = shelf_power_brightness_get();
        if (!lv_obj_has_state(g_bright_slider, LV_STATE_PRESSED))
            lv_slider_set_value(g_bright_slider, bright, LV_ANIM_OFF);
        if (g_bright_value) {
            char buf[16];
            snprintf(buf, sizeof(buf), "%d%%", bright);
            lv_label_set_text(g_bright_value, buf);
            lv_obj_set_style_text_color(g_bright_value,
                                        lv_color_hex(bright >= 86 ? 0xFFFFFF : LIGHT_INK), 0);
        }
        if (g_bright_icon)
            lv_obj_set_style_image_recolor(g_bright_icon,
                                           lv_color_hex(bright >= 14 ? 0xFFFFFF : LIGHT_INK), 0);
        if (g_bright_title)
            lv_obj_set_style_text_color(g_bright_title,
                                        lv_color_hex(bright >= 24 ? 0xFFFFFF : LIGHT_INK), 0);
    }
    g_syncing = false;
    refresh_music_card(&mst, &bt);
}

/* ----------------------------------------------------- brightness peek */

static void set_bright_peek(bool peek)
{
    if (g_bright_peeking == peek) return;
    g_bright_peeking = peek;
    if (peek) {
        /* Keep brightness slider RIGHT IN PLACE (mid-upper in Half, bottom in Full)
         * so it never jumps away from under the user's finger! */
        if (g_bg_img) lv_obj_add_flag(g_bg_img, LV_OBJ_FLAG_HIDDEN);
        if (g_scrim) lv_obj_add_flag(g_scrim, LV_OBJ_FLAG_HIDDEN);
        if (g_panel) lv_obj_add_flag(g_panel, LV_OBJ_FLAG_HIDDEN);
        if (g_bright_wrap) {
            lv_obj_set_style_shadow_width(g_bright_wrap, 24, 0);
            lv_obj_set_style_shadow_color(g_bright_wrap, lv_color_black(), 0);
            lv_obj_set_style_shadow_opa(g_bright_wrap, 74, 0);
            lv_obj_set_style_shadow_ofs_y(g_bright_wrap, 4, 0);
            lv_obj_move_foreground(g_bright_wrap);
        }
    } else {
        if (g_bg_img && g_blur_pixels) {
            lv_obj_remove_flag(g_bg_img, LV_OBJ_FLAG_HIDDEN);
            if (g_scrim) lv_obj_add_flag(g_scrim, LV_OBJ_FLAG_HIDDEN);
        } else if (g_scrim) {
            lv_obj_remove_flag(g_scrim, LV_OBJ_FLAG_HIDDEN);
        }
        if (g_panel) lv_obj_remove_flag(g_panel, LV_OBJ_FLAG_HIDDEN);
        if (g_bright_wrap) {
            lv_obj_set_style_shadow_width(g_bright_wrap, 0, 0);
            lv_obj_set_style_shadow_opa(g_bright_wrap, 0, 0);
            lv_obj_set_pos(g_bright_wrap, PANEL_X + 12, bright_slot_y_for_mode(g_mode));
            lv_obj_move_foreground(g_bright_wrap);
        }
    }
}

static void bright_apply_value(int v)
{
    if (v < 5) v = 5;
    if (v > 100) v = 100;
    shelf_power_brightness_set(v);
    if (g_bright_value) {
        char buf[16];
        snprintf(buf, sizeof(buf), "%d%%", v);
        lv_label_set_text(g_bright_value, buf);
        lv_obj_set_style_text_color(g_bright_value,
                                    lv_color_hex(v >= 86 ? 0xFFFFFF : LIGHT_INK), 0);
    }
    if (g_bright_icon)
        lv_obj_set_style_image_recolor(g_bright_icon,
                                       lv_color_hex(v >= 14 ? 0xFFFFFF : LIGHT_INK), 0);
    if (g_bright_title)
        lv_obj_set_style_text_color(g_bright_title,
                                    lv_color_hex(v >= 24 ? 0xFFFFFF : LIGHT_INK), 0);
}

static void bright_event_cb(lv_event_t * e)
{
    lv_event_code_t code = lv_event_get_code(e);
    if (!g_bright_slider) return;

    if (code == LV_EVENT_PRESSED) {
        lv_indev_t * indev = lv_event_get_indev(e);
        if (indev) {
            lv_point_t p;
            lv_indev_get_point(indev, &p);
            g_br_press_x0 = p.x;
            g_br_press_y0 = p.y;
        }
        g_br_drag_mode = 0;
        g_br_saved_val = shelf_power_brightness_get();
        g_br_pending_val = (int) lv_slider_get_value(g_bright_slider);
        g_br_press_ms = lv_tick_get();

        if (g_block_expand_until_release && lv_tick_elaps(g_open_tick) < 650) {
            g_br_blocked = true;
            g_syncing = true;
            lv_slider_set_value(g_bright_slider, g_br_saved_val, LV_ANIM_OFF);
            g_syncing = false;
            return;
        }
        g_br_blocked = false;
        /* Hold slider visually at current brightness until horizontal drag or tap release
         * so vertical swipes over the bar never accidentally jump brightness. */
        g_syncing = true;
        lv_slider_set_value(g_bright_slider, g_br_saved_val, LV_ANIM_OFF);
        g_syncing = false;
        return;
    }

    if (code == LV_EVENT_PRESSING) {
        if (g_br_blocked) return;
        lv_indev_t * indev = lv_event_get_indev(e);
        if (!indev) return;
        lv_point_t p;
        lv_indev_get_point(indev, &p);
        int dx = p.x - g_br_press_x0;
        int dy = p.y - g_br_press_y0;
        if (g_br_drag_mode == 0) {
            if (g_mode == MODE_HALF && dy >= 24 && dy > abs(dx) * 3 / 2) {
                g_br_drag_mode = 2; /* Pull down from brightness -> expand full */
                g_syncing = true;
                lv_slider_set_value(g_bright_slider, g_br_saved_val, LV_ANIM_OFF);
                g_syncing = false;
                g_mode = MODE_FULL;
                apply_mode_layout(true);
                refresh_states();
                return;
            }
            if (dy <= -32 && -dy > abs(dx) * 3 / 2) {
                g_br_drag_mode = 2; /* Swipe up from brightness -> collapse/close */
                g_syncing = true;
                lv_slider_set_value(g_bright_slider, g_br_saved_val, LV_ANIM_OFF);
                g_syncing = false;
                if (g_mode == MODE_FULL && shelf_ui_cc_style() == SHELF_CC_STYLE_MERGED) {
                    g_mode = MODE_HALF;
                    apply_mode_layout(true);
                    refresh_states();
                } else {
                    shelf_drawer_close();
                }
                return;
            }
            if (abs(dx) >= 8 || lv_tick_elaps(g_br_press_ms) >= 140) {
                g_br_drag_mode = 1;
                set_bright_peek(true);
                g_syncing = true;
                lv_slider_set_value(g_bright_slider, g_br_pending_val, LV_ANIM_OFF);
                g_syncing = false;
                bright_apply_value(g_br_pending_val);
            }
        }
        return;
    }

    if (code == LV_EVENT_VALUE_CHANGED) {
        if (g_syncing) return;
        if (g_br_blocked || g_br_drag_mode == 2 ||
            (g_block_expand_until_release && lv_tick_elaps(g_open_tick) < 650)) {
            g_br_blocked = true;
            g_syncing = true;
            lv_slider_set_value(g_bright_slider, g_br_saved_val, LV_ANIM_OFF);
            g_syncing = false;
            return;
        }
        int v = (int) lv_slider_get_value(g_bright_slider);
        g_br_pending_val = v;
        if (g_br_drag_mode == 0) {
            /* Keep current value until horizontal drag is confirmed or tap is released. */
            g_syncing = true;
            lv_slider_set_value(g_bright_slider, g_br_saved_val, LV_ANIM_OFF);
            g_syncing = false;
            return;
        }
        bright_apply_value(v);
        return;
    }

    if (code == LV_EVENT_RELEASED || code == LV_EVENT_PRESS_LOST) {
        bool was_blocked = g_br_blocked;
        int prev_mode = g_br_drag_mode;
        g_br_blocked = false;
        g_br_drag_mode = 0;
        g_block_expand_until_release = false;

        if (!was_blocked && prev_mode == 0 && code == LV_EVENT_RELEASED) {
            lv_indev_t * indev = lv_event_get_indev(e);
            int dy = 0;
            if (indev) {
                lv_point_t p;
                lv_indev_get_point(indev, &p);
                dy = p.y - g_br_press_y0;
            }
            if (abs(dy) < 16 && g_br_pending_val != g_br_saved_val) {
                g_syncing = true;
                lv_slider_set_value(g_bright_slider, g_br_pending_val, LV_ANIM_OFF);
                g_syncing = false;
                bright_apply_value(g_br_pending_val);
            }
        }
        if (g_bright_peeking) set_bright_peek(false);
        refresh_states();
    }
}

/* ----------------------------------------------------- edit drag & squeeze */

static void move_tile_to_hidden(int id)
{
    if (g_active_count <= MIN_ACTIVE_TILES) return;
    int slot = find_active_slot(id);
    if (slot < 0) return;
    for (int i = slot; i + 1 < g_active_count; i++)
        g_active_ids[i] = g_active_ids[i + 1];
    g_active_count--;
    rebuild_hidden_from_active();
    shelf_ui_set_drawer_active(g_active_ids, g_active_count);
    int pages = active_page_count();
    if (g_page >= pages) g_page = pages - 1;
    set_active_page(g_page, true);
    layout_active_tiles(true);
    layout_hidden_tiles(true);
    refresh_states();
}

static void move_tile_to_active(int id, int insert_slot)
{
    if (find_active_slot(id) >= 0 || g_active_count >= TILE_COUNT) return;
    if (insert_slot < 0 || insert_slot > g_active_count) insert_slot = g_active_count;
    for (int i = g_active_count; i > insert_slot; i--)
        g_active_ids[i] = g_active_ids[i - 1];
    g_active_ids[insert_slot] = id;
    g_active_count++;
    rebuild_hidden_from_active();
    shelf_ui_set_drawer_active(g_active_ids, g_active_count);
    int target_page = insert_slot / TILES_PER_PAGE;
    set_active_page(target_page, true);
    layout_active_tiles(true);
    layout_hidden_tiles(true);
    refresh_states();
}

static void shift_active_slot(int from_slot, int to_slot)
{
    if (from_slot == to_slot || from_slot < 0 || to_slot < 0 ||
        from_slot >= g_active_count || to_slot >= g_active_count)
        return;
    int id = g_active_ids[from_slot];
    if (from_slot < to_slot) {
        for (int i = from_slot; i < to_slot; i++) g_active_ids[i] = g_active_ids[i + 1];
    } else {
        for (int i = from_slot; i > to_slot; i--) g_active_ids[i] = g_active_ids[i - 1];
    }
    g_active_ids[to_slot] = id;
}

static void badge_click_cb(lv_event_t * e)
{
    lv_event_stop_bubbling(e);
    if (g_mode != MODE_EDIT || g_tile_dragging) return;
    int id = (int) (intptr_t) lv_event_get_user_data(e);
    g_skip_next_click = true;
    if (find_hidden_slot(id) >= 0) {
        move_tile_to_active(id, g_active_count);
    } else if (g_active_count > MIN_ACTIVE_TILES) {
        move_tile_to_hidden(id);
    }
}

static void finish_edit_drag(void)
{
    if (!g_tile_dragging || g_tile_press_id < 0) return;
    int id = g_tile_press_id;
    bool drop_hidden = g_tile_drag_over_hidden && g_active_count > MIN_ACTIVE_TILES;
    g_tile_dragging = false;
    g_tile_press_id = -1;
    g_tile_drag_slot = -1;
    g_tile_drag_over_hidden = false;
    g_edge_dir = 0;

    if (g_hid_scroll) {
        lv_obj_set_style_border_color(g_hid_scroll, lv_color_hex(0xDDD6EA), 0);
        lv_obj_set_style_border_width(g_hid_scroll, 1, 0);
    }
    if (drop_hidden) {
        move_tile_to_hidden(id);
        return;
    }
    /* Re-attach to track and snap elastically to target slot. */
    drawer_tile_t * t = &g_tiles[id];
    int slot = find_active_slot(id);
    if (t->box && slot >= 0 && g_tile_track) {
        int cur_px = (int) lv_obj_get_x(t->box);
        int cur_py = (int) lv_obj_get_y(t->box);
        int track_x = cur_px - 12 - (int) lv_obj_get_x(g_tile_track);
        int track_y = cur_py - EDIT_CLIP_Y;
        lv_obj_set_parent(t->box, g_tile_track);
        lv_obj_set_pos(t->box, track_x, track_y);
    }
    shelf_ui_set_drawer_active(g_active_ids, g_active_count);
    layout_active_tiles(true);
    layout_hidden_tiles(true);
    refresh_states();
}

/* ----------------------------------------------------- tile actions */

static void tile_long_press_cb(lv_event_t * e)
{
    lv_event_stop_bubbling(e);
    if (g_mode == MODE_EDIT) return;
    int id = (int) (intptr_t) lv_event_get_user_data(e);
    if (id < 0 || id >= TILE_COUNT) return;
    g_skip_next_click = true;
    if (id >= BUILTIN_TILE_COUNT) {
        const shelf_ext_tile_t * et = shelf_ext_tile_get_slot(id - BUILTIN_TILE_COUNT);
        if (et && et->app_id[0]) {
            shelf_drawer_close();
            shelf_ui_switch_app(et->app_id);
        }
        return;
    }
    const char * key = tile_settings_keys[id];
    shelf_drawer_close();
    if (key && key[0] && strcmp(key, "root") != 0)
        shelf_settings_open_page(key);
    shelf_ui_switch_app("settings");
}

static void tile_clicked_cb(lv_event_t * e)
{
    lv_event_stop_bubbling(e);
    if (g_skip_next_click) {
        g_skip_next_click = false;
        return;
    }
    int id = (int) (intptr_t) lv_event_get_user_data(e);
    if (id < 0 || id >= TILE_COUNT) return;

    if (g_mode == MODE_EDIT) {
        if (find_hidden_slot(id) >= 0) move_tile_to_active(id, g_active_count);
        return;
    }

    if (id >= BUILTIN_TILE_COUNT) {
        bool open_app = false;
        char app_id[33] = "";
        shelf_ext_tile_trigger(id - BUILTIN_TILE_COUNT, &open_app, app_id, sizeof(app_id));
        refresh_states();
        if (open_app && app_id[0]) {
            shelf_drawer_close();
            shelf_ui_switch_app(app_id);
        }
        return;
    }

    if (id == TILE_WIFI) {
        shelf_wifi_state_t wst;
        shelf_wifi_get_state(&wst);
        if (!wst.busy && !g_wifi_pending) {
            g_wifi_pending = true;
            g_wifi_pending_target = !wst.enabled;
            g_wifi_pending_ms = lv_tick_get();
            shelf_wifi_set_enabled(g_wifi_pending_target);
        }
        refresh_states();
        return;
    }
    if (id == TILE_BT) {
        shelf_bt_state_t bst;
        shelf_bt_get_state(&bst);
        if (!bst.busy && !g_bt_pending) {
            g_bt_pending = true;
            g_bt_pending_target = !bst.enabled;
            g_bt_pending_ms = lv_tick_get();
            shelf_bt_set_enabled(g_bt_pending_target);
        }
        refresh_states();
        return;
    }
    if (id == TILE_BT_DAC) {
        shelf_bt_state_t bst;
        shelf_bt_get_state(&bst);
        bool next = !bst.dac_mode;
        shelf_ui_set_bt_dac_pref(next);
        shelf_bt_set_dac_mode(next);
        refresh_states();
        return;
    }
    if (id == TILE_RGAIN) {
        shelf_audio_state_t mst;
        memset(&mst, 0, sizeof(mst));
        shelf_audio_read_state(&mst);
        const char * next = (strcmp(mst.rgain, "track") == 0) ? "album" :
                            (strcmp(mst.rgain, "album") == 0) ? "off" : "track";
        shelf_audio_command("set_rgain %s", next);
        refresh_states();
        return;
    }
    if (id == TILE_KEEP_ON) {
        shelf_power_keep_on_set(!shelf_power_keep_on_get());
        refresh_states();
        return;
    }
    if (id == TILE_DLNA) {
        if (shelf_dlna_is_active()) {
            shelf_dlna_stop();
        } else {
            if (shelf_airplay_is_active()) shelf_airplay_stop();
            shelf_dlna_start();
        }
        shelf_receivers_save();
        refresh_states();
        return;
    }
    if (id == TILE_AIRPLAY) {
        if (shelf_airplay_is_active()) {
            shelf_airplay_stop();
        } else {
            if (shelf_dlna_is_active()) shelf_dlna_stop();
            shelf_airplay_start("HiBy R1");
        }
        shelf_receivers_save();
        refresh_states();
        return;
    }
    if (id == TILE_SCREENSHOT) {
        shelf_drawer_close();
        shelf_ui_request_screenshot();
        return;
    }
    if (id == TILE_USB_DAC) {
        shelf_mtp_state_t mtp;
        shelf_mtp_get_state(&mtp);
        if (!mtp.busy) shelf_mtp_set_dac(!mtp.dac);
        refresh_states();
        return;
    }
    if (id == TILE_MTP) {
        shelf_mtp_state_t mtp;
        shelf_mtp_get_state(&mtp);
        if (!mtp.busy) shelf_mtp_set_mtp(!mtp.mtp);
        refresh_states();
        return;
    }
    if (id == TILE_DARK_MODE) {
        shelf_ui_set_dark_mode(!shelf_ui_dark_mode());
        shelf_ui_apply_theme();
        return;
    }
    if (id == TILE_ADB) {
        shelf_adb_state_t adb;
        shelf_adb_get_state(&adb);
        if (!adb.busy) shelf_adb_set_enabled(!adb.enabled);
        refresh_states();
        return;
    }

    shelf_audioc_state_t st;
    memset(&st, 0, sizeof(st));
    shelf_audioc_read_state(&st);
    switch (id) {
    case TILE_EQ:
        if (st.tone_mode == SHELF_TONE_PEQ)
            shelf_audioc_command("peq %s", st.peq_enabled ? "off" : "on");
        else if (st.tone_mode == SHELF_TONE_MSEB)
            shelf_audioc_command("mseb %s", st.mseb_enabled ? "off" : "on");
        else
            shelf_audioc_command("eq %s", st.eq_enabled ? "off" : "on");
        break;
    case TILE_BASS:
        shelf_audioc_command("bass %s", st.bass_enabled ? "off" : "on");
        break;
    case TILE_CROSSFEED:
        shelf_audioc_command("crossfeed %s", st.crossfeed_enabled ? "off" : "on");
        break;
    case TILE_HAAS:
        shelf_audioc_command("haas %s", st.haas_enabled ? "off" : "on");
        break;
    default:
        break;
    }
    refresh_states();
}

static void tile_touch_cb(lv_event_t * e)
{
    lv_event_code_t code = lv_event_get_code(e);
    int id = (int) (intptr_t) lv_event_get_user_data(e);
    lv_indev_t * indev = lv_event_get_indev(e);
    if (!indev) return;
    lv_point_t p;
    lv_indev_get_point(indev, &p);

    if (code == LV_EVENT_PRESSED) {
        g_tile_press_id = id;
        g_tile_press_x0 = p.x;
        g_tile_press_y0 = p.y;
        g_tile_dragging = false;
        g_tile_drag_from_hidden = (find_hidden_slot(id) >= 0);
        g_tile_drag_slot = find_active_slot(id);
        g_tile_drag_over_hidden = false;
        if (g_block_expand_until_release && lv_tick_elaps(g_open_tick) < 550) {
            g_panel_gesture_fired = true;
            g_skip_next_click = true;
        } else {
            g_block_expand_until_release = false;
            g_panel_gesture_fired = false;
        }
        g_panel_swiping_page = false;
        g_edge_dir = 0;
        return;
    }

    if (code == LV_EVENT_PRESSING) {
        int dx = p.x - g_tile_press_x0;
        int dy = p.y - g_tile_press_y0;

        /* Non-edit mode: vertical pull expand/collapse & horizontal page swipe */
        if (g_mode != MODE_EDIT) {
            if (!g_panel_gesture_fired) {
                if (g_mode == MODE_HALF && dy >= 32 && dy > abs(dx) * 3 / 2) {
                    g_panel_gesture_fired = true;
                    g_skip_next_click = true;
                    g_mode = MODE_FULL;
                    apply_mode_layout(true);
                    refresh_states();
                } else if (dy <= -42 && -dy > abs(dx) * 3 / 2) {
                    g_panel_gesture_fired = true;
                    g_skip_next_click = true;
                    if (g_mode == MODE_FULL && shelf_ui_cc_style() == SHELF_CC_STYLE_MERGED) {
                        g_mode = MODE_HALF;
                        apply_mode_layout(true);
                        refresh_states();
                    } else {
                        shelf_drawer_close();
                    }
                } else if (g_mode == MODE_FULL && active_page_count() > 1 &&
                           abs(dx) >= 34 && abs(dx) > abs(dy) * 3 / 2) {
                    g_panel_gesture_fired = true;
                    g_skip_next_click = true;
                    set_active_page(g_page + (dx < 0 ? 1 : -1), true);
                }
            }
            return;
        }

        /* Edit mode: lift & elastic squeeze drag! */
        if (!g_tile_dragging) {
            if (abs(dx) + abs(dy) < 12) return;
            /* If pressed on a hidden tile and swiping down/scrolling inside hidden pool,
             * only lift if dragging upward toward active grid. */
            if (g_tile_drag_from_hidden) {
                if (dy > -16) return;
                /* Insert at end of active list first so live squeeze works! */
                int ins = g_active_count;
                if (ins < TILE_COUNT) {
                    g_active_ids[ins] = id;
                    g_active_count++;
                    rebuild_hidden_from_active();
                    g_tile_drag_slot = ins;
                    g_tile_drag_from_hidden = false;
                }
            }
            if (g_tile_drag_slot < 0) return;
            g_tile_dragging = true;
            g_skip_next_click = true;
            drawer_tile_t * t = &g_tiles[id];
            if (t->box && g_panel) {
                lv_obj_set_parent(t->box, g_panel);
                lv_obj_move_foreground(t->box);
                tile_resize_contents(t, EDIT_TILE_H);
            }
            refresh_states();
        }

        drawer_tile_t * t = &g_tiles[id];
        if (!t->box) return;
        int px = p.x - PANEL_X - TILE_W / 2;
        int py = p.y - PANEL_EDIT_Y - EDIT_TILE_H / 2;
        if (px < -10) px = -10;
        if (px > PANEL_W - TILE_W + 10) px = PANEL_W - TILE_W + 10;
        if (py < 48) py = 48;
        if (py > PANEL_EDIT_H - EDIT_TILE_H - 6) py = PANEL_EDIT_H - EDIT_TILE_H - 6;
        lv_obj_set_pos(t->box, px, py);

        /* Cross-page edge hold */
        int pages = active_page_count();
        int want_edge = 0;
        if (pages > 1 && py < EDIT_HID_Y - 24) {
            if (p.x < 44 && g_page > 0) want_edge = -1;
            else if (p.x > SHELF_W - 44 && g_page + 1 < pages) want_edge = 1;
        }
        if (want_edge != g_edge_dir) {
            g_edge_dir = want_edge;
            g_edge_since = lv_tick_get();
        } else if (want_edge != 0 && lv_tick_elaps(g_edge_since) >= 480) {
            g_edge_since = lv_tick_get() + 300; /* throttle consecutive flips */
            set_active_page(g_page + want_edge, true);
        }

        /* Over hidden pool drop zone? */
        bool over_hid = (p.y - PANEL_EDIT_Y) >= (EDIT_HID_Y - 12) && g_active_count > MIN_ACTIVE_TILES;
        if (over_hid != g_tile_drag_over_hidden) {
            g_tile_drag_over_hidden = over_hid;
            if (g_hid_scroll) {
                lv_obj_set_style_border_color(g_hid_scroll,
                    lv_color_hex(over_hid ? LIGHT_PRIMARY : 0xDDD6EA), 0);
                lv_obj_set_style_border_width(g_hid_scroll, over_hid ? 2 : 1, 0);
            }
        }
        if (over_hid) return;

        /* Compute target slot under finger center & elastically squeeze! */
        int cx = p.x - PANEL_X - 12;
        int cy = p.y - PANEL_EDIT_Y - EDIT_CLIP_Y;
        int col = (cx >= TILE_W + TILE_GAP_X / 2) ? 1 : 0;
        int row = cy / (EDIT_TILE_H + EDIT_GAP_Y);
        if (row < 0) row = 0;
        if (row > 3) row = 3;
        int target = g_page * TILES_PER_PAGE + row * 2 + col;
        if (target >= g_active_count) target = g_active_count - 1;
        if (target < 0) target = 0;
        if (target != g_tile_drag_slot) {
            shift_active_slot(g_tile_drag_slot, target);
            g_tile_drag_slot = target;
            layout_active_tiles(true);
        }
        return;
    }

    if (code == LV_EVENT_RELEASED || code == LV_EVENT_PRESS_LOST) {
        if (g_tile_dragging) {
            finish_edit_drag();
        } else {
            g_tile_press_id = -1;
            g_tile_drag_slot = -1;
        }
        g_panel_gesture_fired = false;
        g_block_expand_until_release = false;
    }
}

/* ----------------------------------------------------- panel & button events */

static void panel_touch_cb(lv_event_t * e)
{
    lv_event_code_t code = lv_event_get_code(e);
    lv_indev_t * indev = lv_event_get_indev(e);
    if (!indev) return;
    lv_point_t p;
    lv_indev_get_point(indev, &p);

    if (code == LV_EVENT_PRESSED) {
        g_panel_press_x0 = p.x;
        g_panel_press_y0 = p.y;
        if (g_block_expand_until_release && lv_tick_elaps(g_open_tick) < 550) {
            g_panel_gesture_fired = true;
        } else {
            g_block_expand_until_release = false;
            g_panel_gesture_fired = false;
        }
    } else if (code == LV_EVENT_PRESSING) {
        if (g_panel_gesture_fired || g_tile_dragging) return;
        int dx = p.x - g_panel_press_x0;
        int dy = p.y - g_panel_press_y0;
        if (g_mode == MODE_HALF && dy >= 32 && dy > abs(dx) * 3 / 2) {
            g_panel_gesture_fired = true;
            g_mode = MODE_FULL;
            apply_mode_layout(true);
            refresh_states();
        } else if (g_mode == MODE_NOTIF_EXPANDED && dy >= 32 && dy > abs(dx) * 3 / 2) {
            g_panel_gesture_fired = true;
            g_mode = MODE_HALF;
            apply_mode_layout(true);
            refresh_states();
        } else if (dy <= -42 && -dy > abs(dx) * 3 / 2) {
            g_panel_gesture_fired = true;
            if (g_mode == MODE_EDIT) return;
            if (g_mode == MODE_FULL && shelf_ui_cc_style() == SHELF_CC_STYLE_MERGED) {
                g_mode = MODE_HALF;
                apply_mode_layout(true);
                refresh_states();
            } else {
                shelf_drawer_close();
            }
        } else if ((g_mode == MODE_FULL || g_mode == MODE_EDIT) &&
                   active_page_count() > 1 &&
                   abs(dx) >= 34 && abs(dx) > abs(dy) * 3 / 2) {
            g_panel_gesture_fired = true;
            set_active_page(g_page + (dx < 0 ? 1 : -1), true);
        }
    } else if (code == LV_EVENT_RELEASED || code == LV_EVENT_PRESS_LOST) {
        g_panel_gesture_fired = false;
        g_block_expand_until_release = false;
    }
}

static void mc_touch_cb(lv_event_t * e)
{
    lv_event_code_t code = lv_event_get_code(e);
    lv_indev_t * indev = lv_event_get_indev(e);
    if (code == LV_EVENT_PRESSED) {
        g_mc_dragged = false;
    } else if (code == LV_EVENT_PRESSING && indev) {
        lv_point_t p;
        lv_indev_get_point(indev, &p);
        if (abs(p.x - g_panel_press_x0) + abs(p.y - g_panel_press_y0) >= 12)
            g_mc_dragged = true;
    }
    panel_touch_cb(e);
    if (g_panel_gesture_fired) g_mc_dragged = true;
}

static void expand_bar_click_cb(lv_event_t * e)
{
    lv_event_stop_bubbling(e);
    if (g_mode == MODE_HALF) {
        g_mode = MODE_FULL;
        apply_mode_layout(true);
        refresh_states();
    }
}

static void edit_btn_cb(lv_event_t * e)
{
    lv_event_stop_bubbling(e);
    if (g_mode != MODE_FULL) return;
    g_mode = MODE_EDIT;
    apply_mode_layout(false);
    refresh_states();
}

static void done_btn_cb(lv_event_t * e)
{
    lv_event_stop_bubbling(e);
    if (g_mode != MODE_EDIT) return;
    if (g_tile_dragging) finish_edit_drag();
    shelf_ui_set_drawer_active(g_active_ids, g_active_count);
    g_mode = MODE_FULL;
    apply_mode_layout(false);
    refresh_states();
}

static void backdrop_cb(lv_event_t * e)
{
    (void) e;
    if (g_mode == MODE_EDIT) {
        done_btn_cb(e);
        return;
    }
    shelf_drawer_close();
}

static void panel_click_cb(lv_event_t * e) { lv_event_stop_bubbling(e); }

static void open_anim_done(lv_anim_t * a)
{
    (void) a;
    if (g_open) finish_open_slide_now();
}

static void close_anim_done(lv_anim_t * a)
{
    (void) a;
    if (!g_open) {
        drawer_free_slide_snap();
        if (g_root) lv_obj_add_flag(g_root, LV_OBJ_FLAG_HIDDEN);
        drawer_free_blur();
    }
}

/* ----------------------------------------------------- build UI */

static void build_tiles(void)
{
    for (int i = 0; i < TILE_COUNT; i++) {
        lv_obj_t * box = ui_obj(g_tile_track, 0, 0, TILE_W, NORM_TILE_H);
        lv_obj_add_flag(box, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_clear_flag(box, LV_OBJ_FLAG_GESTURE_BUBBLE);
        lv_obj_set_style_bg_color(box, lv_color_hex(0xE6E0F0), 0);
        lv_obj_set_style_bg_opa(box, LV_OPA_COVER, 0);
        lv_obj_set_style_radius(box, 26, 0);
        lv_obj_add_event_cb(box, tile_touch_cb, LV_EVENT_PRESSED, (void *) (intptr_t) i);
        lv_obj_add_event_cb(box, tile_touch_cb, LV_EVENT_PRESSING, (void *) (intptr_t) i);
        lv_obj_add_event_cb(box, tile_touch_cb, LV_EVENT_RELEASED, (void *) (intptr_t) i);
        lv_obj_add_event_cb(box, tile_touch_cb, LV_EVENT_PRESS_LOST, (void *) (intptr_t) i);
        lv_obj_add_event_cb(box, tile_clicked_cb, LV_EVENT_SHORT_CLICKED, (void *) (intptr_t) i);
        lv_obj_add_event_cb(box, tile_long_press_cb, LV_EVENT_LONG_PRESSED, (void *) (intptr_t) i);

        lv_obj_t * ib = ui_obj(box, 12, 14, 40, 40);
        lv_obj_clear_flag(ib, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_set_style_bg_color(ib, lv_color_hex(0xD7D0E4), 0);
        lv_obj_set_style_bg_opa(ib, LV_OPA_COVER, 0);
        lv_obj_set_style_radius(ib, 20, 0);

        lv_obj_t * ic = shelf_icon_create(ib, i < BUILTIN_TILE_COUNT ? tile_icons[i] : "inventory_2", 9, 9, 22);
        lv_obj_clear_flag(ic, LV_OBJ_FLAG_CLICKABLE);

        lv_obj_t * title = lv_label_create(box);
        lv_label_set_text(title, i < BUILTIN_TILE_COUNT ? tile_titles[i] : "");
        set_font(title, g_font_14);
        lv_obj_set_style_text_color(title, lv_color_hex(LIGHT_INK), 0);
        lv_label_set_long_mode(title, LV_LABEL_LONG_MODE_DOTS);
        lv_obj_clear_flag(title, LV_OBJ_FLAG_CLICKABLE);

        lv_obj_t * state = lv_label_create(box);
        lv_label_set_text(state, "已关闭");
        set_font(state, g_font_12);
        lv_obj_set_style_text_color(state, lv_color_hex(LIGHT_MUTED), 0);
        lv_label_set_long_mode(state, LV_LABEL_LONG_MODE_DOTS);
        lv_obj_clear_flag(state, LV_OBJ_FLAG_CLICKABLE);

        lv_obj_t * sp = make_spinner(box, TILE_W - 34, 22, 22);

        lv_obj_t * badge = ui_obj(box, TILE_W - 28, 6, 22, 22);
        lv_obj_add_flag(badge, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_HIDDEN);
        lv_obj_clear_flag(badge, LV_OBJ_FLAG_GESTURE_BUBBLE);
        lv_obj_set_style_radius(badge, 11, 0);
        lv_obj_add_event_cb(badge, badge_click_cb, LV_EVENT_SHORT_CLICKED, (void *) (intptr_t) i);
        lv_obj_t * bl = lv_label_create(badge);
        set_font(bl, g_font_14);
        lv_label_set_text(bl, "-");
        lv_obj_center(bl);

        g_tiles[i].box = box;
        g_tiles[i].icon_bg = ib;
        g_tiles[i].icon = ic;
        g_tiles[i].title = title;
        g_tiles[i].state = state;
        g_tiles[i].spinner = sp;
        g_tiles[i].badge = badge;
        g_tiles[i].badge_lbl = bl;
    }
}

static void build_brightness_bar(lv_obj_t * root)
{
    g_bright_wrap = ui_obj(root, PANEL_X + 12, PANEL_Y + HALF_BRIGHT_Y, PAGE_W, BRIGHT_H);
    lv_obj_set_style_bg_color(g_bright_wrap, lv_color_hex(0xE6E0F0), 0);
    lv_obj_set_style_bg_opa(g_bright_wrap, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(g_bright_wrap, BRIGHT_H / 2, 0);
    lv_obj_set_style_clip_corner(g_bright_wrap, true, 0);

    int initial = shelf_power_brightness_get();
    lv_obj_t * slider = lv_slider_create(g_bright_wrap);
    lv_obj_remove_style_all(slider);
    lv_obj_set_pos(slider, 0, 0);
    lv_obj_set_size(slider, PAGE_W, BRIGHT_H);
    lv_slider_set_range(slider, 5, 100);
    lv_slider_set_value(slider, initial, LV_ANIM_OFF);
    lv_obj_set_style_bg_opa(slider, LV_OPA_TRANSP, LV_PART_MAIN);
    lv_obj_set_style_bg_color(slider, lv_color_hex(LIGHT_PRIMARY), LV_PART_INDICATOR);
    lv_obj_set_style_bg_opa(slider, LV_OPA_COVER, LV_PART_INDICATOR);
    lv_obj_set_style_radius(slider, BRIGHT_H / 2, LV_PART_INDICATOR);
    lv_obj_set_style_bg_opa(slider, LV_OPA_TRANSP, LV_PART_KNOB);
    lv_obj_set_style_border_width(slider, 0, LV_PART_KNOB);
    lv_obj_clear_flag(slider, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_add_event_cb(slider, bright_event_cb, LV_EVENT_PRESSED, NULL);
    lv_obj_add_event_cb(slider, bright_event_cb, LV_EVENT_PRESSING, NULL);
    lv_obj_add_event_cb(slider, bright_event_cb, LV_EVENT_VALUE_CHANGED, NULL);
    lv_obj_add_event_cb(slider, bright_event_cb, LV_EVENT_RELEASED, NULL);
    lv_obj_add_event_cb(slider, bright_event_cb, LV_EVENT_PRESS_LOST, NULL);
    g_bright_slider = slider;

    g_bright_icon = shelf_icon_create(g_bright_wrap, "brightness_6", 18, 16, 24);
    lv_obj_clear_flag(g_bright_icon, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_image_recolor(g_bright_icon, lv_color_hex(0xFFFFFF), 0);
    lv_obj_set_style_image_recolor_opa(g_bright_icon, LV_OPA_COVER, 0);

    g_bright_title = lv_label_create(g_bright_wrap);
    lv_label_set_text(g_bright_title, "亮度");
    set_font(g_bright_title, g_font_14);
    lv_obj_set_style_text_color(g_bright_title, lv_color_hex(0xFFFFFF), 0);
    lv_obj_set_pos(g_bright_title, 52, 18);
    lv_obj_clear_flag(g_bright_title, LV_OBJ_FLAG_CLICKABLE);

    g_bright_value = lv_label_create(g_bright_wrap);
    char buf[16];
    snprintf(buf, sizeof(buf), "%d%%", initial);
    lv_label_set_text(g_bright_value, buf);
    set_font(g_bright_value, g_font_14);
    lv_obj_set_style_text_color(g_bright_value, lv_color_hex(LIGHT_INK), 0);
    lv_obj_set_style_text_align(g_bright_value, LV_TEXT_ALIGN_RIGHT, 0);
    lv_obj_set_pos(g_bright_value, 344, 18);
    lv_obj_set_width(g_bright_value, 60);
    lv_obj_clear_flag(g_bright_value, LV_OBJ_FLAG_CLICKABLE);
}

static void build_music_card(lv_obj_t * panel)
{
    g_music_card = ui_obj(panel, 12, HALF_MUSIC_Y, PAGE_W, MUSIC_CARD_H);
    lv_obj_add_flag(g_music_card, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(g_music_card, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_set_style_bg_color(g_music_card, lv_color_hex(0x13423C), 0);
    lv_obj_set_style_bg_grad_color(g_music_card, lv_color_hex(0x0B1F22), 0);
    lv_obj_set_style_bg_grad_dir(g_music_card, LV_GRAD_DIR_VER, 0);
    lv_obj_set_style_bg_opa(g_music_card, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(g_music_card, 26, 0);
    lv_obj_set_style_clip_corner(g_music_card, true, 0);
    lv_obj_add_event_cb(g_music_card, mc_touch_cb, LV_EVENT_PRESSED, NULL);
    lv_obj_add_event_cb(g_music_card, mc_touch_cb, LV_EVENT_PRESSING, NULL);
    lv_obj_add_event_cb(g_music_card, mc_touch_cb, LV_EVENT_RELEASED, NULL);
    lv_obj_add_event_cb(g_music_card, mc_touch_cb, LV_EVENT_PRESS_LOST, NULL);
    lv_obj_add_event_cb(g_music_card, mc_open_cb, LV_EVENT_SHORT_CLICKED, NULL);

    g_mc_cover_img = lv_image_create(g_music_card);
    lv_obj_remove_style_all(g_mc_cover_img);
    lv_obj_set_pos(g_mc_cover_img, 0, 0);
    lv_obj_set_size(g_mc_cover_img, PAGE_W, MUSIC_CARD_H);
    lv_image_set_inner_align(g_mc_cover_img, LV_IMAGE_ALIGN_TOP_LEFT);
    lv_obj_clear_flag(g_mc_cover_img, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_flag(g_mc_cover_img, LV_OBJ_FLAG_HIDDEN);

    lv_obj_t * scrim = ui_obj(g_music_card, 0, 0, PAGE_W, MUSIC_CARD_H);
    lv_obj_clear_flag(scrim, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_bg_color(scrim, lv_color_hex(0x0E0B16), 0);
    lv_obj_set_style_bg_opa(scrim, 128, 0);

    lv_obj_t * badge = lv_obj_create(g_music_card);
    lv_obj_remove_style_all(badge);
    lv_obj_set_pos(badge, 18, 14);
    lv_obj_set_size(badge, LV_SIZE_CONTENT, 22);
    lv_obj_set_style_bg_color(badge, lv_color_white(), 0);
    lv_obj_set_style_bg_opa(badge, 42, 0);
    lv_obj_set_style_radius(badge, 11, 0);
    lv_obj_set_style_pad_hor(badge, 10, 0);
    lv_obj_set_style_pad_ver(badge, 3, 0);
    lv_obj_clear_flag(badge, LV_OBJ_FLAG_CLICKABLE);
    g_mc_badge_lbl = lv_label_create(badge);
    lv_label_set_text(g_mc_badge_lbl, "本地音乐");
    set_font(g_mc_badge_lbl, g_font_12);
    lv_obj_set_style_text_color(g_mc_badge_lbl, lv_color_white(), 0);

    g_mc_title = lv_label_create(g_music_card);
    lv_label_set_text(g_mc_title, "未在播放");
    set_font(g_mc_title, g_font_18 ? g_font_18 : g_font_14);
    lv_label_set_long_mode(g_mc_title, LV_LABEL_LONG_MODE_DOTS);
    lv_obj_set_style_text_color(g_mc_title, lv_color_white(), 0);
    lv_obj_set_pos(g_mc_title, 18, 44);
    lv_obj_set_size(g_mc_title, 314, 26);
    lv_obj_clear_flag(g_mc_title, LV_OBJ_FLAG_CLICKABLE);

    g_mc_artist = lv_label_create(g_music_card);
    lv_label_set_text(g_mc_artist, "轻触打开音乐");
    set_font(g_mc_artist, g_font_14);
    lv_label_set_long_mode(g_mc_artist, LV_LABEL_LONG_MODE_DOTS);
    lv_obj_set_style_text_color(g_mc_artist, lv_color_white(), 0);
    lv_obj_set_style_text_opa(g_mc_artist, 200, 0);
    lv_obj_set_pos(g_mc_artist, 18, 72);
    lv_obj_set_size(g_mc_artist, 314, 22);
    lv_obj_clear_flag(g_mc_artist, LV_OBJ_FLAG_CLICKABLE);

    lv_obj_t * play = ui_obj(g_music_card, 344, 42, 62, 46);
    lv_obj_add_flag(play, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(play, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_set_style_bg_color(play, lv_color_hex(LIGHT_ROSE), 0);
    lv_obj_set_style_bg_opa(play, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_opa(play, 200, LV_STATE_PRESSED);
    lv_obj_set_style_radius(play, 16, 0);
    lv_obj_add_event_cb(play, mc_play_cb, LV_EVENT_SHORT_CLICKED, NULL);
    g_mc_play_icon = shelf_icon_create(play, "play_arrow_fill", 19, 11, 24);
    lv_obj_set_style_image_recolor(g_mc_play_icon, lv_color_hex(0x6E3838), 0);
    lv_obj_set_style_image_recolor_opa(g_mc_play_icon, LV_OPA_COVER, 0);

    lv_obj_t * prev = ui_obj(g_music_card, 12, 102, 40, 40);
    lv_obj_add_flag(prev, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(prev, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_set_style_bg_color(prev, lv_color_white(), 0);
    lv_obj_set_style_bg_opa(prev, 0, 0);
    lv_obj_set_style_bg_opa(prev, 42, LV_STATE_PRESSED);
    lv_obj_set_style_radius(prev, 20, 0);
    lv_obj_add_event_cb(prev, mc_prev_cb, LV_EVENT_SHORT_CLICKED, NULL);
    lv_obj_t * pi = shelf_icon_create(prev, "skip_previous_fill", 8, 8, 24);
    lv_obj_set_style_image_recolor(pi, lv_color_white(), 0);
    lv_obj_set_style_image_recolor_opa(pi, LV_OPA_COVER, 0);

    lv_obj_t * ptrack = ui_obj(g_music_card, 62, 120, 296, 4);
    lv_obj_clear_flag(ptrack, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_bg_color(ptrack, lv_color_white(), 0);
    lv_obj_set_style_bg_opa(ptrack, 76, 0);
    lv_obj_set_style_radius(ptrack, 2, 0);
    g_mc_prog_fill = ui_obj(ptrack, 0, 0, 0, 4);
    lv_obj_clear_flag(g_mc_prog_fill, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_bg_color(g_mc_prog_fill, lv_color_hex(LIGHT_ROSE), 0);
    lv_obj_set_style_bg_opa(g_mc_prog_fill, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(g_mc_prog_fill, 2, 0);

    lv_obj_t * next = ui_obj(g_music_card, 368, 102, 40, 40);
    lv_obj_add_flag(next, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(next, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_set_style_bg_color(next, lv_color_white(), 0);
    lv_obj_set_style_bg_opa(next, 0, 0);
    lv_obj_set_style_bg_opa(next, 42, LV_STATE_PRESSED);
    lv_obj_set_style_radius(next, 20, 0);
    lv_obj_add_event_cb(next, mc_next_cb, LV_EVENT_SHORT_CLICKED, NULL);
    lv_obj_t * ni = shelf_icon_create(next, "skip_next_fill", 8, 8, 24);
    lv_obj_set_style_image_recolor(ni, lv_color_white(), 0);
    lv_obj_set_style_image_recolor_opa(ni, LV_OPA_COVER, 0);
}

static void notif_handle_touch_cb(lv_event_t * e)
{
    lv_event_code_t code = lv_event_get_code(e);
    lv_indev_t * indev = lv_event_get_indev(e);
    if (!indev) return;
    lv_point_t p;
    lv_indev_get_point(indev, &p);

    if (code == LV_EVENT_PRESSED) {
        g_nh_x0 = p.x;
        g_nh_y0 = p.y;
        if (g_block_expand_until_release && lv_tick_elaps(g_open_tick) < 550) {
            g_nh_fired = true;
        } else {
            g_block_expand_until_release = false;
            g_nh_fired = false;
        }
    } else if (code == LV_EVENT_PRESSING) {
        if (g_nh_fired) return;
        int dy = p.y - g_nh_y0;
        int dx = p.x - g_nh_x0;
        if (g_mode == MODE_HALF && dy <= -24 && -dy > abs(dx)) {
            g_nh_fired = true;
            g_mode = MODE_NOTIF_EXPANDED;
            apply_mode_layout(true);
            refresh_states();
        } else if (g_mode == MODE_NOTIF_EXPANDED && dy >= 24 && dy > abs(dx)) {
            g_nh_fired = true;
            g_mode = MODE_HALF;
            apply_mode_layout(true);
            refresh_states();
        }
    } else if (code == LV_EVENT_RELEASED || code == LV_EVENT_PRESS_LOST) {
        g_nh_fired = false;
        g_block_expand_until_release = false;
    }
}

static void notif_handle_click_cb(lv_event_t * e)
{
    lv_event_stop_bubbling(e);
    if (g_nh_fired) return;
    if (g_mode == MODE_HALF) {
        g_mode = MODE_NOTIF_EXPANDED;
        apply_mode_layout(true);
        refresh_states();
    } else if (g_mode == MODE_NOTIF_EXPANDED) {
        g_mode = MODE_HALF;
        apply_mode_layout(true);
        refresh_states();
    }
}

static void build_notifications_placeholder(lv_obj_t * panel)
{
    g_notif_card = ui_obj(panel, 12, HALF_NOTIF_Y, PAGE_W, HALF_NOTIF_H);
    lv_obj_clear_flag(g_notif_card, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_bg_color(g_notif_card, lv_color_hex(0xFAF9FC), 0);
    lv_obj_set_style_bg_opa(g_notif_card, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(g_notif_card, 26, 0);
    lv_obj_set_style_border_width(g_notif_card, 1, 0);
    lv_obj_set_style_border_color(g_notif_card, lv_color_hex(0xE6E0F0), 0);
    lv_obj_set_style_border_opa(g_notif_card, LV_OPA_COVER, 0);
    lv_obj_set_style_clip_corner(g_notif_card, true, 0);

    /* Top drag handle bar (pull up to hide tiles & expand notifications below music card) */
    g_notif_handle_bar = ui_obj(g_notif_card, 0, 0, PAGE_W, 44);
    lv_obj_add_flag(g_notif_handle_bar, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(g_notif_handle_bar, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_add_event_cb(g_notif_handle_bar, notif_handle_touch_cb, LV_EVENT_PRESSED, NULL);
    lv_obj_add_event_cb(g_notif_handle_bar, notif_handle_touch_cb, LV_EVENT_PRESSING, NULL);
    lv_obj_add_event_cb(g_notif_handle_bar, notif_handle_touch_cb, LV_EVENT_RELEASED, NULL);
    lv_obj_add_event_cb(g_notif_handle_bar, notif_handle_touch_cb, LV_EVENT_PRESS_LOST, NULL);
    lv_obj_add_event_cb(g_notif_handle_bar, notif_handle_click_cb, LV_EVENT_SHORT_CLICKED, NULL);

    g_notif_handle_pill = ui_obj(g_notif_handle_bar, (PAGE_W - 36) / 2, 8, 36, 4);
    lv_obj_clear_flag(g_notif_handle_pill, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_bg_color(g_notif_handle_pill, lv_color_hex(0xC4BCD4), 0);
    lv_obj_set_style_bg_opa(g_notif_handle_pill, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(g_notif_handle_pill, 2, 0);

    g_notif_hdr = lv_label_create(g_notif_card);
    lv_label_set_text(g_notif_hdr, "通知");
    set_font(g_notif_hdr, g_font_18 ? g_font_18 : g_font_14);
    lv_obj_set_style_text_color(g_notif_hdr, lv_color_hex(LIGHT_INK), 0);
    lv_obj_set_pos(g_notif_hdr, 20, 20);
    lv_obj_clear_flag(g_notif_hdr, LV_OBJ_FLAG_CLICKABLE);

    g_notif_list = ui_obj(g_notif_card, 8, 52, PAGE_W - 16, HALF_NOTIF_H - 60);
    lv_obj_add_flag(g_notif_list, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_flag(g_notif_list, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(g_notif_list, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_set_scroll_dir(g_notif_list, LV_DIR_VER);
    lv_obj_set_scrollbar_mode(g_notif_list, LV_SCROLLBAR_MODE_OFF);
    lv_obj_set_style_pad_all(g_notif_list, 0, 0);
    lv_obj_add_flag(g_notif_list, LV_OBJ_FLAG_HIDDEN);

    g_notif_ic = shelf_icon_create(g_notif_card, "notifications", 196, 78, 32);
    lv_obj_set_style_image_recolor(g_notif_ic, lv_color_hex(0xB3A9C5), 0);
    lv_obj_set_style_image_recolor_opa(g_notif_ic, LV_OPA_COVER, 0);

    g_notif_empty = lv_label_create(g_notif_card);
    lv_label_set_text(g_notif_empty, "暂无通知");
    set_font(g_notif_empty, g_font_14);
    lv_obj_set_style_text_color(g_notif_empty, lv_color_hex(LIGHT_MUTED), 0);
    lv_obj_set_style_text_align(g_notif_empty, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_pos(g_notif_empty, 0, 122);
    lv_obj_set_width(g_notif_empty, PAGE_W);
}

static void drawer_build(void)
{
    g_root = ui_obj(lv_layer_top(), 0, 0, SHELF_W, SHELF_H);
    lv_obj_add_flag(g_root, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(g_root, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_add_event_cb(g_root, backdrop_cb, LV_EVENT_SHORT_CLICKED, NULL);

    g_bg_img = lv_image_create(g_root);
    lv_obj_remove_style_all(g_bg_img);
    lv_obj_set_pos(g_bg_img, 0, 0);
    lv_obj_set_size(g_bg_img, SHELF_W, SHELF_H);
    lv_image_set_inner_align(g_bg_img, LV_IMAGE_ALIGN_TOP_LEFT);
    lv_obj_clear_flag(g_bg_img, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);

    g_scrim = ui_obj(g_root, 0, 0, SHELF_W, SHELF_H);
    lv_obj_clear_flag(g_scrim, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_bg_color(g_scrim, lv_color_hex(0x211936), 0);
    lv_obj_set_style_bg_opa(g_scrim, 58, 0);

    g_panel = ui_obj(g_root, PANEL_X, PANEL_Y, PANEL_W, PANEL_H);
    lv_obj_add_flag(g_panel, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(g_panel, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_set_style_bg_color(g_panel, lv_color_hex(0xF3EFF8), 0);
    lv_obj_set_style_bg_opa(g_panel, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(g_panel, 32, 0);
    lv_obj_set_style_border_width(g_panel, 1, 0);
    lv_obj_set_style_border_color(g_panel, lv_color_hex(0xDDD6EA), 0);
    lv_obj_set_style_border_opa(g_panel, LV_OPA_COVER, 0);
    lv_obj_set_style_clip_corner(g_panel, true, 0);
    lv_obj_add_event_cb(g_panel, panel_click_cb, LV_EVENT_SHORT_CLICKED, NULL);
    lv_obj_add_event_cb(g_panel, panel_touch_cb, LV_EVENT_PRESSED, NULL);
    lv_obj_add_event_cb(g_panel, panel_touch_cb, LV_EVENT_PRESSING, NULL);
    lv_obj_add_event_cb(g_panel, panel_touch_cb, LV_EVENT_RELEASED, NULL);
    lv_obj_add_event_cb(g_panel, panel_touch_cb, LV_EVENT_PRESS_LOST, NULL);

    /* Flat 1:1 composite snapshot used exclusively during open/close vertical slide
     * animations so LVGL blits one RGB565 surface instead of re-rasterizing all children. */
    g_slide_img = lv_image_create(g_root);
    lv_obj_remove_style_all(g_slide_img);
    lv_obj_set_pos(g_slide_img, PANEL_X, -PANEL_H - 20);
    lv_obj_set_size(g_slide_img, PANEL_W, PANEL_H);
    lv_image_set_inner_align(g_slide_img, LV_IMAGE_ALIGN_TOP_LEFT);
    lv_obj_set_style_radius(g_slide_img, 32, 0);
    lv_obj_set_style_clip_corner(g_slide_img, true, 0);
    lv_obj_clear_flag(g_slide_img, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_flag(g_slide_img, LV_OBJ_FLAG_HIDDEN);

    g_panel_handle = ui_obj(g_panel, (PANEL_W - 44) / 2, 10, 44, 4);
    lv_obj_clear_flag(g_panel_handle, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_bg_color(g_panel_handle, lv_color_hex(0xBDB6CA), 0);
    lv_obj_set_style_bg_opa(g_panel_handle, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(g_panel_handle, 2, 0);

    g_header_title = lv_label_create(g_panel);
    lv_label_set_text(g_header_title, TR("控制中心"));
    set_font(g_header_title, g_font_24 ? g_font_24 : g_font_18);
    lv_obj_set_style_text_color(g_header_title, lv_color_hex(LIGHT_INK), 0);
    lv_obj_set_pos(g_header_title, 20, 28);

    /* Top-right edit pencil button (visible ONLY in MODE_FULL). */
    g_edit_btn = ui_obj(g_panel, 394, 24, 38, 38);
    lv_obj_add_flag(g_edit_btn, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_HIDDEN);
    lv_obj_clear_flag(g_edit_btn, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_set_style_bg_color(g_edit_btn, lv_color_hex(0xE6E0F0), 0);
    lv_obj_set_style_bg_color(g_edit_btn, lv_color_hex(LIGHT_SELECTED), LV_STATE_PRESSED);
    lv_obj_set_style_bg_opa(g_edit_btn, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(g_edit_btn, 19, 0);
    lv_obj_add_event_cb(g_edit_btn, edit_btn_cb, LV_EVENT_SHORT_CLICKED, NULL);
    g_edit_icon = shelf_icon_create(g_edit_btn, "edit", 9, 9, 20);
    lv_obj_set_style_image_recolor(g_edit_icon, lv_color_hex(LIGHT_INK), 0);
    lv_obj_set_style_image_recolor_opa(g_edit_icon, LV_OPA_COVER, 0);

    /* Top-right Done pill (visible ONLY in MODE_EDIT). */
    g_done_btn = ui_obj(g_panel, 358, 20, 74, 36);
    lv_obj_add_flag(g_done_btn, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_HIDDEN);
    lv_obj_clear_flag(g_done_btn, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_set_style_bg_color(g_done_btn, lv_color_hex(LIGHT_PRIMARY), 0);
    lv_obj_set_style_bg_opa(g_done_btn, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(g_done_btn, 18, 0);
    lv_obj_add_event_cb(g_done_btn, done_btn_cb, LV_EVENT_SHORT_CLICKED, NULL);
    g_done_lbl = lv_label_create(g_done_btn);
    lv_label_set_text(g_done_lbl, TR("完成"));
    set_font(g_done_lbl, g_font_14);
    lv_obj_set_style_text_color(g_done_lbl, lv_color_white(), 0);
    lv_obj_center(g_done_lbl);

    /* Horizontal clipped viewport for active tiles */
    g_tile_clip = ui_obj(g_panel, 12, NORM_CLIP_Y, PAGE_W, HALF_CLIP_H);
    lv_obj_clear_flag(g_tile_clip, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_clip_corner(g_tile_clip, true, 0);
    lv_obj_clear_flag(g_tile_clip, LV_OBJ_FLAG_OVERFLOW_VISIBLE);

    g_tile_track = ui_obj(g_tile_clip, 0, 0, PAGE_W * 2, HALF_CLIP_H);
    lv_obj_clear_flag(g_tile_track, LV_OBJ_FLAG_CLICKABLE);

    /* Page dots */
    g_dots_wrap = ui_obj(g_panel, 0, FULL_DOTS_Y, PANEL_W, 18);
    lv_obj_clear_flag(g_dots_wrap, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_flag(g_dots_wrap, LV_OBJ_FLAG_HIDDEN);

    /* Pull-down expand affordance bar under brightness in MODE_HALF */
    g_expand_bar = ui_obj(g_panel, 12, HALF_EXPAND_Y, PAGE_W, 20);
    lv_obj_add_flag(g_expand_bar, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(g_expand_bar, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_add_event_cb(g_expand_bar, expand_bar_click_cb, LV_EVENT_SHORT_CLICKED, NULL);
    lv_obj_add_event_cb(g_expand_bar, panel_touch_cb, LV_EVENT_PRESSED, NULL);
    lv_obj_add_event_cb(g_expand_bar, panel_touch_cb, LV_EVENT_PRESSING, NULL);
    g_expand_pill = ui_obj(g_expand_bar, (PAGE_W - 36) / 2, 9, 36, 4);
    lv_obj_clear_flag(g_expand_pill, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_bg_color(g_expand_pill, lv_color_hex(0xC4BCD4), 0);
    lv_obj_set_style_bg_opa(g_expand_pill, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(g_expand_pill, 2, 0);

    /* Edit mode Hidden Pool section */
    g_hid_div = ui_obj(g_panel, 20, EDIT_DIV_Y, PANEL_W - 40, 1);
    lv_obj_set_style_bg_color(g_hid_div, lv_color_hex(0xDDD6EA), 0);
    lv_obj_set_style_bg_opa(g_hid_div, LV_OPA_COVER, 0);
    lv_obj_add_flag(g_hid_div, LV_OBJ_FLAG_HIDDEN);

    g_hid_hdr = lv_label_create(g_panel);
    lv_label_set_text(g_hid_hdr, "隐藏的控制块");
    set_font(g_hid_hdr, g_font_14);
    lv_obj_set_style_text_color(g_hid_hdr, lv_color_hex(LIGHT_MUTED), 0);
    lv_obj_set_pos(g_hid_hdr, 20, EDIT_HID_LBL_Y);
    lv_obj_add_flag(g_hid_hdr, LV_OBJ_FLAG_HIDDEN);

    g_hid_cnt_lbl = lv_label_create(g_panel);
    lv_label_set_text(g_hid_cnt_lbl, "4 项");
    set_font(g_hid_cnt_lbl, g_font_12);
    lv_obj_set_style_text_color(g_hid_cnt_lbl, lv_color_hex(LIGHT_MUTED), 0);
    lv_obj_set_style_text_opa(g_hid_cnt_lbl, 170, 0);
    lv_obj_set_style_text_align(g_hid_cnt_lbl, LV_TEXT_ALIGN_RIGHT, 0);
    lv_obj_set_pos(g_hid_cnt_lbl, 340, EDIT_HID_LBL_Y + 2);
    lv_obj_set_width(g_hid_cnt_lbl, 88);
    lv_obj_add_flag(g_hid_cnt_lbl, LV_OBJ_FLAG_HIDDEN);

    g_hid_scroll = ui_obj(g_panel, 6, EDIT_HID_Y, PAGE_W + 12, EDIT_HID_H);
    lv_obj_add_flag(g_hid_scroll, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_HIDDEN);
    lv_obj_set_scroll_dir(g_hid_scroll, LV_DIR_VER);
    lv_obj_set_scrollbar_mode(g_hid_scroll, LV_SCROLLBAR_MODE_OFF);
    lv_obj_set_style_bg_color(g_hid_scroll, lv_color_hex(0xFAF8FD), 0);
    lv_obj_set_style_bg_opa(g_hid_scroll, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(g_hid_scroll, 22, 0);
    lv_obj_set_style_pad_hor(g_hid_scroll, 6, 0);
    lv_obj_set_style_pad_ver(g_hid_scroll, 8, 0);
    lv_obj_set_style_border_width(g_hid_scroll, 1, 0);
    lv_obj_set_style_border_color(g_hid_scroll, lv_color_hex(0xDDD6EA), 0);
    lv_obj_set_style_border_opa(g_hid_scroll, LV_OPA_COVER, 0);

    g_hid_empty_lbl = lv_label_create(g_hid_scroll);
    lv_label_set_text(g_hid_empty_lbl, "所有控制块均已显示");
    set_font(g_hid_empty_lbl, g_font_14);
    lv_obj_set_style_text_color(g_hid_empty_lbl, lv_color_hex(LIGHT_MUTED), 0);
    lv_obj_set_style_text_opa(g_hid_empty_lbl, 165, 0);
    lv_obj_center(g_hid_empty_lbl);
    lv_obj_add_flag(g_hid_empty_lbl, LV_OBJ_FLAG_HIDDEN);

    build_tiles();
    build_music_card(g_panel);
    build_notifications_placeholder(g_panel);
    build_brightness_bar(g_root);
    shelf_drawer_refresh_theme();

    lv_obj_add_flag(g_root, LV_OBJ_FLAG_HIDDEN);
}

void shelf_drawer_refresh_theme(void)
{
    if (!g_panel) return;
    if (g_slide_opening) finish_open_slide_now();
    bool dark = shelf_ui_dark_mode();
    lv_obj_set_style_bg_color(g_panel, lv_color_hex(dark ? 0x1A1722 : 0xF3EFF8), 0);
    lv_obj_set_style_border_color(g_panel, lv_color_hex(dark ? 0x332D42 : 0xDDD6EA), 0);
    if (g_scrim)
        lv_obj_set_style_bg_color(g_scrim, lv_color_hex(dark ? 0x090710 : 0x211936), 0);
    if (g_panel_handle)
        lv_obj_set_style_bg_color(g_panel_handle, lv_color_hex(dark ? 0x4D465E : 0xBDB6CA), 0);
    if (g_expand_pill)
        lv_obj_set_style_bg_color(g_expand_pill, lv_color_hex(dark ? 0x4D465E : 0xC4BCD4), 0);
    if (g_notif_handle_pill)
        lv_obj_set_style_bg_color(g_notif_handle_pill, lv_color_hex(dark ? 0x4D465E : 0xC4BCD4), 0);
    if (g_header_title) {
        lv_obj_set_style_text_color(g_header_title, lv_color_hex(LIGHT_INK), 0);
        const char * title = (g_mode == MODE_EDIT) ? TR("编辑控制中心") :
                             (g_mode == MODE_NOTIF_ONLY || g_mode == MODE_NOTIF_EXPANDED) ? TR("通知") : TR("控制中心");
        lv_label_set_text(g_header_title, title);
    }
    if (g_edit_btn) {
        lv_obj_set_style_bg_color(g_edit_btn, lv_color_hex(dark ? 0x2B2736 : 0xE6E0F0), 0);
        lv_obj_set_style_bg_color(g_edit_btn, lv_color_hex(LIGHT_SELECTED), LV_STATE_PRESSED);
    }
    if (g_edit_icon)
        lv_obj_set_style_image_recolor(g_edit_icon, lv_color_hex(LIGHT_INK), 0);
    if (g_done_btn)
        lv_obj_set_style_bg_color(g_done_btn, lv_color_hex(LIGHT_PRIMARY), 0);
    if (g_done_lbl)
        lv_label_set_text(g_done_lbl, TR("完成"));
    if (g_notif_card) {
        lv_obj_set_style_bg_color(g_notif_card, lv_color_hex(dark ? 0x221E2B : 0xFAF9FC), 0);
        lv_obj_set_style_border_color(g_notif_card, lv_color_hex(dark ? 0x332D42 : 0xE6E0F0), 0);
    }
    if (g_notif_hdr) {
        lv_obj_set_style_text_color(g_notif_hdr, lv_color_hex(LIGHT_INK), 0);
        lv_label_set_text(g_notif_hdr, TR("通知"));
    }
    if (g_notif_ic)
        lv_obj_set_style_image_recolor(g_notif_ic, lv_color_hex(dark ? 0x6F6882 : 0xB3A9C5), 0);
    if (g_notif_empty) {
        lv_obj_set_style_text_color(g_notif_empty, lv_color_hex(LIGHT_MUTED), 0);
        lv_label_set_text(g_notif_empty, TR("暂无通知"));
    }
    if (g_bright_wrap)
        lv_obj_set_style_bg_color(g_bright_wrap, lv_color_hex(dark ? 0x2B2736 : 0xE6E0F0), 0);
    if (g_bright_slider)
        lv_obj_set_style_bg_color(g_bright_slider, lv_color_hex(LIGHT_PRIMARY), LV_PART_INDICATOR);
    if (g_bright_title)
        lv_label_set_text(g_bright_title, TR("亮度"));
    if (g_hid_div)
        lv_obj_set_style_bg_color(g_hid_div, lv_color_hex(LIGHT_BORDER), 0);
    if (g_hid_hdr) {
        lv_obj_set_style_text_color(g_hid_hdr, lv_color_hex(LIGHT_MUTED), 0);
        lv_label_set_text(g_hid_hdr, TR("隐藏的控制块"));
    }
    if (g_hid_cnt_lbl)
        lv_obj_set_style_text_color(g_hid_cnt_lbl, lv_color_hex(LIGHT_MUTED), 0);
    if (g_hid_scroll) {
        lv_obj_set_style_bg_color(g_hid_scroll, lv_color_hex(dark ? 0x15121C : 0xFAF8FD), 0);
        lv_obj_set_style_border_color(g_hid_scroll, lv_color_hex(LIGHT_BORDER), 0);
    }
    if (g_hid_empty_lbl) {
        lv_obj_set_style_text_color(g_hid_empty_lbl, lv_color_hex(LIGHT_MUTED), 0);
        lv_label_set_text(g_hid_empty_lbl, TR("所有控制块均已显示"));
    }
    if (g_notif_embedded && g_notif_list) {
        shelf_notify_ui_embed_close();
        g_notif_embedded = false;
        sync_notifications_view();
    }
    update_page_dots();
    refresh_states();
}

/* ----------------------------------------------------- public API */

void shelf_drawer_init(shelf_drawer_open_app_cb open_app)
{
    g_open_app = open_app;
    g_open = false;
    g_mode = MODE_HALF;
    g_page = 0;
    g_notif_list = NULL;
    g_notif_embedded = false;
    g_bright_peeking = false;
    g_skip_next_click = false;
    g_tile_dragging = false;
    g_tile_press_id = -1;
    g_wifi_pending = false;
    g_bt_pending = false;
    load_tile_lists();
    memset(g_tiles, 0, sizeof(g_tiles));
    memset(&g_blur_dsc, 0, sizeof(g_blur_dsc));
    g_blur_pixels = NULL;
    drawer_build();
}

void shelf_drawer_update(void)
{
    if (!g_open || !g_root) return;
    sync_notifications_view();
    uint32_t now = lv_tick_get();
    if (now - g_last_refresh < 250) return;
    refresh_states();
}

static void open_with_mode(int start_mode)
{
    if (!g_root) return;
    if (g_open) {
        if (g_mode != start_mode) {
            if (g_tile_dragging) finish_edit_drag();
            if (g_bright_peeking) set_bright_peek(false);
            g_mode = start_mode;
            g_page = 0;
            apply_mode_layout(false);
            refresh_states();
        }
        return;
    }
    if (!g_open) {
        drawer_free_slide_snap();
        g_open = true;
        g_mode = start_mode;
        g_prev_mode = start_mode;
        g_page = 0;
        g_open_tick = lv_tick_get();
        g_block_expand_until_release = true;
        g_br_blocked = true;
        g_br_saved_val = shelf_power_brightness_get();
        g_br_pending_val = g_br_saved_val;
        g_panel_gesture_fired = true;
        g_nh_fired = true;
        g_bright_peeking = false;
        g_skip_next_click = false;
        g_tile_dragging = false;
        g_tile_press_id = -1;
        load_tile_lists();
        drawer_build_blur();
        apply_mode_layout(false);
        refresh_states();
        lv_obj_remove_flag(g_root, LV_OBJ_FLAG_HIDDEN);
        lv_obj_move_foreground(g_root);
        if (g_bg_img && g_blur_pixels) {
            lv_obj_remove_flag(g_bg_img, LV_OBJ_FLAG_HIDDEN);
            if (g_scrim) lv_obj_add_flag(g_scrim, LV_OBJ_FLAG_HIDDEN);
        } else if (g_scrim) {
            lv_obj_remove_flag(g_scrim, LV_OBJ_FLAG_HIDDEN);
        }

        if (drawer_capture_panel_snap()) {
            lv_obj_add_flag(g_panel, LV_OBJ_FLAG_HIDDEN);
            if (g_bright_wrap) lv_obj_add_flag(g_bright_wrap, LV_OBJ_FLAG_HIDDEN);
            g_slide_opening = true;
            lv_obj_set_pos(g_slide_img, PANEL_X, -PANEL_H - 20);
            lv_obj_remove_flag(g_slide_img, LV_OBJ_FLAG_HIDDEN);
            lv_obj_move_foreground(g_slide_img);

            lv_anim_delete(g_slide_img, anim_y_cb);
            lv_anim_t a;
            lv_anim_init(&a);
            lv_anim_set_var(&a, g_slide_img);
            lv_anim_set_values(&a, -PANEL_H - 20, PANEL_Y);
            lv_anim_set_duration(&a, 220);
            lv_anim_set_path_cb(&a, lv_anim_path_ease_out);
            lv_anim_set_exec_cb(&a, anim_y_cb);
            lv_anim_set_completed_cb(&a, open_anim_done);
            lv_anim_start(&a);
        } else {
            lv_obj_remove_flag(g_panel, LV_OBJ_FLAG_HIDDEN);
            lv_anim_delete(g_panel, anim_y_cb);
            lv_obj_set_y(g_panel, -PANEL_H - 20);
            lv_anim_t a;
            lv_anim_init(&a);
            lv_anim_set_var(&a, g_panel);
            lv_anim_set_values(&a, -PANEL_H - 20, PANEL_Y);
            lv_anim_set_duration(&a, 220);
            lv_anim_set_path_cb(&a, lv_anim_path_ease_out);
            lv_anim_set_exec_cb(&a, anim_y_cb);
            lv_anim_start(&a);

            if (g_bright_wrap && !lv_obj_has_flag(g_bright_wrap, LV_OBJ_FLAG_HIDDEN)) {
                int by = bright_slot_y_for_mode(g_mode);
                lv_anim_delete(g_bright_wrap, anim_y_cb);
                lv_obj_set_y(g_bright_wrap, -PANEL_H - 20 + (by - PANEL_Y));
                lv_anim_t ab;
                lv_anim_init(&ab);
                lv_anim_set_var(&ab, g_bright_wrap);
                lv_anim_set_values(&ab, -PANEL_H - 20 + (by - PANEL_Y), by);
                lv_anim_set_duration(&ab, 220);
                lv_anim_set_path_cb(&ab, lv_anim_path_ease_out);
                lv_anim_set_exec_cb(&ab, anim_y_cb);
                lv_anim_start(&ab);
                lv_obj_move_foreground(g_bright_wrap);
            }
        }
    }
}

void shelf_drawer_open(void)
{
    if (shelf_oobe_is_active()) return;
    int mode = (shelf_ui_cc_style() == SHELF_CC_STYLE_SPLIT) ? MODE_FULL : MODE_HALF;
    open_with_mode(mode);
}

void shelf_drawer_open_at_x(int touch_x)
{
    if (shelf_oobe_is_active()) return;
    if (shelf_ui_cc_style() == SHELF_CC_STYLE_SPLIT) {
        if (touch_x < SHELF_W / 2) open_with_mode(MODE_NOTIF_ONLY);
        else open_with_mode(MODE_FULL);
    } else {
        open_with_mode(MODE_HALF);
    }
}

void shelf_drawer_open_notifications(void)
{
    if (shelf_oobe_is_active()) return;
    if (shelf_ui_cc_style() == SHELF_CC_STYLE_SPLIT) open_with_mode(MODE_NOTIF_ONLY);
    else open_with_mode(MODE_NOTIF_EXPANDED);
}

void shelf_drawer_close(void)
{
    if (!g_open) return;
    if (g_tile_dragging) finish_edit_drag();
    if (g_bright_peeking) set_bright_peek(false);
    g_open = false;
    sync_notifications_view();
    if (!g_root) return;

    if (g_slide_opening && g_slide_img && g_slide_snap) {
        g_slide_opening = false;
        g_slide_closing = true;
        lv_anim_delete(g_slide_img, anim_y_cb);
        lv_anim_t a;
        lv_anim_init(&a);
        lv_anim_set_var(&a, g_slide_img);
        lv_anim_set_values(&a, (int32_t) lv_obj_get_y(g_slide_img), -PANEL_H - 20);
        lv_anim_set_duration(&a, 160);
        lv_anim_set_path_cb(&a, lv_anim_path_ease_in);
        lv_anim_set_exec_cb(&a, anim_y_cb);
        lv_anim_set_completed_cb(&a, close_anim_done);
        lv_anim_start(&a);
        return;
    }

    int start_y = (int) lv_obj_get_y(g_panel);
    if (drawer_capture_panel_snap()) {
        lv_obj_add_flag(g_panel, LV_OBJ_FLAG_HIDDEN);
        if (g_bright_wrap) lv_obj_add_flag(g_bright_wrap, LV_OBJ_FLAG_HIDDEN);
        g_slide_closing = true;
        lv_obj_set_pos(g_slide_img, PANEL_X, start_y);
        lv_obj_remove_flag(g_slide_img, LV_OBJ_FLAG_HIDDEN);
        lv_obj_move_foreground(g_slide_img);

        lv_anim_delete(g_slide_img, anim_y_cb);
        lv_anim_t a;
        lv_anim_init(&a);
        lv_anim_set_var(&a, g_slide_img);
        lv_anim_set_values(&a, start_y, -PANEL_H - 20);
        lv_anim_set_duration(&a, 170);
        lv_anim_set_path_cb(&a, lv_anim_path_ease_in);
        lv_anim_set_exec_cb(&a, anim_y_cb);
        lv_anim_set_completed_cb(&a, close_anim_done);
        lv_anim_start(&a);
        return;
    }

    lv_anim_delete(g_panel, anim_y_cb);
    lv_anim_t a;
    lv_anim_init(&a);
    lv_anim_set_var(&a, g_panel);
    lv_anim_set_values(&a, start_y, -PANEL_H - 20);
    lv_anim_set_duration(&a, 170);
    lv_anim_set_path_cb(&a, lv_anim_path_ease_in);
    lv_anim_set_exec_cb(&a, anim_y_cb);
    lv_anim_set_completed_cb(&a, close_anim_done);
    lv_anim_start(&a);

    if (g_bright_wrap && !lv_obj_has_flag(g_bright_wrap, LV_OBJ_FLAG_HIDDEN)) {
        lv_anim_delete(g_bright_wrap, anim_y_cb);
        lv_anim_t ab;
        lv_anim_init(&ab);
        lv_anim_set_var(&ab, g_bright_wrap);
        lv_anim_set_values(&ab, (int32_t) lv_obj_get_y(g_bright_wrap), -120);
        lv_anim_set_duration(&ab, 150);
        lv_anim_set_path_cb(&ab, lv_anim_path_ease_in);
        lv_anim_set_exec_cb(&ab, anim_y_cb);
        lv_anim_start(&ab);
    }
}

bool shelf_drawer_is_open(void)
{
    return g_open;
}

#ifdef HOST_PREVIEW
void shelf_drawer_preview_reorder(int tile_id)
{
    (void) tile_id;
    g_mode = MODE_EDIT;
    apply_mode_layout(false);
    refresh_states();
}

void shelf_drawer_preview_mode(int mode, int page)
{
    if (!g_open) open_with_mode(mode);
    g_mode = mode;
    g_page = page;
    lv_anim_delete(g_panel, anim_y_cb);
    lv_anim_delete(g_bright_wrap, anim_y_cb);
    apply_mode_layout(false);
    refresh_states();
}

void shelf_drawer_preview_bright_peek(bool on)
{
    set_bright_peek(on);
}
#endif
