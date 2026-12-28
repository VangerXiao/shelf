#include "shelf_light.h"
#include "shelf_ime.h"
#include "shelf_icon.h"
#include "widgets/ime/lv_ime_pinyin_private.h"

#include <stdio.h>
#include <string.h>

#define IME_W 480
#define IME_H 396
#define IME_Y (SHELF_H - IME_H)
#define KB_X 8
#define KB_Y 54
#define KB_W (IME_W - 16)
#define KB_H (IME_H - KB_Y - 12)

/* Scalable multi-language registry (Gboard globe-key model). */
enum {
    IME_LANG_EN = 0,
    IME_LANG_ZH_PINYIN,
    IME_LANG_COUNT,
};

enum {
    KB_SUBMODE_LOWER = 0,
    KB_SUBMODE_UPPER,
    KB_SUBMODE_SPEC,
};

typedef struct {
    const char * code;
    const char * space_label;
    bool pinyin;
} ime_lang_t;

static const ime_lang_t g_langs[IME_LANG_COUNT] = {
    { "EN", "English",  false },
    { "中", "中文拼音", true  },
};

#define KEY_SPACE_EN "English"
#define KEY_SPACE_ZH "中文拼音"

/* Authentic Gboard 4-row layouts (per-language so EN and ZH never clobber each other). */
static const char * const g_map_lc_en[] = {
    "q", "w", "e", "r", "t", "y", "u", "i", "o", "p", "\n",
    "a", "s", "d", "f", "g", "h", "j", "k", "l", "\n",
    "ABC", "z", "x", "c", "v", "b", "n", "m", "←", "\n",
    "1#", ",", "EN/中", KEY_SPACE_EN, ".", "✓", ""
};

static const char * const g_map_lc_zh[] = {
    "q", "w", "e", "r", "t", "y", "u", "i", "o", "p", "\n",
    "a", "s", "d", "f", "g", "h", "j", "k", "l", "\n",
    "ABC", "z", "x", "c", "v", "b", "n", "m", "←", "\n",
    "1#", "，", "中/EN", KEY_SPACE_ZH, "。", "✓", ""
};

static const char * const g_map_uc_en[] = {
    "Q", "W", "E", "R", "T", "Y", "U", "I", "O", "P", "\n",
    "A", "S", "D", "F", "G", "H", "J", "K", "L", "\n",
    "abc", "Z", "X", "C", "V", "B", "N", "M", "←", "\n",
    "1#", ",", "EN/中", KEY_SPACE_EN, ".", "✓", ""
};

static const char * const g_map_uc_zh[] = {
    "Q", "W", "E", "R", "T", "Y", "U", "I", "O", "P", "\n",
    "A", "S", "D", "F", "G", "H", "J", "K", "L", "\n",
    "abc", "Z", "X", "C", "V", "B", "N", "M", "←", "\n",
    "1#", "，", "中/EN", KEY_SPACE_ZH, "。", "✓", ""
};

static const char * const g_map_spec_en[] = {
    "1", "2", "3", "4", "5", "6", "7", "8", "9", "0", "\n",
    "@", "#", "$", "_", "&", "-", "+", "(", ")", "/", "\n",
    "*", "\"", "'", ":", ";", "!", "?", "←", "\n",
    "abc", ",", "EN/中", KEY_SPACE_EN, ".", "✓", ""
};

static const char * const g_map_spec_zh[] = {
    "1", "2", "3", "4", "5", "6", "7", "8", "9", "0", "\n",
    "@", "#", "$", "_", "&", "-", "+", "(", ")", "/", "\n",
    "*", "\"", "'", "：", "；", "！", "？", "←", "\n",
    "abc", "，", "中/EN", KEY_SPACE_ZH, "。", "✓", ""
};

static const lv_buttonmatrix_ctrl_t g_ctrl_alpha[] = {
    2, 2, 2, 2, 2, 2, 2, 2, 2, 2,
    2, 2, 2, 2, 2, 2, 2, 2, 2,
    LV_BUTTONMATRIX_CTRL_CHECKED | 3, 2, 2, 2, 2, 2, 2, 2, LV_BUTTONMATRIX_CTRL_CHECKED | 3,
    LV_BUTTONMATRIX_CTRL_CHECKED | 3, 2, LV_BUTTONMATRIX_CTRL_CHECKED | 3, 7, 2, LV_BUTTONMATRIX_CTRL_CHECKED | 3,
};

static const lv_buttonmatrix_ctrl_t g_ctrl_spec[] = {
    2, 2, 2, 2, 2, 2, 2, 2, 2, 2,
    2, 2, 2, 2, 2, 2, 2, 2, 2, 2,
    2, 2, 2, 2, 2, 2, 2, LV_BUTTONMATRIX_CTRL_CHECKED | 3,
    LV_BUTTONMATRIX_CTRL_CHECKED | 3, 2, LV_BUTTONMATRIX_CTRL_CHECKED | 3, 7, 2, LV_BUTTONMATRIX_CTRL_CHECKED | 3,
};

static lv_obj_t * g_root;
static lv_obj_t * g_kb_en;
static lv_obj_t * g_kb_cn;
static lv_obj_t * g_ime;
static lv_obj_t * g_cand_host;
static lv_obj_t * g_cand_panel;
static lv_obj_t * g_hide_btn;
static lv_obj_t * g_target;
static lv_timer_t * g_outside_timer;
static bool g_prev_pressed;
static int g_lang = IME_LANG_EN;
static int g_en_submode = KB_SUBMODE_LOWER;
static int g_cn_submode = KB_SUBMODE_LOWER;
static bool g_open;
static bool g_animating;
static lv_pinyin_dict_t * g_custom_dict;

static void switch_language(int lang);

static lv_obj_t * ime_obj(lv_obj_t * parent, int x, int y, int w, int h)
{
    lv_obj_t * o = lv_obj_create(parent);
    lv_obj_remove_style_all(o);
    lv_obj_set_pos(o, x, y);
    lv_obj_set_size(o, w, h);
    lv_obj_clear_flag(o, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICK_FOCUSABLE);
    return o;
}

static void apply_kb_submode(lv_obj_t * kb, bool is_cn, int submode)
{
    if (!kb) return;
    if (is_cn) g_cn_submode = submode;
    else g_en_submode = submode;

    const char * const * map = NULL;
    const lv_buttonmatrix_ctrl_t * ctrl = g_ctrl_alpha;
    if (submode == KB_SUBMODE_UPPER) {
        map = is_cn ? g_map_uc_zh : g_map_uc_en;
    } else if (submode == KB_SUBMODE_SPEC) {
        map = is_cn ? g_map_spec_zh : g_map_spec_en;
        ctrl = g_ctrl_spec;
    } else {
        map = is_cn ? g_map_lc_zh : g_map_lc_en;
    }
    lv_buttonmatrix_set_map(kb, (const char * const *) map);
    lv_buttonmatrix_set_ctrl_map(kb, ctrl);
}

/* Completely reset LVGL pinyin IME internal composition buffer and hide candidate strip. */
static void ime_pinyin_reset(void)
{
    if (!g_ime) return;
    lv_ime_pinyin_t * py = (lv_ime_pinyin_t *) g_ime;
    py->ta_count = 0;
    py->cand_num = 0;
    py->py_page = 0;
    py->cand_str = NULL;
    memset(py->input_char, 0, sizeof(py->input_char));
    if (g_cand_panel) {
        for (uint32_t i = 0; i < LV_IME_PINYIN_CAND_TEXT_NUM; i++) {
            char * slot = (char *) lv_buttonmatrix_get_button_text(g_cand_panel, 1 + i);
            if (slot) {
                slot[0] = ' ';
                slot[1] = '\0';
            }
        }
        lv_obj_add_flag(g_cand_panel, LV_OBJ_FLAG_HIDDEN);
        lv_obj_invalidate(g_cand_panel);
    }
}

/* Re-search pinyin dictionary for current py->input_char (used after backspace). */
static void ime_pinyin_recompute(void)
{
    if (!g_ime || !g_cand_panel) return;
    lv_ime_pinyin_t * py = (lv_ime_pinyin_t *) g_ime;
    const char * s = py->input_char;
    if (!s[0] || s[0] < 'a' || s[0] > 'z' || s[0] == 'i' || s[0] == 'u' || s[0] == 'v') {
        py->cand_str = NULL;
        py->cand_num = 0;
        lv_obj_add_flag(g_cand_panel, LV_OBJ_FLAG_HIDDEN);
        return;
    }
    uint8_t off = (uint8_t) (s[0] - 'a');
    size_t len = strlen(s);
    const lv_pinyin_dict_t * entry = &py->dict[py->py_pos[off]];
    uint16_t count = py->py_num[off];
    const char * found = NULL;
    uint16_t found_num = 0;
    while (count--) {
        if (entry->py && strncmp(entry->py, s, len) == 0) {
            found = entry->py_mb;
            found_num = (uint16_t) (strlen(entry->py_mb) / 3);
            break;
        }
        entry++;
    }
    py->cand_str = (char *) found;
    py->cand_num = found_num;
    py->py_page = 0;
    for (uint32_t i = 0; i < LV_IME_PINYIN_CAND_TEXT_NUM; i++) {
        char * slot = (char *) lv_buttonmatrix_get_button_text(g_cand_panel, 1 + i);
        if (!slot) continue;
        if (found && i < found_num) {
            slot[0] = found[i * 3 + 0];
            slot[1] = found[i * 3 + 1];
            slot[2] = found[i * 3 + 2];
            slot[3] = '\0';
        } else {
            slot[0] = ' ';
            slot[1] = '\0';
        }
    }
    if (found && found_num > 0) {
        lv_obj_remove_flag(g_cand_panel, LV_OBJ_FLAG_HIDDEN);
        lv_obj_invalidate(g_cand_panel);
    } else {
        lv_obj_add_flag(g_cand_panel, LV_OBJ_FLAG_HIDDEN);
    }
}

static void kb_custom_value_cb(lv_event_t * e)
{
    lv_obj_t * kb = lv_event_get_target(e);
    bool is_cn = (kb == g_kb_cn);
    uint32_t btn_id = lv_buttonmatrix_get_selected_button(kb);
    if (btn_id == LV_BUTTONMATRIX_BUTTON_NONE) return;
    const char * txt = lv_buttonmatrix_get_button_text(kb, btn_id);
    if (!txt) return;

    /* Per-keyboard mode switching (never uses LVGL's shared static kb_map[]). */
    if (strcmp(txt, "ABC") == 0) {
        lv_event_stop_processing(e);
        if (is_cn) ime_pinyin_reset();
        apply_kb_submode(kb, is_cn, KB_SUBMODE_UPPER);
        return;
    }
    if (strcmp(txt, "abc") == 0) {
        lv_event_stop_processing(e);
        if (is_cn) ime_pinyin_reset();
        apply_kb_submode(kb, is_cn, KB_SUBMODE_LOWER);
        return;
    }
    if (strcmp(txt, "1#") == 0) {
        lv_event_stop_processing(e);
        if (is_cn) ime_pinyin_reset();
        apply_kb_submode(kb, is_cn, KB_SUBMODE_SPEC);
        return;
    }

    if (strcmp(txt, "EN/中") == 0 || strcmp(txt, "中/EN") == 0) {
        lv_event_stop_processing(e);
        ime_pinyin_reset();
        switch_language((g_lang + 1) % IME_LANG_COUNT);
        return;
    }

    if (strcmp(txt, KEY_SPACE_EN) == 0 || strcmp(txt, KEY_SPACE_ZH) == 0) {
        lv_event_stop_processing(e);
        if (is_cn && g_ime && g_cand_panel &&
            !lv_obj_has_flag(g_cand_panel, LV_OBJ_FLAG_HIDDEN)) {
            lv_ime_pinyin_t * py = (lv_ime_pinyin_t *) g_ime;
            if (py->ta_count > 0 && py->cand_num > 0) {
                /* Space commits the first Chinese candidate, matching Gboard. */
                lv_buttonmatrix_set_selected_button(g_cand_panel, 1);
                lv_obj_send_event(g_cand_panel, LV_EVENT_VALUE_CHANGED, NULL);
                return;
            }
        }
        if (is_cn) ime_pinyin_reset();
        if (g_target && lv_obj_is_valid(g_target))
            lv_textarea_add_char(g_target, ' ');
        return;
    }

    if (strcmp(txt, "←") == 0) {
        lv_event_stop_processing(e);
        if (g_target && lv_obj_is_valid(g_target))
            lv_textarea_delete_char(g_target);
        if (is_cn && g_ime) {
            lv_ime_pinyin_t * py = (lv_ime_pinyin_t *) g_ime;
            if (py->ta_count > 0) {
                size_t len = strlen(py->input_char);
                if (len > 0) py->input_char[len - 1] = '\0';
                py->ta_count--;
                if (py->ta_count == 0 || py->input_char[0] == '\0')
                    ime_pinyin_reset();
                else
                    ime_pinyin_recompute();
            }
        }
        return;
    }

    if (strcmp(txt, "✓") == 0) {
        lv_event_stop_processing(e);
        ime_pinyin_reset();
        lv_obj_t * ta = g_target;
        shelf_ime_hide();
        if (ta && lv_obj_is_valid(ta)) {
            lv_obj_send_event(ta, LV_EVENT_READY, NULL);
            lv_obj_clear_state(ta, LV_STATE_FOCUSED);
        }
        return;
    }

    /* Non-letter keys in Chinese mode (punctuation, digits, uppercase) reset pending pinyin. */
    if (is_cn && !(txt[0] >= 'a' && txt[0] <= 'z' && txt[1] == '\0')) {
        ime_pinyin_reset();
    } else if (is_cn && g_ime) {
        /* Guard against overflowing lv_ime_pinyin's 16-byte input_char buffer. */
        lv_ime_pinyin_t * py = (lv_ime_pinyin_t *) g_ime;
        if (strlen(py->input_char) >= sizeof(py->input_char) - 2) {
            ime_pinyin_reset();
        }
    }
}

static void style_keyboard(lv_obj_t * kb, bool is_cn)
{
    if (!kb) return;
    lv_obj_remove_style_all(kb);
    lv_obj_set_align(kb, LV_ALIGN_TOP_LEFT);
    lv_obj_set_pos(kb, KB_X, KB_Y);
    lv_obj_set_size(kb, KB_W, KB_H);
    lv_obj_clear_flag(kb, LV_OBJ_FLAG_GESTURE_BUBBLE | LV_OBJ_FLAG_CLICK_FOCUSABLE);
    lv_obj_set_style_bg_opa(kb, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(kb, 0, 0);
    lv_obj_set_style_pad_all(kb, 0, 0);
    lv_obj_set_style_pad_row(kb, 9, 0);
    lv_obj_set_style_pad_column(kb, 5, 0);
    lv_obj_set_style_text_font(kb, g_font_18 ? g_font_18 : &lv_font_montserrat_14, LV_PART_ITEMS);
    lv_obj_set_style_bg_color(kb, lv_color_hex(0xFAF9FC), LV_PART_ITEMS);
    lv_obj_set_style_bg_opa(kb, LV_OPA_COVER, LV_PART_ITEMS);
    lv_obj_set_style_text_color(kb, lv_color_hex(LIGHT_INK), LV_PART_ITEMS);
    lv_obj_set_style_radius(kb, 14, LV_PART_ITEMS);
    lv_obj_set_style_border_width(kb, 0, LV_PART_ITEMS);
    lv_obj_set_style_shadow_width(kb, 4, LV_PART_ITEMS);
    lv_obj_set_style_shadow_color(kb, lv_color_hex(0x2A2142), LV_PART_ITEMS);
    lv_obj_set_style_shadow_opa(kb, 26, LV_PART_ITEMS);
    lv_obj_set_style_shadow_ofs_y(kb, 2, LV_PART_ITEMS);
    lv_obj_set_style_bg_color(kb, lv_color_hex(0xDDD4EE), LV_PART_ITEMS | LV_STATE_CHECKED);
    lv_obj_set_style_text_color(kb, lv_color_hex(LIGHT_PRIMARY), LV_PART_ITEMS | LV_STATE_CHECKED);
    lv_obj_set_style_bg_color(kb, lv_color_hex(LIGHT_SELECTED), LV_PART_ITEMS | LV_STATE_PRESSED);
    lv_keyboard_set_popovers(kb, false);

    apply_kb_submode(kb, is_cn, KB_SUBMODE_LOWER);

    /* Run our custom dispatcher BEFORE LVGL's default handler (and before lv_ime_pinyin_kb_event). */
    lv_obj_remove_event_cb(kb, lv_keyboard_def_event_cb);
    lv_obj_add_event_cb(kb, kb_custom_value_cb, LV_EVENT_VALUE_CHANGED, NULL);
    lv_obj_add_event_cb(kb, lv_keyboard_def_event_cb, LV_EVENT_VALUE_CHANGED, NULL);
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
    bool cn = g_langs[g_lang].pinyin;
    lv_obj_t * inactive = cn ? g_kb_en : g_kb_cn;
    lv_obj_t * active = cn ? g_kb_cn : g_kb_en;
    /* Detach inactive first so attaching active restores LV_STATE_FOCUSED cleanly. */
    if (inactive) lv_keyboard_set_textarea(inactive, NULL);
    if (active) lv_keyboard_set_textarea(active, ta);
}

static void switch_language(int lang)
{
    if (lang < 0 || lang >= IME_LANG_COUNT) lang = IME_LANG_EN;
    g_lang = lang;
    bool cn = g_langs[g_lang].pinyin;
    ime_pinyin_reset();
    if (g_kb_en) {
        if (cn) lv_obj_add_flag(g_kb_en, LV_OBJ_FLAG_HIDDEN);
        else {
            apply_kb_submode(g_kb_en, false, KB_SUBMODE_LOWER);
            lv_obj_remove_flag(g_kb_en, LV_OBJ_FLAG_HIDDEN);
        }
    }
    if (g_kb_cn) {
        if (cn) {
            apply_kb_submode(g_kb_cn, true, KB_SUBMODE_LOWER);
            lv_obj_remove_flag(g_kb_cn, LV_OBJ_FLAG_HIDDEN);
        } else {
            lv_obj_add_flag(g_kb_cn, LV_OBJ_FLAG_HIDDEN);
        }
    }
    if (g_target) apply_keyboard_target(g_target);
}

/* Auto-dismiss keyboard whenever user taps any blank area outside keyboard & textarea. */
static void outside_tap_timer_cb(lv_timer_t * t)
{
    (void) t;
    if (!g_open || !g_root) {
        g_prev_pressed = false;
        return;
    }
    if (g_target && !lv_obj_is_valid(g_target)) {
        g_target = NULL;
        shelf_ime_hide();
        return;
    }
    lv_indev_t * indev = lv_indev_get_next(NULL);
    bool any_pressed = false;
    while (indev) {
        if (lv_indev_get_type(indev) == LV_INDEV_TYPE_POINTER &&
            lv_indev_get_state(indev) == LV_INDEV_STATE_PRESSED) {
            any_pressed = true;
            if (!g_prev_pressed) {
                lv_point_t p;
                lv_indev_get_point(indev, &p);
                lv_area_t ka, ta;
                lv_obj_get_coords(g_root, &ka);
                bool in_kb = (p.x >= ka.x1 && p.x <= ka.x2 && p.y >= ka.y1 && p.y <= ka.y2);
                bool in_ta = false;
                if (g_target && lv_obj_is_valid(g_target) &&
                    !lv_obj_has_flag(g_target, LV_OBJ_FLAG_HIDDEN)) {
                    lv_obj_get_coords(g_target, &ta);
                    in_ta = (p.x >= ta.x1 - 12 && p.x <= ta.x2 + 12 &&
                             p.y >= ta.y1 - 12 && p.y <= ta.y2 + 12);
                }
                if (!in_kb && !in_ta) {
                    lv_obj_t * old_ta = g_target;
                    shelf_ime_hide();
                    if (old_ta && lv_obj_is_valid(old_ta))
                        lv_obj_clear_state(old_ta, LV_STATE_FOCUSED);
                }
            }
            break;
        }
        indev = lv_indev_get_next(indev);
    }
    g_prev_pressed = any_pressed;
}

void shelf_ime_show(lv_obj_t * textarea)
{
    if (!g_root) return;
    if (!textarea) textarea = g_target;
    if (!textarea || !lv_obj_is_valid(textarea)) return;
    bool was_open = g_open;
    g_target = textarea;
    g_prev_pressed = true; /* Prevent the opening tap itself from dismissing */
    lv_obj_remove_flag(g_root, LV_OBJ_FLAG_HIDDEN);
    lv_obj_move_foreground(g_root);
    g_open = true;
    switch_language(g_lang);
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
    ime_pinyin_reset();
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
    switch_language(cn ? IME_LANG_ZH_PINYIN : IME_LANG_EN);
}

void shelf_ime_preview_type(const char * letters)
{
    lv_obj_t * kb = g_langs[g_lang].pinyin ? g_kb_cn : g_kb_en;
    if (!kb || !letters) return;
    for (const char * p = letters; *p; p++) {
        for (uint32_t i = 0; i < 48; i++) {
            const char * txt = lv_buttonmatrix_get_button_text(kb, i);
            if (!txt || txt[0] != *p || txt[1] != '\0') continue;
            lv_buttonmatrix_set_selected_button(kb, i);
            lv_obj_send_event(kb, LV_EVENT_VALUE_CHANGED, NULL);
            break;
        }
    }
}

void shelf_ime_preview_press_key(const char * label)
{
    lv_obj_t * kb = g_langs[g_lang].pinyin ? g_kb_cn : g_kb_en;
    if (!kb || !label) return;
    for (uint32_t i = 0; i < 48; i++) {
        const char * txt = lv_buttonmatrix_get_button_text(kb, i);
        if (!txt || strcmp(txt, label) != 0) continue;
        lv_buttonmatrix_set_selected_button(kb, i);
        lv_obj_send_event(kb, LV_EVENT_VALUE_CHANGED, NULL);
        break;
    }
}
#endif

static void hide_clicked_cb(lv_event_t * e)
{
    (void) e;
    lv_obj_t * ta = g_target;
    shelf_ime_hide();
    if (ta && lv_obj_is_valid(ta)) lv_obj_clear_state(ta, LV_STATE_FOCUSED);
}

static void ta_focus_cb(lv_event_t * e)
{
    lv_obj_t * ta = (lv_obj_t *) lv_event_get_user_data(e);
    shelf_ime_show(ta);
}

static void ta_defocus_cb(lv_event_t * e)
{
    lv_obj_t * ta = (lv_obj_t *) lv_event_get_user_data(e);
    if (g_target == ta) shelf_ime_hide();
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
    lv_obj_add_event_cb(textarea, ta_defocus_cb, LV_EVENT_DEFOCUSED, textarea);
    lv_obj_add_event_cb(textarea, ta_delete_cb, LV_EVENT_DELETE, textarea);
}

void shelf_ime_detach(lv_obj_t * textarea)
{
    if (!textarea || !lv_obj_is_valid(textarea)) return;
    lv_obj_remove_event_cb_with_user_data(textarea, ta_focus_cb, textarea);
    lv_obj_remove_event_cb_with_user_data(textarea, ta_defocus_cb, textarea);
    lv_obj_remove_event_cb_with_user_data(textarea, ta_delete_cb, textarea);
    if (g_target == textarea) shelf_ime_hide();
}

void shelf_ime_init(void)
{
    if (g_root) return;
    g_root = ime_obj(lv_layer_top(), 0, SHELF_H, IME_W, IME_H);
    lv_obj_add_flag(g_root, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(g_root, LV_OBJ_FLAG_GESTURE_BUBBLE | LV_OBJ_FLAG_CLICK_FOCUSABLE);
    lv_obj_set_style_bg_color(g_root, lv_color_hex(0xECE7F4), 0);
    lv_obj_set_style_bg_opa(g_root, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(g_root, 28, 0);
    lv_obj_set_style_border_width(g_root, 1, 0);
    lv_obj_set_style_border_color(g_root, lv_color_hex(0xDCD5E8), 0);
    lv_obj_set_style_border_opa(g_root, LV_OPA_COVER, 0);
    lv_obj_set_style_shadow_width(g_root, 24, 0);
    lv_obj_set_style_shadow_color(g_root, lv_color_hex(0x1E1633), 0);
    lv_obj_set_style_shadow_opa(g_root, 48, 0);
    lv_obj_set_style_shadow_ofs_y(g_root, -4, 0);

    lv_obj_t * grab = ime_obj(g_root, (IME_W - 38) / 2, 6, 38, 4);
    lv_obj_clear_flag(grab, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_bg_color(grab, lv_color_hex(0xBDB6CA), 0);
    lv_obj_set_style_bg_opa(grab, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(grab, 2, 0);

    /* Clean top toolbar: Pinyin candidate strip only (no hint text) + collapse button. */
    lv_obj_t * bar = ime_obj(g_root, 0, 12, IME_W, 38);
    lv_obj_clear_flag(bar, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_bg_opa(bar, LV_OPA_TRANSP, 0);

    g_cand_host = ime_obj(bar, 10, 2, 404, 34);
    lv_obj_clear_flag(g_cand_host, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_bg_opa(g_cand_host, LV_OPA_TRANSP, 0);

    g_hide_btn = ime_obj(bar, 422, 2, 48, 34);
    lv_obj_add_flag(g_hide_btn, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(g_hide_btn, LV_OBJ_FLAG_GESTURE_BUBBLE | LV_OBJ_FLAG_CLICK_FOCUSABLE);
    lv_obj_set_ext_click_area(g_hide_btn, 10);
    lv_obj_set_style_bg_color(g_hide_btn, lv_color_hex(0xDDD4EE), 0);
    lv_obj_set_style_bg_opa(g_hide_btn, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(g_hide_btn, 17, 0);
    lv_obj_add_event_cb(g_hide_btn, hide_clicked_cb, LV_EVENT_SHORT_CLICKED, NULL);
    lv_obj_t * hic = shelf_icon_create(g_hide_btn, "expand_more", 12, 5, 24);
    lv_obj_set_style_image_recolor(hic, lv_color_hex(LIGHT_PRIMARY), 0);
    lv_obj_set_style_image_recolor_opa(hic, LV_OPA_COVER, 0);

    /* English keyboard (Gboard layout) */
    g_kb_en = lv_keyboard_create(g_root);
    style_keyboard(g_kb_en, false);
    lv_obj_add_event_cb(g_kb_en, kb_done_cb, LV_EVENT_READY, NULL);
    lv_obj_add_event_cb(g_kb_en, kb_done_cb, LV_EVENT_CANCEL, NULL);

    /* Chinese Pinyin keyboard (Gboard layout) */
    g_kb_cn = lv_keyboard_create(g_root);
    style_keyboard(g_kb_cn, true);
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
        lv_obj_set_size(g_cand_panel, 404, 34);
        lv_obj_clear_flag(g_cand_panel, LV_OBJ_FLAG_CLICK_FOCUSABLE);
        lv_obj_set_style_pad_all(g_cand_panel, 2, 0);
        lv_obj_set_style_pad_column(g_cand_panel, 3, 0);
        lv_obj_set_style_text_font(g_cand_panel, g_font_18 ? g_font_18 : g_font_14, 0);
        lv_obj_set_style_text_font(g_cand_panel, g_font_18 ? g_font_18 : g_font_14, LV_PART_ITEMS);
        lv_obj_set_style_text_color(g_cand_panel, lv_color_hex(LIGHT_INK), LV_PART_ITEMS);
        lv_obj_set_style_bg_color(g_cand_panel, lv_color_white(), LV_PART_ITEMS);
        lv_obj_set_style_bg_opa(g_cand_panel, LV_OPA_COVER, LV_PART_ITEMS);
        lv_obj_set_style_radius(g_cand_panel, 10, LV_PART_ITEMS);
        lv_obj_set_style_border_width(g_cand_panel, 0, LV_PART_ITEMS);
        lv_obj_set_style_bg_color(g_cand_panel, lv_color_hex(LIGHT_SELECTED), LV_PART_ITEMS | LV_STATE_PRESSED);
        lv_obj_add_flag(g_cand_panel, LV_OBJ_FLAG_HIDDEN);
    }

    g_outside_timer = lv_timer_create(outside_tap_timer_cb, 40, NULL);
    switch_language(IME_LANG_EN);
    lv_obj_add_flag(g_root, LV_OBJ_FLAG_HIDDEN);
}
