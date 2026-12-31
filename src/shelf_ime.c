#include "shelf_light.h"
#include "shelf_ime.h"
#include "shelf_icon.h"
#include "shelf_ui_config.h"
#include "widgets/ime/lv_ime_pinyin_private.h"

#include <stdio.h>
#include <string.h>

#include "shelf_pinyin_dict.inc"

#define IME_W 480
#define IME_H 396
#define IME_Y (SHELF_H - IME_H)
#define KB_X 8
#define KB_Y 54
#define KB_W (IME_W - 16)
#define KB_H (IME_H - KB_Y - 12)

enum {
    KB_SUBMODE_LOWER = 0,
    KB_SUBMODE_UPPER,
    KB_SUBMODE_SPEC,
    KB_SUBMODE_ACCENT,
};

static const shelf_ime_info_t g_ime_infos[SHELF_IME_COUNT] = {
    { SHELF_IME_EN, "en", "EN", "English",   "QWERTY" },
    { SHELF_IME_ZH, "zh", "中", "中文拼音",  "拼音 (3938 字)" },
    { SHELF_IME_FR, "fr", "FR", "Français",  "AZERTY" },
    { SHELF_IME_DE, "de", "DE", "Deutsch",   "QWERTZ" },
    { SHELF_IME_RU, "ru", "RU", "Русский",   "ЙЦУКЕН" },
};

/* ---------------- English (QWERTY) ---------------- */
static const char * const g_map_lc_en[] = {
    "q", "w", "e", "r", "t", "y", "u", "i", "o", "p", "\n",
    "a", "s", "d", "f", "g", "h", "j", "k", "l", "\n",
    "ABC", "z", "x", "c", "v", "b", "n", "m", "←", "\n",
    "1#", ",", "EN", "English", ".", "✓", ""
};
static const char * const g_map_uc_en[] = {
    "Q", "W", "E", "R", "T", "Y", "U", "I", "O", "P", "\n",
    "A", "S", "D", "F", "G", "H", "J", "K", "L", "\n",
    "abc", "Z", "X", "C", "V", "B", "N", "M", "←", "\n",
    "1#", ",", "EN", "English", ".", "✓", ""
};
static const char * const g_map_spec_en[] = {
    "1", "2", "3", "4", "5", "6", "7", "8", "9", "0", "\n",
    "@", "#", "$", "_", "&", "-", "+", "(", ")", "/", "\n",
    "*", "\"", "'", ":", ";", "!", "?", "←", "\n",
    "abc", ",", "EN", "English", ".", "✓", ""
};

/* ---------------- Chinese Pinyin ---------------- */
static const char * const g_map_lc_zh[] = {
    "q", "w", "e", "r", "t", "y", "u", "i", "o", "p", "\n",
    "a", "s", "d", "f", "g", "h", "j", "k", "l", "\n",
    "ABC", "z", "x", "c", "v", "b", "n", "m", "←", "\n",
    "1#", "，", "中", "中文拼音", "。", "✓", ""
};
static const char * const g_map_uc_zh[] = {
    "Q", "W", "E", "R", "T", "Y", "U", "I", "O", "P", "\n",
    "A", "S", "D", "F", "G", "H", "J", "K", "L", "\n",
    "abc", "Z", "X", "C", "V", "B", "N", "M", "←", "\n",
    "1#", "，", "中", "中文拼音", "。", "✓", ""
};
static const char * const g_map_spec_zh[] = {
    "1", "2", "3", "4", "5", "6", "7", "8", "9", "0", "\n",
    "@", "#", "$", "_", "&", "-", "+", "(", ")", "/", "\n",
    "*", "\"", "'", "：", "；", "！", "？", "←", "\n",
    "abc", "，", "中", "中文拼音", "。", "✓", ""
};

/* ---------------- French (AZERTY + diacritics layer) ---------------- */
static const char * const g_map_lc_fr[] = {
    "a", "z", "e", "r", "t", "y", "u", "i", "o", "p", "\n",
    "q", "s", "d", "f", "g", "h", "j", "k", "l", "m", "\n",
    "ABC", "w", "x", "c", "v", "b", "n", "é", "è", "←", "\n",
    "1#", "éàç", "FR", "Français", ".", "✓", ""
};
static const char * const g_map_uc_fr[] = {
    "A", "Z", "E", "R", "T", "Y", "U", "I", "O", "P", "\n",
    "Q", "S", "D", "F", "G", "H", "J", "K", "L", "M", "\n",
    "abc", "W", "X", "C", "V", "B", "N", "É", "È", "←", "\n",
    "1#", "éàç", "FR", "Français", ".", "✓", ""
};
static const char * const g_map_acc_fr[] = {
    "é", "è", "ê", "ë", "à", "â", "ä", "ç", "ù", "û", "\n",
    "î", "ï", "ô", "ö", "ÿ", "œ", "æ", "É", "È", "Ê", "\n",
    "abc", "À", "Â", "Ç", "Ù", "Ô", "Î", "Œ", "←", "\n",
    "1#", ",", "FR", "Français", "'", "✓", ""
};
static const char * const g_map_spec_fr[] = {
    "1", "2", "3", "4", "5", "6", "7", "8", "9", "0", "\n",
    "@", "#", "€", "_", "&", "-", "+", "(", ")", "/", "\n",
    "*", "«", "»", ":", ";", "!", "?", "←", "\n",
    "abc", ",", "FR", "Français", ".", "✓", ""
};

/* ---------------- German (QWERTZ + ä ö ü ß) ---------------- */
static const char * const g_map_lc_de[] = {
    "q", "w", "e", "r", "t", "z", "u", "i", "o", "p", "ü", "\n",
    "a", "s", "d", "f", "g", "h", "j", "k", "l", "ö", "ä", "\n",
    "ABC", "y", "x", "c", "v", "b", "n", "m", "ß", "←", "\n",
    "1#", ",", "DE", "Deutsch", ".", "✓", ""
};
static const char * const g_map_uc_de[] = {
    "Q", "W", "E", "R", "T", "Z", "U", "I", "O", "P", "Ü", "\n",
    "A", "S", "D", "F", "G", "H", "J", "K", "L", "Ö", "Ä", "\n",
    "abc", "Y", "X", "C", "V", "B", "N", "M", "ß", "←", "\n",
    "1#", ",", "DE", "Deutsch", ".", "✓", ""
};
static const char * const g_map_spec_de[] = {
    "1", "2", "3", "4", "5", "6", "7", "8", "9", "0", "\n",
    "@", "#", "€", "_", "&", "-", "+", "(", ")", "/", "\n",
    "*", "\"", "'", ":", ";", "!", "?", "←", "\n",
    "abc", ",", "DE", "Deutsch", ".", "✓", ""
};

/* ---------------- Russian (ЙЦУКЕН Cyrillic) ---------------- */
static const char * const g_map_lc_ru[] = {
    "й", "ц", "у", "к", "е", "н", "г", "ш", "щ", "з", "х", "ъ", "\n",
    "ф", "ы", "в", "а", "п", "р", "о", "л", "д", "ж", "э", "\n",
    "АБВ", "я", "ч", "с", "м", "и", "т", "ь", "б", "ю", "←", "\n",
    "1#", "ё", "RU", "Русский", ".", "✓", ""
};
static const char * const g_map_uc_ru[] = {
    "Й", "Ц", "У", "К", "Е", "Н", "Г", "Ш", "Щ", "З", "Х", "Ъ", "\n",
    "Ф", "Ы", "В", "А", "П", "Р", "О", "Л", "Д", "Ж", "Э", "\n",
    "абв", "Я", "Ч", "С", "М", "И", "Т", "Ь", "Б", "Ю", "←", "\n",
    "1#", "Ё", "RU", "Русский", ".", "✓", ""
};
static const char * const g_map_spec_ru[] = {
    "1", "2", "3", "4", "5", "6", "7", "8", "9", "0", "\n",
    "@", "#", "₽", "_", "&", "-", "+", "(", ")", "/", "\n",
    "*", "«", "»", ":", ";", "!", "?", "←", "\n",
    "абв", ",", "RU", "Русский", ".", "✓", ""
};

/* Button width/check control maps (exact button counts verified per layout) */
static const lv_buttonmatrix_ctrl_t g_ctrl_alpha[34] = {
    2, 2, 2, 2, 2, 2, 2, 2, 2, 2,
    2, 2, 2, 2, 2, 2, 2, 2, 2,
    LV_BUTTONMATRIX_CTRL_CHECKED | 3, 2, 2, 2, 2, 2, 2, 2, LV_BUTTONMATRIX_CTRL_CHECKED | 3,
    LV_BUTTONMATRIX_CTRL_CHECKED | 3, 2, LV_BUTTONMATRIX_CTRL_CHECKED | 3, 7, 2, LV_BUTTONMATRIX_CTRL_CHECKED | 3,
};

static const lv_buttonmatrix_ctrl_t g_ctrl_spec[34] = {
    2, 2, 2, 2, 2, 2, 2, 2, 2, 2,
    2, 2, 2, 2, 2, 2, 2, 2, 2, 2,
    2, 2, 2, 2, 2, 2, 2, LV_BUTTONMATRIX_CTRL_CHECKED | 3,
    LV_BUTTONMATRIX_CTRL_CHECKED | 3, 2, LV_BUTTONMATRIX_CTRL_CHECKED | 3, 7, 2, LV_BUTTONMATRIX_CTRL_CHECKED | 3,
};

static const lv_buttonmatrix_ctrl_t g_ctrl_fr[36] = {
    2, 2, 2, 2, 2, 2, 2, 2, 2, 2,
    2, 2, 2, 2, 2, 2, 2, 2, 2, 2,
    LV_BUTTONMATRIX_CTRL_CHECKED | 3, 2, 2, 2, 2, 2, 2, 2, 2, LV_BUTTONMATRIX_CTRL_CHECKED | 3,
    LV_BUTTONMATRIX_CTRL_CHECKED | 3, LV_BUTTONMATRIX_CTRL_CHECKED | 3, LV_BUTTONMATRIX_CTRL_CHECKED | 3, 6, 2, LV_BUTTONMATRIX_CTRL_CHECKED | 3,
};

static const lv_buttonmatrix_ctrl_t g_ctrl_fr_acc[35] = {
    2, 2, 2, 2, 2, 2, 2, 2, 2, 2,
    2, 2, 2, 2, 2, 2, 2, 2, 2, 2,
    LV_BUTTONMATRIX_CTRL_CHECKED | 3, 2, 2, 2, 2, 2, 2, 2, LV_BUTTONMATRIX_CTRL_CHECKED | 3,
    LV_BUTTONMATRIX_CTRL_CHECKED | 3, 2, LV_BUTTONMATRIX_CTRL_CHECKED | 3, 7, 2, LV_BUTTONMATRIX_CTRL_CHECKED | 3,
};

static const lv_buttonmatrix_ctrl_t g_ctrl_de[38] = {
    2, 2, 2, 2, 2, 2, 2, 2, 2, 2, 2,
    2, 2, 2, 2, 2, 2, 2, 2, 2, 2, 2,
    LV_BUTTONMATRIX_CTRL_CHECKED | 3, 2, 2, 2, 2, 2, 2, 2, 2, LV_BUTTONMATRIX_CTRL_CHECKED | 3,
    LV_BUTTONMATRIX_CTRL_CHECKED | 3, 2, LV_BUTTONMATRIX_CTRL_CHECKED | 3, 7, 2, LV_BUTTONMATRIX_CTRL_CHECKED | 3,
};

static const lv_buttonmatrix_ctrl_t g_ctrl_ru[40] = {
    2, 2, 2, 2, 2, 2, 2, 2, 2, 2, 2, 2,
    2, 2, 2, 2, 2, 2, 2, 2, 2, 2, 2,
    LV_BUTTONMATRIX_CTRL_CHECKED | 3, 2, 2, 2, 2, 2, 2, 2, 2, 2, LV_BUTTONMATRIX_CTRL_CHECKED | 3,
    LV_BUTTONMATRIX_CTRL_CHECKED | 3, 2, LV_BUTTONMATRIX_CTRL_CHECKED | 3, 7, 2, LV_BUTTONMATRIX_CTRL_CHECKED | 3,
};

static lv_obj_t * g_root;
static lv_obj_t * g_grab;
static lv_obj_t * g_kb_direct; /* EN / FR / DE / RU direct layouts */
static lv_obj_t * g_kb_cn;     /* Chinese Pinyin (wired to lv_ime_pinyin) */
static lv_obj_t * g_ime;
static lv_obj_t * g_cand_host;
static lv_obj_t * g_cand_panel;
static lv_obj_t * g_hide_btn;
static lv_obj_t * g_hide_icon;
static lv_obj_t * g_target;
static lv_timer_t * g_outside_timer;
static bool g_prev_pressed;
static int g_lang = SHELF_IME_EN;
static int g_submode = KB_SUBMODE_LOWER;
static bool g_open;
static bool g_animating;
static lv_pinyin_dict_t * g_custom_dict;

static void switch_language(int lang);

int shelf_ime_count(void)
{
    return SHELF_IME_COUNT;
}

const shelf_ime_info_t * shelf_ime_info(int id)
{
    if (id < 0 || id >= SHELF_IME_COUNT) return NULL;
    return &g_ime_infos[id];
}

static lv_obj_t * ime_obj(lv_obj_t * parent, int x, int y, int w, int h)
{
    lv_obj_t * o = lv_obj_create(parent);
    lv_obj_remove_style_all(o);
    lv_obj_set_pos(o, x, y);
    lv_obj_set_size(o, w, h);
    lv_obj_clear_flag(o, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICK_FOCUSABLE);
    return o;
}

static int next_enabled_lang(int cur)
{
    unsigned mask = shelf_ui_ime_mask();
    for (int step = 1; step <= SHELF_IME_COUNT; step++) {
        int cand = (cur + step) % SHELF_IME_COUNT;
        if (mask & (1u << cand)) return cand;
    }
    return shelf_ui_ime_default();
}

static bool is_lang_switch_key(const char * txt)
{
    if (!txt) return false;
    for (int i = 0; i < SHELF_IME_COUNT; i++) {
        if (strcmp(txt, g_ime_infos[i].short_label) == 0) return true;
    }
    return false;
}

static bool is_space_key(const char * txt)
{
    if (!txt) return false;
    for (int i = 0; i < SHELF_IME_COUNT; i++) {
        if (strcmp(txt, g_ime_infos[i].native_name) == 0) return true;
    }
    return false;
}

static void apply_kb_layout(lv_obj_t * kb, int lang, int submode)
{
    if (!kb) return;
    g_submode = submode;

    const char * const * map = g_map_lc_en;
    const lv_buttonmatrix_ctrl_t * ctrl = g_ctrl_alpha;
    int col_pad = 5;
    lv_font_t * fnt = g_font_18 ? g_font_18 : &lv_font_montserrat_14;

    if (lang == SHELF_IME_ZH) {
        if (submode == KB_SUBMODE_UPPER) map = g_map_uc_zh;
        else if (submode == KB_SUBMODE_SPEC) { map = g_map_spec_zh; ctrl = g_ctrl_spec; }
        else map = g_map_lc_zh;
    } else if (lang == SHELF_IME_FR) {
        if (submode == KB_SUBMODE_UPPER) { map = g_map_uc_fr; ctrl = g_ctrl_fr; }
        else if (submode == KB_SUBMODE_ACCENT) { map = g_map_acc_fr; ctrl = g_ctrl_fr_acc; }
        else if (submode == KB_SUBMODE_SPEC) { map = g_map_spec_fr; ctrl = g_ctrl_spec; }
        else { map = g_map_lc_fr; ctrl = g_ctrl_fr; }
    } else if (lang == SHELF_IME_DE) {
        col_pad = 4;
        if (submode == KB_SUBMODE_UPPER) { map = g_map_uc_de; ctrl = g_ctrl_de; }
        else if (submode == KB_SUBMODE_SPEC) { map = g_map_spec_de; ctrl = g_ctrl_spec; col_pad = 5; }
        else { map = g_map_lc_de; ctrl = g_ctrl_de; }
    } else if (lang == SHELF_IME_RU) {
        col_pad = 3;
        if (submode == KB_SUBMODE_UPPER) { map = g_map_uc_ru; ctrl = g_ctrl_ru; }
        else if (submode == KB_SUBMODE_SPEC) { map = g_map_spec_ru; ctrl = g_ctrl_spec; col_pad = 5; }
        else { map = g_map_lc_ru; ctrl = g_ctrl_ru; }
        if (g_font_14 && submode != KB_SUBMODE_SPEC) fnt = g_font_18 ? g_font_18 : g_font_14;
    } else {
        if (submode == KB_SUBMODE_UPPER) map = g_map_uc_en;
        else if (submode == KB_SUBMODE_SPEC) { map = g_map_spec_en; ctrl = g_ctrl_spec; }
        else map = g_map_lc_en;
    }

    lv_obj_set_style_pad_column(kb, col_pad, 0);
    lv_obj_set_style_text_font(kb, fnt, LV_PART_ITEMS);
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
    const char * exact = NULL;
    const char * prefix = NULL;
    while (count--) {
        if (entry->py) {
            if (strcmp(entry->py, s) == 0) {
                exact = entry->py_mb;
                break;
            }
            if (!prefix && strncmp(entry->py, s, len) == 0)
                prefix = entry->py_mb;
        }
        entry++;
    }
    const char * found = exact ? exact : prefix;
    uint16_t found_num = found ? (uint16_t) (strlen(found) / 3) : 0;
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

    if (strcmp(txt, "ABC") == 0 || strcmp(txt, "АБВ") == 0) {
        lv_event_stop_processing(e);
        if (is_cn) ime_pinyin_reset();
        apply_kb_layout(kb, g_lang, KB_SUBMODE_UPPER);
        return;
    }
    if (strcmp(txt, "abc") == 0 || strcmp(txt, "абв") == 0) {
        lv_event_stop_processing(e);
        if (is_cn) ime_pinyin_reset();
        apply_kb_layout(kb, g_lang, KB_SUBMODE_LOWER);
        return;
    }
    if (strcmp(txt, "1#") == 0) {
        lv_event_stop_processing(e);
        if (is_cn) ime_pinyin_reset();
        apply_kb_layout(kb, g_lang, KB_SUBMODE_SPEC);
        return;
    }
    if (strcmp(txt, "éàç") == 0 && g_lang == SHELF_IME_FR) {
        lv_event_stop_processing(e);
        apply_kb_layout(kb, g_lang, KB_SUBMODE_ACCENT);
        return;
    }

    if (is_lang_switch_key(txt)) {
        lv_event_stop_processing(e);
        ime_pinyin_reset();
        switch_language(next_enabled_lang(g_lang));
        return;
    }

    if (is_space_key(txt)) {
        lv_event_stop_processing(e);
        if (is_cn && g_ime && g_cand_panel &&
            !lv_obj_has_flag(g_cand_panel, LV_OBJ_FLAG_HIDDEN)) {
            lv_ime_pinyin_t * py = (lv_ime_pinyin_t *) g_ime;
            if (py->ta_count > 0 && py->cand_num > 0) {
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

    if (is_cn && !(txt[0] >= 'a' && txt[0] <= 'z' && txt[1] == '\0')) {
        ime_pinyin_reset();
    } else if (is_cn && g_ime) {
        lv_ime_pinyin_t * py = (lv_ime_pinyin_t *) g_ime;
        if (strlen(py->input_char) >= sizeof(py->input_char) - 2) {
            ime_pinyin_reset();
        }
    }
}

static void style_keyboard(lv_obj_t * kb, int lang)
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

    apply_kb_layout(kb, lang, KB_SUBMODE_LOWER);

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
    bool cn = (g_lang == SHELF_IME_ZH);
    lv_obj_t * inactive = cn ? g_kb_direct : g_kb_cn;
    lv_obj_t * active = cn ? g_kb_cn : g_kb_direct;
    if (inactive) lv_keyboard_set_textarea(inactive, NULL);
    if (active) lv_keyboard_set_textarea(active, ta);
}

static void switch_language(int lang)
{
    if (lang < 0 || lang >= SHELF_IME_COUNT) lang = shelf_ui_ime_default();
    g_lang = lang;
    bool cn = (g_lang == SHELF_IME_ZH);
    ime_pinyin_reset();
    if (g_kb_direct) {
        if (cn) {
            lv_obj_add_flag(g_kb_direct, LV_OBJ_FLAG_HIDDEN);
        } else {
            apply_kb_layout(g_kb_direct, g_lang, KB_SUBMODE_LOWER);
            lv_obj_remove_flag(g_kb_direct, LV_OBJ_FLAG_HIDDEN);
        }
    }
    if (g_kb_cn) {
        if (cn) {
            apply_kb_layout(g_kb_cn, SHELF_IME_ZH, KB_SUBMODE_LOWER);
            lv_obj_remove_flag(g_kb_cn, LV_OBJ_FLAG_HIDDEN);
        } else {
            lv_obj_add_flag(g_kb_cn, LV_OBJ_FLAG_HIDDEN);
        }
    }
    if (g_target) apply_keyboard_target(g_target);
}

void shelf_ime_reload_config(void)
{
    unsigned mask = shelf_ui_ime_mask();
    int def = shelf_ui_ime_default();
    if (!(mask & (1u << g_lang))) {
        g_lang = def;
    } else {
        g_lang = def;
    }
    if (g_root) switch_language(g_lang);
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
    g_prev_pressed = true;
    lv_obj_remove_flag(g_root, LV_OBJ_FLAG_HIDDEN);
    lv_obj_move_foreground(g_root);
    g_open = true;
    if (!(shelf_ui_ime_mask() & (1u << g_lang)))
        g_lang = shelf_ui_ime_default();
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
    if (g_kb_direct) lv_keyboard_set_textarea(g_kb_direct, NULL);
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
    if (g_ime)
        lv_ime_pinyin_set_dict(g_ime, dict ? dict : (lv_pinyin_dict_t *) k_shelf_pinyin_dict);
}

#ifdef HOST_PREVIEW
void shelf_ime_preview_set_cn(bool cn)
{
    switch_language(cn ? SHELF_IME_ZH : SHELF_IME_EN);
}

void shelf_ime_preview_set_lang(int lang)
{
    switch_language(lang);
}

void shelf_ime_preview_type(const char * letters)
{
    lv_obj_t * kb = (g_lang == SHELF_IME_ZH) ? g_kb_cn : g_kb_direct;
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
    lv_obj_t * kb = (g_lang == SHELF_IME_ZH) ? g_kb_cn : g_kb_direct;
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
        if (g_kb_direct) lv_keyboard_set_textarea(g_kb_direct, NULL);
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
    g_lang = shelf_ui_ime_default();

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

    g_grab = ime_obj(g_root, (IME_W - 38) / 2, 6, 38, 4);
    lv_obj_clear_flag(g_grab, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_bg_color(g_grab, lv_color_hex(0xBDB6CA), 0);
    lv_obj_set_style_bg_opa(g_grab, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(g_grab, 2, 0);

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
    g_hide_icon = shelf_icon_create(g_hide_btn, "expand_more", 12, 5, 24);
    lv_obj_set_style_image_recolor(g_hide_icon, lv_color_hex(LIGHT_PRIMARY), 0);
    lv_obj_set_style_image_recolor_opa(g_hide_icon, LV_OPA_COVER, 0);

    /* Direct alphabetical keyboard (EN / FR / DE / RU) */
    g_kb_direct = lv_keyboard_create(g_root);
    style_keyboard(g_kb_direct, SHELF_IME_EN);
    lv_obj_add_event_cb(g_kb_direct, kb_done_cb, LV_EVENT_READY, NULL);
    lv_obj_add_event_cb(g_kb_direct, kb_done_cb, LV_EVENT_CANCEL, NULL);

    /* Chinese Pinyin keyboard */
    g_kb_cn = lv_keyboard_create(g_root);
    style_keyboard(g_kb_cn, SHELF_IME_ZH);
    lv_obj_add_event_cb(g_kb_cn, kb_done_cb, LV_EVENT_READY, NULL);
    lv_obj_add_event_cb(g_kb_cn, kb_done_cb, LV_EVENT_CANCEL, NULL);
    lv_obj_add_flag(g_kb_cn, LV_OBJ_FLAG_HIDDEN);

    lv_font_t * ime_font = g_font_18 ? g_font_18 : (g_font_14 ? g_font_14 : &lv_font_montserrat_14);
    g_ime = lv_ime_pinyin_create(g_root);
    lv_obj_set_style_text_font(g_ime, ime_font, 0);
    lv_ime_pinyin_set_keyboard(g_ime, g_kb_cn);
    lv_ime_pinyin_set_dict(g_ime, g_custom_dict ? g_custom_dict
                                                : (lv_pinyin_dict_t *) k_shelf_pinyin_dict);
    g_cand_panel = lv_ime_pinyin_get_cand_panel(g_ime);
    if (g_cand_panel) {
        lv_obj_set_parent(g_cand_panel, g_cand_host);
        lv_obj_set_pos(g_cand_panel, 0, 0);
        lv_obj_set_size(g_cand_panel, 404, 34);
        lv_obj_clear_flag(g_cand_panel, LV_OBJ_FLAG_CLICK_FOCUSABLE);
        lv_obj_set_style_pad_all(g_cand_panel, 2, 0);
        lv_obj_set_style_pad_column(g_cand_panel, 3, 0);
        lv_obj_set_style_text_font(g_cand_panel, ime_font, 0);
        lv_obj_set_style_text_font(g_cand_panel, ime_font, LV_PART_ITEMS);
        lv_obj_set_style_text_color(g_cand_panel, lv_color_hex(LIGHT_INK), LV_PART_ITEMS);
        lv_obj_set_style_bg_color(g_cand_panel, lv_color_white(), LV_PART_ITEMS);
        lv_obj_set_style_bg_opa(g_cand_panel, LV_OPA_COVER, LV_PART_ITEMS);
        lv_obj_set_style_radius(g_cand_panel, 10, LV_PART_ITEMS);
        lv_obj_set_style_border_width(g_cand_panel, 0, LV_PART_ITEMS);
        lv_obj_set_style_bg_color(g_cand_panel, lv_color_hex(LIGHT_SELECTED), LV_PART_ITEMS | LV_STATE_PRESSED);
        lv_obj_add_flag(g_cand_panel, LV_OBJ_FLAG_HIDDEN);
    }

    g_outside_timer = lv_timer_create(outside_tap_timer_cb, 40, NULL);
    switch_language(g_lang);
    shelf_ime_refresh_theme();
    lv_obj_add_flag(g_root, LV_OBJ_FLAG_HIDDEN);
}

static void refresh_kb_colors(lv_obj_t * kb)
{
    if (!kb) return;
    bool dark = shelf_ui_dark_mode();
    lv_obj_set_style_bg_color(kb, lv_color_hex(dark ? 0x2B2736 : 0xFAF9FC), LV_PART_ITEMS);
    lv_obj_set_style_text_color(kb, lv_color_hex(LIGHT_INK), LV_PART_ITEMS);
    lv_obj_set_style_shadow_color(kb, lv_color_hex(dark ? 0x09070F : 0x2A2142), LV_PART_ITEMS);
    lv_obj_set_style_bg_color(kb, lv_color_hex(dark ? 0x3D354F : 0xDDD4EE), LV_PART_ITEMS | LV_STATE_CHECKED);
    lv_obj_set_style_text_color(kb, lv_color_hex(dark ? LIGHT_ACCENT : LIGHT_PRIMARY), LV_PART_ITEMS | LV_STATE_CHECKED);
    lv_obj_set_style_bg_color(kb, lv_color_hex(LIGHT_SELECTED), LV_PART_ITEMS | LV_STATE_PRESSED);
}

void shelf_ime_refresh_theme(void)
{
    if (!g_root) return;
    bool dark = shelf_ui_dark_mode();
    lv_obj_set_style_bg_color(g_root, lv_color_hex(dark ? 0x1A1722 : 0xECE7F4), 0);
    lv_obj_set_style_border_color(g_root, lv_color_hex(dark ? 0x332D42 : 0xDCD5E8), 0);
    if (g_grab)
        lv_obj_set_style_bg_color(g_grab, lv_color_hex(dark ? 0x524A63 : 0xBDB6CA), 0);
    if (g_hide_btn)
        lv_obj_set_style_bg_color(g_hide_btn, lv_color_hex(dark ? 0x383149 : 0xDDD4EE), 0);
    if (g_hide_icon)
        lv_obj_set_style_image_recolor(g_hide_icon, lv_color_hex(dark ? LIGHT_ACCENT : LIGHT_PRIMARY), 0);
    refresh_kb_colors(g_kb_direct);
    refresh_kb_colors(g_kb_cn);
    if (g_cand_panel) {
        lv_obj_set_style_text_color(g_cand_panel, lv_color_hex(LIGHT_INK), LV_PART_ITEMS);
        lv_obj_set_style_bg_color(g_cand_panel, lv_color_hex(dark ? 0x2B2736 : 0xFFFFFF), LV_PART_ITEMS);
        lv_obj_set_style_bg_color(g_cand_panel, lv_color_hex(LIGHT_SELECTED), LV_PART_ITEMS | LV_STATE_PRESSED);
    }
}
