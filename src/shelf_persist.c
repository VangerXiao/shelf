#include "shelf_persist.h"
#include "shelf.h"

#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#define SHELF_PERSIST_MAX_APPS 32
#define SHELF_PERSIST_DYN_MAX  16

static const shelf_persist_app_t * g_persist_apps[SHELF_PERSIST_MAX_APPS];
static int g_persist_app_count;

void shelf_persist_register_app(const shelf_persist_app_t * app)
{
    if (!app || !app->app_id || !app->app_id[0]) return;
    for (int i = 0; i < g_persist_app_count; i++) {
        if (strcmp(g_persist_apps[i]->app_id, app->app_id) == 0) {
            g_persist_apps[i] = app;
            return;
        }
    }
    if (g_persist_app_count < SHELF_PERSIST_MAX_APPS)
        g_persist_apps[g_persist_app_count++] = app;
}

int shelf_persist_app_count(void)
{
    return g_persist_app_count;
}

const shelf_persist_app_t * shelf_persist_app_get(int index)
{
    if (index < 0 || index >= g_persist_app_count) return NULL;
    return g_persist_apps[index];
}

/* ---------------- Dynamic directory-backed cache slots ---------------- */

typedef struct {
    bool used;
    char app_id[33];
    char app_name[65];
    char item_id[48];
    char title[65];
    char unit[16];
    char note[256];
    char dir_path[512];
    char cfg_path[560];
    bool enabled;
    int limit;
    shelf_persist_item_t item;
    shelf_persist_app_t app;
} dyn_slot_t;

static dyn_slot_t g_dyn[SHELF_PERSIST_DYN_MAX];

static void dyn_save(const dyn_slot_t * s)
{
    FILE * f = fopen(s->cfg_path, "w");
    if (!f) return;
    fprintf(f, "enabled=%d\nlimit=%d\n", s->enabled ? 1 : 0, s->limit);
    fclose(f);
}

static void dyn_load(dyn_slot_t * s)
{
    FILE * f = fopen(s->cfg_path, "r");
    if (!f) return;
    char line[128];
    while (fgets(line, sizeof(line), f)) {
        int v = 0;
        if (sscanf(line, "enabled=%d", &v) == 1) s->enabled = (v != 0);
        else if (sscanf(line, "limit=%d", &v) == 1) s->limit = v;
    }
    fclose(f);
}

static void dyn_stats_impl(int idx, int * out_count, uint64_t * out_bytes)
{
    int cnt = 0;
    uint64_t bytes = 0;
    DIR * d = opendir(g_dyn[idx].dir_path);
    if (d) {
        struct dirent * e;
        while ((e = readdir(d)) != NULL) {
            if (e->d_name[0] == '.') continue;
            char full[640];
            snprintf(full, sizeof(full), "%s/%s", g_dyn[idx].dir_path, e->d_name);
            struct stat st;
            if (stat(full, &st) == 0 && S_ISREG(st.st_mode)) {
                cnt++;
                bytes += (uint64_t) st.st_size;
            }
        }
        closedir(d);
    }
    if (out_count) *out_count = cnt;
    if (out_bytes) *out_bytes = bytes;
}

static void dyn_clear_impl(int idx)
{
    DIR * d = opendir(g_dyn[idx].dir_path);
    if (!d) return;
    struct dirent * e;
    while ((e = readdir(d)) != NULL) {
        if (e->d_name[0] == '.') continue;
        char full[640];
        snprintf(full, sizeof(full), "%s/%s", g_dyn[idx].dir_path, e->d_name);
        unlink(full);
    }
    closedir(d);
}

#define DECL_DYN_OPS(N) \
    static bool dyn_get_en_##N(void) { return g_dyn[N].enabled; } \
    static void dyn_set_en_##N(bool on) { g_dyn[N].enabled = on; dyn_save(&g_dyn[N]); } \
    static int  dyn_get_lim_##N(void) { return g_dyn[N].limit; } \
    static void dyn_set_lim_##N(int v) { g_dyn[N].limit = v; dyn_save(&g_dyn[N]); } \
    static void dyn_stats_##N(int * c, uint64_t * b) { dyn_stats_impl(N, c, b); } \
    static void dyn_clear_##N(void) { dyn_clear_impl(N); }

DECL_DYN_OPS(0)  DECL_DYN_OPS(1)  DECL_DYN_OPS(2)  DECL_DYN_OPS(3)
DECL_DYN_OPS(4)  DECL_DYN_OPS(5)  DECL_DYN_OPS(6)  DECL_DYN_OPS(7)
DECL_DYN_OPS(8)  DECL_DYN_OPS(9)  DECL_DYN_OPS(10) DECL_DYN_OPS(11)
DECL_DYN_OPS(12) DECL_DYN_OPS(13) DECL_DYN_OPS(14) DECL_DYN_OPS(15)

#define BIND_DYN_SLOT(N) do { \
    s->item.get_enabled = dyn_get_en_##N; \
    s->item.set_enabled = dyn_set_en_##N; \
    s->item.get_limit   = dyn_get_lim_##N; \
    s->item.set_limit   = dyn_set_lim_##N; \
    s->item.get_stats   = dyn_stats_##N; \
    s->item.clear_cache = dyn_clear_##N; \
} while (0)

bool shelf_persist_register_dir_cache(const char * app_id,
                                      const char * app_name,
                                      const char * item_id,
                                      const char * title,
                                      const char * dir_path,
                                      int limit_min,
                                      int limit_max,
                                      int default_limit,
                                      const char * unit,
                                      const char * note)
{
    if (!app_id || !app_id[0] || !dir_path || !dir_path[0]) return false;
    int slot = -1;
    for (int i = 0; i < SHELF_PERSIST_DYN_MAX; i++) {
        if (g_dyn[i].used && strcmp(g_dyn[i].app_id, app_id) == 0) {
            slot = i;
            break;
        }
        if (!g_dyn[i].used && slot < 0) slot = i;
    }
    if (slot < 0) return false;

    dyn_slot_t * s = &g_dyn[slot];
    s->used = true;
    snprintf(s->app_id, sizeof(s->app_id), "%s", app_id);
    snprintf(s->app_name, sizeof(s->app_name), "%s", app_name && app_name[0] ? app_name : app_id);
    snprintf(s->item_id, sizeof(s->item_id), "%s", item_id && item_id[0] ? item_id : "cache");
    snprintf(s->title, sizeof(s->title), "%s", title && title[0] ? title : "应用缓存");
    snprintf(s->unit, sizeof(s->unit), "%s", unit && unit[0] ? unit : "项");
    snprintf(s->note, sizeof(s->note), "%s", note ? note : "");
    snprintf(s->dir_path, sizeof(s->dir_path), "%s", dir_path);

    char cfg_dir[512];
    shelf_path(cfg_dir, sizeof(cfg_dir), "/data/persist");
    mkdir(cfg_dir, 0755);
    snprintf(s->cfg_path, sizeof(s->cfg_path), "%s/%s.cfg", cfg_dir, s->app_id);

    s->enabled = true;
    s->limit = default_limit > 0 ? default_limit : 200;
    dyn_load(s);

    memset(&s->item, 0, sizeof(s->item));
    s->item.id = s->item_id;
    s->item.title = s->title;
    s->item.toggle_title = "开启缓存";
    s->item.limit_title = "最大缓存数";
    s->item.limit_unit = s->unit;
    s->item.note = s->note;
    s->item.limit_min = limit_min > 0 ? limit_min : 20;
    s->item.limit_max = limit_max > s->item.limit_min ? limit_max : 500;
    s->item.limit_step = 10;

    switch (slot) {
    case 0: BIND_DYN_SLOT(0); break;   case 1: BIND_DYN_SLOT(1); break;
    case 2: BIND_DYN_SLOT(2); break;   case 3: BIND_DYN_SLOT(3); break;
    case 4: BIND_DYN_SLOT(4); break;   case 5: BIND_DYN_SLOT(5); break;
    case 6: BIND_DYN_SLOT(6); break;   case 7: BIND_DYN_SLOT(7); break;
    case 8: BIND_DYN_SLOT(8); break;   case 9: BIND_DYN_SLOT(9); break;
    case 10: BIND_DYN_SLOT(10); break; case 11: BIND_DYN_SLOT(11); break;
    case 12: BIND_DYN_SLOT(12); break; case 13: BIND_DYN_SLOT(13); break;
    case 14: BIND_DYN_SLOT(14); break; case 15: BIND_DYN_SLOT(15); break;
    }

    s->app.app_id = s->app_id;
    s->app.app_name = s->app_name;
    s->app.icon_fallback = "apps";
    s->app.items = &s->item;
    s->app.item_count = 1;
    shelf_persist_register_app(&s->app);
    return true;
}
