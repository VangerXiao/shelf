#ifndef SHELF_AUDIO_H
#define SHELF_AUDIO_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "shelf_tags.h"
#include "shelf_eq.h"

/* Files exchanged with the background audio service on tmpfs. */
#define SHELFD_FIFO  "/tmp/shelfd.fifo"
#define SHELFD_STATE "/tmp/shelfd.state"
#define SHELFD_LIST  "/tmp/shelfd.list"
#define SHELFD_EQ    "/tmp/shelfd.eq"

#define SHELF_AUDIO_PATH_LEN 768

enum {
    SHELF_AUDIO_STOPPED = 0,
    SHELF_AUDIO_PLAYING = 1,
    SHELF_AUDIO_PAUSED  = 2,
};

typedef struct {
    int state;
    int track;
    int total;
    int volume;
    bool scanning;
    uint64_t position_ms;
    uint64_t duration_ms;
    char title[256];
    char error[256];
} shelf_audio_state_t;

/* One row of /tmp/shelfd.list. */
typedef struct {
    char path[SHELF_AUDIO_PATH_LEN];
    char title[SHELF_TITLE_LEN];
    char artist[SHELF_ARTIST_LEN];
    char album[SHELF_ALBUM_LEN];
    uint64_t duration_ms;
    char format[8];
    int track;
} shelf_audio_track_t;

/* Send one command line to shelfd. Returns 0 when the daemon accepted it. */
int shelf_audio_command(const char * fmt, ...);
bool shelf_audio_read_state(shelf_audio_state_t * out);
int shelf_audio_read_list(shelf_audio_track_t ** tracks, int * count);
void shelf_audio_free_list(shelf_audio_track_t * tracks, int count);

void shelf_audio_track_title(const char * path, char * out, size_t size);
void shelf_audio_format_time(uint64_t ms, char * out, size_t size);

#endif
