#ifndef SHELF_POWER_H
#define SHELF_POWER_H

#include <stdbool.h>

/* Backlight, screen on/off and shutdown helpers for the R1 hardware
 * (/sys/class/backlight/backlight_pwm0, fb0 blank). Safe no-ops on host. */
void shelf_power_init(void);
void shelf_power_poll(void);
void shelf_power_activity(void);
bool shelf_power_take_screen_off_request(void);

int shelf_power_brightness_get(void);
void shelf_power_brightness_set(int percent);

bool shelf_power_keep_on_get(void);
void shelf_power_keep_on_set(bool on);

/* Runtime auto-sleep inhibit (e.g. lyrics view). Unlike keep_on this is a
 * temporary holder: it suppresses automatic screen-off/predim only, while a
 * manual power-key screen off still works normally. */
void shelf_power_set_auto_sleep_inhibit(bool inhibit);
bool shelf_power_auto_sleep_inhibit_get(void);

/* Double-tap wake support: keep the touch panel powered while the display is
 * dark (framebuffer blank level 1 instead of 4) so Shelf can detect taps. */
void shelf_power_set_tap_wake(bool on);
bool shelf_power_tap_wake_get(void);
int shelf_power_timeout_get(void);
void shelf_power_timeout_set(int seconds);

bool shelf_power_smooth_off_get(void);
void shelf_power_smooth_off_set(bool on);
bool shelf_power_two_stage_get(void);
void shelf_power_two_stage_set(bool on);
bool shelf_power_smooth_on_get(void);
void shelf_power_smooth_on_set(bool on);

bool shelf_power_screen_is_on(void);
/* True while screen-off is smoothly fading backlight down to 0. */
bool shelf_power_is_fading_off(void);
/* True once the screen is fully off (fade finished, fb blanked) so the caller
 * can pause display refresh while the panel is dark. */
bool shelf_power_screen_is_blanked(void);
void shelf_power_screen_set(bool on);
void shelf_power_screen_toggle(void);
void shelf_power_shutdown(void);
void shelf_power_reboot(void);

/* Called from the display FLUSH_FINISH event.  Smooth wake waits for the first
 * post-wake frame that was actually presented (plus a short panel settle)
 * before ramping the backlight.  Returns true when the frame was not
 * presented and the caller should invalidate/retry. */
bool shelf_power_frame_flushed(bool presented);

#endif
