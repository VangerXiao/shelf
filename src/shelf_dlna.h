#ifndef SHELF_DLNA_H
#define SHELF_DLNA_H

#include <stdbool.h>
#include <stdint.h>

/* DLNA / UPnP-AV MediaRenderer receiver.
 *
 * Uses the stock /usr/bin/dmrd daemon from the R1 firmware for SSDP and
 * UPnP-AV control. dmrd talks to this companion over /data/dmr_streamer;
 * downloads stream progressively via shelf_http (HTTP/HTTPS) and play
 * through shelf-musicd's play_stream command without touching the local queue. */

typedef struct {
    bool active;
    bool ready;
    bool playing;     /* true when DLNA owns playback (buffering, playing, or paused) */
    bool paused;      /* true when paused */
    bool buffering;   /* true while initial buffer (<128 KB) is downloading */
    char title[256];
    char artist[256];
    char album[256];
    char format[16];  /* e.g. "FLAC", "MP3", "WAV", "M4A" */
    char cover_path[512];
    uint64_t position_ms;
    uint64_t duration_ms;
    unsigned int seq; /* increments on metadata / cover / state change */
} shelf_dlna_state_t;

bool shelf_dlna_start(void);
void shelf_dlna_stop(void);
bool shelf_dlna_is_active(void);
bool shelf_dlna_is_ready(void);
bool shelf_dlna_is_playing(void);
void shelf_dlna_get_state(shelf_dlna_state_t * out);
void shelf_dlna_suspend_audio(void);
void shelf_dlna_toggle_pause(void);
void shelf_dlna_seek_ms(uint64_t ms);

/* Called periodically from the UI timer. Starts/restarts dmrd once Wi-Fi has
 * an IP address; the stock dmrd cannot initialize without a usable network. */
void shelf_dlna_poll(void);
bool shelf_dlna_network_ready(void);
#ifdef HOST_PREVIEW
void shelf_dlna_preview_set(bool active, bool ready, bool playing);
void shelf_dlna_preview_set_meta(const char * title, const char * artist,
                                 const char * album, const char * format,
                                 const char * cover_path, uint64_t pos_ms, uint64_t dur_ms);
#endif

#endif
