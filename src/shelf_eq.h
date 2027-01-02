#ifndef SHELF_EQ_H
#define SHELF_EQ_H

#include <stdbool.h>

#define SHELF_EQ_BANDS 10
#define SHELF_EQ_BAND_MIN_DB (-12)
#define SHELF_EQ_BAND_MAX_DB 12
#define SHELF_EQ_PRESET_COUNT 8

#define SHELF_TONE_GRAPHIC 0
#define SHELF_TONE_PEQ 1
#define SHELF_TONE_MSEB 2

#define SHELF_PEQ_BANDS 10
#define SHELF_PEQ_TYPE_PEAK 0
#define SHELF_PEQ_TYPE_LOW_SHELF 1
#define SHELF_PEQ_TYPE_HIGH_SHELF 2

#define SHELF_MSEB_CONTROLS 10

typedef struct {
    int freq_hz;
    float gain_db;
    float q;
    int type;
    bool enabled;
} shelf_peq_band_t;

/* User-facing audio settings: graphic EQ, parametric EQ, MSEB tone shaping,
 * stereo width, headphone crossfeed, Haas surround, perceptual bass,
 * anti-fatigue tone shaping and track fade in/out. */
typedef struct {
    bool enabled;
    int preset;
    int gain_db[SHELF_EQ_BANDS];

    int tone_mode;                    /* SHELF_TONE_* */
    bool peq_enabled;
    float peq_preamp_db;
    shelf_peq_band_t peq[SHELF_PEQ_BANDS];
    bool mseb_enabled;
    int mseb[SHELF_MSEB_CONTROLS];    /* -100..100 */

    bool width_enabled;
    float width;                      /* 0.0..2.0, neutral 1.0 */
    bool crossfeed_enabled;
    float crossfeed;                  /* 0.0..1.0 */
    int crossfeed_angle;              /* 0/30/45/60/90 degrees */
    bool bass_enabled;
    int bass_level;                   /* 0..100 */
    bool haas_enabled;
    int haas_level;                   /* 0..100 */
    bool anti_enabled;
    int anti_level;                   /* 0..100 */
    bool fade_enabled;
    int fade_ms;                      /* legacy alias, 0..10000 */
    int fade_in_ms;                   /* 0..10000 */
    int fade_out_ms;                  /* 0..10000 */
    int fade_overlap_ms;              /* 0..10000 (0 = sequential, >0 = crossfade mix) */
    bool fade_on_auto;                /* trigger on automatic track advance */
    bool fade_on_manual;              /* trigger on manual next/prev/pick skip */
    bool fade_on_pause;               /* soft ~240ms fade on pause/resume */
    bool fade_skip_album;             /* skip crossfade on consecutive same-album auto-next */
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
