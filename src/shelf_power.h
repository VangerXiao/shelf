#ifndef SHELF_POWER_H
#define SHELF_POWER_H

#include <stdbool.h>

/* Backlight, screen on/off and shutdown helpers for the R1 hardware
 * (/sys/class/backlight/backlight_pwm0, fb0 blank). Safe no-ops on host. */
void shelf_power_init(void);
void shelf_power_poll(void);
int shelf_power_brightness_get(void);
void shelf_power_brightness_set(int percent);
bool shelf_power_screen_is_on(void);
void shelf_power_screen_set(bool on);
void shelf_power_screen_toggle(void);
void shelf_power_shutdown(void);

#endif
