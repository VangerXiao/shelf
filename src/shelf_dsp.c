#include "shelf_dsp.h"

#include <math.h>
#include <string.h>

#ifndef SHELF_PI
#define SHELF_PI 3.14159265358979323846
#endif

#define SHELF_LIMIT 0.98f
#define SHELF_RELEASE 0.0005f
#define SHELF_PEAK_Q 1.4f

void shelf_dsp_init(shelf_dsp_t * dsp, int rate, const shelf_eq_config_t * cfg)
{
    if (!dsp) return;
    memset(dsp, 0, sizeof(*dsp));
    dsp->rate = rate;
    dsp->limiter_gain = 1.0f;
    dsp->release = SHELF_RELEASE;
    shelf_dsp_configure(dsp, cfg);
}

void shelf_dsp_configure(shelf_dsp_t * dsp, const shelf_eq_config_t * cfg)
{
    if (!dsp) return;
    if (!cfg) {
        dsp->enabled = false;
        dsp->active = false;
        return;
    }
    dsp->enabled = cfg->enabled;
    int max_gain = 0;
    bool any = false;
    for (int b = 0; b < SHELF_EQ_BANDS; b++) {
        int g = cfg->gain_db[b];
        if (g > max_gain) max_gain = g;
        if (g != 0) any = true;
    }
    dsp->active = cfg->enabled && any;

    float preamp_db = max_gain > 0 ? -((float) max_gain) * 0.5f : 0.0f;
    dsp->preamp = powf(10.0f, preamp_db / 20.0f);

    for (int b = 0; b < SHELF_EQ_BANDS; b++) {
        int gain_db = cfg->gain_db[b];
        int freq = shelf_eq_frequency_hz(b);
        dsp->band_active[b] = false;
        /* Identity by default. */
        dsp->coeff[b][0] = 1.0f;
        dsp->coeff[b][1] = 0.0f;
        dsp->coeff[b][2] = 0.0f;
        dsp->coeff[b][3] = 0.0f;
        dsp->coeff[b][4] = 0.0f;
        if (gain_db == 0 || freq <= 0 || dsp->rate <= 0) continue;
        if ((double) freq >= (double) dsp->rate * 0.45) continue;

        double A = pow(10.0, (double) gain_db / 40.0);
        double w0 = 2.0 * SHELF_PI * (double) freq / (double) dsp->rate;
        double alpha = sin(w0) / (2.0 * SHELF_PEAK_Q);
        double cosw = cos(w0);
        double b0 = 1.0 + alpha * A;
        double b1 = -2.0 * cosw;
        double b2 = 1.0 - alpha * A;
        double a0 = 1.0 + alpha / A;
        double a1 = -2.0 * cosw;
        double a2 = 1.0 - alpha / A;
        if (fabs(a0) < 1e-12) continue;
        dsp->coeff[b][0] = (float) (b0 / a0);
        dsp->coeff[b][1] = (float) (b1 / a0);
        dsp->coeff[b][2] = (float) (b2 / a0);
        dsp->coeff[b][3] = (float) (a1 / a0);
        dsp->coeff[b][4] = (float) (a2 / a0);
        dsp->band_active[b] = true;
    }
}

static inline float band_process(shelf_dsp_t * dsp, int ch, int b, float x)
{
    float b0 = dsp->coeff[b][0];
    float b1 = dsp->coeff[b][1];
    float b2 = dsp->coeff[b][2];
    float a1 = dsp->coeff[b][3];
    float a2 = dsp->coeff[b][4];
    float y = b0 * x + dsp->z1[ch][b];
    dsp->z1[ch][b] = b1 * x - a1 * y + dsp->z2[ch][b];
    dsp->z2[ch][b] = b2 * x - a2 * y;
    return y;
}

void shelf_dsp_process(shelf_dsp_t * dsp, int16_t * interleaved, uint32_t frames)
{
    if (!dsp || !interleaved || frames == 0) return;
    if (!dsp->enabled || !dsp->active) return;

    float gain = dsp->limiter_gain;
    const float preamp = dsp->preamp;
    const float release = dsp->release;
    for (uint32_t i = 0; i < frames; i++) {
        float l = (float) interleaved[i * 2] * (1.0f / 32768.0f);
        float r = (float) interleaved[i * 2 + 1] * (1.0f / 32768.0f);
        for (int b = 0; b < SHELF_EQ_BANDS; b++) {
            if (!dsp->band_active[b]) continue;
            l = band_process(dsp, 0, b, l);
            r = band_process(dsp, 1, b, r);
        }
        float peak = fmaxf(fabsf(l), fabsf(r)) * preamp;
        if (peak > SHELF_LIMIT) {
            float target = SHELF_LIMIT / peak;
            if (target < gain) gain = target;
        } else if (gain < 1.0f) {
            gain += (1.0f - gain) * release;
            if (gain > 1.0f) gain = 1.0f;
        }
        l *= preamp * gain;
        r *= preamp * gain;
        if (l > 1.0f) l = 1.0f;
        else if (l < -1.0f) l = -1.0f;
        if (r > 1.0f) r = 1.0f;
        else if (r < -1.0f) r = -1.0f;
        int32_t li = (int32_t) lrintf(l * 32767.0f);
        int32_t ri = (int32_t) lrintf(r * 32767.0f);
        if (li > 32767) li = 32767;
        else if (li < -32768) li = -32768;
        if (ri > 32767) ri = 32767;
        else if (ri < -32768) ri = -32768;
        interleaved[i * 2] = (int16_t) li;
        interleaved[i * 2 + 1] = (int16_t) ri;
    }
    dsp->limiter_gain = gain;
}
