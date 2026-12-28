#define _GNU_SOURCE
#include "pymo_emu.h"

#include <cpymo_backend_input.h>
#include <cpymo_engine.h>
#include <cpymo_error.h>

#include "shelf_audioc.h"

#include <errno.h>
#include <fcntl.h>
#include <linux/fb.h>
#include <linux/input.h>
#include <pthread.h>
#include <signal.h>
#include <stdarg.h>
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

#define SCREEN_W 480
#define SCREEN_H 800
#define INPUT_MAX 16

static cpymo_engine g_engine;

static int g_fb_fd = -1;
static uint16_t * g_fb_map;
static size_t g_fb_size;
static int g_fb_stride;
static int g_fb_w, g_fb_h;
static bool g_fb_double;
static struct fb_var_screeninfo g_fb_var;
static uint16_t * g_fb_page[2];
static uint32_t g_fb_page_yoffset;
static uint32_t g_fb_initial_yoffset;
static int g_fb_cur_page;
static int g_out_fd = -1;
static uint16_t * g_phys;
static int g_disp_x0, g_disp_y0;
static int g_disp_rot_w, g_disp_rot_h;

static int g_in_fds[INPUT_MAX];
static int g_in_count;
static int g_touch_raw_x, g_touch_raw_y;
static bool g_touch_raw;
static float g_mouse_lx, g_mouse_ly;
static bool g_mouse_useable;
static bool g_mouse_down;
static bool g_key_ok;
static bool g_key_cancel;
static bool g_exit_requested;
static unsigned g_auto_ok_ms;
static uint64_t g_auto_ok_start;

static struct {
    float x[16], y[16];
    int count;
    uint64_t start_ms;
    unsigned interval_ms;
    unsigned hold_ms;
} g_auto_taps;

static cpymo_input g_snapshot;

uint64_t emu_now_ms(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint64_t) ts.tv_sec * 1000ull + (uint64_t) ts.tv_nsec / 1000000ull;
}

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

static void log_rss(const char * tag)
{
    FILE * f = fopen("/proc/self/statm", "r");
    if (!f) return;
    unsigned long size = 0, res = 0;
    if (fscanf(f, "%lu %lu", &size, &res) == 2) {
        long page = sysconf(_SC_PAGESIZE);
        emu_log("[pymo] rss %s: %lu KiB", tag, res * (unsigned long) page / 1024ul);
    }
    fclose(f);
}

/* ------------------------------------------------------------ display */

static void calc_target(int lw, int lh, int * tw, int * th)
{
    const int max_w = SCREEN_H;
    const int max_h = SCREEN_W;
    double sx = (double) max_w / (double) lw;
    double sy = (double) max_h / (double) lh;
    double s = sx < sy ? sx : sy;
    int w = (int) (lw * s + 0.5);
    int h = (int) (lh * s + 0.5);
    if (w < 1) w = 1;
    if (h < 1) h = 1;
    if (w > max_w) w = max_w;
    if (h > max_h) h = max_h;
    *tw = w;
    *th = h;
}

static bool display_open(void)
{
    const char * out = getenv("SHELF_EMU_OUT");
    if (out && out[0])
        g_out_fd = open(out, O_WRONLY | O_CREAT | O_TRUNC, 0644);

    bool no_fb = getenv("SHELF_EMU_HEADLESS") != NULL || getenv("SHELF_EMU_NO_FB") != NULL;
    if (!no_fb) {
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
                    g_fb_fd = fd;
                    g_fb_map = (uint16_t *) map;
                    g_fb_size = fix.smem_len;
                    g_fb_stride = (int) (fix.line_length / 2);
                    g_fb_w = (int) var.xres;
                    g_fb_h = (int) var.yres;
                    g_fb_var = var;
                    g_fb_initial_yoffset = var.yoffset;
                    g_fb_page[0] = (uint16_t *) map;
                    g_fb_page[1] = NULL;
                    g_fb_double = false;
                    size_t page_bytes = (size_t) fix.line_length * (size_t) var.yres;
                    if (var.bits_per_pixel == 16 && var.yres_virtual >= var.yres * 2 &&
                        fix.smem_len >= page_bytes * 2 && page_bytes > 0) {
                        g_fb_double = true;
                        g_fb_page[1] = (uint16_t *) ((uint8_t *) map + page_bytes);
                        g_fb_page_yoffset = var.yres;
                        g_fb_cur_page = (var.yoffset >= var.yres) ? 1 : 0;
                    } else {
                        g_fb_cur_page = 0;
                    }
                    emu_log("[pymo] fb0 %dx%d bpp=%u stride=%d virt=%u yoff=%u double=%d page=%d",
                            g_fb_w, g_fb_h, var.bits_per_pixel, g_fb_stride,
                            var.yres_virtual, var.yoffset, g_fb_double ? 1 : 0,
                            g_fb_cur_page);
                } else {
                    close(fd);
                }
            } else {
                close(fd);
            }
        }
    }

    g_disp_rot_w = g_emu_target_h;
    g_disp_rot_h = g_emu_target_w;
    if (g_disp_rot_w > SCREEN_W) g_disp_rot_w = SCREEN_W;
    if (g_disp_rot_h > SCREEN_H) g_disp_rot_h = SCREEN_H;
    g_disp_x0 = (SCREEN_W - g_disp_rot_w) / 2;
    g_disp_y0 = (SCREEN_H - g_disp_rot_h) / 2;
    if (!g_fb_map && !g_out_fd && !no_fb) {
        /* headless fallback when fb0 is unavailable */
    }
    if (!g_fb_map)
        g_phys = (uint16_t *) calloc((size_t) SCREEN_W * SCREEN_H, sizeof(uint16_t));
    emu_log("[pymo] display target=%dx%d rot=%dx%d offset=%d,%d fb=%d out=%d",
            g_emu_target_w, g_emu_target_h, g_disp_rot_w, g_disp_rot_h,
            g_disp_x0, g_disp_y0, g_fb_map != NULL, g_out_fd >= 0);
    return true;
}

static void display_close(void)
{
    if (g_fb_fd >= 0 && g_fb_double && g_fb_map) {
        uint32_t cur = g_fb_cur_page ? g_fb_page_yoffset : 0;
        if (cur != g_fb_initial_yoffset) {
            struct fb_var_screeninfo var = g_fb_var;
            var.xoffset = 0;
            var.yoffset = g_fb_initial_yoffset;
            ioctl(g_fb_fd, FBIOPAN_DISPLAY, &var);
        }
    }
    if (g_fb_map) munmap(g_fb_map, g_fb_size);
    if (g_fb_fd >= 0) close(g_fb_fd);
    if (g_out_fd >= 0) close(g_out_fd);
    free(g_phys);
    g_fb_map = NULL;
    g_fb_fd = -1;
    g_out_fd = -1;
    g_phys = NULL;
    g_fb_double = false;
    g_fb_page[0] = g_fb_page[1] = NULL;
}

static void display_present(void)
{
    if (!g_emu_target) return;
    uint16_t * dst = NULL;
    int stride = SCREEN_W;
    int draw_w = SCREEN_W;
    int draw_h = SCREEN_H;
    int target_page = -1;

    if (g_fb_map) {
        stride = g_fb_stride;
        draw_w = g_fb_w < SCREEN_W ? g_fb_w : SCREEN_W;
        draw_h = g_fb_h < SCREEN_H ? g_fb_h : SCREEN_H;
        if (g_fb_double) {
            target_page = g_fb_cur_page ^ 1;
            dst = g_fb_page[target_page];
        } else {
            dst = g_fb_page[0];
        }
    } else {
        if (!g_phys)
            g_phys = (uint16_t *) calloc((size_t) SCREEN_W * SCREEN_H, sizeof(uint16_t));
        dst = g_phys;
    }
    if (!dst || draw_w <= 0 || draw_h <= 0) return;

    for (int y = 0; y < draw_h; y++)
        memset(dst + (size_t) y * (size_t) stride, 0,
               (size_t) draw_w * sizeof(uint16_t));

    /* Rotate landscape target 90 degrees clockwise into the portrait panel,
     * matching shelf-video's orientation. */
    for (int ty = 0; ty < g_emu_target_h; ty++) {
        int px = g_disp_x0 + (g_emu_target_h - 1 - ty);
        if (px < 0 || px >= draw_w) continue;
        const uint16_t * srow = g_emu_target + (size_t) ty * (size_t) g_emu_target_w;
        for (int tx = 0; tx < g_emu_target_w; tx++) {
            int py = g_disp_y0 + tx;
            if (py < 0 || py >= draw_h) continue;
            dst[(size_t) py * (size_t) stride + px] = srow[tx];
        }
    }

    __sync_synchronize();

    if (g_out_fd >= 0) {
        if (stride == SCREEN_W && draw_w == SCREEN_W && draw_h == SCREEN_H) {
            write_all(g_out_fd, dst, (size_t) SCREEN_W * SCREEN_H * sizeof(uint16_t));
        } else {
            static const uint16_t black_row[SCREEN_W];
            for (int y = 0; y < SCREEN_H; y++) {
                if (y < draw_h)
                    write_all(g_out_fd, dst + (size_t) y * (size_t) stride,
                              (size_t) draw_w * sizeof(uint16_t));
                else
                    write_all(g_out_fd, black_row, sizeof(black_row));
            }
        }
    }

    if (g_fb_map && g_fb_double && target_page >= 0) {
        struct fb_var_screeninfo var = g_fb_var;
        var.xoffset = 0;
        var.yoffset = target_page ? g_fb_page_yoffset : 0;
        if (ioctl(g_fb_fd, FBIOPAN_DISPLAY, &var) == 0) {
            g_fb_var.yoffset = var.yoffset;
            g_fb_cur_page = target_page;
#ifdef FBIO_WAITFORVSYNC
            unsigned int dummy = 0;
            ioctl(g_fb_fd, FBIO_WAITFORVSYNC, &dummy);
#endif
        } else {
            emu_log("[pymo] FBIOPAN_DISPLAY failed: %s", strerror(errno));
        }
    }
}

/* ------------------------------------------------------------- input */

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
        KEY_POWER, KEY_PLAYPAUSE, KEY_PLAY, KEY_PAUSE,
        KEY_NEXTSONG, KEY_PREVIOUSSONG, KEY_FASTFORWARD,
        KEY_VOLUMEUP, KEY_VOLUMEDOWN
    };
    for (size_t i = 0; i < sizeof(keys) / sizeof(keys[0]); i++)
        if (bits_has(kbits, keys[i])) return true;
    return false;
}

static void parse_auto_taps(const char * spec)
{
    g_auto_taps.count = 0;
    if (!spec || !spec[0]) return;
    const char * p = spec;
    while (*p && g_auto_taps.count < 16) {
        char * end = NULL;
        float x = strtof(p, &end);
        if (end == p) break;
        p = end;
        if (*p == ',') p++;
        float y = strtof(p, &end);
        if (end == p) break;
        p = end;
        g_auto_taps.x[g_auto_taps.count] = x;
        g_auto_taps.y[g_auto_taps.count] = y;
        g_auto_taps.count++;
        while (*p == ' ' || *p == ';' || *p == '|') p++;
    }
    g_auto_taps.interval_ms = 1000;
    g_auto_taps.hold_ms = 80;
    const char * iv = getenv("SHELF_EMU_TAP_MS");
    if (iv && atoi(iv) > 0) g_auto_taps.interval_ms = (unsigned) atoi(iv);
    const char * hv = getenv("SHELF_EMU_TAP_HOLD_MS");
    if (hv && atoi(hv) > 0) g_auto_taps.hold_ms = (unsigned) atoi(hv);
    g_auto_taps.start_ms = emu_now_ms();
    emu_log("[pymo] auto taps: %d entries, interval=%ums", g_auto_taps.count,
            g_auto_taps.interval_ms);
}

void emu_input_init(void)
{
    memset(g_in_fds, -1, sizeof(g_in_fds));
    g_in_count = 0;
    for (int i = 0; i < INPUT_MAX; i++) {
        char path[64];
        snprintf(path, sizeof(path), "/dev/input/event%d", i);
        int fd = open(path, O_RDONLY | O_NONBLOCK | O_CLOEXEC);
        if (fd < 0) continue;
        if (!device_interesting(fd)) {
            close(fd);
            continue;
        }
        g_in_fds[g_in_count++] = fd;
    }
    parse_auto_taps(getenv("SHELF_EMU_TAPS"));
    const char * aok = getenv("SHELF_EMU_AUTO_OK_MS");
    if (aok && atoi(aok) > 0) {
        g_auto_ok_ms = (unsigned) atoi(aok);
        g_auto_ok_start = emu_now_ms();
        emu_log("[pymo] auto ok every %ums", g_auto_ok_ms);
    }
    memset(&g_snapshot, 0, sizeof(g_snapshot));
}

void emu_input_shutdown(void)
{
    for (int i = 0; i < g_in_count; i++)
        if (g_in_fds[i] >= 0) close(g_in_fds[i]);
    g_in_count = 0;
}

void emu_request_exit(void)
{
    g_exit_requested = true;
}

bool emu_exit_requested(void)
{
    return g_exit_requested;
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

static void map_touch_to_logical(int px, int py, bool * inside)
{
    *inside = false;
    if (px < g_disp_x0 || px >= g_disp_x0 + g_disp_rot_w ||
        py < g_disp_y0 || py >= g_disp_y0 + g_disp_rot_h)
        return;
    int qx = px - g_disp_x0;
    int qy = py - g_disp_y0;
    int tx = qy;
    int ty = g_disp_rot_w - 1 - qx;
    if (tx < 0) tx = 0;
    if (tx >= g_emu_target_w) tx = g_emu_target_w - 1;
    if (ty < 0) ty = 0;
    if (ty >= g_emu_target_h) ty = g_emu_target_h - 1;
    g_mouse_lx = (float) tx * (float) g_emu_logical_w / (float) g_emu_target_w;
    g_mouse_ly = (float) ty * (float) g_emu_logical_h / (float) g_emu_target_h;
    *inside = true;
}

void emu_input_poll(void)
{
    for (int i = 0; i < g_in_count; i++) {
        for (;;) {
            struct input_event ev;
            ssize_t n = read(g_in_fds[i], &ev, sizeof(ev));
            if (n != (ssize_t) sizeof(ev)) break;
            if (ev.type == EV_ABS) {
                if (ev.code == ABS_X || ev.code == ABS_MT_POSITION_X)
                    g_touch_raw_x = ev.value;
                else if (ev.code == ABS_Y || ev.code == ABS_MT_POSITION_Y)
                    g_touch_raw_y = ev.value;
            } else if (ev.type == EV_KEY) {
                if (ev.code == BTN_TOUCH) {
                    if (ev.value) {
                        g_touch_raw = true;
                        bool inside = false;
                        map_touch_to_logical(g_touch_raw_x, g_touch_raw_y, &inside);
                        if (inside) g_mouse_useable = true;
                    } else if (g_touch_raw) {
                        g_touch_raw = false;
                        if (g_touch_raw_x >= 0 && g_touch_raw_x < 60 &&
                            g_touch_raw_y >= 0 && g_touch_raw_y < 60) {
                            emu_request_exit();
                        }
                        bool inside = false;
                        map_touch_to_logical(g_touch_raw_x, g_touch_raw_y, &inside);
                        if (inside) g_mouse_useable = true;
                    }
                } else if (ev.value == 1) {
                    if (ev.code == KEY_PLAYPAUSE || ev.code == KEY_PLAY ||
                        ev.code == KEY_PAUSE) {
                        g_key_ok = true;
                    } else if (ev.code == KEY_NEXTSONG || ev.code == KEY_PREVIOUSSONG ||
                               ev.code == KEY_FASTFORWARD) {
                        g_key_cancel = true;
                    } else if (ev.code == KEY_POWER) {
                        emu_request_exit();
                    } else if (ev.code == KEY_VOLUMEUP) {
                        volume_step(5);
                    } else if (ev.code == KEY_VOLUMEDOWN) {
                        volume_step(-5);
                    }
                } else if (ev.value == 0) {
                    if (ev.code == KEY_PLAYPAUSE || ev.code == KEY_PLAY ||
                        ev.code == KEY_PAUSE)
                        g_key_ok = false;
                    else if (ev.code == KEY_NEXTSONG || ev.code == KEY_PREVIOUSSONG ||
                             ev.code == KEY_FASTFORWARD)
                        g_key_cancel = false;
                }
            }
        }
    }

    if (g_auto_taps.count > 0) {
        uint64_t elapsed = emu_now_ms() - g_auto_taps.start_ms;
        uint64_t idx = elapsed / g_auto_taps.interval_ms;
        uint64_t rem = elapsed % g_auto_taps.interval_ms;
        int i = (int) (idx % (uint64_t) g_auto_taps.count);
        bool down = rem < g_auto_taps.hold_ms;
        g_mouse_lx = g_auto_taps.x[i];
        g_mouse_ly = g_auto_taps.y[i];
        g_mouse_useable = true;
        g_mouse_down = down;
    } else {
        g_mouse_down = g_touch_raw;
    }

    if (g_auto_ok_ms) {
        uint64_t e = emu_now_ms() - g_auto_ok_start;
        g_key_ok = (e % g_auto_ok_ms) < 80;
    }

    memset(&g_snapshot, 0, sizeof(g_snapshot));
    g_snapshot.mouse_x = g_mouse_lx;
    g_snapshot.mouse_y = g_mouse_ly;
    g_snapshot.mouse_position_useable = g_mouse_useable;
    g_snapshot.mouse_button = g_mouse_down;
    g_snapshot.ok = g_key_ok;
    g_snapshot.cancel = g_key_cancel;
    g_snapshot.mouse_wheel_delta = 0.0f;
}

cpymo_input cpymo_input_snapshot(void)
{
    return g_snapshot;
}

/* -------------------------------------------------------------- main */

int main(int argc, char ** argv)
{
    signal(SIGPIPE, SIG_IGN);
    fprintf(stderr, "\n=== Shelf PyMO starting ===\n");
    fflush(stderr);

    const char * gamedir = ".";
    if (argc > 1 && argv[1][0]) gamedir = argv[1];

    emu_input_init();

    error_t err = cpymo_engine_init(&g_engine, gamedir);
    if (err != CPYMO_ERR_SUCC) {
        emu_log("[pymo] engine init failed: %s", cpymo_error_message(err));
        emu_input_shutdown();
        return 1;
    }

    int lw = g_engine.gameconfig.imagesize_w;
    int lh = g_engine.gameconfig.imagesize_h;
    if (lw <= 0) lw = 540;
    if (lh <= 0) lh = 360;
    int tw = 0, th = 0;
    calc_target(lw, lh, &tw, &th);
    if (!emu_backend_init(lw, lh, tw, th, gamedir)) {
        emu_log("[pymo] backend init failed");
        cpymo_engine_free(&g_engine);
        emu_input_shutdown();
        return 1;
    }

    {
        char save_dir[1024];
        snprintf(save_dir, sizeof(save_dir), "%s/save", gamedir);
        mkdir(save_dir, 0777);
    }

    emu_log("[pymo] game='%s' logical=%dx%d target=%dx%d startscript=%s",
            g_engine.gameconfig.gametitle, lw, lh, tw, th,
            g_engine.gameconfig.startscript);

    display_open();

    unsigned max_frames = 0;
    const char * mf = getenv("SHELF_EMU_MAX_FRAMES");
    if (mf && atoi(mf) > 0) max_frames = (unsigned) atoi(mf);
    unsigned max_ms = 0;
    const char * mm = getenv("SHELF_EMU_MAX_MS");
    if (mm && atoi(mm) > 0) max_ms = (unsigned) atoi(mm);

    uint64_t start = emu_now_ms();
    uint64_t prev = start;
    unsigned drawn = 0;
    bool first = true;
    bool ok_running = true;

    for (;;) {
        if (emu_exit_requested()) break;
        emu_input_poll();
        uint64_t now = emu_now_ms();
        float dt = (float) (now - prev) / 1000.0f;
        prev = now;
        if (dt < 0.0f) dt = 0.0f;
        if (dt > 0.25f) dt = 0.25f;

        bool redraw = false;
        err = cpymo_engine_update(&g_engine, dt, &redraw);
        if (err == CPYMO_ERR_NO_MORE_CONTENT) break;
        if (err != CPYMO_ERR_SUCC) {
            emu_log("[pymo] engine update error: %s", cpymo_error_message(err));
            ok_running = false;
            break;
        }

        if (redraw || first) {
            emu_target_clear();
            cpymo_engine_draw(&g_engine);
            display_present();
            first = false;
            drawn++;
            if (max_frames && drawn >= max_frames) break;
        }
        if (max_ms && (now - start) >= max_ms) break;
        usleep(16000);
    }

    emu_log("[pymo] exit frames=%u elapsed=%llums running=%d",
            drawn, (unsigned long long) (emu_now_ms() - start), ok_running ? 1 : 0);
    log_rss("exit");

    cpymo_engine_free(&g_engine);
    emu_backend_shutdown();
    display_close();
    emu_input_shutdown();
    return ok_running ? 0 : 1;
}
