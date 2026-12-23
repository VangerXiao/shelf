#include "shelf_battery.h"
#include "shelf.h"

#include <ctype.h>
#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <time.h>

#define DEFAULT_POWER_SUPPLY_DIR "/sys/class/power_supply"
#define BATTERY_REFRESH_MS 1500

static char g_sysfs_dir[320] = DEFAULT_POWER_SUPPLY_DIR;
static shelf_battery_state_t g_state;
static uint64_t g_last_poll;
static bool g_have_last;
static bool g_last_ext;
static bool g_last_charging;
static bool g_last_full;

static uint64_t now_ms(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint64_t) ts.tv_sec * 1000ull + (uint64_t) ts.tv_nsec / 1000000ull;
}

static bool read_attr(const char * dev, const char * attr, char * out, size_t size)
{
    char path[512];
    if (snprintf(path, sizeof(path), "%s/%s/%s", g_sysfs_dir, dev, attr) >=
        (int) sizeof(path))
        return false;
    FILE * f = fopen(path, "r");
    if (!f) return false;
    bool ok = fgets(out, (int) size, f) != NULL;
    fclose(f);
    if (!ok) return false;
    size_t n = strlen(out);
    while (n > 0 && (out[n - 1] == '\n' || out[n - 1] == '\r' || out[n - 1] == ' '))
        out[--n] = '\0';
    return out[0] != '\0';
}

static bool supply_online(const char * dev, const char * type)
{
    if (strcasecmp(type, "Battery") == 0) return false;
    char online[16];
    if (read_attr(dev, "online", online, sizeof(online)))
        return atoi(online) != 0;
    char present[16];
    if (strcasecmp(type, "Mains") == 0 || strcasecmp(type, "USB") == 0) {
        if (read_attr(dev, "present", present, sizeof(present)))
            return atoi(present) != 0;
    }
    return false;
}

static void read_battery(shelf_battery_state_t * out)
{
    memset(out, 0, sizeof(*out));
    out->percent = -1;
    DIR * d = opendir(g_sysfs_dir);
    if (!d) return;
    char best[256] = "";
    struct dirent * ent;
    while ((ent = readdir(d)) != NULL) {
        if (ent->d_name[0] == '.') continue;
        char type[32];
        if (!read_attr(ent->d_name, "type", type, sizeof(type))) continue;
        if (strcasecmp(type, "Battery") == 0) {
            if (!best[0] || strcasecmp(ent->d_name, "battery") == 0)
                snprintf(best, sizeof(best), "%s", ent->d_name);
            if (strcasecmp(ent->d_name, "battery") == 0) break;
        } else if (supply_online(ent->d_name, type)) {
            out->external_power = true;
        }
    }
    closedir(d);
    if (!best[0]) return;
    out->present = true;
    char buf[32];
    if (read_attr(best, "capacity", buf, sizeof(buf))) {
        int v = atoi(buf);
        if (v < 0) v = 0;
        if (v > 100) v = 100;
        out->percent = v;
    }
    if (read_attr(best, "status", out->status, sizeof(out->status))) {
        if (strcasecmp(out->status, "Charging") == 0) out->charging = true;
        else if (strcasecmp(out->status, "Full") == 0) out->full = true;
    }
    if (out->charging || out->full) out->external_power = true;
    if (!out->external_power) {
        if (read_attr(best, "online", buf, sizeof(buf)) && atoi(buf) != 0)
            out->external_power = true;
    }
}

void shelf_battery_init(void)
{
    const char * env = getenv("SHELF_POWER_SUPPLY_DIR");
    if (env && env[0]) snprintf(g_sysfs_dir, sizeof(g_sysfs_dir), "%s", env);
    else snprintf(g_sysfs_dir, sizeof(g_sysfs_dir), "%s", DEFAULT_POWER_SUPPLY_DIR);
    g_have_last = false;
    g_last_poll = 0;
    shelf_battery_state_t st;
    read_battery(&st);
    g_state = st;
    g_have_last = true;
    g_last_ext = st.external_power;
    g_last_charging = st.charging;
    g_last_full = st.full;
    g_last_poll = now_ms();
}

void shelf_battery_refresh_now(void)
{
    g_last_poll = 0;
}

void shelf_battery_set_sysfs_dir(const char * dir)
{
    if (dir && dir[0]) snprintf(g_sysfs_dir, sizeof(g_sysfs_dir), "%s", dir);
    else snprintf(g_sysfs_dir, sizeof(g_sysfs_dir), "%s", DEFAULT_POWER_SUPPLY_DIR);
    g_have_last = false;
}

bool shelf_battery_poll(shelf_battery_state_t * out, shelf_battery_event_t * event)
{
    if (event) *event = SHELF_BATTERY_EVENT_NONE;
    uint64_t now = now_ms();
    if (g_last_poll && now - g_last_poll < BATTERY_REFRESH_MS) {
        if (out) *out = g_state;
        return false;
    }
    g_last_poll = now;
    shelf_battery_state_t st;
    read_battery(&st);
    bool changed = !g_have_last ||
                   st.present != g_state.present ||
                   st.percent != g_state.percent ||
                   st.charging != g_state.charging ||
                   st.full != g_state.full ||
                   st.external_power != g_state.external_power ||
                   strcmp(st.status, g_state.status) != 0;
    if (event) {
        if (st.external_power && !g_last_ext) {
            *event = st.full ? SHELF_BATTERY_EVENT_FULL : SHELF_BATTERY_EVENT_PLUGGED;
        } else if (!st.external_power && g_last_ext) {
            *event = SHELF_BATTERY_EVENT_UNPLUGGED;
        } else if (st.external_power && st.full && !g_last_full) {
            *event = SHELF_BATTERY_EVENT_FULL;
        }
    }
    g_last_ext = st.external_power;
    g_last_charging = st.charging;
    g_last_full = st.full;
    g_have_last = true;
    g_state = st;
    if (out) *out = st;
    return changed;
}
