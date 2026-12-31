#define _GNU_SOURCE
#include "shelf_multiboot.h"
#include "shelf.h"
#include "shelf_http.h"
#include "shelf_storage.h"
#include "shelf_ui_config.h"
#include "shelf_update.h"
#include "cjson/cJSON.h"

#include <ctype.h>
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/mount.h>
#include <sys/stat.h>
#include <sys/statvfs.h>
#include <unistd.h>
#include <zlib.h>

#define MB_COMPAS_REPO "VangerXiao/compas-player"
#define MB_SONIX_REPO "VangerXiao/sonix-player"
#define MB_ROCKBOX_REPO "VangerXiao/rockbox"
#define MB_GABAGOOL_REPO "SmallGaps/gabagoolOS"

#define MB_SQUASHFS_MAX (64ull * 1024ull * 1024ull)
#define MB_ZIP_ROCKBOX_MAX (32ull * 1024ull * 1024ull)
#define MB_ZIP_GABAGOOL_MAX (128ull * 1024ull * 1024ull)
#define MB_MIN_IMAGE_BYTES (1u << 20)
#define MB_MAX_IMAGE_BYTES (48u << 20)

#define MB_MAX_TAGS 24
#define MB_VERSION_PARTS 4

static const char * const g_target_names[SHELF_MB_TARGET_COUNT] = {
    "HibyOS",
    "Compas",
    "SonixOS",
    "Rockbox Host",
    "GabagoolOS",
};

static const char * const g_detail_titles[SHELF_MB_TARGET_COUNT] = {
    "HibyOS",
    "Compas",
    "SonixOS",
    "Rockbox",
    "GabagoolOS",
};

static const char * const g_delete_labels[SHELF_MB_TARGET_COUNT] = {
    NULL,
    "删除Compas",
    "删除SonixOS",
    "删除Rockbox",
    "删除GabagoolOS",
};

const char * shelf_mb_target_name(int target)
{
    if (target < 0 || target >= SHELF_MB_TARGET_COUNT) return "";
    return g_target_names[target];
}

const char * shelf_mb_detail_title(int target)
{
    if (target < 0 || target >= SHELF_MB_TARGET_COUNT) return "";
    return g_detail_titles[target];
}

const char * shelf_mb_delete_label(int target)
{
    if (target < 0 || target >= SHELF_MB_TARGET_COUNT) return NULL;
    return g_delete_labels[target];
}

static void set_error(char * err, size_t cap, const char * text)
{
    if (err && cap) snprintf(err, cap, "%s", text ? text : "");
}

static void mb_card_root(char * out, size_t cap)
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

static bool path_exists(const char * path)
{
    struct stat st;
    return path && path[0] && stat(path, &st) == 0;
}

static bool dir_exists(const char * path)
{
    struct stat st;
    return path && path[0] && stat(path, &st) == 0 && S_ISDIR(st.st_mode);
}

static bool read_small_file(const char * path, char * out, size_t cap)
{
    if (!out || cap == 0) return false;
    out[0] = '\0';
    FILE * f = fopen(path, "rb");
    if (!f) return false;
    size_t n = fread(out, 1, cap - 1, f);
    fclose(f);
    out[n] = '\0';
    while (n > 0 && (out[n - 1] == '\n' || out[n - 1] == '\r' ||
                     out[n - 1] == ' ' || out[n - 1] == '\t')) {
        out[--n] = '\0';
    }
    while (*out == ' ' || *out == '\t') memmove(out, out + 1, strlen(out));
    return n > 0;
}

static bool write_small_file(const char * path, const char * text)
{
    FILE * f = fopen(path, "w");
    if (!f) return false;
    bool ok = text && fputs(text, f) >= 0;
    if (ok) ok = fputc('\n', f) != EOF;
    if (ok && fflush(f) != 0) ok = false;
    int fd = fileno(f);
    if (ok && fd >= 0) fsync(fd);
    if (fclose(f) != 0) ok = false;
    return ok;
}

static bool mkdir_p(const char * path)
{
    char tmp[1024];
    if (!path || !path[0] || snprintf(tmp, sizeof(tmp), "%s", path) >= (int) sizeof(tmp)) return false;
    for (char * p = tmp + 1; *p; p++) {
        if (*p != '/') continue;
        *p = '\0';
        if (mkdir(tmp, 0755) != 0 && errno != EEXIST) return false;
        *p = '/';
    }
    if (mkdir(tmp, 0755) != 0 && errno != EEXIST) return false;
    return true;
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

/* ------------------------------------------------------------- versions */

static bool parse_version(const char * text, long out[MB_VERSION_PARTS])
{
    memset(out, 0, sizeof(long) * MB_VERSION_PARTS);
    if (!text) return false;
    const char * p = text;
    while (*p == ' ' || *p == '\t') p++;
    if (*p == 'v' || *p == 'V') p++;
    if (!isdigit((unsigned char) *p)) return false;
    bool any = false;
    for (int i = 0; i < MB_VERSION_PARTS && isdigit((unsigned char) *p); i++) {
        out[i] = strtol(p, (char **) &p, 10);
        any = true;
        if (*p != '.') break;
        p++;
    }
    return any;
}

static int version_cmp(const long a[MB_VERSION_PARTS], const long b[MB_VERSION_PARTS])
{
    for (int i = 0; i < MB_VERSION_PARTS; i++) {
        if (a[i] != b[i]) return a[i] < b[i] ? -1 : 1;
    }
    return 0;
}

static void version_to_text(const long v[MB_VERSION_PARTS], char * out, size_t cap)
{
    int parts = MB_VERSION_PARTS;
    while (parts > 1 && v[parts - 1] == 0) parts--;
    size_t o = 0;
    for (int i = 0; i < parts && o + 1 < cap; i++) {
        int n = snprintf(out + o, cap - o, i ? ".%ld" : "%ld", v[i]);
        if (n <= 0) break;
        o += (size_t) n;
        if (o >= cap) break;
    }
    if (cap) out[cap - 1] = '\0';
}

static void display_version_label(const char * raw, char * out, size_t cap)
{
    if (!out || cap == 0) return;
    out[0] = '\0';
    if (!raw) return;
    const char * p = raw;
    if (*p == 'v' || *p == 'V') p++;
    snprintf(out, cap, "%s", p);
    char * cut = strchr(out, '_');
    if (cut) {
        *cut = '\0';
        const char * suffix = cut + 1;
        if (strcasecmp(suffix, "Mutiboot") == 0) {
            snprintf(out + strlen(out), cap - strlen(out), " Mutiboot");
        } else if (strcasecmp(suffix, "CNEnhanced") == 0) {
            snprintf(out + strlen(out), cap - strlen(out), " CN_Enhanced");
        } else {
            snprintf(out + strlen(out), cap - strlen(out), " %s", suffix);
        }
    }
}

/* ---------------------------------------------------------------- HTTP */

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

static int fetch_release_tags(const char * repo, char tags[][64], int max_tags)
{
    char url[256];
    snprintf(url, sizeof(url), "https://github.com/%s/releases.atom", repo);
    char * body = NULL;
    size_t len = 0;
    if (!http_get_text(url, 15000, 512 * 1024, &body, &len)) return -1;
    int count = 0;
    const char * p = body;
    while (count < max_tags) {
        const char * hit = strstr(p, "/releases/tag/");
        if (!hit) break;
        hit += 14;
        char tag[64];
        size_t n = 0;
        while (*hit && *hit != '"' && *hit != '<' && *hit != '&' &&
               !isspace((unsigned char) *hit) && n + 1 < sizeof(tag)) {
            char c = *hit++;
            if (!(isalnum((unsigned char) c) || c == '.' || c == '_' || c == '-')) break;
            tag[n++] = c;
        }
        tag[n] = '\0';
        p = hit;
        if (n > 0) {
            bool dup = false;
            for (int i = 0; i < count; i++) {
                if (strcmp(tags[i], tag) == 0) { dup = true; break; }
            }
            if (!dup) snprintf(tags[count++], 64, "%s", tag);
        }
    }
    free(body);
    return count;
}

static bool parse_compas_tag(const char * tag, long version[MB_VERSION_PARTS], int * channel)
{
    if (!tag || tag[0] != 'v') return false;
    const char * dash = strchr(tag, '-');
    if (!dash) return false;
    int ch = -1;
    if (strcmp(dash + 1, "multiboot") == 0) ch = 0;
    else if (strcmp(dash + 1, "cn-enhanced") == 0) ch = 1;
    if (ch < 0) return false;
    char num[32];
    size_t n = (size_t) (dash - tag);
    if (n == 0 || n >= sizeof(num)) return false;
    memcpy(num, tag, n);
    num[n] = '\0';
    if (!parse_version(num, version)) return false;
    if (channel) *channel = ch;
    return true;
}

static bool parse_sonix_tag(const char * tag, long version[MB_VERSION_PARTS])
{
    if (!tag || tag[0] != 'v') return false;
    const char * dash = strchr(tag, '-');
    if (!dash || strcmp(dash + 1, "multiboot") != 0) return false;
    char num[32];
    size_t n = (size_t) (dash - tag);
    if (n == 0 || n >= sizeof(num)) return false;
    memcpy(num, tag, n);
    num[n] = '\0';
    return parse_version(num, version);
}

static bool parse_plain_tag(const char * tag, long version[MB_VERSION_PARTS])
{
    if (!tag) return false;
    const char * p = tag;
    if (*p == 'v' || *p == 'V') p++;
    if (!isdigit((unsigned char) *p)) return false;
    return parse_version(tag, version);
}

/* -------------------------------------------------------- local systems */

static void compas_roots(char roots[2][640])
{
    char root[256];
    mb_card_root(root, sizeof(root));
    snprintf(roots[0], 640, "%s/.Firmware/compas", root);
    snprintf(roots[1], 640, "%s/compas", root);
}

static bool compas_rootfs_path(char * out, size_t cap)
{
    char roots[2][640];
    compas_roots(roots);
    for (int i = 0; i < 2; i++) {
        char p[768];
        snprintf(p, sizeof(p), "%s/rootfs.squashfs", roots[i]);
        if (path_exists(p)) {
            snprintf(out, cap, "%s", p);
            return true;
        }
    }
    return false;
}

static void sonix_roots(char roots[2][640])
{
    char root[256];
    mb_card_root(root, sizeof(root));
    snprintf(roots[0], 640, "%s/.Firmware/sonix", root);
    snprintf(roots[1], 640, "%s/sonix", root);
}

static bool sonix_rootfs_path(char * out, size_t cap)
{
    char roots[2][640];
    sonix_roots(roots);
    for (int i = 0; i < 2; i++) {
        char p[768];
        snprintf(p, sizeof(p), "%s/rootfs.squashfs", roots[i]);
        if (path_exists(p)) {
            snprintf(out, cap, "%s", p);
            return true;
        }
    }
    return false;
}

static bool read_manifest_product_version(const char * dir, bool * is_gabagool,
                                          char * version, size_t ver_cap)
{
    if (is_gabagool) *is_gabagool = false;
    if (version && ver_cap) version[0] = '\0';
    char path[1024];
    snprintf(path, sizeof(path), "%s/update/manifest.json", dir);
    FILE * f = fopen(path, "rb");
    if (!f) return false;
    if (fseek(f, 0, SEEK_END) != 0) { fclose(f); return false; }
    long sz = ftell(f);
    if (sz <= 0 || sz > 512 * 1024) { fclose(f); return false; }
    rewind(f);
    char * buf = (char *) malloc((size_t) sz + 1);
    if (!buf) { fclose(f); return false; }
    size_t n = fread(buf, 1, (size_t) sz, f);
    fclose(f);
    buf[n] = '\0';
    /* The manifest starts with product/version; avoid full JSON tree cost. */
    char * purl = strstr(buf, "\"product\"");
    if (purl) {
        char * q = strchr(purl + 9, '"');
        char * q2 = q ? strchr(q + 1, '"') : NULL;
        if (q && q2) {
            char prod[64];
            size_t plen = (size_t) (q2 - q - 1);
            if (plen >= sizeof(prod)) plen = sizeof(prod) - 1;
            memcpy(prod, q + 1, plen);
            prod[plen] = '\0';
            if (is_gabagool && strstr(prod, "Gabagool") != NULL) *is_gabagool = true;
        }
    }
    char * vpos = strstr(buf, "\"version\"");
    if (vpos && version && ver_cap) {
        char * q = strchr(vpos + 9, '"');
        char * q2 = q ? strchr(q + 1, '"') : NULL;
        if (q && q2) {
            size_t vlen = (size_t) (q2 - q - 1);
            if (vlen >= ver_cap) vlen = ver_cap - 1;
            memcpy(version, q + 1, vlen);
            version[vlen] = '\0';
        }
    }
    bool ok = version && version[0] != '\0';
    free(buf);
    return ok;
}

static bool read_rockbox_info_version(const char * dir, char * out, size_t cap)
{
    if (!out || cap == 0) return false;
    out[0] = '\0';
    char path[1024];
    snprintf(path, sizeof(path), "%s/rockbox-info.txt", dir);
    FILE * f = fopen(path, "r");
    if (!f) return false;
    char line[256];
    while (fgets(line, sizeof(line), f)) {
        if (strncmp(line, "Version:", 8) != 0) continue;
        char * p = line + 8;
        while (*p == ' ' || *p == '\t') p++;
        char * nl = strpbrk(p, "\r\n");
        if (nl) *nl = '\0';
        while (*nl == '\0' && nl > p && (nl[-1] == ' ' || nl[-1] == '\t')) *--nl = '\0';
        /* Version is "<hash>-<yymmdd>" or "-<yymmdd>" for exported trees. */
        if (*p == '-') {
            snprintf(out, cap, "%s", p + 1);
        } else {
            char * dash = strchr(p, '-');
            size_t n = dash ? (size_t) (dash - p) : strlen(p);
            if (n >= cap) n = cap - 1;
            memcpy(out, p, n);
            out[n] = '\0';
        }
        fclose(f);
        return out[0] != '\0';
    }
    fclose(f);
    return false;
}

#ifndef HOST_PREVIEW
static bool mount_squashfs_ro(const char * image, char * loopdev, size_t loop_cap,
                              char * mnt, size_t mnt_cap)
{
    if (loopdev && loop_cap) loopdev[0] = '\0';
    if (mnt && mnt_cap) mnt[0] = '\0';
    FILE * p = popen("losetup -f 2>/dev/null", "r");
    if (!p) return false;
    char ld[64] = "";
    if (!fgets(ld, sizeof(ld), p)) ld[0] = '\0';
    int prc = pclose(p);
    if (prc != 0 || strncmp(ld, "/dev/loop", 9) != 0) return false;
    char * nl = strpbrk(ld, "\r\n");
    if (nl) *nl = '\0';
    char cmd[1024];
    snprintf(cmd, sizeof(cmd), "losetup '%s' '%s' >/dev/null 2>&1", ld, image);
    if (system(cmd) != 0) return false;
    char mount_dir[96];
    snprintf(mount_dir, sizeof(mount_dir), "/tmp/shelf_mb_%d", (int) getpid());
    mkdir(mount_dir, 0755);
    if (mount(ld, mount_dir, "squashfs", MS_RDONLY | MS_NOSUID | MS_NODEV, NULL) != 0) {
        snprintf(cmd, sizeof(cmd), "losetup -d '%s' >/dev/null 2>&1", ld);
        (void) system(cmd);
        rmdir(mount_dir);
        return false;
    }
    if (loopdev) snprintf(loopdev, loop_cap, "%s", ld);
    if (mnt) snprintf(mnt, mnt_cap, "%s", mount_dir);
    return true;
}

static void unmount_squashfs(const char * loopdev, const char * mnt)
{
    if (mnt && mnt[0]) {
        umount2(mnt, MNT_DETACH);
        rmdir(mnt);
    }
    if (loopdev && loopdev[0]) {
        char cmd[128];
        snprintf(cmd, sizeof(cmd), "losetup -d '%s' >/dev/null 2>&1", loopdev);
        (void) system(cmd);
    }
}
#endif

static bool scan_compas_binary_version(const char * path, char * out, size_t cap)
{
    if (!out || cap < 8) return false;
    out[0] = '\0';
    FILE * f = fopen(path, "rb");
    if (!f) return false;
    const size_t CHUNK = 256 * 1024;
    const size_t OVERLAP = 96;
    char * buf = (char *) malloc(CHUNK + OVERLAP + 1);
    if (!buf) { fclose(f); return false; }
    size_t keep = 0;
    bool found = false;
    for (;;) {
        size_t n = fread(buf + keep, 1, CHUNK, f);
        if (n == 0) break;
        size_t total = keep + n;
        buf[total] = '\0';
        const char * suffix = NULL;
        for (size_t i = 0; i + 9 < total && !found; i++) {
            if (memcmp(buf + i, "_Mutiboot", 9) == 0) suffix = "_Mutiboot";
            else if (memcmp(buf + i, "_CNEnhanced", 11) == 0) suffix = "_CNEnhanced";
            if (!suffix) continue;
            size_t slen = strlen(suffix);
            if (i + slen > total) continue;
            const char * start = buf + i;
            while (start > buf && (isdigit((unsigned char) start[-1]) || start[-1] == '.')) start--;
            if (start > buf && (start[-1] == 'v' || start[-1] == 'V')) start--;
            size_t vlen = (size_t) ((buf + i) - start);
            /* require at least one digit and one dot, and a printable lead */
            bool has_digit = false, has_dot = false;
            for (size_t k = 0; k < vlen; k++) {
                if (isdigit((unsigned char) start[k])) has_digit = true;
                if (start[k] == '.') has_dot = true;
            }
            if (!has_digit || !has_dot || vlen > 32) continue;
            int written;
            if (*start == 'v' || *start == 'V')
                written = snprintf(out, cap, "%.*s%.*s", (int) vlen, start, (int) slen, suffix);
            else
                written = snprintf(out, cap, "v%.*s%.*s", (int) vlen, start, (int) slen, suffix);
            if (written > 0) found = true;
        }
        if (found) break;
        if (total >= OVERLAP) {
            memmove(buf, buf + total - OVERLAP, OVERLAP);
            keep = OVERLAP;
        } else {
            keep = total;
        }
    }
    free(buf);
    fclose(f);
    return found;
}

static bool read_sonix_system_info(const char * path, char * out, size_t cap)
{
    if (!out || cap == 0) return false;
    out[0] = '\0';
    char buf[1024];
    if (!read_small_file(path, buf, sizeof(buf))) return false;
    cJSON * root = cJSON_Parse(buf);
    if (!root) return false;
    const cJSON * item = cJSON_GetObjectItemCaseSensitive(root, "OS_version");
    if (!cJSON_IsString(item)) item = cJSON_GetObjectItemCaseSensitive(root, "os_version");
    bool ok = cJSON_IsString(item) && item->valuestring && item->valuestring[0];
    if (ok) snprintf(out, cap, "%s", item->valuestring);
    cJSON_Delete(root);
    return ok;
}

static bool read_compas_version(const char * rootfs, char * out, size_t cap)
{
    if (!out || cap == 0) return false;
    out[0] = '\0';
#ifndef HOST_PREVIEW
    char loopdev[64], mnt[96];
    if (mount_squashfs_ro(rootfs, loopdev, sizeof(loopdev), mnt, sizeof(mnt))) {
        char bin[512];
        snprintf(bin, sizeof(bin), "%s/usr/bin/compas_player", mnt);
        bool ok = scan_compas_binary_version(bin, out, cap);
        unmount_squashfs(loopdev, mnt);
        if (ok) return true;
    }
#else
    (void) rootfs;
#endif
    return false;
}

static bool read_sonix_version(const char * rootfs, char * out, size_t cap)
{
    if (!out || cap == 0) return false;
    out[0] = '\0';
#ifndef HOST_PREVIEW
    char loopdev[64], mnt[96];
    if (mount_squashfs_ro(rootfs, loopdev, sizeof(loopdev), mnt, sizeof(mnt))) {
        char path[512];
        snprintf(path, sizeof(path), "%s/usr/resource/sonix/components/system-info.json", mnt);
        bool ok = read_sonix_system_info(path, out, cap);
        unmount_squashfs(loopdev, mnt);
        if (ok) return true;
    }
#else
    (void) rootfs;
#endif
    return false;
}

static bool read_hiby_version(char * out, size_t cap)
{
    if (!out || cap == 0) return false;
    snprintf(out, cap, "2.0");
    const char * paths[] = { "/usr/resource/config.json", "/opt/shelf/usr/resource/config.json" };
    for (size_t i = 0; i < sizeof(paths) / sizeof(paths[0]); i++) {
        FILE * f = fopen(paths[i], "rb");
        if (!f) continue;
        char buf[8192];
        size_t n = fread(buf, 1, sizeof(buf) - 1, f);
        fclose(f);
        buf[n] = '\0';
        cJSON * root = cJSON_Parse(buf);
        if (!root) continue;
        bool ok = false;
        const cJSON * item;
        cJSON_ArrayForEach(item, root) {
            const cJSON * type = cJSON_GetObjectItemCaseSensitive(item, "type");
            if (!cJSON_IsString(type) || strcmp(type->valuestring, "product") != 0) continue;
            const cJSON * ver = cJSON_GetObjectItemCaseSensitive(item, "version");
            if (cJSON_IsString(ver) && ver->valuestring && ver->valuestring[0]) {
                snprintf(out, cap, "%s", ver->valuestring);
                ok = true;
                break;
            }
        }
        cJSON_Delete(root);
        if (ok) return true;
    }
    return true;
}

static bool dir_looks_like_gabagool(const char * dir, char * version, size_t ver_cap)
{
    bool is_gb = false;
    char ver[64] = "";
    read_manifest_product_version(dir, &is_gb, ver, sizeof(ver));
    if (is_gb && version && ver_cap) snprintf(version, ver_cap, "%s", ver);
    return is_gb;
}

bool shelf_mb_is_installed(int target)
{
    char root[256];
    mb_card_root(root, sizeof(root));
    switch (target) {
    case SHELF_MB_HIBY:
        return true;
    case SHELF_MB_COMPAS: {
        char p[768];
        return compas_rootfs_path(p, sizeof(p));
    }
    case SHELF_MB_SONIX: {
        char p[768];
        return sonix_rootfs_path(p, sizeof(p));
    }
    case SHELF_MB_ROCKBOX: {
        char p[1024];
        snprintf(p, sizeof(p), "%s/.Firmware/rockbox", root);
        if (dir_exists(p)) return true;
        snprintf(p, sizeof(p), "%s/.rockbox", root);
        if (dir_exists(p) && !dir_looks_like_gabagool(p, NULL, 0)) return true;
        return false;
    }
    case SHELF_MB_GABAGOOL: {
        char p[1024];
        snprintf(p, sizeof(p), "%s/.Firmware/gabagool", root);
        if (dir_exists(p)) return true;
        snprintf(p, sizeof(p), "%s/.rockbox", root);
        return dir_exists(p) && dir_looks_like_gabagool(p, NULL, 0);
    }
    default:
        return false;
    }
}

bool shelf_mb_local_info(int target, shelf_mb_local_t * out)
{
    if (!out) return false;
    memset(out, 0, sizeof(*out));
    char root[256];
    mb_card_root(root, sizeof(root));
    switch (target) {
    case SHELF_MB_HIBY: {
        out->installed = true;
        read_hiby_version(out->version, sizeof(out->version));
        snprintf(out->raw, sizeof(out->raw), "%s", out->version);
        return true;
    }
    case SHELF_MB_COMPAS: {
        char rootfs[768];
        if (!compas_rootfs_path(rootfs, sizeof(rootfs))) return false;
        out->installed = true;
        char sidecar[800];
        char * slash = strrchr(rootfs, '/');
        if (slash) {
            snprintf(sidecar, sizeof(sidecar), "%.*s/.shelf-version", (int) (slash - rootfs), rootfs);
            if (!read_small_file(sidecar, out->raw, sizeof(out->raw))) out->raw[0] = '\0';
        }
        if (!out->raw[0]) read_compas_version(rootfs, out->raw, sizeof(out->raw));
        out->channel = (strstr(out->raw, "CNEnhanced") || strstr(out->raw, "CN_Enhanced")) ? 1 : 0;
        if (out->raw[0]) display_version_label(out->raw, out->version, sizeof(out->version));
        else snprintf(out->version, sizeof(out->version), "未知");
        return true;
    }
    case SHELF_MB_SONIX: {
        char rootfs[768];
        if (!sonix_rootfs_path(rootfs, sizeof(rootfs))) return false;
        out->installed = true;
        char sidecar[800];
        char * slash = strrchr(rootfs, '/');
        if (slash) {
            snprintf(sidecar, sizeof(sidecar), "%.*s/.shelf-version", (int) (slash - rootfs), rootfs);
            if (!read_small_file(sidecar, out->raw, sizeof(out->raw))) out->raw[0] = '\0';
        }
        if (!out->raw[0]) read_sonix_version(rootfs, out->raw, sizeof(out->raw));
        if (out->raw[0]) display_version_label(out->raw, out->version, sizeof(out->version));
        else snprintf(out->version, sizeof(out->version), "未知");
        out->channel = 0;
        return true;
    }
    case SHELF_MB_ROCKBOX: {
        char dir[1024];
        snprintf(dir, sizeof(dir), "%s/.Firmware/rockbox", root);
        bool legacy_gb = false;
        if (!dir_exists(dir)) {
            snprintf(dir, sizeof(dir), "%s/.rockbox", root);
            if (!dir_exists(dir)) return false;
            if (dir_looks_like_gabagool(dir, NULL, 0)) return false;
            legacy_gb = true;
        }
        (void) legacy_gb;
        out->installed = true;
        char sidecar[1088];
        snprintf(sidecar, sizeof(sidecar), "%s/.shelf-version", dir);
        if (!read_small_file(sidecar, out->version, sizeof(out->version)) &&
            !read_rockbox_info_version(dir, out->version, sizeof(out->version))) {
            snprintf(out->version, sizeof(out->version), "未知");
        }
        snprintf(out->raw, sizeof(out->raw), "%s", out->version);
        return true;
    }
    case SHELF_MB_GABAGOOL: {
        char dir[1024];
        snprintf(dir, sizeof(dir), "%s/.Firmware/gabagool", root);
        if (!dir_exists(dir)) {
            snprintf(dir, sizeof(dir), "%s/.rockbox", root);
            if (!dir_exists(dir) || !dir_looks_like_gabagool(dir, NULL, 0)) return false;
        }
        out->installed = true;
        char ver[64] = "";
        if (!read_manifest_product_version(dir, NULL, ver, sizeof(ver)) || !ver[0]) {
            char sidecar[1088];
            snprintf(sidecar, sizeof(sidecar), "%s/.shelf-version", dir);
            read_small_file(sidecar, ver, sizeof(ver));
        }
        if (ver[0]) snprintf(out->version, sizeof(out->version), "%s", ver);
        else snprintf(out->version, sizeof(out->version), "未知");
        snprintf(out->raw, sizeof(out->raw), "%s", out->version);
        return true;
    }
    default:
        return false;
    }
}

/* ------------------------------------------------------------ check */

static void fill_release_urls(shelf_mb_candidate_t * c, const char * repo)
{
    snprintf(c->asset_url, sizeof(c->asset_url),
             "https://github.com/%s/releases/download/%s/%s",
             repo, c->tag, c->asset_name);
    snprintf(c->sums_url, sizeof(c->sums_url),
             "https://github.com/%s/releases/download/%s/SHA256SUMS",
             repo, c->tag);
}

static int check_compas(bool installed, int installed_channel, const char * installed_version,
                        shelf_mb_candidate_t * out, int max_out, bool * up_to_date,
                        char * err, size_t err_cap)
{
    if (up_to_date) *up_to_date = false;
    char tags[MB_MAX_TAGS][64];
    int ntags = fetch_release_tags(MB_COMPAS_REPO, tags, MB_MAX_TAGS);
    if (ntags <= 0) {
        set_error(err, err_cap, "获取版本信息失败，请检查网络连接。");
        return -1;
    }
    bool have[2] = { false, false };
    long best[2][MB_VERSION_PARTS];
    char best_tag[2][64] = { "", "" };
    memset(best, 0, sizeof(best));
    for (int i = 0; i < ntags; i++) {
        long v[MB_VERSION_PARTS];
        int ch = 0;
        if (!parse_compas_tag(tags[i], v, &ch)) continue;
        if (!have[ch] || version_cmp(v, best[ch]) > 0) {
            have[ch] = true;
            memcpy(best[ch], v, sizeof(v));
            snprintf(best_tag[ch], sizeof(best_tag[ch]), "%s", tags[i]);
        }
    }
    if (!have[0] && !have[1]) {
        set_error(err, err_cap, "没有可用的 Compas 版本");
        return -1;
    }
    long inst[MB_VERSION_PARTS];
    bool inst_ok = installed && parse_version(installed_version, inst);
    if (installed) {
        int ch = installed_channel == 1 ? 1 : 0;
        if (ch == 0 && installed_version && strstr(installed_version, "CN") &&
            (strstr(installed_version, "Enhanced") || strstr(installed_version, "CN_")))
            ch = 1;
        if (!have[ch]) {
            int other = ch ^ 1;
            if (have[other]) ch = other;
        }
        if (!have[ch]) {
            set_error(err, err_cap, "没有可用的 Compas 版本");
            return -1;
        }
        if (inst_ok && version_cmp(inst, best[ch]) >= 0) {
            if (up_to_date) *up_to_date = true;
            return 0;
        }
        /* unknown installed version: offer latest */
        if (!inst_ok && out && max_out > 0) {
            memset(out, 0, sizeof(*out));
            out->target = SHELF_MB_COMPAS;
            out->channel = ch;
            version_to_text(best[ch], out->version, sizeof(out->version));
            snprintf(out->label, sizeof(out->label), "%s %s", out->version,
                     ch ? "CN_Enhanced" : "Mutiboot");
            snprintf(out->tag, sizeof(out->tag), "%s", best_tag[ch]);
            snprintf(out->asset_name, sizeof(out->asset_name), "%s",
                     ch ? "compas-r1-cn-enhanced.squashfs" : "compas-r1-multiboot.squashfs");
            fill_release_urls(out, MB_COMPAS_REPO);
            return 1;
        }
        if (out && max_out > 0) {
            memset(out, 0, sizeof(*out));
            out->target = SHELF_MB_COMPAS;
            out->channel = ch;
            version_to_text(best[ch], out->version, sizeof(out->version));
            snprintf(out->label, sizeof(out->label), "%s %s", out->version,
                     ch ? "CN_Enhanced" : "Mutiboot");
            snprintf(out->tag, sizeof(out->tag), "%s", best_tag[ch]);
            snprintf(out->asset_name, sizeof(out->asset_name), "%s",
                     ch ? "compas-r1-cn-enhanced.squashfs" : "compas-r1-multiboot.squashfs");
            fill_release_urls(out, MB_COMPAS_REPO);
            return 1;
        }
        return 0;
    }
    int count = 0;
    for (int ch = 0; ch < 2 && count < max_out; ch++) {
        if (!have[ch]) continue;
        shelf_mb_candidate_t * c = &out[count++];
        memset(c, 0, sizeof(*c));
        c->target = SHELF_MB_COMPAS;
        c->channel = ch;
        version_to_text(best[ch], c->version, sizeof(c->version));
        snprintf(c->label, sizeof(c->label), "%s %s", c->version,
                 ch ? "CN_Enhanced" : "Mutiboot");
        snprintf(c->tag, sizeof(c->tag), "%s", best_tag[ch]);
        snprintf(c->asset_name, sizeof(c->asset_name), "%s",
                 ch ? "compas-r1-cn-enhanced.squashfs" : "compas-r1-multiboot.squashfs");
        fill_release_urls(c, MB_COMPAS_REPO);
    }
    return count;
}

static int check_sonix(bool installed, const char * installed_version,
                       shelf_mb_candidate_t * out, int max_out, bool * up_to_date,
                       char * err, size_t err_cap)
{
    if (up_to_date) *up_to_date = false;
    char tags[MB_MAX_TAGS][64];
    int ntags = fetch_release_tags(MB_SONIX_REPO, tags, MB_MAX_TAGS);
    if (ntags <= 0) {
        set_error(err, err_cap, "获取版本信息失败，请检查网络连接。");
        return -1;
    }
    bool have = false;
    long best[MB_VERSION_PARTS];
    char best_tag[64] = "";
    for (int i = 0; i < ntags; i++) {
        long v[MB_VERSION_PARTS];
        if (!parse_sonix_tag(tags[i], v)) continue;
        if (!have || version_cmp(v, best) > 0) {
            have = true;
            memcpy(best, v, sizeof(v));
            snprintf(best_tag, sizeof(best_tag), "%s", tags[i]);
        }
    }
    if (!have) {
        set_error(err, err_cap, "没有可用的 SonixOS 版本");
        return -1;
    }
    if (installed) {
        long inst[MB_VERSION_PARTS];
        if (parse_version(installed_version, inst) && version_cmp(inst, best) >= 0) {
            if (up_to_date) *up_to_date = true;
            return 0;
        }
    }
    if (!out || max_out <= 0) return 0;
    memset(out, 0, sizeof(*out));
    out->target = SHELF_MB_SONIX;
    out->channel = 0;
    version_to_text(best, out->version, sizeof(out->version));
    snprintf(out->label, sizeof(out->label), "%s Mutiboot", out->version);
    snprintf(out->tag, sizeof(out->tag), "%s", best_tag);
    snprintf(out->asset_name, sizeof(out->asset_name), "sonix-r1-multiboot.squashfs");
    fill_release_urls(out, MB_SONIX_REPO);
    return 1;
}

static int check_rockbox(bool installed, const char * installed_version,
                         shelf_mb_candidate_t * out, int max_out, bool * up_to_date,
                         char * err, size_t err_cap)
{
    if (up_to_date) *up_to_date = false;
    char tags[MB_MAX_TAGS][64];
    int ntags = fetch_release_tags(MB_ROCKBOX_REPO, tags, MB_MAX_TAGS);
    if (ntags <= 0) {
        set_error(err, err_cap, "获取版本信息失败，请检查网络连接。");
        return -1;
    }
    char version[64] = "";
    char tag[64] = "";
    for (int i = 0; i < ntags; i++) {
        if (strncmp(tags[i], "mutiboot-", 9) == 0 && tags[i][9]) {
            snprintf(tag, sizeof(tag), "%s", tags[i]);
            snprintf(version, sizeof(version), "%s", tags[i] + 9);
            break;
        }
    }
    if (!version[0]) {
        set_error(err, err_cap, "没有可用的 Rockbox 多启动版本");
        return -1;
    }
    if (installed && installed_version &&
        strcasecmp(installed_version, version) == 0) {
        if (up_to_date) *up_to_date = true;
        return 0;
    }
    if (!out || max_out <= 0) return 0;
    memset(out, 0, sizeof(*out));
    out->target = SHELF_MB_ROCKBOX;
    out->channel = 0;
    snprintf(out->version, sizeof(out->version), "%s", version);
    snprintf(out->label, sizeof(out->label), "%s", version);
    snprintf(out->tag, sizeof(out->tag), "%s", tag);
    snprintf(out->asset_name, sizeof(out->asset_name), "rockbox-hibyr1-mutiboot.zip");
    fill_release_urls(out, MB_ROCKBOX_REPO);
    return 1;
}

static int check_gabagool(bool installed, const char * installed_version,
                          shelf_mb_candidate_t * out, int max_out, bool * up_to_date,
                          char * err, size_t err_cap)
{
    if (up_to_date) *up_to_date = false;
    char tags[MB_MAX_TAGS][64];
    int ntags = fetch_release_tags(MB_GABAGOOL_REPO, tags, MB_MAX_TAGS);
    if (ntags <= 0) {
        set_error(err, err_cap, "获取版本信息失败，请检查网络连接。");
        return -1;
    }
    bool have = false;
    long best[MB_VERSION_PARTS];
    char best_tag[64] = "";
    char best_ver[64] = "";
    for (int i = 0; i < ntags; i++) {
        long v[MB_VERSION_PARTS];
        if (!parse_plain_tag(tags[i], v)) continue;
        if (!have || version_cmp(v, best) > 0) {
            have = true;
            memcpy(best, v, sizeof(v));
            snprintf(best_tag, sizeof(best_tag), "%s", tags[i]);
            snprintf(best_ver, sizeof(best_ver), "%s", tags[i][0] == 'v' || tags[i][0] == 'V' ? tags[i] + 1 : tags[i]);
        }
    }
    if (!have) {
        set_error(err, err_cap, "没有可用的 GabagoolOS 版本");
        return -1;
    }
    if (installed) {
        long inst[MB_VERSION_PARTS];
        if (parse_version(installed_version, inst) && version_cmp(inst, best) >= 0) {
            if (up_to_date) *up_to_date = true;
            return 0;
        }
    }
    if (!out || max_out <= 0) return 0;
    memset(out, 0, sizeof(*out));
    out->target = SHELF_MB_GABAGOOL;
    out->channel = 0;
    snprintf(out->version, sizeof(out->version), "%s", best_ver);
    snprintf(out->label, sizeof(out->label), "%s", best_ver);
    snprintf(out->tag, sizeof(out->tag), "%s", best_tag);
    snprintf(out->asset_name, sizeof(out->asset_name),
             "GabagoolOS-%s-HiBy-R1.zip", best_ver);
    fill_release_urls(out, MB_GABAGOOL_REPO);
    return 1;
}

int shelf_mb_check(int target, bool installed, int installed_channel,
                   const char * installed_version,
                   shelf_mb_candidate_t * out, int max_out,
                   bool * out_up_to_date, char * err, size_t err_cap)
{
    if (out_up_to_date) *out_up_to_date = false;
    if (err && err_cap) err[0] = '\0';
    if (target < 0 || target >= SHELF_MB_TARGET_COUNT) {
        set_error(err, err_cap, "未知系统");
        return -1;
    }
    if (target == SHELF_MB_HIBY) {
        if (out_up_to_date) *out_up_to_date = true;
        return 0;
    }
    if (out && max_out > 0) memset(out, 0, sizeof(*out) * (size_t) max_out);
    switch (target) {
    case SHELF_MB_COMPAS:
        return check_compas(installed, installed_channel, installed_version,
                            out, max_out, out_up_to_date, err, err_cap);
    case SHELF_MB_SONIX:
        return check_sonix(installed, installed_version, out, max_out,
                           out_up_to_date, err, err_cap);
    case SHELF_MB_ROCKBOX:
        return check_rockbox(installed, installed_version, out, max_out,
                             out_up_to_date, err, err_cap);
    case SHELF_MB_GABAGOOL:
        return check_gabagool(installed, installed_version, out, max_out,
                              out_up_to_date, err, err_cap);
    default:
        return -1;
    }
}

/* --------------------------------------------------------- download/install */

typedef struct {
    shelf_mb_progress_cb_t cb;
    void * user;
} mb_progress_ctx_t;

static void http_progress_bridge(size_t received, size_t total, void * user)
{
    mb_progress_ctx_t * ctx = (mb_progress_ctx_t *) user;
    if (ctx && ctx->cb) ctx->cb((uint64_t) received, (uint64_t) total, "download", ctx->user);
}

static bool download_candidates(const char * url, const char * dest, size_t max_bytes,
                                shelf_mb_progress_cb_t progress, void * user)
{
    if (progress) progress(0, 0, "prepare", user);
    char cands[6][768];
    int nc = shelf_ui_github_url_candidates(url, cands, 6);
    mb_progress_ctx_t ctx = { progress, user };
    for (int i = 0; i < nc; i++) {
        if (!cands[i][0]) continue;
        shelf_log("multiboot: downloading via %.120s", cands[i]);
        if (shelf_http_download(cands[i], dest, max_bytes, NULL, 0,
                                http_progress_bridge, &ctx, NULL))
            return true;
    }
    return false;
}

static bool parse_sums_for_asset(const char * text, size_t len,
                                 const char * asset_name, char out_hex[65])
{
    out_hex[0] = '\0';
    const char * p = text;
    const char * end = text + len;
    while (p < end) {
        const char * line = p;
        const char * nl = memchr(p, '\n', (size_t) (end - p));
        p = nl ? nl + 1 : end;
        while (line < p && (*line == ' ' || *line == '\t')) line++;
        if ((size_t) (p - line) < 66) continue;
        bool hex_ok = true;
        char hex[65];
        for (int i = 0; i < 64; i++) {
            unsigned char c = (unsigned char) line[i];
            if (!isxdigit(c)) { hex_ok = false; break; }
            hex[i] = (char) tolower(c);
        }
        if (!hex_ok) continue;
        hex[64] = '\0';
        const char * q = line + 64;
        while (q < p && (*q == ' ' || *q == '\t' || *q == '*')) q++;
        const char * name_end = q;
        while (name_end < p && *name_end != '\r' && *name_end != '\n' &&
               *name_end != ' ' && *name_end != '\t') name_end++;
        size_t nlen = (size_t) (name_end - q);
        if (nlen == strlen(asset_name) && memcmp(q, asset_name, nlen) == 0) {
            snprintf(out_hex, 65, "%s", hex);
            return true;
        }
    }
    return false;
}

static bool fetch_expected_sha(const shelf_mb_candidate_t * c, char out_hex[65],
                               char * err, size_t err_cap)
{
    out_hex[0] = '\0';
    char * body = NULL;
    size_t len = 0;
    if (!http_get_text(c->sums_url, 15000, 64 * 1024, &body, &len)) {
        set_error(err, err_cap, "无法获取校验信息，请检查网络连接。");
        return false;
    }
    bool ok = parse_sums_for_asset(body, len, c->asset_name, out_hex);
    free(body);
    if (!ok) set_error(err, err_cap, "校验信息不完整");
    return ok;
}

static bool copy_file_durable(const char * from, const char * to,
                              char * err, size_t err_cap)
{
    int in = open(from, O_RDONLY | O_CLOEXEC);
    if (in < 0) {
        set_error(err, err_cap, "无法读取下载的更新包");
        return false;
    }
    int out = open(to, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0644);
    if (out < 0) {
        close(in);
        set_error(err, err_cap, "无法写入存储卡");
        return false;
    }
    char buf[64 * 1024];
    bool ok = true;
    for (;;) {
        ssize_t n = read(in, buf, sizeof(buf));
        if (n == 0) break;
        if (n < 0) {
            if (errno == EINTR) continue;
            ok = false;
            break;
        }
        ssize_t done = 0;
        while (done < n) {
            ssize_t w = write(out, buf + done, (size_t) (n - done));
            if (w <= 0) {
                if (w < 0 && errno == EINTR) continue;
                ok = false;
                break;
            }
            done += w;
        }
        if (!ok) break;
    }
    if (ok && fsync(out) != 0) ok = false;
    if (close(out) != 0) ok = false;
    close(in);
    if (!ok) {
        unlink(to);
        set_error(err, err_cap, "写入更新包失败");
    }
    return ok;
}

static bool validate_squashfs(const char * path, char * err, size_t err_cap)
{
    struct stat st;
    if (stat(path, &st) != 0 || !S_ISREG(st.st_mode)) {
        set_error(err, err_cap, "更新包不可读");
        return false;
    }
    if ((uint64_t) st.st_size < MB_MIN_IMAGE_BYTES ||
        (uint64_t) st.st_size > MB_MAX_IMAGE_BYTES) {
        set_error(err, err_cap, "更新包大小异常");
        return false;
    }
    FILE * f = fopen(path, "rb");
    if (!f) {
        set_error(err, err_cap, "更新包不可读");
        return false;
    }
    uint8_t magic[4] = {0};
    size_t n = fread(magic, 1, 4, f);
    fclose(f);
    if (n != 4 || memcmp(magic, "hsqs", 4) != 0) {
        set_error(err, err_cap, "不是有效的系统镜像");
        return false;
    }
    return true;
}

static bool target_rootfs_dir(int target, char * dir, size_t cap, bool create)
{
    char root[256];
    mb_card_root(root, sizeof(root));
    char roots[2][640];
    if (target == SHELF_MB_COMPAS) compas_roots(roots);
    else if (target == SHELF_MB_SONIX) sonix_roots(roots);
    else return false;
    for (int i = 0; i < 2; i++) {
        if (!dir_exists(roots[i])) continue;
        char rf[800];
        snprintf(rf, sizeof(rf), "%s/rootfs.squashfs", roots[i]);
        if (path_exists(rf) || create) {
            snprintf(dir, cap, "%s", roots[i]);
            return true;
        }
    }
    if (!create) return false;
    snprintf(dir, cap, "%s", roots[0]);
    return mkdir_p(dir);
}

static bool install_squashfs_candidate(const shelf_mb_candidate_t * c,
                                       const char * source,
                                       char * err, size_t err_cap)
{
    char dir[640];
    if (!target_rootfs_dir(c->target, dir, sizeof(dir), true)) {
        set_error(err, err_cap, "无法创建系统目录");
        return false;
    }
    char target[768], temp[800], previous[800], sidecar[800];
    snprintf(target, sizeof(target), "%s/rootfs.squashfs", dir);
    snprintf(temp, sizeof(temp), "%s.new", target);
    snprintf(previous, sizeof(previous), "%s.previous", target);
    if (!copy_file_durable(source, temp, err, err_cap)) return false;
    bool had_old = path_exists(target);
    if (had_old) {
        unlink(previous);
        if (rename(target, previous) != 0) {
            unlink(temp);
            set_error(err, err_cap, "无法备份当前系统");
            return false;
        }
    }
    if (rename(temp, target) != 0) {
        unlink(temp);
        if (had_old) (void) rename(previous, target);
        set_error(err, err_cap, "无法替换系统镜像");
        return false;
    }
    if (c->target == SHELF_MB_COMPAS)
        snprintf(sidecar, sizeof(sidecar), "%s/.shelf-version", dir);
    else
        snprintf(sidecar, sizeof(sidecar), "%s/.shelf-version", dir);
    char raw[80];
    if (c->target == SHELF_MB_COMPAS) {
        snprintf(raw, sizeof(raw), "v%s_%s", c->version,
                 c->channel == 1 ? "CNEnhanced" : "Mutiboot");
    } else {
        snprintf(raw, sizeof(raw), "%s_Mutiboot", c->version);
    }
    write_small_file(sidecar, raw);
    int dfd = open(dir, O_RDONLY | O_DIRECTORY | O_CLOEXEC);
    if (dfd >= 0) { (void) fsync(dfd); close(dfd); }
    sync();
    return true;
}

/* ------------------------------------------------------------ zip extract */

static void mkdir_parent(const char * path)
{
    char tmp[1200];
    if (snprintf(tmp, sizeof(tmp), "%s", path) >= (int) sizeof(tmp)) return;
    char * sl = strrchr(tmp, '/');
    if (!sl || sl == tmp) return;
    *sl = '\0';
    for (char * p = tmp + 1; *p; p++) {
        if (*p != '/') continue;
        *p = '\0';
        mkdir(tmp, 0755);
        *p = '/';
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

static bool extract_rockbox_tree_zip(const char * zip_path, const char * dest_root,
                                     char * err, size_t err_cap)
{
    FILE * f = fopen(zip_path, "rb");
    if (!f) {
        set_error(err, err_cap, "无法打开资源包");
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
    if (eocd < 0) { free(tail); fclose(f); set_error(err, err_cap, "资源包格式错误"); return false; }
    uint32_t cd_size = le32(tail + eocd + 12);
    uint32_t cd_off = le32(tail + eocd + 16);
    free(tail);
    if (cd_size == 0 || cd_size > 4 * 1024 * 1024 || (uint64_t) cd_off + cd_size > fsize) {
        fclose(f);
        set_error(err, err_cap, "资源包格式错误");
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
    const uint32_t MAX_COMP = 64u * 1024u * 1024u;
    const uint32_t MAX_UNCOMP = 96u * 1024u * 1024u;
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
        const char * rel = name + 9; /* strip ".rockbox/" */
        if (!rel[0]) continue;
        char dest[1200], tmp[1240];
        if (snprintf(dest, sizeof(dest), "%s/%s", dest_root, rel) >= (int) sizeof(dest)) {
            ok = false;
            break;
        }
        if (strcmp(rel, "rockbox.r1") == 0) saw_binary = true;
        mkdir_parent(dest);
        if (snprintf(tmp, sizeof(tmp), "%s.tmp", dest) >= (int) sizeof(tmp)) {
            ok = false;
            break;
        }
        if ((uint64_t) local_off + 30 > fsize || fseek(f, (long) local_off, SEEK_SET) != 0) {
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
        if (data_off + comp_size > fsize || comp_size > MAX_COMP || uncomp_size > MAX_UNCOMP) {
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
            if (inflateInit2(&zs, -MAX_WBITS) != Z_OK) ok = false;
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
        set_error(err, err_cap, "校验失败，请重试。");
        return false;
    }
    shelf_log("multiboot: extracted %d files into %s", extracted, dest_root);
    return true;
}

static bool install_zip_candidate(const shelf_mb_candidate_t * c,
                                  const char * zip_path, const char * dest_dir,
                                  shelf_mb_progress_cb_t progress, void * user,
                                  char * err, size_t err_cap)
{
    if (!mkdir_p(dest_dir)) {
        set_error(err, err_cap, "无法创建系统目录");
        return false;
    }
    if (progress) progress(1, 100, "verify", user);
    if (!extract_rockbox_tree_zip(zip_path, dest_dir, err, err_cap)) return false;
    char sidecar[1200];
    snprintf(sidecar, sizeof(sidecar), "%s/.shelf-version", dest_dir);
    write_small_file(sidecar, c->version);
    sync();
    return true;
}

static const char * mb_target_key(int target)
{
    switch (target) {
    case SHELF_MB_COMPAS: return "compas";
    case SHELF_MB_SONIX: return "sonix";
    case SHELF_MB_ROCKBOX: return "rockbox";
    case SHELF_MB_GABAGOOL: return "gabagool";
    default: return "hiby";
    }
}

bool shelf_mb_install(const shelf_mb_candidate_t * c,
                      shelf_mb_progress_cb_t progress, void * user,
                      char * err, size_t err_cap)
{
    if (!c) {
        set_error(err, err_cap, "没有可用的更新");
        return false;
    }
    if (err && err_cap) err[0] = '\0';
    char tmp_name[96], tmp_path[768];
    snprintf(tmp_name, sizeof(tmp_name), "mb-%s.part", mb_target_key(c->target));
    if (!shelf_storage_app_file("settings", tmp_name, tmp_path, sizeof(tmp_path))) {
        set_error(err, err_cap, "无法准备临时目录");
        return false;
    }
    unlink(tmp_path);
    char expected_sha[65] = "";
    if (!fetch_expected_sha(c, expected_sha, err, err_cap)) return false;
    size_t max_bytes = MB_SQUASHFS_MAX;
    if (c->target == SHELF_MB_ROCKBOX) max_bytes = MB_ZIP_ROCKBOX_MAX;
    else if (c->target == SHELF_MB_GABAGOOL) max_bytes = MB_ZIP_GABAGOOL_MAX;
    if (!download_candidates(c->asset_url, tmp_path, max_bytes, progress, user)) {
        unlink(tmp_path);
        set_error(err, err_cap, "下载更新包失败，请检查网络连接。");
        return false;
    }
    if (progress) progress(0, 0, "verify", user);
    char got_sha[65] = "";
    if (!shelf_update_sha256_file(tmp_path, got_sha) ||
        strcasecmp(got_sha, expected_sha) != 0) {
        unlink(tmp_path);
        set_error(err, err_cap, "校验失败，请重试。");
        return false;
    }
    bool ok = false;
    if (c->target == SHELF_MB_COMPAS || c->target == SHELF_MB_SONIX) {
        if (!validate_squashfs(tmp_path, err, err_cap)) {
            unlink(tmp_path);
            set_error(err, err_cap, "校验失败，请重试。");
            return false;
        }
        ok = install_squashfs_candidate(c, tmp_path, err, err_cap);
    } else if (c->target == SHELF_MB_ROCKBOX) {
        char root[256], dest[768];
        mb_card_root(root, sizeof(root));
        snprintf(dest, sizeof(dest), "%s/.Firmware/rockbox", root);
        ok = install_zip_candidate(c, tmp_path, dest, progress, user, err, err_cap);
    } else if (c->target == SHELF_MB_GABAGOOL) {
        char root[256], dest[768];
        mb_card_root(root, sizeof(root));
        snprintf(dest, sizeof(dest), "%s/.Firmware/gabagool", root);
        ok = install_zip_candidate(c, tmp_path, dest, progress, user, err, err_cap);
    } else {
        set_error(err, err_cap, "不支持更新该系统");
    }
    unlink(tmp_path);
    if (!ok && err && !err[0]) set_error(err, err_cap, "安装失败，请重试。");
    return ok;
}

/* --------------------------------------------------------------- delete */

static bool remove_tree(const char * path)
{
    struct stat st;
    if (lstat(path, &st) != 0) return errno == ENOENT;
    if (!S_ISDIR(st.st_mode)) return unlink(path) == 0;
    DIR * d = opendir(path);
    if (!d) return false;
    bool ok = true;
    struct dirent * ent;
    while ((ent = readdir(d)) != NULL) {
        if (strcmp(ent->d_name, ".") == 0 || strcmp(ent->d_name, "..") == 0) continue;
        char child[1200];
        if (snprintf(child, sizeof(child), "%s/%s", path, ent->d_name) >= (int) sizeof(child)) {
            ok = false;
            continue;
        }
        if (!remove_tree(child)) ok = false;
    }
    closedir(d);
    if (rmdir(path) != 0) ok = false;
    return ok;
}

bool shelf_mb_delete(int target, char * err, size_t err_cap)
{
    if (err && err_cap) err[0] = '\0';
    char root[256];
    mb_card_root(root, sizeof(root));
    switch (target) {
    case SHELF_MB_HIBY:
        set_error(err, err_cap, "HibyOS 不能删除");
        return false;
    case SHELF_MB_COMPAS: {
        char rf[768];
        if (!compas_rootfs_path(rf, sizeof(rf))) {
            set_error(err, err_cap, "未安装 Compas");
            return false;
        }
        bool ok = unlink(rf) == 0;
        char prev[800], side[800], dir[768];
        snprintf(prev, sizeof(prev), "%s.previous", rf);
        snprintf(dir, sizeof(dir), "%s", rf);
        char * slash = strrchr(dir, '/');
        if (slash) *slash = '\0';
        snprintf(side, sizeof(side), "%s/.shelf-version", dir);
        unlink(side);
        unlink(prev);
        rmdir(dir);
        if (!ok) set_error(err, err_cap, "删除失败");
        sync();
        return ok;
    }
    case SHELF_MB_SONIX: {
        char rf[768];
        if (!sonix_rootfs_path(rf, sizeof(rf))) {
            set_error(err, err_cap, "未安装 SonixOS");
            return false;
        }
        bool ok = unlink(rf) == 0;
        char prev[800], side[800];
        snprintf(prev, sizeof(prev), "%s.previous", rf);
        char dir[768];
        snprintf(dir, sizeof(dir), "%s", rf);
        char * slash = strrchr(dir, '/');
        if (slash) *slash = '\0';
        snprintf(side, sizeof(side), "%s/.shelf-version", dir);
        unlink(side);
        unlink(prev);
        rmdir(dir);
        if (!ok) set_error(err, err_cap, "删除失败");
        sync();
        return ok;
    }
    case SHELF_MB_ROCKBOX: {
        char dir[768], legacy[768];
        snprintf(dir, sizeof(dir), "%s/.Firmware/rockbox", root);
        snprintf(legacy, sizeof(legacy), "%s/.rockbox", root);
        bool removed = false;
        if (dir_exists(dir)) removed = remove_tree(dir);
        else if (dir_exists(legacy) && !dir_looks_like_gabagool(legacy, NULL, 0))
            removed = remove_tree(legacy);
        if (!removed) set_error(err, err_cap, "未安装 Rockbox");
        sync();
        return removed;
    }
    case SHELF_MB_GABAGOOL: {
        char dir[768], legacy[768];
        snprintf(dir, sizeof(dir), "%s/.Firmware/gabagool", root);
        snprintf(legacy, sizeof(legacy), "%s/.rockbox", root);
        bool removed = false;
        if (dir_exists(dir)) removed = remove_tree(dir);
        else if (dir_exists(legacy) && dir_looks_like_gabagool(legacy, NULL, 0))
            removed = remove_tree(legacy);
        if (!removed) set_error(err, err_cap, "未安装 GabagoolOS");
        sync();
        return removed;
    }
    default:
        set_error(err, err_cap, "未知系统");
        return false;
    }
}
