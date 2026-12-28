#ifndef SHELF_AIRPLAY_H
#define SHELF_AIRPLAY_H

#include <stdbool.h>
#include <stdint.h>

/* AirPlay 1 / RAOP receiver using the stock /usr/bin/shairport binary.
 * shairport writes 44.1 kHz interleaved s16le stereo PCM to a FIFO and
 * live metadata + artwork to /tmp/airplay_meta/now_playing. */

typedef struct {
    bool active;
    bool ready;
    bool streaming;
    char title[256];
    char artist[256];
    char album[256];
    char cover_path[512];
    uint64_t position_ms;
    uint64_t duration_ms;
    unsigned int seq; /* increments on any metadata / cover / state change */
} shelf_airplay_state_t;

bool shelf_airplay_start(const char * device_name);
void shelf_airplay_stop(void);
bool shelf_airplay_is_active(void);
bool shelf_airplay_is_ready(void);
bool shelf_airplay_is_streaming(void);
void shelf_airplay_get_state(shelf_airplay_state_t * out);
void shelf_airplay_suspend_audio(void);
void shelf_airplay_poll(void);
#ifdef HOST_PREVIEW
void shelf_airplay_preview_set(bool active, bool ready, bool streaming);
void shelf_airplay_preview_set_meta(const char * title, const char * artist,
                                    const char * album, const char * cover_path,
                                    uint64_t pos_ms, uint64_t dur_ms);
#endif

#endif
