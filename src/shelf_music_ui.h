#ifndef SHELF_MUSIC_UI_H
#define SHELF_MUSIC_UI_H

#include "shelf.h"

/* Builds the music app inside an app view (created by shelf_ui.c). */
void shelf_music_ui_build(lv_obj_t * parent, const shelf_app_t * app);
void shelf_music_ui_update(void);
void shelf_music_ui_reset(void);

#endif
