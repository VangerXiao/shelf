/* R1 Shelf App Store (应用市场)
 * Fetches official/custom app registry from GitHub (respecting Wi-Fi Settings
 * GitHub Proxy!), downloads Mini-App bundles or Native ELF binaries atomically,
 * updates desktop icons live via shelf_ui_reload_apps(), and supports Open /
 * Update / Uninstall cleanly. */

#define _GNU_SOURCE
#include "shelf.h"
#include "shelf_app_api.h"
#include "shelf_http.h"
#include "shelf_icon.h"
#include "shelf_image.h"
#include "shelf_persist.h"
#include "shelf_ui_config.h"
#include "cjson/cJSON.h"
#include "misc/cache/instance/lv_image_cache.h"

#include <ctype.h>
#include <dirent.h>
#include <errno.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <unistd.h>

#define STORE_INDEX_URL "https://raw.githubusercontent.com/VangerXiao/shelf/master/store/index.json"
#define STORE_MAX_APPS   32
#define STORE_MAX_FILES  16
#define STORE_MAX_PACKS  4

typedef struct {
    char rel_path[128];
    char url[512];
    bool is_exec;
} store_file_t;

typedef struct {
    char pack[32];
    char url[512];
} store_pack_icon_t;

typedef struct {
    char id[33];
    char name[65];
    char version[24];
    char type[16];      /* "miniapp" or "external" */
    char author[64];
    char category[32];
    char summary[256];
    char icon_url[512];
    uint32_t color;
    int size_kb;
    store_file_t files[STORE_MAX_FILES];
    int file_count;
    store_pack_icon_t pack_icons[STORE_MAX_PACKS];
    int pack_icon_count;
    char icon_local[640];
} store_entry_t;

typedef struct {
    lv_obj_t * img_obj;
    uint16_t * px;
    lv_image_dsc_t dsc;
} store_icon_slot_t;

static pthread_mutex_t g_lock = PTHREAD_MUTEX_INITIALIZER;
static atomic_uint g_gen;
static bool g_open;
static bool g_persist_registered;
static char g_cache_dir[560];

/* Shared catalog & worker state (protected by g_lock) */
static store_entry_t g_entries[STORE_MAX_APPS];
static int g_entry_count;
static bool g_catalog_loading;
static bool g_catalog_loaded;
static char g_catalog_err[192];
static bool g_busy_install;
static char g_install_id[33];
static int g_install_step;
static int g_install_total;
static char g_install_status[96];
static bool g_install_done_flag;
static bool g_install_ok_flag;
static char g_install_toast[128];
static unsigned int g_state_seq;
static unsigned int g_ui_rendered_seq;

/* UI widgets (UI thread only) */
static lv_obj_t * g_root;
static lv_obj_t * g_list;
static lv_obj_t * g_refresh_wrap;
static lv_obj_t * g_proxy_lbl;
static lv_obj_t * g_filter_btns[4];
static lv_obj_t * g_confirm_modal;
static char g_confirm_uninst_id[33];
static int g_filter_idx; /* 0=全部 1=已安装 2=Mini-App 3=原生应用 */
static store_icon_slot_t g_icon_slots[STORE_MAX_APPS];

/* ---------------- Helpers ---------------- */

static uint64_t fnv1a_64(const char * s)
{
    uint64_t h = 14695981039346656037ull;
    for (const unsigned char * p = (const unsigned char *) s; p && *p; p++) {
        h ^= (uint64_t) *p;
        h *= 1099511628211ull;
    }
    return h;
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
    if (!d) {
        unlink(dir);
        return;
    }
    struct dirent * e;
    while ((e = readdir(d)) != NULL) {
        if (strcmp(e->d_name, ".") == 0 || strcmp(e->d_name, "..") == 0) continue;
        char full[700];
        snprintf(full, sizeof(full), "%s/%s", dir, e->d_name);
        struct stat st;
        if (lstat(full, &st) == 0 && S_ISDIR(st.st_mode))
            rm_rf(full);
        else
            unlink(full);
    }
    closedir(d);
    rmdir(dir);
}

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
    if (!s || !s[0] || s[0] == '/' || strstr(s, "..") || strchr(s, '\\')) return false;
    return strlen(s) < 120;
}

static uint32_t parse_color_hex(const char * s, uint32_t fallback)
{
    if (!s || !s[0]) return fallback;
    if (s[0] == '#') s++;
    char * end = NULL;
    unsigned long v = strtoul(s, &end, 16);
    if (!end || *end != '\0') return fallback;
    return (uint32_t) (v & 0xFFFFFFul);
}

static const char * store_catalog_url(char * out, size_t cap)
{
    /* Optional override file <SHELF_ROOT>/store_url.cfg for custom registries. */
    char cfg[640];
    shelf_path(cfg, sizeof(cfg), "/store_url.cfg");
    FILE * f = fopen(cfg, "r");
    if (f) {
        char line[512] = "";
        if (fgets(line, sizeof(line), f)) {
            char * nl = strpbrk(line, "\r\n");
            if (nl) *nl = '\0';
            if (strncmp(line, "http://", 7) == 0 || strncmp(line, "https://", 8) == 0) {
                fclose(f);
                snprintf(out, cap, "%s", line);
                return out;
            }
        }
        fclose(f);
    }
    snprintf(out, cap, "%s", STORE_INDEX_URL);
    return out;
}

static void free_icon_slots(void)
{
    for (int i = 0; i < STORE_MAX_APPS; i++) {
        if (g_icon_slots[i].px) {
            lv_image_cache_drop(&g_icon_slots[i].dsc);
            free(g_icon_slots[i].px);
            g_icon_slots[i].px = NULL;
        }
        g_icon_slots[i].img_obj = NULL;
    }
}

/* ---------------- Background Worker: Catalog + Icons ---------------- */

static bool parse_catalog_json(const char * body, size_t len)
{
    cJSON * root = cJSON_ParseWithLength(body, len);
    if (!root) return false;
    cJSON * apps = cJSON_GetObjectItemCaseSensitive(root, "apps");
    if (!cJSON_IsArray(apps)) {
        cJSON_Delete(root);
        return false;
    }

    store_entry_t * parsed = (store_entry_t *) calloc(STORE_MAX_APPS, sizeof(*parsed));
    if (!parsed) { cJSON_Delete(root); return false; }
    int count = 0;

    cJSON * item = NULL;
    cJSON_ArrayForEach(item, apps) {
        if (count >= STORE_MAX_APPS) break;
        if (!cJSON_IsObject(item)) continue;
        cJSON * jid = cJSON_GetObjectItemCaseSensitive(item, "id");
        cJSON * jname = cJSON_GetObjectItemCaseSensitive(item, "name");
        if (!cJSON_IsString(jid) || !safe_id(jid->valuestring)) continue;
        if (!cJSON_IsString(jname) || !jname->valuestring[0]) continue;

        store_entry_t * e = &parsed[count];
        snprintf(e->id, sizeof(e->id), "%s", jid->valuestring);
        snprintf(e->name, sizeof(e->name), "%s", jname->valuestring);

        cJSON * v;
        if ((v = cJSON_GetObjectItemCaseSensitive(item, "version")) && cJSON_IsString(v))
            snprintf(e->version, sizeof(e->version), "%s", v->valuestring);
        else
            snprintf(e->version, sizeof(e->version), "1.0");
        if ((v = cJSON_GetObjectItemCaseSensitive(item, "type")) && cJSON_IsString(v))
            snprintf(e->type, sizeof(e->type), "%s", v->valuestring);
        else
            snprintf(e->type, sizeof(e->type), "miniapp");
        if ((v = cJSON_GetObjectItemCaseSensitive(item, "author")) && cJSON_IsString(v))
            snprintf(e->author, sizeof(e->author), "%s", v->valuestring);
        if ((v = cJSON_GetObjectItemCaseSensitive(item, "category")) && cJSON_IsString(v))
            snprintf(e->category, sizeof(e->category), "%s", v->valuestring);
        if ((v = cJSON_GetObjectItemCaseSensitive(item, "summary")) && cJSON_IsString(v))
            snprintf(e->summary, sizeof(e->summary), "%s", v->valuestring);
        if ((v = cJSON_GetObjectItemCaseSensitive(item, "icon_url")) && cJSON_IsString(v))
            snprintf(e->icon_url, sizeof(e->icon_url), "%s", v->valuestring);
        if ((v = cJSON_GetObjectItemCaseSensitive(item, "color")) && cJSON_IsString(v))
            e->color = parse_color_hex(v->valuestring, 0x6750A4);
        else
            e->color = 0x6750A4;
        if ((v = cJSON_GetObjectItemCaseSensitive(item, "size_kb")) && cJSON_IsNumber(v))
            e->size_kb = (int) v->valuedouble;

        cJSON * files = cJSON_GetObjectItemCaseSensitive(item, "files");
        if (cJSON_IsArray(files)) {
            cJSON * f = NULL;
            cJSON_ArrayForEach(f, files) {
                if (e->file_count >= STORE_MAX_FILES) break;
                cJSON * fp = cJSON_GetObjectItemCaseSensitive(f, "path");
                cJSON * fu = cJSON_GetObjectItemCaseSensitive(f, "url");
                cJSON * fx = cJSON_GetObjectItemCaseSensitive(f, "exec");
                if (cJSON_IsString(fp) && safe_rel_path(fp->valuestring) &&
                    cJSON_IsString(fu) && fu->valuestring[0]) {
                    store_file_t * sf = &e->files[e->file_count++];
                    snprintf(sf->rel_path, sizeof(sf->rel_path), "%s", fp->valuestring);
                    snprintf(sf->url, sizeof(sf->url), "%s", fu->valuestring);
                    sf->is_exec = cJSON_IsTrue(fx);
                }
            }
        }

        cJSON * packs = cJSON_GetObjectItemCaseSensitive(item, "icon_packs");
        if (cJSON_IsArray(packs)) {
            cJSON * pk = NULL;
            cJSON_ArrayForEach(pk, packs) {
                if (e->pack_icon_count >= STORE_MAX_PACKS) break;
                cJSON * pn = cJSON_GetObjectItemCaseSensitive(pk, "pack");
                cJSON * pu = cJSON_GetObjectItemCaseSensitive(pk, "url");
                if (cJSON_IsString(pn) && safe_id(pn->valuestring) &&
                    cJSON_IsString(pu) && pu->valuestring[0]) {
                    store_pack_icon_t * sp = &e->pack_icons[e->pack_icon_count++];
                    snprintf(sp->pack, sizeof(sp->pack), "%s", pn->valuestring);
                    snprintf(sp->url, sizeof(sp->url), "%s", pu->valuestring);
                }
            }
        }

        if (e->icon_url[0]) {
            char cp[640];
            snprintf(cp, sizeof(cp), "%s/ic_%016llx.png",
                     g_cache_dir, (unsigned long long) fnv1a_64(e->icon_url));
            if (access(cp, R_OK) == 0)
                snprintf(e->icon_local, sizeof(e->icon_local), "%s", cp);
        }
        if (e->file_count > 0) count++;
    }

    cJSON_Delete(root);

    pthread_mutex_lock(&g_lock);
    memcpy(g_entries, parsed, (size_t) count * sizeof(*parsed));
    g_entry_count = count;
    g_catalog_loaded = true;
    g_catalog_err[0] = '\0';
    g_state_seq++;
    pthread_mutex_unlock(&g_lock);
    free(parsed);
    return true;
}

static void * store_fetch_catalog_thread(void * arg)
{
    unsigned int my_gen = (unsigned int) (uintptr_t) arg;
    (void) nice(5);

    char raw_url[512], req_url[768];
    store_catalog_url(raw_url, sizeof(raw_url));
    shelf_ui_rewrite_github_url(raw_url, req_url, sizeof(req_url));
    shelf_log("store: fetching catalog %s", req_url);

    int status = 0;
    char * body = NULL;
    size_t blen = 0;
    bool ok = shelf_http_call("GET", req_url, NULL, NULL, 0, 12000, 512u * 1024u,
                              &status, &body, &blen, NULL, 0);

    /* Fallback: if proxy fails, try direct once; or load local bundled fallback if offline in preview. */
    if ((!ok || status != 200) && strcmp(req_url, raw_url) != 0 &&
        my_gen == atomic_load(&g_gen)) {
        free(body); body = NULL; blen = 0; status = 0;
        shelf_log("store: proxy failed, trying direct %s", raw_url);
        ok = shelf_http_call("GET", raw_url, NULL, NULL, 0, 10000, 512u * 1024u,
                             &status, &body, &blen, NULL, 0);
    }

    bool parsed_ok = false;
    if (ok && status == 200 && body && blen > 0) {
        parsed_ok = parse_catalog_json(body, blen);
    }
    free(body);

    pthread_mutex_lock(&g_lock);
    g_catalog_loading = false;
    if (!parsed_ok) {
        if (status == 404) {
            snprintf(g_catalog_err, sizeof(g_catalog_err),
                     "商店目录返回 404\n请确认 GitHub 仓库已设为公开，或检查代理设置");
        } else if (status > 0) {
            snprintf(g_catalog_err, sizeof(g_catalog_err),
                     "拉取失败 (HTTP %d)\n可在 设置 > WLAN > WLAN 设置 中切换 GitHub 代理", status);
        } else {
            snprintf(g_catalog_err, sizeof(g_catalog_err),
                     "无法连接到 GitHub\n请检查 WLAN 连接，或在 WLAN 设置中开启 GitHub 代理");
        }
    }
    g_state_seq++;
    int n_icons = parsed_ok ? g_entry_count : 0;
    pthread_mutex_unlock(&g_lock);

    /* Sequentially fetch missing app icons (1 at a time, ultra-low RAM) */
    mkdir_p(g_cache_dir);
    for (int i = 0; i < n_icons && my_gen == atomic_load(&g_gen); i++) {
        char icon_url[512] = "";
        char local_has[640] = "";
        pthread_mutex_lock(&g_lock);
        if (i < g_entry_count) {
            snprintf(icon_url, sizeof(icon_url), "%s", g_entries[i].icon_url);
            snprintf(local_has, sizeof(local_has), "%s", g_entries[i].icon_local);
        }
        pthread_mutex_unlock(&g_lock);
        if (!icon_url[0] || local_has[0]) continue;

        char cp[640], tmp[660], eff_url[768];
        snprintf(cp, sizeof(cp), "%s/ic_%016llx.png",
                 g_cache_dir, (unsigned long long) fnv1a_64(icon_url));
        if (access(cp, R_OK) != 0) {
            snprintf(tmp, sizeof(tmp), "%s.raw", cp);
            shelf_ui_rewrite_github_url(icon_url, eff_url, sizeof(eff_url));
            bool dl = shelf_http_download(eff_url, tmp, 512u * 1024u, NULL, 0, NULL, NULL, NULL);
            if (!dl && strcmp(eff_url, icon_url) != 0)
                dl = shelf_http_download(icon_url, tmp, 512u * 1024u, NULL, 0, NULL, NULL, NULL);
            if (dl) (void) shelf_image_downscale_to_png(tmp, cp, 96);
            unlink(tmp);
        }
        if (access(cp, R_OK) == 0 && my_gen == atomic_load(&g_gen)) {
            pthread_mutex_lock(&g_lock);
            if (i < g_entry_count) {
                snprintf(g_entries[i].icon_local, sizeof(g_entries[i].icon_local), "%s", cp);
                g_state_seq++;
            }
            pthread_mutex_unlock(&g_lock);
        }
    }
    return NULL;
}

static void store_start_fetch(void)
{
    pthread_mutex_lock(&g_lock);
    if (g_catalog_loading) {
        pthread_mutex_unlock(&g_lock);
        return;
    }
    g_catalog_loading = true;
    g_catalog_err[0] = '\0';
    g_state_seq++;
    pthread_mutex_unlock(&g_lock);

    unsigned int gen = atomic_load(&g_gen);
    pthread_t th;
    pthread_attr_t attr;
    pthread_attr_init(&attr);
    pthread_attr_setdetachstate(&attr, PTHREAD_CREATE_DETACHED);
    pthread_attr_setstacksize(&attr, 256u * 1024u);
    if (pthread_create(&th, &attr, store_fetch_catalog_thread, (void *) (uintptr_t) gen) != 0) {
        pthread_mutex_lock(&g_lock);
        g_catalog_loading = false;
        g_state_seq++;
        pthread_mutex_unlock(&g_lock);
    }
    pthread_attr_destroy(&attr);
}

/* ---------------- Background Worker: Atomic App Installer ---------------- */

typedef struct {
    unsigned int gen;
    store_entry_t entry;
} store_install_job_t;

static void * store_install_thread(void * arg)
{
    store_install_job_t * job = (store_install_job_t *) arg;
    (void) nice(5);
    const store_entry_t * e = &job->entry;
    int total = e->file_count + e->pack_icon_count;
    if (total < 1) total = 1;

    char app_rel[96], app_dir[560], stage_dir[600];
    snprintf(app_rel, sizeof(app_rel), "/apps/%s", e->id);
    shelf_path(app_dir, sizeof(app_dir), app_rel);
    snprintf(stage_dir, sizeof(stage_dir), "%s/.staging", app_dir);
    rm_rf(stage_dir);
    mkdir_p(stage_dir);

    bool ok = true;
    int step = 0;

    for (int i = 0; i < e->file_count && ok; i++) {
        step++;
        pthread_mutex_lock(&g_lock);
        g_install_step = step;
        g_install_total = total;
        snprintf(g_install_status, sizeof(g_install_status),
                 "下载 %d/%d · %.32s…", step, total, e->files[i].rel_path);
        g_state_seq++;
        pthread_mutex_unlock(&g_lock);

        char dst[700];
        snprintf(dst, sizeof(dst), "%s/%s", stage_dir, e->files[i].rel_path);
        char * slash = strrchr(dst, '/');
        if (slash) { *slash = '\0'; mkdir_p(dst); *slash = '/'; }

        char eff_url[768];
        shelf_ui_rewrite_github_url(e->files[i].url, eff_url, sizeof(eff_url));
        shelf_log("store: downloading %s -> %s", eff_url, dst);
        bool dl = shelf_http_download(eff_url, dst, 32u * 1024u * 1024u, NULL, 0, NULL, NULL, NULL);
        if (!dl && strcmp(eff_url, e->files[i].url) != 0) {
            dl = shelf_http_download(e->files[i].url, dst, 32u * 1024u * 1024u, NULL, 0, NULL, NULL, NULL);
        }
        if (!dl) {
            ok = false;
            break;
        }
        if (e->files[i].is_exec) chmod(dst, 0755);
    }

    /* Move staged files atomically into <SHELF_ROOT>/apps/<id>/ */
    if (ok) {
        for (int i = 0; i < e->file_count && ok; i++) {
            char src[700], dst[700];
            snprintf(src, sizeof(src), "%s/%s", stage_dir, e->files[i].rel_path);
            snprintf(dst, sizeof(dst), "%s/%s", app_dir, e->files[i].rel_path);
            char * slash = strrchr(dst, '/');
            if (slash) { *slash = '\0'; mkdir_p(dst); *slash = '/'; }
            if (rename(src, dst) != 0) ok = false;
        }
    }
    rm_rf(stage_dir);

    /* Optional M3 icon pack entries (best-effort) */
    if (ok) {
        for (int i = 0; i < e->pack_icon_count; i++) {
            step++;
            pthread_mutex_lock(&g_lock);
            g_install_step = step;
            g_install_total = total;
            snprintf(g_install_status, sizeof(g_install_status),
                     "安装图标 %d/%d…", step, total);
            g_state_seq++;
            pthread_mutex_unlock(&g_lock);

            char pk_rel[128], pk_dir[560], dst[640], tmp[650], eff_url[768];
            snprintf(pk_rel, sizeof(pk_rel), "/icon_packs/%s", e->pack_icons[i].pack);
            shelf_path(pk_dir, sizeof(pk_dir), pk_rel);
            mkdir_p(pk_dir);
            snprintf(dst, sizeof(dst), "%s/%s.png", pk_dir, e->id);
            snprintf(tmp, sizeof(tmp), "%s.tmp", dst);
            shelf_ui_rewrite_github_url(e->pack_icons[i].url, eff_url, sizeof(eff_url));
            bool dl = shelf_http_download(eff_url, tmp, 512u * 1024u, NULL, 0, NULL, NULL, NULL);
            if (!dl && strcmp(eff_url, e->pack_icons[i].url) != 0)
                dl = shelf_http_download(e->pack_icons[i].url, tmp, 512u * 1024u, NULL, 0, NULL, NULL, NULL);
            if (dl) rename(tmp, dst);
            else unlink(tmp);
        }
        sync();
    }

    pthread_mutex_lock(&g_lock);
    g_busy_install = false;
    g_install_id[0] = '\0';
    g_install_status[0] = '\0';
    g_install_done_flag = true;
    g_install_ok_flag = ok;
    snprintf(g_install_toast, sizeof(g_install_toast),
             ok ? "已安装 %s，桌面图标已更新" : "安装 %s 失败，请检查网络或代理",
             e->name);
    g_state_seq++;
    pthread_mutex_unlock(&g_lock);

    free(job);
    return NULL;
}

static void store_start_install(int idx)
{
    pthread_mutex_lock(&g_lock);
    if (g_busy_install || idx < 0 || idx >= g_entry_count) {
        pthread_mutex_unlock(&g_lock);
        return;
    }
    store_install_job_t * job = (store_install_job_t *) calloc(1, sizeof(*job));
    if (!job) { pthread_mutex_unlock(&g_lock); return; }
    job->gen = atomic_load(&g_gen);
    job->entry = g_entries[idx];
    g_busy_install = true;
    snprintf(g_install_id, sizeof(g_install_id), "%s", job->entry.id);
    g_install_step = 0;
    g_install_total = job->entry.file_count + job->entry.pack_icon_count;
    snprintf(g_install_status, sizeof(g_install_status), "准备下载…");
    g_state_seq++;
    pthread_mutex_unlock(&g_lock);

    pthread_t th;
    pthread_attr_t attr;
    pthread_attr_init(&attr);
    pthread_attr_setdetachstate(&attr, PTHREAD_CREATE_DETACHED);
    pthread_attr_setstacksize(&attr, 256u * 1024u);
    if (pthread_create(&th, &attr, store_install_thread, job) != 0) {
        free(job);
        pthread_mutex_lock(&g_lock);
        g_busy_install = false;
        g_install_id[0] = '\0';
        g_state_seq++;
        pthread_mutex_unlock(&g_lock);
    }
    pthread_attr_destroy(&attr);
}

/* ---------------- UI Rendering ---------------- */

static void render_store_ui(void);

static lv_obj_t * make_obj(lv_obj_t * p, int x, int y, int w, int h)
{
    lv_obj_t * o = lv_obj_create(p);
    lv_obj_remove_style_all(o);
    lv_obj_set_pos(o, x, y);
    lv_obj_set_size(o, w, h);
    lv_obj_clear_flag(o, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_clear_flag(o, LV_OBJ_FLAG_CLICKABLE);
    return o;
}

static void refresh_btn_cb(lv_event_t * e)
{
    lv_event_stop_bubbling(e);
    store_start_fetch();
    render_store_ui();
}

static void filter_btn_cb(lv_event_t * e)
{
    lv_event_stop_bubbling(e);
    int idx = (int) (intptr_t) lv_event_get_user_data(e);
    if (idx < 0 || idx > 3) return;
    g_filter_idx = idx;
    render_store_ui();
}

static void open_app_async_cb(void * ud)
{
    char * id = (char *) ud;
    if (id) {
        shelf_ui_switch_app(id);
        free(id);
    }
}

static void card_install_cb(lv_event_t * e)
{
    lv_event_stop_bubbling(e);
    int idx = (int) (intptr_t) lv_event_get_user_data(e);
    store_start_install(idx);
    render_store_ui();
}

static void card_open_cb(lv_event_t * e)
{
    lv_event_stop_bubbling(e);
    int idx = (int) (intptr_t) lv_event_get_user_data(e);
    char id[33] = "";
    pthread_mutex_lock(&g_lock);
    if (idx >= 0 && idx < g_entry_count) snprintf(id, sizeof(id), "%s", g_entries[idx].id);
    pthread_mutex_unlock(&g_lock);
    if (id[0]) lv_async_call(open_app_async_cb, strdup(id));
}

static void confirm_cancel_cb(lv_event_t * e)
{
    lv_event_stop_bubbling(e);
    if (g_confirm_modal) {
        lv_obj_delete(g_confirm_modal);
        g_confirm_modal = NULL;
    }
    g_confirm_uninst_id[0] = '\0';
}

static void confirm_uninstall_cb(lv_event_t * e)
{
    lv_event_stop_bubbling(e);
    char id[33];
    snprintf(id, sizeof(id), "%s", g_confirm_uninst_id);
    if (g_confirm_modal) {
        lv_obj_delete(g_confirm_modal);
        g_confirm_modal = NULL;
    }
    g_confirm_uninst_id[0] = '\0';
    if (!safe_id(id) || strcmp(id, "store") == 0) return;

    char rel[96], dir[560];
    snprintf(rel, sizeof(rel), "/apps/%s", id);
    shelf_path(dir, sizeof(dir), rel);
    rm_rf(dir);
    sync();
    shelf_ui_reload_apps();
    shelf_ui_toast("应用已卸载", 1600);
    render_store_ui();
}

static void card_uninstall_cb(lv_event_t * e)
{
    lv_event_stop_bubbling(e);
    int idx = (int) (intptr_t) lv_event_get_user_data(e);
    char id[33] = "", name[65] = "";
    pthread_mutex_lock(&g_lock);
    if (idx >= 0 && idx < g_entry_count) {
        snprintf(id, sizeof(id), "%s", g_entries[idx].id);
        snprintf(name, sizeof(name), "%s", g_entries[idx].name);
    }
    pthread_mutex_unlock(&g_lock);
    if (!id[0] || !g_root) return;

    if (g_confirm_modal) lv_obj_delete(g_confirm_modal);
    snprintf(g_confirm_uninst_id, sizeof(g_confirm_uninst_id), "%s", id);

    g_confirm_modal = make_obj(g_root, 0, 0, SHELF_W, SHELF_H);
    lv_obj_add_flag(g_confirm_modal, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(g_confirm_modal, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_set_style_bg_color(g_confirm_modal, lv_color_hex(0x000000), 0);
    lv_obj_set_style_bg_opa(g_confirm_modal, 120, 0);
    lv_obj_add_event_cb(g_confirm_modal, confirm_cancel_cb, LV_EVENT_SHORT_CLICKED, NULL);

    lv_obj_t * dlg = make_obj(g_confirm_modal, 44, 276, 392, 210);
    lv_obj_add_flag(dlg, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_bg_color(dlg, lv_color_hex(0xFFFFFF), 0);
    lv_obj_set_style_bg_opa(dlg, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(dlg, 28, 0);

    lv_obj_t * tl = lv_label_create(dlg);
    lv_label_set_text_fmt(tl, "卸载「%s」？", name);
    lv_obj_set_style_text_font(tl, g_font_24 ? g_font_24 : g_font_18, 0);
    lv_obj_set_style_text_color(tl, lv_color_hex(0x1C1B1F), 0);
    lv_obj_set_pos(tl, 24, 26);

    lv_obj_t * sub = lv_label_create(dlg);
    lv_label_set_text(sub, "将删除该应用并从桌面移除图标，已保存的账号与本地数据不会丢失。");
    lv_obj_set_style_text_font(sub, g_font_14, 0);
    lv_label_set_long_mode(sub, LV_LABEL_LONG_MODE_WRAP);
    lv_obj_set_style_text_color(sub, lv_color_hex(0x5E5A68), 0);
    lv_obj_set_pos(sub, 24, 68);
    lv_obj_set_width(sub, 344);

    lv_obj_t * cancel = make_obj(dlg, 24, 142, 164, 46);
    lv_obj_add_flag(cancel, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_bg_color(cancel, lv_color_hex(0xF3EFF8), 0);
    lv_obj_set_style_bg_opa(cancel, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(cancel, 23, 0);
    lv_obj_add_event_cb(cancel, confirm_cancel_cb, LV_EVENT_SHORT_CLICKED, NULL);
    lv_obj_t * cl = lv_label_create(cancel);
    lv_label_set_text(cl, "取消");
    lv_obj_set_style_text_font(cl, g_font_18 ? g_font_18 : g_font_14, 0);
    lv_obj_set_style_text_color(cl, lv_color_hex(0x49454F), 0);
    lv_obj_center(cl);

    lv_obj_t * ok = make_obj(dlg, 204, 142, 164, 46);
    lv_obj_add_flag(ok, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_bg_color(ok, lv_color_hex(0xDC362E), 0);
    lv_obj_set_style_bg_opa(ok, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(ok, 23, 0);
    lv_obj_add_event_cb(ok, confirm_uninstall_cb, LV_EVENT_SHORT_CLICKED, NULL);
    lv_obj_t * ol = lv_label_create(ok);
    lv_label_set_text(ol, "卸载");
    lv_obj_set_style_text_font(ol, g_font_18 ? g_font_18 : g_font_14, 0);
    lv_obj_set_style_text_color(ol, lv_color_white(), 0);
    lv_obj_center(ol);

    shelf_ui_raise_home_bar();
}

static void render_store_ui(void)
{
    if (!g_open || !g_list) return;

    store_entry_t snap[STORE_MAX_APPS];
    int count = 0;
    bool loading = false;
    char err[192] = "";
    bool busy_inst = false;
    char inst_id[33] = "";
    int inst_step = 0, inst_total = 1;
    char inst_status[96] = "";

    pthread_mutex_lock(&g_lock);
    count = g_entry_count;
    if (count > STORE_MAX_APPS) count = STORE_MAX_APPS;
    if (count > 0) memcpy(snap, g_entries, (size_t) count * sizeof(*snap));
    loading = g_catalog_loading;
    snprintf(err, sizeof(err), "%s", g_catalog_err);
    busy_inst = g_busy_install;
    snprintf(inst_id, sizeof(inst_id), "%s", g_install_id);
    inst_step = g_install_step;
    inst_total = g_install_total > 0 ? g_install_total : 1;
    snprintf(inst_status, sizeof(inst_status), "%s", g_install_status);
    g_ui_rendered_seq = g_state_seq;
    pthread_mutex_unlock(&g_lock);

    /* Update proxy badge */
    if (g_proxy_lbl) {
        if (shelf_ui_gh_proxy_enabled()) {
            lv_label_set_text_fmt(g_proxy_lbl, "GitHub 代理：%s",
                                  shelf_ui_gh_proxy_label(shelf_ui_gh_proxy_mode()));
            lv_obj_set_style_text_color(g_proxy_lbl, lv_color_hex(0x6750A4), 0);
        } else {
            lv_label_set_text(g_proxy_lbl, "GitHub 直连（可在 WLAN 设置中开启加速代理）");
            lv_obj_set_style_text_color(g_proxy_lbl, lv_color_hex(0x6E6A78), 0);
        }
    }

    /* Update top-right Refresh control (inline spinner when fetching) */
    if (g_refresh_wrap) {
        lv_obj_clean(g_refresh_wrap);
        if (loading) {
            lv_obj_t * sp = lv_spinner_create(g_refresh_wrap);
            lv_spinner_set_anim_params(sp, 900, 240);
            lv_obj_set_size(sp, 30, 30);
            lv_obj_set_style_arc_width(sp, 3, LV_PART_MAIN);
            lv_obj_set_style_arc_width(sp, 3, LV_PART_INDICATOR);
            lv_obj_set_style_arc_color(sp, lv_color_hex(0xE8DEF8), LV_PART_MAIN);
            lv_obj_set_style_arc_color(sp, lv_color_hex(0x6750A4), LV_PART_INDICATOR);
            lv_obj_center(sp);
        } else {
            lv_obj_t * btn = make_obj(g_refresh_wrap, 0, 0, 86, 40);
            lv_obj_add_flag(btn, LV_OBJ_FLAG_CLICKABLE);
            lv_obj_clear_flag(btn, LV_OBJ_FLAG_GESTURE_BUBBLE);
            lv_obj_set_style_bg_color(btn, lv_color_hex(0xF3EFF8), 0);
            lv_obj_set_style_bg_opa(btn, LV_OPA_COVER, 0);
            lv_obj_set_style_radius(btn, 20, 0);
            lv_obj_add_event_cb(btn, refresh_btn_cb, LV_EVENT_SHORT_CLICKED, NULL);
            lv_obj_t * rl = lv_label_create(btn);
            lv_label_set_text(rl, "刷新");
            lv_obj_set_style_text_font(rl, g_font_18 ? g_font_18 : g_font_14, 0);
            lv_obj_set_style_text_color(rl, lv_color_hex(0x6750A4), 0);
            lv_obj_center(rl);
        }
    }

    /* Update filter chips */
    for (int i = 0; i < 4; i++) {
        if (!g_filter_btns[i]) continue;
        bool act = (i == g_filter_idx);
        lv_obj_set_style_bg_color(g_filter_btns[i],
            lv_color_hex(act ? 0x6750A4 : 0xF3EFF8), 0);
        lv_obj_t * l = lv_obj_get_child(g_filter_btns[i], 0);
        if (l) lv_obj_set_style_text_color(l, lv_color_hex(act ? 0xFFFFFF : 0x49454F), 0);
    }

    /* Rebuild cards */
    lv_obj_clean(g_list);
    free_icon_slots();

    if (loading && count == 0) {
        lv_obj_t * sp = lv_spinner_create(g_list);
        lv_spinner_set_anim_params(sp, 900, 240);
        lv_obj_set_size(sp, 44, 44);
        lv_obj_set_style_arc_width(sp, 4, LV_PART_MAIN);
        lv_obj_set_style_arc_width(sp, 4, LV_PART_INDICATOR);
        lv_obj_set_style_arc_color(sp, lv_color_hex(0xE8DEF8), LV_PART_MAIN);
        lv_obj_set_style_arc_color(sp, lv_color_hex(0x6750A4), LV_PART_INDICATOR);
        lv_obj_set_pos(sp, 218, 160);
        lv_obj_t * lb = lv_label_create(g_list);
        lv_label_set_text(lb, "正在从 GitHub 获取应用目录…");
        lv_obj_set_style_text_font(lb, g_font_18 ? g_font_18 : g_font_14, 0);
        lv_obj_set_style_text_color(lb, lv_color_hex(0x6E6A78), 0);
        lv_obj_set_style_text_align(lb, LV_TEXT_ALIGN_CENTER, 0);
        lv_obj_set_pos(lb, 24, 222);
        lv_obj_set_width(lb, 432);
        return;
    }

    if (err[0] && count == 0) {
        lv_obj_t * card = make_obj(g_list, 22, 80, 436, 220);
        lv_obj_set_style_bg_color(card, lv_color_hex(0xFAF9FC), 0);
        lv_obj_set_style_bg_opa(card, LV_OPA_COVER, 0);
        lv_obj_set_style_radius(card, 24, 0);
        lv_obj_t * msg = lv_label_create(card);
        lv_label_set_text(msg, err);
        lv_obj_set_style_text_font(msg, g_font_14, 0);
        lv_label_set_long_mode(msg, LV_LABEL_LONG_MODE_WRAP);
        lv_obj_set_style_text_align(msg, LV_TEXT_ALIGN_CENTER, 0);
        lv_obj_set_style_text_color(msg, lv_color_hex(0x5E5A68), 0);
        lv_obj_set_pos(msg, 22, 36);
        lv_obj_set_width(msg, 392);

        lv_obj_t * retry = make_obj(card, 138, 144, 160, 46);
        lv_obj_add_flag(retry, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_set_style_bg_color(retry, lv_color_hex(0x6750A4), 0);
        lv_obj_set_style_bg_opa(retry, LV_OPA_COVER, 0);
        lv_obj_set_style_radius(retry, 23, 0);
        lv_obj_add_event_cb(retry, refresh_btn_cb, LV_EVENT_SHORT_CLICKED, NULL);
        lv_obj_t * rl = lv_label_create(retry);
        lv_label_set_text(rl, "重新加载");
        lv_obj_set_style_text_font(rl, g_font_18 ? g_font_18 : g_font_14, 0);
        lv_obj_set_style_text_color(rl, lv_color_white(), 0);
        lv_obj_center(rl);
        return;
    }

    int y = 6;
    int shown = 0;
    for (int i = 0; i < count; i++) {
        const store_entry_t * e = &snap[i];
        int installed_idx = shelf_app_find(e->id);
        bool installed = (installed_idx >= 0);
        bool is_mini = (strcmp(e->type, "miniapp") == 0);
        bool has_update = installed && g_apps[installed_idx].version[0] &&
                          strcmp(g_apps[installed_idx].version, e->version) != 0;

        if (g_filter_idx == 1 && !installed) continue;
        if (g_filter_idx == 2 && !is_mini) continue;
        if (g_filter_idx == 3 && is_mini) continue;

        bool installing_me = busy_inst && strcmp(inst_id, e->id) == 0;
        lv_obj_t * card = make_obj(g_list, 22, y, 436, 174);
        lv_obj_set_style_bg_color(card, lv_color_hex(0xFAF9FC), 0);
        lv_obj_set_style_bg_opa(card, LV_OPA_COVER, 0);
        lv_obj_set_style_radius(card, 24, 0);

        /* App Icon */
        lv_obj_t * icon_box = make_obj(card, 18, 18, 62, 62);
        lv_obj_set_style_bg_color(icon_box, lv_color_hex(e->color), 0);
        lv_obj_set_style_bg_opa(icon_box, LV_OPA_COVER, 0);
        lv_obj_set_style_radius(icon_box, 16, 0);
        lv_obj_set_style_clip_corner(icon_box, true, 0);
        if (e->icon_local[0] && access(e->icon_local, R_OK) == 0) {
            uint16_t * px = NULL;
            int iw = 0, ih = 0;
            if (shelf_image_decode_fit(e->icon_local, 64, 64, &px, &iw, &ih) && px && iw > 0) {
                g_icon_slots[i].px = px;
                memset(&g_icon_slots[i].dsc, 0, sizeof(g_icon_slots[i].dsc));
                g_icon_slots[i].dsc.header.magic = LV_IMAGE_HEADER_MAGIC;
                g_icon_slots[i].dsc.header.cf = LV_COLOR_FORMAT_RGB565;
                g_icon_slots[i].dsc.header.w = (uint32_t) iw;
                g_icon_slots[i].dsc.header.h = (uint32_t) ih;
                g_icon_slots[i].dsc.header.stride = (uint32_t) iw * 2u;
                g_icon_slots[i].dsc.data_size = (uint32_t) iw * (uint32_t) ih * 2u;
                g_icon_slots[i].dsc.data = (const uint8_t *) px;
                lv_obj_t * img = lv_image_create(icon_box);
                lv_obj_set_size(img, 62, 62);
                lv_image_set_src(img, &g_icon_slots[i].dsc);
                lv_image_set_inner_align(img, LV_IMAGE_ALIGN_COVER);
                g_icon_slots[i].img_obj = img;
            } else {
                free(px);
            }
        }
        if (!g_icon_slots[i].img_obj) {
            lv_obj_t * gl = lv_label_create(icon_box);
            char first[8] = "A";
            if (e->name[0]) {
                unsigned char c = (unsigned char) e->name[0];
                int n = (c & 0xE0) == 0xC0 ? 2 : ((c & 0xF0) == 0xE0 ? 3 : ((c & 0xF8) == 0xF0 ? 4 : 1));
                memcpy(first, e->name, (size_t) n);
                first[n] = '\0';
            }
            lv_label_set_text(gl, first);
            lv_obj_set_style_text_font(gl, g_font_24 ? g_font_24 : g_font_18, 0);
            lv_obj_set_style_text_color(gl, lv_color_white(), 0);
            lv_obj_center(gl);
        }

        /* Title + Type Badge + Meta */
        lv_obj_t * tl = lv_label_create(card);
        lv_label_set_text(tl, e->name);
        lv_obj_set_style_text_font(tl, g_font_24 ? g_font_24 : g_font_18, 0);
        lv_label_set_long_mode(tl, LV_LABEL_LONG_MODE_DOTS);
        lv_obj_set_style_text_color(tl, lv_color_hex(0x1C1B1F), 0);
        lv_obj_set_pos(tl, 94, 18);
        lv_obj_set_size(tl, 232, 30);

        lv_obj_t * badge = make_obj(card, 332, 20, 86, 26);
        lv_obj_set_style_bg_color(badge, lv_color_hex(is_mini ? 0xEADDFF : 0xD2F4EA), 0);
        lv_obj_set_style_bg_opa(badge, LV_OPA_COVER, 0);
        lv_obj_set_style_radius(badge, 13, 0);
        lv_obj_t * bl = lv_label_create(badge);
        lv_label_set_text(bl, is_mini ? "Mini-App" : "原生 ELF");
        lv_obj_set_style_text_font(bl, g_font_12 ? g_font_12 : g_font_14, 0);
        lv_obj_set_style_text_color(bl, lv_color_hex(is_mini ? 0x4F378B : 0x0B5D4B), 0);
        lv_obj_center(bl);

        lv_obj_t * ml = lv_label_create(card);
        char mbuf[96];
        if (e->size_kb >= 1024)
            snprintf(mbuf, sizeof(mbuf), "v%s · %.1f MB · %s",
                     e->version, (double) e->size_kb / 1024.0,
                     e->category[0] ? e->category : "第三方应用");
        else
            snprintf(mbuf, sizeof(mbuf), "v%s · %d KB · %s",
                     e->version, e->size_kb > 0 ? e->size_kb : 16,
                     e->category[0] ? e->category : "第三方应用");
        lv_label_set_text(ml, mbuf);
        lv_obj_set_style_text_font(ml, g_font_14, 0);
        lv_obj_set_style_text_color(ml, lv_color_hex(0x746F80), 0);
        lv_obj_set_pos(ml, 94, 52);

        /* Summary */
        lv_obj_t * sum = lv_label_create(card);
        lv_label_set_text(sum, e->summary[0] ? e->summary : "R1 Shelf 第三方扩展应用");
        lv_obj_set_style_text_font(sum, g_font_14, 0);
        lv_label_set_long_mode(sum, LV_LABEL_LONG_MODE_DOTS);
        lv_obj_set_style_text_color(sum, lv_color_hex(0x49454F), 0);
        lv_obj_set_pos(sum, 18, 86);
        lv_obj_set_size(sum, 400, 32);

        /* Bottom Action Bar */
        if (installing_me) {
            lv_obj_t * track = make_obj(card, 18, 128, 250, 8);
            lv_obj_set_style_bg_color(track, lv_color_hex(0xE8DEF8), 0);
            lv_obj_set_style_bg_opa(track, LV_OPA_COVER, 0);
            lv_obj_set_style_radius(track, 4, 0);
            int pct_w = (inst_step * 250) / inst_total;
            if (pct_w < 24) pct_w = 24;
            if (pct_w > 250) pct_w = 250;
            lv_obj_t * fill = make_obj(track, 0, 0, pct_w, 8);
            lv_obj_set_style_bg_color(fill, lv_color_hex(0x6750A4), 0);
            lv_obj_set_style_bg_opa(fill, LV_OPA_COVER, 0);
            lv_obj_set_style_radius(fill, 4, 0);

            lv_obj_t * sl = lv_label_create(card);
            lv_label_set_text(sl, inst_status[0] ? inst_status : "正在安装…");
            lv_obj_set_style_text_font(sl, g_font_12 ? g_font_12 : g_font_14, 0);
            lv_obj_set_style_text_color(sl, lv_color_hex(0x6750A4), 0);
            lv_obj_set_pos(sl, 18, 142);

            lv_obj_t * sp = lv_spinner_create(card);
            lv_spinner_set_anim_params(sp, 900, 240);
            lv_obj_set_size(sp, 30, 30);
            lv_obj_set_style_arc_width(sp, 3, LV_PART_MAIN);
            lv_obj_set_style_arc_width(sp, 3, LV_PART_INDICATOR);
            lv_obj_set_style_arc_color(sp, lv_color_hex(0xE8DEF8), LV_PART_MAIN);
            lv_obj_set_style_arc_color(sp, lv_color_hex(0x6750A4), LV_PART_INDICATOR);
            lv_obj_set_pos(sp, 384, 126);
        } else {
            lv_obj_t * au = lv_label_create(card);
            lv_label_set_text(au, e->author[0] ? e->author : "Shelf Community");
            lv_obj_set_style_text_font(au, g_font_12 ? g_font_12 : g_font_14, 0);
            lv_obj_set_style_text_color(au, lv_color_hex(0x888296), 0);
            lv_obj_set_pos(au, 18, 134);

            if (installed) {
                lv_obj_t * un = make_obj(card, 232, 120, 84, 40);
                lv_obj_add_flag(un, LV_OBJ_FLAG_CLICKABLE);
                lv_obj_clear_flag(un, LV_OBJ_FLAG_GESTURE_BUBBLE);
                lv_obj_set_style_bg_color(un, lv_color_hex(0xFCE8E6), 0);
                lv_obj_set_style_bg_opa(un, LV_OPA_COVER, 0);
                lv_obj_set_style_radius(un, 20, 0);
                lv_obj_add_event_cb(un, card_uninstall_cb, LV_EVENT_SHORT_CLICKED,
                                    (void *) (intptr_t) i);
                lv_obj_t * ul = lv_label_create(un);
                lv_label_set_text(ul, "卸载");
                lv_obj_set_style_text_font(ul, g_font_18 ? g_font_18 : g_font_14, 0);
                lv_obj_set_style_text_color(ul, lv_color_hex(0xB3261E), 0);
                lv_obj_center(ul);

                lv_obj_t * act = make_obj(card, 326, 120, 92, 40);
                lv_obj_add_flag(act, LV_OBJ_FLAG_CLICKABLE);
                lv_obj_clear_flag(act, LV_OBJ_FLAG_GESTURE_BUBBLE);
                lv_obj_set_style_bg_color(act, lv_color_hex(0x6750A4), 0);
                lv_obj_set_style_bg_opa(act, LV_OPA_COVER, 0);
                lv_obj_set_style_radius(act, 20, 0);
                lv_obj_add_event_cb(act, has_update ? card_install_cb : card_open_cb,
                                    LV_EVENT_SHORT_CLICKED, (void *) (intptr_t) i);
                lv_obj_t * al = lv_label_create(act);
                lv_label_set_text(al, has_update ? "更新" : "打开");
                lv_obj_set_style_text_font(al, g_font_18 ? g_font_18 : g_font_14, 0);
                lv_obj_set_style_text_color(al, lv_color_white(), 0);
                lv_obj_center(al);
            } else {
                lv_obj_t * ins = make_obj(card, 316, 120, 102, 40);
                lv_obj_add_flag(ins, LV_OBJ_FLAG_CLICKABLE);
                lv_obj_clear_flag(ins, LV_OBJ_FLAG_GESTURE_BUBBLE);
                lv_obj_set_style_bg_color(ins, lv_color_hex(0x6750A4), 0);
                lv_obj_set_style_bg_opa(ins, LV_OPA_COVER, 0);
                lv_obj_set_style_radius(ins, 20, 0);
                lv_obj_add_event_cb(ins, card_install_cb, LV_EVENT_SHORT_CLICKED,
                                    (void *) (intptr_t) i);
                lv_obj_t * il = lv_label_create(ins);
                lv_label_set_text(il, "安装");
                lv_obj_set_style_text_font(il, g_font_18 ? g_font_18 : g_font_14, 0);
                lv_obj_set_style_text_color(il, lv_color_white(), 0);
                lv_obj_center(il);
            }
        }

        y += 186;
        shown++;
    }

    if (shown == 0) {
        lv_obj_t * empty = lv_label_create(g_list);
        lv_label_set_text(empty, g_filter_idx == 1 ? "暂无已安装的商店应用" : "该分类下暂无应用");
        lv_obj_set_style_text_font(empty, g_font_18 ? g_font_18 : g_font_14, 0);
        lv_obj_set_style_text_color(empty, lv_color_hex(0x888296), 0);
        lv_obj_set_style_text_align(empty, LV_TEXT_ALIGN_CENTER, 0);
        lv_obj_set_pos(empty, 24, 160);
        lv_obj_set_width(empty, 432);
    } else {
        lv_obj_t * sp = make_obj(g_list, 0, y + 8, 1, 36);
        (void) sp;
    }
}

/* ---------------- App Lifecycle ---------------- */

static void store_create(lv_obj_t * parent, const shelf_app_t * app)
{
    (void) app;
    shelf_path(g_cache_dir, sizeof(g_cache_dir), "/data/store_cache");
    mkdir_p(g_cache_dir);
    if (!g_persist_registered) {
        shelf_persist_register_dir_cache("store", "应用市场", "store_icons",
                                         "商店图标缓存", g_cache_dir,
                                         20, 200, 80, "张",
                                         "缓存应用市场中展示的第三方应用图标。");
        g_persist_registered = true;
    }

    atomic_fetch_add(&g_gen, 1u);
    g_open = true;
    g_filter_idx = 0;
    g_confirm_modal = NULL;
    g_confirm_uninst_id[0] = '\0';

    g_root = make_obj(parent, 0, 0, SHELF_W, SHELF_H);
    lv_obj_add_flag(g_root, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(g_root, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_set_style_bg_color(g_root, lv_color_hex(0xFFFFFF), 0);
    lv_obj_set_style_bg_opa(g_root, LV_OPA_COVER, 0);

    lv_obj_t * title = lv_label_create(g_root);
    lv_label_set_text(title, "应用市场");
    lv_obj_set_style_text_font(title, g_font_40 ? g_font_40 : g_font_30, 0);
    lv_obj_set_style_text_color(title, lv_color_hex(0x1C1B1F), 0);
    lv_obj_set_pos(title, 24, 56);

    g_refresh_wrap = make_obj(g_root, 370, 62, 86, 40);

    g_proxy_lbl = lv_label_create(g_root);
    lv_obj_set_style_text_font(g_proxy_lbl, g_font_14, 0);
    lv_label_set_long_mode(g_proxy_lbl, LV_LABEL_LONG_MODE_DOTS);
    lv_obj_set_pos(g_proxy_lbl, 24, 114);
    lv_obj_set_width(g_proxy_lbl, 432);

    static const char * const k_filters[4] = {"全部", "已安装", "Mini-App", "原生应用"};
    static const int k_fw[4] = {78, 92, 112, 112};
    int fx = 22;
    for (int i = 0; i < 4; i++) {
        lv_obj_t * b = make_obj(g_root, fx, 146, k_fw[i], 38);
        lv_obj_add_flag(b, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_clear_flag(b, LV_OBJ_FLAG_GESTURE_BUBBLE);
        lv_obj_set_style_bg_opa(b, LV_OPA_COVER, 0);
        lv_obj_set_style_radius(b, 19, 0);
        lv_obj_add_event_cb(b, filter_btn_cb, LV_EVENT_SHORT_CLICKED, (void *) (intptr_t) i);
        lv_obj_t * bl = lv_label_create(b);
        lv_label_set_text(bl, k_filters[i]);
        lv_obj_set_style_text_font(bl, g_font_14, 0);
        lv_obj_center(bl);
        g_filter_btns[i] = b;
        fx += k_fw[i] + 10;
    }

    g_list = make_obj(g_root, 0, 198, SHELF_W, SHELF_H - 198 - 22);
    lv_obj_add_flag(g_list, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_clear_flag(g_list, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_set_scroll_dir(g_list, LV_DIR_VER);
    lv_obj_set_scrollbar_mode(g_list, LV_SCROLLBAR_MODE_OFF);

    shelf_ui_raise_home_bar();
    store_start_fetch();
    render_store_ui();
}

static void store_tick(void)
{
    if (!g_open) return;
    bool need_reload_apps = false;
    char toast_msg[128] = "";
    unsigned int seq = 0;

    pthread_mutex_lock(&g_lock);
    seq = g_state_seq;
    if (g_install_done_flag) {
        g_install_done_flag = false;
        need_reload_apps = g_install_ok_flag;
        snprintf(toast_msg, sizeof(toast_msg), "%s", g_install_toast);
    }
    pthread_mutex_unlock(&g_lock);

    if (need_reload_apps) shelf_ui_reload_apps();
    if (toast_msg[0]) shelf_ui_toast(toast_msg, 2200);
    if (seq != g_ui_rendered_seq || need_reload_apps) render_store_ui();
}

static void store_destroy(void)
{
    g_open = false;
    atomic_fetch_add(&g_gen, 1u);
    free_icon_slots();
    g_root = NULL;
    g_list = NULL;
    g_refresh_wrap = NULL;
    g_proxy_lbl = NULL;
    g_confirm_modal = NULL;
    memset(g_filter_btns, 0, sizeof(g_filter_btns));
}

static const shelf_app_ops_t g_store_app_ops = {
    .id = "store",
    .create = store_create,
    .tick = store_tick,
    .destroy = store_destroy,
};
SHELF_APP_REGISTER(g_store_app_ops);

#ifdef HOST_PREVIEW
void shelf_store_preview_load_local(const char * json_path)
{
    FILE * f = fopen(json_path, "rb");
    if (!f) return;
    fseek(f, 0, SEEK_END);
    long sz = ftell(f);
    if (sz <= 0 || sz > 512 * 1024) { fclose(f); return; }
    fseek(f, 0, SEEK_SET);
    char * buf = (char *) malloc((size_t) sz + 1);
    if (!buf) { fclose(f); return; }
    size_t got = fread(buf, 1, (size_t) sz, f);
    fclose(f);
    buf[got] = '\0';
    parse_catalog_json(buf, got);
    free(buf);
    pthread_mutex_lock(&g_lock);
    g_catalog_loading = false;
    for (int i = 0; i < g_entry_count; i++) {
        char p[640];
        snprintf(p, sizeof(p), "%s/apps/%s/icon.png", shelf_root(), g_entries[i].id);
        if (access(p, R_OK) == 0)
            snprintf(g_entries[i].icon_local, sizeof(g_entries[i].icon_local), "%s", p);
    }
    g_state_seq++;
    pthread_mutex_unlock(&g_lock);
    if (g_open) render_store_ui();
}
#endif
