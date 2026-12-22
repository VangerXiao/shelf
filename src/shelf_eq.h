#ifndef SHELF_EQ_H
#define SHELF_EQ_H

#include <stdbool.h>

#define SHELF_EQ_BANDS 10
#define SHELF_EQ_BAND_MIN_DB (-12)
#define SHELF_EQ_BAND_MAX_DB 12
#define SHELF_EQ_PRESET_COUNT 8

/* User-facing EQ settings. Preset is 0..SHELF_EQ_PRESET_COUNT-1, or -1 when
 * one of the bands has been edited by hand. */
typedef struct {
    bool enabled;
    int preset;
    int gain_db[SHELF_EQ_BANDS];
} shelf_eq_config_t;

void shelf_eq_defaults(shelf_eq_config_t * cfg);
bool shelf_eq_set_preset(shelf_eq_config_t * cfg, int preset);
int shelf_eq_preset_count(void);
const char * shelf_eq_preset_name(int preset);
int shelf_eq_frequency_hz(int band);
bool shelf_eq_bands_match_preset(const shelf_eq_config_t * cfg, int preset);

/* Load/save the plain key=value file (audio.cfg on the card,
 * shelf-audiod.eq on tmpfs). Missing or malformed input falls back to
 * defaults. */
bool shelf_eq_load(const char * path, shelf_eq_config_t * cfg);
bool shelf_eq_save(const char * path, const shelf_eq_config_t * cfg);

#endif
