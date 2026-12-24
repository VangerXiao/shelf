#ifndef SHELF_DATABASE_H
#define SHELF_DATABASE_H

#include <stdbool.h>

/* Database/search behaviour. These settings are stored in database.cfg and
 * read by both Settings and the Music UI. */
void shelf_database_config_load(void);

bool shelf_database_pinyin_sort(void);
void shelf_database_set_pinyin_sort(bool on);

bool shelf_database_exact_search(void);
void shelf_database_set_exact_search(bool on);

bool shelf_database_pinyin_search(void);
void shelf_database_set_pinyin_search(bool on);

#endif
