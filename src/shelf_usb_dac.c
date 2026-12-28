#include "shelf_usb_dac.h"
#include "shelf.h"
#include "shelf_audio.h"
#include "shelf_audioc.h"
#include "shelf_airplay.h"
#include "shelf_dlna.h"

#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/stat.h>
#include <sys/sysmacros.h>
#include <time.h>
#include <unistd.h>

#define UAC_SA_DEVICE_PATH "/dev/uac_sa"
#define UAC_SA_SYSFS_DEV "/sys/class/uac_sa/uac_sa/dev"
#define UAC_SA_IOC_GET_INFO 1
#define UAC_SA_DEFAULT_RATE 48000
#define UAC_SA_DEFAULT_BITS 32
#define BRIDGE_PRIORITY 3

static pthread_mutex_t g_lock = PTHREAD_MUTEX_INITIALIZER;
static pthread_t g_thread;
static bool g_thread_valid;
static volatile bool g_thread_done;
static bool g_stop;
static shelf_usb_dac_state_t g_state;
static char g_saved_output[32];
static uint32_t g_start_rate = UAC_SA_DEFAULT_RATE;

static uint64_t monotonic_ms(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint64_t) ts.tv_sec * 1000ull + (uint64_t) ts.tv_nsec / 1000000ull;
}

static void state_set(bool running, bool streaming, unsigned int rate,
                      unsigned int bits, const char * message)
{
    pthread_mutex_lock(&g_lock);
    g_state.running = running;
    g_state.streaming = streaming;
    g_state.rate = rate;
    g_state.bits = bits;
    if (message) snprintf(g_state.message, sizeof(g_state.message), "%s", message);
    g_state.seq++;
    pthread_mutex_unlock(&g_lock);
}

/* The kernel creates the uac_sa class device but Shelf's minimal init does not
 * run the mdev rule that would create /dev/uac_sa.  Build the node from the
 * class device's major/minor. */
static bool ensure_uac_node(void)
{
    if (access(UAC_SA_DEVICE_PATH, F_OK) == 0) return true;
    FILE * f = fopen(UAC_SA_SYSFS_DEV, "r");
    if (!f) return false;
    unsigned int major_n = 0, minor_n = 0;
    int n = fscanf(f, "%u:%u", &major_n, &minor_n);
    fclose(f);
    if (n != 2) return false;
    unlink(UAC_SA_DEVICE_PATH);
    if (mknod(UAC_SA_DEVICE_PATH, S_IFCHR | 0600, makedev(major_n, minor_n)) != 0)
        return false;
    chmod(UAC_SA_DEVICE_PATH, 0666);
    shelf_log("usbdac: created %s (%u:%u)", UAC_SA_DEVICE_PATH, major_n, minor_n);
    return true;
}

static int open_uac_wait(void)
{
    for (int i = 0; i < 100 && !g_stop; i++) {
        if (ensure_uac_node()) {
            int fd = open(UAC_SA_DEVICE_PATH, O_RDWR);
            if (fd >= 0) return fd;
        }
        usleep(100000);
    }
    return -1;
}

static void query_uac_info(int fd, unsigned int * rate, unsigned int * bits)
{
    int info[3] = { 0, 0, 0 };
    if (ioctl(fd, UAC_SA_IOC_GET_INFO, info) != 0) return;
    if (info[1] >= 8000 && info[1] <= 384000) *rate = (unsigned int) info[1];
    if (info[2] >= 16 && info[2] <= 32) *bits = (unsigned int) info[2];
}

/* Convert interleaved stereo S32_LE (MSB-aligned samples) to S16_LE. */
static size_t convert_s32_to_s16(const unsigned char * in, size_t bytes,
                                 int16_t * out, size_t out_cap_frames)
{
    size_t frames = bytes / 8;
    if (frames > out_cap_frames) frames = out_cap_frames;
    for (size_t i = 0; i < frames * 2; i++) {
        int32_t v;
        memcpy(&v, in + i * 4, sizeof(v));
        out[i] = (int16_t) (v >> 16);
    }
    return frames;
}

static void * bridge_thread(void * arg)
{
    (void) arg;
    int uac_fd = -1;
    int stream_fd = -1;
    unsigned int rate = (unsigned int) g_start_rate;
    unsigned int bits = UAC_SA_DEFAULT_BITS;
    bool streaming = false;
    bool saw_data = false;
    uint64_t last_format_ms = 0;
    uint64_t last_data_ms = 0;

    state_set(true, false, rate, bits, "正在等待电脑音频…");
    uac_fd = open_uac_wait();
    if (uac_fd < 0) {
        shelf_log("usbdac: /dev/uac_sa unavailable");
        state_set(false, false, rate, bits, "未检测到 USB 音频设备");
        return NULL;
    }
    /* Before the host starts streaming the driver reports its default 44.1 kHz
     * regardless of c_srate; keep the gadget's configured rate until the host
     * actually sends audio, then follow the real negotiated rate. */
    shelf_log("usbdac: opened %s preferred_rate=%u bits=%u", UAC_SA_DEVICE_PATH, rate, bits);

    unsigned char raw[16384];
    int16_t pcm[4096 * 2];
    size_t carry = 0;
    unsigned char carry_buf[8];

    while (!g_stop) {
        if (stream_fd < 0) {
            stream_fd = shelf_audioc_stream_open(rate, 2, "s16le", "usb_dac", BRIDGE_PRIORITY);
            if (stream_fd < 0) {
                usleep(100000);
                continue;
            }
            shelf_log("usbdac: audio stream opened rate=%u priority=%d", rate, BRIDGE_PRIORITY);
            streaming = false;
            state_set(true, false, rate, bits, "等待电脑播放音频…");
            last_format_ms = monotonic_ms();
        }

        uint64_t now = monotonic_ms();
        if (saw_data && now - last_format_ms >= 500) {
            last_format_ms = now;
            unsigned int new_rate = rate, new_bits = bits;
            query_uac_info(uac_fd, &new_rate, &new_bits);
            if (new_rate != rate || new_bits != bits) {
                shelf_log("usbdac: host format %uHz/%ubit -> %uHz/%ubit",
                          rate, bits, new_rate, new_bits);
                rate = new_rate;
                bits = new_bits;
                if (stream_fd >= 0) {
                    close(stream_fd);
                    stream_fd = -1;
                    streaming = false;
                }
                continue;
            }
        }

        struct pollfd pfd;
        pfd.fd = uac_fd;
        pfd.events = POLLIN;
        pfd.revents = 0;
        int pr = poll(&pfd, 1, 100);
        if (pr < 0) {
            if (errno == EINTR) continue;
            shelf_log("usbdac: poll failed: %s", strerror(errno));
            break;
        }
        if (pr == 0 || (pfd.revents & POLLIN) == 0) {
            if (streaming && monotonic_ms() - last_data_ms >= 1500) {
                streaming = false;
                state_set(true, false, rate, bits, "等待电脑播放音频…");
            }
            if (pr > 0) usleep(50000);
            continue;
        }

        ssize_t n = read(uac_fd, raw + carry, sizeof(raw) - carry);
        if (n < 0) {
            if (errno == EINTR) continue;
            /* Before the host opens the UAC stream the driver reports EPERM
             * (and EAGAIN in non-blocking cases); keep waiting for audio. */
            if (errno == EPERM || errno == EAGAIN) {
                if (streaming) {
                    streaming = false;
                    state_set(true, false, rate, bits, "等待电脑播放音频…");
                }
                usleep(50000);
                continue;
            }
            shelf_log("usbdac: read failed: %s", strerror(errno));
            break;
        }
        if (n == 0) {
            usleep(10000);
            continue;
        }
        size_t total = (size_t) n + carry;
        size_t use = total - (total % 8);
        size_t frames = convert_s32_to_s16(raw, use, pcm, sizeof(pcm) / (2 * sizeof(pcm[0])));
        carry = total - use;
        if (carry) memcpy(carry_buf, raw + use, carry);
        if (carry) memcpy(raw, carry_buf, carry);
        if (frames == 0) continue;

        if (shelf_audioc_stream_write(stream_fd, pcm, (uint32_t) frames, 2) != 0) {
            shelf_log("usbdac: audio stream write failed; reopening");
            close(stream_fd);
            stream_fd = -1;
            streaming = false;
            state_set(true, false, rate, bits, "正在重新连接音频服务…");
            usleep(100000);
            continue;
        }
        last_data_ms = monotonic_ms();
        if (!saw_data) {
            saw_data = true;
            last_format_ms = last_data_ms;
        }
        if (!streaming) {
            streaming = true;
            shelf_log("usbdac: host stream started (%uHz)", rate);
            state_set(true, true, rate, bits, "正在播放电脑音频");
        }
    }

    if (stream_fd >= 0) close(stream_fd);
    if (uac_fd >= 0) close(uac_fd);
    shelf_log("usbdac: bridge stopped");
    state_set(false, false, rate, bits, "未开启");
    g_thread_done = true;
    return NULL;
}

bool shelf_usb_dac_start(uint32_t initial_rate)
{
    pthread_mutex_lock(&g_lock);
    if (g_thread_valid) {
        pthread_mutex_unlock(&g_lock);
        return true;
    }
    if (initial_rate < 8000 || initial_rate > 384000) initial_rate = UAC_SA_DEFAULT_RATE;
    g_start_rate = initial_rate;
    g_stop = false;
    g_saved_output[0] = '\0';
    g_state.running = false;
    g_state.streaming = false;
    g_state.rate = 0;
    g_state.bits = 0;
    snprintf(g_state.message, sizeof(g_state.message), "正在准备 USB 声卡…");
    g_state.seq++;
    pthread_mutex_unlock(&g_lock);

    /* Local playback and other sources must release the output first. */
    (void) shelf_audio_command("stop");
    if (shelf_airplay_is_active()) shelf_airplay_stop();
    if (shelf_dlna_is_active()) shelf_dlna_stop();

    shelf_audioc_state_t st;
    if (shelf_audioc_read_state(&st) && st.output[0]) {
        snprintf(g_saved_output, sizeof(g_saved_output), "%s", st.output);
        if (strcmp(st.output, "internal") != 0) {
            if (shelf_audioc_command("set_output internal") != 0)
                shelf_log("usbdac: could not force internal output (was %s)", st.output);
        }
    }

    pthread_mutex_lock(&g_lock);
    g_thread_done = false;
    if (pthread_create(&g_thread, NULL, bridge_thread, NULL) != 0) {
        pthread_mutex_unlock(&g_lock);
        shelf_log("usbdac: pthread_create failed");
        return false;
    }
    g_thread_valid = true;
    pthread_mutex_unlock(&g_lock);
    shelf_log("usbdac: bridge started");
    return true;
}

void shelf_usb_dac_stop(void)
{
    pthread_mutex_lock(&g_lock);
    if (!g_thread_valid) {
        g_stop = true;
        g_state.running = false;
        g_state.streaming = false;
        pthread_mutex_unlock(&g_lock);
        return;
    }
    g_stop = true;
    pthread_mutex_unlock(&g_lock);

    /* Normally the bridge leaves on its own within one poll interval.  If it
     * is wedged in the UAC read/poll path, cancel it instead of leaving the
     * USB mode switch (and the UI) stuck forever. */
    bool done = false;
    for (int i = 0; i < 40; i++) {
        if (g_thread_done) { done = true; break; }
        usleep(50000);
    }
    if (!done) {
        shelf_log("usbdac: bridge thread did not exit; cancelling");
        pthread_cancel(g_thread);
    }
    pthread_join(g_thread, NULL);

    pthread_mutex_lock(&g_lock);
    g_thread_valid = false;
    g_state.running = false;
    g_state.streaming = false;
    snprintf(g_state.message, sizeof(g_state.message), "未开启");
    g_state.seq++;
    pthread_mutex_unlock(&g_lock);
    unlink(UAC_SA_DEVICE_PATH);

    if (g_saved_output[0] && strcmp(g_saved_output, "internal") != 0) {
        if (shelf_audioc_command("set_output %s", g_saved_output) != 0)
            shelf_log("usbdac: could not restore output %s", g_saved_output);
        else
            shelf_log("usbdac: restored output %s", g_saved_output);
    }
    g_saved_output[0] = '\0';
    shelf_log("usbdac: bridge stop complete");
}

void shelf_usb_dac_get_state(shelf_usb_dac_state_t * out)
{
    if (!out) return;
    pthread_mutex_lock(&g_lock);
    *out = g_state;
    pthread_mutex_unlock(&g_lock);
}
