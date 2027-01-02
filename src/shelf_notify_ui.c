#include "shelf_notify_ui.h"
#include "shelf_oobe.h"
#include "shelf_notify.h"
#include "shelf_services.h"
#include "shelf_drawer.h"
#include "shelf_icon.h"
#include "shelf_i18n.h"
#include "shelf_light.h"
#include "shelf_ui_config.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#define NOTIF_MAX         SHELF_NOTIFY_MAX
#define ROW_H             98
#define ROW_GAP           10
#define ROW_W             408
#define ROW_TEXT_W        318

#define BANNER_X          12
#define BANNER_Y_SHOWN    14
#define BANNER_Y_HIDDEN   (-126)
#define BANNER_W          (SHELF_W - 24)
#define BANNER_H          98
#define BANNER_DURATION_MS 4500u

static shelf_notify_open_app_cb g_open_app;
static shelf_notification_t g_items[NOTIF_MAX];
static bool g_unread[NOTIF_MAX];
static int g_count;
static bool g_first_scan = true;
static bool g_need_refresh;

/* Banner state & animation */
static bool g_banner_visible;
static bool g_banner_hiding;
static uint32_t g_banner_start;
static char g_banner_file[128];
static char g_banner_app_id[64];
static int g_banner_x0, g_banner_y0;
static int g_banner_drag_axis; /* 0=none, 1=vertical up, 2=horizontal right */
static bool g_banner_skip_click;

static lv_obj_t * g_banner;
static lv_obj_t * g_banner_icon_wrap;
static lv_obj_t * g_banner_icon;
static lv_obj_t * g_banner_icon_lbl;
static lv_obj_t * g_banner_app;
static lv_obj_t * g_banner_time;
static lv_obj_t * g_banner_title;
static lv_obj_t * g_banner_body;
static lv_obj_t * g_banner_pill;

/* Embedded list hosted by the system centre. */
static lv_obj_t * g_embed_list;
static shelf_notify_ui_close_cb g_embed_close_cb;
static lv_obj_t * g_embed_rows[NOTIF_MAX];
static lv_obj_t * g_embed_spacer;

/* Android-style right-swipe delete state for embedded rows */
static lv_obj_t * g_sw_row;
static int g_sw_idx = -1;
static int g_sw_x0, g_sw_y0;
static bool g_sw_active;
static bool g_sw_vertical;
static bool g_sw_skip_click;
static char g_sw_dismiss_file[128];
static int g_sw_dismiss_idx = -1;
static bool g_sw_animating_dismiss;
static bool g_sw_animating_reflow;

static void row_clicked_cb(lv_event_t * e);
static void row_touch_cb(lv_event_t * e);
static void hide_banner_anim(int mode); /* 0=up, 1=right */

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

static void anim_x_cb(void * var, int32_t v) { lv_obj_set_x((lv_obj_t *) var, v); }
static void anim_y_cb(void * var, int32_t v) { lv_obj_set_y((lv_obj_t *) var, v); }
static void anim_opa_cb(void * var, int32_t v) { lv_obj_set_style_opa((lv_obj_t *) var, (lv_opa_t) v, 0); }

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
    lv_obj_t * wrap = ui_obj(parent, x, y, size, size);
    lv_obj_clear_flag(wrap, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_radius(wrap, size / 3, 0);
    lv_obj_set_style_clip_corner(wrap, true, 0);

    char icon_path[640];
    if (app && shelf_ui_resolve_app_icon(app, icon_path, sizeof(icon_path))) {
        char src[656];
        snprintf(src, sizeof(src), "S:%s", icon_path);
        lv_obj_set_style_bg_opa(wrap, LV_OPA_TRANSP, 0);
        lv_obj_t * img = lv_image_create(wrap);
        lv_image_set_src(img, src);
        lv_obj_set_pos(img, 0, 0);
        lv_obj_set_size(img, size, size);
        lv_image_set_inner_align(img, LV_IMAGE_ALIGN_COVER);
        lv_obj_clear_flag(img, LV_OBJ_FLAG_CLICKABLE);
        return;
    }

    lv_obj_set_style_bg_color(wrap, lv_color_hex(app ? app->color : 0x5B6CC9), 0);
    lv_obj_set_style_bg_opa(wrap, LV_OPA_COVER, 0);
    char ch[8];
    first_utf8(app ? app->name : app_id, ch);
    lv_obj_t * l = lv_label_create(wrap);
    lv_label_set_text(l, ch);
    set_font(l, size < 44 ? g_font_14 : (g_font_24 ? g_font_24 : g_font_18));
    lv_obj_set_style_text_color(l, lv_color_white(), 0);
    lv_obj_center(l);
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

static void banner_apply_theme(void)
{
    if (!g_banner) return;
    /* Pure flat opaque M3 card matching AriaOS's unified shadow-free grammar. */
    lv_obj_set_style_bg_color(g_banner, lv_color_hex(LIGHT_SURFACE), 0);
    lv_obj_set_style_bg_opa(g_banner, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(g_banner, 0, 0);
    lv_obj_set_style_shadow_width(g_banner, 0, 0);
    lv_obj_set_style_shadow_opa(g_banner, LV_OPA_TRANSP, 0);
    if (g_banner_app)
        lv_obj_set_style_text_color(g_banner_app, lv_color_hex(LIGHT_MUTED), 0);
    if (g_banner_time)
        lv_obj_set_style_text_color(g_banner_time, lv_color_hex(LIGHT_MUTED), 0);
    if (g_banner_title)
        lv_obj_set_style_text_color(g_banner_title, lv_color_hex(LIGHT_INK), 0);
    if (g_banner_body)
        lv_obj_set_style_text_color(g_banner_body, lv_color_hex(LIGHT_MUTED), 0);
    if (g_banner_pill) {
        lv_obj_set_style_bg_color(g_banner_pill, lv_color_hex(LIGHT_MUTED), 0);
        lv_obj_set_style_bg_opa(g_banner_pill, 72, 0);
    }
}

static void hide_banner_done_cb(lv_anim_t * a)
{
    (void) a;
    if (g_banner_hiding && g_banner) {
        g_banner_hiding = false;
        lv_obj_add_flag(g_banner, LV_OBJ_FLAG_HIDDEN);
        lv_obj_set_pos(g_banner, BANNER_X, BANNER_Y_HIDDEN);
        lv_obj_set_style_opa(g_banner, LV_OPA_COVER, 0);
    }
}

static void hide_banner_immediate(void)
{
    g_banner_visible = false;
    g_banner_hiding = false;
    g_banner_file[0] = '\0';
    g_banner_app_id[0] = '\0';
    if (g_banner) {
        lv_anim_delete(g_banner, anim_x_cb);
        lv_anim_delete(g_banner, anim_y_cb);
        lv_anim_delete(g_banner, anim_opa_cb);
        lv_obj_add_flag(g_banner, LV_OBJ_FLAG_HIDDEN);
        lv_obj_set_pos(g_banner, BANNER_X, BANNER_Y_HIDDEN);
        lv_obj_set_style_opa(g_banner, LV_OPA_COVER, 0);
    }
}

static void hide_banner_anim(int mode)
{
    if (!g_banner || (!g_banner_visible && !g_banner_hiding)) {
        hide_banner_immediate();
        return;
    }
    g_banner_visible = false;
    g_banner_hiding = true;
    g_banner_file[0] = '\0';
    lv_anim_delete(g_banner, anim_x_cb);
    lv_anim_delete(g_banner, anim_y_cb);
    lv_anim_delete(g_banner, anim_opa_cb);

    if (mode == 1) {
        lv_anim_t ax;
        lv_anim_init(&ax);
        lv_anim_set_var(&ax, g_banner);
        lv_anim_set_values(&ax, lv_obj_get_x(g_banner), SHELF_W + 24);
        lv_anim_set_duration(&ax, 190);
        lv_anim_set_path_cb(&ax, lv_anim_path_ease_in);
        lv_anim_set_exec_cb(&ax, anim_x_cb);
        lv_anim_set_completed_cb(&ax, hide_banner_done_cb);
        lv_anim_start(&ax);
    } else {
        lv_anim_t ay;
        lv_anim_init(&ay);
        lv_anim_set_var(&ay, g_banner);
        lv_anim_set_values(&ay, lv_obj_get_y(g_banner), BANNER_Y_HIDDEN);
        lv_anim_set_duration(&ay, 200);
        lv_anim_set_path_cb(&ay, lv_anim_path_ease_in);
        lv_anim_set_exec_cb(&ay, anim_y_cb);
        lv_anim_set_completed_cb(&ay, hide_banner_done_cb);
        lv_anim_start(&ay);
    }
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
    if (shelf_oobe_is_active()) return;
    if (!g_banner || index < 0 || index >= g_count) return;
    const shelf_notification_t * n = &g_items[index];
    const shelf_app_t * app = app_for(n->app_id);

    banner_apply_theme();

    if (g_banner_icon_wrap && g_banner_icon && g_banner_icon_lbl) {
        char icon_path[640];
        if (app && shelf_ui_resolve_app_icon(app, icon_path, sizeof(icon_path))) {
            char src[656];
            snprintf(src, sizeof(src), "S:%s", icon_path);
            lv_obj_set_style_bg_opa(g_banner_icon_wrap, LV_OPA_TRANSP, 0);
            lv_image_set_src(g_banner_icon, src);
            lv_obj_remove_flag(g_banner_icon, LV_OBJ_FLAG_HIDDEN);
            lv_obj_add_flag(g_banner_icon_lbl, LV_OBJ_FLAG_HIDDEN);
        } else {
            char ch[8];
            first_utf8(app ? app->name : n->app_id, ch);
            lv_obj_set_style_bg_color(g_banner_icon_wrap,
                                      lv_color_hex(app ? app->color : 0x5B6CC9), 0);
            lv_obj_set_style_bg_opa(g_banner_icon_wrap, LV_OPA_COVER, 0);
            lv_label_set_text(g_banner_icon_lbl, ch);
            lv_obj_add_flag(g_banner_icon, LV_OBJ_FLAG_HIDDEN);
            lv_obj_remove_flag(g_banner_icon_lbl, LV_OBJ_FLAG_HIDDEN);
        }
    }

    if (g_banner_app)
        lv_label_set_text(g_banner_app,
                          shelf_i18n_app_name(n->app_id, app ? app->name : n->app_id));
    if (g_banner_time) {
        char tbuf[16] = "";
        time_t t = (time_t) (n->timestamp / 1000ull);
        struct tm tm;
        if (localtime_r(&t, &tm)) strftime(tbuf, sizeof(tbuf), "%H:%M", &tm);
        lv_label_set_text(g_banner_time, tbuf);
    }
    if (g_banner_title)
        lv_label_set_text(g_banner_title, n->title[0] ? n->title : n->app_id);
    if (g_banner_body)
        lv_label_set_text(g_banner_body, n->body);

    lv_anim_delete(g_banner, anim_x_cb);
    lv_anim_delete(g_banner, anim_y_cb);
    lv_anim_delete(g_banner, anim_opa_cb);
    g_banner_hiding = false;
    g_banner_drag_axis = 0;
    g_banner_skip_click = false;

    lv_obj_set_pos(g_banner, BANNER_X, BANNER_Y_HIDDEN);
    lv_obj_set_style_opa(g_banner, LV_OPA_COVER, 0);
    lv_obj_remove_flag(g_banner, LV_OBJ_FLAG_HIDDEN);
    lv_obj_move_foreground(g_banner);

    lv_anim_t ay;
    lv_anim_init(&ay);
    lv_anim_set_var(&ay, g_banner);
    lv_anim_set_values(&ay, BANNER_Y_HIDDEN, BANNER_Y_SHOWN);
    lv_anim_set_duration(&ay, 260);
    lv_anim_set_path_cb(&ay, lv_anim_path_ease_out);
    lv_anim_set_exec_cb(&ay, anim_y_cb);
    lv_anim_start(&ay);

    g_banner_visible = true;
    g_banner_start = lv_tick_get();
    snprintf(g_banner_file, sizeof(g_banner_file), "%s", n->file);
    snprintf(g_banner_app_id, sizeof(g_banner_app_id), "%s", n->app_id);
}

/* ---------------- Embedded notification list (right-swipe delete) ---------------- */

static int row_index_of(lv_obj_t * row)
{
    if (!row) return -1;
    for (int i = 0; i < g_count && i < NOTIF_MAX; i++) {
        if (g_embed_rows[i] == row) return i;
    }
    return -1;
}

static void row_swipe_reset_state(void)
{
    if (g_embed_list) {
        uint32_t cnt = lv_obj_get_child_count(g_embed_list);
        for (uint32_t i = 0; i < cnt; i++) {
            lv_obj_t * c = lv_obj_get_child(g_embed_list, (int32_t) i);
            lv_anim_delete(c, anim_x_cb);
            lv_anim_delete(c, anim_y_cb);
            lv_anim_delete(c, anim_opa_cb);
        }
        lv_obj_add_flag(g_embed_list, LV_OBJ_FLAG_SCROLLABLE);
    }
    memset(g_embed_rows, 0, sizeof(g_embed_rows));
    g_embed_spacer = NULL;
    g_sw_row = NULL;
    g_sw_idx = -1;
    g_sw_dismiss_idx = -1;
    g_sw_active = false;
    g_sw_vertical = false;
    g_sw_animating_dismiss = false;
    g_sw_animating_reflow = false;
}

static void row_reflow_done_cb(lv_anim_t * a)
{
    (void) a;
    g_sw_animating_reflow = false;
}

static void row_dismiss_anim_done(lv_anim_t * a)
{
    (void) a;
    g_sw_animating_dismiss = false;
    if (g_sw_dismiss_file[0]) {
        shelf_notify_dismiss(g_sw_dismiss_file);
        g_sw_dismiss_file[0] = '\0';
    }
    int idx = g_sw_dismiss_idx;
    g_sw_dismiss_idx = -1;
    if (!g_embed_list || idx < 0 || idx >= g_count || !g_embed_rows[idx]) {
        g_need_refresh = true;
        return;
    }

    /* Delete only the dismissed card and compact arrays in-place so remaining
     * cards smoothly spring upward into place without flashing or teleporting. */
    lv_obj_t * dead = g_embed_rows[idx];
    lv_anim_delete(dead, NULL);
    lv_obj_delete(dead);

    for (int i = idx; i + 1 < g_count; i++) {
        g_items[i] = g_items[i + 1];
        g_unread[i] = g_unread[i + 1];
        g_embed_rows[i] = g_embed_rows[i + 1];
    }
    g_count--;
    if (g_count >= 0 && g_count < NOTIF_MAX) g_embed_rows[g_count] = NULL;

    if (g_count == 0) {
        if (g_embed_spacer) {
            lv_obj_delete(g_embed_spacer);
            g_embed_spacer = NULL;
        }
        lv_obj_t * empty = lv_label_create(g_embed_list);
        lv_label_set_text(empty, TR("暂无通知"));
        set_font(empty, g_font_18);
        lv_obj_set_style_text_color(empty, lv_color_hex(LIGHT_MUTED), 0);
        lv_obj_center(empty);
        lv_obj_set_style_opa(empty, 0, 0);
        lv_anim_t af;
        lv_anim_init(&af);
        lv_anim_set_var(&af, empty);
        lv_anim_set_values(&af, 0, LV_OPA_COVER);
        lv_anim_set_duration(&af, 180);
        lv_anim_set_path_cb(&af, lv_anim_path_ease_out);
        lv_anim_set_exec_cb(&af, anim_opa_cb);
        lv_anim_start(&af);
        return;
    }

    if (g_embed_spacer)
        lv_obj_set_y(g_embed_spacer, g_count * (ROW_H + ROW_GAP));

    if (idx < g_count) {
        g_sw_animating_reflow = true;
        for (int i = idx; i < g_count; i++) {
            lv_obj_t * r = g_embed_rows[i];
            if (!r) continue;
            int cur_y = lv_obj_get_y(r);
            int dst_y = i * (ROW_H + ROW_GAP);
            lv_anim_delete(r, anim_y_cb);
            lv_anim_t ay;
            lv_anim_init(&ay);
            lv_anim_set_var(&ay, r);
            lv_anim_set_values(&ay, cur_y, dst_y);
            lv_anim_set_duration(&ay, 260);
            lv_anim_set_path_cb(&ay, lv_anim_path_overshoot);
            lv_anim_set_exec_cb(&ay, anim_y_cb);
            if (i == g_count - 1) lv_anim_set_completed_cb(&ay, row_reflow_done_cb);
            lv_anim_start(&ay);
        }
    }
}

static void build_notification_rows(lv_obj_t * list)
{
    if (!list) return;
    row_swipe_reset_state();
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
        g_embed_rows[i] = row;
        lv_obj_add_flag(row, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_clear_flag(row, LV_OBJ_FLAG_GESTURE_BUBBLE);
        /* Pure flat M3 tonal card: no hard borders or drop shadows. */
        light_surface(row, LIGHT_SURFACE, 20);
        lv_obj_set_style_border_width(row, 0, 0);
        lv_obj_set_style_shadow_width(row, 0, 0);
        lv_obj_set_style_bg_color(row, lv_color_hex(LIGHT_SELECTED),
                                  LV_PART_MAIN | LV_STATE_PRESSED);
        lv_obj_add_event_cb(row, row_clicked_cb, LV_EVENT_SHORT_CLICKED, NULL);
        lv_obj_add_event_cb(row, row_touch_cb, LV_EVENT_PRESSED, NULL);
        lv_obj_add_event_cb(row, row_touch_cb, LV_EVENT_PRESSING, NULL);
        lv_obj_add_event_cb(row, row_touch_cb, LV_EVENT_RELEASED, NULL);
        lv_obj_add_event_cb(row, row_touch_cb, LV_EVENT_PRESS_LOST, NULL);

        make_icon(row, app, n->app_id, 14, 23, 52);

        lv_obj_t * app_lbl = lv_label_create(row);
        lv_label_set_text(app_lbl,
                          shelf_i18n_app_name(n->app_id, app ? app->name : n->app_id));
        set_font(app_lbl, g_font_12);
        lv_obj_set_style_text_color(app_lbl, lv_color_hex(LIGHT_MUTED), 0);
        lv_label_set_long_mode(app_lbl, LV_LABEL_LONG_MODE_DOTS);
        lv_obj_set_pos(app_lbl, 78, 12);
        lv_obj_set_size(app_lbl, ROW_TEXT_W - 60, 16);

        char tbuf[16] = "";
        time_t t = (time_t) (n->timestamp / 1000ull);
        struct tm tm;
        if (localtime_r(&t, &tm)) strftime(tbuf, sizeof(tbuf), "%H:%M", &tm);
        lv_obj_t * time_lbl = lv_label_create(row);
        lv_label_set_text(time_lbl, tbuf);
        set_font(time_lbl, g_font_12);
        lv_obj_set_style_text_color(time_lbl, lv_color_hex(LIGHT_MUTED), 0);
        lv_obj_set_style_text_align(time_lbl, LV_TEXT_ALIGN_RIGHT, 0);
        lv_obj_set_pos(time_lbl, ROW_W - 72, 12);
        lv_obj_set_size(time_lbl, 56, 16);

        lv_obj_t * title = lv_label_create(row);
        lv_label_set_text(title, n->title[0] ? n->title : n->app_id);
        set_font(title, g_font_18);
        lv_obj_set_style_text_color(title, lv_color_hex(LIGHT_INK), 0);
        lv_label_set_long_mode(title, LV_LABEL_LONG_MODE_DOTS);
        lv_obj_set_pos(title, 78, 32);
        lv_obj_set_size(title, ROW_TEXT_W, 24);

        lv_obj_t * body = lv_label_create(row);
        lv_label_set_text(body, n->body);
        set_font(body, g_font_14);
        lv_obj_set_style_text_color(body, lv_color_hex(LIGHT_MUTED), 0);
        lv_label_set_long_mode(body, LV_LABEL_LONG_MODE_DOTS);
        lv_obj_set_pos(body, 78, 60);
        lv_obj_set_size(body, ROW_TEXT_W, 24);
    }

    /* Bottom breathing spacer for smooth scrolling */
    g_embed_spacer = ui_obj(list, 0, g_count * (ROW_H + ROW_GAP), 1, 10);
    lv_obj_clear_flag(g_embed_spacer, LV_OBJ_FLAG_CLICKABLE);
}

static void rebuild_embed_list(void)
{
    if (!g_embed_list) return;
    int scroll_y = lv_obj_get_scroll_y(g_embed_list);
    build_notification_rows(g_embed_list);
    lv_obj_update_layout(g_embed_list);
    if (scroll_y > 0) lv_obj_scroll_to_y(g_embed_list, scroll_y, LV_ANIM_OFF);
}

static void row_touch_cb(lv_event_t * e)
{
    lv_event_code_t code = lv_event_get_code(e);
    lv_obj_t * row = lv_event_get_target(e);
    int idx = row_index_of(row);
    lv_indev_t * indev = lv_event_get_indev(e);
    if (!row || !indev || idx < 0) return;

    lv_point_t p;
    lv_indev_get_point(indev, &p);

    if (code == LV_EVENT_PRESSED) {
        if (g_sw_animating_dismiss || g_sw_animating_reflow) return;
        g_sw_row = row;
        g_sw_idx = idx;
        g_sw_x0 = p.x;
        g_sw_y0 = p.y;
        g_sw_active = false;
        g_sw_vertical = false;
        g_sw_skip_click = false;
        lv_anim_delete(row, anim_x_cb);
        lv_anim_delete(row, anim_opa_cb);
        return;
    }

    if (code == LV_EVENT_PRESSING) {
        if (g_sw_row != row || g_sw_vertical) return;
        int dx = p.x - g_sw_x0;
        int dy = p.y - g_sw_y0;
        if (!g_sw_active) {
            if (abs(dy) >= 14 && abs(dy) > abs(dx)) {
                g_sw_vertical = true;
                g_sw_row = NULL;
                return;
            }
            if (dx >= 14 && dx * 2 > abs(dy) * 3) {
                g_sw_active = true;
                g_sw_skip_click = true;
                if (g_embed_list) lv_obj_clear_flag(g_embed_list, LV_OBJ_FLAG_SCROLLABLE);
            }
        }
        if (g_sw_active) {
            int ox = dx < 0 ? 0 : dx;
            if (ox > ROW_W) ox = ROW_W;
            lv_obj_set_x(row, ox);
            int opa = 255 - (ox * 215) / ROW_W;
            if (opa < 36) opa = 36;
            lv_obj_set_style_opa(row, (lv_opa_t) opa, 0);
        }
        return;
    }

    if (code == LV_EVENT_RELEASED || code == LV_EVENT_PRESS_LOST) {
        if (g_embed_list) lv_obj_add_flag(g_embed_list, LV_OBJ_FLAG_SCROLLABLE);
        if (g_sw_row != row) return;
        bool was_active = g_sw_active;
        int cur_idx = g_sw_idx;
        g_sw_active = false;
        g_sw_row = NULL;
        g_sw_idx = -1;
        if (!was_active) return;

        int ox = lv_obj_get_x(row);
        if (code == LV_EVENT_RELEASED && ox >= 104 &&
            cur_idx >= 0 && cur_idx < g_count) {
            snprintf(g_sw_dismiss_file, sizeof(g_sw_dismiss_file), "%s",
                     g_items[cur_idx].file);
            g_sw_dismiss_idx = cur_idx;
            g_sw_animating_dismiss = true;
            lv_anim_t ax, ao;
            lv_anim_init(&ax);
            lv_anim_set_var(&ax, row);
            lv_anim_set_values(&ax, ox, ROW_W + 40);
            lv_anim_set_duration(&ax, 150);
            lv_anim_set_path_cb(&ax, lv_anim_path_ease_in);
            lv_anim_set_exec_cb(&ax, anim_x_cb);
            lv_anim_set_completed_cb(&ax, row_dismiss_anim_done);
            lv_anim_start(&ax);

            lv_anim_init(&ao);
            lv_anim_set_var(&ao, row);
            lv_anim_set_values(&ao, lv_obj_get_style_opa(row, 0), 0);
            lv_anim_set_duration(&ao, 140);
            lv_anim_set_path_cb(&ao, lv_anim_path_ease_in);
            lv_anim_set_exec_cb(&ao, anim_opa_cb);
            lv_anim_start(&ao);
        } else {
            lv_anim_t ax, ao;
            lv_anim_init(&ax);
            lv_anim_set_var(&ax, row);
            lv_anim_set_values(&ax, ox, 0);
            lv_anim_set_duration(&ax, 180);
            lv_anim_set_path_cb(&ax, lv_anim_path_ease_out);
            lv_anim_set_exec_cb(&ax, anim_x_cb);
            lv_anim_start(&ax);

            lv_anim_init(&ao);
            lv_anim_set_var(&ao, row);
            lv_anim_set_values(&ao, lv_obj_get_style_opa(row, 0), LV_OPA_COVER);
            lv_anim_set_duration(&ao, 160);
            lv_anim_set_path_cb(&ao, lv_anim_path_ease_out);
            lv_anim_set_exec_cb(&ao, anim_opa_cb);
            lv_anim_start(&ao);
        }
    }
}

static void row_clicked_cb(lv_event_t * e)
{
    lv_event_stop_bubbling(e);
    if (g_sw_skip_click) {
        g_sw_skip_click = false;
        return;
    }
    int index = row_index_of(lv_event_get_target(e));
    if (index < 0 || index >= g_count) return;
    int app = app_index_for(g_items[index].app_id);
    if (g_embed_list && g_embed_close_cb) g_embed_close_cb();
    if (app >= 0 && g_open_app)
        g_open_app(app);
}

/* ---------------- Interactive Banner touch & click ---------------- */

static void banner_touch_cb(lv_event_t * e)
{
    lv_event_code_t code = lv_event_get_code(e);
    lv_indev_t * indev = lv_event_get_indev(e);
    if (!g_banner || !indev || !g_banner_visible) return;
    lv_point_t p;
    lv_indev_get_point(indev, &p);

    if (code == LV_EVENT_PRESSED) {
        g_banner_x0 = p.x;
        g_banner_y0 = p.y;
        g_banner_drag_axis = 0;
        g_banner_skip_click = false;
        g_banner_start = lv_tick_get(); /* pause auto-hide while touching */
        lv_anim_delete(g_banner, anim_x_cb);
        lv_anim_delete(g_banner, anim_y_cb);
        lv_anim_delete(g_banner, anim_opa_cb);
        return;
    }
    if (code == LV_EVENT_PRESSING) {
        int dx = p.x - g_banner_x0;
        int dy = p.y - g_banner_y0;
        if (g_banner_drag_axis == 0) {
            if (dy <= -10 && -dy > abs(dx)) {
                g_banner_drag_axis = 1;
                g_banner_skip_click = true;
            } else if (dx >= 12 && dx > abs(dy)) {
                g_banner_drag_axis = 2;
                g_banner_skip_click = true;
            }
        }
        if (g_banner_drag_axis == 1) {
            int ny = BANNER_Y_SHOWN + (dy < 0 ? dy : 0);
            lv_obj_set_y(g_banner, ny);
            int opa = 255 + dy * 2;
            if (opa < 40) opa = 40;
            if (opa > 255) opa = 255;
            lv_obj_set_style_opa(g_banner, (lv_opa_t) opa, 0);
        } else if (g_banner_drag_axis == 2) {
            int nx = BANNER_X + (dx > 0 ? dx : 0);
            lv_obj_set_x(g_banner, nx);
            int opa = 255 - (dx * 210) / BANNER_W;
            if (opa < 40) opa = 40;
            lv_obj_set_style_opa(g_banner, (lv_opa_t) opa, 0);
        }
        return;
    }
    if (code == LV_EVENT_RELEASED || code == LV_EVENT_PRESS_LOST) {
        int axis = g_banner_drag_axis;
        g_banner_drag_axis = 0;
        if (axis == 1) {
            if (lv_obj_get_y(g_banner) <= BANNER_Y_SHOWN - 26) {
                hide_banner_anim(0);
            } else {
                lv_anim_t ay, ao;
                lv_anim_init(&ay); lv_anim_set_var(&ay, g_banner);
                lv_anim_set_values(&ay, lv_obj_get_y(g_banner), BANNER_Y_SHOWN);
                lv_anim_set_duration(&ay, 180); lv_anim_set_path_cb(&ay, lv_anim_path_ease_out);
                lv_anim_set_exec_cb(&ay, anim_y_cb); lv_anim_start(&ay);
                lv_anim_init(&ao); lv_anim_set_var(&ao, g_banner);
                lv_anim_set_values(&ao, lv_obj_get_style_opa(g_banner, 0), LV_OPA_COVER);
                lv_anim_set_duration(&ao, 150); lv_anim_set_exec_cb(&ao, anim_opa_cb); lv_anim_start(&ao);
            }
        } else if (axis == 2) {
            if (lv_obj_get_x(g_banner) >= BANNER_X + 92) {
                hide_banner_anim(1);
            } else {
                lv_anim_t ax, ao;
                lv_anim_init(&ax); lv_anim_set_var(&ax, g_banner);
                lv_anim_set_values(&ax, lv_obj_get_x(g_banner), BANNER_X);
                lv_anim_set_duration(&ax, 180); lv_anim_set_path_cb(&ax, lv_anim_path_ease_out);
                lv_anim_set_exec_cb(&ax, anim_x_cb); lv_anim_start(&ax);
                lv_anim_init(&ao); lv_anim_set_var(&ao, g_banner);
                lv_anim_set_values(&ao, lv_obj_get_style_opa(g_banner, 0), LV_OPA_COVER);
                lv_anim_set_duration(&ao, 150); lv_anim_set_exec_cb(&ao, anim_opa_cb); lv_anim_start(&ao);
            }
        }
    }
}

static void banner_clicked_cb(lv_event_t * e)
{
    lv_event_stop_bubbling(e);
    if (g_banner_skip_click) {
        g_banner_skip_click = false;
        return;
    }
    hide_banner_anim(0);
    shelf_drawer_open_notifications();
}

void shelf_notify_ui_set_chrome_visible(bool visible)
{
    (void) visible;
    /* Top-edge pull-down is unified cleanly in shelf_ui.c's non-blocking pointer
     * listener so left/right split detection is 100% accurate and never blocks clicks. */
}

static void create_banner(void)
{
    g_banner = ui_obj(lv_layer_top(), BANNER_X, BANNER_Y_HIDDEN, BANNER_W, BANNER_H);
    lv_obj_add_flag(g_banner, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(g_banner, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_set_style_radius(g_banner, 24, 0);
    lv_obj_set_style_border_width(g_banner, 0, 0);
    lv_obj_set_style_shadow_width(g_banner, 0, 0);
    lv_obj_add_event_cb(g_banner, banner_clicked_cb, LV_EVENT_SHORT_CLICKED, NULL);
    lv_obj_add_event_cb(g_banner, banner_touch_cb, LV_EVENT_PRESSED, NULL);
    lv_obj_add_event_cb(g_banner, banner_touch_cb, LV_EVENT_PRESSING, NULL);
    lv_obj_add_event_cb(g_banner, banner_touch_cb, LV_EVENT_RELEASED, NULL);
    lv_obj_add_event_cb(g_banner, banner_touch_cb, LV_EVENT_PRESS_LOST, NULL);

    g_banner_icon_wrap = ui_obj(g_banner, 16, 22, 52, 52);
    lv_obj_clear_flag(g_banner_icon_wrap, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_radius(g_banner_icon_wrap, 16, 0);
    lv_obj_set_style_clip_corner(g_banner_icon_wrap, true, 0);

    g_banner_icon = lv_image_create(g_banner_icon_wrap);
    lv_obj_set_pos(g_banner_icon, 0, 0);
    lv_obj_set_size(g_banner_icon, 52, 52);
    lv_image_set_inner_align(g_banner_icon, LV_IMAGE_ALIGN_COVER);
    lv_obj_clear_flag(g_banner_icon, LV_OBJ_FLAG_CLICKABLE);

    g_banner_icon_lbl = lv_label_create(g_banner_icon_wrap);
    set_font(g_banner_icon_lbl, g_font_24 ? g_font_24 : g_font_18);
    lv_obj_set_style_text_color(g_banner_icon_lbl, lv_color_white(), 0);
    lv_obj_center(g_banner_icon_lbl);
    lv_obj_add_flag(g_banner_icon_lbl, LV_OBJ_FLAG_HIDDEN);

    g_banner_app = lv_label_create(g_banner);
    set_font(g_banner_app, g_font_12);
    lv_label_set_long_mode(g_banner_app, LV_LABEL_LONG_MODE_DOTS);
    lv_obj_set_pos(g_banner_app, 82, 13);
    lv_obj_set_size(g_banner_app, 280, 16);

    g_banner_time = lv_label_create(g_banner);
    set_font(g_banner_time, g_font_12);
    lv_obj_set_style_text_align(g_banner_time, LV_TEXT_ALIGN_RIGHT, 0);
    lv_obj_set_pos(g_banner_time, BANNER_W - 76, 13);
    lv_obj_set_size(g_banner_time, 58, 16);

    g_banner_title = lv_label_create(g_banner);
    set_font(g_banner_title, g_font_18);
    lv_label_set_long_mode(g_banner_title, LV_LABEL_LONG_MODE_DOTS);
    lv_obj_set_pos(g_banner_title, 82, 33);
    lv_obj_set_size(g_banner_title, BANNER_W - 100, 24);

    g_banner_body = lv_label_create(g_banner);
    set_font(g_banner_body, g_font_14);
    lv_label_set_long_mode(g_banner_body, LV_LABEL_LONG_MODE_DOTS);
    lv_obj_set_pos(g_banner_body, 82, 61);
    lv_obj_set_size(g_banner_body, BANNER_W - 100, 22);

    g_banner_pill = ui_obj(g_banner, (BANNER_W - 36) / 2, BANNER_H - 9, 36, 4);
    lv_obj_clear_flag(g_banner_pill, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_bg_opa(g_banner_pill, 160, 0);
    lv_obj_set_style_radius(g_banner_pill, 2, 0);

    banner_apply_theme();
    lv_obj_add_flag(g_banner, LV_OBJ_FLAG_HIDDEN);
    g_banner_visible = false;
    g_banner_hiding = false;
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
    return changed;
}

void shelf_notify_ui_init(shelf_notify_open_app_cb open_app)
{
    g_open_app = open_app;
    g_first_scan = true;
    g_need_refresh = false;
    g_count = 0;
    g_embed_list = NULL;
    g_embed_close_cb = NULL;
    g_sw_row = NULL;
    g_sw_animating_dismiss = false;

    create_banner();
    scan_notifications();
}

void shelf_notify_ui_update(void)
{
    if (!g_banner) return;
    bool changed = scan_notifications();
    if (g_banner_visible && !banner_file_present())
        hide_banner_anim(0);
    if ((g_need_refresh || (changed && g_embed_list)) &&
        !g_sw_animating_dismiss && !g_sw_animating_reflow) {
        if (g_embed_list)
            rebuild_embed_list();
        g_need_refresh = false;
    }
    if (g_banner_visible && g_banner_drag_axis == 0 &&
        lv_tick_elaps(g_banner_start) >= BANNER_DURATION_MS)
        hide_banner_anim(0);
}

void shelf_notify_ui_embed(lv_obj_t * list, shelf_notify_ui_close_cb close_cb)
{
    g_embed_list = list;
    g_embed_close_cb = close_cb;
    if (!list) return;
    scan_notifications();
    for (int i = 0; i < g_count; i++)
        g_unread[i] = false;
    lv_obj_scroll_to_y(list, 0, LV_ANIM_OFF);
    rebuild_embed_list();
    hide_banner_immediate();
}

void shelf_notify_ui_embed_close(void)
{
    row_swipe_reset_state();
    g_embed_list = NULL;
    g_embed_close_cb = NULL;
}

void shelf_notify_ui_refresh_icons(void)
{
    g_need_refresh = true;
    if (g_embed_list && !g_sw_animating_dismiss) {
        rebuild_embed_list();
        g_need_refresh = false;
    }
}

int shelf_notify_ui_count(void)
{
    return g_count;
}
