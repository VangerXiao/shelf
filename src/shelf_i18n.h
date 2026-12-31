#ifndef SHELF_I18N_H
#define SHELF_I18N_H

#include <stdbool.h>
#include <stddef.h>

typedef struct {
    const char * code;        /* "zh-CN", "zh-TW", "en", "ja", "ko", "fr", "de", "ru" */
    const char * native_name; /* Display name in its own script */
    const char * zh_name;     /* Chinese display name */
} shelf_lang_info_t;

void shelf_i18n_init(void);
void shelf_i18n_set_lang(const char * code);
const char * shelf_i18n_lang(void);
int shelf_i18n_lang_index(void);
int shelf_i18n_lang_count(void);
const shelf_lang_info_t * shelf_i18n_lang_info(int index);

/* Translate a Simplified-Chinese UI key string to the active language.
 * Returns `zh` unchanged when active language is zh-CN or no entry exists. */
const char * shelf_tr(const char * zh);

/* Translate a built-in/known app's desktop display name by app id. */
const char * shelf_i18n_app_name(const char * app_id, const char * fallback_name);

#ifndef TR
#define TR(s) shelf_tr(s)
#endif

#endif
