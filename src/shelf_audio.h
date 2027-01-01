#ifndef SHELF_AUDIO_H
#define SHELF_AUDIO_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "shelf_tags.h"

/* Files exchanged with the background music service on tmpfs. */
#define SHELFD_FIFO  "/tmp/shelfd.fifo"
#define SHELFD_STATE "/tmp/shelfd.state"
#define SHELFD_LIST  "/tmp/shelfd.list"
#define SHELFD_QUEUE "/tmp/shelfd.queue"
#define SHELFD_QUEUE_REQ "/tmp/shelfd.queue.req"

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
    bool scanning;
    bool major_scan;
    int scan_done;
    int scan_total;
    uint32_t db_rev;
    uint64_t position_ms;
    uint64_t duration_ms;
    char title[256];
    char path[SHELF_AUDIO_PATH_LEN];
    char artist[SHELF_ARTIST_LEN];
    char album[SHELF_ALBUM_LEN];
    int track_no;
    char error[256];
    char mode[16];     /* sequential, repeat_all, repeat_one, shuffle */
    char rgain[8];     /* off, track, album */
    float rgain_preamp;
    float rgain_untagged;
    bool rgain_clip;
    int queue;         /* active playback queue length, 0 = use whole library */
    int qpos;          /* current position inside the queue */
    bool played;       /* true once playback has started since this boot */
} shelf_audio_state_t;

/* One row of /tmp/shelfd.list. */
typedef struct {
    char path[SHELF_AUDIO_PATH_LEN];
    char title[SHELF_TITLE_LEN];
    char artist[SHELF_ARTIST_LEN];
    char album[SHELF_ALBUM_LEN];
    char album_artist[SHELF_ALBUM_ARTIST_LEN];
    uint64_t duration_ms;
    uint64_t file_size;
    uint64_t cover_key;
    char format[8];
    uint32_t sample_rate;
    int track;
    int disc;
    int year;
} shelf_audio_track_t;

/* Send one command line to shelf-musicd. Returns 0 when accepted. */
int shelf_audio_command(const char * fmt, ...);
bool shelf_audio_read_state(shelf_audio_state_t * out);
bool shelf_audio_read_track(int index, shelf_audio_track_t * out);
int shelf_audio_read_list(shelf_audio_track_t ** tracks, int * count);
void shelf_audio_free_list(shelf_audio_track_t * tracks, int count);

/* Independent playback queue: global track indices in play order. */
int shelf_audio_write_queue(const int * indices, int count);
int shelf_audio_read_queue(int * indices, int max, int * count);

void shelf_audio_track_title(const char * path, char * out, size_t size);
void shelf_audio_format_time(uint64_t ms, char * out, size_t size);

#endif
