#include "shelf_clock.h"
#include "shelf.h"
#include "shelf_storage.h"

#include <stdio.h>
#include <string.h>
#include <time.h>

static shelf_alarm_t g_alarms[SHELF_CLOCK_MAX_ALARMS];
static int g_count;
static int g_last_minute_key = -1;

static void alarms_path(char * out, size_t size)
{
    if (!shelf_storage_app_file("clock", "alarms.cfg", out, size))
        out[0] = '\0';
}

static void save_alarms(void)
{
    char path[512], tmp[540];
    alarms_path(path, sizeof(path));
    if (!path[0]) return;
    snprintf(tmp, sizeof(tmp), "%s.tmp", path);
    FILE * f = fopen(tmp, "w");
    if (!f) return;
    for (int i = 0; i < g_count; i++)
        fprintf(f, "%02d:%02d=%d\n", g_alarms[i].hour, g_alarms[i].minute,
                g_alarms[i].enabled ? 1 : 0);
    fflush(f);
    fclose(f);
    rename(tmp, path);
}

void shelf_clock_init(void)
{
    g_count = 0;
    g_last_minute_key = -1;
    char path[512];
    alarms_path(path, sizeof(path));
    if (!path[0]) return;
    FILE * f = fopen(path, "r");
    if (!f) return;
    char line[64];
    while (fgets(line, sizeof(line), f) && g_count < SHELF_CLOCK_MAX_ALARMS) {
        char * nl = strpbrk(line, "\r\n");
        if (nl) *nl = '\0';
        int h = 0, m = 0, en = 0;
        if (sscanf(line, "%d:%d=%d", &h, &m, &en) != 3) continue;
        if (h < 0 || h > 23 || m < 0 || m > 59) continue;
        shelf_alarm_t * a = &g_alarms[g_count++];
        a->hour = h;
        a->minute = m;
        a->enabled = en != 0;
    }
    fclose(f);
}

int shelf_clock_alarm_count(void)
{
    return g_count;
}

const shelf_alarm_t * shelf_clock_alarm_get(int index)
{
    if (index < 0 || index >= g_count) return NULL;
    return &g_alarms[index];
}

bool shelf_clock_alarm_add(int hour, int minute)
{
    if (hour < 0 || hour > 23 || minute < 0 || minute > 59) return false;
    if (g_count >= SHELF_CLOCK_MAX_ALARMS) return false;
    shelf_alarm_t * a = &g_alarms[g_count++];
    a->hour = hour;
    a->minute = minute;
    a->enabled = true;
    save_alarms();
    g_last_minute_key = -1;
    return true;
}

bool shelf_clock_alarm_set_enabled(int index, bool enabled)
{
    if (index < 0 || index >= g_count) return false;
    g_alarms[index].enabled = enabled;
    save_alarms();
    return true;
}

bool shelf_clock_alarm_remove(int index)
{
    if (index < 0 || index >= g_count) return false;
    for (int i = index; i + 1 < g_count; i++) g_alarms[i] = g_alarms[i + 1];
    g_count--;
    save_alarms();
    return true;
}

bool shelf_clock_alarm_due(int * hour, int * minute)
{
    time_t now = time(NULL);
    struct tm tm;
    if (!localtime_r(&now, &tm)) return false;
    if (tm.tm_year + 1900 < 2020) return false;
    int key = (tm.tm_year + 1900) * 1000000 + (tm.tm_mon + 1) * 10000 +
              tm.tm_mday * 100 + tm.tm_hour * 60 + tm.tm_min;
    if (key == g_last_minute_key) return false;
    g_last_minute_key = key;
    for (int i = 0; i < g_count; i++) {
        if (!g_alarms[i].enabled) continue;
        if (g_alarms[i].hour == tm.tm_hour && g_alarms[i].minute == tm.tm_min) {
            if (hour) *hour = tm.tm_hour;
            if (minute) *minute = tm.tm_min;
            return true;
        }
    }
    return false;
}
