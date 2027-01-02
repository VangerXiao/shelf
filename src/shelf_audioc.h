#ifndef SHELF_AUDIOC_H
#define SHELF_AUDIOC_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* Runtime files of the system audio service (shelf-audiod). */
#define SHELF_AUDIOD_CTL   "/tmp/shelf-audiod.ctl"
#define SHELF_AUDIOD_PCM   "/tmp/shelf-audiod.pcm"
#define SHELF_AUDIOD_STATE "/tmp/shelf-audiod.state"
#define SHELF_AUDIOD_EQ    "/tmp/shelf-audiod.eq"

#define SHELF_AUDIOC_PROTO_VERSION 1

enum {
    SHELF_GAIN_ULTRA_LOW = 0,
    SHELF_GAIN_STANDARD = 1,
    SHELF_GAIN_HIGH = 2,
};

typedef struct {
    int version;
    int volume;        /* 0..100 */
    int max_volume;    /* hard cap for volume and volume keys, 0..100 */
    bool boot_fixed;
    int boot_volume;   /* 0..max_volume */
    int gain_mode;     /* SHELF_GAIN_* */
    int volume_step;   /* physical key step, 1..5 */
    bool muted;
    char output[32];   /* internal or usb_dac */
    bool usb_dac;      /* a USB DAC is currently detected */
    char usb_dac_name[64];
    bool eq_enabled;
    int eq_preset;
    int tone_mode;     /* 0 graphic, 1 PEQ, 2 MSEB */
    bool peq_enabled;
    bool mseb_enabled;
    bool crossfeed_enabled;
    int crossfeed;     /* 0..100 */
    int crossfeed_angle;
    bool width_enabled;
    int width_pct;     /* 0..200 */
    bool bass_enabled;
    int bass_level;    /* 0..100 */
    bool haas_enabled;
    int haas_level;    /* 0..100 */
    bool anti_enabled;
    int anti_level;    /* 0..100 */
    bool fade_enabled;
    int fade_ms;
    int fade_in_ms;
    int fade_out_ms;
    int fade_overlap_ms;
    bool fade_on_auto;
    bool fade_on_manual;
    bool fade_on_pause;
    bool fade_skip_album;
    bool streaming;
    char source[33];   /* app id of the active PCM client, or empty */
    unsigned int rate;
} shelf_audioc_state_t;

/* Sends one control command to shelf-audiod ("set_volume 30", "set_mute 1",
 * "eq preset 2", "get_status", ...). Returns 0 when the service replied ok. */
int shelf_audioc_command(const char * fmt, ...);
bool shelf_audioc_read_state(shelf_audioc_state_t * out);

/* PCM client: connects to the audio service and negotiates a stream.
 * Returns a socket fd on success (handshake already done) or -1. */
int shelf_audioc_stream_open(unsigned int rate, unsigned int channels,
                             const char * format, const char * app_id, int priority);
/* Sends interleaved s16le frames to the stream; 0 on success, -1 on error. */
int shelf_audioc_stream_write(int fd, const int16_t * interleaved,
                              uint32_t frames, unsigned int channels);
/* Asks the service to drop the active stream immediately (no drain). */
int shelf_audioc_stream_abort(void);

#endif
