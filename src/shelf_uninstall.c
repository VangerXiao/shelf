#define _GNU_SOURCE
#include "shelf_uninstall.h"
#include "shelf.h"
#include "shelf_battery.h"
#include "shelf_http.h"
#include "shelf_notify.h"
#include "shelf_storage.h"
#include "shelf_ui_config.h"
#include "shelf_i18n.h"
#include "cjson/cJSON.h"

#include <ctype.h>
#include <dirent.h>
#include <errno.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/statvfs.h>
#include <unistd.h>
#include <zlib.h>

#define UNINSTALL_UPT_MAX_BYTES (128ull * 1024ull * 1024ull)
#define UNINSTALL_ZIP_MAX_BYTES (32ull * 1024ull * 1024ull)
#define UNINSTALL_MIN_BATTERY 30
#define UNINSTALL_MIN_FREE_BYTES (100ull * 1024ull * 1024ull)
#define ROCKBOX_UPT_URL "https://download.rockbox.org/bootloader/hiby/r1/r1-v20-patched.upt"
#define ROCKBOX_ZIP_URL "https://www.rockbox.org/download/data/rockbox-hibyr1.zip"
#define ROCKBOX_INFO_NAME ".rockbox/rockbox-info.txt"
#define UNINSTALL_MARKER_APP "settings"
#define UNINSTALL_MARKER_FILE "uninstall.pending"

static const char * const g_target_names[SHELF_UNINSTALL_TARGET_COUNT] = {
    "原厂 HibyOS",
    "Compas",
    "SonixOS",
    "Rockbox Host",
};

static const char * const g_target_keys[SHELF_UNINSTALL_TARGET_COUNT] = {
    "hiby",
    "compas",
    "sonix",
    "rockbox",
};

const char * shelf_uninstall_target_name(int target)
{
    if (target < 0 || target >= SHELF_UNINSTALL_TARGET_COUNT) return "";
    return g_target_names[target];
}

const char * shelf_uninstall_target_key(int target)
{
    if (target < 0 || target >= SHELF_UNINSTALL_TARGET_COUNT) return "";
    return g_target_keys[target];
}

static void card_root(char * out, size_t cap)
{
#ifdef HOST_PREVIEW
    const char * r = shelf_root();
    snprintf(out, cap, "%s", (r && r[0]) ? r : "/tmp");
#else
    struct stat st;
    if (stat("/card", &st) == 0 && S_ISDIR(st.st_mode)) {
        snprintf(out, cap, "/card");
        return;
    }
    if (stat("/usr/data/mnt/sd_0", &st) == 0 && S_ISDIR(st.st_mode)) {
        snprintf(out, cap, "/usr/data/mnt/sd_0");
        return;
    }
    snprintf(out, cap, "/card");
#endif
}

static uint16_t le16(const uint8_t * p)
{
    return (uint16_t) (p[0] | ((uint16_t) p[1] << 8));
}

static uint32_t le32(const uint8_t * p)
{
    return (uint32_t) p[0] | ((uint32_t) p[1] << 8) |
           ((uint32_t) p[2] << 16) | ((uint32_t) p[3] << 24);
}

static void set_error(char * err, size_t cap, const char * text)
{
    if (err && cap) snprintf(err, cap, "%s", text ? text : "");
}

static bool http_get_text(const char * url, int timeout_ms, size_t max_bytes,
                          char ** out_body, size_t * out_len)
{
    if (!url || !out_body) return false;
    *out_body = NULL;
    if (out_len) *out_len = 0;
    char cands[6][768];
    int nc = shelf_ui_github_url_candidates(url, cands, 6);
    for (int i = 0; i < nc; i++) {
        int status = 0;
        char * body = NULL;
        size_t len = 0;
        bool ok = shelf_http_call("GET", cands[i], NULL, NULL, 0, timeout_ms,
                                  max_bytes, &status, &body, &len, NULL, 0);
        if (ok && status >= 200 && status < 300 && body) {
            *out_body = body;
            if (out_len) *out_len = len;
            return true;
        }
        free(body);
    }
    return false;
}

static bool http_get_range(const char * url, const char * range, int timeout_ms,
                           size_t max_bytes, uint8_t ** out, size_t * out_len)
{
    if (!url || !range || !out) return false;
    *out = NULL;
    if (out_len) *out_len = 0;
    const char * headers[2] = { range, NULL };
    int status = 0;
    char * body = NULL;
    size_t len = 0;
    bool ok = shelf_http_call("GET", url, headers, NULL, 0, timeout_ms,
                              max_bytes, &status, &body, &len, NULL, 0);
    if (!ok || (status != 200 && status != 206) || !body) {
        free(body);
        return false;
    }
    *out = (uint8_t *) body;
    if (out_len) *out_len = len;
    return true;
}

static bool http_post_text(const char * url, const char * content_type,
                           const char * body_text, int timeout_ms, size_t max_bytes,
                           char ** out_body, size_t * out_len)
{
    if (!url || !body_text || !out_body) return false;
    *out_body = NULL;
    if (out_len) *out_len = 0;
    const char * headers[3] = { NULL, NULL, NULL };
    char ct[128];
    if (content_type && content_type[0]) {
        snprintf(ct, sizeof(ct), "Content-Type: %s", content_type);
        headers[0] = ct;
    }
    int status = 0;
    char * body = NULL;
    size_t len = 0;
    bool ok = shelf_http_call("POST", url, headers, body_text, strlen(body_text),
                              timeout_ms, max_bytes, &status, &body, &len, NULL, 0);
    if (!ok || status < 200 || status >= 300 || !body) {
        free(body);
        return false;
    }
    *out_body = body;
    if (out_len) *out_len = len;
    return true;
}

static bool parse_github_tag(const char * body, char * tag, size_t cap)
{
    if (!body || !tag || cap < 2) return false;
    const char * p = strstr(body, "/releases/tag/");
    if (!p) return false;
    p += 14;
    size_t n = 0;
    while (*p && *p != '"' && *p != '<' && *p != '&' && !isspace((unsigned char) *p)) {
        char c = *p++;
        if (!(isalnum((unsigned char) c) || c == '.' || c == '_' || c == '-')) break;
        if (n + 1 >= cap) break;
        tag[n++] = c;
    }
    tag[n] = '\0';
    return n > 0;
}

static bool github_latest_info(const char * repo, shelf_uninstall_info_t * out,
                               volatile bool * cancel, char * err, size_t err_cap)
{
    (void) cancel;
    char atom[768];
    snprintf(atom, sizeof(atom), "https://github.com/%s/releases.atom", repo);
    char * body = NULL;
    size_t len = 0;
    if (!http_get_text(atom, 15000, 512 * 1024, &body, &len)) {
        set_error(err, err_cap, "无法获取最新版本信息");
        return false;
    }
    char tag[64] = "";
    bool ok = parse_github_tag(body, tag, sizeof(tag));
    free(body);
    if (!ok) {
        set_error(err, err_cap, "无法解析最新版本信息");
        return false;
    }
    snprintf(out->version, sizeof(out->version), "%s", tag);
    snprintf(out->upt_url, sizeof(out->upt_url),
             "https://github.com/%s/releases/download/%s/r1.upt", repo, tag);
    out->upt_size = 0;
    out->md5[0] = '\0';
    return true;
}

static void encode_url_spaces(const char * in, char * out, size_t cap)
{
    if (!out || cap == 0) return;
    size_t o = 0;
    for (const char * p = in ? in : ""; *p && o + 1 < cap; p++) {
        if (*p == ' ') {
            if (o + 3 >= cap) break;
            memcpy(out + o, "%20", 3);
            o += 3;
        } else {
            out[o++] = *p;
        }
    }
    out[o] = '\0';
}

static bool hiby_info(shelf_uninstall_info_t * out, volatile bool * cancel,
                      char * err, size_t err_cap)
{
    (void) cancel;
    static const char * const body =
        "productName=HiBy%20R1&versionNumber=2.0&deviceNumber=0&languageCode=en-US";
    char * resp = NULL;
    size_t len = 0;
    if (!http_post_text("https://otaserver.hiby.com/app/ota/getOtaInfo",
                        "application/x-www-form-urlencoded", body, 20000, 256 * 1024,
                        &resp, &len)) {
        set_error(err, err_cap, "无法连接海贝更新服务器");
        return false;
    }
    cJSON * root = cJSON_ParseWithLength(resp, len);
    free(resp);
    if (!root) {
        set_error(err, err_cap, "更新服务器响应错误");
        return false;
    }
    cJSON * code = cJSON_GetObjectItemCaseSensitive(root, "code");
    cJSON * res = cJSON_GetObjectItemCaseSensitive(root, "result");
    bool ok = cJSON_IsNumber(code) && code->valueint == 0 && cJSON_IsObject(res);
    if (!ok) {
        cJSON_Delete(root);
        set_error(err, err_cap, "没有可用的原厂固件");
        return false;
    }
    cJSON * ver = cJSON_GetObjectItemCaseSensitive(res, "showNumber");
    cJSON * url = cJSON_GetObjectItemCaseSensitive(res, "downUrl");
    cJSON * md5 = cJSON_GetObjectItemCaseSensitive(res, "md5Code");
    cJSON * size = cJSON_GetObjectItemCaseSensitive(res, "packageSize");
    if (!cJSON_IsString(ver) || !ver->valuestring[0] ||
        !cJSON_IsString(url) || !url->valuestring[0]) {
        cJSON_Delete(root);
        set_error(err, err_cap, "原厂固件信息不完整");
        return false;
    }
    snprintf(out->version, sizeof(out->version), "%s", ver->valuestring);
    encode_url_spaces(url->valuestring, out->upt_url, sizeof(out->upt_url));
    if (cJSON_IsString(md5)) snprintf(out->md5, sizeof(out->md5), "%s", md5->valuestring);
    else out->md5[0] = '\0';
    if (cJSON_IsString(size)) out->upt_size = strtoull(size->valuestring, NULL, 10);
    else if (cJSON_IsNumber(size)) out->upt_size = (uint64_t) size->valuedouble;
    cJSON_Delete(root);
    return true;
}

static bool rockbox_info(shelf_uninstall_info_t * out, volatile bool * cancel,
                         char * err, size_t err_cap)
{
    (void) cancel;
    uint8_t * tail = NULL;
    size_t tail_len = 0;
    if (!http_get_range(ROCKBOX_ZIP_URL, "Range: bytes=-65536", 15000,
                        128 * 1024, &tail, &tail_len)) {
        set_error(err, err_cap, "无法读取 Rockbox 版本信息");
        return false;
    }
    ssize_t eocd = -1;
    for (ssize_t i = (ssize_t) tail_len - 22; i >= 0; i--) {
        if (tail[i] == 'P' && tail[i + 1] == 'K' &&
            tail[i + 2] == 5 && tail[i + 3] == 6) {
            eocd = i;
            break;
        }
    }
    bool found = false;
    uint32_t local_off = 0, comp_size = 0, uncomp_size = 0;
    uint16_t method = 0;
    if (eocd >= 0 && (size_t) (eocd + 22) <= tail_len) {
        uint32_t cd_size = le32(tail + eocd + 12);
        if (cd_size > 0 && (size_t) eocd >= cd_size) {
            size_t cd_start = (size_t) eocd - cd_size;
            size_t pos = cd_start;
            size_t end = (size_t) eocd;
            while (pos + 46 <= end && pos + 46 <= tail_len) {
                if (memcmp(tail + pos, "PK\x01\x02", 4) != 0) break;
                uint16_t fname_len = le16(tail + pos + 28);
                uint16_t extra_len = le16(tail + pos + 30);
                uint16_t comment_len = le16(tail + pos + 32);
                size_t name_pos = pos + 46;
                if (name_pos + fname_len > tail_len) break;
                if (fname_len == strlen(ROCKBOX_INFO_NAME) &&
                    memcmp(tail + name_pos, ROCKBOX_INFO_NAME, fname_len) == 0) {
                    method = le16(tail + pos + 10);
                    comp_size = le32(tail + pos + 20);
                    uncomp_size = le32(tail + pos + 24);
                    local_off = le32(tail + pos + 42);
                    found = true;
                    break;
                }
                pos = name_pos + fname_len + extra_len + comment_len;
            }
        }
    }
    free(tail);
    if (!found || comp_size > 65536 || uncomp_size > 16384) {
        set_error(err, err_cap, "无法解析 Rockbox 版本信息");
        return false;
    }
    char range[64];
    uint64_t end_off = (uint64_t) local_off + 30 + comp_size + 1024;
    snprintf(range, sizeof(range), "Range: bytes=%u-%llu", local_off,
             (unsigned long long) end_off);
    uint8_t * chunk = NULL;
    size_t chunk_len = 0;
    if (!http_get_range(ROCKBOX_ZIP_URL, range, 15000, 128 * 1024, &chunk, &chunk_len)) {
        set_error(err, err_cap, "无法读取 Rockbox 版本信息");
        return false;
    }
    bool ok = false;
    if (chunk_len >= 30 && memcmp(chunk, "PK\x03\x04", 4) == 0) {
        uint16_t fname_len = le16(chunk + 26);
        uint16_t extra_len = le16(chunk + 28);
        size_t data_off = 30u + fname_len + extra_len;
        if (data_off + comp_size <= chunk_len) {
            uint8_t out_buf[16384];
            size_t out_len = 0;
            if (method == 0) {
                if (comp_size <= sizeof(out_buf)) {
                    memcpy(out_buf, chunk + data_off, comp_size);
                    out_len = comp_size;
                    ok = true;
                }
            } else if (method == 8) {
                z_stream zs;
                memset(&zs, 0, sizeof(zs));
                zs.next_in = chunk + data_off;
                zs.avail_in = comp_size;
                zs.next_out = out_buf;
                zs.avail_out = sizeof(out_buf) - 1;
                if (inflateInit2(&zs, -MAX_WBITS) == Z_OK) {
                    int zr = inflate(&zs, Z_FINISH);
                    out_len = zs.total_out;
                    inflateEnd(&zs);
                    ok = (zr == Z_STREAM_END) && out_len > 0 && out_len < sizeof(out_buf);
                }
            }
            if (ok) {
                out_buf[out_len] = '\0';
                const char * p = strstr((const char *) out_buf, "Version:");
                if (p) {
                    p += 8;
                    while (*p == ' ' || *p == '\t') p++;
                    const char * nl = strchr(p, '\n');
                    size_t n = nl ? (size_t) (nl - p) : strlen(p);
                    if (n >= sizeof(out->version)) n = sizeof(out->version) - 1;
                    memcpy(out->version, p, n);
                    out->version[n] = '\0';
                    while (n > 0 && (out->version[n - 1] == '\r' ||
                                     out->version[n - 1] == ' ')) out->version[--n] = '\0';
                }
            }
        }
    }
    free(chunk);
    if (!out->version[0]) {
        set_error(err, err_cap, "无法解析 Rockbox 版本信息");
        return false;
    }
    snprintf(out->upt_url, sizeof(out->upt_url), "%s", ROCKBOX_UPT_URL);
    out->upt_size = 0;
    out->md5[0] = '\0';
    return true;
}

bool shelf_uninstall_fetch_info(int target, shelf_uninstall_info_t * out,
                                volatile bool * cancel,
                                char * err_out, size_t err_cap)
{
    if (!out || target < 0 || target >= SHELF_UNINSTALL_TARGET_COUNT) return false;
    memset(out, 0, sizeof(*out));
    out->target = target;
    if (err_out && err_cap) err_out[0] = '\0';
    switch (target) {
    case SHELF_UNINSTALL_HIBY:
        return hiby_info(out, cancel, err_out, err_cap);
    case SHELF_UNINSTALL_COMPAS:
        return github_latest_info("Starnished66/compas-player", out, cancel, err_out, err_cap);
    case SHELF_UNINSTALL_SONIX:
        return github_latest_info("Tartarus6/sonix-player", out, cancel, err_out, err_cap);
    case SHELF_UNINSTALL_ROCKBOX:
        return rockbox_info(out, cancel, err_out, err_cap);
    default:
        return false;
    }
}

bool shelf_uninstall_battery_ok(void)
{
    shelf_battery_state_t st;
    shelf_battery_event_t ev = SHELF_BATTERY_EVENT_NONE;
    memset(&st, 0, sizeof(st));
    shelf_battery_poll(&st, &ev);
    return st.present && st.percent >= UNINSTALL_MIN_BATTERY;
}

bool shelf_uninstall_space_ok(void)
{
    char root[256];
    card_root(root, sizeof(root));
    struct statvfs vfs;
    if (statvfs(root, &vfs) != 0) return false;
    uint64_t free_bytes = (uint64_t) vfs.f_bavail * (uint64_t) vfs.f_frsize;
    return free_bytes >= UNINSTALL_MIN_FREE_BYTES;
}

static bool marker_path(char * out, size_t cap)
{
    return shelf_storage_app_file(UNINSTALL_MARKER_APP, UNINSTALL_MARKER_FILE, out, cap);
}

bool shelf_uninstall_mark_started(void)
{
    char path[768];
    if (!marker_path(path, sizeof(path))) return false;
    FILE * f = fopen(path, "w");
    if (!f) return false;
    fputs("pending\n", f);
    if (fflush(f) != 0) { fclose(f); return false; }
    int fd = fileno(f);
    if (fd >= 0) fsync(fd);
    fclose(f);
    return true;
}

void shelf_uninstall_clear_marker(void)
{
    char path[768];
    if (!marker_path(path, sizeof(path))) return;
    unlink(path);
}

void shelf_uninstall_check_interrupted(void)
{
    char path[768];
    if (!marker_path(path, sizeof(path))) return;
    if (access(path, F_OK) != 0) return;
    unlink(path);
    shelf_notify_post(UNINSTALL_MARKER_APP, "uninstall_interrupted",
                      TR("安装系统被意外终止"),
                      TR("安装系统被意外终止，您的系统没有发生改动。"), 2);
}

/* ---------------------------------------------------------------- download */

typedef struct {
    shelf_update_progress_cb_t cb;
    void * user;
    int base;
    int weight;
} dl_map_t;

static void mapped_progress(size_t received, size_t total, void * user)
{
    dl_map_t * m = (dl_map_t *) user;
    if (!m || !m->cb) return;
    int pct = m->base;
    if (total > 0) pct += (int) ((uint64_t) received * (uint64_t) m->weight / total);
    if (pct < 0) pct = 0;
    if (pct > 100) pct = 100;
    m->cb((uint64_t) pct, 100, "download", m->user);
}

static bool download_candidates(const char * url, const char * dest, size_t max_bytes,
                                int base, int weight,
                                shelf_update_progress_cb_t progress, void * user,
                                volatile bool * cancel)
{
    char cands[6][768];
    int nc = shelf_ui_github_url_candidates(url, cands, 6);
    dl_map_t map = { progress, user, base, weight };
    for (int i = 0; i < nc; i++) {
        if (cancel && *cancel) return false;
        shelf_log("uninstall: downloading via %.120s", cands[i]);
        if (shelf_http_download(cands[i], dest, max_bytes, NULL, 0,
                                mapped_progress, &map, cancel)) return true;
    }
    return false;
}

/* ----------------------------------------------------------- Rockbox zip */

static void mkdir_parent(const char * path)
{
    char tmp[1040];
    if (snprintf(tmp, sizeof(tmp), "%s", path) >= (int) sizeof(tmp)) return;
    char * sl = strrchr(tmp, '/');
    if (!sl || sl == tmp) return;
    *sl = '\0';
    for (char * p = tmp + 1; *p; p++) {
        if (*p == '/') {
            *p = '\0';
            mkdir(tmp, 0755);
            *p = '/';
        }
    }
    mkdir(tmp, 0755);
}

static bool safe_zip_name(const char * name)
{
    if (!name || strncmp(name, ".rockbox/", 9) != 0) return false;
    if (strstr(name, "\\")) return false;
    const char * p = name;
    while (*p) {
        if (p[0] == '.' && p[1] == '.' && (p[2] == '/' || p[2] == '\0')) return false;
        const char * sl = strchr(p, '/');
        if (!sl) break;
        p = sl + 1;
    }
    return true;
}

static bool extract_rockbox_zip(const char * zip_path, const char * card_root_path,
                                char * err, size_t err_cap)
{
    FILE * f = fopen(zip_path, "rb");
    if (!f) {
        set_error(err, err_cap, "无法打开 Rockbox 资源包");
        return false;
    }
    if (fseek(f, 0, SEEK_END) != 0) { fclose(f); return false; }
    long fsize_l = ftell(f);
    if (fsize_l < 22) { fclose(f); return false; }
    uint64_t fsize = (uint64_t) fsize_l;
    size_t tail_len = fsize < 65536 ? (size_t) fsize : 65536;
    uint8_t * tail = (uint8_t *) malloc(tail_len);
    if (!tail) { fclose(f); return false; }
    if (fseek(f, (long) (fsize - tail_len), SEEK_SET) != 0 ||
        fread(tail, 1, tail_len, f) != tail_len) {
        free(tail); fclose(f); return false;
    }
    ssize_t eocd = -1;
    for (ssize_t i = (ssize_t) tail_len - 22; i >= 0; i--) {
        if (tail[i] == 'P' && tail[i + 1] == 'K' &&
            tail[i + 2] == 5 && tail[i + 3] == 6) { eocd = i; break; }
    }
    if (eocd < 0) { free(tail); fclose(f); return false; }
    uint32_t cd_size = le32(tail + eocd + 12);
    uint32_t cd_off = le32(tail + eocd + 16);
    free(tail);
    if (cd_size == 0 || cd_size > 4 * 1024 * 1024 || (uint64_t) cd_off + cd_size > fsize) {
        fclose(f);
        set_error(err, err_cap, "Rockbox 资源包格式错误");
        return false;
    }
    uint8_t * cd = (uint8_t *) malloc(cd_size);
    if (!cd) { fclose(f); return false; }
    if (fseek(f, (long) cd_off, SEEK_SET) != 0 ||
        fread(cd, 1, cd_size, f) != cd_size) {
        free(cd); fclose(f); return false;
    }

    bool ok = true;
    bool saw_binary = false;
    int extracted = 0;
    size_t pos = 0;
    while (ok && pos + 46 <= cd_size) {
        if (memcmp(cd + pos, "PK\x01\x02", 4) != 0) { ok = false; break; }
        uint16_t method = le16(cd + pos + 10);
        uint32_t crc = le32(cd + pos + 16);
        uint32_t comp_size = le32(cd + pos + 20);
        uint32_t uncomp_size = le32(cd + pos + 24);
        uint16_t fname_len = le16(cd + pos + 28);
        uint16_t extra_len = le16(cd + pos + 30);
        uint16_t comment_len = le16(cd + pos + 32);
        uint32_t local_off = le32(cd + pos + 42);
        size_t name_pos = pos + 46;
        if (name_pos + fname_len > cd_size) { ok = false; break; }
        char name[512];
        if (fname_len >= sizeof(name)) { ok = false; break; }
        memcpy(name, cd + name_pos, fname_len);
        name[fname_len] = '\0';
        pos = name_pos + fname_len + extra_len + comment_len;

        if (!safe_zip_name(name)) continue;
        if (name[strlen(name) - 1] == '/') continue;

        char dest[1024], tmp[1040];
        if (snprintf(dest, sizeof(dest), "%s/%s", card_root_path, name) >= (int) sizeof(dest)) {
            ok = false;
            break;
        }
        if (strcmp(name, ".rockbox/rockbox.r1") == 0) saw_binary = true;
        mkdir_parent(dest);
        if (snprintf(tmp, sizeof(tmp), "%s.tmp", dest) >= (int) sizeof(tmp)) {
            ok = false;
            break;
        }
        if (local_off + 30 > fsize || fseek(f, (long) local_off, SEEK_SET) != 0) {
            ok = false;
            break;
        }
        uint8_t lh[30];
        if (fread(lh, 1, 30, f) != 30 || memcmp(lh, "PK\x03\x04", 4) != 0) {
            ok = false;
            break;
        }
        uint16_t lf = le16(lh + 26), le = le16(lh + 28);
        uint64_t data_off = (uint64_t) local_off + 30u + lf + le;
        if (data_off + comp_size > fsize || comp_size > 16 * 1024 * 1024 ||
            uncomp_size > 32 * 1024 * 1024) {
            ok = false;
            break;
        }
        if (fseek(f, (long) data_off, SEEK_SET) != 0) { ok = false; break; }
        FILE * out = fopen(tmp, "wb");
        if (!out) { ok = false; break; }
        uLong crc_run = crc32(0L, Z_NULL, 0);
        uint32_t written = 0;
        if (method == 0) {
            uint8_t buf[16384];
            uint32_t left = comp_size;
            while (left > 0 && ok) {
                size_t take = left > sizeof(buf) ? sizeof(buf) : left;
                size_t n = fread(buf, 1, take, f);
                if (n != take) { ok = false; break; }
                if (fwrite(buf, 1, n, out) != n) { ok = false; break; }
                crc_run = crc32(crc_run, buf, (uInt) n);
                left -= (uint32_t) n;
                written += (uint32_t) n;
            }
        } else if (method == 8) {
            z_stream zs;
            memset(&zs, 0, sizeof(zs));
            bool z_init = false;
            if (inflateInit2(&zs, -MAX_WBITS) != Z_OK) { ok = false; }
            else z_init = true;
            uint8_t inbuf[16384], outbuf[16384];
            uint32_t left = comp_size;
            int zr = Z_OK;
            while (ok && zr != Z_STREAM_END) {
                if (zs.avail_in == 0 && left > 0) {
                    size_t take = left > sizeof(inbuf) ? sizeof(inbuf) : left;
                    size_t n = fread(inbuf, 1, take, f);
                    if (n != take) { ok = false; break; }
                    zs.next_in = inbuf;
                    zs.avail_in = (uInt) n;
                    left -= (uint32_t) n;
                }
                zs.next_out = outbuf;
                zs.avail_out = sizeof(outbuf);
                zr = inflate(&zs, Z_NO_FLUSH);
                if (zr != Z_OK && zr != Z_STREAM_END) { ok = false; break; }
                size_t produced = sizeof(outbuf) - zs.avail_out;
                if (produced > 0) {
                    if (fwrite(outbuf, 1, produced, out) != produced) { ok = false; break; }
                    crc_run = crc32(crc_run, outbuf, (uInt) produced);
                    written += (uint32_t) produced;
                }
                if (zs.avail_in == 0 && left == 0 && zr == Z_OK && produced == 0) {
                    ok = false;
                    break;
                }
            }
            if (z_init) inflateEnd(&zs);
        } else {
            ok = false;
        }
        if (fclose(out) != 0) ok = false;
        if (!ok || written != uncomp_size || (uint32_t) crc_run != crc) {
            unlink(tmp);
            ok = false;
            break;
        }
        chmod(tmp, 0755);
        if (rename(tmp, dest) != 0) {
            unlink(tmp);
            ok = false;
            break;
        }
        extracted++;
    }
    free(cd);
    fclose(f);
    if (!ok || extracted == 0 || !saw_binary) {
        set_error(err, err_cap, "Rockbox 资源包校验失败");
        return false;
    }
    shelf_log("uninstall: extracted %d Rockbox files", extracted);
    return true;
}

shelf_uninstall_result_t shelf_uninstall_install(
    const shelf_uninstall_info_t * info,
    shelf_update_progress_cb_t progress, void * user,
    volatile bool * cancel,
    char * err_out, size_t err_cap)
{
    if (!info || !info->upt_url[0]) {
        set_error(err_out, err_cap, "没有可用的固件地址");
        return SHELF_UNINSTALL_INSTALL_DOWNLOAD_FAILED;
    }
    char root[256], part_path[512], final_path[512];
    card_root(root, sizeof(root));
    snprintf(part_path, sizeof(part_path), "%s/r1.upt.part", root);
    snprintf(final_path, sizeof(final_path), "%s/r1.upt", root);
    unlink(part_path);

    int upt_weight = info->target == SHELF_UNINSTALL_ROCKBOX ? 75 : 100;
    if (!download_candidates(info->upt_url, part_path, UNINSTALL_UPT_MAX_BYTES,
                             0, upt_weight, progress, user, cancel)) {
        unlink(part_path);
        set_error(err_out, err_cap, "下载更新包失败");
        return SHELF_UNINSTALL_INSTALL_DOWNLOAD_FAILED;
    }
    if (progress) progress(0, 100, "verify", user);

    if (info->upt_size > 0) {
        struct stat st;
        if (stat(part_path, &st) != 0 || (uint64_t) st.st_size != info->upt_size) {
            unlink(part_path);
            set_error(err_out, err_cap, "固件大小校验失败");
            return SHELF_UNINSTALL_INSTALL_VERIFY_FAILED;
        }
    }
    shelf_upt_info_t uinfo;
    if (!shelf_update_verify_upt(part_path, &uinfo, err_out, err_cap)) {
        unlink(part_path);
        return SHELF_UNINSTALL_INSTALL_VERIFY_FAILED;
    }
    if (rename(part_path, final_path) != 0) {
        unlink(part_path);
        set_error(err_out, err_cap, "保存 r1.upt 失败");
        return SHELF_UNINSTALL_INSTALL_VERIFY_FAILED;
    }
    sync();

    if (info->target == SHELF_UNINSTALL_ROCKBOX) {
        char zip_path[768];
        if (!shelf_storage_app_file("settings", "rockbox-update.zip",
                                    zip_path, sizeof(zip_path))) {
            set_error(err_out, err_cap, "无法创建临时目录");
            return SHELF_UNINSTALL_INSTALL_DOWNLOAD_FAILED;
        }
        unlink(zip_path);
        if (!download_candidates(ROCKBOX_ZIP_URL, zip_path, UNINSTALL_ZIP_MAX_BYTES,
                                 75, 25, progress, user, cancel)) {
            unlink(zip_path);
            set_error(err_out, err_cap, "下载 Rockbox 资源包失败");
            return SHELF_UNINSTALL_INSTALL_DOWNLOAD_FAILED;
        }
        if (progress) progress(1, 100, "verify", user);
        bool ok = extract_rockbox_zip(zip_path, root, err_out, err_cap);
        unlink(zip_path);
        if (!ok) return SHELF_UNINSTALL_INSTALL_VERIFY_FAILED;
        sync();
    }
    return SHELF_UNINSTALL_INSTALL_OK;
}
