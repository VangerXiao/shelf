#define _GNU_SOURCE
#include "shelf_dlna.h"
#include "shelf.h"
#include "shelf_audio.h"
#include "shelf_audioc.h"
#include "shelf_airplay.h"
#include "shelf_bt.h"
#include "shelf_http.h"
#include "shelf_image.h"
#include "shelf_media.h"
#include "shelf_wifi.h"

#include <arpa/inet.h>
#include <ctype.h>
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
#define DLNA_LOG    "/tmp/dmrd.log"
#define DMR_CONTROL_SOCKET "/data/dmr_control"
#define DLNA_RESULT_FILE "/data/dlna_result.txt"
#define DLNA_UUID_FILE "/data/dlna_uuid"
#define DLNA_STREAM_READY_BYTES (128u * 1024u)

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
static uint64_t g_pending_duration_ms;
static char g_active_uri[2048];
static unsigned int g_generation;
static char g_current_path[512];
static bool g_audio_seen_playing;
static int64_t g_last_pos_report_ms;
static int g_last_pos_sec;
static int g_last_dur_sec;
static shelf_dlna_state_t g_state;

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

/* Decode XML character entities (&amp; &lt; &gt; &quot; &apos; &#NN;) while
 * copying socket payloads and stripping trailing CR/LF. */
static void xml_unescape_copy(char * dst, size_t cap, const char * src)
{
    if (!dst || cap == 0) return;
    if (!src) { dst[0] = '\0'; return; }
    size_t out = 0;
    for (const char * p = src; *p && out + 1 < cap; ) {
        if (*p == '&') {
            if (strncmp(p, "&amp;", 5) == 0) { dst[out++] = '&'; p += 5; continue; }
            if (strncmp(p, "&lt;", 4) == 0) { dst[out++] = '<'; p += 4; continue; }
            if (strncmp(p, "&gt;", 4) == 0) { dst[out++] = '>'; p += 4; continue; }
            if (strncmp(p, "&quot;", 6) == 0) { dst[out++] = '"'; p += 6; continue; }
            if (strncmp(p, "&apos;", 6) == 0) { dst[out++] = '\''; p += 6; continue; }
            if (p[1] == '#') {
                char * end = NULL;
                long v = (p[2] == 'x' || p[2] == 'X')
                    ? strtol(p + 3, &end, 16)
                    : strtol(p + 2, &end, 10);
                if (end && *end == ';' && v >= 32 && v < 127) {
                    dst[out++] = (char) v;
                    p = end + 1;
                    continue;
                }
            }
        }
        dst[out++] = *p++;
    }
    dst[out] = '\0';
    while (out > 0 && (dst[out - 1] == '\r' || dst[out - 1] == '\n')) dst[--out] = '\0';
}

static void title_from_url(const char * url, char * out, size_t cap)
{
    if (!out || cap == 0) return;
    out[0] = '\0';
    if (!url || !url[0]) return;
    const char * q = strchr(url, '?');
    size_t len = q ? (size_t) (q - url) : strlen(url);
    const char * slash = NULL;
    for (size_t i = 0; i < len; i++) {
        if (url[i] == '/') slash = url + i;
    }
    const char * base = slash ? slash + 1 : url;
    size_t blen = (size_t) ((url + len) - base);
    if (blen == 0) return;
    size_t o = 0;
    for (size_t i = 0; i < blen && o + 1 < cap; i++) {
        if (base[i] == '%' && i + 2 < blen &&
            isxdigit((unsigned char) base[i + 1]) &&
            isxdigit((unsigned char) base[i + 2])) {
            char hex[3] = { base[i + 1], base[i + 2], '\0' };
            out[o++] = (char) strtol(hex, NULL, 16);
            i += 2;
        } else {
            out[o++] = base[i];
        }
    }
    out[o] = '\0';
    char * dot = strrchr(out, '.');
    if (dot && dot != out) *dot = '\0';
}

static void reply_text(int fd, const char * text)
{
    if (fd >= 0 && text) (void) send(fd, text, strlen(text) + 1, MSG_NOSIGNAL);
}

static void dmr_control_send(const char * message)
{
    if (!message || !message[0]) return;
    int fd = socket(AF_UNIX, SOCK_STREAM, 0);
    if (fd < 0) return;
    struct sockaddr_un addr;
    memset(&addr, 0, sizeof(addr));
    addr.sun_family = AF_UNIX;
    snprintf(addr.sun_path, sizeof(addr.sun_path), "%s", DMR_CONTROL_SOCKET);
    struct timeval tv = { .tv_sec = 0, .tv_usec = 25000 };
    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv));
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
    int flags = fcntl(fd, F_GETFL, 0);
    if (flags >= 0) fcntl(fd, F_SETFL, flags | O_NONBLOCK);
    errno = 0;
    int rc = connect(fd, (struct sockaddr *) &addr, sizeof(addr));
    bool connected = (rc == 0);
    if (!connected && errno == EINPROGRESS) {
        struct pollfd pfd = { .fd = fd, .events = POLLOUT, .revents = 0 };
        connected = poll(&pfd, 1, 20) > 0;
    }
    if (connected) {
        ssize_t ignored = send(fd, message, strlen(message) + 1, MSG_NOSIGNAL | MSG_DONTWAIT);
        (void) ignored;
    }
    if (flags >= 0) fcntl(fd, F_SETFL, flags);
    close(fd);
}

static uint64_t parse_hms_duration_ms(const char * s)
{
    if (!s || !s[0]) return 0;
    unsigned h = 0, m = 0, sec = 0;
    if (sscanf(s, "%u:%u:%u", &h, &m, &sec) == 3)
        return ((uint64_t) h * 3600ull + (uint64_t) m * 60ull + (uint64_t) sec) * 1000ull;
    if (sscanf(s, "%u:%u", &m, &sec) == 2)
        return ((uint64_t) m * 60ull + (uint64_t) sec) * 1000ull;
    return 0;
}

static const char * detect_format_label(const uint8_t * magic, size_t magic_len,
                                        const char * ct, const char * url)
{
    if (magic && magic_len >= 4) {
        if (memcmp(magic, "fLaC", 4) == 0) return "FLAC";
        if (memcmp(magic, "RIFF", 4) == 0 && magic_len >= 12 &&
            memcmp(magic + 8, "WAVE", 4) == 0) return "WAV";
        if (memcmp(magic, "FORM", 4) == 0) return "AIFF";
        if (memcmp(magic, "ID3", 3) == 0) return "MP3";
        if (memcmp(magic, "OggS", 4) == 0) return "OGG";
        if (magic_len >= 8 && memcmp(magic + 4, "ftyp", 4) == 0) return "M4A";
        if (magic[0] == 0xFF && (magic[1] & 0xF6) == 0xF0) return "AAC";
        if (magic[0] == 0xFF && (magic[1] & 0xE0) == 0xE0) return "MP3";
    }
    if (ct && ct[0]) {
        if (strcasestr(ct, "flac")) return "FLAC";
        if (strcasestr(ct, "mpeg") || strcasestr(ct, "mp3")) return "MP3";
        if (strcasestr(ct, "wav")) return "WAV";
        if (strcasestr(ct, "mp4") || strcasestr(ct, "m4a")) return "M4A";
        if (strcasestr(ct, "aac")) return "AAC";
        if (strcasestr(ct, "opus")) return "OPUS";
        if (strcasestr(ct, "ogg")) return "OGG";
        if (strcasestr(ct, "aiff")) return "AIFF";
    }
    if (url) {
        const char * q = strchr(url, '?');
        size_t n = q ? (size_t) (q - url) : strlen(url);
        static const struct { const char * ext; const char * label; } map[] = {
            { "flac", "FLAC" }, { "mp3", "MP3" }, { "wav", "WAV" },
            { "m4a", "M4A" }, { "aac", "AAC" }, { "opus", "OPUS" },
            { "ogg", "OGG" }, { "aiff", "AIFF" }, { "aif", "AIFF" },
        };
        for (size_t i = 0; i < sizeof(map) / sizeof(map[0]); i++) {
            size_t el = strlen(map[i].ext);
            if (n > el + 1 && url[n - el - 1] == '.' &&
                strncasecmp(url + n - el, map[i].ext, el) == 0)
                return map[i].label;
        }
    }
    return "DLNA";
}

static const char * format_to_ext(const char * fmt)
{
    if (!fmt) return "mp3";
    if (strcasecmp(fmt, "FLAC") == 0) return "flac";
    if (strcasecmp(fmt, "WAV") == 0) return "wav";
    if (strcasecmp(fmt, "M4A") == 0) return "m4a";
    if (strcasecmp(fmt, "AAC") == 0) return "aac";
    if (strcasecmp(fmt, "OPUS") == 0) return "opus";
    if (strcasecmp(fmt, "OGG") == 0) return "ogg";
    if (strcasecmp(fmt, "AIFF") == 0) return "aiff";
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

static bool copy_small_file(const char * src, const char * dst)
{
    int in = open(src, O_RDONLY);
    if (in < 0) return false;
    char buf[256];
    ssize_t n = read(in, buf, sizeof(buf));
    close(in);
    if (n <= 0) return false;
    int out = open(dst, O_CREAT | O_WRONLY | O_TRUNC, 0644);
    if (out < 0) return false;
    ssize_t w = write(out, buf, (size_t) n);
    close(out);
    return w == n;
}

static void dlna_uuid_restore(void)
{
    char saved[512];
    shelf_path(saved, sizeof(saved), "/data/dlna_uuid");
    if (access(saved, R_OK) == 0) {
        copy_small_file(saved, DLNA_UUID_FILE);
    } else if (access(DLNA_UUID_FILE, R_OK) == 0) {
        copy_small_file(DLNA_UUID_FILE, saved);
    }
}

static void dlna_uuid_backup_if_needed(void)
{
    char saved[512];
    shelf_path(saved, sizeof(saved), "/data/dlna_uuid");
    if (access(saved, R_OK) != 0 && access(DLNA_UUID_FILE, R_OK) == 0) {
        copy_small_file(DLNA_UUID_FILE, saved);
    }
}

static bool dlna_spawn_dmrd(void)
{
    if (access(dmrd_path(), X_OK) != 0) {
        shelf_log("dlna: dmrd not found at %s", dmrd_path());
        return false;
    }
    /* Ensure no stray/orphan dmrd from a previous session stays bound to SSDP. */
    dlna_kill_dmrd();
    dlna_uuid_restore();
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
        if (chdir("/usr/resource/upnp") != 0) (void) chdir("/");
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

    pthread_mutex_lock(&g_lock);
    bool buffering = g_state.buffering;
    pthread_mutex_unlock(&g_lock);
    if (buffering) return;

    shelf_audio_state_t st;
    memset(&st, 0, sizeof(st));
    bool have = shelf_audio_read_state(&st);
    if (have && st.state == SHELF_AUDIO_PLAYING) g_audio_seen_playing = true;

    if (have && (st.state == SHELF_AUDIO_PLAYING || st.state == SHELF_AUDIO_PAUSED)) {
        pthread_mutex_lock(&g_lock);
        g_state.position_ms = st.position_ms;
        if (st.duration_ms > 0) g_state.duration_ms = st.duration_ms;
        g_state.paused = (st.state == SHELF_AUDIO_PAUSED);
        pthread_mutex_unlock(&g_lock);
    }

    if (g_audio_seen_playing && have && st.state == SHELF_AUDIO_STOPPED) {
        shelf_log("dlna: playback finished");
        dmr_control_send("play_finish");
        atomic_store(&g_playing, false);
        pthread_mutex_lock(&g_lock);
        g_state.playing = false;
        g_state.paused = false;
        g_state.buffering = false;
        g_state.position_ms = 0;
        g_state.seq++;
        g_current_path[0] = '\0';
        g_active_uri[0] = '\0';
        pthread_mutex_unlock(&g_lock);
        return;
    }

    int64_t now = dlna_now_ms();
    if (have && (st.state == SHELF_AUDIO_PLAYING || st.state == SHELF_AUDIO_PAUSED) &&
        now - g_last_pos_report_ms >= 1000) {
        pthread_mutex_lock(&g_lock);
        uint64_t dms = g_state.duration_ms;
        pthread_mutex_unlock(&g_lock);
        int pos = (int) (st.position_ms / 1000);
        int dur = (int) ((st.duration_ms ? st.duration_ms : dms) / 1000);
        g_last_pos_report_ms = now;
        if (dur > 0 && dur != g_last_dur_sec) {
            char dmsg[48];
            snprintf(dmsg, sizeof(dmsg), "set_duration@%d", dur);
            dmr_control_send(dmsg);
            g_last_dur_sec = dur;
        }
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
            dlna_uuid_backup_if_needed();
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

typedef struct {
    unsigned int generation;
    char url[1024];
} dlna_cover_job_t;

static void dlna_cleanup_dir(const char * keep_stream, const char * keep_done,
                             const char * keep_cover)
{
    const char * dir = dlna_dir();
    DIR * d = opendir(dir);
    if (!d) return;
    struct dirent * ent;
    while ((ent = readdir(d)) != NULL) {
        if (strncmp(ent->d_name, "dlna_", 5) != 0 &&
            strncmp(ent->d_name, "cover", 5) != 0) continue;
        char full[640];
        snprintf(full, sizeof(full), "%s/%s", dir, ent->d_name);
        if (keep_stream && keep_stream[0] && strcmp(full, keep_stream) == 0) continue;
        if (keep_done && keep_done[0] && strcmp(full, keep_done) == 0) continue;
        if (keep_cover && keep_cover[0] && strcmp(full, keep_cover) == 0) continue;
        unlink(full);
    }
    closedir(d);
}

static bool valid_image_file(const char * path, const char ** ext_out)
{
    int fd = open(path, O_RDONLY);
    if (fd < 0) return false;
    uint8_t h[8];
    ssize_t n = read(fd, h, sizeof(h));
    close(fd);
    if (n < 4) return false;
    if (h[0] == 0xFF && h[1] == 0xD8) {
        if (ext_out) *ext_out = "jpg";
        return true;
    }
    if (h[0] == 0x89 && h[1] == 'P' && h[2] == 'N' && h[3] == 'G') {
        if (ext_out) *ext_out = "png";
        return true;
    }
    return false;
}

#define DLNA_ART_DIR "/tmp/dlna_art"

static void dlna_clean_art_dir(const char * keep)
{
    DIR * d = opendir(DLNA_ART_DIR);
    if (!d) return;
    struct dirent * ent;
    while ((ent = readdir(d)) != NULL) {
        if (strncmp(ent->d_name, "dlna_cov_", 9) != 0) continue;
        char full[640];
        snprintf(full, sizeof(full), "%s/%s", DLNA_ART_DIR, ent->d_name);
        if (keep && keep[0] && strcmp(full, keep) == 0) continue;
        unlink(full);
    }
    closedir(d);
}

static void * dlna_cover_thread(void * arg)
{
    dlna_cover_job_t * cj = (dlna_cover_job_t *) arg;
    (void) nice(10);
    mkdir(DLNA_ART_DIR, 0755);
    char tmp[640], final[640];
    snprintf(tmp, sizeof(tmp), "%s/dlna_cov_%u.raw", DLNA_ART_DIR, cj->generation);
    char ct[64] = "";
    bool ok = false;

    /* NetEase Cloud Music CDN often serves massive 2160x2160 4+ MB PNGs unless
     * ?param=400y400 is requested. Try the 400px thumbnail first with instant
     * fallback to the original URL. */
    if (strstr(cj->url, "music.126.net/") && !strchr(cj->url, '?')) {
        char small_url[1088];
        snprintf(small_url, sizeof(small_url), "%s?param=400y400", cj->url);
        ok = shelf_http_download(small_url, tmp, 6u * 1024u * 1024u,
                                 ct, sizeof(ct), NULL, NULL, &g_cancel_download);
    }
    if (!ok) {
        ok = shelf_http_download(cj->url, tmp, 8u * 1024u * 1024u,
                                 ct, sizeof(ct), NULL, NULL, &g_cancel_download);
    }
    if (!ok || !valid_image_file(tmp, NULL)) {
        unlink(tmp);
        free(cj);
        return NULL;
    }

    /* Always pre-downscale to <=360x360 RGB24 PNG off the UI thread so LVGL
     * never allocates 18-37 MB decoding a 2K/4K cover on the 64 MB device! */
    snprintf(final, sizeof(final), "%s/dlna_cov_%u.png", DLNA_ART_DIR, cj->generation);
    bool resized = shelf_image_downscale_to_png(tmp, final, 360);
    unlink(tmp);
    if (!resized) {
        unlink(final);
        free(cj);
        return NULL;
    }

    pthread_mutex_lock(&g_lock);
    bool stale = (g_generation != cj->generation) || !atomic_load(&g_playing);
    if (!stale) {
        snprintf(g_state.cover_path, sizeof(g_state.cover_path), "%s", final);
        g_state.seq++;
        shelf_log("dlna: cover ready %s (gen=%u)", final, cj->generation);
    }
    pthread_mutex_unlock(&g_lock);
    if (stale) unlink(final);
    else dlna_clean_art_dir(final);
    free(cj);
    return NULL;
}

typedef struct {
    dlna_job_t * job;
    char stream_path[640];
    char done_path[640];
    bool started;
} dlna_stream_ctx_t;

static void dlna_spawn_thread(void * (*fn)(void *), void * arg);

static void dlna_stream_on_ready(const char * content_type, uint64_t content_length,
                                 const uint8_t * magic, size_t magic_len, void * user)
{
    dlna_stream_ctx_t * ctx = (dlna_stream_ctx_t *) user;
    if (!ctx || !ctx->job) return;

    char fmt_copy[16] = "";
    char art_url[1024] = "";
    unsigned int gen = ctx->job->generation;
    pthread_mutex_lock(&g_lock);
    bool stale = (g_generation != gen) || !atomic_load(&g_active) ||
                 !atomic_load(&g_playing);
    if (!stale) {
        const char * fmt = detect_format_label(magic, magic_len, content_type, ctx->job->uri);
        snprintf(g_state.format, sizeof(g_state.format), "%s", fmt);
        snprintf(fmt_copy, sizeof(fmt_copy), "%s", fmt);
        g_state.buffering = false;
        g_state.paused = false;
        snprintf(g_current_path, sizeof(g_current_path), "%s", ctx->stream_path);
        g_state.seq++;
        snprintf(art_url, sizeof(art_url), "%s", ctx->job->art);
    }
    pthread_mutex_unlock(&g_lock);
    if (stale) return;

    shelf_bt_dac_suspend_audio();
    shelf_airplay_suspend_audio();
    shelf_media_suspend_audio();
    if (shelf_audio_command("play_stream %s|%s|%llu",
                            ctx->stream_path, ctx->done_path,
                            (unsigned long long) content_length) == 0) {
        ctx->started = true;
        dmr_control_send("play");
        shelf_log("dlna: progressive play started %s (fmt=%s, len=%llu, gen=%u)",
                  ctx->stream_path, fmt_copy, (unsigned long long) content_length, gen);
    } else {
        shelf_log("dlna: play_stream command failed for %s", ctx->stream_path);
    }

    /* Fetch cover art right after audio starts playing so initial buffering
     * gets full bandwidth and we avoid concurrent TLS handshakes on 64 MiB RAM. */
    if (art_url[0]) {
        dlna_cover_job_t * cj = (dlna_cover_job_t *) calloc(1, sizeof(*cj));
        if (cj) {
            cj->generation = gen;
            snprintf(cj->url, sizeof(cj->url), "%s", art_url);
            dlna_spawn_thread(dlna_cover_thread, cj);
        }
    }
}

static void * dlna_download_thread(void * arg)
{
    dlna_job_t * job = (dlna_job_t *) arg;
    (void) nice(10);
    mkdir(dlna_dir(), 0755);

    const char * init_fmt = detect_format_label(NULL, 0, NULL, job->uri);
    const char * ext = format_to_ext(init_fmt);

    dlna_stream_ctx_t ctx;
    memset(&ctx, 0, sizeof(ctx));
    ctx.job = job;
    snprintf(ctx.stream_path, sizeof(ctx.stream_path), "%s/dlna_%u.%s",
             dlna_dir(), job->generation, ext);
    snprintf(ctx.done_path, sizeof(ctx.done_path), "%s/dlna_%u.done",
             dlna_dir(), job->generation);
    unlink(ctx.done_path);

    char keep_cov[512] = "";
    pthread_mutex_lock(&g_lock);
    snprintf(keep_cov, sizeof(keep_cov), "%s", g_state.cover_path);
    pthread_mutex_unlock(&g_lock);
    dlna_cleanup_dir(ctx.stream_path, ctx.done_path, keep_cov);

    shelf_log("dlna: streaming %s (gen=%u)", job->uri, job->generation);
    bool ok = shelf_http_stream_to_file(job->uri, ctx.stream_path,
                                        512u * 1024u * 1024u,
                                        DLNA_STREAM_READY_BYTES,
                                        dlna_stream_on_ready, &ctx,
                                        &g_cancel_download);

    /* Always write done marker so shelf-musicd never blocks waiting for EOF. */
    int dfd = open(ctx.done_path, O_CREAT | O_WRONLY | O_TRUNC, 0644);
    if (dfd >= 0) close(dfd);

    if (!ok) {
        shelf_log("dlna: stream download ended early/failed (gen=%u, started=%d)",
                  job->generation, ctx.started ? 1 : 0);
        if (!ctx.started) {
            pthread_mutex_lock(&g_lock);
            bool cur = (g_generation == job->generation);
            if (cur) {
                g_state.playing = false;
                g_state.buffering = false;
                g_state.paused = false;
                g_state.seq++;
                g_current_path[0] = '\0';
                g_active_uri[0] = '\0';
            }
            pthread_mutex_unlock(&g_lock);
            if (cur && atomic_load(&g_playing)) {
                atomic_store(&g_playing, false);
                dmr_control_send("play_finish");
            }
            unlink(ctx.stream_path);
            unlink(ctx.done_path);
        }
    } else {
        shelf_log("dlna: stream download complete (gen=%u)", job->generation);
    }

    pthread_mutex_lock(&g_lock);
    bool stale = (g_generation != job->generation);
    pthread_mutex_unlock(&g_lock);
    if (stale) {
        unlink(ctx.stream_path);
        unlink(ctx.done_path);
    }

    free(job);
    return NULL;
}

static void dlna_spawn_thread(void * (*fn)(void *), void * arg)
{
    pthread_t t;
    pthread_attr_t attr;
    pthread_attr_init(&attr);
    pthread_attr_setdetachstate(&attr, PTHREAD_CREATE_DETACHED);
    /* musl default stack is 128 KB; mbedTLS TLS handshakes need 512 KB. */
    pthread_attr_setstacksize(&attr, 512u * 1024u);
    if (pthread_create(&t, &attr, fn, arg) != 0) {
        shelf_log("dlna: worker thread creation failed");
        free(arg);
    }
    pthread_attr_destroy(&attr);
}

static void dlna_handle_play(void)
{
    /* If already paused on the same URI, simply resume without re-downloading. */
    pthread_mutex_lock(&g_lock);
    bool can_resume = atomic_load(&g_playing) && g_state.paused &&
                      !g_state.buffering && g_current_path[0] != '\0' &&
                      g_active_uri[0] != '\0' &&
                      (g_pending_uri[0] == '\0' || strcmp(g_pending_uri, g_active_uri) == 0);
    if (can_resume) {
        g_state.paused = false;
        g_state.seq++;
    }
    pthread_mutex_unlock(&g_lock);
    if (can_resume) {
        shelf_bt_dac_suspend_audio();
        shelf_airplay_suspend_audio();
        shelf_media_suspend_audio();
        shelf_audio_command("resume");
        dmr_control_send("play");
        shelf_log("dlna: resumed paused cast");
        return;
    }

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
    snprintf(g_active_uri, sizeof(g_active_uri), "%s", g_pending_uri);
    g_current_path[0] = '\0';

    if (!job->uri[0]) {
        pthread_mutex_unlock(&g_lock);
        free(job);
        return;
    }

    if (!job->title[0]) title_from_url(job->uri, job->title, sizeof(job->title));
    if (!job->title[0]) snprintf(job->title, sizeof(job->title), "DLNA Audio");

    g_state.playing = true;
    g_state.paused = false;
    g_state.buffering = true;
    snprintf(g_state.title, sizeof(g_state.title), "%s", job->title);
    snprintf(g_state.artist, sizeof(g_state.artist), "%s", job->artist);
    snprintf(g_state.album, sizeof(g_state.album), "%s", job->album);
    snprintf(g_state.format, sizeof(g_state.format), "%s",
             detect_format_label(NULL, 0, NULL, job->uri));
    g_state.cover_path[0] = '\0';
    g_state.position_ms = 0;
    g_state.duration_ms = g_pending_duration_ms;
    g_state.seq++;
    pthread_mutex_unlock(&g_lock);

    atomic_store(&g_playing, true);
    g_audio_seen_playing = false;
    g_last_pos_report_ms = 0;
    g_last_pos_sec = -1;
    g_last_dur_sec = -1;

    /* Preempt BT DAC, AirPlay, MediaSession, and local music without destroying local queue. */
    shelf_bt_dac_suspend_audio();
    shelf_airplay_suspend_audio();
    shelf_media_suspend_audio();
    shelf_audio_command("stop");

    dlna_spawn_thread(dlna_download_thread, job);
}

static void dlna_handle_connection(int cfd)
{
    char buf[4096];
    ssize_t n = read(cfd, buf, sizeof(buf) - 1);
    if (n <= 0) return;
    buf[n] = '\0';
    shelf_log("dlna: recv '%.120s'", buf);
    if (n >= 15 && memcmp(buf, "get_position_info", 15) == 0) {
        shelf_dlna_state_t ds;
        shelf_dlna_get_state(&ds);
        char answer[40];
        int pos = (ds.playing && !ds.buffering) ? (int) (ds.position_ms / 1000) : 0;
        int dur = (ds.playing && !ds.buffering) ? (int) (ds.duration_ms / 1000) : 0;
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
        shelf_dlna_seek_ms((uint64_t) sec * 1000ull);
    } else if (n >= 8 && memcmp(buf, "get_mute", 8) == 0) {
        shelf_audioc_state_t as;
        memset(&as, 0, sizeof(as));
        bool muted = shelf_audioc_read_state(&as) && as.muted;
        reply_text(cfd, muted ? "1" : "0");
    } else if (n >= 6 && memcmp(buf, "state@", 6) == 0) {
        /* dmrd does not expect a reply to state@. */
    } else if (n > 8 && memcmp(buf, "set_uri:", 8) == 0) {
        bool was_playing = atomic_load(&g_playing);
        pthread_mutex_lock(&g_lock);
        g_cancel_download = true;
        ++g_generation;
        g_current_path[0] = '\0';
        g_active_uri[0] = '\0';
        g_pending_title[0] = '\0';
        g_pending_artist[0] = '\0';
        g_pending_album[0] = '\0';
        g_pending_art[0] = '\0';
        g_pending_duration_ms = 0;
        xml_unescape_copy(g_pending_uri, sizeof(g_pending_uri), buf + 8);
        g_state.playing = false;
        g_state.paused = false;
        g_state.buffering = false;
        g_state.seq++;
        pthread_mutex_unlock(&g_lock);
        if (was_playing) shelf_audio_command("stop_stream");
        atomic_store(&g_playing, false);
        g_audio_seen_playing = false;
        g_last_pos_report_ms = 0;
        g_last_pos_sec = -1;
        dmr_control_send("stop");
    } else if (n > 15 && memcmp(buf, "set_meta:title:", 15) == 0) {
        pthread_mutex_lock(&g_lock);
        xml_unescape_copy(g_pending_title, sizeof(g_pending_title), buf + 15);
        pthread_mutex_unlock(&g_lock);
    } else if (n > 16 && memcmp(buf, "set_meta:artist:", 16) == 0) {
        pthread_mutex_lock(&g_lock);
        xml_unescape_copy(g_pending_artist, sizeof(g_pending_artist), buf + 16);
        pthread_mutex_unlock(&g_lock);
    } else if (n > 17 && memcmp(buf, "set_meta:creator:", 17) == 0) {
        pthread_mutex_lock(&g_lock);
        if (!g_pending_artist[0])
            xml_unescape_copy(g_pending_artist, sizeof(g_pending_artist), buf + 17);
        pthread_mutex_unlock(&g_lock);
    } else if (n > 15 && memcmp(buf, "set_meta:album:", 15) == 0) {
        pthread_mutex_lock(&g_lock);
        xml_unescape_copy(g_pending_album, sizeof(g_pending_album), buf + 15);
        pthread_mutex_unlock(&g_lock);
    } else if (n > 21 && memcmp(buf, "set_meta:albumarturi:", 21) == 0) {
        pthread_mutex_lock(&g_lock);
        xml_unescape_copy(g_pending_art, sizeof(g_pending_art), buf + 21);
        pthread_mutex_unlock(&g_lock);
    } else if (n > 18 && memcmp(buf, "set_meta:duration:", 18) == 0) {
        char dbuf[64];
        xml_unescape_copy(dbuf, sizeof(dbuf), buf + 18);
        uint64_t dms = parse_hms_duration_ms(dbuf);
        if (dms > 0) {
            pthread_mutex_lock(&g_lock);
            g_pending_duration_ms = dms;
            pthread_mutex_unlock(&g_lock);
        }
    } else if (n >= 5 && memcmp(buf, "play@", 5) == 0) {
        dlna_handle_play();
    } else if (n >= 5 && memcmp(buf, "pause", 5) == 0) {
        if (atomic_load(&g_playing)) {
            shelf_audio_command("pause");
            pthread_mutex_lock(&g_lock);
            g_state.paused = true;
            g_state.seq++;
            pthread_mutex_unlock(&g_lock);
            dmr_control_send("pause");
        }
    } else if (n >= 4 && memcmp(buf, "stop", 4) == 0) {
        shelf_dlna_suspend_audio();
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
    if (access(dmrd_path(), X_OK) != 0) {
        shelf_log("dlna: dmrd not found at %s", dmrd_path());
        return false;
    }
    if (atomic_load(&g_running)) {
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
    pthread_mutex_lock(&g_lock);
    g_pending_uri[0] = g_pending_title[0] = g_pending_artist[0] = '\0';
    g_pending_album[0] = g_pending_art[0] = g_active_uri[0] = '\0';
    g_current_path[0] = '\0';
    memset(&g_state, 0, sizeof(g_state));
    g_state.seq = 1;
    g_cancel_download = false;
    pthread_mutex_unlock(&g_lock);

    dlna_cleanup_dir(NULL, NULL, NULL);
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
    bool was_playing = atomic_load(&g_playing);
    pthread_mutex_lock(&g_lock);
    g_cancel_download = true;
    ++g_generation;
    memset(&g_state, 0, sizeof(g_state));
    g_state.seq++;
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
    if (was_playing) shelf_audio_command("stop_stream");
    atomic_store(&g_playing, false);
    dlna_kill_dmrd();
    dlna_cleanup_dir(NULL, NULL, NULL);
    g_current_path[0] = '\0';
    g_active_uri[0] = '\0';
    shelf_log("dlna: stopped");
}

void shelf_dlna_suspend_audio(void)
{
    if (!atomic_load(&g_playing)) return;
    pthread_mutex_lock(&g_lock);
    g_cancel_download = true;
    ++g_generation;
    g_current_path[0] = '\0';
    g_active_uri[0] = '\0';
    g_state.playing = false;
    g_state.paused = false;
    g_state.buffering = false;
    g_state.position_ms = 0;
    g_state.duration_ms = 0;
    g_state.seq++;
    pthread_mutex_unlock(&g_lock);
    atomic_store(&g_playing, false);
    g_audio_seen_playing = false;
    g_last_pos_report_ms = 0;
    g_last_pos_sec = -1;
    shelf_audio_command("stop_stream");
    dmr_control_send("stop");
    shelf_log("dlna: audio suspended (dmrd kept active)");
}

void shelf_dlna_toggle_pause(void)
{
    if (!atomic_load(&g_playing)) return;
    pthread_mutex_lock(&g_lock);
    bool buffering = g_state.buffering;
    bool paused = g_state.paused;
    if (!buffering) {
        g_state.paused = !paused;
        g_state.seq++;
    }
    pthread_mutex_unlock(&g_lock);
    if (buffering) return;
    if (paused) {
        shelf_audio_command("resume");
        dmr_control_send("play");
    } else {
        shelf_audio_command("pause");
        dmr_control_send("pause");
    }
}

void shelf_dlna_seek_ms(uint64_t ms)
{
    if (!atomic_load(&g_playing)) return;
    uint64_t dur = 0;
    pthread_mutex_lock(&g_lock);
    bool buffering = g_state.buffering;
    dur = g_state.duration_ms;
    if (!buffering) g_state.position_ms = ms;
    pthread_mutex_unlock(&g_lock);
    if (buffering) return;
    shelf_audio_command("seek %llu", (unsigned long long) ms);
    int pos_s = (int) (ms / 1000ull);
    int dur_s = (int) (dur / 1000ull);
    char msg[64];
    snprintf(msg, sizeof(msg), "set_position@%d@%d", pos_s, dur_s);
    dmr_control_send(msg);
    g_last_pos_sec = pos_s;
}

void shelf_dlna_get_state(shelf_dlna_state_t * out)
{
    if (!out) return;
    pthread_mutex_lock(&g_lock);
    *out = g_state;
    pthread_mutex_unlock(&g_lock);
    out->active = atomic_load(&g_active);
    out->ready = shelf_dlna_is_ready();
    out->playing = atomic_load(&g_playing);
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
    pthread_mutex_lock(&g_lock);
    g_state.playing = playing;
    g_state.buffering = false;
    g_state.paused = false;
    g_state.seq++;
    pthread_mutex_unlock(&g_lock);
}

void shelf_dlna_preview_set_meta(const char * title, const char * artist,
                                 const char * album, const char * format,
                                 const char * cover_path, uint64_t pos_ms, uint64_t dur_ms)
{
    pthread_mutex_lock(&g_lock);
    snprintf(g_state.title, sizeof(g_state.title), "%s", title ? title : "");
    snprintf(g_state.artist, sizeof(g_state.artist), "%s", artist ? artist : "");
    snprintf(g_state.album, sizeof(g_state.album), "%s", album ? album : "");
    snprintf(g_state.format, sizeof(g_state.format), "%s", format ? format : "FLAC");
    snprintf(g_state.cover_path, sizeof(g_state.cover_path), "%s", cover_path ? cover_path : "");
    g_state.position_ms = pos_ms;
    g_state.duration_ms = dur_ms;
    g_state.buffering = false;
    g_state.paused = false;
    g_state.seq++;
    pthread_mutex_unlock(&g_lock);
}
#endif
