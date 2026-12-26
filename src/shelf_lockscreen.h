#ifndef SHELF_LOCKSCREEN_H
#define SHELF_LOCKSCREEN_H

#include "shelf.h"
#include "shelf_battery.h"

enum {
    SHELF_LS_CLOCK_CENTER_BOLD = 0,
    SHELF_LS_CLOCK_CENTER_LIGHT,
    SHELF_LS_CLOCK_CENTER_STACKED,
    SHELF_LS_CLOCK_BOTTOM_LEFT,
    SHELF_LS_CLOCK_STYLE_COUNT,
};

enum {
    SHELF_LS_MUSIC_COVER = 0,
    SHELF_LS_MUSIC_COVER_WIDE,
    SHELF_LS_MUSIC_GLASS_BAR,
    SHELF_LS_MUSIC_BLUR_COVER,
    SHELF_LS_MUSIC_BLUR_CLEAN,
    SHELF_LS_MUSIC_STYLE_COUNT,
};

void shelf_lockscreen_init(void);
void shelf_lockscreen_update(const shelf_battery_state_t * bst);
void shelf_lockscreen_set_locked(bool locked);
bool shelf_lockscreen_is_locked(void);
void shelf_lockscreen_show(bool show);
void shelf_lockscreen_lock_now(void);

/* Master switch ("开启锁屏") */
bool shelf_lockscreen_master_get(void);
void shelf_lockscreen_master_set(bool on);

/* Auto-lock on sleep ("熄屏时自动锁定") */
bool shelf_lockscreen_enabled_get(void);
void shelf_lockscreen_set_enabled(bool enabled);

/* Clock style (0..SHELF_LS_CLOCK_STYLE_COUNT-1) */
int shelf_lockscreen_clock_style_get(void);
void shelf_lockscreen_clock_style_set(int style);

/* Music card toggle & style */
bool shelf_lockscreen_music_enabled_get(void);
void shelf_lockscreen_music_enabled_set(bool on);
int shelf_lockscreen_music_style_get(void);
void shelf_lockscreen_music_style_set(int style);

void shelf_lockscreen_refresh_wallpaper(void);

#endif
