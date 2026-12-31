/* R1 Shelf Local Package Inspector & Atomic Installer
 * Formats:
 *   .spkg — Shelf App Package (gzip-compressed POSIX ustar tar with app.json)
 *   .sipk — Shelf Icon Pack   (gzip-compressed POSIX ustar tar with pack.json)
 *
 * Uses zlib gzopen/gzread natively so zero external shell tools are needed,
 * rejects path traversal or core-app overwrites, and reports real byte-level
 * extraction progress.
 */
#define _GNU_SOURCE
#include "shelf_pkg.h"
#include "shelf.h"
#include "shelf_i18n.h"
#include "cjson/cJSON.h"

#include <ctype.h>
#include <dirent.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <unistd.h>
#include <zlib.h>

static bool safe_id(const char * s)
{
    if (!s || !s[0] || strlen(s) > 32) return false;
    for (const char * p = s; *p; p++) {
        if (!(isalnum((unsigned char) *p) || *p == '_' || *p == '-')) return false;
    }
    return strcmp(s, ".") != 0 && strcmp(s, "..") != 0;
}

static bool safe_rel_path(const char * s)
{
    if (!s || !s[0] || s[0] == '/' || strchr(s, '\\') || strlen(s) > 160) return false;
    const char * p = s;
    while (*p) {
        if (p[0] == '.' && p[1] == '.' && (p[2] == '/' || p[2] == '\0')) return false;
        const char * sl = strchr(p, '/');
        if (!sl) break;
        p = sl + 1;
    }
    return true;
}

static bool is_core_protected_app(const char * id)
{
    static const char * const k_core[] = {
        "music", "photos", "video", "clock", "settings",
        "files", "calculator", "notes", "web", "store",
    };
    for (size_t i = 0; i < sizeof(k_core) / sizeof(k_core[0]); i++) {
        if (strcmp(id, k_core[i]) == 0) return true;
    }
    return false;
}

static bool is_builtin_icon_pack(const char * id)
{
    return strcmp(id, "m3_tonal") == 0 || strcmp(id, "m3_vibrant") == 0;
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

static uint64_t parse_tar_octal(const uint8_t * buf, size_t len)
{
    /* Support GNU base-256 binary extension as well as standard octal */
    if (len > 0 && (buf[0] & 0x80u)) {
        uint64_t v = 0;
        for (size_t i = 1; i < len; i++) v = (v << 8) | buf[i];
        return v;
    }
    uint64_t v = 0;
    size_t i = 0;
    while (i < len && (buf[i] == ' ' || buf[i] == '\0')) i++;
    for (; i < len && buf[i] >= '0' && buf[i] <= '7'; i++) {
        v = (v << 3) | (uint64_t) (buf[i] - '0');
    }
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
    char prefix[156];
    char name[101];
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

shelf_pkg_kind_t shelf_pkg_kind_from_name(const char * filename)
{
    if (!filename) return SHELF_PKG_NONE;
    const char * dot = strrchr(filename, '.');
    if (!dot) return SHELF_PKG_NONE;
    if (strcasecmp(dot, ".spkg") == 0) return SHELF_PKG_APP;
    if (strcasecmp(dot, ".sipk") == 0) return SHELF_PKG_ICON_PACK;
    return SHELF_PKG_NONE;
}

bool shelf_pkg_inspect(const char * pkg_path, shelf_pkg_info_t * out,
                       char * err_out, size_t err_cap)
{
    if (!pkg_path || !out) return false;
    memset(out, 0, sizeof(*out));
    shelf_pkg_kind_t kind = shelf_pkg_kind_from_name(pkg_path);
    if (kind == SHELF_PKG_NONE) {
        if (err_out && err_cap) snprintf(err_out, err_cap, "%s", TR("不支持的安装包格式"));
        return false;
    }
    out->kind = kind;

    struct stat st;
    if (stat(pkg_path, &st) != 0 || st.st_size <= 0) {
        if (err_out && err_cap) snprintf(err_out, err_cap, "%s", TR("无法读取安装包"));
        return false;
    }
    out->archive_bytes = (uint64_t) st.st_size;

    gzFile gz = gzopen(pkg_path, "rb");
    if (!gz) {
        if (err_out && err_cap) snprintf(err_out, err_cap, "%s", TR("无法打开安装包"));
        return false;
    }

    const char * want_meta = (kind == SHELF_PKG_APP) ? "app.json" : "pack.json";
    char * meta_buf = NULL;
    size_t meta_len = 0;

    uint8_t hdr[512];
    while (tar_read_exact(gz, hdr, 512)) {
        if (tar_block_zero(hdr)) break;
        char rel[260];
        tar_extract_name(hdr, rel, sizeof(rel));
        uint64_t fsz = parse_tar_octal(hdr + 124, 12);
        uint8_t tf = hdr[156];
        uint64_t pad = (512u - (fsz & 511u)) & 511u;

        if (tf == '0' || tf == '\0') {
            if (!safe_rel_path(rel)) {
                free(meta_buf);
                gzclose(gz);
                if (err_out && err_cap) snprintf(err_out, err_cap, "%s", TR("安装包包含非法路径"));
                return false;
            }
            out->file_count++;
            out->total_bytes += fsz;
            if (!meta_buf && strcmp(rel, want_meta) == 0 && fsz > 0 && fsz <= 65536u) {
                meta_buf = (char *) malloc((size_t) fsz + 1);
                if (!meta_buf || !tar_read_exact(gz, meta_buf, (size_t) fsz)) {
                    free(meta_buf);
                    gzclose(gz);
                    if (err_out && err_cap) snprintf(err_out, err_cap, "%s", TR("安装包损坏"));
                    return false;
                }
                meta_buf[fsz] = '\0';
                meta_len = (size_t) fsz;
                if (pad && !tar_skip_bytes(gz, pad)) break;
                continue;
            }
        }
        if (fsz + pad > 0 && !tar_skip_bytes(gz, fsz + pad)) break;
    }
    gzclose(gz);

    if (!meta_buf || meta_len == 0) {
        free(meta_buf);
        if (err_out && err_cap)
            snprintf(err_out, err_cap, "%s",
                     kind == SHELF_PKG_APP ? TR("安装包缺少 app.json") : TR("图标包缺少 pack.json"));
        return false;
    }

    cJSON * root = cJSON_ParseWithLength(meta_buf, meta_len);
    free(meta_buf);
    if (!root) {
        if (err_out && err_cap) snprintf(err_out, err_cap, "%s", TR("安装包清单解析失败"));
        return false;
    }

    cJSON * jid = cJSON_GetObjectItemCaseSensitive(root, "id");
    cJSON * jname = cJSON_GetObjectItemCaseSensitive(root, "name");
    if (!cJSON_IsString(jid) || !safe_id(jid->valuestring)) {
        cJSON_Delete(root);
        if (err_out && err_cap) snprintf(err_out, err_cap, "%s", TR("无效的安装包 ID"));
        return false;
    }
    snprintf(out->id, sizeof(out->id), "%s", jid->valuestring);
    snprintf(out->name, sizeof(out->name), "%s",
             (cJSON_IsString(jname) && jname->valuestring[0]) ? jname->valuestring : out->id);

    cJSON * v;
    if ((v = cJSON_GetObjectItemCaseSensitive(root, "version")) && cJSON_IsString(v))
        snprintf(out->version, sizeof(out->version), "%s", v->valuestring);
    else
        snprintf(out->version, sizeof(out->version), "1.0");
    if ((v = cJSON_GetObjectItemCaseSensitive(root, "type")) && cJSON_IsString(v))
        snprintf(out->app_type, sizeof(out->app_type), "%s", v->valuestring);
    else if (kind == SHELF_PKG_APP)
        snprintf(out->app_type, sizeof(out->app_type), "miniapp");
    if ((v = cJSON_GetObjectItemCaseSensitive(root, "exec")) && cJSON_IsString(v))
        snprintf(out->exec, sizeof(out->exec), "%s", v->valuestring);
    else if ((v = cJSON_GetObjectItemCaseSensitive(root, "entry")) && cJSON_IsString(v))
        snprintf(out->exec, sizeof(out->exec), "%s", v->valuestring);
    if ((v = cJSON_GetObjectItemCaseSensitive(root, "author")) && cJSON_IsString(v))
        snprintf(out->author, sizeof(out->author), "%s", v->valuestring);
    if ((v = cJSON_GetObjectItemCaseSensitive(root, "license")) && cJSON_IsString(v))
        snprintf(out->license, sizeof(out->license), "%s", v->valuestring);
    if ((v = cJSON_GetObjectItemCaseSensitive(root, "summary")) && cJSON_IsString(v))
        snprintf(out->summary, sizeof(out->summary), "%s", v->valuestring);
    cJSON_Delete(root);

    if (kind == SHELF_PKG_APP && is_core_protected_app(out->id)) {
        if (err_out && err_cap) snprintf(err_out, err_cap, "%s", TR("不允许覆盖系统核心应用"));
        return false;
    }
    if (kind == SHELF_PKG_ICON_PACK && is_builtin_icon_pack(out->id)) {
        if (err_out && err_cap) snprintf(err_out, err_cap, "%s", TR("不允许覆盖系统内置图标包"));
        return false;
    }
    return true;
}

static bool move_tree_contents(const char * src_dir, const char * dst_dir)
{
    DIR * d = opendir(src_dir);
    if (!d) return false;
    mkdir_p(dst_dir);
    struct dirent * e;
    bool ok = true;
    while ((e = readdir(d)) != NULL && ok) {
        if (strcmp(e->d_name, ".") == 0 || strcmp(e->d_name, "..") == 0) continue;
        char sp[700], dp[700];
        snprintf(sp, sizeof(sp), "%s/%s", src_dir, e->d_name);
        snprintf(dp, sizeof(dp), "%s/%s", dst_dir, e->d_name);
        struct stat st;
        if (lstat(sp, &st) != 0) { ok = false; break; }
        if (S_ISDIR(st.st_mode)) {
            ok = move_tree_contents(sp, dp);
            rmdir(sp);
        } else {
            unlink(dp);
            if (rename(sp, dp) != 0) ok = false;
        }
    }
    closedir(d);
    return ok;
}

bool shelf_pkg_install(const char * pkg_path, const shelf_pkg_info_t * info,
                       shelf_pkg_progress_cb_t progress, void * user,
                       char * err_out, size_t err_cap)
{
    if (!pkg_path || !info || !safe_id(info->id)) return false;

    char rel_base[96], dst_dir[560], stage_dir[600], pk_stage[600];
    snprintf(rel_base, sizeof(rel_base),
             info->kind == SHELF_PKG_APP ? "/apps/%s" : "/icon_packs/%s",
             info->id);
    shelf_path(dst_dir, sizeof(dst_dir), rel_base);
    snprintf(stage_dir, sizeof(stage_dir), "%s/.staging", dst_dir);
    snprintf(pk_stage, sizeof(pk_stage), "%s/.staging_icons", dst_dir);
    rm_rf(stage_dir);
    rm_rf(pk_stage);
    mkdir_p(stage_dir);

    gzFile gz = gzopen(pkg_path, "rb");
    if (!gz) {
        rm_rf(stage_dir);
        if (err_out && err_cap) snprintf(err_out, err_cap, "%s", TR("无法打开安装包"));
        return false;
    }

    uint64_t total = info->total_bytes > 0 ? info->total_bytes : info->archive_bytes;
    uint64_t done = 0;
    uint64_t last_emit = 0;
    bool ok = true;
    bool has_extra_icons = false;
    uint8_t * copy_buf = (uint8_t *) malloc(32768u);
    if (!copy_buf) {
        gzclose(gz);
        rm_rf(stage_dir);
        return false;
    }

    if (progress) progress(0, total, user);

    uint8_t hdr[512];
    while (ok && tar_read_exact(gz, hdr, 512)) {
        if (tar_block_zero(hdr)) break;
        char rel[260];
        tar_extract_name(hdr, rel, sizeof(rel));
        uint64_t mode = parse_tar_octal(hdr + 100, 8);
        uint64_t fsz = parse_tar_octal(hdr + 124, 12);
        uint8_t tf = hdr[156];
        uint64_t pad = (512u - (fsz & 511u)) & 511u;

        if (tf == '0' || tf == '\0') {
            if (!safe_rel_path(rel)) { ok = false; break; }
            char out_file[740];
            if (info->kind == SHELF_PKG_APP && strncmp(rel, "icon_packs/", 11) == 0) {
                snprintf(out_file, sizeof(out_file), "%s/%s", pk_stage, rel + 11);
                has_extra_icons = true;
            } else {
                snprintf(out_file, sizeof(out_file), "%s/%s", stage_dir, rel);
            }
            char * slash = strrchr(out_file, '/');
            if (slash) { *slash = '\0'; mkdir_p(out_file); *slash = '/'; }

            FILE * out = fopen(out_file, "wb");
            if (!out) { ok = false; break; }
            uint64_t rem = fsz;
            while (rem > 0) {
                unsigned chunk = rem > 32768u ? 32768u : (unsigned) rem;
                int n = gzread(gz, copy_buf, chunk);
                if (n <= 0 || fwrite(copy_buf, 1, (size_t) n, out) != (size_t) n) {
                    ok = false;
                    break;
                }
                rem -= (uint64_t) n;
                done += (uint64_t) n;
                if (progress && (done - last_emit >= 32768ull || done >= total)) {
                    last_emit = done;
                    progress(done, total > done ? total : done, user);
                }
            }
            if (fclose(out) != 0) ok = false;
            if (ok && ((mode & 0111u) != 0 ||
                       (info->exec[0] && strcmp(rel, info->exec) == 0))) {
                chmod(out_file, 0755);
            }
            if (ok && pad > 0 && !tar_skip_bytes(gz, pad)) ok = false;
        } else if (fsz + pad > 0) {
            if (!tar_skip_bytes(gz, fsz + pad)) ok = false;
        }
    }

    free(copy_buf);
    gzclose(gz);

    if (ok) {
        ok = move_tree_contents(stage_dir, dst_dir);
    }
    if (ok && has_extra_icons) {
        char ip_root[560];
        shelf_path(ip_root, sizeof(ip_root), "/icon_packs");
        (void) move_tree_contents(pk_stage, ip_root);
    }
    rm_rf(stage_dir);
    rm_rf(pk_stage);

    if (ok) {
        sync();
        if (progress) progress(total, total, user);
        shelf_log("pkg: installed %s (%s v%s)", info->id,
                  info->kind == SHELF_PKG_APP ? "app" : "icon_pack", info->version);
    } else if (err_out && err_cap && !err_out[0]) {
        snprintf(err_out, err_cap, "%s", TR("解压安装失败"));
    }
    return ok;
}
