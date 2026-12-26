#ifndef SHELF_DRAWER_H
#define SHELF_DRAWER_H

#include "shelf.h"

typedef void (*shelf_drawer_open_app_cb)(int app_index);

void shelf_drawer_init(shelf_drawer_open_app_cb open_app);
void shelf_drawer_update(void);
void shelf_drawer_open(void);
void shelf_drawer_open_notifications(void);
void shelf_drawer_close(void);
bool shelf_drawer_is_open(void);

#ifdef HOST_PREVIEW
void shelf_drawer_preview_reorder(int tile_id);
#endif

#endif
