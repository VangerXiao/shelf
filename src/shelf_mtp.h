#ifndef SHELF_MTP_H
#define SHELF_MTP_H

#include <stdbool.h>
#include <stdint.h>

/* USB MTP file transfer (uMTP-Responder over FunctionFS).
 *
 * Unlike mass storage, MTP is file-level: the TF card stays mounted at /card
 * while the PC browses and transfers files, so playback keeps working.  The
 * gadget owns the USB port while active, so OTG host storage, ADB and mass
 * storage are paused.  The mode is intentionally not restored at boot; the
 * user enables it explicitly each session.
 */
typedef struct {
    bool enabled;        /* user's requested state */
    bool active;         /* ffs.mtp gadget bound and umtprd running */
    bool busy;           /* worker is switching */
    char message[128];   /* human-readable status */
    uint32_t seq;
} shelf_mtp_state_t;

void shelf_mtp_init(void);
void shelf_mtp_get_state(shelf_mtp_state_t * out);
void shelf_mtp_set_enabled(bool enabled);

/* Synchronously stop MTP and release the USB controller before another USB
 * device mode (ADB / mass storage) takes it. */
void shelf_mtp_stop_for_other_mode(void);

#ifdef HOST_PREVIEW
void shelf_mtp_preview_set(bool enabled, bool active, bool busy, const char * message);
#endif

#endif
