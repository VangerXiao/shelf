#ifndef SHELF_AIRPLAY_H
#define SHELF_AIRPLAY_H

#include <stdbool.h>

/* AirPlay 1 / RAOP receiver using the stock /usr/bin/shairport binary.
 * shairport writes 44.1 kHz interleaved s16le stereo PCM to a FIFO; the bridge
 * thread forwards it to shelf-audiod through the normal PCM stream API. */
bool shelf_airplay_start(const char * device_name);
void shelf_airplay_stop(void);
bool shelf_airplay_is_active(void);
bool shelf_airplay_is_ready(void);
bool shelf_airplay_is_streaming(void);
void shelf_airplay_poll(void);
#ifdef HOST_PREVIEW
void shelf_airplay_preview_set(bool active, bool ready, bool streaming);
#endif

#endif
