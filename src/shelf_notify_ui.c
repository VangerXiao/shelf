#include "shelf_notify_ui.h"
#include "shelf_notify.h"
#include "shelf_drawer.h"

#include <stdio.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#define NOTIF_MAX SHELF_NOTIFY_MAX
#define BELL_X 380
#define BELL_Y 4
#define BELL_SIZE 40
#define SHADE_H 620
#define ROW_H 104
#define ROW_GAP 8
#define ROW_W 440

static shelf_notify_open_app_cb g_open_app;
static shelf_notification_t g_items[NOTIF_MAX];
static bool g_unread[NOTIF_MAX];
static int g_count;
static bool g_first_scan = true;
static bool g_shade_open;
static bool g_need_refresh;
static bool g_banner_visible;
static uint32_t g_banner_start;

static lv_obj_t * g_bell;
static lv_obj_t * g_bell_img;
static lv_obj_t * g_badge;
static lv_obj_t * g_badge_label;
static lv_obj_t * g_hotzone;
static lv_obj_t * g_banner;
static lv_obj_t * g_banner_icon;
static lv_obj_t * g_banner_app;
static lv_obj_t * g_banner_title;
static lv_obj_t * g_banner_body;
static lv_obj_t * g_shade;
static lv_obj_t * g_shade_list;
static lv_obj_t * g_shade_count;

static void row_clicked_cb(lv_event_t * e);
static void dismiss_btn(lv_obj_t * parent, int index, int x, int y);

static lv_obj_t * ui_obj(lv_obj_t * parent, int x, int y, int w, int h)
{
    lv_obj_t * o = lv_obj_create(parent);
    lv_obj_remove_style_all(o);
    lv_obj_set_pos(o, x, y);
    lv_obj_set_size(o, w, h);
    lv_obj_clear_flag(o, LV_OBJ_FLAG_SCROLLABLE);
    return o;
}

static void set_font(lv_obj_t * label, lv_font_t * font)
{
    if (font) lv_obj_set_style_text_font(label, font, 0);
}

static void first_utf8(const char * s, char out[8])
{
    memset(out, 0, 8);
    if (!s || !s[0]) return;
    unsigned char c = (unsigned char) s[0];
    int n = 1;
    if ((c & 0xe0) == 0xc0) n = 2;
    else if ((c & 0xf0) == 0xe0) n = 3;
    else if ((c & 0xf8) == 0xf0) n = 4;
    for (int i = 0; i < n && s[i]; i++) out[i] = s[i];
}

static const shelf_app_t * app_for(const char * id)
{
    int idx = shelf_app_find(id);
    return idx >= 0 ? &g_apps[idx] : NULL;
}

static int app_index_for(const char * id)
{
    return shelf_app_find(id);
}

static void make_icon(lv_obj_t * parent, const shelf_app_t * app,
                      const char * app_id, int x, int y, int size)
{
    if (app && app->icon[0] && access(app->icon, R_OK) == 0) {
        char src[640];
        snprintf(src, sizeof(src), "S:%s", app->icon);
        lv_obj_t * img = lv_image_create(parent);
        lv_image_set_src(img, src);
        lv_obj_set_pos(img, x, y);
        lv_obj_set_size(img, size, size);
        lv_image_set_inner_align(img, LV_IMAGE_ALIGN_CONTAIN);
        lv_obj_clear_flag(img, LV_OBJ_FLAG_CLICKABLE);
        return;
    }

    lv_obj_t * tile = ui_obj(parent, x, y, size, size);
    lv_obj_set_style_bg_color(tile, lv_color_hex(app ? app->color : 0x5B6CC9), 0);
    lv_obj_set_style_bg_opa(tile, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(tile, size / 4, 0);
    lv_obj_clear_flag(tile, LV_OBJ_FLAG_CLICKABLE);
    char ch[8];
    first_utf8(app ? app->name : app_id, ch);
    lv_obj_t * l = lv_label_create(tile);
    lv_label_set_text(l, ch);
    set_font(l, size < 40 ? g_font_14 : g_font_30);
    lv_obj_set_style_text_color(l, lv_color_white(), 0);
    lv_obj_center(l);
}

static void update_badge(void)
{
    int unread = 0;
    for (int i = 0; i < g_count; i++)
        if (g_unread[i]) unread++;
    if (g_badge && g_badge_label) {
        if (unread > 0) {
            char buf[16];
            if (unread > 9) snprintf(buf, sizeof(buf), "9+");
            else snprintf(buf, sizeof(buf), "%d", unread);
            lv_label_set_text(g_badge_label, buf);
            lv_obj_clear_flag(g_badge, LV_OBJ_FLAG_HIDDEN);
        } else {
            lv_obj_add_flag(g_badge, LV_OBJ_FLAG_HIDDEN);
        }
    }
    if (g_bell_img)
        lv_obj_set_style_opa(g_bell_img, unread ? LV_OPA_COVER : 150, 0);
}

static bool fields_same(const shelf_notification_t * a,
                        const shelf_notification_t * b)
{
    return strcmp(a->app_id, b->app_id) == 0 &&
           strcmp(a->title, b->title) == 0 &&
           strcmp(a->body, b->body) == 0 &&
           a->priority == b->priority &&
           a->timestamp == b->timestamp;
}

static void hide_banner(void)
{
    g_banner_visible = false;
    if (g_banner) lv_obj_add_flag(g_banner, LV_OBJ_FLAG_HIDDEN);
}

static void show_banner(int index)
{
    if (!g_banner || index < 0 || index >= g_count) return;
    const shelf_notification_t * n = &g_items[index];
    const shelf_app_t * app = app_for(n->app_id);
    if (g_banner_icon) {
        if (app && app->icon[0] && access(app->icon, R_OK) == 0) {
            char src[640];
            snprintf(src, sizeof(src), "S:%s", app->icon);
            lv_image_set_src(g_banner_icon, src);
            lv_obj_clear_flag(g_banner_icon, LV_OBJ_FLAG_HIDDEN);
        } else {
            lv_obj_add_flag(g_banner_icon, LV_OBJ_FLAG_HIDDEN);
        }
    }
    if (g_banner_app)
        lv_label_set_text(g_banner_app, app ? app->name : n->app_id);
    if (g_banner_title)
        lv_label_set_text(g_banner_title, n->title[0] ? n->title : n->app_id);
    if (g_banner_body)
        lv_label_set_text(g_banner_body, n->body);
    lv_obj_clear_flag(g_banner, LV_OBJ_FLAG_HIDDEN);
    lv_obj_move_foreground(g_banner);
    g_banner_visible = true;
    g_banner_start = lv_tick_get();
}

static void rebuild_shade_list(void)
{
    if (!g_shade_list) return;
    lv_obj_clean(g_shade_list);
    if (g_shade_count) {
        char buf[32];
        snprintf(buf, sizeof(buf), "%d 条通知", g_count);
        lv_label_set_text(g_shade_count, buf);
    }
    if (g_count == 0) {
        lv_obj_t * empty = lv_label_create(g_shade_list);
        lv_label_set_text(empty, "暂无通知");
        set_font(empty, g_font_18);
        lv_obj_set_style_text_color(empty, lv_color_hex(0x8C97A8), 0);
        lv_obj_center(empty);
        return;
    }
    for (int i = 0; i < g_count; i++) {
        const shelf_notification_t * n = &g_items[i];
        const shelf_app_t * app = app_for(n->app_id);
        lv_obj_t * row = ui_obj(g_shade_list, 0, i * (ROW_H + ROW_GAP), ROW_W, ROW_H);
        lv_obj_add_flag(row, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_clear_flag(row, LV_OBJ_FLAG_GESTURE_BUBBLE);
        lv_obj_set_style_bg_color(row, lv_color_white(), 0);
        lv_obj_set_style_bg_opa(row, 10, 0);
        lv_obj_set_style_radius(row, 18, 0);
        lv_obj_add_event_cb(row, row_clicked_cb, LV_EVENT_SHORT_CLICKED,
                            (void *) (intptr_t) i);

        make_icon(row, app, n->app_id, 12, 20, 64);

        char meta[128];
        char tbuf[16] = "";
        time_t t = (time_t) (n->timestamp / 1000ull);
        struct tm tm;
        if (localtime_r(&t, &tm))
            strftime(tbuf, sizeof(tbuf), "%H:%M", &tm);
        snprintf(meta, sizeof(meta), "%s%s%s",
                 app ? app->name : n->app_id,
                 tbuf[0] ? "  ·  " : "", tbuf);

        lv_obj_t * m = lv_label_create(row);
        lv_label_set_text(m, meta);
        set_font(m, g_font_12);
        lv_obj_set_style_text_color(m, lv_color_hex(0x9AA6B8), 0);
        lv_obj_set_pos(m, 88, 8);
        lv_obj_set_size(m, 300, 16);

        lv_obj_t * title = lv_label_create(row);
        lv_label_set_text(title, n->title[0] ? n->title : n->app_id);
        set_font(title, g_font_18);
        lv_obj_set_style_text_color(title, lv_color_white(), 0);
        lv_label_set_long_mode(title, LV_LABEL_LONG_MODE_DOTS);
        lv_obj_set_pos(title, 88, 27);
        lv_obj_set_size(title, 300, 26);

        lv_obj_t * body = lv_label_create(row);
        lv_label_set_text(body, n->body);
        set_font(body, g_font_14);
        lv_obj_set_style_text_color(body, lv_color_hex(0xB9C2D2), 0);
        lv_label_set_long_mode(body, LV_LABEL_LONG_MODE_DOTS);
        lv_obj_set_pos(body, 88, 57);
        lv_obj_set_size(body, 300, 36);

        dismiss_btn(row, i, 400, 6);
    }
}

static void row_clicked_cb(lv_event_t * e)
{
    int index = (int) (intptr_t) lv_event_get_user_data(e);
    lv_event_stop_bubbling(e);
    if (index < 0 || index >= g_count) return;
    int app = app_index_for(g_items[index].app_id);
    shelf_notify_ui_close_shade();
    if (app >= 0 && g_open_app)
        g_open_app(app);
}

static void dismiss_clicked_cb(lv_event_t * e)
{
    int index = (int) (intptr_t) lv_event_get_user_data(e);
    lv_event_stop_bubbling(e);
    if (index < 0 || index >= g_count) return;
    shelf_notify_dismiss(g_items[index].file);
    g_need_refresh = true;
}

static void dismiss_btn(lv_obj_t * parent, int index, int x, int y)
{
    lv_obj_t * b = ui_obj(parent, x, y, 32, 32);
    lv_obj_add_flag(b, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(b, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_set_style_bg_color(b, lv_color_white(), 0);
    lv_obj_set_style_bg_opa(b, 12, 0);
    lv_obj_set_style_radius(b, 16, 0);
    lv_obj_add_event_cb(b, dismiss_clicked_cb, LV_EVENT_SHORT_CLICKED,
                        (void *) (intptr_t) index);
    lv_obj_t * l = lv_label_create(b);
    lv_label_set_text(l, "×");
    set_font(l, g_font_18);
    lv_obj_set_style_text_color(l, lv_color_hex(0xD8E0EE), 0);
    lv_obj_center(l);
}

static void shade_backdrop_cb(lv_event_t * e)
{
    (void) e;
    shelf_notify_ui_close_shade();
}

static void shade_panel_cb(lv_event_t * e)
{
    lv_event_stop_bubbling(e);
}

static void close_btn_cb(lv_event_t * e)
{
    (void) e;
    shelf_notify_ui_close_shade();
}

static void control_btn_cb(lv_event_t * e)
{
    (void) e;
    lv_event_stop_bubbling(e);
    shelf_notify_ui_close_shade();
    shelf_drawer_open();
}

static void clear_btn_cb(lv_event_t * e)
{
    (void) e;
    lv_event_stop_bubbling(e);
    shelf_notify_clear_all();
    g_need_refresh = true;
}

static void bell_clicked_cb(lv_event_t * e)
{
    (void) e;
    shelf_notify_ui_open_shade();
}

static void hotzone_gesture_cb(lv_event_t * e)
{
    lv_indev_t * indev = lv_event_get_indev(e);
    if (!indev) return;
    if (lv_indev_get_gesture_dir(indev) == LV_DIR_BOTTOM)
        shelf_drawer_open();
}

static void banner_clicked_cb(lv_event_t * e)
{
    (void) e;
    shelf_notify_ui_open_shade();
}

static void create_bell(void)
{
    g_bell = ui_obj(lv_layer_top(), BELL_X, BELL_Y, BELL_SIZE, BELL_SIZE);
    lv_obj_add_flag(g_bell, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(g_bell, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_add_event_cb(g_bell, bell_clicked_cb, LV_EVENT_SHORT_CLICKED, NULL);

    char path[512], src[600];
    shelf_path(path, sizeof(path), "/assets/notify.png");
    if (access(path, R_OK) == 0) {
        snprintf(src, sizeof(src), "S:%s", path);
        g_bell_img = lv_image_create(g_bell);
        lv_image_set_src(g_bell_img, src);
        lv_obj_set_pos(g_bell_img, 6, 6);
        lv_obj_set_size(g_bell_img, 28, 28);
        lv_obj_clear_flag(g_bell_img, LV_OBJ_FLAG_CLICKABLE);
    } else {
        g_bell_img = lv_label_create(g_bell);
        lv_label_set_text(g_bell_img, "通知");
        set_font(g_bell_img, g_font_12);
        lv_obj_set_style_text_color(g_bell_img, lv_color_white(), 0);
        lv_obj_center(g_bell_img);
    }

    g_badge = ui_obj(g_bell, 22, 0, 20, 20);
    lv_obj_set_style_bg_color(g_badge, lv_color_hex(0xE04A4A), 0);
    lv_obj_set_style_bg_opa(g_badge, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(g_badge, 10, 0);
    lv_obj_clear_flag(g_badge, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_flag(g_badge, LV_OBJ_FLAG_HIDDEN);
    g_badge_label = lv_label_create(g_badge);
    lv_label_set_text(g_badge_label, "");
    set_font(g_badge_label, g_font_12);
    lv_obj_set_style_text_color(g_badge_label, lv_color_white(), 0);
    lv_obj_center(g_badge_label);

    g_hotzone = ui_obj(lv_layer_top(), 0, 0, BELL_X - 12, 24);
    lv_obj_add_flag(g_hotzone, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(g_hotzone, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_add_event_cb(g_hotzone, hotzone_gesture_cb, LV_EVENT_GESTURE, NULL);
}

static void create_banner(void)
{
    g_banner = ui_obj(lv_layer_top(), 16, 8, SHELF_W - 32, 96);
    lv_obj_add_flag(g_banner, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(g_banner, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_set_style_bg_color(g_banner, lv_color_hex(0x1C2436), 0);
    lv_obj_set_style_bg_opa(g_banner, 245, 0);
    lv_obj_set_style_radius(g_banner, 20, 0);
    lv_obj_set_style_border_width(g_banner, 1, 0);
    lv_obj_set_style_border_color(g_banner, lv_color_white(), 0);
    lv_obj_set_style_border_opa(g_banner, 28, 0);
    lv_obj_add_event_cb(g_banner, banner_clicked_cb, LV_EVENT_SHORT_CLICKED, NULL);

    g_banner_icon = lv_image_create(g_banner);
    lv_obj_set_pos(g_banner_icon, 12, 24);
    lv_obj_set_size(g_banner_icon, 48, 48);
    lv_image_set_inner_align(g_banner_icon, LV_IMAGE_ALIGN_CONTAIN);
    lv_obj_clear_flag(g_banner_icon, LV_OBJ_FLAG_CLICKABLE);

    g_banner_app = lv_label_create(g_banner);
    set_font(g_banner_app, g_font_12);
    lv_obj_set_style_text_color(g_banner_app, lv_color_hex(0x9AA6B8), 0);
    lv_obj_set_pos(g_banner_app, 72, 8);

    g_banner_title = lv_label_create(g_banner);
    set_font(g_banner_title, g_font_18);
    lv_obj_set_style_text_color(g_banner_title, lv_color_white(), 0);
    lv_label_set_long_mode(g_banner_title, LV_LABEL_LONG_MODE_DOTS);
    lv_obj_set_pos(g_banner_title, 72, 28);
    lv_obj_set_size(g_banner_title, 350, 24);

    g_banner_body = lv_label_create(g_banner);
    set_font(g_banner_body, g_font_12);
    lv_obj_set_style_text_color(g_banner_body, lv_color_hex(0xB9C2D2), 0);
    lv_label_set_long_mode(g_banner_body, LV_LABEL_LONG_MODE_DOTS);
    lv_obj_set_pos(g_banner_body, 72, 55);
    lv_obj_set_size(g_banner_body, 350, 28);

    lv_obj_add_flag(g_banner, LV_OBJ_FLAG_HIDDEN);
    g_banner_visible = false;
}

static void create_shade(void)
{
    g_shade = ui_obj(lv_layer_top(), 0, 0, SHELF_W, SHELF_H);
    lv_obj_add_flag(g_shade, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(g_shade, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_set_style_bg_color(g_shade, lv_color_black(), 0);
    lv_obj_set_style_bg_opa(g_shade, 150, 0);
    lv_obj_add_event_cb(g_shade, shade_backdrop_cb, LV_EVENT_SHORT_CLICKED, NULL);

    lv_obj_t * panel = ui_obj(g_shade, 0, 0, SHELF_W, SHADE_H);
    lv_obj_add_flag(panel, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(panel, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_set_style_bg_color(panel, lv_color_hex(0x111827), 0);
    lv_obj_set_style_bg_opa(panel, 248, 0);
    lv_obj_set_style_radius(panel, 32, 0);
    lv_obj_add_event_cb(panel, shade_panel_cb, LV_EVENT_SHORT_CLICKED, NULL);

    lv_obj_t * title = lv_label_create(panel);
    lv_label_set_text(title, "通知");
    set_font(title, g_font_30);
    lv_obj_set_style_text_color(title, lv_color_white(), 0);
    lv_obj_set_pos(title, 24, 20);

    g_shade_count = lv_label_create(panel);
    lv_label_set_text(g_shade_count, "");
    set_font(g_shade_count, g_font_12);
    lv_obj_set_style_text_color(g_shade_count, lv_color_hex(0x9AA6B8), 0);
    lv_obj_set_pos(g_shade_count, 112, 34);

    lv_obj_t * control = ui_obj(panel, 204, 22, 84, 36);
    lv_obj_add_flag(control, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(control, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_set_style_bg_color(control, lv_color_white(), 0);
    lv_obj_set_style_bg_opa(control, 10, 0);
    lv_obj_set_style_bg_opa(control, 24, LV_PART_MAIN | LV_STATE_PRESSED);
    lv_obj_set_style_radius(control, 18, 0);
    lv_obj_add_event_cb(control, control_btn_cb, LV_EVENT_SHORT_CLICKED, NULL);
    lv_obj_t * control_label = lv_label_create(control);
    lv_label_set_text(control_label, "控制");
    set_font(control_label, g_font_14);
    lv_obj_set_style_text_color(control_label, lv_color_hex(0xD8E0EE), 0);
    lv_obj_center(control_label);

    lv_obj_t * clear = ui_obj(panel, 296, 22, 100, 36);
    lv_obj_add_flag(clear, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(clear, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_set_style_bg_color(clear, lv_color_white(), 0);
    lv_obj_set_style_bg_opa(clear, 10, 0);
    lv_obj_set_style_radius(clear, 12, 0);
    lv_obj_add_event_cb(clear, clear_btn_cb, LV_EVENT_SHORT_CLICKED, NULL);
    lv_obj_t * cl = lv_label_create(clear);
    lv_label_set_text(cl, "全部清除");
    set_font(cl, g_font_14);
    lv_obj_set_style_text_color(cl, lv_color_hex(0xD8E0EE), 0);
    lv_obj_center(cl);

    lv_obj_t * close = ui_obj(panel, 410, 16, 44, 44);
    lv_obj_add_flag(close, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(close, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_add_event_cb(close, close_btn_cb, LV_EVENT_SHORT_CLICKED, NULL);
    lv_obj_t * x = lv_label_create(close);
    lv_label_set_text(x, "×");
    set_font(x, g_font_30);
    lv_obj_set_style_text_color(x, lv_color_white(), 0);
    lv_obj_center(x);

    g_shade_list = ui_obj(panel, 20, 80, ROW_W, SHADE_H - 100);
    lv_obj_add_flag(g_shade_list, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_clear_flag(g_shade_list, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_set_scroll_dir(g_shade_list, LV_DIR_VER);
    lv_obj_set_scrollbar_mode(g_shade_list, LV_SCROLLBAR_MODE_OFF);

    lv_obj_add_flag(g_shade, LV_OBJ_FLAG_HIDDEN);
    g_shade_open = false;
}

static bool scan_notifications(void)
{
    shelf_notification_t next[NOTIF_MAX];
    bool next_unread[NOTIF_MAX];
    int n = shelf_notify_list(next, NOTIF_MAX);
    bool changed = (n != g_count);
    int candidate = -1;

    for (int i = 0; i < n; i++) {
        int old = -1;
        for (int j = 0; j < g_count; j++) {
            if (strcmp(next[i].file, g_items[j].file) == 0) {
                old = j;
                break;
            }
        }
        if (old >= 0) {
            next_unread[i] = g_unread[old];
            if (!fields_same(&next[i], &g_items[old]))
                changed = true;
        } else {
            next_unread[i] = true;
            changed = true;
            if (!g_first_scan && !g_shade_open &&
                (candidate < 0 || next[i].timestamp > next[candidate].timestamp))
                candidate = i;
        }
        if (g_shade_open)
            next_unread[i] = false;
    }

    memcpy(g_items, next, (size_t) n * sizeof(g_items[0]));
    memcpy(g_unread, next_unread, (size_t) n * sizeof(g_unread[0]));
    g_count = n;

    bool first = g_first_scan;
    g_first_scan = false;

    if (candidate >= 0 && !first && next[candidate].priority >= 1)
        show_banner(candidate);
    update_badge();
    return changed;
}

void shelf_notify_ui_init(shelf_notify_open_app_cb open_app)
{
    g_open_app = open_app;
    g_first_scan = true;
    g_shade_open = false;
    g_need_refresh = false;
    g_count = 0;
    g_bell = NULL;
    g_badge = NULL;
    g_shade = NULL;
    g_shade_list = NULL;
    g_shade_count = NULL;

    create_bell();
    create_banner();
    create_shade();
    scan_notifications();
}

void shelf_notify_ui_update(void)
{
    if (!g_bell) return;
    bool changed = scan_notifications();
    if (g_need_refresh || (changed && g_shade_open)) {
        if (g_shade_open)
            rebuild_shade_list();
        g_need_refresh = false;
    }
    if (g_banner_visible && lv_tick_elaps(g_banner_start) >= 3000)
        hide_banner();
}

void shelf_notify_ui_open_shade(void)
{
    if (!g_shade) return;
    scan_notifications();
    for (int i = 0; i < g_count; i++)
        g_unread[i] = false;
    update_badge();
    rebuild_shade_list();
    lv_obj_remove_flag(g_shade, LV_OBJ_FLAG_HIDDEN);
    lv_obj_move_foreground(g_shade);
    g_shade_open = true;
    hide_banner();
}

void shelf_notify_ui_close_shade(void)
{
    if (g_shade) lv_obj_add_flag(g_shade, LV_OBJ_FLAG_HIDDEN);
    g_shade_open = false;
}
