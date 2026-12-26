#ifndef SHELF_MPEGPS_H
#define SHELF_MPEGPS_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* Minimal MPEG-1 program-stream demuxer. It returns PES payloads for video
 * (0xE0..0xEF) and audio (0xC0..0xDF) streams. Elementary video is fed to
 * libmpeg2; audio packets are MPEG audio frames for the MP3 decoder. */
typedef enum {
    SHELF_MPEGPS_VIDEO = 1,
    SHELF_MPEGPS_AUDIO = 2,
} shelf_mpegps_type_t;

typedef struct shelf_mpegps shelf_mpegps_t;

shelf_mpegps_t * shelf_mpegps_open(const char * path);
void shelf_mpegps_close(shelf_mpegps_t * ps);

/* Return the next video/audio PES payload. The returned data points into the
 * demuxer's internal buffer and is invalidated by the next call. */
bool shelf_mpegps_next(shelf_mpegps_t * ps, shelf_mpegps_type_t * type,
                       const uint8_t ** data, size_t * len);

/* Current read position as a fraction of the whole file (0..1). */
double shelf_mpegps_progress(const shelf_mpegps_t * ps);

/* PTS (90 kHz units) of the most recently read packet, or -1 if that packet
 * carried no PTS. Used for the player's elapsed/remaining time display and to
 * estimate total duration from the first and last PTS. */
int64_t shelf_mpegps_last_pts(const shelf_mpegps_t * ps);

/* Seek to the next MPEG video sequence header at or after the given fraction.
 * Both the video and audio readers call this so they restart on the same
 * stream position after a seek. */
bool shelf_mpegps_seek_fraction(shelf_mpegps_t * ps, double fraction);

/* Seek near the end of the stream (last `tail_bytes`) and scan to the next
 * video sequence header. Used to estimate total duration without reading the
 * whole file during playback. */
bool shelf_mpegps_seek_tail(shelf_mpegps_t * ps, size_t tail_bytes);

#endif
