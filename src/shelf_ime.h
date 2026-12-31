#ifndef SHELF_IME_H
#define SHELF_IME_H

#include "shelf.h"

/* Global reusable multi-language input method:
 * - English (QWERTY)
 * - Chinese Pinyin (expanded 3,938-char Unihan/GB2312 frequency-ranked dict)
 * - French (AZERTY + diacritics layer)
 * - German (QWERTZ + ä ö ü ß)
 * - Russian (ЙЦУКЕН Cyrillic)
 */
typedef struct {
    int id;
    const char * code;
    const char * short_label;
    const char * native_name;
    const char * layout_name;
} shelf_ime_info_t;

void shelf_ime_init(void);
void shelf_ime_refresh_theme(void);
void shelf_ime_reload_config(void);
void shelf_ime_attach(lv_obj_t * textarea);
void shelf_ime_detach(lv_obj_t * textarea);
void shelf_ime_show(lv_obj_t * textarea);
void shelf_ime_hide(void);
bool shelf_ime_is_open(void);
lv_obj_t * shelf_ime_target(void);
int shelf_ime_count(void);
const shelf_ime_info_t * shelf_ime_info(int id);
void shelf_ime_set_dict(lv_pinyin_dict_t * dict);

#ifdef HOST_PREVIEW
void shelf_ime_preview_set_cn(bool cn);
void shelf_ime_preview_set_lang(int lang);
void shelf_ime_preview_type(const char * letters);
void shelf_ime_preview_press_key(const char * label);
#endif

#endif
