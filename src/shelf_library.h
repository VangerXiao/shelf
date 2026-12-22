#ifndef SHELF_LIBRARY_H
#define SHELF_LIBRARY_H

#include "shelf_tags.h"

#include <stdbool.h>

#define SHELF_PATH_LEN 768

typedef struct {
    char path[SHELF_PATH_LEN];
    char format[8];
    uint64_t size;
    int64_t mtime;
    shelf_tags_t tags;
    uint64_t start_ms;  /* CUE virtual track range inside path */
    uint64_t end_ms;
    bool cue;
} shelf_track_t;

typedef struct {
    shelf_track_t * tracks;
    int count;
} shelf_library_t;

/* Scans the music roots (the card's Music folder and .Firmware/shelf/music)
 * using a persistent cache next to the Shelf payload. The returned array is
 * sorted for browsing and playback. */
bool shelf_library_scan(shelf_library_t * library);

void shelf_library_free(shelf_library_t * library);

#endif
