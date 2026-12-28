#ifndef SHELF_MTP_H
#define SHELF_MTP_H

#include <stdbool.h>
#include <stdint.h>

/* USB DAC and MTP file transfer modes (optionally combined).
 *
 * One configfs gadget can expose Ingenic's UAC2 function (uac_sa.a) and/or
 * uMTP-Responder (ffs.mtp).  USB DAC makes the PC see R1 as a sound card and
 * routes host audio through /dev/uac_sa into the system audio service (local
 * playback stops).  MTP exposes the TF card at /card without unmounting it.
 * Both can be enabled independently; changing either while active rebuilds the
 * gadget (brief USB re-enumeration).  The gadget owns the USB port while any
 * mode is active, so OTG host storage, ADB and mass storage are paused.  The
 * modes are intentionally not restored at boot.
 */
typedef struct {
    bool enabled;        /* any USB mode requested/active */
    bool dac;            /* user wants the USB sound card */
    bool mtp;            /* user wants MTP file transfer */
    bool active;         /* gadget bound (UAC and/or MTP as selected) */
    bool busy;           /* worker is switching */
    char message[128];   /* human-readable status */
    uint32_t seq;
} shelf_mtp_state_t;

void shelf_mtp_init(void);
void shelf_mtp_get_state(shelf_mtp_state_t * out);
void shelf_mtp_set_enabled(bool enabled);   /* both modes */
void shelf_mtp_set_dac(bool enabled);
void shelf_mtp_set_mtp(bool enabled);

/* True when the USB sound card function is active (HID media keys go to PC). */
bool shelf_mtp_usb_dac_active(void);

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
