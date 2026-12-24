#include "shelf_light.h"
#include "shelf_ime.h"

#include <stdio.h>
#include <string.h>

#define IME_W 480
#define IME_H 438
#define IME_Y (SHELF_H - IME_H)
#define KB_X 18
#define KB_Y 50
#define KB_W (IME_W - 36)
#define KB_H (IME_H - KB_Y - 8)

static lv_obj_t * g_root;
static lv_obj_t * g_kb_en;
static lv_obj_t * g_kb_cn;
static lv_obj_t * g_ime;
static lv_obj_t * g_cand_host;
static lv_obj_t * g_cand_panel;
static lv_obj_t * g_lang_btn;
static lv_obj_t * g_lang_label;
static lv_obj_t * g_hide_btn;
static lv_obj_t * g_target;
static bool g_cn;
static bool g_open;
static bool g_animating;
static lv_pinyin_dict_t * g_custom_dict;

static lv_obj_t * ime_obj(lv_obj_t * parent, int x, int y, int w, int h)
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

static void style_keyboard(lv_obj_t * kb)
{
    if (!kb) return;
    lv_obj_remove_style_all(kb);
    lv_obj_set_align(kb, LV_ALIGN_TOP_LEFT);
    lv_obj_set_pos(kb, KB_X, KB_Y);
    lv_obj_set_size(kb, KB_W, KB_H);
    lv_obj_clear_flag(kb, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_set_style_bg_opa(kb, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(kb, 0, 0);
    lv_obj_set_style_pad_all(kb, 0, 0);
    lv_obj_set_style_pad_row(kb, 6, 0);
    lv_obj_set_style_pad_column(kb, 4, 0);
    lv_obj_set_style_text_font(kb, &lv_font_montserrat_14, LV_PART_ITEMS);
    lv_obj_set_style_bg_color(kb, lv_color_hex(0xFFFFFF), LV_PART_ITEMS);
    lv_obj_set_style_bg_opa(kb, LV_OPA_COVER, LV_PART_ITEMS);
    lv_obj_set_style_text_color(kb, lv_color_hex(LIGHT_INK), LV_PART_ITEMS);
    lv_obj_set_style_radius(kb, 11, LV_PART_ITEMS);
    lv_obj_set_style_border_width(kb, 0, LV_PART_ITEMS);
    lv_obj_set_style_bg_color(kb, lv_color_hex(LIGHT_SELECTED), LV_PART_ITEMS | LV_STATE_PRESSED);
    lv_keyboard_set_popovers(kb, false);
    lv_keyboard_set_mode(kb, LV_KEYBOARD_MODE_TEXT_LOWER);
}

static void update_lang_button(void)
{
    if (!g_lang_label) return;
    lv_label_set_text(g_lang_label, g_cn ? "中" : "英");
    lv_obj_set_style_text_color(g_lang_label,
                                lv_color_hex(g_cn ? 0xFFFFFF : LIGHT_INK), 0);
    lv_obj_set_style_bg_color(g_lang_btn, g_cn ? lv_color_hex(LIGHT_PRIMARY) : lv_color_white(), 0);
    lv_obj_set_style_bg_opa(g_lang_btn, LV_OPA_COVER, 0);
}

static void anim_y_cb(void * var, int32_t v)
{
    lv_obj_set_y((lv_obj_t *) var, v);
}

static void show_anim_done(lv_anim_t * a)
{
    (void) a;
    g_animating = false;
    if (!g_open && g_root) lv_obj_add_flag(g_root, LV_OBJ_FLAG_HIDDEN);
}

static void animate_to(bool open)
{
    if (!g_root) return;
    lv_anim_delete(g_root, anim_y_cb);
    lv_anim_t a;
    lv_anim_init(&a);
    lv_anim_set_var(&a, g_root);
    lv_anim_set_values(&a, lv_obj_get_y(g_root), open ? IME_Y : SHELF_H);
    lv_anim_set_duration(&a, open ? 180 : 150);
    lv_anim_set_path_cb(&a, lv_anim_path_ease_out);
    lv_anim_set_exec_cb(&a, anim_y_cb);
    lv_anim_set_completed_cb(&a, show_anim_done);
    g_animating = true;
    lv_anim_start(&a);
}

static void apply_keyboard_target(lv_obj_t * ta)
{
    if (g_kb_en) lv_keyboard_set_textarea(g_kb_en, ta);
    if (g_kb_cn) lv_keyboard_set_textarea(g_kb_cn, ta);
}

static void switch_language(bool cn)
{
    g_cn = cn;
    if (g_kb_en) {
        if (cn) lv_obj_add_flag(g_kb_en, LV_OBJ_FLAG_HIDDEN);
        else lv_obj_remove_flag(g_kb_en, LV_OBJ_FLAG_HIDDEN);
    }
    if (g_kb_cn) {
        if (cn) lv_obj_remove_flag(g_kb_cn, LV_OBJ_FLAG_HIDDEN);
        else lv_obj_add_flag(g_kb_cn, LV_OBJ_FLAG_HIDDEN);
    }
    if (!cn && g_cand_panel) lv_obj_add_flag(g_cand_panel, LV_OBJ_FLAG_HIDDEN);
    if (g_target) apply_keyboard_target(g_target);
    update_lang_button();
}

void shelf_ime_show(lv_obj_t * textarea)
{
    if (!g_root) return;
    if (!textarea) textarea = g_target;
    if (!textarea || !lv_obj_is_valid(textarea)) return;
    bool was_open = g_open;
    g_target = textarea;
    apply_keyboard_target(textarea);
    lv_obj_remove_flag(g_root, LV_OBJ_FLAG_HIDDEN);
    lv_obj_move_foreground(g_root);
    g_open = true;
    switch_language(g_cn);
    if (g_animating) {
        animate_to(true);
    } else if (!was_open) {
        lv_obj_set_y(g_root, SHELF_H);
        animate_to(true);
    } else {
        lv_obj_set_y(g_root, IME_Y);
    }
}

void shelf_ime_hide(void)
{
    if (!g_root) return;
    g_open = false;
    if (g_cand_panel) lv_obj_add_flag(g_cand_panel, LV_OBJ_FLAG_HIDDEN);
    if (g_kb_en) lv_keyboard_set_textarea(g_kb_en, NULL);
    if (g_kb_cn) lv_keyboard_set_textarea(g_kb_cn, NULL);
    g_target = NULL;
    if (lv_obj_has_flag(g_root, LV_OBJ_FLAG_HIDDEN)) return;
    animate_to(false);
}

bool shelf_ime_is_open(void)
{
    return g_open;
}

lv_obj_t * shelf_ime_target(void)
{
    return g_target;
}

void shelf_ime_set_dict(lv_pinyin_dict_t * dict)
{
    g_custom_dict = dict;
    if (g_ime && dict) lv_ime_pinyin_set_dict(g_ime, dict);
}

#ifdef HOST_PREVIEW
void shelf_ime_preview_set_cn(bool cn)
{
    switch_language(cn);
}

void shelf_ime_preview_type(const char * letters)
{
    if (!g_kb_cn || !letters) return;
    for (const char * p = letters; *p; p++) {
        for (uint32_t i = 0; i < 48; i++) {
            const char * txt = lv_buttonmatrix_get_button_text(g_kb_cn, i);
            if (!txt || txt[0] != *p || txt[1] != '\0') continue;
            lv_buttonmatrix_set_selected_button(g_kb_cn, i);
            lv_obj_send_event(g_kb_cn, LV_EVENT_VALUE_CHANGED, NULL);
            break;
        }
    }
}
#endif

static void lang_clicked_cb(lv_event_t * e)
{
    (void) e;
    switch_language(!g_cn);
}

static void hide_clicked_cb(lv_event_t * e)
{
    (void) e;
    shelf_ime_hide();
}

static void ta_focus_cb(lv_event_t * e)
{
    lv_obj_t * ta = (lv_obj_t *) lv_event_get_user_data(e);
    shelf_ime_show(ta);
}

static void ta_delete_cb(lv_event_t * e)
{
    lv_obj_t * ta = (lv_obj_t *) lv_event_get_user_data(e);
    if (g_target == ta) {
        if (g_kb_en) lv_keyboard_set_textarea(g_kb_en, NULL);
        if (g_kb_cn) lv_keyboard_set_textarea(g_kb_cn, NULL);
        g_target = NULL;
        shelf_ime_hide();
    }
}

static void kb_done_cb(lv_event_t * e)
{
    lv_event_code_t code = lv_event_get_code(e);
    if (code == LV_EVENT_READY || code == LV_EVENT_CANCEL) {
        lv_obj_t * ta = g_target;
        shelf_ime_hide();
        if (ta && lv_obj_is_valid(ta)) lv_obj_clear_state(ta, LV_STATE_FOCUSED);
    }
}

void shelf_ime_attach(lv_obj_t * textarea)
{
    if (!textarea) return;
    lv_obj_add_event_cb(textarea, ta_focus_cb, LV_EVENT_CLICKED, textarea);
    lv_obj_add_event_cb(textarea, ta_focus_cb, LV_EVENT_FOCUSED, textarea);
    lv_obj_add_event_cb(textarea, ta_delete_cb, LV_EVENT_DELETE, textarea);
}

void shelf_ime_detach(lv_obj_t * textarea)
{
    if (!textarea || !lv_obj_is_valid(textarea)) return;
    lv_obj_remove_event_cb_with_user_data(textarea, ta_focus_cb, textarea);
    lv_obj_remove_event_cb_with_user_data(textarea, ta_delete_cb, textarea);
    if (g_target == textarea) shelf_ime_hide();
}

void shelf_ime_init(void)
{
    if (g_root) return;
    g_root = ime_obj(lv_layer_top(), 0, SHELF_H, IME_W, IME_H);
    lv_obj_add_flag(g_root, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(g_root, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_set_style_bg_color(g_root, lv_color_hex(LIGHT_FIELD), 0);
    lv_obj_set_style_bg_opa(g_root, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(g_root, 26, 0);
    lv_obj_set_style_border_width(g_root, 1, 0);
    lv_obj_set_style_border_color(g_root, lv_color_white(), 0);
    lv_obj_set_style_border_opa(g_root, 28, 0);

    /* Toolbar */
    lv_obj_t * bar = ime_obj(g_root, 0, 0, IME_W, 46);
    lv_obj_clear_flag(bar, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_bg_opa(bar, LV_OPA_TRANSP, 0);

    g_lang_btn = ime_obj(bar, 8, 5, 62, 36);
    lv_obj_add_flag(g_lang_btn, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(g_lang_btn, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_set_style_bg_color(g_lang_btn, lv_color_hex(LIGHT_PRIMARY), 0);
    lv_obj_set_style_bg_opa(g_lang_btn, 230, 0);
    lv_obj_set_style_radius(g_lang_btn, 12, 0);
    lv_obj_add_event_cb(g_lang_btn, lang_clicked_cb, LV_EVENT_SHORT_CLICKED, NULL);
    g_lang_label = lv_label_create(g_lang_btn);
    set_font(g_lang_label, g_font_14 ? g_font_14 : g_font_12);
    lv_label_set_text(g_lang_label, "英");
    lv_obj_set_style_text_color(g_lang_label, lv_color_white(), 0);
    lv_obj_center(g_lang_label);

    g_cand_host = ime_obj(bar, 76, 3, 330, 40);
    lv_obj_clear_flag(g_cand_host, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_bg_color(g_cand_host, lv_color_white(), 0);
    lv_obj_set_style_bg_opa(g_cand_host, 10, 0);
    lv_obj_set_style_radius(g_cand_host, 12, 0);

    g_hide_btn = ime_obj(bar, 412, 5, 60, 36);
    lv_obj_add_flag(g_hide_btn, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(g_hide_btn, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_set_style_bg_color(g_hide_btn, lv_color_white(), 0);
    lv_obj_set_style_bg_opa(g_hide_btn, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(g_hide_btn, 12, 0);
    lv_obj_add_event_cb(g_hide_btn, hide_clicked_cb, LV_EVENT_SHORT_CLICKED, NULL);
    lv_obj_t * hl = lv_label_create(g_hide_btn);
    lv_label_set_text(hl, "收起");
    set_font(hl, g_font_14 ? g_font_14 : g_font_12);
    lv_obj_set_style_text_color(hl, lv_color_hex(LIGHT_INK), 0);
    lv_obj_center(hl);

    /* English keyboard */
    g_kb_en = lv_keyboard_create(g_root);
    style_keyboard(g_kb_en);
    lv_obj_add_event_cb(g_kb_en, kb_done_cb, LV_EVENT_READY, NULL);
    lv_obj_add_event_cb(g_kb_en, kb_done_cb, LV_EVENT_CANCEL, NULL);

    /* Chinese keyboard + LVGL pinyin IME */
    g_kb_cn = lv_keyboard_create(g_root);
    style_keyboard(g_kb_cn);
    lv_obj_add_event_cb(g_kb_cn, kb_done_cb, LV_EVENT_READY, NULL);
    lv_obj_add_event_cb(g_kb_cn, kb_done_cb, LV_EVENT_CANCEL, NULL);
    lv_obj_add_flag(g_kb_cn, LV_OBJ_FLAG_HIDDEN);

    g_ime = lv_ime_pinyin_create(g_root);
    lv_obj_set_style_text_font(g_ime, g_font_18 ? g_font_18 : g_font_14, 0);
    lv_ime_pinyin_set_keyboard(g_ime, g_kb_cn);
    if (g_custom_dict) lv_ime_pinyin_set_dict(g_ime, g_custom_dict);
    g_cand_panel = lv_ime_pinyin_get_cand_panel(g_ime);
    if (g_cand_panel) {
        lv_obj_set_parent(g_cand_panel, g_cand_host);
        lv_obj_set_pos(g_cand_panel, 0, 0);
        lv_obj_set_size(g_cand_panel, 330, 40);
        lv_obj_set_style_pad_all(g_cand_panel, 2, 0);
        lv_obj_set_style_pad_column(g_cand_panel, 2, 0);
        lv_obj_set_style_text_font(g_cand_panel, g_font_18 ? g_font_18 : g_font_14, 0);
        lv_obj_set_style_text_font(g_cand_panel, g_font_18 ? g_font_18 : g_font_14, LV_PART_ITEMS);
        lv_obj_set_style_text_color(g_cand_panel, lv_color_hex(LIGHT_INK), LV_PART_ITEMS);
        lv_obj_set_style_bg_color(g_cand_panel, lv_color_white(), LV_PART_ITEMS);
        lv_obj_set_style_bg_opa(g_cand_panel, LV_OPA_COVER, LV_PART_ITEMS);
        lv_obj_set_style_radius(g_cand_panel, 10, LV_PART_ITEMS);
        lv_obj_set_style_bg_color(g_cand_panel, lv_color_hex(LIGHT_SELECTED), LV_PART_ITEMS | LV_STATE_PRESSED);
        lv_obj_add_flag(g_cand_panel, LV_OBJ_FLAG_HIDDEN);
    }

    g_cn = false;
    update_lang_button();
    lv_obj_add_flag(g_root, LV_OBJ_FLAG_HIDDEN);
    g_open = false;
}
