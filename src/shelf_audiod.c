/* System audio service for Shelf (shelf-audiod).
 *
 * Owns the audio output, global volume/mute and the system-wide DSP/EQ, and
 * accepts PCM from media clients over a Unix socket. It has no knowledge of
 * music libraries, queues or codecs: shelf-musicd and future apps hand it
 * already-decoded interleaved s16le frames.
 *
 *   control socket  SHELF_AUDIOD_CTL   "v1 <command>\n" -> "ok ..."/"err ..."
 *   PCM socket      SHELF_AUDIOD_PCM   "v1 open rate=.. channels=.. format=s16le
 *                                       app=.. priority=..\n" then raw frames
 *   state snapshot  SHELF_AUDIOD_STATE rewritten on change and every 500 ms
 *   eq snapshot     SHELF_AUDIOD_EQ    written on change (read by Settings UI)
 *
 * One active stream at a time. A new client with a higher priority preempts
 * the current one; a graceful end drains the output, an explicit stream_abort
 * drops it immediately so controls (stop/next/seek) stay responsive.
 */
#define _GNU_SOURCE
#include "shelf.h"
#include "shelf_crash.h"
#include "shelf_aout.h"
#include "shelf_audioc.h"
#include "shelf_dsp.h"
#include "shelf_eq.h"

#include <ctype.h>
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <math.h>
#include <poll.h>
#include <signal.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/time.h>
#include <sys/un.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

#define DEFAULT_VOLUME 60
#define DEFAULT_VOLUME_STEP 5
#define HW_VOLUME_MAX_RAW 230
#define HW_VOLUME_DB_PER_STEP 0.34
#define PERIOD_FRAMES 1024
#define MAX_PENDING_FRAMES (PERIOD_FRAMES * 4)

typedef struct {
    int volume;
    int max_volume;
    bool boot_fixed;
    int boot_volume;
    int gain_mode;
    int volume_step;
    bool muted;
    int use_sw_gain;
    int sw_gain_percent;
    char output[32];
    char output_pref[32];
    char output_cfg_path[PATH_MAX];
    char volume_cfg_path[PATH_MAX];
    bool usb_present;
    int usb_card;
    char usb_label[64];
    shelf_eq_config_t eq;
    char eq_cfg_path[PATH_MAX];
    bool eq_dirty;
    uint64_t eq_dirty_since;
    bool quit;

    /* Active PCM client. */
    int client_fd;
    char client_app[33];
    int client_priority;
    unsigned int rate;
    unsigned int channels;
    shelf_aout_t * aout;
    int bt_fd;
    pid_t bt_pid;
    bool bt_active;
    shelf_dsp_t dsp;
    int16_t * pcm;
    size_t pending_bytes;
} audiod_t;

static audiod_t g;

static uint64_t monotonic_ms(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint64_t) ts.tv_sec * 1000ull + (uint64_t) ts.tv_nsec / 1000000ull;
}

static int gain_mode_attenuation_raw(void)
{
    if (g.gain_mode == SHELF_GAIN_ULTRA_LOW) return 24;
    if (g.gain_mode == SHELF_GAIN_STANDARD) return 12;
    return 0;
}

static const char * gain_mode_name(void)
{
    if (g.gain_mode == SHELF_GAIN_ULTRA_LOW) return "ultra_low";
    if (g.gain_mode == SHELF_GAIN_HIGH) return "high";
    return "standard";
}

static int volume_percent_to_raw(int percent)
{
    int raw;
    if (percent <= 0) {
        raw = HW_VOLUME_MAX_RAW;
    } else {
        if (percent >= 100) percent = 100;
        double v = (double) percent / 100.0;
        double db = -70.0 * (1.0 - pow(v, 0.53));
        raw = (int) lround(-db / HW_VOLUME_DB_PER_STEP);
    }
    raw += gain_mode_attenuation_raw();
    if (raw < 0) raw = 0;
    if (raw > HW_VOLUME_MAX_RAW) raw = HW_VOLUME_MAX_RAW;
    return raw;
}

/* Software fallback follows the same dB curve as the codec volume. */
static int volume_percent_to_sw_gain(int percent)
{
    if (percent <= 0) return 0;
    if (percent >= 100) percent = 100;
    double v = (double) percent / 100.0;
    double db = -70.0 * (1.0 - pow(v, 0.53));
    int gain = (int) lround(pow(10.0, db / 20.0) * 100.0);
    double mode_db = -(double) gain_mode_attenuation_raw() * HW_VOLUME_DB_PER_STEP;
    gain = (int) lround((double) gain * pow(10.0, mode_db / 20.0));
    if (gain < 0) gain = 0;
    if (gain > 100) gain = 100;
    return gain;
}

static void apply_gain_mode(void)
{
    bool low = g.gain_mode != SHELF_GAIN_HIGH;
    int ok = shelf_aout_set_headphone_level(low);
    shelf_log("gain: mode=%s, headphone-level=%s%s", gain_mode_name(),
              low ? "low" : "high", ok ? "" : " (unavailable)");
}

static void apply_volume(void)
{
    int raw = volume_percent_to_raw(g.volume);
    /* The internal codec has hardware volume; USB DACs and Bluetooth use
     * software gain. */
    int hw = strcmp(g.output, "internal") == 0 ? shelf_aout_set_volume_raw(0, raw) : 0;
    g.use_sw_gain = hw ? 0 : 1;
    g.sw_gain_percent = hw ? 100 : volume_percent_to_sw_gain(g.volume);
    shelf_log("volume: %d%% (max %d%%) -> raw %d, hardware=%s, software-gain=%d%%%s",
              g.volume, g.max_volume, raw, hw ? "yes" : "no", g.sw_gain_percent,
              g.muted ? " (muted)" : "");
}

/* ---- Bluetooth output via BlueALSA's ALSA plugin (aplay child) ---- */

static void bt_output_close(void);

static bool bt_output_open(unsigned int rate)
{
    if (rate == 0) return false;
    if (g.bt_active) bt_output_close();
    int p[2];
    if (pipe(p) != 0) return false;
    pid_t pid = fork();
    if (pid < 0) {
        close(p[0]);
        close(p[1]);
        return false;
    }
    if (pid == 0) {
        setsid();
        dup2(p[0], STDIN_FILENO);
        int log = open("/tmp/shelf-audiod-bt.log", O_WRONLY | O_CREAT | O_APPEND, 0644);
        if (log >= 0) {
            dup2(log, STDOUT_FILENO);
            dup2(log, STDERR_FILENO);
            if (log > 2) close(log);
        }
        close(p[0]);
        close(p[1]);
        char rbuf[16];
        snprintf(rbuf, sizeof(rbuf), "%u", rate);
        /* Use plug:bluealsa so alsa-lib converts sample rates when the track
         * rate differs from the negotiated A2DP transport rate. */
        char * argv[] = {
            (char *) "/usr/bin/aplay", (char *) "-q", (char *) "-D", (char *) "plug:bluealsa",
            (char *) "-t", (char *) "raw", (char *) "-f", (char *) "S16_LE",
            (char *) "-r", rbuf, (char *) "-c", (char *) "2",
            (char *) "--period-time=100000", NULL
        };
        execv(argv[0], argv);
        _exit(127);
    }
    close(p[0]);
    /* Catch immediate open/exec failures (e.g. no bluealsa PCM) before
     * claiming the stream opened successfully. */
    usleep(40000);
    int st = 0;
    pid_t w = waitpid(pid, &st, WNOHANG);
    if (w == pid) {
        close(p[1]);
        shelf_log("output: Bluetooth aplay exited immediately (status=0x%x)", st);
        return false;
    }
    int flags = fcntl(p[1], F_GETFL, 0);
    if (flags >= 0) fcntl(p[1], F_SETFL, flags | O_NONBLOCK);
    g.bt_fd = p[1];
    g.bt_pid = pid;
    g.bt_active = true;
    shelf_log("output: Bluetooth aplay opened at %uHz (pid %d)", rate, (int) pid);
    return true;
}

static void bt_output_close(void)
{
    if (!g.bt_active) return;
    g.bt_active = false;
    if (g.bt_fd >= 0) {
        close(g.bt_fd);
        g.bt_fd = -1;
    }
    if (g.bt_pid > 0) {
        for (int i = 0; i < 30; i++) {
            pid_t w = waitpid(g.bt_pid, NULL, WNOHANG);
            if (w == g.bt_pid || (w < 0 && errno == ECHILD)) { g.bt_pid = -1; break; }
            usleep(10000);
        }
        if (g.bt_pid > 0) {
            kill(g.bt_pid, SIGTERM);
            waitpid(g.bt_pid, NULL, 0);
            g.bt_pid = -1;
        }
    }
}

static int bt_output_write(const int16_t * pcm, uint32_t frames)
{
    if (!g.bt_active || g.bt_fd < 0) return -1;
    const char * p = (const char *) pcm;
    size_t left = (size_t) frames * 2 * sizeof(int16_t);
    uint64_t deadline = monotonic_ms() + 500;
    while (left > 0) {
        ssize_t n = write(g.bt_fd, p, left);
        if (n > 0) {
            p += n;
            left -= (size_t) n;
            continue;
        }
        if (n < 0 && errno == EINTR) continue;
        if (n < 0 && (errno == EAGAIN || errno == EWOULDBLOCK)) {
            if (monotonic_ms() >= deadline) return -1;
            struct pollfd pf = { .fd = g.bt_fd, .events = POLLOUT };
            int pr = poll(&pf, 1, 20);
            if (pr > 0 && (pf.revents & (POLLERR | POLLHUP))) return -1;
            continue;
        }
        return -1;
    }
    return 0;
}

static void write_state(void)
{
    bool streaming = g.client_fd >= 0;
    FILE * f = fopen(SHELF_AUDIOD_STATE ".tmp", "w");
    if (!f) return;
    fprintf(f, "version=%d\n", SHELF_AUDIOC_PROTO_VERSION);
    fprintf(f, "volume=%d\n", g.volume);
    fprintf(f, "max_volume=%d\n", g.max_volume);
    fprintf(f, "boot_fixed=%d\n", g.boot_fixed ? 1 : 0);
    fprintf(f, "boot_volume=%d\n", g.boot_volume);
    fprintf(f, "gain_mode=%d\n", g.gain_mode);
    fprintf(f, "volume_step=%d\n", g.volume_step);
    fprintf(f, "muted=%d\n", g.muted ? 1 : 0);
    fprintf(f, "output=%s\n", g.output);
    fprintf(f, "usb_dac=%d\n", g.usb_present ? 1 : 0);
    fprintf(f, "usb_dac_name=%s\n", g.usb_present ? g.usb_label : "");
    fprintf(f, "eq_enabled=%d\n", g.eq.enabled ? 1 : 0);
    fprintf(f, "eq_preset=%d\n", g.eq.preset);
    fprintf(f, "tone_mode=%d\n", g.eq.tone_mode);
    fprintf(f, "peq_enabled=%d\n", g.eq.peq_enabled ? 1 : 0);
    fprintf(f, "mseb_enabled=%d\n", g.eq.mseb_enabled ? 1 : 0);
    fprintf(f, "crossfeed_enabled=%d\n", g.eq.crossfeed_enabled ? 1 : 0);
    fprintf(f, "crossfeed=%d\n", (int) lroundf(g.eq.crossfeed * 100.0f));
    fprintf(f, "crossfeed_angle=%d\n", g.eq.crossfeed_angle);
    fprintf(f, "width_enabled=%d\n", g.eq.width_enabled ? 1 : 0);
    fprintf(f, "width_pct=%d\n", (int) lroundf(g.eq.width * 100.0f));
    fprintf(f, "bass_enabled=%d\n", g.eq.bass_enabled ? 1 : 0);
    fprintf(f, "bass_level=%d\n", g.eq.bass_level);
    fprintf(f, "haas_enabled=%d\n", g.eq.haas_enabled ? 1 : 0);
    fprintf(f, "haas_level=%d\n", g.eq.haas_level);
    fprintf(f, "anti_enabled=%d\n", g.eq.anti_enabled ? 1 : 0);
    fprintf(f, "anti_level=%d\n", g.eq.anti_level);
    fprintf(f, "fade_enabled=%d\n", g.eq.fade_enabled ? 1 : 0);
    fprintf(f, "fade_ms=%d\n", g.eq.fade_ms);
    fprintf(f, "fade_in_ms=%d\n", g.eq.fade_in_ms);
    fprintf(f, "fade_out_ms=%d\n", g.eq.fade_out_ms);
    fprintf(f, "fade_overlap_ms=%d\n", g.eq.fade_overlap_ms);
    fprintf(f, "fade_on_auto=%d\n", g.eq.fade_on_auto ? 1 : 0);
    fprintf(f, "fade_on_manual=%d\n", g.eq.fade_on_manual ? 1 : 0);
    fprintf(f, "fade_on_pause=%d\n", g.eq.fade_on_pause ? 1 : 0);
    fprintf(f, "fade_skip_album=%d\n", g.eq.fade_skip_album ? 1 : 0);
    fprintf(f, "streaming=%d\n", streaming ? 1 : 0);
    fprintf(f, "source=%s\n", streaming ? g.client_app : "");
    fprintf(f, "rate=%u\n", streaming ? g.rate : 0u);
    fclose(f);
    rename(SHELF_AUDIOD_STATE ".tmp", SHELF_AUDIOD_STATE);
}

static void reply_line(int fd, const char * fmt, ...)
{
    char buf[512];
    va_list ap;
    va_start(ap, fmt);
    int n = vsnprintf(buf, sizeof(buf) - 2, fmt, ap);
    va_end(ap);
    if (n < 0) return;
    if (n > (int) sizeof(buf) - 2) n = (int) sizeof(buf) - 2;
    buf[n++] = '\n';
    size_t done = 0;
    while (done < (size_t) n) {
        ssize_t w = send(fd, buf + done, (size_t) n - done, MSG_NOSIGNAL);
        if (w < 0) {
            if (errno == EINTR) continue;
            return;
        }
        done += (size_t) w;
    }
}

/* ------------------------------------------------------------- PCM stream */

static void stream_reset(const char * reason)
{
    bool had_client = g.client_fd >= 0;
    if (g.client_fd >= 0) {
        close(g.client_fd);
        g.client_fd = -1;
    }
    if (g.aout) {
        shelf_aout_close(g.aout);
        g.aout = NULL;
    }
    bt_output_close();
    free(g.pcm);
    g.pcm = NULL;
    g.pending_bytes = 0;
    if (had_client)
        shelf_log("stream ended (%s): app=%s", reason, g.client_app);
    g.client_app[0] = '\0';
    g.client_priority = 0;
    g.rate = 0;
    g.channels = 0;
    write_state();
}

/* Natural end: let the buffered tail play out before closing the output. */
static void stream_finish_drain(void)
{
    if (g.aout) shelf_aout_drain(g.aout);
    stream_reset("end of stream");
}

/* --------------------------------------------------------- output routing */

static const char * effective_output(void)
{
    if (strcmp(g.output_pref, "bluetooth") == 0) return "bluetooth";
    if (strcmp(g.output_pref, "usb_dac") == 0 && g.usb_present) return "usb_dac";
    return "internal";
}

static int output_card_for(const char * name)
{
    if (strcmp(name, "usb_dac") == 0 && g.usb_present) return g.usb_card;
    return 0;
}

/* Switches the active route. If a stream is playing, the PCM device is
 * reopened on the new card; on failure the old device stays active. */
static int retarget_output(const char * target)
{
    if (strcmp(g.output, target) == 0) return 0;
    if (g.client_fd >= 0) {
        if (strcmp(target, "bluetooth") == 0) {
            if (!bt_output_open(g.rate)) return -1;
            if (g.aout) { shelf_aout_close(g.aout); g.aout = NULL; }
        } else {
            shelf_aout_t * na = shelf_aout_open(output_card_for(target), 0,
                                                g.rate, g.channels);
            if (!na) return -1;
            bt_output_close();
            if (g.aout) shelf_aout_close(g.aout);
            g.aout = na;
        }
    }
    snprintf(g.output, sizeof(g.output), "%s", target);
    shelf_log("output: route %s", g.output);
    return 0;
}

static void update_output_presence(void)
{
    shelf_aout_prepare_host_mode();
    if (strcmp(g.output_pref, "bluetooth") == 0 && g.client_fd < 0)
        snprintf(g.output, sizeof(g.output), "bluetooth");
    shelf_aout_device_t devs[SHELF_AOUT_MAX_DEVICES];
    int n = shelf_aout_list_devices(devs, SHELF_AOUT_MAX_DEVICES);
    bool usb = false;
    int card = -1;
    char label[64] = "";
    for (int i = 0; i < n; i++) {
        if (!devs[i].usb) continue;
        usb = true;
        card = devs[i].card;
        snprintf(label, sizeof(label), "%s", devs[i].label);
        break;
    }
    if (usb == g.usb_present &&
        (!usb || (card == g.usb_card && strcmp(label, g.usb_label) == 0)))
        return;

    bool had = g.usb_present;
    g.usb_present = usb;
    g.usb_card = card;
    snprintf(g.usb_label, sizeof(g.usb_label), "%s", label);
    if (usb)
        shelf_log("output: USB DAC detected: %s (card %d)", g.usb_label, g.usb_card);
    else if (had)
        shelf_log("output: USB DAC removed");

    const char * target = effective_output();
    if (strcmp(g.output, target) == 0) {
        write_state();
        return;
    }
    if (strcmp(target, "internal") == 0) {
        if (g.client_fd >= 0) stream_reset("output removed");
        snprintf(g.output, sizeof(g.output), "internal");
        apply_volume();
    } else if (strcmp(target, "bluetooth") == 0) {
        if (retarget_output("bluetooth") != 0)
            shelf_log("output: cannot open Bluetooth output");
        else
            apply_volume();
    } else if (retarget_output("usb_dac") != 0) {
        shelf_log("output: cannot open USB DAC %s", g.usb_label);
    } else {
        apply_volume();
    }
    write_state();
}

static void load_output_cfg(void)
{
    snprintf(g.output_pref, sizeof(g.output_pref), "internal");
    snprintf(g.output, sizeof(g.output), "internal");
    FILE * f = fopen(g.output_cfg_path, "r");
    if (!f) return;
    char line[128];
    while (fgets(line, sizeof(line), f)) {
        char * nl = strpbrk(line, "\r\n");
        if (nl) *nl = '\0';
        if (strncmp(line, "output=", 7) != 0) continue;
        const char * v = line + 7;
        if (strcmp(v, "usb_dac") == 0)
            snprintf(g.output_pref, sizeof(g.output_pref), "usb_dac");
        else if (strcmp(v, "bluetooth") == 0)
            snprintf(g.output_pref, sizeof(g.output_pref), "bluetooth");
        else if (strcmp(v, "internal") == 0)
            snprintf(g.output_pref, sizeof(g.output_pref), "internal");
    }
    fclose(f);
}

static void save_output_cfg(void)
{
    char tmp[PATH_MAX + 8];
    if (snprintf(tmp, sizeof(tmp), "%s.tmp", g.output_cfg_path) >= (int) sizeof(tmp))
        return;
    FILE * f = fopen(tmp, "w");
    if (!f) {
        shelf_log("cannot write %s: %s", g.output_cfg_path, strerror(errno));
        return;
    }
    fprintf(f, "# shelf audio output\noutput=%s\n", g.output_pref);
    fflush(f);
    int fd = fileno(f);
    if (fd >= 0) fsync(fd);
    fclose(f);
    if (rename(tmp, g.output_cfg_path) != 0)
        shelf_log("cannot write %s: %s", g.output_cfg_path, strerror(errno));
}

/* Processes one block in place: system EQ + volume/mute gain, then output.
 * Returns 0 on success, -1 when the output device failed. */
static int process_frames(int16_t * pcm, uint32_t frames)
{
    shelf_dsp_process(&g.dsp, pcm, frames);
    int gain = g.muted ? 0 : (g.use_sw_gain ? g.sw_gain_percent : 100);
    if (gain != 100) {
        for (uint32_t i = 0; i < frames * 2; i++)
            pcm[i] = (int16_t) ((int32_t) pcm[i] * gain / 100);
    }
    if (g.bt_active) return bt_output_write(pcm, frames);
    if (!g.aout) return -1;
    return shelf_aout_write(g.aout, pcm, frames);
}

static void handle_stream(void)
{
    if (g.client_fd < 0 || !g.pcm) return;
    size_t frame_bytes = (size_t) g.channels * sizeof(int16_t);
    size_t period_bytes = (size_t) PERIOD_FRAMES * frame_bytes;
    size_t cap = (size_t) MAX_PENDING_FRAMES * frame_bytes;

    size_t avail = cap - g.pending_bytes;
    if (avail > period_bytes) avail = period_bytes;
    if (avail == 0) return;

    ssize_t n = read(g.client_fd, (uint8_t *) g.pcm + g.pending_bytes, avail);
    if (n < 0) {
        if (errno == EINTR) return;
        shelf_log("stream read: %s", strerror(errno));
        stream_reset("read error");
        return;
    }
    if (n == 0) {
        size_t left_frames = g.pending_bytes / frame_bytes;
        if (left_frames > 0) {
            if (process_frames(g.pcm, (uint32_t) left_frames) != 0) {
                stream_reset("output error");
                return;
            }
        }
        stream_finish_drain();
        return;
    }
    g.pending_bytes += (size_t) n;
    while (g.pending_bytes >= period_bytes) {
        if (process_frames(g.pcm, PERIOD_FRAMES) != 0) {
            stream_reset("output error");
            return;
        }
        g.pending_bytes -= period_bytes;
        memmove(g.pcm, (uint8_t *) g.pcm + period_bytes, g.pending_bytes);
    }
}

/* ---------------------------------------------------------- socket helpers */

static int listen_unix(const char * path)
{
    int fd = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
    if (fd < 0) {
        shelf_log("socket: %s", strerror(errno));
        return -1;
    }
    struct sockaddr_un addr;
    memset(&addr, 0, sizeof(addr));
    addr.sun_family = AF_UNIX;
    if (snprintf(addr.sun_path, sizeof(addr.sun_path), "%s", path) >=
        (int) sizeof(addr.sun_path)) {
        close(fd);
        return -1;
    }
    unlink(path);
    if (bind(fd, (struct sockaddr *) &addr, sizeof(addr)) != 0) {
        shelf_log("bind %s failed: %s", path, strerror(errno));
        close(fd);
        return -1;
    }
    chmod(path, 0666);
    if (listen(fd, 4) != 0) {
        shelf_log("listen %s failed: %s", path, strerror(errno));
        close(fd);
        return -1;
    }
    return fd;
}

static void set_fd_timeouts(int fd, int ms)
{
    struct timeval tv;
    tv.tv_sec = ms / 1000;
    tv.tv_usec = (ms % 1000) * 1000;
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv));
}

/* Reads one '\n'-terminated line (or until the peer closes). Returns length
 * or -1 on timeout/error. */
static int read_line_fd(int fd, char * out, size_t size)
{
    size_t n = 0;
    while (n + 1 < size) {
        char c;
        ssize_t r = read(fd, &c, 1);
        if (r < 0) {
            if (errno == EINTR) continue;
            return -1;
        }
        if (r == 0) break;
        if (c == '\n') break;
        if (c != '\r') out[n++] = c;
    }
    out[n] = '\0';
    return (int) n;
}

/* --------------------------------------------------------- control channel */

static int parse_on_off(const char * s)
{
    if (!s) return -1;
    if (strcmp(s, "on") == 0) return 1;
    if (strcmp(s, "off") == 0) return 0;
    return -1;
}

static int clamp_int_range(int v, int lo, int hi)
{
    if (v < lo) return lo;
    if (v > hi) return hi;
    return v;
}

static void save_volume_cfg(void)
{
    if (!g.volume_cfg_path[0]) return;
    char tmp[PATH_MAX + 8];
    if (snprintf(tmp, sizeof(tmp), "%s.tmp", g.volume_cfg_path) >= (int) sizeof(tmp))
        return;
    FILE * f = fopen(tmp, "w");
    if (!f) {
        shelf_log("cannot write %s: %s", g.volume_cfg_path, strerror(errno));
        return;
    }
    fprintf(f, "# shelf system volume\nvolume=%d\nmax_volume=%d\nboot_fixed=%d\n"
               "boot_volume=%d\ngain_mode=%d\nvolume_step=%d\n",
            g.volume, g.max_volume, g.boot_fixed ? 1 : 0, g.boot_volume,
            g.gain_mode, g.volume_step);
    fflush(f);
    int fd = fileno(f);
    if (fd >= 0) fsync(fd);
    fclose(f);
    if (rename(tmp, g.volume_cfg_path) != 0)
        shelf_log("cannot write %s: %s", g.volume_cfg_path, strerror(errno));
}

static void load_volume_cfg(void)
{
    FILE * f = fopen(g.volume_cfg_path, "r");
    if (!f) return;
    char line[128];
    while (fgets(line, sizeof(line), f)) {
        char * nl = strpbrk(line, "\r\n");
        if (nl) *nl = '\0';
        if (strncmp(line, "volume=", 7) == 0) g.volume = atoi(line + 7);
        else if (strncmp(line, "max_volume=", 11) == 0) g.max_volume = atoi(line + 11);
        else if (strncmp(line, "boot_fixed=", 11) == 0) g.boot_fixed = atoi(line + 11) != 0;
        else if (strncmp(line, "boot_volume=", 12) == 0) g.boot_volume = atoi(line + 12);
        else if (strncmp(line, "gain_mode=", 10) == 0) g.gain_mode = atoi(line + 10);
        else if (strncmp(line, "volume_step=", 12) == 0) g.volume_step = atoi(line + 12);
    }
    fclose(f);

    g.max_volume = clamp_int_range(g.max_volume, 0, 100);
    g.volume = clamp_int_range(g.volume, 0, g.max_volume);
    g.boot_volume = clamp_int_range(g.boot_volume, 0, g.max_volume);
    if (g.gain_mode < SHELF_GAIN_ULTRA_LOW || g.gain_mode > SHELF_GAIN_HIGH)
        g.gain_mode = SHELF_GAIN_STANDARD;
    g.volume_step = clamp_int_range(g.volume_step, 1, 5);
    if (g.boot_fixed) g.volume = g.boot_volume;
}

static float clamp_float_range(float v, float lo, float hi)
{
    if (v < lo) return lo;
    if (v > hi) return hi;
    return v;
}

static void eq_changed(void)
{
    if (!shelf_eq_save(SHELF_AUDIOD_EQ, &g.eq))
        shelf_log("cannot write %s: %s", SHELF_AUDIOD_EQ, strerror(errno));
    g.eq_dirty = true;
    g.eq_dirty_since = monotonic_ms();
    if (g.client_fd >= 0 && (g.aout || g.bt_active))
        shelf_dsp_configure(&g.dsp, &g.eq);
    write_state();
}

static void handle_ctl_line(int fd, char * line)
{
    if (strncmp(line, "v1 ", 3) != 0) {
        reply_line(fd, "err bad_version");
        return;
    }
    char * cmd = line + 3;

    if (strcmp(cmd, "get_status") == 0) {
        reply_line(fd,
                   "ok version=%d volume=%d max_volume=%d boot_fixed=%d boot_volume=%d "
                   "gain_mode=%d volume_step=%d muted=%d output=%s usb_dac=%d eq_enabled=%d "
                   "eq_preset=%d streaming=%d rate=%u source=%s",
                   SHELF_AUDIOC_PROTO_VERSION, g.volume, g.max_volume,
                   g.boot_fixed ? 1 : 0, g.boot_volume, g.gain_mode, g.volume_step,
                   g.muted ? 1 : 0, g.output, g.usb_present ? 1 : 0, g.eq.enabled ? 1 : 0,
                   g.eq.preset, g.client_fd >= 0 ? 1 : 0,
                   g.client_fd >= 0 ? g.rate : 0u,
                   g.client_fd >= 0 ? g.client_app : "");
    } else if (strncmp(cmd, "set_volume ", 11) == 0) {
        int v = clamp_int_range(atoi(cmd + 11), 0, g.max_volume);
        if (v != g.volume) {
            g.volume = v;
            apply_volume();
            save_volume_cfg();
            write_state();
        }
        reply_line(fd, "ok volume=%d", g.volume);
    } else if (strncmp(cmd, "set_max_volume ", 15) == 0) {
        g.max_volume = clamp_int_range(atoi(cmd + 15), 0, 100);
        g.volume = clamp_int_range(g.volume, 0, g.max_volume);
        g.boot_volume = clamp_int_range(g.boot_volume, 0, g.max_volume);
        apply_volume();
        save_volume_cfg();
        write_state();
        reply_line(fd, "ok max_volume=%d volume=%d boot_volume=%d",
                   g.max_volume, g.volume, g.boot_volume);
    } else if (strncmp(cmd, "set_boot_fixed ", 15) == 0) {
        g.boot_fixed = atoi(cmd + 15) != 0;
        save_volume_cfg();
        write_state();
        reply_line(fd, "ok boot_fixed=%d", g.boot_fixed ? 1 : 0);
    } else if (strncmp(cmd, "set_boot_volume ", 16) == 0) {
        g.boot_volume = clamp_int_range(atoi(cmd + 16), 0, g.max_volume);
        save_volume_cfg();
        write_state();
        reply_line(fd, "ok boot_volume=%d", g.boot_volume);
    } else if (strncmp(cmd, "set_gain_mode ", 14) == 0) {
        int mode = atoi(cmd + 14);
        if (mode < SHELF_GAIN_ULTRA_LOW || mode > SHELF_GAIN_HIGH) {
            reply_line(fd, "err bad_gain_mode");
        } else {
            g.gain_mode = mode;
            apply_gain_mode();
            apply_volume();
            save_volume_cfg();
            write_state();
            reply_line(fd, "ok gain_mode=%d", g.gain_mode);
        }
    } else if (strncmp(cmd, "set_volume_step ", 16) == 0) {
        g.volume_step = clamp_int_range(atoi(cmd + 16), 1, 5);
        save_volume_cfg();
        write_state();
        reply_line(fd, "ok volume_step=%d", g.volume_step);
    } else if (strncmp(cmd, "set_mute ", 9) == 0) {
        g.muted = atoi(cmd + 9) != 0;
        shelf_log("mute: %s", g.muted ? "on" : "off");
        write_state();
        reply_line(fd, "ok muted=%d", g.muted ? 1 : 0);
    } else if (strncmp(cmd, "set_output ", 11) == 0) {
        const char * name = cmd + 11;
        if (strcmp(name, "internal") != 0 && strcmp(name, "usb_dac") != 0 &&
            strcmp(name, "bluetooth") != 0) {
            reply_line(fd, "err unsupported_output");
        } else if (strcmp(name, "usb_dac") == 0 && !g.usb_present) {
            reply_line(fd, "err no_usb_dac");
        } else if (strcmp(name, "bluetooth") == 0 &&
                   access("/sys/class/bluetooth/hci0", F_OK) != 0) {
            reply_line(fd, "err no_bluetooth");
        } else if (retarget_output(name) != 0) {
            reply_line(fd, "err output_unavailable");
        } else {
            snprintf(g.output_pref, sizeof(g.output_pref), "%s", name);
            save_output_cfg();
            apply_volume();
            shelf_log("output: selected %s", g.output_pref);
            write_state();
            reply_line(fd, "ok output=%s", g.output);
        }
    } else if (strcmp(cmd, "eq on") == 0) {
        g.eq.enabled = true;
        g.eq.peq_enabled = false;
        g.eq.mseb_enabled = false;
        g.eq.tone_mode = SHELF_TONE_GRAPHIC;
        eq_changed();
        reply_line(fd, "ok eq_enabled=1");
    } else if (strcmp(cmd, "eq off") == 0) {
        g.eq.enabled = false;
        eq_changed();
        reply_line(fd, "ok eq_enabled=0");
    } else if (strncmp(cmd, "eq preset ", 10) == 0) {
        int preset = atoi(cmd + 10);
        if (shelf_eq_set_preset(&g.eq, preset)) {
            eq_changed();
            reply_line(fd, "ok eq_preset=%d", g.eq.preset);
        } else {
            reply_line(fd, "err bad_preset");
        }
    } else if (strncmp(cmd, "eq band ", 8) == 0) {
        int band = 0, value = 0;
        if (sscanf(cmd + 8, "%d %d", &band, &value) == 2 &&
            band >= 0 && band < SHELF_EQ_BANDS) {
            if (value < SHELF_EQ_BAND_MIN_DB) value = SHELF_EQ_BAND_MIN_DB;
            if (value > SHELF_EQ_BAND_MAX_DB) value = SHELF_EQ_BAND_MAX_DB;
            g.eq.gain_db[band] = value;
            g.eq.preset = -1;
            eq_changed();
            reply_line(fd, "ok");
        } else {
            reply_line(fd, "err bad_band");
        }
    } else if (strcmp(cmd, "eq reset") == 0) {
        g.eq.preset = 0;
        for (int i = 0; i < SHELF_EQ_BANDS; i++) g.eq.gain_db[i] = 0;
        eq_changed();
        reply_line(fd, "ok");
    } else if (strncmp(cmd, "tone ", 5) == 0) {
        const char * mode = cmd + 5;
        if (strncmp(mode, "mode ", 5) == 0) mode += 5;
        int m = -1;
        if (strcmp(mode, "graphic") == 0 || strcmp(mode, "eq") == 0) m = SHELF_TONE_GRAPHIC;
        else if (strcmp(mode, "peq") == 0) m = SHELF_TONE_PEQ;
        else if (strcmp(mode, "mseb") == 0) m = SHELF_TONE_MSEB;
        if (m < 0) {
            reply_line(fd, "err bad_tone_mode");
        } else {
            g.eq.tone_mode = m;
            eq_changed();
            reply_line(fd, "ok tone_mode=%d", m);
        }
    } else if (strncmp(cmd, "peq ", 4) == 0) {
        const char * arg = cmd + 4;
        int oo = parse_on_off(arg);
        if (oo >= 0) {
            g.eq.peq_enabled = oo != 0;
            if (oo) {
                g.eq.enabled = false;
                g.eq.mseb_enabled = false;
                g.eq.tone_mode = SHELF_TONE_PEQ;
            }
            eq_changed();
            reply_line(fd, "ok peq_enabled=%d", oo);
        } else if (strncmp(arg, "preamp ", 7) == 0) {
            g.eq.peq_preamp_db = clamp_float_range((float) atof(arg + 7), -12.0f, 12.0f);
            eq_changed();
            reply_line(fd, "ok peq_preamp=%.2f", (double) g.eq.peq_preamp_db);
        } else if (strncmp(arg, "band ", 5) == 0) {
            int idx = -1, type = -1;
            double freq = 0, gain = 0, q = 0;
            if (sscanf(arg + 5, "%d %lf %lf %lf %d", &idx, &freq, &gain, &q, &type) == 5 &&
                idx >= 0 && idx < SHELF_PEQ_BANDS) {
                shelf_peq_band_t * b = &g.eq.peq[idx];
                b->freq_hz = clamp_int_range((int) lround(freq), 20, 20000);
                b->gain_db = clamp_float_range((float) gain, -12.0f, 12.0f);
                b->q = clamp_float_range((float) q, 0.2f, 6.0f);
                b->type = clamp_int_range(type, 0, SHELF_PEQ_TYPE_HIGH_SHELF);
                b->enabled = true;
                eq_changed();
                reply_line(fd, "ok");
            } else {
                reply_line(fd, "err bad_peq_band");
            }
        } else if (strcmp(arg, "reset") == 0) {
            bool en = g.eq.peq_enabled;
            int mode = g.eq.tone_mode;
            shelf_eq_config_t def;
            shelf_eq_defaults(&def);
            for (int i = 0; i < SHELF_PEQ_BANDS; i++) g.eq.peq[i] = def.peq[i];
            g.eq.peq_preamp_db = 0.0f;
            g.eq.peq_enabled = en;
            g.eq.tone_mode = mode;
            eq_changed();
            reply_line(fd, "ok");
        } else {
            reply_line(fd, "err bad_peq");
        }
    } else if (strncmp(cmd, "mseb ", 5) == 0) {
        const char * arg = cmd + 5;
        int oo = parse_on_off(arg);
        if (oo >= 0) {
            g.eq.mseb_enabled = oo != 0;
            if (oo) {
                g.eq.enabled = false;
                g.eq.peq_enabled = false;
                g.eq.tone_mode = SHELF_TONE_MSEB;
            }
            eq_changed();
            reply_line(fd, "ok mseb_enabled=%d", oo);
        } else if (strcmp(arg, "reset") == 0) {
            for (int i = 0; i < SHELF_MSEB_CONTROLS; i++) g.eq.mseb[i] = 0;
            eq_changed();
            reply_line(fd, "ok");
        } else {
            int idx = -1, value = 0;
            if (sscanf(arg, "%d %d", &idx, &value) == 2 &&
                idx >= 0 && idx < SHELF_MSEB_CONTROLS) {
                g.eq.mseb[idx] = clamp_int_range(value, -100, 100);
                eq_changed();
                reply_line(fd, "ok");
            } else {
                reply_line(fd, "err bad_mseb");
            }
        }
    } else if (strncmp(cmd, "width ", 6) == 0) {
        const char * arg = cmd + 6;
        int oo = parse_on_off(arg);
        if (oo >= 0) {
            g.eq.width_enabled = oo != 0;
            eq_changed();
            reply_line(fd, "ok width_enabled=%d", oo);
        } else {
            char * end = NULL;
            float v = strtof(arg, &end);
            if (end && end != arg) {
                g.eq.width = clamp_float_range(v, 0.0f, 2.0f);
                eq_changed();
                reply_line(fd, "ok width=%.2f", (double) g.eq.width);
            } else {
                reply_line(fd, "err bad_width");
            }
        }
    } else if (strncmp(cmd, "crossfeed ", 10) == 0) {
        const char * arg = cmd + 10;
        if (strncmp(arg, "angle ", 6) == 0) {
            int a = atoi(arg + 6);
            if (a != 0 && a != 30 && a != 45 && a != 60 && a != 90) {
                reply_line(fd, "err bad_crossfeed_angle");
            } else {
                g.eq.crossfeed_angle = a;
                eq_changed();
                reply_line(fd, "ok crossfeed_angle=%d", a);
            }
        } else {
            int oo = parse_on_off(arg);
            if (oo >= 0) {
                g.eq.crossfeed_enabled = oo != 0;
                eq_changed();
                reply_line(fd, "ok crossfeed_enabled=%d", oo);
            } else {
                float v = (float) atoi(arg) / 100.0f;
                g.eq.crossfeed = clamp_float_range(v, 0.0f, 1.0f);
                eq_changed();
                reply_line(fd, "ok crossfeed=%d", (int) lroundf(g.eq.crossfeed * 100.0f));
            }
        }
    } else if (strncmp(cmd, "bass ", 5) == 0) {
        const char * arg = cmd + 5;
        int oo = parse_on_off(arg);
        if (oo >= 0) {
            g.eq.bass_enabled = oo != 0;
            eq_changed();
            reply_line(fd, "ok bass_enabled=%d", oo);
        } else {
            g.eq.bass_level = clamp_int_range(atoi(arg), 0, 100);
            eq_changed();
            reply_line(fd, "ok bass_level=%d", g.eq.bass_level);
        }
    } else if (strncmp(cmd, "haas ", 5) == 0) {
        const char * arg = cmd + 5;
        int oo = parse_on_off(arg);
        if (oo >= 0) {
            g.eq.haas_enabled = oo != 0;
            eq_changed();
            reply_line(fd, "ok haas_enabled=%d", oo);
        } else {
            g.eq.haas_level = clamp_int_range(atoi(arg), 0, 100);
            eq_changed();
            reply_line(fd, "ok haas_level=%d", g.eq.haas_level);
        }
    } else if (strncmp(cmd, "anti ", 5) == 0) {
        const char * arg = cmd + 5;
        int oo = parse_on_off(arg);
        if (oo >= 0) {
            g.eq.anti_enabled = oo != 0;
            eq_changed();
            reply_line(fd, "ok anti_enabled=%d", oo);
        } else {
            g.eq.anti_level = clamp_int_range(atoi(arg), 0, 100);
            eq_changed();
            reply_line(fd, "ok anti_level=%d", g.eq.anti_level);
        }
    } else if (strncmp(cmd, "fade ", 5) == 0) {
        const char * arg = cmd + 5;
        if (strncmp(arg, "in ", 3) == 0) {
            g.eq.fade_in_ms = clamp_int_range(atoi(arg + 3), 0, 10000);
            g.eq.fade_ms = g.eq.fade_in_ms;
            eq_changed();
            reply_line(fd, "ok fade_in_ms=%d", g.eq.fade_in_ms);
        } else if (strncmp(arg, "out ", 4) == 0) {
            g.eq.fade_out_ms = clamp_int_range(atoi(arg + 4), 0, 10000);
            eq_changed();
            reply_line(fd, "ok fade_out_ms=%d", g.eq.fade_out_ms);
        } else if (strncmp(arg, "overlap ", 8) == 0) {
            g.eq.fade_overlap_ms = clamp_int_range(atoi(arg + 8), 0, 10000);
            eq_changed();
            reply_line(fd, "ok fade_overlap_ms=%d", g.eq.fade_overlap_ms);
        } else if (strncmp(arg, "auto ", 5) == 0) {
            int oo = parse_on_off(arg + 5);
            if (oo >= 0) {
                g.eq.fade_on_auto = oo != 0;
                eq_changed();
                reply_line(fd, "ok fade_on_auto=%d", oo);
            } else reply_line(fd, "err bad_arg");
        } else if (strncmp(arg, "manual ", 7) == 0) {
            int oo = parse_on_off(arg + 7);
            if (oo >= 0) {
                g.eq.fade_on_manual = oo != 0;
                eq_changed();
                reply_line(fd, "ok fade_on_manual=%d", oo);
            } else reply_line(fd, "err bad_arg");
        } else if (strncmp(arg, "pause ", 6) == 0) {
            int oo = parse_on_off(arg + 6);
            if (oo >= 0) {
                g.eq.fade_on_pause = oo != 0;
                eq_changed();
                reply_line(fd, "ok fade_on_pause=%d", oo);
            } else reply_line(fd, "err bad_arg");
        } else if (strncmp(arg, "skip_album ", 11) == 0) {
            int oo = parse_on_off(arg + 11);
            if (oo >= 0) {
                g.eq.fade_skip_album = oo != 0;
                eq_changed();
                reply_line(fd, "ok fade_skip_album=%d", oo);
            } else reply_line(fd, "err bad_arg");
        } else {
            int oo = parse_on_off(arg);
            if (oo >= 0) {
                g.eq.fade_enabled = oo != 0;
                eq_changed();
                reply_line(fd, "ok fade_enabled=%d", oo);
            } else {
                int ms = clamp_int_range(atoi(arg), 0, 10000);
                g.eq.fade_ms = ms;
                g.eq.fade_in_ms = ms;
                g.eq.fade_out_ms = ms;
                g.eq.fade_overlap_ms = ms;
                eq_changed();
                reply_line(fd, "ok fade_ms=%d", g.eq.fade_ms);
            }
        }
    } else if (strcmp(cmd, "stream_abort") == 0) {
        if (g.client_fd >= 0) stream_reset("aborted");
        reply_line(fd, "ok");
    } else if (strcmp(cmd, "quit") == 0) {
        g.quit = true;
        reply_line(fd, "ok");
    } else {
        reply_line(fd, "err unknown_command");
    }
}

static void handle_ctl(int ctl_fd)
{
    int fd = accept(ctl_fd, NULL, NULL);
    if (fd < 0) return;
    set_fd_timeouts(fd, 300);
    char line[384];
    if (read_line_fd(fd, line, sizeof(line)) > 0) {
        shelf_log("ctl: %s", line);
        handle_ctl_line(fd, line);
    }
    close(fd);
}

/* --------------------------------------------------------------- PCM channel */

static bool sanitize_app_id(const char * in, char * out, size_t size)
{
    if (!in || !in[0] || size < 2) return false;
    size_t n = 0;
    for (const char * p = in; *p && n + 1 < size; p++) {
        if (isalnum((unsigned char) *p) || *p == '_' || *p == '-' || *p == '.')
            out[n++] = *p;
        else
            return false;
    }
    out[n] = '\0';
    return n > 0;
}

static void handle_pcm_accept(int pcm_fd)
{
    int fd = accept(pcm_fd, NULL, NULL);
    if (fd < 0) return;
    set_fd_timeouts(fd, 800);

    char line[288];
    if (read_line_fd(fd, line, sizeof(line)) <= 0 ||
        strncmp(line, "v1 open", 7) != 0) {
        reply_line(fd, "err bad_request");
        close(fd);
        return;
    }

    unsigned long rate = 0;
    unsigned long channels = 0;
    char format[16] = "";
    char app_raw[40] = "";
    int priority = 0;
    char * save = NULL;
    for (char * tok = strtok_r(line + 7, " ", &save); tok;
         tok = strtok_r(NULL, " ", &save)) {
        char * eq = strchr(tok, '=');
        if (!eq) continue;
        *eq = '\0';
        const char * key = tok;
        const char * val = eq + 1;
        if (strcmp(key, "rate") == 0) rate = strtoul(val, NULL, 10);
        else if (strcmp(key, "channels") == 0) channels = strtoul(val, NULL, 10);
        else if (strcmp(key, "format") == 0) snprintf(format, sizeof(format), "%s", val);
        else if (strcmp(key, "app") == 0) snprintf(app_raw, sizeof(app_raw), "%s", val);
        else if (strcmp(key, "priority") == 0) priority = atoi(val);
    }

    char app[33];
    if (strcmp(format, "s16le") != 0 || channels != 2 ||
        rate < 8000 || rate > 384000 || !sanitize_app_id(app_raw, app, sizeof(app))) {
        shelf_log("pcm open rejected: %s", line);
        reply_line(fd, "err bad_request");
        close(fd);
        return;
    }

    if (g.client_fd >= 0) {
        if (priority > g.client_priority || strcmp(app, g.client_app) == 0) {
            shelf_log("pcm: %s (priority %d) preempts %s (priority %d)",
                      app, priority, g.client_app, g.client_priority);
            stream_reset("preempted");
        } else {
            shelf_log("pcm: %s rejected, %s is active", app, g.client_app);
            reply_line(fd, "err busy");
            close(fd);
            return;
        }
    }

    const char * target = effective_output();
    int card = output_card_for(target);
    shelf_aout_t * aout = NULL;
    bool is_bt = strcmp(target, "bluetooth") == 0;
    if (is_bt) {
        if (!bt_output_open((unsigned int) rate)) {
            reply_line(fd, "err output_unavailable");
            close(fd);
            return;
        }
    } else {
        aout = shelf_aout_open(card, 0, (unsigned int) rate,
                               (unsigned int) channels);
        if (!aout) {
            reply_line(fd, "err output_unavailable");
            close(fd);
            return;
        }
    }
    size_t frame_bytes = (size_t) channels * sizeof(int16_t);
    int16_t * pcm = (int16_t *) malloc((size_t) MAX_PENDING_FRAMES * frame_bytes);
    if (!pcm) {
        if (aout) shelf_aout_close(aout);
        else bt_output_close();
        reply_line(fd, "err out_of_memory");
        close(fd);
        return;
    }

    set_fd_timeouts(fd, 0);
    g.client_fd = fd;
    snprintf(g.client_app, sizeof(g.client_app), "%s", app);
    g.client_priority = priority;
    g.rate = (unsigned int) rate;
    g.channels = (unsigned int) channels;
    g.aout = aout;
    g.pcm = pcm;
    g.pending_bytes = 0;
    if (strcmp(g.output, target) != 0) {
        snprintf(g.output, sizeof(g.output), "%s", target);
        apply_volume();
    }
    shelf_dsp_init(&g.dsp, (int) rate, &g.eq);
    shelf_log("pcm: stream from %s (%luHz, %lu ch, priority %d, output %s card %d)",
              app, rate, channels, priority, g.output, card);
    reply_line(fd, "ok stream=1 period=%d", PERIOD_FRAMES);
    write_state();
}

/* --------------------------------------------------------------------- main */

int main(void)
{
    signal(SIGPIPE, SIG_IGN);
    shelf_crash_install("shelf-audiod");

    memset(&g, 0, sizeof(g));
    g.client_fd = -1;
    g.volume = DEFAULT_VOLUME;
    g.max_volume = 100;
    g.boot_volume = DEFAULT_VOLUME;
    g.gain_mode = SHELF_GAIN_STANDARD;
    g.volume_step = DEFAULT_VOLUME_STEP;
    snprintf(g.output_pref, sizeof(g.output_pref), "internal");
    snprintf(g.output, sizeof(g.output), "internal");

    shelf_log("=== shelf-audiod starting (root=%s)", shelf_root());

    shelf_path(g.volume_cfg_path, sizeof(g.volume_cfg_path), "/volume.cfg");
    load_volume_cfg();
    apply_gain_mode();

    shelf_path(g.output_cfg_path, sizeof(g.output_cfg_path), "/output.cfg");
    load_output_cfg();
    update_output_presence();
    apply_volume();

    shelf_path(g.eq_cfg_path, sizeof(g.eq_cfg_path), "/audio.cfg");
    if (!shelf_eq_load(g.eq_cfg_path, &g.eq))
        shelf_eq_defaults(&g.eq);
    if (!shelf_eq_save(SHELF_AUDIOD_EQ, &g.eq))
        shelf_log("cannot write %s: %s", SHELF_AUDIOD_EQ, strerror(errno));
    shelf_log("eq: %s, preset %s", g.eq.enabled ? "on" : "off",
              shelf_eq_preset_name(g.eq.preset));

    int ctl_fd = listen_unix(SHELF_AUDIOD_CTL);
    int pcm_fd = listen_unix(SHELF_AUDIOD_PCM);
    if (ctl_fd < 0 || pcm_fd < 0) return 1;

    write_state();

    uint64_t last_state = monotonic_ms();
    uint64_t last_output_poll = last_state;
    while (!g.quit) {
        struct pollfd fds[3];
        fds[0].fd = ctl_fd;
        fds[0].events = POLLIN;
        fds[0].revents = 0;
        fds[1].fd = pcm_fd;
        fds[1].events = POLLIN;
        fds[1].revents = 0;
        nfds_t nfds = 2;
        int stream_fd = g.client_fd;
        if (stream_fd >= 0) {
            fds[2].fd = stream_fd;
            fds[2].events = POLLIN;
            fds[2].revents = 0;
            nfds = 3;
        }

        int pr = poll(fds, nfds, 200);
        if (pr > 0) {
            if (fds[0].revents & POLLIN) handle_ctl(ctl_fd);
            if (fds[1].revents & POLLIN) handle_pcm_accept(pcm_fd);
            if (nfds == 3 && g.client_fd == stream_fd &&
                (fds[2].revents & (POLLIN | POLLHUP | POLLERR)))
                handle_stream();
        }

        uint64_t now = monotonic_ms();
        if (now - last_state >= 500) {
            write_state();
            last_state = now;
        }
        if (now - last_output_poll >= 1000) {
            update_output_presence();
            last_output_poll = now;
        }
        if (g.eq_dirty && now - g.eq_dirty_since >= 1200) {
            if (!shelf_eq_save(g.eq_cfg_path, &g.eq))
                shelf_log("cannot write %s: %s", g.eq_cfg_path, strerror(errno));
            g.eq_dirty = false;
        }
    }

    if (g.eq_dirty) {
        if (!shelf_eq_save(g.eq_cfg_path, &g.eq))
            shelf_log("cannot write %s: %s", g.eq_cfg_path, strerror(errno));
        g.eq_dirty = false;
    }
    if (g.client_fd >= 0) stream_reset("shutdown");
    close(ctl_fd);
    close(pcm_fd);
    unlink(SHELF_AUDIOD_CTL);
    unlink(SHELF_AUDIOD_PCM);
    unlink(SHELF_AUDIOD_STATE);
    shelf_log("shelf-audiod exited");
    return 0;
}
