#include "shelf_gallery.h"
#include "shelf_image.h"
#include "shelf_wallpaper.h"
#include "shelf_lockscreen.h"
#include "shelf.h"
#include "shelf_icon.h"
#include "shelf_i18n.h"

#include "misc/cache/instance/lv_image_cache.h"

#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <unistd.h>

#define VIEW_MAX_IMAGES 240
#define VIEW_PATH_MAX 768
#define VIEW_CACHE_SLOTS 4
#define VIEW_PREFETCH_WANT 5

typedef struct {
    int index;
    uint16_t * pixels;
    int w;
    int h;
    bool valid;
    bool failed;
} view_cache_slot_t;

static pthread_mutex_t g_prefetch_mu = PTHREAD_MUTEX_INITIALIZER;
static pthread_mutex_t g_decode_mu = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t g_prefetch_cv = PTHREAD_COND_INITIALIZER;
static pthread_t g_prefetch_thread;
static bool g_prefetch_started;
static bool g_prefetch_stop;
static int g_prefetch_inflight_idx = -1;
static int g_prefetch_want[VIEW_PREFETCH_WANT] = { -1, -1, -1, -1, -1 };
static char g_prefetch_paths[VIEW_PREFETCH_WANT][VIEW_PATH_MAX];
static uint32_t g_prefetch_gen;
static view_cache_slot_t g_prefetch_slots[VIEW_CACHE_SLOTS];

static lv_obj_t * g_view_root;
static lv_obj_t * g_view_top;
static lv_obj_t * g_view_bottom;
static lv_obj_t * g_view_img;
static lv_obj_t * g_view_img_alt;
static lv_obj_t * g_view_ph;
static lv_obj_t * g_view_alt_ph;
static lv_timer_t * g_view_poll_timer;
static uint16_t * g_view_pixels_alt;
static lv_image_dsc_t g_view_dsc_alt;
static int g_view_w_alt;
static int g_view_h_alt;
static bool g_view_ok_alt;
static bool g_view_alt_is_thumb;
static bool g_view_alt_failed;
static lv_obj_t * g_view_title;
static lv_obj_t * g_view_msg;
static lv_obj_t * g_view_counter;
static lv_obj_t * g_view_info;
static lv_obj_t * g_view_menu;
static uint16_t * g_view_pixels;
static lv_image_dsc_t g_view_dsc;
static int g_view_w;
static int g_view_h;
static bool g_view_is_thumb;
static bool g_view_primary_failed;
static char g_view_paths[VIEW_MAX_IMAGES][VIEW_PATH_MAX];
static int g_view_count;
static int g_view_index;
static bool g_view_chrome = true;
static bool g_view_ok;
static bool g_view_return_valid;
static bool g_view_closing;
static bool g_view_switching;
static bool g_view_drag_tracking;
static bool g_view_drag_active;
static bool g_view_drag_moved;
static int g_view_drag_start_x;
static int g_view_drag_start_y;
static uint32_t g_view_drag_start_ms;
static uint32_t g_view_drag_decode_ms;
static int g_view_drag_prev_x;
static uint32_t g_view_drag_prev_ms;
static int g_view_drag_last_x;
static uint32_t g_view_drag_last_ms;
static int g_view_drag_dx;
static int g_view_drag_dir;
static int g_view_last_dir = 1;
static int g_view_drag_target = -1;
static int g_view_drag_primary_base;
static int g_view_drag_alt_base;
static int g_view_drag_px0;
static int g_view_drag_px1;
static int g_view_drag_ax0;
static int g_view_drag_ax1;
static bool g_view_drag_commit;
static int g_view_return_x;
static int g_view_return_y;
static int g_view_return_w;
static int g_view_return_h;
static shelf_gallery_return_rect_cb_t g_view_return_cb;
static void * g_view_return_cb_user;
static shelf_gallery_thumb_cb_t g_view_thumb_cb;
static void * g_view_thumb_cb_user;
static shelf_gallery_delete_cb_t g_view_delete_cb;
static void * g_view_delete_cb_user;
static lv_obj_t * g_view_del_modal;
static int g_view_zoom_x0;
static int g_view_zoom_y0;
static int g_view_zoom_w0;
static int g_view_zoom_h0;
static int g_view_zoom_x1;
static int g_view_zoom_y1;
static int g_view_zoom_w1;
static int g_view_zoom_h1;

static lv_obj_t * v_obj(lv_obj_t * parent, int x, int y, int w, int h)
{
    lv_obj_t * o = lv_obj_create(parent);
    lv_obj_remove_style_all(o);
    lv_obj_set_pos(o, x, y);
    lv_obj_set_size(o, w, h);
    lv_obj_clear_flag(o, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
    return o;
}

static void set_font(lv_obj_t * l, lv_font_t * f)
{
    if (f) lv_obj_set_style_text_font(l, f, 0);
}

static void format_size(uint64_t size, char * out, size_t cap)
{
    if (size >= 1048576ull)
        snprintf(out, cap, "%.1f MB", (double) size / 1048576.0);
    else if (size >= 1024ull)
        snprintf(out, cap, "%.1f KB", (double) size / 1024.0);
    else
        snprintf(out, cap, "%llu B", (unsigned long long) size);
}

static bool view_decode_fit_locked(const char * path, uint16_t ** px, int * w, int * h)
{
    pthread_mutex_lock(&g_decode_mu);
    bool ok = shelf_image_decode_fit(path, SHELF_W, SHELF_H, px, w, h);
    pthread_mutex_unlock(&g_decode_mu);
    return ok;
}

static void view_fit_box(int sw, int sh, int * out_w, int * out_h)
{
    if (sw <= 0 || sh <= 0) {
        *out_w = SHELF_W;
        *out_h = SHELF_H;
        return;
    }
    int fw, fh;
    if ((int64_t) sw * SHELF_H >= (int64_t) sh * SHELF_W) {
        fw = SHELF_W;
        fh = (int) ((int64_t) sh * SHELF_W / sw);
    } else {
        fh = SHELF_H;
        fw = (int) ((int64_t) sw * SHELF_H / sh);
    }
    if (fw < 1) fw = 1;
    if (fh < 1) fh = 1;
    *out_w = fw;
    *out_h = fh;
}

static bool view_copy_thumb(int target, uint16_t ** out_px, int * out_w, int * out_h)
{
    if (!g_view_thumb_cb) return false;
    const uint16_t * src = NULL;
    int tw = 0, th = 0;
    if (!g_view_thumb_cb(target, &src, &tw, &th, g_view_thumb_cb_user) ||
        !src || tw <= 0 || th <= 0)
        return false;
    size_t bytes = (size_t) tw * (size_t) th * sizeof(uint16_t);
    uint16_t * copy = (uint16_t *) malloc(bytes);
    if (!copy) return false;
    memcpy(copy, src, bytes);
    *out_px = copy;
    *out_w = tw;
    *out_h = th;
    return true;
}

static void view_free_image(void)
{
    if (g_view_img) {
        lv_image_set_src(g_view_img, NULL);
        lv_obj_add_flag(g_view_img, LV_OBJ_FLAG_HIDDEN);
    }
    if (g_view_ph) lv_obj_add_flag(g_view_ph, LV_OBJ_FLAG_HIDDEN);
    lv_image_cache_drop(&g_view_dsc);
    if (g_view_pixels) {
        free(g_view_pixels);
        g_view_pixels = NULL;
    }
    memset(&g_view_dsc, 0, sizeof(g_view_dsc));
    g_view_w = g_view_h = 0;
    g_view_ok = false;
    g_view_is_thumb = false;
    g_view_primary_failed = false;
}

static void view_free_alt_image(void)
{
    if (g_view_img_alt) {
        lv_image_set_src(g_view_img_alt, NULL);
        lv_obj_add_flag(g_view_img_alt, LV_OBJ_FLAG_HIDDEN);
    }
    if (g_view_alt_ph) lv_obj_add_flag(g_view_alt_ph, LV_OBJ_FLAG_HIDDEN);
    lv_image_cache_drop(&g_view_dsc_alt);
    if (g_view_pixels_alt) {
        free(g_view_pixels_alt);
        g_view_pixels_alt = NULL;
    }
    memset(&g_view_dsc_alt, 0, sizeof(g_view_dsc_alt));
    g_view_w_alt = g_view_h_alt = 0;
    g_view_ok_alt = false;
    g_view_alt_is_thumb = false;
    g_view_alt_failed = false;
}

static bool prefetch_in_want_locked(int idx, int max_n)
{
    for (int i = 0; i < max_n; i++) {
        if (g_prefetch_want[i] == idx) return true;
    }
    return false;
}

static void * view_prefetch_worker(void * arg)
{
    (void) arg;
    for (;;) {
        int want_idx = -1;
        char path[VIEW_PATH_MAX];
        pthread_mutex_lock(&g_prefetch_mu);
        while (!g_prefetch_stop) {
            for (int i = 0; i < VIEW_PREFETCH_WANT; i++) {
                int idx = g_prefetch_want[i];
                if (idx < 0) continue;
                bool have = false;
                for (int s = 0; s < VIEW_CACHE_SLOTS; s++) {
                    if (g_prefetch_slots[s].valid && g_prefetch_slots[s].index == idx) {
                        have = true;
                        break;
                    }
                }
                if (!have && g_prefetch_paths[i][0]) {
                    want_idx = idx;
                    g_prefetch_inflight_idx = idx;
                    snprintf(path, sizeof(path), "%s", g_prefetch_paths[i]);
                    break;
                }
            }
            if (want_idx >= 0) break;
            pthread_cond_wait(&g_prefetch_cv, &g_prefetch_mu);
        }
        bool stop = g_prefetch_stop;
        pthread_mutex_unlock(&g_prefetch_mu);
        if (stop) break;

        uint16_t * px = NULL;
        int w = 0, h = 0;
        bool ok = view_decode_fit_locked(path, &px, &w, &h);

        pthread_mutex_lock(&g_prefetch_mu);
        g_prefetch_inflight_idx = -1;
        if (g_prefetch_stop || !prefetch_in_want_locked(want_idx, VIEW_PREFETCH_WANT)) {
            free(px);
        } else {
            int dst = -1;
            for (int s = 0; s < VIEW_CACHE_SLOTS; s++) {
                if (g_prefetch_slots[s].valid && g_prefetch_slots[s].index == want_idx) {
                    dst = s;
                    break;
                }
            }
            if (dst < 0) {
                for (int s = 0; s < VIEW_CACHE_SLOTS; s++) {
                    if (!g_prefetch_slots[s].valid) { dst = s; break; }
                }
            }
            if (dst < 0) {
                for (int s = 0; s < VIEW_CACHE_SLOTS; s++) {
                    int si = g_prefetch_slots[s].index;
                    if (!prefetch_in_want_locked(si, VIEW_PREFETCH_WANT)) {
                        dst = s;
                        break;
                    }
                }
            }
            if (dst < 0) {
                for (int s = 0; s < VIEW_CACHE_SLOTS; s++) {
                    int si = g_prefetch_slots[s].index;
                    if (!prefetch_in_want_locked(si, 2)) {
                        dst = s;
                        break;
                    }
                }
            }
            if (dst < 0) dst = VIEW_CACHE_SLOTS - 1;
            free(g_prefetch_slots[dst].pixels);
            g_prefetch_slots[dst].index = want_idx;
            if (ok && px && w > 0 && h > 0) {
                g_prefetch_slots[dst].pixels = px;
                g_prefetch_slots[dst].w = w;
                g_prefetch_slots[dst].h = h;
                g_prefetch_slots[dst].failed = false;
            } else {
                free(px);
                g_prefetch_slots[dst].pixels = NULL;
                g_prefetch_slots[dst].w = 0;
                g_prefetch_slots[dst].h = 0;
                g_prefetch_slots[dst].failed = true;
            }
            g_prefetch_slots[dst].valid = true;
        }
        pthread_mutex_unlock(&g_prefetch_mu);
    }
    return NULL;
}

static void view_prefetch_clear(void)
{
    pthread_mutex_lock(&g_prefetch_mu);
    g_prefetch_gen++;
    g_prefetch_inflight_idx = -1;
    for (int i = 0; i < VIEW_PREFETCH_WANT; i++) {
        g_prefetch_want[i] = -1;
        g_prefetch_paths[i][0] = '\0';
    }
    for (int s = 0; s < VIEW_CACHE_SLOTS; s++) {
        free(g_prefetch_slots[s].pixels);
        g_prefetch_slots[s].pixels = NULL;
        g_prefetch_slots[s].index = -1;
        g_prefetch_slots[s].w = g_prefetch_slots[s].h = 0;
        g_prefetch_slots[s].valid = false;
        g_prefetch_slots[s].failed = false;
    }
    pthread_mutex_unlock(&g_prefetch_mu);
}

static void prefetch_add_unique(int * want, int * n, int idx)
{
    if (*n >= VIEW_PREFETCH_WANT || idx < 0 || idx >= g_view_count) return;
    for (int i = 0; i < *n; i++) {
        if (want[i] == idx) return;
    }
    want[(*n)++] = idx;
}

static void view_prefetch_schedule(int center)
{
    if (g_view_count <= 0) return;
    int want[VIEW_PREFETCH_WANT];
    int wn = 0;
    if ((!g_view_ok || g_view_is_thumb) && !g_view_primary_failed)
        prefetch_add_unique(want, &wn, g_view_index);
    if ((g_view_drag_active || g_view_switching) &&
        g_view_drag_target >= 0 && g_view_drag_target < g_view_count &&
        (!g_view_ok_alt || g_view_alt_is_thumb) && !g_view_alt_failed)
        prefetch_add_unique(want, &wn, g_view_drag_target);
    if (g_view_count > 1) {
        int dir = g_view_last_dir < 0 ? -1 : 1;
        prefetch_add_unique(want, &wn, (center + dir + g_view_count) % g_view_count);
        if (g_view_count > 2)
            prefetch_add_unique(want, &wn, (center + 2 * dir + g_view_count) % g_view_count);
        prefetch_add_unique(want, &wn, (center - dir + g_view_count) % g_view_count);
    }

    pthread_mutex_lock(&g_prefetch_mu);
    if (!g_prefetch_started) {
        g_prefetch_stop = false;
        if (pthread_create(&g_prefetch_thread, NULL, view_prefetch_worker, NULL) == 0)
            g_prefetch_started = true;
    }
    g_prefetch_gen++;
    for (int i = 0; i < VIEW_PREFETCH_WANT; i++) {
        if (i < wn) {
            g_prefetch_want[i] = want[i];
            snprintf(g_prefetch_paths[i], sizeof(g_prefetch_paths[i]), "%s", g_view_paths[want[i]]);
        } else {
            g_prefetch_want[i] = -1;
            g_prefetch_paths[i][0] = '\0';
        }
    }
    for (int s = 0; s < VIEW_CACHE_SLOTS; s++) {
        if (!g_prefetch_slots[s].valid) continue;
        int si = g_prefetch_slots[s].index;
        if (!prefetch_in_want_locked(si, VIEW_PREFETCH_WANT)) {
            free(g_prefetch_slots[s].pixels);
            g_prefetch_slots[s].pixels = NULL;
            g_prefetch_slots[s].index = -1;
            g_prefetch_slots[s].w = g_prefetch_slots[s].h = 0;
            g_prefetch_slots[s].valid = false;
            g_prefetch_slots[s].failed = false;
        }
    }
    pthread_cond_signal(&g_prefetch_cv);
    pthread_mutex_unlock(&g_prefetch_mu);
}

static bool view_prefetch_take(int target, uint16_t ** px, int * w, int * h,
                               bool * out_failed)
{
    bool found = false;
    if (out_failed) *out_failed = false;
    pthread_mutex_lock(&g_prefetch_mu);
    for (int s = 0; s < VIEW_CACHE_SLOTS; s++) {
        if (g_prefetch_slots[s].valid && g_prefetch_slots[s].index == target) {
            if (g_prefetch_slots[s].failed || !g_prefetch_slots[s].pixels) {
                if (out_failed) *out_failed = true;
            } else {
                *px = g_prefetch_slots[s].pixels;
                *w = g_prefetch_slots[s].w;
                *h = g_prefetch_slots[s].h;
                g_prefetch_slots[s].pixels = NULL;
                g_prefetch_slots[s].index = -1;
                g_prefetch_slots[s].w = g_prefetch_slots[s].h = 0;
                g_prefetch_slots[s].valid = false;
                g_prefetch_slots[s].failed = false;
                found = true;
            }
            break;
        }
    }
    pthread_mutex_unlock(&g_prefetch_mu);
    return found;
}

static void view_prefetch_stash(int index, uint16_t * px, int w, int h)
{
    if (!px || w <= 0 || h <= 0 || index < 0) {
        free(px);
        return;
    }
    pthread_mutex_lock(&g_prefetch_mu);
    int dst = -1;
    for (int s = 0; s < VIEW_CACHE_SLOTS; s++) {
        if (g_prefetch_slots[s].valid && g_prefetch_slots[s].index == index) {
            dst = s;
            break;
        }
    }
    if (dst < 0) {
        for (int s = 0; s < VIEW_CACHE_SLOTS; s++) {
            if (!g_prefetch_slots[s].valid) { dst = s; break; }
        }
    }
    if (dst < 0) {
        for (int s = 0; s < VIEW_CACHE_SLOTS; s++) {
            int si = g_prefetch_slots[s].index;
            if (!prefetch_in_want_locked(si, VIEW_PREFETCH_WANT)) {
                dst = s;
                break;
            }
        }
    }
    if (dst < 0) {
        for (int s = 0; s < VIEW_CACHE_SLOTS; s++) {
            int si = g_prefetch_slots[s].index;
            if (!prefetch_in_want_locked(si, 2)) {
                dst = s;
                break;
            }
        }
    }
    if (dst < 0) {
        pthread_mutex_unlock(&g_prefetch_mu);
        free(px);
        return;
    }
    free(g_prefetch_slots[dst].pixels);
    g_prefetch_slots[dst].index = index;
    g_prefetch_slots[dst].pixels = px;
    g_prefetch_slots[dst].w = w;
    g_prefetch_slots[dst].h = h;
    g_prefetch_slots[dst].valid = true;
    g_prefetch_slots[dst].failed = false;
    pthread_mutex_unlock(&g_prefetch_mu);
}

static void close_info_modal(void)
{
    if (g_view_info) {
        lv_obj_delete(g_view_info);
        g_view_info = NULL;
    }
}

static void info_close_cb(lv_event_t * e)
{
    lv_event_stop_bubbling(e);
    close_info_modal();
}

static void show_info_modal(const char * path, const shelf_image_info_t * info, bool ok)
{
    close_info_modal();
    if (!g_view_root) return;
    g_view_info = v_obj(g_view_root, 0, 0, SHELF_W, SHELF_H);
    lv_obj_add_flag(g_view_info, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(g_view_info, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_set_style_bg_color(g_view_info, lv_color_hex(0x000000), 0);
    lv_obj_set_style_bg_opa(g_view_info, 170, 0);
    lv_obj_add_event_cb(g_view_info, info_close_cb, LV_EVENT_SHORT_CLICKED, NULL);

    lv_obj_t * card = v_obj(g_view_info, 30, 220, 420, 360);
    lv_obj_add_flag(card, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(card, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_set_style_bg_color(card, lv_color_hex(0x1C2436), 0);
    lv_obj_set_style_bg_opa(card, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(card, 24, 0);
    lv_obj_add_event_cb(card, info_close_cb, LV_EVENT_SHORT_CLICKED, NULL);

    lv_obj_t * title = lv_label_create(card);
    lv_label_set_text(title, TR("图片信息"));
    set_font(title, g_font_30);
    lv_obj_set_style_text_color(title, lv_color_white(), 0);
    lv_obj_set_pos(title, 24, 20);

    const char * base = strrchr(path ? path : "", '/');
    base = base ? base + 1 : (path ? path : "");
    char size[32] = "";
    format_size(info ? info->file_size : 0, size, sizeof(size));
    char dims[64] = "";
    if (info && info->width > 0 && info->height > 0)
        snprintf(dims, sizeof(dims), "%d × %d", info->width, info->height);
    else
        snprintf(dims, sizeof(dims), "%s", TR("解析失败"));
    (void) ok;

    static const char * const keys[] = { "文件名", "格式", "尺寸", "大小", "文件" };
    char values[5][512];
    snprintf(values[0], sizeof(values[0]), "%s", base);
    snprintf(values[1], sizeof(values[1]), "%s%s",
             TR(info ? shelf_image_format_name(info->format) : "未知"),
             (info && info->progressive) ? TR("（渐进式）") : "");
    snprintf(values[2], sizeof(values[2]), "%s", dims);
    snprintf(values[3], sizeof(values[3]), "%s", size);
    snprintf(values[4], sizeof(values[4]), "%s", path ? path : "");
    for (int i = 0; i < 5; i++) {
        int y = 76 + i * 42;
        lv_obj_t * k = lv_label_create(card);
        lv_label_set_text(k, TR(keys[i]));
        set_font(k, g_font_12);
        lv_obj_set_style_text_color(k, lv_color_hex(0x8FA0BE), 0);
        lv_obj_set_pos(k, 24, y);
        lv_obj_set_size(k, 72, 20);
        lv_obj_t * v = lv_label_create(card);
        lv_label_set_text(v, values[i]);
        set_font(v, i == 4 ? g_font_12 : g_font_14);
        lv_label_set_long_mode(v, i == 4 ? LV_LABEL_LONG_MODE_DOTS : LV_LABEL_LONG_MODE_WRAP);
        lv_obj_set_style_text_color(v, i == 4 ? lv_color_hex(0x9AA6B8) : lv_color_white(), 0);
        lv_obj_set_pos(v, 104, y);
        lv_obj_set_size(v, 292, i == 4 ? 20 : 38);
    }

    lv_obj_t * btn = v_obj(card, 284, 306, 112, 40);
    lv_obj_add_flag(btn, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(btn, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_set_style_bg_color(btn, lv_color_white(), 0);
    lv_obj_set_style_bg_opa(btn, 16, 0);
    lv_obj_set_style_radius(btn, 14, 0);
    lv_obj_add_event_cb(btn, info_close_cb, LV_EVENT_SHORT_CLICKED, NULL);
    lv_obj_t * bl = lv_label_create(btn);
    lv_label_set_text(bl, TR("完成"));
    set_font(bl, g_font_14);
    lv_obj_set_style_text_color(bl, lv_color_white(), 0);
    lv_obj_center(bl);
}

static void close_view_del_modal(void)
{
    if (g_view_del_modal) {
        lv_obj_delete(g_view_del_modal);
        g_view_del_modal = NULL;
    }
}

static void close_view_menu(void)
{
    if (g_view_menu) {
        lv_obj_delete(g_view_menu);
        g_view_menu = NULL;
    }
}

static bool view_is_deletable_image(const char * path)
{
    if (!path || !path[0]) return false;
    if (access(path, W_OK) != 0) return false;
    const char * dot = strrchr(path, '.');
    if (dot) {
        static const char * const audio_exts[] = {
            ".mp3", ".flac", ".m4a", ".wav", ".ogg", ".opus", ".aac", ".aiff", ".aif", ".ape", ".wv"
        };
        for (size_t i = 0; i < sizeof(audio_exts) / sizeof(audio_exts[0]); i++) {
            if (strcasecmp(dot, audio_exts[i]) == 0) return false;
        }
    }
    return true;
}

static void view_load_index(int index);
static void view_close(void);
static void view_menu_stop_cb(lv_event_t * e);

static void view_del_cancel_cb(lv_event_t * e)
{
    lv_event_stop_bubbling(e);
    close_view_del_modal();
}

static void view_del_confirm_cb(lv_event_t * e)
{
    lv_event_stop_bubbling(e);
    close_view_del_modal();
    if (g_view_index < 0 || g_view_index >= g_view_count) return;
    char deleted[VIEW_PATH_MAX];
    snprintf(deleted, sizeof(deleted), "%s", g_view_paths[g_view_index]);
    if (!view_is_deletable_image(deleted)) {
        shelf_ui_toast(TR("无法删除此文件"), 1800);
        return;
    }
    if (unlink(deleted) != 0) {
        shelf_ui_toast(TR("删除图片失败"), 1800);
        return;
    }
    shelf_ui_toast(TR("已删除图片"), 1600);
    if (g_view_delete_cb) g_view_delete_cb(deleted, g_view_delete_cb_user);

    for (int i = g_view_index; i + 1 < g_view_count; i++) {
        memcpy(g_view_paths[i], g_view_paths[i + 1], VIEW_PATH_MAX);
    }
    g_view_count--;
    if (g_view_count <= 0) {
        view_close();
        return;
    }
    if (g_view_index >= g_view_count) g_view_index = g_view_count - 1;
    view_load_index(g_view_index);
}

static void view_menu_delete_cb(lv_event_t * e)
{
    lv_event_stop_bubbling(e);
    close_view_menu();
    close_view_del_modal();
    if (!g_view_root || g_view_index < 0 || g_view_index >= g_view_count) return;
    const char * path = g_view_paths[g_view_index];
    const char * base = strrchr(path, '/');
    base = base ? base + 1 : path;

    g_view_del_modal = v_obj(g_view_root, 0, 0, SHELF_W, SHELF_H);
    lv_obj_add_flag(g_view_del_modal, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(g_view_del_modal, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_set_style_bg_color(g_view_del_modal, lv_color_hex(0x000000), 0);
    lv_obj_set_style_bg_opa(g_view_del_modal, 150, 0);
    lv_obj_add_event_cb(g_view_del_modal, view_del_cancel_cb, LV_EVENT_SHORT_CLICKED, NULL);

    lv_obj_t * card = v_obj(g_view_del_modal, 36, 272, 408, 224);
    lv_obj_add_flag(card, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(card, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_set_style_bg_color(card, lv_color_hex(0x1E1B26), 0);
    lv_obj_set_style_bg_opa(card, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(card, 24, 0);
    lv_obj_add_event_cb(card, view_menu_stop_cb, LV_EVENT_SHORT_CLICKED, NULL);

    lv_obj_t * title = lv_label_create(card);
    lv_label_set_text(title, TR("删除图片"));
    set_font(title, g_font_24 ? g_font_24 : g_font_18);
    lv_obj_set_style_text_color(title, lv_color_white(), 0);
    lv_obj_set_pos(title, 24, 22);

    lv_obj_t * body = lv_label_create(card);
    lv_label_set_text_fmt(body, "%s\n%s", TR("确认永久删除这张图片吗？"), base);
    set_font(body, g_font_14);
    lv_label_set_long_mode(body, LV_LABEL_LONG_MODE_DOTS);
    lv_obj_set_style_text_color(body, lv_color_hex(0xB8B2C4), 0);
    lv_obj_set_pos(body, 24, 66);
    lv_obj_set_size(body, 360, 62);

    lv_obj_t * bc = v_obj(card, 24, 150, 172, 48);
    lv_obj_add_flag(bc, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(bc, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_set_style_bg_color(bc, lv_color_hex(0x312C3D), 0);
    lv_obj_set_style_bg_opa(bc, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(bc, 24, 0);
    lv_obj_add_event_cb(bc, view_del_cancel_cb, LV_EVENT_SHORT_CLICKED, NULL);
    lv_obj_t * bcl = lv_label_create(bc);
    lv_label_set_text(bcl, TR("取消"));
    set_font(bcl, g_font_18 ? g_font_18 : g_font_14);
    lv_obj_set_style_text_color(bcl, lv_color_white(), 0);
    lv_obj_center(bcl);

    lv_obj_t * bd = v_obj(card, 212, 150, 172, 48);
    lv_obj_add_flag(bd, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(bd, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_set_style_bg_color(bd, lv_color_hex(0xB3261E), 0);
    lv_obj_set_style_bg_opa(bd, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(bd, 24, 0);
    lv_obj_add_event_cb(bd, view_del_confirm_cb, LV_EVENT_SHORT_CLICKED, NULL);
    lv_obj_t * bdl = lv_label_create(bd);
    lv_label_set_text(bdl, TR("删除"));
    set_font(bdl, g_font_18 ? g_font_18 : g_font_14);
    lv_obj_set_style_text_color(bdl, lv_color_white(), 0);
    lv_obj_center(bdl);
}

static void view_show_info(void)
{
    if (!g_view_root || g_view_index < 0 || g_view_index >= g_view_count) return;
    shelf_image_info_t info;
    memset(&info, 0, sizeof(info));
    bool probed = shelf_image_probe(g_view_paths[g_view_index], &info);
    show_info_modal(g_view_paths[g_view_index], probed ? &info : NULL, g_view_ok);
}

static void view_menu_stop_cb(lv_event_t * e)
{
    lv_event_stop_bubbling(e);
}

static void view_menu_close_cb(lv_event_t * e)
{
    lv_event_stop_bubbling(e);
    close_view_menu();
}

static void view_menu_info_cb(lv_event_t * e)
{
    lv_event_stop_bubbling(e);
    close_view_menu();
    view_show_info();
}

static void view_set_wallpaper(int kind)
{
    if (g_view_index < 0 || g_view_index >= g_view_count) return;
    const char * path = g_view_paths[g_view_index];
    bool ok = shelf_wallpaper_set(kind, path);
    if (kind == SHELF_WALLPAPER_HOME) {
        if (ok) shelf_ui_refresh_wallpaper();
        shelf_ui_toast(ok ? TR("已设为桌面壁纸") : TR("设置桌面壁纸失败"), 1800);
    } else {
        if (ok) shelf_lockscreen_refresh_wallpaper();
        shelf_ui_toast(ok ? TR("已设为锁屏壁纸") : TR("设置锁屏壁纸失败"), 1800);
    }
}

static void view_menu_home_cb(lv_event_t * e)
{
    lv_event_stop_bubbling(e);
    close_view_menu();
    view_set_wallpaper(SHELF_WALLPAPER_HOME);
}

static void view_menu_lock_cb(lv_event_t * e)
{
    lv_event_stop_bubbling(e);
    close_view_menu();
    view_set_wallpaper(SHELF_WALLPAPER_LOCK);
}

static lv_obj_t * view_menu_row(lv_obj_t * parent, int y, int width,
                                const char * text, lv_event_cb_t cb)
{
    lv_obj_t * row = v_obj(parent, 0, y, width, 60);
    lv_obj_add_flag(row, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(row, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_add_event_cb(row, cb, LV_EVENT_SHORT_CLICKED, NULL);
    lv_obj_set_style_bg_opa(row, 26, LV_STATE_PRESSED);
    lv_obj_set_style_bg_color(row, lv_color_white(), LV_STATE_PRESSED);
    lv_obj_t * label = lv_label_create(row);
    lv_label_set_text(label, TR(text));
    bool long_text = strlen(text) > 18;
    set_font(label, long_text ? (g_font_14 ? g_font_14 : g_font_18)
                              : (g_font_18 ? g_font_18 : g_font_14));
    lv_obj_set_style_text_color(label, lv_color_white(), 0);
    lv_label_set_long_mode(label, LV_LABEL_LONG_MODE_DOTS);
    lv_obj_set_pos(label, 20, 18);
    lv_obj_set_size(label, width - 40, long_text ? 28 : 26);
    return row;
}

static void view_menu_set_cb(lv_event_t * e);
static void view_menu_back_cb(lv_event_t * e);

static void open_view_menu(bool submenu)
{
    close_view_menu();
    if (!g_view_root) return;
    g_view_menu = v_obj(g_view_root, 0, 0, SHELF_W, SHELF_H);
    lv_obj_add_flag(g_view_menu, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(g_view_menu, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_set_style_bg_color(g_view_menu, lv_color_hex(0x000000), 0);
    lv_obj_set_style_bg_opa(g_view_menu, 130, 0);
    lv_obj_add_event_cb(g_view_menu, view_menu_close_cb, LV_EVENT_SHORT_CLICKED, NULL);

    bool can_del = (!submenu && g_view_index >= 0 && g_view_index < g_view_count &&
                    view_is_deletable_image(g_view_paths[g_view_index]));
    int x = submenu ? 198 : 218;
    int w = submenu ? 252 : 232;
    int h = submenu ? 252 : (can_del ? 208 : 144);
    lv_obj_t * card = v_obj(g_view_menu, x, 102, w, h);
    lv_obj_add_flag(card, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(card, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_set_style_bg_color(card, lv_color_hex(0x1C2436), 0);
    lv_obj_set_style_bg_opa(card, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(card, 20, 0);
    lv_obj_add_event_cb(card, view_menu_stop_cb, LV_EVENT_SHORT_CLICKED, NULL);

    if (!submenu) {
        view_menu_row(card, 6, w, "设置", view_menu_set_cb);
        view_menu_row(card, 70, w, "查看图片信息", view_menu_info_cb);
        if (can_del) {
            lv_obj_t * dr = view_menu_row(card, 134, w, "删除图片", view_menu_delete_cb);
            lv_obj_t * dl = lv_obj_get_child(dr, 0);
            if (dl) lv_obj_set_style_text_color(dl, lv_color_hex(0xF2B8B5), 0);
        }
    } else {
        lv_obj_t * title = lv_label_create(card);
        lv_label_set_text(title, TR("设置为"));
        set_font(title, g_font_18 ? g_font_18 : g_font_14);
        lv_obj_set_style_text_color(title, lv_color_hex(0xAEB9CC), 0);
        lv_obj_set_pos(title, 20, 14);
        view_menu_row(card, 52, w, "桌面壁纸", view_menu_home_cb);
        view_menu_row(card, 116, w, "锁屏壁纸", view_menu_lock_cb);
        view_menu_row(card, 180, w, "返回", view_menu_back_cb);
    }
}

static void view_menu_set_cb(lv_event_t * e)
{
    lv_event_stop_bubbling(e);
    open_view_menu(true);
}

static void view_menu_back_cb(lv_event_t * e)
{
    lv_event_stop_bubbling(e);
    open_view_menu(false);
}

static void view_info_cb(lv_event_t * e)
{
    lv_event_stop_bubbling(e);
    open_view_menu(false);
}

static void view_set_labels(void)
{
    if (g_view_index < 0 || g_view_index >= g_view_count) return;
    const char * path = g_view_paths[g_view_index];
    const char * base = strrchr(path, '/');
    base = base ? base + 1 : path;
    if (g_view_title) lv_label_set_text(g_view_title, base);
    char counter[32];
    snprintf(counter, sizeof(counter), "%d / %d", g_view_index + 1, g_view_count);
    if (g_view_counter) lv_label_set_text(g_view_counter, counter);
}

static void view_drag_anim_exec(void * var, int32_t v);

static void view_bind_image(lv_obj_t * img, lv_image_dsc_t * dsc,
                            uint16_t * px, int w, int h, bool is_thumb,
                            int * out_bx, int * out_by, int * out_fw, int * out_fh)
{
    int fw = w, fh = h;
    if (is_thumb) view_fit_box(w, h, &fw, &fh);
    int bx = (SHELF_W - fw) / 2;
    int by = (SHELF_H - fh) / 2;
    if (bx < 0) bx = 0;
    if (by < 0) by = 0;
    memset(dsc, 0, sizeof(*dsc));
    dsc->header.magic = LV_IMAGE_HEADER_MAGIC;
    dsc->header.cf = LV_COLOR_FORMAT_RGB565;
    dsc->header.w = (uint32_t) w;
    dsc->header.h = (uint32_t) h;
    dsc->header.stride = (uint32_t) w * 2;
    dsc->data_size = (uint32_t) w * (uint32_t) h * 2;
    dsc->data = (const uint8_t *) px;
    if (img) {
        lv_image_set_src(img, dsc);
        lv_image_set_inner_align(img, is_thumb ? LV_IMAGE_ALIGN_STRETCH
                                               : LV_IMAGE_ALIGN_DEFAULT);
        lv_obj_set_size(img, fw, fh);
    }
    if (out_bx) *out_bx = bx;
    if (out_by) *out_by = by;
    if (out_fw) *out_fw = fw;
    if (out_fh) *out_fh = fh;
}

static void view_load_index(int index)
{
    if (!g_view_root || g_view_count <= 0) return;
    if (g_view_img) lv_anim_delete(g_view_img, view_drag_anim_exec);
    g_view_switching = false;
    g_view_drag_active = false;
    g_view_drag_tracking = false;
    g_view_drag_commit = false;
    if (index < 0) index = g_view_count - 1;
    if (index >= g_view_count) index = 0;
    g_view_index = index;
    view_free_alt_image();
    view_free_image();
    close_info_modal();
    const char * path = g_view_paths[g_view_index];

    shelf_image_info_t info;
    memset(&info, 0, sizeof(info));
    bool probed = shelf_image_probe(path, &info);
    uint16_t * px = NULL;
    int w = 0, h = 0;
    bool ok = view_decode_fit_locked(path, &px, &w, &h);
    g_view_ok = ok && px != NULL;
    g_view_is_thumb = false;
    g_view_primary_failed = !g_view_ok;
    if (ok && px) {
        g_view_pixels = px;
        g_view_w = w;
        g_view_h = h;
        int x = 0, y = 0;
        view_bind_image(g_view_img, &g_view_dsc, px, w, h, false, &x, &y, NULL, NULL);
        lv_obj_set_pos(g_view_img, x, y);
        lv_obj_remove_flag(g_view_img, LV_OBJ_FLAG_HIDDEN);
        if (g_view_ph) lv_obj_add_flag(g_view_ph, LV_OBJ_FLAG_HIDDEN);
        if (g_view_msg) lv_obj_add_flag(g_view_msg, LV_OBJ_FLAG_HIDDEN);
    } else {
        lv_obj_add_flag(g_view_img, LV_OBJ_FLAG_HIDDEN);
        if (g_view_ph) lv_obj_add_flag(g_view_ph, LV_OBJ_FLAG_HIDDEN);
        if (g_view_msg) {
            char msg[192];
            if (probed && info.note[0])
                snprintf(msg, sizeof(msg), "%s\n%s", TR("无法显示此图片"), info.note);
            else
                snprintf(msg, sizeof(msg), "%s", TR("无法显示此图片"));
            lv_label_set_text(g_view_msg, msg);
            lv_obj_remove_flag(g_view_msg, LV_OBJ_FLAG_HIDDEN);
            lv_obj_move_foreground(g_view_msg);
        }
    }

    view_set_labels();
    view_prefetch_schedule(g_view_index);
    shelf_log("gallery: view %s %s", path, ok ? "ok" : "failed");
}

static void view_close(void);

static void view_return_zoom_exec(void * var, int32_t v)
{
    lv_obj_t * img = (lv_obj_t *) var;
    if (!img) return;
    int x = g_view_zoom_x0 + (g_view_zoom_x1 - g_view_zoom_x0) * v / 1000;
    int y = g_view_zoom_y0 + (g_view_zoom_y1 - g_view_zoom_y0) * v / 1000;
    int w = g_view_zoom_w0 + (g_view_zoom_w1 - g_view_zoom_w0) * v / 1000;
    int h = g_view_zoom_h0 + (g_view_zoom_h1 - g_view_zoom_h0) * v / 1000;
    lv_obj_set_pos(img, x, y);
    lv_obj_set_size(img, w, h);
}

static void view_return_zoom_done(lv_anim_t * a)
{
    (void) a;
    view_close();
}

static void view_close(void)
{
    close_view_del_modal();
    if (g_view_poll_timer) {
        lv_timer_delete(g_view_poll_timer);
        g_view_poll_timer = NULL;
    }
    if (g_view_img) lv_anim_delete(g_view_img, view_return_zoom_exec);
    if (g_view_img) lv_anim_delete(g_view_img, view_drag_anim_exec);
    view_prefetch_clear();
    view_free_alt_image();
    g_view_return_valid = false;
    g_view_closing = false;
    g_view_switching = false;
    g_view_drag_tracking = false;
    g_view_drag_target = -1;
    close_view_menu();
    if (g_view_info) {
        lv_obj_delete(g_view_info);
        g_view_info = NULL;
    }
    view_free_image();
    if (g_view_root) {
        lv_obj_delete(g_view_root);
        g_view_root = NULL;
    }
    g_view_top = g_view_bottom = g_view_img = g_view_title = g_view_msg = NULL;
    g_view_img_alt = NULL;
    g_view_ph = NULL;
    g_view_alt_ph = NULL;
    g_view_counter = NULL;
    g_view_count = 0;
    g_view_index = 0;
    g_view_ok = false;
    g_view_is_thumb = false;
    g_view_primary_failed = false;
    g_view_alt_is_thumb = false;
    g_view_alt_failed = false;
    g_view_drag_active = false;
    g_view_drag_moved = false;
}

static void view_start_return_zoom(void)
{
    if (g_view_closing) return;
    if (g_view_switching) return;
    if (g_view_drag_active) return;
    if (g_view_return_cb && g_view_index >= 0 && g_view_index < g_view_count) {
        int x = 0, y = 0, w = 0, h = 0;
        if (g_view_return_cb(g_view_index, &x, &y, &w, &h,
                             g_view_return_cb_user)) {
            g_view_return_valid = true;
            g_view_return_x = x;
            g_view_return_y = y;
            g_view_return_w = w;
            g_view_return_h = h;
        } else {
            g_view_return_valid = false;
        }
    }
    if (!g_view_return_valid || !g_view_img || !g_view_ok ||
        g_view_return_w <= 0 || g_view_return_h <= 0) {
        view_close();
        return;
    }
    if (g_view_info) close_info_modal();
    if (g_view_top) lv_obj_add_flag(g_view_top, LV_OBJ_FLAG_HIDDEN);
    if (g_view_bottom) lv_obj_add_flag(g_view_bottom, LV_OBJ_FLAG_HIDDEN);
    if (g_view_msg) lv_obj_add_flag(g_view_msg, LV_OBJ_FLAG_HIDDEN);
    lv_obj_set_style_bg_opa(g_view_root, LV_OPA_TRANSP, 0);
    lv_image_set_inner_align(g_view_img, LV_IMAGE_ALIGN_COVER);
    g_view_zoom_x0 = (int) lv_obj_get_x(g_view_img);
    g_view_zoom_y0 = (int) lv_obj_get_y(g_view_img);
    g_view_zoom_w0 = (int) lv_obj_get_width(g_view_img);
    g_view_zoom_h0 = (int) lv_obj_get_height(g_view_img);
    g_view_zoom_x1 = g_view_return_x;
    g_view_zoom_y1 = g_view_return_y;
    g_view_zoom_w1 = g_view_return_w;
    g_view_zoom_h1 = g_view_return_h;
    g_view_closing = true;
    lv_anim_t a;
    lv_anim_init(&a);
    lv_anim_set_var(&a, g_view_img);
    lv_anim_set_values(&a, 0, 1000);
    lv_anim_set_time(&a, 240);
    lv_anim_set_path_cb(&a, lv_anim_path_ease_in_out);
    lv_anim_set_exec_cb(&a, view_return_zoom_exec);
    lv_anim_set_completed_cb(&a, view_return_zoom_done);
    lv_anim_start(&a);
}

static void view_back_cb(lv_event_t * e)
{
    lv_event_stop_bubbling(e);
    if (g_view_closing) return;
    view_start_return_zoom();
}

static void view_drag_anim_exec(void * var, int32_t v)
{
    (void) var;
    int px = g_view_drag_px0 + (g_view_drag_px1 - g_view_drag_px0) * v / 1000;
    int ax = g_view_drag_ax0 + (g_view_drag_ax1 - g_view_drag_ax0) * v / 1000;
    if (g_view_ok && g_view_img)
        lv_obj_set_x(g_view_img, px);
    else if (g_view_ph && !lv_obj_has_flag(g_view_ph, LV_OBJ_FLAG_HIDDEN))
        lv_obj_set_x(g_view_ph, px);
    if (g_view_ok_alt && g_view_img_alt)
        lv_obj_set_x(g_view_img_alt, ax);
    else if (g_view_alt_ph && !lv_obj_has_flag(g_view_alt_ph, LV_OBJ_FLAG_HIDDEN))
        lv_obj_set_x(g_view_alt_ph, ax);
}

static void view_drag_stash_alt(void)
{
    if (g_view_img_alt) {
        lv_image_set_src(g_view_img_alt, NULL);
        lv_obj_add_flag(g_view_img_alt, LV_OBJ_FLAG_HIDDEN);
    }
    if (g_view_alt_ph) lv_obj_add_flag(g_view_alt_ph, LV_OBJ_FLAG_HIDDEN);
    lv_image_cache_drop(&g_view_dsc_alt);
    uint16_t * stash_px = g_view_pixels_alt;
    int sw = g_view_w_alt;
    int sh = g_view_h_alt;
    bool ok = g_view_ok_alt;
    bool is_thumb = g_view_alt_is_thumb;
    g_view_pixels_alt = NULL;
    memset(&g_view_dsc_alt, 0, sizeof(g_view_dsc_alt));
    g_view_w_alt = g_view_h_alt = 0;
    g_view_ok_alt = false;
    g_view_alt_is_thumb = false;
    g_view_alt_failed = false;
    if (stash_px) {
        if (ok && !is_thumb && sw > 0 && sh > 0 &&
            g_view_drag_target >= 0 && g_view_drag_target < g_view_count &&
            g_view_drag_target != g_view_index) {
            view_prefetch_stash(g_view_drag_target, stash_px, sw, sh);
        } else {
            free(stash_px);
        }
    }
}

static void view_drag_swap_to_alt(void)
{
    if (g_view_drag_target < 0 || g_view_drag_target >= g_view_count) {
        view_drag_stash_alt();
        if (g_view_img && g_view_ok) {
            int fw = g_view_w, fh = g_view_h;
            if (g_view_is_thumb) view_fit_box(g_view_w, g_view_h, &fw, &fh);
            int px = (SHELF_W - fw) / 2;
            int py = (SHELF_H - fh) / 2;
            if (px < 0) px = 0;
            if (py < 0) py = 0;
            lv_obj_set_pos(g_view_img, px, py);
        } else if (g_view_ph && !lv_obj_has_flag(g_view_ph, LV_OBJ_FLAG_HIDDEN)) {
            lv_obj_set_pos(g_view_ph, 0, 0);
        }
        return;
    }

    int old_index = g_view_index;
    uint16_t * old_pixels = g_view_pixels;
    int old_w = g_view_w;
    int old_h = g_view_h;
    bool old_ok = g_view_ok;
    bool old_is_thumb = g_view_is_thumb;

    bool alt_ok = g_view_ok_alt && g_view_pixels_alt != NULL;
    uint16_t * alt_pixels = g_view_pixels_alt;
    int alt_w = g_view_w_alt;
    int alt_h = g_view_h_alt;
    bool alt_is_thumb = g_view_alt_is_thumb;
    bool alt_failed = g_view_alt_failed;

    /* Detach both image widgets and drop BOTH static descriptor cache entries
     * BEFORE mutating g_view_dsc / g_view_dsc_alt or freeing/stashing pixels.
     * Never swap g_view_img <-> g_view_img_alt pointers. */
    if (g_view_img) lv_image_set_src(g_view_img, NULL);
    if (g_view_img_alt) {
        lv_image_set_src(g_view_img_alt, NULL);
        lv_obj_add_flag(g_view_img_alt, LV_OBJ_FLAG_HIDDEN);
    }
    if (g_view_alt_ph) lv_obj_add_flag(g_view_alt_ph, LV_OBJ_FLAG_HIDDEN);
    lv_image_cache_drop(&g_view_dsc);
    lv_image_cache_drop(&g_view_dsc_alt);

    g_view_pixels_alt = NULL;
    memset(&g_view_dsc_alt, 0, sizeof(g_view_dsc_alt));
    g_view_w_alt = 0;
    g_view_h_alt = 0;
    g_view_ok_alt = false;
    g_view_alt_is_thumb = false;
    g_view_alt_failed = false;

    if (old_pixels) {
        if (old_ok && !old_is_thumb && old_w > 0 && old_h > 0 &&
            old_index != g_view_drag_target)
            view_prefetch_stash(old_index, old_pixels, old_w, old_h);
        else
            free(old_pixels);
    }

    if (alt_ok) {
        g_view_pixels = alt_pixels;
        g_view_w = alt_w;
        g_view_h = alt_h;
        g_view_ok = true;
        g_view_is_thumb = alt_is_thumb;
        g_view_primary_failed = false;
        int x = 0, y = 0;
        view_bind_image(g_view_img, &g_view_dsc, g_view_pixels,
                        g_view_w, g_view_h, g_view_is_thumb,
                        &x, &y, NULL, NULL);
        if (g_view_img) {
            lv_obj_set_pos(g_view_img, x, y);
            lv_obj_remove_flag(g_view_img, LV_OBJ_FLAG_HIDDEN);
        }
        if (g_view_ph) lv_obj_add_flag(g_view_ph, LV_OBJ_FLAG_HIDDEN);
        if (g_view_msg) lv_obj_add_flag(g_view_msg, LV_OBJ_FLAG_HIDDEN);
    } else {
        free(alt_pixels);
        g_view_pixels = NULL;
        memset(&g_view_dsc, 0, sizeof(g_view_dsc));
        g_view_w = 0;
        g_view_h = 0;
        g_view_ok = false;
        g_view_is_thumb = false;
        g_view_primary_failed = alt_failed;
        if (g_view_img) lv_obj_add_flag(g_view_img, LV_OBJ_FLAG_HIDDEN);
        if (alt_failed) {
            if (g_view_ph) lv_obj_add_flag(g_view_ph, LV_OBJ_FLAG_HIDDEN);
            if (g_view_msg) {
                lv_label_set_text(g_view_msg, TR("无法显示此图片"));
                lv_obj_remove_flag(g_view_msg, LV_OBJ_FLAG_HIDDEN);
                lv_obj_move_foreground(g_view_msg);
            }
        } else {
            if (g_view_msg) lv_obj_add_flag(g_view_msg, LV_OBJ_FLAG_HIDDEN);
            if (g_view_ph) {
                lv_obj_set_pos(g_view_ph, 0, 0);
                lv_obj_remove_flag(g_view_ph, LV_OBJ_FLAG_HIDDEN);
            }
        }
    }

    g_view_index = g_view_drag_target;
    g_view_last_dir = g_view_drag_dir ? g_view_drag_dir : 1;
    view_set_labels();
    view_prefetch_schedule(g_view_index);
}

static void view_drag_anim_done(lv_anim_t * a)
{
    (void) a;
    if (!g_view_root) {
        g_view_switching = false;
        g_view_drag_active = false;
        g_view_drag_commit = false;
        g_view_drag_target = -1;
        return;
    }
    if (g_view_drag_commit) {
        view_drag_swap_to_alt();
    } else {
        if (g_view_ok && g_view_img) {
            int fw = g_view_w, fh = g_view_h;
            if (g_view_is_thumb) view_fit_box(g_view_w, g_view_h, &fw, &fh);
            int py = (SHELF_H - fh) / 2;
            if (py < 0) py = 0;
            lv_obj_set_pos(g_view_img, g_view_drag_primary_base, py);
        } else if (g_view_ph && !lv_obj_has_flag(g_view_ph, LV_OBJ_FLAG_HIDDEN)) {
            lv_obj_set_pos(g_view_ph, 0, 0);
        }
        view_drag_stash_alt();
    }
    g_view_switching = false;
    g_view_drag_active = false;
    g_view_drag_commit = false;
    g_view_drag_target = -1;
}

static void view_drag_finish_inflight(void)
{
    if (!g_view_switching) return;
    if (g_view_img) lv_anim_delete(g_view_img, view_drag_anim_exec);
    view_drag_anim_done(NULL);
}

static void view_drag_end(bool commit)
{
    if (!g_view_drag_active || !g_view_img) return;
    g_view_drag_active = false;
    g_view_switching = true;
    g_view_drag_commit = commit;
    if (g_view_ok && g_view_img)
        g_view_drag_px0 = (int) lv_obj_get_x(g_view_img);
    else if (g_view_ph)
        g_view_drag_px0 = (int) lv_obj_get_x(g_view_ph);
    else
        g_view_drag_px0 = g_view_drag_primary_base;
    if (g_view_ok_alt && g_view_img_alt)
        g_view_drag_ax0 = (int) lv_obj_get_x(g_view_img_alt);
    else if (g_view_alt_ph)
        g_view_drag_ax0 = (int) lv_obj_get_x(g_view_alt_ph);
    else
        g_view_drag_ax0 = g_view_drag_alt_base + g_view_drag_dir * SHELF_W;
    if (commit) {
        g_view_drag_px1 = g_view_drag_primary_base - g_view_drag_dir * SHELF_W;
        g_view_drag_ax1 = g_view_drag_alt_base;
    } else {
        g_view_drag_px1 = g_view_drag_primary_base;
        g_view_drag_ax1 = g_view_drag_alt_base + g_view_drag_dir * SHELF_W;
    }
    int rem = abs(g_view_drag_px1 - g_view_drag_px0);
    int dur = 200 + rem * 120 / SHELF_W;
    if (dur < 200) dur = 200;
    if (dur > 300) dur = 300;
    lv_anim_t a;
    lv_anim_init(&a);
    lv_anim_set_var(&a, g_view_img);
    lv_anim_set_values(&a, 0, 1000);
    lv_anim_set_time(&a, (uint32_t) dur);
    lv_anim_set_path_cb(&a, lv_anim_path_ease_out);
    lv_anim_set_exec_cb(&a, view_drag_anim_exec);
    lv_anim_set_completed_cb(&a, view_drag_anim_done);
    lv_anim_start(&a);
}

static void view_drag_apply(int dx)
{
    if (!g_view_drag_active) return;
    if (dx < -SHELF_W) dx = -SHELF_W;
    if (dx > SHELF_W) dx = SHELF_W;
    g_view_drag_dx = dx;
    int px = g_view_drag_primary_base + dx;
    int ax = g_view_drag_alt_base + g_view_drag_dir * SHELF_W + dx;
    if (g_view_ok && g_view_img)
        lv_obj_set_x(g_view_img, px);
    else if (g_view_ph && !lv_obj_has_flag(g_view_ph, LV_OBJ_FLAG_HIDDEN))
        lv_obj_set_x(g_view_ph, px);
    if (g_view_ok_alt && g_view_img_alt)
        lv_obj_set_x(g_view_img_alt, ax);
    else if (g_view_alt_ph && !lv_obj_has_flag(g_view_alt_ph, LV_OBJ_FLAG_HIDDEN))
        lv_obj_set_x(g_view_alt_ph, ax);
}

static bool view_drag_begin(int dir)
{
    if (g_view_switching || g_view_closing || g_view_drag_active ||
        !g_view_img || !g_view_img_alt || g_view_count <= 1)
        return false;
    int target = g_view_index + dir;
    if (target < 0) target = g_view_count - 1;
    if (target >= g_view_count) target = 0;
    if (target == g_view_index) return false;
    view_free_alt_image();

    /* 100% non-blocking: never call view_decode_fit_locked() on the UI thread. */
    uint16_t * px = NULL;
    int w = 0, h = 0;
    bool failed = false;
    bool hit = view_prefetch_take(target, &px, &w, &h, &failed);
    bool is_thumb = false;
    if (!hit && !failed) {
        if (view_copy_thumb(target, &px, &w, &h))
            is_thumb = true;
    }

    int p_fw = g_view_w, p_fh = g_view_h;
    if (g_view_ok && g_view_is_thumb) view_fit_box(g_view_w, g_view_h, &p_fw, &p_fh);
    if (g_view_ok && g_view_img) {
        g_view_drag_primary_base = (SHELF_W - p_fw) / 2;
        if (g_view_drag_primary_base < 0) g_view_drag_primary_base = 0;
        int py = (SHELF_H - p_fh) / 2;
        if (py < 0) py = 0;
        lv_obj_set_pos(g_view_img, g_view_drag_primary_base, py);
    } else {
        g_view_drag_primary_base = 0;
        if (g_view_ph) lv_obj_set_pos(g_view_ph, 0, 0);
    }

    g_view_drag_target = target;
    g_view_drag_dir = dir;
    g_view_last_dir = dir ? dir : 1;
    g_view_alt_failed = failed;

    if ((hit || is_thumb) && px) {
        g_view_pixels_alt = px;
        g_view_w_alt = w;
        g_view_h_alt = h;
        g_view_ok_alt = true;
        g_view_alt_is_thumb = is_thumb;
        int bx = 0, by = 0;
        view_bind_image(g_view_img_alt, &g_view_dsc_alt, px, w, h, is_thumb,
                        &bx, &by, NULL, NULL);
        g_view_drag_alt_base = bx;
        lv_obj_set_pos(g_view_img_alt, bx + dir * SHELF_W, by);
        lv_obj_remove_flag(g_view_img_alt, LV_OBJ_FLAG_HIDDEN);
        if (g_view_alt_ph) lv_obj_add_flag(g_view_alt_ph, LV_OBJ_FLAG_HIDDEN);
    } else {
        free(px);
        g_view_ok_alt = false;
        g_view_alt_is_thumb = false;
        g_view_drag_alt_base = 0;
        if (g_view_img_alt) lv_obj_add_flag(g_view_img_alt, LV_OBJ_FLAG_HIDDEN);
        if (g_view_alt_ph) {
            lv_obj_set_pos(g_view_alt_ph, dir * SHELF_W, 0);
            lv_obj_remove_flag(g_view_alt_ph, LV_OBJ_FLAG_HIDDEN);
        }
    }

    g_view_drag_active = true;
    g_view_drag_moved = true;
    g_view_drag_dx = 0;
    if (!g_view_ok_alt || g_view_alt_is_thumb)
        view_prefetch_schedule(g_view_index);
    shelf_log("gallery: drag begin dir=%d target=%d hit=%d thumb=%d failed=%d",
              dir, target, hit ? 1 : 0, is_thumb ? 1 : 0, failed ? 1 : 0);
    return true;
}

static void view_poll_timer_cb(lv_timer_t * t)
{
    (void) t;
    if (g_view_closing || !g_view_root) return;

    if ((!g_view_ok || g_view_is_thumb) && !g_view_primary_failed) {
        uint16_t * px = NULL;
        int w = 0, h = 0;
        bool failed = false;
        if (view_prefetch_take(g_view_index, &px, &w, &h, &failed)) {
            int old_base = g_view_drag_primary_base;
            int cur_x = 0;
            if (g_view_ok && g_view_img)
                cur_x = (int) lv_obj_get_x(g_view_img);
            else if (g_view_ph)
                cur_x = (int) lv_obj_get_x(g_view_ph);

            if (g_view_img) lv_image_set_src(g_view_img, NULL);
            lv_image_cache_drop(&g_view_dsc);
            free(g_view_pixels);
            g_view_pixels = px;
            g_view_w = w;
            g_view_h = h;
            g_view_ok = true;
            g_view_is_thumb = false;
            g_view_primary_failed = false;

            int bx = 0, by = 0;
            view_bind_image(g_view_img, &g_view_dsc, px, w, h, false,
                            &bx, &by, NULL, NULL);
            if (g_view_drag_active || g_view_switching) {
                int delta = bx - old_base;
                g_view_drag_primary_base = bx;
                g_view_drag_px0 += delta;
                g_view_drag_px1 += delta;
                if (g_view_img) lv_obj_set_pos(g_view_img, cur_x + delta, by);
            } else {
                g_view_drag_primary_base = bx;
                if (g_view_img) lv_obj_set_pos(g_view_img, bx, by);
            }
            if (g_view_img) lv_obj_remove_flag(g_view_img, LV_OBJ_FLAG_HIDDEN);
            if (g_view_ph) lv_obj_add_flag(g_view_ph, LV_OBJ_FLAG_HIDDEN);
            if (g_view_msg) lv_obj_add_flag(g_view_msg, LV_OBJ_FLAG_HIDDEN);
        } else if (failed) {
            g_view_primary_failed = true;
            if (!g_view_ok) {
                if (g_view_ph) lv_obj_add_flag(g_view_ph, LV_OBJ_FLAG_HIDDEN);
                if (g_view_msg) {
                    lv_label_set_text(g_view_msg, TR("无法显示此图片"));
                    lv_obj_remove_flag(g_view_msg, LV_OBJ_FLAG_HIDDEN);
                    lv_obj_move_foreground(g_view_msg);
                }
            }
        }
    }

    if ((g_view_drag_active || g_view_switching) &&
        g_view_drag_target >= 0 && g_view_drag_target < g_view_count &&
        (!g_view_ok_alt || g_view_alt_is_thumb) && !g_view_alt_failed) {
        uint16_t * px = NULL;
        int w = 0, h = 0;
        bool failed = false;
        if (view_prefetch_take(g_view_drag_target, &px, &w, &h, &failed)) {
            int old_base = g_view_drag_alt_base;
            int cur_x = 0;
            if (g_view_ok_alt && g_view_img_alt)
                cur_x = (int) lv_obj_get_x(g_view_img_alt);
            else if (g_view_alt_ph)
                cur_x = (int) lv_obj_get_x(g_view_alt_ph);

            if (g_view_img_alt) lv_image_set_src(g_view_img_alt, NULL);
            lv_image_cache_drop(&g_view_dsc_alt);
            free(g_view_pixels_alt);
            g_view_pixels_alt = px;
            g_view_w_alt = w;
            g_view_h_alt = h;
            g_view_ok_alt = true;
            g_view_alt_is_thumb = false;
            g_view_alt_failed = false;

            int bx = 0, by = 0;
            view_bind_image(g_view_img_alt, &g_view_dsc_alt, px, w, h, false,
                            &bx, &by, NULL, NULL);
            int delta = bx - old_base;
            g_view_drag_alt_base = bx;
            g_view_drag_ax0 += delta;
            g_view_drag_ax1 += delta;
            if (g_view_img_alt) {
                lv_obj_set_pos(g_view_img_alt, cur_x + delta, by);
                lv_obj_remove_flag(g_view_img_alt, LV_OBJ_FLAG_HIDDEN);
            }
            if (g_view_alt_ph) lv_obj_add_flag(g_view_alt_ph, LV_OBJ_FLAG_HIDDEN);
        } else if (failed) {
            g_view_alt_failed = true;
        }
    }
}

static void view_press_cb(lv_event_t * e)
{
    lv_event_code_t code = lv_event_get_code(e);
    if (g_view_closing || g_view_info || g_view_menu)
        return;
    lv_indev_t * indev = lv_event_get_indev(e);
    if (!indev) return;
    lv_point_t p;
    lv_indev_get_point(indev, &p);
    if (code == LV_EVENT_PRESSED) {
        /* Rapid consecutive swipes: finish any in-flight settle animation so
         * the new touch starts cleanly on the newly committed photo. */
        view_drag_finish_inflight();
        uint32_t now = lv_tick_get();
        g_view_drag_tracking = true;
        g_view_drag_start_x = p.x;
        g_view_drag_start_y = p.y;
        g_view_drag_start_ms = now;
        g_view_drag_decode_ms = 0;
        g_view_drag_prev_x = p.x;
        g_view_drag_prev_ms = now;
        g_view_drag_last_x = p.x;
        g_view_drag_last_ms = now;
        g_view_drag_active = false;
        g_view_drag_moved = false;
        g_view_drag_dx = 0;
    } else if (code == LV_EVENT_PRESSING) {
        if (!g_view_drag_tracking || g_view_switching) return;
        uint32_t now = lv_tick_get();
        int dx = p.x - g_view_drag_start_x;
        int dy = p.y - g_view_drag_start_y;
        if (p.x != g_view_drag_last_x) {
            g_view_drag_prev_x = g_view_drag_last_x;
            g_view_drag_prev_ms = g_view_drag_last_ms;
            g_view_drag_last_x = p.x;
            g_view_drag_last_ms = now;
        }
        if (g_view_drag_active) {
            /* Mid-drag direction reversal: if finger crosses past start into
             * the opposite direction, swap alt to the opposite neighbor. */
            if (dx * g_view_drag_dir > 12) {
                int new_dir = dx < 0 ? 1 : -1;
                view_drag_stash_alt();
                g_view_drag_active = false;
                if (view_drag_begin(new_dir)) {
                    int vis_dx = dx;
                    if (vis_dx > 72) vis_dx = 72;
                    if (vis_dx < -72) vis_dx = -72;
                    view_drag_apply(vis_dx);
                } else if (g_view_img) {
                    lv_obj_set_x(g_view_img, g_view_drag_primary_base);
                }
            } else {
                int step = dx - g_view_drag_dx;
                int vis_dx = dx;
                if (step > 96) vis_dx = g_view_drag_dx + 96;
                else if (step < -96) vis_dx = g_view_drag_dx - 96;
                view_drag_apply(vis_dx);
            }
        } else if (abs(dx) > 10 && abs(dx) > abs(dy)) {
            int dir = dx < 0 ? 1 : -1;
            if (view_drag_begin(dir)) {
                int vis_dx = dx;
                if (vis_dx > 72) vis_dx = 72;
                if (vis_dx < -72) vis_dx = -72;
                view_drag_apply(vis_dx);
            }
        } else {
            return;
        }
    } else if (code == LV_EVENT_RELEASED || code == LV_EVENT_PRESS_LOST) {
        if (!g_view_drag_tracking) return;
        g_view_drag_tracking = false;
        if (g_view_switching) return;
        uint32_t now = lv_tick_get();
        int dx = p.x - g_view_drag_start_x;
        int dy = p.y - g_view_drag_start_y;
        if (g_view_drag_active && dx * g_view_drag_dir > 12) {
            int new_dir = dx < 0 ? 1 : -1;
            view_drag_stash_alt();
            g_view_drag_active = false;
            if (view_drag_begin(new_dir)) view_drag_apply(dx);
            else if (g_view_img) lv_obj_set_x(g_view_img, g_view_drag_primary_base);
        }
        /* A fast flick can jump straight from PRESSED to RELEASED/PRESS_LOST
         * with no intermediate PRESSING poll. Start the visual slide near 0
         * instead of teleporting 80% across the screen so the slide animation
         * is always smooth and visible. */
        bool started_on_release = false;
        if (!g_view_drag_active && abs(dx) > 10 && abs(dx) > abs(dy)) {
            int dir = dx < 0 ? 1 : -1;
            if (view_drag_begin(dir)) {
                started_on_release = true;
                int vis_dx = dx;
                if (vis_dx > 64) vis_dx = 64;
                if (vis_dx < -64) vis_dx = -64;
                view_drag_apply(vis_dx);
            }
        }
        if (!g_view_drag_active) return;
        if (!started_on_release) {
            /* Keep the last rendered drag position if release jumped far ahead
             * in a single fast flick so the settle animation glides smoothly. */
            int jump = abs(dx - g_view_drag_dx);
            if (jump <= 64) view_drag_apply(dx);
        }
        /* Compute velocity using actual touch displacement (dx), excluding any
         * synchronous fallback decode stall. */
        uint32_t total_dt = now - g_view_drag_start_ms;
        if (total_dt > g_view_drag_decode_ms) total_dt -= g_view_drag_decode_ms;
        else total_dt = 1;
        if (total_dt < 1) total_dt = 1;
        int signed_dx = -dx * g_view_drag_dir; /* >0 toward target */
        int avg_speed = signed_dx > 0 ? signed_dx * 1000 / (int) total_dt : 0;
        int recent_dx = -(p.x - g_view_drag_prev_x) * g_view_drag_dir;
        uint32_t recent_dt = now - g_view_drag_prev_ms;
        if (recent_dt > g_view_drag_decode_ms) recent_dt -= g_view_drag_decode_ms;
        else recent_dt = 1;
        if (recent_dt < 1) recent_dt = 1;
        int recent_speed = recent_dx > 0 ? recent_dx * 1000 / (int) recent_dt : 0;
        int speed = avg_speed > recent_speed ? avg_speed : recent_speed;
        bool flick = signed_dx >= 32 && speed >= 450;
        bool commit = signed_dx >= (SHELF_W / 3) || flick;
        shelf_log("gallery: drag end code=%d dx=%d vis=%d dir=%d dt=%u dec=%u speed=%d commit=%d",
                  (int) code, dx, g_view_drag_dx, g_view_drag_dir,
                  (unsigned) total_dt, (unsigned) g_view_drag_decode_ms,
                  speed, commit ? 1 : 0);
        view_drag_end(commit);
    }
}

static void view_tap_cb(lv_event_t * e)
{
    if (lv_event_get_code(e) != LV_EVENT_SHORT_CLICKED) return;
    if (g_view_drag_moved) {
        g_view_drag_moved = false;
        return;
    }
    if (g_view_info || g_view_closing) return;
    g_view_chrome = !g_view_chrome;
    if (g_view_chrome) {
        if (g_view_top) lv_obj_remove_flag(g_view_top, LV_OBJ_FLAG_HIDDEN);
        if (g_view_bottom) lv_obj_remove_flag(g_view_bottom, LV_OBJ_FLAG_HIDDEN);
    } else {
        if (g_view_top) lv_obj_add_flag(g_view_top, LV_OBJ_FLAG_HIDDEN);
        if (g_view_bottom) lv_obj_add_flag(g_view_bottom, LV_OBJ_FLAG_HIDDEN);
    }
}

static lv_obj_t * view_create_placeholder(lv_obj_t * parent)
{
    lv_obj_t * ph = v_obj(parent, 0, 0, SHELF_W, SHELF_H);
    lv_obj_set_style_bg_color(ph, lv_color_hex(0x05070C), 0);
    lv_obj_set_style_bg_opa(ph, LV_OPA_COVER, 0);
    lv_obj_t * card = v_obj(ph, (SHELF_W - 120) / 2, (SHELF_H - 120) / 2, 120, 120);
    lv_obj_set_style_bg_color(card, lv_color_hex(0x141A26), 0);
    lv_obj_set_style_bg_opa(card, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(card, 24, 0);
    lv_obj_t * ic = shelf_icon_create(card, "image", 40, 40, 40);
    lv_obj_set_style_image_recolor(ic, lv_color_hex(0x7C8BA6), 0);
    lv_obj_set_style_image_recolor_opa(ic, LV_OPA_COVER, 0);
    lv_obj_set_style_opa(ic, 160, 0);
    lv_obj_add_flag(ph, LV_OBJ_FLAG_HIDDEN);
    return ph;
}

static void gallery_open_viewer_common(const char * const * paths, int count,
                                       int index, bool zoom,
                                       int rx, int ry, int rw, int rh)
{
    if (!paths || count <= 0) return;
    view_close();
    if (count > VIEW_MAX_IMAGES) count = VIEW_MAX_IMAGES;
    if (index < 0) index = 0;
    if (index >= count) index = count - 1;
    int wanted = index;
    int mapped = -1;
    for (int i = 0; i < count; i++) {
        if (!paths[i]) continue;
        if (snprintf(g_view_paths[g_view_count], VIEW_PATH_MAX, "%s", paths[i]) >= VIEW_PATH_MAX)
            continue;
        if (i == wanted) mapped = g_view_count;
        g_view_count++;
    }
    if (g_view_count == 0) return;
    if (mapped < 0) mapped = 0;
    if (mapped >= g_view_count) mapped = g_view_count - 1;
    g_view_index = mapped;

    g_view_root = v_obj(lv_layer_top(), 0, 0, SHELF_W, SHELF_H);
    lv_obj_add_flag(g_view_root, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(g_view_root, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_set_style_bg_color(g_view_root, lv_color_hex(0x05070C), 0);
    lv_obj_set_style_bg_opa(g_view_root, LV_OPA_COVER, 0);
    lv_obj_add_event_cb(g_view_root, view_press_cb, LV_EVENT_PRESSED, NULL);
    lv_obj_add_event_cb(g_view_root, view_press_cb, LV_EVENT_PRESSING, NULL);
    lv_obj_add_event_cb(g_view_root, view_press_cb, LV_EVENT_RELEASED, NULL);
    lv_obj_add_event_cb(g_view_root, view_press_cb, LV_EVENT_PRESS_LOST, NULL);
    lv_obj_add_event_cb(g_view_root, view_tap_cb, LV_EVENT_SHORT_CLICKED, NULL);

    g_view_img = lv_image_create(g_view_root);
    lv_obj_clear_flag(g_view_img, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_flag(g_view_img, LV_OBJ_FLAG_HIDDEN);

    g_view_img_alt = lv_image_create(g_view_root);
    lv_obj_clear_flag(g_view_img_alt, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_flag(g_view_img_alt, LV_OBJ_FLAG_HIDDEN);

    g_view_ph = view_create_placeholder(g_view_root);
    g_view_alt_ph = view_create_placeholder(g_view_root);

    g_view_msg = lv_label_create(g_view_root);
    lv_label_set_text(g_view_msg, "");
    set_font(g_view_msg, g_font_18 ? g_font_18 : g_font_14);
    lv_obj_set_style_text_color(g_view_msg, lv_color_hex(0xC6D0E0), 0);
    lv_obj_set_style_text_align(g_view_msg, LV_TEXT_ALIGN_CENTER, 0);
    lv_label_set_long_mode(g_view_msg, LV_LABEL_LONG_MODE_WRAP);
    lv_obj_set_pos(g_view_msg, 40, 330);
    lv_obj_set_size(g_view_msg, 400, 140);
    lv_obj_add_flag(g_view_msg, LV_OBJ_FLAG_HIDDEN);

    g_view_top = v_obj(g_view_root, 0, 0, SHELF_W, 108);
    lv_obj_set_style_bg_color(g_view_top, lv_color_hex(0x05070C), 0);
    lv_obj_set_style_bg_opa(g_view_top, 190, 0);

    lv_obj_t * back = v_obj(g_view_top, 16, 32, 48, 48);
    lv_obj_add_flag(back, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(back, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_set_style_bg_color(back, lv_color_white(), 0);
    lv_obj_set_style_bg_opa(back, 14, 0);
    lv_obj_set_style_bg_opa(back, 28, LV_PART_MAIN | LV_STATE_PRESSED);
    lv_obj_set_style_radius(back, 24, 0);
    lv_obj_add_event_cb(back, view_back_cb, LV_EVENT_SHORT_CLICKED, NULL);
    shelf_icon_create(back, "arrow_back", 12, 12, 24);

    g_view_title = lv_label_create(g_view_top);
    lv_label_set_text(g_view_title, "");
    set_font(g_view_title, g_font_18 ? g_font_18 : g_font_14);
    lv_label_set_long_mode(g_view_title, LV_LABEL_LONG_MODE_DOTS);
    lv_obj_set_style_text_color(g_view_title, lv_color_white(), 0);
    lv_obj_set_pos(g_view_title, 94, 46);
    lv_obj_set_size(g_view_title, 286, 24);

    lv_obj_t * info = v_obj(g_view_top, 392, 38, 68, 42);
    lv_obj_add_flag(info, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(info, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_set_style_bg_color(info, lv_color_white(), 0);
    lv_obj_set_style_bg_opa(info, 14, 0);
    lv_obj_set_style_radius(info, 14, 0);
    lv_obj_add_event_cb(info, view_info_cb, LV_EVENT_SHORT_CLICKED, NULL);
    lv_obj_t * il = shelf_icon_create(info, "more_vert", 22, 9, 24);
    lv_obj_set_style_image_recolor(il, lv_color_white(), 0);
    lv_obj_set_style_image_recolor_opa(il, LV_OPA_COVER, 0);

    g_view_bottom = v_obj(g_view_root, 0, 728, SHELF_W, 72);
    lv_obj_set_style_bg_color(g_view_bottom, lv_color_hex(0x05070C), 0);
    lv_obj_set_style_bg_opa(g_view_bottom, 190, 0);

    g_view_counter = lv_label_create(g_view_bottom);
    lv_label_set_text(g_view_counter, "");
    set_font(g_view_counter, g_font_14);
    lv_obj_set_style_text_color(g_view_counter, lv_color_white(), 0);
    lv_obj_set_pos(g_view_counter, 24, 24);
    lv_obj_set_size(g_view_counter, 64, 22);

    g_view_chrome = true;
    lv_obj_move_foreground(g_view_root);
    view_load_index(g_view_index);
    g_view_poll_timer = lv_timer_create(view_poll_timer_cb, 16, NULL);
    if (zoom && rw > 0 && rh > 0) {
        g_view_return_valid = true;
        g_view_return_x = rx;
        g_view_return_y = ry;
        g_view_return_w = rw;
        g_view_return_h = rh;
    }
}

void shelf_gallery_open_viewer(const char * const * paths, int count, int index)
{
    g_view_return_cb = NULL;
    g_view_return_cb_user = NULL;
    g_view_thumb_cb = NULL;
    g_view_thumb_cb_user = NULL;
    gallery_open_viewer_common(paths, count, index, false, 0, 0, 0, 0);
}

void shelf_gallery_open_viewer_zoom(const char * const * paths, int count,
                                    int index, int x, int y, int width, int height)
{
    gallery_open_viewer_common(paths, count, index, true, x, y, width, height);
}

bool shelf_gallery_viewer_is_open(void)
{
    return g_view_root != NULL;
}

void shelf_gallery_set_return_rect_cb(shelf_gallery_return_rect_cb_t cb, void * user)
{
    g_view_return_cb = cb;
    g_view_return_cb_user = user;
}

void shelf_gallery_set_thumb_cb(shelf_gallery_thumb_cb_t cb, void * user)
{
    g_view_thumb_cb = cb;
    g_view_thumb_cb_user = user;
}

void shelf_gallery_set_delete_cb(shelf_gallery_delete_cb_t cb, void * user)
{
    g_view_delete_cb = cb;
    g_view_delete_cb_user = user;
}
