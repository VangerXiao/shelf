#ifndef SHELF_DSP_H
#define SHELF_DSP_H

#include "shelf_eq.h"

#include <stdbool.h>
#include <stdint.h>

/* Stereo in-place 10-band peaking-EQ with a simple peak limiter. All state is
 * local to one playback stream; shelf_dsp_init() is called when a track opens. */
typedef struct {
    bool enabled;
    bool active;
    bool band_active[SHELF_EQ_BANDS];
    int rate;
    float coeff[SHELF_EQ_BANDS][5]; /* b0, b1, b2, a1, a2 (normalized) */
    float z1[2][SHELF_EQ_BANDS];
    float z2[2][SHELF_EQ_BANDS];
    float preamp;
    float limiter_gain;
    float release;
} shelf_dsp_t;

void shelf_dsp_init(shelf_dsp_t * dsp, int rate, const shelf_eq_config_t * cfg);
void shelf_dsp_configure(shelf_dsp_t * dsp, const shelf_eq_config_t * cfg);
void shelf_dsp_process(shelf_dsp_t * dsp, int16_t * interleaved, uint32_t frames);

#endif
