#ifndef SHELF_MASS_STORAGE_H
#define SHELF_MASS_STORAGE_H

#include <stdbool.h>
#include <stdint.h>

/* USB mass storage (R1 as a card reader for a PC).
 *
 * This owns the USB controller and the TF card while enabled: OTG host storage
 * and ADB are paused, the card is exported as a configfs mass-storage gadget,
 * and the card is remounted when the mode is closed.  The mode is intentionally
 * not restored at boot; the user enables it explicitly each session.
 */
typedef struct {
    bool enabled;        /* user's requested state */
    bool exported;       /* gadget bound / card handed to the host */
    bool busy;           /* worker is switching */
    char message[128];   /* human-readable status */
    uint32_t seq;
} shelf_mass_storage_state_t;

void shelf_mass_storage_init(void);
void shelf_mass_storage_get_state(shelf_mass_storage_state_t * out);
void shelf_mass_storage_set_enabled(bool enabled);

/* Synchronously stop mass storage and restore the card before another USB
 * mode (ADB) takes the controller. */
void shelf_mass_storage_stop_for_other_mode(void);

#ifdef HOST_PREVIEW
void shelf_mass_storage_preview_set(bool enabled, bool exported, bool busy, const char * message);
#endif

#endif
