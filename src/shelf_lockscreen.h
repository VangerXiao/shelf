#ifndef SHELF_LOCKSCREEN_H
#define SHELF_LOCKSCREEN_H

#include "shelf.h"
#include "shelf_battery.h"

void shelf_lockscreen_init(void);
void shelf_lockscreen_update(const shelf_battery_state_t * bst);
void shelf_lockscreen_set_locked(bool locked);
bool shelf_lockscreen_is_locked(void);
void shelf_lockscreen_show(bool show);
void shelf_lockscreen_lock_now(void);
bool shelf_lockscreen_enabled_get(void);
void shelf_lockscreen_set_enabled(bool enabled);
void shelf_lockscreen_refresh_wallpaper(void);

#endif
