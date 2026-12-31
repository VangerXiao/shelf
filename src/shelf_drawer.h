#ifndef SHELF_DRAWER_H
#define SHELF_DRAWER_H

#include "shelf.h"

typedef void (*shelf_drawer_open_app_cb)(int app_index);

void shelf_drawer_init(shelf_drawer_open_app_cb open_app);
void shelf_drawer_update(void);
void shelf_drawer_open(void);
void shelf_drawer_open_at_x(int touch_x);
void shelf_drawer_open_notifications(void);
void shelf_drawer_close(void);
bool shelf_drawer_is_open(void);
void shelf_drawer_refresh_theme(void);

#ifdef HOST_PREVIEW
void shelf_drawer_preview_reorder(int tile_id);
void shelf_drawer_preview_mode(int mode, int page);
void shelf_drawer_preview_bright_peek(bool on);
#endif

#endif
