#ifndef SHELF_USB_DAC_H
#define SHELF_USB_DAC_H

#include <stdbool.h>
#include <stdint.h>

/* R1 as a USB Audio Class 2 sound card (Ingenic uac_sa gadget).
 *
 * The kernel exposes the PC -> R1 audio stream as /dev/uac_sa in interleaved
 * stereo S32_LE containers.  This module reads it, converts to S16_LE and feeds
 * the system audio service (shelf-audiod) as a high-priority PCM client, so
 * the normal volume/EQ/output path still applies.  Local playback and other
 * audio sources are stopped while the bridge is active; MTP on the same USB
 * gadget is unaffected.  The host rate is followed up to 384 kHz; shelf-audiod
 * and shelf_aout scale their ALSA period with the rate on the internal codec.
 */
typedef struct {
    bool running;        /* bridge worker active */
    bool streaming;      /* host audio data is flowing */
    unsigned int rate;   /* current host rate */
    unsigned int bits;   /* host container bits */
    char message[96];    /* human-readable status */
    uint32_t seq;
} shelf_usb_dac_state_t;

/* Start the bridge after the UAC gadget is bound.  Stops local music/AirPlay/
 * DLNA and temporarily routes the audio service to the internal output.
 * initial_rate is the UAC gadget's configured c_srate (the host will normally
 * send at this rate). */
bool shelf_usb_dac_start(uint32_t initial_rate);
/* Stop the bridge, release the audio stream and restore the previous output
 * preference.  Blocks until the worker exits (bounded). */
void shelf_usb_dac_stop(void);
void shelf_usb_dac_get_state(shelf_usb_dac_state_t * out);

#endif
