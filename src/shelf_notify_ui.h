#ifndef SHELF_NOTIFY_UI_H
#define SHELF_NOTIFY_UI_H

#include "shelf.h"

typedef void (*shelf_notify_open_app_cb)(int app_index);

/* Creates the global bell/badge, the top-edge gesture hot zone, the heads-up
 * banner and the notification shade on lv_layer_top(). The callback is used
 * when a notification row is tapped. */
void shelf_notify_ui_init(shelf_notify_open_app_cb open_app);
void shelf_notify_ui_update(void);
void shelf_notify_ui_open_shade(void);
void shelf_notify_ui_close_shade(void);

#endif
