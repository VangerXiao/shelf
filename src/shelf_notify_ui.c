#include "shelf_notify_ui.h"
#include "shelf_notify.h"
#include "shelf_services.h"
#include "shelf_drawer.h"
#include "shelf_icon.h"
#include "shelf_i18n.h"
#include "shelf_light.h"

#include <stdio.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#define NOTIF_MAX SHELF_NOTIFY_MAX
#define BELL_X 376
#define BELL_Y 0
#define BELL_SIZE 48
/* Stop before the status-bar WiFi/Bluetooth button (x=216..280) so the
 * home control-center entry keeps its full 48px touch height. */
#define HOTZONE_W 200
#define ROW_H 104
#define ROW_GAP 8
#define ROW_W 408
#define ROW_TEXT_W 256
#define ROW_DISMISS_X 352

static shelf_notify_open_app_cb g_open_app;
static shelf_notification_t g_items[NOTIF_MAX];
static bool g_unread[NOTIF_MAX];
static int g_count;
static bool g_first_scan = true;
static bool g_need_refresh;
static bool g_banner_visible;
static uint32_t g_banner_start;
static char g_banner_file[128];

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
/* Embedded list hosted by the system centre. */
static lv_obj_t * g_embed_list;
static shelf_notify_ui_close_cb g_embed_close_cb;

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
    if (g_bell_img) {
        shelf_icon_set(g_bell_img, unread ? "notifications_fill" : "notifications");
        lv_obj_set_style_opa(g_bell_img, unread ? LV_OPA_COVER : 150, 0);
    }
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
    g_banner_file[0] = '\0';
    if (g_banner) lv_obj_add_flag(g_banner, LV_OBJ_FLAG_HIDDEN);
}

static bool banner_file_present(void)
{
    if (!g_banner_file[0]) return false;
    for (int i = 0; i < g_count; i++) {
        if (strcmp(g_items[i].file, g_banner_file) == 0) return true;
    }
    return false;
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
        lv_label_set_text(g_banner_app, shelf_i18n_app_name(n->app_id, app ? app->name : n->app_id));
    if (g_banner_title)
        lv_label_set_text(g_banner_title, n->title[0] ? n->title : n->app_id);
    if (g_banner_body)
        lv_label_set_text(g_banner_body, n->body);
    lv_obj_clear_flag(g_banner, LV_OBJ_FLAG_HIDDEN);
    lv_obj_move_foreground(g_banner);
    g_banner_visible = true;
    g_banner_start = lv_tick_get();
    snprintf(g_banner_file, sizeof(g_banner_file), "%s", n->file);
}

static void build_notification_rows(lv_obj_t * list)
{
    if (!list) return;
    lv_obj_clean(list);
    if (g_count == 0) {
        lv_obj_t * empty = lv_label_create(list);
        lv_label_set_text(empty, TR("暂无通知"));
        set_font(empty, g_font_18);
        lv_obj_set_style_text_color(empty, lv_color_hex(LIGHT_MUTED), 0);
        lv_obj_center(empty);
        return;
    }
    for (int i = 0; i < g_count; i++) {
        const shelf_notification_t * n = &g_items[i];
        const shelf_app_t * app = app_for(n->app_id);
        lv_obj_t * row = ui_obj(list, 0, i * (ROW_H + ROW_GAP), ROW_W, ROW_H);
        lv_obj_add_flag(row, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_clear_flag(row, LV_OBJ_FLAG_GESTURE_BUBBLE);
        light_surface(row, LIGHT_SURFACE, 18);
        lv_obj_set_style_bg_color(row, lv_color_hex(LIGHT_SELECTED), LV_PART_MAIN | LV_STATE_PRESSED);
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
                 shelf_i18n_app_name(n->app_id, app ? app->name : n->app_id),
                 tbuf[0] ? "  ·  " : "", tbuf);

        lv_obj_t * m = lv_label_create(row);
        lv_label_set_text(m, meta);
        set_font(m, g_font_12);
        lv_obj_set_style_text_color(m, lv_color_hex(LIGHT_MUTED), 0);
        lv_obj_set_pos(m, 88, 8);
        lv_obj_set_size(m, ROW_TEXT_W, 16);

        lv_obj_t * title = lv_label_create(row);
        lv_label_set_text(title, n->title[0] ? n->title : n->app_id);
        set_font(title, g_font_18);
        lv_obj_set_style_text_color(title, lv_color_hex(LIGHT_INK), 0);
        lv_label_set_long_mode(title, LV_LABEL_LONG_MODE_DOTS);
        lv_obj_set_pos(title, 88, 27);
        lv_obj_set_size(title, ROW_TEXT_W, 26);

        lv_obj_t * body = lv_label_create(row);
        lv_label_set_text(body, n->body);
        set_font(body, g_font_14);
        lv_obj_set_style_text_color(body, lv_color_hex(LIGHT_MUTED), 0);
        lv_label_set_long_mode(body, LV_LABEL_LONG_MODE_DOTS);
        lv_obj_set_pos(body, 88, 57);
        lv_obj_set_size(body, ROW_TEXT_W, 36);

        dismiss_btn(row, i, ROW_DISMISS_X, 4);
    }
}

static void rebuild_embed_list(void)
{
    if (!g_embed_list) return;
    int scroll_y = lv_obj_get_scroll_y(g_embed_list);
    build_notification_rows(g_embed_list);
    lv_obj_update_layout(g_embed_list);
    if (scroll_y > 0) lv_obj_scroll_to_y(g_embed_list, scroll_y, LV_ANIM_OFF);
}

static void row_clicked_cb(lv_event_t * e)
{
    int index = (int) (intptr_t) lv_event_get_user_data(e);
    lv_event_stop_bubbling(e);
    if (index < 0 || index >= g_count) return;
    int app = app_index_for(g_items[index].app_id);
    if (g_embed_list && g_embed_close_cb) g_embed_close_cb();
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
    lv_obj_t * b = ui_obj(parent, x, y, 48, 48);
    lv_obj_add_flag(b, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(b, LV_OBJ_FLAG_GESTURE_BUBBLE);
    light_surface(b, LIGHT_FIELD, 24);
    lv_obj_set_style_bg_color(b, lv_color_hex(LIGHT_SELECTED), LV_PART_MAIN | LV_STATE_PRESSED);
    lv_obj_add_event_cb(b, dismiss_clicked_cb, LV_EVENT_SHORT_CLICKED,
                        (void *) (intptr_t) index);
    lv_obj_t * l = shelf_icon_create(b, "close", 12, 12, 24);
    lv_obj_set_style_image_recolor(l, lv_color_hex(LIGHT_MUTED), 0);
    lv_obj_set_style_image_recolor_opa(l, LV_OPA_COVER, 0);
}

static void bell_clicked_cb(lv_event_t * e)
{
    (void) e;
    shelf_drawer_open_notifications();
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
    shelf_drawer_open_notifications();
}

static void create_bell(void)
{
    g_bell = ui_obj(lv_layer_top(), BELL_X, BELL_Y, BELL_SIZE, BELL_SIZE);
    lv_obj_add_flag(g_bell, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(g_bell, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_add_event_cb(g_bell, bell_clicked_cb, LV_EVENT_SHORT_CLICKED, NULL);

    g_bell_img = shelf_icon_create(g_bell, "notifications", 12, 12, 24);

    g_badge = ui_obj(g_bell, 28, 0, 20, 20);
    lv_obj_set_style_bg_color(g_badge, lv_color_hex(0xE04A4A), 0);
    lv_obj_set_style_bg_opa(g_badge, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(g_badge, 10, 0);
    lv_obj_clear_flag(g_badge, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_flag(g_badge, LV_OBJ_FLAG_HIDDEN);
    /* Notification bell removed from status bar per clean status bar redesign. */
    lv_obj_add_flag(g_bell, LV_OBJ_FLAG_HIDDEN);
    g_badge_label = lv_label_create(g_badge);
    lv_label_set_text(g_badge_label, "");
    set_font(g_badge_label, g_font_12);
    lv_obj_set_style_text_color(g_badge_label, lv_color_white(), 0);
    lv_obj_center(g_badge_label);

    g_hotzone = ui_obj(lv_layer_top(), 0, 0, HOTZONE_W, 24);
    lv_obj_add_flag(g_hotzone, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(g_hotzone, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_add_event_cb(g_hotzone, hotzone_gesture_cb, LV_EVENT_GESTURE, NULL);
}

void shelf_notify_ui_set_chrome_visible(bool visible)
{
    if (g_bell) {
        /* Always keep notification bell hidden. */
        lv_obj_add_flag(g_bell, LV_OBJ_FLAG_HIDDEN);
    }
    if (g_hotzone) {
        if (visible) lv_obj_remove_flag(g_hotzone, LV_OBJ_FLAG_HIDDEN);
        else lv_obj_add_flag(g_hotzone, LV_OBJ_FLAG_HIDDEN);
    }
    shelf_log("notify: system chrome %s", visible ? "shown" : "hidden");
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
        if (old >= 0 && fields_same(&next[i], &g_items[old])) {
            next_unread[i] = g_unread[old];
        } else {
            next_unread[i] = true;
            changed = true;
            if (!g_first_scan && !g_embed_list &&
                (candidate < 0 || next[i].timestamp > next[candidate].timestamp))
                candidate = i;
        }
        if (g_embed_list)
            next_unread[i] = false;
    }

    memcpy(g_items, next, (size_t) n * sizeof(g_items[0]));
    memcpy(g_unread, next_unread, (size_t) n * sizeof(g_unread[0]));
    g_count = n;

    bool first = g_first_scan;
    g_first_scan = false;

    if (candidate >= 0 && !first && next[candidate].priority >= 1 &&
        shelf_app_perm_banner(next[candidate].app_id))
        show_banner(candidate);
    update_badge();
    return changed;
}

void shelf_notify_ui_init(shelf_notify_open_app_cb open_app)
{
    g_open_app = open_app;
    g_first_scan = true;
    g_need_refresh = false;
    g_count = 0;
    g_bell = NULL;
    g_badge = NULL;
    g_embed_list = NULL;
    g_embed_close_cb = NULL;

    create_bell();
    create_banner();
    scan_notifications();
}

void shelf_notify_ui_update(void)
{
    if (!g_bell) return;
    bool changed = scan_notifications();
    if (g_banner_visible && !banner_file_present())
        hide_banner();
    if (g_need_refresh || (changed && g_embed_list)) {
        if (g_embed_list)
            rebuild_embed_list();
        g_need_refresh = false;
    }
    if (g_banner_visible && lv_tick_elaps(g_banner_start) >= 3000)
        hide_banner();
}

void shelf_notify_ui_embed(lv_obj_t * list, shelf_notify_ui_close_cb close_cb)
{
    g_embed_list = list;
    g_embed_close_cb = close_cb;
    if (!list) return;
    scan_notifications();
    for (int i = 0; i < g_count; i++)
        g_unread[i] = false;
    update_badge();
    lv_obj_scroll_to_y(list, 0, LV_ANIM_OFF);
    rebuild_embed_list();
    hide_banner();
}

void shelf_notify_ui_embed_close(void)
{
    g_embed_list = NULL;
    g_embed_close_cb = NULL;
}

int shelf_notify_ui_count(void)
{
    return g_count;
}
