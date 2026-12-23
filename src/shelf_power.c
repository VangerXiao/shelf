#include "shelf_power.h"
#include "shelf.h"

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

static char g_bl_path[320];
static int g_bl_max;
static bool g_have_backlight;
static int g_brightness = 62;
static bool g_screen_on = true;
static bool g_brightness_dirty;
static uint64_t g_dirty_since;

static uint64_t now_ms(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint64_t) ts.tv_sec * 1000ull + (uint64_t) ts.tv_nsec / 1000000ull;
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
    fprintf(f, "%d\n", blank ? 4 : 0);
    fclose(f);
}

static void write_backlight_raw(int raw)
{
    if (!g_have_backlight || !g_bl_path[0]) return;
    FILE * f = fopen(g_bl_path, "w");
    if (!f) return;
    fprintf(f, "%d\n", raw < 0 ? 0 : raw);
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
        if (strncmp(line, "brightness=", 11) == 0) {
            int v = atoi(line + 11);
            if (v < POWER_MIN_PERCENT) v = POWER_MIN_PERCENT;
            if (v > 100) v = 100;
            g_brightness = v;
        }
    }
    fclose(f);
}

static void save_brightness_cfg(void)
{
    char path[512], tmp[540];
    shelf_path(path, sizeof(path), "/display.cfg");
    snprintf(tmp, sizeof(tmp), "%s.tmp", path);
    FILE * f = fopen(tmp, "w");
    if (!f) return;
    fprintf(f, "# shelf display\nbrightness=%d\n", g_brightness);
    fflush(f);
    fclose(f);
    rename(tmp, path);
    g_brightness_dirty = false;
}

void shelf_power_init(void)
{
    probe_backlight();
    load_brightness_cfg();
    g_screen_on = true;
    g_brightness_dirty = false;
    if (g_have_backlight && g_screen_on)
        write_backlight_raw(percent_to_raw(g_brightness));
    write_fb_blank(false);
}

void shelf_power_poll(void)
{
    if (g_brightness_dirty && now_ms() - g_dirty_since >= 800) {
        save_brightness_cfg();
    }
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
    if (g_screen_on) {
        write_backlight_raw(percent_to_raw(g_brightness));
        if (g_have_backlight) {
            g_brightness_dirty = true;
            g_dirty_since = now_ms();
        }
    }
}

bool shelf_power_screen_is_on(void)
{
    return g_screen_on;
}

void shelf_power_screen_set(bool on)
{
    if (on == g_screen_on) return;
    g_screen_on = on;
    if (on) {
        write_fb_blank(false);
        write_backlight_raw(percent_to_raw(g_brightness));
    } else {
        write_backlight_raw(0);
        write_fb_blank(true);
        if (g_have_backlight) {
            g_brightness_dirty = true;
            g_dirty_since = now_ms();
        }
    }
}

void shelf_power_screen_toggle(void)
{
    shelf_power_screen_set(!g_screen_on);
}

void shelf_power_shutdown(void)
{
    shelf_log("power: shutdown requested");
    if (g_have_backlight) write_backlight_raw(0);
    save_brightness_cfg();
    sync();
#ifndef HOST_PREVIEW
    reboot(RB_POWER_OFF);
#endif
}
