#ifndef SHELF_STORAGE_H
#define SHELF_STORAGE_H

#include <stdbool.h>
#include <stddef.h>

/* App-visible storage lives on the card under <SHELF_ROOT>/data/<app id>/.
 * These helpers create the directory chain and return absolute paths. */
bool shelf_storage_mkdir_p(const char * path);
bool shelf_storage_app_dir(const char * app_id, char * out, size_t size);
bool shelf_storage_app_file(const char * app_id, const char * name,
                            char * out, size_t size);
bool shelf_storage_notify_dir(char * out, size_t size);

#endif
