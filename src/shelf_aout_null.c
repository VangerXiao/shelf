/* Host preview sink: consumes frames at the nominal sample rate instead of
 * opening a real PCM device, so the daemon's decoding and state machine can be
 * tested on a PC. Set SHELFD_NULL_FAST=1 to skip the pacing.
 * Set SHELF_FAKE_USB_DAC=1 (or to an existing file path) to simulate an
 * attached USB DAC for output-routing tests. */
#include "shelf_aout.h"
#include "shelf.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

struct shelf_aout {
    unsigned int rate;
    int realtime;
};

static int fake_usb_present(void)
{
    const char * v = getenv("SHELF_FAKE_USB_DAC");
    if (!v || !v[0] || strcmp(v, "0") == 0) return 0;
    if (v[0] == '/') return access(v, F_OK) == 0;
    return 1;
}

int shelf_aout_list_devices(shelf_aout_device_t * out, int max)
{
    if (!out || max <= 0) return 0;
    int n = 0;
    memset(&out[n], 0, sizeof(out[n]));
    snprintf(out[n].id, sizeof(out[n].id), "internal");
    snprintf(out[n].label, sizeof(out[n].label), "内置音频");
    out[n].card = 0;
    out[n].device = 0;
    out[n].usb = 0;
    n++;
    if (n < max && fake_usb_present()) {
        memset(&out[n], 0, sizeof(out[n]));
        snprintf(out[n].id, sizeof(out[n].id), "usb_dac");
        snprintf(out[n].label, sizeof(out[n].label), "KT USB Audio (simulated)");
        out[n].card = 1;
        out[n].device = 0;
        out[n].usb = 1;
        n++;
    }
    return n;
}

shelf_aout_t * shelf_aout_open(int card, int device, unsigned int rate, unsigned int channels)
{
    shelf_aout_t * a = (shelf_aout_t *) calloc(1, sizeof(*a));
    if (!a) return NULL;
    a->rate = rate;
    a->realtime = getenv("SHELFD_NULL_FAST") == NULL;
    shelf_log("audio: null sink card %d device %d %uHz %u ch", card, device, rate, channels);
    return a;
}

int shelf_aout_write(shelf_aout_t * a, const int16_t * frames, unsigned int frame_count)
{
    (void) frames;
    if (!a) return -1;
    if (a->realtime && a->rate > 0) {
        unsigned long long usec = (unsigned long long) frame_count * 1000000ull / a->rate;
        if (usec > 0) usleep((useconds_t) usec);
    }
    return 0;
}

void shelf_aout_drain(shelf_aout_t * a)
{
    (void) a;
}

void shelf_aout_close(shelf_aout_t * a)
{
    free(a);
}

int shelf_aout_set_volume_raw(int card, int raw)
{
    (void) raw;
    /* Simulate the internal codec's hardware volume; USB cards (card 1+)
     * have no mixer here, so the daemon falls back to software gain. */
    return card == 0 ? 1 : 0;
}

int shelf_aout_set_headphone_level(bool low)
{
    (void) low;
    return 1;
}

void shelf_aout_prepare_host_mode(void)
{
}
