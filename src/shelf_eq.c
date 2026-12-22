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

void shelf_eq_defaults(shelf_eq_config_t * cfg)
{
    if (!cfg) return;
    memset(cfg, 0, sizeof(*cfg));
    cfg->enabled = true;
    cfg->preset = 0;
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
