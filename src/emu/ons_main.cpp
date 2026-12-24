#define _GNU_SOURCE
#include "ONScripter.h"
#include "ons_platform.h"
extern "C" {
#include "shelf_audioc.h"
}

#include <errno.h>
#include <dirent.h>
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

#define PANEL_W 480
#define PANEL_H 800
#define ONS_W 640
#define ONS_H 480
#define DISP_Y0 ((PANEL_H - ONS_W) / 2)
#define INPUT_MAX 16

ONScripter ons;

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
static bool g_plat_inited;

static int g_in_fds[INPUT_MAX];
static int g_in_count;
static int g_touch_raw_x, g_touch_raw_y;
static bool g_touch_raw;
static bool g_touch_inside;
static bool g_exit_requested;
static bool g_quit_pushed;
static unsigned g_auto_ok_ms;
static uint64_t g_auto_ok_start;
static uint64_t g_plast_ms;

static struct {
    float x[16], y[16];
    int count;
    uint64_t start_ms;
    unsigned interval_ms;
    unsigned hold_ms;
    bool last_down;
    int last_idx;
} g_auto_taps;

static uint64_t g_present_count;
static uint64_t g_last_rss_log_ms;

static unsigned g_max_frames;
static unsigned g_max_ms;

void ons_plat_log(const char * fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    vfprintf(stderr, fmt, ap);
    va_end(ap);
    fputc('\n', stderr);
    fflush(stderr);
}

uint64_t ons_plat_now_ms(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint64_t) ts.tv_sec * 1000ull + (uint64_t) ts.tv_nsec / 1000000ull;
}

static void log_rss(const char * tag)
{
    FILE * f = fopen("/proc/self/statm", "r");
    if (!f) return;
    unsigned long size = 0, res = 0;
    if (fscanf(f, "%lu %lu", &size, &res) == 2) {
        long page = sysconf(_SC_PAGESIZE);
        ons_plat_log("[ons] rss %s: %lu KiB", tag, res * (unsigned long) page / 1024ul);
    }
    fclose(f);
}

/* ------------------------------------------------------------ display */

static void display_open(void)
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
                    ons_plat_log("[ons] fb0 %dx%d bpp=%u stride=%d virt=%u yoff=%u double=%d page=%d",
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
    if (!g_fb_map && g_out_fd < 0)
        g_phys = (uint16_t *) calloc((size_t) PANEL_W * PANEL_H, sizeof(uint16_t));
    ons_plat_log("[ons] display target=%dx%d rot=%dx%d offset=%d,%d fb=%d out=%d",
                 ONS_W, ONS_H, ONS_H, ONS_W, 0, DISP_Y0,
                 g_fb_map != NULL, g_out_fd >= 0);
}

static void display_restore(void)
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

void ons_plat_present(const void * pixels, int w, int h, int pitch)
{
    if (!pixels || !g_plat_inited) return;
    if (w != ONS_W || h != ONS_H) {
        static int warned;
        if (!warned) {
            warned = 1;
            ons_plat_log("[ons] unexpected frame %dx%d", w, h);
        }
    }
    uint16_t * dst = NULL;
    int stride = PANEL_W;
    int draw_w = PANEL_W;
    int draw_h = PANEL_H;
    int target_page = -1;
    if (g_fb_map) {
        stride = g_fb_stride;
        draw_w = g_fb_w < PANEL_W ? g_fb_w : PANEL_W;
        draw_h = g_fb_h < PANEL_H ? g_fb_h : PANEL_H;
        if (g_fb_double) {
            target_page = g_fb_cur_page ^ 1;
            dst = g_fb_page[target_page];
        } else {
            dst = g_fb_page[0];
        }
    } else {
        if (!g_phys)
            g_phys = (uint16_t *) calloc((size_t) PANEL_W * PANEL_H, sizeof(uint16_t));
        dst = g_phys;
    }
    if (!dst || draw_w <= 0 || draw_h <= 0) return;

    for (int y = 0; y < draw_h; y++)
        memset(dst + (size_t) y * (size_t) stride, 0,
               (size_t) draw_w * sizeof(uint16_t));

    const uint16_t * src = (const uint16_t *) pixels;
    int sw = w < ONS_W ? w : ONS_W;
    int sh = h < ONS_H ? h : ONS_H;
    int spitch = pitch / 2;
    for (int ty = 0; ty < sh; ty++) {
        int px = (ONS_H - 1 - ty);
        if (px < 0 || px >= draw_w) continue;
        const uint16_t * srow = src + (size_t) ty * (size_t) spitch;
        for (int tx = 0; tx < sw; tx++) {
            int py = DISP_Y0 + tx;
            if (py < 0 || py >= draw_h) continue;
            dst[(size_t) py * (size_t) stride + px] = srow[tx];
        }
    }

    __sync_synchronize();

    if (g_out_fd >= 0) {
        if (stride == PANEL_W && draw_w == PANEL_W && draw_h == PANEL_H) {
            const char * p = (const char *) dst;
            size_t len = (size_t) PANEL_W * PANEL_H * sizeof(uint16_t);
            while (len > 0) {
                ssize_t n = write(g_out_fd, p, len);
                if (n < 0) {
                    if (errno == EINTR) continue;
                    break;
                }
                if (n == 0) break;
                p += n;
                len -= (size_t) n;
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
            static int pan_warned;
            if (!pan_warned) {
                pan_warned = 1;
                ons_plat_log("[ons] FBIOPAN_DISPLAY failed: %s", strerror(errno));
            }
        }
    }

    g_present_count++;
    uint64_t now = ons_plat_now_ms();
    if (!g_last_rss_log_ms) {
        g_last_rss_log_ms = now;
        char tag[64];
        snprintf(tag, sizeof(tag), "first frame (%llu)", (unsigned long long) g_present_count);
        log_rss(tag);
    } else if (now - g_last_rss_log_ms >= 5000) {
        g_last_rss_log_ms = now;
        log_rss("running");
    }
    if (g_max_frames && g_present_count >= g_max_frames) g_exit_requested = true;
    if (g_max_ms && now - g_plast_ms >= g_max_ms) g_exit_requested = true;
}

/* -------------------------------------------------------------- input */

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

static void push_event(const SDL_Event * ev)
{
    SDL_PushEvent((SDL_Event *) ev);
}

static void push_key(int type, SDLKey sym)
{
    SDL_Event ev;
    memset(&ev, 0, sizeof(ev));
    ev.type = (Uint8) type;
    ev.key.keysym.sym = sym;
    ev.key.state = (type == SDL_KEYDOWN) ? 1 : 0;
    push_event(&ev);
}

static void push_mouse_motion(int x, int y)
{
    SDL_Event ev;
    memset(&ev, 0, sizeof(ev));
    ev.type = SDL_MOUSEMOTION;
    ev.motion.x = (Uint16) x;
    ev.motion.y = (Uint16) y;
    ev.motion.state = g_touch_raw ? SDL_BUTTON(SDL_BUTTON_LEFT) : 0;
    push_event(&ev);
}

static void push_mouse_button(int type, int x, int y, int button)
{
    SDL_Event ev;
    memset(&ev, 0, sizeof(ev));
    ev.type = (Uint8) type;
    ev.button.x = (Uint16) x;
    ev.button.y = (Uint16) y;
    ev.button.button = (Uint8) button;
    ev.button.state = (type == SDL_MOUSEBUTTONDOWN) ? 1 : 0;
    push_event(&ev);
}

static bool map_panel_to_ons(int px, int py, int * lx, int * ly)
{
    if (px < 0 || px >= PANEL_W || py < DISP_Y0 || py >= DISP_Y0 + ONS_W)
        return false;
    int tx = py - DISP_Y0;
    int ty = (ONS_H - 1) - px;
    if (tx < 0) tx = 0;
    if (tx >= ONS_W) tx = ONS_W - 1;
    if (ty < 0) ty = 0;
    if (ty >= ONS_H) ty = ONS_H - 1;
    *lx = tx;
    *ly = ty;
    return true;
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
    g_auto_taps.start_ms = ons_plat_now_ms();
    g_auto_taps.last_down = false;
    ons_plat_log("[ons] auto taps: %d entries, interval=%ums", g_auto_taps.count,
                 g_auto_taps.interval_ms);
}

static void input_open(void)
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
        g_auto_ok_start = ons_plat_now_ms();
        ons_plat_log("[ons] auto ok every %ums", g_auto_ok_ms);
    }
    const char * mf = getenv("SHELF_EMU_MAX_FRAMES");
    if (mf && atoi(mf) > 0) g_max_frames = (unsigned) atoi(mf);
    const char * mm = getenv("SHELF_EMU_MAX_MS");
    if (mm && atoi(mm) > 0) g_max_ms = (unsigned) atoi(mm);
    g_plast_ms = ons_plat_now_ms();
    ons_plat_log("[ons] input devices: %d", g_in_count);
}

static void push_quit_once(void)
{
    if (g_quit_pushed) return;
    g_quit_pushed = true;
    SDL_Event ev;
    memset(&ev, 0, sizeof(ev));
    ev.type = SDL_QUIT;
    push_event(&ev);
}

void ons_plat_pump_input(void)
{
    if (!g_plat_inited) return;
    bool auto_active = g_auto_taps.count > 0;
    int auto_x = 0, auto_y = 0;
    bool auto_down = false;

    for (int i = 0; i < g_in_count; i++) {
        for (;;) {
            struct input_event ev;
            ssize_t n = read(g_in_fds[i], &ev, sizeof(ev));
            if (n != (ssize_t) sizeof(ev)) break;
            if (ev.type == EV_ABS) {
                if (ev.code == ABS_X || ev.code == ABS_MT_POSITION_X) {
                    g_touch_raw_x = ev.value;
                    if (g_touch_raw) {
                        int lx, ly;
                        if (map_panel_to_ons(g_touch_raw_x, g_touch_raw_y, &lx, &ly))
                            push_mouse_motion(lx, ly);
                    }
                } else if (ev.code == ABS_Y || ev.code == ABS_MT_POSITION_Y) {
                    g_touch_raw_y = ev.value;
                    if (g_touch_raw) {
                        int lx, ly;
                        if (map_panel_to_ons(g_touch_raw_x, g_touch_raw_y, &lx, &ly))
                            push_mouse_motion(lx, ly);
                    }
                }
            } else if (ev.type == EV_KEY) {
                if (ev.code == BTN_TOUCH) {
                    int lx, ly;
                    bool inside = map_panel_to_ons(g_touch_raw_x, g_touch_raw_y, &lx, &ly);
                    if (ev.value) {
                        g_touch_raw = true;
                        g_touch_inside = inside;
                        if (inside) {
                            push_mouse_motion(lx, ly);
                            push_mouse_button(SDL_MOUSEBUTTONDOWN, lx, ly, SDL_BUTTON_LEFT);
                        }
                    } else if (g_touch_raw) {
                        g_touch_raw = false;
                        if (g_touch_raw_x >= 0 && g_touch_raw_x < 60 &&
                            g_touch_raw_y >= 0 && g_touch_raw_y < 60) {
                            g_exit_requested = true;
                        }
                        if (g_touch_inside || inside) {
                            push_mouse_motion(lx, ly);
                            push_mouse_button(SDL_MOUSEBUTTONUP, lx, ly, SDL_BUTTON_LEFT);
                        }
                        g_touch_inside = false;
                    }
                } else if (ev.value == 1) {
                    if (ev.code == KEY_PLAYPAUSE || ev.code == KEY_PLAY ||
                        ev.code == KEY_PAUSE) {
                        push_key(SDL_KEYDOWN, SDLK_RETURN);
                    } else if (ev.code == KEY_NEXTSONG || ev.code == KEY_PREVIOUSSONG ||
                               ev.code == KEY_FASTFORWARD) {
                        push_key(SDL_KEYDOWN, SDLK_ESCAPE);
                    } else if (ev.code == KEY_POWER) {
                        g_exit_requested = true;
                    } else if (ev.code == KEY_VOLUMEUP) {
                        volume_step(5);
                    } else if (ev.code == KEY_VOLUMEDOWN) {
                        volume_step(-5);
                    }
                } else if (ev.value == 0) {
                    if (ev.code == KEY_PLAYPAUSE || ev.code == KEY_PLAY ||
                        ev.code == KEY_PAUSE) {
                        push_key(SDL_KEYUP, SDLK_RETURN);
                    } else if (ev.code == KEY_NEXTSONG || ev.code == KEY_PREVIOUSSONG ||
                               ev.code == KEY_FASTFORWARD) {
                        push_key(SDL_KEYUP, SDLK_ESCAPE);
                    }
                }
            }
        }
    }

    if (auto_active) {
        uint64_t elapsed = ons_plat_now_ms() - g_auto_taps.start_ms;
        uint64_t idx64 = elapsed / g_auto_taps.interval_ms;
        uint64_t rem = elapsed % g_auto_taps.interval_ms;
        int idx = (int) (idx64 % (uint64_t) g_auto_taps.count);
        auto_x = (int) g_auto_taps.x[idx];
        auto_y = (int) g_auto_taps.y[idx];
        auto_down = rem < g_auto_taps.hold_ms;
        if (auto_down != g_auto_taps.last_down || idx != g_auto_taps.last_idx) {
            if (g_auto_taps.last_down) {
                push_mouse_motion(auto_x, auto_y);
                push_mouse_button(SDL_MOUSEBUTTONUP,
                                  (int) g_auto_taps.x[g_auto_taps.last_idx],
                                  (int) g_auto_taps.y[g_auto_taps.last_idx],
                                  SDL_BUTTON_LEFT);
            }
            push_mouse_motion(auto_x, auto_y);
            if (auto_down)
                push_mouse_button(SDL_MOUSEBUTTONDOWN, auto_x, auto_y, SDL_BUTTON_LEFT);
            g_auto_taps.last_down = auto_down;
            g_auto_taps.last_idx = idx;
        }
    }

    if (g_auto_ok_ms) {
        uint64_t e = ons_plat_now_ms() - g_auto_ok_start;
        bool down = (e % g_auto_ok_ms) < 80;
        static bool last_ok;
        if (down != last_ok) {
            push_key(down ? SDL_KEYDOWN : SDL_KEYUP, SDLK_RETURN);
            last_ok = down;
        }
    }

    uint64_t now = ons_plat_now_ms();
    if (g_max_ms && now - g_plast_ms >= g_max_ms) g_exit_requested = true;
    if (g_exit_requested) push_quit_once();
}

int ons_plat_exit_requested(void)
{
    return g_exit_requested ? 1 : 0;
}

void ons_plat_shutdown(void)
{
    if (!g_plat_inited) return;
    g_plat_inited = false;
    for (int i = 0; i < g_in_count; i++)
        if (g_in_fds[i] >= 0) close(g_in_fds[i]);
    g_in_count = 0;
    display_restore();
    ons_plat_log("[ons] shutdown frames=%llu elapsed=%llums",
                 (unsigned long long) g_present_count,
                 (unsigned long long) (ons_plat_now_ms() - g_plast_ms));
    log_rss("exit");
}

static void copy_if_missing(const char * src, const char * dst)
{
    if (access(dst, F_OK) == 0) return;
    FILE * in = fopen(src, "rb");
    if (!in) return;
    FILE * out = fopen(dst, "wb");
    if (!out) {
        fclose(in);
        return;
    }
    char buf[16384];
    size_t n;
    while ((n = fread(buf, 1, sizeof(buf), in)) > 0)
        fwrite(buf, 1, n, out);
    fclose(out);
    fclose(in);
}

static void seed_save_dir(const char * save_dir)
{
    if (!save_dir || !save_dir[0]) return;
    DIR * d = opendir(".");
    if (!d) return;
    struct dirent * ent;
    int copied = 0;
    while ((ent = readdir(d)) != NULL) {
        const char * name = ent->d_name;
        size_t nl = strlen(name);
        bool wanted = strcmp(name, "gloval.sav") == 0 ||
                      strcmp(name, "kidoku.dat") == 0 ||
                      (nl > 8 && strncmp(name, "save", 4) == 0 &&
                       strcmp(name + nl - 4, ".dat") == 0);
        if (!wanted) continue;
        char dst[1024];
        if (snprintf(dst, sizeof(dst), "%s/%s", save_dir, name) >= (int) sizeof(dst))
            continue;
        copy_if_missing(name, dst);
        copied++;
    }
    closedir(d);
    if (copied) ons_plat_log("[ons] seeded %d save files into %s", copied, save_dir);
}

static void platform_init(void)
{
    signal(SIGPIPE, SIG_IGN);
    display_open();
    input_open();
    g_plat_inited = true;
}

/* --------------------------------------------------------------- main */

int main(int argc, char ** argv)
{
    fprintf(stderr, "\n=== Shelf ONScripter starting ===\n");
    fflush(stderr);

    const char * gamedir = ".";
    if (argc > 1 && argv[1][0]) gamedir = argv[1];

    platform_init();

    if (chdir(gamedir) != 0) {
        ons_plat_log("[ons] chdir('%s') failed: %s", gamedir, strerror(errno));
    }

    const char * save_dir = getenv("SHELF_EMU_SAVE_DIR");
    if (save_dir && save_dir[0]) {
        mkdir(save_dir, 0777);
        ons.setSaveDir(save_dir);
        seed_save_dir(save_dir);
        ons_plat_log("[ons] save dir: %s", save_dir);
    }

    ons.setArchivePath(".");

    const char * font_env = getenv("SHELF_EMU_FONT");
    if (font_env && font_env[0] && access("default.ttf", R_OK) != 0) {
        ons.setFontFile(font_env);
        ons_plat_log("[ons] using font: %s", font_env);
    }

    if (ons.openScript()) {
        ons_plat_log("[ons] openScript failed");
        ons_plat_shutdown();
        return 1;
    }
    ons_plat_log("[ons] script: %dx%d (internal %dx%d)",
                 ons.getWidth(), ons.getHeight(),
                 ONS_W, ONS_H);

    if (ons.init()) {
        ons_plat_log("[ons] init failed");
        ons_plat_shutdown();
        return 1;
    }
    ons_plat_log("[ons] init complete, executing script");
    log_rss("init");

    ons.executeLabel();

    ons_plat_shutdown();
    return 0;
}
