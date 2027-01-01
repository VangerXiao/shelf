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
#include "src/shelf_i18n.h"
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
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#define STB_TRUETYPE_IMPLEMENTATION
#include "../../third_party/cpymo/stb/stb_truetype.h"
#undef STB_TRUETYPE_IMPLEMENTATION
#include "../emu/emu_font.h"

#define SCREEN_W 480
#define SCREEN_H 800
#define OSD_W 800
#define OSD_H 480
#define OSD_TOP_H 80
#define OSD_BOTTOM_H 100
#define OSD_BAR_X 110
#define OSD_BAR_Y 68
#define OSD_BAR_W 600
#define OSD_BAR_H 10
#define OSD_TIME_X 500
#define OSD_TIME_Y 30

void shelf_log(const char * fmt, ...);
const char * shelf_root(void);

static volatile int g_stop;
static volatile int g_paused;
static volatile int g_audio_done;

static char g_video_path[768];
static bool g_loop;
static double g_start_fraction;
static double g_play_progress;
static double g_drag_fraction;
static bool g_dragging;
static bool g_nav_target = true;
static int g_nav_alpha = 255;
static bool g_menu_open;
static bool g_info_open;
static bool g_osd_ready;
static int g_video_width;
static int g_video_height;
static int64_t g_osd_tick;
static int64_t g_tap_time;
static int64_t g_pending_tap_time;
static int g_tap_x;
static int g_tap_y;
static bool g_tap_pending;
static bool g_osd_was_active;
static uint16_t * g_clean_frame;

/* Elapsed/remaining time hint. PTS is in 90 kHz units. The scan thread fills
 * duration from the first and last PTS so the OSD can show real times without
 * delaying video start. */
static volatile int g_duration_ready;
static volatile int g_duration_ms;
static volatile int64_t g_duration_first_pts;
static volatile int64_t g_current_pts = -1;
static char g_time_text[32];
static char g_time_drawn[32];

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
    if (g_start_fraction > 0.0)
        shelf_mpegps_seek_fraction(src.ps, g_start_fraction);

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

static void screen_present_buf(screen_t * s, const uint16_t * src)
{
    if (!src) src = s->pixels;
    if (s->fb_map && s->fb_fd >= 0) {
        int w = s->w < s->fb_w ? s->w : s->fb_w;
        int h = s->h < s->fb_h ? s->h : s->fb_h;
        int fbs = s->fb_stride;
        for (int y = 0; y < h; y++)
            memcpy(s->fb_map + (size_t) y * fbs, src + (size_t) y * s->stride,
                   (size_t) w * sizeof(uint16_t));
    }
    if (s->out_fd >= 0)
        write_all(s->out_fd, src,
                  (size_t) s->w * s->h * sizeof(uint16_t));
}

static void screen_present(screen_t * s)
{
    screen_present_buf(s, s->pixels);
}

static void screen_close(screen_t * s)
{
    if (s->fb_map) munmap(s->fb_map, s->fb_size);
    if (s->fb_fd >= 0) close(s->fb_fd);
    if (s->out_fd >= 0) close(s->out_fd);
    free(s->pixels);
}

/* ---------------- on-screen navigation / menus ---------------- */

typedef struct {
    int x, y, w, h;
    uint16_t * rgb;
    uint8_t * alpha;
} osd_panel_t;

static osd_panel_t g_osd_top;
static osd_panel_t g_osd_bottom;
static osd_panel_t g_osd_menu;
static osd_panel_t g_osd_info;
static bool g_osd_bottom_paused;
static bool g_osd_menu_loop;
static bool g_osd_info_loop;
static emu_font_set_t g_osd_fonts;
static bool g_osd_font_ok;

static uint16_t osd_blend(uint16_t dst, uint16_t src, unsigned alpha)
{
    if (alpha == 0) return dst;
    if (alpha >= 255) return src;
    unsigned dr = (dst >> 11) & 31u;
    unsigned dg = (dst >> 5) & 63u;
    unsigned db = dst & 31u;
    unsigned sr = (src >> 11) & 31u;
    unsigned sg = (src >> 5) & 63u;
    unsigned sb = src & 31u;
    unsigned r = (sr * alpha + dr * (255u - alpha) + 127u) / 255u;
    unsigned g = (sg * alpha + dg * (255u - alpha) + 127u) / 255u;
    unsigned b = (sb * alpha + db * (255u - alpha) + 127u) / 255u;
    return (uint16_t) ((r << 11) | (g << 5) | b);
}

static void osd_panel_free(osd_panel_t * p)
{
    free(p->rgb);
    free(p->alpha);
    memset(p, 0, sizeof(*p));
}

static bool osd_panel_begin(osd_panel_t * p, int x, int y, int w, int h)
{
    osd_panel_free(p);
    p->x = x;
    p->y = y;
    p->w = w;
    p->h = h;
    p->rgb = (uint16_t *) calloc((size_t) w * h, sizeof(*p->rgb));
    p->alpha = (uint8_t *) calloc((size_t) w * h, sizeof(*p->alpha));
    if (!p->rgb || !p->alpha) {
        osd_panel_free(p);
        return false;
    }
    return true;
}

static void osd_panel_put(osd_panel_t * p, int x, int y, uint16_t color,
                          unsigned alpha)
{
    if (!p || !p->rgb || !p->alpha || x < 0 || y < 0 ||
        x >= p->w || y >= p->h || alpha == 0)
        return;
    size_t i = (size_t) y * p->w + x;
    if (p->alpha[i] == 0) {
        p->rgb[i] = color;
        p->alpha[i] = (uint8_t) alpha;
    } else {
        p->rgb[i] = osd_blend(p->rgb[i], color, alpha);
        p->alpha[i] = (uint8_t) (alpha + p->alpha[i] * (255u - alpha) / 255u);
    }
}

static void osd_panel_rect(osd_panel_t * p, int x, int y, int w, int h,
                           uint16_t color, unsigned alpha)
{
    if (!p || w <= 0 || h <= 0) return;
    int x0 = x < 0 ? 0 : x;
    int y0 = y < 0 ? 0 : y;
    int x1 = x + w > p->w ? p->w : x + w;
    int y1 = y + h > p->h ? p->h : y + h;
    for (int yy = y0; yy < y1; yy++)
        for (int xx = x0; xx < x1; xx++)
            osd_panel_put(p, xx, yy, color, alpha);
}

static void osd_panel_line(osd_panel_t * p, int x0, int y0, int x1, int y1,
                           int thickness, uint16_t color, unsigned alpha)
{
    int dx = x1 > x0 ? x1 - x0 : x0 - x1;
    int dy = y1 > y0 ? y1 - y0 : y0 - y1;
    int sx = x0 < x1 ? 1 : -1;
    int sy = y0 < y1 ? 1 : -1;
    int err = dx - dy;
    int half = thickness / 2;
    for (;;) {
        osd_panel_rect(p, x0 - half, y0 - half, thickness, thickness, color, alpha);
        if (x0 == x1 && y0 == y1) break;
        int e2 = err * 2;
        if (e2 > -dy) { err -= dy; x0 += sx; }
        if (e2 < dx) { err += dx; y0 += sy; }
    }
}

static void osd_panel_circle(osd_panel_t * p, int cx, int cy, int r,
                             uint16_t color, unsigned alpha)
{
    for (int y = -r; y <= r; y++)
        for (int x = -r; x <= r; x++)
            if (x * x + y * y <= r * r)
                osd_panel_put(p, cx + x, cy + y, color, alpha);
}

static int osd_utf8_next(const unsigned char * s, int * pos)
{
    unsigned char c = s[*pos];
    if (!c) return 0;
    int cp = c;
    int n = 1;
    if ((c & 0xe0) == 0xc0) {
        cp = c & 0x1f;
        n = 2;
    } else if ((c & 0xf0) == 0xe0) {
        cp = c & 0x0f;
        n = 3;
    } else if ((c & 0xf8) == 0xf0) {
        cp = c & 0x07;
        n = 4;
    }
    for (int i = 1; i < n; i++) {
        unsigned char cc = s[*pos + i];
        if ((cc & 0xc0) != 0x80) { n = 1; cp = '?'; break; }
        cp = (cp << 6) | (cc & 0x3f);
    }
    *pos += n;
    return cp;
}

static void osd_panel_text(osd_panel_t * p, int x, int top, const char * text,
                           int max_w, float px, uint16_t color, unsigned alpha)
{
    if (!p || !text || !g_osd_font_ok || g_osd_fonts.count == 0) return;
    emu_font_face_t * primary = &g_osd_fonts.faces[0];
    float primary_scale = stbtt_ScaleForPixelHeight(&primary->info, px);
    int ascent = 0, descent = 0, line_gap = 0;
    stbtt_GetFontVMetrics(&primary->info, &ascent, &descent, &line_gap);
    int baseline = top + (int) (ascent * primary_scale + 0.5f);
    int pos = 0;
    int cursor = x;
    while (text[pos]) {
        int cp = osd_utf8_next((const unsigned char *) text, &pos);
        if (!cp) break;
        int idx = emu_font_primary(&g_osd_fonts, cp);
        if (idx < 0) idx = 0;
        emu_font_face_t * face = &g_osd_fonts.faces[idx];
        float scale = stbtt_ScaleForPixelHeight(&face->info, px);
        int adv = 0, lsb = 0;
        stbtt_GetCodepointHMetrics(&face->info, cp, &adv, &lsb);
        int adv_px = (int) (adv * scale + 0.5f);
        if (cursor + adv_px > x + max_w) break;
        int gw = 0, gh = 0, xoff = 0, yoff = 0;
        unsigned char * bmp = stbtt_GetCodepointBitmap(
            &face->info, scale, scale, cp, &gw, &gh, &xoff, &yoff);
        if (bmp) {
            for (int yy = 0; yy < gh; yy++) {
                for (int xx = 0; xx < gw; xx++) {
                    unsigned g = bmp[(size_t) yy * gw + xx];
                    if (g) {
                        unsigned a = (g * alpha + 127u) / 255u;
                        osd_panel_put(p, cursor + xoff + xx,
                                      baseline + yoff + yy, color, a);
                    }
                }
            }
            stbtt_FreeBitmap(bmp, NULL);
        }
        cursor += adv_px;
    }
}

static void osd_load_font(void)
{
    if (g_osd_font_ok) return;
    emu_font_add_named(&g_osd_fonts, "ui.ttf");
    emu_font_add_fallbacks(&g_osd_fonts);
    g_osd_font_ok = g_osd_fonts.count > 0;
    if (!g_osd_font_ok)
        shelf_log("video: osd font missing");
}

static void osd_build_top(void)
{
    if (!osd_panel_begin(&g_osd_top, 0, 0, OSD_W, OSD_TOP_H)) return;
    osd_panel_rect(&g_osd_top, 0, 0, OSD_W, OSD_TOP_H, 0x0000, 155);
    const char * base = strrchr(g_video_path, '/');
    base = base ? base + 1 : g_video_path;
    osd_panel_text(&g_osd_top, 72, 24, base, 620, 18.0f, 0xFFFF, 255);
    /* back chevron */
    osd_panel_line(&g_osd_top, 36, 40, 20, 40, 4, 0xFFFF, 255);
    osd_panel_line(&g_osd_top, 20, 40, 31, 29, 4, 0xFFFF, 255);
    osd_panel_line(&g_osd_top, 20, 40, 31, 51, 4, 0xFFFF, 255);
    /* more */
    osd_panel_circle(&g_osd_top, 730, 40, 3, 0xFFFF, 255);
    osd_panel_circle(&g_osd_top, 743, 40, 3, 0xFFFF, 255);
    osd_panel_circle(&g_osd_top, 756, 40, 3, 0xFFFF, 255);
}

static void osd_build_bottom(bool paused)
{
    g_osd_bottom_paused = paused;
    if (!osd_panel_begin(&g_osd_bottom, 0, OSD_H - OSD_BOTTOM_H,
                         OSD_W, OSD_BOTTOM_H)) return;
    osd_panel_rect(&g_osd_bottom, 0, 0, OSD_W, OSD_BOTTOM_H, 0x0000, 155);
    osd_panel_circle(&g_osd_bottom, 56, 50, 32, 0xFFFF, 34);
    if (paused) {
        osd_panel_rect(&g_osd_bottom, 46, 32, 8, 36, 0xFFFF, 255);
        osd_panel_rect(&g_osd_bottom, 60, 32, 8, 36, 0xFFFF, 255);
    } else {
        osd_panel_line(&g_osd_bottom, 48, 32, 48, 68, 5, 0xFFFF, 255);
        osd_panel_line(&g_osd_bottom, 48, 68, 74, 50, 5, 0xFFFF, 255);
        osd_panel_line(&g_osd_bottom, 74, 50, 48, 32, 5, 0xFFFF, 255);
    }
    osd_panel_rect(&g_osd_bottom, OSD_BAR_X, OSD_BAR_Y,
                   OSD_BAR_W, OSD_BAR_H, 0xFFFF, 70);
    if (g_time_text[0])
        osd_panel_text(&g_osd_bottom, OSD_TIME_X, OSD_TIME_Y,
                       g_time_text, 210, 18.0f, 0xFFFF, 255);
}

static void format_hms(int64_t ms, char * out, size_t cap)
{
    if (ms < 0) ms = 0;
    int64_t sec = ms / 1000;
    int h = (int) (sec / 3600);
    int m = (int) ((sec / 60) % 60);
    int s = (int) (sec % 60);
    snprintf(out, cap, "%02d:%02d:%02d", h, m, s);
}

static void update_time_text(void)
{
    int64_t elapsed_ms = 0;
    int64_t first = g_duration_first_pts;
    int64_t cur = g_current_pts;
    if (cur >= 0 && first >= 0) {
        uint64_t diff;
        if (cur >= first) diff = (uint64_t) (cur - first);
        else diff = (uint64_t) cur + (1ULL << 33) - (uint64_t) first;
        elapsed_ms = (int64_t) ((diff * 1000ULL + 45000ULL) / 90000ULL);
    }
    char elapsed[16], total[16];
    format_hms(elapsed_ms, elapsed, sizeof(elapsed));
    if (g_duration_ready && g_duration_ms > 0) {
        int64_t total_ms = (((int64_t) g_duration_ms + 500) / 1000) * 1000;
        if (total_ms < elapsed_ms)
            total_ms = ((elapsed_ms + 999) / 1000) * 1000;
        format_hms(total_ms, total, sizeof(total));
    } else {
        snprintf(total, sizeof(total), "--:--:--");
    }
    char text[40];
    snprintf(text, sizeof(text), "%s-%s", elapsed, total);
    snprintf(g_time_text, sizeof(g_time_text), "%s", text);
    bool visible = g_nav_alpha > 0 || g_nav_target;
    if (!visible || strcmp(text, g_time_drawn) == 0) return;
    snprintf(g_time_drawn, sizeof(g_time_drawn), "%s", text);
    osd_build_bottom(g_osd_bottom_paused);
}

static void osd_build_menu(void)
{
    g_osd_menu_loop = g_loop;
    if (!osd_panel_begin(&g_osd_menu, 470, 80, 300, 186)) return;
    osd_panel_rect(&g_osd_menu, 0, 0, 300, 186, 0x0862, 238);
    osd_panel_text(&g_osd_menu, 24, 16, TR("查看视频信息"), 252, 18.0f, 0xFFFF, 255);
    char loop_text[128];
    snprintf(loop_text, sizeof(loop_text), TR("循环播放：%s"), g_loop ? TR("开") : TR("关"));
    osd_panel_text(&g_osd_menu, 24, 78, loop_text, 252, 18.0f, 0xFFFF, 255);
    osd_panel_text(&g_osd_menu, 24, 140, TR("从头播放"), 252, 18.0f, 0xFFFF, 255);
    osd_panel_line(&g_osd_menu, 18, 62, 282, 62, 1, 0xFFFF, 40);
    osd_panel_line(&g_osd_menu, 18, 124, 282, 124, 1, 0xFFFF, 40);
}

static void osd_format_size(uint64_t bytes, char * out, size_t size)
{
    if (bytes >= 1024ull * 1024ull)
        snprintf(out, size, "%.1f MB", (double) bytes / (1024.0 * 1024.0));
    else if (bytes >= 1024ull)
        snprintf(out, size, "%.1f KB", (double) bytes / 1024.0);
    else
        snprintf(out, size, "%llu B", (unsigned long long) bytes);
}

static void osd_build_info(void)
{
    g_osd_info_loop = g_loop;
    if (!osd_panel_begin(&g_osd_info, 180, 90, 440, 300)) return;
    osd_panel_rect(&g_osd_info, 0, 0, 440, 300, 0x10C4, 242);
    osd_panel_text(&g_osd_info, 24, 18, TR("视频信息"), 392, 28.0f, 0xFFFF, 255);
    const char * base = strrchr(g_video_path, '/');
    base = base ? base + 1 : g_video_path;
    char size[64] = "";
    struct stat st;
    if (stat(g_video_path, &st) == 0) osd_format_size((uint64_t) st.st_size, size, sizeof(size));
    char dims[64];
    if (g_video_width > 0 && g_video_height > 0)
        snprintf(dims, sizeof(dims), "%d × %d", g_video_width, g_video_height);
    else
        snprintf(dims, sizeof(dims), "%s", TR("未知"));
    osd_panel_text(&g_osd_info, 24, 74, TR("文件名"), 120, 18.0f, 0x8D17, 255);
    osd_panel_text(&g_osd_info, 150, 74, base, 266, 18.0f, 0xFFFF, 255);
    osd_panel_text(&g_osd_info, 24, 122, TR("大小"), 120, 18.0f, 0x8D17, 255);
    osd_panel_text(&g_osd_info, 150, 122, size, 266, 18.0f, 0xFFFF, 255);
    osd_panel_text(&g_osd_info, 24, 170, TR("分辨率"), 120, 18.0f, 0x8D17, 255);
    osd_panel_text(&g_osd_info, 150, 170, dims, 266, 18.0f, 0xFFFF, 255);
    osd_panel_text(&g_osd_info, 24, 218, TR("循环播放"), 120, 18.0f, 0x8D17, 255);
    osd_panel_text(&g_osd_info, 150, 218, g_loop ? TR("开") : TR("关"), 266, 18.0f, 0xFFFF, 255);
}

static void osd_composite_panel(screen_t * s, osd_panel_t * p, int y,
                                unsigned alpha_mul)
{
    if (!p || !p->rgb || !p->alpha || alpha_mul == 0) return;
    for (int yy = 0; yy < p->h; yy++) {
        int ly = y + yy;
        if (ly < 0 || ly >= OSD_H) continue;
        int sx = OSD_H - 1 - ly;
        if (sx < 0 || sx >= s->w) continue;
        const uint8_t * arow = p->alpha + (size_t) yy * p->w;
        const uint16_t * crow = p->rgb + (size_t) yy * p->w;
        for (int xx = 0; xx < p->w; xx++) {
            int lx = p->x + xx;
            if (lx < 0 || lx >= OSD_W || lx >= s->h) continue;
            unsigned a = arow[xx];
            if (!a) continue;
            if (alpha_mul < 255) {
                a = a * alpha_mul / 255u;
                if (!a) continue;
            }
            size_t di = (size_t) lx * s->stride + sx;
            s->pixels[di] = osd_blend(s->pixels[di], crow[xx], a);
        }
    }
}

static void osd_screen_rect(screen_t * s, int x, int y, int w, int h,
                            uint16_t color, unsigned alpha)
{
    if (w <= 0 || h <= 0 || alpha == 0) return;
    int x0 = x < 0 ? 0 : x;
    int y0 = y < 0 ? 0 : y;
    int x1 = x + w > OSD_W ? OSD_W : x + w;
    int y1 = y + h > OSD_H ? OSD_H : y + h;
    for (int ly = y0; ly < y1; ly++) {
        for (int lx = x0; lx < x1; lx++) {
            int sx = OSD_H - 1 - ly;
            int sy = lx;
            if (sx < 0 || sx >= s->w || sy < 0 || sy >= s->h) continue;
            size_t i = (size_t) sy * s->stride + sx;
            s->pixels[i] = osd_blend(s->pixels[i], color, alpha);
        }
    }
}

static bool osd_overlay_needed(void)
{
    return g_osd_ready && (g_nav_alpha > 0 || g_menu_open || g_info_open);
}

static void osd_draw_panels(screen_t * s)
{
    if (g_nav_alpha > 0) {
        int top_y = -((255 - g_nav_alpha) * OSD_TOP_H / 255);
        int bottom_y = (OSD_H - OSD_BOTTOM_H) +
                       (255 - g_nav_alpha) * OSD_BOTTOM_H / 255;
        osd_composite_panel(s, &g_osd_top, top_y, (unsigned) g_nav_alpha);
        osd_composite_panel(s, &g_osd_bottom, bottom_y, (unsigned) g_nav_alpha);
        double frac = g_dragging ? g_drag_fraction : g_play_progress;
        if (frac < 0.0) frac = 0.0;
        if (frac > 1.0) frac = 1.0;
        int fw = (int) (OSD_BAR_W * frac);
        if (fw > 0)
            osd_screen_rect(s, OSD_BAR_X, bottom_y + OSD_BAR_Y, fw, OSD_BAR_H, 0xFFFF,
                            (unsigned) g_nav_alpha);
    }
    if (g_menu_open) osd_composite_panel(s, &g_osd_menu, g_osd_menu.y, 255);
    if (g_info_open) osd_composite_panel(s, &g_osd_info, g_osd_info.y, 255);
}

static void osd_render(screen_t * s)
{
    if (!g_osd_ready || !g_clean_frame) {
        screen_present(s);
        return;
    }
    if (!osd_overlay_needed()) {
        screen_present_buf(s, g_clean_frame);
        return;
    }
    memcpy(s->pixels, g_clean_frame,
           (size_t) SCREEN_W * SCREEN_H * sizeof(uint16_t));
    osd_draw_panels(s);
    screen_present(s);
}

static bool osd_init(void)
{
    g_clean_frame = (uint16_t *) calloc(
        (size_t) SCREEN_W * SCREEN_H, sizeof(uint16_t));
    if (!g_clean_frame) return false;
    osd_load_font();
    osd_build_top();
    osd_build_bottom(false);
    osd_build_menu();
    osd_build_info();
    g_osd_ready = true;
    return true;
}

static void osd_update_clock(int64_t now)
{
    if (!g_osd_ready) return;
    if (g_osd_tick == 0) g_osd_tick = now;
    int64_t dt = now - g_osd_tick;
    if (dt < 0) dt = 0;
    if (dt > 100000) dt = 100000;
    g_osd_tick = now;
    int target = g_nav_target ? 255 : 0;
    if (g_nav_alpha < target) {
        g_nav_alpha += (int) (dt * 255 / 180000);
        if (g_nav_alpha > target) g_nav_alpha = target;
    } else if (g_nav_alpha > target) {
        g_nav_alpha -= (int) (dt * 255 / 180000);
        if (g_nav_alpha < target) g_nav_alpha = target;
    }
    if (g_tap_pending && now - g_pending_tap_time > 320000) {
        g_tap_pending = false;
        g_tap_time = 0;
        g_nav_target = !g_nav_target;
        if (!g_nav_target) {
            g_menu_open = false;
            g_info_open = false;
        }
    }
}

static int64_t scan_first_video_pts(const char * path)
{
    shelf_mpegps_t * ps = shelf_mpegps_open(path);
    if (!ps) return -1;
    shelf_mpegps_type_t type;
    const uint8_t * data = NULL;
    size_t len = 0;
    int64_t first = -1;
    while (shelf_mpegps_next(ps, &type, &data, &len)) {
        if (type != SHELF_MPEGPS_VIDEO) continue;
        int64_t pts = shelf_mpegps_last_pts(ps);
        if (pts >= 0) {
            first = pts;
            break;
        }
    }
    shelf_mpegps_close(ps);
    return first;
}

static int64_t scan_last_video_pts(const char * path, size_t tail_bytes)
{
    shelf_mpegps_t * ps = shelf_mpegps_open(path);
    if (!ps) return -1;
    if (tail_bytes > 0) (void) shelf_mpegps_seek_tail(ps, tail_bytes);
    shelf_mpegps_type_t type;
    const uint8_t * data = NULL;
    size_t len = 0;
    int64_t last = -1;
    while (shelf_mpegps_next(ps, &type, &data, &len)) {
        if (type != SHELF_MPEGPS_VIDEO) continue;
        int64_t pts = shelf_mpegps_last_pts(ps);
        if (pts >= 0) last = pts;
    }
    shelf_mpegps_close(ps);
    return last;
}

/* Estimate total duration from the first and last video PTS. Only the first
 * few packets and the final 2 MiB are read on the normal path, so this does
 * not compete with playback for the whole SD-card file. */
static void * duration_thread(void * arg)
{
    const char * path = (const char *) arg;
    int64_t first = scan_first_video_pts(path);
    int64_t last = -1;
    if (first >= 0) {
        last = scan_last_video_pts(path, 2u * 1024u * 1024u);
        if (last < first)
            last = scan_last_video_pts(path, 0);
    }
    if (first >= 0 && last >= first) {
        uint64_t diff = (uint64_t) (last - first);
        int ms = (int) (((diff * 1000ULL + 45000ULL) / 90000ULL) + 80ULL);
        if (ms < 1) ms = 1;
        g_duration_first_pts = first;
        g_duration_ms = ms;
        shelf_log("video: duration %d ms (first_pts=%lld, last_pts=%lld)",
                  ms, (long long) first, (long long) last);
    } else {
        shelf_log("video: duration unknown (first_pts=%lld, last_pts=%lld)",
                  (long long) first, (long long) last);
    }
    __sync_synchronize();
    g_duration_ready = 1;
    return NULL;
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

    uint16_t * dst = g_clean_frame ? g_clean_frame : s->pixels;
    for (int y = 0; y < sh; y++) {
        uint16_t * row = dst + (size_t) y * s->stride;
        memset(row, 0, (size_t) sw * sizeof(uint16_t));
    }
    if (dest_w <= 0 || dest_h <= 0) {
        osd_render(s);
        return;
    }

    /* Precompute source offsets once per frame instead of one integer
     * division per output pixel (the MIPS core has no fast divider). */
    int y_off[SCREEN_W];
    int uv_off[SCREEN_W];
    for (int sx = 0; sx < dest_w; sx++) {
        int rx = sx * rot_w / dest_w;
        int sy_src = dh - 1 - rx;
        int cy = sy_src < 0 ? 0 : (sy_src >= ch ? ch - 1 : sy_src);
        y_off[sx] = cy * cw;
        uv_off[sx] = (cy >> 1) * cw_chroma;
    }

    for (int sy = 0; sy < dest_h; sy++) {
        uint16_t * row = dst + (size_t) (y0 + sy) * s->stride + x0;
        int sx_src = sy * rot_h / dest_h;
        if (sx_src < 0) sx_src = 0;
        if (sx_src >= cw) sx_src = cw - 1;
        int sx_chroma = sx_src >> 1;
        for (int sx = 0; sx < dest_w; sx++) {
            int yv = yp[y_off[sx] + sx_src];
            int uv = uv_off[sx] + sx_chroma;
            int cu = up[uv];
            int cv = vp[uv];
            row[sx] = yuv_to_rgb565(yv, cu, cv);
        }
    }
    osd_render(s);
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
        if (ioctl(fd, EVIOCGRAB, 1) != 0)
              shelf_log("video: EVIOCGRAB event%d failed: %s", i, strerror(errno));
          in->fds[in->count++] = fd;
    }
}

static void input_close(input_t * in)
{
    for (int i = 0; i < in->count; i++) close(in->fds[i]);
    in->count = 0;
}

static void toggle_pause(screen_t * scr)
{
    (void) scr;
    g_paused = !g_paused;
    osd_build_bottom(g_paused);
}

static void volume_step(int delta)
{
    shelf_audioc_state_t st;
    if (!shelf_audioc_read_state(&st)) return;
    int step = st.volume_step >= 1 && st.volume_step <= 5 ? st.volume_step : 5;
    int max = st.max_volume >= 0 && st.max_volume <= 100 ? st.max_volume : 100;
    int v = st.volume + (delta > 0 ? step : -step);
    if (v < 0) v = 0;
    if (v > max) v = max;
    shelf_audioc_command("set_volume %d", v);
}

static bool video_restart(double fraction)
{
    if (!g_video_path[0]) return false;
    if (fraction < 0.0) fraction = 0.0;
    if (fraction > 1.0) fraction = 1.0;
    char exe[512];
    ssize_t n = readlink("/proc/self/exe", exe, sizeof(exe) - 1);
    if (n <= 0) return false;
    exe[n] = '\0';
    char frac[32];
    snprintf(frac, sizeof(frac), "%.6f", fraction);
    const char * args[7];
    int ac = 0;
    args[ac++] = "shelf-video";
    args[ac++] = g_video_path;
    args[ac++] = "--start";
    args[ac++] = frac;
    if (g_loop) args[ac++] = "--loop";
    args[ac] = NULL;
    execv(exe, (char * const *) args);
    shelf_log("video: restart failed: %s", strerror(errno));
    return false;
}

static void osd_from_portrait(int x, int y, int * lx, int * ly)
{
    *lx = y;
    *ly = OSD_H - 1 - x;
}

static void input_handle_tap(int x, int y)
{
    int64_t now = now_us();
    int64_t dt = now - g_tap_time;
    bool is_double = g_tap_time > 0 && dt >= 0 && dt <= 300000 &&
                     abs(x - g_tap_x) < 90 && abs(y - g_tap_y) < 90;
    g_tap_pending = false;
    if (is_double) {
        g_tap_time = 0;
        toggle_pause(NULL);
        g_nav_target = true;
        return;
    }
    g_tap_time = now;
    g_tap_x = x;
    g_tap_y = y;
    g_tap_pending = true;
    g_pending_tap_time = now;
}

static void input_release(int px, int py)
{
    int x, y;
    osd_from_portrait(px, py, &x, &y);
    if (g_dragging) {
        g_dragging = false;
        g_tap_pending = false;
        g_tap_time = 0;
        video_restart(g_drag_fraction);
        return;
    }
    if (g_info_open) {
        g_info_open = false;
        g_tap_pending = false;
        g_tap_time = 0;
        return;
    }
    if (g_menu_open) {
        if (x >= 470 && x <= 770 && y >= 80 && y <= 278) {
            if (y < 146) {
                g_menu_open = false;
                osd_build_info();
                g_info_open = true;
            } else if (y < 212) {
                g_loop = !g_loop;
                osd_build_menu();
            } else {
                g_menu_open = false;
                video_restart(0.0);
            }
        } else {
            g_menu_open = false;
        }
        g_tap_pending = false;
        g_tap_time = 0;
        return;
    }
    if (g_nav_alpha > 128) {
        if (y < OSD_TOP_H) {
            if (x < 80) {
                g_stop = 1;
                return;
            }
            if (x > 700) {
                g_menu_open = true;
                g_info_open = false;
                osd_build_menu();
                g_tap_pending = false;
                g_tap_time = 0;
                return;
            }
        } else if (y >= OSD_H - OSD_BOTTOM_H && x < 100) {
            toggle_pause(NULL);
            g_tap_pending = false;
            g_tap_time = 0;
            return;
        }
    }
    input_handle_tap(x, y);
}

static void input_poll(input_t * in, screen_t * scr)
{
    for (int i = 0; i < in->count; i++) {
        for (;;) {
            struct input_event ev;
            ssize_t n = read(in->fds[i], &ev, sizeof(ev));
            if (n != (ssize_t) sizeof(ev)) break;
            if (ev.type == EV_ABS) {
                if (ev.code == ABS_X || ev.code == ABS_MT_POSITION_X) {
                    in->touch_x = ev.value;
                    if (in->touching && g_dragging) {
                        int lx = in->touch_y;
                        if (lx < 110) lx = 110;
                        if (lx > 710) lx = 710;
                        g_drag_fraction = (double) (lx - 110) / 600.0;
                    }
                } else if (ev.code == ABS_Y || ev.code == ABS_MT_POSITION_Y) {
                    in->touch_y = ev.value;
                }
            } else if (ev.type == EV_KEY) {
                if (ev.code == BTN_TOUCH) {
                    if (ev.value) {
                        in->touching = true;
                        int lx, ly;
                        osd_from_portrait(in->touch_x, in->touch_y, &lx, &ly);
                        if (g_nav_alpha > 128 && g_osd_ready &&
                            lx >= 100 && lx <= 720 &&
                            ly >= 430 && ly <= 479) {
                            g_dragging = true;
                            if (lx < 110) lx = 110;
                            if (lx > 710) lx = 710;
                            g_drag_fraction = (double) (lx - 110) / 600.0;
                            g_tap_pending = false;
                        }
                    } else if (in->touching) {
                        in->touching = false;
                        int x = in->touch_x;
                        int y = in->touch_y;
                        if (x < 0) x = 0;
                        if (y < 0) y = 0;
                        input_release(x, y);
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

#define VIDEO_V565_MAGIC 0x35363556u /* "V565" */

typedef struct {
    uint32_t magic;
    uint16_t w;
    uint16_t h;
    uint16_t src_w;
    uint16_t src_h;
    uint32_t duration_ms;
    uint32_t reserved[2];
} video_v565_hdr_t;

static bool write_v565(const char * path, const uint16_t * pixels, int w, int h,
                       int src_w, int src_h, uint32_t duration_ms)
{
    if (!path || !pixels || w <= 0 || h <= 0) return false;
    FILE * f = fopen(path, "wb");
    if (!f) return false;
    video_v565_hdr_t hdr;
    memset(&hdr, 0, sizeof(hdr));
    hdr.magic = VIDEO_V565_MAGIC;
    hdr.w = (uint16_t) w;
    hdr.h = (uint16_t) h;
    hdr.src_w = (uint16_t) (src_w > 0 && src_w <= 65535 ? src_w : 0);
    hdr.src_h = (uint16_t) (src_h > 0 && src_h <= 65535 ? src_h : 0);
    hdr.duration_ms = duration_ms;
    size_t count = (size_t) w * (size_t) h;
    bool ok = fwrite(&hdr, sizeof(hdr), 1, f) == 1 &&
              fwrite(pixels, sizeof(uint16_t), count, f) == count;
    if (ok && fflush(f) != 0) ok = false;
    int fd = fileno(f);
    if (ok && fd >= 0) fsync(fd);
    if (fclose(f) != 0) ok = false;
    if (!ok) unlink(path);
    return ok;
}

static bool has_suffix_ci(const char * s, const char * suf)
{
    if (!s || !suf) return false;
    size_t sl = strlen(s), fl = strlen(suf);
    return sl >= fl && strcasecmp(s + sl - fl, suf) == 0;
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

    /* Fast path: seek directly to ~10% of the stream so we don't decode the
     * first 10% of large MPEG files just to grab one preview frame. */
    bool seeked = shelf_mpegps_seek_fraction(ps, 0.10);
    for (int pass = 0; pass < 2 && !captured; pass++) {
        if (pass == 1) {
            if (!seeked) break;
            shelf_mpegps_close(ps);
            mpeg2_close(dec);
            ps = shelf_mpegps_open(path);
            dec = mpeg2_init();
            if (!ps || !dec) break;
            info = mpeg2_info(dec);
            seq = NULL;
            last = NULL;
            seeked = false;
        }
        int frames_seen = 0;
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
                        frames_seen++;
                        if (seeked || shelf_mpegps_progress(ps) >= 0.10) {
                            render_thumb(pixels, tw, th, seq, last);
                            captured = true;
                            break;
                        }
                    }
                }
                if (captured || (seeked && frames_seen >= 30)) break;
            }
            if (captured || !got || (seeked && frames_seen >= 30)) break;
        }
        if (!captured && last) {
            render_thumb(pixels, tw, th, seq, last);
            captured = true;
        }
    }

    int src_w = 0, src_h = 0;
    if (seq) {
        src_w = seq->display_width > 0 ? (int) seq->display_width : (int) seq->width;
        src_h = seq->display_height > 0 ? (int) seq->display_height : (int) seq->height;
    }
    mpeg2_close(dec);
    shelf_mpegps_close(ps);

    uint32_t dur_ms = 0;
    if (captured && has_suffix_ci(out, ".v565")) {
        int64_t first = scan_first_video_pts(path);
        int64_t last_pts = -1;
        if (first >= 0) {
            last_pts = scan_last_video_pts(path, 2u * 1024u * 1024u);
            if (last_pts < first) last_pts = scan_last_video_pts(path, 0);
        }
        if (first >= 0 && last_pts >= first) {
            uint64_t diff = (uint64_t) (last_pts - first);
            uint64_t ms = ((diff * 1000ULL + 45000ULL) / 90000ULL) + 80ULL;
            if (ms > 0xffffffffULL) ms = 0xffffffffULL;
            dur_ms = (uint32_t) ms;
        }
    }

    char tmp[820];
    snprintf(tmp, sizeof(tmp), "%s.tmp", out);
    bool ok = false;
    if (captured) {
        if (has_suffix_ci(out, ".v565"))
            ok = write_v565(tmp, pixels, tw, th, src_w, src_h, dur_ms);
        else
            ok = write_bmp24(tmp, pixels, tw, th);
    }
    if (ok && rename(tmp, out) != 0) {
        unlink(tmp);
        ok = false;
    }
    free(pixels);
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
    shelf_i18n_init();
    const char * path = NULL;
    double start_fraction = 0.0;
    bool loop = false;
    for (int i = 1; i < argc; i++) {
        if (strcmp(argv[i], "--start") == 0 && i + 1 < argc) {
            start_fraction = atof(argv[++i]);
        } else if (strcmp(argv[i], "--loop") == 0) {
            loop = true;
        } else if (!path && argv[i][0]) {
            path = argv[i];
        }
    }
    if (!path || !path[0]) {
        fprintf(stderr, "usage: %s <file.mpg> [--start <fraction>] [--loop]\n", argv[0]);
        return 2;
    }
    snprintf(g_video_path, sizeof(g_video_path), "%s", path);
    g_start_fraction = start_fraction;
    g_loop = loop;
    const char * max_env = getenv("SHELF_VIDEO_MAX_FRAMES");
    unsigned max_frames = max_env ? (unsigned) strtoul(max_env, NULL, 10) : 0;
    bool fast = getenv("SHELF_VIDEO_NOW") != NULL;

    screen_t scr;
    if (!screen_open(&scr)) {
        shelf_log("video: cannot allocate screen buffer");
        return 1;
    }
    osd_init();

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

    if (g_start_fraction > 0.0)
        shelf_mpegps_seek_fraction(ps, g_start_fraction);
    g_play_progress = g_start_fraction;
    pthread_t dur;
    if (pthread_create(&dur, NULL, duration_thread, (void *) path) == 0)
        pthread_detach(dur);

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
        osd_update_clock(now_us());
        update_time_text();
        input_poll(&in, &scr);
        if (g_stop) break;
        if (g_paused) {
            osd_update_clock(now_us());
        update_time_text();
            bool active = g_nav_alpha > 0 || g_nav_target ||
                          g_menu_open || g_info_open;
            if (g_osd_ready && (active || g_osd_was_active))
                osd_render(&scr);
            g_osd_was_active = active;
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
                  int64_t pts = shelf_mpegps_last_pts(ps);
                  if (pts >= 0 && (g_current_pts < 0 || pts > g_current_pts))
                      g_current_pts = pts;
                got = true;
                mpeg2_buffer(dec, (uint8_t *) data, (uint8_t *) data + len);
                for (;;) {
                    mpeg2_state_t state = mpeg2_parse(dec);
                    if (state == STATE_BUFFER) break;
                    if (state == STATE_SEQUENCE || state == STATE_SEQUENCE_REPEATED ||
                        state == STATE_SEQUENCE_MODIFIED) {
                        if (info->sequence) {
                            seq = info->sequence;
                            g_video_width = seq->width;
                            g_video_height = seq->height;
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
                            bool behind = displayed > 0 && (t - next_frame) > (int64_t) period_us * 2;
                            if (!behind || fast) {
                                g_play_progress = shelf_mpegps_progress(ps);
                                render_frame(&scr, seq, last_fbuf);
                                displayed++;
                            }
                            if (!fast)
                                next_frame += period_us;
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
                    g_play_progress = shelf_mpegps_progress(ps);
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
    if (!g_stop && g_loop) {
        shelf_log("video: loop restart");
        video_restart(0.0);
    }
    shelf_log("video: played %u frames", displayed);
    g_stop = 1;
    mpeg2_close(dec);
    shelf_mpegps_close(ps);
    input_close(&in);
    screen_close(&scr);
    return displayed > 0 ? 0 : 1;
}
