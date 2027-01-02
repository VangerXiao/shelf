/* Client library for the system audio service (shelf-audiod).
 *
 * No LVGL dependencies: the launcher, the music service and host test tools
 * all use the same client. The control channel is one request/reply line per
 * connection on SHELF_AUDIOD_CTL; media clients open SHELF_AUDIOD_PCM, send a
 * one-line handshake and then raw interleaved s16le frames.
 */
#include "shelf_audioc.h"

#include <errno.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <sys/un.h>
#include <unistd.h>

static int connect_unix(const char * path)
{
    int fd = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
    if (fd < 0) return -1;
    struct sockaddr_un addr;
    memset(&addr, 0, sizeof(addr));
    addr.sun_family = AF_UNIX;
    if (snprintf(addr.sun_path, sizeof(addr.sun_path), "%s", path) >=
        (int) sizeof(addr.sun_path)) {
        close(fd);
        return -1;
    }
    if (connect(fd, (struct sockaddr *) &addr, sizeof(addr)) != 0) {
        close(fd);
        return -1;
    }
    return fd;
}

static void set_timeouts(int fd, int recv_ms, int send_ms)
{
    struct timeval tv;
    tv.tv_sec = recv_ms / 1000;
    tv.tv_usec = (recv_ms % 1000) * 1000;
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
    tv.tv_sec = send_ms / 1000;
    tv.tv_usec = (send_ms % 1000) * 1000;
    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv));
}

static int send_all(int fd, const char * data, size_t len)
{
    size_t done = 0;
    while (done < len) {
        ssize_t n = send(fd, data + done, len - done, MSG_NOSIGNAL);
        if (n < 0) {
            if (errno == EINTR) continue;
            return -1;
        }
        if (n == 0) return -1;
        done += (size_t) n;
    }
    return 0;
}

/* Reads one '\n'-terminated reply line. Returns the length or -1. */
static int read_reply(int fd, char * out, size_t size)
{
    size_t n = 0;
    while (n + 1 < size) {
        char c;
        ssize_t r = recv(fd, &c, 1, 0);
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

int shelf_audioc_command(const char * fmt, ...)
{
    if (!fmt) return -1;
    char req[320];
    int len = snprintf(req, sizeof(req), "v1 ");
    va_list ap;
    va_start(ap, fmt);
    int n = vsnprintf(req + len, sizeof(req) - (size_t) len - 1, fmt, ap);
    va_end(ap);
    if (n < 0) return -1;
    len += n;
    if (len > (int) sizeof(req) - 2) len = (int) sizeof(req) - 2;
    req[len++] = '\n';

    int fd = connect_unix(SHELF_AUDIOD_CTL);
    if (fd < 0) return -1;
    set_timeouts(fd, 300, 300);
    int rc = -1;
    if (send_all(fd, req, (size_t) len) == 0) {
        char rep[512];
        if (read_reply(fd, rep, sizeof(rep)) > 0 &&
            strncmp(rep, "ok", 2) == 0)
            rc = 0;
    }
    close(fd);
    return rc;
}

bool shelf_audioc_read_state(shelf_audioc_state_t * out)
{
    if (!out) return false;
    memset(out, 0, sizeof(*out));
    snprintf(out->output, sizeof(out->output), "internal");
    out->max_volume = 100;
    out->boot_volume = 60;
    out->gain_mode = SHELF_GAIN_STANDARD;
    out->volume_step = 5;
    out->fade_in_ms = 2000;
    out->fade_out_ms = 3000;
    out->fade_overlap_ms = 3000;
    out->fade_on_auto = true;
    out->fade_on_manual = true;
    out->fade_on_pause = true;
    out->fade_skip_album = true;
    FILE * f = fopen(SHELF_AUDIOD_STATE, "r");
    if (!f) return false;

    char line[512];
    bool have_version = false;
    while (fgets(line, sizeof(line), f)) {
        char * nl = strpbrk(line, "\r\n");
        if (nl) *nl = '\0';
        char * eq = strchr(line, '=');
        if (!eq) continue;
        *eq = '\0';
        const char * key = line;
        const char * val = eq + 1;
        if (strcmp(key, "version") == 0) {
            out->version = atoi(val);
            have_version = true;
        } else if (strcmp(key, "volume") == 0) out->volume = atoi(val);
        else if (strcmp(key, "max_volume") == 0) out->max_volume = atoi(val);
        else if (strcmp(key, "boot_fixed") == 0) out->boot_fixed = atoi(val) != 0;
        else if (strcmp(key, "boot_volume") == 0) out->boot_volume = atoi(val);
        else if (strcmp(key, "gain_mode") == 0) out->gain_mode = atoi(val);
        else if (strcmp(key, "volume_step") == 0) out->volume_step = atoi(val);
        else if (strcmp(key, "muted") == 0) out->muted = atoi(val) != 0;
        else if (strcmp(key, "output") == 0)
            snprintf(out->output, sizeof(out->output), "%s", val);
        else if (strcmp(key, "usb_dac") == 0) out->usb_dac = atoi(val) != 0;
        else if (strcmp(key, "usb_dac_name") == 0)
            snprintf(out->usb_dac_name, sizeof(out->usb_dac_name), "%s", val);
        else if (strcmp(key, "eq_enabled") == 0) out->eq_enabled = atoi(val) != 0;
        else if (strcmp(key, "eq_preset") == 0) out->eq_preset = atoi(val);
        else if (strcmp(key, "tone_mode") == 0) out->tone_mode = atoi(val);
        else if (strcmp(key, "peq_enabled") == 0) out->peq_enabled = atoi(val) != 0;
        else if (strcmp(key, "mseb_enabled") == 0) out->mseb_enabled = atoi(val) != 0;
        else if (strcmp(key, "crossfeed_enabled") == 0) out->crossfeed_enabled = atoi(val) != 0;
        else if (strcmp(key, "crossfeed") == 0) out->crossfeed = atoi(val);
        else if (strcmp(key, "crossfeed_angle") == 0) out->crossfeed_angle = atoi(val);
        else if (strcmp(key, "width_enabled") == 0) out->width_enabled = atoi(val) != 0;
        else if (strcmp(key, "width_pct") == 0) out->width_pct = atoi(val);
        else if (strcmp(key, "bass_enabled") == 0) out->bass_enabled = atoi(val) != 0;
        else if (strcmp(key, "bass_level") == 0) out->bass_level = atoi(val);
        else if (strcmp(key, "haas_enabled") == 0) out->haas_enabled = atoi(val) != 0;
        else if (strcmp(key, "haas_level") == 0) out->haas_level = atoi(val);
        else if (strcmp(key, "anti_enabled") == 0) out->anti_enabled = atoi(val) != 0;
        else if (strcmp(key, "anti_level") == 0) out->anti_level = atoi(val);
        else if (strcmp(key, "fade_enabled") == 0) out->fade_enabled = atoi(val) != 0;
        else if (strcmp(key, "fade_ms") == 0) out->fade_ms = atoi(val);
        else if (strcmp(key, "fade_in_ms") == 0) out->fade_in_ms = atoi(val);
        else if (strcmp(key, "fade_out_ms") == 0) out->fade_out_ms = atoi(val);
        else if (strcmp(key, "fade_overlap_ms") == 0) out->fade_overlap_ms = atoi(val);
        else if (strcmp(key, "fade_on_auto") == 0) out->fade_on_auto = atoi(val) != 0;
        else if (strcmp(key, "fade_on_manual") == 0) out->fade_on_manual = atoi(val) != 0;
        else if (strcmp(key, "fade_on_pause") == 0) out->fade_on_pause = atoi(val) != 0;
        else if (strcmp(key, "fade_skip_album") == 0) out->fade_skip_album = atoi(val) != 0;
        else if (strcmp(key, "streaming") == 0) out->streaming = atoi(val) != 0;
        else if (strcmp(key, "source") == 0)
            snprintf(out->source, sizeof(out->source), "%s", val);
        else if (strcmp(key, "rate") == 0)
            out->rate = (unsigned int) strtoul(val, NULL, 10);
    }
    fclose(f);
    return have_version;
}

int shelf_audioc_stream_open(unsigned int rate, unsigned int channels,
                             const char * format, const char * app_id, int priority)
{
    if (rate == 0 || channels == 0 || !format || !format[0]) return -1;
    int fd = connect_unix(SHELF_AUDIOD_PCM);
    if (fd < 0) return -1;

    /* Keep the in-flight buffer small so the producer's position does not run
     * far ahead of what the output device is actually playing. */
    int sndbuf = 8192;
    setsockopt(fd, SOL_SOCKET, SO_SNDBUF, &sndbuf, sizeof(sndbuf));
    set_timeouts(fd, 2000, 1000);

    char line[288];
    int len = snprintf(line, sizeof(line),
                       "v1 open rate=%u channels=%u format=%s app=%s priority=%d\n",
                       rate, channels, format,
                       (app_id && app_id[0]) ? app_id : "app", priority);
    if (len <= 0 || len >= (int) sizeof(line) ||
        send_all(fd, line, (size_t) len) != 0) {
        close(fd);
        return -1;
    }
    char rep[256];
    if (read_reply(fd, rep, sizeof(rep)) <= 0 || strncmp(rep, "ok", 2) != 0) {
        close(fd);
        return -1;
    }
    /* The data phase is write-only: a wedged service must not hang the caller
     * forever, and the send timeout also bounds backpressure stalls. */
    set_timeouts(fd, 0, 1000);
    return fd;
}

int shelf_audioc_stream_write(int fd, const int16_t * interleaved,
                              uint32_t frames, unsigned int channels)
{
    if (fd < 0 || !interleaved || frames == 0 || channels == 0) return -1;
    size_t bytes = (size_t) frames * channels * sizeof(int16_t);
    const char * p = (const char *) interleaved;
    while (bytes > 0) {
        ssize_t n = send(fd, p, bytes, MSG_NOSIGNAL);
        if (n < 0) {
            if (errno == EINTR) continue;
            return -1;
        }
        if (n == 0) return -1;
        p += n;
        bytes -= (size_t) n;
    }
    return 0;
}

int shelf_audioc_stream_abort(void)
{
    return shelf_audioc_command("stream_abort");
}
