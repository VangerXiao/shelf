#define _GNU_SOURCE
#include "shelf_media.h"
#include "shelf.h"
#include "shelf_audio.h"
#include "shelf_airplay.h"
#include "shelf_bt.h"
#include "shelf_dlna.h"
#include "shelf_http.h"
#include "shelf_image.h"
#include "cjson/cJSON.h"

#include <ctype.h>
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <sys/un.h>
#include <unistd.h>

#define MEDIA_SOCK_PATH   "/tmp/shelf-media.sock"
#define MEDIA_ART_DIR     "/tmp/media_art"
#define MEDIA_MAX_QUEUE   128
#define MEDIA_READY_BYTES (128u * 1024u)

static pthread_mutex_t g_lock = PTHREAD_MUTEX_INITIALIZER;
static shelf_media_state_t g_st;
static shelf_media_track_t g_queue[MEDIA_MAX_QUEUE];
static int g_queue_count;
static int g_queue_index;
static char g_cookie[1024];
static char g_api_base[256];
static char g_quality[32] = "exhigh";
static unsigned int g_gen;
static volatile bool g_cancel = false;
static bool g_audio_seen_playing;
static bool g_external_mode; /* true when driven by an external ELF over MEDIA_SOCK_PATH */
static int g_ext_client_fd = -1;

static pthread_t g_sock_thread;
static bool g_sock_started;
static atomic_bool g_sock_run = false;
static int g_listen_fd = -1;

static const char * media_cache_dir(void)
{
    static char dir[512];
    shelf_path(dir, sizeof(dir), "/data/media_cache");
    return dir;
}

static void media_clean_dir(const char * dir, const char * prefix, const char * keep1, const char * keep2)
{
    DIR * d = opendir(dir);
    if (!d) return;
    size_t plen = strlen(prefix);
    struct dirent * ent;
    while ((ent = readdir(d)) != NULL) {
        if (strncmp(ent->d_name, prefix, plen) != 0) continue;
        char full[640];
        snprintf(full, sizeof(full), "%s/%s", dir, ent->d_name);
        if (keep1 && keep1[0] && strcmp(full, keep1) == 0) continue;
        if (keep2 && keep2[0] && strcmp(full, keep2) == 0) continue;
        unlink(full);
    }
    closedir(d);
}

static const char * media_detect_fmt(const uint8_t * magic, size_t mlen,
                                     const char * ct, const char * url)
{
    if (magic && mlen >= 4) {
        if (memcmp(magic, "fLaC", 4) == 0) return "FLAC";
        if (memcmp(magic, "RIFF", 4) == 0 && mlen >= 12 && memcmp(magic + 8, "WAVE", 4) == 0) return "WAV";
        if (memcmp(magic, "ID3", 3) == 0) return "MP3";
        if (memcmp(magic, "OggS", 4) == 0) return "OGG";
        if (mlen >= 8 && memcmp(magic + 4, "ftyp", 4) == 0) return "M4A";
        if (magic[0] == 0xFF && (magic[1] & 0xF6) == 0xF0) return "AAC";
        if (magic[0] == 0xFF && (magic[1] & 0xE0) == 0xE0) return "MP3";
    }
    if (ct && ct[0]) {
        if (strcasestr(ct, "flac")) return "FLAC";
        if (strcasestr(ct, "mpeg") || strcasestr(ct, "mp3")) return "MP3";
        if (strcasestr(ct, "mp4") || strcasestr(ct, "m4a")) return "M4A";
        if (strcasestr(ct, "wav")) return "WAV";
        if (strcasestr(ct, "ogg")) return "OGG";
    }
    if (url && strcasestr(url, ".flac")) return "FLAC";
    if (url && strcasestr(url, ".m4a")) return "M4A";
    if (url && strcasestr(url, ".wav")) return "WAV";
    return "MP3";
}

static const char * fmt_to_ext(const char * fmt)
{
    if (!fmt) return "mp3";
    if (strcasecmp(fmt, "FLAC") == 0) return "flac";
    if (strcasecmp(fmt, "M4A") == 0) return "m4a";
    if (strcasecmp(fmt, "WAV") == 0) return "wav";
    if (strcasecmp(fmt, "OGG") == 0) return "ogg";
    if (strcasecmp(fmt, "AAC") == 0) return "aac";
    return "mp3";
}

static void media_spawn_worker(void * (*fn)(void *), void * arg)
{
    pthread_t t;
    pthread_attr_t attr;
    pthread_attr_init(&attr);
    pthread_attr_setdetachstate(&attr, PTHREAD_CREATE_DETACHED);
    pthread_attr_setstacksize(&attr, 512u * 1024u);
    if (pthread_create(&t, &attr, fn, arg) != 0) free(arg);
    pthread_attr_destroy(&attr);
}

/* ---------------- NetEase lazy stream & lyric resolution ---------------- */

static int quality_to_br(const char * q)
{
    if (!q || !q[0]) return 320000;
    if (strcmp(q, "lossless") == 0 || strcmp(q, "flac") == 0) return 999000;
    if (strcmp(q, "standard") == 0) return 128000;
    return 320000;
}

static bool resolve_netease_song_url(const char * song_id, const char * cookie,
                                     const char * api_base, const char * quality,
                                     char * out_url, size_t out_cap)
{
    out_url[0] = '\0';
    if (!song_id || !song_id[0]) return false;

    char url[512];
    const char * level = (quality && quality[0]) ? quality : "exhigh";
    if (api_base && api_base[0]) {
        snprintf(url, sizeof(url), "%s/song/url/v1?id=%s&level=%s", api_base, song_id, level);
    } else {
        int br = quality_to_br(level);
        snprintf(url, sizeof(url),
                 "https://music.163.com/api/song/enhance/player/url?ids=[%s]&br=%d",
                 song_id, br);
    }

    char ck_hdr[1100] = "";
    const char * hdrs[5];
    int nh = 0;
    hdrs[nh++] = "Referer: https://music.163.com/";
    if (cookie && cookie[0]) {
        snprintf(ck_hdr, sizeof(ck_hdr), "Cookie: %s; os=pc; appver=2.9.7", cookie);
    } else {
        snprintf(ck_hdr, sizeof(ck_hdr), "Cookie: os=pc; appver=2.9.7");
    }
    hdrs[nh++] = ck_hdr;
    hdrs[nh] = NULL;

    int status = 0;
    char * body = NULL;
    size_t blen = 0;
    if (!shelf_http_call("GET", url, hdrs, NULL, 0, 12000, 256u * 1024u,
                         &status, &body, &blen, NULL, 0) || !body) {
        free(body);
        return false;
    }

    bool ok = false;
    cJSON * root = cJSON_ParseWithLength(body, blen);
    if (root) {
        cJSON * data = cJSON_GetObjectItemCaseSensitive(root, "data");
        cJSON * item = cJSON_IsArray(data) ? cJSON_GetArrayItem(data, 0) : NULL;
        cJSON * u = item ? cJSON_GetObjectItemCaseSensitive(item, "url") : NULL;
        if (cJSON_IsString(u) && u->valuestring && u->valuestring[0]) {
            snprintf(out_url, out_cap, "%s", u->valuestring);
            ok = true;
        }
        cJSON_Delete(root);
    }
    free(body);

    /* Fallback to outer MP3 endpoint for public tracks if API returned null URL. */
    if (!ok && (!api_base || !api_base[0])) {
        snprintf(out_url, out_cap, "https://music.163.com/song/media/outer/url?id=%s.mp3", song_id);
        ok = true;
    }
    return ok;
}

typedef struct {
    unsigned int gen;
    char cover_url[1024];
    char lyric_url[1024];
    char cookie[1024];
} media_assets_job_t;

static void * media_assets_thread(void * arg)
{
    media_assets_job_t * j = (media_assets_job_t *) arg;
    (void) nice(10);
    mkdir(MEDIA_ART_DIR, 0755);

    /* 1. Cover art: download & pre-downscale to <=360x360 PNG in /tmp/media_art */
    if (j->cover_url[0]) {
        char raw[640], final[640];
        snprintf(raw, sizeof(raw), "%s/cov_%u.raw", MEDIA_ART_DIR, j->gen);
        snprintf(final, sizeof(final), "%s/cov_%u.png", MEDIA_ART_DIR, j->gen);
        bool ok = false;
        if (j->cover_url[0] == '/') {
            ok = shelf_image_downscale_to_png(j->cover_url, final, 360);
        } else {
            char ct[64] = "";
            if (strstr(j->cover_url, "music.126.net/") && !strchr(j->cover_url, '?')) {
                char small_url[1088];
                snprintf(small_url, sizeof(small_url), "%s?param=400y400", j->cover_url);
                ok = shelf_http_download(small_url, raw, 4u * 1024u * 1024u,
                                         ct, sizeof(ct), NULL, NULL, &g_cancel);
            }
            if (!ok) {
                ok = shelf_http_download(j->cover_url, raw, 6u * 1024u * 1024u,
                                         ct, sizeof(ct), NULL, NULL, &g_cancel);
            }
            if (ok) ok = shelf_image_downscale_to_png(raw, final, 360);
            unlink(raw);
        }
        if (ok) {
            pthread_mutex_lock(&g_lock);
            bool stale = (g_gen != j->gen) || !g_st.active;
            if (!stale) {
                snprintf(g_st.cover_path, sizeof(g_st.cover_path), "%s", final);
                g_st.seq++;
                shelf_log("media: cover ready %s (gen=%u)", final, j->gen);
            }
            pthread_mutex_unlock(&g_lock);
            if (stale) unlink(final);
            else media_clean_dir(MEDIA_ART_DIR, "cov_", final, NULL);
        }
    }

    /* 2. Lyrics: supports plain .lrc OR NetEase JSON { lrc.lyric, tlyric.lyric } */
    if (j->lyric_url[0] && !g_cancel) {
        char ck_hdr[1150] = "";
        const char * hdrs[4];
        int nh = 0;
        hdrs[nh++] = "Referer: https://music.163.com/";
        if (j->cookie[0]) {
            snprintf(ck_hdr, sizeof(ck_hdr), "Cookie: %s; os=pc; appver=2.9.7", j->cookie);
        } else {
            snprintf(ck_hdr, sizeof(ck_hdr), "Cookie: os=pc; appver=2.9.7");
        }
        hdrs[nh++] = ck_hdr;
        hdrs[nh] = NULL;
        int status = 0;
        char * body = NULL;
        size_t blen = 0;
        if (shelf_http_call("GET", j->lyric_url, hdrs, NULL, 0, 10000, 512u * 1024u,
                            &status, &body, &blen, NULL, 0) && body && blen > 0) {
            char lrc_path[640];
            snprintf(lrc_path, sizeof(lrc_path), "%s/lyr_%u.lrc", MEDIA_ART_DIR, j->gen);
            bool wrote = false;
            const char * p = body;
            while (*p == ' ' || *p == '\t' || *p == '\r' || *p == '\n') p++;
            if (*p == '{') {
                cJSON * root = cJSON_ParseWithLength(p, blen - (size_t) (p - body));
                if (root) {
                    cJSON * lrc_obj = cJSON_GetObjectItemCaseSensitive(root, "lrc");
                    cJSON * tlrc_obj = cJSON_GetObjectItemCaseSensitive(root, "tlyric");
                    cJSON * ltxt = lrc_obj ? cJSON_GetObjectItemCaseSensitive(lrc_obj, "lyric") : NULL;
                    cJSON * ttxt = tlrc_obj ? cJSON_GetObjectItemCaseSensitive(tlrc_obj, "lyric") : NULL;
                    if (cJSON_IsString(ltxt) && ltxt->valuestring && ltxt->valuestring[0]) {
                        FILE * f = fopen(lrc_path, "wb");
                        if (f) {
                            fputs(ltxt->valuestring, f);
                            if (cJSON_IsString(ttxt) && ttxt->valuestring && ttxt->valuestring[0]) {
                                fputc('\n', f);
                                fputs(ttxt->valuestring, f);
                            }
                            fclose(f);
                            wrote = true;
                        }
                    }
                    cJSON_Delete(root);
                }
            } else {
                FILE * f = fopen(lrc_path, "wb");
                if (f) {
                    fwrite(body, 1, blen, f);
                    fclose(f);
                    wrote = true;
                }
            }
            if (wrote) {
                pthread_mutex_lock(&g_lock);
                bool stale = (g_gen != j->gen) || !g_st.active;
                if (!stale) {
                    snprintf(g_st.lrc_path, sizeof(g_st.lrc_path), "%s", lrc_path);
                    g_st.seq++;
                    shelf_log("media: lyrics ready %s (gen=%u)", lrc_path, j->gen);
                }
                pthread_mutex_unlock(&g_lock);
                if (stale) unlink(lrc_path);
                else media_clean_dir(MEDIA_ART_DIR, "lyr_", lrc_path, NULL);
            } else {
                shelf_log("media: lyrics empty for %.100s (status=%d, len=%zu)",
                          j->lyric_url, status, blen);
            }
        }
        free(body);
    }

    free(j);
    return NULL;
}

typedef struct {
    unsigned int gen;
    shelf_media_track_t track;
    char cookie[1024];
    char api_base[256];
    char quality[32];
} media_play_job_t;

typedef struct {
    media_play_job_t * job;
    char stream_path[640];
    char done_path[640];
    bool started;
} media_stream_ctx_t;

static void media_stream_on_ready(const char * ct, uint64_t cl,
                                  const uint8_t * magic, size_t mlen, void * ud)
{
    media_stream_ctx_t * ctx = (media_stream_ctx_t *) ud;
    if (!ctx || !ctx->job) return;
    unsigned int gen = ctx->job->gen;

    pthread_mutex_lock(&g_lock);
    bool stale = (g_gen != gen) || !g_st.active;
    if (!stale) {
        const char * fmt = media_detect_fmt(magic, mlen, ct, ctx->job->track.stream_url);
        snprintf(g_st.format, sizeof(g_st.format), "%s", fmt);
        g_st.buffering = false;
        g_st.playing = true;
        g_st.paused = false;
        g_st.seq++;
    }
    pthread_mutex_unlock(&g_lock);
    if (stale) return;

    shelf_bt_dac_suspend_audio();
    shelf_dlna_suspend_audio();
    shelf_airplay_suspend_audio();
    if (shelf_audio_command("play_stream %s|%s|%llu",
                            ctx->stream_path, ctx->done_path,
                            (unsigned long long) cl) == 0) {
        ctx->started = true;
        shelf_log("media: progressive play started %s (fmt=%s, len=%llu, gen=%u)",
                  ctx->stream_path, g_st.format, (unsigned long long) cl, gen);
    }
}

static void * media_play_thread(void * arg)
{
    media_play_job_t * job = (media_play_job_t *) arg;
    (void) nice(10);

    char resolved[1024] = "";
    if (strncmp(job->track.stream_url, "netease://", 10) == 0) {
        const char * sid = job->track.stream_url + 10;
        if (!resolve_netease_song_url(sid, job->cookie, job->api_base, job->quality,
                                      resolved, sizeof(resolved))) {
            shelf_log("media: failed to resolve netease song %s", sid);
            pthread_mutex_lock(&g_lock);
            if (g_gen == job->gen) {
                g_st.buffering = false;
                g_st.playing = false;
                g_st.seq++;
            }
            pthread_mutex_unlock(&g_lock);
            free(job);
            return NULL;
        }
        /* Default lyric endpoint if none specified */
        if (!job->track.lyric_url[0]) {
            if (job->api_base[0])
                snprintf(job->track.lyric_url, sizeof(job->track.lyric_url),
                         "%s/lyric?id=%s", job->api_base, sid);
            else
                snprintf(job->track.lyric_url, sizeof(job->track.lyric_url),
                         "https://music.163.com/api/song/lyric?id=%s&lv=1&tv=1", sid);
        }
    } else {
        snprintf(resolved, sizeof(resolved), "%s", job->track.stream_url);
    }

    if (!resolved[0] || g_cancel) {
        free(job);
        return NULL;
    }

    /* Start cover + lyrics fetch immediately in parallel with audio buffering so
     * WPS displays artwork and synced lyrics without delay. */
    media_assets_job_t * aj = (media_assets_job_t *) calloc(1, sizeof(*aj));
    if (aj) {
        aj->gen = job->gen;
        snprintf(aj->cover_url, sizeof(aj->cover_url), "%s", job->track.cover_url);
        snprintf(aj->lyric_url, sizeof(aj->lyric_url), "%s", job->track.lyric_url);
        snprintf(aj->cookie, sizeof(aj->cookie), "%s", job->cookie);
        media_spawn_worker(media_assets_thread, aj);
    }

    mkdir(media_cache_dir(), 0755);
    const char * init_fmt = media_detect_fmt(NULL, 0, NULL, resolved);
    const char * ext = fmt_to_ext(init_fmt);

    media_stream_ctx_t ctx;
    memset(&ctx, 0, sizeof(ctx));
    ctx.job = job;
    snprintf(ctx.stream_path, sizeof(ctx.stream_path), "%s/m_%u.%s",
             media_cache_dir(), job->gen, ext);
    snprintf(ctx.done_path, sizeof(ctx.done_path), "%s/m_%u.done",
             media_cache_dir(), job->gen);
    unlink(ctx.done_path);
    media_clean_dir(media_cache_dir(), "m_", ctx.stream_path, ctx.done_path);

    shelf_log("media: streaming %.120s (gen=%u)", resolved, job->gen);
    bool ok = shelf_http_stream_to_file(resolved, ctx.stream_path,
                                        256u * 1024u * 1024u,
                                        MEDIA_READY_BYTES,
                                        media_stream_on_ready, &ctx,
                                        &g_cancel);

    int dfd = open(ctx.done_path, O_CREAT | O_WRONLY | O_TRUNC, 0644);
    if (dfd >= 0) close(dfd);

    if (!ok && !ctx.started) {
        pthread_mutex_lock(&g_lock);
        if (g_gen == job->gen) {
            g_st.buffering = false;
            g_st.playing = false;
            g_st.seq++;
        }
        pthread_mutex_unlock(&g_lock);
        unlink(ctx.stream_path);
        unlink(ctx.done_path);
    }

    pthread_mutex_lock(&g_lock);
    bool stale = (g_gen != job->gen);
    pthread_mutex_unlock(&g_lock);
    if (stale) {
        unlink(ctx.stream_path);
        unlink(ctx.done_path);
    }

    free(job);
    return NULL;
}

static void media_start_index_locked(int idx)
{
    if (idx < 0 || idx >= g_queue_count) return;
    g_cancel = true;
    unsigned int gen = ++g_gen;
    g_cancel = false;
    g_queue_index = idx;
    g_audio_seen_playing = false;
    g_external_mode = false;

    const shelf_media_track_t * tr = &g_queue[idx];
    g_st.active = true;
    g_st.playing = true;
    g_st.paused = false;
    g_st.buffering = true;
    snprintf(g_st.title, sizeof(g_st.title), "%s", tr->title[0] ? tr->title : "在线音频");
    snprintf(g_st.artist, sizeof(g_st.artist), "%s", tr->artist);
    snprintf(g_st.album, sizeof(g_st.album), "%s", tr->album);
    snprintf(g_st.format, sizeof(g_st.format), "%s", tr->format[0] ? tr->format : "STREAM");
    g_st.cover_path[0] = '\0';
    g_st.lrc_path[0] = '\0';
    g_st.position_ms = 0;
    g_st.duration_ms = tr->duration_ms;
    g_st.caps = SHELF_MEDIA_CAP_PLAY_PAUSE | SHELF_MEDIA_CAP_SEEK |
                (g_queue_count > 1 ? (SHELF_MEDIA_CAP_NEXT | SHELF_MEDIA_CAP_PREV) : 0);
    g_st.queue_index = idx;
    g_st.queue_count = g_queue_count;
    g_st.seq++;

    media_play_job_t * job = (media_play_job_t *) calloc(1, sizeof(*job));
    if (job) {
        job->gen = gen;
        job->track = *tr;
        snprintf(job->cookie, sizeof(job->cookie), "%s", g_cookie);
        snprintf(job->api_base, sizeof(job->api_base), "%s", g_api_base);
        snprintf(job->quality, sizeof(job->quality), "%s", g_quality);
        media_spawn_worker(media_play_thread, job);
    }
}

/* ---------------- External Native ELF MediaSession Socket ---------------- */

static void ext_send_cmd(const char * cmd)
{
    pthread_mutex_lock(&g_lock);
    int fd = g_ext_client_fd;
    pthread_mutex_unlock(&g_lock);
    if (fd >= 0 && cmd && cmd[0]) {
        (void) send(fd, cmd, strlen(cmd), MSG_NOSIGNAL | MSG_DONTWAIT);
    }
}

static void handle_ext_line(int cfd, char * line)
{
    size_t n = strlen(line);
    while (n > 0 && (line[n - 1] == '\r' || line[n - 1] == '\n')) line[--n] = '\0';
    if (!line[0]) return;

    if (strncmp(line, "register ", 9) == 0) {
        cJSON * j = cJSON_Parse(line + 9);
        if (!j) return;
        shelf_bt_dac_suspend_audio();
        shelf_dlna_suspend_audio();
        shelf_airplay_suspend_audio();
        shelf_audio_command("stop");
        pthread_mutex_lock(&g_lock);
        g_cancel = true;
        ++g_gen;
        g_external_mode = true;
        g_ext_client_fd = cfd;
        g_st.active = true;
        g_st.playing = true;
        g_st.paused = false;
        g_st.buffering = false;
        g_st.caps = SHELF_MEDIA_CAP_PLAY_PAUSE | SHELF_MEDIA_CAP_NEXT | SHELF_MEDIA_CAP_PREV;
        cJSON * v;
        if ((v = cJSON_GetObjectItemCaseSensitive(j, "app")) && cJSON_IsString(v))
            snprintf(g_st.app_id, sizeof(g_st.app_id), "%s", v->valuestring);
        if ((v = cJSON_GetObjectItemCaseSensitive(j, "badge")) && cJSON_IsString(v))
            snprintf(g_st.badge, sizeof(g_st.badge), "%s", v->valuestring);
        if ((v = cJSON_GetObjectItemCaseSensitive(j, "color")) && cJSON_IsNumber(v))
            g_st.badge_color = (uint32_t) v->valuedouble;
        g_st.seq++;
        pthread_mutex_unlock(&g_lock);
        cJSON_Delete(j);
    } else if (strncmp(line, "meta ", 5) == 0) {
        cJSON * j = cJSON_Parse(line + 5);
        if (!j) return;
        pthread_mutex_lock(&g_lock);
        cJSON * v;
        if ((v = cJSON_GetObjectItemCaseSensitive(j, "title")) && cJSON_IsString(v))
            snprintf(g_st.title, sizeof(g_st.title), "%s", v->valuestring);
        if ((v = cJSON_GetObjectItemCaseSensitive(j, "artist")) && cJSON_IsString(v))
            snprintf(g_st.artist, sizeof(g_st.artist), "%s", v->valuestring);
        if ((v = cJSON_GetObjectItemCaseSensitive(j, "album")) && cJSON_IsString(v))
            snprintf(g_st.album, sizeof(g_st.album), "%s", v->valuestring);
        if ((v = cJSON_GetObjectItemCaseSensitive(j, "cover")) && cJSON_IsString(v))
            snprintf(g_st.cover_path, sizeof(g_st.cover_path), "%s", v->valuestring);
        if ((v = cJSON_GetObjectItemCaseSensitive(j, "lrc")) && cJSON_IsString(v))
            snprintf(g_st.lrc_path, sizeof(g_st.lrc_path), "%s", v->valuestring);
        if ((v = cJSON_GetObjectItemCaseSensitive(j, "playing")) && cJSON_IsBool(v)) {
            g_st.playing = cJSON_IsTrue(v);
            g_st.paused = !g_st.playing;
        }
        if ((v = cJSON_GetObjectItemCaseSensitive(j, "pos_ms")) && cJSON_IsNumber(v))
            g_st.position_ms = (uint64_t) v->valuedouble;
        if ((v = cJSON_GetObjectItemCaseSensitive(j, "dur_ms")) && cJSON_IsNumber(v))
            g_st.duration_ms = (uint64_t) v->valuedouble;
        g_st.seq++;
        pthread_mutex_unlock(&g_lock);
        cJSON_Delete(j);
    } else if (strcmp(line, "stop") == 0) {
        pthread_mutex_lock(&g_lock);
        if (g_external_mode && g_ext_client_fd == cfd) {
            g_st.active = false;
            g_st.playing = false;
            g_st.seq++;
            g_external_mode = false;
            g_ext_client_fd = -1;
        }
        pthread_mutex_unlock(&g_lock);
    }
}

static void * media_sock_thread(void * arg)
{
    (void) arg;
    while (atomic_load(&g_sock_run)) {
        int fd = g_listen_fd;
        if (fd < 0) break;
        struct pollfd pfd = { .fd = fd, .events = POLLIN, .revents = 0 };
        if (poll(&pfd, 1, 250) <= 0) continue;
        int cfd = accept(fd, NULL, NULL);
        if (cfd < 0) continue;
        char line[2048];
        size_t llen = 0;
        while (atomic_load(&g_sock_run)) {
            struct pollfd cp = { .fd = cfd, .events = POLLIN, .revents = 0 };
            int pr = poll(&cp, 1, 200);
            if (pr < 0) break;
            if (pr == 0) continue;
            char buf[512];
            ssize_t r = read(cfd, buf, sizeof(buf));
            if (r <= 0) break;
            for (ssize_t i = 0; i < r; i++) {
                if (buf[i] == '\n') {
                    line[llen] = '\0';
                    handle_ext_line(cfd, line);
                    llen = 0;
                } else if (llen + 1 < sizeof(line)) {
                    line[llen++] = buf[i];
                }
            }
        }
        pthread_mutex_lock(&g_lock);
        if (g_ext_client_fd == cfd) {
            g_ext_client_fd = -1;
            if (g_external_mode) {
                g_st.active = false;
                g_st.playing = false;
                g_st.seq++;
                g_external_mode = false;
            }
        }
        pthread_mutex_unlock(&g_lock);
        close(cfd);
    }
    return NULL;
}

/* ---------------- Public API ---------------- */

void shelf_media_init(void)
{
    if (g_sock_started) return;
    unlink(MEDIA_SOCK_PATH);
    int fd = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
    if (fd < 0) return;
    struct sockaddr_un addr;
    memset(&addr, 0, sizeof(addr));
    addr.sun_family = AF_UNIX;
    snprintf(addr.sun_path, sizeof(addr.sun_path), "%s", MEDIA_SOCK_PATH);
    if (bind(fd, (struct sockaddr *) &addr, sizeof(addr)) != 0 || listen(fd, 4) != 0) {
        close(fd);
        unlink(MEDIA_SOCK_PATH);
        return;
    }
    chmod(MEDIA_SOCK_PATH, 0777);
    g_listen_fd = fd;
    atomic_store(&g_sock_run, true);
    if (pthread_create(&g_sock_thread, NULL, media_sock_thread, NULL) == 0) {
        g_sock_started = true;
    } else {
        atomic_store(&g_sock_run, false);
        close(fd);
        g_listen_fd = -1;
    }
}

void shelf_media_shutdown(void)
{
    shelf_media_suspend_audio();
    if (!g_sock_started) return;
    atomic_store(&g_sock_run, false);
    if (g_listen_fd >= 0) shutdown(g_listen_fd, SHUT_RDWR);
    pthread_join(g_sock_thread, NULL);
    g_sock_started = false;
    if (g_listen_fd >= 0) { close(g_listen_fd); g_listen_fd = -1; }
    unlink(MEDIA_SOCK_PATH);
}

bool shelf_media_play_queue(const char * app_id,
                            const char * badge,
                            uint32_t badge_color,
                            const shelf_media_track_t * tracks,
                            int count,
                            int start_index,
                            const char * cookie_header,
                            const char * api_base,
                            const char * quality)
{
    if (!tracks || count <= 0) return false;
    if (count > MEDIA_MAX_QUEUE) count = MEDIA_MAX_QUEUE;
    if (start_index < 0 || start_index >= count) start_index = 0;

    shelf_bt_dac_suspend_audio();
    shelf_dlna_suspend_audio();
    shelf_airplay_suspend_audio();
    shelf_audio_command("stop");

    pthread_mutex_lock(&g_lock);
    snprintf(g_st.app_id, sizeof(g_st.app_id), "%s", app_id && app_id[0] ? app_id : "app");
    snprintf(g_st.badge, sizeof(g_st.badge), "%s", badge && badge[0] ? badge : "在线");
    g_st.badge_color = badge_color ? badge_color : 0xEC4141;
    memcpy(g_queue, tracks, (size_t) count * sizeof(*tracks));
    g_queue_count = count;
    snprintf(g_cookie, sizeof(g_cookie), "%s", cookie_header ? cookie_header : "");
    snprintf(g_api_base, sizeof(g_api_base), "%s", api_base ? api_base : "");
    snprintf(g_quality, sizeof(g_quality), "%s", quality && quality[0] ? quality : "exhigh");
    media_start_index_locked(start_index);
    pthread_mutex_unlock(&g_lock);
    return true;
}

void shelf_media_poll(void)
{
    pthread_mutex_lock(&g_lock);
    bool active = g_st.active;
    bool buffering = g_st.buffering;
    bool ext = g_external_mode;
    pthread_mutex_unlock(&g_lock);
    if (!active || buffering || ext) return;

    shelf_audio_state_t st;
    memset(&st, 0, sizeof(st));
    if (!shelf_audio_read_state(&st)) return;

    if (st.state == SHELF_AUDIO_PLAYING) g_audio_seen_playing = true;

    if (st.state == SHELF_AUDIO_PLAYING || st.state == SHELF_AUDIO_PAUSED) {
        pthread_mutex_lock(&g_lock);
        if (g_st.active && !g_st.buffering) {
            g_st.position_ms = st.position_ms;
            if (st.duration_ms > 0) g_st.duration_ms = st.duration_ms;
            g_st.playing = (st.state == SHELF_AUDIO_PLAYING);
            g_st.paused = (st.state == SHELF_AUDIO_PAUSED);
        }
        pthread_mutex_unlock(&g_lock);
        return;
    }

    if (g_audio_seen_playing && st.state == SHELF_AUDIO_STOPPED) {
        g_audio_seen_playing = false;
        pthread_mutex_lock(&g_lock);
        if (g_st.active && !g_st.buffering && !g_external_mode) {
            if (g_queue_index + 1 < g_queue_count) {
                shelf_log("media: track ended, advancing to %d/%d",
                          g_queue_index + 2, g_queue_count);
                media_start_index_locked(g_queue_index + 1);
            } else {
                shelf_log("media: queue finished");
                g_st.playing = false;
                g_st.paused = false;
                g_st.position_ms = 0;
                g_st.seq++;
            }
        }
        pthread_mutex_unlock(&g_lock);
    }
}

void shelf_media_suspend_audio(void)
{
    bool was_ext = false;
    bool was_active = false;
    pthread_mutex_lock(&g_lock);
    was_active = g_st.active;
    was_ext = g_external_mode;
    if (was_active) {
        g_cancel = true;
        ++g_gen;
        g_st.active = false;
        g_st.playing = false;
        g_st.paused = false;
        g_st.buffering = false;
        g_st.seq++;
    }
    pthread_mutex_unlock(&g_lock);
    if (!was_active) return;
    g_audio_seen_playing = false;
    if (was_ext) ext_send_cmd("cmd focus_lost\n");
    else shelf_audio_command("stop_stream");
    shelf_log("media: audio suspended");
}

void shelf_media_toggle_pause(void)
{
    pthread_mutex_lock(&g_lock);
    bool active = g_st.active;
    bool ext = g_external_mode;
    bool buffering = g_st.buffering;
    bool paused = g_st.paused;
    bool stopped = !g_st.playing && !g_st.paused;
    int idx = g_queue_index;
    if (active && !ext && !buffering) {
        if (stopped && g_queue_count > 0) {
            media_start_index_locked(idx);
            pthread_mutex_unlock(&g_lock);
            return;
        }
        g_st.paused = !paused;
        g_st.playing = paused;
        g_st.seq++;
    }
    pthread_mutex_unlock(&g_lock);
    if (!active) return;
    if (ext) { ext_send_cmd("cmd toggle\n"); return; }
    if (buffering) return;
    shelf_audio_command(paused ? "resume" : "pause");
}

void shelf_media_next(void)
{
    pthread_mutex_lock(&g_lock);
    bool active = g_st.active;
    bool ext = g_external_mode;
    if (active && !ext && g_queue_count > 1) {
        int next = (g_queue_index + 1) % g_queue_count;
        media_start_index_locked(next);
    }
    pthread_mutex_unlock(&g_lock);
    if (active && ext) ext_send_cmd("cmd next\n");
}

void shelf_media_prev(void)
{
    pthread_mutex_lock(&g_lock);
    bool active = g_st.active;
    bool ext = g_external_mode;
    if (active && !ext && g_queue_count > 1) {
        int prev = (g_queue_index + g_queue_count - 1) % g_queue_count;
        media_start_index_locked(prev);
    }
    pthread_mutex_unlock(&g_lock);
    if (active && ext) ext_send_cmd("cmd prev\n");
}

void shelf_media_seek_ms(uint64_t ms)
{
    pthread_mutex_lock(&g_lock);
    bool active = g_st.active;
    bool ext = g_external_mode;
    bool buffering = g_st.buffering;
    if (active && !ext && !buffering) g_st.position_ms = ms;
    pthread_mutex_unlock(&g_lock);
    if (!active) return;
    if (ext) {
        char cmd[64];
        snprintf(cmd, sizeof(cmd), "cmd seek %llu\n", (unsigned long long) ms);
        ext_send_cmd(cmd);
        return;
    }
    if (buffering) return;
    shelf_audio_command("seek %llu", (unsigned long long) ms);
}

bool shelf_media_is_active(void)
{
    pthread_mutex_lock(&g_lock);
    bool a = g_st.active;
    pthread_mutex_unlock(&g_lock);
    return a;
}

void shelf_media_get_state(shelf_media_state_t * out)
{
    if (!out) return;
    pthread_mutex_lock(&g_lock);
    *out = g_st;
    pthread_mutex_unlock(&g_lock);
}

int shelf_media_queue_count(void)
{
    pthread_mutex_lock(&g_lock);
    int n = (g_st.active && !g_external_mode) ? g_queue_count : 0;
    pthread_mutex_unlock(&g_lock);
    return n;
}

int shelf_media_queue_index(void)
{
    pthread_mutex_lock(&g_lock);
    int idx = (g_st.active && !g_external_mode) ? g_queue_index : -1;
    pthread_mutex_unlock(&g_lock);
    return idx;
}

bool shelf_media_queue_get(int index, shelf_media_track_t * out)
{
    if (!out) return false;
    pthread_mutex_lock(&g_lock);
    bool ok = (g_st.active && !g_external_mode && index >= 0 && index < g_queue_count);
    if (ok) *out = g_queue[index];
    pthread_mutex_unlock(&g_lock);
    return ok;
}

void shelf_media_play_index(int index)
{
    pthread_mutex_lock(&g_lock);
    if (g_st.active && !g_external_mode && index >= 0 && index < g_queue_count) {
        media_start_index_locked(index);
    }
    pthread_mutex_unlock(&g_lock);
}

#ifdef HOST_PREVIEW
void shelf_media_preview_set(const shelf_media_state_t * st)
{
    pthread_mutex_lock(&g_lock);
    if (st) g_st = *st;
    else memset(&g_st, 0, sizeof(g_st));
    g_st.seq++;
    pthread_mutex_unlock(&g_lock);
}
#endif
