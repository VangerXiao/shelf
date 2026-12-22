#ifndef SHELF_EXTERNAL_APP_H
#define SHELF_EXTERNAL_APP_H

/* Reserved contract for future out-of-process apps. This is intentionally
 * separate from shelf_app_api.h, which is the in-process ABI used by the
 * current built-in modules. The external runtime is not enabled yet; these
 * names are the stable part of the interface to implement against later. */

#define SHELF_EXTERNAL_API_VERSION 1

#define SHELF_EXTERNAL_ENV_APP_ID "SHELF_APP_ID"
#define SHELF_EXTERNAL_ENV_APP_DIR "SHELF_APP_DIR"
#define SHELF_EXTERNAL_ENV_APP_DATA "SHELF_APP_DATA"
#define SHELF_EXTERNAL_ENV_ROOT "SHELF_ROOT"
#define SHELF_EXTERNAL_ENV_SURFACE "SHELF_SURFACE_PATH"
#define SHELF_EXTERNAL_ENV_CTRL "SHELF_CTRL_SOCKET"
#define SHELF_EXTERNAL_ENV_API_VERSION "SHELF_API_VERSION"

/* Default surface contract: one 480x800 RGB565 image per buffer. The shared
 * memory layout and control messages are described in
 * docs/11-Shelf应用平台与通知.md. Not implemented in this build. */
#define SHELF_SURFACE_WIDTH 480
#define SHELF_SURFACE_HEIGHT 800
#define SHELF_SURFACE_FORMAT_RGB565 1

/* App-private files live under <SHELF_ROOT>/data/<app id>/; notifications are
 * dropped as JSON files into <SHELF_ROOT>/data/notify/. Both are already
 * available through shelf_storage.h / shelf_notify.h. */

#endif
