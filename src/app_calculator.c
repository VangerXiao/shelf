#include "shelf_light.h"
#include "shelf_app_api.h"
#include "calculator_engine.h"

#include <stdint.h>
#include <stdio.h>
#include <string.h>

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
    { ACT_CLEAR, 24, 356, 80, 56 }, { ACT_DEL, 112, 356, 80, 56 },
    { ACT_OPEN, 200, 356, 80, 56 }, { ACT_CLOSE, 288, 356, 80, 56 },
    { ACT_DIV, 376, 356, 80, 56 },

    { ACT_7, 20, 420, 104, 78 }, { ACT_8, 132, 420, 104, 78 },
    { ACT_9, 244, 420, 104, 78 }, { ACT_MUL, 356, 420, 104, 78 },

    { ACT_4, 20, 506, 104, 78 }, { ACT_5, 132, 506, 104, 78 },
    { ACT_6, 244, 506, 104, 78 }, { ACT_SUB, 356, 506, 104, 78 },

    { ACT_1, 20, 592, 104, 78 }, { ACT_2, 132, 592, 104, 78 },
    { ACT_3, 244, 592, 104, 78 }, { ACT_ADD, 356, 592, 104, 78 },

    { ACT_PERCENT, 20, 678, 104, 78 }, { ACT_0, 132, 678, 104, 78 },
    { ACT_DOT, 244, 678, 104, 78 }, { ACT_EQ, 356, 678, 104, 78 },
};

typedef struct {
    int t;
    int result_y_start;
    int result_y_end;
} calc_anim_t;

static calculator_t g_calc;
static lv_obj_t * g_expr_big_sc;
static lv_obj_t * g_expr_small_sc;
static lv_obj_t * g_result_sc;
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

static lv_obj_t * make_hor_scroll(lv_obj_t * parent, int x, int y, int w, int h)
{
    lv_obj_t * sc = lv_obj_create(parent);
    lv_obj_remove_style_all(sc);
    lv_obj_set_pos(sc, x, y);
    lv_obj_set_size(sc, w, h);
    lv_obj_set_style_bg_opa(sc, LV_OPA_TRANSP, 0);
    lv_obj_add_flag(sc, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_clear_flag(sc, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_set_scroll_dir(sc, LV_DIR_HOR);
    lv_obj_set_scrollbar_mode(sc, LV_SCROLLBAR_MODE_OFF);
    return sc;
}

static void scroll_to_end(lv_obj_t * sc)
{
    if (!sc) return;
    lv_obj_update_layout(sc);
    lv_obj_scroll_to_x(sc, 0, LV_ANIM_OFF);
    int32_t right = lv_obj_get_scroll_right(sc);
    if (right > 0) lv_obj_scroll_to_x(sc, right, LV_ANIM_OFF);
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
    if (g_expr_big_sc) {
        int y = lerp_i(72, 12, t);
        int opa = 255 - (t > 550 ? 255 * (t - 550) / 450 : 0);
        lv_obj_set_y(g_expr_big_sc, y);
        lv_obj_set_style_opa(g_expr_big_sc, (lv_opa_t) opa, 0);
    }
    if (g_expr_small_sc) {
        int y = lerp_i(44, 22, t);
        int opa = t * 220 / 1000;
        lv_obj_set_y(g_expr_small_sc, y);
        lv_obj_set_style_opa(g_expr_small_sc, (lv_opa_t) opa, 0);
    }
    if (g_result_sc) {
        int y = lerp_i(g_anim.result_y_start, g_anim.result_y_end, t);
        int opa = t < 150 ? 0 : (t - 150) * 255 / 850;
        lv_obj_set_y(g_result_sc, y);
        lv_obj_set_style_opa(g_result_sc, (lv_opa_t) (opa > 255 ? 255 : opa), 0);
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
    if (g_expr_big_sc) lv_obj_add_flag(g_expr_big_sc, LV_OBJ_FLAG_HIDDEN);
    if (g_expr_small_sc) {
        lv_obj_set_y(g_expr_small_sc, 22);
        lv_obj_set_style_opa(g_expr_small_sc, 220, 0);
        lv_obj_remove_flag(g_expr_small_sc, LV_OBJ_FLAG_HIDDEN);
        scroll_to_end(g_expr_small_sc);
    }
    if (g_result_sc) {
        lv_obj_set_y(g_result_sc, g_anim.result_y_end);
        lv_obj_set_style_opa(g_result_sc, LV_OPA_COVER, 0);
        scroll_to_end(g_result_sc);
    }
}

static void render_edit(void)
{
    cancel_anim();
    char pretty[CALC_EXPR_MAX * 2 + 16];
    pretty_expr(calculator_expression(&g_calc), pretty, sizeof(pretty));
    if (!pretty[0]) snprintf(pretty, sizeof(pretty), "0");
    if (g_expr_big && g_expr_big_sc) {
        lv_label_set_text(g_expr_big, pretty);
        lv_obj_set_y(g_expr_big_sc, 72);
        lv_obj_set_style_opa(g_expr_big_sc, LV_OPA_COVER, 0);
        lv_obj_set_style_text_color(g_expr_big, lv_color_hex(LIGHT_INK), 0);
        lv_obj_remove_flag(g_expr_big_sc, LV_OBJ_FLAG_HIDDEN);
        scroll_to_end(g_expr_big_sc);
    }
    if (g_expr_small_sc) lv_obj_add_flag(g_expr_small_sc, LV_OBJ_FLAG_HIDDEN);
    if (g_result_sc) lv_obj_add_flag(g_result_sc, LV_OBJ_FLAG_HIDDEN);
}

static void render_result_animated(void)
{
    cancel_anim();
    char pretty[CALC_EXPR_MAX * 2 + 16];
    pretty_expr(calculator_expression(&g_calc), pretty, sizeof(pretty));
    const char * res = calculator_is_error(&g_calc) ?
                       "Error" : calculator_result_text(&g_calc);
    if (!res || !res[0]) res = calculator_display(&g_calc);
    if (g_expr_big && g_expr_big_sc) {
        lv_label_set_text(g_expr_big, pretty);
        lv_obj_set_style_text_color(g_expr_big, lv_color_hex(LIGHT_INK), 0);
        lv_obj_remove_flag(g_expr_big_sc, LV_OBJ_FLAG_HIDDEN);
        scroll_to_end(g_expr_big_sc);
    }
    if (g_expr_small && g_expr_small_sc) {
        lv_label_set_text(g_expr_small, pretty);
        lv_obj_remove_flag(g_expr_small_sc, LV_OBJ_FLAG_HIDDEN);
        scroll_to_end(g_expr_small_sc);
    }
    if (g_result && g_result_sc) {
        lv_label_set_text(g_result, res);
        bool is_err = calculator_is_error(&g_calc);
        set_font(g_result, (strlen(res) > 12 || is_err) ? g_font_30 : g_font_40);
        lv_obj_set_style_text_color(g_result,
                                    lv_color_hex(is_err ? LIGHT_ERROR : LIGHT_INK), 0);
        lv_obj_remove_flag(g_result_sc, LV_OBJ_FLAG_HIDDEN);
        scroll_to_end(g_result_sc);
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
    uint32_t color = is_equals ? LIGHT_PRIMARY :
                     b->action == ACT_CLEAR ? 0xFCE8E6u :
                     is_operator ? LIGHT_SELECTED :
                     is_number ? LIGHT_SURFACE : LIGHT_FIELD;
    light_surface(btn, color, b->h / 2);
    lv_obj_set_style_bg_color(btn, lv_color_mix(lv_color_black(),
                                                lv_color_hex(shelf_theme_surface_color(color)), 32),
                              LV_STATE_PRESSED);
    lv_obj_add_event_cb(btn, button_cb, LV_EVENT_SHORT_CLICKED,
                        (void *) (intptr_t) b->action);

    lv_obj_t * l = lv_label_create(btn);
    lv_label_set_text(l, label);
    set_font(l, b->h < 70 ? (g_font_18 ? g_font_18 : g_font_14) : (g_font_30 ? g_font_30 : g_font_18));
    if (b->action == ACT_DEL || b->action == ACT_CLEAR || b->action == ACT_PERCENT)
        set_font(l, g_font_18 ? g_font_18 : g_font_14);
    lv_obj_set_style_text_color(l, is_equals ? lv_color_white() :
                                   b->action == ACT_CLEAR ? lv_color_hex(LIGHT_ERROR) :
                                   lv_color_hex(LIGHT_INK), 0);
    lv_obj_center(l);
    return btn;
}

static void build_view(lv_obj_t * parent, const shelf_app_t * app)
{
    light_page(parent);
    light_title(parent, app->name, 50);
    lv_obj_t * display = ui_obj(parent, 20, 128, 440, 206);
    light_surface(display, LIGHT_SURFACE, 28);

    g_expr_small_sc = make_hor_scroll(display, 20, 22, 400, 30);
    lv_obj_add_flag(g_expr_small_sc, LV_OBJ_FLAG_HIDDEN);
    g_expr_small = lv_label_create(g_expr_small_sc);
    set_font(g_expr_small, g_font_18 ? g_font_18 : g_font_14);
    lv_obj_set_style_text_color(g_expr_small, lv_color_hex(LIGHT_MUTED), 0);
    lv_obj_set_style_text_align(g_expr_small, LV_TEXT_ALIGN_RIGHT, 0);
    lv_obj_set_pos(g_expr_small, 0, 0);
    lv_obj_set_size(g_expr_small, LV_SIZE_CONTENT, 30);
    lv_obj_set_style_min_width(g_expr_small, 400, 0);
    lv_label_set_text(g_expr_small, "");

    g_expr_big_sc = make_hor_scroll(display, 20, 72, 400, 48);
    g_expr_big = lv_label_create(g_expr_big_sc);
    set_font(g_expr_big, g_font_30);
    lv_obj_set_style_text_color(g_expr_big, lv_color_hex(LIGHT_INK), 0);
    lv_obj_set_style_text_align(g_expr_big, LV_TEXT_ALIGN_RIGHT, 0);
    lv_obj_set_pos(g_expr_big, 0, 0);
    lv_obj_set_size(g_expr_big, LV_SIZE_CONTENT, 48);
    lv_obj_set_style_min_width(g_expr_big, 400, 0);
    lv_label_set_text(g_expr_big, "0");

    g_result_sc = make_hor_scroll(display, 16, 86, 408, 66);
    lv_obj_add_flag(g_result_sc, LV_OBJ_FLAG_HIDDEN);
    g_result = lv_label_create(g_result_sc);
    set_font(g_result, g_font_40 ? g_font_40 : g_font_30);
    lv_obj_set_style_text_color(g_result, lv_color_hex(LIGHT_INK), 0);
    lv_obj_set_style_text_align(g_result, LV_TEXT_ALIGN_RIGHT, 0);
    lv_obj_set_pos(g_result, 0, 0);
    lv_obj_set_size(g_result, LV_SIZE_CONTENT, 66);
    lv_obj_set_style_min_width(g_result, 408, 0);
    lv_label_set_text(g_result, "");

    for (size_t i = 0; i < sizeof(k_buttons) / sizeof(k_buttons[0]); i++)
        make_button(parent, &k_buttons[i]);
}

static void app_create(lv_obj_t * parent, const shelf_app_t * app)
{
    calculator_init(&g_calc);
    g_expr_big_sc = NULL;
    g_expr_small_sc = NULL;
    g_result_sc = NULL;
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
    g_expr_big_sc = NULL;
    g_expr_small_sc = NULL;
    g_result_sc = NULL;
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
