#ifndef SHELF_PERSIST_H
#define SHELF_PERSIST_H

#include <stdbool.h>
#include <stdint.h>

/* Extensible Data Persistence Registry.
 * Any built-in or future third-party app can register its persistent cache /
 * storage controls so Settings -> "数据持久化" displays and manages them
 * uniformly under each app's themed circular icon. */

typedef struct {
    const char * id;           /* Stable item identifier, e.g. "bt_lyrics_cache" */
    const char * title;        /* Row title, e.g. "蓝牙 DAC 歌词缓存" */
    const char * toggle_title; /* Master switch label, e.g. "开启歌词缓存" */
    const char * limit_title;  /* Slider label, e.g. "缓存条目数" (optional) */
    const char * limit_unit;   /* Unit suffix, e.g. "首" */
    const char * note;         /* Translucent description shown below controls */
    int limit_min;
    int limit_max;
    int limit_step;
    bool (*get_enabled)(void);
    void (*set_enabled)(bool on);
    int  (*get_limit)(void);
    void (*set_limit)(int val);
    void (*get_stats)(int * out_count, uint64_t * out_bytes);
    void (*clear_cache)(void);
} shelf_persist_item_t;

typedef struct {
    const char * app_id;       /* Matches icon pack file name, e.g. "music" */
    const char * app_name;     /* Display name, e.g. "音乐" */
    const char * icon_fallback;/* Fallback icon name in assets/icons */
    const shelf_persist_item_t * items;
    int item_count;
} shelf_persist_app_t;

void shelf_persist_register_app(const shelf_persist_app_t * app);
void shelf_persist_load_saved(void);
void shelf_persist_prune_uninstalled(void);
int shelf_persist_app_count(void);
const shelf_persist_app_t * shelf_persist_app_get(int index);

/* Dynamic registration helper for Mini-Apps and third-party apps: registers a
 * directory-backed cache item that appears automatically in Settings -> 数据持久化. */
bool shelf_persist_register_dir_cache(const char * app_id,
                                      const char * app_name,
                                      const char * item_id,
                                      const char * title,
                                      const char * dir_path,
                                      int limit_min,
                                      int limit_max,
                                      int default_limit,
                                      const char * unit,
                                      const char * note);

#define SHELF_PERSIST_REGISTER(app_desc) \
    static void __attribute__((constructor)) _shelf_persist_reg_##app_desc(void) \
    { \
        shelf_persist_register_app(&(app_desc)); \
    }

#endif
