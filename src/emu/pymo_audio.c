#define _GNU_SOURCE
#include "pymo_emu.h"

#include <cpymo_audio.h>
#include <cpymo_engine.h>
#include <cpymo_assetloader.h>
#include <cpymo_package.h>

#include <errno.h>
#include <pthread.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "shelf_audioc.h"

#define DR_MP3_IMPLEMENTATION
#define DR_MP3_NO_STDIO
#include "dr_mp3.h"
#define DR_WAV_IMPLEMENTATION
#define DR_WAV_NO_STDIO
#include "dr_wav.h"

#define EMU_OUT_RATE 44100
#define EMU_OUT_CHANNELS 2
#define EMU_BLOCK_FRAMES 1024
#define EMU_IN_CAP 4096
#define EMU_DEC_CHUNK 2048

enum { SRC_NONE = 0, SRC_FILE, SRC_PKG };
enum { DEC_NONE = 0, DEC_MP3, DEC_WAV };

typedef struct {
    int kind;
    FILE * fp;
    cpymo_package_stream_reader reader;
    size_t size;
    size_t pos;
} emu_src_t;

typedef struct {
    bool active;
    bool loop;
    float volume;
    emu_src_t src;
    int dec_kind;
    bool decoder_ok;
    drmp3 mp3;
    drwav wav;
    unsigned src_rate;
    unsigned src_channels;
    int16_t * raw;
    size_t raw_frames_cap;
    int16_t * in;
    size_t in_cap;
    size_t in_frames;
    size_t in_read;
    double frac;
    bool eof;
} emu_channel_t;

typedef struct pymo_audio_system {
    pthread_mutex_t mu;
    float volumes[CPYMO_AUDIO_MAX_CHANNELS];
    bool enabled;
    int out_fd;
    pthread_t thread;
    bool thread_started;
    bool quit;
    emu_channel_t ch[CPYMO_AUDIO_MAX_CHANNELS];
    char * bgm_name;
    char * se_name;
} pymo_audio_t;

static pymo_audio_t * get_sys(const cpymo_audio_system * s)
{
    return s ? (pymo_audio_t *) (*s) : NULL;
}

static pymo_audio_t * get_sys_mut(cpymo_audio_system * s)
{
    return s ? (pymo_audio_t *) (*s) : NULL;
}

/* ---------------------------------------------------- stream source */

static bool src_open_file(emu_src_t * s, const char * path)
{
    memset(s, 0, sizeof(*s));
    s->fp = fopen(path, "rb");
    if (!s->fp) return false;
    if (fseek(s->fp, 0, SEEK_END) != 0) {
        fclose(s->fp);
        s->fp = NULL;
        return false;
    }
    long end = ftell(s->fp);
    if (end < 0) {
        fclose(s->fp);
        s->fp = NULL;
        return false;
    }
    s->size = (size_t) end;
    fseek(s->fp, 0, SEEK_SET);
    s->pos = 0;
    s->kind = SRC_FILE;
    return true;
}

static bool src_open_pkg(emu_src_t * s, const cpymo_package_stream_reader * reader)
{
    memset(s, 0, sizeof(*s));
    s->kind = SRC_PKG;
    s->reader = *reader;
    s->size = reader->file_length;
    s->pos = 0;
    cpymo_package_stream_reader_seek(0, &s->reader);
    return true;
}

static void src_close(emu_src_t * s)
{
    if (s->kind == SRC_FILE && s->fp) fclose(s->fp);
    s->fp = NULL;
    s->kind = SRC_NONE;
    s->size = 0;
    s->pos = 0;
}

static size_t src_read(emu_src_t * s, void * buf, size_t n)
{
    if (s->kind == SRC_NONE || !buf || s->pos >= s->size) return 0;
    if (n > s->size - s->pos) n = s->size - s->pos;
    size_t got = 0;
    if (s->kind == SRC_FILE) {
        got = fread(buf, 1, n, s->fp);
    } else {
        got = cpymo_package_stream_reader_read((char *) buf, n, &s->reader);
    }
    s->pos += got;
    return got;
}

static bool src_seek_abs(emu_src_t * s, int64_t pos)
{
    if (pos < 0) return false;
    if ((uint64_t) pos > s->size) pos = (int64_t) s->size;
    if (s->kind == SRC_FILE) {
        if (fseek(s->fp, (long) pos, SEEK_SET) != 0) return false;
    } else if (s->kind == SRC_PKG) {
        if (cpymo_package_stream_reader_seek((size_t) pos, &s->reader) != CPYMO_ERR_SUCC)
            return false;
    } else {
        return false;
    }
    s->pos = (size_t) pos;
    return true;
}

static bool src_seek_rel(emu_src_t * s, int offset, int origin)
{
    int64_t base;
    if (origin == 0) base = 0;
    else if (origin == 1) base = (int64_t) s->pos;
    else base = (int64_t) s->size;
    return src_seek_abs(s, base + offset);
}

static size_t cb_read(void * user, void * buf, size_t n)
{
    return src_read((emu_src_t *) user, buf, n);
}

static drmp3_bool32 cb_mp3_seek(void * user, int offset, drmp3_seek_origin origin)
{
    return src_seek_rel((emu_src_t *) user, offset, (int) origin) ? DRMP3_TRUE : DRMP3_FALSE;
}

static drmp3_bool32 cb_mp3_tell(void * user, drmp3_int64 * cur)
{
    *cur = (drmp3_int64) ((emu_src_t *) user)->pos;
    return DRMP3_TRUE;
}

static drwav_bool32 cb_wav_seek(void * user, int offset, drwav_seek_origin origin)
{
    return src_seek_rel((emu_src_t *) user, offset, (int) origin) ? DRWAV_TRUE : DRWAV_FALSE;
}

static drwav_bool32 cb_wav_tell(void * user, drwav_int64 * cur)
{
    *cur = (drwav_int64) ((emu_src_t *) user)->pos;
    return DRWAV_TRUE;
}

/* ------------------------------------------------------- channels */

static void channel_close_locked(emu_channel_t * c)
{
    if (c->decoder_ok) {
        if (c->dec_kind == DEC_MP3) drmp3_uninit(&c->mp3);
        else if (c->dec_kind == DEC_WAV) drwav_uninit(&c->wav);
    }
    src_close(&c->src);
    free(c->raw);
    free(c->in);
    float vol = c->volume;
    memset(c, 0, sizeof(*c));
    c->volume = vol;
}

static int detect_audio_kind(emu_src_t * s)
{
    uint8_t h[12];
    src_seek_abs(s, 0);
    size_t n = src_read(s, h, sizeof(h));
    src_seek_abs(s, 0);
    if (n >= 12 && memcmp(h, "RIFF", 4) == 0 && memcmp(h + 8, "WAVE", 4) == 0)
        return DEC_WAV;
    if (n >= 3 && memcmp(h, "ID3", 3) == 0) return DEC_MP3;
    if (n >= 2 && h[0] == 0xFF && (h[1] & 0xE0) == 0xE0) return DEC_MP3;
    return DEC_NONE;
}

static bool channel_init_decoder(emu_channel_t * c)
{
    if (c->decoder_ok) {
        if (c->dec_kind == DEC_MP3) drmp3_uninit(&c->mp3);
        else if (c->dec_kind == DEC_WAV) drwav_uninit(&c->wav);
        c->decoder_ok = false;
    }
    if (!src_seek_abs(&c->src, 0)) return false;
    memset(&c->mp3, 0, sizeof(c->mp3));
    memset(&c->wav, 0, sizeof(c->wav));
    if (c->dec_kind == DEC_MP3) {
        if (!drmp3_init(&c->mp3, cb_read, cb_mp3_seek, cb_mp3_tell, NULL,
                        &c->src, NULL)) {
            emu_log("[pymo] mp3 decoder init failed");
            return false;
        }
        c->src_rate = c->mp3.sampleRate;
        c->src_channels = c->mp3.channels;
        c->decoder_ok = true;
    } else if (c->dec_kind == DEC_WAV) {
        if (!drwav_init(&c->wav, cb_read, cb_wav_seek, cb_wav_tell,
                        &c->src, NULL)) {
            emu_log("[pymo] wav decoder init failed");
            return false;
        }
        c->src_rate = c->wav.sampleRate;
        c->src_channels = c->wav.channels;
        c->decoder_ok = true;
    } else {
        return false;
    }
    if (c->src_rate == 0 || c->src_channels == 0) return false;
    if (c->raw_frames_cap < EMU_DEC_CHUNK) {
        int16_t * nr = (int16_t *) realloc(c->raw,
                         EMU_DEC_CHUNK * c->src_channels * sizeof(int16_t));
        if (!nr) return false;
        c->raw = nr;
        c->raw_frames_cap = EMU_DEC_CHUNK;
    }
    c->frac = 0.0;
    c->eof = false;
    emu_log("[pymo] audio channel %s: %uHz %uch", c->dec_kind == DEC_MP3 ? "mp3" : "wav",
            c->src_rate, c->src_channels);
    return true;
}

static size_t channel_decode_native(emu_channel_t * c, size_t want)
{
    if (!c->decoder_ok || want == 0) return 0;
    if (want > c->raw_frames_cap) want = c->raw_frames_cap;
    if (c->dec_kind == DEC_MP3)
        return (size_t) drmp3_read_pcm_frames_s16(&c->mp3, want, c->raw);
    if (c->dec_kind == DEC_WAV)
        return (size_t) drwav_read_pcm_frames_s16(&c->wav, want, c->raw);
    return 0;
}

static void channel_append_native(emu_channel_t * c, size_t frames)
{
    size_t room = c->in_cap - c->in_frames;
    if (frames > room) frames = room;
    for (size_t i = 0; i < frames; i++) {
        int16_t l, r;
        if (c->src_channels == 1) {
            l = r = c->raw[i];
        } else {
            l = c->raw[i * c->src_channels];
            r = c->raw[i * c->src_channels + 1];
        }
        size_t o = (c->in_frames + i) * 2;
        c->in[o] = l;
        c->in[o + 1] = r;
    }
    c->in_frames += frames;
}

static void channel_fill_input(emu_channel_t * c)
{
    if (!c->decoder_ok || !c->in) return;
    if (c->in_read > 0) {
        size_t remain = c->in_frames - c->in_read;
        if (remain > 0)
            memmove(c->in, c->in + c->in_read * 2, remain * 2 * sizeof(int16_t));
        c->in_frames = remain;
        c->in_read = 0;
    }
    bool restarted = false;
    while (c->in_frames < c->in_cap) {
        size_t want = c->in_cap - c->in_frames;
        if (want > EMU_DEC_CHUNK) want = EMU_DEC_CHUNK;
        size_t got = channel_decode_native(c, want);
        if (got > 0) {
            channel_append_native(c, got);
            continue;
        }
        if (c->loop && !restarted) {
            restarted = true;
            if (channel_init_decoder(c)) continue;
        }
        c->eof = true;
        break;
    }
}

static bool channel_start_locked(emu_channel_t * c, emu_src_t * src,
                                 const char * filename, const cpymo_package_stream_reader * pkg,
                                 bool loop)
{
    (void) filename;
    channel_close_locked(c);
    if (pkg) {
        if (!src_open_pkg(&c->src, pkg)) return false;
    } else {
        if (!src_open_file(&c->src, filename)) return false;
    }
    c->dec_kind = detect_audio_kind(&c->src);
    if (c->dec_kind == DEC_NONE) {
        emu_log("[pymo] unsupported audio format: %s", filename ? filename : "(package)");
        channel_close_locked(c);
        return false;
    }
    c->in_cap = EMU_IN_CAP;
    c->in = (int16_t *) malloc(c->in_cap * 2 * sizeof(int16_t));
    if (!c->in) {
        channel_close_locked(c);
        return false;
    }
    c->loop = loop;
    c->frac = 0.0;
    c->in_frames = 0;
    c->in_read = 0;
    if (!channel_init_decoder(c)) {
        channel_close_locked(c);
        return false;
    }
    // Pre-fill a little so the first mixed block starts immediately.
    channel_fill_input(c);
    c->active = true;
    return true;
}

static inline int clamp_i16(int v)
{
    if (v > 32767) return 32767;
    if (v < -32768) return -32768;
    return v;
}

static void channel_mix_locked(emu_channel_t * c, int32_t * mix, int frames)
{
    if (!c->active) return;
    double ratio = (double) c->src_rate / (double) EMU_OUT_RATE;
    if (ratio <= 0.0) ratio = 1.0;
    int produced = 0;
    while (produced < frames) {
        size_t avail = c->in_frames - c->in_read;
        if (avail < 2) {
            if (c->eof && avail == 0) {
                c->active = false;
                break;
            }
            channel_fill_input(c);
            avail = c->in_frames - c->in_read;
            if (avail == 0) {
                c->active = false;
                break;
            }
        }
        const int16_t * a = c->in + c->in_read * 2;
        const int16_t * b = avail >= 2 ? a + 2 : a;
        float f = (float) c->frac;
        float gain = c->volume * 2.5f;
        if (gain > 1.0f) gain = 1.0f;
        int l = (int) ((a[0] * (1.0f - f) + b[0] * f) * gain);
        int r = (int) ((a[1] * (1.0f - f) + b[1] * f) * gain);
        mix[produced * 2] += l;
        mix[produced * 2 + 1] += r;
        produced++;
        c->frac += ratio;
        while (c->frac >= 1.0) {
            c->frac -= 1.0;
            c->in_read++;
            if (c->in_read >= c->in_frames) {
                c->in_read = c->in_frames;
                break;
            }
        }
    }
}

/* --------------------------------------------------------- worker */

static void * audio_worker(void * arg)
{
    pymo_audio_t * as = (pymo_audio_t *) arg;
    int32_t mix[EMU_BLOCK_FRAMES * 2];
    int16_t out[EMU_BLOCK_FRAMES * 2];
    for (;;) {
        bool active = false;
        bool quit;
        pthread_mutex_lock(&as->mu);
        quit = as->quit;
        if (!quit && as->enabled) {
            for (int i = 0; i < CPYMO_AUDIO_MAX_CHANNELS; i++) {
                if (as->ch[i].active) {
                    active = true;
                    break;
                }
            }
            if (active) {
                memset(mix, 0, sizeof(mix));
                for (int i = 0; i < CPYMO_AUDIO_MAX_CHANNELS; i++)
                    channel_mix_locked(&as->ch[i], mix, EMU_BLOCK_FRAMES);
                for (int i = 0; i < EMU_BLOCK_FRAMES * 2; i++)
                    out[i] = (int16_t) clamp_i16(mix[i]);
            }
        }
        pthread_mutex_unlock(&as->mu);
        if (quit) break;
        if (!active) {
            usleep(10000);
            continue;
        }
        if (shelf_audioc_stream_write(as->out_fd, out, EMU_BLOCK_FRAMES, 2) != 0) {
            emu_log("[pymo] audio stream closed");
            pthread_mutex_lock(&as->mu);
            as->enabled = false;
            pthread_mutex_unlock(&as->mu);
            break;
        }
    }
    return NULL;
}

/* ------------------------------------------------------- CPyMO API */

static char * dup_str(cpymo_str s)
{
    char * p = (char *) malloc(s.len + 1);
    if (!p) return NULL;
    memcpy(p, s.begin, s.len);
    p[s.len] = '\0';
    return p;
}

void cpymo_audio_init(cpymo_audio_system * s)
{
    if (!s) return;
    pymo_audio_t * as = (pymo_audio_t *) calloc(1, sizeof(*as));
    if (!as) {
        *s = NULL;
        return;
    }
    pthread_mutex_init(&as->mu, NULL);
    as->out_fd = -1;
    for (int i = 0; i < CPYMO_AUDIO_MAX_CHANNELS; i++) {
        as->ch[i].volume = 1.0f;
        as->ch[i].in_cap = 0;
    }
    *s = as;

    if (getenv("SHELF_EMU_NULL_AUDIO")) {
        emu_log("[pymo] audio disabled by SHELF_EMU_NULL_AUDIO");
        return;
    }
    int fd = shelf_audioc_stream_open(EMU_OUT_RATE, EMU_OUT_CHANNELS, "s16le", "pymo", 2);
    if (fd < 0) {
        emu_log("[pymo] shelf-audiod unavailable, audio disabled");
        return;
    }
    as->out_fd = fd;
    as->enabled = true;
    if (pthread_create(&as->thread, NULL, audio_worker, as) == 0)
        as->thread_started = true;
    else {
        emu_log("[pymo] audio thread create failed");
        close(fd);
        as->out_fd = -1;
        as->enabled = false;
    }
}

void cpymo_audio_free(cpymo_audio_system * s)
{
    if (!s) return;
    pymo_audio_t * as = get_sys_mut(s);
    if (!as) return;
    pthread_mutex_lock(&as->mu);
    as->quit = true;
    pthread_mutex_unlock(&as->mu);
    if (as->thread_started) {
        pthread_join(as->thread, NULL);
        as->thread_started = false;
    }
    pthread_mutex_lock(&as->mu);
    for (int i = 0; i < CPYMO_AUDIO_MAX_CHANNELS; i++)
        channel_close_locked(&as->ch[i]);
    if (as->out_fd >= 0) close(as->out_fd);
    as->out_fd = -1;
    as->enabled = false;
    free(as->bgm_name);
    free(as->se_name);
    pthread_mutex_unlock(&as->mu);
    pthread_mutex_destroy(&as->mu);
    free(as);
    *s = NULL;
}

float cpymo_audio_get_channel_volume(size_t cid, const cpymo_audio_system * s)
{
    if (cid >= CPYMO_AUDIO_MAX_CHANNELS) return 0.0f;
    pymo_audio_t * as = get_sys(s);
    if (!as) return 0.0f;
    pthread_mutex_lock(&as->mu);
    float v = as->volumes[cid];
    pthread_mutex_unlock(&as->mu);
    return v;
}

void cpymo_audio_set_channel_volume(size_t cid, cpymo_audio_system * s, float vol)
{
    if (cid >= CPYMO_AUDIO_MAX_CHANNELS) return;
    pymo_audio_t * as = get_sys_mut(s);
    if (!as) return;
    if (vol < 0.0f) vol = 0.0f;
    if (vol > 2.0f) vol = 2.0f;
    pthread_mutex_lock(&as->mu);
    as->volumes[cid] = vol;
    as->ch[cid].volume = vol;
    pthread_mutex_unlock(&as->mu);
}

bool cpymo_audio_enabled(cpymo_engine * e)
{
    if (!e) return false;
    pymo_audio_t * as = (pymo_audio_t *) e->audio;
    if (!as) return false;
    pthread_mutex_lock(&as->mu);
    bool en = as->enabled;
    pthread_mutex_unlock(&as->mu);
    return en;
}

bool cpymo_audio_wait_se(struct cpymo_engine * e, float d)
{
    (void) d;
    if (!e) return true;
    pymo_audio_t * as = (pymo_audio_t *) e->audio;
    if (!as) return true;
    pthread_mutex_lock(&as->mu);
    bool active = as->ch[CPYMO_AUDIO_CHANNEL_SE].active;
    bool loop = as->ch[CPYMO_AUDIO_CHANNEL_SE].loop;
    pthread_mutex_unlock(&as->mu);
    if (loop) return true;
    if (cpymo_input_foward_key_just_pressed(e)) return true;
    return !active;
}

static error_t audio_play(
    cpymo_engine * e, cpymo_str filename,
    error_t (*get_path)(char **, cpymo_str, const cpymo_assetloader *),
    const cpymo_package * package,
    int channel, bool loop)
{
    pymo_audio_t * as = (pymo_audio_t *) e->audio;
    if (!as) return CPYMO_ERR_OUT_OF_MEM;

    char * path = NULL;
    emu_src_t tmp_src;
    bool have_src = false;
    if (package) {
        cpymo_package_stream_reader r;
        error_t err = cpymo_package_stream_reader_find_create(&r, package, filename);
        if (err != CPYMO_ERR_SUCC) {
            emu_log("[pymo] audio not found in package");
            return err;
        }
        pthread_mutex_lock(&as->mu);
        channel_close_locked(&as->ch[channel]);
        have_src = src_open_pkg(&as->ch[channel].src, &r);
        pthread_mutex_unlock(&as->mu);
        if (!have_src) return CPYMO_ERR_CAN_NOT_OPEN_FILE;
    } else {
        error_t err = get_path(&path, filename, &e->assetloader);
        if (err != CPYMO_ERR_SUCC) return err;
        pthread_mutex_lock(&as->mu);
        channel_close_locked(&as->ch[channel]);
        pthread_mutex_unlock(&as->mu);
        if (!src_open_file(&tmp_src, path)) {
            emu_log("[pymo] audio open failed: %s", path);
            free(path);
            return CPYMO_ERR_CAN_NOT_OPEN_FILE;
        }
        pthread_mutex_lock(&as->mu);
        as->ch[channel].src = tmp_src;
        pthread_mutex_unlock(&as->mu);
    }

    pthread_mutex_lock(&as->mu);
    emu_channel_t * c = &as->ch[channel];
    bool ok = true;
    if (as->enabled) {
        c->dec_kind = detect_audio_kind(&c->src);
        if (c->dec_kind == DEC_NONE) {
            emu_log("[pymo] unsupported audio format: %s", path ? path : "(package)");
            channel_close_locked(c);
            ok = false;
        } else {
            c->in_cap = EMU_IN_CAP;
            c->in = (int16_t *) malloc(c->in_cap * 2 * sizeof(int16_t));
            if (!c->in) {
                channel_close_locked(c);
                ok = false;
            } else {
                c->loop = loop;
                c->frac = 0.0;
                c->in_frames = 0;
                c->in_read = 0;
                if (!channel_init_decoder(c)) {
                    channel_close_locked(c);
                    ok = false;
                } else {
                    channel_fill_input(c);
                    c->active = true;
                }
            }
        }
    } else {
        channel_close_locked(c);
    }
    if (ok && channel == CPYMO_AUDIO_CHANNEL_BGM) {
        free(as->bgm_name);
        as->bgm_name = NULL;
        if (loop) as->bgm_name = dup_str(filename);
    } else if (ok && channel == CPYMO_AUDIO_CHANNEL_SE) {
        free(as->se_name);
        as->se_name = NULL;
        if (loop) as->se_name = dup_str(filename);
    }
    pthread_mutex_unlock(&as->mu);
    free(path);
    return ok ? CPYMO_ERR_SUCC : CPYMO_ERR_SUCC;
}

error_t cpymo_audio_bgm_play(cpymo_engine * e, cpymo_str bgmname, bool loop)
{
    return audio_play(e, bgmname, &cpymo_assetloader_get_bgm_path, NULL,
                      CPYMO_AUDIO_CHANNEL_BGM, loop);
}

void cpymo_audio_bgm_stop(cpymo_engine * e)
{
    pymo_audio_t * as = e ? (pymo_audio_t *) e->audio : NULL;
    if (!as) return;
    pthread_mutex_lock(&as->mu);
    channel_close_locked(&as->ch[CPYMO_AUDIO_CHANNEL_BGM]);
    free(as->bgm_name);
    as->bgm_name = NULL;
    pthread_mutex_unlock(&as->mu);
}

error_t cpymo_audio_se_play(cpymo_engine * e, cpymo_str sename, bool loop)
{
    return audio_play(e, sename, &cpymo_assetloader_get_se_path,
                      e->assetloader.use_pkg_se ? &e->assetloader.pkg_se : NULL,
                      CPYMO_AUDIO_CHANNEL_SE, loop);
}

void cpymo_audio_se_stop(cpymo_engine * e)
{
    pymo_audio_t * as = e ? (pymo_audio_t *) e->audio : NULL;
    if (!as) return;
    pthread_mutex_lock(&as->mu);
    channel_close_locked(&as->ch[CPYMO_AUDIO_CHANNEL_SE]);
    free(as->se_name);
    as->se_name = NULL;
    pthread_mutex_unlock(&as->mu);
}

error_t cpymo_audio_vo_play(cpymo_engine * e, cpymo_str voname)
{
    return audio_play(e, voname, &cpymo_assetloader_get_vo_path,
                      e->assetloader.use_pkg_voice ? &e->assetloader.pkg_voice : NULL,
                      CPYMO_AUDIO_CHANNEL_VO, false);
}

void cpymo_audio_vo_stop(cpymo_engine * e)
{
    pymo_audio_t * as = e ? (pymo_audio_t *) e->audio : NULL;
    if (!as) return;
    pthread_mutex_lock(&as->mu);
    channel_close_locked(&as->ch[CPYMO_AUDIO_CHANNEL_VO]);
    pthread_mutex_unlock(&as->mu);
}

void cpymo_audio_play_video(cpymo_engine * e, const char * path)
{
    (void) e;
    (void) path;
}

const char * cpymo_audio_get_bgm_name(cpymo_engine * e)
{
    pymo_audio_t * as = e ? (pymo_audio_t *) e->audio : NULL;
    return as ? as->bgm_name : NULL;
}

const char * cpymo_audio_get_se_name(cpymo_engine * e)
{
    pymo_audio_t * as = e ? (pymo_audio_t *) e->audio : NULL;
    return as ? as->se_name : NULL;
}

void cpymo_audio_copy_mixed_samples(void * dst, size_t len, cpymo_audio_system * s)
{
    (void) s;
    if (dst) memset(dst, 0, len);
}

bool cpymo_audio_channel_get_samples(void ** samples, size_t * len, size_t cid,
                                     cpymo_audio_system * s)
{
    (void) samples; (void) cid; (void) s;
    if (len) *len = 0;
    return false;
}
