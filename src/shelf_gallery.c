#include "shelf_gallery.h"
#include "shelf_image.h"
#include "shelf_wallpaper.h"
#include "shelf_lockscreen.h"
#include "shelf.h"
#include "shelf_icon.h"

#include "misc/cache/instance/lv_image_cache.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define VIEW_MAX_IMAGES 240
#define VIEW_PATH_MAX 768

static lv_obj_t * g_view_root;
static lv_obj_t * g_view_top;
static lv_obj_t * g_view_bottom;
static lv_obj_t * g_view_img;
static lv_obj_t * g_view_title;
static lv_obj_t * g_view_msg;
static lv_obj_t * g_view_counter;
static lv_obj_t * g_view_info;
static lv_obj_t * g_view_menu;
static uint16_t * g_view_pixels;
static lv_image_dsc_t g_view_dsc;
static int g_view_w;
static int g_view_h;
static char g_view_paths[VIEW_MAX_IMAGES][VIEW_PATH_MAX];
static int g_view_count;
static int g_view_index;
static bool g_view_chrome = true;
static bool g_view_ok;
static bool g_view_return_valid;
static bool g_view_closing;
static bool g_view_switching;
static int g_view_swipe_target;
static int g_view_swipe_dir;
static int g_view_swipe_x0;
static int g_view_swipe_x1;
static int g_view_return_x;
static int g_view_return_y;
static int g_view_return_w;
static int g_view_return_h;
static int g_view_zoom_x0;
static int g_view_zoom_y0;
static int g_view_zoom_w0;
static int g_view_zoom_h0;
static int g_view_zoom_x1;
static int g_view_zoom_y1;
static int g_view_zoom_w1;
static int g_view_zoom_h1;

static lv_obj_t * v_obj(lv_obj_t * parent, int x, int y, int w, int h)
{
    lv_obj_t * o = lv_obj_create(parent);
    lv_obj_remove_style_all(o);
    lv_obj_set_pos(o, x, y);
    lv_obj_set_size(o, w, h);
    lv_obj_clear_flag(o, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
    return o;
}

static void set_font(lv_obj_t * l, lv_font_t * f)
{
    if (f) lv_obj_set_style_text_font(l, f, 0);
}

static void format_size(uint64_t size, char * out, size_t cap)
{
    if (size >= 1048576ull)
        snprintf(out, cap, "%.1f MB", (double) size / 1048576.0);
    else if (size >= 1024ull)
        snprintf(out, cap, "%.1f KB", (double) size / 1024.0);
    else
        snprintf(out, cap, "%llu B", (unsigned long long) size);
}

static void view_free_image(void)
{
    if (g_view_img) lv_image_set_src(g_view_img, NULL);
    if (g_view_pixels) {
        lv_image_cache_drop(&g_view_dsc);
        free(g_view_pixels);
        g_view_pixels = NULL;
    }
    memset(&g_view_dsc, 0, sizeof(g_view_dsc));
    g_view_w = g_view_h = 0;
}

static void close_info_modal(void)
{
    if (g_view_info) {
        lv_obj_delete(g_view_info);
        g_view_info = NULL;
    }
}

static void info_close_cb(lv_event_t * e)
{
    lv_event_stop_bubbling(e);
    close_info_modal();
}

static void show_info_modal(const char * path, const shelf_image_info_t * info, bool ok)
{
    close_info_modal();
    if (!g_view_root) return;
    g_view_info = v_obj(g_view_root, 0, 0, SHELF_W, SHELF_H);
    lv_obj_add_flag(g_view_info, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(g_view_info, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_set_style_bg_color(g_view_info, lv_color_hex(0x000000), 0);
    lv_obj_set_style_bg_opa(g_view_info, 170, 0);
    lv_obj_add_event_cb(g_view_info, info_close_cb, LV_EVENT_SHORT_CLICKED, NULL);

    lv_obj_t * card = v_obj(g_view_info, 30, 220, 420, 360);
    lv_obj_add_flag(card, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(card, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_set_style_bg_color(card, lv_color_hex(0x1C2436), 0);
    lv_obj_set_style_bg_opa(card, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(card, 24, 0);
    lv_obj_add_event_cb(card, info_close_cb, LV_EVENT_SHORT_CLICKED, NULL);

    lv_obj_t * title = lv_label_create(card);
    lv_label_set_text(title, "图片信息");
    set_font(title, g_font_30);
    lv_obj_set_style_text_color(title, lv_color_white(), 0);
    lv_obj_set_pos(title, 24, 20);

    const char * base = strrchr(path ? path : "", '/');
    base = base ? base + 1 : (path ? path : "");
    char size[32] = "";
    format_size(info ? info->file_size : 0, size, sizeof(size));
    char dims[64] = "解析失败";
    if (info && info->width > 0 && info->height > 0)
        snprintf(dims, sizeof(dims), "%d × %d", info->width, info->height);
    (void) ok;

    static const char * const keys[] = { "文件名", "格式", "尺寸", "大小", "文件" };
    char values[5][512];
    snprintf(values[0], sizeof(values[0]), "%s", base);
    snprintf(values[1], sizeof(values[1]), "%s%s",
             info ? shelf_image_format_name(info->format) : "未知",
             (info && info->progressive) ? "（渐进式）" : "");
    snprintf(values[2], sizeof(values[2]), "%s", dims);
    snprintf(values[3], sizeof(values[3]), "%s", size);
    snprintf(values[4], sizeof(values[4]), "%s", path ? path : "");
    for (int i = 0; i < 5; i++) {
        int y = 76 + i * 42;
        lv_obj_t * k = lv_label_create(card);
        lv_label_set_text(k, keys[i]);
        set_font(k, g_font_12);
        lv_obj_set_style_text_color(k, lv_color_hex(0x8FA0BE), 0);
        lv_obj_set_pos(k, 24, y);
        lv_obj_set_size(k, 72, 20);
        lv_obj_t * v = lv_label_create(card);
        lv_label_set_text(v, values[i]);
        set_font(v, i == 4 ? g_font_12 : g_font_14);
        lv_label_set_long_mode(v, i == 4 ? LV_LABEL_LONG_MODE_DOTS : LV_LABEL_LONG_MODE_WRAP);
        lv_obj_set_style_text_color(v, i == 4 ? lv_color_hex(0x9AA6B8) : lv_color_white(), 0);
        lv_obj_set_pos(v, 104, y);
        lv_obj_set_size(v, 292, i == 4 ? 20 : 38);
    }

    lv_obj_t * btn = v_obj(card, 284, 306, 112, 40);
    lv_obj_add_flag(btn, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(btn, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_set_style_bg_color(btn, lv_color_white(), 0);
    lv_obj_set_style_bg_opa(btn, 16, 0);
    lv_obj_set_style_radius(btn, 14, 0);
    lv_obj_add_event_cb(btn, info_close_cb, LV_EVENT_SHORT_CLICKED, NULL);
    lv_obj_t * bl = lv_label_create(btn);
    lv_label_set_text(bl, "关闭");
    set_font(bl, g_font_14);
    lv_obj_set_style_text_color(bl, lv_color_white(), 0);
    lv_obj_center(bl);
}

static void close_view_menu(void)
{
    if (g_view_menu) {
        lv_obj_delete(g_view_menu);
        g_view_menu = NULL;
    }
}

static void view_show_info(void)
{
    if (!g_view_root || g_view_index < 0 || g_view_index >= g_view_count) return;
    shelf_image_info_t info;
    memset(&info, 0, sizeof(info));
    bool probed = shelf_image_probe(g_view_paths[g_view_index], &info);
    show_info_modal(g_view_paths[g_view_index], probed ? &info : NULL, g_view_ok);
}

static void view_menu_stop_cb(lv_event_t * e)
{
    lv_event_stop_bubbling(e);
}

static void view_menu_close_cb(lv_event_t * e)
{
    lv_event_stop_bubbling(e);
    close_view_menu();
}

static void view_menu_info_cb(lv_event_t * e)
{
    lv_event_stop_bubbling(e);
    close_view_menu();
    view_show_info();
}

static void view_set_wallpaper(int kind)
{
    if (g_view_index < 0 || g_view_index >= g_view_count) return;
    const char * path = g_view_paths[g_view_index];
    bool ok = shelf_wallpaper_set(kind, path);
    if (kind == SHELF_WALLPAPER_HOME) {
        if (ok) shelf_ui_refresh_wallpaper();
        shelf_ui_toast(ok ? "已设为桌面壁纸" : "设置桌面壁纸失败", 1800);
    } else {
        if (ok) shelf_lockscreen_refresh_wallpaper();
        shelf_ui_toast(ok ? "已设为锁屏壁纸" : "设置锁屏壁纸失败", 1800);
    }
}

static void view_menu_home_cb(lv_event_t * e)
{
    lv_event_stop_bubbling(e);
    close_view_menu();
    view_set_wallpaper(SHELF_WALLPAPER_HOME);
}

static void view_menu_lock_cb(lv_event_t * e)
{
    lv_event_stop_bubbling(e);
    close_view_menu();
    view_set_wallpaper(SHELF_WALLPAPER_LOCK);
}

static lv_obj_t * view_menu_row(lv_obj_t * parent, int y, int width,
                                const char * text, lv_event_cb_t cb)
{
    lv_obj_t * row = v_obj(parent, 0, y, width, 60);
    lv_obj_add_flag(row, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(row, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_add_event_cb(row, cb, LV_EVENT_SHORT_CLICKED, NULL);
    lv_obj_set_style_bg_opa(row, 26, LV_STATE_PRESSED);
    lv_obj_set_style_bg_color(row, lv_color_white(), LV_STATE_PRESSED);
    lv_obj_t * label = lv_label_create(row);
    lv_label_set_text(label, text);
    set_font(label, g_font_18 ? g_font_18 : g_font_14);
    lv_obj_set_style_text_color(label, lv_color_white(), 0);
    lv_obj_set_pos(label, 20, 18);
    return row;
}

static void view_menu_set_cb(lv_event_t * e);
static void view_menu_back_cb(lv_event_t * e);

static void open_view_menu(bool submenu)
{
    close_view_menu();
    if (!g_view_root) return;
    g_view_menu = v_obj(g_view_root, 0, 0, SHELF_W, SHELF_H);
    lv_obj_add_flag(g_view_menu, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(g_view_menu, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_set_style_bg_color(g_view_menu, lv_color_hex(0x000000), 0);
    lv_obj_set_style_bg_opa(g_view_menu, 130, 0);
    lv_obj_add_event_cb(g_view_menu, view_menu_close_cb, LV_EVENT_SHORT_CLICKED, NULL);

    int x = submenu ? 210 : 250;
    int w = submenu ? 240 : 200;
    int h = submenu ? 252 : 144;
    lv_obj_t * card = v_obj(g_view_menu, x, 102, w, h);
    lv_obj_add_flag(card, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(card, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_set_style_bg_color(card, lv_color_hex(0x1C2436), 0);
    lv_obj_set_style_bg_opa(card, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(card, 20, 0);
    lv_obj_add_event_cb(card, view_menu_stop_cb, LV_EVENT_SHORT_CLICKED, NULL);

    if (!submenu) {
        view_menu_row(card, 6, w, "设置", view_menu_set_cb);
        view_menu_row(card, 70, w, "查看图片信息", view_menu_info_cb);
    } else {
        lv_obj_t * title = lv_label_create(card);
        lv_label_set_text(title, "设置为");
        set_font(title, g_font_18 ? g_font_18 : g_font_14);
        lv_obj_set_style_text_color(title, lv_color_hex(0xAEB9CC), 0);
        lv_obj_set_pos(title, 20, 14);
        view_menu_row(card, 52, w, "桌面壁纸", view_menu_home_cb);
        view_menu_row(card, 116, w, "锁屏壁纸", view_menu_lock_cb);
        view_menu_row(card, 180, w, "返回", view_menu_back_cb);
    }
}

static void view_menu_set_cb(lv_event_t * e)
{
    lv_event_stop_bubbling(e);
    open_view_menu(true);
}

static void view_menu_back_cb(lv_event_t * e)
{
    lv_event_stop_bubbling(e);
    open_view_menu(false);
}

static void view_info_cb(lv_event_t * e)
{
    lv_event_stop_bubbling(e);
    open_view_menu(false);
}

static void view_load_index(int index)
{
    if (!g_view_root || g_view_count <= 0) return;
    if (index < 0) index = g_view_count - 1;
    if (index >= g_view_count) index = 0;
    g_view_index = index;
    view_free_image();
    close_info_modal();
    const char * path = g_view_paths[g_view_index];
    const char * base = strrchr(path, '/');
    base = base ? base + 1 : path;
    if (g_view_title) lv_label_set_text(g_view_title, base);

    shelf_image_info_t info;
    memset(&info, 0, sizeof(info));
    bool probed = shelf_image_probe(path, &info);
    uint16_t * px = NULL;
    int w = 0, h = 0;
    bool ok = shelf_image_decode_fit(path, SHELF_W, SHELF_H, &px, &w, &h);
    g_view_ok = ok && px != NULL;
    if (ok && px) {
        g_view_pixels = px;
        g_view_w = w;
        g_view_h = h;
        int x = (SHELF_W - w) / 2;
        int y = (SHELF_H - h) / 2;
        if (x < 0) x = 0;
        if (y < 0) y = 0;
        memset(&g_view_dsc, 0, sizeof(g_view_dsc));
        g_view_dsc.header.magic = LV_IMAGE_HEADER_MAGIC;
        g_view_dsc.header.cf = LV_COLOR_FORMAT_RGB565;
        g_view_dsc.header.w = (uint32_t) w;
        g_view_dsc.header.h = (uint32_t) h;
        g_view_dsc.header.stride = (uint32_t) w * 2;
        g_view_dsc.data_size = (uint32_t) w * (uint32_t) h * 2;
        g_view_dsc.data = (const uint8_t *) px;
        lv_image_set_src(g_view_img, &g_view_dsc);
        lv_obj_set_pos(g_view_img, x, y);
        lv_obj_set_size(g_view_img, w, h);
        lv_obj_remove_flag(g_view_img, LV_OBJ_FLAG_HIDDEN);
        if (g_view_msg) lv_obj_add_flag(g_view_msg, LV_OBJ_FLAG_HIDDEN);
    } else {
        lv_obj_add_flag(g_view_img, LV_OBJ_FLAG_HIDDEN);
        if (g_view_msg) {
            char msg[192];
            snprintf(msg, sizeof(msg), "无法显示此图片%s%s",
                     (probed && info.note[0]) ? "\n" : "",
                     (probed && info.note[0]) ? info.note : "");
            lv_label_set_text(g_view_msg, msg);
            lv_obj_remove_flag(g_view_msg, LV_OBJ_FLAG_HIDDEN);
            lv_obj_move_foreground(g_view_msg);
        }
    }

    char counter[32];
    snprintf(counter, sizeof(counter), "%d / %d", g_view_index + 1, g_view_count);
    if (g_view_counter) lv_label_set_text(g_view_counter, counter);
    shelf_log("gallery: view %s %s", path, ok ? "ok" : "failed");
}

static void view_close(void);
static void view_swipe_exec(void * var, int32_t v);

static void view_return_zoom_exec(void * var, int32_t v)
{
    lv_obj_t * img = (lv_obj_t *) var;
    if (!img) return;
    int x = g_view_zoom_x0 + (g_view_zoom_x1 - g_view_zoom_x0) * v / 1000;
    int y = g_view_zoom_y0 + (g_view_zoom_y1 - g_view_zoom_y0) * v / 1000;
    int w = g_view_zoom_w0 + (g_view_zoom_w1 - g_view_zoom_w0) * v / 1000;
    int h = g_view_zoom_h0 + (g_view_zoom_h1 - g_view_zoom_h0) * v / 1000;
    lv_obj_set_pos(img, x, y);
    lv_obj_set_size(img, w, h);
}

static void view_return_zoom_done(lv_anim_t * a)
{
    (void) a;
    view_close();
}

static void view_close(void)
{
    if (g_view_img) lv_anim_delete(g_view_img, view_return_zoom_exec);
    if (g_view_img) lv_anim_delete(g_view_img, view_swipe_exec);
    g_view_return_valid = false;
    g_view_closing = false;
    g_view_switching = false;
    close_view_menu();
    if (g_view_info) {
        lv_obj_delete(g_view_info);
        g_view_info = NULL;
    }
    view_free_image();
    if (g_view_root) {
        lv_obj_delete(g_view_root);
        g_view_root = NULL;
    }
    g_view_top = g_view_bottom = g_view_img = g_view_title = g_view_msg = NULL;
    g_view_counter = NULL;
    g_view_count = 0;
    g_view_index = 0;
    g_view_ok = false;
}

static void view_start_return_zoom(void)
{
    if (g_view_closing) return;
    if (g_view_switching) return;
    if (!g_view_return_valid || !g_view_img || !g_view_ok ||
        g_view_return_w <= 0 || g_view_return_h <= 0) {
        view_close();
        return;
    }
    if (g_view_info) close_info_modal();
    if (g_view_top) lv_obj_add_flag(g_view_top, LV_OBJ_FLAG_HIDDEN);
    if (g_view_bottom) lv_obj_add_flag(g_view_bottom, LV_OBJ_FLAG_HIDDEN);
    if (g_view_msg) lv_obj_add_flag(g_view_msg, LV_OBJ_FLAG_HIDDEN);
    lv_obj_set_style_bg_opa(g_view_root, LV_OPA_TRANSP, 0);
    lv_image_set_inner_align(g_view_img, LV_IMAGE_ALIGN_COVER);
    g_view_zoom_x0 = (int) lv_obj_get_x(g_view_img);
    g_view_zoom_y0 = (int) lv_obj_get_y(g_view_img);
    g_view_zoom_w0 = (int) lv_obj_get_width(g_view_img);
    g_view_zoom_h0 = (int) lv_obj_get_height(g_view_img);
    g_view_zoom_x1 = g_view_return_x;
    g_view_zoom_y1 = g_view_return_y;
    g_view_zoom_w1 = g_view_return_w;
    g_view_zoom_h1 = g_view_return_h;
    g_view_closing = true;
    lv_anim_t a;
    lv_anim_init(&a);
    lv_anim_set_var(&a, g_view_img);
    lv_anim_set_values(&a, 0, 1000);
    lv_anim_set_time(&a, 240);
    lv_anim_set_path_cb(&a, lv_anim_path_ease_in_out);
    lv_anim_set_exec_cb(&a, view_return_zoom_exec);
    lv_anim_set_completed_cb(&a, view_return_zoom_done);
    lv_anim_start(&a);
}

static void view_back_cb(lv_event_t * e)
{
    lv_event_stop_bubbling(e);
    if (g_view_closing) return;
    view_start_return_zoom();
}

static void view_swipe_exec(void * var, int32_t v)
{
    lv_obj_t * img = (lv_obj_t *) var;
    if (!img) return;
    lv_obj_set_x(img, g_view_swipe_x0 +
                     (g_view_swipe_x1 - g_view_swipe_x0) * v / 1000);
}

static void view_swipe_in_done(lv_anim_t * a)
{
    (void) a;
    if (g_view_img) lv_obj_set_x(g_view_img, g_view_swipe_x1);
    g_view_switching = false;
}

static void view_swipe_out_done(lv_anim_t * a)
{
    (void) a;
    if (!g_view_root || !g_view_img) {
        g_view_switching = false;
        return;
    }
    view_load_index(g_view_swipe_target);
    if (!g_view_img || !g_view_ok || lv_obj_has_flag(g_view_img, LV_OBJ_FLAG_HIDDEN)) {
        g_view_switching = false;
        return;
    }
    int base = (int) lv_obj_get_x(g_view_img);
    g_view_swipe_x0 = base + g_view_swipe_dir * SHELF_W;
    g_view_swipe_x1 = base;
    lv_obj_set_x(g_view_img, g_view_swipe_x0);
    lv_anim_t b;
    lv_anim_init(&b);
    lv_anim_set_var(&b, g_view_img);
    lv_anim_set_values(&b, 0, 1000);
    lv_anim_set_time(&b, 200);
    lv_anim_set_path_cb(&b, lv_anim_path_ease_out);
    lv_anim_set_exec_cb(&b, view_swipe_exec);
    lv_anim_set_completed_cb(&b, view_swipe_in_done);
    lv_anim_start(&b);
}

static void view_swipe_start(int delta)
{
    if (g_view_switching || !g_view_img || g_view_count <= 1) return;
    g_view_switching = true;
    g_view_swipe_dir = delta;
    g_view_swipe_target = g_view_index + delta;
    g_view_swipe_x0 = (int) lv_obj_get_x(g_view_img);
    g_view_swipe_x1 = g_view_swipe_x0 - delta * SHELF_W;
    lv_anim_t a;
    lv_anim_init(&a);
    lv_anim_set_var(&a, g_view_img);
    lv_anim_set_values(&a, 0, 1000);
    lv_anim_set_time(&a, 180);
    lv_anim_set_path_cb(&a, lv_anim_path_ease_in);
    lv_anim_set_exec_cb(&a, view_swipe_exec);
    lv_anim_set_completed_cb(&a, view_swipe_out_done);
    lv_anim_start(&a);
}

static void view_gesture_cb(lv_event_t * e)
{
    if (g_view_closing || g_view_switching) return;
    lv_indev_t * indev = lv_event_get_indev(e);
    if (!indev || g_view_count <= 1) return;
    lv_dir_t dir = lv_indev_get_gesture_dir(indev);
    if (dir == LV_DIR_LEFT) {
        g_view_return_valid = false;
        view_swipe_start(1);
    } else if (dir == LV_DIR_RIGHT) {
        g_view_return_valid = false;
        view_swipe_start(-1);
    }
}

static void view_tap_cb(lv_event_t * e)
{
    if (lv_event_get_code(e) != LV_EVENT_SHORT_CLICKED) return;
    if (g_view_info || g_view_closing) return;
    g_view_chrome = !g_view_chrome;
    if (g_view_chrome) {
        if (g_view_top) lv_obj_remove_flag(g_view_top, LV_OBJ_FLAG_HIDDEN);
        if (g_view_bottom) lv_obj_remove_flag(g_view_bottom, LV_OBJ_FLAG_HIDDEN);
    } else {
        if (g_view_top) lv_obj_add_flag(g_view_top, LV_OBJ_FLAG_HIDDEN);
        if (g_view_bottom) lv_obj_add_flag(g_view_bottom, LV_OBJ_FLAG_HIDDEN);
    }
}

static void gallery_open_viewer_common(const char * const * paths, int count,
                                       int index, bool zoom,
                                       int rx, int ry, int rw, int rh)
{
    if (!paths || count <= 0) return;
    view_close();
    if (count > VIEW_MAX_IMAGES) count = VIEW_MAX_IMAGES;
    if (index < 0) index = 0;
    if (index >= count) index = count - 1;
    int wanted = index;
    int mapped = -1;
    for (int i = 0; i < count; i++) {
        if (!paths[i]) continue;
        if (snprintf(g_view_paths[g_view_count], VIEW_PATH_MAX, "%s", paths[i]) >= VIEW_PATH_MAX)
            continue;
        if (i == wanted) mapped = g_view_count;
        g_view_count++;
    }
    if (g_view_count == 0) return;
    if (mapped < 0) mapped = 0;
    if (mapped >= g_view_count) mapped = g_view_count - 1;
    g_view_index = mapped;

    g_view_root = v_obj(lv_layer_top(), 0, 0, SHELF_W, SHELF_H);
    lv_obj_add_flag(g_view_root, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(g_view_root, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_set_style_bg_color(g_view_root, lv_color_hex(0x05070C), 0);
    lv_obj_set_style_bg_opa(g_view_root, LV_OPA_COVER, 0);
    lv_obj_add_event_cb(g_view_root, view_gesture_cb, LV_EVENT_GESTURE, NULL);
    lv_obj_add_event_cb(g_view_root, view_tap_cb, LV_EVENT_SHORT_CLICKED, NULL);

    g_view_img = lv_image_create(g_view_root);
    lv_obj_clear_flag(g_view_img, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_flag(g_view_img, LV_OBJ_FLAG_HIDDEN);

    g_view_msg = lv_label_create(g_view_root);
    lv_label_set_text(g_view_msg, "");
    set_font(g_view_msg, g_font_18 ? g_font_18 : g_font_14);
    lv_obj_set_style_text_color(g_view_msg, lv_color_hex(0xC6D0E0), 0);
    lv_obj_set_style_text_align(g_view_msg, LV_TEXT_ALIGN_CENTER, 0);
    lv_label_set_long_mode(g_view_msg, LV_LABEL_LONG_MODE_WRAP);
    lv_obj_set_pos(g_view_msg, 40, 330);
    lv_obj_set_size(g_view_msg, 400, 140);
    lv_obj_add_flag(g_view_msg, LV_OBJ_FLAG_HIDDEN);

    g_view_top = v_obj(g_view_root, 0, 0, SHELF_W, 108);
    lv_obj_set_style_bg_color(g_view_top, lv_color_hex(0x05070C), 0);
    lv_obj_set_style_bg_opa(g_view_top, 190, 0);

    lv_obj_t * back = v_obj(g_view_top, 16, 32, 48, 48);
    lv_obj_add_flag(back, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(back, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_set_style_bg_color(back, lv_color_white(), 0);
    lv_obj_set_style_bg_opa(back, 14, 0);
    lv_obj_set_style_bg_opa(back, 28, LV_PART_MAIN | LV_STATE_PRESSED);
    lv_obj_set_style_radius(back, 24, 0);
    lv_obj_add_event_cb(back, view_back_cb, LV_EVENT_SHORT_CLICKED, NULL);
    shelf_icon_create(back, "arrow_back", 12, 12, 24);

    g_view_title = lv_label_create(g_view_top);
    lv_label_set_text(g_view_title, "");
    set_font(g_view_title, g_font_18 ? g_font_18 : g_font_14);
    lv_label_set_long_mode(g_view_title, LV_LABEL_LONG_MODE_DOTS);
    lv_obj_set_style_text_color(g_view_title, lv_color_white(), 0);
    lv_obj_set_pos(g_view_title, 94, 46);
    lv_obj_set_size(g_view_title, 286, 24);

    lv_obj_t * info = v_obj(g_view_top, 392, 38, 68, 42);
    lv_obj_add_flag(info, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(info, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_set_style_bg_color(info, lv_color_white(), 0);
    lv_obj_set_style_bg_opa(info, 14, 0);
    lv_obj_set_style_radius(info, 14, 0);
    lv_obj_add_event_cb(info, view_info_cb, LV_EVENT_SHORT_CLICKED, NULL);
    lv_obj_t * il = shelf_icon_create(info, "more_vert", 22, 9, 24);
    lv_obj_set_style_image_recolor(il, lv_color_white(), 0);
    lv_obj_set_style_image_recolor_opa(il, LV_OPA_COVER, 0);

    g_view_bottom = v_obj(g_view_root, 0, 728, SHELF_W, 72);
    lv_obj_set_style_bg_color(g_view_bottom, lv_color_hex(0x05070C), 0);
    lv_obj_set_style_bg_opa(g_view_bottom, 190, 0);

    g_view_counter = lv_label_create(g_view_bottom);
    lv_label_set_text(g_view_counter, "");
    set_font(g_view_counter, g_font_14);
    lv_obj_set_style_text_color(g_view_counter, lv_color_white(), 0);
    lv_obj_set_pos(g_view_counter, 24, 24);
    lv_obj_set_size(g_view_counter, 64, 22);

    g_view_chrome = true;
    lv_obj_move_foreground(g_view_root);
    view_load_index(g_view_index);
    if (zoom && rw > 0 && rh > 0) {
        g_view_return_valid = true;
        g_view_return_x = rx;
        g_view_return_y = ry;
        g_view_return_w = rw;
        g_view_return_h = rh;
    }
}

void shelf_gallery_open_viewer(const char * const * paths, int count, int index)
{
    gallery_open_viewer_common(paths, count, index, false, 0, 0, 0, 0);
}

void shelf_gallery_open_viewer_zoom(const char * const * paths, int count,
                                    int index, int x, int y, int width, int height)
{
    gallery_open_viewer_common(paths, count, index, true, x, y, width, height);
}

bool shelf_gallery_viewer_is_open(void)
{
    return g_view_root != NULL;
}
