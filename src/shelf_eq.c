#include "shelf_eq.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

static const char * const preset_names[SHELF_EQ_PRESET_COUNT] = {
    "平直", "流行", "摇滚", "爵士", "古典", "人声", "低音增强", "高音增强"
};

/* ISO graphic-EQ centre frequencies, low to high. */
static const int band_hz[SHELF_EQ_BANDS] = {
    31, 62, 125, 250, 500, 1000, 2000, 4000, 8000, 16000
};

static const int preset_gain_db[SHELF_EQ_PRESET_COUNT][SHELF_EQ_BANDS] = {
    { 0, 0, 0, 0, 0, 0, 0, 0, 0, 0 },                 /* flat */
    { -2, -1, 0, 2, 3, 2, 0, -1, -2, -2 },             /* pop */
    { 5, 4, 3, 2, 1, 0, 1, 2, 3, 4 },                  /* rock */
    { 3, 2, 1, 0, -1, -1, 0, 1, 2, 3 },                /* jazz */
    { 3, 2, 1, 0, 0, 0, 0, 1, 2, 3 },                  /* classical */
    { -2, -1, 0, 1, 3, 4, 3, 2, 0, -1 },               /* vocal */
    { 8, 7, 6, 4, 2, 0, 0, 0, 0, 0 },                  /* bass boost */
    { 0, 0, 0, 0, 0, 1, 2, 4, 6, 7 },                  /* treble boost */
};

static int clamp_gain(int db)
{
    if (db < SHELF_EQ_BAND_MIN_DB) return SHELF_EQ_BAND_MIN_DB;
    if (db > SHELF_EQ_BAND_MAX_DB) return SHELF_EQ_BAND_MAX_DB;
    return db;
}

static int clamp_int(int v, int lo, int hi)
{
    if (v < lo) return lo;
    if (v > hi) return hi;
    return v;
}

static float clamp_float(float v, float lo, float hi)
{
    if (v < lo) return lo;
    if (v > hi) return hi;
    return v;
}

static const struct {
    int freq_hz;
    int type;
    float q;
} peq_defaults[SHELF_PEQ_BANDS] = {
    {31, SHELF_PEQ_TYPE_LOW_SHELF, 0.70f},
    {62, SHELF_PEQ_TYPE_PEAK, 0.70f},
    {125, SHELF_PEQ_TYPE_PEAK, 0.70f},
    {250, SHELF_PEQ_TYPE_PEAK, 0.70f},
    {500, SHELF_PEQ_TYPE_PEAK, 0.70f},
    {1000, SHELF_PEQ_TYPE_PEAK, 0.70f},
    {2000, SHELF_PEQ_TYPE_PEAK, 0.70f},
    {4000, SHELF_PEQ_TYPE_PEAK, 0.70f},
    {8000, SHELF_PEQ_TYPE_PEAK, 0.70f},
    {16000, SHELF_PEQ_TYPE_HIGH_SHELF, 0.70f},
};

void shelf_eq_defaults(shelf_eq_config_t * cfg)
{
    if (!cfg) return;
    memset(cfg, 0, sizeof(*cfg));
    cfg->enabled = false;
    cfg->preset = 0;
    cfg->tone_mode = SHELF_TONE_GRAPHIC;
    cfg->peq_enabled = false;
    cfg->peq_preamp_db = 0.0f;
    for (int i = 0; i < SHELF_PEQ_BANDS; i++) {
        cfg->peq[i].freq_hz = peq_defaults[i].freq_hz;
        cfg->peq[i].type = peq_defaults[i].type;
        cfg->peq[i].q = peq_defaults[i].q;
        cfg->peq[i].gain_db = 0.0f;
        cfg->peq[i].enabled = true;
    }
    cfg->mseb_enabled = false;
    cfg->width_enabled = false;
    cfg->width = 1.30f;
    cfg->crossfeed_enabled = false;
    cfg->crossfeed = 0.65f;
    cfg->crossfeed_angle = 30;
    cfg->bass_enabled = false;
    cfg->bass_level = 50;
    cfg->haas_enabled = false;
    cfg->haas_level = 50;
    cfg->anti_enabled = false;
    cfg->anti_level = 50;
    cfg->fade_enabled = false;
    cfg->fade_ms = 3000;
    cfg->fade_in_ms = 2000;
    cfg->fade_out_ms = 3000;
    cfg->fade_overlap_ms = 3000;
    cfg->fade_on_auto = true;
    cfg->fade_on_manual = true;
    cfg->fade_on_pause = true;
    cfg->fade_skip_album = true;
}

bool shelf_eq_set_preset(shelf_eq_config_t * cfg, int preset)
{
    if (!cfg || preset < 0 || preset >= SHELF_EQ_PRESET_COUNT) return false;
    cfg->preset = preset;
    for (int i = 0; i < SHELF_EQ_BANDS; i++)
        cfg->gain_db[i] = preset_gain_db[preset][i];
    return true;
}

int shelf_eq_preset_count(void)
{
    return SHELF_EQ_PRESET_COUNT;
}

const char * shelf_eq_preset_name(int preset)
{
    if (preset < 0 || preset >= SHELF_EQ_PRESET_COUNT) return "自定义";
    return preset_names[preset];
}

int shelf_eq_frequency_hz(int band)
{
    if (band < 0 || band >= SHELF_EQ_BANDS) return 0;
    return band_hz[band];
}

bool shelf_eq_bands_match_preset(const shelf_eq_config_t * cfg, int preset)
{
    if (!cfg || preset < 0 || preset >= SHELF_EQ_PRESET_COUNT) return false;
    for (int i = 0; i < SHELF_EQ_BANDS; i++)
        if (cfg->gain_db[i] != preset_gain_db[preset][i]) return false;
    return true;
}

bool shelf_eq_load(const char * path, shelf_eq_config_t * cfg)
{
    if (!cfg) return false;
    shelf_eq_defaults(cfg);
    if (!path) return false;
    FILE * f = fopen(path, "rb");
    if (!f) return false;

    char line[256];
    bool loaded = false;
    while (fgets(line, sizeof(line), f)) {
        char * nl = strpbrk(line, "\r\n");
        if (nl) *nl = '\0';
        if (!line[0] || line[0] == '#') continue;
        char * eq = strchr(line, '=');
        if (!eq) continue;
        *eq = '\0';
        char * key = line;
        char * val = eq + 1;
        if (strcmp(key, "enabled") == 0) {
            cfg->enabled = atoi(val) != 0;
            loaded = true;
        } else if (strcmp(key, "preset") == 0) {
            int p = atoi(val);
            if (p < 0 || p >= SHELF_EQ_PRESET_COUNT) p = -1;
            cfg->preset = p;
            loaded = true;
        } else if (strncmp(key, "band", 4) == 0 && key[4] >= '0' && key[4] <= '9' && key[5] == '\0') {
            int band = key[4] - '0';
            if (band >= 0 && band < SHELF_EQ_BANDS) {
                cfg->gain_db[band] = clamp_gain(atoi(val));
                loaded = true;
            }
        } else if (strcmp(key, "tone_mode") == 0) {
            cfg->tone_mode = clamp_int(atoi(val), 0, 2);
        } else if (strcmp(key, "peq_enabled") == 0) {
            cfg->peq_enabled = atoi(val) != 0;
        } else if (strcmp(key, "peq_preamp") == 0) {
            cfg->peq_preamp_db = clamp_float((float) atof(val), -12.0f, 12.0f);
        } else if (strncmp(key, "peq", 3) == 0 && key[3] >= '0' && key[3] <= '9' && key[4] == '_') {
            int band = key[3] - '0';
            const char * field = key + 5;
            if (band >= 0 && band < SHELF_PEQ_BANDS) {
                shelf_peq_band_t * b = &cfg->peq[band];
                if (strcmp(field, "enabled") == 0) b->enabled = atoi(val) != 0;
                else if (strcmp(field, "type") == 0)
                    b->type = clamp_int(atoi(val), 0, 2);
                else if (strcmp(field, "freq") == 0)
                    b->freq_hz = clamp_int(atoi(val), 20, 20000);
                else if (strcmp(field, "gain") == 0)
                    b->gain_db = clamp_float((float) atof(val), -12.0f, 12.0f);
                else if (strcmp(field, "q") == 0)
                    b->q = clamp_float((float) atof(val), 0.2f, 6.0f);
            }
        } else if (strcmp(key, "mseb_enabled") == 0) {
            cfg->mseb_enabled = atoi(val) != 0;
        } else if (strncmp(key, "mseb", 4) == 0 && key[4] >= '0' && key[4] <= '9' && key[5] == '\0') {
            int idx = key[4] - '0';
            if (idx >= 0 && idx < SHELF_MSEB_CONTROLS)
                cfg->mseb[idx] = clamp_int(atoi(val), -100, 100);
        } else if (strcmp(key, "width_enabled") == 0) {
            cfg->width_enabled = atoi(val) != 0;
        } else if (strcmp(key, "width") == 0) {
            cfg->width = clamp_float((float) atof(val), 0.0f, 2.0f);
        } else if (strcmp(key, "crossfeed_enabled") == 0) {
            cfg->crossfeed_enabled = atoi(val) != 0;
        } else if (strcmp(key, "crossfeed") == 0) {
            cfg->crossfeed = clamp_float((float) atof(val), 0.0f, 1.0f);
        } else if (strcmp(key, "crossfeed_angle") == 0) {
            int a = atoi(val);
            if (a != 0 && a != 30 && a != 45 && a != 60 && a != 90) a = 0;
            cfg->crossfeed_angle = a;
        } else if (strcmp(key, "bass_enabled") == 0) {
            cfg->bass_enabled = atoi(val) != 0;
        } else if (strcmp(key, "bass_level") == 0) {
            cfg->bass_level = clamp_int(atoi(val), 0, 100);
        } else if (strcmp(key, "haas_enabled") == 0) {
            cfg->haas_enabled = atoi(val) != 0;
        } else if (strcmp(key, "haas_level") == 0) {
            cfg->haas_level = clamp_int(atoi(val), 0, 100);
        } else if (strcmp(key, "anti_enabled") == 0) {
            cfg->anti_enabled = atoi(val) != 0;
        } else if (strcmp(key, "anti_level") == 0) {
            cfg->anti_level = clamp_int(atoi(val), 0, 100);
        } else if (strcmp(key, "fade_enabled") == 0) {
            cfg->fade_enabled = atoi(val) != 0;
        } else if (strcmp(key, "fade_ms") == 0) {
            cfg->fade_ms = clamp_int(atoi(val), 0, 10000);
        } else if (strcmp(key, "fade_in_ms") == 0) {
            cfg->fade_in_ms = clamp_int(atoi(val), 0, 10000);
        } else if (strcmp(key, "fade_out_ms") == 0) {
            cfg->fade_out_ms = clamp_int(atoi(val), 0, 10000);
        } else if (strcmp(key, "fade_overlap_ms") == 0) {
            cfg->fade_overlap_ms = clamp_int(atoi(val), 0, 10000);
        } else if (strcmp(key, "fade_on_auto") == 0) {
            cfg->fade_on_auto = atoi(val) != 0;
        } else if (strcmp(key, "fade_on_manual") == 0) {
            cfg->fade_on_manual = atoi(val) != 0;
        } else if (strcmp(key, "fade_on_pause") == 0) {
            cfg->fade_on_pause = atoi(val) != 0;
        } else if (strcmp(key, "fade_skip_album") == 0) {
            cfg->fade_skip_album = atoi(val) != 0;
        }
    }
    fclose(f);

    if (!loaded) {
        shelf_eq_defaults(cfg);
        return false;
    }
    if (cfg->preset >= 0 && !shelf_eq_bands_match_preset(cfg, cfg->preset))
        cfg->preset = -1;
    return true;
}

bool shelf_eq_save(const char * path, const shelf_eq_config_t * cfg)
{
    if (!path || !cfg) return false;
    char tmp[1024];
    if (snprintf(tmp, sizeof(tmp), "%s.tmp", path) >= (int) sizeof(tmp)) return false;
    FILE * f = fopen(tmp, "wb");
    if (!f) return false;
    fprintf(f, "# shelf audio\n");
    fprintf(f, "enabled=%d\n", cfg->enabled ? 1 : 0);
    fprintf(f, "preset=%d\n", cfg->preset);
    for (int i = 0; i < SHELF_EQ_BANDS; i++)
        fprintf(f, "band%d=%d\n", i, clamp_gain(cfg->gain_db[i]));
    fprintf(f, "tone_mode=%d\n", clamp_int(cfg->tone_mode, 0, 2));
    fprintf(f, "peq_enabled=%d\n", cfg->peq_enabled ? 1 : 0);
    fprintf(f, "peq_preamp=%.3f\n", (double) clamp_float(cfg->peq_preamp_db, -12.0f, 12.0f));
    for (int i = 0; i < SHELF_PEQ_BANDS; i++) {
        const shelf_peq_band_t * b = &cfg->peq[i];
        fprintf(f, "peq%d_enabled=%d\n", i, b->enabled ? 1 : 0);
        fprintf(f, "peq%d_type=%d\n", i, clamp_int(b->type, 0, 2));
        fprintf(f, "peq%d_freq=%d\n", i, clamp_int(b->freq_hz, 20, 20000));
        fprintf(f, "peq%d_gain=%.3f\n", i, (double) clamp_float(b->gain_db, -12.0f, 12.0f));
        fprintf(f, "peq%d_q=%.3f\n", i, (double) clamp_float(b->q, 0.2f, 6.0f));
    }
    fprintf(f, "mseb_enabled=%d\n", cfg->mseb_enabled ? 1 : 0);
    for (int i = 0; i < SHELF_MSEB_CONTROLS; i++)
        fprintf(f, "mseb%d=%d\n", i, clamp_int(cfg->mseb[i], -100, 100));
    fprintf(f, "width_enabled=%d\n", cfg->width_enabled ? 1 : 0);
    fprintf(f, "width=%.3f\n", (double) clamp_float(cfg->width, 0.0f, 2.0f));
    fprintf(f, "crossfeed_enabled=%d\n", cfg->crossfeed_enabled ? 1 : 0);
    fprintf(f, "crossfeed=%.3f\n", (double) clamp_float(cfg->crossfeed, 0.0f, 1.0f));
    fprintf(f, "crossfeed_angle=%d\n", cfg->crossfeed_angle);
    fprintf(f, "bass_enabled=%d\n", cfg->bass_enabled ? 1 : 0);
    fprintf(f, "bass_level=%d\n", clamp_int(cfg->bass_level, 0, 100));
    fprintf(f, "haas_enabled=%d\n", cfg->haas_enabled ? 1 : 0);
    fprintf(f, "haas_level=%d\n", clamp_int(cfg->haas_level, 0, 100));
    fprintf(f, "anti_enabled=%d\n", cfg->anti_enabled ? 1 : 0);
    fprintf(f, "anti_level=%d\n", clamp_int(cfg->anti_level, 0, 100));
    fprintf(f, "fade_enabled=%d\n", cfg->fade_enabled ? 1 : 0);
    fprintf(f, "fade_ms=%d\n", clamp_int(cfg->fade_ms, 0, 10000));
    fprintf(f, "fade_in_ms=%d\n", clamp_int(cfg->fade_in_ms, 0, 10000));
    fprintf(f, "fade_out_ms=%d\n", clamp_int(cfg->fade_out_ms, 0, 10000));
    fprintf(f, "fade_overlap_ms=%d\n", clamp_int(cfg->fade_overlap_ms, 0, 10000));
    fprintf(f, "fade_on_auto=%d\n", cfg->fade_on_auto ? 1 : 0);
    fprintf(f, "fade_on_manual=%d\n", cfg->fade_on_manual ? 1 : 0);
    fprintf(f, "fade_on_pause=%d\n", cfg->fade_on_pause ? 1 : 0);
    fprintf(f, "fade_skip_album=%d\n", cfg->fade_skip_album ? 1 : 0);
    if (fflush(f) != 0) { fclose(f); unlink(tmp); return false; }
    int fd = fileno(f);
    if (fd >= 0) fsync(fd);
    fclose(f);
    if (rename(tmp, path) != 0) {
        unlink(tmp);
        return false;
    }
    return true;
}
