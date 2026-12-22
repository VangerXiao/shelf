/* Music service for Shelf (shelf-musicd).
 *
 * Owns the playlist scanned from <SHELF_ROOT>/music and all decoders. It has
 * no ALSA/DSP/EQ/volume code: decoded interleaved s16le frames are handed to
 * the system audio service (shelf-audiod) over its PCM socket. The UI only
 * sends commands through /tmp/shelfd.fifo and reads /tmp/shelfd.state and
 * /tmp/shelfd.list, so playback continues while the launcher is on the home
 * screen (or any other foreground view).
 */
#define _GNU_SOURCE
#include "shelf.h"
#include "shelf_audio.h"
#include "shelf_audioc.h"
#include "shelf_library.h"
#include "shelf_aiff.h"

#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <math.h>
#include <poll.h>
#include <pthread.h>
#include <signal.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <time.h>
#include <unistd.h>

#define DR_WAV_IMPLEMENTATION
#include "dr_wav.h"
#define DR_FLAC_IMPLEMENTATION
#include "dr_flac.h"
#define DR_MP3_IMPLEMENTATION
#include "dr_mp3.h"

#include "vorbis_decoder.h"
#ifdef SHELF_TARGET_AUDIO_DECODERS
#include "aac_decoder.h"
#include "opus_decoder.h"
#endif

#define PERIOD_SIZE 1024

enum {
    MODE_SEQUENTIAL = 0,
    MODE_REPEAT_ALL = 1,
    MODE_REPEAT_ONE = 2,
    MODE_SHUFFLE = 3,
};

enum {
    RGAIN_OFF = 0,
    RGAIN_TRACK = 1,
    RGAIN_ALBUM = 2,
};

typedef struct {
    pthread_mutex_t lock;
    pthread_cond_t cond;
    int state;
    int track;
    int total;
    int generation;
    int quit;
    int scanning;
    int mode;
    int rgain;
    int seek_req;
    uint64_t seek_ms;
    int * shuffle_order;
    int shuffle_pos;
    uint64_t position_ms;
    uint64_t duration_ms;
    char title[256];
    char error[256];
    shelf_track_t * tracks;
} daemon_t;

typedef struct {
    int type; /* 1 wav, 2 flac, 3 mp3, 4 aac, 5 m4a, 6 opus, 7 vorbis, 8 aiff */
    drwav wav;
    drflac * flac;
    drmp3 mp3;
    vorbis_decoder_wrap_t * vorbis;
    FILE * aiff_fp;
    shelf_aiff_info_t aiff;
    uint8_t * aiff_buf;
#ifdef SHELF_TARGET_AUDIO_DECODERS
    aac_decoder_t * aac;
    opus_decoder_wrap_t * opus;
#endif
    uint32_t channels;
    uint32_t rate;
    uint64_t total_frames;
    int16_t * tmp;
} decoder_t;

enum {
    TRACK_ENDED = 0,
    TRACK_ABORTED = 1,
    TRACK_FAILED = 2,
};

static uint64_t monotonic_ms(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint64_t) ts.tv_sec * 1000ull + (uint64_t) ts.tv_nsec / 1000000ull;
}

static void single_line(char * text)
{
    for (char * p = text; *p; p++)
        if (*p == '\n' || *p == '\r' || *p == '\t') *p = ' ';
}

static const char * mode_name(int mode)
{
    if (mode == MODE_SEQUENTIAL) return "sequential";
    if (mode == MODE_REPEAT_ONE) return "repeat_one";
    if (mode == MODE_SHUFFLE) return "shuffle";
    return "repeat_all";
}

static int parse_mode(const char * s)
{
    if (!s) return -1;
    if (strcmp(s, "sequential") == 0) return MODE_SEQUENTIAL;
    if (strcmp(s, "repeat_all") == 0) return MODE_REPEAT_ALL;
    if (strcmp(s, "repeat_one") == 0) return MODE_REPEAT_ONE;
    if (strcmp(s, "shuffle") == 0) return MODE_SHUFFLE;
    return -1;
}

static const char * rgain_name(int rgain)
{
    if (rgain == RGAIN_TRACK) return "track";
    if (rgain == RGAIN_ALBUM) return "album";
    return "off";
}

static int parse_rgain(const char * s)
{
    if (!s) return -1;
    if (strcmp(s, "off") == 0) return RGAIN_OFF;
    if (strcmp(s, "track") == 0) return RGAIN_TRACK;
    if (strcmp(s, "album") == 0) return RGAIN_ALBUM;
    return -1;
}

/* -------------------------------------------------------------- playlist */

static void write_list(daemon_t * d)
{
    pthread_mutex_lock(&d->lock);
    shelf_track_t * tracks = d->tracks;
    int total = d->total;
    pthread_mutex_unlock(&d->lock);

    FILE * f = fopen(SHELFD_LIST ".tmp", "w");
    if (!f) {
        shelf_log("cannot write list: %s", strerror(errno));
        return;
    }
    for (int i = 0; i < total; i++) {
        const shelf_track_t * t = &tracks[i];
        char path[SHELF_PATH_LEN], title[256], artist[192], album[192];
        char album_artist[192];
        snprintf(path, sizeof(path), "%s", t->path);
        snprintf(title, sizeof(title), "%s", t->tags.title);
        snprintf(artist, sizeof(artist), "%s", t->tags.artist);
        snprintf(album, sizeof(album), "%s", t->tags.album);
        snprintf(album_artist, sizeof(album_artist), "%s", t->tags.album_artist);
        single_line(path);
        single_line(title);
        single_line(artist);
        single_line(album);
        single_line(album_artist);
        fprintf(f, "%s\t%s\t%s\t%s\t%llu\t%s\t%d\t%s\t%d\n",
                path, title, artist, album,
                (unsigned long long) t->tags.duration_ms, t->format, t->tags.track,
                album_artist, t->tags.disc);
    }
    fclose(f);
    rename(SHELFD_LIST ".tmp", SHELFD_LIST);
}

static void write_state(daemon_t * d)
{
    int state, track, total, scanning, mode, rgain;
    uint64_t pos, duration;
    char title[256], error[256];
    char * title_copy = title;
    char * error_copy = error;

    pthread_mutex_lock(&d->lock);
    state = d->state;
    track = d->track;
    total = d->total;
    scanning = d->scanning;
    pos = d->position_ms;
    duration = d->duration_ms;
    mode = d->mode;
    rgain = d->rgain;
    snprintf(title_copy, sizeof(title), "%s", d->title);
    snprintf(error_copy, sizeof(error), "%s", d->error);
    pthread_mutex_unlock(&d->lock);

    single_line(title);
    single_line(error);
    const char * st = state == SHELF_AUDIO_PLAYING ? "playing" :
                      state == SHELF_AUDIO_PAUSED ? "paused" : "stopped";

    FILE * f = fopen(SHELFD_STATE ".tmp", "w");
    if (!f) return;
    fprintf(f, "state=%s\n", st);
    fprintf(f, "track=%d\n", track);
    fprintf(f, "total=%d\n", total);
    fprintf(f, "scanning=%d\n", scanning);
    fprintf(f, "position_ms=%llu\n", (unsigned long long) pos);
    fprintf(f, "duration_ms=%llu\n", (unsigned long long) duration);
    fprintf(f, "title=%s\n", title);
    fprintf(f, "error=%s\n", error);
    fprintf(f, "mode=%s\n", mode_name(mode));
    fprintf(f, "rgain=%s\n", rgain_name(rgain));
    fclose(f);
    rename(SHELFD_STATE ".tmp", SHELFD_STATE);
}

/* ------------------------------------------------------------- settings */

static void save_config(daemon_t * d)
{
    int mode, rgain;
    pthread_mutex_lock(&d->lock);
    mode = d->mode;
    rgain = d->rgain;
    pthread_mutex_unlock(&d->lock);

    char path[SHELF_PATH_LEN], tmp[SHELF_PATH_LEN + 8];
    shelf_path(path, sizeof(path), "/music.cfg");
    snprintf(tmp, sizeof(tmp), "%s.tmp", path);
    FILE * f = fopen(tmp, "w");
    if (!f) {
        shelf_log("cannot write %s: %s", path, strerror(errno));
        return;
    }
    fprintf(f, "# shelf music\n");
    fprintf(f, "mode=%s\n", mode_name(mode));
    fprintf(f, "rgain=%s\n", rgain_name(rgain));
    fclose(f);
    rename(tmp, path);
}

static void load_config(daemon_t * d)
{
    char path[SHELF_PATH_LEN];
    shelf_path(path, sizeof(path), "/music.cfg");
    FILE * f = fopen(path, "r");
    if (!f) return;
    char line[128];
    while (fgets(line, sizeof(line), f)) {
        char * nl = strpbrk(line, "\r\n");
        if (nl) *nl = '\0';
        char * eq = strchr(line, '=');
        if (!eq) continue;
        *eq = '\0';
        const char * key = line;
        const char * val = eq + 1;
        if (strcmp(key, "mode") == 0) {
            int m = parse_mode(val);
            if (m >= 0) d->mode = m;
        } else if (strcmp(key, "rgain") == 0) {
            int rg = parse_rgain(val);
            if (rg >= 0) d->rgain = rg;
        }
    }
    fclose(f);
}

/* -------------------------------------------------------------- shuffle */

/* Caller holds d->lock. */
static bool shuffle_build(daemon_t * d)
{
    free(d->shuffle_order);
    d->shuffle_order = NULL;
    d->shuffle_pos = 0;
    int n = d->total;
    if (n <= 0) return false;
    int * ord = (int *) malloc((size_t) n * sizeof(int));
    if (!ord) return false;
    for (int i = 0; i < n; i++) ord[i] = i;
    for (int i = n - 1; i > 0; i--) {
        int j = rand() % (i + 1);
        int t = ord[i];
        ord[i] = ord[j];
        ord[j] = t;
    }
    d->shuffle_order = ord;
    for (int i = 0; i < n; i++)
        if (ord[i] == d->track) { d->shuffle_pos = i; break; }
    return true;
}

/* Caller holds d->lock. */
static void shuffle_sync(daemon_t * d)
{
    if (!d->shuffle_order || d->total <= 0) return;
    if (d->shuffle_pos >= 0 && d->shuffle_pos < d->total &&
        d->shuffle_order[d->shuffle_pos] == d->track)
        return;
    for (int i = 0; i < d->total; i++)
        if (d->shuffle_order[i] == d->track) { d->shuffle_pos = i; return; }
}

/* Next track after `index` finished naturally; -1 ends playback.
 * Caller holds d->lock. */
static int natural_next(daemon_t * d, int index)
{
    if (d->total <= 0) return -1;
    if (d->mode == MODE_REPEAT_ONE) return index;
    if (d->mode == MODE_SHUFFLE) {
        if (!d->shuffle_order && !shuffle_build(d))
            return (index + 1) % d->total;
        shuffle_sync(d);
        d->shuffle_pos = (d->shuffle_pos + 1) % d->total;
        return d->shuffle_order[d->shuffle_pos];
    }
    if (index + 1 < d->total) return index + 1;
    if (d->mode == MODE_SEQUENTIAL) return -1;
    return 0;
}

/* Manual next/prev step; repeat_one behaves like repeat_all here.
 * Caller holds d->lock. */
static int manual_step(daemon_t * d, int delta)
{
    if (d->total <= 0) return 0;
    if (d->mode == MODE_SHUFFLE) {
        if (!d->shuffle_order && !shuffle_build(d))
            return (d->track + delta + d->total) % d->total;
        shuffle_sync(d);
        d->shuffle_pos = (d->shuffle_pos + delta + d->total) % d->total;
        return d->shuffle_order[d->shuffle_pos];
    }
    return (d->track + delta + d->total) % d->total;
}

/* -------------------------------------------------------------- decoders */

static uint32_t aiff_read_pcm(decoder_t * dec, uint32_t frames)
{
    const shelf_aiff_info_t * ai = &dec->aiff;
    if (!dec->aiff_fp || !dec->aiff_buf) return 0;
    size_t bytes = (size_t) (ai->bits / 8);
    size_t frame_bytes = bytes * (size_t) ai->channels;
    if (frame_bytes == 0) return 0;
    size_t got = fread(dec->aiff_buf, 1, (size_t) frames * frame_bytes, dec->aiff_fp);
    uint32_t nframes = (uint32_t) (got / frame_bytes);
    size_t samples = (size_t) nframes * (size_t) ai->channels;
    const uint8_t * p = dec->aiff_buf;
    for (size_t i = 0; i < samples; i++) {
        int32_t v;
        if (bytes == 1) {
            v = (int32_t) ((int8_t) p[i]) << 8;
        } else if (bytes == 2) {
            uint16_t u = ai->little_endian
                ? (uint16_t) ((uint16_t) p[i * 2] | ((uint16_t) p[i * 2 + 1] << 8))
                : (uint16_t) (((uint16_t) p[i * 2] << 8) | p[i * 2 + 1]);
            dec->tmp[i] = (int16_t) u;
            continue;
        } else if (bytes == 3) {
            const uint8_t * q = p + i * 3;
            uint32_t u = ai->little_endian
                ? ((uint32_t) q[0] | ((uint32_t) q[1] << 8) | ((uint32_t) q[2] << 16))
                : (((uint32_t) q[0] << 16) | ((uint32_t) q[1] << 8) | q[2]);
            v = (int32_t) (u << 8) >> 16;
        } else {
            const uint8_t * q = p + i * 4;
            uint32_t u = ai->little_endian
                ? ((uint32_t) q[0] | ((uint32_t) q[1] << 8) |
                   ((uint32_t) q[2] << 16) | ((uint32_t) q[3] << 24))
                : (((uint32_t) q[0] << 24) | ((uint32_t) q[1] << 16) |
                   ((uint32_t) q[2] << 8) | q[3]);
            v = (int32_t) u >> 16;
        }
        dec->tmp[i] = (int16_t) v;
    }
    return nframes;
}

static void decoder_close(decoder_t * dec)
{
    if (!dec) return;
    if (dec->type == 1) drwav_uninit(&dec->wav);
    else if (dec->type == 2 && dec->flac) drflac_close(dec->flac);
    else if (dec->type == 3) drmp3_uninit(&dec->mp3);
    else if (dec->type == 7 && dec->vorbis) vorbis_close(dec->vorbis);
    else if (dec->type == 8) {
        if (dec->aiff_fp) fclose(dec->aiff_fp);
        free(dec->aiff_buf);
    }
#ifdef SHELF_TARGET_AUDIO_DECODERS
    else if ((dec->type == 4 || dec->type == 5) && dec->aac) aac_close(dec->aac);
    else if (dec->type == 6 && dec->opus) opus_close(dec->opus);
#endif
    free(dec->tmp);
    memset(dec, 0, sizeof(*dec));
}

static bool decoder_open(decoder_t * dec, const char * path)
{
    memset(dec, 0, sizeof(*dec));
    const char * dot = strrchr(path, '.');
    if (!dot) return false;

    if (strcasecmp(dot, ".wav") == 0) {
        if (!drwav_init_file(&dec->wav, path, NULL)) {
            shelf_log("decode: cannot open WAV %s", path);
            return false;
        }
        dec->type = 1;
        dec->channels = dec->wav.channels;
        dec->rate = dec->wav.sampleRate;
        drwav_uint64 frames = 0;
        if (drwav_get_length_in_pcm_frames(&dec->wav, &frames) == DRWAV_SUCCESS)
            dec->total_frames = frames;
    } else if (strcasecmp(dot, ".aif") == 0 || strcasecmp(dot, ".aiff") == 0) {
        dec->aiff_fp = fopen(path, "rb");
        if (!dec->aiff_fp || !shelf_aiff_read_info(dec->aiff_fp, &dec->aiff)) {
            shelf_log("decode: cannot open AIFF %s", path);
            if (dec->aiff_fp) fclose(dec->aiff_fp);
            dec->aiff_fp = NULL;
            return false;
        }
        dec->type = 8;
        dec->channels = (uint32_t) dec->aiff.channels;
        dec->rate = dec->aiff.sample_rate;
        dec->total_frames = dec->aiff.frames;
        size_t frame_bytes = (size_t) dec->aiff.channels *
                             (size_t) (dec->aiff.bits / 8);
        dec->aiff_buf = (uint8_t *) malloc((size_t) PERIOD_SIZE * frame_bytes);
        if (!dec->aiff_buf) {
            shelf_log("decode: out of memory for AIFF %s", path);
            fclose(dec->aiff_fp);
            dec->aiff_fp = NULL;
            return false;
        }
    } else if (strcasecmp(dot, ".flac") == 0) {
        dec->flac = drflac_open_file(path, NULL);
        if (!dec->flac) {
            shelf_log("decode: cannot open FLAC %s", path);
            return false;
        }
        dec->type = 2;
        dec->channels = dec->flac->channels;
        dec->rate = dec->flac->sampleRate;
        dec->total_frames = dec->flac->totalPCMFrameCount;
    } else if (strcasecmp(dot, ".mp3") == 0) {
        if (!drmp3_init_file(&dec->mp3, path, NULL)) {
            shelf_log("decode: cannot open MP3 %s", path);
            return false;
        }
        dec->type = 3;
        dec->channels = dec->mp3.channels;
        dec->rate = dec->mp3.sampleRate;
        dec->total_frames = drmp3_get_pcm_frame_count(&dec->mp3);
    } else if (strcasecmp(dot, ".ogg") == 0 || strcasecmp(dot, ".oga") == 0) {
        dec->vorbis = vorbis_open_file(path);
        if (!dec->vorbis) {
            shelf_log("decode: cannot open Vorbis %s", path);
            return false;
        }
        dec->type = 7;
        dec->channels = vorbis_get_channels(dec->vorbis);
        dec->rate = vorbis_get_sample_rate(dec->vorbis);
        dec->total_frames = vorbis_get_total_pcm_frame_count(dec->vorbis);
#ifdef SHELF_TARGET_AUDIO_DECODERS
    } else if (strcasecmp(dot, ".aac") == 0) {
        dec->aac = aac_open_file(path);
        if (!dec->aac) {
            shelf_log("decode: cannot open AAC %s", path);
            return false;
        }
        dec->type = 4;
        dec->channels = aac_get_channels(dec->aac);
        dec->rate = aac_get_sample_rate(dec->aac);
        dec->total_frames = aac_get_total_pcm_frame_count(dec->aac);
    } else if (strcasecmp(dot, ".m4a") == 0) {
        dec->aac = aac_open_file_mp4(path);
        if (!dec->aac) {
            shelf_log("decode: cannot open M4A AAC %s", path);
            return false;
        }
        dec->type = 5;
        dec->channels = aac_get_channels(dec->aac);
        dec->rate = aac_get_sample_rate(dec->aac);
        dec->total_frames = aac_get_total_pcm_frame_count(dec->aac);
    } else if (strcasecmp(dot, ".opus") == 0) {
        dec->opus = opus_open_file(path);
        if (!dec->opus) {
            shelf_log("decode: cannot open Opus %s", path);
            return false;
        }
        dec->type = 6;
        dec->channels = opus_get_channels(dec->opus);
        dec->rate = opus_get_sample_rate(dec->opus);
        dec->total_frames = opus_get_total_pcm_frame_count(dec->opus);
#else
    } else if (strcasecmp(dot, ".aac") == 0 || strcasecmp(dot, ".m4a") == 0 ||
               strcasecmp(dot, ".opus") == 0) {
        shelf_log("decode: %s: AAC/Opus is only available in the target build", path);
        return false;
#endif
    } else {
        return false;
    }

    if (dec->channels == 0 || dec->rate == 0) {
        shelf_log("decode: %s has no channels/rate", path);
        decoder_close(dec);
        return false;
    }
    dec->tmp = (int16_t *) malloc((size_t) PERIOD_SIZE * dec->channels * sizeof(int16_t));
    if (!dec->tmp) {
        decoder_close(dec);
        return false;
    }
    return true;
}

static uint32_t decoder_read_stereo(decoder_t * dec, int16_t * out, uint32_t frames)
{
    uint64_t got = 0;
    if (dec->type == 1)
        got = drwav_read_pcm_frames_s16(&dec->wav, frames, dec->tmp);
    else if (dec->type == 2)
        got = drflac_read_pcm_frames_s16(dec->flac, frames, dec->tmp);
    else if (dec->type == 3)
        got = drmp3_read_pcm_frames_s16(&dec->mp3, frames, dec->tmp);
    else if (dec->type == 7) {
        decoder_read_result_t r = vorbis_read_pcm_frames_s16(dec->vorbis, frames, dec->tmp);
        got = r.frames;
    } else if (dec->type == 8) {
        got = aiff_read_pcm(dec, frames);
    }
#ifdef SHELF_TARGET_AUDIO_DECODERS
    else if (dec->type == 4 || dec->type == 5) {
        decoder_read_result_t r = aac_read_pcm_frames_s16(dec->aac, frames, dec->tmp);
        got = r.frames;
    } else if (dec->type == 6) {
        decoder_read_result_t r = opus_read_pcm_frames_s16(dec->opus, frames, dec->tmp);
        got = r.frames;
    }
#endif
    if (got == 0) return 0;

    if (dec->channels == 1) {
        for (uint64_t i = 0; i < got; i++) {
            out[i * 2] = dec->tmp[i];
            out[i * 2 + 1] = dec->tmp[i];
        }
    } else if (dec->channels == 2) {
        memcpy(out, dec->tmp, (size_t) got * 2 * sizeof(int16_t));
    } else {
        for (uint64_t i = 0; i < got; i++) {
            out[i * 2] = dec->tmp[i * dec->channels];
            out[i * 2 + 1] = dec->tmp[i * dec->channels + 1];
        }
    }
    return (uint32_t) got;
}

static bool decoder_seek(decoder_t * dec, uint64_t frame)
{
    if (dec->total_frames && frame > dec->total_frames) frame = dec->total_frames;
    if (dec->type == 1)
        return drwav_seek_to_pcm_frame(&dec->wav, frame) == DRWAV_TRUE;
    if (dec->type == 2)
        return drflac_seek_to_pcm_frame(dec->flac, frame) == DRFLAC_TRUE;
    if (dec->type == 3)
        return drmp3_seek_to_pcm_frame(&dec->mp3, frame) == DRMP3_TRUE;
    if (dec->type == 7)
        return vorbis_seek_to_pcm_frame(dec->vorbis, frame);
    if (dec->type == 8) {
        if (!dec->aiff_fp) return false;
        size_t frame_bytes = (size_t) dec->aiff.channels *
                             (size_t) (dec->aiff.bits / 8);
        uint64_t off = dec->aiff.data_offset + frame * frame_bytes;
        return fseeko(dec->aiff_fp, (off_t) off, SEEK_SET) == 0;
    }
#ifdef SHELF_TARGET_AUDIO_DECODERS
    if (dec->type == 4 || dec->type == 5)
        return aac_seek_to_pcm_frame(dec->aac, frame);
    if (dec->type == 6)
        return opus_seek_to_pcm_frame(dec->opus, frame);
#endif
    return false;
}

/* -------------------------------------------------------------- replaygain */

/* Gain in dB chosen from the configured mode; 0 dB when the file carries no
 * usable tag or ReplayGain is off. */
static float track_gain_db(const daemon_t * d, const shelf_tags_t * tags)
{
    float db = 0.0f;
    if (d->rgain == RGAIN_TRACK) {
        if (tags->has_rg_track) db = tags->rg_track_gain;
        else if (tags->has_rg_album) db = tags->rg_album_gain;
    } else if (d->rgain == RGAIN_ALBUM) {
        if (tags->has_rg_album) db = tags->rg_album_gain;
        else if (tags->has_rg_track) db = tags->rg_track_gain;
    }
    if (db < -60.0f) db = -60.0f;
    if (db > 18.0f) db = 18.0f;
    if (fabsf(db) < 0.005f) return 0.0f;
    return db;
}

static int32_t gain_q16_from_db(float db)
{
    if (db == 0.0f) return 65536;
    float lin = powf(10.0f, db / 20.0f);
    int32_t q = (int32_t) (lin * 65536.0f + 0.5f);
    return q > 0 ? q : 65536;
}

static void apply_gain(int16_t * samples, uint32_t frames, int32_t gain_q16)
{
    if (gain_q16 == 65536) return;
    uint32_t n = frames * 2;
    for (uint32_t i = 0; i < n; i++) {
        int64_t v = ((int64_t) samples[i] * gain_q16) >> 16;
        if (v > 32767) v = 32767;
        else if (v < -32768) v = -32768;
        samples[i] = (int16_t) v;
    }
}

/* -------------------------------------------------------------- playback */

/* Waiting for shelf-audiod to finish draining a closed stream so the next
 * open does not see the previous one still active. */
static void wait_stream_end(void)
{
    uint64_t deadline = monotonic_ms() + 2000;
    shelf_audioc_state_t st;
    while (monotonic_ms() < deadline) {
        if (!shelf_audioc_read_state(&st) ||
            !st.streaming || strcmp(st.source, "music") != 0)
            break;
        usleep(10000);
    }
}

static int play_from(daemon_t * d, int index, int generation)
{
    if (index < 0 || index >= d->total) return TRACK_FAILED;

    decoder_t dec;
    if (!decoder_open(&dec, d->tracks[index].path)) {
        pthread_mutex_lock(&d->lock);
        snprintf(d->error, sizeof(d->error), "cannot open %.200s", d->tracks[index].tags.title);
        pthread_mutex_unlock(&d->lock);
        return TRACK_FAILED;
    }

    uint64_t duration_ms = dec.rate ? dec.total_frames * 1000ull / dec.rate : 0;
    int stream = shelf_audioc_stream_open(dec.rate, 2, "s16le", "music", 0);
    if (stream < 0) {
        decoder_close(&dec);
        pthread_mutex_lock(&d->lock);
        snprintf(d->error, sizeof(d->error), "audio service unavailable");
        pthread_mutex_unlock(&d->lock);
        return TRACK_FAILED;
    }

    pthread_mutex_lock(&d->lock);
    if (d->quit || d->generation != generation) {
        pthread_mutex_unlock(&d->lock);
        shelf_audioc_stream_abort();
        close(stream);
        decoder_close(&dec);
        return TRACK_ABORTED;
    }
    d->track = index;
    d->position_ms = 0;
    d->duration_ms = duration_ms;
    snprintf(d->title, sizeof(d->title), "%s", d->tracks[index].tags.title);
    d->error[0] = '\0';
    float gain_db = track_gain_db(d, &d->tracks[index].tags);
    int32_t gain_q16 = gain_q16_from_db(gain_db);
    pthread_mutex_unlock(&d->lock);

    shelf_log("play [%d/%d] %s (%uHz, %u ch, %llu ms)",
              index + 1, d->total, d->tracks[index].tags.title, dec.rate, dec.channels,
              (unsigned long long) duration_ms);
    if (gain_db != 0.0f) shelf_log("replaygain: %+.2f dB", gain_db);

    int16_t * out = (int16_t *) malloc((size_t) PERIOD_SIZE * 2 * sizeof(int16_t));
    if (!out) {
        shelf_audioc_stream_abort();
        close(stream);
        decoder_close(&dec);
        pthread_mutex_lock(&d->lock);
        snprintf(d->error, sizeof(d->error), "out of memory");
        pthread_mutex_unlock(&d->lock);
        return TRACK_FAILED;
    }

    int result = TRACK_ABORTED;
    uint64_t decoded = 0;
    for (;;) {
        pthread_mutex_lock(&d->lock);
        int quit = d->quit;
        int cur_gen = d->generation;
        int state = d->state;
        bool seek = d->seek_req;
        uint64_t seek_ms = d->seek_ms;
        if (seek) d->seek_req = 0;
        pthread_mutex_unlock(&d->lock);

        if (quit || cur_gen != generation || state == SHELF_AUDIO_STOPPED) {
            result = TRACK_ABORTED;
            break;
        }

        if (seek) {
            uint64_t target_frame = dec.rate ? seek_ms * dec.rate / 1000ull : 0;
            if (dec.total_frames && target_frame > dec.total_frames)
                target_frame = dec.total_frames;
            /* Restart the PCM stream so audio queued at the old position is
             * dropped instead of played before the new one. */
            shelf_audioc_stream_abort();
            close(stream);
            stream = shelf_audioc_stream_open(dec.rate, 2, "s16le", "music", 0);
            if (stream < 0) {
                pthread_mutex_lock(&d->lock);
                if (d->generation == generation && d->error[0] == '\0')
                    snprintf(d->error, sizeof(d->error), "audio service unavailable");
                pthread_mutex_unlock(&d->lock);
                result = TRACK_FAILED;
                break;
            }
            if (!decoder_seek(&dec, target_frame))
                shelf_log("seek: decoder could not seek to frame %llu",
                          (unsigned long long) target_frame);
            decoded = target_frame;
            uint64_t pos_ms = dec.rate ? decoded * 1000ull / dec.rate : 0;
            if (duration_ms && pos_ms > duration_ms) pos_ms = duration_ms;
            pthread_mutex_lock(&d->lock);
            if (d->generation == generation) d->position_ms = pos_ms;
            pthread_mutex_unlock(&d->lock);
            shelf_log("seek to %llu ms", (unsigned long long) pos_ms);
            continue;
        }

        if (state == SHELF_AUDIO_PAUSED) {
            usleep(20000);
            continue;
        }

        uint32_t frames = decoder_read_stereo(&dec, out, PERIOD_SIZE);
        if (frames == 0) {
            /* End of track: choose the next one under the lock so commands
             * arriving at the boundary are not lost. */
            int next = -1;
            pthread_mutex_lock(&d->lock);
            if (!d->quit && d->generation == generation && d->state != SHELF_AUDIO_STOPPED) {
                next = natural_next(d, index);
                d->seek_req = 0;
                if (next < 0) {
                    d->state = SHELF_AUDIO_STOPPED;
                } else {
                    d->track = next;
                    d->generation++;
                    generation = d->generation;
                }
            }
            pthread_mutex_unlock(&d->lock);

            if (next < 0) {
                result = TRACK_ENDED;
                break;
            }

            decoder_t ndec;
            if (!decoder_open(&ndec, d->tracks[next].path)) {
                pthread_mutex_lock(&d->lock);
                if (d->generation == generation) {
                    snprintf(d->error, sizeof(d->error), "cannot open %.200s",
                             d->tracks[next].tags.title);
                    d->state = SHELF_AUDIO_STOPPED;
                }
                pthread_mutex_unlock(&d->lock);
                result = TRACK_FAILED;
                break;
            }
            uint64_t ndur = ndec.rate ? ndec.total_frames * 1000ull / ndec.rate : 0;
            bool same_rate = ndec.rate == dec.rate;
            if (!same_rate) {
                close(stream);
                wait_stream_end();
                stream = shelf_audioc_stream_open(ndec.rate, 2, "s16le", "music", 0);
                if (stream < 0) {
                    decoder_close(&ndec);
                    pthread_mutex_lock(&d->lock);
                    if (d->generation == generation && d->error[0] == '\0') {
                        snprintf(d->error, sizeof(d->error), "audio service unavailable");
                        d->state = SHELF_AUDIO_STOPPED;
                    }
                    pthread_mutex_unlock(&d->lock);
                    result = TRACK_FAILED;
                    break;
                }
            }
            decoder_close(&dec);
            dec = ndec;
            index = next;
            decoded = 0;
            duration_ms = ndur;
            pthread_mutex_lock(&d->lock);
            if (d->generation == generation) {
                d->position_ms = 0;
                d->duration_ms = ndur;
                snprintf(d->title, sizeof(d->title), "%s", d->tracks[index].tags.title);
                gain_db = track_gain_db(d, &d->tracks[index].tags);
                gain_q16 = gain_q16_from_db(gain_db);
            }
            pthread_mutex_unlock(&d->lock);
            shelf_log("play [%d/%d] %s (%uHz, %u ch, %llu ms)%s",
                      index + 1, d->total, d->tracks[index].tags.title, dec.rate, dec.channels,
                      (unsigned long long) ndur, same_rate ? " (gapless)" : "");
            if (gain_db != 0.0f) shelf_log("replaygain: %+.2f dB", gain_db);
            continue;
        }

        if (gain_q16 != 65536) apply_gain(out, frames, gain_q16);
        if (shelf_audioc_stream_write(stream, out, frames, 2) != 0) {
            result = TRACK_FAILED;
            break;
        }
        decoded += frames;

        pthread_mutex_lock(&d->lock);
        if (d->generation == generation && !d->quit && d->state != SHELF_AUDIO_STOPPED)
            d->position_ms = dec.rate ? decoded * 1000ull / dec.rate : 0;
        pthread_mutex_unlock(&d->lock);
    }

    if (result == TRACK_ABORTED) {
        /* Drop the stream immediately so stop/next/skip does not drain the
         * buffered tail. */
        shelf_audioc_stream_abort();
    }
    if (result == TRACK_FAILED) {
        pthread_mutex_lock(&d->lock);
        if (d->generation == generation && d->error[0] == '\0')
            snprintf(d->error, sizeof(d->error), "playback failed");
        pthread_mutex_unlock(&d->lock);
    }

    close(stream);
    if (result == TRACK_ENDED) wait_stream_end();
    decoder_close(&dec);
    free(out);
    return result;
}

static void * play_thread(void * arg)
{
    daemon_t * d = (daemon_t *) arg;
    for (;;) {
        pthread_mutex_lock(&d->lock);
        while (!d->quit && d->state == SHELF_AUDIO_STOPPED)
            pthread_cond_wait(&d->cond, &d->lock);
        if (d->quit) {
            pthread_mutex_unlock(&d->lock);
            break;
        }
        int generation = d->generation;
        int index = d->track;
        int total = d->total;
        pthread_mutex_unlock(&d->lock);

        if (index < 0 || index >= total) {
            pthread_mutex_lock(&d->lock);
            if (d->generation == generation) d->state = SHELF_AUDIO_STOPPED;
            pthread_mutex_unlock(&d->lock);
            continue;
        }

        int result = play_from(d, index, generation);

        pthread_mutex_lock(&d->lock);
        if (d->quit) {
            pthread_mutex_unlock(&d->lock);
            break;
        }
        if (d->generation == generation && result != TRACK_ABORTED)
            d->state = SHELF_AUDIO_STOPPED;
        pthread_mutex_unlock(&d->lock);
    }
    return NULL;
}

/* -------------------------------------------------------------- commands */

static void handle_command(daemon_t * d, char * line)
{
    char * nl = strpbrk(line, "\r\n");
    if (nl) *nl = '\0';
    if (!line[0]) return;
    shelf_log("command: %s", line);

    bool save = false;
    pthread_mutex_lock(&d->lock);
    if (strcmp(line, "play") == 0) {
        if (d->total > 0) {
            d->state = SHELF_AUDIO_PLAYING;
            d->generation++;
            d->seek_req = 0;
        } else {
            snprintf(d->error, sizeof(d->error), "no tracks");
        }
    } else if (strncmp(line, "play ", 5) == 0) {
        int index = atoi(line + 5);
        if (index >= 0 && index < d->total) {
            d->track = index;
            d->state = SHELF_AUDIO_PLAYING;
            d->generation++;
            d->seek_req = 0;
            if (d->mode == MODE_SHUFFLE) shuffle_sync(d);
        } else {
            snprintf(d->error, sizeof(d->error), "bad track index");
        }
    } else if (strcmp(line, "toggle") == 0) {
        if (d->state == SHELF_AUDIO_STOPPED) {
            if (d->total > 0) {
                d->state = SHELF_AUDIO_PLAYING;
                d->generation++;
                d->seek_req = 0;
            }
        } else if (d->state == SHELF_AUDIO_PLAYING) {
            d->state = SHELF_AUDIO_PAUSED;
        } else {
            d->state = SHELF_AUDIO_PLAYING;
        }
    } else if (strcmp(line, "pause") == 0) {
        if (d->state == SHELF_AUDIO_PLAYING) d->state = SHELF_AUDIO_PAUSED;
    } else if (strcmp(line, "resume") == 0) {
        if (d->state == SHELF_AUDIO_PAUSED) d->state = SHELF_AUDIO_PLAYING;
    } else if (strcmp(line, "stop") == 0) {
        d->state = SHELF_AUDIO_STOPPED;
        d->generation++;
        d->seek_req = 0;
    } else if (strcmp(line, "next") == 0 || strcmp(line, "prev") == 0) {
        if (d->total > 0) {
            int delta = strcmp(line, "next") == 0 ? 1 : -1;
            d->track = manual_step(d, delta);
            d->generation++;
            d->seek_req = 0;
            if (d->state == SHELF_AUDIO_STOPPED) d->state = SHELF_AUDIO_PLAYING;
        }
    } else if (strncmp(line, "seek ", 5) == 0) {
        long long ms = atoll(line + 5);
        if (ms < 0) ms = 0;
        if (d->state != SHELF_AUDIO_STOPPED) {
            d->seek_req = 1;
            d->seek_ms = (uint64_t) ms;
        }
    } else if (strncmp(line, "set_mode ", 9) == 0 || strncmp(line, "mode ", 5) == 0) {
        const char * val = strncmp(line, "set_mode ", 9) == 0 ? line + 9 : line + 5;
        char arg[32];
        int m = sscanf(val, "%31s", arg) == 1 ? parse_mode(arg) : -1;
        if (m < 0) {
            snprintf(d->error, sizeof(d->error), "bad mode");
        } else {
            d->mode = m;
            if (m == MODE_SHUFFLE) {
                shuffle_build(d);
            } else {
                free(d->shuffle_order);
                d->shuffle_order = NULL;
                d->shuffle_pos = 0;
            }
            d->error[0] = '\0';
            save = true;
        }
    } else if (strncmp(line, "rgain ", 6) == 0 || strncmp(line, "set_rgain ", 10) == 0) {
        const char * val = strncmp(line, "rgain ", 6) == 0 ? line + 6 : line + 10;
        char arg[32];
        int rg = sscanf(val, "%31s", arg) == 1 ? parse_rgain(arg) : -1;
        if (rg < 0) {
            snprintf(d->error, sizeof(d->error), "bad rgain");
        } else {
            d->rgain = rg;
            d->error[0] = '\0';
            save = true;
        }
    } else if (strcmp(line, "quit") == 0) {
        d->quit = 1;
        d->state = SHELF_AUDIO_STOPPED;
        d->generation++;
        d->seek_req = 0;
    } else {
        snprintf(d->error, sizeof(d->error), "unknown command");
    }
    pthread_cond_broadcast(&d->cond);
    pthread_mutex_unlock(&d->lock);
    if (save) save_config(d);
    write_state(d);
}

int main(void)
{
    signal(SIGPIPE, SIG_IGN);
    srand((unsigned int) time(NULL) ^ (unsigned int) getpid());

    daemon_t d;
    memset(&d, 0, sizeof(d));
    pthread_mutex_init(&d.lock, NULL);
    pthread_cond_init(&d.cond, NULL);
    d.state = SHELF_AUDIO_STOPPED;
    d.mode = MODE_REPEAT_ALL;
    d.rgain = RGAIN_OFF;

    shelf_log("=== shelf-musicd starting (root=%s)", shelf_root());
    load_config(&d);

    unlink(SHELFD_LIST);
    unlink(SHELFD_FIFO);
    if (mkfifo(SHELFD_FIFO, 0666) != 0) {
        shelf_log("mkfifo %s failed: %s", SHELFD_FIFO, strerror(errno));
        return 1;
    }
    int fifo = open(SHELFD_FIFO, O_RDWR | O_NONBLOCK | O_CLOEXEC);
    if (fifo < 0) {
        shelf_log("open %s failed: %s", SHELFD_FIFO, strerror(errno));
        return 1;
    }

    d.scanning = 1;
    write_state(&d);

    pthread_t worker;
    if (pthread_create(&worker, NULL, play_thread, &d) != 0) {
        shelf_log("pthread_create failed");
        close(fifo);
        return 1;
    }

    shelf_library_t library;
    memset(&library, 0, sizeof(library));
    if (!shelf_library_scan(&library))
        shelf_log("library scan incomplete (out of memory)");

    pthread_mutex_lock(&d.lock);
    d.tracks = library.tracks;
    d.total = library.count;
    d.track = 0;
    d.scanning = 0;
    d.state = SHELF_AUDIO_STOPPED;
    if (d.mode == MODE_SHUFFLE) shuffle_build(&d);
    pthread_mutex_unlock(&d.lock);
    write_list(&d);
    write_state(&d);

    char pending[1024];
    size_t pending_len = 0;
    uint64_t last_state = monotonic_ms();
    for (;;) {
        struct pollfd pfd;
        pfd.fd = fifo;
        pfd.events = POLLIN;
        pfd.revents = 0;
        int pr = poll(&pfd, 1, 100);
        if (pr > 0 && (pfd.revents & POLLIN)) {
            char buf[512];
            ssize_t n = read(fifo, buf, sizeof(buf));
            for (ssize_t i = 0; i < n; i++) {
                if (buf[i] == '\n') {
                    pending[pending_len] = '\0';
                    handle_command(&d, pending);
                    pending_len = 0;
                } else if (pending_len + 1 < sizeof(pending)) {
                    pending[pending_len++] = buf[i];
                }
            }
        }

        pthread_mutex_lock(&d.lock);
        int quit = d.quit;
        pthread_mutex_unlock(&d.lock);
        if (quit) break;

        uint64_t now = monotonic_ms();
        if (now - last_state >= 250) {
            write_state(&d);
            last_state = now;
        }
    }

    pthread_mutex_lock(&d.lock);
    d.quit = 1;
    d.state = SHELF_AUDIO_STOPPED;
    d.generation++;
    pthread_cond_broadcast(&d.cond);
    pthread_mutex_unlock(&d.lock);
    pthread_join(worker, NULL);
    close(fifo);
    unlink(SHELFD_FIFO);
    free(d.shuffle_order);
    shelf_library_free(&library);
    shelf_log("shelf-musicd exited");
    return 0;
}
