#ifndef SHELF_WALLPAPER_H
#define SHELF_WALLPAPER_H

#include "shelf.h"

#include <stdbool.h>

#define SHELF_WALLPAPER_HOME 0
#define SHELF_WALLPAPER_LOCK 1

/* Convert an image to a 480x800 cover-cropped wallpaper and save it on the
 * card. Returns false if the image cannot be decoded. */
bool shelf_wallpaper_set(int kind, const char * path);

/* Returns the decoded wallpaper image descriptor, or NULL if not set. */
const lv_image_dsc_t * shelf_wallpaper_get(int kind);

#endif
