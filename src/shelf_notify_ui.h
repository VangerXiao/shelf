#ifndef SHELF_NOTIFY_UI_H
#define SHELF_NOTIFY_UI_H

#include "shelf.h"

typedef void (*shelf_notify_open_app_cb)(int app_index);
typedef void (*shelf_notify_ui_close_cb)(void);

/* Creates the global bell/badge, the top-edge gesture hot zone and the
 * heads-up banner on lv_layer_top(). The callback is used when a notification
 * row is tapped. */
void shelf_notify_ui_init(shelf_notify_open_app_cb open_app);
void shelf_notify_ui_update(void);
/* The bell/badge and top-edge gesture are home-screen chrome. Hide them while
 * an app view is open so app headers and top-right actions stay touchable. */
void shelf_notify_ui_set_chrome_visible(bool visible);

/* Host the notification rows inside another surface (the system centre).
 * bind() marks notifications read and rebuilds the list immediately; the
 * drawer calls unbind() when it closes or leaves the notification tab. */
void shelf_notify_ui_embed(lv_obj_t * list, shelf_notify_ui_close_cb close_cb);
void shelf_notify_ui_embed_close(void);
void shelf_notify_ui_refresh_icons(void);
int shelf_notify_ui_count(void);

#endif
