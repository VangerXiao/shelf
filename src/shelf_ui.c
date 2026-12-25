#include "shelf.h"
#include "shelf_app_api.h"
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
#include "shelf_otg.h"
#include "shelf_lockscreen.h"
#include "shelf_wallpaper.h"
#include "shelf_icon.h"

#include "libs/lodepng/lodepng.h"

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

lv_font_t * g_font_12;
lv_font_t * g_font_14;
lv_font_t * g_font_18;
lv_font_t * g_font_24;
lv_font_t * g_font_30;
lv_font_t * g_font_40;
lv_font_t * g_font_48;
lv_font_t * g_font_72;

static bool g_busy;
static bool g_dragging;
static shelf_cell_t * g_drag_cell;
static uint32_t g_suppress_click_until;
static int g_open_app;
static shelf_cell_t * g_open_cell;
static const shelf_app_ops_t * g_current_ops;
static transition_t g_trans;

static uint32_t g_frame_count;
static uint32_t g_last_fps_tick;
static int g_last_minute = -1;
static int g_last_year = -1;
static int g_last_otg_count = -1;
static uint32_t g_last_net_audio_check;

static void update_connectivity_icons(void);

static void start_open(shelf_cell_t * cell, int app_index);
static void start_close(void);
static void show_app_view(int app_index);
static void update_dots(int page);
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

static lv_obj_t * create_art(lv_obj_t * parent, const shelf_app_t * app, int x, int y)
{
    if (app->icon[0]) {
        lv_obj_t * img = lv_image_create(parent);
        char src[256];
        snprintf(src, sizeof(src), "S:%s", app->icon);
        lv_image_set_src(img, src);
        lv_obj_set_pos(img, x, y);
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
        LV_EVENT_SHORT_CLICKED, LV_EVENT_LONG_PRESSED,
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
            if (g_current_ops && g_current_ops->destroy)
                g_current_ops->destroy();
            g_current_ops = NULL;
            lv_obj_delete(g_app_view);
            g_app_view = NULL;
        }
        trans_delete(tr);
        g_open_app = -1;
        g_open_cell = NULL;
        g_busy = false;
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
    trans_start(true, cell, app_index, x0, y0);
}

static void start_close(void)
{
    if (g_busy || g_open_app < 0) return;
    shelf_ime_hide();
    int x0, y0;
    compute_icon_rect(g_open_cell, &x0, &y0);
    /* The dismissal card is opaque on its first frame; reveal the home/main
     * screen (the page holding the app icon) underneath it before shrinking,
     * instead of animating over the still-visible app view. */
    if (g_app_view) lv_obj_add_flag(g_app_view, LV_OBJ_FLAG_HIDDEN);
    trans_start(false, g_open_cell, g_open_app, x0, y0);
}

void shelf_ui_app_gesture(lv_dir_t dir)
{
    if (dir == LV_DIR_BOTTOM) shelf_drawer_open();
    else if (dir == LV_DIR_TOP) start_close();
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

static void screen_catcher_cb(lv_event_t * e)
{
    (void) e;
    ui_screen_set(true);
}

static void ui_screen_set(bool on)
{
    bool was_on = shelf_power_screen_is_on();
    shelf_power_screen_set(on);
    if (!on) {
        if (was_on && shelf_lockscreen_enabled_get())
            shelf_lockscreen_set_locked(true);
        shelf_lockscreen_show(false);
        if (shelf_drawer_is_open()) shelf_drawer_close();
    } else {
        shelf_lockscreen_show(shelf_lockscreen_is_locked());
    }
    if (!g_screen_off_catcher) return;
    if (on) {
        lv_obj_add_flag(g_screen_off_catcher, LV_OBJ_FLAG_HIDDEN);
    } else {
        lv_obj_remove_flag(g_screen_off_catcher, LV_OBJ_FLAG_HIDDEN);
        lv_obj_move_foreground(g_screen_off_catcher);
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

static void ui_key_event_cb(const shelf_key_event_t * ev, void * user)
{
    (void) user;
    if (!ev) return;
    /* While the screen is off any key only wakes it and is consumed. */
    if (!shelf_power_screen_is_on()) {
        ui_screen_set(true);
        return;
    }
    switch (ev->action) {
    case SHELF_ACT_PLAY_PAUSE:
    case SHELF_ACT_NEXT:
    case SHELF_ACT_PREV: {
        if (ev->avrcp) {
            int mapped = ev->action == SHELF_ACT_PLAY_PAUSE ? 0 :
                         ev->action == SHELF_ACT_NEXT ? 1 : 2;
            shelf_bt_post_avrcp_action(mapped);
            break;
        }
        shelf_bt_state_t st;
        shelf_bt_get_state(&st);
        if (st.dac_mode) {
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
        if (shelf_audioc_read_state(&st) && st.volume >= 0 && st.volume <= 100)
            cur = st.volume;
        int step = ev->hold ? (ev->repeat > 0 ? ev->repeat * 2 : 2) : 5;
        int nv = cur + (ev->action == SHELF_ACT_VOL_UP ? step : -step);
        if (nv < 0) nv = 0;
        if (nv > 100) nv = 100;
        shelf_audioc_command("set_volume %d", nv);
        char buf[32];
        snprintf(buf, sizeof(buf), "音量 %d%%", nv);
        show_toast(buf, 1200);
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
    g_batt_group = new_obj(g_scr, 280, 8, 92, 26);
    lv_obj_clear_flag(g_batt_group, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_flag(g_batt_group, LV_OBJ_FLAG_HIDDEN);

    lv_obj_t * shell = new_obj(g_batt_group, 0, 5, 34, 16);
    lv_obj_clear_flag(shell, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_border_width(shell, 2, 0);
    lv_obj_set_style_border_color(shell, lv_color_hex(0xE8ECF5), 0);
    lv_obj_set_style_border_opa(shell, 200, 0);
    lv_obj_set_style_radius(shell, 4, 0);
    lv_obj_set_style_bg_opa(shell, LV_OPA_TRANSP, 0);
    lv_obj_t * nub = new_obj(g_batt_group, 34, 10, 3, 6);
    lv_obj_clear_flag(nub, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_bg_color(nub, lv_color_hex(0xE8ECF5), 0);
    lv_obj_set_style_bg_opa(nub, 200, 0);
    lv_obj_set_style_radius(nub, 1, 0);
    g_batt_fill = new_obj(shell, 2, 2, 2, 8);
    lv_obj_clear_flag(g_batt_fill, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_radius(g_batt_fill, 1, 0);
    lv_obj_set_style_bg_color(g_batt_fill, lv_color_hex(0xE8ECF5), 0);
    lv_obj_set_style_bg_opa(g_batt_fill, LV_OPA_COVER, 0);
    g_batt_bolt = lv_line_create(shell);
    lv_line_set_points(g_batt_bolt, g_batt_bolt_pts, 6);
    lv_obj_set_pos(g_batt_bolt, 0, 0);
    lv_obj_set_size(g_batt_bolt, 16, 16);
    lv_obj_clear_flag(g_batt_bolt, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_line_width(g_batt_bolt, 2, 0);
    lv_obj_set_style_line_color(g_batt_bolt, lv_color_white(), 0);
    lv_obj_set_style_line_rounded(g_batt_bolt, true, 0);
    lv_obj_add_flag(g_batt_bolt, LV_OBJ_FLAG_HIDDEN);
    g_batt_label = lv_label_create(g_batt_group);
    if (g_font_12) lv_obj_set_style_text_font(g_batt_label, g_font_12, 0);
    lv_obj_set_style_text_color(g_batt_label, lv_color_hex(0xE8ECF5), 0);
    lv_obj_set_pos(g_batt_label, 42, 2);
    lv_obj_set_width(g_batt_label, 50);
    lv_label_set_text(g_batt_label, "");
}

static void refresh_battery_ui(const shelf_battery_state_t * st)
{
    if (!g_batt_group) return;
    if (!st || !st->present || st->percent < 0) {
        lv_obj_add_flag(g_batt_group, LV_OBJ_FLAG_HIDDEN);
        return;
    }
    lv_obj_remove_flag(g_batt_group, LV_OBJ_FLAG_HIDDEN);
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

static void build_global_status(void)
{
    build_battery_widget();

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
    if (g_current_ops && g_current_ops->destroy)
        g_current_ops->destroy();
    g_current_ops = NULL;
    if (g_app_view) {
        lv_obj_delete(g_app_view);
        g_app_view = NULL;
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

static void drag_start(shelf_cell_t * cell)
{
    if (!cell || cell->page < 0) return;
    lv_indev_t * indev = lv_indev_active();
    if (!indev) return;
    lv_point_t p;
    lv_indev_get_point(indev, &p);
    lv_area_t ca, pa;
    lv_obj_get_coords(cell->obj, &ca);
    lv_obj_get_coords(g_tiles[cell->page], &pa);
    cell->grab.x = p.x - ca.x1;
    cell->grab.y = p.y - ca.y1;
    cell->page_px = pa.x1;
    cell->page_py = pa.y1;
    cell->moved = false;
    g_drag_cell = cell;
    g_dragging = true;
    g_suppress_click_until = lv_tick_get() + 600;
    shelf_log("drag start %s (page %d slot %d)", g_apps[cell->app].id, cell->page, cell->slot);
    lv_obj_clear_flag(g_tileview, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_move_foreground(cell->obj);
}

static void drag_move(shelf_cell_t * cell)
{
    lv_indev_t * indev = lv_indev_active();
    if (!indev) return;
    lv_point_t p;
    lv_indev_get_point(indev, &p);
    int nx = p.x - cell->grab.x - cell->page_px;
    int ny = p.y - cell->grab.y - cell->page_py;
    int old_x = lv_obj_get_x(cell->obj);
    int old_y = lv_obj_get_y(cell->obj);
    if (abs(nx - old_x) > 4 || abs(ny - old_y) > 4) cell->moved = true;
    lv_obj_set_pos(cell->obj, nx, ny);
}

static void animate_cell_pos(lv_obj_t * obj, int to_x, int to_y);

typedef struct {
    lv_obj_t * obj;
    int to_x;
    int to_y;
    int from_x;
    int from_y;
} move_anim_t;

static void move_anim_exec(void * var, int32_t t)
{
    move_anim_t * m = (move_anim_t *) var;
    lv_obj_set_pos(m->obj, lerp(m->from_x, m->to_x, t), lerp(m->from_y, m->to_y, t));
}

static void move_anim_done(lv_anim_t * a)
{
    move_anim_t * m = (move_anim_t *) a->var;
    free(m);
}

static void animate_cell_pos(lv_obj_t * obj, int to_x, int to_y)
{
    move_anim_t * m = (move_anim_t *) malloc(sizeof(*m));
    if (!m) { lv_obj_set_pos(obj, to_x, to_y); return; }
    m->obj = obj;
    m->from_x = lv_obj_get_x(obj);
    m->from_y = lv_obj_get_y(obj);
    m->to_x = to_x;
    m->to_y = to_y;
    lv_anim_t a;
    lv_anim_init(&a);
    lv_anim_set_var(&a, m);
    lv_anim_set_values(&a, 0, 1000);
    lv_anim_set_duration(&a, 180);
    lv_anim_set_path_cb(&a, lv_anim_path_ease_out);
    lv_anim_set_exec_cb(&a, move_anim_exec);
    lv_anim_set_completed_cb(&a, move_anim_done);
    lv_anim_start(&a);
}

static void reorder_page(int page, int old_slot, int new_slot)
{
    int count = g_page_count_cells[page];
    if (count <= 0) return;
    if (new_slot < 0) new_slot = 0;
    if (new_slot >= count) new_slot = count - 1;
    if (new_slot == old_slot) return;

    shelf_cell_t * oldcells[SHELF_PAGE_SIZE];
    shelf_cell_t * newcells[SHELF_PAGE_SIZE];
    shelf_app_t newapps[SHELF_PAGE_SIZE];
    for (int i = 0; i < count; i++) oldcells[i] = g_page_cells[page][i];
    shelf_cell_t * dragged = oldcells[old_slot];

    int k = 0;
    for (int i = 0; i < count; i++) {
        if (i == old_slot) continue;
        if (k == new_slot) newcells[k++] = dragged;
        newcells[k++] = oldcells[i];
    }
    if (k == new_slot) newcells[k++] = dragged;
    if (k != count) return;

    for (int i = 0; i < count; i++) newapps[i] = g_apps[newcells[i]->app];

    int base = page * SHELF_PAGE_SIZE;
    for (int i = 0; i < count; i++) {
        g_apps[base + i] = newapps[i];
        newcells[i]->app = base + i;
        newcells[i]->slot = i;
        g_page_cells[page][i] = newcells[i];
        int col = i % SHELF_GRID_COLS;
        int row = i / SHELF_GRID_COLS;
        animate_cell_pos(newcells[i]->obj, GRID_X + col * CELL_W, GRID_Y + row * ROW_PITCH);
    }
    shelf_log("reordered page %d: slot %d -> %d", page, old_slot, new_slot);
}

static void drag_end(shelf_cell_t * cell, bool dropped)
{
    if (!g_dragging || cell != g_drag_cell) return;

    int page = cell->page;
    int count = g_page_count_cells[page];
    int target = cell->slot;
    lv_indev_t * indev = lv_indev_active();
    lv_point_t p = {0, 0};
    if (indev) lv_indev_get_point(indev, &p);

    if (dropped && indev) {
        int col = (p.x - cell->page_px - GRID_X) / CELL_W;
        int row = (p.y - cell->page_py - GRID_Y) / ROW_PITCH;
        if (col < 0) col = 0;
        if (col >= SHELF_GRID_COLS) col = SHELF_GRID_COLS - 1;
        if (row < 0) row = 0;
        if (row >= SHELF_GRID_ROWS) row = SHELF_GRID_ROWS - 1;
        target = row * SHELF_GRID_COLS + col;
        if (target >= count) target = count - 1;
    }

    shelf_log("drag end %s: slot %d -> %d (%s)", g_apps[cell->app].id, cell->slot, target,
              dropped ? "drop" : "cancel");
    g_dragging = false;
    g_drag_cell = NULL;
    g_suppress_click_until = lv_tick_get() + 450;
    lv_obj_add_flag(g_tileview, LV_OBJ_FLAG_SCROLLABLE);

    if (dropped && target != cell->slot) {
        reorder_page(page, cell->slot, target);
    } else {
        int col = cell->slot % SHELF_GRID_COLS;
        int row = cell->slot / SHELF_GRID_COLS;
        animate_cell_pos(cell->obj, GRID_X + col * CELL_W, GRID_Y + row * ROW_PITCH);
    }
}

static void cell_event_cb(lv_event_t * e)
{
    lv_event_code_t code = lv_event_get_code(e);
    shelf_cell_t * cell = (shelf_cell_t *) lv_event_get_user_data(e);
    if (!cell) return;

    if (code == LV_EVENT_SHORT_CLICKED) {
        if (g_busy || g_dragging) return;
        if (lv_tick_get() < g_suppress_click_until) return;
        if (cell->app >= 0 && cell->app < g_app_count) start_open(cell, cell->app);
    } else if (code == LV_EVENT_LONG_PRESSED) {
        if (g_busy || g_dragging) return;
        if (cell->page >= 0) drag_start(cell);
    } else if (code == LV_EVENT_PRESSING) {
        if (g_dragging && g_drag_cell == cell) drag_move(cell);
    } else if (code == LV_EVENT_RELEASED || code == LV_EVENT_PRESS_LOST) {
        if (g_dragging && g_drag_cell == cell) drag_end(cell, code == LV_EVENT_RELEASED);
    }
}

static void update_dots(int page)
{
    for (int i = 0; i < g_page_count && i < SHELF_MAX_PAGES; i++)
        if (g_dots[i]) lv_obj_set_style_bg_opa(g_dots[i], i == page ? LV_OPA_COVER : 70, 0);
}

static void build_dots(void)
{
    int total = g_page_count * 8 + (g_page_count - 1) * 4;
    int start = (SHELF_W - total) / 2;
    for (int i = 0; i < g_page_count; i++) {
        lv_obj_t * d = new_obj(g_scr, start + i * 12, DOTS_Y, 8, 8);
        lv_obj_set_style_radius(d, 4, 0);
        lv_obj_set_style_bg_color(d, lv_color_white(), 0);
        lv_obj_set_style_bg_opa(d, i == 0 ? LV_OPA_COVER : 70, 0);
        lv_obj_clear_flag(d, LV_OBJ_FLAG_CLICKABLE);
        g_dots[i] = d;
    }
}

static void build_dock(void)
{
    g_dock = new_obj(g_scr, DOCK_X, DOCK_Y, DOCK_W, DOCK_H);
    lv_obj_set_style_bg_color(g_dock, lv_color_white(), 0);
    lv_obj_set_style_bg_opa(g_dock, 18, 0);
    lv_obj_set_style_radius(g_dock, 34, 0);
    lv_obj_set_style_border_width(g_dock, 1, 0);
    lv_obj_set_style_border_color(g_dock, lv_color_white(), 0);
    lv_obj_set_style_border_opa(g_dock, 20, 0);
    lv_obj_clear_flag(g_dock, LV_OBJ_FLAG_CLICKABLE);

    static const char * dock_ids[] = { "music", "settings", "files", "clock" };
    g_dock_count = 0;
    for (size_t i = 0; i < sizeof(dock_ids) / sizeof(dock_ids[0]); i++) {
        int idx = shelf_app_find(dock_ids[i]);
        if (idx < 0) continue;
        int slot = g_dock_count++;
        build_cell(g_dock, &g_dock_cells[slot], idx, -1, slot,
                   slot * DOCK_CELL_W, 6, 12, 4, false);
    }
}

static void update_clock(void)
{
    time_t now = time(NULL);
    struct tm tm;
    localtime_r(&now, &tm);
    if (tm.tm_year != g_last_year || tm.tm_min != g_last_minute) {
        g_last_year = tm.tm_year;
        g_last_minute = tm.tm_min;
        char buf[16];
        if (tm.tm_year + 1900 < 2020)
            snprintf(buf, sizeof(buf), "--:--");
        else
            snprintf(buf, sizeof(buf), "%02d:%02d", tm.tm_hour, tm.tm_min);
        if (g_time_label) lv_label_set_text(g_time_label, buf);
    }
}

static void ui_timer_cb(lv_timer_t * t)
{
    (void) t;
    update_clock();
    shelf_power_poll();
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
    if (lv_event_get_code(e) == LV_EVENT_FLUSH_FINISH) g_frame_count++;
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

static void build_home(void)
{
    g_busy = false;
    g_dragging = false;
    g_drag_cell = NULL;
    g_open_app = -1;
    g_open_cell = NULL;
    g_frame_count = 0;
    g_last_fps_tick = lv_tick_get();
    g_last_minute = -1;
    g_last_year = -1;

    lv_obj_set_style_bg_color(g_scr, lv_color_hex(0x14203A), 0);
    lv_obj_set_style_bg_grad_color(g_scr, lv_color_hex(0x070A12), 0);
    lv_obj_set_style_bg_grad_dir(g_scr, LV_GRAD_DIR_VER, 0);
    lv_obj_set_style_bg_opa(g_scr, LV_OPA_COVER, 0);
    lv_obj_clear_flag(g_scr, LV_OBJ_FLAG_SCROLLABLE);

    lv_obj_t * g1 = new_obj(g_scr, -150, -150, 480, 480);
    lv_obj_set_style_radius(g1, 240, 0);
    lv_obj_set_style_bg_color(g1, lv_color_hex(0x2F6BFF), 0);
    lv_obj_set_style_bg_opa(g1, 20, 0);
    lv_obj_clear_flag(g1, LV_OBJ_FLAG_CLICKABLE);

    lv_obj_t * g2 = new_obj(g_scr, 220, 470, 420, 420);
    lv_obj_set_style_radius(g2, 210, 0);
    lv_obj_set_style_bg_color(g2, lv_color_hex(0x7D3CFF), 0);
    lv_obj_set_style_bg_opa(g2, 14, 0);
    lv_obj_clear_flag(g2, LV_OBJ_FLAG_CLICKABLE);

    g_page_count = (g_app_count + SHELF_PAGE_SIZE - 1) / SHELF_PAGE_SIZE;
    if (g_page_count < 1) g_page_count = 1;
    if (g_page_count > SHELF_MAX_PAGES) g_page_count = SHELF_MAX_PAGES;
    g_active_page = 0;

    g_tileview = lv_tileview_create(g_scr);
    lv_obj_set_pos(g_tileview, 0, TV_Y);
    lv_obj_set_size(g_tileview, SHELF_W, TV_H);
    lv_obj_set_style_bg_opa(g_tileview, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(g_tileview, 0, 0);
    lv_obj_set_style_radius(g_tileview, 0, 0);
    lv_obj_set_style_pad_all(g_tileview, 0, 0);
    lv_obj_set_scrollbar_mode(g_tileview, LV_SCROLLBAR_MODE_OFF);
    lv_obj_clear_flag(g_tileview, LV_OBJ_FLAG_CLICKABLE);

    for (int p = 0; p < g_page_count; p++) {
        g_tiles[p] = lv_tileview_add_tile(g_tileview, (uint8_t) p, 0, LV_DIR_HOR);
        lv_obj_set_style_bg_opa(g_tiles[p], LV_OPA_TRANSP, 0);
        lv_obj_set_style_border_width(g_tiles[p], 0, 0);
        lv_obj_set_style_radius(g_tiles[p], 0, 0);
        lv_obj_set_style_pad_all(g_tiles[p], 0, 0);
        lv_obj_clear_flag(g_tiles[p], LV_OBJ_FLAG_SCROLLABLE);

        int base = p * SHELF_PAGE_SIZE;
        int count = g_app_count - base;
        if (count > SHELF_PAGE_SIZE) count = SHELF_PAGE_SIZE;
        if (count < 0) count = 0;
        g_page_count_cells[p] = count;

        for (int i = 0; i < count; i++) {
            int col = i % SHELF_GRID_COLS;
            int row = i / SHELF_GRID_COLS;
            g_page_cells[p][i] = build_cell(g_tiles[p], &g_grid_cells[p][i], base + i,
                                            p, i, GRID_X + col * CELL_W,
                                            GRID_Y + row * ROW_PITCH, ICON_X, ICON_Y, true);
        }
    }

    build_dots();
    build_dock();

    g_home_bar = new_obj(g_scr, (SHELF_W - 120) / 2, HOME_BAR_Y, 120, 5);
    lv_obj_set_style_bg_color(g_home_bar, lv_color_white(), 0);
    lv_obj_set_style_bg_opa(g_home_bar, 200, 0);
    lv_obj_set_style_radius(g_home_bar, 3, 0);
    lv_obj_clear_flag(g_home_bar, LV_OBJ_FLAG_CLICKABLE);

    g_time_label = lv_label_create(g_scr);
    if (g_font_18) lv_obj_set_style_text_font(g_time_label, g_font_18, 0);
    lv_obj_set_style_text_color(g_time_label, lv_color_hex(0xE8ECF5), 0);
    lv_obj_set_pos(g_time_label, 24, 8);
    lv_label_set_text(g_time_label, "--:--");

    if (shelf_debug_enabled()) {
        g_debug_label = lv_label_create(g_scr);
        if (g_font_12) lv_obj_set_style_text_font(g_debug_label, g_font_12, 0);
        lv_obj_set_style_text_color(g_debug_label, lv_color_hex(0x9AA6B8), 0);
        lv_obj_set_pos(g_debug_label, 150, 12);
        lv_label_set_text(g_debug_label, "0fps 0M");
    } else {
        g_debug_label = NULL;
        lv_obj_t * brand = lv_label_create(g_scr);
        if (g_font_12) lv_obj_set_style_text_font(brand, g_font_12, 0);
        lv_obj_set_style_text_color(brand, lv_color_hex(0x8C97A8), 0);
        lv_obj_set_style_text_letter_space(brand, 2, 0);
        lv_obj_set_pos(brand, 94, 12);
        lv_label_set_text(brand, "SHELF");
    }

    /* Visible control-center entry between the brand/debug text and battery
     * (x=280), clear of the layer-top bell/power. */
    lv_obj_t * cc_btn = new_obj(g_scr, 216, 0, 64, 48);
    lv_obj_add_flag(cc_btn, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(cc_btn, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_set_style_bg_color(cc_btn, lv_color_white(), 0);
    lv_obj_set_style_bg_opa(cc_btn, 0, 0);
    lv_obj_set_style_bg_opa(cc_btn, 18, LV_PART_MAIN | LV_STATE_PRESSED);
    lv_obj_set_style_radius(cc_btn, 24, 0);
    lv_obj_add_event_cb(cc_btn, home_control_center_cb, LV_EVENT_SHORT_CLICKED, NULL);
    g_wifi_status_icon = shelf_icon_create(cc_btn, "wifi", 6, 12, 24);
    g_bt_status_icon = shelf_icon_create(cc_btn, "bluetooth", 34, 12, 24);
    update_connectivity_icons();

    shelf_icon_create(g_scr, "power_settings_new", 440, 12, 24);
    lv_obj_t * power_hit = new_obj(g_scr, 424, 0, 56, 48);
    lv_obj_add_flag(power_hit, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(power_hit, power_action_cb, LV_EVENT_SHORT_CLICKED, NULL);
    lv_obj_add_event_cb(power_hit, power_action_cb, LV_EVENT_LONG_PRESSED, NULL);

    update_clock();
    lv_timer_create(ui_timer_cb, 250, NULL);
    shelf_log("home built: %d apps, %d pages, dock=%d", g_app_count, g_page_count, g_dock_count);
}

void shelf_ui_refresh_wallpaper(void)
{
    if (!g_scr) return;
    if (g_home_wallpaper) {
        lv_obj_delete(g_home_wallpaper);
        g_home_wallpaper = NULL;
    }
    const lv_image_dsc_t * dsc = shelf_wallpaper_get(SHELF_WALLPAPER_HOME);
    if (!dsc) return;
    g_home_wallpaper = lv_image_create(g_scr);
    lv_obj_clear_flag(g_home_wallpaper, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_pos(g_home_wallpaper, 0, 0);
    lv_obj_set_size(g_home_wallpaper, SHELF_W, SHELF_H);
    lv_image_set_src(g_home_wallpaper, dsc);
    lv_obj_move_to_index(g_home_wallpaper, 0);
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
    shelf_battery_init();
    shelf_keys_init();
    shelf_clock_init();
    shelf_wifi_init();
    shelf_bt_init();
    shelf_otg_init();

    g_scr = lv_screen_active();
    lv_display_add_event_cb(disp, display_event_cb, LV_EVENT_FLUSH_FINISH, NULL);
    build_home();
    shelf_ui_refresh_wallpaper();
    build_global_status();
    shelf_ime_init();
    shelf_battery_state_t bst;
    shelf_battery_event_t bev;
    (void) shelf_battery_poll(&bst, &bev);
    refresh_battery_ui(&bst);
    shelf_notify_ui_init(shelf_ui_open_app_index);
    shelf_drawer_init(shelf_ui_open_app_index);
    shelf_lockscreen_init();
    shelf_lockscreen_update(&bst);
    lv_timer_create(keys_timer_cb, 20, NULL);
}

#ifdef HOST_PREVIEW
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
