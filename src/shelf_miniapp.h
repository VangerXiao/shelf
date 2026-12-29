#ifndef SHELF_MINIAPP_H
#define SHELF_MINIAPP_H

#include "shelf_app_api.h"

/* QuickJS-NG + LVGL Mini-App runtime ("type": "miniapp" in app.json).
 * Provides sandboxed JS execution with flexible LVGL UI, async libcurl HTTP,
 * native RGB565 thumbnail cache, Shelf IME input, QR code, storage, persistence
 * registration, and unified MediaSession background audio playback. */
const shelf_app_ops_t * shelf_miniapp_ops(void);

/* Generic native ELF launcher ("type": "external" without a builtin wrapper),
 * enabling drop-in third-party native C/C++ apps (EasyRPG, GBA, games, etc.). */
const shelf_app_ops_t * shelf_external_app_ops(void);

/* Called by shelf_ui when user presses Home/Back inside a Mini-App. */
bool shelf_miniapp_is_running(void);

#endif
