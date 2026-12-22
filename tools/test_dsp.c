/* Development helper: verify the Shelf EQ filter gain/no-clipping path. */
#include "shelf_dsp.h"
#include "shelf_eq.h"

#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

static float rms(const int16_t * buf, int frames, int start)
{
    double sum = 0.0;
    for (int i = start; i < frames; i++) {
        double l = buf[i * 2] / 32768.0;
        double r = buf[i * 2 + 1] / 32768.0;
        sum += l * l + r * r;
    }
    return (float) sqrt(sum / ((double)(frames - start) * 2.0));
}

int main(void)
{
    const int rate = 44100;
    const int frames = rate;
    const double freq = 1000.0;
    int16_t * original = (int16_t *) malloc((size_t) frames * 2 * sizeof(int16_t));
    int16_t * pcm = (int16_t *) malloc((size_t) frames * 2 * sizeof(int16_t));
    if (!original || !pcm) return 2;
    for (int i = 0; i < frames; i++) {
        double v = sin(2.0 * M_PI * freq * i / rate) * 0.25;
        int16_t s = (int16_t) lrint(v * 32767.0);
        original[i * 2] = s;
        original[i * 2 + 1] = s;
    }

    shelf_eq_config_t cfg;
    shelf_dsp_t dsp;
    shelf_eq_set_preset(&cfg, 0);
    shelf_dsp_init(&dsp, rate, &cfg);
    for (int i = 0; i < frames * 2; i++) pcm[i] = original[i];
    shelf_dsp_process(&dsp, pcm, frames);
    int flat_diff = 0;
    for (int i = 0; i < frames * 2; i++) {
        int diff = abs((int) pcm[i] - (int) original[i]);
        if (diff > flat_diff) flat_diff = diff;
    }
    printf("flat max diff: %d\n", flat_diff);

    shelf_eq_defaults(&cfg);
    cfg.enabled = true;
    cfg.preset = -1;
    cfg.gain_db[5] = 12; /* 1 kHz band */
    shelf_dsp_init(&dsp, rate, &cfg);
    for (int i = 0; i < frames * 2; i++) pcm[i] = original[i];
    shelf_dsp_process(&dsp, pcm, frames);
    float in_rms = rms(original, frames, frames / 2);
    float out_rms = rms(pcm, frames, frames / 2);
    printf("1 kHz +12 dB: input rms %.5f, output rms %.5f, ratio %.3f\n",
           in_rms, out_rms, in_rms ? out_rms / in_rms : 0.0f);

    cfg.enabled = false;
    shelf_dsp_init(&dsp, rate, &cfg);
    for (int i = 0; i < frames * 2; i++) pcm[i] = original[i];
    shelf_dsp_process(&dsp, pcm, frames);
    int bypass_diff = 0;
    for (int i = 0; i < frames * 2; i++) {
        int diff = abs((int) pcm[i] - (int) original[i]);
        if (diff > bypass_diff) bypass_diff = diff;
    }
    printf("disabled max diff: %d\n", bypass_diff);

    free(original);
    free(pcm);
    return 0;
}
