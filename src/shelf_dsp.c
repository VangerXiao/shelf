#include "shelf_dsp.h"

#include <math.h>
#include <string.h>

#ifndef SHELF_PI
#define SHELF_PI 3.14159265358979323846
#endif

#define SHELF_LIMIT 0.98f
#define SHELF_RELEASE 0.0005f
#define SHELF_PEAK_Q 1.4f

#define BQ_PEAK 0
#define BQ_LOW_SHELF 1
#define BQ_HIGH_SHELF 2

/* MSEB filter table follows the stock R1 MSEB parameter set (13 filters
 * driven by 10 controls: temperature, bass extension, bass texture, thickness,
 * vocal position, female overtones, LF/HF sibilance, impulse, air). */
typedef struct {
    double hz;
    float q;
    float gain;
    int control;
    int type;
} mseb_spec_t;

static const mseb_spec_t mseb_specs[SHELF_DSP_MSEB_FILTERS] = {
    {33, .4425f, -.06f, 0, BQ_HIGH_SHELF},
    {231, .4425f, -.06f, 0, BQ_HIGH_SHELF},
    {1617, .4425f, -.06f, 0, BQ_HIGH_SHELF},
    {11319, .4425f, -.06f, 0, BQ_HIGH_SHELF},
    {70, .7289f, .25f, 1, BQ_LOW_SHELF},
    {100, .8571f, .20f, 2, BQ_PEAK},
    {200, .6667f, .12f, 3, BQ_PEAK},
    {650, .4041f, .125f, 4, BQ_PEAK},
    {3000, 1.414f, .10f, 5, BQ_PEAK},
    {5800, .9991f, .10f, 6, BQ_PEAK},
    {9200, .9991f, .10f, 7, BQ_PEAK},
    {7500, .4041f, .10f, 8, BQ_PEAK},
    {10000, .7289f, .25f, 9, BQ_HIGH_SHELF},
};

static void set_identity(float c[5])
{
    c[0] = 1.0f;
    c[1] = c[2] = c[3] = c[4] = 0.0f;
}

static bool bq_coeff(int type, double freq, double gain_db, double q, int rate, float out[5])
{
    set_identity(out);
    if (rate <= 0 || q <= 0.01) return false;
    if (freq < 10.0) freq = 10.0;
    double maxf = 0.45 * (double) rate;
    if (freq > maxf) freq = maxf;
    double A = pow(10.0, gain_db / 40.0);
    double w0 = 2.0 * SHELF_PI * freq / (double) rate;
    double cosw = cos(w0);
    double alpha = sin(w0) / (2.0 * q);
    double b0, b1, b2, a0, a1, a2;
    if (type == BQ_LOW_SHELF) {
        double k = 2.0 * sqrt(A) * alpha;
        b0 = A * ((A + 1.0) - (A - 1.0) * cosw + k);
        b1 = 2.0 * A * ((A - 1.0) - (A + 1.0) * cosw);
        b2 = A * ((A + 1.0) - (A - 1.0) * cosw - k);
        a0 = (A + 1.0) + (A - 1.0) * cosw + k;
        a1 = -2.0 * ((A - 1.0) + (A + 1.0) * cosw);
        a2 = (A + 1.0) + (A - 1.0) * cosw - k;
    } else if (type == BQ_HIGH_SHELF) {
        double k = 2.0 * sqrt(A) * alpha;
        b0 = A * ((A + 1.0) + (A - 1.0) * cosw + k);
        b1 = -2.0 * A * ((A - 1.0) + (A + 1.0) * cosw);
        b2 = A * ((A + 1.0) + (A - 1.0) * cosw - k);
        a0 = (A + 1.0) - (A - 1.0) * cosw + k;
        a1 = 2.0 * ((A - 1.0) - (A + 1.0) * cosw);
        a2 = (A + 1.0) - (A - 1.0) * cosw - k;
    } else {
        b0 = 1.0 + alpha * A;
        b1 = -2.0 * cosw;
        b2 = 1.0 - alpha * A;
        a0 = 1.0 + alpha / A;
        a1 = -2.0 * cosw;
        a2 = 1.0 - alpha / A;
    }
    if (fabs(a0) < 1e-12) return false;
    out[0] = (float) (b0 / a0);
    out[1] = (float) (b1 / a0);
    out[2] = (float) (b2 / a0);
    out[3] = (float) (a1 / a0);
    out[4] = (float) (a2 / a0);
    return true;
}

static inline float bq_process(const float c[5], float * z1, float * z2, float x)
{
    float y = c[0] * x + *z1;
    *z1 = c[1] * x - c[3] * y + *z2;
    *z2 = c[2] * x - c[4] * y;
    return y;
}

static double band_response_db(const float c[5], double freq, int rate)
{
    double w = 2.0 * SHELF_PI * freq / (double) rate;
    double cw = cos(w), sw = sin(w);
    double nr = c[0] + c[1] * cw + c[2] * cos(2.0 * w);
    double ni = -c[1] * sw - c[2] * sin(2.0 * w);
    double dr = 1.0 + c[3] * cw + c[4] * cos(2.0 * w);
    double di = -c[3] * sw - c[4] * sin(2.0 * w);
    double n = nr * nr + ni * ni;
    double d = dr * dr + di * di;
    if (n < 1e-30) n = 1e-30;
    if (d < 1e-30) d = 1e-30;
    return 10.0 * log10(n / d);
}

/* Ported MSEB response compensation: find a headroom offset that keeps the
 * weighted positive/negative response area balanced so cascaded shelves do not
 * clip before the limiter. */
static float mseb_compensation_gain(const shelf_dsp_t * dsp)
{
    float response[64];
    float weights[64];
    bool any = false;
    for (int f = 0; f < 64; f++) {
        double freq = 20.0 * pow(10.0, 3.0 * (double) f / 63.0);
        double sum = 0.0;
        for (int b = 0; b < SHELF_DSP_MSEB_FILTERS; b++) {
            if (!dsp->mseb_filter[b]) continue;
            any = true;
            sum += band_response_db(dsp->mseb_coeff[b], freq, dsp->rate);
        }
        response[f] = (float) sum;
        weights[f] = f < 15 ? 1.0f + (float) f / 14.0f
                            : 0.5f + ((float) (63 - f) / 48.0f) * 1.5f;
    }
    if (!any) return 1.0f;
    float low = -100.0f, high = 100.0f, mid = 0.0f;
    for (int n = 0; n < 8; n++) {
        mid = (low + high) * 0.5f;
        float positive = 0.0f, negative = 0.0f;
        for (int f = 0; f < 64; f++) {
            float weighted = (response[f] + mid) * weights[f];
            if (weighted > 0.0f) positive += weighted;
            else negative -= weighted;
        }
        if (negative < 1e-6f || positive / negative > 0.2f) high = mid;
        else low = mid;
    }
    return powf(10.0f, mid / 20.0f);
}

static bool cfg_any_graphic(const shelf_eq_config_t * cfg)
{
    if (!cfg || !cfg->enabled || cfg->tone_mode != SHELF_TONE_GRAPHIC) return false;
    for (int b = 0; b < SHELF_EQ_BANDS; b++)
        if (cfg->gain_db[b] != 0) return true;
    return false;
}

static bool cfg_any_peq(const shelf_eq_config_t * cfg)
{
    if (!cfg || !cfg->peq_enabled || cfg->tone_mode != SHELF_TONE_PEQ) return false;
    for (int b = 0; b < SHELF_PEQ_BANDS; b++)
        if (cfg->peq[b].enabled && fabsf(cfg->peq[b].gain_db) > 0.01f) return true;
    return false;
}

static bool cfg_any_mseb(const shelf_eq_config_t * cfg)
{
    if (!cfg || !cfg->mseb_enabled || cfg->tone_mode != SHELF_TONE_MSEB) return false;
    for (int i = 0; i < SHELF_MSEB_CONTROLS; i++)
        if (cfg->mseb[i] != 0) return true;
    return false;
}

static unsigned int angle_delay_us(int angle)
{
    switch (angle) {
    case 30: return 261;
    case 45: return 381;
    case 60: return 488;
    case 90: return 655;
    default: return 0;
    }
}

void shelf_dsp_init(shelf_dsp_t * dsp, int rate, const shelf_eq_config_t * cfg)
{
    if (!dsp) return;
    memset(dsp, 0, sizeof(*dsp));
    dsp->rate = rate;
    dsp->limiter_gain = 1.0f;
    dsp->release = SHELF_RELEASE;
    dsp->tone_stage = -1;
    dsp->width = 1.0f;
    for (int b = 0; b < SHELF_EQ_BANDS; b++) set_identity(dsp->graphic_coeff[b]);
    for (int b = 0; b < SHELF_PEQ_BANDS; b++) set_identity(dsp->peq_coeff[b]);
    for (int b = 0; b < SHELF_DSP_MSEB_FILTERS; b++) set_identity(dsp->mseb_coeff[b]);
    for (int b = 0; b < 2; b++) set_identity(dsp->anti_coeff[b]);
    dsp->cf_alpha = (float) (1.0 - exp(-2.0 * SHELF_PI * 700.0 / (double) (rate > 0 ? rate : 48000)));
    dsp->cf_primed = false;
    shelf_dsp_configure(dsp, cfg);
}

void shelf_dsp_configure(shelf_dsp_t * dsp, const shelf_eq_config_t * cfg)
{
    if (!dsp) return;
    if (!cfg) {
        dsp->active = false;
        dsp->graphic_active = dsp->peq_active = dsp->mseb_active = false;
        dsp->anti_active = dsp->bass_active = dsp->haas_active = false;
        dsp->crossfeed_active = dsp->width_active = false;
        return;
    }
    int rate = dsp->rate > 0 ? dsp->rate : 48000;
    int tone_stage = 0; /* 0 none, 1 graphic, 2 peq, 3 mseb */
    dsp->graphic_active = false;
    dsp->peq_active = false;
    dsp->mseb_active = false;
    dsp->graphic_preamp = 1.0f;
    dsp->peq_preamp = 1.0f;
    dsp->mseb_gain = 1.0f;

    /* ---- selected tone stage ---- */
    if (cfg_any_graphic(cfg)) {
        tone_stage = 1;
        int max_gain = 0;
        for (int b = 0; b < SHELF_EQ_BANDS; b++) {
            int gain_db = cfg->gain_db[b];
            if (gain_db > max_gain) max_gain = gain_db;
            int freq = shelf_eq_frequency_hz(b);
            dsp->graphic_band[b] = false;
            set_identity(dsp->graphic_coeff[b]);
            if (gain_db == 0 || freq <= 0) continue;
            if (bq_coeff(BQ_PEAK, (double) freq, (double) gain_db, SHELF_PEAK_Q, rate,
                         dsp->graphic_coeff[b]))
                dsp->graphic_band[b] = true;
        }
        float preamp_db = max_gain > 0 ? -((float) max_gain) * 0.5f : 0.0f;
        dsp->graphic_preamp = powf(10.0f, preamp_db / 20.0f);
        dsp->graphic_active = true;
    }
    if (cfg_any_peq(cfg)) {
        tone_stage = 2;
        for (int b = 0; b < SHELF_PEQ_BANDS; b++) {
            const shelf_peq_band_t * pb = &cfg->peq[b];
            dsp->peq_band[b] = false;
            set_identity(dsp->peq_coeff[b]);
            if (!pb->enabled || fabsf(pb->gain_db) < 0.01f) continue;
            int type = pb->type == SHELF_PEQ_TYPE_LOW_SHELF ? BQ_LOW_SHELF :
                       pb->type == SHELF_PEQ_TYPE_HIGH_SHELF ? BQ_HIGH_SHELF : BQ_PEAK;
            if (bq_coeff(type, (double) pb->freq_hz, (double) pb->gain_db,
                         (double) pb->q, rate, dsp->peq_coeff[b]))
                dsp->peq_band[b] = true;
        }
        float preamp_db = cfg->peq_preamp_db;
        if (preamp_db < -12.0f) preamp_db = -12.0f;
        if (preamp_db > 12.0f) preamp_db = 12.0f;
        dsp->peq_preamp = powf(10.0f, preamp_db / 20.0f);
        dsp->peq_active = true;
    }
    if (cfg_any_mseb(cfg)) {
        tone_stage = 3;
        for (int b = 0; b < SHELF_DSP_MSEB_FILTERS; b++) {
            const mseb_spec_t * sp = &mseb_specs[b];
            int value = cfg->mseb[sp->control];
            if (value < -100) value = -100;
            if (value > 100) value = 100;
            dsp->mseb_filter[b] = false;
            set_identity(dsp->mseb_coeff[b]);
            if (value == 0) continue;
            float gain_db = (float) ((float) value * sp->gain);
            int type = sp->type == BQ_LOW_SHELF ? BQ_LOW_SHELF :
                       sp->type == BQ_HIGH_SHELF ? BQ_HIGH_SHELF : BQ_PEAK;
            if (bq_coeff(type, sp->hz, (double) gain_db, (double) sp->q, rate,
                         dsp->mseb_coeff[b]))
                dsp->mseb_filter[b] = true;
        }
        dsp->mseb_gain = mseb_compensation_gain(dsp);
        dsp->mseb_active = true;
    }
    if (dsp->tone_stage != tone_stage) {
        memset(dsp->graphic_z1, 0, sizeof(dsp->graphic_z1));
        memset(dsp->graphic_z2, 0, sizeof(dsp->graphic_z2));
        memset(dsp->peq_z1, 0, sizeof(dsp->peq_z1));
        memset(dsp->peq_z2, 0, sizeof(dsp->peq_z2));
        memset(dsp->mseb_z1, 0, sizeof(dsp->mseb_z1));
        memset(dsp->mseb_z2, 0, sizeof(dsp->mseb_z2));
        dsp->tone_stage = tone_stage;
    }

    /* ---- anti-fatigue ---- */
    int anti_level = cfg->anti_enabled ? cfg->anti_level : 0;
    if (anti_level < 0) anti_level = 0;
    if (anti_level > 100) anti_level = 100;
    bool was_anti = dsp->anti_active;
    dsp->anti_active = anti_level > 0;
    dsp->anti_band[0] = dsp->anti_band[1] = false;
    set_identity(dsp->anti_coeff[0]);
    set_identity(dsp->anti_coeff[1]);
    if (dsp->anti_active) {
        float amount = (float) anti_level / 100.0f;
        dsp->anti_band[0] = bq_coeff(BQ_PEAK, 3150.0, -3.5 * amount, 0.90, rate,
                                     dsp->anti_coeff[0]);
        dsp->anti_band[1] = bq_coeff(BQ_HIGH_SHELF, 8500.0, -1.8 * amount, 0.70, rate,
                                     dsp->anti_coeff[1]);
    }
    if (dsp->anti_active && !was_anti) {
        memset(dsp->anti_z1, 0, sizeof(dsp->anti_z1));
        memset(dsp->anti_z2, 0, sizeof(dsp->anti_z2));
    }

    /* ---- perceptual bass harmonics ---- */
    int bass_level = cfg->bass_enabled ? cfg->bass_level : 0;
    if (bass_level < 0) bass_level = 0;
    if (bass_level > 100) bass_level = 100;
    bool was_bass = dsp->bass_active;
    dsp->bass_active = bass_level > 0;
    dsp->bass_amount = (float) bass_level / 100.0f;
    if (dsp->bass_active) {
        double lp_hz = 160.0;
        if (lp_hz > (double) rate * 0.2) lp_hz = (double) rate * 0.2;
        dsp->bass_alpha = (float) (1.0 - exp(-2.0 * SHELF_PI * lp_hz / (double) rate));
        if (!was_bass)
            dsp->bass_lp[0] = dsp->bass_lp[1] = 0.0f;
    }

    /* ---- Haas surround ---- */
    int haas_level = cfg->haas_enabled ? cfg->haas_level : 0;
    if (haas_level < 0) haas_level = 0;
    if (haas_level > 100) haas_level = 100;
    bool was_haas = dsp->haas_active;
    dsp->haas_active = haas_level > 0;
    dsp->haas_amount = (float) haas_level / 100.0f * 0.55f;
    if (dsp->haas_active) {
        double delay_ms = 10.0 + (double) haas_level / 100.0 * 8.0;
        unsigned int delay = (unsigned int) ((double) rate * delay_ms / 1000.0 + 0.5);
        if (delay >= SHELF_DSP_HAAS_RING) delay = SHELF_DSP_HAAS_RING - 2;
        dsp->haas_delay = delay;
        if (!was_haas) {
            memset(dsp->haas_ring, 0, sizeof(dsp->haas_ring));
            dsp->haas_write = 0;
        }
    }

    /* ---- crossfeed ---- */
    float cf = cfg->crossfeed_enabled ? cfg->crossfeed : 0.0f;
    if (cf < 0.0f) cf = 0.0f;
    if (cf > 1.0f) cf = 1.0f;
    bool was_cf = dsp->crossfeed_active;
    dsp->crossfeed_active = cf > 0.0005f;
    dsp->cf_k = cf * 0.30f;
    dsp->cf_tap = (unsigned int) ((float) angle_delay_us(cfg->crossfeed_angle) *
                                  (float) rate / 1000000.0f + 0.5f);
    if (dsp->cf_tap >= SHELF_DSP_CROSSFEED_RING - 1)
        dsp->cf_tap = SHELF_DSP_CROSSFEED_RING - 1;
    if (!dsp->crossfeed_active || !was_cf)
        dsp->cf_primed = false;

    /* ---- stereo width ---- */
    float width = cfg->width_enabled ? cfg->width : 1.0f;
    if (width < 0.0f) width = 0.0f;
    if (width > 2.0f) width = 2.0f;
    dsp->width = width;
    dsp->width_active = fabsf(width - 1.0f) > 0.001f;

    dsp->active = dsp->graphic_active || dsp->peq_active || dsp->mseb_active ||
                  dsp->anti_active || dsp->bass_active || dsp->haas_active ||
                  dsp->crossfeed_active || dsp->width_active;
}

void shelf_dsp_process(shelf_dsp_t * dsp, int16_t * interleaved, uint32_t frames)
{
    if (!dsp || !interleaved || frames == 0 || !dsp->active) return;

    float gain = dsp->limiter_gain;
    const float release = dsp->release;
    const float tone_preamp = dsp->graphic_active ? dsp->graphic_preamp :
                              dsp->peq_active ? dsp->peq_preamp : 1.0f;
    const float mseb_gain = dsp->mseb_active ? dsp->mseb_gain : 1.0f;

    for (uint32_t i = 0; i < frames; i++) {
        float l = (float) interleaved[i * 2] * (1.0f / 32768.0f);
        float r = (float) interleaved[i * 2 + 1] * (1.0f / 32768.0f);

        if (dsp->graphic_active) {
            for (int b = 0; b < SHELF_EQ_BANDS; b++) {
                if (!dsp->graphic_band[b]) continue;
                l = bq_process(dsp->graphic_coeff[b], &dsp->graphic_z1[0][b],
                               &dsp->graphic_z2[0][b], l);
                r = bq_process(dsp->graphic_coeff[b], &dsp->graphic_z1[1][b],
                               &dsp->graphic_z2[1][b], r);
            }
            l *= tone_preamp;
            r *= tone_preamp;
        } else if (dsp->peq_active) {
            for (int b = 0; b < SHELF_PEQ_BANDS; b++) {
                if (!dsp->peq_band[b]) continue;
                l = bq_process(dsp->peq_coeff[b], &dsp->peq_z1[0][b],
                               &dsp->peq_z2[0][b], l);
                r = bq_process(dsp->peq_coeff[b], &dsp->peq_z1[1][b],
                               &dsp->peq_z2[1][b], r);
            }
            l *= tone_preamp;
            r *= tone_preamp;
        } else if (dsp->mseb_active) {
            l *= mseb_gain;
            r *= mseb_gain;
            for (int b = 0; b < SHELF_DSP_MSEB_FILTERS; b++) {
                if (!dsp->mseb_filter[b]) continue;
                l = bq_process(dsp->mseb_coeff[b], &dsp->mseb_z1[0][b],
                               &dsp->mseb_z2[0][b], l);
                r = bq_process(dsp->mseb_coeff[b], &dsp->mseb_z1[1][b],
                               &dsp->mseb_z2[1][b], r);
            }
        }

        if (dsp->anti_active) {
            for (int b = 0; b < 2; b++) {
                if (!dsp->anti_band[b]) continue;
                l = bq_process(dsp->anti_coeff[b], &dsp->anti_z1[0][b],
                               &dsp->anti_z2[0][b], l);
                r = bq_process(dsp->anti_coeff[b], &dsp->anti_z1[1][b],
                               &dsp->anti_z2[1][b], r);
            }
        }

        if (dsp->bass_active) {
            float a = dsp->bass_alpha;
            float low_l = dsp->bass_lp[0] + a * (l - dsp->bass_lp[0]);
            float low_r = dsp->bass_lp[1] + a * (r - dsp->bass_lp[1]);
            dsp->bass_lp[0] = low_l;
            dsp->bass_lp[1] = low_r;
            float amt = dsp->bass_amount;
            l += amt * (0.25f * low_l + 1.2f * low_l * fabsf(low_l));
            r += amt * (0.25f * low_r + 1.2f * low_r * fabsf(low_r));
        }

        if (dsp->haas_active) {
            unsigned int w = dsp->haas_write & (SHELF_DSP_HAAS_RING - 1);
            dsp->haas_ring[0][w] = l;
            dsp->haas_ring[1][w] = r;
            unsigned int rd = (dsp->haas_write - dsp->haas_delay) & (SHELF_DSP_HAAS_RING - 1);
            float dl = dsp->haas_ring[0][rd];
            float dr = dsp->haas_ring[1][rd];
            l += dsp->haas_amount * dr;
            r += dsp->haas_amount * dl;
            dsp->haas_write++;
        }

        if (dsp->crossfeed_active) {
            float alpha = dsp->cf_alpha;
            if (!dsp->cf_primed) {
                dsp->cf_lp[0] = l;
                dsp->cf_lp[1] = r;
                for (unsigned int k = 0; k < SHELF_DSP_CROSSFEED_RING; k++) {
                    dsp->cf_ring[0][k] = l;
                    dsp->cf_ring[1][k] = r;
                }
                dsp->cf_write = 0;
                dsp->cf_primed = true;
            } else {
                dsp->cf_lp[0] += alpha * (l - dsp->cf_lp[0]);
                dsp->cf_lp[1] += alpha * (r - dsp->cf_lp[1]);
            }
            unsigned int w = dsp->cf_write & (SHELF_DSP_CROSSFEED_RING - 1);
            dsp->cf_ring[0][w] = dsp->cf_lp[0];
            dsp->cf_ring[1][w] = dsp->cf_lp[1];
            unsigned int rd = (dsp->cf_write - dsp->cf_tap) & (SHELF_DSP_CROSSFEED_RING - 1);
            float lp_right = dsp->cf_ring[1][rd];
            float lp_left = dsp->cf_ring[0][rd];
            float yl = l + dsp->cf_k * (lp_right - dsp->cf_lp[0]);
            float yr = r + dsp->cf_k * (lp_left - dsp->cf_lp[1]);
            l = yl;
            r = yr;
            dsp->cf_write++;
        }

        if (dsp->width_active) {
            float mid = (l + r) * 0.5f;
            float side = (l - r) * dsp->width * 0.5f;
            l = mid + side;
            r = mid - side;
        }

        float peak = fmaxf(fabsf(l), fabsf(r));
        if (peak > SHELF_LIMIT) {
            float target = SHELF_LIMIT / peak;
            if (target < gain) gain = target;
        } else if (gain < 1.0f) {
            gain += (1.0f - gain) * release;
            if (gain > 1.0f) gain = 1.0f;
        }
        l *= gain;
        r *= gain;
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
