#ifndef SHELF_ADB_H
#define SHELF_ADB_H

#include <stdbool.h>
#include <stdint.h>

/* USB ADB (adbd over the stock configfs gadget).
 *
 * Enabling ADB takes the USB port for the ADB gadget and pauses OTG host
 * storage; disabling it tears the gadget down and restores OTG. The setting is
 * persisted so a reboot keeps the user's explicit choice.
 */
typedef struct {
    bool enabled;        /* user's requested state */
    bool active;         /* gadget bound and adbd running */
    bool busy;           /* a worker is applying a change */
    char message[96];    /* human-readable status */
    uint32_t seq;
} shelf_adb_state_t;

void shelf_adb_init(void);
void shelf_adb_get_state(shelf_adb_state_t * out);
void shelf_adb_set_enabled(bool enabled);

/* Synchronously stop ADB and release the USB controller so mass storage can
 * take it. */
void shelf_adb_stop_for_other_mode(void);

#ifdef HOST_PREVIEW
void shelf_adb_preview_set(bool enabled, bool active, bool busy, const char * message);
#endif

#endif
