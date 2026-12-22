/* Background audio service for Shelf.
 *
 * Owns the ALSA output and a playlist scanned from <SHELF_ROOT>/music. The UI
 * only sends commands through /tmp/shelfd.fifo and reads /tmp/shelfd.state and
 * /tmp/shelfd.list, so playback continues while the launcher is on the home
 * screen (or any other foreground view).
 */
#define _GNU_SOURCE
#include "shelf.h"
#include "shelf_audio.h"
#include "shelf_aout.h"
#include "shelf_library.h"
#include "shelf_dsp.h"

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
#define DEFAULT_VOLUME 60
#define HW_VOLUME_MAX_RAW 230

typedef struct {
    pthread_mutex_t lock;
    pthread_cond_t cond;
    int state;
    int track;
    int total;
    int generation;
    int quit;
    int volume;
    int use_sw_gain;
    int sw_gain_percent;
    int scanning;
    shelf_eq_config_t eq;
    int eq_version;
    int eq_dirty;
    uint64_t eq_dirty_since;
    uint64_t position_ms;
    uint64_t duration_ms;
    char title[256];
    char error[256];
    char eq_cfg_path[PATH_MAX];
    shelf_track_t * tracks;
} daemon_t;

typedef struct {
    int type; /* 1 wav, 2 flac, 3 mp3, 4 aac, 5 m4a, 6 opus, 7 vorbis */
    drwav wav;
    drflac * flac;
    drmp3 mp3;
    vorbis_decoder_wrap_t * vorbis;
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

static int volume_percent_to_raw(int percent)
{
    if (percent <= 0) return HW_VOLUME_MAX_RAW;
    if (percent >= 100) return 0;
    double v = (double) percent / 100.0;
    double db = -70.0 * (1.0 - pow(v, 0.53));
    int raw = (int) lround(-db / 0.34);
    if (raw < 0) raw = 0;
    if (raw > HW_VOLUME_MAX_RAW) raw = HW_VOLUME_MAX_RAW;
    return raw;
}

/* Software fallback follows the same dB curve as the codec volume. */
static int volume_percent_to_sw_gain(int percent)
{
    if (percent <= 0) return 0;
    if (percent >= 100) return 100;
    double v = (double) percent / 100.0;
    double db = -70.0 * (1.0 - pow(v, 0.53));
    int gain = (int) lround(pow(10.0, db / 20.0) * 100.0);
    if (gain < 0) gain = 0;
    if (gain > 100) gain = 100;
    return gain;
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
        snprintf(path, sizeof(path), "%s", t->path);
        snprintf(title, sizeof(title), "%s", t->tags.title);
        snprintf(artist, sizeof(artist), "%s", t->tags.artist);
        snprintf(album, sizeof(album), "%s", t->tags.album);
        single_line(path);
        single_line(title);
        single_line(artist);
        single_line(album);
        fprintf(f, "%s\t%s\t%s\t%s\t%llu\t%s\t%d\n",
                path, title, artist, album,
                (unsigned long long) t->tags.duration_ms, t->format, t->tags.track);
    }
    fclose(f);
    rename(SHELFD_LIST ".tmp", SHELFD_LIST);
}

static void write_state(daemon_t * d)
{
    int state, track, total, volume, scanning;
    uint64_t pos, duration;
    char title[256], error[256];
    char * title_copy = title;
    char * error_copy = error;

    pthread_mutex_lock(&d->lock);
    state = d->state;
    track = d->track;
    total = d->total;
    volume = d->volume;
    scanning = d->scanning;
    pos = d->position_ms;
    duration = d->duration_ms;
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
    fprintf(f, "volume=%d\n", volume);
    fprintf(f, "scanning=%d\n", scanning);
    fprintf(f, "position_ms=%llu\n", (unsigned long long) pos);
    fprintf(f, "duration_ms=%llu\n", (unsigned long long) duration);
    fprintf(f, "title=%s\n", title);
    fprintf(f, "error=%s\n", error);
    fclose(f);
    rename(SHELFD_STATE ".tmp", SHELFD_STATE);
}

static void eq_write_state(daemon_t * d)
{
    shelf_eq_config_t copy;
    pthread_mutex_lock(&d->lock);
    copy = d->eq;
    pthread_mutex_unlock(&d->lock);
    if (!shelf_eq_save(SHELFD_EQ, &copy))
        shelf_log("cannot write %s: %s", SHELFD_EQ, strerror(errno));
}

/* -------------------------------------------------------------- decoders */

static void decoder_close(decoder_t * dec)
{
    if (!dec) return;
    if (dec->type == 1) drwav_uninit(&dec->wav);
    else if (dec->type == 2 && dec->flac) drflac_close(dec->flac);
    else if (dec->type == 3) drmp3_uninit(&dec->mp3);
    else if (dec->type == 7 && dec->vorbis) vorbis_close(dec->vorbis);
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

/* -------------------------------------------------------------- playback */

static int play_track(daemon_t * d, int index, int generation)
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
    shelf_aout_t * aout = shelf_aout_open(dec.rate, 2);
    if (!aout) {
        decoder_close(&dec);
        pthread_mutex_lock(&d->lock);
        snprintf(d->error, sizeof(d->error), "audio output unavailable");
        pthread_mutex_unlock(&d->lock);
        return TRACK_FAILED;
    }

    shelf_eq_config_t eq_cfg;
    int dsp_version;
    pthread_mutex_lock(&d->lock);
    if (d->quit || d->generation != generation) {
        pthread_mutex_unlock(&d->lock);
        shelf_aout_close(aout);
        decoder_close(&dec);
        return TRACK_ABORTED;
    }
    eq_cfg = d->eq;
    dsp_version = d->eq_version;
    d->position_ms = 0;
    d->duration_ms = duration_ms;
    snprintf(d->title, sizeof(d->title), "%s", d->tracks[index].tags.title);
    d->error[0] = '\0';
    pthread_mutex_unlock(&d->lock);

    shelf_dsp_t dsp;
    shelf_dsp_init(&dsp, (int) dec.rate, &eq_cfg);

    shelf_log("play [%d/%d] %s (%uHz, %u ch, %llu ms)",
              index + 1, d->total, d->tracks[index].tags.title, dec.rate, dec.channels,
              (unsigned long long) duration_ms);

    int16_t * out = (int16_t *) malloc((size_t) PERIOD_SIZE * 2 * sizeof(int16_t));
    if (!out) {
        shelf_aout_close(aout);
        decoder_close(&dec);
        pthread_mutex_lock(&d->lock);
        snprintf(d->error, sizeof(d->error), "out of memory");
        pthread_mutex_unlock(&d->lock);
        return TRACK_FAILED;
    }

    int result = TRACK_ABORTED;
    uint64_t decoded = 0;
    for (;;) {
        shelf_eq_config_t new_eq;
        pthread_mutex_lock(&d->lock);
        int quit = d->quit;
        int cur_gen = d->generation;
        int state = d->state;
        int use_sw_gain = d->use_sw_gain;
        int sw_gain = d->sw_gain_percent;
        int eq_version = d->eq_version;
        if (eq_version != dsp_version) new_eq = d->eq;
        pthread_mutex_unlock(&d->lock);

        if (eq_version != dsp_version) {
            shelf_dsp_configure(&dsp, &new_eq);
            dsp_version = eq_version;
        }

        if (quit || cur_gen != generation || state == SHELF_AUDIO_STOPPED) {
            result = TRACK_ABORTED;
            break;
        }

        if (state == SHELF_AUDIO_PAUSED) {
            memset(out, 0, (size_t) PERIOD_SIZE * 2 * sizeof(int16_t));
            if (shelf_aout_write(aout, out, PERIOD_SIZE) != 0) {
                result = TRACK_FAILED;
                break;
            }
            continue;
        }

        uint32_t frames = decoder_read_stereo(&dec, out, PERIOD_SIZE);
        if (frames == 0) {
            result = TRACK_ENDED;
            break;
        }
        shelf_dsp_process(&dsp, out, frames);
        if (use_sw_gain) {
            for (uint32_t i = 0; i < frames * 2; i++)
                out[i] = (int16_t) ((int32_t) out[i] * sw_gain / 100);
        }
        if (shelf_aout_write(aout, out, frames) != 0) {
            result = TRACK_FAILED;
            break;
        }
        decoded += frames;

        pthread_mutex_lock(&d->lock);
        if (d->generation == generation && !d->quit && d->state != SHELF_AUDIO_STOPPED)
            d->position_ms = decoded * 1000ull / dec.rate;
        pthread_mutex_unlock(&d->lock);
    }

    if (result == TRACK_ENDED) {
        pthread_mutex_lock(&d->lock);
        int drain = (d->generation == generation && !d->quit && d->state != SHELF_AUDIO_STOPPED);
        pthread_mutex_unlock(&d->lock);
        if (drain) shelf_aout_drain(aout);
    }
    if (result == TRACK_FAILED) {
        pthread_mutex_lock(&d->lock);
        if (d->generation == generation && d->error[0] == '\0')
            snprintf(d->error, sizeof(d->error), "playback failed");
        pthread_mutex_unlock(&d->lock);
    }

    shelf_aout_close(aout);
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

        int result = play_track(d, index, generation);

        pthread_mutex_lock(&d->lock);
        if (d->quit) {
            pthread_mutex_unlock(&d->lock);
            break;
        }
        if (d->generation != generation) {
            pthread_mutex_unlock(&d->lock);
            continue;
        }
        if (result == TRACK_ENDED) {
            if (d->state != SHELF_AUDIO_STOPPED && d->total > 0) {
                d->track = (d->track + 1) % d->total;
                d->generation++;
            }
            pthread_mutex_unlock(&d->lock);
            continue;
        }
        if (result == TRACK_FAILED) {
            d->state = SHELF_AUDIO_STOPPED;
            pthread_mutex_unlock(&d->lock);
            continue;
        }
        /* Aborted without a new generation should not happen, but do not spin. */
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

    bool eq_changed = false;
    int new_volume = -1;
    pthread_mutex_lock(&d->lock);
    if (strcmp(line, "play") == 0) {
        if (d->total > 0) {
            d->state = SHELF_AUDIO_PLAYING;
            d->generation++;
        } else {
            snprintf(d->error, sizeof(d->error), "no tracks");
        }
    } else if (strncmp(line, "play ", 5) == 0) {
        int index = atoi(line + 5);
        if (index >= 0 && index < d->total) {
            d->track = index;
            d->state = SHELF_AUDIO_PLAYING;
            d->generation++;
        } else {
            snprintf(d->error, sizeof(d->error), "bad track index");
        }
    } else if (strcmp(line, "toggle") == 0) {
        if (d->state == SHELF_AUDIO_STOPPED) {
            if (d->total > 0) {
                d->state = SHELF_AUDIO_PLAYING;
                d->generation++;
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
    } else if (strcmp(line, "next") == 0 || strcmp(line, "prev") == 0) {
        if (d->total > 0) {
            int delta = strcmp(line, "next") == 0 ? 1 : d->total - 1;
            d->track = (d->track + delta) % d->total;
            d->generation++;
            if (d->state == SHELF_AUDIO_STOPPED) d->state = SHELF_AUDIO_PLAYING;
        }
    } else if (strcmp(line, "quit") == 0) {
        d->quit = 1;
        d->state = SHELF_AUDIO_STOPPED;
        d->generation++;
    } else if (strncmp(line, "volume ", 7) == 0) {
        int v = atoi(line + 7);
        if (v < 0) v = 0;
        if (v > 100) v = 100;
        d->volume = v;
        new_volume = v;
    } else if (strcmp(line, "eq on") == 0) {
        d->eq.enabled = true;
        d->eq_version++;
        d->eq_dirty = 1;
        d->eq_dirty_since = monotonic_ms();
        eq_changed = true;
    } else if (strcmp(line, "eq off") == 0) {
        d->eq.enabled = false;
        d->eq_version++;
        d->eq_dirty = 1;
        d->eq_dirty_since = monotonic_ms();
        eq_changed = true;
    } else if (strncmp(line, "eq preset ", 10) == 0) {
        int preset = atoi(line + 10);
        if (shelf_eq_set_preset(&d->eq, preset)) {
            d->eq_version++;
            d->eq_dirty = 1;
            d->eq_dirty_since = monotonic_ms();
            eq_changed = true;
        }
    } else if (strncmp(line, "eq band ", 8) == 0) {
        int band = 0, value = 0;
        if (sscanf(line + 8, "%d %d", &band, &value) == 2 &&
            band >= 0 && band < SHELF_EQ_BANDS) {
            if (value < SHELF_EQ_BAND_MIN_DB) value = SHELF_EQ_BAND_MIN_DB;
            if (value > SHELF_EQ_BAND_MAX_DB) value = SHELF_EQ_BAND_MAX_DB;
            d->eq.gain_db[band] = value;
            d->eq.preset = -1;
            d->eq_version++;
            d->eq_dirty = 1;
            d->eq_dirty_since = monotonic_ms();
            eq_changed = true;
        }
    } else if (strcmp(line, "eq reset") == 0) {
        bool enabled = d->eq.enabled;
        shelf_eq_defaults(&d->eq);
        d->eq.enabled = enabled;
        d->eq_version++;
        d->eq_dirty = 1;
        d->eq_dirty_since = monotonic_ms();
        eq_changed = true;
    } else {
        snprintf(d->error, sizeof(d->error), "unknown command");
    }
    pthread_cond_broadcast(&d->cond);
    pthread_mutex_unlock(&d->lock);
    if (eq_changed) eq_write_state(d);
    if (new_volume >= 0) {
        int raw = volume_percent_to_raw(new_volume);
        int hw = shelf_aout_set_volume_raw(raw);
        pthread_mutex_lock(&d->lock);
        d->use_sw_gain = hw ? 0 : 1;
        d->sw_gain_percent = hw ? 100 : volume_percent_to_sw_gain(new_volume);
        pthread_mutex_unlock(&d->lock);
        write_state(d);
    }
}

int main(void)
{
    signal(SIGPIPE, SIG_IGN);

    daemon_t d;
    memset(&d, 0, sizeof(d));
    pthread_mutex_init(&d.lock, NULL);
    pthread_cond_init(&d.cond, NULL);
    d.state = SHELF_AUDIO_STOPPED;
    d.volume = DEFAULT_VOLUME;

    shelf_log("=== shelfd starting (root=%s)", shelf_root());

    int raw = volume_percent_to_raw(d.volume);
    int hw_volume = shelf_aout_set_volume_raw(raw);
    d.use_sw_gain = hw_volume ? 0 : 1;
    d.sw_gain_percent = hw_volume ? 100 : volume_percent_to_sw_gain(d.volume);
    shelf_log("volume: %d%% -> raw %d, hardware=%s, software-gain=%d%%",
              d.volume, raw, hw_volume ? "yes" : "no", d.sw_gain_percent);

    shelf_path(d.eq_cfg_path, sizeof(d.eq_cfg_path), "/audio.cfg");
    if (!shelf_eq_load(d.eq_cfg_path, &d.eq))
        shelf_eq_defaults(&d.eq);
    d.eq_version = 0;
    if (!shelf_eq_save(SHELFD_EQ, &d.eq))
        shelf_log("cannot write %s: %s", SHELFD_EQ, strerror(errno));
    shelf_log("eq: %s, preset %s", d.eq.enabled ? "on" : "off",
              shelf_eq_preset_name(d.eq.preset));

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

        int save_eq = 0;
        shelf_eq_config_t eq_copy;
        pthread_mutex_lock(&d.lock);
        if (d.eq_dirty && now - d.eq_dirty_since >= 1200) {
            eq_copy = d.eq;
            d.eq_dirty = 0;
            save_eq = 1;
        }
        pthread_mutex_unlock(&d.lock);
        if (save_eq && !shelf_eq_save(d.eq_cfg_path, &eq_copy))
            shelf_log("cannot write %s: %s", d.eq_cfg_path, strerror(errno));
    }

    int save_eq = 0;
    shelf_eq_config_t eq_copy;
    pthread_mutex_lock(&d.lock);
    if (d.eq_dirty) {
        eq_copy = d.eq;
        d.eq_dirty = 0;
        save_eq = 1;
    }
    d.quit = 1;
    d.state = SHELF_AUDIO_STOPPED;
    d.generation++;
    pthread_cond_broadcast(&d.cond);
    pthread_mutex_unlock(&d.lock);
    if (save_eq && !shelf_eq_save(d.eq_cfg_path, &eq_copy))
        shelf_log("cannot write %s: %s", d.eq_cfg_path, strerror(errno));
    pthread_join(worker, NULL);
    close(fifo);
    unlink(SHELFD_FIFO);
    shelf_library_free(&library);
    shelf_log("shelfd exited");
    return 0;
}
