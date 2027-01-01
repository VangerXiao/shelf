#include "shelf_timezone.h"
#include "shelf.h"
#include "shelf_i18n.h"

#include <arpa/inet.h>
#include <errno.h>
#include <netdb.h>
#include <pthread.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <sys/types.h>
#include <time.h>
#include <unistd.h>

#define REGION_CFG "/region.cfg"
#define REGION_ZONEINFO_DIR "/usr/share/zoneinfo/"
#define REGION_LOCALTIME "/usr/data/localtime"
#define REGION_TIMEZONE "/usr/data/timezone"

/* Curated, geographically grouped IANA timezone catalog (all 29 verified on HiBy R1). */
static const shelf_region_t g_regions[] = {
    /* 东亚 */
    { "CN",   "东亚",         "中国标准时间（北京 / 上海）", "Asia/Shanghai",        "UTC+8" },
    { "HK",   "东亚",         "中国香港",                     "Asia/Hong_Kong",       "UTC+8" },
    { "MO",   "东亚",         "中国澳门",                     "Asia/Macau",           "UTC+8" },
    { "TW",   "东亚",         "中国台北",                     "Asia/Taipei",          "UTC+8" },
    { "JP",   "东亚",         "日本（东京）",                 "Asia/Tokyo",           "UTC+9" },
    { "KR",   "东亚",         "韩国（首尔）",                 "Asia/Seoul",           "UTC+9" },

    /* 东南亚与南亚 */
    { "SG",   "东南亚与南亚", "新加坡",                       "Asia/Singapore",       "UTC+8" },
    { "MY",   "东南亚与南亚", "马来西亚（吉隆坡）",           "Asia/Kuala_Lumpur",    "UTC+8" },
    { "TH",   "东南亚与南亚", "泰国（曼谷）",                 "Asia/Bangkok",         "UTC+7" },
    { "VN",   "东南亚与南亚", "越南（胡志明市）",             "Asia/Ho_Chi_Minh",     "UTC+7" },
    { "ID",   "东南亚与南亚", "印度尼西亚（雅加达）",         "Asia/Jakarta",         "UTC+7" },
    { "IN",   "东南亚与南亚", "印度（加尔各答）",             "Asia/Kolkata",         "UTC+5:30" },

    /* 中东与非洲 */
    { "AE",   "中东与非洲",   "阿联酋（迪拜）",               "Asia/Dubai",           "UTC+4" },
    { "EG",   "中东与非洲",   "埃及（开罗）",                 "Africa/Cairo",         "UTC+2 / 夏令时 +3" },
    { "ZA",   "中东与非洲",   "南非（约翰内斯堡）",           "Africa/Johannesburg",  "UTC+2" },

    /* 大洋洲 */
    { "AU-W", "大洋洲",       "澳大利亚西部（珀斯）",         "Australia/Perth",      "UTC+8" },
    { "AU",   "大洋洲",       "澳大利亚东部（悉尼）",         "Australia/Sydney",     "UTC+10 / 夏令时 +11" },
    { "NZ",   "大洋洲",       "新西兰（奥克兰）",             "Pacific/Auckland",     "UTC+12 / 夏令时 +13" },

    /* 欧洲 */
    { "GB",   "欧洲",         "英国（伦敦）",                 "Europe/London",        "UTC+0 / 夏令时 +1" },
    { "FR",   "欧洲",         "法国（巴黎）",                 "Europe/Paris",         "UTC+1 / 夏令时 +2" },
    { "DE",   "欧洲",         "德国（柏林）",                 "Europe/Berlin",        "UTC+1 / 夏令时 +2" },
    { "RU",   "欧洲",         "俄罗斯（莫斯科）",             "Europe/Moscow",        "UTC+3" },

    /* 美洲 */
    { "US-E", "美洲",         "美国东部（纽约）",             "America/New_York",     "UTC-5 / 夏令时 -4" },
    { "US-C", "美洲",         "美国中部（芝加哥）",           "America/Chicago",      "UTC-6 / 夏令时 -5" },
    { "US-M", "美洲",         "美国山地（丹佛）",             "America/Denver",       "UTC-7 / 夏令时 -6" },
    { "US-W", "美洲",         "美国西部（洛杉矶）",           "America/Los_Angeles",  "UTC-8 / 夏令时 -7" },
    { "CA-E", "美洲",         "加拿大（多伦多）",             "America/Toronto",      "UTC-5 / 夏令时 -4" },
    { "BR",   "美洲",         "巴西（圣保罗）",               "America/Sao_Paulo",    "UTC-3" },

    /* 标准时间 */
    { "UTC",  "标准时间",     "协调世界时 (UTC)",             "Etc/UTC",              "UTC+0" },
};

static int g_current = -1;
static bool g_ntp_auto = true;
static pthread_mutex_t g_ntp_mu = PTHREAD_MUTEX_INITIALIZER;
static shelf_ntp_state_t g_ntp_state = {
    .auto_enabled = true,
    .syncing = false,
    .synced_ok = false,
    .last_sync_time = 0,
    .server = "ntp.aliyun.com",
    .status_msg = "尚未进行网络校时",
};
static uint32_t g_last_auto_attempt_tick = 0;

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
static bool copy_file_direct(const char * src, const char * dst)
{
    FILE * in = fopen(src, "rb");
    if (!in) {
        shelf_log("timezone: cannot open %s: %s", src, strerror(errno));
        return false;
    }
    FILE * out = fopen(dst, "wb");
    if (!out) {
        shelf_log("timezone: cannot open %s for overwrite: %s", dst, strerror(errno));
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
    return ok;
}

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
        fclose(in);
        return copy_file_direct(src, dst);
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
    /* On HiBy R1, /usr/data/localtime is a single-file bind mount from /card;
     * remove/rename returns EBUSY on bind-mounted files, so fall back to an
     * in-place overwrite through the bind mount. */
    if (rename(tmp, dst) != 0) {
        int err = errno;
        remove(tmp);
        if (err == EBUSY || err == EXDEV || err == EPERM || err == EACCES) {
            if (copy_file_direct(src, dst)) return true;
        }
        shelf_log("timezone: rename %s -> %s failed: %s", tmp, dst, strerror(err));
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
    FILE * f = fopen("/etc/timezone", "w");
    if (f) {
        fprintf(f, "%s\n", zone);
        fclose(f);
    }
    return true;
}

static void sync_hwclock(void)
{
    if (access("/sbin/hwclock", X_OK) == 0) {
        int rc = system("/sbin/hwclock -w >/dev/null 2>&1");
        (void) rc;
    }
}
#endif

static void save_region_cfg(int index)
{
    if (index < 0 || index >= shelf_region_count()) index = 0;
    char path[512], tmp[540];
    shelf_path(path, sizeof(path), REGION_CFG);
    snprintf(tmp, sizeof(tmp), "%s.tmp", path);
    FILE * f = fopen(tmp, "w");
    if (!f) return;
    fprintf(f, "# shelf region & time\nregion=%s\nzone=%s\nntp_auto=%d\n",
            g_regions[index].id, g_regions[index].zone, g_ntp_auto ? 1 : 0);
    fflush(f);
    int fd = fileno(f);
    if (fd >= 0) fsync(fd);
    fclose(f);
    rename(tmp, path);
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
        else if (strncmp(line, "ntp_auto=", 9) == 0) g_ntp_auto = atoi(line + 9) != 0;
    }
    fclose(f);
    pthread_mutex_lock(&g_ntp_mu);
    g_ntp_state.auto_enabled = g_ntp_auto;
    pthread_mutex_unlock(&g_ntp_mu);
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
    if (idx < 0) idx = find_zone("Asia/Shanghai");
    return idx;
}
#endif

void shelf_timezone_init(void)
{
    g_ntp_auto = true;
#ifndef HOST_PREVIEW
    int idx = load_region_cfg();
    if (idx < 0) idx = load_current_system_zone();
    if (idx < 0) idx = find_zone("Asia/Shanghai");
    if (idx < 0) idx = 0;
    g_current = idx;
    if (!apply_system_zone(g_regions[g_current].zone)) {
        shelf_log("timezone: failed to apply %s", g_regions[g_current].zone);
    }
    setenv("TZ", g_regions[g_current].zone, 1);
    tzset();
    shelf_log("timezone: region=%s (%s) zone=%s ntp_auto=%d",
              g_regions[g_current].label, g_regions[g_current].id,
              g_regions[g_current].zone, g_ntp_auto ? 1 : 0);
#else
    int idx = load_region_cfg();
    if (idx < 0) idx = find_zone("Asia/Shanghai");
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

void shelf_region_format_offset(const shelf_region_t * r, char * out, size_t cap)
{
    if (!out || cap == 0) return;
    if (!r || !r->offset) { out[0] = '\0'; return; }
    const char * tag = "夏令时";
    const char * pos = strstr(r->offset, tag);
    if (!pos) {
        snprintf(out, cap, "%s", r->offset);
        return;
    }
    size_t pre = (size_t) (pos - r->offset);
    snprintf(out, cap, "%.*s%s%s", (int) pre, r->offset,
             shelf_tr("夏令时"), pos + strlen(tag));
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

/* ---------------- SNTP Network Auto Time Sync ---------------- */

bool shelf_time_auto_ntp_get(void)
{
    if (g_current < 0) shelf_timezone_init();
    return g_ntp_auto;
}

void shelf_time_auto_ntp_set(bool enabled)
{
    if (g_current < 0) shelf_timezone_init();
    g_ntp_auto = enabled;
    pthread_mutex_lock(&g_ntp_mu);
    g_ntp_state.auto_enabled = enabled;
    pthread_mutex_unlock(&g_ntp_mu);
    save_region_cfg(g_current);
    shelf_log("time: auto_ntp=%d", enabled ? 1 : 0);
    if (enabled) shelf_time_sync_now();
}

void shelf_time_get_ntp_state(shelf_ntp_state_t * out)
{
    if (!out) return;
    pthread_mutex_lock(&g_ntp_mu);
    *out = g_ntp_state;
    out->auto_enabled = g_ntp_auto;
    pthread_mutex_unlock(&g_ntp_mu);
}

#ifndef HOST_PREVIEW
/* RFC 4330 SNTPv4 UDP query against host:123. Returns unix seconds (>0) on success. */
static time_t sntp_query_host(const char * host, int timeout_ms)
{
    struct addrinfo hints;
    memset(&hints, 0, sizeof(hints));
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_DGRAM;
    struct addrinfo * res = NULL;
    if (getaddrinfo(host, "123", &hints, &res) != 0 || !res) return 0;

    int fd = socket(res->ai_family, res->ai_socktype, res->ai_protocol);
    if (fd < 0) {
        freeaddrinfo(res);
        return 0;
    }

    struct timeval tv;
    tv.tv_sec = timeout_ms / 1000;
    tv.tv_usec = (timeout_ms % 1000) * 1000;
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv));

    uint8_t pkt[48];
    memset(pkt, 0, sizeof(pkt));
    pkt[0] = 0x23; /* LI=0, VN=4, Mode=3 (client) */

    time_t unix_sec = 0;
    if (sendto(fd, pkt, sizeof(pkt), 0, res->ai_addr, res->ai_addrlen) == sizeof(pkt)) {
        uint8_t resp[48];
        ssize_t n = recvfrom(fd, resp, sizeof(resp), 0, NULL, NULL);
        if (n >= 48) {
            uint32_t ntp_sec = ((uint32_t) resp[40] << 24) |
                               ((uint32_t) resp[41] << 16) |
                               ((uint32_t) resp[42] << 8) |
                               (uint32_t) resp[43];
            const uint32_t NTP_EPOCH_DELTA = 2208988800u;
            if (ntp_sec > NTP_EPOCH_DELTA + 1700000000u) {
                unix_sec = (time_t) (ntp_sec - NTP_EPOCH_DELTA);
            }
        }
    }

    close(fd);
    freeaddrinfo(res);
    return unix_sec;
}

static void * ntp_sync_worker(void * arg)
{
    (void) arg;
    static const char * const servers[] = {
        "ntp.aliyun.com",
        "ntp.tencent.com",
        "cn.pool.ntp.org",
        "pool.ntp.org",
        "time.cloudflare.com",
    };
    bool ok = false;
    const char * used = "";
    time_t synced = 0;

    for (size_t i = 0; i < sizeof(servers) / sizeof(servers[0]); i++) {
        time_t t = sntp_query_host(servers[i], 2000);
        if (t > 1700000000) {
            struct timeval tv;
            tv.tv_sec = t;
            tv.tv_usec = 0;
            if (settimeofday(&tv, NULL) == 0) {
                sync_hwclock();
                synced = t;
                used = servers[i];
                ok = true;
                break;
            }
        }
    }

    if (!ok && access("/usr/bin/ntpdate", X_OK) == 0) {
        if (system("/usr/bin/ntpdate -u -t 3 ntp.aliyun.com >/dev/null 2>&1") == 0) {
            sync_hwclock();
            synced = time(NULL);
            used = "ntp.aliyun.com";
            ok = true;
        }
    }

    pthread_mutex_lock(&g_ntp_mu);
    g_ntp_state.syncing = false;
    if (ok) {
        g_ntp_state.synced_ok = true;
        g_ntp_state.last_sync_time = synced;
        snprintf(g_ntp_state.server, sizeof(g_ntp_state.server), "%s", used);
        struct tm tm;
        localtime_r(&synced, &tm);
        snprintf(g_ntp_state.status_msg, sizeof(g_ntp_state.status_msg),
                 "已校准 (%02d:%02d) · %s", tm.tm_hour, tm.tm_min, used);
        shelf_log("time: NTP synced via %s -> %ld", used, (long) synced);
    } else {
        snprintf(g_ntp_state.status_msg, sizeof(g_ntp_state.status_msg),
                 "网络校时失败，请检查 WLAN 连接");
        shelf_log("time: NTP sync failed on all servers");
    }
    pthread_mutex_unlock(&g_ntp_mu);
    return NULL;
}
#endif

void shelf_time_sync_now(void)
{
    pthread_mutex_lock(&g_ntp_mu);
    if (g_ntp_state.syncing) {
        pthread_mutex_unlock(&g_ntp_mu);
        return;
    }
    g_ntp_state.syncing = true;
    snprintf(g_ntp_state.status_msg, sizeof(g_ntp_state.status_msg), "正在从网络校准时间…");
    pthread_mutex_unlock(&g_ntp_mu);

#ifndef HOST_PREVIEW
    pthread_attr_t attr;
    pthread_attr_init(&attr);
    pthread_attr_setdetachstate(&attr, PTHREAD_CREATE_DETACHED);
    pthread_attr_setstacksize(&attr, 128 * 1024);
    pthread_t th;
    if (pthread_create(&th, &attr, ntp_sync_worker, NULL) != 0) {
        pthread_mutex_lock(&g_ntp_mu);
        g_ntp_state.syncing = false;
        snprintf(g_ntp_state.status_msg, sizeof(g_ntp_state.status_msg), "启动校时线程失败");
        pthread_mutex_unlock(&g_ntp_mu);
    }
    pthread_attr_destroy(&attr);
#else
    pthread_mutex_lock(&g_ntp_mu);
    g_ntp_state.syncing = false;
    g_ntp_state.synced_ok = true;
    g_ntp_state.last_sync_time = time(NULL);
    snprintf(g_ntp_state.server, sizeof(g_ntp_state.server), "ntp.aliyun.com");
    snprintf(g_ntp_state.status_msg, sizeof(g_ntp_state.status_msg),
             "已校准 (预览模式) · ntp.aliyun.com");
    pthread_mutex_unlock(&g_ntp_mu);
#endif
}

void shelf_time_poll_auto_sync(bool network_ready)
{
    if (!g_ntp_auto || !network_ready) return;
    pthread_mutex_lock(&g_ntp_mu);
    bool busy = g_ntp_state.syncing;
    bool done = g_ntp_state.synced_ok;
    pthread_mutex_unlock(&g_ntp_mu);
    if (busy || done) return;

    uint32_t now = lv_tick_get();
    if (g_last_auto_attempt_tick != 0 && (uint32_t) (now - g_last_auto_attempt_tick) < 60000)
        return;
    g_last_auto_attempt_tick = now;
    shelf_time_sync_now();
}

bool shelf_time_set_manual(int year, int mon, int mday, int hour, int min)
{
    if (year < 2020 || year > 2099 || mon < 1 || mon > 12 ||
        mday < 1 || mday > 31 || hour < 0 || hour > 23 || min < 0 || min > 59)
        return false;

    struct tm tm;
    memset(&tm, 0, sizeof(tm));
    tm.tm_year = year - 1900;
    tm.tm_mon = mon - 1;
    tm.tm_mday = mday;
    tm.tm_hour = hour;
    tm.tm_min = min;
    tm.tm_sec = 0;
    tm.tm_isdst = -1;

    time_t t = mktime(&tm);
    if (t == (time_t) -1) return false;

#ifndef HOST_PREVIEW
    struct timeval tv;
    tv.tv_sec = t;
    tv.tv_usec = 0;
    if (settimeofday(&tv, NULL) != 0) {
        shelf_log("time: settimeofday failed: %s", strerror(errno));
        return false;
    }
    sync_hwclock();
#endif
    shelf_log("time: manual set -> %04d-%02d-%02d %02d:%02d", year, mon, mday, hour, min);
    return true;
}
