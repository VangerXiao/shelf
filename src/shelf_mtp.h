#ifndef SHELF_MTP_H
#define SHELF_MTP_H

#include <stdbool.h>
#include <stdint.h>

/* USB DAC + MTP combo mode.
 *
 * One configfs gadget exposes Ingenic's UAC2 function (uac_sa.a) and
 * uMTP-Responder (ffs.mtp) at the same time.  The PC sees R1 as a USB sound
 * card and a portable storage device; the TF card stays mounted at /card for
 * MTP, while shelf_usb_dac bridges the host audio stream from /dev/uac_sa to
 * the system audio service (local playback is stopped).  The gadget owns the
 * USB port while active, so OTG host storage, ADB and mass storage are paused.
 * The mode is intentionally not restored at boot; the user enables it
 * explicitly each session.
 */
typedef struct {
    bool enabled;        /* user's requested state */
    bool active;         /* uac_sa + ffs.mtp gadget bound and umtprd running */
    bool busy;           /* worker is switching */
    char message[128];   /* human-readable status */
    uint32_t seq;
} shelf_mtp_state_t;

void shelf_mtp_init(void);
void shelf_mtp_get_state(shelf_mtp_state_t * out);
void shelf_mtp_set_enabled(bool enabled);

/* USB DAC gadget sample rate (44.1/48/88.2/96/176.4/192/352.8/384 kHz).
 * Ingenic's uac_sa function advertises one fixed rate per enumeration
 * (c_srate); the host resamples to it.  The selection is persisted in
 * /usb_dac.cfg and takes effect the next time the combo mode is enabled. */
#define SHELF_MTP_RATE_COUNT 8
extern const unsigned int shelf_mtp_rates[SHELF_MTP_RATE_COUNT];
unsigned int shelf_mtp_get_rate(void);
bool shelf_mtp_set_rate(unsigned int rate);

/* Synchronously stop the combo mode and release the USB controller before
 * another USB device mode (ADB / mass storage) takes it. */
void shelf_mtp_stop_for_other_mode(void);

#ifdef HOST_PREVIEW
void shelf_mtp_preview_set(bool enabled, bool active, bool busy, const char * message);
#endif

#endif
