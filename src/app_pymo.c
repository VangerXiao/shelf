#define _GNU_SOURCE
#include "shelf_light.h"
#include "shelf_app_api.h"
#include "shelf_ime.h"
#include "shelf_pymo.h"
#include "shelf_icon.h"

#include <dirent.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <unistd.h>

#define PYMO_MAX_ITEMS 64
#define PYMO_NAME_MAX 192
#define PYMO_PATH_MAX 768

typedef struct {
    char name[PYMO_NAME_MAX];
    char path[PYMO_PATH_MAX];
    dev_t dev;
    ino_t ino;
} pymo_item_t;

static lv_obj_t * g_parent;
static lv_obj_t * g_list;
static lv_obj_t * g_status;
static lv_obj_t * g_empty;
static pymo_item_t g_items[PYMO_MAX_ITEMS];
static int g_count;

static lv_obj_t * v_obj(lv_obj_t * parent, int x, int y, int w, int h)
{
    lv_obj_t * o = lv_obj_create(parent);
    lv_obj_remove_style_all(o);
    lv_obj_set_pos(o, x, y);
    lv_obj_set_size(o, w, h);
    lv_obj_clear_flag(o, LV_OBJ_FLAG_SCROLLABLE);
    return o;
}

static void set_font(lv_obj_t * l, lv_font_t * f)
{
    if (f) lv_obj_set_style_text_font(l, f, 0);
}

static void set_status(const char * text)
{
    if (g_status) lv_label_set_text(g_status, text ? text : "");
}

static void clean_name(const char * dir, char * out, size_t cap)
{
    const char * base = strrchr(dir, '/');
    base = base ? base + 1 : dir;
    snprintf(out, cap, "%s", base);
    size_t n = strlen(out);
    if (n > 5 && strcasecmp(out + n - 5, ".pymo") == 0)
        out[n - 5] = '\0';
}

static bool already_added(const char * path)
{
    for (int i = 0; i < g_count; i++)
        if (strcmp(g_items[i].path, path) == 0) return true;
    return false;
}

static bool try_add_game(const char * dir)
{
    if (!dir || !dir[0] || g_count >= PYMO_MAX_ITEMS) return false;
    if (!shelf_pymo_is_game_dir(dir)) return false;
    char canon[PATH_MAX];
    const char * use = dir;
    if (realpath(dir, canon)) use = canon;
    struct stat st;
    if (stat(use, &st) != 0) return false;
    for (int i = 0; i < g_count; i++) {
        if (g_items[i].dev == st.st_dev && g_items[i].ino == st.st_ino)
            return true;
        if (strcasecmp(g_items[i].path, use) == 0) return true;
    }
    pymo_item_t * it = &g_items[g_count];
    memset(it, 0, sizeof(*it));
    clean_name(use, it->name, sizeof(it->name));
    if (!it->name[0]) snprintf(it->name, sizeof(it->name), "PyMO 游戏");
    snprintf(it->path, sizeof(it->path), "%s", use);
    it->dev = st.st_dev;
    it->ino = st.st_ino;
    g_count++;
    return true;
}

static bool skip_scan_dir(const char * name)
{
    if (!name || name[0] == '.') return true;
    static const char * const skip[] = {
        "apps", "assets", "data", "music", "Music", "Videos", "videos",
        "Pictures", "Android", "System Volume Information", "$RECYCLE.BIN",
    };
    for (size_t i = 0; i < sizeof(skip) / sizeof(skip[0]); i++)
        if (strcasecmp(name, skip[i]) == 0) return true;
    return false;
}

static void scan_dir(const char * dir, int depth)
{
    if (g_count >= PYMO_MAX_ITEMS || depth > 2) return;
    DIR * d = opendir(dir);
    if (!d) return;
    struct dirent * ent;
    while ((ent = readdir(d)) != NULL && g_count < PYMO_MAX_ITEMS) {
        if (ent->d_name[0] == '.') continue;
        char full[PYMO_PATH_MAX];
        if (snprintf(full, sizeof(full), "%s/%s", dir, ent->d_name) >= (int) sizeof(full))
            continue;
        struct stat st;
        if (stat(full, &st) != 0 || !S_ISDIR(st.st_mode)) continue;
        if (try_add_game(full)) continue;
        if (depth < 1 && !skip_scan_dir(ent->d_name))
            scan_dir(full, depth + 1);
    }
    closedir(d);
}

static void scan_root_pymo(const char * root)
{
    if (g_count >= PYMO_MAX_ITEMS) return;
    DIR * d = opendir(root);
    if (!d) return;
    struct dirent * ent;
    while ((ent = readdir(d)) != NULL && g_count < PYMO_MAX_ITEMS) {
        if (ent->d_name[0] == '.') continue;
        size_t n = strlen(ent->d_name);
        bool pymo_ext = n > 5 && strcasecmp(ent->d_name + n - 5, ".pymo") == 0;
        if (!pymo_ext) continue;
        char full[PYMO_PATH_MAX];
        if (snprintf(full, sizeof(full), "%s/%s", root, ent->d_name) >= (int) sizeof(full))
            continue;
        try_add_game(full);
    }
    closedir(d);
}

static void scan_base(const char * base)
{
    static const char * const dirs[] = {
        "Games", "games", "Game", "PyMO", "pymo", "Galgame", "galgame"
    };
    for (size_t i = 0; i < sizeof(dirs) / sizeof(dirs[0]); i++) {
        char full[PYMO_PATH_MAX];
        if (snprintf(full, sizeof(full), "%s/%s", base, dirs[i]) >= (int) sizeof(full))
            continue;
        scan_dir(full, 0);
    }
    scan_root_pymo(base);
}

static int item_cmp(const void * a, const void * b)
{
    const pymo_item_t * x = (const pymo_item_t *) a;
    const pymo_item_t * y = (const pymo_item_t *) b;
    return strcasecmp(x->name, y->name);
}

static void row_clicked_cb(lv_event_t * e)
{
    lv_event_stop_bubbling(e);
    int idx = (int) (intptr_t) lv_event_get_user_data(e);
    if (idx < 0 || idx >= g_count) return;
    shelf_ime_hide();
    char msg[256];
    snprintf(msg, sizeof(msg), "正在启动：%s", g_items[idx].name);
    set_status(msg);
    lv_refr_now(NULL);
    bool ok = shelf_pymo_launch(g_items[idx].path);
    set_status(ok ? "游戏已退出" : "无法启动 PyMO 模拟器（请确认已安装 shelf-pymo）");
}

static void rebuild_list(void)
{
    if (!g_list) return;
    g_count = 0;
    if (access("/card", F_OK) == 0) scan_base("/card");
    const char * env = getenv("SHELF_ROOT");
    if (env && env[0]) {
        scan_base(env);
    } else if (access("/opt/shelf", F_OK) == 0) {
        scan_base("/opt/shelf");
    }
    if (g_count > 1)
        qsort(g_items, (size_t) g_count, sizeof(g_items[0]), item_cmp);

    lv_obj_clean(g_list);
    for (int i = 0; i < g_count; i++) {
        pymo_item_t * it = &g_items[i];
        int y = i * 78;
        lv_obj_t * row = v_obj(g_list, 0, y, 448, 70);
        lv_obj_add_flag(row, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_clear_flag(row, LV_OBJ_FLAG_GESTURE_BUBBLE);
        lv_obj_set_style_bg_color(row, lv_color_hex(LIGHT_SURFACE), 0);
        lv_obj_set_style_bg_opa(row, LV_OPA_COVER, 0);
        lv_obj_set_style_radius(row, 18, 0);
        lv_obj_add_event_cb(row, row_clicked_cb, LV_EVENT_SHORT_CLICKED,
                            (void *) (intptr_t) i);

        lv_obj_t * icon = v_obj(row, 12, 14, 42, 42);
        lv_obj_clear_flag(icon, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_set_style_bg_color(icon, lv_color_hex(0x7A5CFF), 0);
        lv_obj_set_style_bg_opa(icon, 235, 0);
        lv_obj_set_style_radius(icon, 12, 0);
        lv_obj_t * il = lv_label_create(icon);
        lv_label_set_text(il, "P");
        set_font(il, g_font_24 ? g_font_24 : g_font_14);
        lv_obj_set_style_text_color(il, lv_color_white(), 0);
        lv_obj_center(il);

        lv_obj_t * name = lv_label_create(row);
        lv_label_set_text(name, it->name);
        set_font(name, g_font_18 ? g_font_18 : g_font_14);
        lv_obj_set_style_text_color(name, lv_color_hex(LIGHT_INK), 0);
        lv_label_set_long_mode(name, LV_LABEL_LONG_MODE_DOTS);
        lv_obj_set_pos(name, 68, 10);
        lv_obj_set_size(name, 356, 24);

        lv_obj_t * sub = lv_label_create(row);
        lv_label_set_text(sub, "PyMO 视觉小说 · 点击启动");
        set_font(sub, g_font_12);
        lv_obj_set_style_text_color(sub, lv_color_hex(LIGHT_MUTED), 0);
        lv_obj_set_pos(sub, 68, 38);
    }
    if (g_count == 0 && g_empty) {
        lv_label_set_text(g_empty,
                          "还没有 PyMO 游戏\n把 .pymo 游戏文件夹放到存储卡\nGames 文件夹，再点右上角刷新");
        lv_obj_remove_flag(g_empty, LV_OBJ_FLAG_HIDDEN);
        lv_obj_move_foreground(g_empty);
    } else if (g_empty) {
        lv_obj_add_flag(g_empty, LV_OBJ_FLAG_HIDDEN);
    }
    lv_obj_t * spacer = v_obj(g_list, 0, g_count * 78 + 24, 1, 40);
    lv_obj_clear_flag(spacer, LV_OBJ_FLAG_CLICKABLE);

    char st[64];
    snprintf(st, sizeof(st), "%d 个 PyMO 游戏", g_count);
    set_status(st);
}

static void refresh_cb(lv_event_t * e)
{
    lv_event_stop_bubbling(e);
    rebuild_list();
}

static void app_create(lv_obj_t * parent, const shelf_app_t * app)
{
    (void) app;
    g_parent = parent;
    g_list = NULL;
    g_status = NULL;
    g_empty = NULL;

    light_page(parent);
    light_title(parent, "PyMO", 52);

    lv_obj_t * refresh = v_obj(parent, 360, 62, 102, 40);
    lv_obj_add_flag(refresh, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(refresh, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_set_style_bg_color(refresh, lv_color_hex(0x7A5CFF), 0);
    lv_obj_set_style_bg_opa(refresh, 230, 0);
    lv_obj_set_style_radius(refresh, 14, 0);
    lv_obj_add_event_cb(refresh, refresh_cb, LV_EVENT_SHORT_CLICKED, NULL);
    lv_obj_t * rl = lv_label_create(refresh);
    lv_label_set_text(rl, "刷新");
    set_font(rl, g_font_14);
    lv_obj_set_style_text_color(rl, lv_color_white(), 0);
    lv_obj_center(rl);

    g_status = lv_label_create(parent);
    lv_label_set_text(g_status, "");
    set_font(g_status, g_font_12);
    lv_obj_set_style_text_color(g_status, lv_color_hex(LIGHT_MUTED), 0);
    lv_obj_set_pos(g_status, 28, 130);
    lv_obj_set_size(g_status, 430, 20);

    g_list = lv_obj_create(parent);
    lv_obj_remove_style_all(g_list);
    lv_obj_set_pos(g_list, 16, 164);
    lv_obj_set_size(g_list, 448, SHELF_H - 164 - 56);
    lv_obj_set_style_bg_opa(g_list, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(g_list, 0, 0);
    lv_obj_set_style_pad_all(g_list, 0, 0);
    lv_obj_add_flag(g_list, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_clear_flag(g_list, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_set_scroll_dir(g_list, LV_DIR_VER);
    lv_obj_set_scrollbar_mode(g_list, LV_SCROLLBAR_MODE_OFF);

    g_empty = lv_label_create(parent);
    set_font(g_empty, g_font_18 ? g_font_18 : g_font_14);
    lv_obj_set_style_text_color(g_empty, lv_color_hex(LIGHT_MUTED), 0);
    lv_obj_set_style_text_align(g_empty, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_pos(g_empty, 16, 164 + 150);
    lv_obj_set_size(g_empty, 448, 140);
    lv_label_set_text(g_empty, "");
    lv_obj_add_flag(g_empty, LV_OBJ_FLAG_HIDDEN);

    rebuild_list();
}

static void app_tick(void)
{
}

static void app_destroy(void)
{
    shelf_ime_hide();
    g_parent = NULL;
    g_list = NULL;
    g_status = NULL;
    g_empty = NULL;
    g_count = 0;
}

static const shelf_app_ops_t g_pymo_ops = {
    .id = "pymo",
    .create = app_create,
    .tick = app_tick,
    .destroy = app_destroy,
};
SHELF_APP_REGISTER(g_pymo_ops);
