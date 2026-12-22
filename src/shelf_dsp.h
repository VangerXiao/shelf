#ifndef SHELF_DSP_H
#define SHELF_DSP_H

#include "shelf_eq.h"

#include <stdbool.h>
#include <stdint.h>

#define SHELF_DSP_MSEB_FILTERS 13
#define SHELF_DSP_CROSSFEED_RING 512
#define SHELF_DSP_HAAS_RING 4096

/* Stereo in-place audio effects chain with a peak limiter. All state belongs
 * to one playback stream and is rebuilt by shelf_dsp_init() when a stream opens.
 * Tone stage: graphic EQ / parametric EQ / MSEB (selected by tone_mode).
 * Independent stages: anti-fatigue EQ, perceptual bass harmonics, Haas
 * surround, crossfeed and stereo width. */
typedef struct {
    bool active;
    int rate;
    int tone_stage;

    /* Selected tone stage */
    bool graphic_active;
    bool graphic_band[SHELF_EQ_BANDS];
    float graphic_coeff[SHELF_EQ_BANDS][5];
    float graphic_z1[2][SHELF_EQ_BANDS];
    float graphic_z2[2][SHELF_EQ_BANDS];
    float graphic_preamp;

    bool peq_active;
    bool peq_band[SHELF_PEQ_BANDS];
    float peq_coeff[SHELF_PEQ_BANDS][5];
    float peq_z1[2][SHELF_PEQ_BANDS];
    float peq_z2[2][SHELF_PEQ_BANDS];
    float peq_preamp;

    bool mseb_active;
    bool mseb_filter[SHELF_DSP_MSEB_FILTERS];
    float mseb_coeff[SHELF_DSP_MSEB_FILTERS][5];
    float mseb_z1[2][SHELF_DSP_MSEB_FILTERS];
    float mseb_z2[2][SHELF_DSP_MSEB_FILTERS];
    float mseb_gain;

    /* Acoustic anti-fatigue (two gentle high-mid / treble cuts) */
    bool anti_active;
    bool anti_band[2];
    float anti_coeff[2][5];
    float anti_z1[2][2];
    float anti_z2[2][2];

    /* Perceptual bass harmonic enhancement */
    bool bass_active;
    float bass_amount;
    float bass_alpha;
    float bass_lp[2];

    /* Haas surround */
    bool haas_active;
    float haas_amount;
    unsigned int haas_delay;
    unsigned int haas_write;
    float haas_ring[2][SHELF_DSP_HAAS_RING];

    /* Headphone crossfeed */
    bool crossfeed_active;
    float cf_k;
    float cf_alpha;
    unsigned int cf_tap;
    unsigned int cf_write;
    bool cf_primed;
    float cf_lp[2];
    float cf_ring[2][SHELF_DSP_CROSSFEED_RING];

    /* Stereo width */
    bool width_active;
    float width;

    /* Peak limiter */
    float limiter_gain;
    float release;
} shelf_dsp_t;

void shelf_dsp_init(shelf_dsp_t * dsp, int rate, const shelf_eq_config_t * cfg);
void shelf_dsp_configure(shelf_dsp_t * dsp, const shelf_eq_config_t * cfg);
void shelf_dsp_process(shelf_dsp_t * dsp, int16_t * interleaved, uint32_t frames);

#endif
