#ifndef SHELF_IME_H
#define SHELF_IME_H

#include "shelf.h"

/* Global reusable input method: 26-key QWERTY + LVGL lv_ime_pinyin.
 * Apps attach their textarea once; tapping/focusing it opens the keyboard,
 * and the toolbar switches English/Chinese, shows pinyin candidates and can
 * dismiss the keyboard. */
void shelf_ime_init(void);
void shelf_ime_attach(lv_obj_t * textarea);
void shelf_ime_detach(lv_obj_t * textarea);
void shelf_ime_show(lv_obj_t * textarea);
void shelf_ime_hide(void);
bool shelf_ime_is_open(void);
lv_obj_t * shelf_ime_target(void);
/* Optional: replace the pinyin dictionary (NULL restores LVGL default). */
void shelf_ime_set_dict(lv_pinyin_dict_t * dict);

#ifdef HOST_PREVIEW
void shelf_ime_preview_set_cn(bool cn);
void shelf_ime_preview_type(const char * letters);
void shelf_ime_preview_press_key(const char * label);
#endif

#endif
