#ifndef SHELF_BATTERY_H
#define SHELF_BATTERY_H

#include <stdbool.h>

typedef struct {
    bool present;
    int percent;          /* 0..100, -1 when unknown */
    bool charging;
    bool full;
    bool external_power;
    char status[24];
} shelf_battery_state_t;

typedef enum {
    SHELF_BATTERY_EVENT_NONE = 0,
    SHELF_BATTERY_EVENT_PLUGGED,
    SHELF_BATTERY_EVENT_UNPLUGGED,
    SHELF_BATTERY_EVENT_FULL,
} shelf_battery_event_t;

void shelf_battery_init(void);
/* Refreshes (throttled to ~1.5s unless force) and returns true when the
 * snapshot or power edge changed. `event` receives plug/unplug/full edges. */
bool shelf_battery_poll(shelf_battery_state_t * out, shelf_battery_event_t * event);
void shelf_battery_refresh_now(void);
/* Host/test helper: override the sysfs root (empty disables override). */
void shelf_battery_set_sysfs_dir(const char * dir);

#endif
