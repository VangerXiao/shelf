#define _GNU_SOURCE
#include "ns_shelf_plot.h"
#include "ns_welcome_art.h"
#include "shelf.h"
#include "shelf_i18n.h"
#include "shelf_ime.h"
#include "shelf_icon.h"
#include "shelf_light.h"
#include "shelf_ui_config.h"

#include <ctype.h>
#include <errno.h>
#include <fcntl.h>
#include <math.h>
#include <signal.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/mman.h>
#include <sys/select.h>
#include <sys/stat.h>
#include <sys/time.h>
#include <sys/types.h>
#include <time.h>
#include <unistd.h>

#ifndef HOST_PREVIEW
#include "src/drivers/display/fb/lv_linux_fbdev.h"
#include "src/drivers/evdev/lv_evdev.h"
#endif

#include "utils/errors.h"
#include "utils/log.h"
#include "utils/messages.h"
#include "utils/nsoption.h"
#include "utils/nsurl.h"
#include "netsurf/netsurf.h"
#include "netsurf/browser_window.h"
#include "netsurf/window.h"
#include "netsurf/misc.h"
#include "netsurf/fetch.h"
#include "netsurf/mouse.h"
#include "netsurf/keypress.h"
#include "netsurf/url_db.h"
#include "netsurf/cookie_db.h"
#include "content/fetch.h"
#include "content/backing_store.h"
#include "desktop/browser_history.h"
#include "desktop/gui_table.h"

/* ---------------- Globals expected by shelf_ime.c & shelf_icon.c ---------------- */

lv_font_t * g_font_12;
lv_font_t * g_font_14;
lv_font_t * g_font_18;
lv_font_t * g_font_24;
lv_font_t * g_font_30;
lv_font_t * g_font_40;
lv_font_t * g_font_48;
lv_font_t * g_font_72;
shelf_app_t g_apps[SHELF_MAX_APPS];
int g_app_count;

void shelf_ui_toast(const char * text, uint32_t ms) { (void) text; (void) ms; }
void shelf_ui_raise_home_bar(void) { }

/* ---------------- Layout Constants (Classic Native NetSurf 3.11 Chrome) ---------------- */

#define TOP_BAR_H    48
#define BOT_BAR_H    32
#define VIEW_Y       TOP_BAR_H
#define VIEW_W       NS_VIEW_W
#define VIEW_H       NS_VIEW_H /* 800 - 48 - 32 = 720 */

#define M3_BG        0xFFFFFF
#define M3_BAR_BG    0xE4E7EC
#define M3_CARD_BG   0xF5F7FA
#define M3_TONAL     0xDCE6F2
#define M3_PRIMARY   0x1F5B99
#define M3_INK       0x1C222B
#define M3_MUTED     0x586270
#define M3_BORDER    0xB6BFC9
#define NS_BTN_BG    0xF5F7FA
#define NS_BTN_PRESS 0xCFD9E6
#define NS_HEADER_DK 0x154373

/* ---------------- Scheduler Queue ---------------- */

typedef struct ns_sched_item {
    int64_t when_ms;
    void (*cb)(void * p);
    void * p;
    struct ns_sched_item * next;
} ns_sched_item_t;

static ns_sched_item_t * g_sched_head;

static int64_t now_ms(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (int64_t) ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}

static uint32_t lv_tick_cb(void)
{
    return (uint32_t) now_ms();
}

static nserror shelf_ns_schedule(int t, void (*callback)(void * p), void * p)
{
    /* Remove any existing matching callback */
    ns_sched_item_t ** pp = &g_sched_head;
    while (*pp) {
        if ((*pp)->cb == callback && (*pp)->p == p) {
            ns_sched_item_t * dead = *pp;
            *pp = dead->next;
            free(dead);
        } else {
            pp = &(*pp)->next;
        }
    }
    if (t < 0) return NSERROR_OK;

    ns_sched_item_t * item = (ns_sched_item_t *) malloc(sizeof(*item));
    if (!item) return NSERROR_NOMEM;
    item->when_ms = now_ms() + t;
    item->cb = callback;
    item->p = p;
    item->next = g_sched_head;
    g_sched_head = item;
    return NSERROR_OK;
}

static void shelf_ns_schedule_run(void)
{
    int64_t now = now_ms();
    for (int guard = 0; guard < 64; guard++) {
        ns_sched_item_t ** pp = &g_sched_head;
        ns_sched_item_t * ready = NULL;
        while (*pp) {
            if ((*pp)->when_ms <= now) {
                ready = *pp;
                *pp = ready->next;
                break;
            }
            pp = &(*pp)->next;
        }
        if (!ready) break;
        void (*cb)(void *) = ready->cb;
        void * p = ready->p;
        free(ready);
        if (cb) cb(p);
    }
}

/* ---------------- Browser State ---------------- */

struct gui_window {
    struct browser_window * bw;
    int scroll_x;
    int scroll_y;
    int content_w;
    int content_h;
    bool caret_active;
    int caret_x;
    int caret_y;
    int caret_h;
    bool throbber;
    char url[1024];
    char title[256];
    char status[160];
};

static struct gui_window * g_gw;
static bool g_quit_req;
static bool g_redraw_dirty = true;
static bool g_show_start = true;
static bool g_menu_open;
static bool g_bm_open;
static bool g_about_open;
static bool g_page_input_open;
static float g_zoom = 1.0f;
static uint32_t g_last_redraw_ms;

/* Touch scrolling & inertia */
static bool g_touch_down;
static bool g_touch_dragged;
static int g_touch_start_x, g_touch_start_y;
static int g_touch_last_x, g_touch_last_y;
static float g_vel_x, g_vel_y;
static int64_t g_last_touch_ms;

/* Bookmarks */
#define MAX_BOOKMARKS 32
typedef struct {
    char title[96];
    char url[512];
} bookmark_t;
static bookmark_t g_bookmarks[MAX_BOOKMARKS];
static int g_bookmark_count;

/* LVGL UI widgets */
static lv_obj_t * g_root;
static lv_obj_t * g_url_ta;
static lv_obj_t * g_url_icon;
static lv_obj_t * g_reload_lbl;
static lv_obj_t * g_progress_track;
static lv_obj_t * g_progress_fill;
static bool g_prog_visible;
static float g_prog_pct;
static float g_prog_target;
static int64_t g_prog_done_ms;
static lv_obj_t * g_view_img;
static lv_image_dsc_t g_view_dsc;
static lv_obj_t * g_start_layer;
static lv_obj_t * g_welcome_ta;
static lv_obj_t * g_bm_layer;
static lv_obj_t * g_bm_list;
static lv_obj_t * g_menu_layer;
static lv_obj_t * g_about_layer;
static lv_obj_t * g_status_toast;
static lv_obj_t * g_status_toast_lbl;
static lv_timer_t * g_toast_timer;
static lv_obj_t * g_bot_back_ic;
static lv_obj_t * g_bot_fwd_ic;
static lv_obj_t * g_status_bar_lbl;
static lv_obj_t * g_zoom_status_lbl;
static lv_obj_t * g_page_input_bar;
static lv_obj_t * g_page_input_ta;
static lv_obj_t * g_zoom_pills[4];

static void update_nav_ui(void);
static void progress_start(void);
static void progress_on_status(const char * text);
static void progress_finish(void);
static void progress_tick(void);
static void open_local_test_page(void);
static void show_start_page(bool show);
static void show_bookmarks_sheet(bool show);
static void show_menu_sheet(bool show);
static void show_about_sheet(bool show);
static void show_page_input_bar(bool show);
static void navigate_input_string(const char * raw);
static void browser_toast(const char * msg, uint32_t ms);

/* ---------------- Font Loading (LVGL) ---------------- */

static const void * g_ns_ui_ttf_data;
static size_t g_ns_ui_ttf_size;
static const void * g_ns_cjk_ttf_data;
static size_t g_ns_cjk_ttf_size;

static void ns_mmap_ttf(const char * rel, const void ** out_data, size_t * out_size)
{
    if (*out_data) return;
    char p[512];
    shelf_path(p, sizeof(p), rel);
    int fd = open(p, O_RDONLY);
    if (fd < 0) return;
    struct stat st;
    if (fstat(fd, &st) == 0 && st.st_size > 0) {
        void * m = mmap(NULL, (size_t) st.st_size, PROT_READ, MAP_PRIVATE, fd, 0);
        if (m != MAP_FAILED) {
            *out_data = m;
            *out_size = (size_t) st.st_size;
        }
    }
    close(fd);
}

static lv_font_t * load_lv_font(int px)
{
    ns_mmap_ttf("/assets/fonts/ui.ttf", &g_ns_ui_ttf_data, &g_ns_ui_ttf_size);
    ns_mmap_ttf("/assets/fonts/cjk.ttf", &g_ns_cjk_ttf_data, &g_ns_cjk_ttf_size);
    lv_font_t * f1 = g_ns_ui_ttf_data ? lv_tiny_ttf_create_data(g_ns_ui_ttf_data, g_ns_ui_ttf_size, px) : NULL;
    lv_font_t * f2 = g_ns_cjk_ttf_data ? lv_tiny_ttf_create_data(g_ns_cjk_ttf_data, g_ns_cjk_ttf_size, px) : NULL;
    if (f1 && f2) {
        f1->fallback = f2;
        return f1;
    }
    return f1 ? f1 : (f2 ? f2 : (lv_font_t *) &lv_font_montserrat_14);
}

/* ---------------- Bookmarks Persistence ---------------- */

static void bookmarks_path(char * out, size_t cap)
{
    char dir[512];
    shelf_path(dir, sizeof(dir), "/data/netsurf");
    mkdir(dir, 0755);
    snprintf(out, cap, "%s/bookmarks.txt", dir);
}

static void bookmarks_load(void)
{
    g_bookmark_count = 0;
    char path[560];
    bookmarks_path(path, sizeof(path));
    FILE * f = fopen(path, "r");
    if (!f) return;
    char line[640];
    while (fgets(line, sizeof(line), f) && g_bookmark_count < MAX_BOOKMARKS) {
        char * nl = strpbrk(line, "\r\n");
        if (nl) *nl = '\0';
        char * tab = strchr(line, '\t');
        if (!tab) continue;
        *tab = '\0';
        if (!tab[1]) continue;
        snprintf(g_bookmarks[g_bookmark_count].title,
                 sizeof(g_bookmarks[0].title), "%s", line[0] ? line : tab + 1);
        snprintf(g_bookmarks[g_bookmark_count].url,
                 sizeof(g_bookmarks[0].url), "%s", tab + 1);
        g_bookmark_count++;
    }
    fclose(f);
}

static void bookmarks_save(void)
{
    char path[560];
    bookmarks_path(path, sizeof(path));
    FILE * f = fopen(path, "w");
    if (!f) return;
    for (int i = 0; i < g_bookmark_count; i++) {
        fprintf(f, "%s\t%s\n", g_bookmarks[i].title, g_bookmarks[i].url);
    }
    fclose(f);
}

static void bookmark_add_current(void)
{
    if (!g_gw || !g_gw->url[0] || g_show_start) {
        browser_toast(TR("当前没有可收藏的网页"), 1600);
        return;
    }
    for (int i = 0; i < g_bookmark_count; i++) {
        if (strcmp(g_bookmarks[i].url, g_gw->url) == 0) {
            browser_toast(TR("已在书签中"), 1400);
            return;
        }
    }
    if (g_bookmark_count >= MAX_BOOKMARKS) {
        browser_toast(TR("书签已满 (32)"), 1600);
        return;
    }
    const char * title = g_gw->title[0] ? g_gw->title : g_gw->url;
    snprintf(g_bookmarks[g_bookmark_count].title, sizeof(g_bookmarks[0].title), "%s", title);
    snprintf(g_bookmarks[g_bookmark_count].url, sizeof(g_bookmarks[0].url), "%s", g_gw->url);
    g_bookmark_count++;
    bookmarks_save();
    browser_toast(TR("已添加到书签"), 1600);
}

/* ---------------- NetSurf GUI Tables ---------------- */

static void clamp_scroll(struct gui_window * gw)
{
    if (!gw) return;
    int max_x = gw->content_w > VIEW_W ? gw->content_w - VIEW_W : 0;
    int max_y = gw->content_h > VIEW_H ? gw->content_h - VIEW_H : 0;
    if (gw->scroll_x < 0) gw->scroll_x = 0;
    if (gw->scroll_y < 0) gw->scroll_y = 0;
    if (gw->scroll_x > max_x) gw->scroll_x = max_x;
    if (gw->scroll_y > max_y) gw->scroll_y = max_y;
}

static struct gui_window * gw_create(struct browser_window * bw,
                                     struct gui_window * existing,
                                     gui_window_create_flags flags)
{
    (void) existing;
    (void) flags;
    struct gui_window * gw = (struct gui_window *) calloc(1, sizeof(*gw));
    if (!gw) return NULL;
    gw->bw = bw;
    gw->content_w = VIEW_W;
    gw->content_h = VIEW_H;
    g_gw = gw;
    return gw;
}

static void gw_destroy(struct gui_window * gw)
{
    if (g_gw == gw) g_gw = NULL;
    free(gw);
}

static nserror gw_invalidate(struct gui_window * gw, const struct rect * r)
{
    (void) gw;
    (void) r;
    g_redraw_dirty = true;
    return NSERROR_OK;
}

static bool gw_get_scroll(struct gui_window * gw, int * sx, int * sy)
{
    if (!gw) return false;
    if (sx) *sx = gw->scroll_x;
    if (sy) *sy = gw->scroll_y;
    return true;
}

static nserror gw_set_scroll(struct gui_window * gw, const struct rect * r)
{
    if (!gw || !r) return NSERROR_OK;
    gw->scroll_x = r->x0;
    gw->scroll_y = r->y0;
    clamp_scroll(gw);
    g_redraw_dirty = true;
    return NSERROR_OK;
}

static nserror gw_get_dimensions(struct gui_window * gw, int * w, int * h)
{
    (void) gw;
    if (w) *w = VIEW_W;
    if (h) *h = VIEW_H;
    return NSERROR_OK;
}

static nserror gw_event(struct gui_window * gw, enum gui_window_event ev)
{
    if (!gw) return NSERROR_OK;
    switch (ev) {
    case GW_EVENT_UPDATE_EXTENT:
        if (gw->bw) {
            int cw = VIEW_W, ch = VIEW_H;
            if (browser_window_get_extents(gw->bw, true, &cw, &ch) == NSERROR_OK) {
                gw->content_w = cw > VIEW_W ? cw : VIEW_W;
                gw->content_h = ch > VIEW_H ? ch : VIEW_H;
                clamp_scroll(gw);
            }
        }
        g_redraw_dirty = true;
        break;
    case GW_EVENT_REMOVE_CARET:
        gw->caret_active = false;
        show_page_input_bar(false);
        g_redraw_dirty = true;
        break;
    case GW_EVENT_START_THROBBER:
        gw->throbber = true;
        progress_start();
        update_nav_ui();
        break;
    case GW_EVENT_STOP_THROBBER:
        gw->throbber = false;
        progress_finish();
        update_nav_ui();
        g_redraw_dirty = true;
        break;
    case GW_EVENT_NEW_CONTENT:
        gw->scroll_x = 0;
        gw->scroll_y = 0;
        g_vel_x = g_vel_y = 0.0f;
        if (g_prog_visible && g_prog_target < 90.0f) g_prog_target = 90.0f;
        update_nav_ui();
        g_redraw_dirty = true;
        break;
    default:
        break;
    }
    return NSERROR_OK;
}

static void gw_set_title(struct gui_window * gw, const char * title)
{
    if (!gw) return;
    snprintf(gw->title, sizeof(gw->title), "%s", title ? title : "");
    update_nav_ui();
}

static nserror gw_set_url(struct gui_window * gw, struct nsurl * url)
{
    if (!gw) return NSERROR_OK;
    const char * s = url ? nsurl_access(url) : "";
    snprintf(gw->url, sizeof(gw->url), "%s", s ? s : "");
    update_nav_ui();
    return NSERROR_OK;
}

static void gw_set_status(struct gui_window * gw, const char * text)
{
    if (!gw) return;
    snprintf(gw->status, sizeof(gw->status), "%s", text ? text : "");
    progress_on_status(gw->status);
    if (g_status_bar_lbl && !g_show_start) {
        if (gw->status[0]) lv_label_set_text(g_status_bar_lbl, gw->status);
        else if (gw->title[0]) lv_label_set_text(g_status_bar_lbl, gw->title);
        else lv_label_set_text(g_status_bar_lbl, TR("就绪"));
    }
}

static void gw_place_caret(struct gui_window * gw, int x, int y, int height,
                           const struct rect * clip)
{
    (void) clip;
    if (!gw) return;
    gw->caret_active = true;
    gw->caret_x = x;
    gw->caret_y = y;
    gw->caret_h = height;
    g_redraw_dirty = true;
    show_page_input_bar(true);
}

static struct gui_window_table g_window_table = {
    .create = gw_create,
    .destroy = gw_destroy,
    .invalidate = gw_invalidate,
    .get_scroll = gw_get_scroll,
    .set_scroll = gw_set_scroll,
    .get_dimensions = gw_get_dimensions,
    .event = gw_event,
    .set_title = gw_set_title,
    .set_url = gw_set_url,
    .set_status = gw_set_status,
    .place_caret = gw_place_caret,
};

static const char * shelf_fetch_filetype(const char * unix_path)
{
    if (!unix_path) return "application/octet-stream";
    const char * dot = strrchr(unix_path, '.');
    if (!dot) return "text/plain";
    if (strcasecmp(dot, ".html") == 0 || strcasecmp(dot, ".htm") == 0) return "text/html";
    if (strcasecmp(dot, ".css") == 0) return "text/css";
    if (strcasecmp(dot, ".png") == 0) return "image/png";
    if (strcasecmp(dot, ".jpg") == 0 || strcasecmp(dot, ".jpeg") == 0) return "image/jpeg";
    if (strcasecmp(dot, ".gif") == 0) return "image/gif";
    if (strcasecmp(dot, ".bmp") == 0) return "image/bmp";
    if (strcasecmp(dot, ".ico") == 0) return "image/x-icon";
    if (strcasecmp(dot, ".txt") == 0) return "text/plain";
    if (strcasecmp(dot, ".xml") == 0) return "application/xml";
    return "application/octet-stream";
}

static struct nsurl * shelf_fetch_get_resource_url(const char * path)
{
    if (!path || !path[0]) return NULL;
    char full[768];
    shelf_path(full, sizeof(full), "/assets/netsurf/");
    size_t len = strlen(full);
    snprintf(full + len, sizeof(full) - len, "%s", path);
    if (access(full, R_OK) != 0) {
        snprintf(full, sizeof(full), "/opt/r1-deps/host/share/netsurf/%s", path);
        if (access(full, R_OK) != 0) return NULL;
    }
    char uri[800];
    snprintf(uri, sizeof(uri), "file://%s", full);
    struct nsurl * url = NULL;
    if (nsurl_create(uri, &url) != NSERROR_OK) return NULL;
    return url;
}

static struct gui_fetch_table g_fetch_table = {
    .filetype = shelf_fetch_filetype,
    .get_resource_url = shelf_fetch_get_resource_url,
};

static void shelf_ns_quit(void)
{
    g_quit_req = true;
}

static struct gui_misc_table g_misc_table = {
    .schedule = shelf_ns_schedule,
    .quit = shelf_ns_quit,
};

/* ---------------- NetSurf Redraw & Fetch Pump ---------------- */

static void redraw_viewport_now(void)
{
    if (!g_gw || !g_gw->bw || g_show_start) return;
    if (!browser_window_redraw_ready(g_gw->bw)) return;

    struct redraw_context ctx = {
        .interactive = true,
        .background_images = true,
        .plot = &ns_shelf_plotters,
        .priv = NULL,
    };
    struct rect clip = { .x0 = 0, .y0 = 0, .x1 = VIEW_W, .y1 = VIEW_H };
    ns_shelf_plot_clear(0xFFFFFF);
    browser_window_redraw(g_gw->bw, -g_gw->scroll_x, -g_gw->scroll_y, &clip, &ctx);
    if (g_gw->caret_active) {
        int cx = (int) lroundf(g_gw->caret_x * g_zoom) - g_gw->scroll_x;
        int cy = (int) lroundf(g_gw->caret_y * g_zoom) - g_gw->scroll_y;
        int ch = (int) lroundf(g_gw->caret_h * g_zoom);
        ns_shelf_plot_draw_caret(cx, cy, ch);
    }
    g_redraw_dirty = false;
    g_last_redraw_ms = lv_tick_get();
    if (g_view_img) lv_obj_invalidate(g_view_img);
}

static void pump_netsurf(void)
{
    fd_set rfds, wfds, efds;
    int maxfd = -1;
    FD_ZERO(&rfds);
    FD_ZERO(&wfds);
    FD_ZERO(&efds);
    if (fetch_fdset(&rfds, &wfds, &efds, &maxfd) == NSERROR_OK && maxfd >= 0) {
        struct timeval tv = { .tv_sec = 0, .tv_usec = 0 };
        (void) select(maxfd + 1, &rfds, &wfds, &efds, &tv);
    }
    shelf_ns_schedule_run();
}

/* ---------------- UI Helpers ---------------- */

static lv_obj_t * ui_box(lv_obj_t * p, int x, int y, int w, int h)
{
    lv_obj_t * o = lv_obj_create(p);
    lv_obj_remove_style_all(o);
    lv_obj_set_pos(o, x, y);
    lv_obj_set_size(o, w, h);
    lv_obj_clear_flag(o, LV_OBJ_FLAG_SCROLLABLE);
    return o;
}

static void toast_hide_cb(lv_timer_t * t)
{
    (void) t;
    if (g_status_toast) lv_obj_add_flag(g_status_toast, LV_OBJ_FLAG_HIDDEN);
    g_toast_timer = NULL;
}

static void browser_toast(const char * msg, uint32_t ms)
{
    if (!g_status_toast || !g_status_toast_lbl || !msg) return;
    lv_label_set_text(g_status_toast_lbl, msg);
    lv_obj_clear_flag(g_status_toast, LV_OBJ_FLAG_HIDDEN);
    lv_obj_move_foreground(g_status_toast);
    if (g_toast_timer) lv_timer_delete(g_toast_timer);
    g_toast_timer = lv_timer_create(toast_hide_cb, ms, NULL);
    lv_timer_set_repeat_count(g_toast_timer, 1);
}

static lv_obj_t * make_icon(lv_obj_t * p, const char * name, int x, int y, int sz, uint32_t col)
{
    lv_obj_t * ic = shelf_icon_create(p, name, x, y, sz);
    if (ic) {
        lv_obj_set_style_image_recolor(ic, lv_color_hex(col), 0);
        lv_obj_set_style_image_recolor_opa(ic, LV_OPA_COVER, 0);
    }
    return ic;
}

static void progress_apply_width(void)
{
    if (!g_progress_track || !g_progress_fill) return;
    if (!g_prog_visible) {
        lv_obj_add_flag(g_progress_track, LV_OBJ_FLAG_HIDDEN);
        return;
    }
    lv_obj_clear_flag(g_progress_track, LV_OBJ_FLAG_HIDDEN);
    float pct = g_prog_pct < 0.0f ? 0.0f : (g_prog_pct > 100.0f ? 100.0f : g_prog_pct);
    int w = (int) lroundf(pct * (float) SHELF_W / 100.0f);
    if (w < 8) w = 8;
    lv_obj_set_width(g_progress_fill, w);
}

static void progress_start(void)
{
    g_prog_visible = true;
    g_prog_pct = 12.0f;
    g_prog_target = 28.0f;
    g_prog_done_ms = 0;
    progress_apply_width();
}

static void progress_on_status(const char * text)
{
    if (!text || !text[0] || !g_prog_visible) return;
    /* Try parsing explicit (a/b) or N% from NetSurf status strings */
    const char * lp = strchr(text, '(');
    if (lp) {
        int a = 0, b = 0;
        if (sscanf(lp + 1, "%d/%d", &a, &b) == 2 && b > 0 && a >= 0) {
            float p = 35.0f + 55.0f * (float) a / (float) b;
            if (p > 92.0f) p = 92.0f;
            if (p > g_prog_target) g_prog_target = p;
            return;
        }
        int pct = 0;
        if (sscanf(lp + 1, "%d%%", &pct) == 1 && pct > 0 && pct <= 100) {
            float p = 20.0f + 0.72f * (float) pct;
            if (p > g_prog_target) g_prog_target = p;
            return;
        }
    }
    if (strcasestr(text, "looking") || strstr(text, "查找")) {
        if (g_prog_target < 30.0f) g_prog_target = 30.0f;
    } else if (strcasestr(text, "connect") || strstr(text, "连接")) {
        if (g_prog_target < 46.0f) g_prog_target = 46.0f;
    } else if (strcasestr(text, "fetch") || strcasestr(text, "transfer") ||
               strcasestr(text, "receiv") || strstr(text, "获取") || strstr(text, "正在")) {
        float next = g_prog_target + 6.0f;
        if (next < 62.0f) next = 62.0f;
        if (next > 88.0f) next = 88.0f;
        g_prog_target = next;
    } else if (strcasestr(text, "format") || strcasestr(text, "process") || strstr(text, "排版")) {
        if (g_prog_target < 92.0f) g_prog_target = 92.0f;
    } else if (strcasestr(text, "done") || strstr(text, "完成")) {
        g_prog_target = 100.0f;
    }
}

static void progress_finish(void)
{
    if (!g_prog_visible) return;
    g_prog_target = 100.0f;
    if (g_prog_done_ms == 0) g_prog_done_ms = now_ms();
}

static void progress_tick(void)
{
    if (!g_prog_visible) return;
    if (g_gw && g_gw->throbber && g_prog_done_ms == 0 && g_prog_target < 90.0f) {
        g_prog_target += 0.22f;
    }
    float diff = g_prog_target - g_prog_pct;
    if (fabsf(diff) > 0.2f) {
        g_prog_pct += diff * (g_prog_done_ms ? 0.35f : 0.18f);
    } else {
        g_prog_pct = g_prog_target;
    }
    if (g_prog_done_ms && g_prog_pct >= 99.2f && now_ms() - g_prog_done_ms >= 220) {
        g_prog_visible = false;
        g_prog_done_ms = 0;
    }
    progress_apply_width();
}

static void update_nav_ui(void)
{
    bool loading = g_gw && g_gw->throbber && !g_show_start;
    if (g_reload_lbl) lv_label_set_text(g_reload_lbl, loading ? LV_SYMBOL_CLOSE : LV_SYMBOL_REFRESH);
    if (g_url_ta && !lv_obj_has_state(g_url_ta, LV_STATE_FOCUSED)) {
        if (g_show_start) {
            lv_textarea_set_text(g_url_ta, "");
            if (g_url_icon) {
                shelf_icon_set(g_url_icon, "search");
                lv_obj_set_style_image_recolor(g_url_icon, lv_color_hex(M3_MUTED), 0);
            }
        } else if (g_gw) {
            lv_textarea_set_text(g_url_ta, g_gw->url);
            if (g_url_icon) {
                bool is_https = strncmp(g_gw->url, "https://", 8) == 0;
                shelf_icon_set(g_url_icon, is_https ? "lock" : "explore");
                lv_obj_set_style_image_recolor(g_url_icon,
                    lv_color_hex(is_https ? M3_PRIMARY : M3_MUTED), 0);
            }
        }
    }
    bool can_back = !g_show_start && g_gw && g_gw->bw && browser_window_history_back_available(g_gw->bw);
    bool can_fwd = !g_show_start && g_gw && g_gw->bw && browser_window_history_forward_available(g_gw->bw);
    if (g_bot_back_ic)
        lv_obj_set_style_image_recolor(g_bot_back_ic, lv_color_hex(can_back ? M3_INK : 0xA4AEBC), 0);
    if (g_bot_fwd_ic)
        lv_obj_set_style_image_recolor(g_bot_fwd_ic, lv_color_hex(can_fwd ? M3_INK : 0xA4AEBC), 0);
    if (g_status_bar_lbl) {
        if (g_show_start) {
            lv_label_set_text(g_status_bar_lbl, TR("就绪"));
        } else if (g_gw && g_gw->status[0]) {
            lv_label_set_text(g_status_bar_lbl, g_gw->status);
        } else if (g_gw && g_gw->title[0]) {
            lv_label_set_text(g_status_bar_lbl, g_gw->title);
        } else {
            lv_label_set_text(g_status_bar_lbl, TR("就绪"));
        }
    }
    if (g_zoom_status_lbl) {
        char zb[16];
        snprintf(zb, sizeof(zb), "%d%%", (int) lroundf(g_zoom * 100.0f));
        lv_label_set_text(g_zoom_status_lbl, zb);
    }
}

static void url_encode_query(const char * in, char * out, size_t cap)
{
    static const char hex[] = "0123456789ABCDEF";
    size_t j = 0;
    for (size_t i = 0; in[i] && j + 4 < cap; i++) {
        unsigned char c = (unsigned char) in[i];
        if (isalnum(c) || c == '-' || c == '_' || c == '.' || c == '~') {
            out[j++] = (char) c;
        } else if (c == ' ') {
            out[j++] = '+';
        } else {
            out[j++] = '%';
            out[j++] = hex[c >> 4];
            out[j++] = hex[c & 0xF];
        }
    }
    out[j] = '\0';
}

static void navigate_url_exact(const char * url_str)
{
    if (!url_str || !url_str[0] || !g_gw || !g_gw->bw) return;
    struct nsurl * url = NULL;
    if (nsurl_create(url_str, &url) != NSERROR_OK || !url) {
        browser_toast(TR("无效的网址格式"), 1800);
        return;
    }
    show_start_page(false);
    show_bookmarks_sheet(false);
    show_menu_sheet(false);
    show_about_sheet(false);
    show_page_input_bar(false);
    shelf_ime_hide();
    progress_start();
    browser_window_navigate(g_gw->bw, url, NULL, BW_NAVIGATE_HISTORY, NULL, NULL, NULL);
    nsurl_unref(url);
    update_nav_ui();
}

static void open_local_test_page(void)
{
    char path[560];
    shelf_path(path, sizeof(path), "/assets/netsurf/test.html");
    if (access(path, R_OK) != 0) {
        snprintf(path, sizeof(path), "/tmp/ns_welcome.html");
        FILE * f = fopen(path, "w");
        if (f) {
            fprintf(f,
                "<!DOCTYPE html><html><head><meta charset='utf-8'>"
                "<title>NetSurf for Shelf · 测试页</title>"
                "<style>"
                "body{font-family:sans-serif;margin:0;padding:14px;background:#fff;color:#1c222b;line-height:1.55;}"
                ".hdr{background:#1f5b99;color:#fff;padding:14px 16px;margin:-14px -14px 14px -14px;border-bottom:2px solid #154373;}"
                ".hdr h1{margin:0 0 3px 0;font-size:20px;}"
                ".hdr p{margin:0;font-size:12px;color:#d6e6f7;}"
                ".card{background:#f5f7fa;border:1px solid #cbd2dc;padding:10px 12px;margin:10px 0;}"
                ".tag{display:inline-block;background:#dce6f2;color:#154373;border:1px solid #b8cce4;padding:2px 7px;font-size:12px;margin-right:6px;}"
                "table{width:100%%;border-collapse:collapse;margin:10px 0;font-size:13px;}"
                "th,td{border:1px solid #cbd2dc;padding:6px 8px;text-align:left;}"
                "th{background:#edf1f6;}"
                "a{color:#1f5b99;text-decoration:underline;}"
                "input[type=text]{width:68%%;padding:5px;border:1px solid #8f99a8;font-size:13px;}"
                "input[type=submit]{padding:5px 12px;background:#1f5b99;color:#fff;border:1px solid #154373;font-size:13px;}"
                "</style></head><body>"
                "<div class='hdr'><h1>NetSurf 3.11 中文渲染引擎</h1>"
                "<p>HiBy R1 · 480×800 RGB565 · mbedTLS HTTPS + FreeType</p></div>"
                "<div><span class='tag'>HTML5</span><span class='tag'>CSS 3</span>"
                "<span class='tag'>HTTPS</span><span class='tag'>纯端侧极速</span></div>"
                "<div class='card'><b>架构特性：</b>运行于独立子进程，退出即由 Linux 内核 100%% 回收内存，"
                "浏览网页时后台无损音乐播放不中断。</div>"
                "<p>快捷测试：<a href='https://cn.bing.com/'>必应中文搜索</a> · "
                "<a href='https://zh.m.wikipedia.org/'>维基百科移动版</a> · "
                "<a href='http://www.baidu.com/baidu.html?from=noscript'>百度无脚本页</a> · "
                "<a href='about:about'>NetSurf 内置页面</a></p>"
                "<form action='https://cn.bing.com/search' method='get'>"
                "<input type='text' name='q' value='HiBy R1'> "
                "<input type='submit' value='必应搜索'></form>"
                "<table><tr><th>模块</th><th>技术栈</th><th>状态</th></tr>"
                "<tr><td>安全传输</td><td>libcurl + mbedTLS 3.6</td><td>已启用</td></tr>"
                "<tr><td>排版渲染</td><td>Hubbub + LibCSS + FreeType</td><td>已启用</td></tr>"
                "<tr><td>输入法</td><td>Shelf M3 中英文软键盘</td><td>已集成</td></tr></table>"
                "</body></html>");
            fclose(f);
        }
    }
    char uri[600];
    snprintf(uri, sizeof(uri), "file://%s", path);
    navigate_url_exact(uri);
}

static void navigate_input_string(const char * raw)
{
    if (!raw) return;
    while (*raw == ' ' || *raw == '\t') raw++;
    if (!*raw) return;

    char url[1200];
    if (strncasecmp(raw, "http://", 7) == 0 ||
        strncasecmp(raw, "https://", 8) == 0 ||
        strncasecmp(raw, "file://", 7) == 0 ||
        strncasecmp(raw, "about:", 6) == 0) {
        snprintf(url, sizeof(url), "%s", raw);
    } else if (strchr(raw, '.') != NULL && strchr(raw, ' ') == NULL) {
        bool local = strncmp(raw, "192.168.", 8) == 0 ||
                     strncmp(raw, "10.", 3) == 0 ||
                     strncmp(raw, "172.", 4) == 0 ||
                     strncmp(raw, "127.", 4) == 0 ||
                     strncasecmp(raw, "localhost", 9) == 0;
        snprintf(url, sizeof(url), "%s%s", local ? "http://" : "https://", raw);
    } else {
        char enc[768];
        url_encode_query(raw, enc, sizeof(enc));
        /* Bing CN returns real server-rendered HTML results without JS captcha
         * (unlike Baidu /s which forces JS verification on non-JS browsers). */
        snprintf(url, sizeof(url), "https://cn.bing.com/search?q=%s", enc);
    }
    navigate_url_exact(url);
}

/* ---------------- Webpage Input Floating Bar (for <input>/<textarea>) ---------------- */

static void send_utf8_to_netsurf(const char * s, bool submit)
{
    if (!g_gw || !g_gw->bw) return;
    if (s) {
        size_t len = strlen(s);
        size_t pos = 0;
        while (pos < len) {
            const uint8_t * u = (const uint8_t *) (s + pos);
            uint32_t cp = 0;
            size_t step = 1;
            if (u[0] < 0x80) { cp = u[0]; step = 1; }
            else if ((u[0] & 0xE0) == 0xC0 && pos + 1 < len) {
                cp = ((uint32_t)(u[0] & 0x1F) << 6) | (u[1] & 0x3F); step = 2;
            } else if ((u[0] & 0xF0) == 0xE0 && pos + 2 < len) {
                cp = ((uint32_t)(u[0] & 0x0F) << 12) | ((uint32_t)(u[1] & 0x3F) << 6) | (u[2] & 0x3F); step = 3;
            } else if ((u[0] & 0xF8) == 0xF0 && pos + 3 < len) {
                cp = ((uint32_t)(u[0] & 0x07) << 18) | ((uint32_t)(u[1] & 0x3F) << 12) |
                     ((uint32_t)(u[2] & 0x3F) << 6) | (u[3] & 0x3F); step = 4;
            }
            if (cp > 0) browser_window_key_press(g_gw->bw, cp);
            pos += step;
        }
    }
    if (submit) browser_window_key_press(g_gw->bw, NS_KEY_CR);
    g_redraw_dirty = true;
}

static void show_page_input_bar(bool show)
{
    g_page_input_open = show;
    if (!g_page_input_bar) return;
    if (show) {
        lv_textarea_set_text(g_page_input_ta, "");
        lv_obj_clear_flag(g_page_input_bar, LV_OBJ_FLAG_HIDDEN);
        lv_obj_move_foreground(g_page_input_bar);
        shelf_ime_show(g_page_input_ta);
    } else {
        lv_obj_add_flag(g_page_input_bar, LV_OBJ_FLAG_HIDDEN);
        if (shelf_ime_target() == g_page_input_ta) shelf_ime_hide();
    }
}

static void page_input_fill_cb(lv_event_t * e)
{
    bool submit = lv_event_get_user_data(e) != NULL;
    const char * txt = g_page_input_ta ? lv_textarea_get_text(g_page_input_ta) : "";
    send_utf8_to_netsurf(txt, submit);
    show_page_input_bar(false);
}

static void page_input_ready_cb(lv_event_t * e)
{
    (void) e;
    const char * txt = g_page_input_ta ? lv_textarea_get_text(g_page_input_ta) : "";
    send_utf8_to_netsurf(txt, true);
    show_page_input_bar(false);
}

/* ---------------- Viewport Touch Handling ---------------- */

static void viewport_event_cb(lv_event_t * e)
{
    lv_event_code_t code = lv_event_get_code(e);
    if (g_show_start || !g_gw || !g_gw->bw) return;

    lv_indev_t * indev = lv_indev_active();
    lv_point_t pt = {0, 0};
    if (indev) lv_indev_get_point(indev, &pt);
    int vx = pt.x;
    int vy = pt.y - VIEW_Y;

    if (code == LV_EVENT_PRESSED) {
        if (shelf_ime_is_open()) {
            shelf_ime_hide();
            show_page_input_bar(false);
        }
        if (g_menu_open) show_menu_sheet(false);
        g_touch_down = true;
        g_touch_dragged = false;
        g_touch_start_x = g_touch_last_x = vx;
        g_touch_start_y = g_touch_last_y = vy;
        g_vel_x = g_vel_y = 0.0f;
        g_last_touch_ms = now_ms();
    } else if (code == LV_EVENT_PRESSING && g_touch_down) {
        int dx = vx - g_touch_last_x;
        int dy = vy - g_touch_last_y;
        if (!g_touch_dragged &&
            (abs(vx - g_touch_start_x) > 10 || abs(vy - g_touch_start_y) > 10)) {
            g_touch_dragged = true;
        }
        if (g_touch_dragged && (dx != 0 || dy != 0)) {
            g_gw->scroll_x -= dx;
            g_gw->scroll_y -= dy;
            clamp_scroll(g_gw);
            g_vel_x = g_vel_x * 0.5f - (float) dx * 0.5f;
            g_vel_y = g_vel_y * 0.5f - (float) dy * 0.5f;
            g_last_touch_ms = now_ms();
            g_redraw_dirty = true;
        }
        g_touch_last_x = vx;
        g_touch_last_y = vy;
    } else if (code == LV_EVENT_RELEASED && g_touch_down) {
        g_touch_down = false;
        if (!g_touch_dragged) {
            int doc_x = (int) lroundf((float)(vx + g_gw->scroll_x) / g_zoom);
            int doc_y = (int) lroundf((float)(vy + g_gw->scroll_y) / g_zoom);
            browser_window_mouse_click(g_gw->bw, BROWSER_MOUSE_PRESS_1, doc_x, doc_y);
            browser_window_mouse_click(g_gw->bw, BROWSER_MOUSE_CLICK_1, doc_x, doc_y);
            g_redraw_dirty = true;
        } else if (now_ms() - g_last_touch_ms > 90) {
            g_vel_x = g_vel_y = 0.0f;
        }
    }
}

/* ---------------- Classic NetSurf Welcome Page, Bookmarks, Menu & About ---------------- */

typedef struct {
    const char * title_key;
    const char * url;
} welcome_link_t;

static const welcome_link_t g_welcome_links[] = {
    /* Left column */
    { "必应搜索",   "https://cn.bing.com/" },
    { "维基百科",   "https://zh.m.wikipedia.org/" },
    { "BBC News",   "https://www.bbc.com/news" },
    { "68k News",   "http://68k.news/" },
    { "路由器后台", "http://192.168.1.1/" },
    /* Right column */
    { "DuckDuckGo", "https://lite.duckduckgo.com/lite/" },
    { "Hacker News","https://news.ycombinator.com/" },
    { "Slashdot",   "https://slashdot.org/" },
    { "W3C",        "https://www.w3.org/" },
    { "本地测试页", "shelf:test" },
};
#define WELCOME_LINK_COUNT ((int)(sizeof(g_welcome_links) / sizeof(g_welcome_links[0])))

static bool ns_is_zh_lang(void)
{
    const char * l = shelf_ui_lang();
    return (!l || !l[0] || strncmp(l, "zh", 2) == 0);
}

static void welcome_link_cb(lv_event_t * e)
{
    int idx = (int)(intptr_t) lv_event_get_user_data(e);
    if (idx < 0 || idx >= WELCOME_LINK_COUNT) return;
    const char * u = g_welcome_links[idx].url;
    if (strcmp(u, "shelf:test") == 0) {
        open_local_test_page();
    } else if (strcmp(u, "https://zh.m.wikipedia.org/") == 0 && !ns_is_zh_lang()) {
        navigate_url_exact("https://en.m.wikipedia.org/");
    } else {
        navigate_url_exact(u);
    }
}

static void welcome_subnav_cb(lv_event_t * e)
{
    int id = (int)(intptr_t) lv_event_get_user_data(e);
    if (id == 0) navigate_url_exact("https://www.netsurf-browser.org/");
    else if (id == 1) navigate_url_exact("https://www.netsurf-browser.org/documentation/");
    else if (id == 2) show_bookmarks_sheet(true);
    else if (id == 3) show_about_sheet(true);
}

static void welcome_search_go_cb(lv_event_t * e)
{
    (void) e;
    if (!g_welcome_ta) return;
    const char * txt = lv_textarea_get_text(g_welcome_ta);
    lv_obj_clear_state(g_welcome_ta, LV_STATE_FOCUSED);
    shelf_ime_hide();
    if (txt && txt[0]) {
        navigate_input_string(txt);
    } else {
        shelf_ime_show(g_welcome_ta);
    }
}

static void show_start_page(bool show)
{
    g_show_start = show;
    if (g_start_layer) {
        if (show) {
            lv_obj_clear_flag(g_start_layer, LV_OBJ_FLAG_HIDDEN);
            lv_obj_move_foreground(g_start_layer);
        } else {
            lv_obj_add_flag(g_start_layer, LV_OBJ_FLAG_HIDDEN);
        }
    }
    update_nav_ui();
}

static void bm_open_cb(lv_event_t * e)
{
    int idx = (int)(intptr_t) lv_event_get_user_data(e);
    if (idx >= 0 && idx < g_bookmark_count) {
        navigate_url_exact(g_bookmarks[idx].url);
    }
}

static void bm_del_cb(lv_event_t * e)
{
    lv_event_stop_bubbling(e);
    int idx = (int)(intptr_t) lv_event_get_user_data(e);
    if (idx < 0 || idx >= g_bookmark_count) return;
    for (int i = idx; i + 1 < g_bookmark_count; i++) g_bookmarks[i] = g_bookmarks[i + 1];
    g_bookmark_count--;
    bookmarks_save();
    show_bookmarks_sheet(true);
}

static void bm_add_cb(lv_event_t * e)
{
    (void) e;
    bookmark_add_current();
    show_bookmarks_sheet(true);
}

static void bm_close_cb(lv_event_t * e)
{
    (void) e;
    show_bookmarks_sheet(false);
}

static void show_bookmarks_sheet(bool show)
{
    g_bm_open = show;
    if (!g_bm_layer || !g_bm_list) return;
    if (!show) {
        lv_obj_add_flag(g_bm_layer, LV_OBJ_FLAG_HIDDEN);
        return;
    }
    show_menu_sheet(false);
    show_about_sheet(false);
    lv_obj_clean(g_bm_list);
    int y = 0;
    if (g_bookmark_count == 0) {
        lv_obj_t * emp = lv_label_create(g_bm_list);
        lv_label_set_text(emp, TR("暂无自定义书签\n浏览网页时点上方按钮即可保存"));
        lv_obj_set_style_text_font(emp, g_font_14, 0);
        lv_obj_set_style_text_color(emp, lv_color_hex(M3_MUTED), 0);
        lv_obj_set_style_text_align(emp, LV_TEXT_ALIGN_CENTER, 0);
        lv_obj_set_size(emp, 416, 60);
        lv_obj_set_pos(emp, 0, 36);
    } else {
        for (int i = 0; i < g_bookmark_count; i++) {
            lv_obj_t * row = ui_box(g_bm_list, 0, y, 416, 62);
            lv_obj_set_style_bg_color(row, lv_color_hex(M3_CARD_BG), 0);
            lv_obj_set_style_bg_opa(row, LV_OPA_COVER, 0);
            lv_obj_set_style_radius(row, 6, 0);
            lv_obj_set_style_border_width(row, 1, 0);
            lv_obj_set_style_border_color(row, lv_color_hex(0xD0D7E2), 0);
            lv_obj_add_flag(row, LV_OBJ_FLAG_CLICKABLE);
            lv_obj_add_event_cb(row, bm_open_cb, LV_EVENT_SHORT_CLICKED, (void *)(intptr_t) i);

            lv_obj_t * t = lv_label_create(row);
            lv_label_set_text(t, g_bookmarks[i].title);
            lv_obj_set_style_text_font(t, g_font_14, 0);
            lv_label_set_long_mode(t, LV_LABEL_LONG_MODE_DOTS);
            lv_obj_set_style_text_color(t, lv_color_hex(M3_INK), 0);
            lv_obj_set_pos(t, 12, 10);
            lv_obj_set_size(t, 354, 22);

            lv_obj_t * u = lv_label_create(row);
            lv_label_set_text(u, g_bookmarks[i].url);
            lv_obj_set_style_text_font(u, g_font_12, 0);
            lv_label_set_long_mode(u, LV_LABEL_LONG_MODE_DOTS);
            lv_obj_set_style_text_color(u, lv_color_hex(M3_MUTED), 0);
            lv_obj_set_pos(u, 12, 36);
            lv_obj_set_size(u, 354, 18);

            lv_obj_t * del = ui_box(row, 372, 15, 32, 32);
            lv_obj_set_style_bg_color(del, lv_color_hex(0xFBE9E8), 0);
            lv_obj_set_style_bg_opa(del, LV_OPA_COVER, 0);
            lv_obj_set_style_radius(del, 4, 0);
            lv_obj_set_style_border_width(del, 1, 0);
            lv_obj_set_style_border_color(del, lv_color_hex(0xDFB6B3), 0);
            lv_obj_add_flag(del, LV_OBJ_FLAG_CLICKABLE);
            lv_obj_add_event_cb(del, bm_del_cb, LV_EVENT_SHORT_CLICKED, (void *)(intptr_t) i);
            lv_obj_t * dl = lv_label_create(del);
            lv_label_set_text(dl, LV_SYMBOL_CLOSE);
            lv_obj_set_style_text_font(dl, &lv_font_montserrat_14, 0);
            lv_obj_set_style_text_color(dl, lv_color_hex(0xA6261E), 0);
            lv_obj_center(dl);

            y += 70;
        }
    }
    lv_obj_clear_flag(g_bm_layer, LV_OBJ_FLAG_HIDDEN);
    lv_obj_move_foreground(g_bm_layer);
}

static void refresh_zoom_pills(void)
{
    static const float zs[4] = { 0.8f, 1.0f, 1.25f, 1.5f };
    for (int i = 0; i < 4; i++) {
        if (!g_zoom_pills[i]) continue;
        bool act = fabsf(g_zoom - zs[i]) < 0.05f;
        lv_obj_set_style_bg_color(g_zoom_pills[i],
            lv_color_hex(act ? M3_PRIMARY : M3_TONAL), 0);
        lv_obj_t * lbl = lv_obj_get_child(g_zoom_pills[i], 0);
        if (lbl) lv_obj_set_style_text_color(lbl,
            lv_color_hex(act ? 0xFFFFFF : M3_INK), 0);
    }
}

static void zoom_btn_cb(lv_event_t * e)
{
    static const float zs[4] = { 0.8f, 1.0f, 1.25f, 1.5f };
    int idx = (int)(intptr_t) lv_event_get_user_data(e);
    if (idx < 0 || idx > 3) return;
    g_zoom = zs[idx];
    if (g_gw && g_gw->bw) {
        browser_window_set_scale(g_gw->bw, g_zoom, true);
        g_redraw_dirty = true;
    }
    refresh_zoom_pills();
    update_nav_ui();
}

static void zoom_cycle_cb(lv_event_t * e)
{
    (void) e;
    static const float zs[4] = { 0.8f, 1.0f, 1.25f, 1.5f };
    int cur = 1;
    for (int i = 0; i < 4; i++) {
        if (fabsf(g_zoom - zs[i]) < 0.05f) { cur = i; break; }
    }
    int next = (cur + 1) % 4;
    g_zoom = zs[next];
    if (g_gw && g_gw->bw) {
        browser_window_set_scale(g_gw->bw, g_zoom, true);
        g_redraw_dirty = true;
    }
    refresh_zoom_pills();
    update_nav_ui();
}

static void menu_add_bm_cb(lv_event_t * e)
{
    (void) e;
    bookmark_add_current();
    show_menu_sheet(false);
}

static void menu_about_cb(lv_event_t * e)
{
    (void) e;
    show_menu_sheet(false);
    show_about_sheet(true);
}

static void about_close_cb(lv_event_t * e)
{
    (void) e;
    show_about_sheet(false);
}

static void show_about_sheet(bool show)
{
    g_about_open = show;
    if (!g_about_layer) return;
    if (show) {
        show_menu_sheet(false);
        show_bookmarks_sheet(false);
        lv_obj_clear_flag(g_about_layer, LV_OBJ_FLAG_HIDDEN);
        lv_obj_move_foreground(g_about_layer);
    } else {
        lv_obj_add_flag(g_about_layer, LV_OBJ_FLAG_HIDDEN);
    }
}

static void menu_exit_cb(lv_event_t * e)
{
    (void) e;
    g_quit_req = true;
}

static void menu_bg_cb(lv_event_t * e)
{
    (void) e;
    show_menu_sheet(false);
}

static void show_menu_sheet(bool show)
{
    g_menu_open = show;
    if (!g_menu_layer) return;
    if (show) {
        show_bookmarks_sheet(false);
        show_about_sheet(false);
        refresh_zoom_pills();
        lv_obj_clear_flag(g_menu_layer, LV_OBJ_FLAG_HIDDEN);
        lv_obj_move_foreground(g_menu_layer);
    } else {
        lv_obj_add_flag(g_menu_layer, LV_OBJ_FLAG_HIDDEN);
    }
}

/* ---------------- Toolbar & Bottom Bar Callbacks ---------------- */

static void url_ready_cb(lv_event_t * e)
{
    (void) e;
    const char * txt = g_url_ta ? lv_textarea_get_text(g_url_ta) : "";
    lv_obj_clear_state(g_url_ta, LV_STATE_FOCUSED);
    shelf_ime_hide();
    navigate_input_string(txt);
}

static void reload_btn_cb(lv_event_t * e)
{
    (void) e;
    if (g_url_ta && (lv_obj_has_state(g_url_ta, LV_STATE_FOCUSED) ||
                     shelf_ime_target() == g_url_ta)) {
        const char * txt = lv_textarea_get_text(g_url_ta);
        lv_obj_clear_state(g_url_ta, LV_STATE_FOCUSED);
        shelf_ime_hide();
        if (txt && txt[0]) {
            navigate_input_string(txt);
            return;
        }
    }
    if (g_show_start || !g_gw || !g_gw->bw) return;
    if (g_gw->throbber) {
        browser_window_stop(g_gw->bw);
        progress_finish();
    } else {
        progress_start();
        browser_window_reload(g_gw->bw, true);
    }
    update_nav_ui();
}

static void menu_btn_cb(lv_event_t * e)
{
    (void) e;
    show_menu_sheet(!g_menu_open);
}

static void bot_btn_cb(lv_event_t * e)
{
    int id = (int)(intptr_t) lv_event_get_user_data(e);
    if (id == 0) {
        if (!g_show_start && g_gw && g_gw->bw &&
            browser_window_history_back_available(g_gw->bw)) {
            browser_window_history_back(g_gw->bw, false);
        } else if (!g_show_start) {
            show_start_page(true);
        }
    } else if (id == 1) {
        if (!g_show_start && g_gw && g_gw->bw &&
            browser_window_history_forward_available(g_gw->bw)) {
            browser_window_history_forward(g_gw->bw, false);
        }
    } else if (id == 2) {
        show_bookmarks_sheet(false);
        show_menu_sheet(false);
        show_about_sheet(false);
        show_start_page(!g_show_start || !g_gw || !g_gw->url[0]);
    } else if (id == 3) {
        show_bookmarks_sheet(!g_bm_open);
    } else if (id == 4) {
        g_quit_req = true;
    }
}

/* ---------------- Build Classic Native NetSurf 3.11 UI ---------------- */

static lv_obj_t * make_ns_tb_btn(lv_obj_t * parent, int x, int y, int w, int h,
                                 lv_event_cb_t cb, void * ud)
{
    lv_obj_t * b = ui_box(parent, x, y, w, h);
    lv_obj_set_style_bg_color(b, lv_color_hex(NS_BTN_BG), 0);
    lv_obj_set_style_bg_color(b, lv_color_hex(NS_BTN_PRESS), LV_STATE_PRESSED);
    lv_obj_set_style_bg_opa(b, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(b, 4, 0);
    lv_obj_set_style_border_width(b, 1, 0);
    lv_obj_set_style_border_color(b, lv_color_hex(M3_BORDER), 0);
    lv_obj_add_flag(b, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(b, cb, LV_EVENT_SHORT_CLICKED, ud);
    return b;
}

static void build_browser_ui(void)
{
    g_root = lv_screen_active();
    lv_obj_set_style_bg_color(g_root, lv_color_hex(M3_BG), 0);
    lv_obj_set_style_bg_opa(g_root, LV_OPA_COVER, 0);
    lv_obj_clear_flag(g_root, LV_OBJ_FLAG_SCROLLABLE);

    /* 1. Classic NetSurf Desktop Toolbar (480 x 48)
     * [←][→][↻][⌂]  [  https://... URL Bar  ]  [★][≡] */
    lv_obj_t * top = ui_box(g_root, 0, 0, SHELF_W, TOP_BAR_H);
    lv_obj_set_style_bg_color(top, lv_color_hex(0xEEF1F5), 0);
    lv_obj_set_style_bg_grad_color(top, lv_color_hex(0xDCE1E8), 0);
    lv_obj_set_style_bg_grad_dir(top, LV_GRAD_DIR_VER, 0);
    lv_obj_set_style_bg_opa(top, LV_OPA_COVER, 0);
    lv_obj_set_style_border_side(top, LV_BORDER_SIDE_BOTTOM, 0);
    lv_obj_set_style_border_width(top, 1, 0);
    lv_obj_set_style_border_color(top, lv_color_hex(0x9FA9B8), 0);

    lv_obj_t * b_back = make_ns_tb_btn(top, 6, 7, 32, 32, bot_btn_cb, (void *) 0);
    g_bot_back_ic = make_icon(b_back, "chevron_left", 6, 6, 20, M3_INK);

    lv_obj_t * b_fwd = make_ns_tb_btn(top, 41, 7, 32, 32, bot_btn_cb, (void *) 1);
    g_bot_fwd_ic = make_icon(b_fwd, "chevron_right", 6, 6, 20, M3_INK);

    lv_obj_t * b_rel = make_ns_tb_btn(top, 76, 7, 32, 32, reload_btn_cb, NULL);
    g_reload_lbl = lv_label_create(b_rel);
    lv_label_set_text(g_reload_lbl, LV_SYMBOL_REFRESH);
    lv_obj_set_style_text_font(g_reload_lbl, &lv_font_montserrat_14, 0);
    lv_obj_set_style_text_color(g_reload_lbl, lv_color_hex(M3_PRIMARY), 0);
    lv_obj_center(g_reload_lbl);

    lv_obj_t * b_home = make_ns_tb_btn(top, 111, 7, 32, 32, bot_btn_cb, (void *) 2);
    make_icon(b_home, "home", 6, 6, 20, M3_INK);

    /* Classic inset rectangular URL box */
    lv_obj_t * url_box = ui_box(top, 148, 7, 254, 32);
    lv_obj_set_style_bg_color(url_box, lv_color_hex(0xFFFFFF), 0);
    lv_obj_set_style_bg_opa(url_box, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(url_box, 4, 0);
    lv_obj_set_style_border_width(url_box, 1, 0);
    lv_obj_set_style_border_color(url_box, lv_color_hex(0x8E99A8), 0);

    g_url_icon = make_icon(url_box, "explore", 7, 7, 18, M3_PRIMARY);

    g_url_ta = lv_textarea_create(url_box);
    lv_obj_remove_style_all(g_url_ta);
    lv_obj_set_pos(g_url_ta, 29, 6);
    lv_obj_set_size(g_url_ta, 219, 20);
    lv_textarea_set_one_line(g_url_ta, true);
    lv_textarea_set_placeholder_text(g_url_ta, TR("输入网址或搜索…"));
    lv_obj_set_style_text_font(g_url_ta, g_font_14, 0);
    lv_obj_set_style_text_color(g_url_ta, lv_color_hex(M3_INK), 0);
    lv_obj_set_style_text_color(g_url_ta, lv_color_hex(M3_MUTED), LV_PART_TEXTAREA_PLACEHOLDER);
    lv_obj_add_event_cb(g_url_ta, url_ready_cb, LV_EVENT_READY, NULL);
    shelf_ime_attach(g_url_ta);

    lv_obj_t * b_bm = make_ns_tb_btn(top, 407, 7, 32, 32, bot_btn_cb, (void *) 3);
    lv_obj_t * bml = lv_label_create(b_bm);
    lv_label_set_text(bml, "★");
    lv_obj_set_style_text_font(bml, g_font_18, 0);
    lv_obj_set_style_text_color(bml, lv_color_hex(M3_PRIMARY), 0);
    lv_obj_center(bml);

    lv_obj_t * mbtn = make_ns_tb_btn(top, 442, 7, 32, 32, menu_btn_cb, NULL);
    make_icon(mbtn, "more_vert", 6, 6, 20, M3_INK);

    g_progress_track = ui_box(top, 0, TOP_BAR_H - 3, SHELF_W, 3);
    lv_obj_set_style_bg_color(g_progress_track, lv_color_hex(0xC9D6E6), 0);
    lv_obj_set_style_bg_opa(g_progress_track, LV_OPA_COVER, 0);
    lv_obj_add_flag(g_progress_track, LV_OBJ_FLAG_HIDDEN);

    g_progress_fill = ui_box(g_progress_track, 0, 0, 48, 3);
    lv_obj_set_style_bg_color(g_progress_fill, lv_color_hex(M3_PRIMARY), 0);
    lv_obj_set_style_bg_opa(g_progress_fill, LV_OPA_COVER, 0);

    /* 2. NetSurf RGB565 Viewport (480 x 720) */
    memset(&g_view_dsc, 0, sizeof(g_view_dsc));
    g_view_dsc.header.magic = LV_IMAGE_HEADER_MAGIC;
    g_view_dsc.header.cf = LV_COLOR_FORMAT_RGB565;
    g_view_dsc.header.w = VIEW_W;
    g_view_dsc.header.h = VIEW_H;
    g_view_dsc.header.stride = VIEW_W * 2;
    g_view_dsc.data_size = (uint32_t)(VIEW_W * VIEW_H * 2);
    g_view_dsc.data = (const uint8_t *) ns_shelf_plot_buffer();

    g_view_img = lv_image_create(g_root);
    lv_obj_set_pos(g_view_img, 0, VIEW_Y);
    lv_obj_set_size(g_view_img, VIEW_W, VIEW_H);
    lv_image_set_src(g_view_img, &g_view_dsc);
    lv_obj_add_flag(g_view_img, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(g_view_img, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_event_cb(g_view_img, viewport_event_cb, LV_EVENT_PRESSED, NULL);
    lv_obj_add_event_cb(g_view_img, viewport_event_cb, LV_EVENT_PRESSING, NULL);
    lv_obj_add_event_cb(g_view_img, viewport_event_cb, LV_EVENT_RELEASED, NULL);

    /* 3. Classic NetSurf Native Welcome Page (faithful to resource:welcome.html) */
    g_start_layer = ui_box(g_root, 0, VIEW_Y, VIEW_W, VIEW_H);
    lv_obj_set_style_bg_color(g_start_layer, lv_color_hex(0xFFFFFF), 0);
    lv_obj_set_style_bg_opa(g_start_layer, LV_OPA_COVER, 0);
    lv_obj_add_flag(g_start_layer, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_scroll_dir(g_start_layer, LV_DIR_VER);
    lv_obj_set_scrollbar_mode(g_start_layer, LV_SCROLLBAR_MODE_OFF);

    /* Classic periwinkle blue top banner (#94AEFF) with globe + white-outlined NetSurf logo */
    lv_obj_t * hero = ui_box(g_start_layer, 0, 0, SHELF_W, 84);
    lv_obj_set_style_bg_color(hero, lv_color_hex(0x96B0FF), 0);
    lv_obj_set_style_bg_grad_color(hero, lv_color_hex(0x88A3FA), 0);
    lv_obj_set_style_bg_grad_dir(hero, LV_GRAD_DIR_VER, 0);
    lv_obj_set_style_bg_opa(hero, LV_OPA_COVER, 0);

    lv_obj_t * ns_logo = lv_image_create(hero);
    lv_obj_remove_style_all(ns_logo);
    lv_image_set_src(ns_logo, &k_ns_logo_dsc);
    lv_obj_set_pos(ns_logo, 10, 11);
    lv_obj_set_size(ns_logo, NS_LOGO_W, NS_LOGO_H);
    lv_obj_clear_flag(ns_logo, LV_OBJ_FLAG_CLICKABLE);

    /* Classic light-blue horizontal sub-navigation strip (#C7D6FF) */
    lv_obj_t * subnav = ui_box(g_start_layer, 0, 84, SHELF_W, 34);
    lv_obj_set_style_bg_color(subnav, lv_color_hex(0xC8D7FF), 0);
    lv_obj_set_style_bg_opa(subnav, LV_OPA_COVER, 0);
    lv_obj_set_style_border_side(subnav, LV_BORDER_SIDE_TOP | LV_BORDER_SIDE_BOTTOM, 0);
    lv_obj_set_style_border_width(subnav, 1, 0);
    lv_obj_set_style_border_color(subnav, lv_color_hex(0xE6EEFF), 0);

    static const char * const kSubKeys[4] = { "NetSurf 官网", "使用文档", "书签", "关于" };
    for (int i = 0; i < 4; i++) {
        lv_obj_t * sb = ui_box(subnav, i * 120, 0, 120, 32);
        lv_obj_set_style_bg_color(sb, lv_color_hex(0xB4C7FF), LV_STATE_PRESSED);
        lv_obj_set_style_bg_opa(sb, LV_OPA_COVER, LV_STATE_PRESSED);
        lv_obj_add_flag(sb, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_add_event_cb(sb, welcome_subnav_cb, LV_EVENT_SHORT_CLICKED, (void *)(intptr_t) i);

        lv_obj_t * sl = lv_label_create(sb);
        lv_label_set_text(sl, TR(kSubKeys[i]));
        lv_obj_set_style_text_font(sl, g_font_14, 0);
        lv_obj_set_style_text_color(sl, lv_color_hex(0x0000DD), 0);
        lv_obj_set_style_text_decor(sl, LV_TEXT_DECOR_UNDERLINE, 0);
        lv_obj_center(sl);

        if (i > 0) {
            lv_obj_t * sep = ui_box(subnav, i * 120, 4, 1, 24);
            lv_obj_set_style_bg_color(sep, lv_color_hex(0xFFFFFF), 0);
            lv_obj_set_style_bg_opa(sep, LV_OPA_70, 0);
        }
    }

    /* Classic Welcome Heading + Intro Copy */
    lv_obj_t * w_title = lv_label_create(g_start_layer);
    lv_label_set_text(w_title, TR("欢迎使用 NetSurf"));
    lv_obj_set_style_text_font(w_title, g_font_24, 0);
    lv_obj_set_style_text_color(w_title, lv_color_hex(0x2B2F36), 0);
    lv_obj_set_pos(w_title, 24, 140);

    lv_obj_t * w_intro = lv_label_create(g_start_layer);
    lv_label_set_text(w_intro, TR("NetSurf 是一款小巧、快速的开源网页浏览器。我们始终致力于不断改进它，感谢选择 NetSurf！"));
    lv_obj_set_style_text_font(w_intro, g_font_14, 0);
    lv_obj_set_style_text_color(w_intro, lv_color_hex(0x3D434D), 0);
    lv_obj_set_style_text_line_space(w_intro, 5, 0);
    lv_label_set_long_mode(w_intro, LV_LABEL_LONG_MODE_WRAP);
    lv_obj_set_pos(w_intro, 24, 178);
    lv_obj_set_width(w_intro, 432);

    /* Classic Light-Blue Centered Search Box (#D6E2FF) */
    lv_obj_t * sbox = ui_box(g_start_layer, 20, 248, 440, 68);
    lv_obj_set_style_bg_color(sbox, lv_color_hex(0xD8E3FF), 0);
    lv_obj_set_style_bg_opa(sbox, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(sbox, 1, 0);
    lv_obj_set_style_border_color(sbox, lv_color_hex(0xBCCDF7), 0);

    g_welcome_ta = lv_textarea_create(sbox);
    lv_obj_remove_style_all(g_welcome_ta);
    lv_obj_set_pos(g_welcome_ta, 14, 16);
    lv_obj_set_size(g_welcome_ta, 304, 36);
    lv_textarea_set_one_line(g_welcome_ta, true);
    lv_textarea_set_placeholder_text(g_welcome_ta, TR("输入网址或搜索…"));
    lv_obj_set_style_bg_color(g_welcome_ta, lv_color_hex(0xFFFFFF), 0);
    lv_obj_set_style_bg_opa(g_welcome_ta, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(g_welcome_ta, 1, 0);
    lv_obj_set_style_border_color(g_welcome_ta, lv_color_hex(0x96AEE6), 0);
    lv_obj_set_style_pad_left(g_welcome_ta, 8, 0);
    lv_obj_set_style_pad_right(g_welcome_ta, 8, 0);
    lv_obj_set_style_pad_top(g_welcome_ta, 8, 0);
    lv_obj_set_style_text_font(g_welcome_ta, g_font_14, 0);
    lv_obj_set_style_text_color(g_welcome_ta, lv_color_hex(0x1C222B), 0);
    lv_obj_set_style_text_color(g_welcome_ta, lv_color_hex(0x8892A2), LV_PART_TEXTAREA_PLACEHOLDER);
    lv_obj_add_event_cb(g_welcome_ta, welcome_search_go_cb, LV_EVENT_READY, NULL);
    shelf_ime_attach(g_welcome_ta);

    lv_obj_t * sbtn = ui_box(sbox, 326, 16, 100, 36);
    lv_obj_set_style_bg_color(sbtn, lv_color_hex(0xE8ECF4), 0);
    lv_obj_set_style_bg_grad_color(sbtn, lv_color_hex(0xCFD6E3), 0);
    lv_obj_set_style_bg_grad_dir(sbtn, LV_GRAD_DIR_VER, 0);
    lv_obj_set_style_bg_color(sbtn, lv_color_hex(0xC2CBE0), LV_STATE_PRESSED);
    lv_obj_set_style_bg_opa(sbtn, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(sbtn, 1, 0);
    lv_obj_set_style_border_color(sbtn, lv_color_hex(0x7B879B), 0);
    lv_obj_add_flag(sbtn, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(sbtn, welcome_search_go_cb, LV_EVENT_SHORT_CLICKED, NULL);
    lv_obj_t * sbl_w = lv_label_create(sbtn);
    lv_label_set_text(sbl_w, TR("搜索"));
    lv_obj_set_style_text_font(sbl_w, g_font_14, 0);
    lv_obj_set_style_text_color(sbl_w, lv_color_hex(0x1E242E), 0);
    lv_obj_center(sbl_w);

    /* Classic 2-Column Bulleted Blue Underlined Links (matching desktop NetSurf welcome.html) */
    for (int i = 0; i < WELCOME_LINK_COUNT; i++) {
        int col = (i < 5) ? 0 : 1;
        int row = (i < 5) ? i : (i - 5);
        int lx = 34 + col * 218;
        int ly = 342 + row * 40;

        lv_obj_t * lrow = ui_box(g_start_layer, lx, ly, 206, 36);
        lv_obj_set_style_bg_color(lrow, lv_color_hex(0xEEF3FF), LV_STATE_PRESSED);
        lv_obj_set_style_bg_opa(lrow, LV_OPA_COVER, LV_STATE_PRESSED);
        lv_obj_add_flag(lrow, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_add_event_cb(lrow, welcome_link_cb, LV_EVENT_SHORT_CLICKED, (void *)(intptr_t) i);

        lv_obj_t * sq = ui_box(lrow, 4, 15, 5, 5);
        lv_obj_set_style_bg_color(sq, lv_color_hex(0x2B2F36), 0);
        lv_obj_set_style_bg_opa(sq, LV_OPA_COVER, 0);
        lv_obj_clear_flag(sq, LV_OBJ_FLAG_CLICKABLE);

        lv_obj_t * ll = lv_label_create(lrow);
        lv_label_set_text(ll, TR(g_welcome_links[i].title_key));
        lv_obj_set_style_text_font(ll, g_font_18, 0);
        lv_obj_set_style_text_color(ll, lv_color_hex(0x0000DD), 0);
        lv_obj_set_style_text_decor(ll, LV_TEXT_DECOR_UNDERLINE, 0);
        lv_label_set_long_mode(ll, LV_LABEL_LONG_MODE_DOTS);
        lv_obj_set_pos(ll, 18, 7);
        lv_obj_set_size(ll, 184, 24);
    }

    /* Classic Blue Horizontal Rule + GPL v2 Footer */
    lv_obj_t * hrule = ui_box(g_start_layer, 18, 576, 444, 2);
    lv_obj_set_style_bg_color(hrule, lv_color_hex(0x9BB4FF), 0);
    lv_obj_set_style_bg_opa(hrule, LV_OPA_COVER, 0);

    lv_obj_t * foot = lv_label_create(g_start_layer);
    lv_label_set_text(foot, TR("NetSurf 基于 GNU 通用公共许可证第 2 版开源"));
    lv_obj_set_style_text_font(foot, g_font_12, 0);
    lv_obj_set_style_text_color(foot, lv_color_hex(0x606875), 0);
    lv_obj_set_style_text_align(foot, LV_TEXT_ALIGN_RIGHT, 0);
    lv_label_set_long_mode(foot, LV_LABEL_LONG_MODE_WRAP);
    lv_obj_set_pos(foot, 24, 588);
    lv_obj_set_width(foot, 432);

    /* 4. Classic NetSurf Bottom Status Bar (480 x 32) */
    lv_obj_t * bot = ui_box(g_root, 0, SHELF_H - BOT_BAR_H, SHELF_W, BOT_BAR_H);
    lv_obj_set_style_bg_color(bot, lv_color_hex(0xE2E6EC), 0);
    lv_obj_set_style_bg_opa(bot, LV_OPA_COVER, 0);
    lv_obj_set_style_border_side(bot, LV_BORDER_SIDE_TOP, 0);
    lv_obj_set_style_border_width(bot, 1, 0);
    lv_obj_set_style_border_color(bot, lv_color_hex(0xA4AEBC), 0);

    g_status_bar_lbl = lv_label_create(bot);
    lv_label_set_text(g_status_bar_lbl, TR("就绪"));
    lv_obj_set_style_text_font(g_status_bar_lbl, g_font_12, 0);
    lv_label_set_long_mode(g_status_bar_lbl, LV_LABEL_LONG_MODE_DOTS);
    lv_obj_set_style_text_color(g_status_bar_lbl, lv_color_hex(0x313946), 0);
    lv_obj_set_pos(g_status_bar_lbl, 10, 8);
    lv_obj_set_size(g_status_bar_lbl, 326, 18);

    lv_obj_t * zbtn = make_ns_tb_btn(bot, 342, 4, 58, 24, zoom_cycle_cb, NULL);
    g_zoom_status_lbl = lv_label_create(zbtn);
    lv_label_set_text(g_zoom_status_lbl, "100%");
    lv_obj_set_style_text_font(g_zoom_status_lbl, g_font_12, 0);
    lv_obj_set_style_text_color(g_zoom_status_lbl, lv_color_hex(M3_PRIMARY), 0);
    lv_obj_center(g_zoom_status_lbl);

    lv_obj_t * qbtn = make_ns_tb_btn(bot, 406, 4, 66, 24, bot_btn_cb, (void *) 4);
    lv_obj_set_style_border_color(qbtn, lv_color_hex(0xCFA4A1), 0);
    lv_obj_set_style_bg_color(qbtn, lv_color_hex(0xFCF3F2), 0);
    lv_obj_t * ql = lv_label_create(qbtn);
    lv_label_set_text(ql, TR("退出"));
    lv_obj_set_style_text_font(ql, g_font_12, 0);
    lv_obj_set_style_text_color(ql, lv_color_hex(0xA6261E), 0);
    lv_obj_center(ql);

    /* 5. Classic Hotlist / Bookmarks Overlay */
    g_bm_layer = ui_box(g_root, 0, VIEW_Y, VIEW_W, VIEW_H);
    lv_obj_set_style_bg_color(g_bm_layer, lv_color_hex(0xF8F9FB), 0);
    lv_obj_set_style_bg_opa(g_bm_layer, LV_OPA_COVER, 0);
    lv_obj_add_flag(g_bm_layer, LV_OBJ_FLAG_HIDDEN);

    lv_obj_t * bmt = lv_label_create(g_bm_layer);
    lv_label_set_text(bmt, TR("书签"));
    lv_obj_set_style_text_font(bmt, g_font_24, 0);
    lv_obj_set_style_text_color(bmt, lv_color_hex(M3_INK), 0);
    lv_obj_set_pos(bmt, 22, 16);

    lv_obj_t * badd = ui_box(g_bm_layer, 226, 14, 144, 34);
    lv_obj_set_style_bg_color(badd, lv_color_hex(M3_PRIMARY), 0);
    lv_obj_set_style_bg_opa(badd, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(badd, 5, 0);
    lv_obj_add_flag(badd, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(badd, bm_add_cb, LV_EVENT_SHORT_CLICKED, NULL);
    lv_obj_t * bal = lv_label_create(badd);
    lv_label_set_text(bal, TR("收藏当前页"));
    lv_obj_set_style_text_font(bal, g_font_14, 0);
    lv_obj_set_style_text_color(bal, lv_color_white(), 0);
    lv_obj_center(bal);

    lv_obj_t * bcls = make_ns_tb_btn(g_bm_layer, 380, 14, 74, 34, bm_close_cb, NULL);
    lv_obj_t * bcl = lv_label_create(bcls);
    lv_label_set_text(bcl, TR("关闭"));
    lv_obj_set_style_text_font(bcl, g_font_14, 0);
    lv_obj_set_style_text_color(bcl, lv_color_hex(M3_INK), 0);
    lv_obj_center(bcl);

    g_bm_list = ui_box(g_bm_layer, 32, 62, 416, VIEW_H - 76);
    lv_obj_add_flag(g_bm_list, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_scroll_dir(g_bm_list, LV_DIR_VER);
    lv_obj_set_scrollbar_mode(g_bm_list, LV_SCROLLBAR_MODE_OFF);

    /* 6. Classic NetSurf Desktop Menu Popover (Zoom, Bookmark, About NetSurf, Exit) */
    g_menu_layer = ui_box(g_root, 0, VIEW_Y, VIEW_W, VIEW_H);
    lv_obj_set_style_bg_color(g_menu_layer, lv_color_black(), 0);
    lv_obj_set_style_bg_opa(g_menu_layer, 55, 0);
    lv_obj_add_flag(g_menu_layer, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_HIDDEN);
    lv_obj_add_event_cb(g_menu_layer, menu_bg_cb, LV_EVENT_SHORT_CLICKED, NULL);

    lv_obj_t * card = ui_box(g_menu_layer, 146, 6, 324, 280);
    lv_obj_set_style_bg_color(card, lv_color_hex(0xF4F6F9), 0);
    lv_obj_set_style_bg_opa(card, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(card, 6, 0);
    lv_obj_set_style_border_width(card, 1, 0);
    lv_obj_set_style_border_color(card, lv_color_hex(0x98A3B3), 0);
    lv_obj_add_flag(card, LV_OBJ_FLAG_CLICKABLE);

    lv_obj_t * zt = lv_label_create(card);
    lv_label_set_text(zt, TR("页面缩放"));
    lv_obj_set_style_text_font(zt, g_font_12, 0);
    lv_obj_set_style_text_color(zt, lv_color_hex(M3_MUTED), 0);
    lv_obj_set_pos(zt, 16, 14);

    static const char * const z_names[4] = { "80%", "100%", "125%", "150%" };
    for (int i = 0; i < 4; i++) {
        lv_obj_t * zp = ui_box(card, 16 + i * 74, 38, 68, 34);
        lv_obj_set_style_bg_color(zp, lv_color_hex(M3_TONAL), 0);
        lv_obj_set_style_bg_opa(zp, LV_OPA_COVER, 0);
        lv_obj_set_style_radius(zp, 4, 0);
        lv_obj_set_style_border_width(zp, 1, 0);
        lv_obj_set_style_border_color(zp, lv_color_hex(M3_BORDER), 0);
        lv_obj_add_flag(zp, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_add_event_cb(zp, zoom_btn_cb, LV_EVENT_SHORT_CLICKED, (void *)(intptr_t) i);
        lv_obj_t * zl = lv_label_create(zp);
        lv_label_set_text(zl, z_names[i]);
        lv_obj_set_style_text_font(zl, g_font_14, 0);
        lv_obj_set_style_text_color(zl, lv_color_hex(M3_INK), 0);
        lv_obj_center(zl);
        g_zoom_pills[i] = zp;
    }

    lv_obj_t * mbm = ui_box(card, 16, 90, 292, 48);
    lv_obj_set_style_bg_color(mbm, lv_color_hex(0xFFFFFF), 0);
    lv_obj_set_style_bg_opa(mbm, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(mbm, 5, 0);
    lv_obj_set_style_border_width(mbm, 1, 0);
    lv_obj_set_style_border_color(mbm, lv_color_hex(0xCFD6E0), 0);
    lv_obj_add_flag(mbm, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(mbm, menu_add_bm_cb, LV_EVENT_SHORT_CLICKED, NULL);
    lv_obj_t * mbml = lv_label_create(mbm);
    lv_label_set_text(mbml, TR("加入书签"));
    lv_obj_set_style_text_font(mbml, g_font_14, 0);
    lv_obj_set_style_text_color(mbml, lv_color_hex(M3_INK), 0);
    lv_obj_set_pos(mbml, 16, 15);

    lv_obj_t * mabt = ui_box(card, 16, 148, 292, 48);
    lv_obj_set_style_bg_color(mabt, lv_color_hex(0xFFFFFF), 0);
    lv_obj_set_style_bg_opa(mabt, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(mabt, 5, 0);
    lv_obj_set_style_border_width(mabt, 1, 0);
    lv_obj_set_style_border_color(mabt, lv_color_hex(0xCFD6E0), 0);
    lv_obj_add_flag(mabt, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(mabt, menu_about_cb, LV_EVENT_SHORT_CLICKED, NULL);
    lv_obj_t * mabtl = lv_label_create(mabt);
    lv_label_set_text(mabtl, TR("关于 NetSurf"));
    lv_obj_set_style_text_font(mabtl, g_font_14, 0);
    lv_obj_set_style_text_color(mabtl, lv_color_hex(M3_INK), 0);
    lv_obj_set_pos(mabtl, 16, 15);

    lv_obj_t * mexit = ui_box(card, 16, 208, 292, 48);
    lv_obj_set_style_bg_color(mexit, lv_color_hex(0xFCF1F0), 0);
    lv_obj_set_style_bg_opa(mexit, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(mexit, 5, 0);
    lv_obj_set_style_border_width(mexit, 1, 0);
    lv_obj_set_style_border_color(mexit, lv_color_hex(0xDFAFA9), 0);
    lv_obj_add_flag(mexit, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(mexit, menu_exit_cb, LV_EVENT_SHORT_CLICKED, NULL);
    make_icon(mexit, "close", 14, 14, 20, 0xA6261E);
    lv_obj_t * mexl = lv_label_create(mexit);
    lv_label_set_text(mexl, TR("退出 NetSurf"));
    lv_obj_set_style_text_font(mexl, g_font_14, 0);
    lv_obj_set_style_text_color(mexl, lv_color_hex(0xA6261E), 0);
    lv_obj_set_pos(mexl, 42, 15);

    /* 6b. Classic About NetSurf Dialog (Technical stack moved here cleanly, no A·B dots!) */
    g_about_layer = ui_box(g_root, 0, VIEW_Y, VIEW_W, VIEW_H);
    lv_obj_set_style_bg_color(g_about_layer, lv_color_black(), 0);
    lv_obj_set_style_bg_opa(g_about_layer, 80, 0);
    lv_obj_add_flag(g_about_layer, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_HIDDEN);
    lv_obj_add_event_cb(g_about_layer, about_close_cb, LV_EVENT_SHORT_CLICKED, NULL);

    lv_obj_t * abox = ui_box(g_about_layer, 28, 72, 424, 496);
    lv_obj_set_style_bg_color(abox, lv_color_hex(0xFFFFFF), 0);
    lv_obj_set_style_bg_opa(abox, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(abox, 8, 0);
    lv_obj_set_style_border_width(abox, 1, 0);
    lv_obj_set_style_border_color(abox, lv_color_hex(0x8E9BB0), 0);
    lv_obj_set_style_clip_corner(abox, true, 0);
    lv_obj_add_flag(abox, LV_OBJ_FLAG_CLICKABLE);

    lv_obj_t * ab_hdr = ui_box(abox, 0, 0, 424, 84);
    lv_obj_set_style_bg_color(ab_hdr, lv_color_hex(0x96B0FF), 0);
    lv_obj_set_style_bg_grad_color(ab_hdr, lv_color_hex(0x88A3FA), 0);
    lv_obj_set_style_bg_grad_dir(ab_hdr, LV_GRAD_DIR_VER, 0);
    lv_obj_set_style_bg_opa(ab_hdr, LV_OPA_COVER, 0);
    lv_obj_t * ab_logo = lv_image_create(ab_hdr);
    lv_obj_remove_style_all(ab_logo);
    lv_image_set_src(ab_logo, &k_ns_logo_dsc);
    lv_obj_set_pos(ab_logo, 16, 11);
    lv_obj_set_size(ab_logo, NS_LOGO_W, NS_LOGO_H);

    lv_obj_t * ab_ver = lv_label_create(ab_hdr);
    lv_label_set_text(ab_ver, "3.11");
    lv_obj_set_style_text_font(ab_ver, g_font_18, 0);
    lv_obj_set_style_text_color(ab_ver, lv_color_white(), 0);
    lv_obj_set_pos(ab_ver, 366, 32);

    static const char * const kAbKeys[6] = {
        "浏览器引擎", "HTML / CSS", "网络与加密", "字体渲染", "运行方式", "开源许可"
    };
    static const char * const kAbVals[6] = {
        "原生 C 浏览器引擎", "Hubbub HTML5 / LibCSS", "libcurl / mbedTLS",
        "FreeType 2", "独立原生进程", "GNU GPL v2"
    };
    for (int i = 0; i < 6; i++) {
        int ry = 98 + i * 54;
        lv_obj_t * kl = lv_label_create(abox);
        lv_label_set_text(kl, TR(kAbKeys[i]));
        lv_obj_set_style_text_font(kl, g_font_14, 0);
        lv_obj_set_style_text_color(kl, lv_color_hex(M3_MUTED), 0);
        lv_obj_set_pos(kl, 20, ry + 14);

        lv_obj_t * vl = lv_label_create(abox);
        lv_label_set_text(vl, TR(kAbVals[i]));
        lv_obj_set_style_text_font(vl, g_font_14, 0);
        lv_obj_set_style_text_color(vl, lv_color_hex(M3_INK), 0);
        lv_obj_set_style_text_align(vl, LV_TEXT_ALIGN_RIGHT, 0);
        lv_label_set_long_mode(vl, LV_LABEL_LONG_MODE_DOTS);
        lv_obj_set_pos(vl, 154, ry + 14);
        lv_obj_set_size(vl, 250, 22);

        if (i < 5) {
            lv_obj_t * dv = ui_box(abox, 20, ry + 52, 384, 1);
            lv_obj_set_style_bg_color(dv, lv_color_hex(0xE4E8F0), 0);
            lv_obj_set_style_bg_opa(dv, LV_OPA_COVER, 0);
        }
    }

    lv_obj_t * ab_ok = make_ns_tb_btn(abox, 152, 438, 120, 38, about_close_cb, NULL);
    lv_obj_t * ab_okl = lv_label_create(ab_ok);
    lv_label_set_text(ab_okl, TR("关闭"));
    lv_obj_set_style_text_font(ab_okl, g_font_14, 0);
    lv_obj_set_style_text_color(ab_okl, lv_color_hex(M3_INK), 0);
    lv_obj_center(ab_okl);

    /* 7. Webpage Input Floating Bar */
    g_page_input_bar = ui_box(lv_layer_top(), 0, SHELF_H - 396 - 56, SHELF_W, 56);
    lv_obj_set_style_bg_color(g_page_input_bar, lv_color_hex(M3_BAR_BG), 0);
    lv_obj_set_style_bg_opa(g_page_input_bar, LV_OPA_COVER, 0);
    lv_obj_set_style_border_side(g_page_input_bar, LV_BORDER_SIDE_TOP, 0);
    lv_obj_set_style_border_width(g_page_input_bar, 1, 0);
    lv_obj_set_style_border_color(g_page_input_bar, lv_color_hex(0x98A3B3), 0);
    lv_obj_add_flag(g_page_input_bar, LV_OBJ_FLAG_HIDDEN);

    g_page_input_ta = lv_textarea_create(g_page_input_bar);
    lv_obj_set_pos(g_page_input_ta, 10, 9);
    lv_obj_set_size(g_page_input_ta, 310, 38);
    lv_textarea_set_one_line(g_page_input_ta, true);
    lv_textarea_set_placeholder_text(g_page_input_ta, TR("输入网页内容…"));
    lv_obj_set_style_text_font(g_page_input_ta, g_font_14, 0);
    lv_obj_set_style_radius(g_page_input_ta, 4, 0);
    lv_obj_add_event_cb(g_page_input_ta, page_input_ready_cb, LV_EVENT_READY, NULL);
    shelf_ime_attach(g_page_input_ta);

    lv_obj_t * fill_btn = make_ns_tb_btn(g_page_input_bar, 328, 10, 66, 36, page_input_fill_cb, NULL);
    lv_obj_t * fbl = lv_label_create(fill_btn);
    lv_label_set_text(fbl, TR("填入"));
    lv_obj_set_style_text_font(fbl, g_font_14, 0);
    lv_obj_set_style_text_color(fbl, lv_color_hex(M3_INK), 0);
    lv_obj_center(fbl);

    lv_obj_t * sub_btn = ui_box(g_page_input_bar, 402, 10, 68, 36);
    lv_obj_set_style_bg_color(sub_btn, lv_color_hex(M3_PRIMARY), 0);
    lv_obj_set_style_bg_opa(sub_btn, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(sub_btn, 4, 0);
    lv_obj_add_flag(sub_btn, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(sub_btn, page_input_fill_cb, LV_EVENT_SHORT_CLICKED, (void *) 1);
    lv_obj_t * sbl = lv_label_create(sub_btn);
    lv_label_set_text(sbl, TR("提交"));
    lv_obj_set_style_text_font(sbl, g_font_14, 0);
    lv_obj_set_style_text_color(sbl, lv_color_white(), 0);
    lv_obj_center(sbl);

    /* 8. Toast bar */
    g_status_toast = ui_box(lv_layer_top(), 90, TOP_BAR_H + 12, 300, 36);
    lv_obj_set_style_bg_color(g_status_toast, lv_color_hex(0x1E2633), 0);
    lv_obj_set_style_bg_opa(g_status_toast, 232, 0);
    lv_obj_set_style_radius(g_status_toast, 6, 0);
    lv_obj_add_flag(g_status_toast, LV_OBJ_FLAG_HIDDEN);
    g_status_toast_lbl = lv_label_create(g_status_toast);
    lv_obj_set_style_text_font(g_status_toast_lbl, g_font_14, 0);
    lv_obj_set_style_text_color(g_status_toast_lbl, lv_color_white(), 0);
    lv_obj_center(g_status_toast_lbl);

    update_nav_ui();
}

/* ---------------- Periodic Timer (Pump NetSurf + Inertia + Redraw) ---------------- */

static void browser_tick_cb(lv_timer_t * t)
{
    (void) t;
    pump_netsurf();
    progress_tick();

    if (!g_touch_down && !g_show_start && g_gw &&
        (fabsf(g_vel_x) > 0.6f || fabsf(g_vel_y) > 0.6f)) {
        g_gw->scroll_x += (int) lroundf(g_vel_x);
        g_gw->scroll_y += (int) lroundf(g_vel_y);
        clamp_scroll(g_gw);
        g_vel_x *= 0.88f;
        g_vel_y *= 0.88f;
        g_redraw_dirty = true;
    }

    if (g_redraw_dirty && !g_show_start) {
        uint32_t now = lv_tick_get();
        if (now - g_last_redraw_ms >= 28) {
            redraw_viewport_now();
        }
    }
}

/* ---------------- NetSurf Core Init ---------------- */

static nserror set_ns_defaults(struct nsoption_s * defaults)
{
    char data_dir[512], cache_dir[560], cookie_f[560], ca_f[560];
    shelf_path(data_dir, sizeof(data_dir), "/data/netsurf");
    mkdir(data_dir, 0755);
    snprintf(cache_dir, sizeof(cache_dir), "%s/cache", data_dir);
    mkdir(cache_dir, 0755);
    snprintf(cookie_f, sizeof(cookie_f), "%s/cookies", data_dir);

    shelf_path(ca_f, sizeof(ca_f), "/assets/cacert.pem");
    if (access(ca_f, R_OK) != 0)
        snprintf(ca_f, sizeof(ca_f), "/etc/ssl/certs/ca-certificates.crt");

    nsoption_setnull_charp(ca_bundle, strdup(ca_f));
    nsoption_setnull_charp(disc_cache_path, strdup(cache_dir));
    nsoption_setnull_charp(cookie_file, strdup(cookie_f));
    nsoption_setnull_charp(accept_language, strdup("zh-CN,zh;q=0.9,en;q=0.8"));

    nsoption_set_int(memory_cache_size, 3 * 1024 * 1024);
    nsoption_set_uint(disc_cache_size, 12u * 1024u * 1024u);
    nsoption_set_int(font_size, 150);
    nsoption_set_int(font_min_size, 115);
    nsoption_set_int(max_fetchers, 8);
    nsoption_set_int(max_fetchers_per_host, 3);
    nsoption_set_bool(enable_javascript, false);
    nsoption_set_bool(block_advertisements, true);
    nsoption_set_bool(animate_images, false);
    nsoption_set_bool(target_blank, false);
    nsoption_set_bool(suppress_curl_debug, true);
    return NSERROR_OK;
}

static bool init_netsurf_core(int argc, char ** argv)
{
    static struct netsurf_table tbl;
    memset(&tbl, 0, sizeof(tbl));
    tbl.misc = &g_misc_table;
    tbl.window = &g_window_table;
    tbl.fetch = &g_fetch_table;
    tbl.bitmap = &ns_shelf_bitmap_table;
    tbl.layout = &ns_shelf_layout_table;
    tbl.llcache = filesystem_llcache_table;
    if (netsurf_register(&tbl) != NSERROR_OK) {
        fprintf(stderr, "netsurf_register failed\n");
        return false;
    }

    bitmap_fmt_t fmt = {
        .layout = BITMAP_LAYOUT_R8G8B8A8,
        .pma = false,
    };
    bitmap_set_format(&fmt);

    nslog_init(NULL, &argc, argv);
    if (nsoption_init(set_ns_defaults, &nsoptions, &nsoptions_default) != NSERROR_OK) {
        fprintf(stderr, "nsoption_init failed\n");
        return false;
    }

    char msg_path[560];
    shelf_path(msg_path, sizeof(msg_path), "/assets/netsurf/zh_CN/Messages");
    if (access(msg_path, R_OK) != 0)
        shelf_path(msg_path, sizeof(msg_path), "/assets/netsurf/en/Messages");
    if (access(msg_path, R_OK) != 0)
        snprintf(msg_path, sizeof(msg_path), "/opt/r1-deps/host/share/netsurf/zh_CN/Messages");
    if (access(msg_path, R_OK) == 0)
        messages_add_from_file(msg_path);

    char cache_dir[560];
    shelf_path(cache_dir, sizeof(cache_dir), "/data/netsurf/cache");
    if (netsurf_init(cache_dir) != NSERROR_OK) {
        fprintf(stderr, "netsurf_init failed\n");
        return false;
    }
    urldb_load_cookies(nsoption_charp(cookie_file));

    struct browser_window * bw = NULL;
    if (browser_window_create(BW_CREATE_HISTORY, NULL, NULL, NULL, &bw) != NSERROR_OK || !bw) {
        fprintf(stderr, "browser_window_create failed\n");
        return false;
    }
    return true;
}

/* ---------------- Host Preview Framebuffer & Save ---------------- */

#ifdef HOST_PREVIEW
static uint16_t g_host_fb[SHELF_W * SHELF_H];

static void host_flush_cb(lv_display_t * disp, const lv_area_t * area, uint8_t * px_map)
{
    uint16_t * src = (uint16_t *) px_map;
    for (int y = area->y1; y <= area->y2; y++) {
        int w = area->x2 - area->x1 + 1;
        memcpy(&g_host_fb[y * SHELF_W + area->x1], src, (size_t) w * 2);
        src += w;
    }
    lv_display_flush_ready(disp);
}

static void host_save_raw(const char * dir, const char * name)
{
    char path[512];
    snprintf(path, sizeof(path), "%s/%s", dir, name);
    FILE * f = fopen(path, "wb");
    if (!f) return;
    fwrite(g_host_fb, 2, SHELF_W * SHELF_H, f);
    fclose(f);
    fprintf(stderr, "wrote %s\n", path);
}

static void host_advance(int ms)
{
    for (int t = 0; t < ms; t += 16) {
        pump_netsurf();
        if (g_redraw_dirty && !g_show_start) redraw_viewport_now();
        lv_timer_handler();
        usleep(2000);
    }
}
#else
static void find_touch(char * out, size_t size)
{
    out[0] = '\0';
    for (int i = 0; i < 8; i++) {
        char name_path[96];
        snprintf(name_path, sizeof(name_path), "/sys/class/input/event%d/device/name", i);
        FILE * f = fopen(name_path, "r");
        if (!f) continue;
        char name[64] = "";
        if (fgets(name, sizeof(name), f)) {
            if (strstr(name, "hyn") || strstr(name, "goodix")) {
                snprintf(out, size, "/dev/input/event%d", i);
                fclose(f);
                return;
            }
        }
        fclose(f);
    }
    for (int i = 0; i < 2; i++) {
        char path[32];
        snprintf(path, sizeof(path), "/dev/input/event%d", i);
        if (access(path, R_OK) == 0) {
            snprintf(out, size, "%s", path);
            return;
        }
    }
}
#endif

#ifdef HOST_PREVIEW
#include <execinfo.h>
static void host_segv_handler(int sig)
{
    void * bt[32];
    int n = backtrace(bt, 32);
    fprintf(stderr, "\n=== CRASH sig=%d ===\n", sig);
    backtrace_symbols_fd(bt, n, STDERR_FILENO);
    _exit(128 + sig);
}
#endif

int main(int argc, char ** argv)
{
    signal(SIGPIPE, SIG_IGN);
#ifdef HOST_PREVIEW
    signal(SIGSEGV, host_segv_handler);
    signal(SIGABRT, host_segv_handler);
#endif

    const char * preview_dir = NULL;
    (void) preview_dir;
    const char * initial_url = NULL;
    for (int i = 1; i < argc; i++) {
        if (strcmp(argv[i], "--preview") == 0 && i + 1 < argc) {
            preview_dir = argv[++i];
        } else if (argv[i][0] != '-') {
            initial_url = argv[i];
        }
    }

    char font_dir[512];
    shelf_path(font_dir, sizeof(font_dir), "/assets/fonts");
    if (!ns_shelf_plot_init(font_dir)) {
        fprintf(stderr, "shelf-netsurf: font init failed\n");
    }

    lv_init();
    lv_tick_set_cb(lv_tick_cb);

    lv_display_t * disp = NULL;
#ifdef HOST_PREVIEW
    disp = lv_display_create(SHELF_W, SHELF_H);
    static uint16_t draw_buf[SHELF_W * 80];
    lv_display_set_buffers(disp, draw_buf, NULL, sizeof(draw_buf), LV_DISPLAY_RENDER_MODE_PARTIAL);
    lv_display_set_flush_cb(disp, host_flush_cb);
#else
    disp = lv_linux_fbdev_create();
    if (!disp || lv_linux_fbdev_set_file(disp, "/dev/fb0") != LV_RESULT_OK) {
        fprintf(stderr, "shelf-netsurf: cannot open /dev/fb0\n");
        return 1;
    }
    char rot[512];
    shelf_path(rot, sizeof(rot), "/rotate180");
    if (access(rot, F_OK) == 0) lv_display_set_rotation(disp, LV_DISPLAY_ROTATION_180);

    char touch[64];
    find_touch(touch, sizeof(touch));
    if (touch[0]) {
        lv_indev_t * indev = lv_evdev_create(LV_INDEV_TYPE_POINTER, touch);
        if (indev) lv_indev_set_display(indev, disp);
    }
#endif

    g_font_12 = load_lv_font(12);
    g_font_14 = load_lv_font(14);
    g_font_18 = load_lv_font(18);
    g_font_24 = load_lv_font(24);
    g_font_30 = g_font_24;
    g_font_40 = g_font_24;
    g_font_48 = g_font_24;
    g_font_72 = g_font_24;

    shelf_ui_config_load();
    shelf_i18n_init();

    bookmarks_load();
    shelf_ime_init();
    build_browser_ui();

    if (!init_netsurf_core(argc, argv)) {
        ns_shelf_plot_shutdown();
        return 1;
    }

    if (initial_url && initial_url[0]) {
        navigate_input_string(initial_url);
    }

    lv_timer_create(browser_tick_cb, 16, NULL);

#ifdef HOST_PREVIEW
    if (preview_dir) {
        host_advance(200);
        host_save_raw(preview_dir, "ns_start.raw");

        /* Write a rich local HTML5/CSS/Chinese/Flexbox/table/form test page */
        const char * test_html = "/tmp/ns_test_page.html";
        FILE * f = fopen(test_html, "w");
        if (f) {
            fprintf(f,
                "<!DOCTYPE html><html><head><meta charset='utf-8'>"
                "<title>维基百科 · HiBy R1 测试</title>"
                "<style>"
                "body{font-family:sans-serif;margin:0;padding:16px;background:#ffffff;color:#1c1b1f;line-height:1.6;}"
                ".hdr{background:#6750a4;color:#fff;padding:16px;margin:-16px -16px 16px -16px;}"
                ".hdr h1{margin:0 0 4px 0;font-size:22px;}"
                ".hdr p{margin:0;font-size:13px;color:#eaddff;}"
                ".card{background:#f7f4fb;border:1px solid #e4ddf0;padding:12px 14px;margin:12px 0;}"
                ".tag{display:inline-block;background:#e8def8;color:#4f378b;padding:2px 8px;font-size:12px;margin-right:6px;}"
                "table{width:100%%;border-collapse:collapse;margin:12px 0;font-size:14px;}"
                "th,td{border:1px solid #d7cfe6;padding:8px;text-align:left;}"
                "th{background:#f1ecf9;}"
                "a{color:#6750a4;text-decoration:underline;}"
                "input[type=text]{width:70%%;padding:6px;border:1px solid #79747e;font-size:14px;}"
                "input[type=submit]{padding:6px 14px;background:#6750a4;color:#fff;border:none;font-size:14px;}"
                "</style></head><body>"
                "<div class='hdr'><h1>NetSurf 3.11 中文渲染引擎</h1>"
                "<p>HiBy R1 · 480×800 RGB565 · mbedTLS HTTPS + FreeType</p></div>"
                "<div><span class='tag'>HTML5</span><span class='tag'>CSS 3</span><span class='tag'>HTTPS</span><span class='tag'>纯端侧极速</span></div>"
                "<div class='card'><b>架构特性：</b>运行于独立子进程，退出即由 Linux 内核 100%% 回收内存，浏览网页时后台无损音乐播放不中断。</div>"
                "<p>支持维基百科移动版、百度极速版、DuckDuckGo Lite、Google Basic、论坛与技术文档。<a href='about:welcome'>点击查看 NetSurf 内置欢迎页</a>。</p>"
                "<form><input type='text' value='周杰伦 无损 FLAC'> <input type='submit' value='搜索'></form>"
                "<table><tr><th>模块</th><th>技术栈</th><th>状态</th></tr>"
                "<tr><td>安全传输</td><td>libcurl + mbedTLS 3.6</td><td>已启用</td></tr>"
                "<tr><td>排版渲染</td><td>Hubbub + LibCSS + FreeType</td><td>已启用</td></tr>"
                "<tr><td>输入法</td><td>Shelf M3 中英文软键盘</td><td>已集成</td></tr></table>"
                "</body></html>");
            fclose(f);
            navigate_url_exact("file:///tmp/ns_test_page.html");
            host_advance(600);
            redraw_viewport_now();
            lv_timer_handler();
            host_save_raw(preview_dir, "ns_page.raw");

            show_menu_sheet(true);
            host_advance(150);
            host_save_raw(preview_dir, "ns_menu.raw");

            /* Test IME Enter ('✓') keyword search -> Bing CN pure HTML results */
            show_menu_sheet(false);
            shelf_ime_show(g_url_ta);
            lv_textarea_set_text(g_url_ta, "HiBy R1");
            shelf_ime_preview_press_key("✓");
            g_prog_pct = 55.0f;
            g_prog_target = 68.0f;
            progress_apply_width();
            lv_timer_handler();
            host_save_raw(preview_dir, "ns_progress.raw");

            int64_t t0 = now_ms();
            while (now_ms() - t0 < 5000) {
                pump_netsurf();
                progress_tick();
                if (g_redraw_dirty && !g_show_start) redraw_viewport_now();
                lv_timer_handler();
                usleep(16000);
                if (now_ms() - t0 > 600 && g_gw && !g_gw->throbber) break;
            }
            redraw_viewport_now();
            lv_timer_handler();
            fprintf(stderr, "Bing search test: url=%s title=%s throbber=%d\n",
                    g_gw ? g_gw->url : "", g_gw ? g_gw->title : "",
                    g_gw ? (int) g_gw->throbber : -1);
            host_save_raw(preview_dir, "ns_https.raw");
        }
        g_quit_req = true;
    }
#endif

    while (!g_quit_req) {
        lv_timer_handler();
        usleep(3000);
    }

    if (g_gw && g_gw->bw) browser_window_destroy(g_gw->bw);
    urldb_save_cookies(nsoption_charp(cookie_file));
    netsurf_exit();
    nsoption_finalise(nsoptions, nsoptions_default);
    nslog_finalise();
    ns_shelf_plot_shutdown();
    return 0;
}
