#include "shelf_timezone.h"
#include "shelf.h"

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#define REGION_CFG "/region.cfg"
#define REGION_ZONEINFO_DIR "/usr/share/zoneinfo/"
#define REGION_LOCALTIME "/usr/data/localtime"
#define REGION_TIMEZONE "/usr/data/timezone"

static const shelf_region_t g_regions[] = {
    { "CN",   "中国大陆",          "Asia/Shanghai",       "UTC+8" },
    { "HK",   "中国香港",          "Asia/Hong_Kong",      "UTC+8" },
    { "MO",   "中国澳门",          "Asia/Macau",          "UTC+8" },
    { "TW",   "中国台北",          "Asia/Taipei",         "UTC+8" },
    { "JP",   "日本",              "Asia/Tokyo",          "UTC+9" },
    { "KR",   "韩国",              "Asia/Seoul",          "UTC+9" },
    { "SG",   "新加坡",            "Asia/Singapore",      "UTC+8" },
    { "IN",   "印度",              "Asia/Kolkata",        "UTC+5:30" },
    { "GB",   "英国",              "Europe/London",       "UTC+0 / 夏令时 +1" },
    { "FR",   "法国",              "Europe/Paris",        "UTC+1 / 夏令时 +2" },
    { "DE",   "德国",              "Europe/Berlin",       "UTC+1 / 夏令时 +2" },
    { "RU",   "俄罗斯（莫斯科）",  "Europe/Moscow",       "UTC+3" },
    { "US-E", "美国东部",          "America/New_York",    "UTC-5 / 夏令时 -4" },
    { "US-W", "美国西部",          "America/Los_Angeles", "UTC-8 / 夏令时 -7" },
    { "AU",   "澳大利亚（悉尼）",  "Australia/Sydney",    "UTC+10 / 夏令时 +11" },
    { "UTC",  "协调世界时 (UTC)",  "Etc/UTC",             "UTC+0" },
};

static int g_current = -1;

static int find_zone(const char * zone)
{
    if (!zone || !zone[0]) return -1;
    while (*zone == ' ' || *zone == '\t') zone++;
    for (int i = 0; i < (int) (sizeof(g_regions) / sizeof(g_regions[0])); i++) {
        if (strcmp(g_regions[i].zone, zone) == 0) return i;
    }
    return -1;
}

static int find_id(const char * id)
{
    if (!id || !id[0]) return -1;
    for (int i = 0; i < (int) (sizeof(g_regions) / sizeof(g_regions[0])); i++) {
        if (strcmp(g_regions[i].id, id) == 0) return i;
    }
    return -1;
}

static void trim_line(char * s)
{
    if (!s) return;
    size_t n = strlen(s);
    while (n > 0 && (s[n - 1] == '\n' || s[n - 1] == '\r' ||
                     s[n - 1] == ' ' || s[n - 1] == '\t')) s[--n] = '\0';
    size_t start = 0;
    while (s[start] == ' ' || s[start] == '\t') start++;
    if (start) memmove(s, s + start, strlen(s + start) + 1);
}

#ifndef HOST_PREVIEW
static bool copy_file(const char * src, const char * dst)
{
    FILE * in = fopen(src, "rb");
    if (!in) {
        shelf_log("timezone: cannot open %s: %s", src, strerror(errno));
        return false;
    }
    char tmp[640];
    snprintf(tmp, sizeof(tmp), "%s.tmp", dst);
    FILE * out = fopen(tmp, "wb");
    if (!out) {
        shelf_log("timezone: cannot write %s: %s", tmp, strerror(errno));
        fclose(in);
        return false;
    }
    char buf[1024];
    size_t n;
    bool ok = true;
    while ((n = fread(buf, 1, sizeof(buf), in)) > 0) {
        if (fwrite(buf, 1, n, out) != n) {
            ok = false;
            break;
        }
    }
    if (ferror(in)) ok = false;
    fflush(out);
    int fd = fileno(out);
    if (fd >= 0) fsync(fd);
    if (fclose(out) != 0) ok = false;
    fclose(in);
    if (!ok) {
        remove(tmp);
        return false;
    }
    remove(dst);
    if (rename(tmp, dst) != 0) {
        shelf_log("timezone: rename %s -> %s failed: %s", tmp, dst, strerror(errno));
        remove(tmp);
        return false;
    }
    return true;
}

static void write_text(const char * path, const char * text)
{
    FILE * f = fopen(path, "w");
    if (!f) return;
    fputs(text, f);
    fflush(f);
    int fd = fileno(f);
    if (fd >= 0) fsync(fd);
    fclose(f);
}

static bool apply_system_zone(const char * zone)
{
    char src[512];
    snprintf(src, sizeof(src), "%s%s", REGION_ZONEINFO_DIR, zone);
    if (access(src, R_OK) != 0) {
        shelf_log("timezone: missing zoneinfo %s", src);
        return false;
    }
    if (!copy_file(src, REGION_LOCALTIME)) return false;
    write_text(REGION_TIMEZONE, zone);
    /* /etc/timezone is on the rootfs and usually read-only; update it when
     * possible for tools that inspect it, but /etc/localtime -> /usr/data/
     * localtime above is what libc actually uses. */
    FILE * f = fopen("/etc/timezone", "w");
    if (f) {
        fprintf(f, "%s\n", zone);
        fclose(f);
    }
    return true;
}
#endif

static void save_region_cfg(int index)
{
    char path[512];
    shelf_path(path, sizeof(path), REGION_CFG);
    FILE * f = fopen(path, "w");
    if (!f) return;
    fprintf(f, "# shelf region\nregion=%s\nzone=%s\n",
            g_regions[index].id, g_regions[index].zone);
    fflush(f);
    int fd = fileno(f);
    if (fd >= 0) fsync(fd);
    fclose(f);
}

static int load_region_cfg(void)
{
    char path[512], line[128];
    shelf_path(path, sizeof(path), REGION_CFG);
    FILE * f = fopen(path, "r");
    if (!f) return -1;
    int by_id = -1, by_zone = -1;
    while (fgets(line, sizeof(line), f)) {
        trim_line(line);
        if (strncmp(line, "region=", 7) == 0) by_id = find_id(line + 7);
        else if (strncmp(line, "zone=", 5) == 0) by_zone = find_zone(line + 5);
    }
    fclose(f);
    if (by_id >= 0) return by_id;
    return by_zone;
}

#ifndef HOST_PREVIEW
static int load_current_system_zone(void)
{
    char line[128] = "";
    FILE * f = fopen(REGION_TIMEZONE, "r");
    if (!f) f = fopen("/etc/timezone", "r");
    if (f) {
        if (!fgets(line, sizeof(line), f)) line[0] = '\0';
        fclose(f);
    }
    trim_line(line);
    int idx = find_zone(line);
    if (idx < 0) idx = find_zone("Etc/UTC");
    return idx;
}
#endif

void shelf_timezone_init(void)
{
#ifndef HOST_PREVIEW
    int idx = load_region_cfg();
    if (idx < 0) idx = load_current_system_zone();
    if (idx < 0) idx = find_zone("Etc/UTC");
    if (idx < 0) idx = 0;
    g_current = idx;
    if (!apply_system_zone(g_regions[g_current].zone)) {
        shelf_log("timezone: failed to apply %s", g_regions[g_current].zone);
    }
    setenv("TZ", g_regions[g_current].zone, 1);
    tzset();
    shelf_log("timezone: region=%s (%s) zone=%s",
              g_regions[g_current].label, g_regions[g_current].id,
              g_regions[g_current].zone);
#else
    int idx = load_region_cfg();
    if (idx < 0) idx = find_zone("Etc/UTC");
    g_current = idx >= 0 ? idx : 0;
#endif
}

int shelf_region_count(void)
{
    return (int) (sizeof(g_regions) / sizeof(g_regions[0]));
}

const shelf_region_t * shelf_region_at(int index)
{
    if (index < 0 || index >= shelf_region_count()) return NULL;
    return &g_regions[index];
}

int shelf_region_current(void)
{
    if (g_current < 0) shelf_timezone_init();
    return g_current;
}

bool shelf_region_set(int index)
{
    if (index < 0 || index >= shelf_region_count()) return false;
#ifndef HOST_PREVIEW
    if (!apply_system_zone(g_regions[index].zone)) return false;
    setenv("TZ", g_regions[index].zone, 1);
    tzset();
#endif
    g_current = index;
    save_region_cfg(index);
    shelf_log("timezone: set region=%s zone=%s",
              g_regions[index].label, g_regions[index].zone);
    return true;
}
