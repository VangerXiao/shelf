#include "shelf_light.h"
#include "shelf_app_api.h"
#include "shelf_notify.h"

#include <stdio.h>

static lv_obj_t * g_status;
static int g_posted;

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

static void update_status(void)
{
    if (!g_status) return;
    char buf[64];
    snprintf(buf, sizeof(buf), TR("已推送 %d 条通知"), g_posted);
    lv_label_set_text(g_status, buf);
}

static void post_notification(const char * key, const char * title, const char * body)
{
    if (!shelf_notify_post("notif_demo", key, title, body, 1)) {
        if (g_status) lv_label_set_text(g_status, TR("推送失败"));
        return;
    }
    g_posted++;
    update_status();
}

static void push_cb(lv_event_t * e)
{
    lv_event_stop_bubbling(e);
    post_notification(NULL, TR("通知测试"), TR("这是一条来自通知测试应用的通知。"));
}

static void update_cb(lv_event_t * e)
{
    lv_event_stop_bubbling(e);
    post_notification("recurring", TR("通知已更新"),
                      TR("同一条通知已被重新推送，横幅和通知中心应同步更新。"));
}

static void clear_cb(lv_event_t * e)
{
    lv_event_stop_bubbling(e);
    shelf_notify_cancel_all("notif_demo");
    g_posted = 0;
    if (g_status) lv_label_set_text(g_status, TR("已清除通知"));
}

static lv_obj_t * make_button(lv_obj_t * parent, int y, int h, const char * text, bool primary,
                              lv_event_cb_t cb)
{
    lv_obj_t * btn = ui_obj(parent, 20, y, 440, h);
    lv_obj_add_flag(btn, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(btn, LV_OBJ_FLAG_GESTURE_BUBBLE);
    light_surface(btn, primary ? LIGHT_PRIMARY : LIGHT_SURFACE, h / 2);
    lv_obj_set_style_bg_color(btn, lv_color_mix(lv_color_black(),
                              lv_color_hex(primary ? LIGHT_PRIMARY : LIGHT_SURFACE), 28),
                              LV_STATE_PRESSED);
    lv_obj_add_event_cb(btn, cb, LV_EVENT_SHORT_CLICKED, NULL);
    lv_obj_t * label = lv_label_create(btn);
    lv_label_set_text(label, text);
    set_font(label, g_font_18 ? g_font_18 : g_font_14);
    lv_obj_set_style_text_color(label, primary ? lv_color_white() : lv_color_hex(LIGHT_INK), 0);
    lv_obj_center(label);
    return btn;
}

static void app_create(lv_obj_t * parent, const shelf_app_t * app)
{
    (void) app;
    g_status = NULL;
    g_posted = 0;
    light_page(parent);
    light_title(parent, "通知测试", 50);

    lv_obj_t * sub = lv_label_create(parent);
    lv_label_set_text(sub, TR("验证系统通知的横幅、通知中心与替换更新。"));
    set_font(sub, g_font_14);
    lv_obj_set_style_text_color(sub, lv_color_hex(LIGHT_MUTED), 0);
    lv_obj_set_width(sub, 424);
    lv_label_set_long_mode(sub, LV_LABEL_LONG_MODE_WRAP);
    lv_obj_set_pos(sub, 28, 118);

    lv_obj_t * card = ui_obj(parent, 20, 170, 440, 244);
    light_surface(card, LIGHT_SURFACE, 28);

    lv_obj_t * circle = ui_obj(card, 188, 32, 64, 64);
    light_surface(circle, LIGHT_SELECTED, 32);
    lv_obj_t * icon = shelf_icon_create(circle, "notifications", 20, 20, 24);
    lv_obj_set_style_image_recolor(icon, lv_color_hex(LIGHT_PRIMARY), 0);
    lv_obj_set_style_image_recolor_opa(icon, LV_OPA_COVER, 0);

    lv_obj_t * title = lv_label_create(card);
    lv_label_set_text(title, TR("通知测试"));
    set_font(title, g_font_30 ? g_font_30 : g_font_18);
    lv_obj_set_style_text_color(title, lv_color_hex(LIGHT_INK), 0);
    lv_obj_set_style_text_align(title, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_width(title, 400);
    lv_obj_set_pos(title, 20, 112);

    lv_obj_t * desc = lv_label_create(card);
    lv_label_set_text(desc, TR("点击进入应用后会自动推送一条通知。"));
    set_font(desc, g_font_14);
    lv_obj_set_style_text_color(desc, lv_color_hex(LIGHT_MUTED), 0);
    lv_obj_set_style_text_align(desc, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_width(desc, 380);
    lv_label_set_long_mode(desc, LV_LABEL_LONG_MODE_WRAP);
    lv_obj_set_pos(desc, 30, 160);

    make_button(parent, 438, 64, TR("推送通知"), true, push_cb);
    make_button(parent, 516, 64, TR("更新同一条通知"), false, update_cb);
    make_button(parent, 596, 56, TR("清除本应用通知"), false, clear_cb);

    g_status = lv_label_create(parent);
    lv_label_set_text(g_status, "");
    set_font(g_status, g_font_14);
    lv_obj_set_style_text_color(g_status, lv_color_hex(LIGHT_MUTED), 0);
    lv_obj_set_style_text_align(g_status, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_width(g_status, 440);
    lv_obj_set_pos(g_status, 20, 676);

    post_notification(NULL, TR("通知测试"), TR("这是一条来自通知测试应用的通知。"));
}

static void app_resume(void)
{
    post_notification(NULL, TR("通知测试"), TR("这是一条来自通知测试应用的通知。"));
}

static void app_destroy(void)
{
    g_status = NULL;
    g_posted = 0;
}

static const shelf_app_ops_t g_notif_demo_ops = {
    .id = "notif_demo",
    .create = app_create,
    .on_resume = app_resume,
    .destroy = app_destroy,
};
SHELF_APP_REGISTER(g_notif_demo_ops);
