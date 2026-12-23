#define _GNU_SOURCE
#include "shelf_app_api.h"
#include "shelf_ime.h"
#include "shelf_video.h"

#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <unistd.h>

#define VIDEO_MAX_ITEMS 128
#define VIDEO_NAME_MAX 192
#define VIDEO_PATH_MAX 768

typedef struct {
    char name[VIDEO_NAME_MAX];
    char path[VIDEO_PATH_MAX];
    uint64_t size;
} video_item_t;

static lv_obj_t * g_parent;
static lv_obj_t * g_list;
static lv_obj_t * g_status;
static lv_obj_t * g_empty;
static video_item_t g_items[VIDEO_MAX_ITEMS];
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

static void format_size(uint64_t size, char * out, size_t cap)
{
    if (size >= 1024ull * 1024ull)
        snprintf(out, cap, "%.1f MB", (double) size / (1024.0 * 1024.0));
    else if (size >= 1024ull)
        snprintf(out, cap, "%.1f KB", (double) size / 1024.0);
    else
        snprintf(out, cap, "%llu B", (unsigned long long) size);
}

static int item_cmp(const void * a, const void * b)
{
    const video_item_t * x = (const video_item_t *) a;
    const video_item_t * y = (const video_item_t *) b;
    return strcasecmp(x->name, y->name);
}

static void set_status(const char * text)
{
    if (g_status) lv_label_set_text(g_status, text ? text : "");
}

static void scan_dir(const char * dir)
{
    DIR * d = opendir(dir);
    if (!d) return;
    struct dirent * ent;
    while ((ent = readdir(d)) != NULL && g_count < VIDEO_MAX_ITEMS) {
        if (ent->d_name[0] == '.') continue;
        if (!shelf_video_is_supported(ent->d_name)) continue;
        char full[VIDEO_PATH_MAX];
        int n = snprintf(full, sizeof(full), "%s/%s", dir, ent->d_name);
        if (n <= 0 || n >= (int) sizeof(full)) continue;
        struct stat st;
        if (stat(full, &st) != 0 || !S_ISREG(st.st_mode)) continue;
        video_item_t * it = &g_items[g_count];
        memset(it, 0, sizeof(*it));
        snprintf(it->name, sizeof(it->name), "%s", ent->d_name);
        snprintf(it->path, sizeof(it->path), "%s", full);
        it->size = (uint64_t) st.st_size;
        g_count++;
    }
    closedir(d);
}

static void row_clicked_cb(lv_event_t * e)
{
    lv_event_stop_bubbling(e);
    int idx = (int) (intptr_t) lv_event_get_user_data(e);
    if (idx < 0 || idx >= g_count) return;
    shelf_ime_hide();
    char msg[256];
    snprintf(msg, sizeof(msg), "正在播放：%s", g_items[idx].name);
    set_status(msg);
    /* Let LVGL draw the status line before the child takes over fb0. */
    lv_refr_now(NULL);
    bool ok = shelf_video_launch(g_items[idx].path);
    set_status(ok ? "播放结束" : "无法启动视频播放器（请确认已安装 shelf-video）");
}

static void rebuild_list(void)
{
    if (!g_list) return;
    g_count = 0;
    scan_dir("/card/Videos");
    scan_dir("/card/videos");
    scan_dir("/card/.Firmware/shelf/videos");
    const char * env;
    if (g_count == 0 && (env = getenv("SHELF_ROOT")) && env[0]) {
        char host_dir[600];
        snprintf(host_dir, sizeof(host_dir), "%s/Videos", env);
        scan_dir(host_dir);
    }
    if (g_count > 1)
        qsort(g_items, (size_t) g_count, sizeof(g_items[0]), item_cmp);

    lv_obj_clean(g_list);
    for (int i = 0; i < g_count; i++) {
        video_item_t * it = &g_items[i];
        int y = i * 78;
        lv_obj_t * row = v_obj(g_list, 0, y, 448, 70);
        lv_obj_add_flag(row, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_clear_flag(row, LV_OBJ_FLAG_GESTURE_BUBBLE);
        lv_obj_set_style_bg_color(row, lv_color_white(), 0);
        lv_obj_set_style_bg_opa(row, 10, 0);
        lv_obj_set_style_radius(row, 18, 0);
        lv_obj_add_event_cb(row, row_clicked_cb, LV_EVENT_SHORT_CLICKED,
                            (void *) (intptr_t) i);

        lv_obj_t * icon = v_obj(row, 12, 14, 42, 42);
        lv_obj_clear_flag(icon, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_set_style_bg_color(icon, lv_color_hex(0xE0663C), 0);
        lv_obj_set_style_bg_opa(icon, 230, 0);
        lv_obj_set_style_radius(icon, 12, 0);
        lv_obj_t * il = lv_label_create(icon);
        lv_label_set_text(il, "视");
        set_font(il, g_font_12);
        lv_obj_set_style_text_color(il, lv_color_white(), 0);
        lv_obj_center(il);

        lv_obj_t * name = lv_label_create(row);
        lv_label_set_text(name, it->name);
        set_font(name, g_font_18 ? g_font_18 : g_font_14);
        lv_obj_set_style_text_color(name, lv_color_white(), 0);
        lv_label_set_long_mode(name, LV_LABEL_LONG_MODE_DOTS);
        lv_obj_set_pos(name, 68, 10);
        lv_obj_set_size(name, 356, 24);

        char sub[48];
        format_size(it->size, sub, sizeof(sub));
        lv_obj_t * sl = lv_label_create(row);
        lv_label_set_text(sl, sub);
        set_font(sl, g_font_12);
        lv_obj_set_style_text_color(sl, lv_color_hex(0xAAB4C5), 0);
        lv_obj_set_pos(sl, 68, 38);
    }
    if (g_count == 0 && g_empty) {
        lv_label_set_text(g_empty,
                          "还没有视频\n把 MPEG-1 (.mpg) 文件放到\n存储卡 Videos 文件夹");
        lv_obj_remove_flag(g_empty, LV_OBJ_FLAG_HIDDEN);
        lv_obj_move_foreground(g_empty);
    } else if (g_empty) {
        lv_obj_add_flag(g_empty, LV_OBJ_FLAG_HIDDEN);
    }
    lv_obj_t * spacer = v_obj(g_list, 0, g_count * 78 + 24, 1, 40);
    lv_obj_clear_flag(spacer, LV_OBJ_FLAG_CLICKABLE);

    char st[64];
    snprintf(st, sizeof(st), "%d 个视频", g_count);
    set_status(st);
}

static void app_create(lv_obj_t * parent, const shelf_app_t * app)
{
    (void) app;
    g_parent = parent;
    g_list = NULL;
    g_status = NULL;
    g_empty = NULL;

    lv_obj_t * title = lv_label_create(parent);
    lv_label_set_text(title, "视频");
    set_font(title, g_font_30);
    lv_obj_set_style_text_color(title, lv_color_white(), 0);
    lv_obj_set_pos(title, 26, 48);

    lv_obj_t * sub = lv_label_create(parent);
    lv_label_set_text(sub, "存储卡 Videos · MPEG-1 前景播放");
    set_font(sub, g_font_14);
    lv_obj_set_style_text_color(sub, lv_color_hex(0xB8C0CF), 0);
    lv_obj_set_pos(sub, 28, 98);

    g_status = lv_label_create(parent);
    lv_label_set_text(g_status, "");
    set_font(g_status, g_font_12);
    lv_obj_set_style_text_color(g_status, lv_color_hex(0x9AA6B8), 0);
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
    lv_obj_set_style_text_color(g_empty, lv_color_hex(0xB9C2D2), 0);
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
}

static const shelf_app_ops_t g_video_ops = {
    .id = "video",
    .create = app_create,
    .tick = app_tick,
    .destroy = app_destroy,
};
SHELF_APP_REGISTER(g_video_ops);
