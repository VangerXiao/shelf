#ifndef SHELF_H_INCLUDED
#define SHELF_H_INCLUDED

#include "lvgl.h"

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define SHELF_W 480
#define SHELF_H 800

#define SHELF_MAX_APPS 64
#define SHELF_GRID_COLS 4
#define SHELF_GRID_ROWS 4
#define SHELF_PAGE_SIZE (SHELF_GRID_COLS * SHELF_GRID_ROWS)
#define SHELF_MAX_PAGES 12

#define SHELF_APP_TYPE_BUILTIN 0
#define SHELF_APP_TYPE_EXTERNAL 1
#define SHELF_APP_TYPE_MINIAPP 2

/* Capability bits reserved by the manifest. Built-in apps are trusted; these
 * bits are meant for the external app runtime and for documentation. */
#define SHELF_APP_PERM_NOTIFY (1u << 0)
#define SHELF_APP_PERM_NETWORK (1u << 1)
#define SHELF_APP_PERM_STORAGE (1u << 2)
#define SHELF_APP_PERM_AUDIO (1u << 3)
#define SHELF_APP_PERM_BACKGROUND (1u << 4)

typedef struct {
    char id[33];
    char name[65];
    char icon[192];   /* absolute path, without the LVGL "S:" drive prefix */
    uint32_t color;   /* accent colour for the app view and the zoom overlay */
    int order;
    char version[24];
    char exec[192];   /* external apps: relative path inside the app folder */
    uint8_t type;     /* SHELF_APP_TYPE_* */
    uint32_t permissions;
} shelf_app_t;

/* Fonts shared by the launcher and the music app (loaded once at UI init). */
extern lv_font_t * g_font_12;
extern lv_font_t * g_font_14;
extern lv_font_t * g_font_18;
extern lv_font_t * g_font_24;
extern lv_font_t * g_font_30;
extern lv_font_t * g_font_48;
extern lv_font_t * g_font_40;
extern lv_font_t * g_font_72;

extern shelf_app_t g_apps[SHELF_MAX_APPS];
extern int g_app_count;

/* Filesystem root: $SHELF_ROOT on the host preview, /opt/shelf on the device. */
const char *shelf_root(void);
void shelf_path(char * out, size_t size, const char * relative);
bool shelf_debug_enabled(void);

/* App discovery under <root>/apps. Returns the number of usable apps. */
int shelf_apps_scan(void);
int shelf_app_find(const char * id);
uint32_t shelf_color_for_id(const char * id);

/* UI. */
void shelf_ui_init(lv_display_t * disp);
void shelf_ui_open_app_index(int index);
void shelf_ui_switch_app(const char * id);
void shelf_ui_open_wps_overlay(void);
void shelf_settings_open_database(void);
void shelf_settings_open_page(const char * page_key);
void shelf_ui_request_screenshot(void);
void shelf_ui_app_gesture(lv_dir_t dir);
void shelf_ui_set_exit_locked(bool locked);
bool shelf_ui_is_closing(void);
void shelf_ui_raise_home_bar(void);
void shelf_ui_refresh_wallpaper(void);
void shelf_ui_refresh_icons(void);
bool shelf_ui_resolve_app_icon(const shelf_app_t * app, char * out, size_t cap);
void shelf_ui_refresh_app_labels(void);
void shelf_ui_apply_theme(void);
void shelf_ui_apply_language(void);
void shelf_ui_enter_mass_storage(void);
void shelf_ui_reload_apps(void);
void shelf_ui_refresh_widgets(void);
void shelf_ui_toast(const char * text, uint32_t ms);
void shelf_ui_toast_from(const char * app_id, const char * text, uint32_t ms);
void shelf_ui_evict_bg_apps(int keep_max);
int shelf_ui_bg_app_count(void);
bool shelf_ui_is_app_cached(const char * app_id);
bool shelf_ui_force_stop_app(const char * app_id);

/* Logging (stderr is redirected to shelf.log on the device). */
void shelf_log(const char * fmt, ...);

#ifdef HOST_PREVIEW
void shelf_preview_show_page(int page);
void shelf_preview_open_app(const char * id);
void shelf_preview_screenshot(void);
void shelf_preview_mass_storage_overlay(void);
#endif

#endif
