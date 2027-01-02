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
#include "shelf_crash.h"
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
#include "alac_decoder.h"
#include "mp4_demux.h"
#ifdef SHELF_TARGET_AUDIO_DECODERS
#include "aac_decoder.h"
#include "opus_decoder.h"
#endif

#define PERIOD_SIZE 1024
#define PLAYED_MARKER "/tmp/shelf-music-played"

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
    int major_scan;
    int scan_done;
    int scan_total;
    uint32_t db_rev;
    bool scan_busy;
    bool rescan_queued;
    bool rescan_force_deep;
    int mode;
    int rgain;
    float rgain_preamp;
    float rgain_untagged;
    bool rgain_clip;
    uint32_t rgain_rev;
    int seek_req;
    uint64_t seek_ms;
    int * shuffle_order;
    int shuffle_pos;
    int shuffle_len;
    int * queue;
    int queue_count;
    int qpos;
    int * qshuffle_order;
    int qshuffle_pos;
    int qshuffle_len;
    bool played_this_boot;
    uint64_t position_ms;
    uint64_t duration_ms;
    int resume_pending;
    uint64_t resume_ms;
    char saved_path[SHELF_PATH_LEN];
    uint64_t saved_start_ms;
    uint64_t saved_pos_ms;
    char title[256];
    char error[256];
    bool stream_mode;
    char stream_path[SHELF_PATH_LEN];
    char stream_done[SHELF_PATH_LEN];
    uint64_t stream_expected_bytes;
    shelf_track_t * tracks;
    int capacity;
} daemon_t;

typedef struct {
    int fd;
    char done_path[SHELF_PATH_LEN];
    uint64_t pos;
    uint64_t expected_size;
    daemon_t * d;
    int gen;
} prog_stream_t;

typedef struct {
    char path[SHELF_PATH_LEN];
    unsigned int count;
} play_count_entry_t;

static play_count_entry_t * g_play_counts;
static int g_play_count_used, g_play_count_cap;
static bool g_play_counts_loaded;

typedef struct {
    int type; /* 1 wav, 2 flac, 3 mp3, 4 aac, 5 m4a, 6 opus, 7 vorbis, 8 aiff, 9 alac */
    prog_stream_t * prog;
    drwav wav;
    drflac * flac;
    drmp3 mp3;
    vorbis_decoder_wrap_t * vorbis;
    FILE * aiff_fp;
    shelf_aiff_info_t aiff;
    uint8_t * aiff_buf;
    alac_decoder_t * alac;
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
        fprintf(f, "%s\t%s\t%s\t%s\t%llu\t%s\t%d\t%s\t%d\t%u\t%d\n",
                path, title, artist, album,
                (unsigned long long) t->tags.duration_ms, t->format, t->tags.track,
                album_artist, t->tags.disc, t->tags.sample_rate, t->tags.year);
    }
    fclose(f);
    rename(SHELFD_LIST ".tmp", SHELFD_LIST);
}

static void write_queue_file(const char * path, const int * queue, int count)
{
    char tmp[SHELF_PATH_LEN + 8];
    snprintf(tmp, sizeof(tmp), "%s.tmp", path);
    FILE * f = fopen(tmp, "w");
    if (!f) return;
    for (int i = 0; i < count && queue; i++)
        fprintf(f, "%d\n", queue[i]);
    fclose(f);
    rename(tmp, path);
}

static void write_queue(daemon_t * d)
{
    int count, qpos;
    int * queue;
    pthread_mutex_lock(&d->lock);
    count = d->queue_count;
    qpos = d->qpos;
    queue = d->queue;
    pthread_mutex_unlock(&d->lock);
    (void) qpos;
    write_queue_file(SHELFD_QUEUE, queue, count);
    if (count > 0) {
        char path[SHELF_PATH_LEN];
        shelf_path(path, sizeof(path), "/data/last_queue");
        write_queue_file(path, queue, count);
    }
}

static void service_boot_id(char * out, size_t size)
{
    if (!out || size < 2) return;
    out[0] = '\0';
    FILE * f = fopen("/proc/sys/kernel/random/boot_id", "r");
    if (!f) return;
    if (fgets(out, (int) size, f)) {
        out[strcspn(out, "\r\n")] = '\0';
    }
    fclose(f);
}

static bool played_marker_valid(void)
{
    char boot[64], saved[64];
    service_boot_id(boot, sizeof(boot));
    if (!boot[0]) return access(PLAYED_MARKER, F_OK) == 0;
    FILE * f = fopen(PLAYED_MARKER, "r");
    if (!f) return false;
    if (!fgets(saved, sizeof(saved), f)) {
        fclose(f);
        return false;
    }
    fclose(f);
    saved[strcspn(saved, "\r\n")] = '\0';
    return strcmp(boot, saved) == 0;
}

static void played_marker_write(void)
{
    char boot[64];
    service_boot_id(boot, sizeof(boot));
    if (!boot[0]) return;
    FILE * f = fopen(PLAYED_MARKER, "w");
    if (!f) return;
    fprintf(f, "%s\n", boot);
    fclose(f);
}

static void write_state(daemon_t * d)
{
    int state, track, total, scanning, major_scan, scan_done, scan_total;
    uint32_t db_rev;
    int mode, rgain, queue, qpos, played;
    float rgain_preamp, rgain_untagged;
    bool rgain_clip;
    bool mark_played = false;
    uint64_t pos, duration;
    char title[256], error[256];
    char path[SHELF_PATH_LEN], artist[SHELF_ARTIST_LEN], album[SHELF_ALBUM_LEN];
    int track_no = 0;
    char * title_copy = title;
    char * error_copy = error;

    pthread_mutex_lock(&d->lock);
    state = d->state;
    track = d->track;
    total = d->total;
    scanning = d->scanning;
    major_scan = d->major_scan;
    scan_done = d->scan_done;
    scan_total = d->scan_total;
    db_rev = d->db_rev;
    pos = d->position_ms;
    duration = d->duration_ms;
    mode = d->mode;
    rgain = d->rgain;
    rgain_preamp = d->rgain_preamp;
    rgain_untagged = d->rgain_untagged;
    rgain_clip = d->rgain_clip;
    queue = d->queue_count;
    qpos = d->qpos;
    if (state == SHELF_AUDIO_PLAYING && !d->played_this_boot) {
        d->played_this_boot = true;
        mark_played = true;
    }
    played = d->played_this_boot ? 1 : 0;
    snprintf(title_copy, sizeof(title), "%s", d->title);
    snprintf(error_copy, sizeof(error), "%s", d->error);
    path[0] = '\0';
    artist[0] = '\0';
    album[0] = '\0';
    if (d->tracks && track >= 0 && track < total) {
        shelf_track_t * tr = &d->tracks[track];
        snprintf(path, sizeof(path), "%s", tr->path);
        snprintf(artist, sizeof(artist), "%s", tr->tags.artist);
        snprintf(album, sizeof(album), "%s", tr->tags.album);
        track_no = tr->tags.track;
    }
    pthread_mutex_unlock(&d->lock);
    if (mark_played) played_marker_write();

    single_line(title);
    single_line(error);
    single_line(path);
    single_line(artist);
    single_line(album);
    const char * st = state == SHELF_AUDIO_PLAYING ? "playing" :
                      state == SHELF_AUDIO_PAUSED ? "paused" : "stopped";

    FILE * f = fopen(SHELFD_STATE ".tmp", "w");
    if (!f) return;
    fprintf(f, "state=%s\n", st);
    fprintf(f, "track=%d\n", track);
    fprintf(f, "total=%d\n", total);
    fprintf(f, "scanning=%d\n", scanning);
    fprintf(f, "major_scan=%d\n", major_scan);
    fprintf(f, "scan_done=%d\n", scan_done);
    fprintf(f, "scan_total=%d\n", scan_total);
    fprintf(f, "db_rev=%u\n", db_rev);
    fprintf(f, "position_ms=%llu\n", (unsigned long long) pos);
    fprintf(f, "duration_ms=%llu\n", (unsigned long long) duration);
    fprintf(f, "title=%s\n", title);
    fprintf(f, "path=%s\n", path);
    fprintf(f, "artist=%s\n", artist);
    fprintf(f, "album=%s\n", album);
    fprintf(f, "track_no=%d\n", track_no);
    fprintf(f, "error=%s\n", error);
    fprintf(f, "mode=%s\n", mode_name(mode));
    fprintf(f, "rgain=%s\n", rgain_name(rgain));
    fprintf(f, "rgain_preamp=%.1f\n", (double) rgain_preamp);
    fprintf(f, "rgain_untagged=%.1f\n", (double) rgain_untagged);
    fprintf(f, "rgain_clip=%d\n", rgain_clip ? 1 : 0);
    fprintf(f, "queue=%d\n", queue);
    fprintf(f, "qpos=%d\n", qpos);
    fprintf(f, "played=%d\n", played);
    fclose(f);
    rename(SHELFD_STATE ".tmp", SHELFD_STATE);
}

/* ------------------------------------------------------------- settings */

static void save_config(daemon_t * d)
{
    int mode, rgain;
    float rgain_preamp, rgain_untagged;
    bool rgain_clip;
    bool have_track = false;
    uint64_t last_start = 0, last_pos = 0;
    char last_path[SHELF_PATH_LEN];
    last_path[0] = '\0';

    pthread_mutex_lock(&d->lock);
    mode = d->mode;
    rgain = d->rgain;
    rgain_preamp = d->rgain_preamp;
    rgain_untagged = d->rgain_untagged;
    rgain_clip = d->rgain_clip;
    if (d->tracks && d->track >= 0 && d->track < d->total) {
        have_track = true;
        snprintf(last_path, sizeof(last_path), "%s", d->tracks[d->track].path);
        last_start = d->tracks[d->track].start_ms;
        if (!d->stream_mode && d->state != SHELF_AUDIO_STOPPED) last_pos = d->position_ms;
    }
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
    fprintf(f, "rgain_preamp=%.1f\n", (double) rgain_preamp);
    fprintf(f, "rgain_untagged=%.1f\n", (double) rgain_untagged);
    fprintf(f, "rgain_clip=%d\n", rgain_clip ? 1 : 0);
    if (have_track) {
        fprintf(f, "last_path=%s\n", last_path);
        fprintf(f, "last_start_ms=%llu\n", (unsigned long long) last_start);
        fprintf(f, "last_pos_ms=%llu\n", (unsigned long long) last_pos);
    }
    fclose(f);
    rename(tmp, path);
}

static void load_config(daemon_t * d)
{
    char path[SHELF_PATH_LEN];
    shelf_path(path, sizeof(path), "/music.cfg");
    FILE * f = fopen(path, "r");
    if (!f) return;
    char line[SHELF_PATH_LEN + 128];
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
        } else if (strcmp(key, "rgain_preamp") == 0) {
            float v = strtof(val, NULL);
            if (v >= -12.0f && v <= 12.0f) d->rgain_preamp = v;
        } else if (strcmp(key, "rgain_untagged") == 0) {
            float v = strtof(val, NULL);
            if (v >= -12.0f && v <= 6.0f) d->rgain_untagged = v;
        } else if (strcmp(key, "rgain_clip") == 0) {
            d->rgain_clip = atoi(val) != 0;
        } else if (strcmp(key, "last_path") == 0) {
            snprintf(d->saved_path, sizeof(d->saved_path), "%s", val);
        } else if (strcmp(key, "last_start_ms") == 0) {
            d->saved_start_ms = strtoull(val, NULL, 10);
        } else if (strcmp(key, "last_pos_ms") == 0) {
            d->saved_pos_ms = strtoull(val, NULL, 10);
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
    d->shuffle_len = 0;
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
    d->shuffle_len = n;
    for (int i = 0; i < n; i++)
        if (ord[i] == d->track) { d->shuffle_pos = i; break; }
    return true;
}

/* Caller holds d->lock. */
static void shuffle_sync(daemon_t * d)
{
    if (!d->shuffle_order || d->shuffle_len != d->total || d->total <= 0) return;
    if (d->shuffle_pos >= 0 && d->shuffle_pos < d->total &&
        d->shuffle_order[d->shuffle_pos] == d->track)
        return;
    for (int i = 0; i < d->total; i++)
        if (d->shuffle_order[i] == d->track) { d->shuffle_pos = i; return; }
}

/* Caller holds d->lock. */
static void qshuffle_drop(daemon_t * d)
{
    free(d->qshuffle_order);
    d->qshuffle_order = NULL;
    d->qshuffle_pos = 0;
    d->qshuffle_len = 0;
}

/* Caller holds d->lock. */
static bool qshuffle_build(daemon_t * d, int avoid_first_pos)
{
    qshuffle_drop(d);
    int n = d->queue_count;
    if (n <= 0 || !d->queue) return false;
    int * ord = (int *) malloc((size_t) n * sizeof(int));
    if (!ord) return false;
    for (int i = 0; i < n; i++) ord[i] = i;
    for (int i = n - 1; i > 0; i--) {
        int j = rand() % (i + 1);
        int t = ord[i];
        ord[i] = ord[j];
        ord[j] = t;
    }
    if (avoid_first_pos >= 0 && n > 1 && ord[0] == avoid_first_pos) {
        int swap_i = 1 + (rand() % (n - 1));
        int t = ord[0];
        ord[0] = ord[swap_i];
        ord[swap_i] = t;
    }
    d->qshuffle_order = ord;
    d->qshuffle_len = n;
    d->qshuffle_pos = 0;
    if (avoid_first_pos < 0) {
        int qp = d->qpos;
        if (qp >= 0 && qp < n) {
            for (int i = 0; i < n; i++)
                if (ord[i] == qp) { d->qshuffle_pos = i; break; }
        }
    }
    return true;
}

/* Caller holds d->lock. */
static void qshuffle_sync(daemon_t * d)
{
    if (!d->qshuffle_order || d->qshuffle_len != d->queue_count || d->queue_count <= 0)
        return;
    if (d->qshuffle_pos >= 0 && d->qshuffle_pos < d->queue_count &&
        d->qshuffle_order[d->qshuffle_pos] == d->qpos)
        return;
    for (int i = 0; i < d->queue_count; i++)
        if (d->qshuffle_order[i] == d->qpos) { d->qshuffle_pos = i; return; }
}

/* Caller holds d->lock. Keep d->qpos aligned with track index if queue contains it. */
static int queue_align_pos(daemon_t * d, int index)
{
    if (!d->queue || d->queue_count <= 0) return -1;
    if (d->qpos >= 0 && d->qpos < d->queue_count && d->queue[d->qpos] == index)
        return d->qpos;
    for (int i = 0; i < d->queue_count; i++) {
        if (d->queue[i] == index) {
            d->qpos = i;
            return i;
        }
    }
    if (d->qpos < 0 || d->qpos >= d->queue_count) d->qpos = 0;
    return d->qpos;
}

/* Next track after `index` finished naturally; -1 ends playback.
 * Caller holds d->lock. */
static int natural_next(daemon_t * d, int index)
{
    if (d->queue_count > 0 && d->queue) {
        int pos = queue_align_pos(d, index);
        if (d->mode == MODE_REPEAT_ONE) return index;
        if (d->mode == MODE_SHUFFLE) {
            if ((!d->qshuffle_order || d->qshuffle_len != d->queue_count) &&
                !qshuffle_build(d, -1))
                return d->queue[(pos + 1) % d->queue_count];
            qshuffle_sync(d);
            int next_sp = d->qshuffle_pos + 1;
            if (next_sp >= d->queue_count) {
                if (!qshuffle_build(d, pos))
                    return d->queue[(pos + 1) % d->queue_count];
                next_sp = 0;
            }
            d->qshuffle_pos = next_sp;
            d->qpos = d->qshuffle_order[next_sp];
            return d->queue[d->qpos];
        }
        int np = pos + 1;
        if (np >= d->queue_count) {
            if (d->mode == MODE_SEQUENTIAL) return -1;
            np = 0;
        }
        d->qpos = np;
        return d->queue[np];
    }
    if (d->total <= 0) return -1;
    if (d->mode == MODE_REPEAT_ONE) return index;
    if (d->mode == MODE_SHUFFLE) {
        if ((!d->shuffle_order || d->shuffle_len != d->total) && !shuffle_build(d))
            return (index + 1) % d->total;
        shuffle_sync(d);
        int next_sp = d->shuffle_pos + 1;
        if (next_sp >= d->total) {
            if (!shuffle_build(d))
                return (index + 1) % d->total;
            if (d->total > 1 && d->shuffle_order[0] == index) {
                int sw = 1 + (rand() % (d->total - 1));
                int t = d->shuffle_order[0];
                d->shuffle_order[0] = d->shuffle_order[sw];
                d->shuffle_order[sw] = t;
            }
            next_sp = 0;
        }
        d->shuffle_pos = next_sp;
        return d->shuffle_order[d->shuffle_pos];
    }
    if (index + 1 < d->total) return index + 1;
    if (d->mode == MODE_SEQUENTIAL) return -1;
    return 0;
}

/* Non-mutating peek of natural_next() so crossfade can check same-album gapless
 * boundaries before committing the queue advance. Caller holds d->lock. */
static int natural_next_peek(const daemon_t * d, int index)
{
    if (d->queue_count > 0 && d->queue) {
        int pos = d->qpos;
        if (pos < 0 || pos >= d->queue_count || d->queue[pos] != index) {
            pos = -1;
            for (int i = 0; i < d->queue_count; i++) {
                if (d->queue[i] == index) { pos = i; break; }
            }
            if (pos < 0) pos = 0;
        }
        if (d->mode == MODE_REPEAT_ONE) return index;
        if (d->mode == MODE_SHUFFLE) {
            if (!d->qshuffle_order || d->qshuffle_len != d->queue_count)
                return d->queue[(pos + 1) % d->queue_count];
            int sp = d->qshuffle_pos;
            if (sp < 0 || sp >= d->queue_count || d->qshuffle_order[sp] != pos) {
                for (int i = 0; i < d->queue_count; i++) {
                    if (d->qshuffle_order[i] == pos) { sp = i; break; }
                }
            }
            int next_sp = sp + 1;
            if (next_sp >= d->queue_count) return d->queue[(pos + 1) % d->queue_count];
            return d->queue[d->qshuffle_order[next_sp]];
        }
        int np = pos + 1;
        if (np >= d->queue_count) {
            if (d->mode == MODE_SEQUENTIAL) return -1;
            np = 0;
        }
        return d->queue[np];
    }
    if (d->total <= 0) return -1;
    if (d->mode == MODE_REPEAT_ONE) return index;
    if (d->mode == MODE_SHUFFLE) {
        if (!d->shuffle_order || d->shuffle_len != d->total)
            return (index + 1) % d->total;
        int sp = d->shuffle_pos;
        if (sp < 0 || sp >= d->total || d->shuffle_order[sp] != index) {
            for (int i = 0; i < d->total; i++) {
                if (d->shuffle_order[i] == index) { sp = i; break; }
            }
        }
        int next_sp = sp + 1;
        if (next_sp >= d->total) return (index + 1) % d->total;
        return d->shuffle_order[next_sp];
    }
    if (index + 1 < d->total) return index + 1;
    if (d->mode == MODE_SEQUENTIAL) return -1;
    return 0;
}

/* Manual next/prev step; repeat_one behaves like repeat_all here,
 * while shuffle respects the active shuffle permutation in both queue and library modes.
 * Caller holds d->lock. */
static int manual_step(daemon_t * d, int delta)
{
    if (d->queue_count > 0 && d->queue) {
        int pos = queue_align_pos(d, d->track);
        if (d->mode == MODE_SHUFFLE) {
            if ((!d->qshuffle_order || d->qshuffle_len != d->queue_count) &&
                !qshuffle_build(d, -1)) {
                int np = (pos + delta) % d->queue_count;
                if (np < 0) np += d->queue_count;
                d->qpos = np;
                return d->queue[np];
            }
            qshuffle_sync(d);
            int sp = (d->qshuffle_pos + delta) % d->queue_count;
            if (sp < 0) sp += d->queue_count;
            d->qshuffle_pos = sp;
            d->qpos = d->qshuffle_order[sp];
            return d->queue[d->qpos];
        }
        int np = (pos + delta) % d->queue_count;
        if (np < 0) np += d->queue_count;
        d->qpos = np;
        return d->queue[np];
    }
    if (d->total <= 0) return 0;
    if (d->mode == MODE_SHUFFLE) {
        if ((!d->shuffle_order || d->shuffle_len != d->total) && !shuffle_build(d))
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
    } else if (dec->type == 9 && dec->alac) alac_close(dec->alac);
#ifdef SHELF_TARGET_AUDIO_DECODERS
    else if ((dec->type == 4 || dec->type == 5) && dec->aac) aac_close(dec->aac);
    else if (dec->type == 6 && dec->opus) opus_close(dec->opus);
#endif
    free(dec->tmp);
    if (dec->prog) {
        if (dec->prog->fd >= 0) close(dec->prog->fd);
        free(dec->prog);
    }
    memset(dec, 0, sizeof(*dec));
}

static bool prog_aborted(const prog_stream_t * p)
{
    if (!p || !p->d) return false;
    pthread_mutex_lock(&p->d->lock);
    bool stop = p->d->quit || p->d->generation != p->gen ||
                p->d->state == SHELF_AUDIO_STOPPED;
    pthread_mutex_unlock(&p->d->lock);
    return stop;
}

static size_t prog_read_common(prog_stream_t * p, void * out, size_t want)
{
    if (!p || p->fd < 0 || !out || want == 0) return 0;
    uint8_t * dst = (uint8_t *) out;
    size_t got = 0;
    int stall_ms = 0;
    while (got < want) {
        if (prog_aborted(p)) break;
        ssize_t n = pread(p->fd, dst + got, want - got, (off_t) p->pos);
        if (n > 0) {
            got += (size_t) n;
            p->pos += (uint64_t) n;
            stall_ms = 0;
            continue;
        }
        if (n < 0) {
            if (errno == EINTR) continue;
            break;
        }
        /* n == 0: check if the downloader finished writing. */
        bool done = (p->done_path[0] == '\0' || access(p->done_path, F_OK) == 0);
        if (done) {
            /* One last read after seeing the done marker in case bytes were flushed
             * right before the marker was created. */
            ssize_t n2 = pread(p->fd, dst + got, want - got, (off_t) p->pos);
            if (n2 > 0) {
                got += (size_t) n2;
                p->pos += (uint64_t) n2;
                continue;
            }
            break;
        }
        if (stall_ms >= 20000) {
            shelf_log("stream: read stalled at offset %llu", (unsigned long long) p->pos);
            break;
        }
        usleep(25000);
        stall_ms += 25;
    }
    return got;
}

static bool prog_seek_common(prog_stream_t * p, int64_t offset, int whence)
{
    if (!p || p->fd < 0) return false;
    int64_t target = 0;
    if (whence == 0) { /* SET */
        target = offset;
    } else if (whence == 1) { /* CUR */
        target = (int64_t) p->pos + offset;
    } else if (whence == 2) { /* END */
        bool done = (p->done_path[0] == '\0' || access(p->done_path, F_OK) == 0);
        if (!done) return false;
        struct stat st;
        if (fstat(p->fd, &st) != 0) return false;
        target = (int64_t) st.st_size + offset;
    } else {
        return false;
    }
    if (target < 0) return false;
    p->pos = (uint64_t) target;
    return true;
}

static size_t prog_flac_read(void * ud, void * out, size_t n)
{
    return prog_read_common((prog_stream_t *) ud, out, n);
}
static drflac_bool32 prog_flac_seek(void * ud, int off, drflac_seek_origin origin)
{
    int w = origin == DRFLAC_SEEK_SET ? 0 : (origin == DRFLAC_SEEK_CUR ? 1 : 2);
    return prog_seek_common((prog_stream_t *) ud, (int64_t) off, w) ? DRFLAC_TRUE : DRFLAC_FALSE;
}
static drflac_bool32 prog_flac_tell(void * ud, drflac_int64 * cursor)
{
    prog_stream_t * p = (prog_stream_t *) ud;
    if (!p || !cursor) return DRFLAC_FALSE;
    *cursor = (drflac_int64) p->pos;
    return DRFLAC_TRUE;
}

static size_t prog_mp3_read(void * ud, void * out, size_t n)
{
    return prog_read_common((prog_stream_t *) ud, out, n);
}
static drmp3_bool32 prog_mp3_seek(void * ud, int off, drmp3_seek_origin origin)
{
    int w = origin == DRMP3_SEEK_SET ? 0 : (origin == DRMP3_SEEK_CUR ? 1 : 2);
    return prog_seek_common((prog_stream_t *) ud, (int64_t) off, w) ? DRMP3_TRUE : DRMP3_FALSE;
}
static drmp3_bool32 prog_mp3_tell(void * ud, drmp3_int64 * cursor)
{
    prog_stream_t * p = (prog_stream_t *) ud;
    if (!p || !cursor) return DRMP3_FALSE;
    *cursor = (drmp3_int64) p->pos;
    return DRMP3_TRUE;
}

static size_t prog_wav_read(void * ud, void * out, size_t n)
{
    return prog_read_common((prog_stream_t *) ud, out, n);
}
static drwav_bool32 prog_wav_seek(void * ud, int off, drwav_seek_origin origin)
{
    int w = origin == DRWAV_SEEK_SET ? 0 : (origin == DRWAV_SEEK_CUR ? 1 : 2);
    return prog_seek_common((prog_stream_t *) ud, (int64_t) off, w) ? DRWAV_TRUE : DRWAV_FALSE;
}
static drwav_bool32 prog_wav_tell(void * ud, drwav_int64 * cursor)
{
    prog_stream_t * p = (prog_stream_t *) ud;
    if (!p || !cursor) return DRWAV_FALSE;
    *cursor = (drwav_int64) p->pos;
    return DRWAV_TRUE;
}

static void sniff_audio_ext(const char * path, char out[8])
{
    out[0] = '\0';
    int fd = open(path, O_RDONLY);
    if (fd >= 0) {
        uint8_t h[64];
        ssize_t n = read(fd, h, sizeof(h));
        close(fd);
        if (n >= 4) {
            if (memcmp(h, "fLaC", 4) == 0) { snprintf(out, 8, ".flac"); return; }
            if (memcmp(h, "RIFF", 4) == 0 && n >= 12 && memcmp(h + 8, "WAVE", 4) == 0) { snprintf(out, 8, ".wav"); return; }
            if (memcmp(h, "FORM", 4) == 0) { snprintf(out, 8, ".aiff"); return; }
            if (memcmp(h, "ID3", 3) == 0) { snprintf(out, 8, ".mp3"); return; }
            if (memcmp(h, "OggS", 4) == 0) {
                for (ssize_t i = 20; i + 8 <= n; i++) {
                    if (memcmp(h + i, "OpusHead", 8) == 0) {
                        snprintf(out, 8, ".opus");
                        return;
                    }
                }
                snprintf(out, 8, ".ogg");
                return;
            }
            if (n >= 8 && memcmp(h + 4, "ftyp", 4) == 0) { snprintf(out, 8, ".m4a"); return; }
            if (h[0] == 0xFF && (h[1] & 0xF6) == 0xF0) { snprintf(out, 8, ".aac"); return; }
            if (h[0] == 0xFF && (h[1] & 0xE0) == 0xE0) { snprintf(out, 8, ".mp3"); return; }
        }
    }
    const char * dot = path ? strrchr(path, '.') : NULL;
    if (dot && strlen(dot) < 8) snprintf(out, 8, "%s", dot);
}

static bool decoder_open_ext(decoder_t * dec, const char * path, const char * dot);

static bool decoder_open_stream(decoder_t * dec, const char * path, const char * done_path,
                                uint64_t expected_size, daemon_t * d, int gen)
{
    memset(dec, 0, sizeof(*dec));
    char ext[8] = "";
    sniff_audio_ext(path, ext);
    bool is_prog = (strcasecmp(ext, ".flac") == 0 ||
                    strcasecmp(ext, ".mp3") == 0 ||
                    strcasecmp(ext, ".wav") == 0);
    if (!is_prog) {
        /* Container formats like M4A/Opus/OGG/AIFF need EOF tables: wait
         * cleanly until done_path appears (aborting immediately on stop). */
        int waited_ms = 0;
        while (done_path && done_path[0] && access(done_path, F_OK) != 0) {
            pthread_mutex_lock(&d->lock);
            bool stop = d->quit || d->generation != gen || d->state == SHELF_AUDIO_STOPPED;
            pthread_mutex_unlock(&d->lock);
            if (stop) return false;
            if (waited_ms >= 180000) return false;
            usleep(50000);
            waited_ms += 50;
        }
        /* Ensure path has matching extension if needed, or rename/open directly. */
        return decoder_open_ext(dec, path, ext[0] ? ext : strrchr(path, '.'));
    }

    int fd = open(path, O_RDONLY | O_CLOEXEC);
    if (fd < 0) {
        shelf_log("stream: cannot open %s: %s", path, strerror(errno));
        return false;
    }
    prog_stream_t * p = (prog_stream_t *) calloc(1, sizeof(*p));
    if (!p) { close(fd); return false; }
    p->fd = fd;
    if (done_path) snprintf(p->done_path, sizeof(p->done_path), "%s", done_path);
    p->expected_size = expected_size;
    p->d = d;
    p->gen = gen;
    dec->prog = p;

    if (strcasecmp(ext, ".flac") == 0) {
        dec->flac = drflac_open(prog_flac_read, prog_flac_seek, prog_flac_tell, p, NULL);
        if (!dec->flac) {
            shelf_log("stream: cannot open progressive FLAC %s", path);
            decoder_close(dec);
            return false;
        }
        dec->type = 2;
        dec->channels = dec->flac->channels;
        dec->rate = dec->flac->sampleRate;
        dec->total_frames = dec->flac->totalPCMFrameCount;
    } else if (strcasecmp(ext, ".mp3") == 0) {
        if (!drmp3_init(&dec->mp3, prog_mp3_read, prog_mp3_seek, prog_mp3_tell, NULL, p, NULL)) {
            shelf_log("stream: cannot open progressive MP3 %s", path);
            decoder_close(dec);
            return false;
        }
        dec->type = 3;
        dec->channels = dec->mp3.channels;
        dec->rate = dec->mp3.sampleRate;
        if (dec->mp3.totalPCMFrameCount != DRMP3_UINT64_MAX) {
            dec->total_frames = dec->mp3.totalPCMFrameCount;
        } else if (done_path && done_path[0] && access(done_path, F_OK) == 0) {
            dec->total_frames = drmp3_get_pcm_frame_count(&dec->mp3);
        } else if (expected_size > dec->mp3.streamStartOffset && dec->rate > 0) {
            /* Rough duration estimate until finished (assume ~256 kbps CBR). */
            uint64_t audio_bytes = expected_size - dec->mp3.streamStartOffset;
            dec->total_frames = (audio_bytes * (uint64_t) dec->rate) / 32000ull;
        }
    } else if (strcasecmp(ext, ".wav") == 0) {
        if (!drwav_init(&dec->wav, prog_wav_read, prog_wav_seek, prog_wav_tell, p, NULL)) {
            shelf_log("stream: cannot open progressive WAV %s", path);
            decoder_close(dec);
            return false;
        }
        dec->type = 1;
        dec->channels = dec->wav.channels;
        dec->rate = dec->wav.sampleRate;
        drwav_uint64 frames = 0;
        if (drwav_get_length_in_pcm_frames(&dec->wav, &frames) == DRWAV_SUCCESS)
            dec->total_frames = frames;
    }

    if (dec->channels == 0 || dec->rate == 0) {
        shelf_log("stream: %s has invalid channels/rate", path);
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

static bool decoder_open_ext(decoder_t * dec, const char * path, const char * dot)
{
    memset(dec, 0, sizeof(*dec));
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
    } else if (strcasecmp(dot, ".m4a") == 0) {
        char fourcc[5] = "";
        bool is_alac = mp4_demux_peek_codec(path, fourcc) && strcmp(fourcc, "alac") == 0;
        if (is_alac) {
            dec->alac = alac_open_file_mp4(path);
            if (!dec->alac) {
                shelf_log("decode: cannot open ALAC %s", path);
                return false;
            }
            dec->type = 9;
            dec->channels = alac_get_channels(dec->alac);
            dec->rate = alac_get_sample_rate(dec->alac);
            dec->total_frames = alac_get_total_pcm_frame_count(dec->alac);
#ifdef SHELF_TARGET_AUDIO_DECODERS
        } else if (strcmp(fourcc, "mp4a") == 0) {
            dec->aac = aac_open_file_mp4(path);
            if (!dec->aac) {
                shelf_log("decode: cannot open M4A AAC %s", path);
                return false;
            }
            dec->type = 5;
            dec->channels = aac_get_channels(dec->aac);
            dec->rate = aac_get_sample_rate(dec->aac);
            dec->total_frames = aac_get_total_pcm_frame_count(dec->aac);
#endif
        } else {
            shelf_log("decode: unsupported M4A codec %s in %s",
                      fourcc[0] ? fourcc : "?", path);
            return false;
        }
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
    } else if (strcasecmp(dot, ".aac") == 0 || strcasecmp(dot, ".opus") == 0) {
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

static bool decoder_open(decoder_t * dec, const char * path)
{
    return decoder_open_ext(dec, path, path ? strrchr(path, '.') : NULL);
}

static uint32_t decoder_read_stereo(decoder_t * dec, int16_t * out, uint32_t frames)
{
    if (!dec || !out || frames == 0) return 0;
    if (frames > PERIOD_SIZE) frames = PERIOD_SIZE;
    if (dec->type == 9)
        return alac_read_pcm_frames_stereo(dec->alac, out, frames);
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
    if (dec->type == 9)
        return alac_seek_to_pcm_frame(dec->alac, frame);
#ifdef SHELF_TARGET_AUDIO_DECODERS
    if (dec->type == 4 || dec->type == 5)
        return aac_seek_to_pcm_frame(dec->aac, frame);
    if (dec->type == 6)
        return opus_seek_to_pcm_frame(dec->opus, frame);
#endif
    return false;
}

/* -------------------------------------------------------------- replaygain */

/* Gain in dB chosen from the configured mode + preamp + peak clipping guard. */
static float track_gain_db(const daemon_t * d, const shelf_tags_t * tags)
{
    if (d->rgain == RGAIN_OFF) return 0.0f;
    float db = 0.0f;
    bool tagged = false;
    float peak = 0.0f;
    bool has_peak = false;
    if (d->rgain == RGAIN_TRACK) {
        if (tags->has_rg_track) {
            db = tags->rg_track_gain;
            tagged = true;
            if (tags->has_rg_track_peak) { peak = tags->rg_track_peak; has_peak = true; }
        } else if (tags->has_rg_album) {
            db = tags->rg_album_gain;
            tagged = true;
            if (tags->has_rg_album_peak) { peak = tags->rg_album_peak; has_peak = true; }
        }
    } else if (d->rgain == RGAIN_ALBUM) {
        if (tags->has_rg_album) {
            db = tags->rg_album_gain;
            tagged = true;
            if (tags->has_rg_album_peak) { peak = tags->rg_album_peak; has_peak = true; }
        } else if (tags->has_rg_track) {
            db = tags->rg_track_gain;
            tagged = true;
            if (tags->has_rg_track_peak) { peak = tags->rg_track_peak; has_peak = true; }
        }
    }
    db += tagged ? d->rgain_preamp : d->rgain_untagged;
    if (d->rgain_clip && has_peak && peak > 0.0f) {
        float lin = powf(10.0f, db / 20.0f);
        if (lin * peak > 1.0f) {
            db = 20.0f * log10f(1.0f / peak);
        }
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

static void apply_gain_ramp(int16_t * samples, uint32_t frames,
                            int32_t * cur_q16, int32_t target_q16)
{
    int32_t cur = *cur_q16;
    if (cur == 65536 && target_q16 == 65536) return;
    if (cur == target_q16 || frames == 0) {
        uint32_t n = frames * 2;
        for (uint32_t i = 0; i < n; i++) {
            int64_t v = ((int64_t) samples[i] * target_q16) >> 16;
            if (v > 32767) v = 32767;
            else if (v < -32768) v = -32768;
            samples[i] = (int16_t) v;
        }
        *cur_q16 = target_q16;
        return;
    }
    /* Smooth linear ramp across this period to prevent clicks when toggling mid-song. */
    int64_t delta = (int64_t) target_q16 - (int64_t) cur;
    for (uint32_t f = 0; f < frames; f++) {
        int32_t g = cur + (int32_t) ((delta * (int64_t) (f + 1)) / (int64_t) frames);
        int64_t l = ((int64_t) samples[f * 2] * g) >> 16;
        int64_t r = ((int64_t) samples[f * 2 + 1] * g) >> 16;
        if (l > 32767) l = 32767; else if (l < -32768) l = -32768;
        if (r > 32767) r = 32767; else if (r < -32768) r = -32768;
        samples[f * 2] = (int16_t) l;
        samples[f * 2 + 1] = (int16_t) r;
    }
    *cur_q16 = target_q16;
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

typedef struct {
    uint64_t start_frame;
    uint64_t limit_frames; /* frames from start when limited */
    bool limited;
    uint64_t duration_ms;
} segment_t;

static segment_t track_segment(const shelf_track_t * tr, uint32_t rate, uint64_t total_frames)
{
    segment_t s;
    memset(&s, 0, sizeof(s));
    if (!tr || rate == 0) return s;
    bool has_range = tr->cue || tr->start_ms != 0 || tr->end_ms != 0;
    if (!has_range) {
        s.duration_ms = total_frames ? total_frames * 1000ull / rate
                                     : tr->tags.duration_ms;
        return s;
    }
    uint64_t total = total_frames;
    uint64_t start = tr->start_ms * rate / 1000ull;
    if (total && start > total) start = total;
    s.start_frame = start;
    if (tr->end_ms > tr->start_ms) {
        uint64_t end = tr->end_ms * rate / 1000ull;
        if (total && end > total) end = total;
        s.limited = true;
        s.limit_frames = end > start ? end - start : 0;
    } else if (total) {
        s.limited = true;
        s.limit_frames = total > start ? total - start : 0;
    }
    if (s.limited)
        s.duration_ms = s.limit_frames * 1000ull / rate;
    else if (tr->end_ms > tr->start_ms)
        s.duration_ms = tr->end_ms - tr->start_ms;
    else if (total > start)
        s.duration_ms = (total - start) * 1000ull / rate;
    else
        s.duration_ms = tr->tags.duration_ms;
    return s;
}

static uint64_t segment_total_frames(const segment_t * seg, const decoder_t * dec)
{
    if (seg->limited) return seg->limit_frames;
    if (dec->total_frames > seg->start_frame)
        return dec->total_frames - seg->start_frame;
    return 0;
}

#define PAUSE_FADE_MS 240
#define EP_HALF_PI 1.57079632679f

typedef struct {
    bool enabled;
    int in_ms;
    int out_ms;
    int overlap_ms;
    bool on_auto;
    bool on_manual;
    bool on_pause;
    bool skip_album;
} fade_cfg_t;

static uint64_t music_mono_ms(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint64_t) ts.tv_sec * 1000ull + (uint64_t) ts.tv_nsec / 1000000ull;
}

static void fade_cfg_poll(fade_cfg_t * fc, uint64_t * last_ms, bool force)
{
    uint64_t now = music_mono_ms();
    if (!force && *last_ms && now - *last_ms < 250) return;
    *last_ms = now;
    shelf_audioc_state_t st;
    if (!shelf_audioc_read_state(&st)) {
        memset(fc, 0, sizeof(*fc));
        return;
    }
    fc->enabled = st.fade_enabled;
    fc->in_ms = st.fade_in_ms < 0 ? 0 : (st.fade_in_ms > 10000 ? 10000 : st.fade_in_ms);
    fc->out_ms = st.fade_out_ms < 0 ? 0 : (st.fade_out_ms > 10000 ? 10000 : st.fade_out_ms);
    fc->overlap_ms = st.fade_overlap_ms < 0 ? 0 : (st.fade_overlap_ms > 10000 ? 10000 : st.fade_overlap_ms);
    fc->on_auto = st.fade_on_auto;
    fc->on_manual = st.fade_on_manual;
    fc->on_pause = st.fade_on_pause;
    fc->skip_album = st.fade_skip_album;
}

static inline uint32_t ms_to_frames(uint32_t rate, int ms)
{
    if (rate == 0 || ms <= 0) return 0;
    uint64_t f = (uint64_t) rate * (uint64_t) ms / 1000ull;
    if (f > UINT32_MAX / 2) f = UINT32_MAX / 2;
    return f < 2 ? 2u : (uint32_t) f;
}

static inline float ep_fade_in(float t)
{
    if (t <= 0.0f) return 0.0f;
    if (t >= 1.0f) return 1.0f;
    return sinf(t * EP_HALF_PI);
}

static inline float ep_fade_out(float t)
{
    if (t <= 0.0f) return 1.0f;
    if (t >= 1.0f) return 0.0f;
    return cosf(t * EP_HALF_PI);
}

static inline int16_t clamp_s16(int32_t v)
{
    if (v > 32767) return 32767;
    if (v < -32768) return -32768;
    return (int16_t) v;
}

static void apply_fade_in_ep(int16_t * out, uint32_t frames,
                             uint32_t fade_total, uint32_t * fade_done)
{
    if (fade_total == 0 || *fade_done >= fade_total) return;
    float inv = 1.0f / (float) fade_total;
    for (uint32_t k = 0; k < frames && *fade_done < fade_total; k++) {
        float g = ep_fade_in((float) (*fade_done + 1) * inv);
        out[k * 2] = clamp_s16((int32_t) ((float) out[k * 2] * g));
        out[k * 2 + 1] = clamp_s16((int32_t) ((float) out[k * 2 + 1] * g));
        (*fade_done)++;
    }
}

static void apply_fade_out_ep(int16_t * out, uint32_t frames,
                              uint32_t fade_total, uint32_t * fade_done)
{
    if (fade_total == 0) return;
    float inv = 1.0f / (float) fade_total;
    for (uint32_t k = 0; k < frames; k++) {
        float g = (*fade_done >= fade_total) ? 0.0f : ep_fade_out((float) (*fade_done) * inv);
        out[k * 2] = clamp_s16((int32_t) ((float) out[k * 2] * g));
        out[k * 2 + 1] = clamp_s16((int32_t) ((float) out[k * 2 + 1] * g));
        if (*fade_done < fade_total) (*fade_done)++;
    }
}

static bool same_album_tracks(const daemon_t * d, int a, int b)
{
    if (a < 0 || b < 0 || a >= d->total || b >= d->total || a == b) return false;
    const char * aa = d->tracks[a].tags.album;
    const char * bb = d->tracks[b].tags.album;
    if (!aa[0] || !bb[0]) return false;
    return strcasecmp(aa, bb) == 0;
}

/* Outgoing crossfade tail mixer: holds the previous track's decoder during the
 * overlap window, linearly resampling if its sample rate differs from the
 * incoming track, and mixing with an equal-power cosine fade-out envelope. */
typedef struct {
    bool active;
    decoder_t dec;
    segment_t seg;
    uint64_t pos_frames;
    int32_t gain_q16;
    uint32_t src_rate;
    uint32_t dst_rate;
    uint32_t fade_total;
    uint32_t fade_done;
    int16_t * raw_buf;
    uint32_t raw_cap;
    uint32_t raw_avail;
    double raw_pos;
    int16_t prev_l, prev_r;
} fade_tail_t;

static void tail_close(fade_tail_t * t)
{
    if (!t) return;
    if (t->active) decoder_close(&t->dec);
    free(t->raw_buf);
    memset(t, 0, sizeof(*t));
}

static bool tail_start(fade_tail_t * t, decoder_t * src_dec, const segment_t * src_seg,
                       uint64_t pos_frames, int32_t gain_q16, uint32_t dst_rate,
                       uint32_t fade_total_dst, uint32_t fade_done_dst)
{
    tail_close(t);
    if (!src_dec || fade_total_dst == 0 || fade_done_dst >= fade_total_dst || dst_rate == 0) {
        if (src_dec) decoder_close(src_dec);
        return false;
    }
    t->raw_cap = PERIOD_SIZE * 2;
    t->raw_buf = (int16_t *) malloc((size_t) t->raw_cap * 2 * sizeof(int16_t));
    if (!t->raw_buf) {
        decoder_close(src_dec);
        return false;
    }
    t->active = true;
    t->dec = *src_dec;
    memset(src_dec, 0, sizeof(*src_dec));
    t->seg = *src_seg;
    t->pos_frames = pos_frames;
    t->gain_q16 = gain_q16;
    t->src_rate = t->dec.rate ? t->dec.rate : dst_rate;
    t->dst_rate = dst_rate;
    t->fade_total = fade_total_dst;
    t->fade_done = fade_done_dst;
    t->raw_avail = 0;
    t->raw_pos = 0.0;
    t->prev_l = 0;
    t->prev_r = 0;
    return true;
}

static uint32_t tail_read_src(fade_tail_t * t, int16_t * dst, uint32_t want)
{
    if (!t->active || want == 0) return 0;
    if (want > PERIOD_SIZE) want = PERIOD_SIZE;
    if (t->seg.limited) {
        uint64_t rem = t->seg.limit_frames > t->pos_frames ? t->seg.limit_frames - t->pos_frames : 0;
        if (rem < want) want = (uint32_t) rem;
        if (want == 0) return 0;
    }
    uint32_t got = decoder_read_stereo(&t->dec, dst, want);
    t->pos_frames += got;
    return got;
}

static void tail_mix_into(fade_tail_t * t, int16_t * out, uint32_t frames)
{
    if (!t || !t->active || frames == 0) return;
    float inv = 1.0f / (float) t->fade_total;
    float rg = (float) t->gain_q16 / 65536.0f;

    if (t->src_rate == t->dst_rate) {
        uint32_t want = frames;
        if (want > t->raw_cap) want = t->raw_cap;
        uint32_t got = tail_read_src(t, t->raw_buf, want);
        if (got == 0) {
            tail_close(t);
            return;
        }
        for (uint32_t k = 0; k < got; k++) {
            if (t->fade_done >= t->fade_total) {
                tail_close(t);
                return;
            }
            float g = ep_fade_out((float) t->fade_done * inv) * rg;
            int32_t l = (int32_t) out[k * 2] + (int32_t) ((float) t->raw_buf[k * 2] * g);
            int32_t r = (int32_t) out[k * 2 + 1] + (int32_t) ((float) t->raw_buf[k * 2 + 1] * g);
            out[k * 2] = clamp_s16(l);
            out[k * 2 + 1] = clamp_s16(r);
            t->fade_done++;
        }
        if (got < want || t->fade_done >= t->fade_total) tail_close(t);
        return;
    }

    /* Lightweight linear resampler when outgoing and incoming sample rates differ. */
    double step = (double) t->src_rate / (double) t->dst_rate;
    for (uint32_t k = 0; k < frames; k++) {
        if (t->fade_done >= t->fade_total) {
            tail_close(t);
            return;
        }
        uint32_t idx = (uint32_t) t->raw_pos;
        while (idx + 1 >= t->raw_avail) {
            if (t->raw_avail > 0 && idx < t->raw_avail) {
                uint32_t keep = t->raw_avail - idx;
                memmove(t->raw_buf, t->raw_buf + idx * 2, (size_t) keep * 2 * sizeof(int16_t));
                t->raw_pos -= (double) idx;
                t->raw_avail = keep;
                idx = 0;
            } else {
                t->raw_avail = 0;
                t->raw_pos = 0.0;
                idx = 0;
            }
            uint32_t space = t->raw_cap - t->raw_avail;
            if (space == 0) break;
            uint32_t got = tail_read_src(t, t->raw_buf + t->raw_avail * 2, space);
            if (got == 0) {
                tail_close(t);
                return;
            }
            t->raw_avail += got;
        }
        float frac = (float) (t->raw_pos - (double) idx);
        float s0l = (float) t->raw_buf[idx * 2];
        float s0r = (float) t->raw_buf[idx * 2 + 1];
        float s1l = (idx + 1 < t->raw_avail) ? (float) t->raw_buf[(idx + 1) * 2] : s0l;
        float s1r = (idx + 1 < t->raw_avail) ? (float) t->raw_buf[(idx + 1) * 2 + 1] : s0r;
        float g = ep_fade_out((float) t->fade_done * inv) * rg;
        int32_t l = (int32_t) out[k * 2] + (int32_t) ((s0l + (s1l - s0l) * frac) * g);
        int32_t r = (int32_t) out[k * 2 + 1] + (int32_t) ((s0r + (s1r - s0r) * frac) * g);
        out[k * 2] = clamp_s16(l);
        out[k * 2 + 1] = clamp_s16(r);
        t->raw_pos += step;
        t->fade_done++;
    }
    if (t->fade_done >= t->fade_total) tail_close(t);
}

static void play_counts_path(char * out, size_t size)
{
    shelf_path(out, size, "/data/play_counts");
}

static void play_counts_load(void)
{
    if (g_play_counts_loaded) return;
    g_play_counts_loaded = true;
    char path[SHELF_PATH_LEN];
    play_counts_path(path, sizeof(path));
    FILE * f = fopen(path, "r");
    if (!f) return;
    char line[SHELF_PATH_LEN + 64];
    while (fgets(line, sizeof(line), f)) {
        char * tab = strchr(line, '\t');
        if (!tab) continue;
        *tab = '\0';
        unsigned long count = strtoul(line, NULL, 10);
        if (count == 0) continue;
        char * p = tab + 1;
        p[strcspn(p, "\r\n")] = '\0';
        if (!*p) continue;
        if (g_play_count_used == g_play_count_cap) {
            int ncap = g_play_count_cap ? g_play_count_cap * 2 : 64;
            play_count_entry_t * grown = (play_count_entry_t *) realloc(
                g_play_counts, (size_t) ncap * sizeof(*grown));
            if (!grown) break;
            g_play_counts = grown;
            g_play_count_cap = ncap;
        }
        play_count_entry_t * e = &g_play_counts[g_play_count_used++];
        snprintf(e->path, sizeof(e->path), "%s", p);
        e->count = count > UINT_MAX ? UINT_MAX : (unsigned int) count;
    }
    fclose(f);
}

static void play_counts_save(void)
{
    char dir[SHELF_PATH_LEN], path[SHELF_PATH_LEN], tmp[SHELF_PATH_LEN + 8];
    shelf_path(dir, sizeof(dir), "/data");
    (void) mkdir(dir, 0755);
    play_counts_path(path, sizeof(path));
    snprintf(tmp, sizeof(tmp), "%s.tmp", path);
    FILE * f = fopen(tmp, "w");
    if (!f) return;
    for (int i = 0; i < g_play_count_used; i++) {
        if (g_play_counts[i].count == 0) continue;
        fprintf(f, "%u\t%s\n", g_play_counts[i].count, g_play_counts[i].path);
    }
    fclose(f);
    rename(tmp, path);
}

static void play_count_add(const char * path)
{
    if (!path || !path[0]) return;
    play_counts_load();
    for (int i = 0; i < g_play_count_used; i++) {
        if (strcmp(g_play_counts[i].path, path) != 0) continue;
        if (g_play_counts[i].count < UINT_MAX) g_play_counts[i].count++;
        play_counts_save();
        return;
    }
    if (g_play_count_used == g_play_count_cap) {
        int ncap = g_play_count_cap ? g_play_count_cap * 2 : 64;
        play_count_entry_t * grown = (play_count_entry_t *) realloc(
            g_play_counts, (size_t) ncap * sizeof(*grown));
        if (!grown) return;
        g_play_counts = grown;
        g_play_count_cap = ncap;
    }
    play_count_entry_t * e = &g_play_counts[g_play_count_used++];
    snprintf(e->path, sizeof(e->path), "%s", path);
    e->count = 1;
    play_counts_save();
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

    segment_t seg = track_segment(&d->tracks[index], dec.rate, dec.total_frames);
    uint64_t duration_ms = seg.duration_ms;
    uint64_t start_offset_frames = 0;
    uint64_t played_frames = 0;
    bool count_added = false;
    pthread_mutex_lock(&d->lock);
    if (d->resume_pending && index == d->track && !d->quit && d->generation == generation) {
        uint64_t rms = d->resume_ms;
        d->resume_pending = 0;
        d->resume_ms = 0;
        if (duration_ms && rms > duration_ms) rms = duration_ms;
        start_offset_frames = dec.rate ? rms * dec.rate / 1000ull : 0;
        if (seg.limited && start_offset_frames > seg.limit_frames)
            start_offset_frames = seg.limit_frames;
    }
    pthread_mutex_unlock(&d->lock);
    uint64_t seek_frame = seg.start_frame + start_offset_frames;
    if (seek_frame > 0 && !decoder_seek(&dec, seek_frame)) {
        shelf_log("seek: decoder could not seek to frame %llu",
                  (unsigned long long) seek_frame);
        decoder_close(&dec);
        pthread_mutex_lock(&d->lock);
        snprintf(d->error, sizeof(d->error), "cannot seek %.200s", d->tracks[index].tags.title);
        pthread_mutex_unlock(&d->lock);
        return TRACK_FAILED;
    }
    uint64_t initial_pos_ms = dec.rate ? start_offset_frames * 1000ull / dec.rate : 0;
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
    d->position_ms = initial_pos_ms;
    d->duration_ms = duration_ms;
    snprintf(d->title, sizeof(d->title), "%s", d->tracks[index].tags.title);
    d->error[0] = '\0';
    float gain_db = track_gain_db(d, &d->tracks[index].tags);
    int32_t gain_q16 = gain_q16_from_db(gain_db);
    int32_t target_gain_q16 = gain_q16;
    uint32_t last_rg_rev = d->rgain_rev;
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
    uint64_t pos_frames = start_offset_frames;
    fade_cfg_t fc;
    uint64_t fc_poll_ms = 0;
    memset(&fc, 0, sizeof(fc));
    fade_cfg_poll(&fc, &fc_poll_ms, true);

    uint32_t fade_in_total = 0;
    uint32_t fade_in_done = 0;
    if (fc.enabled) {
        if (start_offset_frames == 0 && fc.on_manual && fc.in_ms > 0)
            fade_in_total = ms_to_frames(dec.rate, fc.in_ms);
        else if (start_offset_frames > 0 && fc.on_pause)
            fade_in_total = ms_to_frames(dec.rate, PAUSE_FADE_MS);
    }

    bool auto_checked = false;
    bool auto_skip_fade = false;
    bool auto_fadeout_active = false;
    uint32_t auto_fadeout_total = 0;
    uint32_t auto_fadeout_done = 0;
    fade_tail_t tail;
    memset(&tail, 0, sizeof(tail));

    uint64_t total_seg_frames = segment_total_frames(&seg, &dec);
    bool was_paused = false;

    for (;;) {
        fade_cfg_poll(&fc, &fc_poll_ms, false);

        pthread_mutex_lock(&d->lock);
        int quit = d->quit;
        int cur_gen = d->generation;
        int state = d->state;
        bool stream_mode = d->stream_mode;
        int target_track = d->track;
        bool seek = d->seek_req;
        uint64_t seek_ms = d->seek_ms;
        if (seek) d->seek_req = 0;
        if (d->rgain_rev != last_rg_rev && index >= 0 && index < d->total) {
            last_rg_rev = d->rgain_rev;
            gain_db = track_gain_db(d, &d->tracks[index].tags);
            target_gain_q16 = gain_q16_from_db(gain_db);
            shelf_log("replaygain live update: %+.2f dB", gain_db);
        }
        pthread_mutex_unlock(&d->lock);

        if (quit || state == SHELF_AUDIO_STOPPED) {
            result = TRACK_ABORTED;
            break;
        }

        /* Manual track change (Next / Prev / Pick): handle seamlessly in-place
         * with equal-power crossfade when fade_on_manual is enabled! */
        if (cur_gen != generation) {
            if (!stream_mode && state == SHELF_AUDIO_PLAYING &&
                target_track >= 0 && target_track < d->total &&
                fc.enabled && fc.on_manual && (fc.out_ms > 0 || fc.in_ms > 0)) {
                /* If sequential mode (overlap == 0) and fade_out > 0, softly fade
                 * out current track first (interruptible on another skip/stop). */
                if (fc.overlap_ms == 0 && fc.out_ms > 0 && !was_paused) {
                    int seq_ms = fc.out_ms;
                    uint32_t seq_total = ms_to_frames(dec.rate, seq_ms);
                    uint32_t seq_done = 0;
                    while (seq_done < seq_total) {
                        pthread_mutex_lock(&d->lock);
                        bool intr = d->quit || d->state != SHELF_AUDIO_PLAYING ||
                                    d->generation != cur_gen || d->stream_mode;
                        pthread_mutex_unlock(&d->lock);
                        if (intr) break;
                        uint32_t w = PERIOD_SIZE;
                        if (seq_total - seq_done < w) w = seq_total - seq_done;
                        if (seg.limited) {
                            uint64_t r = seg.limit_frames > pos_frames ? seg.limit_frames - pos_frames : 0;
                            if (r < w) w = (uint32_t) r;
                        }
                        uint32_t f = w ? decoder_read_stereo(&dec, out, w) : 0;
                        if (f == 0) break;
                        apply_gain_ramp(out, f, &gain_q16, target_gain_q16);
                        apply_fade_out_ep(out, f, seq_total, &seq_done);
                        if (tail.active) tail_mix_into(&tail, out, f);
                        if (shelf_audioc_stream_write(stream, out, f, 2) != 0) break;
                        pos_frames += f;
                    }
                    tail_close(&tail);
                }

                decoder_t ndec;
                if (!decoder_open(&ndec, d->tracks[target_track].path)) {
                    result = TRACK_ABORTED;
                    break;
                }
                segment_t nseg = track_segment(&d->tracks[target_track], ndec.rate, ndec.total_frames);
                if (nseg.start_frame > 0 && !decoder_seek(&ndec, nseg.start_frame)) {
                    decoder_close(&ndec);
                    result = TRACK_ABORTED;
                    break;
                }
                uint64_t ndur = nseg.duration_ms;
                bool same_rate = (ndec.rate == dec.rate);
                if (!same_rate) {
                    shelf_audioc_stream_abort();
                    close(stream);
                    stream = shelf_audioc_stream_open(ndec.rate, 2, "s16le", "music", 0);
                    if (stream < 0) {
                        decoder_close(&ndec);
                        result = TRACK_FAILED;
                        break;
                    }
                }
                if (fc.overlap_ms > 0 && fc.out_ms > 0 && !was_paused) {
                    uint32_t tail_total = ms_to_frames(ndec.rate, fc.out_ms);
                    tail_start(&tail, &dec, &seg, pos_frames, gain_q16,
                               ndec.rate, tail_total, 0);
                } else {
                    tail_close(&tail);
                    decoder_close(&dec);
                }
                dec = ndec;
                seg = nseg;
                index = target_track;
                generation = cur_gen;
                pos_frames = 0;
                played_frames = 0;
                count_added = false;
                duration_ms = ndur;
                total_seg_frames = segment_total_frames(&seg, &dec);
                fade_in_total = fc.in_ms > 0 ? ms_to_frames(dec.rate, fc.in_ms) : 0;
                fade_in_done = 0;
                auto_checked = false;
                auto_skip_fade = false;
                auto_fadeout_active = false;
                auto_fadeout_total = 0;
                auto_fadeout_done = 0;
                was_paused = false;

                pthread_mutex_lock(&d->lock);
                if (d->generation == generation) {
                    d->track = index;
                    d->position_ms = 0;
                    d->duration_ms = ndur;
                    d->resume_pending = 0;
                    d->resume_ms = 0;
                    d->error[0] = '\0';
                    snprintf(d->title, sizeof(d->title), "%s", d->tracks[index].tags.title);
                    gain_db = track_gain_db(d, &d->tracks[index].tags);
                    gain_q16 = gain_q16_from_db(gain_db);
                    target_gain_q16 = gain_q16;
                    last_rg_rev = d->rgain_rev;
                }
                pthread_mutex_unlock(&d->lock);
                write_state(d);
                shelf_log("crossfade manual -> [%d/%d] %s (%uHz, in=%dms out=%dms ovl=%dms)",
                          index + 1, d->total, d->tracks[index].tags.title,
                          dec.rate, fc.in_ms, fc.out_ms, fc.overlap_ms);
                continue;
            }
            result = TRACK_ABORTED;
            break;
        }

        if (seek) {
            if (duration_ms && seek_ms > duration_ms) seek_ms = duration_ms;
            uint64_t target_frame = dec.rate ? seek_ms * dec.rate / 1000ull : 0;
            if (seg.limited && target_frame > seg.limit_frames)
                target_frame = seg.limit_frames;
            tail_close(&tail);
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
            if (!decoder_seek(&dec, seg.start_frame + target_frame))
                shelf_log("seek: decoder could not seek to frame %llu",
                          (unsigned long long) (seg.start_frame + target_frame));
            pos_frames = target_frame;
            fade_in_total = (fc.enabled && fc.on_pause) ? ms_to_frames(dec.rate, PAUSE_FADE_MS) : 0;
            fade_in_done = 0;
            auto_checked = false;
            auto_skip_fade = false;
            auto_fadeout_active = false;
            auto_fadeout_total = 0;
            auto_fadeout_done = 0;
            was_paused = false;
            uint64_t pos_ms = dec.rate ? pos_frames * 1000ull / dec.rate : 0;
            if (duration_ms && pos_ms > duration_ms) pos_ms = duration_ms;
            pthread_mutex_lock(&d->lock);
            if (d->generation == generation && !d->seek_req) d->position_ms = pos_ms;
            pthread_mutex_unlock(&d->lock);
            write_state(d);
            shelf_log("seek to %llu ms", (unsigned long long) pos_ms);
            continue;
        }

        if (state == SHELF_AUDIO_PAUSED) {
            if (!was_paused) {
                was_paused = true;
                if (fc.enabled && fc.on_pause && dec.rate > 0) {
                    uint32_t pf_total = ms_to_frames(dec.rate, PAUSE_FADE_MS);
                    uint32_t pf_done = 0;
                    while (pf_done < pf_total) {
                        pthread_mutex_lock(&d->lock);
                        bool intr = d->quit || d->generation != generation ||
                                    d->state != SHELF_AUDIO_PAUSED || d->seek_req;
                        pthread_mutex_unlock(&d->lock);
                        if (intr) break;
                        uint32_t w = PERIOD_SIZE;
                        if (pf_total - pf_done < w) w = pf_total - pf_done;
                        if (seg.limited) {
                            uint64_t r = seg.limit_frames > pos_frames ? seg.limit_frames - pos_frames : 0;
                            if (r < w) w = (uint32_t) r;
                        }
                        uint32_t f = w ? decoder_read_stereo(&dec, out, w) : 0;
                        if (f == 0) break;
                        apply_gain_ramp(out, f, &gain_q16, target_gain_q16);
                        apply_fade_out_ep(out, f, pf_total, &pf_done);
                        if (tail.active) tail_mix_into(&tail, out, f);
                        if (shelf_audioc_stream_write(stream, out, f, 2) != 0) break;
                        pos_frames += f;
                    }
                    tail_close(&tail);
                }
            }
            usleep(20000);
            continue;
        }
        if (was_paused) {
            was_paused = false;
            if (fc.enabled && fc.on_pause) {
                fade_in_total = ms_to_frames(dec.rate, PAUSE_FADE_MS);
                fade_in_done = 0;
            }
        }

        /* Automatic crossfade lookahead near track end */
        bool trigger_auto_overlap = false;
        if (total_seg_frames > 0 && fc.enabled && fc.on_auto &&
            (fc.out_ms > 0 || fc.in_ms > 0)) {
            uint64_t rem_frames = total_seg_frames > pos_frames ? total_seg_frames - pos_frames : 0;
            uint32_t max_half = (uint32_t) (total_seg_frames / 2ull);
            uint32_t out_f = ms_to_frames(dec.rate, fc.out_ms);
            uint32_t ovl_f = ms_to_frames(dec.rate, fc.overlap_ms);
            if (out_f > max_half) out_f = max_half;
            if (ovl_f > max_half) ovl_f = max_half;
            if (out_f > 0 && ovl_f > out_f) ovl_f = out_f;
            uint32_t lookahead = out_f > ovl_f ? out_f : ovl_f;

            if (lookahead > 0 && rem_frames <= lookahead && !auto_checked) {
                pthread_mutex_lock(&d->lock);
                int peek_next = natural_next_peek(d, index);
                bool same_alb = (peek_next >= 0) && fc.skip_album &&
                                same_album_tracks(d, index, peek_next);
                pthread_mutex_unlock(&d->lock);
                auto_checked = true;
                auto_skip_fade = same_alb;
            }
            if (auto_checked && !auto_skip_fade) {
                if (out_f > 0 && rem_frames <= out_f && !auto_fadeout_active) {
                    auto_fadeout_active = true;
                    auto_fadeout_total = (uint32_t) (rem_frames > 1 ? rem_frames : 2);
                    auto_fadeout_done = 0;
                }
                if (ovl_f > 0 && rem_frames <= ovl_f && !tail.active) {
                    trigger_auto_overlap = true;
                }
            }
        }

        uint32_t want = PERIOD_SIZE;
        if (seg.limited) {
            uint64_t remain = seg.limit_frames > pos_frames ? seg.limit_frames - pos_frames : 0;
            if (remain < want) want = (uint32_t) remain;
        }
        uint32_t frames = trigger_auto_overlap ? 0 : (want ? decoder_read_stereo(&dec, out, want) : 0);
        if (frames == 0) {
            /* End of track OR early crossfade overlap handoff */
            int next = -1;
            pthread_mutex_lock(&d->lock);
            if (!d->quit && d->generation == generation && d->state != SHELF_AUDIO_STOPPED) {
                next = natural_next(d, index);
                d->seek_req = 0;
                if (next < 0) {
                    if (!trigger_auto_overlap) {
                        d->state = SHELF_AUDIO_STOPPED;
                        d->position_ms = 0;
                        d->resume_pending = 0;
                        d->resume_ms = 0;
                    }
                } else {
                    d->track = next;
                    d->generation++;
                    generation = d->generation;
                }
            }
            pthread_mutex_unlock(&d->lock);

            if (next < 0) {
                if (trigger_auto_overlap) {
                    /* Last track in sequential mode: finish playing/fading its tail normally */
                    auto_skip_fade = true;
                    frames = want ? decoder_read_stereo(&dec, out, want) : 0;
                    if (frames > 0) goto process_frames;
                }
                write_state(d);
                save_config(d);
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
            segment_t nseg = track_segment(&d->tracks[next], ndec.rate, ndec.total_frames);
            if (nseg.start_frame > 0 && !decoder_seek(&ndec, nseg.start_frame)) {
                shelf_log("seek: decoder could not seek to track start frame %llu",
                          (unsigned long long) nseg.start_frame);
                decoder_close(&ndec);
                pthread_mutex_lock(&d->lock);
                if (d->generation == generation) {
                    snprintf(d->error, sizeof(d->error), "cannot seek %.200s",
                             d->tracks[next].tags.title);
                    d->state = SHELF_AUDIO_STOPPED;
                }
                pthread_mutex_unlock(&d->lock);
                result = TRACK_FAILED;
                break;
            }
            uint64_t ndur = nseg.duration_ms;
            bool same_rate = ndec.rate == dec.rate;
            if (!same_rate) {
                close(stream);
                if (!trigger_auto_overlap) wait_stream_end();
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
            if (trigger_auto_overlap) {
                uint64_t rem_src = total_seg_frames > pos_frames ? total_seg_frames - pos_frames : 0;
                uint32_t t_total, t_done;
                if (auto_fadeout_active && auto_fadeout_total > 0) {
                    double ratio = dec.rate ? (double) ndec.rate / (double) dec.rate : 1.0;
                    t_total = (uint32_t) ((double) auto_fadeout_total * ratio);
                    t_done = (uint32_t) ((double) auto_fadeout_done * ratio);
                    if (t_total < 2) t_total = 2;
                    if (t_done >= t_total) t_done = t_total - 1;
                } else {
                    double ratio = dec.rate ? (double) ndec.rate / (double) dec.rate : 1.0;
                    t_total = (uint32_t) ((double) rem_src * ratio);
                    if (t_total < 2) t_total = ms_to_frames(ndec.rate, fc.overlap_ms);
                    t_done = 0;
                }
                tail_start(&tail, &dec, &seg, pos_frames, gain_q16,
                           ndec.rate, t_total, t_done);
            } else {
                decoder_close(&dec);
            }

            bool do_fade_in = fc.enabled && fc.on_auto && fc.in_ms > 0 && !auto_skip_fade;
            dec = ndec;
            seg = nseg;
            index = next;
            pos_frames = 0;
            played_frames = 0;
            count_added = false;
            duration_ms = ndur;
            total_seg_frames = segment_total_frames(&seg, &dec);
            fade_in_total = do_fade_in ? ms_to_frames(dec.rate, fc.in_ms) : 0;
            fade_in_done = 0;
            auto_checked = false;
            auto_skip_fade = false;
            auto_fadeout_active = false;
            auto_fadeout_total = 0;
            auto_fadeout_done = 0;
            was_paused = false;
            pthread_mutex_lock(&d->lock);
            if (d->generation == generation) {
                d->position_ms = 0;
                d->duration_ms = ndur;
                snprintf(d->title, sizeof(d->title), "%s", d->tracks[index].tags.title);
                gain_db = track_gain_db(d, &d->tracks[index].tags);
                gain_q16 = gain_q16_from_db(gain_db);
                target_gain_q16 = gain_q16;
                last_rg_rev = d->rgain_rev;
            }
            pthread_mutex_unlock(&d->lock);
            write_state(d);
            shelf_log("play [%d/%d] %s (%uHz, %u ch, %llu ms)%s",
                      index + 1, d->total, d->tracks[index].tags.title, dec.rate, dec.channels,
                      (unsigned long long) ndur,
                      trigger_auto_overlap ? " (crossfade)" : (same_rate ? " (gapless)" : ""));
            if (gain_db != 0.0f) shelf_log("replaygain: %+.2f dB", gain_db);
            continue;
        }

process_frames:
        apply_gain_ramp(out, frames, &gain_q16, target_gain_q16);
        if (fade_in_total > 0 && fade_in_done < fade_in_total)
            apply_fade_in_ep(out, frames, fade_in_total, &fade_in_done);
        if (auto_fadeout_active && auto_fadeout_total > 0)
            apply_fade_out_ep(out, frames, auto_fadeout_total, &auto_fadeout_done);
        if (tail.active)
            tail_mix_into(&tail, out, frames);
        {
            pthread_mutex_lock(&d->lock);
            bool pre_seek = (d->seek_req != 0) || (d->generation != generation) || d->quit;
            pthread_mutex_unlock(&d->lock);
            if (pre_seek) continue;
        }
        if (shelf_audioc_stream_write(stream, out, frames, 2) != 0) {
            result = TRACK_FAILED;
            break;
        }
        if (!count_added && dec.rate > 0) {
            played_frames += frames;
            if (played_frames >= (uint64_t) dec.rate * 30ull) {
                count_added = true;
                play_count_add(d->tracks[index].path);
            }
        }
        pos_frames += frames;

        uint64_t pos_ms = dec.rate ? pos_frames * 1000ull / dec.rate : 0;
        if (duration_ms && pos_ms > duration_ms) pos_ms = duration_ms;
        pthread_mutex_lock(&d->lock);
        if (d->generation == generation && !d->quit && d->state != SHELF_AUDIO_STOPPED &&
            !d->seek_req)
            d->position_ms = pos_ms;
        pthread_mutex_unlock(&d->lock);
    }

    tail_close(&tail);
    if (result == TRACK_ABORTED) {
        /* Drop the stream immediately so stop/next/skip does not drain the
         * buffered tail. */
        shelf_audioc_stream_abort();
    }
    if (result == TRACK_FAILED) {
        uint64_t fail_ms = dec.rate ? pos_frames * 1000ull / dec.rate : 0;
        pthread_mutex_lock(&d->lock);
        if (d->generation == generation) {
            if (fail_ms > 2000 && (!duration_ms || fail_ms + 2000 < duration_ms)) {
                d->resume_pending = 1;
                d->resume_ms = fail_ms;
            }
            if (d->error[0] == '\0')
                snprintf(d->error, sizeof(d->error), "playback failed");
        }
        pthread_mutex_unlock(&d->lock);
    }

    close(stream);
    if (result == TRACK_ENDED) wait_stream_end();
    decoder_close(&dec);
    free(out);
    return result;
}

static int play_from_stream(daemon_t * d, int generation)
{
    char path[SHELF_PATH_LEN], done_path[SHELF_PATH_LEN];
    uint64_t expected_bytes = 0;
    pthread_mutex_lock(&d->lock);
    snprintf(path, sizeof(path), "%s", d->stream_path);
    snprintf(done_path, sizeof(done_path), "%s", d->stream_done);
    expected_bytes = d->stream_expected_bytes;
    pthread_mutex_unlock(&d->lock);

    decoder_t dec;
    if (!decoder_open_stream(&dec, path, done_path, expected_bytes, d, generation)) {
        pthread_mutex_lock(&d->lock);
        if (d->generation == generation) {
            snprintf(d->error, sizeof(d->error), "cannot open stream");
            d->stream_mode = false;
            d->state = SHELF_AUDIO_STOPPED;
        }
        pthread_mutex_unlock(&d->lock);
        return TRACK_FAILED;
    }

    uint64_t duration_ms = (dec.rate > 0 && dec.total_frames > 0)
        ? dec.total_frames * 1000ull / dec.rate : 0;

    int stream = shelf_audioc_stream_open(dec.rate, 2, "s16le", "dlna", 1);
    if (stream < 0) {
        decoder_close(&dec);
        pthread_mutex_lock(&d->lock);
        if (d->generation == generation) {
            snprintf(d->error, sizeof(d->error), "audio service unavailable");
            d->stream_mode = false;
            d->state = SHELF_AUDIO_STOPPED;
        }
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
    d->position_ms = 0;
    d->duration_ms = duration_ms;
    d->error[0] = '\0';
    pthread_mutex_unlock(&d->lock);

    shelf_log("stream play: %s (%uHz, %u ch, %llu ms, expected=%llu)",
              path, dec.rate, dec.channels, (unsigned long long) duration_ms,
              (unsigned long long) expected_bytes);

    int16_t * out = (int16_t *) malloc((size_t) PERIOD_SIZE * 2 * sizeof(int16_t));
    if (!out) {
        shelf_audioc_stream_abort();
        close(stream);
        decoder_close(&dec);
        return TRACK_FAILED;
    }

    int result = TRACK_ABORTED;
    uint64_t pos_frames = 0;
    fade_cfg_t fc;
    uint64_t fc_poll_ms = 0;
    memset(&fc, 0, sizeof(fc));
    fade_cfg_poll(&fc, &fc_poll_ms, true);
    uint32_t fade_in_total = (fc.enabled && fc.on_manual && fc.in_ms > 0) ?
                             ms_to_frames(dec.rate, fc.in_ms) : 0;
    uint32_t fade_in_done = 0;
    bool was_paused = false;

    for (;;) {
        fade_cfg_poll(&fc, &fc_poll_ms, false);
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
            if (duration_ms && seek_ms > duration_ms) seek_ms = duration_ms;
            uint64_t target_frame = dec.rate ? seek_ms * dec.rate / 1000ull : 0;
            shelf_audioc_stream_abort();
            close(stream);
            stream = shelf_audioc_stream_open(dec.rate, 2, "s16le", "dlna", 1);
            if (stream < 0) {
                result = TRACK_FAILED;
                break;
            }
            if (decoder_seek(&dec, target_frame)) {
                pos_frames = target_frame;
                fade_in_total = (fc.enabled && fc.on_pause) ? ms_to_frames(dec.rate, PAUSE_FADE_MS) : 0;
                fade_in_done = 0;
                was_paused = false;
                uint64_t pos_ms = dec.rate ? pos_frames * 1000ull / dec.rate : 0;
                pthread_mutex_lock(&d->lock);
                if (d->generation == generation && !d->seek_req) d->position_ms = pos_ms;
                pthread_mutex_unlock(&d->lock);
                write_state(d);
                shelf_log("stream seek to %llu ms", (unsigned long long) pos_ms);
            }
            continue;
        }

        if (state == SHELF_AUDIO_PAUSED) {
            if (!was_paused) {
                was_paused = true;
                if (fc.enabled && fc.on_pause && dec.rate > 0) {
                    uint32_t pf_total = ms_to_frames(dec.rate, PAUSE_FADE_MS);
                    uint32_t pf_done = 0;
                    while (pf_done < pf_total) {
                        pthread_mutex_lock(&d->lock);
                        bool intr = d->quit || d->generation != generation ||
                                    d->state != SHELF_AUDIO_PAUSED || d->seek_req;
                        pthread_mutex_unlock(&d->lock);
                        if (intr) break;
                        uint32_t w = PERIOD_SIZE;
                        if (pf_total - pf_done < w) w = pf_total - pf_done;
                        uint32_t f = decoder_read_stereo(&dec, out, w);
                        if (f == 0) break;
                        apply_fade_out_ep(out, f, pf_total, &pf_done);
                        if (shelf_audioc_stream_write(stream, out, f, 2) != 0) break;
                        pos_frames += f;
                    }
                }
            }
            usleep(20000);
            continue;
        }
        if (was_paused) {
            was_paused = false;
            if (fc.enabled && fc.on_pause) {
                fade_in_total = ms_to_frames(dec.rate, PAUSE_FADE_MS);
                fade_in_done = 0;
            }
        }

        uint32_t frames = decoder_read_stereo(&dec, out, PERIOD_SIZE);
        if (frames == 0) {
            pthread_mutex_lock(&d->lock);
            if (!d->quit && d->generation == generation && d->state != SHELF_AUDIO_STOPPED) {
                d->stream_mode = false;
                d->state = SHELF_AUDIO_STOPPED;
                d->position_ms = 0;
            }
            pthread_mutex_unlock(&d->lock);
            result = TRACK_ENDED;
            break;
        }

        if (frames > 0 && fade_in_total > 0 && fade_in_done < fade_in_total)
            apply_fade_in_ep(out, frames, fade_in_total, &fade_in_done);
        {
            pthread_mutex_lock(&d->lock);
            bool pre_seek = (d->seek_req != 0) || (d->generation != generation) || d->quit;
            pthread_mutex_unlock(&d->lock);
            if (pre_seek) continue;
        }
        if (shelf_audioc_stream_write(stream, out, frames, 2) != 0) {
            result = TRACK_FAILED;
            break;
        }
        pos_frames += frames;

        uint64_t pos_ms = dec.rate ? pos_frames * 1000ull / dec.rate : 0;
        if (duration_ms && pos_ms > duration_ms) duration_ms = pos_ms;
        pthread_mutex_lock(&d->lock);
        if (d->generation == generation && !d->quit && d->state != SHELF_AUDIO_STOPPED &&
            !d->seek_req) {
            d->position_ms = pos_ms;
            if (duration_ms) d->duration_ms = duration_ms;
        }
        pthread_mutex_unlock(&d->lock);
    }

    if (result == TRACK_ABORTED) shelf_audioc_stream_abort();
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
        while (!d->quit &&
               (d->state == SHELF_AUDIO_STOPPED ||
                (d->state == SHELF_AUDIO_PAUSED && d->resume_pending)))
            pthread_cond_wait(&d->cond, &d->lock);
        if (d->quit) {
            pthread_mutex_unlock(&d->lock);
            break;
        }
        int generation = d->generation;
        bool stream_mode = d->stream_mode;
        int index = d->track;
        int total = d->total;
        pthread_mutex_unlock(&d->lock);

        int result;
        if (stream_mode) {
            result = play_from_stream(d, generation);
        } else {
            if (index < 0 || index >= total) {
                pthread_mutex_lock(&d->lock);
                if (d->generation == generation) d->state = SHELF_AUDIO_STOPPED;
                pthread_mutex_unlock(&d->lock);
                continue;
            }
            result = play_from(d, index, generation);
        }

        pthread_mutex_lock(&d->lock);
        if (d->quit) {
            pthread_mutex_unlock(&d->lock);
            break;
        }
        if (d->generation == generation && result != TRACK_ABORTED) {
            d->state = SHELF_AUDIO_STOPPED;
            if (stream_mode) d->stream_mode = false;
        }
        pthread_mutex_unlock(&d->lock);
    }
    return NULL;
}

/* -------------------------------------------------------------- commands */

/* Caller holds d->lock. */
static int queue_find_locked(const daemon_t * d, int global_index)
{
    for (int i = 0; i < d->queue_count; i++)
        if (d->queue && d->queue[i] == global_index) return i;
    return -1;
}

/* Caller holds d->lock. */
static void queue_drop_locked(daemon_t * d)
{
    free(d->queue);
    d->queue = NULL;
    d->queue_count = 0;
    d->qpos = 0;
    qshuffle_drop(d);
}

/* Caller holds d->lock. Read track indices from SHELFD_QUEUE_REQ without replacing d->queue. */
static int * queue_read_req_locked(daemon_t * d, int * out_count)
{
    if (out_count) *out_count = 0;
    FILE * f = fopen(SHELFD_QUEUE_REQ, "r");
    if (!f) return NULL;
    int cap = 64, n = 0;
    int * list = (int *) malloc((size_t) cap * sizeof(int));
    if (!list) { fclose(f); return NULL; }
    char line[64];
    while (fgets(line, sizeof(line), f)) {
        int idx = atoi(line);
        if (idx < 0 || idx >= d->total) continue;
        if (n == cap) {
            int ncap = cap * 2;
            int * grown = (int *) realloc(list, (size_t) ncap * sizeof(int));
            if (!grown) break;
            list = grown;
            cap = ncap;
        }
        list[n++] = idx;
    }
    fclose(f);
    unlink(SHELFD_QUEUE_REQ);
    if (n <= 0) {
        free(list);
        return NULL;
    }
    if (out_count) *out_count = n;
    return list;
}

/* Caller holds d->lock. Merge req tracks into d->queue: insert_next=true inserts right
 * after current qpos, insert_next=false appends to the end. */
static bool queue_merge_req_locked(daemon_t * d, bool insert_next, bool * out_started)
{
    if (out_started) *out_started = false;
    int add_n = 0;
    int * add = queue_read_req_locked(d, &add_n);
    if (!add || add_n <= 0) {
        free(add);
        return false;
    }

    /* If queue is empty and playback is stopped, just load and start playing. */
    if ((!d->queue || d->queue_count <= 0) && d->state == SHELF_AUDIO_STOPPED) {
        free(d->queue);
        d->queue = add;
        d->queue_count = add_n;
        d->qpos = 0;
        if (d->mode == MODE_SHUFFLE) qshuffle_build(d, -1);
        else qshuffle_drop(d);
        int idx = d->queue[0];
        d->track = idx;
        d->stream_mode = false;
        d->state = SHELF_AUDIO_PLAYING;
        d->generation++;
        d->seek_req = 0;
        d->resume_pending = 0;
        d->resume_ms = 0;
        d->position_ms = 0;
        d->duration_ms = d->tracks[idx].tags.duration_ms;
        snprintf(d->title, sizeof(d->title), "%s", d->tracks[idx].tags.title);
        if (out_started) *out_started = true;
        return true;
    }

    /* If queue is empty while a track is already playing/paused, seed current track at [0]
     * so current playback continues seamlessly. */
    if ((!d->queue || d->queue_count <= 0) && d->track >= 0 && d->track < d->total) {
        d->queue = (int *) malloc(sizeof(int));
        if (d->queue) {
            d->queue[0] = d->track;
            d->queue_count = 1;
            d->qpos = 0;
        }
    }

    int old_n = d->queue_count;
    int cur_pos = (old_n > 0) ? queue_align_pos(d, d->track) : -1;
    if (cur_pos < 0) cur_pos = 0;
    int ins_at = insert_next ? (old_n > 0 ? cur_pos + 1 : 0) : old_n;
    if (ins_at > old_n) ins_at = old_n;

    int new_n = old_n + add_n;
    int * merged = (int *) malloc((size_t) new_n * sizeof(int));
    if (!merged) {
        free(add);
        return false;
    }
    if (ins_at > 0 && d->queue)
        memcpy(merged, d->queue, (size_t) ins_at * sizeof(int));
    memcpy(merged + ins_at, add, (size_t) add_n * sizeof(int));
    if (ins_at < old_n && d->queue)
        memcpy(merged + ins_at + add_n, d->queue + ins_at, (size_t) (old_n - ins_at) * sizeof(int));

    free(add);
    free(d->queue);
    d->queue = merged;
    d->queue_count = new_n;
    d->qpos = cur_pos;
    if (d->mode == MODE_SHUFFLE) qshuffle_build(d, -1);
    else qshuffle_drop(d);
    return true;
}

/* Caller holds d->lock. */
static bool queue_load_file_locked(daemon_t * d)
{
    FILE * f = fopen(SHELFD_QUEUE_REQ, "r");
    if (!f) return false;
    int cap = 64, n = 0;
    int * list = (int *) malloc((size_t) cap * sizeof(int));
    if (!list) { fclose(f); return false; }
    char line[64];
    while (fgets(line, sizeof(line), f)) {
        int idx = atoi(line);
        if (idx < 0 || idx >= d->total) continue;
        if (n == cap) {
            int ncap = cap * 2;
            int * grown = (int *) realloc(list, (size_t) ncap * sizeof(int));
            if (!grown) break;
            list = grown;
            cap = ncap;
        }
        list[n++] = idx;
    }
    fclose(f);
    unlink(SHELFD_QUEUE_REQ);
    free(d->queue);
    d->queue = list;
    d->queue_count = n;
    d->qpos = 0;
    if (n <= 0) {
        free(d->queue);
        d->queue = NULL;
        d->queue_count = 0;
        return false;
    }
    int pos = queue_find_locked(d, d->track);
    d->qpos = pos >= 0 ? pos : 0;
    if (d->mode == MODE_SHUFFLE) qshuffle_build(d, -1);
    else qshuffle_drop(d);
    return true;
}

/* Restore the last non-empty playback queue without automatically activating it
 * at boot. A fresh boot still starts with no active queue; pressing play or
 * opening WPS asks for this list explicitly. */
static bool queue_load_saved_locked(daemon_t * d)
{
    if (d->queue_count > 0) return false;
    char path[SHELF_PATH_LEN];
    shelf_path(path, sizeof(path), "/data/last_queue");
    int cap = 64, n = 0;
    int * list = NULL;
    FILE * f = fopen(path, "r");
    if (f) {
        list = (int *) malloc((size_t) cap * sizeof(int));
        if (list) {
            char line[64];
            while (fgets(line, sizeof(line), f)) {
                int idx = atoi(line);
                if (idx < 0 || idx >= d->total) continue;
                if (n == cap) {
                    int ncap = cap * 2;
                    int * grown = (int *) realloc(list, (size_t) ncap * sizeof(int));
                    if (!grown) break;
                    list = grown;
                    cap = ncap;
                }
                list[n++] = idx;
            }
        }
        fclose(f);
    }
    if (n > 0 && d->track >= 0 && queue_find_locked(d, d->track) < 0) {
        free(list);
        list = NULL;
        n = 0;
    }
    if (n <= 0) {
        if (d->total <= 0) {
            free(list);
            return false;
        }
        list = (int *) malloc((size_t) d->total * sizeof(int));
        if (!list) return false;
        for (int i = 0; i < d->total; i++) list[i] = i;
        n = d->total;
    }
    free(d->queue);
    d->queue = list;
    d->queue_count = n;
    int pos = queue_find_locked(d, d->track);
    d->qpos = pos >= 0 ? pos : 0;
    if (d->mode == MODE_SHUFFLE) qshuffle_build(d, -1);
    else qshuffle_drop(d);
    return true;
}

static void path_format_name(const char * path, char out[8])
{
    const char * dot = path ? strrchr(path, '.') : NULL;
    if (!dot) { snprintf(out, 8, "%s", "pcm"); return; }
    if (strcasecmp(dot, ".flac") == 0) snprintf(out, 8, "flac");
    else if (strcasecmp(dot, ".mp3") == 0) snprintf(out, 8, "mp3");
    else if (strcasecmp(dot, ".wav") == 0) snprintf(out, 8, "wav");
    else if (strcasecmp(dot, ".aif") == 0 || strcasecmp(dot, ".aiff") == 0) snprintf(out, 8, "aiff");
    else if (strcasecmp(dot, ".aac") == 0) snprintf(out, 8, "aac");
    else if (strcasecmp(dot, ".m4a") == 0) snprintf(out, 8, "m4a");
    else if (strcasecmp(dot, ".opus") == 0) snprintf(out, 8, "opus");
    else if (strcasecmp(dot, ".ogg") == 0 || strcasecmp(dot, ".oga") == 0) snprintf(out, 8, "ogg");
    else snprintf(out, 8, "pcm");
}

static void handle_command(daemon_t * d, char * line)
{
    char * nl = strpbrk(line, "\r\n");
    if (nl) *nl = '\0';
    if (!line[0]) return;
    shelf_log("command: %s", line);

    bool save = false;
    bool save_queue = false;
    bool save_list = false;
    pthread_mutex_lock(&d->lock);
    if (strcmp(line, "play") == 0) {
        if (d->total > 0) {
            d->stream_mode = false;
            if (d->queue_count > 0) {
                int pos = queue_find_locked(d, d->track);
                if (pos >= 0) d->qpos = pos;
            }
            d->state = SHELF_AUDIO_PLAYING;
            d->generation++;
            d->seek_req = 0;
            save = true;
        } else {
            snprintf(d->error, sizeof(d->error), "no tracks");
        }
    } else if (strncmp(line, "play_stream ", 12) == 0) {
        /* Format: play_stream <file_path>|<done_path>|<expected_bytes> */
        char * p1 = line + 12;
        char * sep1 = strchr(p1, '|');
        char * sep2 = sep1 ? strchr(sep1 + 1, '|') : NULL;
        if (sep1) *sep1 = '\0';
        if (sep2) *sep2 = '\0';
        const char * spath = p1;
        const char * dpath = sep1 ? sep1 + 1 : "";
        uint64_t expected = sep2 ? strtoull(sep2 + 1, NULL, 10) : 0;
        if (spath[0] && access(spath, R_OK) == 0) {
            d->stream_mode = true;
            snprintf(d->stream_path, sizeof(d->stream_path), "%s", spath);
            snprintf(d->stream_done, sizeof(d->stream_done), "%s", dpath);
            d->stream_expected_bytes = expected;
            d->state = SHELF_AUDIO_PLAYING;
            d->generation++;
            d->seek_req = 0;
            d->resume_pending = 0;
            d->resume_ms = 0;
            d->position_ms = 0;
            d->duration_ms = 0;
            d->error[0] = '\0';
        } else {
            snprintf(d->error, sizeof(d->error), "stream file not found");
        }
    } else if (strcmp(line, "stop_stream") == 0) {
        if (d->stream_mode) {
            d->stream_mode = false;
            d->state = SHELF_AUDIO_STOPPED;
            d->generation++;
            d->seek_req = 0;
            d->position_ms = 0;
            d->duration_ms = 0;
        }
    } else if (strncmp(line, "play ", 5) == 0) {
        int index = atoi(line + 5);
        if (index >= 0 && index < d->total) {
            d->stream_mode = false;
            if (d->queue_count > 0) {
                int pos = queue_find_locked(d, index);
                if (pos >= 0) {
                    d->qpos = pos;
                } else {
                    queue_drop_locked(d);
                    save_queue = true;
                }
            }
            d->track = index;
            d->state = SHELF_AUDIO_PLAYING;
            d->generation++;
            d->seek_req = 0;
            d->resume_pending = 0;
            d->resume_ms = 0;
            d->position_ms = 0;
            d->duration_ms = d->tracks[index].tags.duration_ms;
            snprintf(d->title, sizeof(d->title), "%s", d->tracks[index].tags.title);
            if (d->mode == MODE_SHUFFLE) {
                shuffle_sync(d);
                if (d->queue_count > 0) qshuffle_sync(d);
            }
            save = true;
        } else {
            snprintf(d->error, sizeof(d->error), "bad track index");
        }
    } else if (strncmp(line, "play_path ", 10) == 0) {
        const char * path = line + 10;
        struct stat pst;
        if (path[0] && stat(path, &pst) == 0 && S_ISREG(pst.st_mode)) {
            int index = -1;
            for (int i = 0; i < d->total; i++) {
                if (strcmp(d->tracks[i].path, path) == 0) { index = i; break; }
            }
            if (index < 0 && d->total < d->capacity) {
                index = d->total;
                shelf_track_t * tr = &d->tracks[index];
                memset(tr, 0, sizeof(*tr));
                if (snprintf(tr->path, sizeof(tr->path), "%s", path) < (int) sizeof(tr->path)) {
                    tr->size = (uint64_t) pst.st_size;
                    tr->mtime = (int64_t) pst.st_mtime;
                    path_format_name(path, tr->format);
                    shelf_tags_read(path, &tr->tags);
                    if (!tr->tags.title[0]) {
                        const char * base = strrchr(path, '/');
                        base = base ? base + 1 : path;
                        snprintf(tr->tags.title, sizeof(tr->tags.title), "%s", base);
                        char * dot = strrchr(tr->tags.title, '.');
                        if (dot && dot != tr->tags.title) *dot = '\0';
                    }
                    d->total++;
                    save_list = true;
                } else {
                    index = -1;
                }
            }
            if (index >= 0) {
                d->stream_mode = false;
                queue_drop_locked(d);
                save_queue = true;
                d->track = index;
                d->state = SHELF_AUDIO_PLAYING;
                d->generation++;
                d->seek_req = 0;
                d->resume_pending = 0;
                d->resume_ms = 0;
                d->position_ms = 0;
                d->duration_ms = d->tracks[index].tags.duration_ms;
                snprintf(d->title, sizeof(d->title), "%s", d->tracks[index].tags.title);
                save = true;
            } else {
                snprintf(d->error, sizeof(d->error), "path queue full");
            }
        } else {
            snprintf(d->error, sizeof(d->error), "file not found");
        }
    } else if (strcmp(line, "queue_load") == 0) {
        if (queue_load_file_locked(d)) {
            save = true;
            save_queue = true;
        }
    } else if (strcmp(line, "queue_replace_play") == 0) {
        if (queue_load_file_locked(d) && d->queue_count > 0) {
            int index = d->queue[0];
            if (index >= 0 && index < d->total) {
                d->stream_mode = false;
                d->qpos = 0;
                d->track = index;
                d->state = SHELF_AUDIO_PLAYING;
                d->generation++;
                d->seek_req = 0;
                d->resume_pending = 0;
                d->resume_ms = 0;
                d->position_ms = 0;
                d->duration_ms = d->tracks[index].tags.duration_ms;
                snprintf(d->title, sizeof(d->title), "%s", d->tracks[index].tags.title);
                if (d->mode == MODE_SHUFFLE) {
                    shuffle_sync(d);
                    qshuffle_sync(d);
                }
            }
            save = true;
            save_queue = true;
        }
    } else if (strcmp(line, "queue_restore") == 0) {
        if (queue_load_saved_locked(d)) {
            save = true;
            save_queue = true;
        }
    } else if (strncmp(line, "queue_play ", 11) == 0) {
        int pos = atoi(line + 11);
        if (d->queue_count > 0 && pos >= 0 && pos < d->queue_count) {
            int index = d->queue[pos];
            if (index >= 0 && index < d->total) {
                d->stream_mode = false;
                d->qpos = pos;
                d->track = index;
                d->state = SHELF_AUDIO_PLAYING;
                d->generation++;
                d->seek_req = 0;
                d->resume_pending = 0;
                d->resume_ms = 0;
                d->position_ms = 0;
                d->duration_ms = d->tracks[index].tags.duration_ms;
                snprintf(d->title, sizeof(d->title), "%s", d->tracks[index].tags.title);
                if (d->mode == MODE_SHUFFLE) {
                    shuffle_sync(d);
                    qshuffle_sync(d);
                }
                save = true;
            }
        } else {
            snprintf(d->error, sizeof(d->error), "bad queue index");
        }
    } else if (strncmp(line, "queue_remove ", 13) == 0) {
        int pos = atoi(line + 13);
        if (d->queue_count > 0 && pos >= 0 && pos < d->queue_count) {
            for (int i = pos; i + 1 < d->queue_count; i++)
                d->queue[i] = d->queue[i + 1];
            d->queue_count--;
            if (d->queue_count == 0) {
                queue_drop_locked(d);
                d->state = SHELF_AUDIO_STOPPED;
                d->generation++;
                d->seek_req = 0;
                d->position_ms = 0;
                d->resume_pending = 0;
                d->resume_ms = 0;
            } else if (pos < d->qpos) {
                d->qpos--;
            } else if (pos == d->qpos) {
                if (d->qpos >= d->queue_count) d->qpos = d->queue_count - 1;
                int index = d->queue[d->qpos];
                if (index >= 0 && index < d->total) {
                    d->track = index;
                    d->generation++;
                    d->seek_req = 0;
                    d->resume_pending = 0;
                    d->resume_ms = 0;
                    d->position_ms = 0;
                    d->duration_ms = d->tracks[index].tags.duration_ms;
                    snprintf(d->title, sizeof(d->title), "%s", d->tracks[index].tags.title);
                }
            }
            if (d->queue_count > 0 && d->mode == MODE_SHUFFLE) qshuffle_build(d, -1);
            save = true;
            save_queue = true;
        }
    } else if (strncmp(line, "queue_move ", 11) == 0) {
        int from = -1, to = -1;
        if (sscanf(line + 11, "%d %d", &from, &to) == 2 &&
            d->queue_count > 1 &&
            from >= 0 && from < d->queue_count &&
            to >= 0 && to < d->queue_count && from != to) {
            int moved = d->queue[from];
            if (from < to) {
                for (int i = from; i < to; i++) d->queue[i] = d->queue[i + 1];
            } else {
                for (int i = from; i > to; i--) d->queue[i] = d->queue[i - 1];
            }
            d->queue[to] = moved;
            if (d->qpos == from) d->qpos = to;
            else if (from < d->qpos && to >= d->qpos) d->qpos--;
            else if (from > d->qpos && to <= d->qpos) d->qpos++;
            if (d->mode == MODE_SHUFFLE) qshuffle_build(d, -1);
            save = true;
            save_queue = true;
            shelf_log("queue_move %d -> %d (qpos=%d)", from, to, d->qpos);
        }
    } else if (strcmp(line, "queue_insert_next") == 0 ||
               strcmp(line, "queue_append_req") == 0) {
        bool ins_next = (strcmp(line, "queue_insert_next") == 0);
        bool started = false;
        if (queue_merge_req_locked(d, ins_next, &started)) {
            save = true;
            save_queue = true;
            shelf_log("queue %s -> count=%d (started=%d)",
                      ins_next ? "insert_next" : "append", d->queue_count, started ? 1 : 0);
        }
    } else if (strcmp(line, "queue_clear") == 0) {
        queue_drop_locked(d);
        d->state = SHELF_AUDIO_STOPPED;
        d->generation++;
        d->seek_req = 0;
        d->position_ms = 0;
        d->resume_pending = 0;
        d->resume_ms = 0;
        save = true;
        save_queue = true;
    } else if (strcmp(line, "toggle") == 0) {
        if (d->state == SHELF_AUDIO_STOPPED) {
            if (d->total > 0) {
                d->state = SHELF_AUDIO_PLAYING;
                d->generation++;
                d->seek_req = 0;
                save = true;
            }
        } else if (d->state == SHELF_AUDIO_PLAYING) {
            d->state = SHELF_AUDIO_PAUSED;
            save = true;
        } else {
            d->state = SHELF_AUDIO_PLAYING;
            save = true;
        }
    } else if (strcmp(line, "pause") == 0) {
        if (d->state == SHELF_AUDIO_PLAYING) {
            d->state = SHELF_AUDIO_PAUSED;
            save = true;
        }
    } else if (strcmp(line, "resume") == 0) {
        if (d->state == SHELF_AUDIO_PAUSED) {
            d->state = SHELF_AUDIO_PLAYING;
            save = true;
        }
    } else if (strcmp(line, "stop") == 0) {
        d->stream_mode = false;
        d->state = SHELF_AUDIO_STOPPED;
        d->generation++;
        d->seek_req = 0;
        d->position_ms = 0;
        d->resume_pending = 0;
        d->resume_ms = 0;
        save = true;
    } else if (strcmp(line, "next") == 0 || strcmp(line, "prev") == 0) {
        if (d->total > 0) {
            d->stream_mode = false;
            int delta = strcmp(line, "next") == 0 ? 1 : -1;
            d->track = manual_step(d, delta);
            d->generation++;
            d->seek_req = 0;
            d->resume_pending = 0;
            d->resume_ms = 0;
            d->position_ms = 0;
            d->duration_ms = d->tracks[d->track].tags.duration_ms;
            snprintf(d->title, sizeof(d->title), "%s", d->tracks[d->track].tags.title);
            if (d->state == SHELF_AUDIO_STOPPED) d->state = SHELF_AUDIO_PLAYING;
            save = true;
        }
    } else if (strncmp(line, "seek ", 5) == 0 || strncmp(line, "seek_rel ", 9) == 0) {
        long long ms = atoll(line + (line[4] == '_' ? 9 : 5));
        if (d->state != SHELF_AUDIO_STOPPED) {
            long long cur = (long long) d->position_ms;
            if (line[4] == '_') ms = cur + ms;
            if (ms < 0) ms = 0;
            uint64_t target = (uint64_t) ms;
            if (d->duration_ms && target > d->duration_ms) target = d->duration_ms;
            if (d->resume_pending && d->state == SHELF_AUDIO_PAUSED) {
                d->resume_ms = target;
                d->position_ms = target;
                d->seek_req = 0;
            } else {
                d->seek_req = 1;
                d->seek_ms = target;
                d->position_ms = target;
            }
            save = true;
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
                if (d->queue_count > 0) qshuffle_build(d, -1);
            } else {
                free(d->shuffle_order);
                d->shuffle_order = NULL;
                d->shuffle_pos = 0;
                d->shuffle_len = 0;
                qshuffle_drop(d);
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
            d->rgain_rev++;
            d->error[0] = '\0';
            save = true;
        }
    } else if (strncmp(line, "set_rgain_preamp ", 17) == 0) {
        float v = strtof(line + 17, NULL);
        if (v < -12.0f) v = -12.0f;
        if (v > 12.0f) v = 12.0f;
        d->rgain_preamp = v;
        d->rgain_rev++;
        save = true;
    } else if (strncmp(line, "set_rgain_untagged ", 19) == 0) {
        float v = strtof(line + 19, NULL);
        if (v < -12.0f) v = -12.0f;
        if (v > 6.0f) v = 6.0f;
        d->rgain_untagged = v;
        d->rgain_rev++;
        save = true;
    } else if (strncmp(line, "set_rgain_clip ", 15) == 0) {
        d->rgain_clip = atoi(line + 15) != 0;
        d->rgain_rev++;
        save = true;
    } else if (strcmp(line, "rescan") == 0 || strcmp(line, "rescan_full") == 0) {
        bool deep = true;
        d->rescan_queued = true;
        if (deep) d->rescan_force_deep = true;
        if (strcmp(line, "rescan_full") == 0) {
            d->major_scan = 1;
            d->scanning = 1;
        }
        d->error[0] = '\0';
    } else if (strcmp(line, "quit") == 0) {
        d->quit = 1;
        d->generation++;
        d->seek_req = 0;
        save = true;
    } else {
        snprintf(d->error, sizeof(d->error), "unknown command");
    }
    pthread_cond_broadcast(&d->cond);
    pthread_mutex_unlock(&d->lock);
    if (save_queue) write_queue(d);
    if (save_list) write_list(d);
    if (save) save_config(d);
    write_state(d);
}

static void restore_session_locked(daemon_t * d)
{
    if (!d->tracks || d->total <= 0) return;
    if (d->state != SHELF_AUDIO_STOPPED || d->played_this_boot) return;
    int restore_idx = -1, fallback_idx = -1;
    if (d->saved_path[0]) {
        for (int i = 0; i < d->total; i++) {
            if (strcmp(d->tracks[i].path, d->saved_path) != 0) continue;
            if (fallback_idx < 0) fallback_idx = i;
            if (d->tracks[i].start_ms == d->saved_start_ms) {
                restore_idx = i;
                break;
            }
        }
        if (restore_idx < 0) restore_idx = fallback_idx;
    }
    if (restore_idx >= 0) {
        const shelf_track_t * tr = &d->tracks[restore_idx];
        d->track = restore_idx;
        d->duration_ms = tr->tags.duration_ms;
        snprintf(d->title, sizeof(d->title), "%s", tr->tags.title);
        uint64_t pos = d->saved_pos_ms;
        if (d->duration_ms && pos > d->duration_ms) pos = d->duration_ms;
        if (pos > 0) {
            d->state = SHELF_AUDIO_PAUSED;
            d->position_ms = pos;
            d->resume_pending = 1;
            d->resume_ms = pos;
        } else {
            d->state = SHELF_AUDIO_STOPPED;
            d->position_ms = 0;
        }
        shelf_log("session: restore track %d (%s) at %llu ms%s", restore_idx,
                  tr->tags.title, (unsigned long long) pos,
                  pos > 0 ? " (paused)" : "");
    }
}

static void scan_progress_cb(int done, int total, bool major, void * user)
{
    daemon_t * d = (daemon_t *) user;
    if (!d) return;
    pthread_mutex_lock(&d->lock);
    d->scanning = 1;
    if (major) d->major_scan = 1;
    d->scan_done = done;
    d->scan_total = total;
    pthread_mutex_unlock(&d->lock);
    write_state(d);
}

static void * scan_thread_fn(void * arg)
{
    daemon_t * d = (daemon_t *) arg;
    (void) nice(5);

    for (;;) {
        pthread_mutex_lock(&d->lock);
        if (d->quit) {
            d->scan_busy = false;
            d->scanning = 0;
            d->major_scan = 0;
            pthread_mutex_unlock(&d->lock);
            return NULL;
        }
        bool force_deep = d->rescan_force_deep;
        uint32_t prev_rev = d->db_rev;
        d->rescan_queued = false;
        d->rescan_force_deep = false;
        if (d->major_scan || d->tracks == NULL || d->total == 0)
            d->scanning = 1;
        pthread_mutex_unlock(&d->lock);

        shelf_library_t next_lib;
        memset(&next_lib, 0, sizeof(next_lib));
        bool changed = false;
        bool major = false;
        uint32_t new_rev = prev_rev;
        if (!shelf_library_scan_ex(&next_lib, force_deep, prev_rev,
                                   scan_progress_cb, d, &changed, &major, &new_rev)) {
            shelf_log("library scan incomplete (out of memory)");
        }

        bool need_list = false;
        pthread_mutex_lock(&d->lock);
        bool initial_empty = (d->tracks == NULL || d->total == 0);
        if (changed || initial_empty) {
            /* Preserve currently playing track by path if active. */
            char cur_path[SHELF_PATH_LEN] = "";
            uint64_t cur_start = 0;
            bool had_cur = (d->tracks && d->track >= 0 && d->track < d->total);
            if (had_cur) {
                snprintf(cur_path, sizeof(cur_path), "%s", d->tracks[d->track].path);
                cur_start = d->tracks[d->track].start_ms;
            }
            /* Grow capacity by +64 headroom for ad-hoc play_path entries. */
            int ncap = next_lib.count + 64;
            shelf_track_t * grown = (shelf_track_t *) realloc(
                next_lib.tracks, (size_t) ncap * sizeof(*grown));
            if (grown) {
                next_lib.tracks = grown;
                memset(grown + next_lib.count, 0, 64 * sizeof(*grown));
            } else {
                ncap = next_lib.count;
            }

            /* Remap active queue indices by path so playback queue survives rescan! */
            if (d->queue && d->queue_count > 0 && d->tracks && d->total > 0 && next_lib.tracks) {
                int * new_q = (int *) malloc((size_t) d->queue_count * sizeof(int));
                if (new_q) {
                    int nq = 0, new_qpos = 0;
                    for (int qi = 0; qi < d->queue_count; qi++) {
                        int old_idx = d->queue[qi];
                        if (old_idx < 0 || old_idx >= d->total) continue;
                        const char * qp = d->tracks[old_idx].path;
                        uint64_t qs = d->tracks[old_idx].start_ms;
                        for (int j = 0; j < next_lib.count; j++) {
                            if (strcmp(next_lib.tracks[j].path, qp) == 0 &&
                                next_lib.tracks[j].start_ms == qs) {
                                if (qi == d->qpos) new_qpos = nq;
                                new_q[nq++] = j;
                                break;
                            }
                        }
                    }
                    free(d->queue);
                    d->queue = nq > 0 ? new_q : NULL;
                    if (nq == 0) free(new_q);
                    d->queue_count = nq;
                    d->qpos = new_qpos;
                }
            }

            free(d->tracks);
            d->tracks = next_lib.tracks;
            d->total = next_lib.count;
            d->capacity = ncap;
            d->db_rev = new_rev ? new_rev : (d->db_rev + 1u);

            if (had_cur && cur_path[0]) {
                int found = -1;
                for (int j = 0; j < d->total; j++) {
                    if (strcmp(d->tracks[j].path, cur_path) == 0 &&
                        d->tracks[j].start_ms == cur_start) {
                        found = j;
                        break;
                    }
                }
                if (found >= 0) {
                    d->track = found;
                } else {
                    d->track = 0;
                    if (d->state != SHELF_AUDIO_STOPPED && !d->stream_mode) {
                        d->state = SHELF_AUDIO_STOPPED;
                        d->generation++;
                    }
                }
            } else {
                d->track = 0;
                restore_session_locked(d);
            }

            if (d->mode == MODE_SHUFFLE) {
                shuffle_build(d);
                if (d->queue_count > 0) qshuffle_build(d, -1);
            }
            if (d->state != SHELF_AUDIO_STOPPED)
                pthread_cond_broadcast(&d->cond);
            need_list = true;
        } else {
            shelf_library_free(&next_lib);
            if (new_rev > d->db_rev) d->db_rev = new_rev;
        }

        bool more = d->rescan_queued && !d->quit;
        if (!more) {
            d->scanning = 0;
            d->major_scan = 0;
            d->scan_done = d->scan_total;
            d->scan_busy = false;
        }
        pthread_mutex_unlock(&d->lock);

        if (need_list) write_list(d);
        write_state(d);
        if (!more) return NULL;
    }
}

static void launch_scan_locked(daemon_t * d, bool force_deep)
{
    if (d->scan_busy) {
        d->rescan_queued = true;
        if (force_deep) d->rescan_force_deep = true;
        return;
    }
    d->scan_busy = true;
    d->rescan_force_deep = force_deep;
    if (d->major_scan || d->tracks == NULL || d->total == 0)
        d->scanning = 1;
    pthread_t th;
    pthread_attr_t attr;
    pthread_attr_init(&attr);
    pthread_attr_setdetachstate(&attr, PTHREAD_CREATE_DETACHED);
    pthread_attr_setstacksize(&attr, 512 * 1024);
    if (pthread_create(&th, &attr, scan_thread_fn, d) != 0) {
        d->scan_busy = false;
        d->scanning = 0;
        d->major_scan = 0;
    }
    pthread_attr_destroy(&attr);
}

int main(void)
{
    signal(SIGPIPE, SIG_IGN);
    shelf_crash_install("shelf-musicd");
    srand((unsigned int) time(NULL) ^ (unsigned int) getpid());

    daemon_t d;
    memset(&d, 0, sizeof(d));
    d.played_this_boot = played_marker_valid();
    pthread_mutex_init(&d.lock, NULL);
    pthread_cond_init(&d.cond, NULL);
    d.state = SHELF_AUDIO_STOPPED;
    d.mode = MODE_REPEAT_ALL;
    d.rgain = RGAIN_OFF;
    d.rgain_preamp = 0.0f;
    d.rgain_untagged = 0.0f;
    d.rgain_clip = true;

    shelf_log("=== shelf-musicd starting (root=%s)", shelf_root());
    load_config(&d);

    unlink(SHELFD_LIST);
    unlink(SHELFD_QUEUE);
    unlink(SHELFD_QUEUE_REQ);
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

    pthread_t worker;
    if (pthread_create(&worker, NULL, play_thread, &d) != 0) {
        shelf_log("pthread_create failed");
        close(fifo);
        return 1;
    }

    /* Fast boot: mount existing music.sdb in milliseconds so Music & Widgets
     * are immediately usable, then run directory-pruned incremental scan in
     * background. On first boot (no music.sdb), launch major scan in parallel
     * with OOBE. */
    shelf_library_t fast_lib;
    memset(&fast_lib, 0, sizeof(fast_lib));
    uint32_t fast_rev = 0;
    if (shelf_library_load_fast(&fast_lib, &fast_rev)) {
        pthread_mutex_lock(&d.lock);
        int ncap = fast_lib.count + 64;
        shelf_track_t * grown = (shelf_track_t *) realloc(
            fast_lib.tracks, (size_t) ncap * sizeof(*grown));
        if (grown) {
            fast_lib.tracks = grown;
            memset(grown + fast_lib.count, 0, 64 * sizeof(*grown));
        } else {
            ncap = fast_lib.count;
        }
        d.tracks = fast_lib.tracks;
        d.total = fast_lib.count;
        d.capacity = ncap;
        d.db_rev = fast_rev ? fast_rev : 1u;
        d.track = 0;
        restore_session_locked(&d);
        if (d.mode == MODE_SHUFFLE) shuffle_build(&d);
        if (d.state != SHELF_AUDIO_STOPPED)
            pthread_cond_broadcast(&d.cond);
        d.major_scan = 0;
        launch_scan_locked(&d, false);
        pthread_mutex_unlock(&d.lock);
        write_list(&d);
        write_state(&d);
    } else {
        pthread_mutex_lock(&d.lock);
        d.scanning = 1;
        d.major_scan = 1;
        d.scan_done = 0;
        d.scan_total = 0;
        launch_scan_locked(&d, false);
        pthread_mutex_unlock(&d.lock);
        write_state(&d);
    }

    char pending[2048];
    size_t pending_len = 0;
    uint64_t last_state = monotonic_ms();
    uint64_t last_session_save = last_state;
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
        if (!quit && d.rescan_queued && !d.scan_busy)
            launch_scan_locked(&d, d.rescan_force_deep);
        pthread_mutex_unlock(&d.lock);
        if (quit) break;

        uint64_t now = monotonic_ms();
        if (now - last_state >= 150) {
            write_state(&d);
            last_state = now;
        }
        if (now - last_session_save >= 10000) {
            int playing;
            pthread_mutex_lock(&d.lock);
            playing = d.state == SHELF_AUDIO_PLAYING;
            pthread_mutex_unlock(&d.lock);
            if (playing) save_config(&d);
            last_session_save = now;
        }
    }

    pthread_mutex_lock(&d.lock);
    d.quit = 1;
    d.state = SHELF_AUDIO_STOPPED;
    d.generation++;
    pthread_cond_broadcast(&d.cond);
    pthread_mutex_unlock(&d.lock);
    pthread_join(worker, NULL);
    for (int w = 0; w < 50; w++) {
        pthread_mutex_lock(&d.lock);
        bool busy = d.scan_busy;
        pthread_mutex_unlock(&d.lock);
        if (!busy) break;
        usleep(20000);
    }
    close(fifo);
    unlink(SHELFD_FIFO);
    free(d.shuffle_order);
    free(d.qshuffle_order);
    free(d.queue);
    free(d.tracks);
    shelf_log("shelf-musicd exited");
    return 0;
}
