#ifndef SHELF_WALLPAPER_H
#define SHELF_WALLPAPER_H

#include "lvgl.h"

#include <stdbool.h>
#include <stddef.h>

#define SHELF_WALLPAPER_HOME 0
#define SHELF_WALLPAPER_LOCK 1

typedef struct {
    const char * id;
    const char * name;     /* Chinese key for TR() */
    const char * file;     /* filename under /assets/wallpapers/ */
    const char * credit;   /* short attribution label */
    bool dark;
} shelf_wallpaper_preset_t;

/* Built-in preset wallpaper catalog (lives under /assets/wallpapers/, preserved across Reset). */
int shelf_wallpaper_preset_count(void);
const shelf_wallpaper_preset_t * shelf_wallpaper_preset_at(int index);
bool shelf_wallpaper_preset_path(const char * preset_id, char * out, size_t cap);

/* Convert an image to a 480x800 cover-cropped wallpaper and save it on the
 * shelf root (also marks source as "gallery"). */
bool shelf_wallpaper_set(int kind, const char * path);

/* Apply a built-in preset wallpaper by id (marks source as "preset:<id>"). */
bool shelf_wallpaper_apply_preset(int kind, const char * preset_id);

/* Background-thread safe preset preparation + main-thread instant commit:
 * - prepare decodes JPEG, crops 480x800, writes .raw to disk, returns heap RGB565 buffer.
 * - commit installs pixels on the LVGL main thread and saves wallpaper.cfg. */
uint16_t * shelf_wallpaper_prepare_preset(int kind, const char * preset_id);
void shelf_wallpaper_commit_preset(int kind, const char * preset_id, uint16_t * pixels);

/* Returns current wallpaper source tag: "preset:<id>" or "gallery". */
const char * shelf_wallpaper_source(int kind);

/* Returns the decoded wallpaper image descriptor (falls back to default built-in preset). */
const lv_image_dsc_t * shelf_wallpaper_get(int kind);

#endif
