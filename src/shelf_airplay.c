#define _GNU_SOURCE
#include "shelf_airplay.h"
#include "shelf.h"
#include "shelf_audioc.h"
#include "shelf_audio.h"
#include "shelf_bt.h"
#include "shelf_dlna.h"
#include "shelf_image.h"
#include "shelf_media.h"
#include "shelf_net.h"

#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <pthread.h>
#include <signal.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

#define AIRPLAY_FIFO     "/tmp/airplay_audio.fifo"
#define AIRPLAY_LOG      "/tmp/shairport.log"
#define AIRPLAY_META_DIR "/tmp/airplay_meta"
#define AIRPLAY_ART_DIR  "/tmp/airplay_art"
#define AIRPLAY_META_FIFO "/tmp/airplay_meta/now_playing"

static pthread_t g_thread;
static bool g_thread_started;
static pthread_t g_meta_thread;
static bool g_meta_started;
static atomic_bool g_active = false;
static atomic_bool g_streaming = false;
static atomic_bool g_suspended = false;
static atomic_bool g_stop = false;
static pid_t g_pid = -1;
static int g_audio_fd = -1;
static pthread_mutex_t g_audio_lock = PTHREAD_MUTEX_INITIALIZER;
static pthread_mutex_t g_meta_lock = PTHREAD_MUTEX_INITIALIZER;
static shelf_airplay_state_t g_meta;
static int64_t g_progress_base_ms;
static uint64_t g_progress_pos_ms;
static unsigned int g_art_seq;
static char g_device_name[64] = "Shelf";
static int64_t g_last_try_ms;
static bool g_wait_logged;

static int64_t airplay_now_ms(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (int64_t) ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}

static const char * shairport_path(void)
{
    const char * spath = getenv("SHELF_SHAIRPORT_PATH");
    return (spath && spath[0]) ? spath : "/usr/bin/shairport";
}

static const char * airplay_meta_dir(void)
{
    const char * e = getenv("SHELF_AIRPLAY_META_DIR");
    return (e && e[0]) ? e : AIRPLAY_META_DIR;
}

static const char * airplay_art_dir(void)
{
    const char * e = getenv("SHELF_AIRPLAY_ART_DIR");
    return (e && e[0]) ? e : AIRPLAY_ART_DIR;
}

static void airplay_clean_art_dir(const char * keep)
{
    DIR * d = opendir(airplay_art_dir());
    if (!d) return;
    struct dirent * ent;
    while ((ent = readdir(d)) != NULL) {
        if (strncmp(ent->d_name, "cover_", 6) != 0) continue;
        char full[640];
        snprintf(full, sizeof(full), "%s/%s", airplay_art_dir(), ent->d_name);
        if (keep && keep[0] && strcmp(full, keep) == 0) continue;
        unlink(full);
    }
    closedir(d);
}

static bool airplay_copy_cover(const char * src_name, char * dst_out, size_t dst_cap)
{
    char src[640];
    if (src_name[0] == '/')
        snprintf(src, sizeof(src), "%s", src_name);
    else
        snprintf(src, sizeof(src), "%s/%s", airplay_meta_dir(), src_name);

    int in = open(src, O_RDONLY);
    if (in < 0) return false;

    uint8_t head[8];
    ssize_t hn = read(in, head, sizeof(head));
    if (hn < 4) { close(in); return false; }
    const char * ext = NULL;
    if (head[0] == 0xFF && head[1] == 0xD8) ext = "jpg";
    else if (head[0] == 0x89 && head[1] == 'P' && head[2] == 'N' && head[3] == 'G') ext = "png";
    if (!ext) { close(in); return false; }

    mkdir(airplay_art_dir(), 0755);
    unsigned int seq = ++g_art_seq;
    char final[640];
    snprintf(final, sizeof(final), "%s/cover_%u.png", airplay_art_dir(), seq);
    if (shelf_image_downscale_to_png(src, final, 360)) {
        close(in);
        airplay_clean_art_dir(final);
        snprintf(dst_out, dst_cap, "%s", final);
        return true;
    }

    char tmp[640];
    snprintf(tmp, sizeof(tmp), "%s/cover_%u.tmp", airplay_art_dir(), seq);
    snprintf(final, sizeof(final), "%s/cover_%u.%s", airplay_art_dir(), seq, ext);

    int out = open(tmp, O_CREAT | O_WRONLY | O_TRUNC, 0644);
    if (out < 0) { close(in); return false; }
    bool ok = (write(out, head, (size_t) hn) == hn);
    uint8_t buf[8192];
    ssize_t n;
    while (ok && (n = read(in, buf, sizeof(buf))) > 0) {
        ssize_t w = 0;
        while (w < n) {
            ssize_t r = write(out, buf + w, (size_t) (n - w));
            if (r <= 0) { ok = false; break; }
            w += r;
        }
    }
    close(in);
    close(out);
    if (!ok || rename(tmp, final) != 0) {
        unlink(tmp);
        return false;
    }
    airplay_clean_art_dir(final);
    snprintf(dst_out, dst_cap, "%s", final);
    return true;
}

static void airplay_meta_handle_line(char * line)
{
    size_t len = strlen(line);
    while (len > 0 && (line[len - 1] == '\r' || line[len - 1] == '\n')) line[--len] = '\0';
    if (!line[0]) return;
    char * eq = strchr(line, '=');
    if (!eq) return;
    *eq = '\0';
    const char * key = line;
    const char * val = eq + 1;

    if (strcmp(key, "title") == 0) {
        pthread_mutex_lock(&g_meta_lock);
        if (strcmp(g_meta.title, val) != 0) {
            snprintf(g_meta.title, sizeof(g_meta.title), "%s", val);
            g_meta.seq++;
        }
        pthread_mutex_unlock(&g_meta_lock);
        shelf_log("airplay meta: title='%s'", val);
    } else if (strcmp(key, "artist") == 0) {
        pthread_mutex_lock(&g_meta_lock);
        if (strcmp(g_meta.artist, val) != 0) {
            snprintf(g_meta.artist, sizeof(g_meta.artist), "%s", val);
            g_meta.seq++;
        }
        pthread_mutex_unlock(&g_meta_lock);
        shelf_log("airplay meta: artist='%s'", val);
    } else if (strcmp(key, "album") == 0) {
        pthread_mutex_lock(&g_meta_lock);
        if (strcmp(g_meta.album, val) != 0) {
            snprintf(g_meta.album, sizeof(g_meta.album), "%s", val);
            g_meta.seq++;
        }
        pthread_mutex_unlock(&g_meta_lock);
    } else if (strcmp(key, "artwork") == 0) {
        if (!val[0] || strcasecmp(val, "none") == 0) {
            pthread_mutex_lock(&g_meta_lock);
            if (g_meta.cover_path[0]) {
                g_meta.cover_path[0] = '\0';
                g_meta.seq++;
            }
            pthread_mutex_unlock(&g_meta_lock);
        } else {
            char copied[512] = "";
            if (airplay_copy_cover(val, copied, sizeof(copied))) {
                pthread_mutex_lock(&g_meta_lock);
                snprintf(g_meta.cover_path, sizeof(g_meta.cover_path), "%s", copied);
                g_meta.seq++;
                pthread_mutex_unlock(&g_meta_lock);
                shelf_log("airplay meta: cover='%s'", copied);
            }
        }
    } else if (strcmp(key, "progress") == 0) {
        unsigned long long s = 0, c = 0, e = 0;
        if (sscanf(val, "%llu/%llu/%llu", &s, &c, &e) == 3 && e > s && c >= s) {
            uint64_t pos_ms = (c - s) * 1000ull / 44100ull;
            uint64_t dur_ms = (e - s) * 1000ull / 44100ull;
            if (pos_ms > dur_ms) pos_ms = dur_ms;
            pthread_mutex_lock(&g_meta_lock);
            g_meta.position_ms = pos_ms;
            g_meta.duration_ms = dur_ms;
            g_progress_pos_ms = pos_ms;
            g_progress_base_ms = airplay_now_ms();
            g_meta.seq++;
            pthread_mutex_unlock(&g_meta_lock);
        }
    }
}

static void * airplay_meta_thread(void * arg)
{
    (void) arg;
    char fifo_path[640];
    snprintf(fifo_path, sizeof(fifo_path), "%s/now_playing", airplay_meta_dir());

    while (!atomic_load(&g_stop)) {
        int fd = open(fifo_path, O_RDONLY | O_NONBLOCK | O_CLOEXEC);
        if (fd < 0) {
            usleep(150000);
            continue;
        }
        char line[1024];
        size_t llen = 0;
        while (!atomic_load(&g_stop)) {
            struct pollfd pfd = { .fd = fd, .events = POLLIN, .revents = 0 };
            int pr = poll(&pfd, 1, 150);
            if (pr < 0) {
                if (errno == EINTR) continue;
                break;
            }
            if (pr == 0) continue;
            char buf[512];
            ssize_t n = read(fd, buf, sizeof(buf));
            if (n < 0) {
                if (errno == EINTR || errno == EAGAIN || errno == EWOULDBLOCK) continue;
                break;
            }
            if (n == 0) {
                /* Writer closed; reopen to wait for next shairport write. */
                break;
            }
            for (ssize_t i = 0; i < n; i++) {
                if (buf[i] == '\n') {
                    line[llen] = '\0';
                    airplay_meta_handle_line(line);
                    llen = 0;
                } else if (llen + 1 < sizeof(line)) {
                    line[llen++] = buf[i];
                }
            }
        }
        close(fd);
        usleep(50000);
    }
    return NULL;
}

static void airplay_close_audio(void)
{
    pthread_mutex_lock(&g_audio_lock);
    if (g_audio_fd >= 0) {
        close(g_audio_fd);
        g_audio_fd = -1;
        shelf_audioc_stream_abort();
    }
    pthread_mutex_unlock(&g_audio_lock);
    if (atomic_exchange(&g_streaming, false)) {
        pthread_mutex_lock(&g_meta_lock);
        g_meta.seq++;
        pthread_mutex_unlock(&g_meta_lock);
    }
}

static void * airplay_bridge_thread(void * arg)
{
    (void) arg;
    int64_t last_pcm_ms = 0;
    while (!atomic_load(&g_stop)) {
        int fifo = open(AIRPLAY_FIFO, O_RDONLY | O_NONBLOCK | O_CLOEXEC);
        if (fifo < 0) {
            usleep(100000);
            continue;
        }
        while (!atomic_load(&g_stop)) {
            struct pollfd pfd = { .fd = fifo, .events = POLLIN, .revents = 0 };
            int pr = poll(&pfd, 1, 100);
            if (pr == 0) {
                /* If suspended and remote stopped sending for >1.5s, allow
                 * future AirPlay playback to reclaim audio cleanly. */
                if (atomic_load(&g_suspended) && last_pcm_ms > 0 &&
                    airplay_now_ms() - last_pcm_ms > 1500) {
                    atomic_store(&g_suspended, false);
                    last_pcm_ms = 0;
                }
                continue;
            }
            if (pr < 0) {
                if (errno == EINTR) continue;
                break;
            }
            uint8_t buf[4096];
            ssize_t n = read(fifo, buf, sizeof(buf));
            if (n < 0) {
                if (errno == EINTR || errno == EAGAIN || errno == EWOULDBLOCK) continue;
                break;
            }
            if (n == 0) {
                /* shairport closed this session; wait for the next writer. */
                airplay_close_audio();
                atomic_store(&g_suspended, false);
                last_pcm_ms = 0;
                break;
            }
            int64_t now = airplay_now_ms();
            if (atomic_load(&g_suspended)) {
                if (last_pcm_ms > 0 && now - last_pcm_ms > 1500) {
                    /* Fresh AirPlay burst after silence: reclaim audio. */
                    atomic_store(&g_suspended, false);
                } else {
                    last_pcm_ms = now;
                    continue;
                }
            }
            last_pcm_ms = now;

            pthread_mutex_lock(&g_audio_lock);
            int afd = g_audio_fd;
            pthread_mutex_unlock(&g_audio_lock);

            if (afd < 0) {
                /* Preempt BT DAC, DLNA, MediaSession, and local playback (preserving queue). */
                shelf_bt_dac_suspend_audio();
                shelf_dlna_suspend_audio();
                shelf_media_suspend_audio();
                shelf_audio_command("stop");
                usleep(120000);
                if (atomic_load(&g_stop) || atomic_load(&g_suspended)) continue;
                int new_fd = shelf_audioc_stream_open(44100, 2, "s16le", "airplay", 2);
                if (new_fd < 0) {
                    shelf_log("airplay: audio stream open failed: %s", strerror(errno));
                    continue;
                }
                pthread_mutex_lock(&g_audio_lock);
                if (atomic_load(&g_suspended) || atomic_load(&g_stop)) {
                    close(new_fd);
                    afd = -1;
                } else {
                    g_audio_fd = new_fd;
                    afd = new_fd;
                }
                pthread_mutex_unlock(&g_audio_lock);
                if (afd < 0) continue;
                atomic_store(&g_streaming, true);
                pthread_mutex_lock(&g_meta_lock);
                g_progress_base_ms = airplay_now_ms();
                g_meta.seq++;
                pthread_mutex_unlock(&g_meta_lock);
                shelf_log("airplay: streaming started");
            }
            size_t frames = (size_t) n / 4;
            if (frames > 0) {
                pthread_mutex_lock(&g_audio_lock);
                int wfd = g_audio_fd;
                int wrc = (wfd >= 0) ? shelf_audioc_stream_write(wfd, (const int16_t *) buf,
                                                                 (uint32_t) frames, 2) : -1;
                pthread_mutex_unlock(&g_audio_lock);
                if (wrc != 0 && !atomic_load(&g_suspended)) {
                    shelf_log("airplay: audio write failed");
                    airplay_close_audio();
                }
            }
        }
        close(fifo);
    }
    airplay_close_audio();
    return NULL;
}

static void airplay_kill_pid(void)
{
    if (g_pid > 0) {
        kill(g_pid, SIGTERM);
        for (int i = 0; i < 20; i++) {
            int st = 0;
            pid_t r = waitpid(g_pid, &st, WNOHANG);
            if (r == g_pid) { g_pid = -1; break; }
            usleep(20000);
        }
        if (g_pid > 0) {
            kill(g_pid, SIGKILL);
            waitpid(g_pid, NULL, 0);
            g_pid = -1;
        }
    }
    shelf_proc_kill_all("shairport");
}

static bool airplay_spawn_shairport(void)
{
    const char * spath = shairport_path();
    if (access(spath, X_OK) != 0) {
        shelf_log("airplay: shairport not found at %s", spath);
        return false;
    }
    shelf_proc_kill_all("shairport");
    mkdir(airplay_meta_dir(), 0755);
    pid_t pid = fork();
    if (pid < 0) {
        shelf_log("airplay: fork failed: %s", strerror(errno));
        return false;
    }
    if (pid == 0) {
        setsid();
        int logfd = open(AIRPLAY_LOG, O_WRONLY | O_CREAT | O_APPEND, 0644);
        if (logfd >= 0) {
            dup2(logfd, STDOUT_FILENO);
            dup2(logfd, STDERR_FILENO);
            if (logfd > 2) close(logfd);
        }
        execl(spath, "shairport", "-a", g_device_name,
              "-M", airplay_meta_dir(), "-b", "160", "-l", AIRPLAY_LOG,
              "-o", "pipe", "--", AIRPLAY_FIFO, (char *) NULL);
        _exit(127);
    }
    g_pid = pid;
    g_last_try_ms = airplay_now_ms();
    shelf_log("airplay: shairport started (%s, pid=%d, meta=%s)",
              g_device_name, (int) pid, airplay_meta_dir());
    return true;
}

void shelf_airplay_poll(void)
{
    if (!atomic_load(&g_active)) return;
    bool net = shelf_dlna_network_ready();
    int64_t now = airplay_now_ms();

    if (g_pid > 0) {
        int st = 0;
        pid_t r = waitpid(g_pid, &st, WNOHANG);
        if (r == g_pid) {
            shelf_log("airplay: shairport exited (status=%d)", st);
            g_pid = -1;
        } else {
            if (!net && !atomic_load(&g_streaming)) {
                shelf_log("airplay: network lost; stopping shairport to retry later");
                airplay_kill_pid();
                g_last_try_ms = now;
                g_wait_logged = false;
            }
            return;
        }
    }

    if (!net) {
        if (!g_wait_logged) {
            shelf_log("airplay: waiting for Wi-Fi IP to launch shairport");
            g_wait_logged = true;
        }
        return;
    }
    if (now - g_last_try_ms < 3000) return;
    g_wait_logged = false;
    (void) airplay_spawn_shairport();
}

bool shelf_airplay_start(const char * device_name)
{
    if (atomic_load(&g_active)) return true;
    if (access(shairport_path(), X_OK) != 0) {
        shelf_log("airplay: shairport not found at %s", shairport_path());
        return false;
    }
    if (atomic_load(&g_stop)) {
        if (g_thread_started) { pthread_join(g_thread, NULL); g_thread_started = false; }
        if (g_meta_started) { pthread_join(g_meta_thread, NULL); g_meta_started = false; }
    }

    unlink(AIRPLAY_FIFO);
    if (mkfifo(AIRPLAY_FIFO, 0666) != 0) {
        shelf_log("airplay: mkfifo failed: %s", strerror(errno));
        return false;
    }

    mkdir(airplay_meta_dir(), 0755);
    mkdir(airplay_art_dir(), 0755);
    airplay_clean_art_dir(NULL);
    char meta_fifo[640];
    snprintf(meta_fifo, sizeof(meta_fifo), "%s/now_playing", airplay_meta_dir());
    unlink(meta_fifo);
    (void) mkfifo(meta_fifo, 0666);

    snprintf(g_device_name, sizeof(g_device_name), "%s",
             device_name && device_name[0] ? device_name : "Shelf");

    g_pid = -1;
    g_last_try_ms = 0;
    g_wait_logged = false;
    atomic_store(&g_stop, false);
    atomic_store(&g_streaming, false);
    atomic_store(&g_suspended, false);
    pthread_mutex_lock(&g_meta_lock);
    memset(&g_meta, 0, sizeof(g_meta));
    g_meta.seq = 1;
    g_progress_base_ms = 0;
    g_progress_pos_ms = 0;
    pthread_mutex_unlock(&g_meta_lock);

    if (pthread_create(&g_thread, NULL, airplay_bridge_thread, NULL) != 0) {
        shelf_log("airplay: bridge thread failed: %s", strerror(errno));
        unlink(AIRPLAY_FIFO);
        return false;
    }
    g_thread_started = true;

    if (pthread_create(&g_meta_thread, NULL, airplay_meta_thread, NULL) == 0) {
        g_meta_started = true;
    } else {
        shelf_log("airplay: meta thread failed: %s", strerror(errno));
    }

    atomic_store(&g_active, true);
    shelf_log("airplay: enabled (%s)", g_device_name);
    shelf_airplay_poll();
    return true;
}

void shelf_airplay_stop(void)
{
    if (!atomic_load(&g_active) && !g_thread_started && !g_meta_started) return;
    atomic_store(&g_stop, true);
    if (g_thread_started) {
        pthread_join(g_thread, NULL);
        g_thread_started = false;
    }
    if (g_meta_started) {
        pthread_join(g_meta_thread, NULL);
        g_meta_started = false;
    }
    airplay_close_audio();
    airplay_kill_pid();
    unlink(AIRPLAY_FIFO);
    airplay_clean_art_dir(NULL);
    pthread_mutex_lock(&g_meta_lock);
    memset(&g_meta, 0, sizeof(g_meta));
    g_meta.seq++;
    pthread_mutex_unlock(&g_meta_lock);
    atomic_store(&g_active, false);
    atomic_store(&g_suspended, false);
    shelf_log("airplay: stopped");
}

void shelf_airplay_suspend_audio(void)
{
    if (!atomic_load(&g_streaming)) return;
    atomic_store(&g_suspended, true);
    airplay_close_audio();
    shelf_log("airplay: audio suspended (shairport kept active)");
}

void shelf_airplay_get_state(shelf_airplay_state_t * out)
{
    if (!out) return;
    bool streaming = atomic_load(&g_streaming);
    pthread_mutex_lock(&g_meta_lock);
    *out = g_meta;
    if (streaming && g_meta.duration_ms > 0 && g_progress_base_ms > 0) {
        int64_t elapsed = airplay_now_ms() - g_progress_base_ms;
        if (elapsed > 0) {
            uint64_t est = g_progress_pos_ms + (uint64_t) elapsed;
            if (est > g_meta.duration_ms) est = g_meta.duration_ms;
            out->position_ms = est;
        }
    }
    pthread_mutex_unlock(&g_meta_lock);
    out->active = atomic_load(&g_active);
    out->ready = shelf_airplay_is_ready();
    out->streaming = streaming;
}

bool shelf_airplay_is_active(void)
{
    return atomic_load(&g_active);
}

bool shelf_airplay_is_ready(void)
{
    return atomic_load(&g_active) && g_pid > 0 && shelf_dlna_network_ready();
}

bool shelf_airplay_is_streaming(void)
{
    return atomic_load(&g_streaming);
}

#ifdef HOST_PREVIEW
void shelf_airplay_preview_set(bool active, bool ready, bool streaming)
{
    atomic_store(&g_active, active);
    g_pid = ready ? 1 : -1;
    atomic_store(&g_streaming, streaming);
    pthread_mutex_lock(&g_meta_lock);
    g_meta.seq++;
    pthread_mutex_unlock(&g_meta_lock);
}

void shelf_airplay_preview_set_meta(const char * title, const char * artist,
                                    const char * album, const char * cover_path,
                                    uint64_t pos_ms, uint64_t dur_ms)
{
    pthread_mutex_lock(&g_meta_lock);
    snprintf(g_meta.title, sizeof(g_meta.title), "%s", title ? title : "");
    snprintf(g_meta.artist, sizeof(g_meta.artist), "%s", artist ? artist : "");
    snprintf(g_meta.album, sizeof(g_meta.album), "%s", album ? album : "");
    snprintf(g_meta.cover_path, sizeof(g_meta.cover_path), "%s", cover_path ? cover_path : "");
    g_meta.position_ms = pos_ms;
    g_meta.duration_ms = dur_ms;
    g_progress_pos_ms = pos_ms;
    g_progress_base_ms = 0;
    g_meta.seq++;
    pthread_mutex_unlock(&g_meta_lock);
}
#endif
