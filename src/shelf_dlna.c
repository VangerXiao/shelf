#define _GNU_SOURCE
#include "shelf_dlna.h"
#include "shelf.h"
#include "shelf_audio.h"
#include "shelf_audioc.h"
#include "shelf_airplay.h"
#include "shelf_bt.h"
#include "shelf_http.h"
#include "shelf_wifi.h"
#include "shelf_dlna_media.h"

#include <arpa/inet.h>
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <ifaddrs.h>
#include <netinet/in.h>
#include <pthread.h>
#include <poll.h>
#include <signal.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <sys/un.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

#define DLNA_SOCKET "/data/dmr_streamer"
#define DLNA_DIR    "/opt/shelf/data/dlna_cast"
#define DLNA_LOG    "/tmp/dmrd.log"
#define DMR_CONTROL_SOCKET "/data/dmr_control"
#define DLNA_RESULT_FILE "/data/dlna_result.txt"

static pthread_t g_listener;
static bool g_listener_started;
static int g_listen_fd = -1;
static atomic_bool g_active = false;
static atomic_bool g_running = false;
static atomic_bool g_playing = false;
static volatile bool g_cancel_download = false;
static pid_t g_dmrd_pid = -1;
static int64_t g_dmrd_last_try_ms;
static bool g_wait_logged;
static bool g_net_logged;

static pthread_mutex_t g_lock = PTHREAD_MUTEX_INITIALIZER;
static char g_pending_uri[2048];
static char g_pending_title[256];
static char g_pending_artist[256];
static char g_pending_album[256];
static char g_pending_art[1024];
static unsigned int g_generation;
static char g_current_path[512];
static bool g_audio_seen_playing;
static int64_t g_last_pos_report_ms;
static int g_last_pos_sec;

static const char * dlna_dir(void)
{
    const char * e = getenv("SHELF_DLNA_DIR");
    if (e && e[0]) return e;
    static char path[512];
    shelf_path(path, sizeof(path), "/data/dlna_cast");
    return path;
}

static const char * dlna_socket_path(void)
{
    const char * e = getenv("SHELF_DMR_SOCKET");
    return e && e[0] ? e : DLNA_SOCKET;
}

static const char * dmrd_path(void)
{
    const char * e = getenv("SHELF_DMRD_PATH");
    return e && e[0] ? e : "/usr/bin/dmrd";
}

static int64_t dlna_now_ms(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (int64_t) ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}

bool shelf_dlna_network_ready(void)
{
#ifndef HOST_PREVIEW
    /* Prefer the real interface address over Shelf's cached Wi-Fi UI state:
     * the kernel address is what dmrd/UpnpInit actually uses. */
    struct ifaddrs * ifas = NULL;
    if (getifaddrs(&ifas) == 0) {
        bool any = false;
        for (struct ifaddrs * ifa = ifas; ifa; ifa = ifa->ifa_next) {
            if (!ifa->ifa_addr || ifa->ifa_addr->sa_family != AF_INET) continue;
            if (strcmp(ifa->ifa_name, "lo") == 0) continue;
            struct sockaddr_in * sin = (struct sockaddr_in *) ifa->ifa_addr;
            if (sin->sin_addr.s_addr == 0 || sin->sin_addr.s_addr == htonl(INADDR_LOOPBACK))
                continue;
            any = true;
            break;
        }
        freeifaddrs(ifas);
        if (any) return true;
    }
#endif
    shelf_wifi_state_t w;
    memset(&w, 0, sizeof(w));
    shelf_wifi_get_state(&w);
    return w.associated && w.ip[0] != '\0';
}

static bool copy_text(char * dst, size_t cap, const char * src)
{
    if (!dst || cap == 0) return false;
    if (!src) { dst[0] = '\0'; return true; }
    size_t n = strlen(src);
    if (n >= cap) n = cap - 1;
    memcpy(dst, src, n);
    dst[n] = '\0';
    /* Strip CR/LF from socket commands. */
    while (n > 0 && (dst[n - 1] == '\r' || dst[n - 1] == '\n')) dst[--n] = '\0';
    return true;
}

static void reply_text(int fd, const char * text)
{
    if (fd >= 0 && text) (void) send(fd, text, strlen(text) + 1, MSG_NOSIGNAL);
}

/* dmrd owns the transport state and accepts commands on its control socket.
 * Each message is one NUL-terminated C string on its own connection. */
static void dmr_control_send(const char * message)
{
    if (!message || !message[0]) return;
    int fd = socket(AF_UNIX, SOCK_STREAM, 0);
    if (fd < 0) return;
    struct sockaddr_un addr;
    memset(&addr, 0, sizeof(addr));
    addr.sun_family = AF_UNIX;
    snprintf(addr.sun_path, sizeof(addr.sun_path), "%s", DMR_CONTROL_SOCKET);
    struct timeval tv = { .tv_sec = 0, .tv_usec = 400000 };
    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv));
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
    int flags = fcntl(fd, F_GETFL, 0);
    if (flags >= 0) fcntl(fd, F_SETFL, flags | O_NONBLOCK);
    errno = 0;
    int rc = connect(fd, (struct sockaddr *) &addr, sizeof(addr));
    bool connected = (rc == 0);
    if (!connected && errno == EINPROGRESS) {
        struct pollfd pfd = { .fd = fd, .events = POLLOUT, .revents = 0 };
        connected = poll(&pfd, 1, 400) > 0;
    }
    if (connected) {
        ssize_t ignored = send(fd, message, strlen(message) + 1, MSG_NOSIGNAL);
        (void) ignored;
    }
    if (flags >= 0) fcntl(fd, F_SETFL, flags);
    close(fd);
}

static const char * content_ext(const char * ct, const char * url)
{
    if (ct && ct[0]) {
        if (strcasestr(ct, "audio/mpeg") || strcasestr(ct, "audio/mp3")) return "mp3";
        if (strcasestr(ct, "audio/flac") || strcasestr(ct, "audio/x-flac")) return "flac";
        if (strcasestr(ct, "audio/wav") || strcasestr(ct, "audio/x-wav")) return "wav";
        if (strcasestr(ct, "audio/aac")) return "aac";
        if (strcasestr(ct, "audio/mp4") || strcasestr(ct, "audio/m4a")) return "m4a";
        if (strcasestr(ct, "audio/ogg")) return "ogg";
        if (strcasestr(ct, "audio/opus")) return "opus";
        if (strcasestr(ct, "audio/aiff")) return "aiff";
        if (strcasestr(ct, "audio/ape") || strcasestr(ct, "audio/x-ape")) return "ape";
    }
    if (url) {
        const char * q = strchr(url, '?');
        size_t n = q ? (size_t) (q - url) : strlen(url);
        static const char * ext[] = { "mp3", "flac", "wav", "aac", "m4a", "ogg", "opus", "ape", "aiff" };
        for (size_t i = 0; i < sizeof(ext) / sizeof(ext[0]); i++) {
            size_t el = strlen(ext[i]);
            if (n > el + 1 && url[n - el - 1] == '.' && strncasecmp(url + n - el, ext[i], el) == 0)
                return ext[i];
        }
    }
    return "mp3";
}

static void dlna_kill_dmrd(void)
{
    if (g_dmrd_pid > 0) {
        kill(g_dmrd_pid, SIGTERM);
        for (int i = 0; i < 15; i++) {
            int st = 0;
            pid_t r = waitpid(g_dmrd_pid, &st, WNOHANG);
            if (r == g_dmrd_pid) { g_dmrd_pid = -1; break; }
            usleep(20000);
        }
        if (g_dmrd_pid > 0) {
            kill(g_dmrd_pid, SIGKILL);
            waitpid(g_dmrd_pid, NULL, 0);
            g_dmrd_pid = -1;
        }
    }
    /* dmrd may daemonize in some firmware builds; make sure no stray copy
     * stays bound to the SSDP ports. */
    pid_t p = fork();
    if (p == 0) {
        int logfd = open("/dev/null", O_WRONLY);
        if (logfd >= 0) {
            dup2(logfd, STDOUT_FILENO);
            dup2(logfd, STDERR_FILENO);
            if (logfd > 2) close(logfd);
        }
        execlp("killall", "killall", "dmrd", (char *) NULL);
        _exit(0);
    } else if (p > 0) {
        waitpid(p, NULL, 0);
    }
}

static bool dlna_read_result(char * out, size_t cap)
{
    FILE * f = fopen(DLNA_RESULT_FILE, "r");
    if (!f) return false;
    if (!fgets(out, (int) cap, f)) { fclose(f); return false; }
    fclose(f);
    size_t n = strlen(out);
    while (n > 0 && (out[n - 1] == '\r' || out[n - 1] == '\n')) out[--n] = '\0';
    return out[0] != '\0';
}

static bool dlna_spawn_dmrd(void)
{
    if (access(dmrd_path(), X_OK) != 0) {
        shelf_log("dlna: dmrd not found at %s", dmrd_path());
        return false;
    }
    char logpath[512];
    const char * envlog = getenv("SHELF_DMRD_LOG");
    if (envlog && envlog[0]) snprintf(logpath, sizeof(logpath), "%s", envlog);
    else shelf_path(logpath, sizeof(logpath), "/data/dmrd.log");
    unlink(DLNA_RESULT_FILE);
    unlink(DMR_CONTROL_SOCKET);

    pid_t pid = fork();
    if (pid < 0) {
        shelf_log("dlna: fork failed: %s", strerror(errno));
        return false;
    }
    if (pid == 0) {
        setsid();
        int logfd = open(logpath, O_WRONLY | O_CREAT | O_APPEND, 0644);
        if (logfd < 0) logfd = open(DLNA_LOG, O_WRONLY | O_CREAT | O_APPEND, 0644);
        if (logfd >= 0) {
            dup2(logfd, STDOUT_FILENO);
            dup2(logfd, STDERR_FILENO);
            if (logfd > 2) close(logfd);
        }
        /* dmrd resolves data/ icons relative to the upnp resource directory. */
        chdir("/usr/resource/upnp");
        execl(dmrd_path(), "dmrd", "-f", "HiBy R1", (char *) NULL);
        _exit(127);
    }
    g_dmrd_pid = pid;
    g_dmrd_last_try_ms = dlna_now_ms();
    g_net_logged = true;
    shelf_log("dlna: dmrd started (pid=%d, log=%s)", (int) pid, logpath);
    return true;
}

static void dlna_report_transport(void)
{
    if (!atomic_load(&g_playing)) return;
    shelf_audio_state_t st;
    memset(&st, 0, sizeof(st));
    bool have = shelf_audio_read_state(&st);
    if (have && st.state == SHELF_AUDIO_PLAYING) g_audio_seen_playing = true;
    if (g_audio_seen_playing && have && st.state == SHELF_AUDIO_STOPPED &&
        (!g_audio_seen_playing || st.position_ms == 0 || st.position_ms + 1000 >= st.duration_ms)) {
        /* Only treat a stop as finished once audio actually ran; a stop left
         * over from before play_path must not end the cast. */
        shelf_log("dlna: playback finished");
        dmr_control_send("play_finish");
        atomic_store(&g_playing, false);
        g_current_path[0] = '\0';
        return;
    }
    int64_t now = dlna_now_ms();
    if (have && (st.state == SHELF_AUDIO_PLAYING || st.state == SHELF_AUDIO_PAUSED) &&
        now - g_last_pos_report_ms >= 1000) {
        int pos = (int) (st.position_ms / 1000);
        int dur = (int) (st.duration_ms / 1000);
        g_last_pos_report_ms = now;
        if (pos != g_last_pos_sec) {
            char msg[64];
            snprintf(msg, sizeof(msg), "set_position@%d@%d", pos, dur);
            dmr_control_send(msg);
            g_last_pos_sec = pos;
        }
    }
}

void shelf_dlna_poll(void)
{
    if (!atomic_load(&g_active)) return;

    bool net = shelf_dlna_network_ready();
    int64_t now = dlna_now_ms();

    if (g_dmrd_pid > 0) {
        int st = 0;
        pid_t r = waitpid(g_dmrd_pid, &st, WNOHANG);
        if (r == g_dmrd_pid) {
            shelf_log("dlna: dmrd exited (status=%d)", st);
            g_dmrd_pid = -1;
        } else {
            char res[64] = "";
            if (!net && !atomic_load(&g_playing)) {
                shelf_log("dlna: network lost; stopping dmrd to retry later");
                dlna_kill_dmrd();
                g_dmrd_last_try_ms = now;
                g_wait_logged = false;
                return;
            }
            if (dlna_read_result(res, sizeof(res)) &&
                strstr(res, "dlna_fail_init")) {
                shelf_log("dlna: dmrd init failed (%s); will retry", res);
                dlna_kill_dmrd();
                g_dmrd_last_try_ms = now;
                return;
            }
            if (net && !g_net_logged) {
                g_net_logged = true;
                shelf_log("dlna: network ready (%s)", res[0] ? res : "starting");
            }
            dlna_report_transport();
            return;
        }
    }

    if (!net) {
        if (!g_wait_logged) {
            shelf_wifi_state_t w;
            memset(&w, 0, sizeof(w));
            shelf_wifi_get_state(&w);
            shelf_log("dlna: waiting for network (enabled=%d assoc=%d ip='%s' msg='%s')",
                      w.enabled ? 1 : 0, w.associated ? 1 : 0, w.ip, w.message);
            g_wait_logged = true;
        }
        return;
    }
    if (now - g_dmrd_last_try_ms < 3000) return;
    g_wait_logged = false;
    (void) dlna_spawn_dmrd();
}

typedef struct {
    unsigned int generation;
    char uri[2048];
    char title[256];
    char artist[256];
    char album[256];
    char art[1024];
} dlna_job_t;

static void dlna_cleanup_dir(const char * keep_path)
{
    const char * dir = dlna_dir();
    DIR * d = opendir(dir);
    if (!d) return;
    struct dirent * ent;
    while ((ent = readdir(d)) != NULL) {
        if (strncmp(ent->d_name, "dlna_", 5) != 0) continue;
        char full[640];
        snprintf(full, sizeof(full), "%s/%s", dir, ent->d_name);
        if (keep_path && keep_path[0]) {
            if (strcmp(full, keep_path) == 0) continue;
            char lrc[700];
            snprintf(lrc, sizeof(lrc), "%s", keep_path);
            char * dot = strrchr(lrc, '.');
            if (dot) *dot = '\0';
            strncat(lrc, ".lrc", sizeof(lrc) - strlen(lrc) - 1);
            if (strcmp(full, lrc) == 0) continue;
        }
        unlink(full);
    }
    closedir(d);
}

static void * dlna_download_thread(void * arg)
{
    dlna_job_t * job = (dlna_job_t *) arg;
    mkdir(dlna_dir(), 0755);
    char tmp[640];
    char final[640];
    snprintf(tmp, sizeof(tmp), "%s/dlna_%u.download", dlna_dir(), job->generation);
    char ct[64] = "";
    shelf_log("dlna: downloading %s (gen=%u)", job->uri, job->generation);
    bool ok = shelf_http_download(job->uri, tmp, 512u * 1024u * 1024u,
                                  ct, sizeof(ct), NULL, NULL, &g_cancel_download);
    if (!ok) {
        shelf_log("dlna: download failed (gen=%u)", job->generation);
        if (atomic_load(&g_playing)) {
            dmr_control_send("play_finish");
            atomic_store(&g_playing, false);
        }
        free(job);
        return NULL;
    }
    const char * ext = content_ext(ct, job->uri);
    snprintf(final, sizeof(final), "%s/dlna_%u.%s", dlna_dir(), job->generation, ext);
    if (rename(tmp, final) != 0) {
        shelf_log("dlna: rename failed: %s", strerror(errno));
        unlink(tmp);
        free(job);
        return NULL;
    }
    char prev_path[512] = "";
    pthread_mutex_lock(&g_lock);
    bool stale = (g_generation != job->generation) || !atomic_load(&g_active);
    if (!stale) {
        snprintf(prev_path, sizeof(prev_path), "%s", g_current_path);
        snprintf(g_current_path, sizeof(g_current_path), "%s", final);
    }
    pthread_mutex_unlock(&g_lock);
    if (stale) {
        unlink(final);
        free(job);
        return NULL;
    }
    {
        char cover[600];
        snprintf(cover, sizeof(cover), "%s/cover.jpg", dlna_dir());
        shelf_dlna_media_prepare(final, job->title, job->artist, job->album, job->art, cover);
    }
    shelf_bt_dac_suspend_audio();
    if (shelf_audio_command("play_path %s", final) != 0) {
        shelf_log("dlna: play_path command failed for %s", final);
    } else {
        atomic_store(&g_playing, true);
        shelf_log("dlna: playing %s (title=%s)", final, job->title);
    }
    if (prev_path[0] && strcmp(prev_path, final) != 0) {
        unlink(prev_path);
        char old_lrc[700];
        snprintf(old_lrc, sizeof(old_lrc), "%s", prev_path);
        char * dot = strrchr(old_lrc, '.');
        if (dot) *dot = '\0';
        strncat(old_lrc, ".lrc", sizeof(old_lrc) - strlen(old_lrc) - 1);
        unlink(old_lrc);
    }
    free(job);
    return NULL;
}

static void dlna_handle_play(void)
{
    dlna_job_t * job = (dlna_job_t *) calloc(1, sizeof(*job));
    if (!job) return;
    pthread_mutex_lock(&g_lock);
    g_cancel_download = true;
    unsigned int gen = ++g_generation;
    g_cancel_download = false;
    job->generation = gen;
    snprintf(job->uri, sizeof(job->uri), "%s", g_pending_uri);
    snprintf(job->title, sizeof(job->title), "%s", g_pending_title);
    snprintf(job->artist, sizeof(job->artist), "%s", g_pending_artist);
    snprintf(job->album, sizeof(job->album), "%s", g_pending_album);
    snprintf(job->art, sizeof(job->art), "%s", g_pending_art);
    g_pending_art[0] = '\0';
    pthread_mutex_unlock(&g_lock);
    if (!job->uri[0]) {
        free(job);
        return;
    }
    atomic_store(&g_playing, true);
    g_audio_seen_playing = false;
    g_last_pos_report_ms = 0;
    g_last_pos_sec = -1;
    shelf_bt_dac_suspend_audio();
    shelf_audio_command("stop");
    dmr_control_send("play");
    pthread_t t;
    pthread_attr_t attr;
    pthread_attr_init(&attr);
    pthread_attr_setdetachstate(&attr, PTHREAD_CREATE_DETACHED);
    if (pthread_create(&t, &attr, dlna_download_thread, job) != 0) {
        shelf_log("dlna: download thread failed");
        free(job);
    }
    pthread_attr_destroy(&attr);
}

static void dlna_handle_connection(int cfd)
{
    char buf[4096];
    ssize_t n = read(cfd, buf, sizeof(buf) - 1);
    if (n <= 0) return;
    buf[n] = '\0';
    shelf_log("dlna: recv '%.120s'", buf);
    if (n >= 15 && memcmp(buf, "get_position_info", 15) == 0) {
        shelf_audio_state_t st;
        memset(&st, 0, sizeof(st));
        bool have = shelf_audio_read_state(&st);
        char answer[40];
        int pos = (have && atomic_load(&g_playing)) ? (int) (st.position_ms / 1000) : 0;
        int dur = (have && atomic_load(&g_playing)) ? (int) (st.duration_ms / 1000) : 0;
        snprintf(answer, sizeof(answer), "%d@%d", pos, dur);
        reply_text(cfd, answer);
    } else if (n >= 10 && memcmp(buf, "get_volume", 10) == 0) {
        shelf_audioc_state_t as;
        memset(&as, 0, sizeof(as));
        char vbuf[16];
        int vol = shelf_audioc_read_state(&as) ? as.volume : 100;
        if (vol < 0) vol = 0;
        if (vol > 100) vol = 100;
        snprintf(vbuf, sizeof(vbuf), "%d", vol);
        reply_text(cfd, vbuf);
    } else if (n > 11 && memcmp(buf, "set_volume@", 11) == 0) {
        int vol = atoi(buf + 11);
        if (vol < 0) vol = 0;
        if (vol > 100) vol = 100;
        shelf_audioc_command("set_volume %d", vol);
    } else if (n > 5 && memcmp(buf, "seek@", 5) == 0) {
        long sec = strtol(buf + 5, NULL, 10);
        if (sec < 0) sec = 0;
        shelf_audio_command("seek %llu", (unsigned long long) sec * 1000ull);
    } else if (n >= 8 && memcmp(buf, "get_mute", 8) == 0) {
        shelf_audioc_state_t as;
        memset(&as, 0, sizeof(as));
        bool muted = shelf_audioc_read_state(&as) && as.muted;
        reply_text(cfd, muted ? "1" : "0");
    } else if (n >= 6 && memcmp(buf, "state@", 6) == 0) {
        /* dmrd keeps its own transport state; the stock companion does not
         * answer state@.  A reply here desynchronises its command socket. */
    } else if (n > 8 && memcmp(buf, "set_uri:", 8) == 0) {
        /* A new cast replaces whatever was playing.  Reset the transport
         * before the controller's Play arrives, otherwise dmrd answers
         * "Transition not allowed" and some controllers retry forever. */
        pthread_mutex_lock(&g_lock);
        g_cancel_download = true;
        ++g_generation;
        g_current_path[0] = '\0';
        copy_text(g_pending_uri, sizeof(g_pending_uri), buf + 8);
        pthread_mutex_unlock(&g_lock);
        shelf_audio_command("stop");
        atomic_store(&g_playing, false);
        g_audio_seen_playing = false;
        g_last_pos_report_ms = 0;
        g_last_pos_sec = -1;
        dmr_control_send("stop");
    } else if (n > 15 && memcmp(buf, "set_meta:title:", 15) == 0) {
        pthread_mutex_lock(&g_lock);
        copy_text(g_pending_title, sizeof(g_pending_title), buf + 15);
        pthread_mutex_unlock(&g_lock);
    } else if (n > 16 && memcmp(buf, "set_meta:artist:", 16) == 0) {
        pthread_mutex_lock(&g_lock);
        copy_text(g_pending_artist, sizeof(g_pending_artist), buf + 16);
        pthread_mutex_unlock(&g_lock);
    } else if (n > 17 && memcmp(buf, "set_meta:creator:", 17) == 0) {
        pthread_mutex_lock(&g_lock);
        copy_text(g_pending_artist, sizeof(g_pending_artist), buf + 17);
        pthread_mutex_unlock(&g_lock);
    } else if (n > 15 && memcmp(buf, "set_meta:album:", 15) == 0) {
        pthread_mutex_lock(&g_lock);
        copy_text(g_pending_album, sizeof(g_pending_album), buf + 15);
        pthread_mutex_unlock(&g_lock);
    } else if (n > 21 && memcmp(buf, "set_meta:albumarturi:", 21) == 0) {
        pthread_mutex_lock(&g_lock);
        copy_text(g_pending_art, sizeof(g_pending_art), buf + 21);
        pthread_mutex_unlock(&g_lock);
    } else if (n >= 5 && memcmp(buf, "play@", 5) == 0) {
        dlna_handle_play();
    } else if (n >= 5 && memcmp(buf, "pause", 5) == 0) {
        shelf_audio_command("pause");
        atomic_store(&g_playing, true);
        dmr_control_send("pause");
    } else if (n >= 4 && memcmp(buf, "stop", 4) == 0) {
        pthread_mutex_lock(&g_lock);
        g_cancel_download = true;
        ++g_generation;
        g_current_path[0] = '\0';
        pthread_mutex_unlock(&g_lock);
        shelf_audio_command("stop");
        atomic_store(&g_playing, false);
        g_audio_seen_playing = false;
        g_last_pos_report_ms = 0;
        g_last_pos_sec = -1;
        dmr_control_send("stop");
    }
}

static void * dlna_listener_thread(void * arg)
{
    (void) arg;
    while (atomic_load(&g_running)) {
        int fd = g_listen_fd;
        if (fd < 0) break;
        struct pollfd pfd = { .fd = fd, .events = POLLIN, .revents = 0 };
        int pr = poll(&pfd, 1, 200);
        if (pr <= 0) continue;
        int cfd = accept(fd, NULL, NULL);
        if (cfd < 0) continue;
        struct timeval tv = { .tv_sec = 1, .tv_usec = 0 };
        setsockopt(cfd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
        if (atomic_load(&g_running)) dlna_handle_connection(cfd);
        close(cfd);
    }
    return NULL;
}

bool shelf_dlna_start(void)
{
    if (atomic_load(&g_active)) return true;
    if (shelf_airplay_is_active()) shelf_airplay_stop();
    if (access(dmrd_path(), X_OK) != 0) {
        shelf_log("dlna: dmrd not found at %s", dmrd_path());
        return false;
    }
    if (atomic_load(&g_running)) {
        /* Clean up a half-stopped listener. */
        shelf_dlna_stop();
    }
    unlink(dlna_socket_path());

    int fd = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
    if (fd < 0) {
        shelf_log("dlna: socket failed: %s", strerror(errno));
        return false;
    }
    struct sockaddr_un addr;
    memset(&addr, 0, sizeof(addr));
    addr.sun_family = AF_UNIX;
    snprintf(addr.sun_path, sizeof(addr.sun_path), "%s", dlna_socket_path());
    if (bind(fd, (struct sockaddr *) &addr, sizeof(addr)) != 0) {
        shelf_log("dlna: bind %s failed: %s", dlna_socket_path(), strerror(errno));
        close(fd);
        return false;
    }
    chmod(dlna_socket_path(), 0777);
    if (listen(fd, 4) != 0) {
        shelf_log("dlna: listen failed: %s", strerror(errno));
        close(fd);
        unlink(dlna_socket_path());
        return false;
    }
    g_listen_fd = fd;

    g_dmrd_pid = -1;
    g_dmrd_last_try_ms = 0;
    g_wait_logged = false;
    g_net_logged = false;
    g_pending_uri[0] = g_pending_title[0] = g_pending_album[0] = g_pending_art[0] = '\0';
    g_current_path[0] = '\0';
    g_cancel_download = false;
    dlna_cleanup_dir(NULL);
    atomic_store(&g_playing, false);
    atomic_store(&g_running, true);
    if (pthread_create(&g_listener, NULL, dlna_listener_thread, NULL) != 0) {
        shelf_log("dlna: listener thread failed: %s", strerror(errno));
        atomic_store(&g_running, false);
        close(fd);
        g_listen_fd = -1;
        unlink(dlna_socket_path());
        return false;
    }
    g_listener_started = true;
    atomic_store(&g_active, true);
    shelf_log("dlna: enabled (waiting for Wi-Fi to launch dmrd)");
    shelf_dlna_poll();
    return true;
}

void shelf_dlna_stop(void)
{
    if (!atomic_load(&g_active) && !g_listener_started) return;
    atomic_store(&g_running, false);
    atomic_store(&g_active, false);
    pthread_mutex_lock(&g_lock);
    g_cancel_download = true;
    ++g_generation;
    pthread_mutex_unlock(&g_lock);
    if (g_listen_fd >= 0) shutdown(g_listen_fd, SHUT_RDWR);
    if (g_listener_started) {
        pthread_join(g_listener, NULL);
        g_listener_started = false;
    }
    if (g_listen_fd >= 0) {
        close(g_listen_fd);
        g_listen_fd = -1;
    }
    unlink(dlna_socket_path());
    if (atomic_load(&g_playing)) shelf_audio_command("stop");
    atomic_store(&g_playing, false);
    dlna_kill_dmrd();
    dlna_cleanup_dir(NULL);
    g_current_path[0] = '\0';
    shelf_log("dlna: stopped");
}

bool shelf_dlna_is_active(void)
{
    return atomic_load(&g_active);
}

bool shelf_dlna_is_ready(void)
{
    return atomic_load(&g_active) && g_dmrd_pid > 0 && shelf_dlna_network_ready();
}

bool shelf_dlna_is_playing(void)
{
    return atomic_load(&g_playing);
}

#ifdef HOST_PREVIEW
void shelf_dlna_preview_set(bool active, bool ready, bool playing)
{
    atomic_store(&g_active, active);
    g_dmrd_pid = ready ? 1 : -1;
    atomic_store(&g_playing, playing);
}
#endif
