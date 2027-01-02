/* R1 Shelf System Update Engine
 *
 * Implements 4 maintainable update paths:
 *   1. Online .sup (gzip POSIX ustar tar with update.json + per-file SHA-256)
 *   2. Online r1.upt (downloads to TF card root + SHA-256/ISO9660 verify + mtd5 Recovery reboot)
 *   3. Local TF root r1.upt (auto-detect + ISO9660/OTA verify + mtd5 Recovery reboot)
 *   4. Local TF root .sup (auto-detect + update.json/SHA-256 verify + atomic apply + reboot)
 */
#define _GNU_SOURCE
#include "shelf_update.h"
#include "shelf.h"
#include "shelf_http.h"
#include "shelf_i18n.h"
#include "shelf_ui_config.h"
#include "cjson/cJSON.h"

#include <ctype.h>
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <unistd.h>
#include <zlib.h>

#ifndef HOST_PREVIEW
#include <sys/ioctl.h>
#include <sys/reboot.h>
#include <mtd/mtd-user.h>
#endif

#define UPDATE_MANIFEST_URL \
    "https://raw.githubusercontent.com/VangerXiao/AriaOS/master/update/manifest.json"
#define UPDATE_SUP_MAX_BYTES (64u * 1024u * 1024u)
#define UPDATE_UPT_MAX_BYTES (128u * 1024u * 1024u)

/* ---------------- Compact Self-Contained SHA-256 ---------------- */
typedef struct {
    uint32_t state[8];
    uint64_t bitlen;
    uint8_t buf[64];
    size_t buflen;
} sha256_ctx_t;

static const uint32_t k_sha256[64] = {
    0x428a2f98u, 0x71374491u, 0xb5c0fbcfu, 0xe9b5dba5u,
    0x3956c25bu, 0x59f111f1u, 0x923f82a4u, 0xab1c5ed5u,
    0xd807aa98u, 0x12835b01u, 0x243185beu, 0x550c7dc3u,
    0x72be5d74u, 0x80deb1feu, 0x9bdc06a7u, 0xc19bf174u,
    0xe49b69c1u, 0xefbe4786u, 0x0fc19dc6u, 0x240ca1ccu,
    0x2de92c6fu, 0x4a7484aau, 0x5cb0a9dcu, 0x76f988dau,
    0x983e5152u, 0xa831c66du, 0xb00327c8u, 0xbf597fc7u,
    0xc6e00bf3u, 0xd5a79147u, 0x06ca6351u, 0x14292967u,
    0x27b70a85u, 0x2e1b2138u, 0x4d2c6dfcu, 0x53380d13u,
    0x650a7354u, 0x766a0abbu, 0x81c2c92eu, 0x92722c85u,
    0xa2bfe8a1u, 0xa81a664bu, 0xc24b8b70u, 0xc76c51a3u,
    0xd192e819u, 0xd6990624u, 0xf40e3585u, 0x106aa070u,
    0x19a4c116u, 0x1e376c08u, 0x2748774cu, 0x34b0bcb5u,
    0x391c0cb3u, 0x4ed8aa4au, 0x5b9cca4fu, 0x682e6ff3u,
    0x748f82eeu, 0x78a5636fu, 0x84c87814u, 0x8cc70208u,
    0x90befffau, 0xa4506cebu, 0xbef9a3f7u, 0xc67178f2u
};

static inline uint32_t rotr32(uint32_t x, unsigned n)
{
    return (x >> n) | (x << (32u - n));
}

static void sha256_transform(sha256_ctx_t * c, const uint8_t blk[64])
{
    uint32_t w[64];
    for (int i = 0; i < 16; i++) {
        w[i] = ((uint32_t) blk[i * 4] << 24) | ((uint32_t) blk[i * 4 + 1] << 16) |
               ((uint32_t) blk[i * 4 + 2] << 8) | (uint32_t) blk[i * 4 + 3];
    }
    for (int i = 16; i < 64; i++) {
        uint32_t s0 = rotr32(w[i - 15], 7) ^ rotr32(w[i - 15], 18) ^ (w[i - 15] >> 3);
        uint32_t s1 = rotr32(w[i - 2], 17) ^ rotr32(w[i - 2], 19) ^ (w[i - 2] >> 10);
        w[i] = w[i - 16] + s0 + w[i - 7] + s1;
    }
    uint32_t a = c->state[0], b = c->state[1], cc = c->state[2], d = c->state[3];
    uint32_t e = c->state[4], f = c->state[5], g = c->state[6], h = c->state[7];
    for (int i = 0; i < 64; i++) {
        uint32_t S1 = rotr32(e, 6) ^ rotr32(e, 11) ^ rotr32(e, 25);
        uint32_t ch = (e & f) ^ ((~e) & g);
        uint32_t t1 = h + S1 + ch + k_sha256[i] + w[i];
        uint32_t S0 = rotr32(a, 2) ^ rotr32(a, 13) ^ rotr32(a, 22);
        uint32_t maj = (a & b) ^ (a & cc) ^ (b & cc);
        uint32_t t2 = S0 + maj;
        h = g; g = f; f = e; e = d + t1;
        d = cc; cc = b; b = a; a = t1 + t2;
    }
    c->state[0] += a; c->state[1] += b; c->state[2] += cc; c->state[3] += d;
    c->state[4] += e; c->state[5] += f; c->state[6] += g; c->state[7] += h;
}

static void sha256_init(sha256_ctx_t * c)
{
    c->state[0] = 0x6a09e667u; c->state[1] = 0xbb67ae85u;
    c->state[2] = 0x3c6ef372u; c->state[3] = 0xa54ff53au;
    c->state[4] = 0x510e527fu; c->state[5] = 0x9b05688cu;
    c->state[6] = 0x1f83d9abu; c->state[7] = 0x5be0cd19u;
    c->bitlen = 0;
    c->buflen = 0;
}

static void sha256_update(sha256_ctx_t * c, const uint8_t * data, size_t len)
{
    while (len > 0) {
        size_t take = 64 - c->buflen;
        if (take > len) take = len;
        memcpy(c->buf + c->buflen, data, take);
        c->buflen += take;
        data += take;
        len -= take;
        if (c->buflen == 64) {
            sha256_transform(c, c->buf);
            c->bitlen += 512;
            c->buflen = 0;
        }
    }
}

static void sha256_final_hex(sha256_ctx_t * c, char out_hex[65])
{
    c->bitlen += (uint64_t) c->buflen * 8ull;
    c->buf[c->buflen++] = 0x80;
    if (c->buflen > 56) {
        while (c->buflen < 64) c->buf[c->buflen++] = 0;
        sha256_transform(c, c->buf);
        c->buflen = 0;
    }
    while (c->buflen < 56) c->buf[c->buflen++] = 0;
    for (int i = 0; i < 8; i++)
        c->buf[56 + i] = (uint8_t) (c->bitlen >> (56 - i * 8));
    sha256_transform(c, c->buf);
    static const char hex[] = "0123456789abcdef";
    for (int i = 0; i < 8; i++) {
        uint32_t v = c->state[i];
        for (int j = 0; j < 8; j++)
            out_hex[i * 8 + j] = hex[(v >> (28 - j * 4)) & 0xFu];
    }
    out_hex[64] = '\0';
}

bool shelf_update_sha256_file(const char * path, char out_hex[65])
{
    if (!path || !out_hex) return false;
    FILE * f = fopen(path, "rb");
    if (!f) return false;
    sha256_ctx_t ctx;
    sha256_init(&ctx);
    uint8_t buf[16384];
    size_t n;
    while ((n = fread(buf, 1, sizeof(buf), f)) > 0)
        sha256_update(&ctx, buf, n);
    bool ok = !ferror(f);
    fclose(f);
    if (!ok) return false;
    sha256_final_hex(&ctx, out_hex);
    return true;
}

/* ---------------- Path & Filesystem Helpers ---------------- */
static void card_root_dir(char * out, size_t cap)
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

static void mkdir_p(const char * path)
{
    char tmp[640];
    snprintf(tmp, sizeof(tmp), "%s", path);
    for (char * p = tmp + 1; *p; p++) {
        if (*p == '/') {
            *p = '\0';
            mkdir(tmp, 0755);
            *p = '/';
        }
    }
    mkdir(tmp, 0755);
}

static void rm_rf(const char * dir)
{
    if (!dir || !dir[0] || strcmp(dir, "/") == 0) return;
    DIR * d = opendir(dir);
    if (!d) { unlink(dir); return; }
    struct dirent * e;
    while ((e = readdir(d)) != NULL) {
        if (strcmp(e->d_name, ".") == 0 || strcmp(e->d_name, "..") == 0) continue;
        char full[700];
        snprintf(full, sizeof(full), "%s/%s", dir, e->d_name);
        struct stat st;
        if (lstat(full, &st) == 0 && S_ISDIR(st.st_mode)) rm_rf(full);
        else unlink(full);
    }
    closedir(d);
    rmdir(dir);
}

static bool safe_rel_path(const char * s)
{
    if (!s || !s[0] || s[0] == '/' || strchr(s, '\\') || strlen(s) > 180) return false;
    const char * p = s;
    while (*p) {
        if (p[0] == '.' && p[1] == '.' && (p[2] == '/' || p[2] == '\0')) return false;
        const char * sl = strchr(p, '/');
        if (!sl) break;
        p = sl + 1;
    }
    return true;
}

/* Strict whitelist: custom .sup packages may ONLY update system binaries & assets,
 * never user configs (*.cfg), music.db, data/, apps/, boot_target.txt, or rootfs. */
static bool sup_allowed_target(const char * rel)
{
    if (!safe_rel_path(rel)) return false;
    if (strcmp(rel, "update.json") == 0) return true;
    static const char * const k_bins[] = {
        "shelf", "shelf-audiod", "shelf-musicd", "shelf-video",
        "shelf-web", "shelf-ons", "shelf-pymo"
    };
    for (size_t i = 0; i < sizeof(k_bins) / sizeof(k_bins[0]); i++) {
        if (strcmp(rel, k_bins[i]) == 0) return true;
    }
    if (strncmp(rel, "assets/", 7) == 0 && rel[7] != '\0') return true;
    return false;
}

static bool is_exec_binary(const char * rel)
{
    return strcmp(rel, "shelf") == 0 ||
           strcmp(rel, "shelf-audiod") == 0 ||
           strcmp(rel, "shelf-musicd") == 0 ||
           strcmp(rel, "shelf-video") == 0 ||
           strcmp(rel, "shelf-web") == 0 ||
           strcmp(rel, "shelf-ons") == 0 ||
           strcmp(rel, "shelf-pymo") == 0;
}

/* ---------------- Version Persistence & Comparison ---------------- */
int shelf_update_version_compare(const char * a, const char * b)
{
    if (!a) a = "";
    if (!b) b = "";
    if (*a == 'v' || *a == 'V') a++;
    if (*b == 'v' || *b == 'V') b++;
    const char * pa = a;
    const char * pb = b;
    for (int part = 0; part < 6; part++) {
        long va = 0, vb = 0;
        bool has_a = false, has_b = false;
        while (*pa && isdigit((unsigned char) *pa)) {
            va = va * 10 + (*pa - '0');
            pa++;
            has_a = true;
        }
        while (*pb && isdigit((unsigned char) *pb)) {
            vb = vb * 10 + (*pb - '0');
            pb++;
            has_b = true;
        }
        if (va != vb) return va > vb ? 1 : -1;
        if (*pa == '.') pa++;
        if (*pb == '.') pb++;
        if (!has_a && !has_b) break;
    }
    return 0;
}

static bool entry_is_newer(const shelf_update_entry_t * e,
                           const char * cur_ver, const char * cur_build)
{
    if (!e || !e->available || !e->version[0]) return false;
    int vc = shelf_update_version_compare(e->version, cur_ver);
    if (vc > 0) return true;
    if (vc < 0) return false;
    if (e->build[0] && cur_build && cur_build[0] && strcmp(e->build, cur_build) > 0)
        return true;
    return false;
}

static void read_current_upt_version(char * out, size_t cap)
{
    if (!out || cap == 0) return;
    snprintf(out, cap, "%s", SHELF_UPT_VERSION_DEFAULT);
    char path[640];
    shelf_path(path, sizeof(path), "/system_version.cfg");
    FILE * f = fopen(path, "r");
    if (!f) return;
    char line[128];
    while (fgets(line, sizeof(line), f)) {
        char * nl = strpbrk(line, "\r\n");
        if (nl) *nl = '\0';
        if (strncmp(line, "upt_version=", 12) == 0 && line[12])
            snprintf(out, cap, "%s", line + 12);
    }
    fclose(f);
}

void shelf_update_current_version(char * ver_out, size_t ver_cap,
                                  char * build_out, size_t build_cap)
{
    if (ver_out && ver_cap) snprintf(ver_out, ver_cap, "%s", SHELF_OS_VERSION_DEFAULT);
    if (build_out && build_cap) snprintf(build_out, build_cap, "%s", SHELF_OS_BUILD_DEFAULT);

    char path[640];
    shelf_path(path, sizeof(path), "/system_version.cfg");
    FILE * f = fopen(path, "r");
    if (!f) return;
    char line[128];
    while (fgets(line, sizeof(line), f)) {
        char * nl = strpbrk(line, "\r\n");
        if (nl) *nl = '\0';
        if (strncmp(line, "version=", 8) == 0 && line[8] && ver_out && ver_cap)
            snprintf(ver_out, ver_cap, "%s", line + 8);
        else if (strncmp(line, "build=", 6) == 0 && line[6] && build_out && build_cap)
            snprintf(build_out, build_cap, "%s", line + 6);
    }
    fclose(f);
}

static void save_installed_version(const char * ver, const char * build)
{
    if (!ver || !ver[0]) return;
    char path[640], tmp[650];
    shelf_path(path, sizeof(path), "/system_version.cfg");
    snprintf(tmp, sizeof(tmp), "%s.tmp", path);
    FILE * f = fopen(tmp, "w");
    if (!f) return;
    fprintf(f, "version=%s\n", ver);
    if (build && build[0]) fprintf(f, "build=%s\n", build);
    fflush(f);
    int fd = fileno(f);
    if (fd >= 0) fsync(fd);
    fclose(f);
    if (rename(tmp, path) != 0) unlink(tmp);
}

/* ---------------- Localized JSON String Helper ---------------- */
static void pick_i18n_string(const cJSON * obj, const char * plain_key,
                             const char * i18n_key, char * out, size_t cap)
{
    if (!out || cap == 0) return;
    out[0] = '\0';
    if (!obj) return;
    const cJSON * map = cJSON_GetObjectItemCaseSensitive(obj, i18n_key);
    const char * lang = shelf_i18n_lang();
    if (cJSON_IsObject(map) && lang && lang[0]) {
        const cJSON * v = cJSON_GetObjectItemCaseSensitive(map, lang);
        if (!cJSON_IsString(v) && strlen(lang) >= 2) {
            char pfx[4] = { lang[0], lang[1], '\0', '\0' };
            v = cJSON_GetObjectItemCaseSensitive(map, pfx);
        }
        if (cJSON_IsString(v) && v->valuestring && v->valuestring[0]) {
            snprintf(out, cap, "%s", v->valuestring);
            return;
        }
    }
    const cJSON * p = cJSON_GetObjectItemCaseSensitive(obj, plain_key);
    if (cJSON_IsString(p) && p->valuestring)
        snprintf(out, cap, "%s", p->valuestring);
}

static void parse_manifest_entry(const cJSON * node, shelf_update_entry_t * out)
{
    memset(out, 0, sizeof(*out));
    if (!cJSON_IsObject(node)) return;
    const cJSON * ver = cJSON_GetObjectItemCaseSensitive(node, "version");
    const cJSON * url = cJSON_GetObjectItemCaseSensitive(node, "url");
    if (!cJSON_IsString(ver) || !ver->valuestring[0] ||
        !cJSON_IsString(url) || !url->valuestring[0])
        return;
    out->available = true;
    snprintf(out->version, sizeof(out->version), "%s", ver->valuestring);
    snprintf(out->url, sizeof(out->url), "%s", url->valuestring);
    const cJSON * bld = cJSON_GetObjectItemCaseSensitive(node, "build");
    if (cJSON_IsString(bld) && bld->valuestring)
        snprintf(out->build, sizeof(out->build), "%s", bld->valuestring);
    const cJSON * sha = cJSON_GetObjectItemCaseSensitive(node, "sha256");
    if (cJSON_IsString(sha) && sha->valuestring)
        snprintf(out->sha256, sizeof(out->sha256), "%s", sha->valuestring);
    const cJSON * sz = cJSON_GetObjectItemCaseSensitive(node, "size");
    if (cJSON_IsNumber(sz) && sz->valuedouble > 0)
        out->size = (uint64_t) sz->valuedouble;
    pick_i18n_string(node, "changelog", "changelog_i18n",
                     out->changelog, sizeof(out->changelog));
}

static void resolve_manifest_update(const cJSON * root, shelf_update_manifest_t * out)
{
    parse_manifest_entry(cJSON_GetObjectItemCaseSensitive(root, "system"), &out->sys);
    parse_manifest_entry(cJSON_GetObjectItemCaseSensitive(root, "upt"), &out->upt);

    char cur_ver[32], cur_build[32], cur_upt[32];
    shelf_update_current_version(cur_ver, sizeof(cur_ver), cur_build, sizeof(cur_build));
    read_current_upt_version(cur_upt, sizeof(cur_upt));

    out->has_update = false;
    out->kind = SHELF_UPD_KIND_NONE;
    memset(&out->target, 0, sizeof(out->target));

    /* Schema v2: explicit "latest" block with "type": "major" (UPT) or "minor" (.sup) */
    const cJSON * latest = cJSON_GetObjectItemCaseSensitive(root, "latest");
    if (cJSON_IsObject(latest)) {
        shelf_update_entry_t le;
        parse_manifest_entry(latest, &le);
        if (le.available) {
            const cJSON * tp = cJSON_GetObjectItemCaseSensitive(latest, "type");
            bool is_major = cJSON_IsString(tp) && tp->valuestring &&
                            (strcasecmp(tp->valuestring, "major") == 0 ||
                             strcasecmp(tp->valuestring, "upt") == 0);
            const char * base_ver = is_major ? cur_upt : cur_ver;
            if (entry_is_newer(&le, base_ver, cur_build)) {
                out->has_update = true;
                out->kind = is_major ? SHELF_UPD_KIND_MAJOR_UPT : SHELF_UPD_KIND_MINOR_SUP;
                out->target = le;
                return;
            }
        }
    }

    /* Fallback / Schema v1: prioritize newer major UPT, then newer minor .sup */
    if (entry_is_newer(&out->upt, cur_upt, cur_build)) {
        out->has_update = true;
        out->kind = SHELF_UPD_KIND_MAJOR_UPT;
        out->target = out->upt;
    } else if (entry_is_newer(&out->sys, cur_ver, cur_build)) {
        out->has_update = true;
        out->kind = SHELF_UPD_KIND_MINOR_SUP;
        out->target = out->sys;
    }
}

bool shelf_update_fetch_manifest(shelf_update_manifest_t * out)
{
    if (!out) return false;
    memset(out, 0, sizeof(*out));
    out->checked = true;

#ifdef HOST_PREVIEW
    /* Host preview: read local update/manifest.json if present for offline UI testing */
    const char * local_paths[] = {
        "update/manifest.json",
        "/build/shelf/update/manifest.json",
    };
    for (size_t i = 0; i < sizeof(local_paths) / sizeof(local_paths[0]); i++) {
        FILE * f = fopen(local_paths[i], "rb");
        if (!f) continue;
        fseek(f, 0, SEEK_END);
        long sz = ftell(f);
        fseek(f, 0, SEEK_SET);
        if (sz > 0 && sz < 131072) {
            char * buf = (char *) malloc((size_t) sz + 1);
            if (buf && fread(buf, 1, (size_t) sz, f) == (size_t) sz) {
                buf[sz] = '\0';
                cJSON * root = cJSON_ParseWithLength(buf, (size_t) sz);
                if (root) {
                    resolve_manifest_update(root, out);
                    cJSON_Delete(root);
                    free(buf);
                    fclose(f);
                    out->ok = true;
                    return true;
                }
            }
            free(buf);
        }
        fclose(f);
    }
#endif

    char cands[6][768];
    int nc = shelf_ui_github_url_candidates(UPDATE_MANIFEST_URL, cands, 6);
    int last_status = 0;
    for (int i = 0; i < nc; i++) {
        int status = 0;
        char * body = NULL;
        size_t body_len = 0;
        bool ok = shelf_http_call("GET", cands[i], NULL, NULL, 0,
                                  12000, 128 * 1024, &status,
                                  &body, &body_len, NULL, 0);
        last_status = status;
        if (ok && status >= 200 && status < 300 && body && body_len > 0) {
            cJSON * root = cJSON_ParseWithLength(body, body_len);
            free(body);
            if (root) {
                resolve_manifest_update(root, out);
                cJSON_Delete(root);
                out->ok = true;
                shelf_log("update: manifest fetched via %s (has=%d kind=%d ver=%s)",
                          cands[i], out->has_update ? 1 : 0, (int) out->kind,
                          out->target.available ? out->target.version : "none");
                return true;
            }
        } else {
            free(body);
        }
    }

    if (last_status == 404) {
        snprintf(out->error, sizeof(out->error), "%s",
                 TR("未找到在线更新清单 (HTTP 404)"));
    } else if (last_status > 0) {
        snprintf(out->error, sizeof(out->error), "HTTP %d", last_status);
    } else {
        snprintf(out->error, sizeof(out->error), "%s",
                 TR("无法连接更新服务器，请检查网络连接"));
    }
    return false;
}

/* ---------------- Tar/Gzip Helpers (.sup) ---------------- */
static uint64_t parse_tar_octal(const uint8_t * buf, size_t len)
{
    if (len > 0 && (buf[0] & 0x80u)) {
        uint64_t v = 0;
        for (size_t i = 1; i < len; i++) v = (v << 8) | buf[i];
        return v;
    }
    uint64_t v = 0;
    size_t i = 0;
    while (i < len && (buf[i] == ' ' || buf[i] == '\0')) i++;
    for (; i < len && buf[i] >= '0' && buf[i] <= '7'; i++)
        v = (v << 3) | (uint64_t) (buf[i] - '0');
    return v;
}

static bool tar_block_zero(const uint8_t hdr[512])
{
    for (int i = 0; i < 512; i++) if (hdr[i] != 0) return false;
    return true;
}

static bool tar_read_exact(gzFile gz, void * dst, size_t len)
{
    uint8_t * p = (uint8_t *) dst;
    while (len > 0) {
        unsigned chunk = len > 65536u ? 65536u : (unsigned) len;
        int n = gzread(gz, p, chunk);
        if (n <= 0) return false;
        p += n;
        len -= (size_t) n;
    }
    return true;
}

static bool tar_skip_bytes(gzFile gz, uint64_t len)
{
    uint8_t scratch[4096];
    while (len > 0) {
        unsigned chunk = len > sizeof(scratch) ? (unsigned) sizeof(scratch) : (unsigned) len;
        int n = gzread(gz, scratch, chunk);
        if (n <= 0) return false;
        len -= (uint64_t) n;
    }
    return true;
}

static void tar_extract_name(const uint8_t hdr[512], char * out, size_t cap)
{
    char prefix[156], name[101];
    memcpy(prefix, hdr + 345, 155); prefix[155] = '\0';
    memcpy(name, hdr, 100); name[100] = '\0';
    char raw[260];
    if (prefix[0]) snprintf(raw, sizeof(raw), "%s/%s", prefix, name);
    else snprintf(raw, sizeof(raw), "%s", name);
    const char * s = raw;
    while (s[0] == '.' && s[1] == '/') s += 2;
    while (*s == '/') s++;
    snprintf(out, cap, "%s", s);
}

/* ---------------- UPT ISO9660 Verifier ---------------- */
static bool buffer_contains_ci(const uint8_t * buf, size_t len, const char * needle)
{
    size_t nlen = strlen(needle);
    if (nlen == 0 || nlen > len) return false;
    for (size_t i = 0; i + nlen <= len; i++) {
        size_t j = 0;
        for (; j < nlen; j++) {
            if (tolower(buf[i + j]) != tolower((unsigned char) needle[j])) break;
        }
        if (j == nlen) return true;
    }
    return false;
}

bool shelf_update_verify_upt(const char * path, shelf_upt_info_t * out,
                             char * err_out, size_t err_cap)
{
    if (out) memset(out, 0, sizeof(*out));
    if (!path || !path[0]) {
        if (err_out && err_cap) snprintf(err_out, err_cap, "%s", TR("未找到 r1.upt 固件文件"));
        return false;
    }

    struct stat st;
    if (stat(path, &st) != 0 || !S_ISREG(st.st_mode)) {
        if (err_out && err_cap) snprintf(err_out, err_cap, "%s", TR("TF 卡根目录未找到 r1.upt"));
        return false;
    }
    if (st.st_size < 512 * 1024) {
        if (err_out && err_cap) snprintf(err_out, err_cap, "%s", TR("UPT 文件大小异常，可能已损坏"));
        return false;
    }

    FILE * f = fopen(path, "rb");
    if (!f) {
        if (err_out && err_cap) snprintf(err_out, err_cap, "%s", TR("无法读取 r1.upt 文件"));
        return false;
    }

    /* Check ISO9660 Primary Volume Descriptor at sector 16 (offset 0x8000). */
    uint8_t pvd[2048];
    if (fseek(f, 0x8000L, SEEK_SET) != 0 || fread(pvd, 1, sizeof(pvd), f) != sizeof(pvd)) {
        fclose(f);
        if (err_out && err_cap) snprintf(err_out, err_cap, "%s", TR("无法读取 UPT 文件头"));
        return false;
    }
    static const uint8_t iso_magic[7] = { 0x01, 'C', 'D', '0', '0', '1', 0x01 };
    if (memcmp(pvd, iso_magic, sizeof(iso_magic)) != 0) {
        fclose(f);
        if (err_out && err_cap) snprintf(err_out, err_cap, "%s", TR("无效的 UPT 格式（缺少 ISO9660 文件头）"));
        return false;
    }

    /* Scan first 256 KiB of ISO metadata/directory sectors for HiBy OTA markers. */
    size_t scan_sz = (size_t) (st.st_size < 256 * 1024 ? st.st_size : 256 * 1024);
    uint8_t * hdr_buf = (uint8_t *) malloc(scan_sz);
    bool has_ota = false;
    if (hdr_buf) {
        fseek(f, 0, SEEK_SET);
        size_t got = fread(hdr_buf, 1, scan_sz, f);
        has_ota = buffer_contains_ci(hdr_buf, got, "ota_config") &&
                  buffer_contains_ci(hdr_buf, got, "ota_v0");
        free(hdr_buf);
    }
    fclose(f);

    if (!has_ota) {
        if (err_out && err_cap) snprintf(err_out, err_cap, "%s", TR("不是有效的海贝 R1 UPT 升级包"));
        return false;
    }

    if (out) {
        out->valid = true;
        snprintf(out->path, sizeof(out->path), "%s", path);
        const char * sl = strrchr(path, '/');
        snprintf(out->filename, sizeof(out->filename), "%s", sl ? sl + 1 : path);
        out->size_bytes = (uint64_t) st.st_size;
        char vol[33];
        memcpy(vol, pvd + 40, 32);
        vol[32] = '\0';
        for (int i = 31; i >= 0 && (vol[i] == ' ' || vol[i] == '\0'); i--) vol[i] = '\0';
        snprintf(out->volume_id, sizeof(out->volume_id), "%s", vol);
    }
    return true;
}

bool shelf_update_find_local_upt(shelf_upt_info_t * out, char * err_out, size_t err_cap)
{
    char root[256];
    card_root_dir(root, sizeof(root));
    static const char * const names[] = { "r1.upt", "R1.UPT", "R1.upt" };
    for (size_t i = 0; i < sizeof(names) / sizeof(names[0]); i++) {
        char p[512];
        snprintf(p, sizeof(p), "%s/%s", root, names[i]);
        struct stat st;
        if (stat(p, &st) == 0 && S_ISREG(st.st_mode))
            return shelf_update_verify_upt(p, out, err_out, err_cap);
    }
    if (err_out && err_cap) snprintf(err_out, err_cap, "%s", TR("TF 卡根目录未找到 r1.upt"));
    return false;
}

/* ---------------- Local & Online .sup System Package ---------------- */
bool shelf_update_inspect_sup(const char * path, shelf_sup_info_t * out,
                              char * err_out, size_t err_cap)
{
    if (out) memset(out, 0, sizeof(*out));
    if (!path || !path[0]) {
        if (err_out && err_cap) snprintf(err_out, err_cap, "%s", TR("未找到系统更新包"));
        return false;
    }

    struct stat st;
    if (stat(path, &st) != 0 || !S_ISREG(st.st_mode) || st.st_size <= 0) {
        if (err_out && err_cap) snprintf(err_out, err_cap, "%s", TR("无法读取系统更新包"));
        return false;
    }

    gzFile gz = gzopen(path, "rb");
    if (!gz) {
        if (err_out && err_cap) snprintf(err_out, err_cap, "%s", TR("无法打开系统更新包"));
        return false;
    }

    char * meta_buf = NULL;
    size_t meta_len = 0;
    int file_count = 0;
    uint64_t payload_bytes = 0;

    uint8_t hdr[512];
    while (tar_read_exact(gz, hdr, 512)) {
        if (tar_block_zero(hdr)) break;
        char rel[260];
        tar_extract_name(hdr, rel, sizeof(rel));
        uint64_t fsz = parse_tar_octal(hdr + 124, 12);
        uint8_t tf = hdr[156];
        uint64_t pad = (512u - (fsz & 511u)) & 511u;

        if (tf == '0' || tf == '\0') {
            if (!sup_allowed_target(rel)) {
                free(meta_buf);
                gzclose(gz);
                if (err_out && err_cap)
                    snprintf(err_out, err_cap, "%s", TR("更新包包含不允许修改的路径"));
                return false;
            }
            if (strcmp(rel, "update.json") == 0) {
                if (!meta_buf && fsz > 0 && fsz <= 65536u) {
                    meta_buf = (char *) malloc((size_t) fsz + 1);
                    if (!meta_buf || !tar_read_exact(gz, meta_buf, (size_t) fsz)) {
                        free(meta_buf);
                        gzclose(gz);
                        if (err_out && err_cap)
                            snprintf(err_out, err_cap, "%s", TR("更新包已损坏"));
                        return false;
                    }
                    meta_buf[fsz] = '\0';
                    meta_len = (size_t) fsz;
                    if (pad && !tar_skip_bytes(gz, pad)) break;
                    continue;
                }
            } else {
                file_count++;
                payload_bytes += fsz;
            }
        }
        if (fsz + pad > 0 && !tar_skip_bytes(gz, fsz + pad)) break;
    }
    gzclose(gz);

    if (!meta_buf || meta_len == 0) {
        free(meta_buf);
        if (err_out && err_cap)
            snprintf(err_out, err_cap, "%s", TR("更新包缺少 update.json 清单"));
        return false;
    }

    cJSON * root = cJSON_ParseWithLength(meta_buf, meta_len);
    free(meta_buf);
    if (!root) {
        if (err_out && err_cap)
            snprintf(err_out, err_cap, "%s", TR("更新包清单解析失败"));
        return false;
    }

    const cJSON * fmt = cJSON_GetObjectItemCaseSensitive(root, "format");
    const cJSON * ver = cJSON_GetObjectItemCaseSensitive(root, "version");
    if (!cJSON_IsString(fmt) || strcmp(fmt->valuestring, "shelf-sysupdate") != 0 ||
        !cJSON_IsString(ver) || !ver->valuestring[0] || file_count <= 0) {
        cJSON_Delete(root);
        if (err_out && err_cap)
            snprintf(err_out, err_cap, "%s", TR("不是有效的 Shelf 系统更新包"));
        return false;
    }

    if (out) {
        out->valid = true;
        snprintf(out->path, sizeof(out->path), "%s", path);
        const char * sl = strrchr(path, '/');
        snprintf(out->filename, sizeof(out->filename), "%s", sl ? sl + 1 : path);
        snprintf(out->version, sizeof(out->version), "%s", ver->valuestring);
        const cJSON * bld = cJSON_GetObjectItemCaseSensitive(root, "build");
        if (cJSON_IsString(bld) && bld->valuestring)
            snprintf(out->build, sizeof(out->build), "%s", bld->valuestring);
        pick_i18n_string(root, "changelog", "changelog_i18n",
                         out->changelog, sizeof(out->changelog));
        out->archive_bytes = (uint64_t) st.st_size;
        out->payload_bytes = payload_bytes;
        out->file_count = file_count;
    }
    cJSON_Delete(root);
    return true;
}

bool shelf_update_find_local_sup(shelf_sup_info_t * out, char * err_out, size_t err_cap)
{
    char root[256];
    card_root_dir(root, sizeof(root));

    /* Prefer canonical filename shelf-update.sup at TF root. */
    char canon[512];
    snprintf(canon, sizeof(canon), "%s/shelf-update.sup", root);
    struct stat st;
    if (stat(canon, &st) == 0 && S_ISREG(st.st_mode))
        return shelf_update_inspect_sup(canon, out, err_out, err_cap);

    /* Otherwise find any *.sup file at TF card root. */
    DIR * d = opendir(root);
    if (d) {
        struct dirent * de;
        while ((de = readdir(d)) != NULL) {
            const char * dot = strrchr(de->d_name, '.');
            if (!dot || strcasecmp(dot, ".sup") != 0) continue;
            char p[512];
            snprintf(p, sizeof(p), "%s/%s", root, de->d_name);
            if (stat(p, &st) == 0 && S_ISREG(st.st_mode)) {
                closedir(d);
                return shelf_update_inspect_sup(p, out, err_out, err_cap);
            }
        }
        closedir(d);
    }

    if (err_out && err_cap)
        snprintf(err_out, err_cap, "%s", TR("TF 卡根目录未找到系统更新包 (.sup)"));
    return false;
}

typedef struct {
    char rel[200];
    char expect_sha[68];
} sup_expect_t;

bool shelf_update_apply_sup(const char * path,
                            shelf_update_progress_cb_t progress, void * user,
                            char * err_out, size_t err_cap)
{
    shelf_sup_info_t info;
    if (!shelf_update_inspect_sup(path, &info, err_out, err_cap))
        return false;

    char stage_dir[640];
    shelf_path(stage_dir, sizeof(stage_dir), "/.update_staging");
    rm_rf(stage_dir);
    mkdir_p(stage_dir);

    gzFile gz = gzopen(path, "rb");
    if (!gz) {
        rm_rf(stage_dir);
        if (err_out && err_cap) snprintf(err_out, err_cap, "%s", TR("无法打开系统更新包"));
        return false;
    }

    char * meta_buf = NULL;
    size_t meta_len = 0;
    char (*staged_files)[200] = NULL;
    char (*staged_shas)[65] = NULL;
    int staged_count = 0;
    int staged_cap = 0;
    uint64_t done_bytes = 0;

    uint8_t hdr[512];
    uint8_t io_buf[16384];
    bool ok = true;

    while (ok && tar_read_exact(gz, hdr, 512)) {
        if (tar_block_zero(hdr)) break;
        char rel[260];
        tar_extract_name(hdr, rel, sizeof(rel));
        uint64_t fsz = parse_tar_octal(hdr + 124, 12);
        uint8_t tf = hdr[156];
        uint64_t pad = (512u - (fsz & 511u)) & 511u;

        if (tf == '0' || tf == '\0') {
            if (!sup_allowed_target(rel)) { ok = false; break; }
            if (strcmp(rel, "update.json") == 0 && fsz <= 65536u) {
                meta_buf = (char *) malloc((size_t) fsz + 1);
                if (!meta_buf || !tar_read_exact(gz, meta_buf, (size_t) fsz)) {
                    ok = false; break;
                }
                meta_buf[fsz] = '\0';
                meta_len = (size_t) fsz;
                if (pad && !tar_skip_bytes(gz, pad)) { ok = false; break; }
                continue;
            }

            char dst[768];
            snprintf(dst, sizeof(dst), "%s/%s", stage_dir, rel);
            char * sl = strrchr(dst, '/');
            if (sl) {
                *sl = '\0';
                mkdir_p(dst);
                *sl = '/';
            }
            FILE * out_f = fopen(dst, "wb");
            if (!out_f) { ok = false; break; }

            sha256_ctx_t sha;
            sha256_init(&sha);
            uint64_t rem = fsz;
            while (rem > 0) {
                unsigned chunk = rem > sizeof(io_buf) ? (unsigned) sizeof(io_buf) : (unsigned) rem;
                int n = gzread(gz, io_buf, chunk);
                if (n <= 0 || fwrite(io_buf, 1, (size_t) n, out_f) != (size_t) n) {
                    ok = false; break;
                }
                sha256_update(&sha, io_buf, (size_t) n);
                rem -= (uint64_t) n;
                done_bytes += (uint64_t) n;
                if (progress) progress(done_bytes, info.payload_bytes, TR("正在解压并校验…"), user);
            }
            fflush(out_f);
            int fd = fileno(out_f);
            if (fd >= 0) fsync(fd);
            fclose(out_f);
            if (ok && is_exec_binary(rel)) chmod(dst, 0755);

            if (ok) {
                if (staged_count >= staged_cap) {
                    int nc = staged_cap ? staged_cap * 2 : 16;
                    char (*nf)[200] = (char (*)[200]) realloc(staged_files, (size_t) nc * sizeof(*nf));
                    char (*ns)[65] = (char (*)[65]) realloc(staged_shas, (size_t) nc * sizeof(*ns));
                    if (!nf || !ns) { ok = false; }
                    else { staged_files = nf; staged_shas = ns; staged_cap = nc; }
                }
                if (ok) {
                    snprintf(staged_files[staged_count], 200, "%s", rel);
                    sha256_final_hex(&sha, staged_shas[staged_count]);
                    staged_count++;
                }
            }
            if (ok && pad && !tar_skip_bytes(gz, pad)) ok = false;
        } else if (fsz + pad > 0) {
            if (!tar_skip_bytes(gz, fsz + pad)) ok = false;
        }
    }
    gzclose(gz);

    /* Phase 2: Verify per-file SHA-256 hashes declared in update.json before touching live files. */
    if (ok && meta_buf && meta_len > 0) {
        cJSON * root = cJSON_ParseWithLength(meta_buf, meta_len);
        if (!root) {
            ok = false;
        } else {
            const cJSON * files = cJSON_GetObjectItemCaseSensitive(root, "files");
            if (cJSON_IsArray(files)) {
                const cJSON * it = NULL;
                cJSON_ArrayForEach(it, files) {
                    const cJSON * fp = cJSON_GetObjectItemCaseSensitive(it, "path");
                    const cJSON * fs = cJSON_GetObjectItemCaseSensitive(it, "sha256");
                    if (!cJSON_IsString(fp) || !fp->valuestring[0]) continue;
                    int found = -1;
                    for (int i = 0; i < staged_count; i++) {
                        if (strcmp(staged_files[i], fp->valuestring) == 0) { found = i; break; }
                    }
                    if (found < 0) {
                        ok = false;
                        if (err_out && err_cap)
                            snprintf(err_out, err_cap, "%s", TR("更新包文件不完整"));
                        break;
                    }
                    if (cJSON_IsString(fs) && strlen(fs->valuestring) == 64 &&
                        strcasecmp(staged_shas[found], fs->valuestring) != 0) {
                        ok = false;
                        if (err_out && err_cap)
                            snprintf(err_out, err_cap, "%s", TR("更新包文件校验失败 (SHA-256)"));
                        break;
                    }
                }
            }
            cJSON_Delete(root);
        }
    }
    free(meta_buf);

    if (!ok || staged_count == 0) {
        free(staged_files);
        free(staged_shas);
        rm_rf(stage_dir);
        if (err_out && err_cap && !err_out[0])
            snprintf(err_out, err_cap, "%s", TR("更新包校验或解压失败"));
        return false;
    }

    /* Phase 3: Atomic commit into /opt/shelf/ (or preview sandbox). */
#ifndef HOST_PREVIEW
    for (int i = 0; i < staged_count; i++) {
        char src[768], dst[768];
        snprintf(src, sizeof(src), "%s/%s", stage_dir, staged_files[i]);
        char rel_slash[220];
        snprintf(rel_slash, sizeof(rel_slash), "/%s", staged_files[i]);
        shelf_path(dst, sizeof(dst), rel_slash);
        char * sl = strrchr(dst, '/');
        if (sl) {
            *sl = '\0';
            mkdir_p(dst);
            *sl = '/';
        }
        if (rename(src, dst) != 0) {
            shelf_log("update: rename %s -> %s failed: %s", src, dst, strerror(errno));
            ok = false;
            if (err_out && err_cap)
                snprintf(err_out, err_cap, "%s", TR("写入系统文件失败"));
            break;
        }
    }
    if (ok) {
        save_installed_version(info.version, info.build);
        sync();
    }
#endif

    free(staged_files);
    free(staged_shas);
    rm_rf(stage_dir);
    if (ok) shelf_log("update: applied .sup v%s (%d files)", info.version, staged_count);
    return ok;
}

typedef struct {
    shelf_update_progress_cb_t cb;
    void * user;
    const char * stage;
} dl_prog_wrap_t;

static void dl_progress_adapter(size_t received, size_t total, void * user)
{
    dl_prog_wrap_t * w = (dl_prog_wrap_t *) user;
    if (w && w->cb) w->cb((uint64_t) received, (uint64_t) total, w->stage, w->user);
}

static bool download_with_proxy(const char * raw_url, const char * dst_path,
                                size_t max_bytes, const char * stage,
                                shelf_update_progress_cb_t progress, void * user,
                                volatile bool * cancel)
{
    char cands[6][768];
    int nc = shelf_ui_github_url_candidates(raw_url, cands, 6);
    dl_prog_wrap_t wrap = { progress, user, stage };
    for (int i = 0; i < nc; i++) {
        if (cancel && *cancel) return false;
        shelf_log("update: downloading via %s", cands[i]);
        if (shelf_http_download(cands[i], dst_path, max_bytes, NULL, 0,
                                dl_progress_adapter, &wrap, cancel)) {
            return true;
        }
    }
    return false;
}

bool shelf_update_download_and_apply_sup(const shelf_update_entry_t * entry,
                                         shelf_update_progress_cb_t progress, void * user,
                                         volatile bool * cancel,
                                         char * err_out, size_t err_cap)
{
    if (!entry || !entry->available || !entry->url[0]) {
        if (err_out && err_cap) snprintf(err_out, err_cap, "%s", TR("没有可用的在线系统更新"));
        return false;
    }

    char tmp_path[640];
    shelf_path(tmp_path, sizeof(tmp_path), "/.update_download.sup.part");
    unlink(tmp_path);

    if (!download_with_proxy(entry->url, tmp_path, UPDATE_SUP_MAX_BYTES,
                             TR("正在下载系统更新包…"), progress, user, cancel)) {
        unlink(tmp_path);
        if (err_out && err_cap)
            snprintf(err_out, err_cap, "%s",
                     (cancel && *cancel) ? TR("已取消更新") : TR("下载系统更新包失败"));
        return false;
    }

    if (entry->sha256[0] && strlen(entry->sha256) == 64) {
        if (progress) progress(1, 1, TR("正在校验文件完整性…"), user);
        char got_sha[65];
        if (!shelf_update_sha256_file(tmp_path, got_sha) ||
            strcasecmp(got_sha, entry->sha256) != 0) {
            unlink(tmp_path);
            if (err_out && err_cap)
                snprintf(err_out, err_cap, "%s", TR("下载校验失败 (SHA-256 不匹配)"));
            return false;
        }
    }

    bool ok = shelf_update_apply_sup(tmp_path, progress, user, err_out, err_cap);
    unlink(tmp_path);
    return ok;
}

bool shelf_update_download_upt(const shelf_update_entry_t * entry,
                               shelf_update_progress_cb_t progress, void * user,
                               volatile bool * cancel,
                               char * err_out, size_t err_cap)
{
    if (!entry || !entry->available || !entry->url[0]) {
        if (err_out && err_cap) snprintf(err_out, err_cap, "%s", TR("没有可用的在线 UPT 固件"));
        return false;
    }

    char root[256], part_path[512], final_path[512];
    card_root_dir(root, sizeof(root));
    snprintf(part_path, sizeof(part_path), "%s/r1.upt.part", root);
    snprintf(final_path, sizeof(final_path), "%s/r1.upt", root);
    unlink(part_path);

    if (!download_with_proxy(entry->url, part_path, UPDATE_UPT_MAX_BYTES,
                             TR("正在下载 UPT 固件包…"), progress, user, cancel)) {
        unlink(part_path);
        if (err_out && err_cap)
            snprintf(err_out, err_cap, "%s",
                     (cancel && *cancel) ? TR("已取消更新") : TR("下载 UPT 固件失败"));
        return false;
    }

    if (progress) progress(1, 1, TR("正在校验 UPT 固件…"), user);

    if (entry->sha256[0] && strlen(entry->sha256) == 64) {
        char got_sha[65];
        if (!shelf_update_sha256_file(part_path, got_sha) ||
            strcasecmp(got_sha, entry->sha256) != 0) {
            unlink(part_path);
            if (err_out && err_cap)
                snprintf(err_out, err_cap, "%s", TR("UPT 固件校验失败 (SHA-256 不匹配)"));
            return false;
        }
    }

    shelf_upt_info_t uinfo;
    if (!shelf_update_verify_upt(part_path, &uinfo, err_out, err_cap)) {
        unlink(part_path);
        return false;
    }

    if (rename(part_path, final_path) != 0) {
        unlink(part_path);
        if (err_out && err_cap) snprintf(err_out, err_cap, "%s", TR("保存 r1.upt 到 TF 卡失败"));
        return false;
    }
    sync();
    shelf_log("update: downloaded & verified %s (%llu bytes)",
              final_path, (unsigned long long) uinfo.size_bytes);
    return true;
}

/* ---------------- HiBy R1 Recovery Mode Flag (/dev/mtd5) ---------------- */
#ifndef HOST_PREVIEW
static bool verify_mtd5_is_ota(void)
{
    FILE * f = fopen("/proc/mtd", "r");
    if (!f) return false;
    char line[256];
    bool ok = false;
    while (fgets(line, sizeof(line), f)) {
        if (strncmp(line, "mtd5:", 5) == 0 && strstr(line, "\"ota\"") != NULL) {
            ok = true;
            break;
        }
    }
    fclose(f);
    return ok;
}
#endif

bool shelf_update_enter_recovery(char * err_out, size_t err_cap)
{
#ifdef HOST_PREVIEW
    (void) err_out; (void) err_cap;
    shelf_log("update: [preview] simulated mtd5 ota:kernel2 + reboot to recovery");
    return true;
#else
    if (!verify_mtd5_is_ota()) {
        if (err_out && err_cap)
            snprintf(err_out, err_cap, "%s", TR("未检测到海贝 OTA 分区 (mtd5)"));
        return false;
    }

    int fd = open("/dev/mtd5", O_RDWR);
    if (fd < 0) {
        shelf_log("update: open /dev/mtd5 failed: %s", strerror(errno));
        if (err_out && err_cap)
            snprintf(err_out, err_cap, "%s", TR("无法打开 OTA 分区 (/dev/mtd5)"));
        return false;
    }

    struct mtd_info_user mi;
    if (ioctl(fd, MEMGETINFO, &mi) != 0 ||
        mi.erasesize == 0 || mi.writesize == 0 || mi.writesize > 8192 ||
        mi.size < mi.erasesize) {
        close(fd);
        if (err_out && err_cap)
            snprintf(err_out, err_cap, "%s", TR("读取 OTA 分区参数失败"));
        return false;
    }

    /* Locate first non-bad eraseblock (normally offset 0, matching bootmode.sh). */
    uint32_t off = 0;
    while (off < mi.size) {
        loff_t boff = (loff_t) off;
        int bad = ioctl(fd, MEMGETBADBLOCK, &boff);
        if (bad == 0) break;
        off += mi.erasesize;
    }
    if (off >= mi.size) {
        close(fd);
        if (err_out && err_cap)
            snprintf(err_out, err_cap, "%s", TR("OTA 分区无可用擦除块"));
        return false;
    }

    struct erase_info_user ei;
    ei.start = off;
    ei.length = mi.erasesize;
    if (ioctl(fd, MEMERASE, &ei) != 0) {
        shelf_log("update: MEMERASE mtd5@0x%x failed: %s", off, strerror(errno));
        close(fd);
        if (err_out && err_cap)
            snprintf(err_out, err_cap, "%s", TR("擦除 OTA 引导标志失败"));
        return false;
    }

    /* Exact byte layout written by HiBy bootmode.sh Recovery:
     * printf "%-256s" "ota:kernel2" | nandwrite -s 0 -p /dev/mtd5 - */
    uint8_t * page = (uint8_t *) malloc(mi.writesize);
    if (!page) {
        close(fd);
        return false;
    }
    memset(page, 0xFF, mi.writesize);
    size_t hdr_len = mi.writesize < 256 ? mi.writesize : 256;
    memset(page, ' ', hdr_len);
    memcpy(page, "ota:kernel2", 11);

    bool ok = (lseek(fd, (off_t) off, SEEK_SET) == (off_t) off) &&
              (write(fd, page, mi.writesize) == (ssize_t) mi.writesize);
    free(page);
    fsync(fd);

    /* Read back and confirm "ota:kernel2" is persisted cleanly before rebooting. */
    if (ok) {
        char verify[16];
        memset(verify, 0, sizeof(verify));
        if (lseek(fd, (off_t) off, SEEK_SET) != (off_t) off ||
            read(fd, verify, sizeof(verify)) != (ssize_t) sizeof(verify) ||
            memcmp(verify, "ota:kernel2     ", 16) != 0) {
            ok = false;
        }
    }
    close(fd);

    if (!ok) {
        if (err_out && err_cap)
            snprintf(err_out, err_cap, "%s", TR("写入恢复模式引导标志失败"));
        return false;
    }

    shelf_log("update: wrote ota:kernel2 to /dev/mtd5@0x%x; rebooting into HiBy Recovery", off);
    sync();
    usleep(300000);
    reboot(RB_AUTOBOOT);
    return true;
#endif
}

void shelf_update_reboot(void)
{
    shelf_log("update: sync and reboot");
#ifndef HOST_PREVIEW
    sync();
    usleep(300000);
    reboot(RB_AUTOBOOT);
#endif
}
