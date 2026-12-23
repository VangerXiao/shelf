#define _GNU_SOURCE
#include "shelf_app_api.h"
#include "shelf_gallery.h"
#include "shelf_image.h"
#include "shelf.h"
#include "shelf_icon.h"

#include "misc/cache/instance/lv_image_cache.h"

#include <ctype.h>
#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <unistd.h>

#define GALLERY_MAX_ITEMS 120
#define GALLERY_MAX_DIRS 64
#define GALLERY_PATH_MAX 768
#define GALLERY_NAME_MAX 192
#define GALLERY_COLS 3
#define GALLERY_TILE_W 142
#define GALLERY_TILE_H 174
#define GALLERY_IMG_H 142
#define GALLERY_GAP_X 11
#define GALLERY_GAP_Y 10

typedef struct {
    char name[GALLERY_NAME_MAX];
    char path[GALLERY_PATH_MAX];
    int64_t mtime;
    shelf_image_info_t info;
    bool probed;
    bool thumb_ok;
    bool thumb_failed;
    uint16_t * thumb;
    int tw;
    int th;
    lv_image_dsc_t dsc;
    lv_obj_t * img;
    lv_obj_t * ph;
} gallery_item_t;

static gallery_item_t g_items[GALLERY_MAX_ITEMS];
static int g_count;
static int g_visited_dirs;
static int g_next_thumb;
static lv_obj_t * g_parent;
static lv_obj_t * g_grid;
static lv_obj_t * g_status;
static lv_obj_t * g_empty;
static lv_timer_t * g_timer;
static char g_root[512];

static lv_obj_t * g_obj(lv_obj_t * parent, int x, int y, int w, int h)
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

static bool skip_dir_name(const char * name)
{
    if (!name || name[0] == '.') return true;
    static const char * const skip[] = {
        "apps", "assets", "data", "music", "Music", "Videos", "videos",
        "System Volume Information", "$RECYCLE.BIN", "Android", "LOST.DIR",
    };
    for (size_t i = 0; i < sizeof(skip) / sizeof(skip[0]); i++)
        if (strcasecmp(name, skip[i]) == 0) return true;
    return false;
}

static void add_image(const char * path, const char * name, const struct stat * st)
{
    if (g_count >= GALLERY_MAX_ITEMS) return;
    gallery_item_t * it = &g_items[g_count];
    memset(it, 0, sizeof(*it));
    if (snprintf(it->name, sizeof(it->name), "%s", name) >= (int) sizeof(it->name)) return;
    if (snprintf(it->path, sizeof(it->path), "%s", path) >= (int) sizeof(it->path)) return;
    it->mtime = (int64_t) st->st_mtime;
    it->info.file_size = (uint64_t) st->st_size;
    g_count++;
}

static void scan_dir(const char * dir, int depth)
{
    if (g_count >= GALLERY_MAX_ITEMS || g_visited_dirs >= GALLERY_MAX_DIRS) return;
    DIR * d = opendir(dir);
    if (!d) return;
    g_visited_dirs++;
    struct dirent * ent;
    while ((ent = readdir(d)) != NULL && g_count < GALLERY_MAX_ITEMS) {
        if (ent->d_name[0] == '.') continue;
        char full[GALLERY_PATH_MAX];
        if (snprintf(full, sizeof(full), "%s/%s", dir, ent->d_name) >= (int) sizeof(full))
            continue;
        struct stat st;
        if (stat(full, &st) != 0) continue;
        if (S_ISDIR(st.st_mode)) {
            if (depth < 3 && !skip_dir_name(ent->d_name))
                scan_dir(full, depth + 1);
        } else if (S_ISREG(st.st_mode) && shelf_image_ext_supported(ent->d_name)) {
            add_image(full, ent->d_name, &st);
        }
    }
    closedir(d);
}

static int item_cmp(const void * a, const void * b)
{
    const gallery_item_t * x = (const gallery_item_t *) a;
    const gallery_item_t * y = (const gallery_item_t *) b;
    if (x->mtime != y->mtime) return x->mtime > y->mtime ? -1 : 1;
    return strcasecmp(x->path, y->path);
}

static void free_thumbs(void)
{
    for (int i = 0; i < g_count; i++) {
        gallery_item_t * it = &g_items[i];
        if (it->img) lv_image_set_src(it->img, NULL);
        if (it->thumb) {
            lv_image_cache_drop(&it->dsc);
            free(it->thumb);
            it->thumb = NULL;
        }
        it->img = NULL;
        it->ph = NULL;
        it->thumb_ok = false;
        it->thumb_failed = false;
        it->probed = false;
        memset(&it->dsc, 0, sizeof(it->dsc));
    }
}

static void tile_clicked_cb(lv_event_t * e)
{
    lv_event_stop_bubbling(e);
    int idx = (int) (intptr_t) lv_event_get_user_data(e);
    if (idx < 0 || idx >= g_count) return;
    const char * paths[GALLERY_MAX_ITEMS];
    for (int i = 0; i < g_count; i++) paths[i] = g_items[i].path;
    shelf_gallery_open_viewer(paths, g_count, idx);
}

static void update_status(const char * text)
{
    if (g_status) lv_label_set_text(g_status, text ? text : "");
}

static void gallery_rebuild(void)
{
    free_thumbs();
    g_count = 0;
    g_visited_dirs = 0;
    g_next_thumb = 0;
    if (access("/card", F_OK) == 0) {
        snprintf(g_root, sizeof(g_root), "/card");
    } else {
        const char * env = getenv("SHELF_ROOT");
        snprintf(g_root, sizeof(g_root), "%s", (env && env[0]) ? env : "/");
    }
    scan_dir(g_root, 0);
    if (g_count > 1)
        qsort(g_items, (size_t) g_count, sizeof(g_items[0]), item_cmp);

    if (g_grid) lv_obj_clean(g_grid);
    g_next_thumb = 0;
    for (int i = 0; i < g_count; i++) {
        gallery_item_t * it = &g_items[i];
        int col = i % GALLERY_COLS;
        int row = i / GALLERY_COLS;
        int x = col * (GALLERY_TILE_W + GALLERY_GAP_X);
        int y = row * (GALLERY_TILE_H + GALLERY_GAP_Y);
        lv_obj_t * tile = g_obj(g_grid, x, y, GALLERY_TILE_W, GALLERY_TILE_H);
        lv_obj_add_flag(tile, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_clear_flag(tile, LV_OBJ_FLAG_GESTURE_BUBBLE);
        lv_obj_set_style_bg_color(tile, lv_color_white(), 0);
        lv_obj_set_style_bg_opa(tile, 10, 0);
        lv_obj_set_style_radius(tile, 16, 0);
        lv_obj_add_event_cb(tile, tile_clicked_cb, LV_EVENT_SHORT_CLICKED,
                            (void *) (intptr_t) i);

        lv_obj_t * box = g_obj(tile, 0, 0, GALLERY_TILE_W, GALLERY_IMG_H);
        lv_obj_set_style_bg_color(box, lv_color_hex(0x0B1220), 0);
        lv_obj_set_style_bg_opa(box, LV_OPA_COVER, 0);
        lv_obj_set_style_radius(box, 16, 0);
        lv_obj_set_style_clip_corner(box, true, 0);
        lv_obj_clear_flag(box, LV_OBJ_FLAG_CLICKABLE);

        it->img = lv_image_create(box);
        lv_obj_set_pos(it->img, 0, 0);
        lv_obj_set_size(it->img, GALLERY_TILE_W, GALLERY_IMG_H);
        lv_obj_clear_flag(it->img, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_add_flag(it->img, LV_OBJ_FLAG_HIDDEN);

        it->ph = shelf_icon_create(box, "image", 0, 0, 32);
        lv_obj_set_style_opa(it->ph, 150, 0);
        lv_obj_center(it->ph);

        lv_obj_t * name = lv_label_create(tile);
        lv_label_set_text(name, it->name);
        set_font(name, g_font_12);
        lv_label_set_long_mode(name, LV_LABEL_LONG_MODE_DOTS);
        lv_obj_set_style_text_color(name, lv_color_hex(0xD6DEEA), 0);
        lv_obj_set_pos(name, 4, 148);
        lv_obj_set_size(name, GALLERY_TILE_W - 8, 18);
    }
    if (g_empty) {
        if (g_count == 0) {
            lv_label_set_text(g_empty,
                              "还没有图片\n把 JPG / PNG / BMP 图片放到存储卡 Pictures 文件夹，\n也可以用「文件」打开任意图片");
            lv_obj_remove_flag(g_empty, LV_OBJ_FLAG_HIDDEN);
            lv_obj_move_foreground(g_empty);
        } else {
            lv_obj_add_flag(g_empty, LV_OBJ_FLAG_HIDDEN);
        }
    }
    int rows = (g_count + GALLERY_COLS - 1) / GALLERY_COLS;
    if (g_grid && g_count > 0) {
        lv_obj_t * spacer = g_obj(g_grid, 0, rows * (GALLERY_TILE_H + GALLERY_GAP_Y) + 4, 1, 30);
        lv_obj_clear_flag(spacer, LV_OBJ_FLAG_CLICKABLE);
    }
    char st[64];
    snprintf(st, sizeof(st), "%d 张图片 · 点击查看", g_count);
    update_status(st);
    shelf_log("gallery: scanned %d images under %s", g_count, g_root);
}

static void gallery_step(void)
{
    if (g_next_thumb >= g_count) return;
    gallery_item_t * it = &g_items[g_next_thumb++];
    if (it->probed) return;
    it->probed = true;
    bool ok = shelf_image_probe(it->path, &it->info);
    if (!ok || !it->info.supported || !it->img) {
        it->thumb_failed = true;
        if (it->ph) {
            shelf_icon_set(it->ph, "broken_image");
            lv_obj_set_style_image_recolor(it->ph, lv_color_hex(0xB07777), 0);
            lv_obj_set_style_image_recolor_opa(it->ph, LV_OPA_COVER, 0);
        }
        return;
    }
    uint16_t * px = NULL;
    int w = 0, h = 0;
    if (!shelf_image_decode_fit(it->path, GALLERY_TILE_W, GALLERY_IMG_H, &px, &w, &h) ||
        !px) {
        it->thumb_failed = true;
        if (it->ph) {
            shelf_icon_set(it->ph, "broken_image");
            lv_obj_set_style_image_recolor(it->ph, lv_color_hex(0xB07777), 0);
            lv_obj_set_style_image_recolor_opa(it->ph, LV_OPA_COVER, 0);
        }
        return;
    }
    it->thumb = px;
    it->tw = w;
    it->th = h;
    it->thumb_ok = true;
    memset(&it->dsc, 0, sizeof(it->dsc));
    it->dsc.header.magic = LV_IMAGE_HEADER_MAGIC;
    it->dsc.header.cf = LV_COLOR_FORMAT_RGB565;
    it->dsc.header.w = (uint32_t) w;
    it->dsc.header.h = (uint32_t) h;
    it->dsc.header.stride = (uint32_t) w * 2;
    it->dsc.data_size = (uint32_t) w * (uint32_t) h * 2;
    it->dsc.data = (const uint8_t *) px;
    lv_image_set_src(it->img, &it->dsc);
    int x = (GALLERY_TILE_W - w) / 2;
    int y = (GALLERY_IMG_H - h) / 2;
    if (x < 0) x = 0;
    if (y < 0) y = 0;
    lv_obj_set_pos(it->img, x, y);
    lv_obj_set_size(it->img, w, h);
    lv_obj_remove_flag(it->img, LV_OBJ_FLAG_HIDDEN);
    if (it->ph) lv_obj_add_flag(it->ph, LV_OBJ_FLAG_HIDDEN);
}

static void gallery_timer_cb(lv_timer_t * t)
{
    (void) t;
    if (shelf_gallery_viewer_is_open()) return;
    gallery_step();
}

static void refresh_cb(lv_event_t * e)
{
    lv_event_stop_bubbling(e);
    gallery_rebuild();
}

static void app_create(lv_obj_t * parent, const shelf_app_t * app)
{
    (void) app;
    g_parent = parent;
    g_grid = NULL;
    g_status = NULL;
    g_empty = NULL;
    g_timer = NULL;
    g_count = 0;
    memset(g_items, 0, sizeof(g_items));

    lv_obj_t * title = lv_label_create(parent);
    lv_label_set_text(title, "图库");
    set_font(title, g_font_30);
    lv_obj_set_style_text_color(title, lv_color_white(), 0);
    lv_obj_set_pos(title, 26, 48);

    lv_obj_t * sub = lv_label_create(parent);
    lv_label_set_text(sub, "存储卡图片 · 自动解析 JPG / PNG / BMP");
    set_font(sub, g_font_14);
    lv_obj_set_style_text_color(sub, lv_color_hex(0xB8C0CF), 0);
    lv_obj_set_pos(sub, 28, 98);
    lv_obj_set_size(sub, 310, 20);
    lv_label_set_long_mode(sub, LV_LABEL_LONG_MODE_DOTS);

    lv_obj_t * refresh = g_obj(parent, 350, 90, 110, 40);
    lv_obj_add_flag(refresh, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(refresh, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_set_style_bg_color(refresh, lv_color_hex(0xE86A5A), 0);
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
    lv_obj_set_style_text_color(g_status, lv_color_hex(0x9AA6B8), 0);
    lv_obj_set_pos(g_status, 28, 128);
    lv_obj_set_size(g_status, 430, 18);

    g_grid = lv_obj_create(parent);
    lv_obj_remove_style_all(g_grid);
    lv_obj_set_pos(g_grid, 16, 154);
    lv_obj_set_size(g_grid, 448, SHELF_H - 154 - 46);
    lv_obj_set_style_bg_opa(g_grid, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(g_grid, 0, 0);
    lv_obj_set_style_pad_all(g_grid, 0, 0);
    lv_obj_add_flag(g_grid, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_clear_flag(g_grid, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_set_scroll_dir(g_grid, LV_DIR_VER);
    lv_obj_set_scrollbar_mode(g_grid, LV_SCROLLBAR_MODE_OFF);
    lv_obj_set_style_bg_color(g_grid, lv_color_white(), 0);

    g_empty = lv_label_create(parent);
    set_font(g_empty, g_font_14);
    lv_obj_set_style_text_color(g_empty, lv_color_hex(0xB9C2D2), 0);
    lv_obj_set_style_text_align(g_empty, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_pos(g_empty, 24, 320);
    lv_obj_set_size(g_empty, 432, 150);
    lv_label_set_text(g_empty, "");
    lv_obj_add_flag(g_empty, LV_OBJ_FLAG_HIDDEN);

    gallery_rebuild();
    g_timer = lv_timer_create(gallery_timer_cb, 50, NULL);
}

static void app_tick(void)
{
}

static void app_destroy(void)
{
    if (g_timer) {
        lv_timer_delete(g_timer);
        g_timer = NULL;
    }
    free_thumbs();
    g_parent = NULL;
    g_grid = NULL;
    g_status = NULL;
    g_empty = NULL;
    g_count = 0;
}

static const shelf_app_ops_t g_gallery_ops = {
    .id = "photos",
    .create = app_create,
    .tick = app_tick,
    .destroy = app_destroy,
};
SHELF_APP_REGISTER(g_gallery_ops);
