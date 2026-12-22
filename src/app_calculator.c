#include "shelf_app_api.h"
#include "calculator_engine.h"

#include <stdint.h>
#include <stdio.h>
#include <string.h>

enum {
    ACT_CLEAR, ACT_DEL, ACT_SIGN, ACT_DIV,
    ACT_7, ACT_8, ACT_9, ACT_MUL,
    ACT_4, ACT_5, ACT_6, ACT_SUB,
    ACT_1, ACT_2, ACT_3, ACT_ADD,
    ACT_0, ACT_DOT, ACT_EQ,
};

static const char * const k_labels[] = {
    "C", "DEL", "±", "÷",
    "7", "8", "9", "×",
    "4", "5", "6", "-",
    "1", "2", "3", "+",
    "0", ".", "=",
};

static const struct {
    uint8_t row, col, span, action;
} k_buttons[] = {
    { 0, 0, 1, ACT_CLEAR }, { 0, 1, 1, ACT_DEL }, { 0, 2, 1, ACT_SIGN }, { 0, 3, 1, ACT_DIV },
    { 1, 0, 1, ACT_7 },     { 1, 1, 1, ACT_8 },   { 1, 2, 1, ACT_9 },    { 1, 3, 1, ACT_MUL },
    { 2, 0, 1, ACT_4 },     { 2, 1, 1, ACT_5 },   { 2, 2, 1, ACT_6 },    { 2, 3, 1, ACT_SUB },
    { 3, 0, 1, ACT_1 },     { 3, 1, 1, ACT_2 },   { 3, 2, 1, ACT_3 },    { 3, 3, 1, ACT_ADD },
    { 4, 0, 2, ACT_0 },     { 4, 2, 1, ACT_DOT },    { 4, 3, 1, ACT_EQ },
};

#define BTN_X 20
#define BTN_Y 292
#define BTN_W 104
#define BTN_H 78
#define BTN_GAP 8

static calculator_t g_calc;
static lv_obj_t * g_display;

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

static void update_display(void)
{
    if (g_display)
        lv_label_set_text(g_display, calculator_display(&g_calc));
}

static void button_cb(lv_event_t * e)
{
    int action = (int) (intptr_t) lv_event_get_user_data(e);
    switch (action) {
    case ACT_CLEAR: calculator_clear(&g_calc); break;
    case ACT_DEL: calculator_backspace(&g_calc); break;
    case ACT_SIGN: calculator_toggle_sign(&g_calc); break;
    case ACT_DIV: calculator_operator(&g_calc, '/'); break;
    case ACT_MUL: calculator_operator(&g_calc, '*'); break;
    case ACT_SUB: calculator_operator(&g_calc, '-'); break;
    case ACT_ADD: calculator_operator(&g_calc, '+'); break;
    case ACT_DOT: calculator_dot(&g_calc); break;
    case ACT_EQ: calculator_equals(&g_calc); break;
    case ACT_0: calculator_digit(&g_calc, '0'); break;
    case ACT_7: calculator_digit(&g_calc, '7'); break;
    case ACT_8: calculator_digit(&g_calc, '8'); break;
    case ACT_9: calculator_digit(&g_calc, '9'); break;
    case ACT_4: calculator_digit(&g_calc, '4'); break;
    case ACT_5: calculator_digit(&g_calc, '5'); break;
    case ACT_6: calculator_digit(&g_calc, '6'); break;
    case ACT_1: calculator_digit(&g_calc, '1'); break;
    case ACT_2: calculator_digit(&g_calc, '2'); break;
    case ACT_3: calculator_digit(&g_calc, '3'); break;
    default: break;
    }
    update_display();
}

static bool is_digit_action(int action)
{
    switch (action) {
    case ACT_0: case ACT_1: case ACT_2: case ACT_3: case ACT_4:
    case ACT_5: case ACT_6: case ACT_7: case ACT_8: case ACT_9:
        return true;
    default:
        return false;
    }
}

static lv_obj_t * make_button(lv_obj_t * parent, int x, int y, int w,
                              uint8_t action)
{
    const char * label = k_labels[action];
    bool is_digit = is_digit_action(action);
    bool is_operator = action == ACT_DIV || action == ACT_MUL ||
                       action == ACT_SUB || action == ACT_ADD;
    bool is_equals = action == ACT_EQ;

    lv_obj_t * b = ui_obj(parent, x, y, w, BTN_H);
    lv_obj_add_flag(b, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(b, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_set_style_radius(b, 20, 0);
    if (is_equals) {
        lv_obj_set_style_bg_color(b, lv_color_hex(0x7D5BE0), 0);
        lv_obj_set_style_bg_opa(b, LV_OPA_COVER, 0);
    } else if (is_operator) {
        lv_obj_set_style_bg_color(b, lv_color_hex(0x33436E), 0);
        lv_obj_set_style_bg_opa(b, LV_OPA_COVER, 0);
    } else {
        lv_obj_set_style_bg_color(b, lv_color_white(), 0);
        lv_obj_set_style_bg_opa(b, is_digit ? 14 : 10, 0);
    }
    lv_obj_set_style_bg_opa(b, 80, LV_STATE_PRESSED);
    lv_obj_add_event_cb(b, button_cb, LV_EVENT_SHORT_CLICKED,
                        (void *) (intptr_t) action);

    lv_obj_t * l = lv_label_create(b);
    lv_label_set_text(l, label);
    set_font(l, g_font_30 ? g_font_30 : g_font_18);
    if (action == ACT_DEL || action == ACT_CLEAR)
        set_font(l, g_font_18);
    lv_obj_set_style_text_color(l, lv_color_white(), 0);
    lv_obj_center(l);
    return b;
}

static void build_view(lv_obj_t * parent, const shelf_app_t * app)
{
    if (app->icon[0]) {
        char src[640];
        snprintf(src, sizeof(src), "S:%s", app->icon);
        lv_obj_t * icon = lv_image_create(parent);
        lv_image_set_src(icon, src);
        lv_obj_set_pos(icon, 20, 44);
        lv_obj_clear_flag(icon, LV_OBJ_FLAG_CLICKABLE);
    }

    lv_obj_t * title = lv_label_create(parent);
    lv_label_set_text(title, app->name);
    set_font(title, g_font_30);
    lv_obj_set_style_text_color(title, lv_color_white(), 0);
    lv_obj_set_pos(title, 116, 50);

    lv_obj_t * subtitle = lv_label_create(parent);
    lv_label_set_text(subtitle, "四则运算");
    set_font(subtitle, g_font_14);
    lv_obj_set_style_text_color(subtitle, lv_color_hex(0xB8C0CF), 0);
    lv_obj_set_pos(subtitle, 120, 102);

    lv_obj_t * display = ui_obj(parent, 20, 138, 440, 128);
    lv_obj_set_style_bg_color(display, lv_color_white(), 0);
    lv_obj_set_style_bg_opa(display, 10, 0);
    lv_obj_set_style_radius(display, 24, 0);
    g_display = lv_label_create(display);
    set_font(g_display, g_font_30);
    lv_obj_set_style_text_color(g_display, lv_color_white(), 0);
    lv_obj_set_style_text_align(g_display, LV_TEXT_ALIGN_RIGHT, 0);
    lv_label_set_long_mode(g_display, LV_LABEL_LONG_MODE_CLIP);
    lv_obj_set_size(g_display, 400, 70);
    lv_obj_align(g_display, LV_ALIGN_RIGHT_MID, -20, 0);

    for (size_t i = 0; i < sizeof(k_buttons) / sizeof(k_buttons[0]); i++) {
        int row = k_buttons[i].row;
        int col = k_buttons[i].col;
        int span = k_buttons[i].span;
        int w = span * BTN_W + (span - 1) * BTN_GAP;
        int x = BTN_X + col * (BTN_W + BTN_GAP);
        int y = BTN_Y + row * (BTN_H + BTN_GAP);
        make_button(parent, x, y, w, k_buttons[i].action);
    }
}

static void app_create(lv_obj_t * parent, const shelf_app_t * app)
{
    calculator_init(&g_calc);
    g_display = NULL;
    build_view(parent, app);
    update_display();
}

static void app_destroy(void)
{
    g_display = NULL;
}

static const shelf_app_ops_t g_calculator_ops = {
    .id = "calculator",
    .create = app_create,
    .destroy = app_destroy,
};
SHELF_APP_REGISTER(g_calculator_ops);
