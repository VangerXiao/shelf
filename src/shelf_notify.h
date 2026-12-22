#ifndef SHELF_NOTIFY_H
#define SHELF_NOTIFY_H

#include <stdbool.h>
#include <stdint.h>

#define SHELF_NOTIFY_MAX 64

typedef struct {
    char file[128];      /* file name in the notification spool */
    char app_id[33];
    char title[128];
    char body[512];
    int priority;
    uint64_t timestamp;  /* milliseconds since the epoch */
} shelf_notification_t;

/* Local push API. Notifications are atomically written to <root>/data/notify;
 * the launcher watches that directory, so any process (including future
 * external apps) can post without linking the UI. `key` is optional: using the
 * same key replaces an earlier notification from that app. */
bool shelf_notify_post(const char * app_id, const char * key,
                       const char * title, const char * body, int priority);
bool shelf_notify_cancel(const char * app_id, const char * key);
bool shelf_notify_cancel_all(const char * app_id);

/* Reader side used by the notification centre. Returns count, sorted newest
 * first. The returned `file` values may be passed to shelf_notify_dismiss(). */
int shelf_notify_list(shelf_notification_t * out, int max);
bool shelf_notify_dismiss(const char * file);
void shelf_notify_clear_all(void);

#endif
