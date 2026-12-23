#include "shelf_app_api.h"
#include "calculator_engine.h"

#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>

enum {
    ACT_CLEAR = 0, ACT_DEL, ACT_OPEN, ACT_CLOSE, ACT_DIV,
    ACT_7, ACT_8, ACT_9, ACT_MUL,
    ACT_4, ACT_5, ACT_6, ACT_SUB,
    ACT_1, ACT_2, ACT_3, ACT_ADD,
    ACT_PERCENT, ACT_0, ACT_DOT, ACT_EQ,
    ACT_COUNT,
};

static const char * const k_labels[ACT_COUNT] = {
    "C", "DEL", "(", ")", "÷",
    "7", "8", "9", "×",
    "4", "5", "6", "-",
    "1", "2", "3", "+",
    "%", "0", ".", "=",
};

typedef struct {
    int action;
    int x, y, w, h;
} calc_btn_t;

static const calc_btn_t k_buttons[] = {
    { ACT_CLEAR, 24, 334, 80, 56 }, { ACT_DEL, 112, 334, 80, 56 },
    { ACT_OPEN, 200, 334, 80, 56 }, { ACT_CLOSE, 288, 334, 80, 56 },
    { ACT_DIV, 376, 334, 80, 56 },

    { ACT_7, 20, 398, 104, 78 }, { ACT_8, 132, 398, 104, 78 },
    { ACT_9, 244, 398, 104, 78 }, { ACT_MUL, 356, 398, 104, 78 },

    { ACT_4, 20, 484, 104, 78 }, { ACT_5, 132, 484, 104, 78 },
    { ACT_6, 244, 484, 104, 78 }, { ACT_SUB, 356, 484, 104, 78 },

    { ACT_1, 20, 570, 104, 78 }, { ACT_2, 132, 570, 104, 78 },
    { ACT_3, 244, 570, 104, 78 }, { ACT_ADD, 356, 570, 104, 78 },

    { ACT_PERCENT, 20, 656, 104, 78 }, { ACT_0, 132, 656, 104, 78 },
    { ACT_DOT, 244, 656, 104, 78 }, { ACT_EQ, 356, 656, 104, 78 },
};

typedef struct {
    int t;
    int result_y_start;
    int result_y_end;
} calc_anim_t;

static calculator_t g_calc;
static lv_obj_t * g_expr_big;
static lv_obj_t * g_expr_small;
static lv_obj_t * g_result;
static calc_anim_t g_anim;
static bool g_anim_active;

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

static int lerp_i(int a, int b, int t)
{
    return a + (b - a) * t / 1000;
}

static void pretty_expr(const char * src, char * out, size_t cap)
{
    size_t o = 0;
    if (cap == 0) return;
    for (const char * p = src; p && *p && o + 3 < cap; p++) {
        if (*p == '*') {
            out[o++] = (char) 0xC3;
            out[o++] = (char) 0x97;
        } else if (*p == '/') {
            out[o++] = (char) 0xC3;
            out[o++] = (char) 0xB7;
        } else {
            out[o++] = *p;
        }
    }
    out[o] = '\0';
}

static void cancel_anim(void)
{
    if (g_anim_active) {
        lv_anim_delete(&g_anim, NULL);
        g_anim_active = false;
    }
}

static void apply_anim_values(int t)
{
    if (t < 0) t = 0;
    if (t > 1000) t = 1000;
    if (g_expr_big) {
        int y = lerp_i(72, 12, t);
        int opa = 255 - (t > 550 ? 255 * (t - 550) / 450 : 0);
        lv_obj_set_y(g_expr_big, y);
        lv_obj_set_style_opa(g_expr_big, (lv_opa_t) opa, 0);
    }
    if (g_expr_small) {
        int y = lerp_i(44, 22, t);
        int opa = t * 220 / 1000;
        lv_obj_set_y(g_expr_small, y);
        lv_obj_set_style_opa(g_expr_small, (lv_opa_t) opa, 0);
    }
    if (g_result) {
        int y = lerp_i(g_anim.result_y_start, g_anim.result_y_end, t);
        int opa = t < 150 ? 0 : (t - 150) * 255 / 850;
        lv_obj_set_y(g_result, y);
        lv_obj_set_style_opa(g_result, (lv_opa_t) (opa > 255 ? 255 : opa), 0);
    }
}

static void anim_exec_cb(void * var, int32_t v)
{
    calc_anim_t * a = (calc_anim_t *) var;
    a->t = (int) v;
    apply_anim_values((int) v);
}

static void anim_done_cb(lv_anim_t * anim)
{
    (void) anim;
    g_anim_active = false;
    if (g_expr_big) lv_obj_add_flag(g_expr_big, LV_OBJ_FLAG_HIDDEN);
    if (g_expr_small) {
        lv_obj_set_y(g_expr_small, 22);
        lv_obj_set_style_opa(g_expr_small, 220, 0);
        lv_obj_remove_flag(g_expr_small, LV_OBJ_FLAG_HIDDEN);
    }
    if (g_result) {
        lv_obj_set_y(g_result, g_anim.result_y_end);
        lv_obj_set_style_opa(g_result, LV_OPA_COVER, 0);
    }
}

static void render_edit(void)
{
    cancel_anim();
    char pretty[CALC_EXPR_MAX * 2 + 16];
    pretty_expr(calculator_expression(&g_calc), pretty, sizeof(pretty));
    if (!pretty[0]) snprintf(pretty, sizeof(pretty), "0");
    if (g_expr_big) {
        lv_label_set_text(g_expr_big, pretty);
        lv_obj_set_y(g_expr_big, 72);
        lv_obj_set_style_opa(g_expr_big, LV_OPA_COVER, 0);
        lv_obj_set_style_text_color(g_expr_big, lv_color_white(), 0);
        lv_obj_remove_flag(g_expr_big, LV_OBJ_FLAG_HIDDEN);
    }
    if (g_expr_small) lv_obj_add_flag(g_expr_small, LV_OBJ_FLAG_HIDDEN);
    if (g_result) lv_obj_add_flag(g_result, LV_OBJ_FLAG_HIDDEN);
}

static void render_result_animated(void)
{
    cancel_anim();
    char pretty[CALC_EXPR_MAX * 2 + 16];
    pretty_expr(calculator_expression(&g_calc), pretty, sizeof(pretty));
    const char * res = calculator_is_error(&g_calc) ?
                       "Error" : calculator_result_text(&g_calc);
    if (!res || !res[0]) res = calculator_display(&g_calc);
    if (g_expr_big) {
        lv_label_set_text(g_expr_big, pretty);
        lv_obj_set_style_text_color(g_expr_big, lv_color_white(), 0);
        lv_obj_remove_flag(g_expr_big, LV_OBJ_FLAG_HIDDEN);
    }
    if (g_expr_small) {
        lv_label_set_text(g_expr_small, pretty);
        lv_obj_remove_flag(g_expr_small, LV_OBJ_FLAG_HIDDEN);
    }
    if (g_result) {
        lv_label_set_text(g_result, res);
        bool is_err = calculator_is_error(&g_calc);
        set_font(g_result, (strlen(res) > 12 || is_err) ? g_font_30 : g_font_40);
        lv_obj_set_style_text_color(g_result,
                                    lv_color_hex(is_err ? 0xFF6B6B : 0xFFFFFF), 0);
        lv_obj_remove_flag(g_result, LV_OBJ_FLAG_HIDDEN);
    }
    g_anim.result_y_start = 128;
    g_anim.result_y_end = 86;
    g_anim.t = 0;
    apply_anim_values(0);
    lv_anim_t a;
    lv_anim_init(&a);
    lv_anim_set_var(&a, &g_anim);
    lv_anim_set_values(&a, 0, 1000);
    lv_anim_set_duration(&a, 280);
    lv_anim_set_path_cb(&a, lv_anim_path_ease_out);
    lv_anim_set_exec_cb(&a, anim_exec_cb);
    lv_anim_set_completed_cb(&a, anim_done_cb);
    g_anim_active = true;
    lv_anim_start(&a);
}

static void after_equals_ui(void)
{
    if (calculator_has_result(&g_calc) || calculator_is_error(&g_calc)) {
        render_result_animated();
    } else {
        render_edit();
    }
}

static void button_cb(lv_event_t * e)
{
    int action = (int) (intptr_t) lv_event_get_user_data(e);
    bool equals = false;
    switch (action) {
    case ACT_CLEAR: calculator_clear(&g_calc); break;
    case ACT_DEL: calculator_backspace(&g_calc); break;
    case ACT_OPEN: calculator_open_paren(&g_calc); break;
    case ACT_CLOSE: calculator_close_paren(&g_calc); break;
    case ACT_DIV: calculator_operator(&g_calc, '/'); break;
    case ACT_MUL: calculator_operator(&g_calc, '*'); break;
    case ACT_SUB: calculator_operator(&g_calc, '-'); break;
    case ACT_ADD: calculator_operator(&g_calc, '+'); break;
    case ACT_PERCENT: calculator_percent(&g_calc); break;
    case ACT_DOT: calculator_dot(&g_calc); break;
    case ACT_EQ: calculator_equals(&g_calc); equals = true; break;
    case ACT_0: calculator_digit(&g_calc, '0'); break;
    case ACT_1: calculator_digit(&g_calc, '1'); break;
    case ACT_2: calculator_digit(&g_calc, '2'); break;
    case ACT_3: calculator_digit(&g_calc, '3'); break;
    case ACT_4: calculator_digit(&g_calc, '4'); break;
    case ACT_5: calculator_digit(&g_calc, '5'); break;
    case ACT_6: calculator_digit(&g_calc, '6'); break;
    case ACT_7: calculator_digit(&g_calc, '7'); break;
    case ACT_8: calculator_digit(&g_calc, '8'); break;
    case ACT_9: calculator_digit(&g_calc, '9'); break;
    default: break;
    }
    if (equals) after_equals_ui();
    else render_edit();
}

static bool is_number_action(int action)
{
    return action == ACT_0 || (action >= ACT_1 && action <= ACT_9);
}

static bool is_operator_action(int action)
{
    return action == ACT_DIV || action == ACT_MUL || action == ACT_SUB || action == ACT_ADD;
}

static lv_obj_t * make_button(lv_obj_t * parent, const calc_btn_t * b)
{
    const char * label = k_labels[b->action];
    bool is_equals = b->action == ACT_EQ;
    bool is_operator = is_operator_action(b->action);
    bool is_number = is_number_action(b->action);

    lv_obj_t * btn = ui_obj(parent, b->x, b->y, b->w, b->h);
    lv_obj_add_flag(btn, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(btn, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_set_style_radius(btn, 22, 0);
    if (is_equals) {
        lv_obj_set_style_bg_color(btn, lv_color_hex(0x7D5BE0), 0);
        lv_obj_set_style_bg_opa(btn, LV_OPA_COVER, 0);
    } else if (is_operator) {
        lv_obj_set_style_bg_color(btn, lv_color_hex(0x33436E), 0);
        lv_obj_set_style_bg_opa(btn, LV_OPA_COVER, 0);
    } else if (b->action == ACT_CLEAR) {
        lv_obj_set_style_bg_color(btn, lv_color_hex(0x4A2B33), 0);
        lv_obj_set_style_bg_opa(btn, LV_OPA_COVER, 0);
    } else {
        lv_obj_set_style_bg_color(btn, lv_color_white(), 0);
        lv_obj_set_style_bg_opa(btn, is_number ? 14 : 10, 0);
    }
    lv_obj_set_style_bg_opa(btn, 80, LV_STATE_PRESSED);
    lv_obj_add_event_cb(btn, button_cb, LV_EVENT_SHORT_CLICKED,
                        (void *) (intptr_t) b->action);

    lv_obj_t * l = lv_label_create(btn);
    lv_label_set_text(l, label);
    set_font(l, b->h < 70 ? (g_font_18 ? g_font_18 : g_font_14) : (g_font_30 ? g_font_30 : g_font_18));
    if (b->action == ACT_DEL || b->action == ACT_CLEAR || b->action == ACT_PERCENT)
        set_font(l, g_font_18 ? g_font_18 : g_font_14);
    lv_obj_set_style_text_color(l, lv_color_white(), 0);
    lv_obj_center(l);
    return btn;
}

static void build_view(lv_obj_t * parent, const shelf_app_t * app)
{
    if (app->icon[0]) {
        char src[640];
        snprintf(src, sizeof(src), "S:%s", app->icon);
        if (access(app->icon, R_OK) == 0) {
            lv_obj_t * icon = lv_image_create(parent);
            lv_image_set_src(icon, src);
            lv_obj_set_pos(icon, 20, 44);
            lv_obj_clear_flag(icon, LV_OBJ_FLAG_CLICKABLE);
        }
    }

    lv_obj_t * title = lv_label_create(parent);
    lv_label_set_text(title, app->name);
    set_font(title, g_font_30);
    lv_obj_set_style_text_color(title, lv_color_white(), 0);
    lv_obj_set_pos(title, 116, 50);

    lv_obj_t * subtitle = lv_label_create(parent);
    lv_label_set_text(subtitle, "表达式运算");
    set_font(subtitle, g_font_14);
    lv_obj_set_style_text_color(subtitle, lv_color_hex(0xB8C0CF), 0);
    lv_obj_set_pos(subtitle, 120, 102);

    lv_obj_t * display = ui_obj(parent, 20, 128, 440, 194);
    lv_obj_set_style_bg_color(display, lv_color_white(), 0);
    lv_obj_set_style_bg_opa(display, 10, 0);
    lv_obj_set_style_radius(display, 26, 0);
    lv_obj_set_style_border_width(display, 1, 0);
    lv_obj_set_style_border_color(display, lv_color_white(), 0);
    lv_obj_set_style_border_opa(display, 18, 0);

    g_expr_small = lv_label_create(display);
    set_font(g_expr_small, g_font_18 ? g_font_18 : g_font_14);
    lv_obj_set_style_text_color(g_expr_small, lv_color_hex(0xC8D0DF), 0);
    lv_obj_set_style_text_align(g_expr_small, LV_TEXT_ALIGN_RIGHT, 0);
    lv_label_set_long_mode(g_expr_small, LV_LABEL_LONG_MODE_DOTS);
    lv_obj_set_pos(g_expr_small, 20, 22);
    lv_obj_set_size(g_expr_small, 400, 26);
    lv_label_set_text(g_expr_small, "");
    lv_obj_add_flag(g_expr_small, LV_OBJ_FLAG_HIDDEN);

    g_expr_big = lv_label_create(display);
    set_font(g_expr_big, g_font_30);
    lv_obj_set_style_text_color(g_expr_big, lv_color_white(), 0);
    lv_obj_set_style_text_align(g_expr_big, LV_TEXT_ALIGN_RIGHT, 0);
    lv_label_set_long_mode(g_expr_big, LV_LABEL_LONG_MODE_DOTS);
    lv_obj_set_pos(g_expr_big, 20, 72);
    lv_obj_set_size(g_expr_big, 400, 44);
    lv_label_set_text(g_expr_big, "0");

    g_result = lv_label_create(display);
    set_font(g_result, g_font_40 ? g_font_40 : g_font_30);
    lv_obj_set_style_text_color(g_result, lv_color_white(), 0);
    lv_obj_set_style_text_align(g_result, LV_TEXT_ALIGN_RIGHT, 0);
    lv_label_set_long_mode(g_result, LV_LABEL_LONG_MODE_DOTS);
    lv_obj_set_pos(g_result, 16, 86);
    lv_obj_set_size(g_result, 408, 62);
    lv_label_set_text(g_result, "");
    lv_obj_add_flag(g_result, LV_OBJ_FLAG_HIDDEN);

    for (size_t i = 0; i < sizeof(k_buttons) / sizeof(k_buttons[0]); i++)
        make_button(parent, &k_buttons[i]);
}

static void app_create(lv_obj_t * parent, const shelf_app_t * app)
{
    calculator_init(&g_calc);
    g_expr_big = NULL;
    g_expr_small = NULL;
    g_result = NULL;
    g_anim_active = false;
    build_view(parent, app);
    render_edit();
}

static void app_destroy(void)
{
    cancel_anim();
    g_expr_big = NULL;
    g_expr_small = NULL;
    g_result = NULL;
}

static const shelf_app_ops_t g_calculator_ops = {
    .id = "calculator",
    .create = app_create,
    .destroy = app_destroy,
};
SHELF_APP_REGISTER(g_calculator_ops);
