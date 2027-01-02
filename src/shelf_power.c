#include "shelf_power.h"
#include "shelf.h"
#include "shelf_crash.h"

#include <dirent.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/reboot.h>
#include <time.h>
#include <unistd.h>

#define BACKLIGHT_DIR "/sys/class/backlight"
#define FB_BLANK_PATH "/sys/class/graphics/fb0/blank"
#define POWER_MIN_PERCENT 5
#define DEFAULT_TIMEOUT_SEC 30
#define MIN_TIMEOUT_SEC 5
#define MAX_TIMEOUT_SEC 120
#define FADE_MS 320
#define PREDIM_MS 250
#define PREDIM_HOLD_MS 2000
/* Smooth wake starts only after the first post-wake frame has reached the
 * framebuffer and the panel has had a moment to unblank.  Without this the
 * 320 ms ramp can finish while the old/black frame or a slow unlock redraw is
 * still on screen, so the content pops in at full brightness. */
#define WAKE_SETTLE_MS 80
#define WAKE_FALLBACK_MS 700

static char g_bl_path[320];
static int g_bl_max;
static bool g_have_backlight;
static int g_brightness = 62;
static bool g_screen_on = true;
static bool g_keep_on;
static bool g_auto_sleep_inhibit;
static bool g_tap_wake = true;
static int g_timeout_sec = DEFAULT_TIMEOUT_SEC;
static bool g_smooth_off = true;
static bool g_two_stage = true;
static bool g_smooth_on = true;
static bool g_predim;
static bool g_fade_active;
static int g_fade_from;
static int g_fade_to;
static uint64_t g_fade_start;
static uint64_t g_fade_duration;
static uint64_t g_last_activity;
static uint64_t g_predim_since;
static bool g_auto_off_requested;
static bool g_dirty;
static uint64_t g_dirty_since;
static int g_current_raw;
static bool g_wake_pending;
static bool g_wake_frame_seen;
static uint64_t g_wake_pending_since;

static uint64_t now_ms(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint64_t) ts.tv_sec * 1000ull + (uint64_t) ts.tv_nsec / 1000000ll;
}

static int read_int_path(const char * path)
{
    FILE * f = fopen(path, "r");
    if (!f) return -1;
    int v = -1;
    if (fscanf(f, "%d", &v) != 1) v = -1;
    fclose(f);
    return v;
}

static void write_fb_blank(bool blank)
{
    FILE * f = fopen(FB_BLANK_PATH, "w");
    if (!f) return;
    /* On the R1, fb0 blank level 4 also powers down the touch panel.  Level 1
     * blanks the display while keeping touch alive for double-tap wake. */
    int level = 0;
    if (blank) level = g_tap_wake ? 1 : 4;
    fprintf(f, "%d\n", level);
    fclose(f);
}

static void write_backlight_raw(int raw)
{
    if (raw < 0) raw = 0;
    if (g_bl_max > 0 && raw > g_bl_max) raw = g_bl_max;
    g_current_raw = raw;
    if (!g_have_backlight || !g_bl_path[0]) return;
    FILE * f = fopen(g_bl_path, "w");
    if (!f) return;
    fprintf(f, "%d\n", raw);
    fclose(f);
}

static int percent_to_raw(int pct)
{
    if (pct < POWER_MIN_PERCENT) pct = POWER_MIN_PERCENT;
    if (pct > 100) pct = 100;
    if (g_bl_max <= 0) return 0;
    int raw = (g_bl_max * pct + 50) / 100;
    if (raw < 1) raw = 1;
    if (raw > g_bl_max) raw = g_bl_max;
    return raw;
}

static int normal_raw(void)
{
    return percent_to_raw(g_brightness);
}

static int predim_raw(void)
{
    int pct = g_brightness / 5;
    if (pct < POWER_MIN_PERCENT) pct = POWER_MIN_PERCENT;
    return percent_to_raw(pct);
}

static void mark_dirty(void)
{
    g_dirty = true;
    g_dirty_since = now_ms();
}

static void probe_backlight(void)
{
    g_have_backlight = false;
    g_bl_path[0] = '\0';
    g_bl_max = 0;
    DIR * d = opendir(BACKLIGHT_DIR);
    if (!d) return;
    struct dirent * ent;
    while ((ent = readdir(d)) != NULL) {
        if (ent->d_name[0] == '.') continue;
        char maxp[320], brp[320];
        snprintf(maxp, sizeof(maxp), "%s/%s/max_brightness", BACKLIGHT_DIR, ent->d_name);
        snprintf(brp, sizeof(brp), "%s/%s/brightness", BACKLIGHT_DIR, ent->d_name);
        int maxv = read_int_path(maxp);
        if (maxv <= 0) continue;
        g_bl_max = maxv;
        snprintf(g_bl_path, sizeof(g_bl_path), "%s", brp);
        g_have_backlight = true;
        int raw = read_int_path(brp);
        if (raw >= 0) {
            g_brightness = (raw * 100 + maxv / 2) / maxv;
            if (g_brightness < POWER_MIN_PERCENT) g_brightness = POWER_MIN_PERCENT;
            if (g_brightness > 100) g_brightness = 100;
        }
        break;
    }
    closedir(d);
}

static void load_brightness_cfg(void)
{
    char path[512];
    shelf_path(path, sizeof(path), "/display.cfg");
    FILE * f = fopen(path, "r");
    if (!f) return;
    char line[128];
    while (fgets(line, sizeof(line), f)) {
        char * nl = strpbrk(line, "\r\n");
        if (nl) *nl = '\0';
        if (strncmp(line, "brightness=", 11) == 0) g_brightness = atoi(line + 11);
        else if (strncmp(line, "keep_on=", 8) == 0) g_keep_on = atoi(line + 8) != 0;
        else if (strncmp(line, "timeout_sec=", 12) == 0) g_timeout_sec = atoi(line + 12);
        else if (strncmp(line, "smooth_off=", 11) == 0) g_smooth_off = atoi(line + 11) != 0;
        else if (strncmp(line, "two_stage=", 10) == 0) g_two_stage = atoi(line + 10) != 0;
        else if (strncmp(line, "smooth_on=", 10) == 0) g_smooth_on = atoi(line + 10) != 0;
    }
    fclose(f);

    if (g_brightness < POWER_MIN_PERCENT) g_brightness = POWER_MIN_PERCENT;
    if (g_brightness > 100) g_brightness = 100;
    if (g_timeout_sec < MIN_TIMEOUT_SEC) g_timeout_sec = MIN_TIMEOUT_SEC;
    if (g_timeout_sec > MAX_TIMEOUT_SEC) g_timeout_sec = MAX_TIMEOUT_SEC;
}

static void save_brightness_cfg(void)
{
    char path[512], tmp[540];
    shelf_path(path, sizeof(path), "/display.cfg");
    snprintf(tmp, sizeof(tmp), "%s.tmp", path);
    FILE * f = fopen(tmp, "w");
    if (!f) return;
    fprintf(f, "# shelf display\nbrightness=%d\nkeep_on=%d\ntimeout_sec=%d\n"
               "smooth_off=%d\ntwo_stage=%d\nsmooth_on=%d\n",
            g_brightness, g_keep_on ? 1 : 0, g_timeout_sec,
            g_smooth_off ? 1 : 0, g_two_stage ? 1 : 0, g_smooth_on ? 1 : 0);
    fflush(f);
    fclose(f);
    rename(tmp, path);
    g_dirty = false;
}

static void start_fade(int target, uint64_t duration)
{
    g_fade_from = g_current_raw;
    g_fade_to = target;
    g_fade_start = now_ms();
    g_fade_duration = duration;
    g_fade_active = duration > 0 && g_fade_from != g_fade_to;
    if (!g_fade_active) {
        write_backlight_raw(target);
        if (target == 0 && !g_screen_on) write_fb_blank(true);
    }
}

static void fade_tick(uint64_t now)
{
    if (!g_fade_active) return;
    if (now - g_fade_start >= g_fade_duration) {
        int target = g_fade_to;
        g_fade_active = false;
        write_backlight_raw(target);
        if (target == 0 && !g_screen_on) write_fb_blank(true);
        return;
    }
    int64_t span = (int64_t) g_fade_to - (int64_t) g_fade_from;
    int64_t elapsed = (int64_t) (now - g_fade_start);
    int raw = g_fade_from + (int) (span * elapsed / (int64_t) g_fade_duration);
    write_backlight_raw(raw);
}

static void cancel_predim(void)
{
    if (!g_predim) return;
    g_predim = false;
    start_fade(normal_raw(), 220);
}

void shelf_power_init(void)
{
    probe_backlight();
    load_brightness_cfg();
    g_screen_on = true;
    g_predim = false;
    g_fade_active = false;
    g_auto_off_requested = false;
    g_auto_sleep_inhibit = false;
    g_wake_pending = false;
    g_wake_frame_seen = false;
    g_last_activity = now_ms();
    write_fb_blank(false);
    write_backlight_raw(normal_raw());
}

void shelf_power_poll(void)
{
    uint64_t now = now_ms();
    if (g_wake_pending) {
        uint64_t waited = now - g_wake_pending_since;
        if ((g_wake_frame_seen && waited >= WAKE_SETTLE_MS) || waited >= WAKE_FALLBACK_MS) {
            bool had_frame = g_wake_frame_seen;
            g_wake_pending = false;
            g_wake_frame_seen = false;
            shelf_log("power: smooth wake start after %llums (frame=%d)",
                      (unsigned long long) waited, had_frame ? 1 : 0);
            start_fade(normal_raw(), FADE_MS);
        }
    }
    fade_tick(now);

    if (g_screen_on && !g_keep_on && !g_auto_sleep_inhibit && !g_predim && !g_fade_active &&
        !g_auto_off_requested && g_timeout_sec > 0 &&
        now - g_last_activity >= (uint64_t) g_timeout_sec * 1000ull) {
        if (g_smooth_off && g_two_stage) {
            g_predim = true;
            g_predim_since = now;
            start_fade(predim_raw(), PREDIM_MS);
        } else {
            g_auto_off_requested = true;
        }
    }
    if (g_predim && !g_auto_off_requested && now - g_predim_since >= PREDIM_HOLD_MS) {
        /* Keep g_predim = true until shelf_power_screen_set(false) actually
         * blanks the screen, so any tap arriving before screen-off completes
         * always restores normal brightness instead of getting stuck dim. */
        g_auto_off_requested = true;
    }
    if (g_dirty && now - g_dirty_since >= 800) save_brightness_cfg();
}

void shelf_power_activity(void)
{
    g_last_activity = now_ms();
    g_auto_off_requested = false;
    if (g_screen_on && !g_wake_pending) {
        int want = normal_raw();
        if (g_predim ||
            (g_fade_active && g_fade_to < want) ||
            (!g_fade_active && g_current_raw < want)) {
            g_predim = false;
            start_fade(want, 220);
        }
    }
}

bool shelf_power_take_screen_off_request(void)
{
    if (!g_auto_off_requested) return false;
    g_auto_off_requested = false;
    return true;
}

int shelf_power_brightness_get(void)
{
    return g_brightness;
}

void shelf_power_brightness_set(int percent)
{
    if (percent < POWER_MIN_PERCENT) percent = POWER_MIN_PERCENT;
    if (percent > 100) percent = 100;
    g_brightness = percent;
    mark_dirty();
    if (!g_screen_on) return;
    if (g_wake_pending) {
        /* The fade will start from 0 once the first frame is presented. */
        return;
    }
    if (g_predim) {
        start_fade(predim_raw(), PREDIM_MS);
    } else if (g_fade_active) {
        g_fade_to = normal_raw();
    } else {
        write_backlight_raw(normal_raw());
    }
}

bool shelf_power_keep_on_get(void)
{
    return g_keep_on;
}

void shelf_power_keep_on_set(bool on)
{
    g_keep_on = on;
    if (on) {
        g_auto_off_requested = false;
        cancel_predim();
    }
    mark_dirty();
}

void shelf_power_set_auto_sleep_inhibit(bool inhibit)
{
    if (g_auto_sleep_inhibit == inhibit) return;
    g_auto_sleep_inhibit = inhibit;
    if (inhibit) {
        g_auto_off_requested = false;
        cancel_predim();
    } else {
        g_last_activity = now_ms();
    }
    shelf_log("power: auto sleep inhibit %s", inhibit ? "on" : "off");
}

bool shelf_power_auto_sleep_inhibit_get(void)
{
    return g_auto_sleep_inhibit;
}

void shelf_power_set_tap_wake(bool on)
{
    if (g_tap_wake == on) return;
    g_tap_wake = on;
    if (!g_screen_on && !g_fade_active && !g_wake_pending) {
        write_fb_blank(true);
    }
    shelf_log("power: tap wake %s", on ? "on" : "off");
}

bool shelf_power_tap_wake_get(void)
{
    return g_tap_wake;
}

int shelf_power_timeout_get(void)
{
    return g_timeout_sec;
}

void shelf_power_timeout_set(int seconds)
{
    if (seconds < MIN_TIMEOUT_SEC) seconds = MIN_TIMEOUT_SEC;
    if (seconds > MAX_TIMEOUT_SEC) seconds = MAX_TIMEOUT_SEC;
    g_timeout_sec = seconds;
    g_last_activity = now_ms();
    mark_dirty();
}

bool shelf_power_smooth_off_get(void)
{
    return g_smooth_off;
}

void shelf_power_smooth_off_set(bool on)
{
    g_smooth_off = on;
    if (!on) {
        cancel_predim();
        if (!g_screen_on && g_fade_active) {
            g_fade_active = false;
            write_backlight_raw(0);
            write_fb_blank(true);
        }
    }
    mark_dirty();
}

bool shelf_power_two_stage_get(void)
{
    return g_two_stage;
}

void shelf_power_two_stage_set(bool on)
{
    g_two_stage = on;
    if (!on) cancel_predim();
    mark_dirty();
}

bool shelf_power_smooth_on_get(void)
{
    return g_smooth_on;
}

void shelf_power_smooth_on_set(bool on)
{
    g_smooth_on = on;
    if (!on) {
        if (g_wake_pending) {
            g_wake_pending = false;
            g_wake_frame_seen = false;
            write_backlight_raw(normal_raw());
        } else if (g_screen_on && g_fade_active) {
            g_fade_active = false;
            write_backlight_raw(normal_raw());
        }
    }
    mark_dirty();
}

bool shelf_power_frame_flushed(bool presented)
{
    if (!g_screen_on || !g_wake_pending || g_wake_frame_seen) return false;
    if (!presented) return true;
    g_wake_frame_seen = true;
    return false;
}

bool shelf_power_is_fading_off(void)
{
    return !g_screen_on && g_fade_active;
}

bool shelf_power_screen_is_blanked(void)
{
    return !g_screen_on && !g_fade_active && !g_wake_pending;
}

bool shelf_power_screen_is_on(void)
{
    return g_screen_on;
}

void shelf_power_screen_set(bool on)
{
    if (on) {
        if (g_screen_on) {
            cancel_predim();
            return;
        }
        bool was_fading_off = g_fade_active;
        uint64_t now = now_ms();
        g_screen_on = true;
        g_predim = false;
        g_auto_off_requested = false;
        g_last_activity = now;
        g_fade_active = false;
        g_wake_frame_seen = false;
        shelf_crash_update_session("screen=on");
        if (was_fading_off) {
            /* Interrupted mid-fade before fb0 blanked: smoothly ramp straight
             * back up from current brightness without flashing dark. */
            g_wake_pending = false;
            start_fade(normal_raw(), 220);
        } else if (g_smooth_on) {
            /* Keep the panel dark before unblanking; the fade starts after the
             * first post-wake frame is flushed (see shelf_power_poll). */
            write_backlight_raw(0);
            write_fb_blank(false);
            g_wake_pending = true;
            g_wake_pending_since = now;
            shelf_log("power: smooth wake pending (frame wait)");
        } else {
            g_wake_pending = false;
            write_backlight_raw(normal_raw());
            write_fb_blank(false);
        }
        return;
    }

    if (!g_screen_on) return;
    g_screen_on = false;
    g_predim = false;
    g_auto_off_requested = false;
    g_wake_pending = false;
    g_wake_frame_seen = false;
    shelf_crash_update_session("screen=off");
    if (g_smooth_off) {
        start_fade(0, FADE_MS);
    } else {
        g_fade_active = false;
        write_backlight_raw(0);
        write_fb_blank(true);
    }
}

void shelf_power_screen_toggle(void)
{
    shelf_power_screen_set(!g_screen_on);
}

void shelf_power_shutdown(void)
{
    shelf_log("power: shutdown requested");
    shelf_crash_mark_clean_exit();
    g_fade_active = false;
    write_backlight_raw(0);
    save_brightness_cfg();
    sync();
#ifndef HOST_PREVIEW
    reboot(RB_POWER_OFF);
#endif
}

void shelf_power_reboot(void)
{
    shelf_log("power: reboot requested");
    shelf_crash_mark_clean_exit();
    g_fade_active = false;
    write_backlight_raw(0);
    save_brightness_cfg();
    sync();
#ifndef HOST_PREVIEW
    reboot(RB_AUTOBOOT);
#endif
}
