#include "shelf_services.h"
#include "shelf.h"
#include "shelf_notify.h"
#include "shelf_persist.h"
#include "shelf_widgets.h"
#include "shelf_media.h"
#include "cjson/cJSON.h"

#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#define PERM_MAX_ENTRIES 64

typedef struct {
    char app_id[33];
    bool allow_banner;
    bool allow_toast;
} app_perm_entry_t;

static bool g_inited;
static app_perm_entry_t g_perms[PERM_MAX_ENTRIES];
static int g_perm_count;

static shelf_ext_widget_t g_ext_widgets[SHELF_EXT_WIDGET_MAX];
static uint32_t g_ext_widget_rev = 1;

static shelf_ext_tile_t g_ext_tiles[SHELF_EXT_TILE_MAX];
static uint32_t g_ext_tile_rev = 1;
static shelf_ext_tile_tap_cb g_tile_live_cb;

static char g_launch_app_id[33];
static char g_launch_action[64];

static bool safe_token(const char * s, size_t max_len)
{
    if (!s || !s[0]) return false;
    size_t n = strlen(s);
    if (n == 0 || n > max_len) return false;
    for (size_t i = 0; i < n; i++) {
        char c = s[i];
        bool ok = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
                  (c >= '0' && c <= '9') || c == '_' || c == '-';
        if (!ok) return false;
    }
    return true;
}

static void ensure_data_dir(void)
{
    char dir[512];
    shelf_path(dir, sizeof(dir), "/data");
    mkdir(dir, 0755);
}

static char * read_text_file(const char * path, size_t * out_len)
{
    FILE * f = fopen(path, "rb");
    if (!f) return NULL;
    if (fseek(f, 0, SEEK_END) != 0) { fclose(f); return NULL; }
    long sz = ftell(f);
    if (sz <= 0 || sz > 256 * 1024) { fclose(f); return NULL; }
    if (fseek(f, 0, SEEK_SET) != 0) { fclose(f); return NULL; }
    char * buf = (char *) malloc((size_t) sz + 1);
    if (!buf) { fclose(f); return NULL; }
    size_t got = fread(buf, 1, (size_t) sz, f);
    fclose(f);
    if (got != (size_t) sz) { free(buf); return NULL; }
    buf[sz] = '\0';
    if (out_len) *out_len = (size_t) sz;
    return buf;
}

static bool write_json_atomic(const char * rel_path, cJSON * root)
{
    ensure_data_dir();
    char path[560], tmp[600];
    shelf_path(path, sizeof(path), rel_path);
    snprintf(tmp, sizeof(tmp), "%s.tmp", path);
    char * txt = cJSON_PrintUnformatted(root);
    if (!txt) return false;
    FILE * f = fopen(tmp, "wb");
    if (!f) { free(txt); return false; }
    size_t n = strlen(txt);
    bool ok = fwrite(txt, 1, n, f) == n && fflush(f) == 0;
    fclose(f);
    free(txt);
    if (!ok) { unlink(tmp); return false; }
    if (rename(tmp, path) != 0) { unlink(tmp); return false; }
    return true;
}

static void rm_rf_dir(const char * path)
{
    if (!path || !path[0]) return;
    struct stat st;
    if (lstat(path, &st) != 0) return;
    if (!S_ISDIR(st.st_mode)) {
        unlink(path);
        return;
    }
    DIR * d = opendir(path);
    if (d) {
        struct dirent * e;
        while ((e = readdir(d)) != NULL) {
            if (strcmp(e->d_name, ".") == 0 || strcmp(e->d_name, "..") == 0) continue;
            char sub[768];
            int n = snprintf(sub, sizeof(sub), "%s/%s", path, e->d_name);
            if (n > 0 && (size_t) n < sizeof(sub)) rm_rf_dir(sub);
        }
        closedir(d);
    }
    rmdir(path);
}

/* ---------------- Per-App Permissions ---------------- */

static void perms_save(void)
{
    cJSON * root = cJSON_CreateObject();
    if (!root) return;
    for (int i = 0; i < g_perm_count; i++) {
        cJSON * obj = cJSON_CreateObject();
        cJSON_AddBoolToObject(obj, "banner", g_perms[i].allow_banner);
        cJSON_AddBoolToObject(obj, "toast", g_perms[i].allow_toast);
        cJSON_AddItemToObject(root, g_perms[i].app_id, obj);
    }
    write_json_atomic("/data/app_perms.json", root);
    cJSON_Delete(root);
}

static void perms_load(void)
{
    g_perm_count = 0;
    char path[560];
    shelf_path(path, sizeof(path), "/data/app_perms.json");
    size_t len = 0;
    char * txt = read_text_file(path, &len);
    if (!txt) return;
    cJSON * root = cJSON_ParseWithLength(txt, len);
    free(txt);
    if (!root || !cJSON_IsObject(root)) {
        if (root) cJSON_Delete(root);
        return;
    }
    cJSON * it = NULL;
    cJSON_ArrayForEach(it, root) {
        if (g_perm_count >= PERM_MAX_ENTRIES) break;
        if (!it->string || !safe_token(it->string, 32) || !cJSON_IsObject(it)) continue;
        app_perm_entry_t * e = &g_perms[g_perm_count++];
        snprintf(e->app_id, sizeof(e->app_id), "%s", it->string);
        cJSON * jb = cJSON_GetObjectItemCaseSensitive(it, "banner");
        cJSON * jt = cJSON_GetObjectItemCaseSensitive(it, "toast");
        e->allow_banner = cJSON_IsBool(jb) ? cJSON_IsTrue(jb) : true;
        e->allow_toast = cJSON_IsBool(jt) ? cJSON_IsTrue(jt) : true;
    }
    cJSON_Delete(root);
}

static app_perm_entry_t * perms_find_or_add(const char * app_id, bool create)
{
    if (!g_inited) shelf_services_init();
    if (!app_id || !app_id[0]) return NULL;
    for (int i = 0; i < g_perm_count; i++) {
        if (strcmp(g_perms[i].app_id, app_id) == 0) return &g_perms[i];
    }
    if (!create || g_perm_count >= PERM_MAX_ENTRIES || !safe_token(app_id, 32)) return NULL;
    app_perm_entry_t * e = &g_perms[g_perm_count++];
    snprintf(e->app_id, sizeof(e->app_id), "%s", app_id);
    e->allow_banner = true;
    e->allow_toast = true;
    return e;
}

bool shelf_app_perm_banner(const char * app_id)
{
    if (!app_id || !app_id[0]) return true;
    app_perm_entry_t * e = perms_find_or_add(app_id, false);
    return e ? e->allow_banner : true;
}

void shelf_app_set_perm_banner(const char * app_id, bool allow)
{
    app_perm_entry_t * e = perms_find_or_add(app_id, true);
    if (!e || e->allow_banner == allow) return;
    e->allow_banner = allow;
    perms_save();
    if (!allow) shelf_notify_cancel_all(app_id);
    shelf_log("services: app %s banner_perm=%d", app_id, allow ? 1 : 0);
}

bool shelf_app_perm_toast(const char * app_id)
{
    if (!app_id || !app_id[0]) return true;
    app_perm_entry_t * e = perms_find_or_add(app_id, false);
    return e ? e->allow_toast : true;
}

void shelf_app_set_perm_toast(const char * app_id, bool allow)
{
    app_perm_entry_t * e = perms_find_or_add(app_id, true);
    if (!e || e->allow_toast == allow) return;
    e->allow_toast = allow;
    perms_save();
    shelf_log("services: app %s toast_perm=%d", app_id, allow ? 1 : 0);
}

void shelf_app_perms_remove(const char * app_id)
{
    if (!app_id || !app_id[0]) return;
    bool changed = false;
    for (int i = 0; i < g_perm_count; i++) {
        if (strcmp(g_perms[i].app_id, app_id) == 0) {
            for (int j = i; j + 1 < g_perm_count; j++) g_perms[j] = g_perms[j + 1];
            g_perm_count--;
            changed = true;
            break;
        }
    }
    if (changed) perms_save();
}

/* ---------------- System App Policy & Uninstall ---------------- */

bool shelf_app_is_system(const char * app_id)
{
    if (!app_id || !app_id[0]) return true;
    static const char * const k_sys[] = {
        "music", "photos", "video", "clock", "settings",
        "files", "calculator", "notes", "web", "store",
    };
    for (size_t i = 0; i < sizeof(k_sys) / sizeof(k_sys[0]); i++) {
        if (strcmp(app_id, k_sys[i]) == 0) return true;
    }
    return false;
}

bool shelf_app_uninstall(const char * app_id)
{
    if (!safe_token(app_id, 32) || shelf_app_is_system(app_id)) return false;

    /* Stop cached UI and any active third-party media stream first. */
    shelf_ui_force_stop_app(app_id);

    /* Remove installed app bundle. */
    char rel[96], dir[560];
    snprintf(rel, sizeof(rel), "/apps/%s", app_id);
    shelf_path(dir, sizeof(dir), rel);
    rm_rf_dir(dir);

    /* Clean legacy root native binary if applicable (netsurf / pymo / ons). */
    if (strcmp(app_id, "netsurf") == 0 || strcmp(app_id, "pymo") == 0 ||
        strcmp(app_id, "ons") == 0) {
        char bin_rel[64], bin_path[560];
        snprintf(bin_rel, sizeof(bin_rel), "/shelf-%s", app_id);
        shelf_path(bin_path, sizeof(bin_path), bin_rel);
        unlink(bin_path);
    }

    /* Clean persisted per-app data, persist config, notifications, perms, widgets, tiles. */
    snprintf(rel, sizeof(rel), "/data/persist/%s.cfg", app_id);
    shelf_path(dir, sizeof(dir), rel);
    unlink(dir);

    shelf_notify_cancel_all(app_id);
    shelf_app_perms_remove(app_id);
    shelf_ext_widget_remove_app(app_id);
    shelf_ext_tile_remove_app(app_id);
    sync();

    shelf_ui_reload_apps();
    shelf_log("services: uninstalled app %s", app_id);
    return true;
}

/* ---------------- Third-Party Desktop Widgets ---------------- */

static void ext_widgets_save(void)
{
    cJSON * arr = cJSON_CreateArray();
    if (!arr) return;
    for (int i = 0; i < SHELF_EXT_WIDGET_MAX; i++) {
        const shelf_ext_widget_t * w = &g_ext_widgets[i];
        if (!w->used) continue;
        cJSON * o = cJSON_CreateObject();
        cJSON_AddStringToObject(o, "app_id", w->app_id);
        cJSON_AddStringToObject(o, "widget_id", w->widget_id);
        cJSON_AddStringToObject(o, "name", w->name);
        cJSON_AddNumberToObject(o, "cols", w->cols);
        cJSON_AddNumberToObject(o, "rows", w->rows);
        cJSON_AddStringToObject(o, "title", w->title);
        cJSON_AddStringToObject(o, "subtitle", w->subtitle);
        cJSON_AddStringToObject(o, "badge", w->badge);
        cJSON_AddStringToObject(o, "icon", w->icon);
        if (w->style[0]) cJSON_AddStringToObject(o, "style", w->style);
        if (w->cover[0]) cJSON_AddStringToObject(o, "cover", w->cover);
        cJSON_AddNumberToObject(o, "bg_color", (double) w->bg_color);
        cJSON_AddNumberToObject(o, "accent_color", (double) w->accent_color);
        cJSON_AddNumberToObject(o, "progress", w->progress);
        cJSON_AddItemToArray(arr, o);
    }
    write_json_atomic("/data/ext_widgets.json", arr);
    cJSON_Delete(arr);
}

static void ext_widgets_load(void)
{
    memset(g_ext_widgets, 0, sizeof(g_ext_widgets));
    char path[560];
    shelf_path(path, sizeof(path), "/data/ext_widgets.json");
    size_t len = 0;
    char * txt = read_text_file(path, &len);
    if (!txt) return;
    cJSON * arr = cJSON_ParseWithLength(txt, len);
    free(txt);
    if (!arr || !cJSON_IsArray(arr)) {
        if (arr) cJSON_Delete(arr);
        return;
    }
    int slot = 0;
    cJSON * o = NULL;
    cJSON_ArrayForEach(o, arr) {
        if (slot >= SHELF_EXT_WIDGET_MAX) break;
        if (!cJSON_IsObject(o)) continue;
        cJSON * ja = cJSON_GetObjectItemCaseSensitive(o, "app_id");
        cJSON * jw = cJSON_GetObjectItemCaseSensitive(o, "widget_id");
        if (!cJSON_IsString(ja) || !cJSON_IsString(jw)) continue;
        if (!safe_token(ja->valuestring, 32) || !safe_token(jw->valuestring, 32)) continue;
        shelf_ext_widget_t * w = &g_ext_widgets[slot++];
        w->used = true;
        snprintf(w->app_id, sizeof(w->app_id), "%s", ja->valuestring);
        snprintf(w->widget_id, sizeof(w->widget_id), "%s", jw->valuestring);
        snprintf(w->key, sizeof(w->key), "%s:%s", w->app_id, w->widget_id);
        cJSON * jn = cJSON_GetObjectItemCaseSensitive(o, "name");
        cJSON * jc = cJSON_GetObjectItemCaseSensitive(o, "cols");
        cJSON * jr = cJSON_GetObjectItemCaseSensitive(o, "rows");
        cJSON * jt = cJSON_GetObjectItemCaseSensitive(o, "title");
        cJSON * js = cJSON_GetObjectItemCaseSensitive(o, "subtitle");
        cJSON * jb = cJSON_GetObjectItemCaseSensitive(o, "badge");
        cJSON * ji = cJSON_GetObjectItemCaseSensitive(o, "icon");
        cJSON * jst = cJSON_GetObjectItemCaseSensitive(o, "style");
        cJSON * jcv = cJSON_GetObjectItemCaseSensitive(o, "cover");
        cJSON * jbg = cJSON_GetObjectItemCaseSensitive(o, "bg_color");
        cJSON * jac = cJSON_GetObjectItemCaseSensitive(o, "accent_color");
        cJSON * jp = cJSON_GetObjectItemCaseSensitive(o, "progress");
        snprintf(w->name, sizeof(w->name), "%s", cJSON_IsString(jn) && jn->valuestring[0] ? jn->valuestring : w->widget_id);
        w->cols = (cJSON_IsNumber(jc) && (int) jc->valuedouble >= 4) ? 4 : 2;
        w->rows = (cJSON_IsNumber(jr) && (int) jr->valuedouble <= 1) ? 1 : 2;
        if (w->cols == 2 && w->rows == 1) w->rows = 2; /* Supported spans: 2x2, 4x1, 4x2 */
        snprintf(w->title, sizeof(w->title), "%s", cJSON_IsString(jt) ? jt->valuestring : "");
        snprintf(w->subtitle, sizeof(w->subtitle), "%s", cJSON_IsString(js) ? js->valuestring : "");
        snprintf(w->badge, sizeof(w->badge), "%s", cJSON_IsString(jb) ? jb->valuestring : "");
        snprintf(w->icon, sizeof(w->icon), "%s", cJSON_IsString(ji) && ji->valuestring[0] ? ji->valuestring : "inventory_2");
        snprintf(w->style, sizeof(w->style), "%s", cJSON_IsString(jst) ? jst->valuestring : "");
        snprintf(w->cover, sizeof(w->cover), "%s", cJSON_IsString(jcv) ? jcv->valuestring : "");
        w->bg_color = cJSON_IsNumber(jbg) ? (uint32_t) jbg->valuedouble : shelf_color_for_id(w->app_id);
        w->accent_color = cJSON_IsNumber(jac) ? (uint32_t) jac->valuedouble : 0xD0BCFF;
        w->progress = cJSON_IsNumber(jp) ? (int) jp->valuedouble : -1;
        w->rev = 1;
    }
    cJSON_Delete(arr);
}

bool shelf_ext_widget_register(const char * app_id, const char * widget_id,
                               const char * name, int cols, int rows,
                               const char * title, const char * subtitle,
                               const char * badge, const char * icon,
                               uint32_t bg_color, uint32_t accent_color,
                               int progress)
{
    if (!g_inited) shelf_services_init();
    if (!safe_token(app_id, 32) || !safe_token(widget_id, 32)) return false;
    char key[68];
    snprintf(key, sizeof(key), "%s:%s", app_id, widget_id);

    int slot = -1;
    bool existing = false;
    for (int i = 0; i < SHELF_EXT_WIDGET_MAX; i++) {
        if (g_ext_widgets[i].used && strcmp(g_ext_widgets[i].key, key) == 0) {
            slot = i;
            existing = true;
            break;
        }
        if (!g_ext_widgets[i].used && slot < 0) slot = i;
    }
    if (slot < 0) return false;

    shelf_ext_widget_t * w = &g_ext_widgets[slot];
    w->used = true;
    snprintf(w->key, sizeof(w->key), "%s", key);
    snprintf(w->app_id, sizeof(w->app_id), "%s", app_id);
    snprintf(w->widget_id, sizeof(w->widget_id), "%s", widget_id);
    snprintf(w->name, sizeof(w->name), "%s", (name && name[0]) ? name : widget_id);
    w->cols = (cols >= 4) ? 4 : 2;
    w->rows = (rows <= 1 && w->cols == 4) ? 1 : 2;
    /* Preserve cached dynamic title/subtitle/cover on re-register so reopening an app
     * never wipes previously fetched cover art or song subtitles before a refresh. */
    if (!existing || !w->title[0])
        snprintf(w->title, sizeof(w->title), "%s", title ? title : w->name);
    if (!existing || !w->subtitle[0])
        snprintf(w->subtitle, sizeof(w->subtitle), "%s", subtitle ? subtitle : "");
    if (!existing || !w->badge[0])
        snprintf(w->badge, sizeof(w->badge), "%s", badge ? badge : "");
    snprintf(w->icon, sizeof(w->icon), "%s", (icon && icon[0]) ? icon : "inventory_2");
    w->bg_color = bg_color ? (bg_color & 0xFFFFFFu) : shelf_color_for_id(app_id);
    w->accent_color = accent_color ? (accent_color & 0xFFFFFFu) : 0xE8DEF8;
    w->progress = (progress < 0) ? -1 : (progress > 100 ? 100 : progress);
    w->rev++;
    g_ext_widget_rev++;
    ext_widgets_save();
    shelf_log("services: registered widget %s (%dx%d)", key, w->cols, w->rows);
    return true;
}

bool shelf_ext_widget_set_style_cover(const char * app_id, const char * widget_id,
                                      const char * style, const char * cover_path)
{
    if (!g_inited) shelf_services_init();
    if (!safe_token(app_id, 32) || !safe_token(widget_id, 32)) return false;
    char key[68];
    snprintf(key, sizeof(key), "%s:%s", app_id, widget_id);
    for (int i = 0; i < SHELF_EXT_WIDGET_MAX; i++) {
        shelf_ext_widget_t * w = &g_ext_widgets[i];
        if (!w->used || strcmp(w->key, key) != 0) continue;
        bool changed = false;
        if (style && strcmp(w->style, style) != 0) {
            snprintf(w->style, sizeof(w->style), "%s", style);
            changed = true;
        }
        if (cover_path) {
            snprintf(w->cover, sizeof(w->cover), "%s", cover_path);
            changed = true;
        }
        if (changed) {
            w->rev++;
            g_ext_widget_rev++;
            ext_widgets_save();
        }
        return true;
    }
    return false;
}

bool shelf_ext_widget_update(const char * app_id, const char * widget_id,
                             const char * title, const char * subtitle,
                             const char * badge, int progress,
                             bool has_bg, uint32_t bg_color,
                             bool has_accent, uint32_t accent_color)
{
    if (!g_inited) shelf_services_init();
    if (!safe_token(app_id, 32) || !safe_token(widget_id, 32)) return false;
    char key[68];
    snprintf(key, sizeof(key), "%s:%s", app_id, widget_id);
    for (int i = 0; i < SHELF_EXT_WIDGET_MAX; i++) {
        shelf_ext_widget_t * w = &g_ext_widgets[i];
        if (!w->used || strcmp(w->key, key) != 0) continue;
        if (title) snprintf(w->title, sizeof(w->title), "%s", title);
        if (subtitle) snprintf(w->subtitle, sizeof(w->subtitle), "%s", subtitle);
        if (badge) snprintf(w->badge, sizeof(w->badge), "%s", badge);
        if (progress >= -1) w->progress = progress > 100 ? 100 : progress;
        if (has_bg) w->bg_color = bg_color & 0xFFFFFFu;
        if (has_accent) w->accent_color = accent_color & 0xFFFFFFu;
        w->rev++;
        g_ext_widget_rev++;
        ext_widgets_save();
        return true;
    }
    return false;
}

bool shelf_ext_widget_remove(const char * app_id, const char * widget_id)
{
    if (!g_inited) shelf_services_init();
    if (!safe_token(app_id, 32) || !safe_token(widget_id, 32)) return false;
    char key[68];
    snprintf(key, sizeof(key), "%s:%s", app_id, widget_id);
    for (int i = 0; i < SHELF_EXT_WIDGET_MAX; i++) {
        if (g_ext_widgets[i].used && strcmp(g_ext_widgets[i].key, key) == 0) {
            memset(&g_ext_widgets[i], 0, sizeof(g_ext_widgets[i]));
            g_ext_widget_rev++;
            ext_widgets_save();
            shelf_widgets_remove_ext_key(key);
            return true;
        }
    }
    return false;
}

void shelf_ext_widget_remove_app(const char * app_id)
{
    if (!app_id || !app_id[0]) return;
    bool changed = false;
    for (int i = 0; i < SHELF_EXT_WIDGET_MAX; i++) {
        if (g_ext_widgets[i].used && strcmp(g_ext_widgets[i].app_id, app_id) == 0) {
            char key[68];
            snprintf(key, sizeof(key), "%s", g_ext_widgets[i].key);
            memset(&g_ext_widgets[i], 0, sizeof(g_ext_widgets[i]));
            shelf_widgets_remove_ext_key(key);
            changed = true;
        }
    }
    if (changed) {
        g_ext_widget_rev++;
        ext_widgets_save();
    }
}

int shelf_ext_widget_count(void)
{
    if (!g_inited) shelf_services_init();
    int n = 0;
    for (int i = 0; i < SHELF_EXT_WIDGET_MAX; i++)
        if (g_ext_widgets[i].used) n++;
    return n;
}

int shelf_ext_widget_count_for_app(const char * app_id)
{
    if (!g_inited) shelf_services_init();
    if (!app_id || !app_id[0]) return 0;
    int n = 0;
    for (int i = 0; i < SHELF_EXT_WIDGET_MAX; i++)
        if (g_ext_widgets[i].used && strcmp(g_ext_widgets[i].app_id, app_id) == 0) n++;
    return n;
}

const shelf_ext_widget_t * shelf_ext_widget_get(int index)
{
    if (!g_inited) shelf_services_init();
    if (index < 0) return NULL;
    int k = 0;
    for (int i = 0; i < SHELF_EXT_WIDGET_MAX; i++) {
        if (!g_ext_widgets[i].used) continue;
        if (k == index) return &g_ext_widgets[i];
        k++;
    }
    return NULL;
}

const shelf_ext_widget_t * shelf_ext_widget_find(const char * key)
{
    if (!g_inited) shelf_services_init();
    if (!key || !key[0]) return NULL;
    for (int i = 0; i < SHELF_EXT_WIDGET_MAX; i++) {
        if (g_ext_widgets[i].used && strcmp(g_ext_widgets[i].key, key) == 0)
            return &g_ext_widgets[i];
    }
    return NULL;
}

uint32_t shelf_ext_widget_global_rev(void)
{
    return g_ext_widget_rev;
}

/* ---------------- Third-Party Control Center Tiles ---------------- */

static void ext_tiles_save(void)
{
    cJSON * arr = cJSON_CreateArray();
    if (!arr) return;
    for (int i = 0; i < SHELF_EXT_TILE_MAX; i++) {
        const shelf_ext_tile_t * t = &g_ext_tiles[i];
        if (!t->used) continue;
        cJSON * o = cJSON_CreateObject();
        cJSON_AddNumberToObject(o, "slot", i);
        cJSON_AddStringToObject(o, "app_id", t->app_id);
        cJSON_AddStringToObject(o, "tile_id", t->tile_id);
        cJSON_AddStringToObject(o, "title", t->title);
        cJSON_AddStringToObject(o, "state_text", t->state_text);
        cJSON_AddStringToObject(o, "icon", t->icon);
        cJSON_AddNumberToObject(o, "accent_color", (double) t->accent_color);
        cJSON_AddBoolToObject(o, "active", t->active);
        cJSON_AddBoolToObject(o, "open_on_tap", t->open_on_tap);
        cJSON_AddStringToObject(o, "action", t->action);
        cJSON_AddItemToArray(arr, o);
    }
    write_json_atomic("/data/ext_tiles.json", arr);
    cJSON_Delete(arr);
}

static void ext_tiles_load(void)
{
    memset(g_ext_tiles, 0, sizeof(g_ext_tiles));
    char path[560];
    shelf_path(path, sizeof(path), "/data/ext_tiles.json");
    size_t len = 0;
    char * txt = read_text_file(path, &len);
    if (!txt) return;
    cJSON * arr = cJSON_ParseWithLength(txt, len);
    free(txt);
    if (!arr || !cJSON_IsArray(arr)) {
        if (arr) cJSON_Delete(arr);
        return;
    }
    cJSON * o = NULL;
    cJSON_ArrayForEach(o, arr) {
        if (!cJSON_IsObject(o)) continue;
        cJSON * ja = cJSON_GetObjectItemCaseSensitive(o, "app_id");
        cJSON * jt = cJSON_GetObjectItemCaseSensitive(o, "tile_id");
        if (!cJSON_IsString(ja) || !cJSON_IsString(jt)) continue;
        if (!safe_token(ja->valuestring, 32) || !safe_token(jt->valuestring, 32)) continue;
        int slot = -1;
        cJSON * js = cJSON_GetObjectItemCaseSensitive(o, "slot");
        if (cJSON_IsNumber(js)) {
            int cand = (int) js->valuedouble;
            if (cand >= 0 && cand < SHELF_EXT_TILE_MAX && !g_ext_tiles[cand].used) slot = cand;
        }
        if (slot < 0) {
            for (int i = 0; i < SHELF_EXT_TILE_MAX; i++) {
                if (!g_ext_tiles[i].used) { slot = i; break; }
            }
        }
        if (slot < 0) break;

        shelf_ext_tile_t * t = &g_ext_tiles[slot];
        t->used = true;
        snprintf(t->app_id, sizeof(t->app_id), "%s", ja->valuestring);
        snprintf(t->tile_id, sizeof(t->tile_id), "%s", jt->valuestring);
        snprintf(t->key, sizeof(t->key), "%s:%s", t->app_id, t->tile_id);
        cJSON * jti = cJSON_GetObjectItemCaseSensitive(o, "title");
        cJSON * jst = cJSON_GetObjectItemCaseSensitive(o, "state_text");
        cJSON * jic = cJSON_GetObjectItemCaseSensitive(o, "icon");
        cJSON * jac = cJSON_GetObjectItemCaseSensitive(o, "accent_color");
        cJSON * jon = cJSON_GetObjectItemCaseSensitive(o, "active");
        cJSON * jop = cJSON_GetObjectItemCaseSensitive(o, "open_on_tap");
        cJSON * jact = cJSON_GetObjectItemCaseSensitive(o, "action");
        snprintf(t->title, sizeof(t->title), "%s", cJSON_IsString(jti) && jti->valuestring[0] ? jti->valuestring : t->tile_id);
        snprintf(t->state_text, sizeof(t->state_text), "%s", cJSON_IsString(jst) ? jst->valuestring : "");
        snprintf(t->icon, sizeof(t->icon), "%s", cJSON_IsString(jic) && jic->valuestring[0] ? jic->valuestring : "inventory_2");
        t->accent_color = cJSON_IsNumber(jac) ? (uint32_t) jac->valuedouble : shelf_color_for_id(t->app_id);
        t->active = cJSON_IsBool(jon) && cJSON_IsTrue(jon);
        t->open_on_tap = cJSON_IsBool(jop) && cJSON_IsTrue(jop);
        snprintf(t->action, sizeof(t->action), "%s", cJSON_IsString(jact) ? jact->valuestring : "");
        t->rev = 1;
    }
    cJSON_Delete(arr);
}

bool shelf_ext_tile_register(const char * app_id, const char * tile_id,
                             const char * title, const char * state_text,
                             const char * icon, bool active,
                             uint32_t accent_color, bool open_on_tap,
                             const char * action)
{
    if (!g_inited) shelf_services_init();
    if (!safe_token(app_id, 32) || !safe_token(tile_id, 32)) return false;
    char key[68];
    snprintf(key, sizeof(key), "%s:%s", app_id, tile_id);

    int slot = -1;
    for (int i = 0; i < SHELF_EXT_TILE_MAX; i++) {
        if (g_ext_tiles[i].used && strcmp(g_ext_tiles[i].key, key) == 0) {
            slot = i;
            break;
        }
        if (!g_ext_tiles[i].used && slot < 0) slot = i;
    }
    if (slot < 0) return false;

    shelf_ext_tile_t * t = &g_ext_tiles[slot];
    t->used = true;
    snprintf(t->key, sizeof(t->key), "%s", key);
    snprintf(t->app_id, sizeof(t->app_id), "%s", app_id);
    snprintf(t->tile_id, sizeof(t->tile_id), "%s", tile_id);
    snprintf(t->title, sizeof(t->title), "%s", (title && title[0]) ? title : tile_id);
    snprintf(t->state_text, sizeof(t->state_text), "%s", state_text ? state_text : "");
    snprintf(t->icon, sizeof(t->icon), "%s", (icon && icon[0]) ? icon : "inventory_2");
    t->accent_color = accent_color ? (accent_color & 0xFFFFFFu) : shelf_color_for_id(app_id);
    t->active = active;
    t->open_on_tap = open_on_tap;
    snprintf(t->action, sizeof(t->action), "%s", action ? action : "");
    t->rev++;
    g_ext_tile_rev++;
    ext_tiles_save();
    shelf_log("services: registered cc tile %s (slot=%d)", key, slot);
    return true;
}

bool shelf_ext_tile_set_state(const char * app_id, const char * tile_id,
                              bool has_active, bool active,
                              const char * title, const char * state_text,
                              const char * icon)
{
    if (!g_inited) shelf_services_init();
    if (!safe_token(app_id, 32) || !safe_token(tile_id, 32)) return false;
    char key[68];
    snprintf(key, sizeof(key), "%s:%s", app_id, tile_id);
    for (int i = 0; i < SHELF_EXT_TILE_MAX; i++) {
        shelf_ext_tile_t * t = &g_ext_tiles[i];
        if (!t->used || strcmp(t->key, key) != 0) continue;
        if (has_active) t->active = active;
        if (title && title[0]) snprintf(t->title, sizeof(t->title), "%s", title);
        if (state_text) snprintf(t->state_text, sizeof(t->state_text), "%s", state_text);
        if (icon && icon[0]) snprintf(t->icon, sizeof(t->icon), "%s", icon);
        t->rev++;
        g_ext_tile_rev++;
        ext_tiles_save();
        return true;
    }
    return false;
}

bool shelf_ext_tile_remove(const char * app_id, const char * tile_id)
{
    if (!g_inited) shelf_services_init();
    if (!safe_token(app_id, 32) || !safe_token(tile_id, 32)) return false;
    char key[68];
    snprintf(key, sizeof(key), "%s:%s", app_id, tile_id);
    for (int i = 0; i < SHELF_EXT_TILE_MAX; i++) {
        if (g_ext_tiles[i].used && strcmp(g_ext_tiles[i].key, key) == 0) {
            memset(&g_ext_tiles[i], 0, sizeof(g_ext_tiles[i]));
            g_ext_tile_rev++;
            ext_tiles_save();
            return true;
        }
    }
    return false;
}

void shelf_ext_tile_remove_app(const char * app_id)
{
    if (!app_id || !app_id[0]) return;
    bool changed = false;
    for (int i = 0; i < SHELF_EXT_TILE_MAX; i++) {
        if (g_ext_tiles[i].used && strcmp(g_ext_tiles[i].app_id, app_id) == 0) {
            memset(&g_ext_tiles[i], 0, sizeof(g_ext_tiles[i]));
            changed = true;
        }
    }
    if (changed) {
        g_ext_tile_rev++;
        ext_tiles_save();
    }
}

int shelf_ext_tile_count(void)
{
    if (!g_inited) shelf_services_init();
    int n = 0;
    for (int i = 0; i < SHELF_EXT_TILE_MAX; i++)
        if (g_ext_tiles[i].used) n++;
    return n;
}

int shelf_ext_tile_count_for_app(const char * app_id)
{
    if (!g_inited) shelf_services_init();
    if (!app_id || !app_id[0]) return 0;
    int n = 0;
    for (int i = 0; i < SHELF_EXT_TILE_MAX; i++)
        if (g_ext_tiles[i].used && strcmp(g_ext_tiles[i].app_id, app_id) == 0) n++;
    return n;
}

const shelf_ext_tile_t * shelf_ext_tile_get_slot(int slot)
{
    if (!g_inited) shelf_services_init();
    if (slot < 0 || slot >= SHELF_EXT_TILE_MAX || !g_ext_tiles[slot].used) return NULL;
    return &g_ext_tiles[slot];
}

uint32_t shelf_ext_tile_global_rev(void)
{
    return g_ext_tile_rev;
}

void shelf_ext_tile_set_live_handler(shelf_ext_tile_tap_cb cb)
{
    g_tile_live_cb = cb;
}

bool shelf_ext_tile_trigger(int slot, bool * out_open_app, char * out_app_id, size_t app_cap)
{
    if (out_open_app) *out_open_app = false;
    if (out_app_id && app_cap > 0) out_app_id[0] = '\0';
    if (slot < 0 || slot >= SHELF_EXT_TILE_MAX || !g_ext_tiles[slot].used) return false;
    shelf_ext_tile_t * t = &g_ext_tiles[slot];
    t->active = !t->active;
    t->rev++;
    g_ext_tile_rev++;
    ext_tiles_save();

    bool handled = false;
    if (g_tile_live_cb)
        handled = g_tile_live_cb(t->app_id, t->tile_id, t->active);

    if (t->open_on_tap || (!handled && t->action[0])) {
        shelf_services_set_launch_action(t->app_id, t->action[0] ? t->action : t->tile_id);
        if (out_open_app) *out_open_app = true;
        if (out_app_id && app_cap > 0) snprintf(out_app_id, app_cap, "%s", t->app_id);
    }
    return true;
}

/* ---------------- Launch Action Handoff ---------------- */

void shelf_services_set_launch_action(const char * app_id, const char * action)
{
    snprintf(g_launch_app_id, sizeof(g_launch_app_id), "%s", app_id ? app_id : "");
    snprintf(g_launch_action, sizeof(g_launch_action), "%s", action ? action : "");
}

bool shelf_services_take_launch_action(const char * app_id, char * out_action, size_t cap)
{
    if (out_action && cap > 0) out_action[0] = '\0';
    if (!app_id || !app_id[0] || !g_launch_app_id[0] ||
        strcmp(g_launch_app_id, app_id) != 0)
        return false;
    if (out_action && cap > 0) snprintf(out_action, cap, "%s", g_launch_action);
    g_launch_app_id[0] = '\0';
    g_launch_action[0] = '\0';
    return true;
}

/* ---------------- Lifecycle ---------------- */

void shelf_services_init(void)
{
    if (g_inited) return;
    g_inited = true;
    perms_load();
    ext_widgets_load();
    ext_tiles_load();
}

void shelf_services_prune_uninstalled(void)
{
    if (!g_inited) shelf_services_init();
    bool w_chg = false, t_chg = false;
    for (int i = 0; i < SHELF_EXT_WIDGET_MAX; i++) {
        if (g_ext_widgets[i].used && shelf_app_find(g_ext_widgets[i].app_id) < 0) {
            char key[68];
            snprintf(key, sizeof(key), "%s", g_ext_widgets[i].key);
            memset(&g_ext_widgets[i], 0, sizeof(g_ext_widgets[i]));
            shelf_widgets_remove_ext_key(key);
            w_chg = true;
        }
    }
    for (int i = 0; i < SHELF_EXT_TILE_MAX; i++) {
        if (g_ext_tiles[i].used && shelf_app_find(g_ext_tiles[i].app_id) < 0) {
            memset(&g_ext_tiles[i], 0, sizeof(g_ext_tiles[i]));
            t_chg = true;
        }
    }
    if (w_chg) { g_ext_widget_rev++; ext_widgets_save(); }
    if (t_chg) { g_ext_tile_rev++; ext_tiles_save(); }
}
