#include "shelf.h"
#include "shelf_app_api.h"
#include "shelf_music_ui.h"
#include "shelf_notify.h"
#include "shelf_notify_ui.h"
#include "shelf_uninstall.h"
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
#include "shelf_gallery.h"
#include "shelf_miniapp.h"
#include "shelf_mass_storage.h"
#include "shelf_mtp.h"
#include "shelf_usb_hid.h"
#include "shelf_usb_dac.h"
#include "shelf_receivers.h"
#include "shelf_otg.h"
#include "shelf_lockscreen.h"
#include "shelf_oobe.h"
#include "shelf_cover_pak.h"
#include "shelf_wallpaper.h"
#include "shelf_timezone.h"
#include "shelf_icon.h"
#include "shelf_ui_config.h"
#include "shelf_vol_hud.h"
#include "shelf_widgets.h"
#include "shelf_blur.h"
#include "shelf_persist.h"
#include "shelf_services.h"
#include "shelf_i18n.h"
#include "shelf_light.h"
#include "shelf_boot_splash_art.h"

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
    int x0, y0, w0, h0, rad0;
    bool opening;
    int app_index;
    shelf_cell_t * cell;
} transition_t;

static lv_obj_t * g_scr;
static lv_obj_t * g_home_wallpaper;
static uint16_t * g_home_blur_pixels;
static lv_image_dsc_t g_home_blur_dsc;
static lv_obj_t * g_tileview;
static lv_obj_t * g_tiles[SHELF_MAX_PAGES];
static lv_obj_t * g_ghost_left_tile;
static lv_obj_t * g_ghost_right_tile;
static lv_obj_t * g_page_del_btns[SHELF_MAX_PAGES];
static int g_page_count;
static int g_saved_page_count = 1;
static int g_active_page;
static int g_view_tile_pos;
static bool g_edit_has_ghosts;
static shelf_cell_t g_grid_cells[SHELF_MAX_PAGES][SHELF_PAGE_SIZE];
static shelf_cell_t * g_page_cells[SHELF_MAX_PAGES][SHELF_PAGE_SIZE];
static int g_page_count_cells[SHELF_MAX_PAGES];
static shelf_cell_t g_dock_cells[SHELF_GRID_COLS];
static int g_dock_count;
static lv_obj_t * g_dots[SHELF_MAX_PAGES];
static lv_obj_t * g_dot_left_plus;
static lv_obj_t * g_dot_right_plus;

static lv_obj_t * g_time_label;
static lv_obj_t * g_perf_hud;
static lv_obj_t * g_perf_line1;
static lv_obj_t * g_perf_line2;
static lv_obj_t * g_perf_line3;
static lv_obj_t * g_status_icons_bar;
static lv_obj_t * g_wifi_status_icon;
static lv_obj_t * g_bt_status_icon;
static lv_obj_t * g_btdac_status_icon;
static lv_obj_t * g_cast_status_icon;
static lv_obj_t * g_otg_status_icon;
static lv_obj_t * g_usbdac_status_icon;
static lv_obj_t * g_dbscan_status_arc;
static bool g_dbscan_spinning;
static lv_obj_t * g_dock;
static lv_obj_t * g_home_bar;
static lv_obj_t * g_app_view;
static lv_obj_t * g_app_home_hit;
static lv_obj_t * g_home_hidden[64];
static int g_home_hidden_n;
static int g_last_press_y;
static lv_indev_t * g_edge_indev;
static int g_edge_x0;
static int g_edge_y0;
static int g_edge_mode; /* 0=none, 1=bottom home swipe, 2=top drawer pull */
static bool g_edge_fired;
static bool g_edge_was_down;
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
static bool g_toast_fading_out;
static uint32_t g_toast_start;
static uint32_t g_toast_ms = 2000;
static lv_obj_t * g_screen_off_catcher;
static bool g_tap_wake_armed;
static uint32_t g_tap_wake_ms;
static int g_tap_wake_x;
static int g_tap_wake_y;
static bool g_pending_sleep_blackout;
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
static bool g_exit_locked;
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
static lv_obj_t * g_edit_done_lbl;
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

static lv_obj_t * g_ms_overlay;
static lv_obj_t * g_ms_exit_btn;
static lv_obj_t * g_ms_exit_lbl;
static uint16_t * g_ms_blur_pixels;
static lv_image_dsc_t g_ms_blur_dsc;
static bool g_ms_exiting;
static bool g_ms_seen_busy;
static uint32_t g_ms_enter_start;
static uint32_t g_ms_exit_start;

static void mass_storage_overlay_close(void);
static void mass_storage_overlay_poll(void);

static void home_set_edit_mode(bool on, bool rebuild_now);
static void open_widget_picker(void);
static void close_widget_picker(void);
static void open_dock_picker(int slot);
static void close_dock_picker(void);
static void rebuild_home_pages(int goto_page);
static void rebuild_dock(void);
static int tile_index_for_real_page(int page);
static bool home_page_is_empty(int page);
static void home_insert_page_left(void);
static void home_append_page_right(void);
static void home_delete_empty_page(int page);
static uint32_t g_suppress_click_until;
static int g_open_app;
static int g_view_app = -1;
static shelf_cell_t * g_open_cell;
static bool g_open_has_rect;
static int g_open_rx, g_open_ry, g_open_rw, g_open_rh, g_open_rrad;
static const shelf_app_ops_t * g_current_ops;
static transition_t g_trans;

#define SHELF_BG_APP_MAX 8
typedef struct {
    char id[33];
    int app_index;
    lv_obj_t * view;
    lv_obj_t * home_hit;
    const shelf_app_ops_t * ops;
    bool is_miniapp;
} bg_app_slot_t;

static bg_app_slot_t g_bg_apps[SHELF_BG_APP_MAX];
static int g_bg_app_count;

static bool app_can_keep_alive(const shelf_app_t * app, const shelf_app_ops_t * ops)
{
    if (!app || !ops) return false;
    if (shelf_ui_bg_app_limit() <= 0) return false;
    if (app->type == SHELF_APP_TYPE_EXTERNAL) return false;
    if (ops == shelf_external_app_ops()) return false;
    /* Heavy / framebuffer-exclusive apps must always free memory on close. */
    if (strcmp(app->id, "netsurf") == 0 || strcmp(app->id, "web") == 0 ||
        strcmp(app->id, "ons") == 0 || strcmp(app->id, "pymo") == 0 ||
        strcmp(app->id, "video") == 0)
        return false;
    return true;
}

static void bg_app_destroy_slot(int idx)
{
    if (idx < 0 || idx >= g_bg_app_count) return;
    bg_app_slot_t s = g_bg_apps[idx];
    for (int i = idx; i + 1 < g_bg_app_count; i++)
        g_bg_apps[i] = g_bg_apps[i + 1];
    g_bg_app_count--;
    if (s.ops && s.ops->destroy) s.ops->destroy();
    if (s.view && lv_obj_is_valid(s.view)) lv_obj_delete(s.view);
    shelf_log("ui: evicted cached app %s (bg=%d)", s.id, g_bg_app_count);
}

static int bg_app_find_id(const char * id)
{
    if (!id || !id[0]) return -1;
    for (int i = 0; i < g_bg_app_count; i++) {
        if (strcmp(g_bg_apps[i].id, id) == 0) return i;
    }
    return -1;
}

static void bg_app_evict_miniapps(void)
{
    for (int i = g_bg_app_count - 1; i >= 0; i--) {
        if (g_bg_apps[i].is_miniapp) bg_app_destroy_slot(i);
    }
}

void shelf_ui_evict_bg_apps(int keep_max)
{
    if (keep_max < 0) keep_max = 0;
    while (g_bg_app_count > keep_max)
        bg_app_destroy_slot(0);
}

int shelf_ui_bg_app_count(void)
{
    return g_bg_app_count;
}

bool shelf_ui_is_app_cached(const char * app_id)
{
    if (!app_id || !app_id[0]) return false;
    if (bg_app_find_id(app_id) >= 0) return true;
    shelf_media_state_t ms;
    shelf_media_get_state(&ms);
    if (ms.active && strcmp(ms.app_id, app_id) == 0) return true;
    return false;
}

bool shelf_ui_force_stop_app(const char * app_id)
{
    if (!app_id || !app_id[0]) return false;
    bool stopped = false;
    int slot = bg_app_find_id(app_id);
    if (slot >= 0) {
        bg_app_destroy_slot(slot);
        stopped = true;
    }
    shelf_media_state_t ms;
    shelf_media_get_state(&ms);
    if (ms.active && strcmp(ms.app_id, app_id) == 0) {
        shelf_media_suspend_audio();
        stopped = true;
    }
    if (stopped) shelf_log("ui: force-stopped app %s", app_id);
    return stopped;
}

static bool low_memory_pressure(void)
{
#ifdef HOST_PREVIEW
    return false;
#else
    FILE * f = fopen("/proc/meminfo", "r");
    if (!f) return false;
    unsigned long avail_kb = 0, free_kb = 0, cache_kb = 0, swap_free_kb = 0;
    char line[128];
    while (fgets(line, sizeof(line), f)) {
        if (sscanf(line, "MemAvailable: %lu kB", &avail_kb) == 1) continue;
        if (sscanf(line, "MemFree: %lu kB", &free_kb) == 1) continue;
        if (sscanf(line, "Cached: %lu kB", &cache_kb) == 1) continue;
        if (sscanf(line, "SwapFree: %lu kB", &swap_free_kb) == 1) continue;
    }
    fclose(f);
    unsigned long ram_avail = avail_kb > 0 ? avail_kb : (free_kb + cache_kb);
    /* Evict oldest background app when both RAM (< 8 MiB) and combined
     * RAM+ZRAM headroom (< 16 MiB) get tight so audio never stutters. */
    return ram_avail < 8192ul && (ram_avail + swap_free_kb) < 16384ul;
#endif
}

static void park_or_destroy_current_app(int app_index)
{
    if (!g_app_view) return;
    if (app_index < 0) app_index = g_view_app;
    shelf_wps_overlay_destroy();
    const shelf_app_t * app = (app_index >= 0 && app_index < g_app_count)
                              ? &g_apps[app_index] : NULL;
    int limit = shelf_ui_bg_app_limit();
    if (app && app_can_keep_alive(app, g_current_ops) && limit > 0) {
        bool is_ma = (g_current_ops == shelf_miniapp_ops());
        if (is_ma) bg_app_evict_miniapps();
        int old_slot = bg_app_find_id(app->id);
        if (old_slot >= 0) bg_app_destroy_slot(old_slot);
        while (g_bg_app_count >= limit || g_bg_app_count >= SHELF_BG_APP_MAX ||
               (g_bg_app_count > 1 && low_memory_pressure()))
            bg_app_destroy_slot(0);
        if (g_current_ops && g_current_ops->on_pause)
            g_current_ops->on_pause();
        lv_obj_add_flag(g_app_view, LV_OBJ_FLAG_HIDDEN);
        bg_app_slot_t * dst = &g_bg_apps[g_bg_app_count++];
        memset(dst, 0, sizeof(*dst));
        snprintf(dst->id, sizeof(dst->id), "%s", app->id);
        dst->app_index = app_index;
        dst->view = g_app_view;
        dst->home_hit = g_app_home_hit;
        dst->ops = g_current_ops;
        dst->is_miniapp = is_ma;
        g_app_view = NULL;
        g_app_home_hit = NULL;
        g_current_ops = NULL;
        g_view_app = -1;
        shelf_log("ui: parked app %s in LRU cache (bg=%d/%d)", dst->id, g_bg_app_count, limit);
        return;
    }
    if (g_current_ops && g_current_ops->destroy)
        g_current_ops->destroy();
    g_current_ops = NULL;
    lv_obj_delete(g_app_view);
    g_app_view = NULL;
    g_app_home_hit = NULL;
    g_view_app = -1;
}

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
static void build_dots(void);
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

static lv_font_t * load_font_abs(const char * abs_path, int size, size_t cache)
{
    if (!abs_path || access(abs_path, R_OK) != 0) return NULL;
    char fs[700];
    snprintf(fs, sizeof(fs), "S:%s", abs_path);
    lv_font_t * f = cache
        ? lv_tiny_ttf_create_file_ex(fs, size, LV_FONT_KERNING_NORMAL, cache)
        : lv_tiny_ttf_create_file(fs, size);
    return f;
}

static lv_font_t * load_font(const char * relative, int size)
{
    static const char * const fallbacks[] = {
        "cjk.ttf", "korean.ttf", "thai.ttf", "hebrew.ttf",
        "arabic.ttf", "emoji.ttf", "latin.ttf"
    };
    static const char * const sys_fallbacks[] = {
        "/usr/resource/fonts/Korean.ttf",
        "/usr/resource/fonts/default.otf",
        "/usr/resource/fonts/Thai.ttf",
    };
    static bool logged;
    lv_font_t * head = load_font_file(relative, size, LV_TINY_TTF_CACHE_GLYPH_CNT);
    lv_font_t * primary = head;
    bool has_cjk = false, has_korean = false, has_thai = false;
    for (size_t i = 0; i < sizeof(fallbacks) / sizeof(fallbacks[0]); i++) {
        char rel[96];
        snprintf(rel, sizeof(rel), "/assets/fonts/%s", fallbacks[i]);
        char path[640];
        shelf_path(path, sizeof(path), rel);
        if (access(path, R_OK) != 0) continue;
        lv_font_t * f = load_font_file(rel, size, 128);
        if (!f) continue;
        font_chain_append(&head, f);
        if (strcmp(fallbacks[i], "cjk.ttf") == 0) has_cjk = true;
        else if (strcmp(fallbacks[i], "korean.ttf") == 0) has_korean = true;
        else if (strcmp(fallbacks[i], "thai.ttf") == 0) has_thai = true;
        if (!logged) shelf_log("font fallback %dpx: %s", size, fallbacks[i]);
    }
    /* Stock HiBy R1 rootfs fonts provide complete Korean Hangul, Japanese Shinjitai
     * (e.g. 楽), and Thai coverage with zero extra SD card footprint. */
    for (size_t i = 0; i < sizeof(sys_fallbacks) / sizeof(sys_fallbacks[0]); i++) {
        if (i == 0 && has_korean) continue;
        if (i == 1 && has_cjk) continue;
        if (i == 2 && has_thai) continue;
        lv_font_t * f = load_font_abs(sys_fallbacks[i], size, 96);
        if (!f) continue;
        font_chain_append(&head, f);
        if (!logged) shelf_log("font sys fallback %dpx: %s", size, sys_fallbacks[i]);
    }
    if (!logged) {
        logged = true;
        shelf_log("font chain %dpx: primary=%s", size, primary ? "ok" : "missing");
    }
    return head;
}

bool shelf_ui_resolve_app_icon(const shelf_app_t * app, char * out, size_t cap)
{
    if (!app || !out || cap == 0) return false;
    const char * pack = shelf_ui_icon_pack();
    if (pack && pack[0] && app->id[0]) {
        char rel[160];
        snprintf(rel, sizeof(rel), "/icon_packs/%s/%s.png", pack, app->id);
        shelf_path(out, cap, rel);
        if (access(out, R_OK) == 0) return true;
    }
    /* Fallback 1: app's declared icon path */
    if (app->icon[0] && access(app->icon, R_OK) == 0) {
        snprintf(out, cap, "%s", app->icon);
        return true;
    }
    /* Fallback 2: third-party app's bundled /apps/<id>/icon.png */
    if (app->id[0]) {
        char rel[160];
        snprintf(rel, sizeof(rel), "/apps/%s/icon.png", app->id);
        shelf_path(out, cap, rel);
        if (access(out, R_OK) == 0) return true;
    }
    /* Fallback 3: system default m3_tonal pack if active custom pack lacks this app */
    if (app->id[0] && (!pack || strcmp(pack, "m3_tonal") != 0)) {
        char rel[160];
        snprintf(rel, sizeof(rel), "/icon_packs/m3_tonal/%s.png", app->id);
        shelf_path(out, cap, rel);
        if (access(out, R_OK) == 0) return true;
    }
    out[0] = '\0';
    return false;
}

static lv_obj_t * create_art(lv_obj_t * parent, const shelf_app_t * app, int x, int y)
{
    char icon_path[640];
    if (shelf_ui_resolve_app_icon(app, icon_path, sizeof(icon_path))) {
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
        lv_label_set_text(label, shelf_i18n_app_name(app->id, app->name));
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
    if (cell && cell->obj) {
        lv_area_t a;
        lv_obj_get_coords(cell->obj, &a);
        /* Only animate to/from icons actually visible on screen; never fly off-screen. */
        if (a.x2 > 0 && a.x1 < SHELF_W && a.y2 > 0 && a.y1 < SHELF_H) {
            *x = a.x1 + cell->icon_x;
            *y = a.y1 + cell->icon_y;
            return;
        }
        /* Fallback: if this app is in the always-visible Dock, use its Dock icon. */
        for (int i = 0; i < g_dock_count; i++) {
            if (g_dock_cells[i].app == cell->app && g_dock_cells[i].obj) {
                lv_obj_get_coords(g_dock_cells[i].obj, &a);
                *x = a.x1 + g_dock_cells[i].icon_x;
                *y = a.y1 + g_dock_cells[i].icon_y;
                return;
            }
        }
    }
    *x = (SHELF_W - ICON_SIZE) / 2;
    *y = (SHELF_H - ICON_SIZE) / 2;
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
        park_or_destroy_current_app(g_open_app);
        trans_delete(tr);
        g_open_app = -1;
        g_open_cell = NULL;
        g_open_has_rect = false;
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
        w = lerp(tr->w0, SHELF_W, t);
        h = lerp(tr->h0, SHELF_H, t);
        rad = lerp(tr->rad0, 0, t);
        bg_opa = t < 250 ? t * 255 / 250 : 255;
        art_opa = t < 450 ? 255 : (t >= 900 ? 0 : 255 * (900 - t) / 450);
    } else {
        x = lerp(0, tr->x0, t);
        y = lerp(0, tr->y0, t);
        w = lerp(SHELF_W, tr->w0, t);
        h = lerp(SHELF_H, tr->h0, t);
        rad = lerp(0, tr->rad0, t);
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

static void trans_start_rect(bool opening, shelf_cell_t * cell, int app_index,
                             int x0, int y0, int w0, int h0, int rad0)
{
    memset(&g_trans, 0, sizeof(g_trans));
    g_trans.opening = opening;
    g_trans.cell = cell;
    g_trans.app_index = app_index;
    g_trans.x0 = x0;
    g_trans.y0 = y0;
    g_trans.w0 = w0 > 0 ? w0 : ICON_SIZE;
    g_trans.h0 = h0 > 0 ? h0 : ICON_SIZE;
    g_trans.rad0 = rad0 >= 0 ? rad0 : 22;

    g_busy = true;
    g_trans.blocker = new_obj(lv_layer_top(), 0, 0, SHELF_W, SHELF_H);
    lv_obj_add_flag(g_trans.blocker, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_bg_opa(g_trans.blocker, LV_OPA_TRANSP, 0);

    g_trans.card = new_obj(lv_layer_top(), opening ? x0 : 0, opening ? y0 : 0,
                           opening ? g_trans.w0 : SHELF_W, opening ? g_trans.h0 : SHELF_H);
    lv_obj_clear_flag(g_trans.card, LV_OBJ_FLAG_CLICKABLE);
    const shelf_app_t * app = &g_apps[app_index];
    lv_obj_set_style_bg_color(g_trans.card, lv_color_hex(shade(app->color, 34)), 0);
    lv_obj_set_style_bg_opa(g_trans.card, opening ? LV_OPA_TRANSP : LV_OPA_COVER, 0);
    lv_obj_set_style_radius(g_trans.card, opening ? g_trans.rad0 : 0, 0);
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
    lv_anim_set_duration(&a, 300);
    lv_anim_set_path_cb(&a, lv_anim_path_ease_out);
    lv_anim_set_exec_cb(&a, trans_anim_cb);
    lv_anim_set_completed_cb(&a, trans_complete_cb);
    lv_anim_start(&a);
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
    g_open_has_rect = false;
    g_closing = false;
    trans_start_rect(true, cell, app_index, x0, y0, ICON_SIZE, ICON_SIZE, 22);
}

static void start_open_from_rect(int app_index, int x0, int y0, int w0, int h0, int rad0)
{
    if (g_busy || app_index < 0 || app_index >= g_app_count) return;
    shelf_log("open app %s from widget rect (%d,%d %dx%d)", g_apps[app_index].id, x0, y0, w0, h0);
    shelf_notify_ui_set_chrome_visible(false);
    g_open_app = app_index;
    g_open_cell = NULL;
    g_open_has_rect = true;
    g_open_rx = x0;
    g_open_ry = y0;
    g_open_rw = w0;
    g_open_rh = h0;
    g_open_rrad = rad0;
    g_closing = false;
    trans_start_rect(true, NULL, app_index, x0, y0, w0, h0, rad0);
}

static void home_suspend_for_app(void)
{
    if (!g_scr || !g_app_view) return;
    /* Hide desktop siblings behind fullscreen app view so LVGL neither traverses
     * the desktop nor rejects Scroll-Blit due to covered background siblings. */
    lv_obj_set_style_bg_grad_dir(g_scr, LV_GRAD_DIR_NONE, 0);
    uint32_t cnt = lv_obj_get_child_count(g_scr);
    for (uint32_t i = 0; i < cnt && g_home_hidden_n < 64; i++) {
        lv_obj_t * c = lv_obj_get_child(g_scr, i);
        if (!c || c == g_app_view || lv_obj_has_flag(c, LV_OBJ_FLAG_HIDDEN)) continue;
        lv_obj_add_flag(c, LV_OBJ_FLAG_HIDDEN);
        g_home_hidden[g_home_hidden_n++] = c;
    }
}

static void home_resume_from_app(void)
{
    if (g_scr) lv_obj_set_style_bg_grad_dir(g_scr, LV_GRAD_DIR_VER, 0);
    for (int i = 0; i < g_home_hidden_n; i++) {
        if (g_home_hidden[i] && lv_obj_is_valid(g_home_hidden[i]))
            lv_obj_remove_flag(g_home_hidden[i], LV_OBJ_FLAG_HIDDEN);
    }
    g_home_hidden_n = 0;
}

static void start_close(void)
{
    if (g_busy || g_open_app < 0) return;
    g_closing = true;
    shelf_ime_hide();
    home_resume_from_app();
    if (g_app_view) lv_obj_add_flag(g_app_view, LV_OBJ_FLAG_HIDDEN);
    if (g_open_has_rect) {
        trans_start_rect(false, NULL, g_open_app,
                         g_open_rx, g_open_ry, g_open_rw, g_open_rh, g_open_rrad);
        return;
    }
    int x0, y0;
    compute_icon_rect(g_open_cell, &x0, &y0);
    trans_start_rect(false, g_open_cell, g_open_app, x0, y0, ICON_SIZE, ICON_SIZE, 22);
}

void shelf_ui_app_gesture(lv_dir_t dir)
{
    if (g_exit_locked || shelf_gallery_viewer_is_open()) return;
    if (dir == LV_DIR_TOP) start_close();
}

void shelf_ui_set_exit_locked(bool locked)
{
    g_exit_locked = locked;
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
    lv_dir_t dir = lv_indev_get_gesture_dir(indev);
    /* Prevent accidental exit to Desktop during fast upward list scrolling:
     * only accept LV_DIR_TOP return-home when the touch started in the bottom
     * home-bar zone (y >= SHELF_H - 44). */
    if (dir == LV_DIR_TOP && g_last_press_y < SHELF_H - 44) return;
    shelf_ui_app_gesture(dir);
}

/* Right-edge Q-elastic Power Menu pill (aligned with physical Power button above Vol HUD) */
#define PM_PILL_W    124
#define PM_PILL_H    228
#define PM_PILL_X    (SHELF_W - PM_PILL_W - 14)
#define PM_PILL_Y    74
#define PM_HIDDEN_X  (SHELF_W + 28)

static lv_obj_t * g_pm_root;
static lv_obj_t * g_pm_pill;
static bool g_pm_closing;
static bool g_pm_acting;
static bool g_pm_action_reboot;
static lv_timer_t * g_pm_exec_timer;

/* AriaOS Boot Splash (0.95s seamless pure-black handoff from U-Boot HIBY logo) */
static lv_obj_t * g_splash_root;
static lv_obj_t * g_splash_logo;
static lv_obj_t * g_splash_bars[3];
static lv_image_dsc_t g_splash_logo_dsc;
static lv_timer_t * g_splash_timer;
static int g_splash_stage;

static void splash_anim_y_cb(void * var, int32_t v) { lv_obj_set_y((lv_obj_t *) var, v); }
static void splash_anim_h_cb(void * var, int32_t v) { lv_obj_set_height((lv_obj_t *) var, v); }
static void splash_anim_opa_cb(void * var, int32_t v) { lv_obj_set_style_opa((lv_obj_t *) var, (lv_opa_t) v, 0); }

static void splash_bar_breath_cb(void * var, int32_t h)
{
    lv_obj_t * bar = (lv_obj_t *) var;
    if (!bar) return;
    lv_obj_set_height(bar, h);
    lv_obj_set_y(bar, 354 - h);
}

static void splash_fade_done_cb(lv_anim_t * a)
{
    (void) a;
    if (g_splash_timer) {
        lv_timer_delete(g_splash_timer);
        g_splash_timer = NULL;
    }
    if (g_splash_root) {
        lv_obj_delete(g_splash_root);
        g_splash_root = NULL;
    }
    g_splash_logo = NULL;
    g_splash_bars[0] = g_splash_bars[1] = g_splash_bars[2] = NULL;
}

static void splash_timer_cb(lv_timer_t * t)
{
    if (!g_splash_root) {
        lv_timer_delete(t);
        g_splash_timer = NULL;
        return;
    }
    g_splash_stage++;
    if (g_splash_stage == 1) {
        /* t = 320ms: silently pre-warm desktop widgets behind the solid black curtain */
        if (!shelf_oobe_is_active()) shelf_widgets_boot_prewarm(false);
        /* Gentle harmonic breath on center crest bar */
        if (g_splash_bars[1]) {
            lv_anim_t ab;
            lv_anim_init(&ab);
            lv_anim_set_var(&ab, g_splash_bars[1]);
            lv_anim_set_values(&ab, 34, 40);
            lv_anim_set_duration(&ab, 200);
            lv_anim_set_playback_duration(&ab, 200);
            lv_anim_set_path_cb(&ab, lv_anim_path_ease_in_out);
            lv_anim_set_exec_cb(&ab, splash_bar_breath_cb);
            lv_anim_start(&ab);
        }
        lv_timer_set_period(t, 440);
    } else {
        /* t = 760ms: final widget pre-warm pass, then reveal the ready Desktop */
        lv_timer_delete(t);
        g_splash_timer = NULL;
        if (!shelf_oobe_is_active()) shelf_widgets_boot_prewarm(true);

        /* Lift & fade foreground emblem first (still over solid black -> 60 FPS) */
        if (g_splash_logo) {
            lv_anim_t ay;
            lv_anim_init(&ay);
            lv_anim_set_var(&ay, g_splash_logo);
            lv_anim_set_values(&ay, 374, 362);
            lv_anim_set_duration(&ay, 140);
            lv_anim_set_path_cb(&ay, lv_anim_path_ease_in);
            lv_anim_set_exec_cb(&ay, splash_anim_y_cb);
            lv_anim_start(&ay);

            lv_anim_t ao;
            lv_anim_init(&ao);
            lv_anim_set_var(&ao, g_splash_logo);
            lv_anim_set_values(&ao, LV_OPA_COVER, 0);
            lv_anim_set_duration(&ao, 120);
            lv_anim_set_path_cb(&ao, lv_anim_path_ease_in);
            lv_anim_set_exec_cb(&ao, splash_anim_opa_cb);
            lv_anim_start(&ao);
        }
        for (int i = 0; i < 3; i++) {
            if (!g_splash_bars[i]) continue;
            lv_anim_t ao;
            lv_anim_init(&ao);
            lv_anim_set_var(&ao, g_splash_bars[i]);
            lv_anim_set_values(&ao, LV_OPA_COVER, 0);
            lv_anim_set_duration(&ao, 110);
            lv_anim_set_path_cb(&ao, lv_anim_path_ease_in);
            lv_anim_set_exec_cb(&ao, splash_anim_opa_cb);
            lv_anim_start(&ao);
        }

        /* Smoothly dissolve the black curtain to reveal the ready desktop */
        lv_anim_t ar;
        lv_anim_init(&ar);
        lv_anim_set_var(&ar, g_splash_root);
        lv_anim_set_values(&ar, LV_OPA_COVER, 0);
        lv_anim_set_delay(&ar, 70);
        lv_anim_set_duration(&ar, 200);
        lv_anim_set_path_cb(&ar, lv_anim_path_ease_out);
        lv_anim_set_exec_cb(&ar, splash_anim_opa_cb);
        lv_anim_set_completed_cb(&ar, splash_fade_done_cb);
        lv_anim_start(&ar);
    }
}

static void boot_splash_start(void)
{
    if (g_splash_root) return;
    g_splash_stage = 0;

    g_splash_root = lv_obj_create(lv_layer_top());
    lv_obj_remove_style_all(g_splash_root);
    lv_obj_set_pos(g_splash_root, 0, 0);
    lv_obj_set_size(g_splash_root, SHELF_W, SHELF_H);
    lv_obj_clear_flag(g_splash_root, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_add_flag(g_splash_root, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_bg_color(g_splash_root, lv_color_black(), 0);
    lv_obj_set_style_bg_opa(g_splash_root, LV_OPA_COVER, 0);

    /* 3 staggered rainbow audio/air crest bars matching U-Boot HIBY palette */
    static const int bar_dx[3] = { -15, 0, 15 };
    static const int bar_h[3]  = { 20, 34, 24 };
    static const uint32_t bar_col[3] = { 0x92B4FFu, 0xF6A2BDu, 0x9AE0C6u };
    const int bar_base_y = 354;

    for (int i = 0; i < 3; i++) {
        lv_obj_t * b = lv_obj_create(g_splash_root);
        lv_obj_remove_style_all(b);
        lv_obj_set_pos(b, 240 + bar_dx[i] - 3, bar_base_y + 10);
        lv_obj_set_size(b, 7, 6);
        lv_obj_clear_flag(b, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_set_style_bg_color(b, lv_color_hex(bar_col[i]), 0);
        lv_obj_set_style_bg_opa(b, LV_OPA_COVER, 0);
        lv_obj_set_style_radius(b, 4, 0);
        lv_obj_set_style_opa(b, 0, 0);
        g_splash_bars[i] = b;

        uint32_t dly = (uint32_t) (i * 55);
        lv_anim_t ay;
        lv_anim_init(&ay);
        lv_anim_set_var(&ay, b);
        lv_anim_set_values(&ay, bar_base_y + 10, bar_base_y - bar_h[i]);
        lv_anim_set_delay(&ay, dly);
        lv_anim_set_duration(&ay, 250);
        lv_anim_set_path_cb(&ay, lv_anim_path_overshoot);
        lv_anim_set_exec_cb(&ay, splash_anim_y_cb);
        lv_anim_start(&ay);

        lv_anim_t ah;
        lv_anim_init(&ah);
        lv_anim_set_var(&ah, b);
        lv_anim_set_values(&ah, 6, bar_h[i]);
        lv_anim_set_delay(&ah, dly);
        lv_anim_set_duration(&ah, 250);
        lv_anim_set_path_cb(&ah, lv_anim_path_overshoot);
        lv_anim_set_exec_cb(&ah, splash_anim_h_cb);
        lv_anim_start(&ah);

        lv_anim_t ao;
        lv_anim_init(&ao);
        lv_anim_set_var(&ao, b);
        lv_anim_set_values(&ao, 0, LV_OPA_COVER);
        lv_anim_set_delay(&ao, dly);
        lv_anim_set_duration(&ao, 160);
        lv_anim_set_path_cb(&ao, lv_anim_path_ease_out);
        lv_anim_set_exec_cb(&ao, splash_anim_opa_cb);
        lv_anim_start(&ao);
    }

    /* Pre-baked Outfit SemiBold + Light "AriaOS" pastel rainbow wordmark */
    memset(&g_splash_logo_dsc, 0, sizeof(g_splash_logo_dsc));
    g_splash_logo_dsc.header.magic = LV_IMAGE_HEADER_MAGIC;
    g_splash_logo_dsc.header.cf = LV_COLOR_FORMAT_RGB565;
    g_splash_logo_dsc.header.w = ARIA_LOGO_W;
    g_splash_logo_dsc.header.h = ARIA_LOGO_H;
    g_splash_logo_dsc.header.stride = ARIA_LOGO_W * 2;
    g_splash_logo_dsc.data_size = ARIA_LOGO_W * ARIA_LOGO_H * 2;
    g_splash_logo_dsc.data = (const uint8_t *) k_aria_logo_rgb565;

    g_splash_logo = lv_image_create(g_splash_root);
    lv_obj_remove_style_all(g_splash_logo);
    lv_image_set_src(g_splash_logo, &g_splash_logo_dsc);
    lv_image_set_inner_align(g_splash_logo, LV_IMAGE_ALIGN_TOP_LEFT);
    lv_obj_set_size(g_splash_logo, ARIA_LOGO_W, ARIA_LOGO_H);
    lv_obj_set_pos(g_splash_logo, (SHELF_W - ARIA_LOGO_W) / 2, 392);
    lv_obj_set_style_opa(g_splash_logo, 0, 0);
    lv_obj_clear_flag(g_splash_logo, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);

    lv_anim_t aly;
    lv_anim_init(&aly);
    lv_anim_set_var(&aly, g_splash_logo);
    lv_anim_set_values(&aly, 392, 374);
    lv_anim_set_delay(&aly, 30);
    lv_anim_set_duration(&aly, 280);
    lv_anim_set_path_cb(&aly, lv_anim_path_ease_out);
    lv_anim_set_exec_cb(&aly, splash_anim_y_cb);
    lv_anim_start(&aly);

    lv_anim_t alo;
    lv_anim_init(&alo);
    lv_anim_set_var(&alo, g_splash_logo);
    lv_anim_set_values(&alo, 0, LV_OPA_COVER);
    lv_anim_set_delay(&alo, 30);
    lv_anim_set_duration(&alo, 210);
    lv_anim_set_path_cb(&alo, lv_anim_path_ease_out);
    lv_anim_set_exec_cb(&alo, splash_anim_opa_cb);
    lv_anim_start(&alo);

    lv_obj_move_foreground(g_splash_root);
    g_splash_timer = lv_timer_create(splash_timer_cb, 320, NULL);
}

static void pm_anim_x_cb(void * var, int32_t v) { lv_obj_set_x((lv_obj_t *) var, v); }
static void pm_spin_cb(void * var, int32_t v) { lv_arc_set_rotation((lv_obj_t *) var, v); }

static void pm_destroy_now(void)
{
    if (g_pm_exec_timer) {
        lv_timer_delete(g_pm_exec_timer);
        g_pm_exec_timer = NULL;
    }
    if (g_pm_pill) {
        lv_anim_delete(g_pm_pill, pm_anim_x_cb);
    }
    if (g_pm_root) {
        lv_obj_delete(g_pm_root);
        g_pm_root = NULL;
    }
    g_pm_pill = NULL;
    g_pm_closing = false;
    g_pm_acting = false;
}

static void pm_close_done_cb(lv_anim_t * a)
{
    (void) a;
    if (g_pm_closing) pm_destroy_now();
}

static void pm_retract_phase2_cb(lv_anim_t * a)
{
    (void) a;
    if (!g_pm_closing || !g_pm_pill) return;
    lv_anim_t out;
    lv_anim_init(&out);
    lv_anim_set_var(&out, g_pm_pill);
    lv_anim_set_values(&out, (int32_t) lv_obj_get_x(g_pm_pill), PM_HIDDEN_X);
    lv_anim_set_duration(&out, 195);
    lv_anim_set_path_cb(&out, lv_anim_path_ease_in);
    lv_anim_set_exec_cb(&out, pm_anim_x_cb);
    lv_anim_set_completed_cb(&out, pm_close_done_cb);
    lv_anim_start(&out);
}

static void power_menu_close(bool animate)
{
    if (!g_pm_root || g_pm_acting) return;
    if (!animate || !g_pm_pill) {
        pm_destroy_now();
        return;
    }
    if (g_pm_closing) return;
    g_pm_closing = true;

    /* Same 2-phase Q-elastic anticipation retract as the Volume HUD:
     * slight inward nudge (-8px, 65ms) followed by snappy whip off the right edge. */
    lv_anim_delete(g_pm_pill, pm_anim_x_cb);
    int cur_x = (int) lv_obj_get_x(g_pm_pill);
    lv_anim_t nudge;
    lv_anim_init(&nudge);
    lv_anim_set_var(&nudge, g_pm_pill);
    lv_anim_set_values(&nudge, cur_x, cur_x - 8);
    lv_anim_set_duration(&nudge, 65);
    lv_anim_set_path_cb(&nudge, lv_anim_path_ease_out);
    lv_anim_set_exec_cb(&nudge, pm_anim_x_cb);
    lv_anim_set_completed_cb(&nudge, pm_retract_phase2_cb);
    lv_anim_start(&nudge);
}

static void pm_exec_timer_cb(lv_timer_t * t)
{
    (void) t;
    g_pm_exec_timer = NULL;
    shelf_audioc_command("stop");
    shelf_cover_pak_shutdown();
    sync();
    if (g_pm_action_reboot) {
        shelf_log("power menu: executing reboot (keeping current boot_target)");
        shelf_power_reboot();
    } else {
        shelf_log("power menu: executing power off (keeping current boot_target)");
        shelf_power_shutdown();
    }
#ifdef HOST_PREVIEW
    g_pm_acting = false;
    power_menu_close(true);
#endif
}

static void pm_trigger_action(bool is_reboot)
{
    if (!g_pm_root || !g_pm_pill || g_pm_acting) return;
    g_pm_acting = true;
    g_pm_action_reboot = is_reboot;
    bool dark = shelf_ui_dark_mode();

    lv_anim_delete(g_pm_pill, pm_anim_x_cb);
    lv_obj_set_x(g_pm_pill, PM_PILL_X);
    lv_obj_clean(g_pm_pill);

    uint32_t accent = is_reboot ? (dark ? 0xD0BCFFu : 0x6750A4u)
                                : (dark ? 0xF26C6Eu : 0xD9383Au);
    lv_obj_t * arc = lv_arc_create(g_pm_pill);
    lv_obj_remove_style_all(arc);
    lv_obj_set_size(arc, 44, 44);
    lv_obj_set_pos(arc, (PM_PILL_W - 44) / 2, 66);
    lv_arc_set_bg_angles(arc, 0, 360);
    lv_arc_set_angles(arc, 0, 105);
    lv_obj_set_style_arc_width(arc, 4, LV_PART_MAIN);
    lv_obj_set_style_arc_color(arc, lv_color_hex(accent), LV_PART_MAIN);
    lv_obj_set_style_arc_opa(arc, 42, LV_PART_MAIN);
    lv_obj_set_style_arc_width(arc, 4, LV_PART_INDICATOR);
    lv_obj_set_style_arc_color(arc, lv_color_hex(accent), LV_PART_INDICATOR);
    lv_obj_set_style_arc_opa(arc, LV_OPA_COVER, LV_PART_INDICATOR);
    lv_obj_set_style_arc_rounded(arc, true, LV_PART_INDICATOR);
    lv_obj_clear_flag(arc, LV_OBJ_FLAG_CLICKABLE);

    lv_anim_t as;
    lv_anim_init(&as);
    lv_anim_set_var(&as, arc);
    lv_anim_set_values(&as, 0, 360);
    lv_anim_set_duration(&as, 850);
    lv_anim_set_repeat_count(&as, LV_ANIM_REPEAT_INFINITE);
    lv_anim_set_exec_cb(&as, pm_spin_cb);
    lv_anim_start(&as);

    lv_obj_t * lbl = lv_label_create(g_pm_pill);
    lv_label_set_text(lbl, TR(is_reboot ? "正在重启…" : "正在关机…"));
    if (g_font_14) lv_obj_set_style_text_font(lbl, g_font_14, 0);
    lv_obj_set_style_text_color(lbl, lv_color_hex(LIGHT_INK), 0);
    lv_obj_set_style_text_align(lbl, LV_TEXT_ALIGN_CENTER, 0);
    lv_label_set_long_mode(lbl, LV_LABEL_LONG_MODE_WRAP);
    lv_obj_set_pos(lbl, 8, 128);
    lv_obj_set_width(lbl, PM_PILL_W - 16);

    g_pm_exec_timer = lv_timer_create(pm_exec_timer_cb, 420, NULL);
    if (g_pm_exec_timer) lv_timer_set_repeat_count(g_pm_exec_timer, 1);
}

static void pm_backdrop_cb(lv_event_t * e)
{
    (void) e;
    power_menu_close(true);
}

static void pm_card_stop_cb(lv_event_t * e)
{
    lv_event_stop_bubbling(e);
}

static void pm_poweroff_cb(lv_event_t * e)
{
    lv_event_stop_bubbling(e);
    pm_trigger_action(false);
}

static void pm_reboot_cb(lv_event_t * e)
{
    lv_event_stop_bubbling(e);
    pm_trigger_action(true);
}

static void power_menu_open(void)
{
    if (g_ms_overlay) return;
    if (g_pm_root && !g_pm_closing) return;
    if (g_pm_root) pm_destroy_now();

    shelf_vol_hud_dismiss();
    bool dark = shelf_ui_dark_mode();

    /* Static subtle dark dim veil (zero per-frame full-screen fade -> 60 FPS spring!) */
    g_pm_root = lv_obj_create(lv_layer_top());
    lv_obj_remove_style_all(g_pm_root);
    lv_obj_set_pos(g_pm_root, 0, 0);
    lv_obj_set_size(g_pm_root, SHELF_W, SHELF_H);
    lv_obj_clear_flag(g_pm_root, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_add_flag(g_pm_root, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_bg_color(g_pm_root, lv_color_hex(0x0B0814), 0);
    lv_obj_set_style_bg_opa(g_pm_root, dark ? 115 : 88, 0);
    lv_obj_add_event_cb(g_pm_root, pm_backdrop_cb, LV_EVENT_PRESSED, NULL);

    /* Right-edge floating Material 3 capsule aligned with the physical Power button */
    g_pm_pill = lv_obj_create(g_pm_root);
    lv_obj_remove_style_all(g_pm_pill);
    lv_obj_set_pos(g_pm_pill, PM_HIDDEN_X, PM_PILL_Y);
    lv_obj_set_size(g_pm_pill, PM_PILL_W, PM_PILL_H);
    lv_obj_clear_flag(g_pm_pill, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_add_flag(g_pm_pill, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_bg_color(g_pm_pill, lv_color_hex(dark ? 0x231F2E : 0xFAF9FC), 0);
    lv_obj_set_style_bg_opa(g_pm_pill, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(g_pm_pill, 34, 0);
    lv_obj_set_style_border_width(g_pm_pill, 1, 0);
    lv_obj_set_style_border_color(g_pm_pill, lv_color_hex(dark ? 0x3D3652 : 0xE2DCEB), 0);
    lv_obj_set_style_border_opa(g_pm_pill, LV_OPA_COVER, 0);
    lv_obj_set_style_shadow_width(g_pm_pill, 18, 0);
    lv_obj_set_style_shadow_color(g_pm_pill, lv_color_hex(0x161024), 0);
    lv_obj_set_style_shadow_opa(g_pm_pill, 46, 0);
    lv_obj_add_event_cb(g_pm_pill, pm_card_stop_cb, LV_EVENT_PRESSED, NULL);
    lv_obj_add_event_cb(g_pm_pill, pm_card_stop_cb, LV_EVENT_SHORT_CLICKED, NULL);

    const int btn_w = PM_PILL_W - 20;
    const int btn_h = 99;

    /* Top tile: Power Off (Crimson M3 tonal squircle, right beside Power key) */
    lv_obj_t * po_btn = lv_obj_create(g_pm_pill);
    lv_obj_remove_style_all(po_btn);
    lv_obj_set_pos(po_btn, 10, 10);
    lv_obj_set_size(po_btn, btn_w, btn_h);
    lv_obj_clear_flag(po_btn, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_add_flag(po_btn, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_bg_color(po_btn, lv_color_hex(dark ? 0x3E2027 : 0xFDE7E6), 0);
    lv_obj_set_style_bg_color(po_btn, lv_color_hex(dark ? 0x572B35 : 0xF6C8C5), LV_STATE_PRESSED);
    lv_obj_set_style_bg_opa(po_btn, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(po_btn, 24, 0);
    lv_obj_add_event_cb(po_btn, pm_card_stop_cb, LV_EVENT_PRESSED, NULL);
    lv_obj_add_event_cb(po_btn, pm_poweroff_cb, LV_EVENT_SHORT_CLICKED, NULL);

    lv_obj_t * po_ic_bg = lv_obj_create(po_btn);
    lv_obj_remove_style_all(po_ic_bg);
    lv_obj_set_pos(po_ic_bg, (btn_w - 46) / 2, 14);
    lv_obj_set_size(po_ic_bg, 46, 46);
    lv_obj_clear_flag(po_ic_bg, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_style_bg_color(po_ic_bg, lv_color_hex(dark ? 0xE55357 : 0xD9383A), 0);
    lv_obj_set_style_bg_opa(po_ic_bg, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(po_ic_bg, 23, 0);
    lv_obj_t * po_ic = shelf_icon_create(po_ic_bg, "power_settings_new", 11, 11, 24);
    lv_obj_set_style_image_recolor(po_ic, lv_color_white(), 0);
    lv_obj_set_style_image_recolor_opa(po_ic, LV_OPA_COVER, 0);
    lv_obj_clear_flag(po_ic, LV_OBJ_FLAG_CLICKABLE);

    lv_obj_t * po_lbl = lv_label_create(po_btn);
    lv_label_set_text(po_lbl, TR("关机"));
    if (g_font_14) lv_obj_set_style_text_font(po_lbl, g_font_14, 0);
    lv_obj_set_style_text_color(po_lbl, lv_color_hex(dark ? 0xFFDAD6 : 0xA8201A), 0);
    lv_obj_set_style_text_align(po_lbl, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_pos(po_lbl, 4, 68);
    lv_obj_set_width(po_lbl, btn_w - 8);

    /* Bottom tile: Restart (Primary M3 tonal squircle) */
    lv_obj_t * rb_btn = lv_obj_create(g_pm_pill);
    lv_obj_remove_style_all(rb_btn);
    lv_obj_set_pos(rb_btn, 10, 10 + btn_h + 10);
    lv_obj_set_size(rb_btn, btn_w, btn_h);
    lv_obj_clear_flag(rb_btn, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_add_flag(rb_btn, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_bg_color(rb_btn, lv_color_hex(dark ? 0x2E2742 : 0xEAE2F8), 0);
    lv_obj_set_style_bg_color(rb_btn, lv_color_hex(dark ? 0x40365C : 0xD9CBF2), LV_STATE_PRESSED);
    lv_obj_set_style_bg_opa(rb_btn, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(rb_btn, 24, 0);
    lv_obj_add_event_cb(rb_btn, pm_card_stop_cb, LV_EVENT_PRESSED, NULL);
    lv_obj_add_event_cb(rb_btn, pm_reboot_cb, LV_EVENT_SHORT_CLICKED, NULL);

    lv_obj_t * rb_ic_bg = lv_obj_create(rb_btn);
    lv_obj_remove_style_all(rb_ic_bg);
    lv_obj_set_pos(rb_ic_bg, (btn_w - 46) / 2, 14);
    lv_obj_set_size(rb_ic_bg, 46, 46);
    lv_obj_clear_flag(rb_ic_bg, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_style_bg_color(rb_ic_bg, lv_color_hex(LIGHT_PRIMARY), 0);
    lv_obj_set_style_bg_opa(rb_ic_bg, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(rb_ic_bg, 23, 0);
    lv_obj_t * rb_ic = shelf_icon_create(rb_ic_bg, "refresh", 11, 11, 24);
    lv_obj_set_style_image_recolor(rb_ic, lv_color_hex(dark ? 0x21123A : 0xFFFFFF), 0);
    lv_obj_set_style_image_recolor_opa(rb_ic, LV_OPA_COVER, 0);
    lv_obj_clear_flag(rb_ic, LV_OBJ_FLAG_CLICKABLE);

    lv_obj_t * rb_lbl = lv_label_create(rb_btn);
    lv_label_set_text(rb_lbl, TR("重启"));
    if (g_font_14) lv_obj_set_style_text_font(rb_lbl, g_font_14, 0);
    lv_obj_set_style_text_color(rb_lbl, lv_color_hex(LIGHT_INK), 0);
    lv_obj_set_style_text_align(rb_lbl, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_pos(rb_lbl, 4, 68);
    lv_obj_set_width(rb_lbl, btn_w - 8);

    lv_obj_move_foreground(g_pm_root);

    /* Q-elastic right-edge spring pop-in matching Volume HUD */
    lv_anim_t a;
    lv_anim_init(&a);
    lv_anim_set_var(&a, g_pm_pill);
    lv_anim_set_values(&a, PM_HIDDEN_X, PM_PILL_X);
    lv_anim_set_duration(&a, 240);
    lv_anim_set_path_cb(&a, lv_anim_path_overshoot);
    lv_anim_set_exec_cb(&a, pm_anim_x_cb);
    lv_anim_start(&a);
}

static void home_control_center_cb(lv_event_t * e)
{
    lv_event_stop_bubbling(e);
    lv_indev_t * indev = lv_event_get_indev(e);
    if (indev) {
        lv_point_t pt;
        lv_indev_get_point(indev, &pt);
        shelf_drawer_open_at_x((int) pt.x);
    } else {
        shelf_drawer_open();
    }
}

static void edge_gesture_arm(lv_indev_t * indev, int x, int y)
{
    g_last_press_y = y;
    g_edge_indev = indev;
    g_edge_x0 = x;
    g_edge_y0 = y;
    g_edge_fired = false;
    g_edge_mode = 0;
    g_edge_was_down = true;
    bool blocked = g_closing || g_busy || g_ms_overlay != NULL ||
                   g_pm_root != NULL || g_splash_root != NULL ||
                   shelf_oobe_is_active() ||
                   shelf_drawer_is_open() || shelf_lockscreen_is_locked();
    if (!blocked) {
        if (y >= SHELF_H - 52 && g_open_app >= 0 && !g_exit_locked &&
            !shelf_gallery_viewer_is_open()) {
            g_edge_mode = 1; /* Non-blocking bottom swipe-up to Home */
        } else if (y <= 52 && !g_home_edit_mode && !g_dragging &&
                   !g_picker_root && !g_dock_picker_root) {
            g_edge_mode = 2; /* Non-blocking top pull-down for Drawer/Notif */
        }
    }
}

static bool edge_gesture_check(lv_indev_t * indev, bool allow_gesture_dir)
{
    if (!indev || g_edge_mode == 0 || g_edge_fired) return false;
    lv_point_t pt;
    lv_indev_get_point(indev, &pt);
    int dy = (int) pt.y - g_edge_y0;
    int dx = (int) pt.x - g_edge_x0;
    lv_dir_t gdir = allow_gesture_dir ? lv_indev_get_gesture_dir(indev) : LV_DIR_NONE;

    if (g_edge_mode == 1) {
        if ((dy <= -26 && -dy > abs(dx)) || gdir == LV_DIR_TOP) {
            g_edge_fired = true;
            g_edge_mode = 0;
            g_edge_indev = NULL;
            lv_indev_reset(indev, NULL);
            shelf_ui_app_gesture(LV_DIR_TOP);
            return true;
        }
    } else if (g_edge_mode == 2) {
        if ((dy >= 24 && dy > abs(dx)) || gdir == LV_DIR_BOTTOM) {
            int x0 = g_edge_x0;
            g_edge_fired = true;
            g_edge_mode = 0;
            g_edge_indev = NULL;
            lv_indev_reset(indev, NULL);
            if (g_tileview && g_open_app < 0 && !g_dragging && !g_home_edit_mode) {
                int target_x = tile_index_for_real_page(g_active_page) * SHELF_W;
                if ((int) lv_obj_get_scroll_x(g_tileview) != target_x) {
                    lv_obj_scroll_to_x(g_tileview, target_x, LV_ANIM_OFF);
                    lv_obj_update_layout(g_tileview);
                }
            }
            shelf_drawer_open_at_x(x0);
            return true;
        }
    }
    return false;
}

static void edge_gesture_poll(void)
{
    /* Poll pointer indev state directly every 20ms so edge drags are tracked
     * even over non-clickable regions (LVGL 9 never forwards LV_EVENT_PRESSING
     * to indev listeners, and skips LV_EVENT_PRESSED if act_obj is NULL). */
    lv_indev_t * ptr = NULL;
    for (lv_indev_t * in = lv_indev_get_next(NULL); in; in = lv_indev_get_next(in)) {
        if (lv_indev_get_type(in) == LV_INDEV_TYPE_POINTER) {
            ptr = in;
            break;
        }
    }
    if (!ptr) return;

    bool down = (lv_indev_get_state(ptr) == LV_INDEV_STATE_PRESSED);
    if (down) {
        lv_point_t pt;
        lv_indev_get_point(ptr, &pt);
        if (!g_edge_was_down) {
            edge_gesture_arm(ptr, (int) pt.x, (int) pt.y);
        } else if (g_edge_mode != 0 && !g_edge_fired) {
            edge_gesture_check(ptr, false);
        }
    } else if (g_edge_was_down) {
        if (g_edge_mode != 0 && !g_edge_fired)
            edge_gesture_check(ptr, false);
        g_edge_was_down = false;
        g_edge_mode = 0;
        g_edge_fired = false;
        g_edge_indev = NULL;
    }
}

static void input_activity_cb(lv_event_t * e)
{
    lv_event_code_t code = lv_event_get_code(e);
    if (code == LV_EVENT_DELETE) return;
    shelf_power_activity();

    lv_indev_t * indev = lv_event_get_indev(e);
    if (indev && lv_indev_get_type(indev) == LV_INDEV_TYPE_POINTER) {
        lv_point_t pt;
        lv_indev_get_point(indev, &pt);
        if (code == LV_EVENT_PRESSED) {
            if (!g_edge_was_down)
                edge_gesture_arm(indev, (int) pt.x, (int) pt.y);
        } else if (code == LV_EVENT_GESTURE) {
            edge_gesture_check(indev, true);
        } else if (code == LV_EVENT_RELEASED) {
            edge_gesture_check(indev, false);
            g_edge_was_down = false;
            g_edge_mode = 0;
            g_edge_fired = false;
            g_edge_indev = NULL;
        }
    }

    if (code == LV_EVENT_PRESSED || code == LV_EVENT_PRESSING ||
        code == LV_EVENT_RELEASED || code == LV_EVENT_PRESS_LOST ||
        code == LV_EVENT_GESTURE || code == LV_EVENT_KEY) {
        shelf_cover_pak_notify_interaction();
    }
}

static void screen_catcher_cb(lv_event_t * e)
{
    lv_indev_t * indev = lv_event_get_indev(e);
    lv_point_t p = { 0, 0 };
    if (indev) lv_indev_get_point(indev, &p);

    bool fading = shelf_power_is_fading_off();
    if (!shelf_ui_double_tap_wake()) {
        /* Without double-tap wake the touch panel is powered down with the
         * display; still allow a tap to cancel the short fade-out. */
        if (fading) {
            g_tap_wake_armed = false;
            shelf_power_activity();
            ui_screen_set(true);
        }
        return;
    }
    if (fading) {
        g_tap_wake_armed = false;
        shelf_power_activity();
        ui_screen_set(true);
        return;
    }

    uint32_t now = lv_tick_get();
    if (g_tap_wake_armed && (uint32_t) (now - g_tap_wake_ms) <= 400u &&
        abs((int) p.x - g_tap_wake_x) <= 60 &&
        abs((int) p.y - g_tap_wake_y) <= 60) {
        g_tap_wake_armed = false;
        shelf_power_activity();
        ui_screen_set(true);
        return;
    }
    g_tap_wake_armed = true;
    g_tap_wake_ms = now;
    g_tap_wake_x = (int) p.x;
    g_tap_wake_y = (int) p.y;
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

static void ui_finish_sleep_blackout(void)
{
    g_pending_sleep_blackout = false;
    g_tap_wake_armed = false;
    if (g_screen_off_catcher) {
        lv_obj_set_style_bg_opa(g_screen_off_catcher, LV_OPA_COVER, 0);
        lv_obj_remove_flag(g_screen_off_catcher, LV_OBJ_FLAG_HIDDEN);
        lv_obj_move_foreground(g_screen_off_catcher);
    }
    if (shelf_lockscreen_enabled_get() && !shelf_oobe_is_active())
        shelf_lockscreen_set_locked(true);
    shelf_lockscreen_show(false);
    if (shelf_drawer_is_open()) shelf_drawer_close();
}

static void ui_screen_set(bool on)
{
    bool was_on = shelf_power_screen_is_on();
    g_tap_wake_armed = false;
    shelf_power_screen_set(on);
    if (!on) {
        if (shelf_power_is_fading_off()) {
            /* Let the live screen smoothly dim via backlight ramp instead of
             * painting opaque black on frame 0; catcher stays transparent to
             * intercept taps and cancel sleep mid-fade. */
            if (g_screen_off_catcher) {
                lv_obj_set_style_bg_opa(g_screen_off_catcher, LV_OPA_TRANSP, 0);
                lv_obj_remove_flag(g_screen_off_catcher, LV_OBJ_FLAG_HIDDEN);
                lv_obj_move_foreground(g_screen_off_catcher);
            }
            g_pending_sleep_blackout = was_on;
        } else {
            /* Instant screen-off: cover with opaque black before hiding lockscreen. */
            g_pending_sleep_blackout = false;
            if (g_screen_off_catcher) {
                lv_obj_set_style_bg_opa(g_screen_off_catcher, LV_OPA_COVER, 0);
                lv_obj_remove_flag(g_screen_off_catcher, LV_OBJ_FLAG_HIDDEN);
                lv_obj_move_foreground(g_screen_off_catcher);
            }
            if (was_on && shelf_lockscreen_enabled_get() && !shelf_oobe_is_active())
                shelf_lockscreen_set_locked(true);
            shelf_lockscreen_show(false);
            if (shelf_drawer_is_open()) shelf_drawer_close();
        }
    } else {
        g_pending_sleep_blackout = false;
        if (!shelf_oobe_is_active())
            shelf_lockscreen_show(shelf_lockscreen_is_locked());
        else
            shelf_lockscreen_show(false);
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

static void toast_opa_exec(void * var, int32_t v)
{
    lv_obj_set_style_opa((lv_obj_t *) var, (lv_opa_t) v, 0);
}

static void toast_ty_exec(void * var, int32_t v)
{
    lv_obj_set_style_translate_y((lv_obj_t *) var, v, 0);
}

static void toast_fade_out_done(lv_anim_t * a)
{
    (void) a;
    if (g_toast_fading_out && g_toast) {
        g_toast_fading_out = false;
        lv_obj_add_flag(g_toast, LV_OBJ_FLAG_HIDDEN);
        lv_obj_set_style_translate_y(g_toast, 0, 0);
    }
}

static void show_toast(const char * text, uint32_t ms)
{
    if (shelf_oobe_is_active()) return;
    if (!g_toast || !g_toast_label) return;
    lv_anim_delete(g_toast, toast_opa_exec);
    lv_anim_delete(g_toast, toast_ty_exec);
    g_toast_fading_out = false;
    lv_obj_set_style_bg_color(g_toast, lv_color_hex(LIGHT_SELECTED), 0);
    lv_obj_set_style_bg_opa(g_toast, LV_OPA_COVER, 0);
    lv_obj_set_style_text_color(g_toast_label, lv_color_hex(LIGHT_INK), 0);
    lv_label_set_text(g_toast_label, text ? text : "");
    lv_obj_align(g_toast, LV_ALIGN_BOTTOM_MID, 0, -168);
    lv_obj_remove_flag(g_toast, LV_OBJ_FLAG_HIDDEN);
    lv_obj_move_foreground(g_toast);
    lv_obj_set_style_opa(g_toast, 0, 0);
    lv_obj_set_style_translate_y(g_toast, 14, 0);

    lv_anim_t ao;
    lv_anim_init(&ao);
    lv_anim_set_var(&ao, g_toast);
    lv_anim_set_values(&ao, 0, LV_OPA_COVER);
    lv_anim_set_duration(&ao, 180);
    lv_anim_set_path_cb(&ao, lv_anim_path_ease_out);
    lv_anim_set_exec_cb(&ao, toast_opa_exec);
    lv_anim_start(&ao);

    lv_anim_t ay;
    lv_anim_init(&ay);
    lv_anim_set_var(&ay, g_toast);
    lv_anim_set_values(&ay, 14, 0);
    lv_anim_set_duration(&ay, 180);
    lv_anim_set_path_cb(&ay, lv_anim_path_ease_out);
    lv_anim_set_exec_cb(&ay, toast_ty_exec);
    lv_anim_start(&ay);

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
    bool screen_on = shelf_power_screen_is_on();
    if (screen_on || ev->action == SHELF_ACT_SCREEN_TOGGLE)
        shelf_power_activity();
    if (g_ms_overlay) {
        /* While USB mass storage holds the TF card, block all audio/volume/media
         * hardware keys; only allow toggling the screen sleep/wake safely. */
        if (ev->action == SHELF_ACT_SCREEN_TOGGLE)
            ui_screen_set(!screen_on);
        return;
    }
    bool usb_dac = shelf_mtp_usb_dac_active();
    /* Hardware keys operate directly while locked OR screen-off without waking
     * the screen! Only SCREEN_TOGGLE wakes/sleeps the display. */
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
        if (screen_on) shelf_vol_hud_on_key(nv);
        break;
    }
    case SHELF_ACT_SCREEN_TOGGLE:
        if (g_pm_root && !g_pm_acting) {
            power_menu_close(true);
        } else {
            ui_screen_set(!screen_on);
        }
        break;
    case SHELF_ACT_POWER_OFF:
        shelf_log("keys: power menu requested");
        if (!screen_on) ui_screen_set(true);
        power_menu_open();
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
        if (screen_on) show_toast(TR(ev->action == SHELF_ACT_SEEK_FWD ? "快进" : "快退"), 900);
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
        show_toast(TR("截图失败"), 1500);
        return false;
    }
    int w = (int) snap->header.w;
    int h = (int) snap->header.h;
    uint32_t stride = snap->header.stride;
    uint8_t * rgb = (uint8_t *) malloc((size_t) w * (size_t) h * 3u);
    if (!rgb || w <= 0 || h <= 0 || stride < (uint32_t) w * 2u) {
        free(rgb);
        lv_draw_buf_destroy(snap);
        show_toast(TR("截图失败"), 1500);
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
    mkdir("/card/Screenshots", 0777);
    if (access("/card/Screenshots", W_OK) == 0) dir = "/card/Screenshots";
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
        show_toast(TR("截图失败"), 1500);
        return false;
    }
    FILE * f = fopen(path, "wb");
    bool ok = f && fwrite(png, 1, png_size, f) == png_size;
    if (f && fclose(f) != 0) ok = false;
    free(png);
    if (!ok) {
        unlink(path);
        shelf_log("screenshot: write failed %s", path);
        show_toast(TR("截图失败"), 1500);
        return false;
    }
    shelf_log("screenshot: saved %s (%u bytes)", path, (unsigned) png_size);
    show_toast(TR("截图已保存"), 1600);
    return true;
}

static void deferred_screenshot_cb(lv_timer_t * t)
{
    (void) t;
    (void) ui_take_screenshot();
}

void shelf_ui_request_screenshot(void)
{
    lv_timer_t * t = lv_timer_create(deferred_screenshot_cb, 260, NULL);
    if (t) lv_timer_set_repeat_count(t, 1);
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
    edge_gesture_poll();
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

static void build_global_status(void)
{
    build_battery_widget();
    (void) g_cc_pull_x0;
    (void) g_cc_pull_y0;
    (void) g_cc_pull_fired;
    g_cc_pull_strip = NULL;

    g_toast = lv_obj_create(lv_layer_top());
    lv_obj_remove_style_all(g_toast);
    lv_obj_set_size(g_toast, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
    lv_obj_set_style_max_width(g_toast, 416, 0);
    lv_obj_set_style_pad_hor(g_toast, 22, 0);
    lv_obj_set_style_pad_ver(g_toast, 11, 0);
    lv_obj_clear_flag(g_toast, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_style_bg_color(g_toast, lv_color_hex(LIGHT_SELECTED), 0);
    lv_obj_set_style_bg_opa(g_toast, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(g_toast, 22, 0);
    lv_obj_set_style_border_width(g_toast, 0, 0);
    lv_obj_set_style_shadow_width(g_toast, 0, 0);
    lv_obj_align(g_toast, LV_ALIGN_BOTTOM_MID, 0, -168);
    lv_obj_add_flag(g_toast, LV_OBJ_FLAG_HIDDEN);
    g_toast_label = lv_label_create(g_toast);
    if (g_font_14) lv_obj_set_style_text_font(g_toast_label, g_font_14, 0);
    lv_obj_set_style_text_color(g_toast_label, lv_color_hex(LIGHT_INK), 0);
    lv_obj_set_style_text_align(g_toast_label, LV_TEXT_ALIGN_CENTER, 0);
    lv_label_set_text(g_toast_label, "");

    g_screen_off_catcher = new_obj(lv_layer_top(), 0, 0, SHELF_W, SHELF_H);
    lv_obj_set_style_bg_color(g_screen_off_catcher, lv_color_black(), 0);
    lv_obj_set_style_bg_opa(g_screen_off_catcher, LV_OPA_COVER, 0);
    lv_obj_add_flag(g_screen_off_catcher, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(g_screen_off_catcher, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_event_cb(g_screen_off_catcher, screen_catcher_cb, LV_EVENT_PRESSED, NULL);
    lv_obj_add_flag(g_screen_off_catcher, LV_OBJ_FLAG_HIDDEN);
}

static void show_app_view(int app_index)
{
    shelf_wps_overlay_destroy();
    const shelf_app_t * app = &g_apps[app_index];

    /* If another app is currently foreground, park or destroy it cleanly. */
    if (g_app_view) {
        if (g_view_app == app_index) {
            lv_obj_remove_flag(g_app_view, LV_OBJ_FLAG_HIDDEN);
            lv_obj_move_foreground(g_app_view);
            home_suspend_for_app();
            if (g_current_ops && g_current_ops->on_resume)
                g_current_ops->on_resume();
            shelf_ui_raise_home_bar();
            return;
        }
        park_or_destroy_current_app(g_view_app);
    }

    /* Check LRU recent-app UI cache for instant resume! */
    int cached = bg_app_find_id(app->id);
    if (cached >= 0) {
        bg_app_slot_t s = g_bg_apps[cached];
        for (int i = cached; i + 1 < g_bg_app_count; i++)
            g_bg_apps[i] = g_bg_apps[i + 1];
        g_bg_app_count--;
        g_app_view = s.view;
        g_app_home_hit = s.home_hit;
        g_current_ops = s.ops;
        g_view_app = app_index;
        lv_obj_remove_flag(g_app_view, LV_OBJ_FLAG_HIDDEN);
        lv_obj_move_foreground(g_app_view);
        home_suspend_for_app();
        if (g_current_ops && g_current_ops->on_resume)
            g_current_ops->on_resume();
        shelf_ui_raise_home_bar();
        shelf_log("ui: resumed cached app %s (bg=%d)", app->id, g_bg_app_count);
        return;
    }

    const shelf_app_ops_t * ops = shelf_app_ops_find(app->id);
    if (!ops && app->type == SHELF_APP_TYPE_MINIAPP) ops = shelf_miniapp_ops();
    if (!ops && app->type == SHELF_APP_TYPE_EXTERNAL && app->exec[0])
        ops = shelf_external_app_ops();

    /* Heavy / framebuffer-exclusive apps evict all cached background UIs for maximum RAM.
     * Normal apps enforce the total resident limit (foreground + background <= limit). */
    int limit = shelf_ui_bg_app_limit();
    if (!app_can_keep_alive(app, ops)) {
        shelf_ui_evict_bg_apps(0);
        shelf_cover_pak_trim_ram();
    } else {
        if (ops == shelf_miniapp_ops()) bg_app_evict_miniapps();
        shelf_ui_evict_bg_apps(limit > 1 ? limit - 1 : 0);
    }

    g_app_view = new_obj(g_scr, 0, 0, SHELF_W, SHELF_H);
    g_view_app = app_index;
    lv_obj_add_flag(g_app_view, LV_OBJ_FLAG_CLICKABLE);
    /* This view is the gesture sink for app content and the bottom home
     * indicator. Without clearing the default bubble flag the gesture is
     * forwarded past it to the screen, so swipe-up never reaches its handler. */
    lv_obj_clear_flag(g_app_view, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_set_style_bg_color(g_app_view, lv_color_hex(shade(app->color, 36)), 0);
    if (!ops) {
        lv_obj_set_style_bg_grad_color(g_app_view, lv_color_hex(0x070A10), 0);
        lv_obj_set_style_bg_grad_dir(g_app_view, LV_GRAD_DIR_VER, 0);
    } else {
        lv_obj_set_style_bg_grad_dir(g_app_view, LV_GRAD_DIR_NONE, 0);
    }
    lv_obj_set_style_bg_opa(g_app_view, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(g_app_view, 0, 0);
    lv_obj_add_event_cb(g_app_view, app_view_gesture_cb, LV_EVENT_GESTURE, NULL);
    home_suspend_for_app();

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

    /* Visual-only home pill indicator: completely non-clickable so it NEVER
     * blocks taps on bottom navigation bars in Music, NetEase, or any app.
     * Bottom-edge swipe-up to Desktop is handled non-invasively in
     * input_activity_cb() on the global pointer indev. */
    lv_obj_t * hit = new_obj(g_app_view, (SHELF_W - 120) / 2, 784, 120, 5);
    g_app_home_hit = hit;
    lv_obj_clear_flag(hit, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_bg_color(hit, lv_color_hex(0x817B86), 0);
    lv_obj_set_style_bg_opa(hit, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(hit, 1, 0);
    lv_obj_set_style_border_color(hit, lv_color_hex(0x8E8E93), 0);
    lv_obj_set_style_border_opa(hit, 80, 0);
    lv_obj_set_style_radius(hit, 3, 0);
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

static int tile_index_for_real_page(int page)
{
    return g_edit_has_ghosts ? (page + 1) : page;
}

static bool home_page_is_empty(int page)
{
    if (page < 0 || page >= g_page_count) return false;
    for (int i = 0; i < g_app_count; i++)
        if (g_app_pos_page[i] == page) return false;
    if (shelf_widgets_page_has_any(page)) return false;
    return true;
}

static void home_goto_page_cb(int page, bool anim)
{
    if (!g_tileview || page < 0 || page >= g_page_count) return;
    g_active_page = page;
    g_view_tile_pos = page;
    lv_tileview_set_tile_by_index(g_tileview, (uint32_t) tile_index_for_real_page(page), 0,
                                  anim ? LV_ANIM_ON : LV_ANIM_OFF);
    update_dots(page);
}

static void home_widget_toast_cb(const char * msg)
{
    if (msg && msg[0]) show_toast(msg, 1200);
}

static void home_enter_edit_cb(void)
{
    /* Called from widget long-press drag: do not destroy widget objs mid-drag;
     * drop callback rebuilds pages with ghost add-pages & delete buttons. */
    if (!g_busy && !g_home_edit_mode) home_set_edit_mode(true, false);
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
    fprintf(f, "pages=%d\n", g_saved_page_count >= 1 ? g_saved_page_count : 1);
    for (int i = 0; i < g_app_count; i++)
        fprintf(f, "%s=%d,%d\n", g_apps[i].id, g_app_pos_page[i], g_app_pos_slot[i]);
    fflush(f);
    fclose(f);
    rename(tmp, path);
}

static void home_insert_page_left(void)
{
    if (g_page_count >= SHELF_MAX_PAGES) {
        show_toast(TR("桌面页数已达上限"), 1400);
        return;
    }
    for (int i = 0; i < g_app_count; i++) {
        if (g_app_pos_page[i] >= 0 && g_app_pos_page[i] < SHELF_MAX_PAGES - 1)
            g_app_pos_page[i]++;
    }
    shelf_widgets_shift_pages(0, 1);
    g_saved_page_count = g_page_count + 1;
    home_layout_save();
    rebuild_home_pages(0);
    show_toast(TR("已在左侧新增桌面页"), 1200);
}

static void home_append_page_right(void)
{
    if (g_page_count >= SHELF_MAX_PAGES) {
        show_toast(TR("桌面页数已达上限"), 1400);
        return;
    }
    int new_page = g_page_count;
    g_saved_page_count = g_page_count + 1;
    home_layout_save();
    rebuild_home_pages(new_page);
    show_toast(TR("已在右侧新增桌面页"), 1200);
}

static void home_delete_empty_page(int page)
{
    if (g_page_count <= 1 || page < 0 || page >= g_page_count) return;
    if (!home_page_is_empty(page)) {
        show_toast(TR("请先清空当前页内容"), 1400);
        return;
    }
    for (int i = 0; i < g_app_count; i++) {
        if (g_app_pos_page[i] > page) g_app_pos_page[i]--;
    }
    shelf_widgets_shift_pages(page + 1, -1);
    g_saved_page_count = g_page_count - 1;
    if (g_saved_page_count < 1) g_saved_page_count = 1;
    home_layout_save();
    int target = page;
    if (target >= g_saved_page_count) target = g_saved_page_count - 1;
    rebuild_home_pages(target);
    show_toast(TR("已删除空白桌面页"), 1200);
}

static void home_layout_load(void)
{
    if (g_layout_loaded) return;
    g_layout_loaded = true;
    shelf_widgets_load();
    g_saved_page_count = 1;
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
            if (strcmp(line, "pages") == 0) {
                int pc = atoi(eq + 1);
                if (pc >= 1 && pc <= SHELF_MAX_PAGES) g_saved_page_count = pc;
                continue;
            }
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
    } else {
        /* Curated out-of-box 3-page desktop icon layout (Page 0 widgets, Page 1 main, Page 2 tools). */
        static const struct { const char * id; int page; int slot; } k_def[] = {
            { "music",      1, 12 },
            { "web",        1, 13 },
            { "settings",   1, 14 },
            { "store",      1, 15 },
            { "notes",      2,  0 },
            { "calculator", 2,  1 },
            { "files",      2,  4 },
            { "video",      2,  5 },
            { "photos",     2, 10 },
            { "clock",      2, 11 },
        };
        g_saved_page_count = 3;
        for (size_t i = 0; i < sizeof(k_def) / sizeof(k_def[0]); i++) {
            int idx = shelf_app_find(k_def[i].id);
            if (idx >= 0 && !home_slot_occupied(k_def[i].page, k_def[i].slot, idx)) {
                g_app_pos_page[idx] = k_def[i].page;
                g_app_pos_slot[idx] = k_def[i].slot;
            }
        }
        need_resave = true;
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
        if (g_edit_has_ghosts) {
            /* In edit mode with ghost add-pages, stay on existing real pages during drag;
             * users add new pages explicitly via the left/right '+' tiles. */
            return g_active_page;
        }
        g_tiles[next] = lv_tileview_add_tile(g_tileview, (uint8_t) next, 0, LV_DIR_HOR);
        lv_obj_set_style_bg_opa(g_tiles[next], LV_OPA_TRANSP, 0);
        lv_obj_set_style_border_width(g_tiles[next], 0, 0);
        lv_obj_set_style_radius(g_tiles[next], 0, 0);
        lv_obj_set_style_pad_all(g_tiles[next], 0, 0);
        lv_obj_clear_flag(g_tiles[next], LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_add_flag(g_tiles[next], LV_OBJ_FLAG_CLICKABLE);
        g_page_count = next + 1;
        if (g_page_count > g_saved_page_count) g_saved_page_count = g_page_count;
        build_dots();
    }
    g_active_page = next;
    g_view_tile_pos = next;
    lv_tileview_set_tile_by_index(g_tileview, (uint32_t) tile_index_for_real_page(g_active_page),
                                  0, LV_ANIM_ON);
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
    rebuild_home_pages(page < 0 ? g_active_page : page);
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
        if (dropped) show_toast(TR("该位置已被小组件占用"), 1100);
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
            home_set_edit_mode(true, true);
            open_dock_picker(cell->slot);
            return;
        }
        if (cell->page >= 0) drag_start(cell);
    } else if (code == LV_EVENT_PRESSING) {
        if (g_dragging && g_drag_cell == cell) {
            drag_move(cell);
        }
    } else if (code == LV_EVENT_RELEASED || code == LV_EVENT_PRESS_LOST) {
        if (g_dragging && g_drag_cell == cell) drag_end(cell, code == LV_EVENT_RELEASED);
        g_cell_pull_fired = false;
    }
}

static void update_dots(int tile_pos)
{
    for (int i = 0; i < g_page_count && i < SHELF_MAX_PAGES; i++)
        if (g_dots[i]) lv_obj_set_style_bg_opa(g_dots[i], i == tile_pos ? LV_OPA_COVER : 75, 0);
    if (g_dot_left_plus)
        lv_obj_set_style_text_opa(g_dot_left_plus, tile_pos == -1 ? LV_OPA_COVER : 115, 0);
    if (g_dot_right_plus)
        lv_obj_set_style_text_opa(g_dot_right_plus, tile_pos == g_page_count ? LV_OPA_COVER : 115, 0);
}

static void build_dots(void)
{
    for (int i = 0; i < SHELF_MAX_PAGES; i++) {
        if (g_dots[i]) {
            lv_obj_delete(g_dots[i]);
            g_dots[i] = NULL;
        }
    }
    if (g_dot_left_plus) { lv_obj_delete(g_dot_left_plus); g_dot_left_plus = NULL; }
    if (g_dot_right_plus) { lv_obj_delete(g_dot_right_plus); g_dot_right_plus = NULL; }

    int count = g_page_count + (g_edit_has_ghosts ? 2 : 0);
    int pitch = 14;
    int total = count * 8 + (count - 1) * (pitch - 8);
    int start = (SHELF_W - total) / 2;
    int idx = 0;

    if (g_edit_has_ghosts) {
        g_dot_left_plus = lv_label_create(g_scr);
        lv_label_set_text(g_dot_left_plus, "+");
        if (g_font_14) lv_obj_set_style_text_font(g_dot_left_plus, g_font_14, 0);
        lv_obj_set_style_text_color(g_dot_left_plus, lv_color_hex(0xE8DEF8), 0);
        lv_obj_set_style_text_opa(g_dot_left_plus, g_view_tile_pos == -1 ? LV_OPA_COVER : 115, 0);
        lv_obj_set_pos(g_dot_left_plus, start + idx * pitch - 1, DOTS_Y - 5);
        idx++;
    }

    for (int i = 0; i < g_page_count; i++) {
        lv_obj_t * d = new_obj(g_scr, start + idx * pitch, DOTS_Y, 8, 8);
        lv_obj_set_style_radius(d, 4, 0);
        lv_obj_set_style_bg_color(d, lv_color_white(), 0);
        lv_obj_set_style_bg_opa(d, i == g_view_tile_pos ? LV_OPA_COVER : 75, 0);
        lv_obj_clear_flag(d, LV_OBJ_FLAG_CLICKABLE);
        g_dots[i] = d;
        idx++;
    }

    if (g_edit_has_ghosts) {
        g_dot_right_plus = lv_label_create(g_scr);
        lv_label_set_text(g_dot_right_plus, "+");
        if (g_font_14) lv_obj_set_style_text_font(g_dot_right_plus, g_font_14, 0);
        lv_obj_set_style_text_color(g_dot_right_plus, lv_color_hex(0xE8DEF8), 0);
        lv_obj_set_style_text_opa(g_dot_right_plus, g_view_tile_pos == g_page_count ? LV_OPA_COVER : 115, 0);
        lv_obj_set_pos(g_dot_right_plus, start + idx * pitch - 1, DOTS_Y - 5);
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
    /* Frosted glass Material 3 Dock bar (no heavy SW drop shadow during swipe). */
    g_dock = new_obj(g_scr, DOCK_X, DOCK_Y, DOCK_W, DOCK_H);
    lv_obj_set_style_bg_color(g_dock, lv_color_hex(0xF2EEF9), 0);
    lv_obj_set_style_bg_opa(g_dock, 72, 0);
    lv_obj_set_style_radius(g_dock, 34, 0);
    lv_obj_set_style_border_width(g_dock, 1, 0);
    lv_obj_set_style_border_color(g_dock, lv_color_white(), 0);
    lv_obj_set_style_border_opa(g_dock, 88, 0);
    lv_obj_clear_flag(g_dock, LV_OBJ_FLAG_CLICKABLE);
    rebuild_dock();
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

static void power_timer_cb(lv_timer_t * t)
{
    (void) t;
    shelf_power_poll();
    if (shelf_power_take_screen_off_request()) ui_screen_set(false);
    if (g_resume_pending && lv_tick_elaps(g_resume_start) >= 60) {
        g_resume_pending = false;
        if (g_refr_paused) ui_refresh_pause(false);
        if (g_disp) lv_obj_invalidate(lv_screen_active());
    }
    /* Once the fade is done and fb0 is blanked, finalize blackout + lockscreen
     * and stop panning while the panel is dark. */
    if (shelf_power_screen_is_blanked()) {
        if (g_pending_sleep_blackout) ui_finish_sleep_blackout();
        if (!g_refr_paused) ui_refresh_pause(true);
    }
}

static void ui_timer_cb(lv_timer_t * t)
{
    (void) t;
    mass_storage_overlay_poll();
    if (g_ms_overlay) return;
    update_clock();
    bool skip_widget_media = (g_app_view != NULL) || g_busy || g_dragging ||
                             (g_tileview && lv_obj_is_scrolling(g_tileview));
    shelf_widgets_tick(skip_widget_media);
    shelf_dlna_poll();
    shelf_airplay_poll();
    shelf_media_poll();
    shelf_bt_poll();
    shelf_otg_state_t ost;
    shelf_otg_get_state(&ost);
    if (g_last_otg_count < 0) g_last_otg_count = ost.count;
    else if (ost.count != g_last_otg_count) {
        g_last_otg_count = ost.count;
        show_toast(TR(ost.count > 0 ? "USB 存储已挂载" : "USB 存储已移除"), 2200);
    }
    shelf_battery_state_t bst;
    shelf_battery_event_t bev;
    bool bchanged = shelf_battery_poll(&bst, &bev);
    if (bchanged) {
        refresh_battery_ui(&bst);
        if (bev == SHELF_BATTERY_EVENT_PLUGGED) show_toast(TR("正在充电"), 2200);
        else if (bev == SHELF_BATTERY_EVENT_FULL) show_toast(TR("已充满"), 2200);
        else if (bev == SHELF_BATTERY_EVENT_UNPLUGGED) show_toast(TR("已断开电源"), 2200);
    }
    shelf_lockscreen_update(&bst);
    if (g_toast_visible && !g_toast_fading_out && lv_tick_elaps(g_toast_start) >= g_toast_ms) {
        g_toast_visible = false;
        g_toast_fading_out = true;
        if (g_toast) {
            lv_anim_delete(g_toast, toast_opa_exec);
            lv_anim_delete(g_toast, toast_ty_exec);
            lv_anim_t ao;
            lv_anim_init(&ao);
            lv_anim_set_var(&ao, g_toast);
            lv_anim_set_values(&ao, lv_obj_get_style_opa(g_toast, LV_PART_MAIN), 0);
            lv_anim_set_duration(&ao, 220);
            lv_anim_set_path_cb(&ao, lv_anim_path_ease_in);
            lv_anim_set_exec_cb(&ao, toast_opa_exec);
            lv_anim_set_completed_cb(&ao, toast_fade_out_done);
            lv_anim_start(&ao);
            lv_anim_t ay;
            lv_anim_init(&ay);
            lv_anim_set_var(&ay, g_toast);
            lv_anim_set_values(&ay, 0, 8);
            lv_anim_set_duration(&ay, 220);
            lv_anim_set_path_cb(&ay, lv_anim_path_ease_in);
            lv_anim_set_exec_cb(&ay, toast_ty_exec);
            lv_anim_start(&ay);
        }
    }
    int alarm_h = 0, alarm_m = 0;
    if (shelf_clock_alarm_due(&alarm_h, &alarm_m)) {
        if (!shelf_power_screen_is_on()) ui_screen_set(true);
        char mbuf[32];
        snprintf(mbuf, sizeof(mbuf), "闹钟 %02d:%02d", alarm_h, alarm_m);
        show_toast(mbuf, 5000);
        shelf_log("alarm: %02d:%02d", alarm_h, alarm_m);
    }

    if (g_perf_hud) {
        if (!shelf_ui_perf_overlay()) {
            lv_obj_add_flag(g_perf_hud, LV_OBJ_FLAG_HIDDEN);
        } else {
            lv_obj_remove_flag(g_perf_hud, LV_OBJ_FLAG_HIDDEN);
            lv_obj_set_y(g_perf_hud, g_app_view ? 8 : 46);
            lv_obj_move_foreground(g_perf_hud);
            uint32_t now = lv_tick_get();
            if (now - g_last_fps_tick >= 1000) {
                uint32_t elapsed = now - g_last_fps_tick;
                int fps = elapsed ? (int) (((uint64_t) g_frame_count * 1000u) / elapsed) : 0;
                g_frame_count = 0;
                g_last_fps_tick = now;

                int rss_mb = 0;
                FILE * f = fopen("/proc/self/statm", "r");
                if (f) {
                    unsigned long size = 0, resident = 0;
                    if (fscanf(f, "%lu %lu", &size, &resident) == 2) {
                        long ps = sysconf(_SC_PAGESIZE);
                        if (ps > 0) rss_mb = (int) (resident * (unsigned long) ps / 1048576ul);
                    }
                    fclose(f);
                }
                int mem_tot_mb = 0, mem_used_mb = 0;
                int swp_tot_mb = 0, swp_used_mb = 0;
                FILE * mf = fopen("/proc/meminfo", "r");
                if (mf) {
                    unsigned long kb_tot = 0, kb_avail = 0, kb_free = 0, kb_buf = 0, kb_cache = 0;
                    unsigned long sw_tot = 0, sw_free = 0;
                    char mline[128];
                    while (fgets(mline, sizeof(mline), mf)) {
                        if (sscanf(mline, "MemTotal: %lu kB", &kb_tot) == 1) continue;
                        if (sscanf(mline, "MemAvailable: %lu kB", &kb_avail) == 1) continue;
                        if (sscanf(mline, "MemFree: %lu kB", &kb_free) == 1) continue;
                        if (sscanf(mline, "Buffers: %lu kB", &kb_buf) == 1) continue;
                        if (sscanf(mline, "Cached: %lu kB", &kb_cache) == 1) continue;
                        if (sscanf(mline, "SwapTotal: %lu kB", &sw_tot) == 1) continue;
                        if (sscanf(mline, "SwapFree: %lu kB", &sw_free) == 1) continue;
                    }
                    fclose(mf);
                    if (kb_tot > 0) {
                        unsigned long avail = kb_avail > 0 ? kb_avail : (kb_free + kb_buf + kb_cache);
                        if (avail > kb_tot) avail = kb_tot;
                        mem_tot_mb = (int) (kb_tot / 1024ul);
                        mem_used_mb = (int) ((kb_tot - avail) / 1024ul);
                    }
                    if (sw_tot > 0) {
                        if (sw_free > sw_tot) sw_free = sw_tot;
                        swp_tot_mb = (int) ((sw_tot + 512ul) / 1024ul);
                        swp_used_mb = (int) ((sw_tot - sw_free + 512ul) / 1024ul);
                    }
                }
                char l1[48], l2[64], l3[96];
                snprintf(l1, sizeof(l1), "FPS %d   RSS %dM", fps, rss_mb);
                if (mem_tot_mb > 0 && swp_tot_mb > 0)
                    snprintf(l2, sizeof(l2), "M %d/%dM S %d/%dM",
                             mem_used_mb, mem_tot_mb, swp_used_mb, swp_tot_mb);
                else if (mem_tot_mb > 0)
                    snprintf(l2, sizeof(l2), "MEM %d / %dM", mem_used_mb, mem_tot_mb);
                else
                    snprintf(l2, sizeof(l2), "MEM --");

                int lim = shelf_ui_bg_app_limit();
                if (g_bg_app_count > 0) {
                    char names[64] = "";
                    for (int i = 0; i < g_bg_app_count; i++) {
                        if (i > 0) strncat(names, ",", sizeof(names) - strlen(names) - 1);
                        strncat(names, g_bg_apps[i].id, sizeof(names) - strlen(names) - 1);
                    }
                    snprintf(l3, sizeof(l3), "BG %d/%d: %s", g_bg_app_count, lim, names);
                } else {
                    snprintf(l3, sizeof(l3), "BG 0/%d: -", lim);
                }
                if (g_perf_line1) lv_label_set_text(g_perf_line1, l1);
                if (g_perf_line2) lv_label_set_text(g_perf_line2, l2);
                if (g_perf_line3) lv_label_set_text(g_perf_line3, l3);
                shelf_log("perf fps=%d rss=%dMB mem=%d/%dMB bg=%d/%d",
                          fps, rss_mb, mem_used_mb, mem_tot_mb, g_bg_app_count, lim);
            }
        }
    }

    if (g_tileview) {
        lv_obj_t * active = lv_tileview_get_tile_active(g_tileview);
        int view_pos = g_view_tile_pos;
        if (g_edit_has_ghosts && active == g_ghost_left_tile) {
            view_pos = -1;
            g_active_page = 0;
        } else if (g_edit_has_ghosts && active == g_ghost_right_tile) {
            view_pos = g_page_count;
            g_active_page = g_page_count - 1;
        } else {
            for (int i = 0; i < g_page_count; i++) {
                if (g_tiles[i] == active) {
                    view_pos = i;
                    g_active_page = i;
                    break;
                }
            }
        }
        if (view_pos != g_view_tile_pos) {
            g_view_tile_pos = view_pos;
            update_dots(view_pos);
        }
        /* Self-heal if an interrupted touch (e.g. drawer pull-down) ever left the
         * home tileview stopped between page boundaries. */
        if (g_open_app < 0 && !g_dragging && !g_home_edit_mode &&
            !shelf_drawer_is_open() && !g_edge_was_down &&
            !lv_obj_is_scrolling(g_tileview)) {
            int sx = (int) lv_obj_get_scroll_x(g_tileview);
            if (sx % SHELF_W != 0) {
                lv_tileview_set_tile_by_index(g_tileview,
                    (uint32_t) tile_index_for_real_page(g_active_page), 0, LV_ANIM_ON);
            }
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
    if (now - g_last_net_audio_check >= 1000) {
        g_last_net_audio_check = now;
        shelf_audioc_state_t ast;
        shelf_bt_state_t bst_bt;
        shelf_wifi_state_t wst;
        shelf_bt_get_state(&bst_bt);
        memset(&wst, 0, sizeof(wst));
        shelf_wifi_get_state(&wst);
        shelf_time_poll_auto_sync(wst.associated && wst.ip[0] != '\0');
        update_connectivity_icons();
        if (shelf_audioc_read_state(&ast) && strcmp(ast.output, "bluetooth") == 0 &&
            !bst_bt.audio_connected && !bst_bt.dac_mode) {
            shelf_audioc_command("set_output internal");
            show_toast(TR("蓝牙音频已断开，切回内置音频"), 2000);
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

static void dbscan_spin_exec(void * var, int32_t v)
{
    lv_arc_set_rotation((lv_obj_t *) var, v);
}

static void update_connectivity_icons(void)
{
    if (!g_status_icons_bar) return;
    shelf_wifi_state_t wifi;
    shelf_bt_state_t bt;
    shelf_audio_state_t aud;
    shelf_otg_state_t otg;
    shelf_usb_dac_state_t usbdac;
    memset(&wifi, 0, sizeof(wifi));
    memset(&bt, 0, sizeof(bt));
    memset(&aud, 0, sizeof(aud));
    memset(&otg, 0, sizeof(otg));
    memset(&usbdac, 0, sizeof(usbdac));
    shelf_wifi_get_state(&wifi);
    shelf_bt_get_state(&bt);
    (void) shelf_audio_read_state(&aud);
    shelf_otg_get_state(&otg);
    shelf_usb_dac_get_state(&usbdac);

    bool show_wifi = wifi.enabled;
    bool show_bt = bt.enabled;
    bool show_btdac = bt.enabled && bt.dac_mode &&
                      (bt.connected || bt.audio_connected || bt.dac_receiving);
    bool show_cast = shelf_dlna_is_active() || shelf_airplay_is_active();
    bool show_otg = otg.count > 0;
    bool show_usbdac = usbdac.running;
    bool show_scan = aud.scanning;

    /* Fixed left-to-right deterministic order with identical 26px slot pitch:
     * Wi-Fi -> Bluetooth -> BT DAC -> Cast -> USB OTG -> USB DAC -> DB Scan. */
    struct {
        lv_obj_t * obj;
        bool show;
        int w;
        int y;
        lv_opa_t opa;
    } slots[7] = {
        { g_wifi_status_icon,   show_wifi,   22, 12, wifi.associated ? 245 : 145 },
        { g_bt_status_icon,     show_bt,     22, 12, (bt.connected || bt.audio_connected) ? 245 : 145 },
        { g_btdac_status_icon,  show_btdac,  22, 12, bt.dac_receiving ? 248 : 205 },
        { g_cast_status_icon,   show_cast,   22, 12, (shelf_dlna_is_playing() || shelf_airplay_is_streaming()) ? 248 : 175 },
        { g_otg_status_icon,    show_otg,    22, 12, 245 },
        { g_usbdac_status_icon, show_usbdac, 22, 12, usbdac.streaming ? 248 : 195 },
        { g_dbscan_status_arc,  show_scan,   20, 13, LV_OPA_COVER },
    };

    const int slot_pitch = 26;
    int active_n = 0;
    for (int i = 0; i < 7; i++) {
        if (slots[i].obj && slots[i].show) active_n++;
    }
    int start_x = 224 - 6 - active_n * slot_pitch;
    if (start_x < 4) start_x = 4;

    int placed = 0;
    for (int i = 0; i < 7; i++) {
        if (!slots[i].obj) continue;
        if (slots[i].show) {
            int cx = start_x + placed * slot_pitch + (slot_pitch - slots[i].w) / 2;
            lv_obj_set_pos(slots[i].obj, cx, slots[i].y);
            lv_obj_remove_flag(slots[i].obj, LV_OBJ_FLAG_HIDDEN);
            if (slots[i].obj != g_dbscan_status_arc)
                lv_obj_set_style_opa(slots[i].obj, slots[i].opa, 0);
            placed++;
        } else {
            lv_obj_add_flag(slots[i].obj, LV_OBJ_FLAG_HIDDEN);
        }
    }

    if (g_dbscan_status_arc) {
        if (show_scan) {
            if (!g_dbscan_spinning) {
                g_dbscan_spinning = true;
                lv_anim_delete(g_dbscan_status_arc, dbscan_spin_exec);
                lv_anim_t a;
                lv_anim_init(&a);
                lv_anim_set_var(&a, g_dbscan_status_arc);
                lv_anim_set_values(&a, 0, 360);
                lv_anim_set_duration(&a, 900);
                lv_anim_set_repeat_count(&a, LV_ANIM_REPEAT_INFINITE);
                lv_anim_set_exec_cb(&a, dbscan_spin_exec);
                lv_anim_start(&a);
            }
        } else if (g_dbscan_spinning) {
            g_dbscan_spinning = false;
            lv_anim_delete(g_dbscan_status_arc, dbscan_spin_exec);
        }
    }

    /* Background cover cache & silent DB update notifications (suppressed during OOBE). */
    static bool s_oobe_was_active = false;
    static bool s_cover_bake_was_running = false;
    static bool s_cover_bake_notified = false;
    static bool s_dbscan_seen = false;
    static uint32_t s_last_db_rev = 0;

    if (shelf_oobe_is_active()) {
        s_oobe_was_active = true;
    } else {
        shelf_pak_stats_t pst;
        memset(&pst, 0, sizeof(pst));
        shelf_cover_pak_get_stats(&pst);

        bool baking = pst.baker_running && pst.baker_total > 0 && pst.baker_done < pst.baker_total;
        if (baking && !s_cover_bake_was_running) {
            shelf_notify_post("music", "cover_bake",
                              TR("音乐封面缓存"),
                              TR("后台封面缓存仍在生成中"), 1);
            s_cover_bake_notified = true;
        } else if (s_cover_bake_was_running && !pst.baker_running) {
            if (s_cover_bake_notified) {
                shelf_notify_cancel("music", "cover_bake");
                shelf_notify_post("music", "cover_bake_done",
                                  TR("音乐封面缓存"),
                                  TR("音乐封面缓存已成功生成"), 1);
                s_cover_bake_notified = false;
            }
        }
        s_cover_bake_was_running = baking;

        /* Silent background DB update completion: ONLY notify when db_rev
         * genuinely advanced (actual tracks added/changed/removed), never on
         * no-op boot fingerprint verification. */
        if (s_oobe_was_active) {
            s_oobe_was_active = false;
            if (aud.db_rev != 0) s_last_db_rev = aud.db_rev;
            s_dbscan_seen = true;
        } else if (!s_dbscan_seen) {
            s_dbscan_seen = true;
            if (aud.db_rev != 0) s_last_db_rev = aud.db_rev;
        } else {
            bool rev_changed = (aud.db_rev != 0 && s_last_db_rev != 0 &&
                                aud.db_rev != s_last_db_rev);
            if (!aud.scanning && rev_changed) {
                shelf_notify_post("music", "db_scan_done",
                                  TR("音乐曲库"),
                                  TR("数据库更新完成"), 1);
                s_last_db_rev = aud.db_rev;
            } else if (!aud.scanning && aud.db_rev != 0 && s_last_db_rev == 0) {
                s_last_db_rev = aud.db_rev;
            }
        }
    }
}

static void tile_blank_cb(lv_event_t * e)
{
    lv_event_code_t code = lv_event_get_code(e);
    if (code == LV_EVENT_LONG_PRESSED) {
        if (!g_busy && !g_dragging && !g_drag_animating) home_set_edit_mode(true, true);
        return;
    }
    /* Control Center pull-down is restricted strictly to the top-edge status strip
     * so normal vertical/diagonal swipes on the desktop never trigger it by mistake. */
    (void) g_tile_pull_fired;
}

static void on_widget_delete(int idx)
{
    shelf_widgets_remove(idx);
    rebuild_home_pages(g_active_page);
    show_toast(TR("已移除小组件"), 1200);
}

static void on_widget_open_app(const char * app_id, lv_obj_t * source_obj)
{
    if (g_home_edit_mode || g_busy) return;
    int idx = shelf_app_find(app_id);
    if (idx < 0) return;
    if (source_obj) {
        lv_area_t a;
        lv_obj_get_coords(source_obj, &a);
        int rw = a.x2 - a.x1 + 1;
        int rh = a.y2 - a.y1 + 1;
        if (rw > 0 && rh > 0 && a.x2 > 0 && a.x1 < SHELF_W && a.y2 > 0 && a.y1 < SHELF_H) {
            start_open_from_rect(idx, a.x1, a.y1, rw, rh, 28);
            return;
        }
    }
    shelf_ui_open_app_index(idx);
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

static void home_set_edit_mode(bool on, bool rebuild_now)
{
    bool changed = (on != g_home_edit_mode);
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
    refresh_dock_edit_rings();
    if (!on) {
        close_widget_picker();
        close_dock_picker();
    }
    if (rebuild_now && (changed || g_edit_has_ghosts != (on && g_page_count < SHELF_MAX_PAGES))) {
        rebuild_home_pages(g_active_page);
    } else {
        shelf_widgets_set_edit_mode(on);
    }
}

static void edit_done_cb(lv_event_t * e)
{
    lv_event_stop_bubbling(e);
    home_set_edit_mode(false, true);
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
        show_toast(TR("桌面空间已满"), 1600);
        return;
    }
    const shelf_widget_entry_t * we = shelf_widgets_get(idx);
    int target_page = we ? we->page : start_page;
    close_widget_picker();
    rebuild_home_pages(target_page);
    show_toast(TR("已添加小组件"), 1200);
}

static void picker_ext_item_cb(lv_event_t * e)
{
    lv_event_stop_bubbling(e);
    int idx_ext = (int) (intptr_t) lv_event_get_user_data(e);
    const shelf_ext_widget_t * ew = shelf_ext_widget_get(idx_ext);
    if (!ew) return;
    int start_page = g_active_page >= 0 ? g_active_page : 0;
    int idx = shelf_widgets_add_ext(ew->key, start_page);
    if (idx < 0 && start_page > 0) idx = shelf_widgets_add_ext(ew->key, 0);
    if (idx < 0) {
        show_toast(TR("桌面空间已满"), 1600);
        return;
    }
    const shelf_widget_entry_t * we = shelf_widgets_get(idx);
    int target_page = we ? we->page : start_page;
    close_widget_picker();
    rebuild_home_pages(target_page);
}

static void open_widget_picker(void)
{
    close_widget_picker();
    close_dock_picker();
    g_picker_root = new_obj(lv_layer_top(), 0, 0, SHELF_W, SHELF_H);
    lv_obj_add_flag(g_picker_root, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(g_picker_root, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_set_style_bg_color(g_picker_root, lv_color_hex(0x0E0A1A), 0);
    lv_obj_set_style_bg_opa(g_picker_root, 132, 0);
    lv_obj_add_event_cb(g_picker_root, picker_bg_cb, LV_EVENT_SHORT_CLICKED, NULL);

    int sh = 640;
    int sy = SHELF_H - sh;
    bool dark = shelf_ui_dark_mode();
    lv_obj_t * sheet = new_obj(g_picker_root, 0, SHELF_H, SHELF_W, sh);
    lv_obj_add_flag(sheet, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_bg_color(sheet, lv_color_hex(dark ? 0x1A1722 : 0xF3EFF8), 0);
    lv_obj_set_style_bg_opa(sheet, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(sheet, 32, 0);
    g_picker_sheet = sheet;

    lv_obj_t * handle = new_obj(sheet, (SHELF_W - 44) / 2, 12, 44, 4);
    lv_obj_set_style_bg_color(handle, lv_color_hex(dark ? 0x4D465E : 0xBDB6CA), 0);
    lv_obj_set_style_bg_opa(handle, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(handle, 2, 0);

    lv_obj_t * title = lv_label_create(sheet);
    lv_label_set_text(title, TR("添加小组件"));
    if (g_font_24) lv_obj_set_style_text_font(title, g_font_24, 0);
    lv_obj_set_style_text_color(title, lv_color_hex(LIGHT_INK), 0);
    lv_obj_set_pos(title, 24, 24);

    lv_obj_t * sub = lv_label_create(sheet);
    int ext_n = shelf_ext_widget_count();
    char sub_buf[64];
    snprintf(sub_buf, sizeof(sub_buf), "%d · %s", SHELF_WIDGET_TYPE_COUNT + ext_n, TR("添加小组件"));
    lv_label_set_text(sub, sub_buf);
    if (g_font_12) lv_obj_set_style_text_font(sub, g_font_12, 0);
    lv_obj_set_style_text_color(sub, lv_color_hex(LIGHT_MUTED), 0);
    lv_obj_set_pos(sub, 24, 56);

    lv_obj_t * close_btn = new_obj(sheet, SHELF_W - 58, 24, 36, 36);
    lv_obj_add_flag(close_btn, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_ext_click_area(close_btn, 14);
    lv_obj_set_style_bg_color(close_btn, lv_color_hex(LIGHT_SELECTED), 0);
    lv_obj_set_style_bg_opa(close_btn, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(close_btn, 18, 0);
    lv_obj_add_event_cb(close_btn, picker_bg_cb, LV_EVENT_SHORT_CLICKED, NULL);
    lv_obj_t * cl = lv_label_create(close_btn);
    lv_label_set_text(cl, "×");
    if (g_font_24) lv_obj_set_style_text_font(cl, g_font_24, 0);
    lv_obj_set_style_text_color(cl, lv_color_hex(LIGHT_ACCENT), 0);
    lv_obj_center(cl);

    lv_obj_t * list = new_obj(sheet, 16, 82, SHELF_W - 32, sh - 92);
    lv_obj_add_flag(list, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_scroll_dir(list, LV_DIR_VER);
    lv_obj_set_scrollbar_mode(list, LV_SCROLLBAR_MODE_AUTO);
    lv_obj_set_style_pad_bottom(list, 18, 0);

    static const int picker_order[SHELF_WIDGET_TYPE_COUNT] = {
        SHELF_WIDGET_MUSIC_COVER,
        SHELF_WIDGET_MUSIC_GLASS,
        SHELF_WIDGET_MUSIC_PILL,
        SHELF_WIDGET_MUSIC_COVER_4X1,
        SHELF_WIDGET_FAV_ARTIST_4X2,
        SHELF_WIDGET_FAV_ARTIST_2X2,
        SHELF_WIDGET_RANDOM_ALBUM,
        SHELF_WIDGET_RANDOM_SONG,
        SHELF_WIDGET_LYRICS,
        SHELF_WIDGET_CLOCK_TRANSPARENT,
        SHELF_WIDGET_CLOCK_2X2,
        SHELF_WIDGET_CLOCK_4X4,
        SHELF_WIDGET_GALLERY_PHOTO,
    };

    for (int row_i = 0; row_i < SHELF_WIDGET_TYPE_COUNT; row_i++) {
        int type = picker_order[row_i];
        lv_obj_t * row = new_obj(list, 0, row_i * 124, 448, 114);
        lv_obj_add_flag(row, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_set_style_bg_color(row, lv_color_hex(LIGHT_CARD), 0);
        lv_obj_set_style_bg_color(row, lv_color_hex(LIGHT_SELECTED), LV_PART_MAIN | LV_STATE_PRESSED);
        lv_obj_set_style_bg_opa(row, LV_OPA_COVER, 0);
        lv_obj_set_style_radius(row, 24, 0);
        lv_obj_set_style_border_width(row, 1, 0);
        lv_obj_set_style_border_color(row, lv_color_hex(LIGHT_BORDER), 0);
        lv_obj_add_event_cb(row, picker_item_cb, LV_EVENT_SHORT_CLICKED, (void *) (intptr_t) type);

        /* Left live miniature preview card (172x92) on subtle wallpaper tint. */
        lv_obj_t * pbox = new_obj(row, 11, 11, 172, 92);
        lv_obj_clear_flag(pbox, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_set_style_bg_color(pbox, lv_color_hex(0x242C4A), 0);
        lv_obj_set_style_bg_grad_color(pbox, lv_color_hex(0x13172B), 0);
        lv_obj_set_style_bg_grad_dir(pbox, LV_GRAD_DIR_VER, 0);
        lv_obj_set_style_bg_opa(pbox, LV_OPA_COVER, 0);
        lv_obj_set_style_radius(pbox, 18, 0);
        lv_obj_set_style_clip_corner(pbox, true, 0);
        shelf_widgets_build_preview(pbox, type);

        /* Right metadata: title, description, size badge, and Add pill. */
        lv_obj_t * nm = lv_label_create(row);
        lv_label_set_text(nm, TR(shelf_widgets_name(type)));
        if (g_font_18) lv_obj_set_style_text_font(nm, g_font_18, 0);
        lv_obj_set_style_text_color(nm, lv_color_hex(LIGHT_INK), 0);
        lv_obj_set_pos(nm, 196, 14);
        lv_obj_set_width(nm, 238);
        lv_label_set_long_mode(nm, LV_LABEL_LONG_DOT);

        lv_obj_t * ds = lv_label_create(row);
        lv_label_set_text(ds, TR(shelf_widgets_desc(type)));
        if (g_font_12) lv_obj_set_style_text_font(ds, g_font_12, 0);
        lv_obj_set_style_text_color(ds, lv_color_hex(LIGHT_MUTED), 0);
        lv_obj_set_pos(ds, 196, 40);
        lv_obj_set_width(ds, 238);
        lv_label_set_long_mode(ds, LV_LABEL_LONG_WRAP);

        lv_obj_t * sz = new_obj(row, 196, 78, 52, 24);
        lv_obj_clear_flag(sz, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_set_style_bg_color(sz, lv_color_hex(LIGHT_SELECTED), 0);
        lv_obj_set_style_bg_opa(sz, LV_OPA_COVER, 0);
        lv_obj_set_style_radius(sz, 12, 0);
        lv_obj_t * sl = lv_label_create(sz);
        lv_label_set_text(sl, shelf_widgets_size_label(type));
        if (g_font_12) lv_obj_set_style_text_font(sl, g_font_12, 0);
        lv_obj_set_style_text_color(sl, lv_color_hex(LIGHT_ACCENT), 0);
        lv_obj_center(sl);

        lv_obj_t * add_pill = new_obj(row, 372, 78, 62, 24);
        lv_obj_clear_flag(add_pill, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_set_style_bg_color(add_pill, lv_color_hex(LIGHT_PRIMARY), 0);
        lv_obj_set_style_bg_opa(add_pill, LV_OPA_COVER, 0);
        lv_obj_set_style_radius(add_pill, 12, 0);
        lv_obj_t * al = lv_label_create(add_pill);
        lv_label_set_text(al, TR("+ 添加"));
        if (g_font_12) lv_obj_set_style_text_font(al, g_font_12, 0);
        lv_obj_set_style_text_color(al, lv_color_white(), 0);
        lv_obj_center(al);
    }

    /* Append third-party registered declarative widgets right below built-ins. */
    for (int ei = 0; ei < ext_n; ei++) {
        const shelf_ext_widget_t * ew = shelf_ext_widget_get(ei);
        if (!ew) continue;
        int row_i = SHELF_WIDGET_TYPE_COUNT + ei;
        lv_obj_t * row = new_obj(list, 0, row_i * 124, 448, 114);
        lv_obj_add_flag(row, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_set_style_bg_color(row, lv_color_hex(LIGHT_CARD), 0);
        lv_obj_set_style_bg_color(row, lv_color_hex(LIGHT_SELECTED), LV_PART_MAIN | LV_STATE_PRESSED);
        lv_obj_set_style_bg_opa(row, LV_OPA_COVER, 0);
        lv_obj_set_style_radius(row, 24, 0);
        lv_obj_set_style_border_width(row, 1, 0);
        lv_obj_set_style_border_color(row, lv_color_hex(LIGHT_BORDER), 0);
        lv_obj_add_event_cb(row, picker_ext_item_cb, LV_EVENT_SHORT_CLICKED, (void *) (intptr_t) ei);

        lv_obj_t * pbox = new_obj(row, 11, 11, 172, 92);
        lv_obj_clear_flag(pbox, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_set_style_bg_color(pbox, lv_color_hex(0x242C4A), 0);
        lv_obj_set_style_bg_grad_color(pbox, lv_color_hex(0x13172B), 0);
        lv_obj_set_style_bg_grad_dir(pbox, LV_GRAD_DIR_VER, 0);
        lv_obj_set_style_bg_opa(pbox, LV_OPA_COVER, 0);
        lv_obj_set_style_radius(pbox, 18, 0);
        lv_obj_set_style_clip_corner(pbox, true, 0);
        shelf_widgets_build_ext_preview(pbox, ew->key);

        lv_obj_t * nm = lv_label_create(row);
        lv_label_set_text(nm, ew->name);
        if (g_font_18) lv_obj_set_style_text_font(nm, g_font_18, 0);
        lv_obj_set_style_text_color(nm, lv_color_hex(LIGHT_INK), 0);
        lv_obj_set_pos(nm, 196, 14);
        lv_obj_set_width(nm, 238);
        lv_label_set_long_mode(nm, LV_LABEL_LONG_DOT);

        const shelf_app_t * oa = NULL;
        int aidx = shelf_app_find(ew->app_id);
        if (aidx >= 0) oa = &g_apps[aidx];
        lv_obj_t * ds = lv_label_create(row);
        lv_label_set_text(ds, ew->subtitle[0] ? ew->subtitle : (oa ? oa->name : ew->app_id));
        if (g_font_12) lv_obj_set_style_text_font(ds, g_font_12, 0);
        lv_obj_set_style_text_color(ds, lv_color_hex(LIGHT_MUTED), 0);
        lv_obj_set_pos(ds, 196, 40);
        lv_obj_set_width(ds, 238);
        lv_label_set_long_mode(ds, LV_LABEL_LONG_WRAP);

        lv_obj_t * sz = new_obj(row, 196, 78, 52, 24);
        lv_obj_clear_flag(sz, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_set_style_bg_color(sz, lv_color_hex(LIGHT_SELECTED), 0);
        lv_obj_set_style_bg_opa(sz, LV_OPA_COVER, 0);
        lv_obj_set_style_radius(sz, 12, 0);
        char sbuf[16];
        snprintf(sbuf, sizeof(sbuf), "%d×%d", ew->cols, ew->rows);
        lv_obj_t * sl = lv_label_create(sz);
        lv_label_set_text(sl, sbuf);
        if (g_font_12) lv_obj_set_style_text_font(sl, g_font_12, 0);
        lv_obj_set_style_text_color(sl, lv_color_hex(LIGHT_ACCENT), 0);
        lv_obj_center(sl);

        lv_obj_t * add_pill = new_obj(row, 372, 78, 62, 24);
        lv_obj_clear_flag(add_pill, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_set_style_bg_color(add_pill, lv_color_hex(LIGHT_PRIMARY), 0);
        lv_obj_set_style_bg_opa(add_pill, LV_OPA_COVER, 0);
        lv_obj_set_style_radius(add_pill, 12, 0);
        lv_obj_t * al = lv_label_create(add_pill);
        lv_label_set_text(al, TR("+ 添加"));
        if (g_font_12) lv_obj_set_style_text_font(al, g_font_12, 0);
        lv_obj_set_style_text_color(al, lv_color_white(), 0);
        lv_obj_center(al);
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
        show_toast(TR("已更新底部 Dock"), 1200);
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
    bool dark = shelf_ui_dark_mode();
    lv_obj_t * sheet = new_obj(g_dock_picker_root, 0, SHELF_H, SHELF_W, sh);
    lv_obj_add_flag(sheet, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_bg_color(sheet, lv_color_hex(dark ? 0x1A1722 : 0xF3EFF8), 0);
    lv_obj_set_style_bg_opa(sheet, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(sheet, 32, 0);

    lv_obj_t * handle = new_obj(sheet, (SHELF_W - 44) / 2, 12, 44, 4);
    lv_obj_set_style_bg_color(handle, lv_color_hex(dark ? 0x4D465E : 0xBDB6CA), 0);
    lv_obj_set_style_bg_opa(handle, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(handle, 2, 0);

    lv_obj_t * title = lv_label_create(sheet);
    char tbuf[64];
    snprintf(tbuf, sizeof(tbuf), TR("选择 Dock 第 %d 个应用"), slot + 1);
    lv_label_set_text(title, tbuf);
    if (g_font_24) lv_obj_set_style_text_font(title, g_font_24, 0);
    lv_obj_set_style_text_color(title, lv_color_hex(LIGHT_INK), 0);
    lv_obj_set_pos(title, 24, 26);

    lv_obj_t * list = new_obj(sheet, 16, 72, SHELF_W - 32, sh - 88);
    lv_obj_add_flag(list, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_scroll_dir(list, LV_DIR_VER);
    lv_obj_set_scrollbar_mode(list, LV_SCROLLBAR_MODE_OFF);

    for (int i = 0; i < g_app_count; i++) {
        int col = i % 4;
        int row = i / 4;
        lv_obj_t * item = new_obj(list, 6 + col * 108, row * 106, 100, 98);
        lv_obj_add_flag(item, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_set_style_bg_color(item, lv_color_hex(LIGHT_SELECTED), LV_PART_MAIN | LV_STATE_PRESSED);
        lv_obj_set_style_bg_opa(item, 0, 0);
        lv_obj_set_style_bg_opa(item, LV_OPA_COVER, LV_PART_MAIN | LV_STATE_PRESSED);
        lv_obj_set_style_radius(item, 18, 0);
        lv_obj_add_event_cb(item, dock_picker_pick_cb, LV_EVENT_SHORT_CLICKED, (void *) (intptr_t) i);

        char ipath[640];
        if (shelf_ui_resolve_app_icon(&g_apps[i], ipath, sizeof(ipath))) {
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
        lv_label_set_text(lb, shelf_i18n_app_name(g_apps[i].id, g_apps[i].name));
        if (g_font_12) lv_obj_set_style_text_font(lb, g_font_12, 0);
        lv_label_set_long_mode(lb, LV_LABEL_LONG_DOT);
        lv_obj_set_style_text_color(lb, lv_color_hex(LIGHT_INK), 0);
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

static void ghost_add_page_cb(lv_event_t * e)
{
    lv_event_stop_bubbling(e);
    int is_right = (int) (intptr_t) lv_event_get_user_data(e);
    if (is_right) home_append_page_right();
    else home_insert_page_left();
}

static void empty_page_del_cb(lv_event_t * e)
{
    lv_event_stop_bubbling(e);
    int page = (int) (intptr_t) lv_event_get_user_data(e);
    home_delete_empty_page(page);
}

static lv_obj_t * build_ghost_add_tile(lv_obj_t * tv, int tile_col, bool is_right)
{
    lv_obj_t * t = lv_tileview_add_tile(tv, (uint8_t) tile_col, 0, LV_DIR_HOR);
    lv_obj_set_style_bg_opa(t, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(t, 0, 0);
    lv_obj_set_style_radius(t, 0, 0);
    lv_obj_set_style_pad_all(t, 0, 0);
    lv_obj_clear_flag(t, LV_OBJ_FLAG_SCROLLABLE);

    lv_obj_t * frame = new_obj(t, 44, 52, SHELF_W - 88, TV_H - 104);
    lv_obj_add_flag(frame, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_bg_color(frame, lv_color_hex(0xF2EEF9), 0);
    lv_obj_set_style_bg_opa(frame, 30, 0);
    lv_obj_set_style_bg_opa(frame, 56, LV_PART_MAIN | LV_STATE_PRESSED);
    lv_obj_set_style_radius(frame, 36, 0);
    lv_obj_set_style_border_width(frame, 2, 0);
    lv_obj_set_style_border_color(frame, lv_color_white(), 0);
    lv_obj_set_style_border_opa(frame, 88, 0);
    lv_obj_add_event_cb(frame, ghost_add_page_cb, LV_EVENT_SHORT_CLICKED,
                        (void *) (intptr_t) (is_right ? 1 : 0));

    lv_obj_t * btn = new_obj(frame, (SHELF_W - 88 - 108) / 2, 134, 108, 108);
    lv_obj_clear_flag(btn, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_bg_color(btn, lv_color_hex(0xF2EEF9), 0);
    lv_obj_set_style_bg_opa(btn, 76, 0);
    lv_obj_set_style_radius(btn, 54, 0);
    lv_obj_set_style_border_width(btn, 2, 0);
    lv_obj_set_style_border_color(btn, lv_color_white(), 0);
    lv_obj_set_style_border_opa(btn, 135, 0);

    lv_obj_t * plus = lv_label_create(btn);
    lv_label_set_text(plus, "+");
    if (g_font_48) lv_obj_set_style_text_font(plus, g_font_48, 0);
    else if (g_font_30) lv_obj_set_style_text_font(plus, g_font_30, 0);
    lv_obj_set_style_text_color(plus, lv_color_white(), 0);
    lv_obj_center(plus);

    lv_obj_t * hint = lv_label_create(frame);
    lv_label_set_text(hint, TR(is_right ? "点击在右侧新增一页" : "点击在左侧新增一页"));
    if (g_font_18) lv_obj_set_style_text_font(hint, g_font_18, 0);
    lv_obj_set_style_text_color(hint, lv_color_hex(0xF2EEF9), 0);
    lv_obj_set_style_text_opa(hint, 220, 0);
    lv_obj_align(hint, LV_ALIGN_TOP_MID, 0, 266);

    return t;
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
    memset(g_page_del_btns, 0, sizeof(g_page_del_btns));
    g_ghost_left_tile = NULL;
    g_ghost_right_tile = NULL;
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
    if (g_saved_page_count > g_page_count) g_page_count = g_saved_page_count;
    if (g_page_count < 1) g_page_count = 1;
    if (g_page_count > SHELF_MAX_PAGES) g_page_count = SHELF_MAX_PAGES;
    g_saved_page_count = g_page_count;
    if (goto_page < 0) goto_page = 0;
    if (goto_page >= g_page_count) goto_page = g_page_count - 1;
    g_active_page = goto_page;
    g_view_tile_pos = goto_page;

    g_edit_has_ghosts = g_home_edit_mode && (g_page_count < SHELF_MAX_PAGES);

    g_tileview = lv_tileview_create(g_scr);
    lv_obj_set_pos(g_tileview, 0, TV_Y);
    lv_obj_set_size(g_tileview, SHELF_W, TV_H);
    lv_obj_set_style_bg_opa(g_tileview, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(g_tileview, 0, 0);
    lv_obj_set_style_radius(g_tileview, 0, 0);
    lv_obj_set_style_pad_all(g_tileview, 0, 0);
    lv_obj_set_scrollbar_mode(g_tileview, LV_SCROLLBAR_MODE_OFF);
    lv_obj_clear_flag(g_tileview, LV_OBJ_FLAG_CLICKABLE);
    int z = 0;
    if (g_home_wallpaper) lv_obj_move_to_index(g_home_wallpaper, z++);
    if (g_bg_glow1) lv_obj_move_to_index(g_bg_glow1, z++);
    if (g_edit_blur_img) lv_obj_move_to_index(g_edit_blur_img, z++);
    lv_obj_move_to_index(g_tileview, z++);

    if (g_edit_has_ghosts)
        g_ghost_left_tile = build_ghost_add_tile(g_tileview, 0, false);

    for (int p = 0; p < g_page_count; p++) {
        int col_idx = tile_index_for_real_page(p);
        g_tiles[p] = lv_tileview_add_tile(g_tileview, (uint8_t) col_idx, 0, LV_DIR_HOR);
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

    if (g_edit_has_ghosts)
        g_ghost_right_tile = build_ghost_add_tile(g_tileview, g_page_count + 1, true);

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

    /* For completely empty real pages in edit mode (when >1 page), show subtle
     * empty-page card and top-right circular '×' delete button. */
    if (g_home_edit_mode && g_page_count > 1) {
        for (int p = 0; p < g_page_count; p++) {
            if (!home_page_is_empty(p)) continue;

            lv_obj_t * ef = new_obj(g_tiles[p], 44, 72, SHELF_W - 88, TV_H - 144);
            lv_obj_clear_flag(ef, LV_OBJ_FLAG_CLICKABLE);
            lv_obj_set_style_bg_color(ef, lv_color_hex(0xF2EEF9), 0);
            lv_obj_set_style_bg_opa(ef, 22, 0);
            lv_obj_set_style_radius(ef, 32, 0);
            lv_obj_set_style_border_width(ef, 1, 0);
            lv_obj_set_style_border_color(ef, lv_color_white(), 0);
            lv_obj_set_style_border_opa(ef, 64, 0);

            lv_obj_t * eh = lv_label_create(ef);
            lv_label_set_text(eh, TR("空白桌面页"));
            if (g_font_24) lv_obj_set_style_text_font(eh, g_font_24, 0);
            lv_obj_set_style_text_color(eh, lv_color_white(), 0);
            lv_obj_set_style_text_opa(eh, 185, 0);
            lv_obj_align(eh, LV_ALIGN_CENTER, 0, -16);

            lv_obj_t * es = lv_label_create(ef);
            lv_label_set_text(es, TR("点击右上角 × 可删除此空白页"));
            if (g_font_14) lv_obj_set_style_text_font(es, g_font_14, 0);
            lv_obj_set_style_text_color(es, lv_color_hex(0xE8DEF8), 0);
            lv_obj_set_style_text_opa(es, 175, 0);
            lv_obj_align(es, LV_ALIGN_CENTER, 0, 20);

            lv_obj_t * del = new_obj(g_tiles[p], SHELF_W - 60, 12, 44, 44);
            lv_obj_add_flag(del, LV_OBJ_FLAG_CLICKABLE);
            lv_obj_clear_flag(del, LV_OBJ_FLAG_GESTURE_BUBBLE);
            lv_obj_set_ext_click_area(del, 18);
            lv_obj_set_style_bg_color(del, lv_color_hex(0xE5484D), 0);
            lv_obj_set_style_bg_opa(del, 232, 0);
            lv_obj_set_style_bg_opa(del, LV_OPA_COVER, LV_PART_MAIN | LV_STATE_PRESSED);
            lv_obj_set_style_radius(del, 22, 0);
            lv_obj_set_style_border_width(del, 2, 0);
            lv_obj_set_style_border_color(del, lv_color_white(), 0);
            lv_obj_set_style_border_opa(del, 160, 0);
            lv_obj_add_event_cb(del, empty_page_del_cb, LV_EVENT_SHORT_CLICKED,
                                (void *) (intptr_t) p);

            lv_obj_t * xl = lv_label_create(del);
            lv_label_set_text(xl, "×");
            if (g_font_24) lv_obj_set_style_text_font(xl, g_font_24, 0);
            lv_obj_set_style_text_color(xl, lv_color_white(), 0);
            lv_obj_center(xl);
            g_page_del_btns[p] = del;
        }
    }

    if (shelf_ui_hide_app_labels()) shelf_ui_refresh_app_labels();

    lv_tileview_set_tile_by_index(g_tileview, (uint32_t) tile_index_for_real_page(g_active_page),
                                  0, LV_ANIM_OFF);
    build_dots();
    if (g_edit_add_fab) lv_obj_move_foreground(g_edit_add_fab);
    if (g_edit_done_btn) lv_obj_move_foreground(g_edit_done_btn);
    /* Keep any open/parked app views strictly above home dots and chrome
     * (e.g. when changing language from Settings rebuilds home widgets). */
    for (int i = 0; i < g_bg_app_count; i++) {
        if (g_bg_apps[i].view && lv_obj_is_valid(g_bg_apps[i].view))
            lv_obj_move_foreground(g_bg_apps[i].view);
    }
    if (g_app_view && lv_obj_is_valid(g_app_view))
        lv_obj_move_foreground(g_app_view);
    if (g_app_home_hit && lv_obj_is_valid(g_app_home_hit))
        lv_obj_move_foreground(g_app_home_hit);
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
    home_layout_load();
    int start_page = 0;
    int music_idx = shelf_app_find("music");
    if (music_idx >= 0 && g_app_pos_page[music_idx] == 1) start_page = 1;
    rebuild_home_pages(start_page);
    build_dock();

    g_home_bar = new_obj(g_scr, (SHELF_W - 120) / 2, HOME_BAR_Y, 120, 5);
    lv_obj_set_style_bg_color(g_home_bar, lv_color_white(), 0);
    lv_obj_set_style_bg_opa(g_home_bar, 200, 0);
    lv_obj_set_style_radius(g_home_bar, 3, 0);
    lv_obj_clear_flag(g_home_bar, LV_OBJ_FLAG_CLICKABLE);

    /* Clean enlarged top status bar (no bell, no power button, no FPS clutter). */
    g_time_label = lv_label_create(g_scr);
    if (g_font_24) lv_obj_set_style_text_font(g_time_label, g_font_24, 0);
    else if (g_font_18) lv_obj_set_style_text_font(g_time_label, g_font_18, 0);
    lv_obj_set_style_text_color(g_time_label, lv_color_hex(0xF2F0F8), 0);
    lv_obj_set_pos(g_time_label, 22, 10);
    lv_label_set_text(g_time_label, "--:--");

    /* Dynamic right-aligned status icons bar (Wi-Fi, BT, BT DAC Phone, Cast, DB Scan). */
    g_status_icons_bar = new_obj(g_scr, 140, 0, 224, 46);
    lv_obj_add_flag(g_status_icons_bar, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(g_status_icons_bar, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_set_style_bg_color(g_status_icons_bar, lv_color_white(), 0);
    lv_obj_set_style_bg_opa(g_status_icons_bar, 0, 0);
    lv_obj_set_style_bg_opa(g_status_icons_bar, 18, LV_PART_MAIN | LV_STATE_PRESSED);
    lv_obj_set_style_radius(g_status_icons_bar, 23, 0);
    lv_obj_add_event_cb(g_status_icons_bar, home_control_center_cb, LV_EVENT_SHORT_CLICKED, NULL);

    g_wifi_status_icon = shelf_icon_create(g_status_icons_bar, "wifi", 0, 12, 22);
    lv_obj_clear_flag(g_wifi_status_icon, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_image_recolor(g_wifi_status_icon, lv_color_hex(0xF2F0F8), 0);
    lv_obj_set_style_image_recolor_opa(g_wifi_status_icon, LV_OPA_COVER, 0);

    g_bt_status_icon = shelf_icon_create(g_status_icons_bar, "bluetooth", 0, 12, 22);
    lv_obj_clear_flag(g_bt_status_icon, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_image_recolor(g_bt_status_icon, lv_color_hex(0xF2F0F8), 0);
    lv_obj_set_style_image_recolor_opa(g_bt_status_icon, LV_OPA_COVER, 0);

    /* Crisp vector smartphone icon for BT DAC connected phone */
    g_btdac_status_icon = new_obj(g_status_icons_bar, 0, 12, 22, 22);
    lv_obj_clear_flag(g_btdac_status_icon, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_t * phone_body = new_obj(g_btdac_status_icon, 4, 1, 14, 20);
    lv_obj_clear_flag(phone_body, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_bg_opa(phone_body, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(phone_body, 2, 0);
    lv_obj_set_style_border_color(phone_body, lv_color_hex(0xF2F0F8), 0);
    lv_obj_set_style_border_opa(phone_body, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(phone_body, 3, 0);
    lv_obj_t * phone_spk = new_obj(phone_body, 3, 2, 4, 1);
    lv_obj_clear_flag(phone_spk, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_bg_color(phone_spk, lv_color_hex(0xF2F0F8), 0);
    lv_obj_set_style_bg_opa(phone_spk, LV_OPA_COVER, 0);
    lv_obj_t * phone_bar = new_obj(phone_body, 3, 13, 4, 2);
    lv_obj_clear_flag(phone_bar, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_bg_color(phone_bar, lv_color_hex(0xF2F0F8), 0);
    lv_obj_set_style_bg_opa(phone_bar, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(phone_bar, 1, 0);
    lv_obj_add_flag(g_btdac_status_icon, LV_OBJ_FLAG_HIDDEN);

    /* Wireless cast icon (DLNA / AirPlay) */
    g_cast_status_icon = shelf_icon_create(g_status_icons_bar, "cast", 0, 12, 22);
    lv_obj_clear_flag(g_cast_status_icon, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_image_recolor(g_cast_status_icon, lv_color_hex(0xF2F0F8), 0);
    lv_obj_set_style_image_recolor_opa(g_cast_status_icon, LV_OPA_COVER, 0);
    lv_obj_add_flag(g_cast_status_icon, LV_OBJ_FLAG_HIDDEN);

    /* USB OTG mounted storage icon */
    g_otg_status_icon = shelf_icon_create(g_status_icons_bar, "usb", 0, 12, 22);
    lv_obj_clear_flag(g_otg_status_icon, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_image_recolor(g_otg_status_icon, lv_color_hex(0xF2F0F8), 0);
    lv_obj_set_style_image_recolor_opa(g_otg_status_icon, LV_OPA_COVER, 0);
    lv_obj_add_flag(g_otg_status_icon, LV_OBJ_FLAG_HIDDEN);

    /* USB DAC active icon */
    g_usbdac_status_icon = shelf_icon_create(g_status_icons_bar, "speaker", 0, 12, 22);
    lv_obj_clear_flag(g_usbdac_status_icon, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_image_recolor(g_usbdac_status_icon, lv_color_hex(0xF2F0F8), 0);
    lv_obj_set_style_image_recolor_opa(g_usbdac_status_icon, LV_OPA_COVER, 0);
    lv_obj_add_flag(g_usbdac_status_icon, LV_OBJ_FLAG_HIDDEN);

    /* Animated spinning arc for background database silent update */
    g_dbscan_status_arc = lv_arc_create(g_status_icons_bar);
    lv_obj_remove_style_all(g_dbscan_status_arc);
    lv_obj_set_pos(g_dbscan_status_arc, 0, 13);
    lv_obj_set_size(g_dbscan_status_arc, 20, 20);
    lv_arc_set_bg_angles(g_dbscan_status_arc, 0, 360);
    lv_arc_set_angles(g_dbscan_status_arc, 0, 115);
    lv_obj_set_style_arc_width(g_dbscan_status_arc, 2, LV_PART_MAIN);
    lv_obj_set_style_arc_color(g_dbscan_status_arc, lv_color_hex(0xF2F0F8), LV_PART_MAIN);
    lv_obj_set_style_arc_opa(g_dbscan_status_arc, 65, LV_PART_MAIN);
    lv_obj_set_style_arc_width(g_dbscan_status_arc, 2, LV_PART_INDICATOR);
    lv_obj_set_style_arc_color(g_dbscan_status_arc, lv_color_hex(0xCBB6FF), LV_PART_INDICATOR);
    lv_obj_set_style_arc_opa(g_dbscan_status_arc, LV_OPA_COVER, LV_PART_INDICATOR);
    lv_obj_set_style_arc_rounded(g_dbscan_status_arc, true, LV_PART_INDICATOR);
    lv_obj_clear_flag(g_dbscan_status_arc, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_flag(g_dbscan_status_arc, LV_OBJ_FLAG_HIDDEN);
    g_dbscan_spinning = false;

    update_connectivity_icons();

    /* Top-right translucent floating Performance HUD (FPS, RAM, BG app processes). */
    g_perf_hud = new_obj(lv_layer_sys(), SHELF_W - 196, 46, 186, LV_SIZE_CONTENT);
    lv_obj_clear_flag(g_perf_hud, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_style_bg_color(g_perf_hud, lv_color_hex(0x110F18), 0);
    lv_obj_set_style_bg_opa(g_perf_hud, 182, 0);
    lv_obj_set_style_radius(g_perf_hud, 14, 0);
    lv_obj_set_style_border_width(g_perf_hud, 1, 0);
    lv_obj_set_style_border_color(g_perf_hud, lv_color_hex(0xCBB6FF), 0);
    lv_obj_set_style_border_opa(g_perf_hud, 58, 0);
    lv_obj_set_style_pad_hor(g_perf_hud, 10, 0);
    lv_obj_set_style_pad_ver(g_perf_hud, 7, 0);
    lv_obj_set_flex_flow(g_perf_hud, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(g_perf_hud, 2, 0);

    g_perf_line1 = lv_label_create(g_perf_hud);
    if (g_font_12) lv_obj_set_style_text_font(g_perf_line1, g_font_12, 0);
    lv_obj_set_style_text_color(g_perf_line1, lv_color_hex(0x8CF2C4), 0);
    lv_label_set_text(g_perf_line1, "FPS --   RSS --M");

    g_perf_line2 = lv_label_create(g_perf_hud);
    if (g_font_12) lv_obj_set_style_text_font(g_perf_line2, g_font_12, 0);
    lv_obj_set_style_text_color(g_perf_line2, lv_color_hex(0xE8E2F0), 0);
    lv_label_set_text(g_perf_line2, "MEM -- / --M");

    g_perf_line3 = lv_label_create(g_perf_hud);
    if (g_font_12) lv_obj_set_style_text_font(g_perf_line3, g_font_12, 0);
    lv_obj_set_style_text_color(g_perf_line3, lv_color_hex(0xCBB6FF), 0);
    lv_label_set_long_mode(g_perf_line3, LV_LABEL_LONG_MODE_DOTS);
    lv_obj_set_width(g_perf_line3, 166);
    lv_label_set_text(g_perf_line3, "BG 0/2: -");

    if (!shelf_ui_perf_overlay())
        lv_obj_add_flag(g_perf_hud, LV_OBJ_FLAG_HIDDEN);

    /* Edit mode controls: top-right "完成" pill (generous visual & touch area) + bottom-right "+" FAB. */
    g_edit_done_btn = new_obj(g_scr, 372, 6, 88, 36);
    lv_obj_add_flag(g_edit_done_btn, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_HIDDEN);
    lv_obj_clear_flag(g_edit_done_btn, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_set_ext_click_area(g_edit_done_btn, 28);
    lv_obj_set_style_bg_color(g_edit_done_btn, lv_color_hex(0x6750A4), 0);
    lv_obj_set_style_bg_opa(g_edit_done_btn, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(g_edit_done_btn, 18, 0);
    lv_obj_add_event_cb(g_edit_done_btn, edit_done_cb, LV_EVENT_CLICKED, NULL);
    g_edit_done_lbl = lv_label_create(g_edit_done_btn);
    lv_label_set_text(g_edit_done_lbl, TR("完成"));
    if (g_font_18) lv_obj_set_style_text_font(g_edit_done_lbl, g_font_18, 0);
    else if (g_font_14) lv_obj_set_style_text_font(g_edit_done_lbl, g_font_14, 0);
    lv_obj_set_style_text_color(g_edit_done_lbl, lv_color_white(), 0);
    lv_obj_center(g_edit_done_lbl);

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

    bool opa_on = shelf_ui_desktop_opa_enabled();
    int strength = shelf_ui_desktop_blur();
    if (strength < 0) strength = 0;
    if (strength > 100) strength = 100;

    const lv_image_dsc_t * dsc = shelf_wallpaper_get(SHELF_WALLPAPER_HOME);
    if (!dsc) {
        if (g_bg_glow1) {
            lv_obj_remove_flag(g_bg_glow1, LV_OBJ_FLAG_HIDDEN);
            int glow_opa = opa_on ? (20 + (strength * 28) / 100) : 20;
            lv_obj_set_style_bg_opa(g_bg_glow1, (lv_opa_t) glow_opa, 0);
        }
        if (opa_on && strength > 0) {
            /* Subtle frosted veil over the built-in dark gradient when no custom
             * photo wallpaper is installed, so the toggle & slider still respond. */
            g_home_wallpaper = new_obj(g_scr, 0, 0, SHELF_W, SHELF_H);
            lv_obj_clear_flag(g_home_wallpaper, LV_OBJ_FLAG_CLICKABLE);
            lv_obj_set_style_bg_color(g_home_wallpaper, lv_color_hex(0x0B0F1E), 0);
            lv_obj_set_style_bg_opa(g_home_wallpaper,
                                    (lv_opa_t) (20 + (strength * 96) / 100), 0);
            lv_obj_move_to_index(g_home_wallpaper, 1);
        }
        return;
    }
    if (g_bg_glow1) lv_obj_add_flag(g_bg_glow1, LV_OBJ_FLAG_HIDDEN);
    g_home_wallpaper = lv_image_create(g_scr);
    lv_obj_clear_flag(g_home_wallpaper, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_pos(g_home_wallpaper, 0, 0);
    lv_obj_set_size(g_home_wallpaper, SHELF_W, SHELF_H);
    lv_image_set_src(g_home_wallpaper, dsc);
    lv_obj_move_to_index(g_home_wallpaper, 0);

    if (opa_on && strength > 0 && dsc->data && dsc->header.w > 0 && dsc->header.h > 0) {
        /* Smooth continuous Gaussian blur directly from the RGB565 wallpaper
         * buffer (no LVGL snapshot or layout race). Half-res for 1..30% keeps
         * low strengths subtle; quarter-res for 31..100% gives creamy high blur. */
        int work_w, work_h, radius;
        if (strength <= 30) {
            work_w = 240;
            work_h = 400;
            radius = 1 + (strength * 9 + 15) / 30; /* 1..10 */
        } else {
            work_w = 120;
            work_h = 200;
            radius = 5 + ((strength - 30) * 19 + 35) / 70; /* 5..24 */
        }
        int darken = 6 + (strength * 12) / 100;
        uint16_t * px = shelf_blur_rgb565_buf((const uint16_t *) dsc->data,
                                              (int) dsc->header.w, (int) dsc->header.h,
                                              work_w, work_h, SHELF_W, SHELF_H,
                                              radius, 3, darken, 0x0E1220, 6);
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
        } else {
            shelf_log("home: wallpaper blur failed (strength=%d)", strength);
        }
    }
}

void shelf_ui_refresh_app_labels(void)
{
    bool hide = shelf_ui_hide_app_labels();
    for (int p = 0; p < SHELF_MAX_PAGES; p++) {
        for (int i = 0; i < g_page_count_cells[p]; i++) {
            shelf_cell_t * c = g_page_cells[p][i];
            if (!c || !c->label) continue;
            if (c->app >= 0 && c->app < g_app_count) {
                const shelf_app_t * app = &g_apps[c->app];
                lv_label_set_text(c->label, shelf_i18n_app_name(app->id, app->name));
            }
            if (hide) lv_obj_add_flag(c->label, LV_OBJ_FLAG_HIDDEN);
            else lv_obj_remove_flag(c->label, LV_OBJ_FLAG_HIDDEN);
        }
    }
    if (g_edit_done_lbl) lv_label_set_text(g_edit_done_lbl, TR("完成"));
}

void shelf_ui_apply_theme(void)
{
    shelf_ui_evict_bg_apps(0);
    shelf_drawer_refresh_theme();
    shelf_ime_refresh_theme();
    shelf_vol_hud_refresh_theme();
    if (g_edit_done_btn)
        lv_obj_set_style_bg_color(g_edit_done_btn, lv_color_hex(LIGHT_PRIMARY), 0);
    if (g_edit_add_fab)
        lv_obj_set_style_bg_color(g_edit_add_fab, lv_color_hex(LIGHT_PRIMARY), 0);

    /* If toggled from Control Center while an app is open in the foreground,
     * remount that app immediately so the new Light/Dark theme applies live! */
    if (shelf_drawer_is_open() && g_open_app >= 0 && g_open_app < g_app_count &&
        g_app_view && g_view_app == g_open_app &&
        g_current_ops != shelf_external_app_ops()) {
        int idx = g_open_app;
        if (g_current_ops && g_current_ops->destroy) g_current_ops->destroy();
        g_current_ops = NULL;
        lv_obj_delete(g_app_view);
        g_app_view = NULL;
        g_app_home_hit = NULL;
        g_view_app = -1;
        show_app_view(idx);
        g_open_app = idx;
    }
    if (g_scr) lv_obj_invalidate(g_scr);
}

void shelf_ui_apply_language(void)
{
    shelf_ui_evict_bg_apps(0);
    shelf_ui_refresh_app_labels();
    shelf_widgets_refresh_locale();
    shelf_drawer_refresh_theme();
    if (g_scr) lv_obj_invalidate(g_scr);
}

static void ms_overlay_opa_exec(void * var, int32_t v)
{
    lv_obj_set_style_opa((lv_obj_t *) var, (lv_opa_t) v, 0);
}

static void mass_storage_overlay_close(void)
{
    if (g_ms_overlay) {
        lv_anim_delete(g_ms_overlay, ms_overlay_opa_exec);
        lv_obj_delete(g_ms_overlay);
        g_ms_overlay = NULL;
    }
    g_ms_exit_btn = NULL;
    g_ms_exit_lbl = NULL;
    if (g_ms_blur_pixels) {
        lv_image_cache_drop(&g_ms_blur_dsc);
        free(g_ms_blur_pixels);
        g_ms_blur_pixels = NULL;
    }
    memset(&g_ms_blur_dsc, 0, sizeof(g_ms_blur_dsc));
    g_ms_exiting = false;
    g_ms_seen_busy = false;
}

static void ms_exit_btn_cb(lv_event_t * e)
{
    lv_event_stop_bubbling(e);
    if (!g_ms_overlay || g_ms_exiting) return;
    g_ms_exiting = true;
    g_ms_exit_start = lv_tick_get();
    if (g_ms_exit_lbl) lv_label_set_text(g_ms_exit_lbl, TR("正在退出…"));
    if (g_ms_exit_btn) {
        lv_obj_clear_flag(g_ms_exit_btn, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_set_style_opa(g_ms_exit_btn, 160, 0);
    }
    shelf_mass_storage_set_enabled(false);
}

static void mass_storage_overlay_poll(void)
{
    if (!g_ms_overlay) return;
    shelf_mass_storage_state_t st;
    shelf_mass_storage_get_state(&st);
    if (st.busy) g_ms_seen_busy = true;

    if (g_ms_exiting) {
        bool done = (!st.busy && !st.exported && !st.enabled);
        bool timeout = lv_tick_elaps(g_ms_exit_start) > 15000;
        if (done || timeout) {
            mass_storage_overlay_close();
            if (done) {
                shelf_audio_command("rescan");
                show_toast(TR("已退出大容量存储模式"), 2000);
            } else {
                show_toast(TR("退出超时，请确认电脑已弹出设备"), 2600);
            }
        }
        return;
    }

    /* If enabling failed after worker finished, dismiss and report error. */
    if (!st.busy && !st.exported && !st.enabled &&
        (g_ms_seen_busy || lv_tick_elaps(g_ms_enter_start) > 1500)) {
        char msg[128];
        snprintf(msg, sizeof(msg), "%s", st.message[0] ? st.message : "无法开启大容量存储");
        mass_storage_overlay_close();
        show_toast(msg, 2400);
    }
}

static void mass_storage_overlay_open_impl(bool animate)
{
    if (g_ms_overlay) return;
    /* Capture Gaussian-blurred backdrop BEFORE unmounting /card so zero disk
     * assets are ever touched while the TF card is exported to the host PC. */
    uint16_t * px = shelf_blur_screen_rgb565(lv_screen_active(), SHELF_W, SHELF_H,
                                             12, 3, 22, 0x161224, 38);

    g_ms_overlay = new_obj(lv_layer_top(), 0, 0, SHELF_W, SHELF_H);
    lv_obj_add_flag(g_ms_overlay, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(g_ms_overlay, LV_OBJ_FLAG_GESTURE_BUBBLE | LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_style_bg_color(g_ms_overlay, lv_color_hex(0x141022), 0);
    lv_obj_set_style_bg_opa(g_ms_overlay, LV_OPA_COVER, 0);

    if (px) {
        g_ms_blur_pixels = px;
        memset(&g_ms_blur_dsc, 0, sizeof(g_ms_blur_dsc));
        g_ms_blur_dsc.header.magic = LV_IMAGE_HEADER_MAGIC;
        g_ms_blur_dsc.header.cf = LV_COLOR_FORMAT_RGB565;
        g_ms_blur_dsc.header.w = SHELF_W;
        g_ms_blur_dsc.header.h = SHELF_H;
        g_ms_blur_dsc.header.stride = SHELF_W * 2;
        g_ms_blur_dsc.data_size = SHELF_W * SHELF_H * 2;
        g_ms_blur_dsc.data = (const uint8_t *) px;

        lv_obj_t * bg = lv_image_create(g_ms_overlay);
        lv_obj_set_pos(bg, 0, 0);
        lv_obj_set_size(bg, SHELF_W, SHELF_H);
        lv_image_set_src(bg, &g_ms_blur_dsc);
        lv_obj_clear_flag(bg, LV_OBJ_FLAG_CLICKABLE);
    }

    /* Soft translucent scrim for crisp contrast over any underlying screen. */
    lv_obj_t * veil = new_obj(g_ms_overlay, 0, 0, SHELF_W, SHELF_H);
    lv_obj_clear_flag(veil, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_bg_color(veil, lv_color_hex(0x120E1D), 0);
    lv_obj_set_style_bg_opa(veil, 68, 0);

    /* Centered large title */
    lv_obj_t * title = lv_label_create(g_ms_overlay);
    lv_label_set_text(title, TR("大容量存储模式生效中"));
    if (g_font_30) lv_obj_set_style_text_font(title, g_font_30, 0);
    else if (g_font_24) lv_obj_set_style_text_font(title, g_font_24, 0);
    lv_obj_set_style_text_color(title, lv_color_white(), 0);
    lv_obj_set_style_text_align(title, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_width(title, 440);
    lv_obj_set_pos(title, 20, 336);

    /* Subtitle prompt below */
    lv_obj_t * sub = lv_label_create(g_ms_overlay);
    lv_label_set_text(sub, TR("退出前，请先在电脑上弹出设备。"));
    if (g_font_14) lv_obj_set_style_text_font(sub, g_font_14, 0);
    lv_obj_set_style_text_color(sub, lv_color_hex(0xEAE4F6), 0);
    lv_obj_set_style_text_opa(sub, 215, 0);
    lv_obj_set_style_text_align(sub, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_width(sub, 420);
    lv_obj_set_pos(sub, 30, 388);

    /* Bottom-center rounded pill exit button */
    g_ms_exit_btn = new_obj(g_ms_overlay, (SHELF_W - 216) / 2, 664, 216, 54);
    lv_obj_add_flag(g_ms_exit_btn, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(g_ms_exit_btn, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_set_ext_click_area(g_ms_exit_btn, 14);
    lv_obj_set_style_bg_color(g_ms_exit_btn, lv_color_white(), 0);
    lv_obj_set_style_bg_opa(g_ms_exit_btn, 44, 0);
    lv_obj_set_style_bg_opa(g_ms_exit_btn, 88, LV_PART_MAIN | LV_STATE_PRESSED);
    lv_obj_set_style_radius(g_ms_exit_btn, 27, 0);
    lv_obj_set_style_border_width(g_ms_exit_btn, 1, 0);
    lv_obj_set_style_border_color(g_ms_exit_btn, lv_color_white(), 0);
    lv_obj_set_style_border_opa(g_ms_exit_btn, 108, 0);
    lv_obj_add_event_cb(g_ms_exit_btn, ms_exit_btn_cb, LV_EVENT_SHORT_CLICKED, NULL);

    g_ms_exit_lbl = lv_label_create(g_ms_exit_btn);
    lv_label_set_text(g_ms_exit_lbl, TR("退出"));
    if (g_font_18) lv_obj_set_style_text_font(g_ms_exit_lbl, g_font_18, 0);
    else if (g_font_14) lv_obj_set_style_text_font(g_ms_exit_lbl, g_font_14, 0);
    lv_obj_set_style_text_color(g_ms_exit_lbl, lv_color_white(), 0);
    lv_obj_center(g_ms_exit_lbl);

    lv_obj_move_foreground(g_ms_overlay);
    g_ms_exiting = false;
    g_ms_seen_busy = false;
    g_ms_enter_start = lv_tick_get();

    if (animate) {
        lv_obj_set_style_opa(g_ms_overlay, 0, 0);
        lv_anim_t a;
        lv_anim_init(&a);
        lv_anim_set_var(&a, g_ms_overlay);
        lv_anim_set_values(&a, 0, LV_OPA_COVER);
        lv_anim_set_duration(&a, 220);
        lv_anim_set_path_cb(&a, lv_anim_path_ease_out);
        lv_anim_set_exec_cb(&a, ms_overlay_opa_exec);
        lv_anim_start(&a);
    }

    shelf_audio_command("pause");
    shelf_mass_storage_set_enabled(true);
}

void shelf_ui_enter_mass_storage(void)
{
    mass_storage_overlay_open_impl(true);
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
    shelf_notify_ui_refresh_icons();
}

void shelf_ui_toast(const char * text, uint32_t ms)
{
    if (g_open_app >= 0 && g_open_app < g_app_count &&
        !shelf_app_perm_toast(g_apps[g_open_app].id))
        return;
    show_toast(text, ms);
}

void shelf_ui_toast_from(const char * app_id, const char * text, uint32_t ms)
{
    if (app_id && app_id[0] && !shelf_app_perm_toast(app_id)) return;
    show_toast(text, ms);
}

void shelf_ui_refresh_widgets(void)
{
    rebuild_home_pages(g_active_page < g_page_count ? g_active_page : 0);
}

void shelf_ui_open_app_index(int index)
{
    if (index < 0 || index >= g_app_count || g_busy) return;
    shelf_cell_t * cell = NULL;
    /* 1. Prefer icon on the currently visible desktop page. */
    if (g_active_page >= 0 && g_active_page < SHELF_MAX_PAGES) {
        for (int i = 0; i < g_page_count_cells[g_active_page]; i++) {
            if (g_page_cells[g_active_page][i] &&
                g_page_cells[g_active_page][i]->app == index) {
                cell = g_page_cells[g_active_page][i];
                break;
            }
        }
    }
    /* 2. Next prefer always-visible Dock icon (never fly from an off-screen page). */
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
    log_input_devices();

    g_font_12 = load_font("/assets/fonts/ui.ttf", 12);
    g_font_14 = load_font("/assets/fonts/ui.ttf", 14);
    g_font_18 = load_font("/assets/fonts/ui.ttf", 18);
    g_font_24 = load_font("/assets/fonts/ui.ttf", 24);
    g_font_30 = load_font("/assets/fonts/ui.ttf", 30);
    g_font_40 = load_font("/assets/fonts/ui.ttf", 40);
    g_font_48 = load_font("/assets/fonts/ui.ttf", 48);
    g_font_72 = load_font("/assets/fonts/ui.ttf", 72);

    shelf_i18n_init();
    shelf_apps_scan();
    shelf_services_init();
    shelf_persist_load_saved();
    shelf_cover_pak_init();
    shelf_power_init();
    shelf_power_set_tap_wake(shelf_ui_double_tap_wake());
    for (lv_indev_t * indev = lv_indev_get_next(NULL); indev;
         indev = lv_indev_get_next(indev)) {
        lv_indev_add_event_cb(indev, input_activity_cb, LV_EVENT_ALL, NULL);
        if (lv_indev_get_type(indev) == LV_INDEV_TYPE_POINTER)
            lv_indev_set_scroll_limit(indev, 7);
    }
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
    shelf_ui_refresh_app_labels();
    build_global_status();
    shelf_ime_init();
    shelf_battery_state_t bst;
    shelf_battery_event_t bev;
    (void) shelf_battery_poll(&bst, &bev);
    refresh_battery_ui(&bst);
    shelf_uninstall_check_interrupted();
    shelf_notify_ui_init(shelf_ui_open_app_index);
    shelf_drawer_init(shelf_ui_open_app_index);
    shelf_vol_hud_init();
    shelf_lockscreen_init();
    shelf_lockscreen_update(&bst);
#ifndef HOST_PREVIEW
    if (shelf_oobe_needed()) {
        shelf_oobe_launch();
    } else if (shelf_ui_boot_splash()) {
        boot_splash_start();
    }
#endif
    lv_timer_create(keys_timer_cb, 20, NULL);
}

void shelf_ui_switch_app(const char * id)
{
    if (!id || !id[0]) return;
    int idx = shelf_app_find(id);
    if (idx < 0) return;
    shelf_cell_t * cell = NULL;
    if (g_active_page >= 0 && g_active_page < SHELF_MAX_PAGES) {
        for (int i = 0; i < g_page_count_cells[g_active_page]; i++) {
            if (g_page_cells[g_active_page][i] &&
                g_page_cells[g_active_page][i]->app == idx) {
                cell = g_page_cells[g_active_page][i];
                break;
            }
        }
    }
    for (int i = 0; i < g_dock_count && !cell; i++) {
        if (g_dock_cells[i].app == idx) cell = &g_dock_cells[i];
    }
    int prev_app = g_open_app;
    g_open_cell = cell;
    g_open_has_rect = false;
    g_busy = false;
    g_closing = false;
    shelf_notify_ui_set_chrome_visible(false);
    /* Keep g_open_app pointing at prev_app until show_app_view parks it cleanly. */
    g_open_app = prev_app;
    show_app_view(idx);
    g_open_app = idx;
    shelf_ui_raise_home_bar();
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
    shelf_ui_evict_bg_apps(0);
    lv_image_cache_drop(NULL);
    shelf_i18n_init();
    if (g_layout_loaded) home_layout_save();
    shelf_apps_scan();
    shelf_services_prune_uninstalled();
    shelf_persist_prune_uninstalled();
    shelf_persist_load_saved();
    g_layout_loaded = false;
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
void shelf_preview_mass_storage_overlay(void)
{
    mass_storage_overlay_open_impl(false);
}

void shelf_preview_edit_mode(bool on)
{
    home_set_edit_mode(on, true);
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

void shelf_preview_add_r23_widgets(void)
{
    while (shelf_widgets_count() > 0) shelf_widgets_remove(0);
    /* Page 1: Music Cover (4x2) + Fav Artist 2x4 (4x2) */
    shelf_widgets_add(SHELF_WIDGET_MUSIC_COVER, 1);
    shelf_widgets_add(SHELF_WIDGET_FAV_ARTIST_4X2, 1);
    /* Page 2: Music Glass (4x2) + Fav Artist 2x2 + Random Album 2x2 */
    shelf_widgets_add(SHELF_WIDGET_MUSIC_GLASS, 2);
    shelf_widgets_add(SHELF_WIDGET_FAV_ARTIST_2X2, 2);
    shelf_widgets_add(SHELF_WIDGET_RANDOM_ALBUM, 2);
    /* Page 3: Translucent Floating Pill (4x1) + Compact Cover Bar (4x1) + Random Song (2x2) */
    shelf_widgets_add(SHELF_WIDGET_MUSIC_PILL, 3);
    shelf_widgets_add(SHELF_WIDGET_MUSIC_COVER_4X1, 3);
    shelf_widgets_add(SHELF_WIDGET_RANDOM_SONG, 3);
    /* Also add an empty page 4 so we can verify empty-page '×' delete in edit mode */
    g_saved_page_count = 5;
    rebuild_home_pages(1);
}

void shelf_preview_show_page(int page)
{
    if (!g_tileview) return;
    if (g_edit_has_ghosts && page == -1) {
        lv_tileview_set_tile_by_index(g_tileview, 0, 0, LV_ANIM_OFF);
        g_view_tile_pos = -1;
        g_active_page = 0;
        update_dots(-1);
        return;
    }
    if (g_edit_has_ghosts && page == g_page_count) {
        lv_tileview_set_tile_by_index(g_tileview, (uint32_t) (g_page_count + 1), 0, LV_ANIM_OFF);
        g_view_tile_pos = g_page_count;
        g_active_page = g_page_count - 1;
        update_dots(g_page_count);
        return;
    }
    if (page < 0) page = 0;
    if (page >= g_page_count) page = g_page_count - 1;
    lv_tileview_set_tile_by_index(g_tileview, (uint32_t) tile_index_for_real_page(page), 0, LV_ANIM_OFF);
    g_active_page = page;
    g_view_tile_pos = page;
    update_dots(page);
}

void shelf_preview_open_app(const char * id)
{
    int idx = shelf_app_find(id);
    if (idx >= 0) shelf_ui_open_app_index(idx);
}
#endif
