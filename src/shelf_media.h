#ifndef SHELF_MEDIA_H
#define SHELF_MEDIA_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* Unified MediaSession & AudioFocus bus for Shelf.
 *
 * Bridges third-party Mini-Apps (QuickJS) and native external ELF apps
 * (/tmp/shelf-media.sock) into Shelf's Now Playing UI, Built-in & Compás WPS,
 * Lockscreen music card, hardware media keys, and 5-way audio preemption
 * (Local <-> BT DAC <-> DLNA <-> AirPlay <-> MediaSession).
 *
 * For streaming Mini-Apps (e.g. NetEase Cloud Music, Navidrome, Podcasts),
 * shelf_media also hosts a lightweight background progressive stream queue
 * backed by shelf-musicd's play_stream (preserving the local queue!) so audio,
 * covers, synced lyrics, and Next/Prev continue working even after the
 * Mini-App UI exits and frees its JS runtime RAM. */

#define SHELF_MEDIA_CAP_PLAY_PAUSE (1u << 0)
#define SHELF_MEDIA_CAP_NEXT       (1u << 1)
#define SHELF_MEDIA_CAP_PREV       (1u << 2)
#define SHELF_MEDIA_CAP_SEEK       (1u << 3)

typedef struct {
    char id[64];
    char title[256];
    char artist[256];
    char album[256];
    char format[24];
    char stream_url[1024];  /* http(s)://... OR "netease://<song_id>" */
    char cover_url[1024];   /* http(s)://... or local path */
    char lyric_url[1024];   /* optional http(s)://... returning LRC or JSON */
    uint64_t duration_ms;
} shelf_media_track_t;

typedef struct {
    bool active;            /* true when a 3rd-party MediaSession owns Now Playing */
    bool playing;           /* true when playing (false when paused) */
    bool paused;
    bool buffering;
    char app_id[33];
    char badge[32];         /* e.g. "网易云", "Navidrome", "播客" */
    uint32_t badge_color;   /* RGB hex, e.g. 0xEC4141 */
    char title[256];
    char artist[256];
    char album[256];
    char format[24];
    char cover_path[512];   /* pre-downscaled <=360x360 PNG in /tmp/media_art */
    char lrc_path[512];     /* synced .lrc file in /tmp/media_art */
    uint64_t position_ms;
    uint64_t duration_ms;
    uint32_t caps;          /* SHELF_MEDIA_CAP_* */
    int queue_index;
    int queue_count;
    unsigned int seq;
} shelf_media_state_t;

/* Lifecycle (called by shelf_ui). */
void shelf_media_init(void);
void shelf_media_shutdown(void);
void shelf_media_poll(void);

/* Query active MediaSession state (thread-safe). */
bool shelf_media_is_active(void);
void shelf_media_get_state(shelf_media_state_t * out);

/* AudioFocus preemption: called by Local, BT DAC, DLNA, AirPlay when taking output. */
void shelf_media_suspend_audio(void);

/* Playback controls routed from WPS, Lockscreen, Music Home, and hardware keys. */
void shelf_media_toggle_pause(void);
void shelf_media_next(void);
void shelf_media_prev(void);
void shelf_media_seek_ms(uint64_t ms);

/* Managed queue inspection & selection (used by system WPS queue sheet). */
int shelf_media_queue_count(void);
int shelf_media_queue_index(void);
bool shelf_media_queue_get(int index, shelf_media_track_t * out);
void shelf_media_play_index(int index);

/* Start playing a managed streaming queue on behalf of a Mini-App.
 * cookie_header / api_base / quality are optional hints for lazy URL resolution
 * (e.g. NetEase Cloud Music "netease://<song_id>" tracks). */
bool shelf_media_play_queue(const char * app_id,
                            const char * badge,
                            uint32_t badge_color,
                            const shelf_media_track_t * tracks,
                            int count,
                            int start_index,
                            const char * cookie_header,
                            const char * api_base,
                            const char * quality);

#ifdef HOST_PREVIEW
void shelf_media_preview_set(const shelf_media_state_t * st);
#endif

#endif
