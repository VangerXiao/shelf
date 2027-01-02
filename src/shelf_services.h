#ifndef SHELF_SERVICES_H
#define SHELF_SERVICES_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* Unified Stage-C Platform Services & Per-App Policy Hub:
 * 1. Per-app notification permissions (banner notifications & toast popups)
 * 2. Unified system-app detection & clean third-party app uninstallation
 * 3. Third-party declarative Desktop Widgets registry (persisted JSON)
 * 4. Third-party Control Center Quick-Settings Tiles registry (persisted JSON)
 * 5. Launch action handoff (when user taps a third-party widget or CC tile)
 */

#define SHELF_EXT_WIDGET_MAX 16
#define SHELF_EXT_TILE_MAX   8
#define SHELF_FILE_ASSOC_MAX 64

typedef struct {
    bool used;
    char ext[16];          /* lowercase without dot, e.g. "txt" */
    char app_id[33];       /* owning installed app id, e.g. "reader" */
    char label[48];        /* optional short type/app label */
    char icon[256];        /* absolute PNG path, or Material icon name, or "" */
    bool icon_is_file;     /* true when icon points to a readable image file */
    uint32_t accent_color; /* badge accent tint */
    bool from_manifest;    /* true when declared in /apps/<id>/app.json */
} shelf_file_assoc_t;

typedef struct {
    bool used;
    char key[68];       /* "<app_id>:<widget_id>" */
    char app_id[33];
    char widget_id[33];
    char name[64];
    int cols;           /* 2 or 4 */
    int rows;           /* 1 or 2 */
    char title[96];
    char subtitle[128];
    char badge[32];
    char icon[32];      /* Material icon fallback */
    char style[16];     /* "" = default card, "cover" = full-bleed cover + bottom-left text */
    char cover[256];    /* local cached cover image path */
    uint32_t bg_color;
    uint32_t accent_color;
    int progress;       /* -1 = hidden, 0..100 = bar */
    uint32_t rev;
} shelf_ext_widget_t;

typedef struct {
    bool used;
    char key[68];       /* "<app_id>:<tile_id>" */
    char app_id[33];
    char tile_id[33];
    char title[48];
    char state_text[48];
    char icon[32];
    uint32_t accent_color;
    bool active;
    bool open_on_tap;
    char action[64];
    uint32_t rev;
} shelf_ext_tile_t;

/* Callback invoked when a Control Center third-party tile is tapped while its
 * owning app (e.g. a live MiniApp) has registered an active handler. Returns
 * true if the handler consumed the tap. */
typedef bool (*shelf_ext_tile_tap_cb)(const char * app_id, const char * tile_id, bool new_active);

/* Initialize & load persisted permissions, third-party widgets, and CC tiles. */
void shelf_services_init(void);

/* Prune entries belonging to apps that are no longer installed. */
void shelf_services_prune_uninstalled(void);

/* ---------------- Per-App Policy & Uninstall ---------------- */

bool shelf_app_is_system(const char * app_id);
bool shelf_app_uninstall(const char * app_id);

bool shelf_app_perm_banner(const char * app_id);
void shelf_app_set_perm_banner(const char * app_id, bool allow);
bool shelf_app_perm_toast(const char * app_id);
void shelf_app_set_perm_toast(const char * app_id, bool allow);
void shelf_app_perms_remove(const char * app_id);

/* ---------------- Third-Party Desktop Widgets ---------------- */

bool shelf_ext_widget_register(const char * app_id, const char * widget_id,
                               const char * name, int cols, int rows,
                               const char * title, const char * subtitle,
                               const char * badge, const char * icon,
                               uint32_t bg_color, uint32_t accent_color,
                               int progress);
bool shelf_ext_widget_update(const char * app_id, const char * widget_id,
                             const char * title, const char * subtitle,
                             const char * badge, int progress,
                             bool has_bg, uint32_t bg_color,
                             bool has_accent, uint32_t accent_color);
bool shelf_ext_widget_set_style_cover(const char * app_id, const char * widget_id,
                                      const char * style, const char * cover_path);
bool shelf_ext_widget_remove(const char * app_id, const char * widget_id);
void shelf_ext_widget_remove_app(const char * app_id);

int shelf_ext_widget_count(void);
int shelf_ext_widget_count_for_app(const char * app_id);
const shelf_ext_widget_t * shelf_ext_widget_get(int index);
const shelf_ext_widget_t * shelf_ext_widget_find(const char * key);
uint32_t shelf_ext_widget_global_rev(void);

/* ---------------- Third-Party Control Center Tiles ---------------- */

bool shelf_ext_tile_register(const char * app_id, const char * tile_id,
                             const char * title, const char * state_text,
                             const char * icon, bool active,
                             uint32_t accent_color, bool open_on_tap,
                             const char * action);
bool shelf_ext_tile_set_state(const char * app_id, const char * tile_id,
                              bool has_active, bool active,
                              const char * title, const char * state_text,
                              const char * icon);
bool shelf_ext_tile_remove(const char * app_id, const char * tile_id);
void shelf_ext_tile_remove_app(const char * app_id);

int shelf_ext_tile_count(void);
int shelf_ext_tile_count_for_app(const char * app_id);
const shelf_ext_tile_t * shelf_ext_tile_get_slot(int slot); /* 0..SHELF_EXT_TILE_MAX-1 */
uint32_t shelf_ext_tile_global_rev(void);

void shelf_ext_tile_set_live_handler(shelf_ext_tile_tap_cb cb);
bool shelf_ext_tile_trigger(int slot, bool * out_open_app, char * out_app_id, size_t app_cap);

/* ---------------- Third-Party File Associations ---------------- */

void shelf_file_assoc_reload(void);
bool shelf_file_assoc_register(const char * app_id, const char * ext,
                               const char * icon, uint32_t accent_color,
                               const char * label);
bool shelf_file_assoc_unregister(const char * app_id, const char * ext);
void shelf_file_assoc_remove_app(const char * app_id);
const shelf_file_assoc_t * shelf_file_assoc_find(const char * ext_or_name);
int shelf_file_assoc_count(void);
const shelf_file_assoc_t * shelf_file_assoc_get(int index);
uint32_t shelf_file_assoc_global_rev(void);

/* Open a file using its registered third-party handler app (if installed).
 * Sets the open-file handoff path and launches/switches to the owning app. */
bool shelf_file_assoc_open_file(const char * file_path);

/* ---------------- Launch Action & Open-File Handoff ---------------- */

void shelf_services_set_launch_action(const char * app_id, const char * action);
bool shelf_services_take_launch_action(const char * app_id, char * out_action, size_t cap);

void shelf_services_set_open_file(const char * app_id, const char * file_path);
bool shelf_services_take_open_file(const char * app_id, char * out_path, size_t cap);
void shelf_services_set_open_file_live_cb(bool (*cb)(const char * app_id, const char * file_path));

#endif
