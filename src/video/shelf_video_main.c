/* Foreground MPEG-1 program-stream player for the HiBy R1.
 *
 * Video is decoded with the vendored libmpeg2 and rendered straight into
 * /dev/fb0 as RGB565 (rotated 90 degrees to the portrait panel). Audio is
 * decoded from the same program stream with dr_mp3 in a helper thread and
 * streamed to shelf-audiod as the "video" PCM client. Touch: tap toggles
 * pause, tap the top-left corner exits. Keys: play/pause toggles, power exits,
 * volume adjusts system volume. */
#define DR_MP3_IMPLEMENTATION
#define DR_MP3_NO_STDIO
#include "dr_mp3.h"

#include "src/shelf_audioc.h"
#include "src/video/shelf_mpegps.h"
#include "third_party/libmpeg2/mpeg2.h"

#include <errno.h>
#include <fcntl.h>
#include <linux/fb.h>
#include <linux/input.h>
#include <pthread.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <time.h>
#include <unistd.h>

#define SCREEN_W 480
#define SCREEN_H 800

void shelf_log(const char * fmt, ...);

static volatile int g_stop;
static volatile int g_paused;
static volatile int g_audio_done;

static int64_t now_us(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (int64_t) ts.tv_sec * 1000000 + ts.tv_nsec / 1000;
}

/* ---------------- audio ---------------- */

typedef struct {
    shelf_mpegps_t * ps;
    uint8_t buf[65536];
    size_t off;
    size_t len;
    bool eof;
} audio_src_t;

static size_t mp3_read_cb(void * user, void * out, size_t bytes)
{
    audio_src_t * src = (audio_src_t *) user;
    uint8_t * dst = (uint8_t *) out;
    size_t done = 0;
    while (done < bytes) {
        if (g_stop) break;
        if (src->off >= src->len) {
            src->off = 0;
            src->len = 0;
            if (src->eof) break;
            shelf_mpegps_type_t type;
            const uint8_t * data = NULL;
            size_t len = 0;
            bool got = false;
            while (shelf_mpegps_next(src->ps, &type, &data, &len)) {
                if (type == SHELF_MPEGPS_AUDIO && len > 0) {
                    if (len > sizeof(src->buf)) len = sizeof(src->buf);
                    memcpy(src->buf, data, len);
                    src->len = len;
                    got = true;
                    break;
                }
            }
            if (!got) {
                src->eof = true;
                break;
            }
        }
        size_t avail = src->len - src->off;
        size_t take = bytes - done;
        if (take > avail) take = avail;
        memcpy(dst + done, src->buf + src->off, take);
        src->off += take;
        done += take;
    }
    return done;
}

static void * audio_thread(void * arg)
{
    const char * path = (const char *) arg;
    audio_src_t src;
    memset(&src, 0, sizeof(src));
    src.ps = shelf_mpegps_open(path);
    if (!src.ps) return NULL;

    drmp3 mp3;
    if (!drmp3_init(&mp3, mp3_read_cb, NULL, NULL, NULL, &src, NULL)) {
        shelf_mpegps_close(src.ps);
        return NULL;
    }

    unsigned rate = mp3.sampleRate ? mp3.sampleRate : 44100;
    unsigned ch = mp3.channels ? mp3.channels : 2;
    bool null_audio = getenv("SHELF_VIDEO_NULL_AUDIO") != NULL;
    bool fast = getenv("SHELF_VIDEO_NOW") != NULL;
    int fd = -1;
    if (!null_audio)
        fd = shelf_audioc_stream_open(rate, 2, "s16le", "video", 2);
    shelf_log("video: audio %uHz %uch stream=%d", rate, ch, fd);

    const uint32_t period = 1024;
    int16_t * tmp = (int16_t *) malloc((size_t) period * ch * sizeof(int16_t));
    int16_t * out = (int16_t *) malloc((size_t) period * 2 * sizeof(int16_t));
    if (!tmp || !out) {
        free(tmp);
        free(out);
        drmp3_uninit(&mp3);
        shelf_mpegps_close(src.ps);
        return NULL;
    }

    while (!g_stop) {
        if (g_paused) {
            usleep(20000);
            continue;
        }
        uint64_t got = drmp3_read_pcm_frames_s16(&mp3, period, tmp);
        if (got == 0) break;
        if (ch == 2) {
            memcpy(out, tmp, (size_t) got * 2 * sizeof(int16_t));
        } else if (ch == 1) {
            for (uint64_t i = 0; i < got; i++) {
                out[i * 2] = tmp[i];
                out[i * 2 + 1] = tmp[i];
            }
        } else {
            for (uint64_t i = 0; i < got; i++) {
                out[i * 2] = tmp[i * ch];
                out[i * 2 + 1] = tmp[i * ch + 1];
            }
        }
        if (fd >= 0) {
            if (shelf_audioc_stream_write(fd, out, (uint32_t) got, 2) != 0)
                break;
        } else if (!fast) {
            usleep((useconds_t) ((uint64_t) got * 1000000 / rate));
        }
    }
    if (fd >= 0) close(fd);
    free(tmp);
    free(out);
    drmp3_uninit(&mp3);
    shelf_mpegps_close(src.ps);
    g_audio_done = 1;
    return NULL;
}

/* ---------------- screen ---------------- */

typedef struct {
    uint16_t * pixels;
    int w;
    int h;
    int stride;
    int fb_fd;
    uint16_t * fb_map;
    size_t fb_size;
    int fb_stride;
    int fb_w;
    int fb_h;
    int out_fd;
} screen_t;

static void write_all(int fd, const void * data, size_t len)
{
    const char * p = (const char *) data;
    while (len > 0) {
        ssize_t n = write(fd, p, len);
        if (n < 0) {
            if (errno == EINTR) continue;
            break;
        }
        if (n == 0) break;
        p += n;
        len -= (size_t) n;
    }
}

static bool screen_open(screen_t * s)
{
    memset(s, 0, sizeof(*s));
    s->w = SCREEN_W;
    s->h = SCREEN_H;
    s->stride = SCREEN_W;
    s->pixels = (uint16_t *) malloc((size_t) SCREEN_W * SCREEN_H * sizeof(uint16_t));
    if (!s->pixels) return false;
    s->fb_fd = -1;
    s->out_fd = -1;

    const char * out = getenv("SHELF_VIDEO_OUT");
    if (out && out[0]) s->out_fd = open(out, O_WRONLY | O_CREAT | O_TRUNC, 0644);

    if (!getenv("SHELF_VIDEO_HEADLESS")) {
        int fd = open("/dev/fb0", O_RDWR);
        if (fd >= 0) {
            struct fb_var_screeninfo var;
            struct fb_fix_screeninfo fix;
            memset(&var, 0, sizeof(var));
            memset(&fix, 0, sizeof(fix));
            if (ioctl(fd, FBIOGET_VSCREENINFO, &var) == 0 &&
                ioctl(fd, FBIOGET_FSCREENINFO, &fix) == 0 && fix.smem_len > 0) {
                void * map = mmap(NULL, fix.smem_len, PROT_READ | PROT_WRITE,
                                  MAP_SHARED, fd, 0);
                if (map != MAP_FAILED) {
                    s->fb_fd = fd;
                    s->fb_map = (uint16_t *) map;
                    s->fb_size = fix.smem_len;
                    s->fb_stride = (int) (fix.line_length / 2);
                    s->fb_w = (int) var.xres;
                    s->fb_h = (int) var.yres;
                    var.yoffset = 0;
                    ioctl(fd, FBIOPAN_DISPLAY, &var);
                    shelf_log("video: fb0 %dx%d bpp=%u stride=%d",
                              s->fb_w, s->fb_h, var.bits_per_pixel, s->fb_stride);
                } else {
                    close(fd);
                }
            } else {
                close(fd);
            }
        }
    }
    shelf_log("video: screen fb=%d out=%d", s->fb_fd >= 0, s->out_fd >= 0);
    return true;
}

static void screen_present(screen_t * s)
{
    if (s->fb_map && s->fb_fd >= 0) {
        int w = s->w < s->fb_w ? s->w : s->fb_w;
        int h = s->h < s->fb_h ? s->h : s->fb_h;
        int fbs = s->fb_stride;
        for (int y = 0; y < h; y++)
            memcpy(s->fb_map + (size_t) y * fbs, s->pixels + (size_t) y * s->stride,
                   (size_t) w * sizeof(uint16_t));
    }
    if (s->out_fd >= 0)
        write_all(s->out_fd, s->pixels,
                  (size_t) s->w * s->h * sizeof(uint16_t));
}

static void screen_close(screen_t * s)
{
    if (s->fb_map) munmap(s->fb_map, s->fb_size);
    if (s->fb_fd >= 0) close(s->fb_fd);
    if (s->out_fd >= 0) close(s->out_fd);
    free(s->pixels);
}

static inline uint16_t yuv_to_rgb565(int y, int u, int v)
{
    int c = y - 16;
    int d = u - 128;
    int e = v - 128;
    int r = (298 * c + 409 * e + 128) >> 8;
    int g = (298 * c - 100 * d - 208 * e + 128) >> 8;
    int b = (298 * c + 516 * d + 128) >> 8;
    if (r < 0) r = 0; else if (r > 255) r = 255;
    if (g < 0) g = 0; else if (g > 255) g = 255;
    if (b < 0) b = 0; else if (b > 255) b = 255;
    return (uint16_t) (((r & 0xf8) << 8) | ((g & 0xfc) << 3) | (b >> 3));
}

static void render_frame(screen_t * s, const mpeg2_sequence_t * seq,
                         const mpeg2_fbuf_t * fbuf)
{
    if (!seq || !fbuf || !fbuf->buf[0] || !fbuf->buf[1] || !fbuf->buf[2]) return;
    const uint8_t * yp = fbuf->buf[0];
    const uint8_t * up = fbuf->buf[1];
    const uint8_t * vp = fbuf->buf[2];
    int cw = (int) seq->width;
    int ch = (int) seq->height;
    int cw_chroma = (int) seq->chroma_width;
    int dw = (int) seq->display_width;
    int dh = (int) seq->display_height;
    if (dw <= 0 || dh <= 0) { dw = cw; dh = ch; }
    if (dw > cw) dw = cw;
    if (dh > ch) dh = ch;
    if (dw <= 0 || dh <= 0) return;

    /* Rotate 90 degrees clockwise so a landscape video fills the portrait
     * panel upright, then fit (letterboxed) to the screen. */
    int rot_w = dh;
    int rot_h = dw;
    int sw = s->w;
    int sh = s->h;
    int fit_w = sw * 256 / rot_w;
    int fit_h = sh * 256 / rot_h;
    int scale = fit_w < fit_h ? fit_w : fit_h;
    if (scale <= 0) scale = 1;
    int dest_w = (rot_w * scale) >> 8;
    int dest_h = (rot_h * scale) >> 8;
    if (dest_w > sw) dest_w = sw;
    if (dest_h > sh) dest_h = sh;
    int x0 = (sw - dest_w) / 2;
    int y0 = (sh - dest_h) / 2;

    for (int y = 0; y < sh; y++) {
        uint16_t * row = s->pixels + (size_t) y * s->stride;
        memset(row, 0, (size_t) sw * sizeof(uint16_t));
    }
    if (dest_w <= 0 || dest_h <= 0) return;

    for (int sy = 0; sy < dest_h; sy++) {
        uint16_t * row = s->pixels + (size_t) (y0 + sy) * s->stride + x0;
        int sx_src = sy * rot_h / dest_h;
        if (sx_src < 0) sx_src = 0;
        if (sx_src >= cw) sx_src = cw - 1;
        for (int sx = 0; sx < dest_w; sx++) {
            int rx = sx * rot_w / dest_w;
            int sy_src = dh - 1 - rx;
            int cy = sy_src < 0 ? 0 : (sy_src >= ch ? ch - 1 : sy_src);
            int yv = yp[(size_t) cy * cw + sx_src];
            int cu = up[(size_t) (cy >> 1) * cw_chroma + (sx_src >> 1)];
            int cv = vp[(size_t) (cy >> 1) * cw_chroma + (sx_src >> 1)];
            row[sx] = yuv_to_rgb565(yv, cu, cv);
        }
    }
    screen_present(s);
}

static void draw_pause_overlay(screen_t * s)
{
    int bw = 14;
    int bh = 70;
    int gap = 22;
    int cx = s->w / 2;
    int cy = s->h / 2;
    int x1 = cx - gap / 2 - bw;
    int x2 = cx + gap / 2;
    int y0 = cy - bh / 2;
    for (int y = y0; y < y0 + bh; y++) {
        if (y < 0 || y >= s->h) continue;
        uint16_t * row = s->pixels + (size_t) y * s->stride;
        for (int x = x1; x < x1 + bw; x++)
            if (x >= 0 && x < s->w) row[x] = 0xFFFF;
        for (int x = x2; x < x2 + bw; x++)
            if (x >= 0 && x < s->w) row[x] = 0xFFFF;
    }
    screen_present(s);
}

/* ---------------- input ---------------- */

#define VIDEO_INPUT_MAX 8

typedef struct {
    int fds[VIDEO_INPUT_MAX];
    int count;
    int touch_x;
    int touch_y;
    bool touching;
} input_t;

static bool bits_has(const unsigned long * bits, int code)
{
    size_t word = (size_t) code / (8u * sizeof(unsigned long));
    unsigned int bit = (unsigned int) code % (8u * sizeof(unsigned long));
    return (bits[word] & (1UL << bit)) != 0;
}

static bool device_interesting(int fd)
{
    unsigned long kbits[KEY_MAX / (8 * sizeof(unsigned long)) + 2];
    memset(kbits, 0, sizeof(kbits));
    if (ioctl(fd, EVIOCGBIT(EV_KEY, sizeof(kbits)), kbits) < 0) return false;
    if (bits_has(kbits, BTN_TOUCH)) return true;
    static const int keys[] = {
        KEY_POWER, KEY_PLAYPAUSE, KEY_PLAY, KEY_PAUSE, KEY_VOLUMEUP, KEY_VOLUMEDOWN
    };
    for (size_t i = 0; i < sizeof(keys) / sizeof(keys[0]); i++)
        if (bits_has(kbits, keys[i])) return true;
    return false;
}

static void input_open(input_t * in)
{
    memset(in, 0, sizeof(*in));
    for (int i = 0; i < 16 && in->count < VIDEO_INPUT_MAX; i++) {
        char path[64];
        snprintf(path, sizeof(path), "/dev/input/event%d", i);
        int fd = open(path, O_RDONLY | O_NONBLOCK | O_CLOEXEC);
        if (fd < 0) continue;
        if (!device_interesting(fd)) {
            close(fd);
            continue;
        }
        in->fds[in->count++] = fd;
    }
}

static void input_close(input_t * in)
{
    for (int i = 0; i < in->count; i++) close(in->fds[i]);
    in->count = 0;
}

static bool g_pause_has_clean;
static uint16_t * g_pause_clean;

static void toggle_pause(screen_t * scr)
{
    g_paused = !g_paused;
    if (g_paused) {
        size_t bytes = (size_t) scr->w * scr->h * sizeof(uint16_t);
        if (!g_pause_clean) g_pause_clean = (uint16_t *) malloc(bytes);
        if (g_pause_clean) {
            memcpy(g_pause_clean, scr->pixels, bytes);
            draw_pause_overlay(scr);
            memcpy(scr->pixels, g_pause_clean, bytes);
        }
        g_pause_has_clean = true;
    } else if (g_pause_has_clean && g_pause_clean) {
        memcpy(scr->pixels, g_pause_clean, (size_t) scr->w * scr->h * sizeof(uint16_t));
        screen_present(scr);
    }
    g_pause_has_clean = false;
}

static void volume_step(int delta)
{
    shelf_audioc_state_t st;
    if (!shelf_audioc_read_state(&st)) return;
    int v = st.volume + delta;
    if (v < 0) v = 0;
    if (v > 100) v = 100;
    shelf_audioc_command("set_volume %d", v);
}

static void input_poll(input_t * in, screen_t * scr)
{
    for (int i = 0; i < in->count; i++) {
        for (;;) {
            struct input_event ev;
            ssize_t n = read(in->fds[i], &ev, sizeof(ev));
            if (n != (ssize_t) sizeof(ev)) break;
            if (ev.type == EV_ABS) {
                if (ev.code == ABS_X || ev.code == ABS_MT_POSITION_X)
                    in->touch_x = ev.value;
                else if (ev.code == ABS_Y || ev.code == ABS_MT_POSITION_Y)
                    in->touch_y = ev.value;
            } else if (ev.type == EV_KEY) {
                if (ev.code == BTN_TOUCH) {
                    if (ev.value) {
                        in->touching = true;
                    } else if (in->touching) {
                        in->touching = false;
                        int x = in->touch_x;
                        int y = in->touch_y;
                        /* Some touch panels report coordinates in display pixels
                         * while others use a smaller grid; handle both. */
                        if (x < 0) x = 0;
                        if (y < 0) y = 0;
                        if (x < 170 && y < 140) {
                            g_stop = 1;
                        } else {
                            toggle_pause(scr);
                        }
                    }
                } else if (ev.value == 1) {
                    if (ev.code == KEY_PLAYPAUSE || ev.code == KEY_PLAY ||
                        ev.code == KEY_PAUSE) {
                        toggle_pause(scr);
                    } else if (ev.code == KEY_POWER) {
                        g_stop = 1;
                    } else if (ev.code == KEY_VOLUMEUP) {
                        volume_step(5);
                    } else if (ev.code == KEY_VOLUMEDOWN) {
                        volume_step(-5);
                    }
                }
            }
        }
    }
}

/* ---------------- thumbnail ---------------- */

static void put_le16(uint8_t * p, unsigned v)
{
    p[0] = (uint8_t) (v & 0xff);
    p[1] = (uint8_t) ((v >> 8) & 0xff);
}

static void put_le32(uint8_t * p, unsigned long v)
{
    p[0] = (uint8_t) (v & 0xff);
    p[1] = (uint8_t) ((v >> 8) & 0xff);
    p[2] = (uint8_t) ((v >> 16) & 0xff);
    p[3] = (uint8_t) ((v >> 24) & 0xff);
}

static bool write_bmp24(const char * path, const uint16_t * pixels, int w, int h)
{
    if (!path || !pixels || w <= 0 || h <= 0) return false;
    FILE * f = fopen(path, "wb");
    if (!f) return false;
    size_t stride = ((size_t) w * 3u + 3u) & ~(size_t) 3u;
    uint8_t hdr[54];
    memset(hdr, 0, sizeof(hdr));
    hdr[0] = 'B';
    hdr[1] = 'M';
    put_le32(hdr + 2, (unsigned long) (54u + stride * (size_t) h));
    put_le32(hdr + 10, 54);
    put_le32(hdr + 14, 40);
    put_le32(hdr + 18, (unsigned long) w);
    put_le32(hdr + 22, (unsigned long) h);
    put_le16(hdr + 26, 1);
    put_le16(hdr + 28, 24);
    put_le32(hdr + 34, (unsigned long) (stride * (size_t) h));
    fwrite(hdr, 1, sizeof(hdr), f);
    uint8_t * row = (uint8_t *) calloc(1, stride);
    if (!row) {
        fclose(f);
        unlink(path);
        return false;
    }
    bool ok = true;
    for (int y = h - 1; y >= 0 && ok; y--) {
        const uint16_t * src = pixels + (size_t) y * (size_t) w;
        for (int x = 0; x < w; x++) {
            uint16_t v = src[x];
            unsigned r = ((v >> 11) & 31u) * 255u / 31u;
            unsigned g = ((v >> 5) & 63u) * 255u / 63u;
            unsigned b = (v & 31u) * 255u / 31u;
            row[(size_t) x * 3u] = (uint8_t) b;
            row[(size_t) x * 3u + 1] = (uint8_t) g;
            row[(size_t) x * 3u + 2] = (uint8_t) r;
        }
        if (fwrite(row, 1, stride, f) != stride) ok = false;
    }
    free(row);
    if (fclose(f) != 0) ok = false;
    if (!ok) unlink(path);
    return ok;
}

static void render_thumb(uint16_t * out, int tw, int th,
                         const mpeg2_sequence_t * seq, const mpeg2_fbuf_t * fbuf)
{
    if (!out || tw <= 0 || th <= 0) return;
    memset(out, 0, (size_t) tw * (size_t) th * sizeof(uint16_t));
    if (!seq || !fbuf || !fbuf->buf[0] || !fbuf->buf[1] || !fbuf->buf[2]) return;
    const uint8_t * yp = fbuf->buf[0];
    const uint8_t * up = fbuf->buf[1];
    const uint8_t * vp = fbuf->buf[2];
    int cw = (int) seq->width;
    int ch = (int) seq->height;
    int cw_chroma = (int) seq->chroma_width;
    int dw = (int) seq->display_width;
    int dh = (int) seq->display_height;
    if (dw <= 0 || dh <= 0) { dw = cw; dh = ch; }
    if (dw > cw) dw = cw;
    if (dh > ch) dh = ch;
    if (dw <= 0 || dh <= 0) return;
    int fit_w = tw * 256 / dw;
    int fit_h = th * 256 / dh;
    int scale = fit_w < fit_h ? fit_w : fit_h;
    if (scale <= 0) scale = 1;
    int dest_w = (dw * scale) >> 8;
    int dest_h = (dh * scale) >> 8;
    if (dest_w > tw) dest_w = tw;
    if (dest_h > th) dest_h = th;
    int x0 = (tw - dest_w) / 2;
    int y0 = (th - dest_h) / 2;
    for (int sy = 0; sy < dest_h; sy++) {
        int src_y = sy * dh / dest_h;
        if (src_y >= ch) src_y = ch - 1;
        uint16_t * row = out + (size_t) (y0 + sy) * (size_t) tw + x0;
        for (int sx = 0; sx < dest_w; sx++) {
            int src_x = sx * dw / dest_w;
            if (src_x >= cw) src_x = cw - 1;
            int yv = yp[(size_t) src_y * (size_t) cw + (size_t) src_x];
            int cu = up[(size_t) (src_y >> 1) * (size_t) cw_chroma + (size_t) (src_x >> 1)];
            int cv = vp[(size_t) (src_y >> 1) * (size_t) cw_chroma + (size_t) (src_x >> 1)];
            row[sx] = yuv_to_rgb565(yv, cu, cv);
        }
    }
}

static int thumbnail_main(const char * path, const char * out,
                          int tw, int th)
{
    if (!path || !out || tw <= 0 || th <= 0) return 2;
    shelf_mpegps_t * ps = shelf_mpegps_open(path);
    mpeg2dec_t * dec = mpeg2_init();
    if (!ps || !dec) {
        if (ps) shelf_mpegps_close(ps);
        if (dec) mpeg2_close(dec);
        return 1;
    }
    uint16_t * pixels = (uint16_t *) calloc((size_t) tw * (size_t) th,
                                            sizeof(uint16_t));
    if (!pixels) {
        mpeg2_close(dec);
        shelf_mpegps_close(ps);
        return 1;
    }
    const mpeg2_info_t * info = mpeg2_info(dec);
    const mpeg2_sequence_t * seq = NULL;
    const mpeg2_fbuf_t * last = NULL;
    bool captured = false;
    while (!captured) {
        shelf_mpegps_type_t type;
        const uint8_t * data = NULL;
        size_t len = 0;
        bool got = false;
        while (shelf_mpegps_next(ps, &type, &data, &len)) {
            if (type != SHELF_MPEGPS_VIDEO || len == 0) continue;
            got = true;
            mpeg2_buffer(dec, (uint8_t *) data, (uint8_t *) data + len);
            for (;;) {
                mpeg2_state_t state = mpeg2_parse(dec);
                if (state == STATE_BUFFER) break;
                if (state == STATE_SEQUENCE || state == STATE_SEQUENCE_REPEATED ||
                    state == STATE_SEQUENCE_MODIFIED) {
                    if (info->sequence) seq = info->sequence;
                }
                if ((state == STATE_SLICE || state == STATE_END ||
                     state == STATE_INVALID_END) && info->display_fbuf) {
                    last = info->display_fbuf;
                    if (shelf_mpegps_progress(ps) >= 0.10) {
                        render_thumb(pixels, tw, th, seq, last);
                        captured = true;
                        break;
                    }
                }
            }
            if (captured) break;
        }
        if (captured || !got) break;
    }
    if (!captured && last) {
        render_thumb(pixels, tw, th, seq, last);
        captured = true;
    }
    char tmp[820];
    snprintf(tmp, sizeof(tmp), "%s.tmp", out);
    bool ok = captured && write_bmp24(tmp, pixels, tw, th);
    if (ok && rename(tmp, out) != 0) {
        unlink(tmp);
        ok = false;
    }
    free(pixels);
    mpeg2_close(dec);
    shelf_mpegps_close(ps);
    return ok ? 0 : 1;
}

/* ---------------- main ---------------- */

int main(int argc, char ** argv)
{
    if (argc >= 2 && strcmp(argv[1], "--thumb") == 0) {
        if (argc < 6) {
            fprintf(stderr, "usage: %s --thumb <file.mpg> <out.bmp> <width> <height>\n",
                    argv[0]);
            return 2;
        }
        return thumbnail_main(argv[2], argv[3], atoi(argv[4]), atoi(argv[5]));
    }
    if (argc < 2 || !argv[1][0]) {
        fprintf(stderr, "usage: %s <file.mpg>\n", argv[0]);
        return 2;
    }
    const char * path = argv[1];
    const char * max_env = getenv("SHELF_VIDEO_MAX_FRAMES");
    unsigned max_frames = max_env ? (unsigned) strtoul(max_env, NULL, 10) : 0;
    bool fast = getenv("SHELF_VIDEO_NOW") != NULL;

    screen_t scr;
    if (!screen_open(&scr)) {
        shelf_log("video: cannot allocate screen buffer");
        return 1;
    }

    pthread_t audio;
    if (pthread_create(&audio, NULL, audio_thread, (void *) path) == 0)
        pthread_detach(audio);

    input_t in;
    input_open(&in);

    shelf_mpegps_t * ps = shelf_mpegps_open(path);
    mpeg2dec_t * dec = mpeg2_init();
    if (!ps || !dec) {
        shelf_log("video: open/init failed for %s", path);
        if (dec) mpeg2_close(dec);
        if (ps) shelf_mpegps_close(ps);
        input_close(&in);
        screen_close(&scr);
        return 1;
    }

    const mpeg2_info_t * info = mpeg2_info(dec);
    const mpeg2_sequence_t * seq = NULL;
    const mpeg2_fbuf_t * last_fbuf = NULL;
    unsigned displayed = 0;
    int64_t start = now_us();
    int64_t next_frame = start;
    uint32_t period_us = 41667;
    bool seq_end_sent = false;
    bool reached_eof = false;

    while (!g_stop) {
        input_poll(&in, &scr);
        if (g_stop) break;
        if (g_paused) {
            usleep(20000);
            next_frame = now_us();
            continue;
        }

        if (!reached_eof) {
            shelf_mpegps_type_t type;
            const uint8_t * data = NULL;
            size_t len = 0;
            bool got = false;
            while (shelf_mpegps_next(ps, &type, &data, &len)) {
                if (type != SHELF_MPEGPS_VIDEO || len == 0) continue;
                got = true;
                mpeg2_buffer(dec, (uint8_t *) data, (uint8_t *) data + len);
                for (;;) {
                    mpeg2_state_t state = mpeg2_parse(dec);
                    if (state == STATE_BUFFER) break;
                    if (state == STATE_SEQUENCE || state == STATE_SEQUENCE_REPEATED ||
                        state == STATE_SEQUENCE_MODIFIED) {
                        if (info->sequence) {
                            seq = info->sequence;
                            if (seq->frame_period) {
                                uint32_t p = seq->frame_period / 27;
                                if (p >= 8000 && p <= 200000) period_us = p;
                            }
                        }
                    }
                    if ((state == STATE_SLICE || state == STATE_END ||
                         state == STATE_INVALID_END) && info->display_fbuf) {
                        if (info->display_fbuf != last_fbuf) {
                            last_fbuf = info->display_fbuf;
                            int64_t t = now_us();
                            bool behind = (t - next_frame) > (int64_t) period_us * 2;
                            if (!behind || fast) {
                                render_frame(&scr, seq, last_fbuf);
                                displayed++;
                            }
                            if (!fast) {
                                next_frame += period_us;
                                if (next_frame < t) next_frame = t;
                            }
                            if (max_frames && displayed >= max_frames) {
                                g_stop = 1;
                                break;
                            }
                        }
                    }
                }
                if (g_stop) break;
                /* Pace after a video packet that produced a picture. */
                if (!fast && displayed > 0) {
                    for (;;) {
                        if (g_stop) break;
                        input_poll(&in, &scr);
                        if (g_stop) break;
                        if (g_paused) break;
                        int64_t t = now_us();
                        if (t >= next_frame) break;
                        int64_t wait = next_frame - t;
                        if (wait > 15000) wait = 15000;
                        usleep((useconds_t) wait);
                    }
                }
                break;
            }
            if (g_stop) break;
            if (!got) {
                reached_eof = true;
            }
        }

        if (reached_eof && !seq_end_sent) {
            seq_end_sent = true;
            static uint8_t seq_end_code[4] = { 0x00, 0x00, 0x01, 0xb7 };
            mpeg2_buffer(dec, seq_end_code, seq_end_code + sizeof(seq_end_code));
            for (;;) {
                mpeg2_state_t state = mpeg2_parse(dec);
                if (state == STATE_BUFFER) break;
                if ((state == STATE_SLICE || state == STATE_END ||
                     state == STATE_INVALID_END) && info->display_fbuf &&
                    info->display_fbuf != last_fbuf) {
                    last_fbuf = info->display_fbuf;
                    render_frame(&scr, seq, last_fbuf);
                    displayed++;
                    if (max_frames && displayed >= max_frames) {
                        g_stop = 1;
                        break;
                    }
                }
            }
        }

        if (reached_eof && seq_end_sent) {
            input_poll(&in, &scr);
            if (g_stop) break;
            if (!g_paused && now_us() >= next_frame + (int64_t) period_us * 2)
                break;
            usleep(10000);
        }
    }

    if (!g_stop && !fast) {
        int64_t deadline = now_us() + 2500000;
        while (!g_audio_done && now_us() < deadline) {
            input_poll(&in, &scr);
            if (g_stop) break;
            usleep(20000);
        }
    }
    shelf_log("video: played %u frames", displayed);
    g_stop = 1;
    mpeg2_close(dec);
    shelf_mpegps_close(ps);
    input_close(&in);
    screen_close(&scr);
    return displayed > 0 ? 0 : 1;
}
