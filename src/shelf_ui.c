#include "shelf.h"
#include "shelf_app_api.h"
#include "shelf_music_ui.h"
#include "shelf_notify_ui.h"
#include "shelf_drawer.h"
#include "shelf_audio.h"
#include "shelf_audioc.h"
#include "shelf_power.h"
#include "shelf_battery.h"
#include "shelf_keys.h"
#include "shelf_ime.h"
#include "shelf_clock.h"
#include "shelf_wifi.h"
#include "shelf_bt.h"
#include "shelf_adb.h"
#include "shelf_airplay.h"
#include "shelf_dlna.h"
#include "shelf_media.h"
#include "shelf_miniapp.h"
#include "shelf_mass_storage.h"
#include "shelf_mtp.h"
#include "shelf_usb_hid.h"
#include "shelf_receivers.h"
#include "shelf_otg.h"
#include "shelf_lockscreen.h"
#include "shelf_wallpaper.h"
#include "shelf_timezone.h"
#include "shelf_icon.h"
#include "shelf_ui_config.h"
#include "shelf_vol_hud.h"
#include "shelf_widgets.h"
#include "shelf_blur.h"

#ifndef HOST_PREVIEW
#include "src/drivers/display/fb/lv_linux_fbdev.h"
#endif

#include "libs/lodepng/lodepng.h"
#include "misc/cache/instance/lv_image_cache.h"

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/reboot.h>
#include <time.h>
#include <unistd.h>

#define ICON_SIZE 84
#define ICON_X 16
#define ICON_Y 0
#define CELL_W 116
#define CELL_H 112
#define ROW_PITCH 124
#define GRID_X 12
#define GRID_Y 10
#define LABEL_Y 88

#define TV_Y 52
#define TV_H 528
#define DOTS_Y 592
#define DOCK_X 24
#define DOCK_Y 628
#define DOCK_W 432
#define DOCK_H 120
#define DOCK_CELL_W 108
#define DOCK_CELL_H 100
#define HOME_BAR_Y 784

typedef struct shelf_cell {
    lv_obj_t * obj;
    lv_obj_t * art;
    lv_obj_t * label;
    int app;
    int page;   /* -1 for dock entries */
    int slot;
    int icon_x;
    int icon_y;
    lv_point_t grab;
    int page_px;
    int page_py;
    bool moved;
} shelf_cell_t;

typedef struct {
    lv_obj_t * blocker;
    lv_obj_t * card;
    lv_obj_t * art;
    int x0, y0;
    bool opening;
    int app_index;
    shelf_cell_t * cell;
} transition_t;

static lv_obj_t * g_scr;
static lv_obj_t * g_home_wallpaper;
static uint16_t * g_home_blur_pixels;
static lv_image_dsc_t g_home_blur_dsc;
static bool g_wallpaper_refresh_pending;
static lv_obj_t * g_tileview;
static lv_obj_t * g_tiles[SHELF_MAX_PAGES];
static int g_page_count;
static int g_active_page;
static shelf_cell_t g_grid_cells[SHELF_MAX_PAGES][SHELF_PAGE_SIZE];
static shelf_cell_t * g_page_cells[SHELF_MAX_PAGES][SHELF_PAGE_SIZE];
static int g_page_count_cells[SHELF_MAX_PAGES];
static shelf_cell_t g_dock_cells[SHELF_GRID_COLS];
static int g_dock_count;
static lv_obj_t * g_dots[SHELF_MAX_PAGES];

static lv_obj_t * g_time_label;
static lv_obj_t * g_debug_label;
static lv_obj_t * g_wifi_status_icon;
static lv_obj_t * g_bt_status_icon;
static lv_obj_t * g_dock;
static lv_obj_t * g_home_bar;
static lv_obj_t * g_app_view;
static lv_obj_t * g_app_home_hit;
static lv_obj_t * g_batt_group;
static lv_obj_t * g_batt_fill;
static lv_obj_t * g_batt_label;
static lv_obj_t * g_batt_bolt;
static lv_point_precise_t g_batt_bolt_pts[6] = {
    {10, 0}, {4, 8}, {8, 8}, {5, 16}, {12, 6}, {8, 6}
};
static lv_obj_t * g_toast;
static lv_obj_t * g_toast_label;
static bool g_toast_visible;
static uint32_t g_toast_start;
static uint32_t g_toast_ms = 2000;
static lv_obj_t * g_screen_off_catcher;
static lv_display_t * g_disp;
static bool g_refr_paused;
static bool g_refr_frame_flushed;
static bool g_resume_pending;
static uint32_t g_resume_start;

lv_font_t * g_font_12;
lv_font_t * g_font_14;
lv_font_t * g_font_18;
lv_font_t * g_font_24;
lv_font_t * g_font_30;
lv_font_t * g_font_40;
lv_font_t * g_font_48;
lv_font_t * g_font_72;

static bool g_busy;
static bool g_closing;
static bool g_dragging;
static bool g_drag_animating;
static shelf_cell_t * g_drag_cell;
static lv_obj_t * g_floating_cell_obj;
static lv_obj_t * g_drop_preview;
static int g_drag_orig_page = -1;
static int g_drag_orig_slot = -1;
static int g_drag_target_page = -1;
static int g_snap_final_page = 0;
static int g_drag_edge_dir = 0;
static uint32_t g_drag_edge_next_tick = 0;
static int g_app_pos_page[SHELF_MAX_APPS];
static int g_app_pos_slot[SHELF_MAX_APPS];
static bool g_layout_loaded;
static lv_obj_t * g_bg_glow1;
static int g_cell_press_x0, g_cell_press_y0;
static bool g_cell_pull_fired;
static int g_app_page_count = 1;
static bool g_home_edit_mode;
static lv_obj_t * g_edit_done_btn;
static lv_obj_t * g_edit_add_fab;
static lv_obj_t * g_edit_blur_img;
static lv_image_dsc_t g_edit_blur_dsc;
static uint16_t * g_edit_blur_pixels;
static lv_obj_t * g_picker_root;
static lv_obj_t * g_picker_sheet;
static lv_obj_t * g_dock_picker_root;
static int g_dock_picker_slot = -1;
static lv_obj_t * g_cc_pull_strip;
static int g_cc_pull_x0, g_cc_pull_y0;
static bool g_cc_pull_fired;
static int g_tile_press_x0, g_tile_press_y0;
static bool g_tile_pull_fired;

static void home_set_edit_mode(bool on);
static void open_widget_picker(void);
static void close_widget_picker(void);
static void open_dock_picker(int slot);
static void close_dock_picker(void);
static void rebuild_home_pages(int goto_page);
static void rebuild_dock(void);
static uint32_t g_suppress_click_until;
static int g_open_app;
static shelf_cell_t * g_open_cell;
static const shelf_app_ops_t * g_current_ops;
static transition_t g_trans;

static uint32_t g_frame_count;
static uint32_t g_last_fps_tick;
static int g_last_minute = -1;
static int g_last_hour = -1;
static int g_last_year = -1;
static int g_last_otg_count = -1;
static uint32_t g_last_net_audio_check;

static void update_connectivity_icons(void);

static void start_open(shelf_cell_t * cell, int app_index);
static void start_close(void);
static void show_app_view(int app_index);
static void update_dots(int page);
static void build_dots(void);
static void set_next_boot_stock(void);
static void ui_screen_set(bool on);
static void show_toast(const char * text, uint32_t ms);
static void ui_key_event_cb(const shelf_key_event_t * ev, void * user);

static uint32_t shade(uint32_t color, int pct)
{
    int r = (int) ((color >> 16) & 0xff) * pct / 100;
    int g = (int) ((color >> 8) & 0xff) * pct / 100;
    int b = (int) (color & 0xff) * pct / 100;
    if (r > 255) r = 255;
    if (g > 255) g = 255;
    if (b > 255) b = 255;
    return (uint32_t) ((r << 16) | (g << 8) | b);
}

static int lerp(int a, int b, int t)
{
    return a + (b - a) * t / 1000;
}

static void first_utf8(const char * s, char out[8])
{
    memset(out, 0, 8);
    if (!s || !s[0]) return;
    unsigned char c = (unsigned char) s[0];
    int n = 1;
    if ((c & 0xE0) == 0xC0) n = 2;
    else if ((c & 0xF0) == 0xE0) n = 3;
    else if ((c & 0xF8) == 0xF0) n = 4;
    for (int i = 0; i < n && s[i]; i++) out[i] = s[i];
}

static void log_input_devices(void)
{
    for (int i = 0; i < 8; i++) {
        char path[96];
        snprintf(path, sizeof(path), "/sys/class/input/event%d/device/name", i);
        FILE * f = fopen(path, "r");
        if (!f) continue;
        char name[64] = "";
        if (fgets(name, sizeof(name), f)) {
            char * p = strchr(name, '\n');
            if (p) *p = '\0';
            shelf_log("input event%d = %s", i, name);
        }
        fclose(f);
    }
}

static lv_font_t * load_font_file(const char * relative, int size, size_t cache)
{
    char path[640];
    shelf_path(path, sizeof(path), relative);
    char fs[700];
    snprintf(fs, sizeof(fs), "S:%s", path);
    lv_font_t * f = cache
        ? lv_tiny_ttf_create_file_ex(fs, size, LV_FONT_KERNING_NORMAL, cache)
        : lv_tiny_ttf_create_file(fs, size);
    if (!f) shelf_log("font load failed: %s (%dpx)", fs, size);
    return f;
}

static void font_chain_append(lv_font_t ** head, lv_font_t * font)
{
    if (!font) return;
    font->fallback = NULL;
    if (!*head) {
        *head = font;
        return;
    }
    lv_font_t * tail = *head;
    while (tail->fallback) tail = (lv_font_t *) tail->fallback;
    if (tail != font) tail->fallback = font;
}

static lv_font_t * load_font(const char * relative, int size)
{
    static const char * const fallbacks[] = {
        "cjk.ttf", "korean.ttf", "thai.ttf", "hebrew.ttf",
        "arabic.ttf", "emoji.ttf", "latin.ttf"
    };
    static bool logged;
    lv_font_t * head = load_font_file(relative, size, LV_TINY_TTF_CACHE_GLYPH_CNT);
    lv_font_t * primary = head;
    for (size_t i = 0; i < sizeof(fallbacks) / sizeof(fallbacks[0]); i++) {
        char rel[96];
        snprintf(rel, sizeof(rel), "/assets/fonts/%s", fallbacks[i]);
        char path[640];
        shelf_path(path, sizeof(path), rel);
        if (access(path, R_OK) != 0) continue;
        lv_font_t * f = load_font_file(rel, size, 128);
        if (!f) continue;
        font_chain_append(&head, f);
        if (!logged) shelf_log("font fallback %dpx: %s", size, fallbacks[i]);
    }
    if (!logged) {
        logged = true;
        shelf_log("font chain %dpx: primary=%s", size, primary ? "ok" : "missing");
    }
    return head;
}

static bool resolve_app_icon_path(const shelf_app_t * app, char * out, size_t cap)
{
    const char * pack = shelf_ui_icon_pack();
    if (pack && pack[0] && app->id[0]) {
        char rel[160];
        snprintf(rel, sizeof(rel), "/icon_packs/%s/%s.png", pack, app->id);
        shelf_path(out, cap, rel);
        if (access(out, R_OK) == 0) return true;
    }
    if (app->icon[0] && access(app->icon, R_OK) == 0) {
        snprintf(out, cap, "%s", app->icon);
        return true;
    }
    out[0] = '\0';
    return false;
}

static lv_obj_t * create_art(lv_obj_t * parent, const shelf_app_t * app, int x, int y)
{
    char icon_path[640];
    if (resolve_app_icon_path(app, icon_path, sizeof(icon_path))) {
        lv_obj_t * img = lv_image_create(parent);
        char src[656];
        snprintf(src, sizeof(src), "S:%s", icon_path);
        lv_image_set_src(img, src);
        lv_obj_set_pos(img, x, y);
        lv_obj_set_size(img, ICON_SIZE, ICON_SIZE);
        lv_image_set_inner_align(img, LV_IMAGE_ALIGN_COVER);
        lv_obj_set_style_radius(img, 20, 0);
        lv_obj_set_style_clip_corner(img, true, 0);
        lv_obj_clear_flag(img, LV_OBJ_FLAG_CLICKABLE);
        return img;
    }

    lv_obj_t * tile = lv_obj_create(parent);
    lv_obj_remove_style_all(tile);
    lv_obj_set_pos(tile, x, y);
    lv_obj_set_size(tile, ICON_SIZE, ICON_SIZE);
    lv_obj_set_style_bg_color(tile, lv_color_hex(app->color), 0);
    lv_obj_set_style_bg_opa(tile, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(tile, 20, 0);
    lv_obj_clear_flag(tile, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(tile, LV_OBJ_FLAG_SCROLLABLE);

    char ch[8];
    first_utf8(app->name, ch);
    lv_obj_t * l = lv_label_create(tile);
    lv_label_set_text(l, ch);
    if (g_font_30) lv_obj_set_style_text_font(l, g_font_30, 0);
    lv_obj_set_style_text_color(l, lv_color_white(), 0);
    lv_obj_center(l);
    return tile;
}

static lv_obj_t * new_obj(lv_obj_t * parent, int x, int y, int w, int h)
{
    lv_obj_t * o = lv_obj_create(parent);
    lv_obj_remove_style_all(o);
    lv_obj_set_pos(o, x, y);
    lv_obj_set_size(o, w, h);
    lv_obj_clear_flag(o, LV_OBJ_FLAG_SCROLLABLE);
    return o;
}

static void cell_event_cb(lv_event_t * e);

static shelf_cell_t * build_cell(lv_obj_t * parent, shelf_cell_t * storage, int app_index,
                                 int page, int slot, int x, int y, int icon_x, int icon_y,
                                 bool show_label)
{
    memset(storage, 0, sizeof(*storage));
    storage->app = app_index;
    storage->page = page;
    storage->slot = slot;
    storage->icon_x = icon_x;
    storage->icon_y = icon_y;

    lv_obj_t * cell = new_obj(parent, x, y, page >= 0 ? CELL_W : DOCK_CELL_W,
                              page >= 0 ? CELL_H : DOCK_CELL_H);
    storage->obj = cell;
    lv_obj_add_flag(cell, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_radius(cell, 22, 0);
    lv_obj_set_style_bg_color(cell, lv_color_white(), 0);
    lv_obj_set_style_bg_opa(cell, LV_OPA_TRANSP, 0);
    lv_obj_set_style_bg_opa(cell, 24, LV_STATE_PRESSED);

    const shelf_app_t * app = &g_apps[app_index];
    storage->art = create_art(cell, app, icon_x, icon_y);

    if (show_label) {
        lv_obj_t * label = lv_label_create(cell);
        lv_label_set_text(label, app->name);
        if (g_font_14) lv_obj_set_style_text_font(label, g_font_14, 0);
        lv_obj_set_style_text_color(label, lv_color_hex(0xE8EBF4), 0);
        lv_obj_set_style_text_align(label, LV_TEXT_ALIGN_CENTER, 0);
        lv_obj_set_pos(label, 0, LABEL_Y);
        lv_obj_set_width(label, CELL_W);
        storage->label = label;
    }

    static const lv_event_code_t codes[] = {
        LV_EVENT_PRESSED, LV_EVENT_SHORT_CLICKED, LV_EVENT_LONG_PRESSED,
        LV_EVENT_PRESSING, LV_EVENT_RELEASED, LV_EVENT_PRESS_LOST,
    };
    for (size_t i = 0; i < sizeof(codes) / sizeof(codes[0]); i++)
        lv_obj_add_event_cb(cell, cell_event_cb, codes[i], storage);
    return storage;
}

static void compute_icon_rect(shelf_cell_t * cell, int * x, int * y)
{
    if (!cell || !cell->obj) {
        *x = (SHELF_W - ICON_SIZE) / 2;
        *y = 340;
        return;
    }
    lv_area_t a;
    lv_obj_get_coords(cell->obj, &a);
    *x = a.x1 + cell->icon_x;
    *y = a.y1 + cell->icon_y;
}

/* ---------------------------------------------------------------- transitions */

static void trans_delete(transition_t * tr)
{
    if (tr->art) { lv_obj_delete(tr->art); tr->art = NULL; }
    if (tr->card) { lv_obj_delete(tr->card); tr->card = NULL; }
    if (tr->blocker) { lv_obj_delete(tr->blocker); tr->blocker = NULL; }
}

static void trans_complete_cb(lv_anim_t * a)
{
    transition_t * tr = (transition_t *) a->var;
    if (tr->opening) {
        /* The app view is created while the opaque card still covers the
         * screen, then the card goes away so there is no flash. */
        show_app_view(tr->app_index);
        trans_delete(tr);
        g_busy = false;
    } else {
        if (g_app_view) {
            shelf_wps_overlay_destroy();
            if (g_current_ops && g_current_ops->destroy)
                g_current_ops->destroy();
            g_current_ops = NULL;
            lv_obj_delete(g_app_view);
            g_app_view = NULL;
            g_app_home_hit = NULL;
        }
        trans_delete(tr);
        g_open_app = -1;
        g_open_cell = NULL;
        g_busy = false;
        g_closing = false;
        shelf_notify_ui_set_chrome_visible(true);
    }
}

static void trans_anim_cb(void * var, int32_t t)
{
    transition_t * tr = (transition_t *) var;
    int x, y, w, h, rad, bg_opa, art_opa;

    if (tr->opening) {
        x = lerp(tr->x0, 0, t);
        y = lerp(tr->y0, 0, t);
        w = lerp(ICON_SIZE, SHELF_W, t);
        h = lerp(ICON_SIZE, SHELF_H, t);
        rad = lerp(22, 0, t);
        bg_opa = t < 250 ? t * 255 / 250 : 255;
        art_opa = t < 450 ? 255 : (t >= 900 ? 0 : 255 * (900 - t) / 450);
    } else {
        x = lerp(0, tr->x0, t);
        y = lerp(0, tr->y0, t);
        w = lerp(SHELF_W, ICON_SIZE, t);
        h = lerp(SHELF_H, ICON_SIZE, t);
        rad = lerp(0, 22, t);
        bg_opa = t > 800 ? (1000 - t) * 255 / 200 : 255;
        art_opa = t < 500 ? 0 : (t - 500) * 255 / 500;
    }
    if (bg_opa < 0) bg_opa = 0;
    if (bg_opa > 255) bg_opa = 255;
    if (art_opa < 0) art_opa = 0;
    if (art_opa > 255) art_opa = 255;

    lv_obj_set_pos(tr->card, x, y);
    lv_obj_set_size(tr->card, w, h);
    lv_obj_set_style_radius(tr->card, rad, 0);
    lv_obj_set_style_bg_opa(tr->card, (lv_opa_t) bg_opa, 0);
    lv_obj_set_pos(tr->art, (w - ICON_SIZE) / 2, (h - ICON_SIZE) / 2);
    lv_obj_set_style_opa(tr->art, (lv_opa_t) art_opa, 0);
    lv_obj_set_style_image_opa(tr->art, (lv_opa_t) art_opa, 0);
}

static void trans_start(bool opening, shelf_cell_t * cell, int app_index, int x0, int y0)
{
    memset(&g_trans, 0, sizeof(g_trans));
    g_trans.opening = opening;
    g_trans.cell = cell;
    g_trans.app_index = app_index;
    g_trans.x0 = x0;
    g_trans.y0 = y0;

    g_busy = true;
    g_trans.blocker = new_obj(lv_layer_top(), 0, 0, SHELF_W, SHELF_H);
    lv_obj_add_flag(g_trans.blocker, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_bg_opa(g_trans.blocker, LV_OPA_TRANSP, 0);

    g_trans.card = new_obj(lv_layer_top(), opening ? x0 : 0, opening ? y0 : 0,
                           opening ? ICON_SIZE : SHELF_W, opening ? ICON_SIZE : SHELF_H);
    lv_obj_clear_flag(g_trans.card, LV_OBJ_FLAG_CLICKABLE);
    const shelf_app_t * app = &g_apps[app_index];
    lv_obj_set_style_bg_color(g_trans.card, lv_color_hex(shade(app->color, 34)), 0);
    lv_obj_set_style_bg_opa(g_trans.card, opening ? LV_OPA_TRANSP : LV_OPA_COVER, 0);
    lv_obj_set_style_radius(g_trans.card, opening ? 22 : 0, 0);
    lv_obj_set_style_clip_corner(g_trans.card, true, 0);
    lv_obj_set_style_border_width(g_trans.card, 0, 0);
    lv_obj_set_style_pad_all(g_trans.card, 0, 0);

    g_trans.art = create_art(g_trans.card, app, 0, 0);
    lv_obj_set_pos(g_trans.art, (lv_obj_get_width(g_trans.card) - ICON_SIZE) / 2,
                   (lv_obj_get_height(g_trans.card) - ICON_SIZE) / 2);
    lv_obj_set_style_opa(g_trans.art, opening ? LV_OPA_COVER : LV_OPA_TRANSP, 0);

    lv_anim_t a;
    lv_anim_init(&a);
    lv_anim_set_var(&a, &g_trans);
    lv_anim_set_values(&a, 0, 1000);
    lv_anim_set_duration(&a, 320);
    lv_anim_set_path_cb(&a, lv_anim_path_ease_out);
    lv_anim_set_exec_cb(&a, trans_anim_cb);
    lv_anim_set_completed_cb(&a, trans_complete_cb);
    lv_anim_start(&a);
    (void) 0;
}

static void start_open(shelf_cell_t * cell, int app_index)
{
    if (g_busy || app_index < 0 || app_index >= g_app_count) return;
    shelf_log("open app %s (index %d)", g_apps[app_index].id, app_index);
    shelf_notify_ui_set_chrome_visible(false);
    int x0, y0;
    compute_icon_rect(cell, &x0, &y0);
    g_open_app = app_index;
    g_open_cell = cell;
    g_closing = false;
    trans_start(true, cell, app_index, x0, y0);
}

static void start_close(void)
{
    if (g_busy || g_open_app < 0) return;
    g_closing = true;
    shelf_ime_hide();
    int x0, y0;
    compute_icon_rect(g_open_cell, &x0, &y0);
    /* The dismissal card is opaque on its first frame; reveal the home/main
     * screen (the page holding the app icon) underneath it before shrinking,
     * instead of animating over the still-visible app view. */
    if (g_app_view) lv_obj_add_flag(g_app_view, LV_OBJ_FLAG_HIDDEN);
    if (g_wallpaper_refresh_pending) {
        g_wallpaper_refresh_pending = false;
        shelf_ui_refresh_wallpaper();
    }
    trans_start(false, g_open_cell, g_open_app, x0, y0);
}

void shelf_ui_app_gesture(lv_dir_t dir)
{
    if (dir == LV_DIR_BOTTOM) shelf_drawer_open();
    else if (dir == LV_DIR_TOP) start_close();
}

bool shelf_ui_is_closing(void)
{
    return g_closing;
}

void shelf_ui_raise_home_bar(void)
{
    if (g_app_home_hit) lv_obj_move_foreground(g_app_home_hit);
}

static void app_view_gesture_cb(lv_event_t * e)
{
    lv_indev_t * indev = lv_event_get_indev(e);
    if (!indev) return;
    shelf_ui_app_gesture(lv_indev_get_gesture_dir(indev));
}

/* Short press: reboot into HiByOS. Long press: power off. Both hand the next
 * boot back to HiByOS first, so the device does not land in Shelf again. */
static void set_next_boot_stock(void)
{
    static const char * paths[] = {
        "/card/.Firmware/boot_target.txt",
        "/boot_target.txt",
    };
    for (size_t i = 0; i < sizeof(paths) / sizeof(paths[0]); i++) {
        FILE * f = fopen(paths[i], "w");
        if (!f) {
            shelf_log("cannot write %s: %s", paths[i], strerror(errno));
            continue;
        }
        fputs("stock\n", f);
        fflush(f);
        fsync(fileno(f));
        fclose(f);
        shelf_log("next boot target: stock (%s)", paths[i]);
        sync();
        return;
    }
    shelf_log("could not write the next-boot marker");
    sync();
}

static void power_action_cb(lv_event_t * e)
{
    lv_event_code_t code = lv_event_get_code(e);
    set_next_boot_stock();
#ifndef HOST_PREVIEW
    if (code == LV_EVENT_LONG_PRESSED) {
        shelf_log("power off requested");
        shelf_power_shutdown();
    } else {
        shelf_log("reboot to HiByOS requested");
        reboot(RB_AUTOBOOT);
    }
#else
    shelf_log("preview: power action %d (reboot suppressed)", (int) code);
#endif
}

static void home_control_center_cb(lv_event_t * e)
{
    lv_event_stop_bubbling(e);
    shelf_drawer_open();
}

static void input_activity_cb(lv_event_t * e)
{
    if (lv_event_get_code(e) == LV_EVENT_DELETE) return;
    shelf_power_activity();
}

static void screen_catcher_cb(lv_event_t * e)
{
    (void) e;
    shelf_power_activity();
    ui_screen_set(true);
}

static void ui_refresh_pause(bool pause)
{
    if (!g_disp) return;
    lv_timer_t * rt = lv_display_get_refr_timer(g_disp);
    if (!rt) return;
    if (pause) {
        lv_timer_pause(rt);
        g_refr_paused = true;
    } else {
        lv_timer_resume(rt);
        g_refr_paused = false;
    }
}

static void ui_screen_set(bool on)
{
    bool was_on = shelf_power_screen_is_on();
    shelf_power_screen_set(on);
    if (!on) {
        if (shelf_drawer_is_open()) shelf_drawer_close();
        /* Fade out whatever is currently on screen:
         * - already locked: keep the lockscreen visible (hiding it exposed the
         *   home/app underneath for a frame);
         * - unlocked (home/app): do NOT pop the lockscreen up during the fade,
         *   it will appear on wake once the session is locked.
         * The transparent catcher sits on top purely to swallow touches. */
        bool keep_lockscreen = was_on && shelf_lockscreen_enabled_get() &&
                               shelf_lockscreen_is_locked();
        if (was_on && shelf_lockscreen_enabled_get())
            shelf_lockscreen_set_locked(true);
        shelf_lockscreen_show(keep_lockscreen);
        if (g_screen_off_catcher) {
            lv_obj_remove_flag(g_screen_off_catcher, LV_OBJ_FLAG_HIDDEN);
            lv_obj_move_foreground(g_screen_off_catcher);
        }
    } else {
        shelf_lockscreen_show(shelf_lockscreen_is_locked());
        if (g_screen_off_catcher)
            lv_obj_add_flag(g_screen_off_catcher, LV_OBJ_FLAG_HIDDEN);
    }
    if (!on) {
        g_resume_pending = false;
        return;
    }
    if (was_on) return;
    /* Screen-off pauses LVGL's refresh timer (see power_timer_cb).  On wake,
     * first give the panel a short moment to finish unblanking before rendering
     * and panning again, then invalidate so the first refreshed frame is the
     * real wake UI. */
    g_refr_frame_flushed = false;
    if (g_refr_paused) {
        g_resume_pending = true;
        g_resume_start = lv_tick_get();
    } else if (g_disp) {
        lv_obj_invalidate(lv_screen_active());
    }
}

static void show_toast(const char * text, uint32_t ms)
{
    if (!g_toast || !g_toast_label) return;
    lv_label_set_text(g_toast_label, text ? text : "");
    lv_obj_remove_flag(g_toast, LV_OBJ_FLAG_HIDDEN);
    lv_obj_move_foreground(g_toast);
    g_toast_visible = true;
    g_toast_start = lv_tick_get();
    g_toast_ms = ms ? ms : 2000;
}

static void run_target_action(int action)
{
    shelf_bt_state_t st;
    shelf_bt_get_state(&st);
    if (st.dac_mode) return;
    if (action == 0) shelf_audio_command("toggle");
    else if (action == 1) shelf_audio_command("next");
    else if (action == 2) shelf_audio_command("prev");
}

static bool ui_usb_dac_media_usage(shelf_key_action_t action, uint16_t * usage)
{
    switch (action) {
    case SHELF_ACT_PLAY_PAUSE: *usage = SHELF_HID_USAGE_PLAY_PAUSE; return true;
    case SHELF_ACT_NEXT: *usage = SHELF_HID_USAGE_NEXT; return true;
    case SHELF_ACT_PREV: *usage = SHELF_HID_USAGE_PREV; return true;
    case SHELF_ACT_SEEK_FWD: *usage = SHELF_HID_USAGE_FF; return true;
    case SHELF_ACT_SEEK_BACK: *usage = SHELF_HID_USAGE_REW; return true;
    default: return false;
    }
}

static void ui_key_event_cb(const shelf_key_event_t * ev, void * user)
{
    (void) user;
    if (!ev) return;
    shelf_power_activity();
    bool usb_dac = shelf_mtp_usb_dac_active();
    /* While the screen is off any key only wakes it and is consumed, except
     * media keys in USB DAC mode: those control the PC without waking R1. */
    if (!shelf_power_screen_is_on()) {
        uint16_t usage;
        if (usb_dac && ui_usb_dac_media_usage(ev->action, &usage)) {
            (void) shelf_usb_hid_send_consumer(usage);
            return;
        }
        ui_screen_set(true);
        return;
    }
    switch (ev->action) {
    case SHELF_ACT_PLAY_PAUSE:
    case SHELF_ACT_NEXT:
    case SHELF_ACT_PREV: {
        if (usb_dac) {
            uint16_t usage;
            if (ui_usb_dac_media_usage(ev->action, &usage))
                (void) shelf_usb_hid_send_consumer(usage);
            break;
        }
        if (ev->avrcp) {
            int mapped = ev->action == SHELF_ACT_PLAY_PAUSE ? 0 :
                         ev->action == SHELF_ACT_NEXT ? 1 : 2;
            shelf_bt_post_avrcp_action(mapped);
            break;
        }
        if (shelf_media_is_active()) {
            if (ev->action == SHELF_ACT_PLAY_PAUSE) shelf_media_toggle_pause();
            else if (ev->action == SHELF_ACT_NEXT) shelf_media_next();
            else shelf_media_prev();
            break;
        }
        if (shelf_dlna_is_playing()) {
            if (ev->action == SHELF_ACT_PLAY_PAUSE) shelf_dlna_toggle_pause();
            break;
        }
        shelf_bt_state_t st;
        shelf_bt_get_state(&st);
        if (st.dac_mode && !st.dac_audio_suspended) {
            int dir = ev->action == SHELF_ACT_PLAY_PAUSE ? 0 :
                      ev->action == SHELF_ACT_NEXT ? 1 : -1;
            shelf_bt_dac_control(dir);
            break;
        }
        if (ev->action == SHELF_ACT_PLAY_PAUSE) shelf_audio_command("toggle");
        else if (ev->action == SHELF_ACT_NEXT) shelf_audio_command("next");
        else shelf_audio_command("prev");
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
    case SHELF_ACT_SCREEN_TOGGLE:
        ui_screen_set(!shelf_power_screen_is_on());
        break;
    case SHELF_ACT_POWER_OFF:
        shelf_log("keys: power off requested");
        set_next_boot_stock();
        shelf_power_shutdown();
        break;
    case SHELF_ACT_SEEK_FWD:
    case SHELF_ACT_SEEK_BACK: {
        if (usb_dac) {
            uint16_t usage;
            if (ui_usb_dac_media_usage(ev->action, &usage))
                (void) shelf_usb_hid_send_consumer(usage);
            break;
        }
        int steps = ev->repeat > 0 ? ev->repeat : 1;
        int delta = 3000 * steps * (ev->action == SHELF_ACT_SEEK_FWD ? 1 : -1);
        shelf_audio_command("seek_rel %d", delta);
        show_toast(ev->action == SHELF_ACT_SEEK_FWD ? "快进" : "快退", 900);
        break;
    }
    default:
        break;
    }
}

static bool ui_take_screenshot(void)
{
    if (!g_scr) return false;
    lv_draw_buf_t * snap = lv_snapshot_take(g_scr, LV_COLOR_FORMAT_RGB565);
    if (!snap || !snap->data) {
        show_toast("截图失败", 1500);
        return false;
    }
    int w = (int) snap->header.w;
    int h = (int) snap->header.h;
    uint32_t stride = snap->header.stride;
    uint8_t * rgb = (uint8_t *) malloc((size_t) w * (size_t) h * 3u);
    if (!rgb || w <= 0 || h <= 0 || stride < (uint32_t) w * 2u) {
        free(rgb);
        lv_draw_buf_destroy(snap);
        show_toast("截图失败", 1500);
        return false;
    }
    for (int y = 0; y < h; y++) {
        const uint16_t * row = (const uint16_t *) (snap->data + (size_t) y * stride);
        uint8_t * out = rgb + (size_t) y * (size_t) w * 3u;
        for (int x = 0; x < w; x++) {
            uint16_t px = row[x];
            out[x * 3 + 0] = (uint8_t) (((px >> 11) & 0x1f) * 255 / 31);
            out[x * 3 + 1] = (uint8_t) (((px >> 5) & 0x3f) * 255 / 63);
            out[x * 3 + 2] = (uint8_t) ((px & 0x1f) * 255 / 31);
        }
    }
    lv_draw_buf_destroy(snap);

    const char * dir = "/opt/shelf";
    if (access("/card/Pictures", W_OK) == 0) dir = "/card/Pictures";
    else if (access("/card", W_OK) == 0) dir = "/card";
    time_t now = time(NULL);
    struct tm tmv;
    localtime_r(&now, &tmv);
    char stamp[32];
    strftime(stamp, sizeof(stamp), "%Y%m%d-%H%M%S", &tmv);
    char path[256];
    snprintf(path, sizeof(path), "%s/screenshot-%s.png", dir, stamp);
    shelf_log("screenshot: writing %s (%dx%d)", path, w, h);
    unsigned char * png = NULL;
    size_t png_size = 0;
    unsigned err = lodepng_encode24(&png, &png_size, rgb, (unsigned) w, (unsigned) h);
    free(rgb);
    if (err || !png) {
        free(png);
        shelf_log("screenshot: encode failed %u %s", err, lodepng_error_text(err));
        show_toast("截图失败", 1500);
        return false;
    }
    FILE * f = fopen(path, "wb");
    bool ok = f && fwrite(png, 1, png_size, f) == png_size;
    if (f && fclose(f) != 0) ok = false;
    free(png);
    if (!ok) {
        unlink(path);
        shelf_log("screenshot: write failed %s", path);
        show_toast("截图失败", 1500);
        return false;
    }
    shelf_log("screenshot: saved %s (%u bytes)", path, (unsigned) png_size);
    show_toast("截图已保存", 1600);
    return true;
}

#ifdef HOST_PREVIEW
void shelf_preview_screenshot(void)
{
    (void) ui_take_screenshot();
}
#endif

static void keys_timer_cb(lv_timer_t * timer)
{
    (void) timer;
    shelf_keys_poll(lv_tick_get(), ui_key_event_cb, NULL);
    if (shelf_keys_take_screenshot_request()) ui_take_screenshot();
    int action;
    while (shelf_bt_take_avrcp_action(&action)) run_target_action(action);
}

static void build_battery_widget(void)
{
    /* Home status bar only: app views cover g_scr, so system status does not
     * float over app headers. */
    g_batt_group = new_obj(g_scr, 370, 8, 98, 28);
    lv_obj_clear_flag(g_batt_group, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_flag(g_batt_group, LV_OBJ_FLAG_HIDDEN);

    lv_obj_t * shell = new_obj(g_batt_group, 0, 5, 36, 18);
    lv_obj_clear_flag(shell, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_border_width(shell, 2, 0);
    lv_obj_set_style_border_color(shell, lv_color_hex(0xF2F0F8), 0);
    lv_obj_set_style_border_opa(shell, 215, 0);
    lv_obj_set_style_radius(shell, 5, 0);
    lv_obj_set_style_bg_opa(shell, LV_OPA_TRANSP, 0);
    lv_obj_t * nub = new_obj(g_batt_group, 36, 10, 3, 8);
    lv_obj_clear_flag(nub, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_bg_color(nub, lv_color_hex(0xF2F0F8), 0);
    lv_obj_set_style_bg_opa(nub, 215, 0);
    lv_obj_set_style_radius(nub, 1, 0);
    g_batt_fill = new_obj(shell, 2, 2, 2, 10);
    lv_obj_clear_flag(g_batt_fill, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_radius(g_batt_fill, 2, 0);
    lv_obj_set_style_bg_color(g_batt_fill, lv_color_hex(0xF2F0F8), 0);
    lv_obj_set_style_bg_opa(g_batt_fill, LV_OPA_COVER, 0);
    g_batt_bolt = lv_line_create(shell);
    lv_line_set_points(g_batt_bolt, g_batt_bolt_pts, 6);
    lv_obj_set_pos(g_batt_bolt, 10, 1);
    lv_obj_set_size(g_batt_bolt, 16, 16);
    lv_obj_clear_flag(g_batt_bolt, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_line_width(g_batt_bolt, 2, 0);
    lv_obj_set_style_line_color(g_batt_bolt, lv_color_white(), 0);
    lv_obj_set_style_line_rounded(g_batt_bolt, true, 0);
    lv_obj_add_flag(g_batt_bolt, LV_OBJ_FLAG_HIDDEN);
    g_batt_label = lv_label_create(g_batt_group);
    if (g_font_18) lv_obj_set_style_text_font(g_batt_label, g_font_18, 0);
    else if (g_font_14) lv_obj_set_style_text_font(g_batt_label, g_font_14, 0);
    lv_obj_set_style_text_color(g_batt_label, lv_color_hex(0xF2F0F8), 0);
    lv_obj_set_pos(g_batt_label, 42, 3);
    lv_obj_set_width(g_batt_label, 56);
    lv_label_set_text(g_batt_label, "");
}

static void refresh_battery_ui(const shelf_battery_state_t * st)
{
    if (!g_batt_group) return;
    if (!st || !st->present || st->percent < 0) {
        lv_obj_add_flag(g_batt_group, LV_OBJ_FLAG_HIDDEN);
        return;
    }
    if (g_home_edit_mode) lv_obj_add_flag(g_batt_group, LV_OBJ_FLAG_HIDDEN);
    else lv_obj_remove_flag(g_batt_group, LV_OBJ_FLAG_HIDDEN);
    int pct = st->percent;
    if (pct < 0) pct = 0;
    if (pct > 100) pct = 100;
    int w = pct * 26 / 100;
    if (pct > 0 && w < 2) w = 2;
    if (w > 26) w = 26;
    lv_obj_set_width(g_batt_fill, w);
    uint32_t col = (st->charging || st->full) ? 0x34C759 :
                   pct < 10 ? 0xE5484D : 0xE8ECF5;
    lv_obj_set_style_bg_color(g_batt_fill, lv_color_hex(col), 0);
    lv_obj_set_style_text_color(g_batt_label, lv_color_hex(col), 0);
    if (g_batt_bolt) {
        if (st->charging && !st->full) {
            lv_obj_remove_flag(g_batt_bolt, LV_OBJ_FLAG_HIDDEN);
            lv_obj_move_foreground(g_batt_bolt);
        } else {
            lv_obj_add_flag(g_batt_bolt, LV_OBJ_FLAG_HIDDEN);
        }
    }
    char buf[32];
    if (st->full) snprintf(buf, sizeof(buf), "100%%");
    else snprintf(buf, sizeof(buf), "%d%%", pct);
    lv_label_set_text(g_batt_label, buf);
    if (st->charging && st->percent <= 100) {
        /* Keep the percentage compact; the green fill/text marks charging. */
    }
}

static void cc_pull_strip_cb(lv_event_t * e)
{
    lv_event_code_t code = lv_event_get_code(e);
    lv_indev_t * indev = lv_event_get_indev(e);
    if (!indev) return;
    lv_point_t p;
    lv_indev_get_point(indev, &p);
    if (code == LV_EVENT_PRESSED) {
        g_cc_pull_x0 = p.x;
        g_cc_pull_y0 = p.y;
        g_cc_pull_fired = false;
    } else if (code == LV_EVENT_PRESSING) {
        if (g_cc_pull_fired || shelf_drawer_is_open()) return;
        int dy = p.y - g_cc_pull_y0;
        int dx = p.x - g_cc_pull_x0;
        if (dy >= 14 && dy > abs(dx)) {
            g_cc_pull_fired = true;
            shelf_drawer_open();
        }
    } else if (code == LV_EVENT_RELEASED || code == LV_EVENT_PRESS_LOST) {
        g_cc_pull_fired = false;
    }
}

static void build_global_status(void)
{
    build_battery_widget();

    /* Global top-edge pull-down trigger for Control Center (hidden during edit mode). */
    g_cc_pull_strip = new_obj(lv_layer_top(), 0, 0, SHELF_W, 36);
    lv_obj_add_flag(g_cc_pull_strip, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(g_cc_pull_strip, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_set_style_bg_opa(g_cc_pull_strip, LV_OPA_TRANSP, 0);
    lv_obj_add_event_cb(g_cc_pull_strip, cc_pull_strip_cb, LV_EVENT_PRESSED, NULL);
    lv_obj_add_event_cb(g_cc_pull_strip, cc_pull_strip_cb, LV_EVENT_PRESSING, NULL);
    lv_obj_add_event_cb(g_cc_pull_strip, cc_pull_strip_cb, LV_EVENT_RELEASED, NULL);
    lv_obj_add_event_cb(g_cc_pull_strip, cc_pull_strip_cb, LV_EVENT_PRESS_LOST, NULL);

    g_toast = new_obj(lv_layer_top(), 130, 46, 220, 38);
    lv_obj_clear_flag(g_toast, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_bg_color(g_toast, lv_color_hex(0x1C2436), 0);
    lv_obj_set_style_bg_opa(g_toast, 242, 0);
    lv_obj_set_style_radius(g_toast, 19, 0);
    lv_obj_set_style_border_width(g_toast, 1, 0);
    lv_obj_set_style_border_color(g_toast, lv_color_white(), 0);
    lv_obj_set_style_border_opa(g_toast, 32, 0);
    lv_obj_add_flag(g_toast, LV_OBJ_FLAG_HIDDEN);
    g_toast_label = lv_label_create(g_toast);
    if (g_font_14) lv_obj_set_style_text_font(g_toast_label, g_font_14, 0);
    lv_obj_set_style_text_color(g_toast_label, lv_color_white(), 0);
    lv_label_set_text(g_toast_label, "");
    lv_obj_center(g_toast_label);

    g_screen_off_catcher = new_obj(lv_layer_top(), 0, 0, SHELF_W, SHELF_H);
    lv_obj_add_flag(g_screen_off_catcher, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(g_screen_off_catcher, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_event_cb(g_screen_off_catcher, screen_catcher_cb, LV_EVENT_PRESSED, NULL);
    lv_obj_add_flag(g_screen_off_catcher, LV_OBJ_FLAG_HIDDEN);
}

static void show_app_view(int app_index)
{
    shelf_wps_overlay_destroy();
    if (g_current_ops && g_current_ops->destroy)
        g_current_ops->destroy();
    g_current_ops = NULL;
    if (g_app_view) {
        lv_obj_delete(g_app_view);
        g_app_view = NULL;
        g_app_home_hit = NULL;
    }
    const shelf_app_t * app = &g_apps[app_index];

    g_app_view = new_obj(g_scr, 0, 0, SHELF_W, SHELF_H);
    lv_obj_add_flag(g_app_view, LV_OBJ_FLAG_CLICKABLE);
    /* This view is the gesture sink for app content and the bottom home
     * indicator. Without clearing the default bubble flag the gesture is
     * forwarded past it to the screen, so swipe-up never reaches its handler. */
    lv_obj_clear_flag(g_app_view, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_set_style_bg_color(g_app_view, lv_color_hex(shade(app->color, 36)), 0);
    lv_obj_set_style_bg_grad_color(g_app_view, lv_color_hex(0x070A10), 0);
    lv_obj_set_style_bg_grad_dir(g_app_view, LV_GRAD_DIR_VER, 0);
    lv_obj_set_style_bg_opa(g_app_view, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(g_app_view, 0, 0);
    lv_obj_add_event_cb(g_app_view, app_view_gesture_cb, LV_EVENT_GESTURE, NULL);

    const shelf_app_ops_t * ops = shelf_app_ops_find(app->id);
    if (!ops && app->type == SHELF_APP_TYPE_MINIAPP) ops = shelf_miniapp_ops();
    if (!ops && app->type == SHELF_APP_TYPE_EXTERNAL && app->exec[0])
        ops = shelf_external_app_ops();
    if (ops) {
        g_current_ops = ops;
        ops->create(g_app_view, app);
    } else {
        lv_obj_t * art = create_art(g_app_view, app, 28, 56);
        (void) art;

        lv_obj_t * title = lv_label_create(g_app_view);
        lv_label_set_text(title, app->name);
        if (g_font_30) lv_obj_set_style_text_font(title, g_font_30, 0);
        lv_obj_set_style_text_color(title, lv_color_white(), 0);
        lv_obj_set_pos(title, 132, 68);

        lv_obj_t * subtitle = lv_label_create(g_app_view);
        lv_label_set_text(subtitle, "Shelf 预览 · 演示页面");
        if (g_font_14) lv_obj_set_style_text_font(subtitle, g_font_14, 0);
        lv_obj_set_style_text_color(subtitle, lv_color_hex(0xB8C0CF), 0);
        lv_obj_set_pos(subtitle, 134, 114);

        lv_obj_t * card = new_obj(g_app_view, 32, 220, SHELF_W - 64, 240);
        lv_obj_set_style_bg_color(card, lv_color_white(), 0);
        lv_obj_set_style_bg_opa(card, 16, 0);
        lv_obj_set_style_radius(card, 28, 0);
        lv_obj_set_style_border_width(card, 1, 0);
        lv_obj_set_style_border_color(card, lv_color_white(), 0);
        lv_obj_set_style_border_opa(card, 22, 0);

        lv_obj_t * big = lv_label_create(card);
        lv_label_set_text(big, app->name);
        if (g_font_30) lv_obj_set_style_text_font(big, g_font_30, 0);
        lv_obj_set_style_text_color(big, lv_color_white(), 0);
        lv_obj_align(big, LV_ALIGN_CENTER, 0, -18);

        lv_obj_t * small = lv_label_create(card);
        lv_label_set_text(small, "应用内容待接入");
        if (g_font_14) lv_obj_set_style_text_font(small, g_font_14, 0);
        lv_obj_set_style_text_color(small, lv_color_hex(0xB9C2D2), 0);
        lv_obj_align(small, LV_ALIGN_CENTER, 0, 30);
    }

    /* The home pill is a swipe-up gesture target only. Tapping the bottom
     * must not dismiss the app; keep the gesture zone below the app's own
     * bottom controls so it cannot swallow their taps. */
    lv_obj_t * hit = new_obj(g_app_view, (SHELF_W - 160) / 2, 770, 160, 30);
    g_app_home_hit = hit;
    lv_obj_add_flag(hit, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(hit, app_view_gesture_cb, LV_EVENT_GESTURE, NULL);

    lv_obj_t * bar = new_obj(hit, (160 - 120) / 2, 14, 120, 5);
    lv_obj_clear_flag(bar, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_bg_color(bar, lv_color_hex(0x817B86), 0);
    lv_obj_set_style_bg_opa(bar, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(bar, 1, 0);
    lv_obj_set_style_border_color(bar, lv_color_hex(0x8E8E93), 0);
    lv_obj_set_style_border_opa(bar, 80, 0);
    lv_obj_set_style_radius(bar, 3, 0);
    (void) g_home_bar;
}

/* ---------------------------------------------------------------- drag / reorder */

static bool home_app_rect_occupied(int page, int col, int row, int cw, int ch)
{
    for (int i = 0; i < g_app_count; i++) {
        if (g_app_pos_page[i] != page) continue;
        int s = g_app_pos_slot[i];
        if (s < 0 || s >= SHELF_PAGE_SIZE) continue;
        int ac = s % SHELF_GRID_COLS;
        int ar = s / SHELF_GRID_COLS;
        if (ac >= col && ac < col + cw && ar >= row && ar < row + ch)
            return true;
    }
    return false;
}

static bool home_slot_occupied(int page, int slot, int ignore_app)
{
    if (slot < 0 || slot >= SHELF_PAGE_SIZE) return true;
    int col = slot % SHELF_GRID_COLS;
    int row = slot / SHELF_GRID_COLS;
    if (shelf_widgets_cell_occupied(page, col, row, -1)) return true;
    for (int i = 0; i < g_app_count; i++) {
        if (i == ignore_app) continue;
        if (g_app_pos_page[i] == page && g_app_pos_slot[i] == slot) return true;
    }
    return false;
}

static void home_preview_slot(bool show, int col, int row, int cw, int ch, bool valid)
{
    if (!g_scr) return;
    if (!show) {
        if (g_drop_preview) lv_obj_add_flag(g_drop_preview, LV_OBJ_FLAG_HIDDEN);
        return;
    }
    if (!g_drop_preview) {
        g_drop_preview = new_obj(g_scr, 0, 0, CELL_W - 8, ROW_PITCH - 12);
        lv_obj_clear_flag(g_drop_preview, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_set_style_radius(g_drop_preview, 24, 0);
        lv_obj_set_style_border_width(g_drop_preview, 2, 0);
    }
    int px = GRID_X + col * CELL_W;
    int py = TV_Y + GRID_Y + row * ROW_PITCH;
    int pw = cw * CELL_W - 8;
    int ph = ch * ROW_PITCH - 12;
    lv_obj_set_pos(g_drop_preview, px, py);
    lv_obj_set_size(g_drop_preview, pw, ph);
    if (valid) {
        lv_obj_set_style_bg_color(g_drop_preview, lv_color_hex(0xE8DEF8), 0);
        lv_obj_set_style_bg_opa(g_drop_preview, 68, 0);
        lv_obj_set_style_border_color(g_drop_preview, lv_color_white(), 0);
        lv_obj_set_style_border_opa(g_drop_preview, 175, 0);
    } else {
        lv_obj_set_style_bg_color(g_drop_preview, lv_color_hex(0xE5484D), 0);
        lv_obj_set_style_bg_opa(g_drop_preview, 58, 0);
        lv_obj_set_style_border_color(g_drop_preview, lv_color_hex(0xFF6B6B), 0);
        lv_obj_set_style_border_opa(g_drop_preview, 195, 0);
    }
    lv_obj_remove_flag(g_drop_preview, LV_OBJ_FLAG_HIDDEN);
    /* Keep preview behind floating dragged object, above tileview. */
    if (g_tileview) {
        int ti = lv_obj_get_index(g_tileview);
        lv_obj_move_to_index(g_drop_preview, ti + 1);
    }
}

static void home_goto_page_cb(int page, bool anim)
{
    if (!g_tileview || page < 0 || page >= g_page_count) return;
    g_active_page = page;
    lv_tileview_set_tile_by_index(g_tileview, (uint32_t) page, 0,
                                  anim ? LV_ANIM_ON : LV_ANIM_OFF);
    update_dots(page);
}

static void home_widget_toast_cb(const char * msg)
{
    if (msg && msg[0]) show_toast(msg, 1200);
}

static void home_enter_edit_cb(void)
{
    if (!g_busy && !g_home_edit_mode) home_set_edit_mode(true);
}

static void home_cancel_floating_drag(void)
{
    if (g_floating_cell_obj) {
        lv_anim_delete(g_floating_cell_obj, NULL);
        lv_obj_delete(g_floating_cell_obj);
        g_floating_cell_obj = NULL;
    }
    if (g_drop_preview) lv_obj_add_flag(g_drop_preview, LV_OBJ_FLAG_HIDDEN);
    g_dragging = false;
    g_drag_animating = false;
    g_drag_cell = NULL;
    g_drag_edge_dir = 0;
}

static void home_layout_save(void)
{
    char path[512], tmp[540];
    shelf_path(path, sizeof(path), "/home_layout.cfg");
    snprintf(tmp, sizeof(tmp), "%s.tmp", path);
    FILE * f = fopen(tmp, "w");
    if (!f) return;
    fprintf(f, "# shelf home icon layout\n");
    for (int i = 0; i < g_app_count; i++)
        fprintf(f, "%s=%d,%d\n", g_apps[i].id, g_app_pos_page[i], g_app_pos_slot[i]);
    fflush(f);
    fclose(f);
    rename(tmp, path);
}

static void home_layout_load(void)
{
    if (g_layout_loaded) return;
    g_layout_loaded = true;
    shelf_widgets_load();
    for (int i = 0; i < SHELF_MAX_APPS; i++) {
        g_app_pos_page[i] = -1;
        g_app_pos_slot[i] = -1;
    }
    bool need_resave = false;
    char path[512];
    shelf_path(path, sizeof(path), "/home_layout.cfg");
    FILE * f = fopen(path, "r");
    if (f) {
        char line[128];
        while (fgets(line, sizeof(line), f)) {
            char * nl = strpbrk(line, "\r\n");
            if (nl) *nl = '\0';
            if (!line[0] || line[0] == '#') continue;
            char * eq = strchr(line, '=');
            if (!eq) continue;
            *eq = '\0';
            int idx = shelf_app_find(line);
            int p = -1, s = -1;
            if (idx >= 0 && sscanf(eq + 1, "%d,%d", &p, &s) == 2 &&
                p >= 0 && p < SHELF_MAX_PAGES && s >= 0 && s < SHELF_PAGE_SIZE) {
                if (!home_slot_occupied(p, s, idx)) {
                    g_app_pos_page[idx] = p;
                    g_app_pos_slot[idx] = s;
                } else {
                    need_resave = true;
                }
            }
        }
        fclose(f);
    }
    /* Assign default free slots for any unplaced or widget-conflicting apps */
    for (int i = 0; i < g_app_count; i++) {
        if (g_app_pos_page[i] >= 0) continue;
        bool placed = false;
        for (int p = 0; p < SHELF_MAX_PAGES && !placed; p++) {
            for (int s = 0; s < SHELF_PAGE_SIZE && !placed; s++) {
                if (!home_slot_occupied(p, s, i)) {
                    g_app_pos_page[i] = p;
                    g_app_pos_slot[i] = s;
                    placed = true;
                }
            }
        }
        need_resave = true;
    }
    if (need_resave) home_layout_save();
}

static int home_drag_edge_cb(int dir)
{
    if (!g_tileview || dir == 0) return g_active_page;
    int next = g_active_page + dir;
    if (next < 0) return g_active_page;
    if (next >= SHELF_MAX_PAGES) return g_active_page;
    if (next >= g_page_count) {
        g_tiles[next] = lv_tileview_add_tile(g_tileview, (uint8_t) next, 0, LV_DIR_HOR);
        lv_obj_set_style_bg_opa(g_tiles[next], LV_OPA_TRANSP, 0);
        lv_obj_set_style_border_width(g_tiles[next], 0, 0);
        lv_obj_set_style_radius(g_tiles[next], 0, 0);
        lv_obj_set_style_pad_all(g_tiles[next], 0, 0);
        lv_obj_clear_flag(g_tiles[next], LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_add_flag(g_tiles[next], LV_OBJ_FLAG_CLICKABLE);
        g_page_count = next + 1;
        build_dots();
    }
    g_active_page = next;
    lv_tileview_set_tile_by_index(g_tileview, (uint32_t) g_active_page, 0, LV_ANIM_ON);
    update_dots(g_active_page);
    return g_active_page;
}

static void home_widget_drag_state_cb(bool dragging)
{
    g_dragging = dragging;
    if (g_tileview) {
        if (dragging) lv_obj_clear_flag(g_tileview, LV_OBJ_FLAG_SCROLLABLE);
        else lv_obj_add_flag(g_tileview, LV_OBJ_FLAG_SCROLLABLE);
    }
}

static void home_widget_drop_rebuild_cb(int page)
{
    rebuild_home_pages(page);
}

static void app_anim_x_cb(void * var, int32_t v)
{
    lv_obj_set_x((lv_obj_t *) var, v);
}

static void app_anim_y_cb(void * var, int32_t v)
{
    lv_obj_set_y((lv_obj_t *) var, v);
}

static void app_snap_done_cb(lv_anim_t * a)
{
    (void) a;
    if (!g_drag_animating) return;
    int final_page = g_snap_final_page;
    /* rebuild_home_pages calls home_cancel_floating_drag() first, deleting the floating obj cleanly. */
    rebuild_home_pages(final_page);
}

static void app_center_to_grid(int obj_x, int obj_y, int * out_col, int * out_row)
{
    int cx = obj_x + CELL_W / 2;
    int cy = obj_y + CELL_H / 2;
    int col = (cx - GRID_X) / CELL_W;
    int row = (cy - TV_Y - GRID_Y) / ROW_PITCH;
    if (col < 0) col = 0;
    if (col >= SHELF_GRID_COLS) col = SHELF_GRID_COLS - 1;
    if (row < 0) row = 0;
    if (row >= SHELF_GRID_ROWS) row = SHELF_GRID_ROWS - 1;
    *out_col = col;
    *out_row = row;
}

static void drag_start(shelf_cell_t * cell)
{
    if (!cell || cell->page < 0 || g_dragging || g_drag_animating) return;
    lv_indev_t * indev = lv_indev_active();
    if (!indev) return;
    lv_point_t p;
    lv_indev_get_point(indev, &p);
    lv_area_t ca;
    lv_obj_get_coords(cell->obj, &ca);
    cell->grab.x = p.x - ca.x1;
    cell->grab.y = p.y - (ca.y1 - 6);
    cell->moved = false;
    g_drag_cell = cell;
    g_floating_cell_obj = cell->obj;
    g_drag_orig_page = cell->page;
    g_drag_orig_slot = cell->slot;
    g_drag_target_page = cell->page;
    g_drag_edge_dir = 0;
    g_drag_edge_next_tick = 0;
    g_dragging = true;
    g_suppress_click_until = lv_tick_get() + 600;
    shelf_log("drag start %s (page %d slot %d)", g_apps[cell->app].id, cell->page, cell->slot);
    lv_obj_clear_flag(g_tileview, LV_OBJ_FLAG_SCROLLABLE);
    /* Float dragged icon onto screen layer (tracked in g_floating_cell_obj so it is always cleaned). */
    lv_obj_set_parent(cell->obj, g_scr);
    lv_obj_set_pos(cell->obj, ca.x1, ca.y1 - 6);
    lv_obj_set_style_border_width(cell->obj, 2, 0);
    lv_obj_set_style_border_color(cell->obj, lv_color_hex(0xE8DEF8), 0);
    lv_obj_set_style_border_opa(cell->obj, 220, 0);
    lv_obj_set_style_radius(cell->obj, 24, 0);
    home_preview_slot(true, cell->slot % SHELF_GRID_COLS, cell->slot / SHELF_GRID_COLS, 1, 1, true);
    lv_obj_move_foreground(cell->obj);
}

static void drag_move(shelf_cell_t * cell)
{
    if (!g_dragging || cell != g_drag_cell || !g_floating_cell_obj) return;
    lv_indev_t * indev = lv_indev_active();
    if (!indev) return;
    lv_point_t p;
    lv_indev_get_point(indev, &p);
    int nx = p.x - cell->grab.x;
    int ny = p.y - cell->grab.y;
    int old_x = lv_obj_get_x(g_floating_cell_obj);
    int old_y = lv_obj_get_y(g_floating_cell_obj);
    if (abs(nx - old_x) > 4 || abs(ny - old_y) > 4) cell->moved = true;
    lv_obj_set_pos(g_floating_cell_obj, nx, ny);

    int col = 0, row = 0;
    app_center_to_grid(nx, ny, &col, &row);
    bool valid = !shelf_widgets_cell_occupied(g_drag_target_page, col, row, -1);
    home_preview_slot(true, col, row, 1, 1, valid);

    /* Cross-page edge dwell detection (wrap-safe: 600ms initial, 1000ms between flips). */
    int dir = (p.x < 46) ? -1 : (p.x > SHELF_W - 46 ? 1 : 0);
    if (dir != 0) {
        uint32_t now = lv_tick_get();
        if (dir != g_drag_edge_dir) {
            g_drag_edge_dir = dir;
            g_drag_edge_next_tick = now + 600;
        } else if ((int32_t) (now - g_drag_edge_next_tick) >= 0) {
            g_drag_target_page = home_drag_edge_cb(dir);
            bool valid2 = !shelf_widgets_cell_occupied(g_drag_target_page, col, row, -1);
            home_preview_slot(true, col, row, 1, 1, valid2);
            g_drag_edge_next_tick = now + 1000;
        }
    } else {
        g_drag_edge_dir = 0;
    }
}

static void drag_end(shelf_cell_t * cell, bool dropped)
{
    if (!g_dragging || cell != g_drag_cell || !g_floating_cell_obj) return;

    int app_idx = cell->app;
    int old_page = g_drag_orig_page;
    int old_slot = g_drag_orig_slot;
    int target_page = g_drag_target_page >= 0 ? g_drag_target_page : old_page;

    int cur_x = lv_obj_get_x(g_floating_cell_obj);
    int cur_y = lv_obj_get_y(g_floating_cell_obj);
    int col = old_slot % SHELF_GRID_COLS;
    int row = old_slot / SHELF_GRID_COLS;
    if (dropped) app_center_to_grid(cur_x, cur_y, &col, &row);
    int target_slot = row * SHELF_GRID_COLS + col;

    home_preview_slot(false, 0, 0, 0, 0, false);

    bool blocked = !dropped || shelf_widgets_cell_occupied(target_page, col, row, -1);
    int final_page = old_page;
    int final_slot = old_slot;

    if (!blocked) {
        final_page = target_page;
        final_slot = target_slot;
        if (target_page != old_page || target_slot != old_slot) {
            int occupant = -1;
            for (int i = 0; i < g_app_count; i++) {
                if (i == app_idx) continue;
                if (g_app_pos_page[i] == target_page && g_app_pos_slot[i] == target_slot) {
                    occupant = i;
                    break;
                }
            }
            g_app_pos_page[app_idx] = target_page;
            g_app_pos_slot[app_idx] = target_slot;
            if (occupant >= 0) {
                g_app_pos_page[occupant] = old_page;
                g_app_pos_slot[occupant] = old_slot;
                /* If swapping on the same page, animate the displaced icon smoothly too. */
                if (target_page == old_page) {
                    for (int ci = 0; ci < g_page_count_cells[old_page]; ci++) {
                        shelf_cell_t * oc = g_page_cells[old_page][ci];
                        if (oc && oc->app == occupant && oc->obj) {
                            int ox0 = lv_obj_get_x(oc->obj);
                            int oy0 = lv_obj_get_y(oc->obj);
                            int ox1 = GRID_X + (old_slot % SHELF_GRID_COLS) * CELL_W;
                            int oy1 = GRID_Y + (old_slot / SHELF_GRID_COLS) * ROW_PITCH;
                            lv_anim_t aox, aoy;
                            lv_anim_init(&aox);
                            lv_anim_set_var(&aox, oc->obj);
                            lv_anim_set_values(&aox, ox0, ox1);
                            lv_anim_set_duration(&aox, 220);
                            lv_anim_set_path_cb(&aox, lv_anim_path_overshoot);
                            lv_anim_set_exec_cb(&aox, app_anim_x_cb);
                            lv_anim_start(&aox);
                            lv_anim_init(&aoy);
                            lv_anim_set_var(&aoy, oc->obj);
                            lv_anim_set_values(&aoy, oy0, oy1);
                            lv_anim_set_duration(&aoy, 220);
                            lv_anim_set_path_cb(&aoy, lv_anim_path_overshoot);
                            lv_anim_set_exec_cb(&aoy, app_anim_y_cb);
                            lv_anim_start(&aoy);
                            break;
                        }
                    }
                }
            }
            home_layout_save();
        }
    } else {
        if (target_page != old_page) home_goto_page_cb(old_page, true);
        if (dropped) show_toast("该位置已被小组件占用", 1100);
    }

    shelf_log("drag end %s: p%d s%d -> p%d s%d (%s)", g_apps[app_idx].id,
              old_page, old_slot, final_page, final_slot,
              blocked ? "bounce" : "snap");
    g_dragging = false;
    g_drag_cell = NULL;
    g_drag_edge_dir = 0;
    g_suppress_click_until = lv_tick_get() + 450;
    g_snap_final_page = final_page;
    g_drag_animating = true;

    int tx = GRID_X + (final_slot % SHELF_GRID_COLS) * CELL_W;
    int ty = TV_Y + GRID_Y + (final_slot / SHELF_GRID_COLS) * ROW_PITCH;

    lv_anim_t ax;
    lv_anim_init(&ax);
    lv_anim_set_var(&ax, g_floating_cell_obj);
    lv_anim_set_values(&ax, cur_x, tx);
    lv_anim_set_duration(&ax, blocked ? 250 : 220);
    lv_anim_set_path_cb(&ax, lv_anim_path_overshoot);
    lv_anim_set_exec_cb(&ax, app_anim_x_cb);
    lv_anim_start(&ax);

    lv_anim_t ay;
    lv_anim_init(&ay);
    lv_anim_set_var(&ay, g_floating_cell_obj);
    lv_anim_set_values(&ay, cur_y, ty);
    lv_anim_set_duration(&ay, blocked ? 250 : 220);
    lv_anim_set_path_cb(&ay, lv_anim_path_overshoot);
    lv_anim_set_exec_cb(&ay, app_anim_y_cb);
    lv_anim_set_completed_cb(&ay, app_snap_done_cb);
    lv_anim_start(&ay);
}

static void cell_event_cb(lv_event_t * e)
{
    lv_event_code_t code = lv_event_get_code(e);
    shelf_cell_t * cell = (shelf_cell_t *) lv_event_get_user_data(e);
    if (!cell) return;

    if (code == LV_EVENT_PRESSED) {
        lv_indev_t * indev = lv_event_get_indev(e);
        if (indev) {
            lv_point_t pt;
            lv_indev_get_point(indev, &pt);
            g_cell_press_x0 = pt.x;
            g_cell_press_y0 = pt.y;
        }
        g_cell_pull_fired = false;
    } else if (code == LV_EVENT_SHORT_CLICKED) {
        if (g_busy || g_dragging || g_drag_animating || g_cell_pull_fired) return;
        if (lv_tick_get() < g_suppress_click_until) return;
        if (g_home_edit_mode && cell->page == -1) {
            open_dock_picker(cell->slot);
            return;
        }
        if (g_home_edit_mode) return;
        if (cell->app >= 0 && cell->app < g_app_count) start_open(cell, cell->app);
    } else if (code == LV_EVENT_LONG_PRESSED) {
        if (g_busy || g_dragging || g_drag_animating || g_cell_pull_fired) return;
        if (cell->page == -1) {
            home_set_edit_mode(true);
            open_dock_picker(cell->slot);
            return;
        }
        if (cell->page >= 0) drag_start(cell);
    } else if (code == LV_EVENT_PRESSING) {
        if (g_dragging && g_drag_cell == cell) {
            drag_move(cell);
        } else if (!g_dragging && !g_home_edit_mode && !g_cell_pull_fired &&
                   !shelf_drawer_is_open() && cell->page >= 0) {
            lv_indev_t * indev = lv_event_get_indev(e);
            if (indev) {
                lv_point_t pt;
                lv_indev_get_point(indev, &pt);
                int dy = pt.y - g_cell_press_y0;
                int dx = pt.x - g_cell_press_x0;
                if (dy >= 24 && dy > abs(dx) * 2) {
                    g_cell_pull_fired = true;
                    shelf_drawer_open();
                }
            }
        }
    } else if (code == LV_EVENT_RELEASED || code == LV_EVENT_PRESS_LOST) {
        if (g_dragging && g_drag_cell == cell) drag_end(cell, code == LV_EVENT_RELEASED);
        g_cell_pull_fired = false;
    }
}

static void update_dots(int page)
{
    for (int i = 0; i < g_page_count && i < SHELF_MAX_PAGES; i++)
        if (g_dots[i]) lv_obj_set_style_bg_opa(g_dots[i], i == page ? LV_OPA_COVER : 70, 0);
}

static void build_dots(void)
{
    for (int i = 0; i < SHELF_MAX_PAGES; i++) {
        if (g_dots[i]) {
            lv_obj_delete(g_dots[i]);
            g_dots[i] = NULL;
        }
    }
    int total = g_page_count * 8 + (g_page_count - 1) * 4;
    int start = (SHELF_W - total) / 2;
    for (int i = 0; i < g_page_count; i++) {
        lv_obj_t * d = new_obj(g_scr, start + i * 12, DOTS_Y, 8, 8);
        lv_obj_set_style_radius(d, 4, 0);
        lv_obj_set_style_bg_color(d, lv_color_white(), 0);
        lv_obj_set_style_bg_opa(d, i == g_active_page ? LV_OPA_COVER : 70, 0);
        lv_obj_clear_flag(d, LV_OBJ_FLAG_CLICKABLE);
        g_dots[i] = d;
    }
}

static void refresh_dock_edit_rings(void)
{
    for (int i = 0; i < g_dock_count; i++) {
        if (!g_dock_cells[i].obj) continue;
        if (g_home_edit_mode) {
            lv_obj_set_style_border_width(g_dock_cells[i].obj, 2, 0);
            lv_obj_set_style_border_color(g_dock_cells[i].obj, lv_color_hex(0xE8DEF8), 0);
            lv_obj_set_style_border_opa(g_dock_cells[i].obj, 210, 0);
        } else {
            lv_obj_set_style_border_width(g_dock_cells[i].obj, 0, 0);
        }
    }
}

static void rebuild_dock(void)
{
    if (!g_dock) return;
    lv_obj_clean(g_dock);
    char ids[4][32];
    shelf_ui_dock_apps(ids);
    g_dock_count = 0;
    for (int i = 0; i < 4; i++) {
        int idx = shelf_app_find(ids[i]);
        if (idx < 0 && i < g_app_count) idx = i;
        if (idx < 0) continue;
        int slot = g_dock_count++;
        build_cell(g_dock, &g_dock_cells[slot], idx, -1, slot,
                   slot * DOCK_CELL_W, 6, 12, 4, false);
    }
    refresh_dock_edit_rings();
}

static void build_dock(void)
{
    /* Frosted glass Material 3 Dock bar */
    g_dock = new_obj(g_scr, DOCK_X, DOCK_Y, DOCK_W, DOCK_H);
    lv_obj_set_style_bg_color(g_dock, lv_color_hex(0xF2EEF9), 0);
    lv_obj_set_style_bg_opa(g_dock, 72, 0);
    lv_obj_set_style_radius(g_dock, 34, 0);
    lv_obj_set_style_border_width(g_dock, 1, 0);
    lv_obj_set_style_border_color(g_dock, lv_color_white(), 0);
    lv_obj_set_style_border_opa(g_dock, 88, 0);
    lv_obj_set_style_shadow_width(g_dock, 24, 0);
    lv_obj_set_style_shadow_color(g_dock, lv_color_hex(0x0A0D18), 0);
    lv_obj_set_style_shadow_opa(g_dock, 64, 0);
    lv_obj_set_style_shadow_ofs_y(g_dock, 6, 0);
    lv_obj_clear_flag(g_dock, LV_OBJ_FLAG_CLICKABLE);
    rebuild_dock();
}

static void update_clock(void)
{
    time_t now = time(NULL);
    struct tm tm;
    localtime_r(&now, &tm);
    if (tm.tm_year != g_last_year || tm.tm_hour != g_last_hour ||
        tm.tm_min != g_last_minute) {
        g_last_year = tm.tm_year;
        g_last_hour = tm.tm_hour;
        g_last_minute = tm.tm_min;
        char buf[16];
        if (tm.tm_year + 1900 < 2020)
            snprintf(buf, sizeof(buf), "--:--");
        else
            snprintf(buf, sizeof(buf), "%02d:%02d", tm.tm_hour, tm.tm_min);
        if (g_time_label) lv_label_set_text(g_time_label, buf);
    }
}

static void power_timer_cb(lv_timer_t * t)
{
    (void) t;
    shelf_power_poll();
    if (g_resume_pending && lv_tick_elaps(g_resume_start) >= 60) {
        g_resume_pending = false;
        if (g_refr_paused) ui_refresh_pause(false);
        if (g_disp) lv_obj_invalidate(lv_screen_active());
    }
    /* Once the fade is done and fb0 is blanked, stop panning while the panel
     * is dark.  Panning into a blanked fb returns EBUSY and can leave the
     * first post-wake frame unpresented; the refresh timer resumes on wake. */
    if (!g_refr_paused && shelf_power_screen_is_blanked()) ui_refresh_pause(true);
}

static void ui_timer_cb(lv_timer_t * t)
{
    (void) t;
    update_clock();
    shelf_widgets_tick();
    if (shelf_power_take_screen_off_request()) ui_screen_set(false);
    shelf_dlna_poll();
    shelf_airplay_poll();
    shelf_media_poll();
    shelf_bt_poll();
    shelf_otg_state_t ost;
    shelf_otg_get_state(&ost);
    if (g_last_otg_count < 0) g_last_otg_count = ost.count;
    else if (ost.count != g_last_otg_count) {
        g_last_otg_count = ost.count;
        show_toast(ost.count > 0 ? "USB 存储已挂载" : "USB 存储已移除", 2200);
    }
    shelf_battery_state_t bst;
    shelf_battery_event_t bev;
    bool bchanged = shelf_battery_poll(&bst, &bev);
    if (bchanged) {
        refresh_battery_ui(&bst);
        if (bev == SHELF_BATTERY_EVENT_PLUGGED) show_toast("正在充电", 2200);
        else if (bev == SHELF_BATTERY_EVENT_FULL) show_toast(bst.percent < 0 ? "已充满" : "已充满 100%", 2200);
        else if (bev == SHELF_BATTERY_EVENT_UNPLUGGED) show_toast("已断开电源", 2200);
    }
    shelf_lockscreen_update(&bst);
    if (g_toast_visible && lv_tick_elaps(g_toast_start) >= g_toast_ms) {
        g_toast_visible = false;
        if (g_toast) lv_obj_add_flag(g_toast, LV_OBJ_FLAG_HIDDEN);
    }
    int alarm_h = 0, alarm_m = 0;
    if (shelf_clock_alarm_due(&alarm_h, &alarm_m)) {
        if (!shelf_power_screen_is_on()) ui_screen_set(true);
        char mbuf[32];
        snprintf(mbuf, sizeof(mbuf), "闹钟 %02d:%02d", alarm_h, alarm_m);
        show_toast(mbuf, 5000);
        shelf_log("alarm: %02d:%02d", alarm_h, alarm_m);
    }

    if (g_debug_label) {
        if (!shelf_ui_perf_overlay()) {
            lv_obj_add_flag(g_debug_label, LV_OBJ_FLAG_HIDDEN);
        } else {
            lv_obj_remove_flag(g_debug_label, LV_OBJ_FLAG_HIDDEN);
            uint32_t now = lv_tick_get();
            if (now - g_last_fps_tick >= 1000) {
                uint32_t elapsed = now - g_last_fps_tick;
                int fps = elapsed ? (int) (((uint64_t) g_frame_count * 1000u) / elapsed) : 0;
                g_frame_count = 0;
                g_last_fps_tick = now;

                int mem_mb = 0;
                FILE * f = fopen("/proc/self/statm", "r");
                if (f) {
                    unsigned long size = 0, resident = 0;
                    if (fscanf(f, "%lu %lu", &size, &resident) == 2) {
                        long ps = sysconf(_SC_PAGESIZE);
                        if (ps > 0) mem_mb = (int) (resident * (unsigned long) ps / 1048576ul);
                    }
                    fclose(f);
                }
                char buf[40];
                snprintf(buf, sizeof(buf), "%dfps %dM", fps, mem_mb);
                lv_label_set_text(g_debug_label, buf);
                shelf_log("perf fps=%d rss=%dMB", fps, mem_mb);
            }
        }
    }

    if (g_tileview) {
        lv_obj_t * active = lv_tileview_get_tile_active(g_tileview);
        int page = 0;
        for (int i = 0; i < g_page_count; i++) {
            if (g_tiles[i] == active) { page = i; break; }
        }
        if (page != g_active_page) {
            g_active_page = page;
            update_dots(page);
        }
    }
    shelf_notify_ui_update();
    shelf_drawer_update();
    if (!g_busy && g_app_view && g_current_ops && g_current_ops->tick)
        g_current_ops->tick();
    if (!g_busy && shelf_wps_overlay_is_open())
        shelf_wps_overlay_tick();
    if (!g_app_view || !g_current_ops || strcmp(g_current_ops->id, "music") != 0)
        shelf_music_ui_bt_lyrics_bg_tick();
    uint32_t now = lv_tick_get();
    if (now - g_last_net_audio_check >= 2000) {
        g_last_net_audio_check = now;
        shelf_audioc_state_t ast;
        shelf_bt_state_t bst_bt;
        shelf_bt_get_state(&bst_bt);
        update_connectivity_icons();
        if (shelf_audioc_read_state(&ast) && strcmp(ast.output, "bluetooth") == 0 &&
            !bst_bt.audio_connected && !bst_bt.dac_mode) {
            shelf_audioc_command("set_output internal");
            show_toast("蓝牙音频已断开，切回内置音频", 2000);
        }
    }
}

static void display_event_cb(lv_event_t * e)
{
    lv_event_code_t code = lv_event_get_code(e);
    if (code == LV_EVENT_FLUSH_FINISH) {
        g_frame_count++;
        g_refr_frame_flushed = true;
        return;
    }
    if (code != LV_EVENT_REFR_READY || !g_refr_frame_flushed) return;
    g_refr_frame_flushed = false;
    /* REFR_READY is sent once per refresh, after the last flush (the one that
     * pans the screen).  Checking last_present_succeeded here instead of on
     * every FLUSH_FINISH avoids treating an early partial flush as the wake
     * frame while the full-screen pan is still pending/failed. */
    bool presented = true;
#ifndef HOST_PREVIEW
    if (g_disp) presented = lv_linux_fbdev_last_present_succeeded(g_disp);
#endif
    if (shelf_power_frame_flushed(presented) && g_disp) {
        shelf_log("ui: wake frame was not presented; retrying");
        lv_obj_invalidate(lv_screen_active());
    }
}

static void update_connectivity_icons(void)
{
    if (!g_wifi_status_icon && !g_bt_status_icon) return;
    shelf_wifi_state_t wifi;
    shelf_bt_state_t bt;
    memset(&wifi, 0, sizeof(wifi));
    memset(&bt, 0, sizeof(bt));
    shelf_wifi_get_state(&wifi);
    shelf_bt_get_state(&bt);
    if (g_wifi_status_icon) {
        lv_opa_t opa = !wifi.enabled ? 70 : (wifi.associated ? 230 : 140);
        lv_obj_set_style_opa(g_wifi_status_icon, opa, 0);
    }
    if (g_bt_status_icon) {
        bool connected = bt.connected || bt.audio_connected;
        lv_opa_t opa = !bt.enabled ? 70 : (connected ? 230 : 150);
        lv_obj_set_style_opa(g_bt_status_icon, opa, 0);
    }
}

static void tile_blank_cb(lv_event_t * e)
{
    lv_event_code_t code = lv_event_get_code(e);
    if (code == LV_EVENT_LONG_PRESSED) {
        if (!g_busy && !g_dragging && !g_drag_animating) home_set_edit_mode(true);
        return;
    }
    lv_indev_t * indev = lv_event_get_indev(e);
    if (!indev) return;
    lv_point_t p;
    lv_indev_get_point(indev, &p);
    if (code == LV_EVENT_PRESSED) {
        g_tile_press_x0 = p.x;
        g_tile_press_y0 = p.y;
        g_tile_pull_fired = false;
    } else if (code == LV_EVENT_PRESSING) {
        if (g_tile_pull_fired || g_dragging || g_drag_animating || shelf_drawer_is_open()) return;
        int dy = p.y - g_tile_press_y0;
        int dx = p.x - g_tile_press_x0;
        if (dy >= 20 && dy > abs(dx)) {
            g_tile_pull_fired = true;
            shelf_drawer_open();
        }
    } else if (code == LV_EVENT_RELEASED || code == LV_EVENT_PRESS_LOST) {
        g_tile_pull_fired = false;
    }
}

static void on_widget_delete(int idx)
{
    shelf_widgets_remove(idx);
    rebuild_home_pages(g_active_page);
    show_toast("已移除小组件", 1200);
}

static void on_widget_open_app(const char * app_id)
{
    if (g_home_edit_mode) return;
    int idx = shelf_app_find(app_id);
    if (idx >= 0) shelf_ui_open_app_index(idx);
}

static void edit_blur_clear(void)
{
    if (g_edit_blur_img) {
        lv_image_set_src(g_edit_blur_img, NULL);
        lv_obj_delete(g_edit_blur_img);
        g_edit_blur_img = NULL;
    }
    if (g_edit_blur_pixels) {
        lv_image_cache_drop(&g_edit_blur_dsc);
        free(g_edit_blur_pixels);
        g_edit_blur_pixels = NULL;
    }
    memset(&g_edit_blur_dsc, 0, sizeof(g_edit_blur_dsc));
}

static void edit_blur_show(void)
{
    edit_blur_clear();
    if (!g_scr) return;
    uint16_t * px = shelf_blur_screen_rgb565(g_scr, SHELF_W, SHELF_H,
                                             8, 3, 28, 0x161224, 24);
    if (!px) return;
    g_edit_blur_pixels = px;
    memset(&g_edit_blur_dsc, 0, sizeof(g_edit_blur_dsc));
    g_edit_blur_dsc.header.magic = LV_IMAGE_HEADER_MAGIC;
    g_edit_blur_dsc.header.cf = LV_COLOR_FORMAT_RGB565;
    g_edit_blur_dsc.header.w = SHELF_W;
    g_edit_blur_dsc.header.h = SHELF_H;
    g_edit_blur_dsc.header.stride = SHELF_W * 2;
    g_edit_blur_dsc.data_size = SHELF_W * SHELF_H * 2;
    g_edit_blur_dsc.data = (const uint8_t *) px;
    g_edit_blur_img = lv_image_create(g_scr);
    lv_obj_clear_flag(g_edit_blur_img, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_pos(g_edit_blur_img, 0, 0);
    lv_obj_set_size(g_edit_blur_img, SHELF_W, SHELF_H);
    lv_image_set_src(g_edit_blur_img, &g_edit_blur_dsc);
    /* Place blurred backdrop behind icons/widgets/dock/FAB. */
    lv_obj_move_to_index(g_edit_blur_img, g_home_wallpaper ? 1 : 0);
}

static void home_set_edit_mode(bool on)
{
    if (on && !g_home_edit_mode) edit_blur_show();
    else if (!on) edit_blur_clear();
    g_home_edit_mode = on;
    if (g_cc_pull_strip) {
        /* Never let top pull-down overlay swallow taps on the top-right Done button. */
        if (on) lv_obj_add_flag(g_cc_pull_strip, LV_OBJ_FLAG_HIDDEN);
        else lv_obj_remove_flag(g_cc_pull_strip, LV_OBJ_FLAG_HIDDEN);
    }
    if (g_edit_done_btn) {
        if (on) {
            lv_obj_remove_flag(g_edit_done_btn, LV_OBJ_FLAG_HIDDEN);
            lv_obj_move_foreground(g_edit_done_btn);
        } else {
            lv_obj_add_flag(g_edit_done_btn, LV_OBJ_FLAG_HIDDEN);
        }
    }
    if (g_edit_add_fab) {
        if (on) {
            lv_obj_remove_flag(g_edit_add_fab, LV_OBJ_FLAG_HIDDEN);
            lv_obj_move_foreground(g_edit_add_fab);
        } else {
            lv_obj_add_flag(g_edit_add_fab, LV_OBJ_FLAG_HIDDEN);
        }
    }
    if (g_batt_group) {
        if (on) lv_obj_add_flag(g_batt_group, LV_OBJ_FLAG_HIDDEN);
        else {
            shelf_battery_state_t bst;
            shelf_battery_event_t bev;
            shelf_battery_poll(&bst, &bev);
            refresh_battery_ui(&bst);
        }
    }
    shelf_widgets_set_edit_mode(on);
    refresh_dock_edit_rings();
    if (!on) {
        close_widget_picker();
        close_dock_picker();
    }
}

static void edit_done_cb(lv_event_t * e)
{
    lv_event_stop_bubbling(e);
    home_set_edit_mode(false);
}

static void edit_add_cb(lv_event_t * e)
{
    lv_event_stop_bubbling(e);
    open_widget_picker();
}

static void sheet_y_exec(void * var, int32_t v)
{
    lv_obj_set_y((lv_obj_t *) var, v);
}

static void close_widget_picker(void)
{
    if (g_picker_root) {
        lv_obj_delete(g_picker_root);
        g_picker_root = NULL;
        g_picker_sheet = NULL;
    }
}

static void picker_bg_cb(lv_event_t * e)
{
    (void) e;
    close_widget_picker();
}

static void picker_item_cb(lv_event_t * e)
{
    lv_event_stop_bubbling(e);
    int type = (int) (intptr_t) lv_event_get_user_data(e);
    int start_page = g_active_page >= 0 ? g_active_page : 0;
    int idx = shelf_widgets_add(type, start_page);
    if (idx < 0 && start_page > 0) idx = shelf_widgets_add(type, 0);
    if (idx < 0) {
        show_toast("桌面空间已满", 1600);
        return;
    }
    const shelf_widget_entry_t * we = shelf_widgets_get(idx);
    int target_page = we ? we->page : start_page;
    close_widget_picker();
    rebuild_home_pages(target_page);
    show_toast("已添加小组件", 1200);
}

static void open_widget_picker(void)
{
    close_widget_picker();
    close_dock_picker();
    g_picker_root = new_obj(lv_layer_top(), 0, 0, SHELF_W, SHELF_H);
    lv_obj_add_flag(g_picker_root, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(g_picker_root, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_set_style_bg_color(g_picker_root, lv_color_hex(0x0E0A1A), 0);
    lv_obj_set_style_bg_opa(g_picker_root, 120, 0);
    lv_obj_add_event_cb(g_picker_root, picker_bg_cb, LV_EVENT_SHORT_CLICKED, NULL);

    int sh = 468;
    int sy = SHELF_H - sh;
    lv_obj_t * sheet = new_obj(g_picker_root, 0, SHELF_H, SHELF_W, sh);
    lv_obj_add_flag(sheet, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_bg_color(sheet, lv_color_hex(0xF3EFF8), 0);
    lv_obj_set_style_bg_opa(sheet, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(sheet, 32, 0);
    g_picker_sheet = sheet;

    lv_obj_t * handle = new_obj(sheet, (SHELF_W - 44) / 2, 12, 44, 4);
    lv_obj_set_style_bg_color(handle, lv_color_hex(0xBDB6CA), 0);
    lv_obj_set_style_bg_opa(handle, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(handle, 2, 0);

    lv_obj_t * title = lv_label_create(sheet);
    lv_label_set_text(title, "添加小组件");
    if (g_font_24) lv_obj_set_style_text_font(title, g_font_24, 0);
    lv_obj_set_style_text_color(title, lv_color_hex(0x1D1B20), 0);
    lv_obj_set_pos(title, 24, 28);

    static const char * const w_icons[SHELF_WIDGET_TYPE_COUNT] = {
        "alarm_add", "alarm_add", "alarm_add", "album", "photo_library"
    };
    static const char * const w_descs[SHELF_WIDGET_TYPE_COUNT] = {
        "桌面透明大字时间与日期",
        "紧凑不透明浅色时钟卡片",
        "醒目大号时间表达卡片",
        "显示最近常听专辑封面与名称",
        "随机展示一张图库照片",
    };
    for (int i = 0; i < SHELF_WIDGET_TYPE_COUNT; i++) {
        lv_obj_t * row = new_obj(sheet, 20, 74 + i * 74, 440, 64);
        lv_obj_add_flag(row, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_set_style_bg_color(row, lv_color_hex(0xFAF9FC), 0);
        lv_obj_set_style_bg_opa(row, LV_OPA_COVER, 0);
        lv_obj_set_style_radius(row, 20, 0);
        lv_obj_add_event_cb(row, picker_item_cb, LV_EVENT_SHORT_CLICKED, (void *) (intptr_t) i);

        lv_obj_t * ib = new_obj(row, 14, 12, 40, 40);
        lv_obj_set_style_bg_color(ib, lv_color_hex(0xE8DEF8), 0);
        lv_obj_set_style_bg_opa(ib, LV_OPA_COVER, 0);
        lv_obj_set_style_radius(ib, 14, 0);
        lv_obj_t * ic = shelf_icon_create(ib, w_icons[i], 9, 9, 22);
        lv_obj_set_style_image_recolor(ic, lv_color_hex(0x6750A4), 0);
        lv_obj_set_style_image_recolor_opa(ic, LV_OPA_COVER, 0);

        lv_obj_t * nm = lv_label_create(row);
        lv_label_set_text(nm, shelf_widgets_name(i));
        if (g_font_18) lv_obj_set_style_text_font(nm, g_font_18, 0);
        lv_obj_set_style_text_color(nm, lv_color_hex(0x1D1B20), 0);
        lv_obj_set_pos(nm, 66, 9);

        lv_obj_t * ds = lv_label_create(row);
        lv_label_set_text(ds, w_descs[i]);
        if (g_font_12) lv_obj_set_style_text_font(ds, g_font_12, 0);
        lv_obj_set_style_text_color(ds, lv_color_hex(0x625B71), 0);
        lv_obj_set_pos(ds, 66, 36);

        lv_obj_t * sz = new_obj(row, 376, 19, 50, 26);
        lv_obj_set_style_bg_color(sz, lv_color_hex(0xE8DEF8), 0);
        lv_obj_set_style_bg_opa(sz, LV_OPA_COVER, 0);
        lv_obj_set_style_radius(sz, 13, 0);
        lv_obj_t * sl = lv_label_create(sz);
        lv_label_set_text(sl, shelf_widgets_size_label(i));
        if (g_font_12) lv_obj_set_style_text_font(sl, g_font_12, 0);
        lv_obj_set_style_text_color(sl, lv_color_hex(0x6750A4), 0);
        lv_obj_center(sl);
    }

    lv_anim_t a;
    lv_anim_init(&a);
    lv_anim_set_var(&a, sheet);
    lv_anim_set_values(&a, SHELF_H, sy);
    lv_anim_set_duration(&a, 240);
    lv_anim_set_path_cb(&a, lv_anim_path_ease_out);
    lv_anim_set_exec_cb(&a, sheet_y_exec);
    lv_anim_start(&a);
}

static void close_dock_picker(void)
{
    if (g_dock_picker_root) {
        lv_obj_delete(g_dock_picker_root);
        g_dock_picker_root = NULL;
        g_dock_picker_slot = -1;
    }
}

static void dock_picker_bg_cb(lv_event_t * e)
{
    (void) e;
    close_dock_picker();
}

static void dock_picker_pick_cb(lv_event_t * e)
{
    lv_event_stop_bubbling(e);
    int app_idx = (int) (intptr_t) lv_event_get_user_data(e);
    if (g_dock_picker_slot >= 0 && g_dock_picker_slot < 4 &&
        app_idx >= 0 && app_idx < g_app_count) {
        shelf_ui_set_dock_app(g_dock_picker_slot, g_apps[app_idx].id);
        rebuild_dock();
        show_toast("已更新底部 Dock", 1200);
    }
    close_dock_picker();
}

static void open_dock_picker(int slot)
{
    close_widget_picker();
    close_dock_picker();
    g_dock_picker_slot = slot;
    g_dock_picker_root = new_obj(lv_layer_top(), 0, 0, SHELF_W, SHELF_H);
    lv_obj_add_flag(g_dock_picker_root, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_bg_color(g_dock_picker_root, lv_color_hex(0x0E0A1A), 0);
    lv_obj_set_style_bg_opa(g_dock_picker_root, 120, 0);
    lv_obj_add_event_cb(g_dock_picker_root, dock_picker_bg_cb, LV_EVENT_SHORT_CLICKED, NULL);

    int sh = 420;
    int sy = SHELF_H - sh;
    lv_obj_t * sheet = new_obj(g_dock_picker_root, 0, SHELF_H, SHELF_W, sh);
    lv_obj_add_flag(sheet, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_bg_color(sheet, lv_color_hex(0xF3EFF8), 0);
    lv_obj_set_style_bg_opa(sheet, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(sheet, 32, 0);

    lv_obj_t * title = lv_label_create(sheet);
    char tbuf[48];
    snprintf(tbuf, sizeof(tbuf), "选择 Dock 第 %d 个应用", slot + 1);
    lv_label_set_text(title, tbuf);
    if (g_font_24) lv_obj_set_style_text_font(title, g_font_24, 0);
    lv_obj_set_style_text_color(title, lv_color_hex(0x1D1B20), 0);
    lv_obj_set_pos(title, 24, 24);

    lv_obj_t * list = new_obj(sheet, 16, 70, SHELF_W - 32, sh - 86);
    lv_obj_add_flag(list, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_scroll_dir(list, LV_DIR_VER);
    lv_obj_set_scrollbar_mode(list, LV_SCROLLBAR_MODE_OFF);

    for (int i = 0; i < g_app_count; i++) {
        int col = i % 4;
        int row = i / 4;
        lv_obj_t * item = new_obj(list, 6 + col * 108, row * 106, 100, 98);
        lv_obj_add_flag(item, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_set_style_radius(item, 18, 0);
        lv_obj_add_event_cb(item, dock_picker_pick_cb, LV_EVENT_SHORT_CLICKED, (void *) (intptr_t) i);

        char ipath[640];
        if (resolve_app_icon_path(&g_apps[i], ipath, sizeof(ipath))) {
            char src[656];
            snprintf(src, sizeof(src), "S:%s", ipath);
            lv_obj_t * im = lv_image_create(item);
            lv_image_set_src(im, src);
            lv_obj_set_pos(im, 20, 6);
            lv_obj_set_size(im, 60, 60);
            lv_image_set_inner_align(im, LV_IMAGE_ALIGN_COVER);
            lv_obj_set_style_radius(im, 14, 0);
            lv_obj_set_style_clip_corner(im, true, 0);
            lv_obj_clear_flag(im, LV_OBJ_FLAG_CLICKABLE);
        }
        lv_obj_t * lb = lv_label_create(item);
        lv_label_set_text(lb, g_apps[i].name);
        if (g_font_12) lv_obj_set_style_text_font(lb, g_font_12, 0);
        lv_obj_set_style_text_color(lb, lv_color_hex(0x1D1B20), 0);
        lv_obj_set_style_text_align(lb, LV_TEXT_ALIGN_CENTER, 0);
        lv_obj_set_pos(lb, 0, 72);
        lv_obj_set_width(lb, 100);
    }

    lv_anim_t a;
    lv_anim_init(&a);
    lv_anim_set_var(&a, sheet);
    lv_anim_set_values(&a, SHELF_H, sy);
    lv_anim_set_duration(&a, 240);
    lv_anim_set_path_cb(&a, lv_anim_path_ease_out);
    lv_anim_set_exec_cb(&a, sheet_y_exec);
    lv_anim_start(&a);
}

static void rebuild_home_pages(int goto_page)
{
    home_cancel_floating_drag();
    shelf_widgets_clear_ui();
    if (g_tileview) {
        lv_obj_delete(g_tileview);
        g_tileview = NULL;
    }
    memset(g_tiles, 0, sizeof(g_tiles));
    memset(g_page_cells, 0, sizeof(g_page_cells));
    memset(g_page_count_cells, 0, sizeof(g_page_count_cells));

    home_layout_load();
    int max_p = 0;
    for (int i = 0; i < g_app_count; i++)
        if (g_app_pos_page[i] > max_p) max_p = g_app_pos_page[i];
    g_app_page_count = max_p + 1;
    int wmax = shelf_widgets_max_page();
    g_page_count = g_app_page_count;
    if (wmax + 1 > g_page_count) g_page_count = wmax + 1;
    if (g_page_count < 1) g_page_count = 1;
    if (g_page_count > SHELF_MAX_PAGES) g_page_count = SHELF_MAX_PAGES;
    if (goto_page < 0) goto_page = 0;
    if (goto_page >= g_page_count) goto_page = g_page_count - 1;
    g_active_page = goto_page;

    g_tileview = lv_tileview_create(g_scr);
    lv_obj_set_pos(g_tileview, 0, TV_Y);
    lv_obj_set_size(g_tileview, SHELF_W, TV_H);
    lv_obj_set_style_bg_opa(g_tileview, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(g_tileview, 0, 0);
    lv_obj_set_style_radius(g_tileview, 0, 0);
    lv_obj_set_style_pad_all(g_tileview, 0, 0);
    lv_obj_set_scrollbar_mode(g_tileview, LV_SCROLLBAR_MODE_OFF);
    lv_obj_clear_flag(g_tileview, LV_OBJ_FLAG_CLICKABLE);
    if (g_home_wallpaper) lv_obj_move_to_index(g_home_wallpaper, 0);
    lv_obj_move_to_index(g_tileview, g_home_wallpaper ? 2 : 1);

    for (int p = 0; p < g_page_count; p++) {
        g_tiles[p] = lv_tileview_add_tile(g_tileview, (uint8_t) p, 0, LV_DIR_HOR);
        lv_obj_set_style_bg_opa(g_tiles[p], LV_OPA_TRANSP, 0);
        lv_obj_set_style_border_width(g_tiles[p], 0, 0);
        lv_obj_set_style_radius(g_tiles[p], 0, 0);
        lv_obj_set_style_pad_all(g_tiles[p], 0, 0);
        lv_obj_clear_flag(g_tiles[p], LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_add_flag(g_tiles[p], LV_OBJ_FLAG_CLICKABLE);
        lv_obj_add_event_cb(g_tiles[p], tile_blank_cb, LV_EVENT_LONG_PRESSED, NULL);
        lv_obj_add_event_cb(g_tiles[p], tile_blank_cb, LV_EVENT_PRESSED, NULL);
        lv_obj_add_event_cb(g_tiles[p], tile_blank_cb, LV_EVENT_PRESSING, NULL);
        lv_obj_add_event_cb(g_tiles[p], tile_blank_cb, LV_EVENT_RELEASED, NULL);
        lv_obj_add_event_cb(g_tiles[p], tile_blank_cb, LV_EVENT_PRESS_LOST, NULL);
    }

    for (int i = 0; i < g_app_count; i++) {
        int p = g_app_pos_page[i];
        int slot = g_app_pos_slot[i];
        if (p < 0 || p >= g_page_count || slot < 0 || slot >= SHELF_PAGE_SIZE) continue;
        int col = slot % SHELF_GRID_COLS;
        int row = slot / SHELF_GRID_COLS;
        int ci = g_page_count_cells[p];
        if (ci >= SHELF_PAGE_SIZE) continue;
        g_page_cells[p][ci] = build_cell(g_tiles[p], &g_grid_cells[p][ci], i,
                                         p, slot, GRID_X + col * CELL_W,
                                         GRID_Y + row * ROW_PITCH, ICON_X, ICON_Y, true);
        g_page_count_cells[p]++;
    }

    shelf_widgets_set_drag_callbacks(g_scr, home_widget_drag_state_cb,
                                     home_drag_edge_cb, home_widget_drop_rebuild_cb,
                                     home_app_rect_occupied, home_preview_slot,
                                     home_goto_page_cb, home_widget_toast_cb,
                                     home_enter_edit_cb);
    shelf_widgets_build(g_tiles, g_page_count, g_home_edit_mode,
                        on_widget_delete, on_widget_open_app);
    lv_tileview_set_tile_by_index(g_tileview, (uint32_t) g_active_page, 0, LV_ANIM_OFF);
    build_dots();
    if (g_edit_add_fab) lv_obj_move_foreground(g_edit_add_fab);
    if (g_edit_done_btn) lv_obj_move_foreground(g_edit_done_btn);
}

static void build_home(void)
{
    g_busy = false;
    g_dragging = false;
    g_drag_cell = NULL;
    g_open_app = -1;
    g_open_cell = NULL;
    g_home_edit_mode = false;
    g_frame_count = 0;
    g_last_fps_tick = lv_tick_get();
    g_last_minute = -1;
    g_last_hour = -1;
    g_last_year = -1;

    lv_obj_set_style_bg_color(g_scr, lv_color_hex(0x14203A), 0);
    lv_obj_set_style_bg_grad_color(g_scr, lv_color_hex(0x070A12), 0);
    lv_obj_set_style_bg_grad_dir(g_scr, LV_GRAD_DIR_VER, 0);
    lv_obj_set_style_bg_opa(g_scr, LV_OPA_COVER, 0);
    lv_obj_clear_flag(g_scr, LV_OBJ_FLAG_SCROLLABLE);

    g_bg_glow1 = new_obj(g_scr, -150, -150, 480, 480);
    lv_obj_set_style_radius(g_bg_glow1, 240, 0);
    lv_obj_set_style_bg_color(g_bg_glow1, lv_color_hex(0x2F6BFF), 0);
    lv_obj_set_style_bg_opa(g_bg_glow1, 20, 0);
    lv_obj_clear_flag(g_bg_glow1, LV_OBJ_FLAG_CLICKABLE);

    shelf_widgets_load();
    rebuild_home_pages(0);
    build_dock();

    g_home_bar = new_obj(g_scr, (SHELF_W - 120) / 2, HOME_BAR_Y, 120, 5);
    lv_obj_set_style_bg_color(g_home_bar, lv_color_white(), 0);
    lv_obj_set_style_bg_opa(g_home_bar, 200, 0);
    lv_obj_set_style_radius(g_home_bar, 3, 0);
    lv_obj_clear_flag(g_home_bar, LV_OBJ_FLAG_CLICKABLE);

    /* Clean enlarged top status bar (no bell, no power button). */
    g_time_label = lv_label_create(g_scr);
    if (g_font_24) lv_obj_set_style_text_font(g_time_label, g_font_24, 0);
    else if (g_font_18) lv_obj_set_style_text_font(g_time_label, g_font_18, 0);
    lv_obj_set_style_text_color(g_time_label, lv_color_hex(0xF2F0F8), 0);
    lv_obj_set_pos(g_time_label, 22, 10);
    lv_label_set_text(g_time_label, "--:--");

    g_debug_label = lv_label_create(g_scr);
    if (g_font_14) lv_obj_set_style_text_font(g_debug_label, g_font_14, 0);
    lv_obj_set_style_text_color(g_debug_label, lv_color_hex(0xA9B2C4), 0);
    lv_obj_set_pos(g_debug_label, 128, 14);
    lv_label_set_text(g_debug_label, "0fps 0M");
    if (!shelf_ui_perf_overlay())
        lv_obj_add_flag(g_debug_label, LV_OBJ_FLAG_HIDDEN);

    lv_obj_t * cc_btn = new_obj(g_scr, 294, 0, 70, 46);
    lv_obj_add_flag(cc_btn, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(cc_btn, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_set_style_bg_color(cc_btn, lv_color_white(), 0);
    lv_obj_set_style_bg_opa(cc_btn, 0, 0);
    lv_obj_set_style_bg_opa(cc_btn, 18, LV_PART_MAIN | LV_STATE_PRESSED);
    lv_obj_set_style_radius(cc_btn, 23, 0);
    lv_obj_add_event_cb(cc_btn, home_control_center_cb, LV_EVENT_SHORT_CLICKED, NULL);
    g_wifi_status_icon = shelf_icon_create(cc_btn, "wifi", 8, 11, 24);
    g_bt_status_icon = shelf_icon_create(cc_btn, "bluetooth", 38, 11, 24);
    update_connectivity_icons();

    /* Edit mode controls: top-right "完成" pill (generous visual & touch area) + bottom-right "+" FAB. */
    g_edit_done_btn = new_obj(g_scr, 372, 6, 88, 36);
    lv_obj_add_flag(g_edit_done_btn, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_HIDDEN);
    lv_obj_clear_flag(g_edit_done_btn, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_set_ext_click_area(g_edit_done_btn, 28);
    lv_obj_set_style_bg_color(g_edit_done_btn, lv_color_hex(0x6750A4), 0);
    lv_obj_set_style_bg_opa(g_edit_done_btn, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(g_edit_done_btn, 18, 0);
    lv_obj_add_event_cb(g_edit_done_btn, edit_done_cb, LV_EVENT_CLICKED, NULL);
    lv_obj_t * dl = lv_label_create(g_edit_done_btn);
    lv_label_set_text(dl, "完成");
    if (g_font_18) lv_obj_set_style_text_font(dl, g_font_18, 0);
    else if (g_font_14) lv_obj_set_style_text_font(dl, g_font_14, 0);
    lv_obj_set_style_text_color(dl, lv_color_white(), 0);
    lv_obj_center(dl);

    g_edit_add_fab = new_obj(g_scr, 404, 558, 56, 56);
    lv_obj_add_flag(g_edit_add_fab, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_HIDDEN);
    lv_obj_set_style_bg_color(g_edit_add_fab, lv_color_hex(0x6750A4), 0);
    lv_obj_set_style_bg_opa(g_edit_add_fab, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(g_edit_add_fab, 20, 0);
    lv_obj_set_style_shadow_width(g_edit_add_fab, 18, 0);
    lv_obj_set_style_shadow_color(g_edit_add_fab, lv_color_hex(0x140E26), 0);
    lv_obj_set_style_shadow_opa(g_edit_add_fab, 80, 0);
    lv_obj_add_event_cb(g_edit_add_fab, edit_add_cb, LV_EVENT_SHORT_CLICKED, NULL);
    lv_obj_t * plus = lv_label_create(g_edit_add_fab);
    lv_label_set_text(plus, "+");
    if (g_font_30) lv_obj_set_style_text_font(plus, g_font_30, 0);
    lv_obj_set_style_text_color(plus, lv_color_white(), 0);
    lv_obj_center(plus);

    update_clock();
    shelf_media_init();
    lv_timer_create(ui_timer_cb, 250, NULL);
    lv_timer_create(power_timer_cb, 16, NULL);
    shelf_log("home built: %d apps, %d pages, dock=%d", g_app_count, g_page_count, g_dock_count);
}

void shelf_ui_refresh_wallpaper(void)
{
    if (!g_scr) return;
    if (g_home_wallpaper) {
        lv_obj_delete(g_home_wallpaper);
        g_home_wallpaper = NULL;
    }
    if (g_home_blur_pixels) {
        lv_image_cache_drop(&g_home_blur_dsc);
        free(g_home_blur_pixels);
        g_home_blur_pixels = NULL;
    }
    memset(&g_home_blur_dsc, 0, sizeof(g_home_blur_dsc));
    const lv_image_dsc_t * dsc = shelf_wallpaper_get(SHELF_WALLPAPER_HOME);
    if (!dsc) {
        if (g_bg_glow1) lv_obj_remove_flag(g_bg_glow1, LV_OBJ_FLAG_HIDDEN);
        return;
    }
    if (g_bg_glow1) lv_obj_add_flag(g_bg_glow1, LV_OBJ_FLAG_HIDDEN);
    g_home_wallpaper = lv_image_create(g_scr);
    lv_obj_clear_flag(g_home_wallpaper, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_pos(g_home_wallpaper, 0, 0);
    lv_obj_set_size(g_home_wallpaper, SHELF_W, SHELF_H);
    lv_image_set_src(g_home_wallpaper, dsc);
    lv_obj_move_to_index(g_home_wallpaper, 0);

    if (shelf_ui_desktop_opa_enabled() && shelf_ui_desktop_blur() > 0) {
        int strength = shelf_ui_desktop_blur();
        if (strength < 0) strength = 0;
        if (strength > 100) strength = 100;
        /* 240x400 work grid (exact 2x nearest expand): 0..100 maps to a 1..10
         * px work radius (~2..20 px full-res), two passes, no darken/tint.
         * Blur directly from the wallpaper's RGB565 pixels: no LVGL snapshot,
         * no per-output-pixel bilinear math. */
        int radius = (strength * 10 + 50) / 100;
        if (radius < 1) radius = 1;
        uint32_t t0 = lv_tick_get();
        uint16_t * px = shelf_blur_rgb565_res(dsc->data, dsc->header.w, dsc->header.h,
                                              (int) dsc->header.stride,
                                              240, 400, SHELF_W, SHELF_H,
                                              radius, 2, 0, 0, 0);
        uint32_t dt = lv_tick_get() - t0;
        if (px) {
            g_home_blur_pixels = px;
            g_home_blur_dsc.header.magic = LV_IMAGE_HEADER_MAGIC;
            g_home_blur_dsc.header.cf = LV_COLOR_FORMAT_RGB565;
            g_home_blur_dsc.header.w = SHELF_W;
            g_home_blur_dsc.header.h = SHELF_H;
            g_home_blur_dsc.header.stride = SHELF_W * 2;
            g_home_blur_dsc.data_size = SHELF_W * SHELF_H * 2;
            g_home_blur_dsc.data = (const uint8_t *) px;
            lv_image_set_src(g_home_wallpaper, &g_home_blur_dsc);
            shelf_log("home: wallpaper blur strength=%d radius=%d in %ums",
                      strength, radius, (unsigned) dt);
        } else {
            shelf_log("home: wallpaper blur failed (strength=%d)", strength);
        }
    }
}

void shelf_ui_request_wallpaper_refresh(void)
{
    g_wallpaper_refresh_pending = true;
}

void shelf_ui_refresh_desktop_labels(void)
{
    bool show = shelf_ui_desktop_labels_enabled();
    for (int p = 0; p < SHELF_MAX_PAGES; p++) {
        for (int i = 0; i < g_page_count_cells[p]; i++) {
            shelf_cell_t * c = g_page_cells[p][i];
            if (!c || !c->label) continue;
            if (show) lv_obj_remove_flag(c->label, LV_OBJ_FLAG_HIDDEN);
            else lv_obj_add_flag(c->label, LV_OBJ_FLAG_HIDDEN);
        }
    }
}

void shelf_ui_refresh_icons(void)
{
    lv_image_cache_drop(NULL);
    for (int p = 0; p < SHELF_MAX_PAGES; p++) {
        for (int i = 0; i < g_page_count_cells[p]; i++) {
            shelf_cell_t * c = g_page_cells[p][i];
            if (!c || !c->obj || c->app < 0 || c->app >= g_app_count) continue;
            if (c->art) {
                lv_obj_delete(c->art);
                c->art = NULL;
            }
            c->art = create_art(c->obj, &g_apps[c->app], c->icon_x, c->icon_y);
            if (c->label) lv_obj_move_foreground(c->label);
        }
    }
    for (int i = 0; i < g_dock_count; i++) {
        shelf_cell_t * c = &g_dock_cells[i];
        if (!c->obj || c->app < 0 || c->app >= g_app_count) continue;
        if (c->art) {
            lv_obj_delete(c->art);
            c->art = NULL;
        }
        c->art = create_art(c->obj, &g_apps[c->app], c->icon_x, c->icon_y);
    }
}

void shelf_ui_toast(const char * text, uint32_t ms)
{
    show_toast(text, ms);
}

void shelf_ui_open_app_index(int index)
{
    if (index < 0 || index >= g_app_count || g_busy) return;
    shelf_cell_t * cell = NULL;
    for (int p = 0; p < SHELF_MAX_PAGES && !cell; p++) {
        for (int i = 0; i < g_page_count_cells[p]; i++) {
            if (g_page_cells[p][i] && g_page_cells[p][i]->app == index) {
                cell = g_page_cells[p][i];
                break;
            }
        }
    }
    for (int i = 0; i < g_dock_count && !cell; i++) {
        if (g_dock_cells[i].app == index) cell = &g_dock_cells[i];
    }
    start_open(cell, index);
}

void shelf_ui_init(lv_display_t * disp)
{
    shelf_log("=== Shelf UI init: root=%s debug=%d display=%p",
              shelf_root(), shelf_debug_enabled() ? 1 : 0, (void *) disp);
    g_disp = disp;
    g_refr_paused = false;
    g_refr_frame_flushed = false;
    g_resume_pending = false;
    g_wallpaper_refresh_pending = false;
    log_input_devices();

    g_font_12 = load_font("/assets/fonts/ui.ttf", 12);
    g_font_14 = load_font("/assets/fonts/ui.ttf", 14);
    g_font_18 = load_font("/assets/fonts/ui.ttf", 18);
    g_font_24 = load_font("/assets/fonts/ui.ttf", 24);
    g_font_30 = load_font("/assets/fonts/ui.ttf", 30);
    g_font_40 = load_font("/assets/fonts/ui.ttf", 40);
    g_font_48 = load_font("/assets/fonts/ui.ttf", 48);
    g_font_72 = load_font("/assets/fonts/ui.ttf", 72);

    shelf_apps_scan();
    shelf_power_init();
    for (lv_indev_t * indev = lv_indev_get_next(NULL); indev;
         indev = lv_indev_get_next(indev))
        lv_indev_add_event_cb(indev, input_activity_cb, LV_EVENT_ALL, NULL);
    shelf_battery_init();
    shelf_keys_init();
    shelf_timezone_init();
    shelf_clock_init();
    shelf_wifi_init();
    shelf_bt_init();
    shelf_otg_init();
    shelf_receivers_restore();
    shelf_adb_init();
    shelf_mass_storage_init();
    shelf_mtp_init();

    g_scr = lv_screen_active();
    lv_display_add_event_cb(disp, display_event_cb, LV_EVENT_FLUSH_FINISH, NULL);
    lv_display_add_event_cb(disp, display_event_cb, LV_EVENT_REFR_READY, NULL);
    build_home();
    shelf_ui_refresh_wallpaper();
    shelf_ui_refresh_desktop_labels();
    build_global_status();
    shelf_ime_init();
    shelf_battery_state_t bst;
    shelf_battery_event_t bev;
    (void) shelf_battery_poll(&bst, &bev);
    refresh_battery_ui(&bst);
    shelf_notify_ui_init(shelf_ui_open_app_index);
    shelf_drawer_init(shelf_ui_open_app_index);
    shelf_vol_hud_init();
    shelf_lockscreen_init();
    shelf_lockscreen_update(&bst);
    lv_timer_create(keys_timer_cb, 20, NULL);
}

void shelf_ui_switch_app(const char * id)
{
    if (!id || !id[0]) return;
    int idx = shelf_app_find(id);
    if (idx < 0) return;
    g_open_app = idx;
    g_busy = false;
    g_closing = false;
    show_app_view(idx);
}

void shelf_ui_open_wps_overlay(void)
{
    if (g_busy || g_closing) return;
    shelf_wps_overlay_open(g_app_view ? g_app_view : g_scr);
}

void shelf_ui_reload_apps(void)
{
    char cur_id[33] = "";
    if (g_open_app >= 0 && g_open_app < g_app_count)
        snprintf(cur_id, sizeof(cur_id), "%s", g_apps[g_open_app].id);
    lv_image_cache_drop(NULL);
    shelf_apps_scan();
    home_layout_load();
    rebuild_home_pages(g_active_page < g_page_count ? g_active_page : 0);
    rebuild_dock();
    if (cur_id[0]) {
        int ni = shelf_app_find(cur_id);
        g_open_app = ni;
        g_open_cell = NULL;
    }
    if (g_app_view) lv_obj_move_foreground(g_app_view);
    shelf_ui_raise_home_bar();
    shelf_log("ui: reloaded apps (%d total)", g_app_count);
}

#ifdef HOST_PREVIEW
void shelf_preview_edit_mode(bool on)
{
    home_set_edit_mode(on);
}

void shelf_preview_widget_picker(bool show)
{
    if (show) open_widget_picker();
    else close_widget_picker();
}

void shelf_preview_add_demo_widgets(void)
{
    while (shelf_widgets_count() > 0) shelf_widgets_remove(0);
    shelf_widgets_add(SHELF_WIDGET_CLOCK_TRANSPARENT, 1);
    shelf_widgets_add(SHELF_WIDGET_CLOCK_2X2, 1);
    shelf_widgets_add(SHELF_WIDGET_GALLERY_PHOTO, 1);
    shelf_widgets_add(SHELF_WIDGET_FAV_ALBUM, 2);
    rebuild_home_pages(1);
}

void shelf_preview_show_page(int page)
{
    if (!g_tileview) return;
    if (page < 0) page = 0;
    if (page >= g_page_count) page = g_page_count - 1;
    lv_tileview_set_tile_by_index(g_tileview, (uint32_t) page, 0, LV_ANIM_OFF);
    g_active_page = page;
    update_dots(page);
}

void shelf_preview_open_app(const char * id)
{
    int idx = shelf_app_find(id);
    if (idx >= 0) shelf_ui_open_app_index(idx);
}
#endif
