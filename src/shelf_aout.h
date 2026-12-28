#ifndef SHELF_AOUT_H
#define SHELF_AOUT_H

#include <stdbool.h>
#include <stdint.h>

#define SHELF_AOUT_MAX_DEVICES 4

typedef struct {
    char id[16];     /* "internal" or "usb_dac" */
    char label[64];  /* display name */
    int card;        /* ALSA card number */
    int device;      /* ALSA device number */
    int usb;         /* 1 for USB Audio class cards */
} shelf_aout_device_t;

typedef struct shelf_aout shelf_aout_t;

/* Lists available playback outputs. Entry 0 is always the internal output;
 * a USB DAC is appended when one is detected. Returns the number of entries. */
int shelf_aout_list_devices(shelf_aout_device_t * out, int max);

shelf_aout_t * shelf_aout_open(int card, int device, unsigned int rate, unsigned int channels);
int shelf_aout_write(shelf_aout_t * a, const int16_t * frames, unsigned int frame_count);
void shelf_aout_drain(shelf_aout_t * a);
void shelf_aout_close(shelf_aout_t * a);

/* Sets the internal codec's Left/Right Playback Volume raw value. Returns 1
 * when the hardware volume controls were written, 0 when unavailable. Raw 0
 * is the loudest setting; higher values attenuate. */
int shelf_aout_set_volume_raw(int card, int raw);

/* Selects the CS43131 headphone output stage. Low uses the low-impedance
 * setting for sensitive IEMs; high uses the stock full-level setting. */
int shelf_aout_set_headphone_level(bool low);

/* Enables the USB port's dual-role/host capability when the board exposes a
 * controllable Type-C role (R1 TCS1421). Safe to call repeatedly; no-op on
 * host/null backends or boards without that attribute. */
void shelf_aout_prepare_host_mode(void);

#endif
