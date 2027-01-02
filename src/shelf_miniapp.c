#define _GNU_SOURCE
#include "shelf_miniapp.h"
#include "shelf_light.h"
#include "shelf.h"
#include "shelf_http.h"
#include "shelf_icon.h"
#include "shelf_image.h"
#include "shelf_ime.h"
#include "shelf_keys.h"
#include "shelf_media.h"
#include "shelf_music_ui.h"
#include "shelf_notify.h"
#include "shelf_persist.h"
#include "shelf_services.h"
#include "shelf_crash.h"
#include "shelf_storage.h"
#include "misc/cache/instance/lv_image_cache.h"

#include "quickjs.h"

#include <ctype.h>
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <unistd.h>

#define MINIAPP_MAX_WIDGETS 1536
#define MINIAPP_MAX_TIMERS  32
#define MINIAPP_MAX_HTTP    8
#define MINIAPP_IMG_Q_CAP   64
#define MINIAPP_JS_HEAP     (6u * 1024u * 1024u)
#define MINIAPP_JS_STACK    (256u * 1024u)

typedef struct {
    bool used;
    bool is_qr;
    bool is_icon;
    uint32_t wgen;
    lv_obj_t * obj;
    JSValue on_click;
    JSValue on_submit;
    uint16_t * img_px;
    lv_image_dsc_t img_dsc;
} ma_widget_t;

typedef struct {
    bool used;
    uint32_t id;
    uint32_t gen;
    bool repeat;
    lv_timer_t * timer;
    JSValue cb;
} ma_timer_t;

typedef struct {
    bool used;
    uint32_t req_id;
    uint32_t gen;
    JSValue cb;
} ma_http_slot_t;

static JSRuntime * g_rt;
static JSContext * g_ctx;
static atomic_uint g_session_gen;
static bool g_running;
static shelf_app_t g_cur_app;
static char g_app_dir[512];
static char g_data_dir[512];
static char g_cache_dir[560];
static ma_widget_t g_widgets[MINIAPP_MAX_WIDGETS];
static ma_timer_t g_timers[MINIAPP_MAX_TIMERS];
static ma_http_slot_t g_http_slots[MINIAPP_MAX_HTTP];
static uint32_t g_next_timer_id = 1;
static uint32_t g_next_wgen = 1;
static uint32_t g_next_http_id = 1;

/* ---------------- Utility helpers ---------------- */

static uint64_t fnv1a_64(const char * s)
{
    uint64_t h = 14695981039346656037ull;
    for (const unsigned char * p = (const unsigned char *) s; p && *p; p++) {
        h ^= (uint64_t) *p;
        h *= 1099511628211ull;
    }
    return h;
}

static void mkdir_p(const char * path)
{
    char tmp[640];
    snprintf(tmp, sizeof(tmp), "%s", path);
    for (char * p = tmp + 1; *p; p++) {
        if (*p == '/') {
            *p = '\0';
            mkdir(tmp, 0755);
            *p = '/';
        }
    }
    mkdir(tmp, 0755);
}

static void js_log_exception(JSContext * ctx)
{
    JSValue ex = JS_GetException(ctx);
    const char * s = JS_ToCString(ctx, ex);
    shelf_log("miniapp[%s] JS ERROR: %s", g_cur_app.id, s ? s : "(exception)");
    if (s) JS_FreeCString(ctx, s);
    JSValue st = JS_GetPropertyStr(ctx, ex, "stack");
    if (!JS_IsUndefined(st) && !JS_IsNull(st)) {
        const char * ss = JS_ToCString(ctx, st);
        if (ss) {
            shelf_log("miniapp[%s] stack: %.500s", g_cur_app.id, ss);
            JS_FreeCString(ctx, ss);
        }
    }
    JS_FreeValue(ctx, st);
    JS_FreeValue(ctx, ex);
}

static bool parse_hex_color(const char * s, uint32_t * out)
{
    if (!s || !s[0]) return false;
    if (s[0] == '#') s++;
    else if (s[0] == '0' && (s[1] == 'x' || s[1] == 'X')) s += 2;
    size_t n = strlen(s);
    if (n != 6) return false;
    char * end = NULL;
    unsigned long v = strtoul(s, &end, 16);
    if (!end || *end != '\0') return false;
    *out = (uint32_t) (v & 0xFFFFFFul);
    return true;
}

static bool js_prop_color(JSContext * ctx, JSValue obj, const char * key, uint32_t * out)
{
    JSValue v = JS_GetPropertyStr(ctx, obj, key);
    bool ok = false;
    if (JS_IsNumber(v)) {
        uint32_t u = 0;
        if (JS_ToUint32(ctx, &u, v) == 0) { *out = u & 0xFFFFFFu; ok = true; }
    } else if (JS_IsString(v)) {
        const char * s = JS_ToCString(ctx, v);
        if (s) { ok = parse_hex_color(s, out); JS_FreeCString(ctx, s); }
    }
    JS_FreeValue(ctx, v);
    return ok;
}

static bool js_prop_int(JSContext * ctx, JSValue obj, const char * key, int * out)
{
    JSValue v = JS_GetPropertyStr(ctx, obj, key);
    bool ok = false;
    if (JS_IsNumber(v)) {
        int32_t iv = 0;
        if (JS_ToInt32(ctx, &iv, v) == 0) { *out = (int) iv; ok = true; }
    }
    JS_FreeValue(ctx, v);
    return ok;
}

static bool js_prop_bool(JSContext * ctx, JSValue obj, const char * key, bool * out)
{
    JSValue v = JS_GetPropertyStr(ctx, obj, key);
    bool ok = false;
    if (JS_IsBool(v)) {
        *out = JS_ToBool(ctx, v) != 0;
        ok = true;
    }
    JS_FreeValue(ctx, v);
    return ok;
}

static bool js_prop_str(JSContext * ctx, JSValue obj, const char * key, char * out, size_t cap)
{
    JSValue v = JS_GetPropertyStr(ctx, obj, key);
    bool ok = false;
    if (JS_IsString(v)) {
        const char * s = JS_ToCString(ctx, v);
        if (s) {
            snprintf(out, cap, "%s", s);
            JS_FreeCString(ctx, s);
            ok = true;
        }
    }
    JS_FreeValue(ctx, v);
    return ok;
}

static lv_font_t * font_for_size(int sz)
{
    if (sz >= 40 && g_font_40) return g_font_40;
    if (sz >= 30 && g_font_30) return g_font_30;
    if (sz >= 24 && g_font_24) return g_font_24;
    if (sz >= 18 && g_font_18) return g_font_18;
    if (sz >= 14 && g_font_14) return g_font_14;
    return g_font_12 ? g_font_12 : g_font_14;
}

/* ---------------- Widget slot management ---------------- */

static void widget_delete_cb(lv_event_t * e)
{
    int id = (int) (intptr_t) lv_event_get_user_data(e);
    if (id < 0 || id >= MINIAPP_MAX_WIDGETS) return;
    ma_widget_t * w = &g_widgets[id];
    if (!w->used) return;
    if (g_ctx) {
        if (!JS_IsUndefined(w->on_click)) JS_FreeValue(g_ctx, w->on_click);
        if (!JS_IsUndefined(w->on_submit)) JS_FreeValue(g_ctx, w->on_submit);
    }
    if (w->img_px) {
        lv_image_cache_drop(&w->img_dsc);
        free(w->img_px);
    }
    memset(w, 0, sizeof(*w));
    w->on_click = JS_UNDEFINED;
    w->on_submit = JS_UNDEFINED;
}

static int widget_alloc(lv_obj_t * obj)
{
    for (int i = 0; i < MINIAPP_MAX_WIDGETS; i++) {
        if (!g_widgets[i].used) {
            memset(&g_widgets[i], 0, sizeof(g_widgets[i]));
            g_widgets[i].used = true;
            g_widgets[i].wgen = ++g_next_wgen;
            if (g_widgets[i].wgen == 0) g_widgets[i].wgen = ++g_next_wgen;
            g_widgets[i].obj = obj;
            g_widgets[i].on_click = JS_UNDEFINED;
            g_widgets[i].on_submit = JS_UNDEFINED;
            lv_obj_add_event_cb(obj, widget_delete_cb, LV_EVENT_DELETE, (void *) (intptr_t) i);
            return i;
        }
    }
    return -1;
}

static ma_widget_t * widget_get(JSContext * ctx, JSValue val, int * out_id)
{
    int32_t id = -1;
    if (JS_ToInt32(ctx, &id, val) != 0) return NULL;
    if (id < 0 || id >= MINIAPP_MAX_WIDGETS || !g_widgets[id].used || !g_widgets[id].obj)
        return NULL;
    if (out_id) *out_id = (int) id;
    return &g_widgets[id];
}

static void widget_click_cb(lv_event_t * e)
{
    lv_event_stop_bubbling(e);
    if (!g_ctx || !g_running) return;
    int id = (int) (intptr_t) lv_event_get_user_data(e);
    if (id < 0 || id >= MINIAPP_MAX_WIDGETS || !g_widgets[id].used) return;
    JSValue fn = g_widgets[id].on_click;
    if (!JS_IsFunction(g_ctx, fn)) return;
    JSValue arg = JS_NewInt32(g_ctx, id);
    JSValue r = JS_Call(g_ctx, fn, JS_UNDEFINED, 1, &arg);
    JS_FreeValue(g_ctx, arg);
    if (JS_IsException(r)) js_log_exception(g_ctx);
    JS_FreeValue(g_ctx, r);
}

static void widget_submit_cb(lv_event_t * e)
{
    if (!g_ctx || !g_running) return;
    int id = (int) (intptr_t) lv_event_get_user_data(e);
    if (id < 0 || id >= MINIAPP_MAX_WIDGETS || !g_widgets[id].used) return;
    shelf_ime_hide();
    JSValue fn = g_widgets[id].on_submit;
    if (!JS_IsFunction(g_ctx, fn)) return;
    const char * txt = lv_textarea_get_text(g_widgets[id].obj);
    JSValue arg = JS_NewString(g_ctx, txt ? txt : "");
    JSValue r = JS_Call(g_ctx, fn, JS_UNDEFINED, 1, &arg);
    JS_FreeValue(g_ctx, arg);
    if (JS_IsException(r)) js_log_exception(g_ctx);
    JS_FreeValue(g_ctx, r);
}

static void apply_common_style(JSContext * ctx, lv_obj_t * obj, JSValue opts, int wid)
{
    if (!JS_IsObject(opts)) return;
    int iv = 0;
    uint32_t col = 0;
    bool bv = false;
    char sbuf[32];

    if (js_prop_int(ctx, opts, "x", &iv)) lv_obj_set_x(obj, iv);
    if (js_prop_int(ctx, opts, "y", &iv)) lv_obj_set_y(obj, iv);

    JSValue wv = JS_GetPropertyStr(ctx, opts, "w");
    if (JS_IsNumber(wv)) {
        int32_t w = 0; JS_ToInt32(ctx, &w, wv);
        lv_obj_set_width(obj, w < 0 ? LV_SIZE_CONTENT : w);
    } else if (JS_IsString(wv)) {
        const char * ws = JS_ToCString(ctx, wv);
        if (ws && strcmp(ws, "full") == 0) lv_obj_set_width(obj, lv_pct(100));
        else if (ws && strcmp(ws, "auto") == 0) lv_obj_set_width(obj, LV_SIZE_CONTENT);
        if (ws) JS_FreeCString(ctx, ws);
    }
    JS_FreeValue(ctx, wv);

    JSValue hv = JS_GetPropertyStr(ctx, opts, "h");
    if (JS_IsNumber(hv)) {
        int32_t h = 0; JS_ToInt32(ctx, &h, hv);
        lv_obj_set_height(obj, h < 0 ? LV_SIZE_CONTENT : h);
    } else if (JS_IsString(hv)) {
        const char * hs = JS_ToCString(ctx, hv);
        if (hs && strcmp(hs, "full") == 0) lv_obj_set_height(obj, lv_pct(100));
        else if (hs && strcmp(hs, "auto") == 0) lv_obj_set_height(obj, LV_SIZE_CONTENT);
        if (hs) JS_FreeCString(ctx, hs);
    }
    JS_FreeValue(ctx, hv);

    if (js_prop_int(ctx, opts, "grow", &iv) && iv > 0)
        lv_obj_set_flex_grow(obj, (uint8_t) iv);

    if (js_prop_color(ctx, opts, "bg", &col)) {
        lv_obj_set_style_bg_color(obj, lv_color_hex(col), 0);
        lv_obj_set_style_bg_opa(obj, LV_OPA_COVER, 0);
    }
    if (js_prop_int(ctx, opts, "bgOpa", &iv))
        lv_obj_set_style_bg_opa(obj, (lv_opa_t) (iv < 0 ? 0 : (iv > 255 ? 255 : iv)), 0);
    if (js_prop_color(ctx, opts, "color", &col))
        lv_obj_set_style_text_color(obj, lv_color_hex(col), 0);
    if (js_prop_color(ctx, opts, "tint", &col)) {
        lv_obj_set_style_image_recolor(obj, lv_color_hex(col), 0);
        lv_obj_set_style_image_recolor_opa(obj, LV_OPA_COVER, 0);
    }
    if (js_prop_int(ctx, opts, "opa", &iv))
        lv_obj_set_style_opa(obj, (lv_opa_t) (iv < 0 ? 0 : (iv > 255 ? 255 : iv)), 0);
    if (js_prop_int(ctx, opts, "radius", &iv))
        lv_obj_set_style_radius(obj, iv, 0);
    if (js_prop_int(ctx, opts, "borderW", &iv))
        lv_obj_set_style_border_width(obj, iv, 0);
    if (js_prop_color(ctx, opts, "borderColor", &col)) {
        lv_obj_set_style_border_color(obj, lv_color_hex(col), 0);
        lv_obj_set_style_border_opa(obj, LV_OPA_COVER, 0);
    }
    if (js_prop_int(ctx, opts, "pad", &iv))
        lv_obj_set_style_pad_all(obj, iv, 0);
    if (js_prop_int(ctx, opts, "padX", &iv)) {
        lv_obj_set_style_pad_left(obj, iv, 0);
        lv_obj_set_style_pad_right(obj, iv, 0);
    }
    if (js_prop_int(ctx, opts, "padY", &iv)) {
        lv_obj_set_style_pad_top(obj, iv, 0);
        lv_obj_set_style_pad_bottom(obj, iv, 0);
    }
    if (js_prop_int(ctx, opts, "padTop", &iv)) lv_obj_set_style_pad_top(obj, iv, 0);
    if (js_prop_int(ctx, opts, "padBottom", &iv)) lv_obj_set_style_pad_bottom(obj, iv, 0);
    if (js_prop_int(ctx, opts, "padLeft", &iv)) lv_obj_set_style_pad_left(obj, iv, 0);
    if (js_prop_int(ctx, opts, "padRight", &iv)) lv_obj_set_style_pad_right(obj, iv, 0);
    if (js_prop_int(ctx, opts, "gap", &iv)) {
        lv_obj_set_style_pad_row(obj, iv, 0);
        lv_obj_set_style_pad_column(obj, iv, 0);
    }
    if (js_prop_int(ctx, opts, "fontSize", &iv))
        lv_obj_set_style_text_font(obj, font_for_size(iv), 0);

    if (js_prop_str(ctx, opts, "flex", sbuf, sizeof(sbuf))) {
        lv_flex_flow_t flow = LV_FLEX_FLOW_COLUMN;
        if (strcmp(sbuf, "row") == 0) flow = LV_FLEX_FLOW_ROW;
        else if (strcmp(sbuf, "row-wrap") == 0) flow = LV_FLEX_FLOW_ROW_WRAP;
        lv_obj_set_flex_flow(obj, flow);

        lv_flex_align_t main_a = LV_FLEX_ALIGN_START;
        lv_flex_align_t cross_a = LV_FLEX_ALIGN_START;
        char jbuf[32] = "", abuf[32] = "";
        if (js_prop_str(ctx, opts, "justify", jbuf, sizeof(jbuf))) {
            if (strcmp(jbuf, "center") == 0) main_a = LV_FLEX_ALIGN_CENTER;
            else if (strcmp(jbuf, "between") == 0) main_a = LV_FLEX_ALIGN_SPACE_BETWEEN;
            else if (strcmp(jbuf, "around") == 0) main_a = LV_FLEX_ALIGN_SPACE_AROUND;
            else if (strcmp(jbuf, "end") == 0) main_a = LV_FLEX_ALIGN_END;
        }
        if (js_prop_str(ctx, opts, "alignItems", abuf, sizeof(abuf))) {
            if (strcmp(abuf, "center") == 0) cross_a = LV_FLEX_ALIGN_CENTER;
            else if (strcmp(abuf, "end") == 0) cross_a = LV_FLEX_ALIGN_END;
        }
        lv_obj_set_flex_align(obj, main_a, cross_a, cross_a);
    }

    if (js_prop_bool(ctx, opts, "scroll", &bv)) {
        if (bv) {
            lv_obj_add_flag(obj, LV_OBJ_FLAG_SCROLLABLE);
            lv_obj_clear_flag(obj, LV_OBJ_FLAG_GESTURE_BUBBLE);
            lv_obj_set_scroll_dir(obj, LV_DIR_VER);
            lv_obj_set_scrollbar_mode(obj, LV_SCROLLBAR_MODE_OFF);
        } else {
            lv_obj_clear_flag(obj, LV_OBJ_FLAG_SCROLLABLE);
        }
    }
    if (js_prop_bool(ctx, opts, "scrollX", &bv) && bv) {
        lv_obj_add_flag(obj, LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_clear_flag(obj, LV_OBJ_FLAG_GESTURE_BUBBLE);
        lv_obj_set_scroll_dir(obj, LV_DIR_HOR);
        lv_obj_set_scrollbar_mode(obj, LV_SCROLLBAR_MODE_OFF);
    }
    if (js_prop_bool(ctx, opts, "clip", &bv))
        lv_obj_set_style_clip_corner(obj, bv, 0);
    if (js_prop_bool(ctx, opts, "hidden", &bv)) {
        if (bv) lv_obj_add_flag(obj, LV_OBJ_FLAG_HIDDEN);
        else lv_obj_remove_flag(obj, LV_OBJ_FLAG_HIDDEN);
    }

    if (wid >= 0 && wid < MINIAPP_MAX_WIDGETS) {
        JSValue cb = JS_GetPropertyStr(ctx, opts, "onClick");
        if (JS_IsFunction(ctx, cb)) {
            if (!JS_IsUndefined(g_widgets[wid].on_click))
                JS_FreeValue(ctx, g_widgets[wid].on_click);
            else
                lv_obj_add_event_cb(obj, widget_click_cb, LV_EVENT_SHORT_CLICKED,
                                    (void *) (intptr_t) wid);
            g_widgets[wid].on_click = cb;
            lv_obj_add_flag(obj, LV_OBJ_FLAG_CLICKABLE);
            lv_obj_set_ext_click_area(obj, 6);
        } else {
            JS_FreeValue(ctx, cb);
        }
    }
}

/* ---------------- Serialized Async HTTP Image Thumbnail Loader ---------------- */

typedef struct {
    uint32_t session_gen;
    uint32_t batch_gen;
    int wid;
    uint32_t wgen;
    lv_obj_t * expected_obj;
    int max_dim;
    char url[1024];
    char cache_path[640];
} img_fetch_job_t;

static pthread_mutex_t g_img_mu = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t  g_img_cv = PTHREAD_COND_INITIALIZER;
static bool g_img_worker_started;
static atomic_uint g_img_batch_gen;
static volatile bool g_img_cancel;
static img_fetch_job_t g_img_q[MINIAPP_IMG_Q_CAP];
static int g_img_q_head;
static int g_img_q_tail;
static int g_img_q_count;

static void img_queue_cancel_all(void)
{
    pthread_mutex_lock(&g_img_mu);
    atomic_fetch_add(&g_img_batch_gen, 1u);
    g_img_cancel = true;
    g_img_q_head = g_img_q_tail = g_img_q_count = 0;
    pthread_mutex_unlock(&g_img_mu);
}

static void cache_cleanup_temp_files(const char * dir)
{
    if (!dir || !dir[0]) return;
    DIR * d = opendir(dir);
    if (!d) return;
    struct dirent * e;
    while ((e = readdir(d)) != NULL) {
        size_t len = strlen(e->d_name);
        if ((len > 4 && strcmp(e->d_name + len - 4, ".raw") == 0) ||
            (len > 4 && strcmp(e->d_name + len - 4, ".tmp") == 0)) {
            char full[700];
            snprintf(full, sizeof(full), "%s/%s", dir, e->d_name);
            unlink(full);
        }
    }
    closedir(d);
}

static void apply_rgb565_to_widget(int wid, uint32_t expected_wgen,
                                   lv_obj_t * expected_obj,
                                   const char * png_path, int max_dim)
{
    if (wid < 0 || wid >= MINIAPP_MAX_WIDGETS) return;
    ma_widget_t * w = &g_widgets[wid];
    if (!w->used || !w->obj) return;
    if (expected_wgen && w->wgen != expected_wgen) return;
    if (expected_obj && w->obj != expected_obj) return;
    if (!lv_obj_check_type(w->obj, &lv_image_class)) return;

    uint16_t * px = NULL;
    int iw = 0, ih = 0;
    if (!shelf_image_decode_fit(png_path, max_dim, max_dim, &px, &iw, &ih) || !px || iw <= 0 || ih <= 0) {
        free(px);
        return;
    }
    lv_image_set_src(w->obj, NULL);
    if (w->img_px) {
        lv_image_cache_drop(&w->img_dsc);
        free(w->img_px);
    }
    w->img_px = px;
    memset(&w->img_dsc, 0, sizeof(w->img_dsc));
    w->img_dsc.header.magic = LV_IMAGE_HEADER_MAGIC;
    w->img_dsc.header.cf = LV_COLOR_FORMAT_RGB565;
    w->img_dsc.header.w = (uint32_t) iw;
    w->img_dsc.header.h = (uint32_t) ih;
    w->img_dsc.header.stride = (uint32_t) iw * 2u;
    w->img_dsc.data_size = (uint32_t) iw * (uint32_t) ih * 2u;
    w->img_dsc.data = (const uint8_t *) px;
    lv_image_set_src(w->obj, &w->img_dsc);
    lv_image_set_inner_align(w->obj, LV_IMAGE_ALIGN_COVER);
}

static void img_fetch_done_ui(void * ud)
{
    img_fetch_job_t * j = (img_fetch_job_t *) ud;
    if (g_running &&
        j->session_gen == atomic_load(&g_session_gen) &&
        j->batch_gen == atomic_load(&g_img_batch_gen)) {
        apply_rgb565_to_widget(j->wid, j->wgen, j->expected_obj, j->cache_path, j->max_dim);
    }
    free(j);
}

static void * img_worker_loop(void * arg)
{
    (void) arg;
    (void) nice(10);
    for (;;) {
        img_fetch_job_t job;
        pthread_mutex_lock(&g_img_mu);
        while (g_img_q_count == 0) {
            pthread_cond_wait(&g_img_cv, &g_img_mu);
        }
        job = g_img_q[g_img_q_head];
        g_img_q_head = (g_img_q_head + 1) % MINIAPP_IMG_Q_CAP;
        g_img_q_count--;
        g_img_cancel = false;
        pthread_mutex_unlock(&g_img_mu);

        if (job.session_gen != atomic_load(&g_session_gen) ||
            job.batch_gen != atomic_load(&g_img_batch_gen)) {
            continue;
        }

        /* Cache might have been populated by an earlier job for the same URL. */
        if (access(job.cache_path, R_OK) == 0) {
            img_fetch_job_t * done = (img_fetch_job_t *) malloc(sizeof(*done));
            if (done) { *done = job; lv_async_call(img_fetch_done_ui, done); }
            continue;
        }

        mkdir_p(g_cache_dir);
        char tmp[660];
        snprintf(tmp, sizeof(tmp), "%s.raw", job.cache_path);
        char ct[64] = "";
        bool ok = false;
        if (strstr(job.url, "music.126.net/") && !strchr(job.url, '?')) {
            char small_url[1088];
            int req_dim = job.max_dim <= 120 ? 120 : 320;
            snprintf(small_url, sizeof(small_url), "%s?param=%dy%d", job.url, req_dim, req_dim);
            ok = shelf_http_download(small_url, tmp, 512u * 1024u,
                                     ct, sizeof(ct), NULL, NULL, &g_img_cancel);
        }
        if (!ok && !g_img_cancel &&
            job.session_gen == atomic_load(&g_session_gen) &&
            job.batch_gen == atomic_load(&g_img_batch_gen)) {
            ok = shelf_http_download(job.url, tmp, 2u * 1024u * 1024u,
                                     ct, sizeof(ct), NULL, NULL, &g_img_cancel);
        }
        if (ok && !g_img_cancel &&
            job.session_gen == atomic_load(&g_session_gen) &&
            job.batch_gen == atomic_load(&g_img_batch_gen)) {
            ok = shelf_image_downscale_to_png(tmp, job.cache_path, job.max_dim);
        } else {
            ok = false;
        }
        unlink(tmp);

        if (ok &&
            job.session_gen == atomic_load(&g_session_gen) &&
            job.batch_gen == atomic_load(&g_img_batch_gen)) {
            img_fetch_job_t * done = (img_fetch_job_t *) malloc(sizeof(*done));
            if (done) { *done = job; lv_async_call(img_fetch_done_ui, done); }
        }
    }
    return NULL;
}

static void img_worker_ensure(void)
{
    if (g_img_worker_started) return;
    pthread_t t;
    pthread_attr_t attr;
    pthread_attr_init(&attr);
    pthread_attr_setdetachstate(&attr, PTHREAD_CREATE_DETACHED);
    pthread_attr_setstacksize(&attr, 256u * 1024u);
    if (pthread_create(&t, &attr, img_worker_loop, NULL) == 0)
        g_img_worker_started = true;
    pthread_attr_destroy(&attr);
}

static void widget_set_image_src(int wid, const char * src, int max_dim)
{
    if (wid < 0 || wid >= MINIAPP_MAX_WIDGETS || !g_widgets[wid].used) return;
    if (!src || !src[0]) return;
    if (strncmp(src, "icon:", 5) == 0) {
        shelf_icon_set(g_widgets[wid].obj, src + 5);
        return;
    }
    if (src[0] == '/') {
        apply_rgb565_to_widget(wid, g_widgets[wid].wgen, g_widgets[wid].obj, src, max_dim);
        return;
    }
    if (strncasecmp(src, "http://", 7) != 0 && strncasecmp(src, "https://", 8) != 0)
        return;

    char cache_path[640];
    snprintf(cache_path, sizeof(cache_path), "%s/img_%016llx_%d.png",
             g_cache_dir, (unsigned long long) fnv1a_64(src), max_dim);
    if (access(cache_path, R_OK) == 0) {
        apply_rgb565_to_widget(wid, g_widgets[wid].wgen, g_widgets[wid].obj, cache_path, max_dim);
        return;
    }

    img_worker_ensure();

    pthread_mutex_lock(&g_img_mu);
    if (g_img_q_count < MINIAPP_IMG_Q_CAP) {
        img_fetch_job_t * j = &g_img_q[g_img_q_tail];
        memset(j, 0, sizeof(*j));
        j->session_gen = atomic_load(&g_session_gen);
        j->batch_gen = atomic_load(&g_img_batch_gen);
        j->wid = wid;
        j->wgen = g_widgets[wid].wgen;
        j->expected_obj = g_widgets[wid].obj;
        j->max_dim = max_dim;
        snprintf(j->url, sizeof(j->url), "%s", src);
        snprintf(j->cache_path, sizeof(j->cache_path), "%s", cache_path);
        g_img_q_tail = (g_img_q_tail + 1) % MINIAPP_IMG_Q_CAP;
        g_img_q_count++;
        pthread_cond_signal(&g_img_cv);
    }
    pthread_mutex_unlock(&g_img_mu);
}

/* ---------------- JS Bindings: shelf.ui ---------------- */

static JSValue js_ui_root(JSContext * ctx, JSValueConst this_val, int argc, JSValueConst * argv)
{
    (void) ctx; (void) this_val; (void) argc; (void) argv;
    return JS_NewInt32(ctx, 0);
}

static JSValue js_ui_box(JSContext * ctx, JSValueConst this_val, int argc, JSValueConst * argv)
{
    (void) this_val;
    ma_widget_t * p = argc >= 1 ? widget_get(ctx, argv[0], NULL) : NULL;
    if (!p) return JS_NewInt32(ctx, -1);
    lv_obj_t * o = lv_obj_create(p->obj);
    lv_obj_remove_style_all(o);
    lv_obj_set_size(o, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
    lv_obj_clear_flag(o, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_clear_flag(o, LV_OBJ_FLAG_CLICKABLE);
    int id = widget_alloc(o);
    if (id < 0) { lv_obj_delete(o); return JS_NewInt32(ctx, -1); }
    if (argc >= 2) apply_common_style(ctx, o, argv[1], id);
    return JS_NewInt32(ctx, id);
}

static JSValue js_ui_label(JSContext * ctx, JSValueConst this_val, int argc, JSValueConst * argv)
{
    (void) this_val;
    ma_widget_t * p = argc >= 1 ? widget_get(ctx, argv[0], NULL) : NULL;
    if (!p) return JS_NewInt32(ctx, -1);
    lv_obj_t * o = lv_label_create(p->obj);
    lv_obj_set_style_text_font(o, g_font_18 ? g_font_18 : g_font_14, 0);
    lv_obj_set_style_text_color(o, lv_color_hex(0x1C1B1F), 0);
    int id = widget_alloc(o);
    if (id < 0) { lv_obj_delete(o); return JS_NewInt32(ctx, -1); }
    if (argc >= 2 && JS_IsObject(argv[1])) {
        JSValue tv = JS_GetPropertyStr(ctx, argv[1], "text");
        if (JS_IsString(tv)) {
            const char * s = JS_ToCString(ctx, tv);
            if (s) { lv_label_set_text(o, s); JS_FreeCString(ctx, s); }
        }
        JS_FreeValue(ctx, tv);
        char mbuf[24] = "";
        bool is_dots = false;
        if (js_prop_str(ctx, argv[1], "mode", mbuf, sizeof(mbuf))) {
            if (strcmp(mbuf, "dots") == 0) {
                lv_label_set_long_mode(o, LV_LABEL_LONG_MODE_DOTS);
                is_dots = true;
            }
            else if (strcmp(mbuf, "wrap") == 0) lv_label_set_long_mode(o, LV_LABEL_LONG_MODE_WRAP);
            else if (strcmp(mbuf, "scroll") == 0) lv_label_set_long_mode(o, LV_LABEL_LONG_MODE_SCROLL_CIRCULAR);
        }
        char abuf[24] = "";
        if (js_prop_str(ctx, argv[1], "align", abuf, sizeof(abuf))) {
            if (strcmp(abuf, "center") == 0) lv_obj_set_style_text_align(o, LV_TEXT_ALIGN_CENTER, 0);
            else if (strcmp(abuf, "right") == 0) lv_obj_set_style_text_align(o, LV_TEXT_ALIGN_RIGHT, 0);
        }
        apply_common_style(ctx, o, argv[1], id);
        if (is_dots) {
            int expl_h = 0;
            if (!js_prop_int(ctx, argv[1], "h", &expl_h)) {
                const lv_font_t * f = lv_obj_get_style_text_font(o, LV_PART_MAIN);
                if (f) lv_obj_set_height(o, lv_font_get_line_height(f) + 4);
            }
        }
    }
    return JS_NewInt32(ctx, id);
}

static JSValue js_ui_button(JSContext * ctx, JSValueConst this_val, int argc, JSValueConst * argv)
{
    (void) this_val;
    ma_widget_t * p = argc >= 1 ? widget_get(ctx, argv[0], NULL) : NULL;
    if (!p) return JS_NewInt32(ctx, -1);
    lv_obj_t * o = lv_obj_create(p->obj);
    lv_obj_remove_style_all(o);
    lv_obj_set_size(o, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
    lv_obj_clear_flag(o, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_flag(o, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_ext_click_area(o, 6);
    lv_obj_set_style_bg_color(o, lv_color_hex(0xEC4141), 0);
    lv_obj_set_style_bg_opa(o, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(o, 18, 0);
    lv_obj_set_style_pad_hor(o, 16, 0);
    lv_obj_set_style_pad_ver(o, 8, 0);
    lv_obj_set_flex_flow(o, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(o, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);

    int id = widget_alloc(o);
    if (id < 0) { lv_obj_delete(o); return JS_NewInt32(ctx, -1); }

    lv_obj_t * lbl = lv_label_create(o);
    lv_obj_set_style_text_color(lbl, lv_color_hex(0xFFFFFF), 0);
    lv_obj_set_style_text_font(lbl, g_font_18 ? g_font_18 : g_font_14, 0);
    lv_label_set_text(lbl, "");

    if (argc >= 2 && JS_IsObject(argv[1])) {
        JSValue tv = JS_GetPropertyStr(ctx, argv[1], "text");
        if (JS_IsString(tv)) {
            const char * s = JS_ToCString(ctx, tv);
            if (s) { lv_label_set_text(lbl, s); JS_FreeCString(ctx, s); }
        }
        JS_FreeValue(ctx, tv);
        uint32_t col = 0;
        if (js_prop_color(ctx, argv[1], "color", &col))
            lv_obj_set_style_text_color(lbl, lv_color_hex(col), 0);
        int fs = 0;
        if (js_prop_int(ctx, argv[1], "fontSize", &fs))
            lv_obj_set_style_text_font(lbl, font_for_size(fs), 0);
        apply_common_style(ctx, o, argv[1], id);
    }
    return JS_NewInt32(ctx, id);
}

static JSValue js_ui_image(JSContext * ctx, JSValueConst this_val, int argc, JSValueConst * argv)
{
    (void) this_val;
    ma_widget_t * p = argc >= 1 ? widget_get(ctx, argv[0], NULL) : NULL;
    if (!p) return JS_NewInt32(ctx, -1);

    char src[1024] = "";
    int max_dim = 120;
    uint32_t tint = 0;
    bool has_tint = false;
    if (argc >= 2 && JS_IsObject(argv[1])) {
        js_prop_str(ctx, argv[1], "src", src, sizeof(src));
        js_prop_int(ctx, argv[1], "thumbSize", &max_dim);
        if (max_dim < 40) max_dim = 40;
        if (max_dim > 360) max_dim = 360;
        has_tint = js_prop_color(ctx, argv[1], "tint", &tint);
    }

    lv_obj_t * o;
    bool is_icon = (strncmp(src, "icon:", 5) == 0);
    if (is_icon) {
        o = shelf_icon_create(p->obj, src + 5, 0, 0, 24);
    } else {
        o = lv_image_create(p->obj);
        lv_obj_clear_flag(o, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_set_style_bg_color(o, lv_color_hex(0x2A2A32), 0);
        lv_obj_set_style_bg_opa(o, LV_OPA_COVER, 0);
        lv_obj_set_style_clip_corner(o, true, 0);
    }
    int id = widget_alloc(o);
    if (id < 0) { lv_obj_delete(o); return JS_NewInt32(ctx, -1); }
    g_widgets[id].is_icon = is_icon;

    if (argc >= 2) apply_common_style(ctx, o, argv[1], id);
    if (has_tint) {
        lv_obj_set_style_image_recolor(o, lv_color_hex(tint), 0);
        lv_obj_set_style_image_recolor_opa(o, LV_OPA_COVER, 0);
    }
    if (!is_icon && src[0]) widget_set_image_src(id, src, max_dim);
    return JS_NewInt32(ctx, id);
}

static JSValue js_ui_input(JSContext * ctx, JSValueConst this_val, int argc, JSValueConst * argv)
{
    (void) this_val;
    ma_widget_t * p = argc >= 1 ? widget_get(ctx, argv[0], NULL) : NULL;
    if (!p) return JS_NewInt32(ctx, -1);

    lv_obj_t * ta = lv_textarea_create(p->obj);
    lv_textarea_set_one_line(ta, true);
    lv_obj_set_style_text_font(ta, g_font_18 ? g_font_18 : g_font_14, 0);
    lv_obj_set_style_bg_color(ta, lv_color_hex(0xF3F3F6), 0);
    lv_obj_set_style_bg_opa(ta, LV_OPA_COVER, 0);
    lv_obj_set_style_text_color(ta, lv_color_hex(0x1C1B1F), 0);
    lv_obj_set_style_radius(ta, 18, 0);
    lv_obj_set_style_border_width(ta, 0, 0);
    lv_obj_set_style_pad_hor(ta, 14, 0);
    lv_obj_set_style_pad_ver(ta, 10, 0);
    shelf_ime_attach(ta);

    int id = widget_alloc(ta);
    if (id < 0) { lv_obj_delete(ta); return JS_NewInt32(ctx, -1); }

    if (argc >= 2 && JS_IsObject(argv[1])) {
        char buf[256];
        if (js_prop_str(ctx, argv[1], "placeholder", buf, sizeof(buf)))
            lv_textarea_set_placeholder_text(ta, buf);
        if (js_prop_str(ctx, argv[1], "text", buf, sizeof(buf)))
            lv_textarea_set_text(ta, buf);
        JSValue cb = JS_GetPropertyStr(ctx, argv[1], "onSubmit");
        if (JS_IsFunction(ctx, cb)) {
            g_widgets[id].on_submit = cb;
            lv_obj_add_event_cb(ta, widget_submit_cb, LV_EVENT_READY, (void *) (intptr_t) id);
        } else {
            JS_FreeValue(ctx, cb);
        }
        apply_common_style(ctx, ta, argv[1], id);
    }
    return JS_NewInt32(ctx, id);
}

static JSValue js_ui_qrcode(JSContext * ctx, JSValueConst this_val, int argc, JSValueConst * argv)
{
    (void) this_val;
    ma_widget_t * p = argc >= 1 ? widget_get(ctx, argv[0], NULL) : NULL;
    if (!p) return JS_NewInt32(ctx, -1);

    int sz = 220;
    uint32_t dark = 0x111111, light = 0xFFFFFF;
    char data[1024] = "";
    if (argc >= 2 && JS_IsObject(argv[1])) {
        js_prop_int(ctx, argv[1], "size", &sz);
        js_prop_color(ctx, argv[1], "darkColor", &dark);
        js_prop_color(ctx, argv[1], "lightColor", &light);
        js_prop_str(ctx, argv[1], "data", data, sizeof(data));
    }
    if (sz < 80) sz = 80;
    if (sz > 360) sz = 360;

    lv_obj_t * qr = lv_qrcode_create(p->obj);
    lv_qrcode_set_size(qr, sz);
    lv_qrcode_set_dark_color(qr, lv_color_hex(dark));
    lv_qrcode_set_light_color(qr, lv_color_hex(light));
    if (data[0]) lv_qrcode_update(qr, data, (uint32_t) strlen(data));

    int id = widget_alloc(qr);
    if (id < 0) { lv_obj_delete(qr); return JS_NewInt32(ctx, -1); }
    g_widgets[id].is_qr = true;
    if (argc >= 2) apply_common_style(ctx, qr, argv[1], id);
    return JS_NewInt32(ctx, id);
}

static JSValue js_ui_spinner(JSContext * ctx, JSValueConst this_val, int argc, JSValueConst * argv)
{
    (void) this_val;
    ma_widget_t * p = argc >= 1 ? widget_get(ctx, argv[0], NULL) : NULL;
    if (!p) return JS_NewInt32(ctx, -1);
    lv_obj_t * sp = lv_spinner_create(p->obj);
    lv_spinner_set_anim_params(sp, 900, 240);
    lv_obj_set_size(sp, 36, 36);
    lv_obj_set_style_arc_width(sp, 4, LV_PART_MAIN);
    lv_obj_set_style_arc_width(sp, 4, LV_PART_INDICATOR);
    lv_obj_set_style_arc_color(sp, lv_color_hex(0x3A3A44), LV_PART_MAIN);
    lv_obj_set_style_arc_color(sp, lv_color_hex(0xEC4141), LV_PART_INDICATOR);
    int id = widget_alloc(sp);
    if (id < 0) { lv_obj_delete(sp); return JS_NewInt32(ctx, -1); }
    if (argc >= 2 && JS_IsObject(argv[1])) {
        uint32_t col = 0;
        if (js_prop_color(ctx, argv[1], "color", &col))
            lv_obj_set_style_arc_color(sp, lv_color_hex(col), LV_PART_INDICATOR);
        int sz = 0;
        if (js_prop_int(ctx, argv[1], "size", &sz) && sz > 10)
            lv_obj_set_size(sp, sz, sz);
        apply_common_style(ctx, sp, argv[1], id);
    }
    return JS_NewInt32(ctx, id);
}

static JSValue js_ui_clear(JSContext * ctx, JSValueConst this_val, int argc, JSValueConst * argv)
{
    (void) this_val;
    int id = -1;
    ma_widget_t * w = argc >= 1 ? widget_get(ctx, argv[0], &id) : NULL;
    if (w) {
        bool big_clear = (id == 0 || lv_obj_get_child_count(w->obj) > 3);
        if (big_clear) img_queue_cancel_all();
        lv_obj_clean(w->obj);
        if (big_clear && g_rt) JS_RunGC(g_rt);
    }
    return JS_UNDEFINED;
}

static JSValue js_ui_remove(JSContext * ctx, JSValueConst this_val, int argc, JSValueConst * argv)
{
    (void) this_val;
    int id = -1;
    ma_widget_t * w = argc >= 1 ? widget_get(ctx, argv[0], &id) : NULL;
    if (w && id > 0) lv_obj_delete(w->obj);
    return JS_UNDEFINED;
}

static JSValue js_ui_set_text(JSContext * ctx, JSValueConst this_val, int argc, JSValueConst * argv)
{
    (void) this_val;
    ma_widget_t * w = argc >= 2 ? widget_get(ctx, argv[0], NULL) : NULL;
    if (!w) return JS_UNDEFINED;
    const char * s = JS_ToCString(ctx, argv[1]);
    if (!s) return JS_UNDEFINED;
    if (lv_obj_check_type(w->obj, &lv_label_class)) {
        lv_label_set_text(w->obj, s);
    } else if (lv_obj_check_type(w->obj, &lv_textarea_class)) {
        lv_textarea_set_text(w->obj, s);
    } else if (lv_obj_get_child_count(w->obj) > 0) {
        lv_obj_t * c0 = lv_obj_get_child(w->obj, 0);
        if (c0 && lv_obj_check_type(c0, &lv_label_class)) lv_label_set_text(c0, s);
    }
    JS_FreeCString(ctx, s);
    return JS_UNDEFINED;
}

static JSValue js_ui_get_text(JSContext * ctx, JSValueConst this_val, int argc, JSValueConst * argv)
{
    (void) this_val;
    ma_widget_t * w = argc >= 1 ? widget_get(ctx, argv[0], NULL) : NULL;
    if (!w) return JS_NewString(ctx, "");
    if (lv_obj_check_type(w->obj, &lv_textarea_class)) {
        const char * t = lv_textarea_get_text(w->obj);
        return JS_NewString(ctx, t ? t : "");
    }
    if (lv_obj_check_type(w->obj, &lv_label_class)) {
        const char * t = lv_label_get_text(w->obj);
        return JS_NewString(ctx, t ? t : "");
    }
    return JS_NewString(ctx, "");
}

static JSValue js_ui_set_src(JSContext * ctx, JSValueConst this_val, int argc, JSValueConst * argv)
{
    (void) this_val;
    int id = -1;
    ma_widget_t * w = argc >= 2 ? widget_get(ctx, argv[0], &id) : NULL;
    if (!w) return JS_UNDEFINED;
    const char * s = JS_ToCString(ctx, argv[1]);
    if (!s) return JS_UNDEFINED;
    if (w->is_qr) {
        lv_qrcode_update(w->obj, s, (uint32_t) strlen(s));
    } else {
        int dim = 120;
        if (argc >= 3 && JS_IsNumber(argv[2])) {
            int32_t d = 120; JS_ToInt32(ctx, &d, argv[2]);
            if (d >= 40 && d <= 360) dim = d;
        }
        widget_set_image_src(id, s, dim);
    }
    JS_FreeCString(ctx, s);
    return JS_UNDEFINED;
}

static JSValue js_ui_set_style(JSContext * ctx, JSValueConst this_val, int argc, JSValueConst * argv)
{
    (void) this_val;
    int id = -1;
    ma_widget_t * w = argc >= 2 ? widget_get(ctx, argv[0], &id) : NULL;
    if (w) {
        apply_common_style(ctx, w->obj, argv[1], id);
        if (JS_IsObject(argv[1]) && !lv_obj_check_type(w->obj, &lv_label_class) &&
            lv_obj_get_child_count(w->obj) == 1) {
            lv_obj_t * c0 = lv_obj_get_child(w->obj, 0);
            if (c0 && lv_obj_check_type(c0, &lv_label_class)) {
                uint32_t col = 0;
                if (js_prop_color(ctx, argv[1], "color", &col))
                    lv_obj_set_style_text_color(c0, lv_color_hex(col), 0);
                int fs = 0;
                if (js_prop_int(ctx, argv[1], "fontSize", &fs))
                    lv_obj_set_style_text_font(c0, font_for_size(fs), 0);
            }
        }
    }
    return JS_UNDEFINED;
}

static JSValue js_ui_toast(JSContext * ctx, JSValueConst this_val, int argc, JSValueConst * argv)
{
    (void) this_val;
    if (argc < 1) return JS_UNDEFINED;
    const char * s = JS_ToCString(ctx, argv[0]);
    int32_t ms = 1800;
    if (argc >= 2 && JS_IsNumber(argv[1])) JS_ToInt32(ctx, &ms, argv[1]);
    if (s) {
        shelf_ui_toast_from(g_cur_app.id, s, (uint32_t) (ms > 0 ? ms : 1800));
        JS_FreeCString(ctx, s);
    }
    return JS_UNDEFINED;
}

/* ---------------- JS Bindings: shelf.http ---------------- */

typedef struct {
    uint32_t gen;
    uint32_t req_id;
    int slot;
    char method[16];
    char url[1024];
    char * hdrs[16];
    int nhdrs;
    char * body;
    size_t body_len;
    int timeout_ms;
    /* Response */
    bool ok;
    int status;
    char * resp_body;
    size_t resp_len;
    char cookies[8192];
} http_job_t;

static pthread_mutex_t g_http_lim_mu = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t  g_http_lim_cv = PTHREAD_COND_INITIALIZER;
static int g_http_active_threads;

static void http_job_done_ui(void * ud)
{
    http_job_t * j = (http_job_t *) ud;
    JSValue cb = JS_UNDEFINED;
    if (j->slot >= 0 && j->slot < MINIAPP_MAX_HTTP &&
        g_http_slots[j->slot].used &&
        g_http_slots[j->slot].req_id == j->req_id &&
        g_http_slots[j->slot].gen == j->gen) {
        cb = g_http_slots[j->slot].cb;
        g_http_slots[j->slot].cb = JS_UNDEFINED;
        g_http_slots[j->slot].used = false;
    }

    if (g_running && g_ctx &&
        j->gen == atomic_load(&g_session_gen) &&
        JS_IsFunction(g_ctx, cb)) {
        JSValue res = JS_NewObject(g_ctx);
        JS_SetPropertyStr(g_ctx, res, "ok", JS_NewBool(g_ctx, j->ok));
        JS_SetPropertyStr(g_ctx, res, "status", JS_NewInt32(g_ctx, j->status));
        JS_SetPropertyStr(g_ctx, res, "body",
                          JS_NewStringLen(g_ctx, j->resp_body ? j->resp_body : "", j->resp_len));
        JS_SetPropertyStr(g_ctx, res, "cookies", JS_NewString(g_ctx, j->cookies));
        JSValue r = JS_Call(g_ctx, cb, JS_UNDEFINED, 1, &res);
        JS_FreeValue(g_ctx, res);
        if (JS_IsException(r)) js_log_exception(g_ctx);
        JS_FreeValue(g_ctx, r);
    }
    if (g_ctx && !JS_IsUndefined(cb))
        JS_FreeValue(g_ctx, cb);
    for (int i = 0; i < j->nhdrs; i++) free(j->hdrs[i]);
    free(j->body);
    free(j->resp_body);
    free(j);
}

static void * http_job_thread(void * arg)
{
    http_job_t * j = (http_job_t *) arg;
    (void) nice(5);

    pthread_mutex_lock(&g_http_lim_mu);
    while (g_http_active_threads >= 2) {
        pthread_cond_wait(&g_http_lim_cv, &g_http_lim_mu);
    }
    g_http_active_threads++;
    pthread_mutex_unlock(&g_http_lim_mu);

    if (j->gen == atomic_load(&g_session_gen)) {
        const char * hdr_ptrs[17];
        for (int i = 0; i < j->nhdrs && i < 16; i++) hdr_ptrs[i] = j->hdrs[i];
        hdr_ptrs[j->nhdrs] = NULL;
        j->ok = shelf_http_call(j->method, j->url, j->nhdrs ? hdr_ptrs : NULL,
                                j->body, j->body_len, j->timeout_ms,
                                1024u * 1024u, &j->status,
                                &j->resp_body, &j->resp_len,
                                j->cookies, sizeof(j->cookies));
    }

    pthread_mutex_lock(&g_http_lim_mu);
    g_http_active_threads--;
    pthread_cond_signal(&g_http_lim_cv);
    pthread_mutex_unlock(&g_http_lim_mu);

    lv_async_call(http_job_done_ui, j);
    return NULL;
}

static JSValue js_http_request(JSContext * ctx, JSValueConst this_val, int argc, JSValueConst * argv)
{
    (void) this_val;
    if (argc < 2 || !JS_IsObject(argv[0]) || !JS_IsFunction(ctx, argv[1]))
        return JS_NewBool(ctx, false);

    int slot = -1;
    for (int i = 0; i < MINIAPP_MAX_HTTP; i++) {
        if (!g_http_slots[i].used) { slot = i; break; }
    }
    if (slot < 0) return JS_NewBool(ctx, false);

    http_job_t * j = (http_job_t *) calloc(1, sizeof(*j));
    if (!j) return JS_NewBool(ctx, false);
    j->gen = atomic_load(&g_session_gen);
    j->req_id = ++g_next_http_id;
    j->slot = slot;
    snprintf(j->method, sizeof(j->method), "GET");
    j->timeout_ms = 12000;

    js_prop_str(ctx, argv[0], "method", j->method, sizeof(j->method));
    if (!js_prop_str(ctx, argv[0], "url", j->url, sizeof(j->url)) || !j->url[0]) {
        free(j);
        return JS_NewBool(ctx, false);
    }
    js_prop_int(ctx, argv[0], "timeout", &j->timeout_ms);

    JSValue bv = JS_GetPropertyStr(ctx, argv[0], "body");
    if (JS_IsString(bv)) {
        size_t bl = 0;
        const char * bs = JS_ToCStringLen(ctx, &bl, bv);
        if (bs && bl > 0) {
            j->body = (char *) malloc(bl + 1);
            if (j->body) { memcpy(j->body, bs, bl); j->body[bl] = '\0'; j->body_len = bl; }
        }
        if (bs) JS_FreeCString(ctx, bs);
    }
    JS_FreeValue(ctx, bv);

    JSValue hv = JS_GetPropertyStr(ctx, argv[0], "headers");
    if (JS_IsObject(hv)) {
        JSPropertyEnum * props = NULL;
        uint32_t plen = 0;
        if (JS_GetOwnPropertyNames(ctx, &props, &plen, hv, JS_GPN_STRING_MASK | JS_GPN_ENUM_ONLY) == 0) {
            for (uint32_t i = 0; i < plen && j->nhdrs < 16; i++) {
                const char * k = JS_AtomToCString(ctx, props[i].atom);
                JSValue val = JS_GetProperty(ctx, hv, props[i].atom);
                const char * vs = JS_ToCString(ctx, val);
                if (k && vs) {
                    size_t ln = strlen(k) + strlen(vs) + 4;
                    char * line = (char *) malloc(ln);
                    if (line) {
                        snprintf(line, ln, "%s: %s", k, vs);
                        j->hdrs[j->nhdrs++] = line;
                    }
                }
                if (k) JS_FreeCString(ctx, k);
                if (vs) JS_FreeCString(ctx, vs);
                JS_FreeValue(ctx, val);
                JS_FreeAtom(ctx, props[i].atom);
            }
            js_free(ctx, props);
        }
    }
    JS_FreeValue(ctx, hv);

    g_http_slots[slot].used = true;
    g_http_slots[slot].req_id = j->req_id;
    g_http_slots[slot].gen = j->gen;
    g_http_slots[slot].cb = JS_DupValue(ctx, argv[1]);

    pthread_t t;
    pthread_attr_t attr;
    pthread_attr_init(&attr);
    pthread_attr_setdetachstate(&attr, PTHREAD_CREATE_DETACHED);
    pthread_attr_setstacksize(&attr, 256u * 1024u);
    if (pthread_create(&t, &attr, http_job_thread, j) != 0) {
        JS_FreeValue(ctx, g_http_slots[slot].cb);
        g_http_slots[slot].cb = JS_UNDEFINED;
        g_http_slots[slot].used = false;
        for (int i = 0; i < j->nhdrs; i++) free(j->hdrs[i]);
        free(j->body);
        free(j);
        pthread_attr_destroy(&attr);
        return JS_NewBool(ctx, false);
    }
    pthread_attr_destroy(&attr);
    return JS_NewBool(ctx, true);
}

/* ---------------- JS Bindings: shelf.storage & shelf.persist ---------------- */

static bool storage_key_path(const char * key, char * out, size_t cap)
{
    if (!key || !key[0] || strlen(key) > 48) return false;
    for (const char * p = key; *p; p++) {
        if (!(isalnum((unsigned char) *p) || *p == '_' || *p == '-' || *p == '.'))
            return false;
    }
    if (strstr(key, "..")) return false;
    snprintf(out, cap, "%s/kv_%s.dat", g_data_dir, key);
    return true;
}

static JSValue js_storage_get(JSContext * ctx, JSValueConst this_val, int argc, JSValueConst * argv)
{
    (void) this_val;
    if (argc < 1) return JS_NULL;
    const char * key = JS_ToCString(ctx, argv[0]);
    char path[640];
    bool ok = key && storage_key_path(key, path, sizeof(path));
    if (key) JS_FreeCString(ctx, key);
    if (!ok) return JS_NULL;
    FILE * f = fopen(path, "rb");
    if (!f) return JS_NULL;
    fseek(f, 0, SEEK_END);
    long sz = ftell(f);
    if (sz < 0 || sz > 512 * 1024) { fclose(f); return JS_NULL; }
    fseek(f, 0, SEEK_SET);
    char * buf = (char *) malloc((size_t) sz + 1);
    if (!buf) { fclose(f); return JS_NULL; }
    size_t got = fread(buf, 1, (size_t) sz, f);
    fclose(f);
    buf[got] = '\0';
    JSValue v = JS_NewStringLen(ctx, buf, got);
    free(buf);
    return v;
}

static JSValue js_storage_set(JSContext * ctx, JSValueConst this_val, int argc, JSValueConst * argv)
{
    (void) this_val;
    if (argc < 2) return JS_NewBool(ctx, false);
    const char * key = JS_ToCString(ctx, argv[0]);
    char path[640], tmp[650];
    bool ok = key && storage_key_path(key, path, sizeof(path));
    if (key) JS_FreeCString(ctx, key);
    if (!ok) return JS_NewBool(ctx, false);
    mkdir_p(g_data_dir);
    size_t vlen = 0;
    const char * val = JS_ToCStringLen(ctx, &vlen, argv[1]);
    if (!val) return JS_NewBool(ctx, false);
    snprintf(tmp, sizeof(tmp), "%s.tmp", path);
    FILE * f = fopen(tmp, "wb");
    bool wrote = false;
    if (f) {
        wrote = (fwrite(val, 1, vlen, f) == vlen);
        if (fclose(f) != 0) wrote = false;
    }
    JS_FreeCString(ctx, val);
    if (!wrote || rename(tmp, path) != 0) { remove(tmp); return JS_NewBool(ctx, false); }
    return JS_NewBool(ctx, true);
}

static JSValue js_storage_remove(JSContext * ctx, JSValueConst this_val, int argc, JSValueConst * argv)
{
    (void) this_val;
    if (argc < 1) return JS_UNDEFINED;
    const char * key = JS_ToCString(ctx, argv[0]);
    char path[640];
    if (key && storage_key_path(key, path, sizeof(path))) unlink(path);
    if (key) JS_FreeCString(ctx, key);
    return JS_UNDEFINED;
}

static JSValue js_persist_register_cache(JSContext * ctx, JSValueConst this_val, int argc, JSValueConst * argv)
{
    (void) this_val;
    char id[48] = "cache", title[65] = "图片与曲库缓存", unit[16] = "项", note[256] = "";
    int lmin = 20, lmax = 500, ldef = 150;
    if (argc >= 1 && JS_IsObject(argv[0])) {
        js_prop_str(ctx, argv[0], "id", id, sizeof(id));
        js_prop_str(ctx, argv[0], "title", title, sizeof(title));
        js_prop_str(ctx, argv[0], "unit", unit, sizeof(unit));
        js_prop_str(ctx, argv[0], "note", note, sizeof(note));
        js_prop_int(ctx, argv[0], "limitMin", &lmin);
        js_prop_int(ctx, argv[0], "limitMax", &lmax);
        js_prop_int(ctx, argv[0], "defaultLimit", &ldef);
    }
    mkdir_p(g_cache_dir);
    bool ok = shelf_persist_register_dir_cache(g_cur_app.id, g_cur_app.name,
                                               id, title, g_cache_dir,
                                               lmin, lmax, ldef, unit, note);
    return JS_NewBool(ctx, ok);
}

/* ---------------- JS Bindings: shelf.media ---------------- */

static JSValue js_media_play_queue(JSContext * ctx, JSValueConst this_val, int argc, JSValueConst * argv)
{
    (void) this_val;
    if (argc < 1 || !JS_IsArray(argv[0])) return JS_NewBool(ctx, false);
    JSValue lenv = JS_GetPropertyStr(ctx, argv[0], "length");
    uint32_t len = 0;
    JS_ToUint32(ctx, &len, lenv);
    JS_FreeValue(ctx, lenv);
    if (len == 0) return JS_NewBool(ctx, false);
    if (len > 128) len = 128;

    int32_t start_idx = 0;
    if (argc >= 2 && JS_IsNumber(argv[1])) JS_ToInt32(ctx, &start_idx, argv[1]);

    char badge[32];
    snprintf(badge, sizeof(badge), "%s", g_cur_app.name);
    uint32_t badge_col = g_cur_app.color ? g_cur_app.color : 0xEC4141;
    char cookie[2048] = "", api_base[256] = "", quality[32] = "exhigh";
    if (argc >= 3 && JS_IsObject(argv[2])) {
        js_prop_str(ctx, argv[2], "badge", badge, sizeof(badge));
        js_prop_color(ctx, argv[2], "badgeColor", &badge_col);
        js_prop_str(ctx, argv[2], "cookie", cookie, sizeof(cookie));
        js_prop_str(ctx, argv[2], "apiBase", api_base, sizeof(api_base));
        js_prop_str(ctx, argv[2], "quality", quality, sizeof(quality));
    }

    shelf_media_track_t * list = (shelf_media_track_t *) calloc(len, sizeof(*list));
    if (!list) return JS_NewBool(ctx, false);
    int count = 0;
    for (uint32_t i = 0; i < len; i++) {
        JSValue it = JS_GetPropertyUint32(ctx, argv[0], i);
        if (JS_IsObject(it)) {
            shelf_media_track_t * tr = &list[count];
            js_prop_str(ctx, it, "id", tr->id, sizeof(tr->id));
            js_prop_str(ctx, it, "title", tr->title, sizeof(tr->title));
            js_prop_str(ctx, it, "artist", tr->artist, sizeof(tr->artist));
            js_prop_str(ctx, it, "album", tr->album, sizeof(tr->album));
            js_prop_str(ctx, it, "format", tr->format, sizeof(tr->format));
            js_prop_str(ctx, it, "streamUrl", tr->stream_url, sizeof(tr->stream_url));
            js_prop_str(ctx, it, "coverUrl", tr->cover_url, sizeof(tr->cover_url));
            js_prop_str(ctx, it, "lyricUrl", tr->lyric_url, sizeof(tr->lyric_url));
            int dms = 0;
            if (js_prop_int(ctx, it, "durationMs", &dms) && dms > 0)
                tr->duration_ms = (uint64_t) dms;
            if (tr->stream_url[0]) count++;
        }
        JS_FreeValue(ctx, it);
    }

    bool ok = false;
    if (count > 0) {
        ok = shelf_media_play_queue(g_cur_app.id, badge, badge_col, list, count,
                                    start_idx, cookie, api_base, quality);
    }
    free(list);
    return JS_NewBool(ctx, ok);
}

static JSValue js_media_toggle(JSContext * ctx, JSValueConst this_val, int argc, JSValueConst * argv)
{
    (void) ctx; (void) this_val; (void) argc; (void) argv;
    shelf_media_toggle_pause();
    return JS_UNDEFINED;
}

static JSValue js_media_next(JSContext * ctx, JSValueConst this_val, int argc, JSValueConst * argv)
{
    (void) ctx; (void) this_val; (void) argc; (void) argv;
    shelf_media_next();
    return JS_UNDEFINED;
}

static JSValue js_media_prev(JSContext * ctx, JSValueConst this_val, int argc, JSValueConst * argv)
{
    (void) ctx; (void) this_val; (void) argc; (void) argv;
    shelf_media_prev();
    return JS_UNDEFINED;
}

static JSValue js_media_stop(JSContext * ctx, JSValueConst this_val, int argc, JSValueConst * argv)
{
    (void) ctx; (void) this_val; (void) argc; (void) argv;
    shelf_media_suspend_audio();
    return JS_UNDEFINED;
}

static void open_wps_async_cb(void * ud)
{
    (void) ud;
    shelf_ui_open_wps_overlay();
}

static JSValue js_media_open_wps(JSContext * ctx, JSValueConst this_val, int argc, JSValueConst * argv)
{
    (void) ctx; (void) this_val; (void) argc; (void) argv;
    lv_async_call(open_wps_async_cb, NULL);
    return JS_UNDEFINED;
}

static JSValue js_media_get_state(JSContext * ctx, JSValueConst this_val, int argc, JSValueConst * argv)
{
    (void) this_val; (void) argc; (void) argv;
    shelf_media_state_t st;
    shelf_media_get_state(&st);
    JSValue o = JS_NewObject(ctx);
    JS_SetPropertyStr(ctx, o, "active", JS_NewBool(ctx, st.active));
    JS_SetPropertyStr(ctx, o, "playing", JS_NewBool(ctx, st.playing));
    JS_SetPropertyStr(ctx, o, "paused", JS_NewBool(ctx, st.paused));
    JS_SetPropertyStr(ctx, o, "buffering", JS_NewBool(ctx, st.buffering));
    JS_SetPropertyStr(ctx, o, "appId", JS_NewString(ctx, st.app_id));
    JS_SetPropertyStr(ctx, o, "title", JS_NewString(ctx, st.title));
    JS_SetPropertyStr(ctx, o, "artist", JS_NewString(ctx, st.artist));
    JS_SetPropertyStr(ctx, o, "album", JS_NewString(ctx, st.album));
    JS_SetPropertyStr(ctx, o, "format", JS_NewString(ctx, st.format));
    JS_SetPropertyStr(ctx, o, "posMs", JS_NewFloat64(ctx, (double) st.position_ms));
    JS_SetPropertyStr(ctx, o, "durMs", JS_NewFloat64(ctx, (double) st.duration_ms));
    JS_SetPropertyStr(ctx, o, "queueIndex", JS_NewInt32(ctx, st.queue_index));
    JS_SetPropertyStr(ctx, o, "queueCount", JS_NewInt32(ctx, st.queue_count));
    return o;
}

/* ---------------- JS Bindings: shelf.notify / shelf.widget / shelf.cc ---------------- */

#define MINIAPP_MAX_CC_CBS 8
typedef struct {
    bool used;
    char tile_id[33];
    JSValue cb;
} ma_cc_cb_t;

static ma_cc_cb_t g_cc_cbs[MINIAPP_MAX_CC_CBS];

static bool miniapp_cc_live_handler(const char * app_id, const char * tile_id, bool new_active)
{
    if (!g_running || !g_ctx || !app_id || !tile_id) return false;
    if (strcmp(app_id, g_cur_app.id) != 0) return false;
    for (int i = 0; i < MINIAPP_MAX_CC_CBS; i++) {
        if (g_cc_cbs[i].used && strcmp(g_cc_cbs[i].tile_id, tile_id) == 0 &&
            JS_IsFunction(g_ctx, g_cc_cbs[i].cb)) {
            JSValue fn = JS_DupValue(g_ctx, g_cc_cbs[i].cb);
            JSValue arg = JS_NewBool(g_ctx, new_active);
            JSValue r = JS_Call(g_ctx, fn, JS_UNDEFINED, 1, &arg);
            JS_FreeValue(g_ctx, arg);
            JS_FreeValue(g_ctx, fn);
            if (JS_IsException(r)) js_log_exception(g_ctx);
            JS_FreeValue(g_ctx, r);
            return true;
        }
    }
    return false;
}

static JSValue js_notify_post(JSContext * ctx, JSValueConst this_val, int argc, JSValueConst * argv)
{
    (void) this_val;
    if (argc < 1 || !JS_IsObject(argv[0])) return JS_NewBool(ctx, false);
    char key[61] = "", title[128] = "", body[512] = "";
    int priority = 1;
    js_prop_str(ctx, argv[0], "key", key, sizeof(key));
    js_prop_str(ctx, argv[0], "title", title, sizeof(title));
    js_prop_str(ctx, argv[0], "body", body, sizeof(body));
    js_prop_int(ctx, argv[0], "priority", &priority);
    if (!title[0] && !body[0]) return JS_NewBool(ctx, false);
    bool ok = shelf_notify_post(g_cur_app.id, key[0] ? key : NULL,
                                title[0] ? title : g_cur_app.name, body, priority);
    return JS_NewBool(ctx, ok);
}

static JSValue js_notify_cancel(JSContext * ctx, JSValueConst this_val, int argc, JSValueConst * argv)
{
    (void) this_val;
    if (argc < 1) return JS_NewBool(ctx, false);
    const char * key = JS_ToCString(ctx, argv[0]);
    if (!key) return JS_NewBool(ctx, false);
    bool ok = shelf_notify_cancel(g_cur_app.id, key);
    JS_FreeCString(ctx, key);
    return JS_NewBool(ctx, ok);
}

static JSValue js_notify_cancel_all(JSContext * ctx, JSValueConst this_val, int argc, JSValueConst * argv)
{
    (void) this_val; (void) argc; (void) argv;
    return JS_NewBool(ctx, shelf_notify_cancel_all(g_cur_app.id));
}

typedef struct {
    char app_id[33];
    char widget_id[33];
    char url[1024];
    char dest[256];
} wcov_job_t;

static void wcov_done_ui(void * ud)
{
    wcov_job_t * j = (wcov_job_t *) ud;
    if (!j) return;
    lv_image_cache_drop(NULL);
    shelf_ext_widget_set_style_cover(j->app_id, j->widget_id, "cover", j->dest);
    shelf_log("miniapp: updated widget cover %s:%s -> %s", j->app_id, j->widget_id, j->dest);
    free(j);
}

static void * wcov_thread(void * arg)
{
    wcov_job_t * j = (wcov_job_t *) arg;
    (void) nice(5);

    char dir[256];
    shelf_path(dir, sizeof(dir), "/data/widget_covers");
    mkdir_p(dir);

    char raw_path[300], tmp_png[300];
    snprintf(raw_path, sizeof(raw_path), "%s.raw", j->dest);
    snprintf(tmp_png, sizeof(tmp_png), "%s.tmp.png", j->dest);

    char ct[64] = "";
    bool ok = false;
    if (strstr(j->url, "music.126.net/") && !strchr(j->url, '?')) {
        char small_url[1088];
        snprintf(small_url, sizeof(small_url), "%s?param=240y240", j->url);
        ok = shelf_http_download(small_url, raw_path, 512u * 1024u,
                                 ct, sizeof(ct), NULL, NULL, NULL);
    }
    if (!ok) {
        ok = shelf_http_download(j->url, raw_path, 2u * 1024u * 1024u,
                                 ct, sizeof(ct), NULL, NULL, NULL);
    }
    if (ok) {
        ok = shelf_image_downscale_to_png(raw_path, tmp_png, 240);
    }
    unlink(raw_path);
    if (ok && rename(tmp_png, j->dest) == 0) {
        lv_async_call(wcov_done_ui, j);
        return NULL;
    }
    unlink(tmp_png);
    free(j);
    return NULL;
}

static void widget_cover_fetch_async(const char * app_id, const char * widget_id, const char * url)
{
    if (!app_id || !app_id[0] || !widget_id || !widget_id[0] || !url || !url[0]) return;
    if (strncmp(url, "http://", 7) != 0 && strncmp(url, "https://", 8) != 0) return;

    wcov_job_t * j = (wcov_job_t *) calloc(1, sizeof(*j));
    if (!j) return;
    snprintf(j->app_id, sizeof(j->app_id), "%s", app_id);
    snprintf(j->widget_id, sizeof(j->widget_id), "%s", widget_id);
    snprintf(j->url, sizeof(j->url), "%s", url);
    char rel[128];
    snprintf(rel, sizeof(rel), "/data/widget_covers/%s_%s.png", app_id, widget_id);
    shelf_path(j->dest, sizeof(j->dest), rel);

    pthread_t t;
    pthread_attr_t attr;
    pthread_attr_init(&attr);
    pthread_attr_setdetachstate(&attr, PTHREAD_CREATE_DETACHED);
    pthread_attr_setstacksize(&attr, 256u * 1024u);
    if (pthread_create(&t, &attr, wcov_thread, j) != 0) {
        free(j);
    }
    pthread_attr_destroy(&attr);
}

static JSValue js_widget_register(JSContext * ctx, JSValueConst this_val, int argc, JSValueConst * argv)
{
    (void) this_val;
    if (argc < 1 || !JS_IsObject(argv[0])) return JS_NewBool(ctx, false);
    char id[33] = "main", name[64] = "", title[96] = "", subtitle[128] = "", badge[32] = "", icon[32] = "inventory_2";
    char style[16] = "", cover_url[1024] = "";
    int cols = 4, rows = 2, progress = -1;
    uint32_t bg_col = g_cur_app.color ? g_cur_app.color : 0x3A2E5C;
    uint32_t ac_col = 0xE8DEF8;
    js_prop_str(ctx, argv[0], "id", id, sizeof(id));
    js_prop_str(ctx, argv[0], "name", name, sizeof(name));
    js_prop_str(ctx, argv[0], "title", title, sizeof(title));
    js_prop_str(ctx, argv[0], "subtitle", subtitle, sizeof(subtitle));
    js_prop_str(ctx, argv[0], "badge", badge, sizeof(badge));
    js_prop_str(ctx, argv[0], "icon", icon, sizeof(icon));
    js_prop_str(ctx, argv[0], "style", style, sizeof(style));
    js_prop_str(ctx, argv[0], "coverUrl", cover_url, sizeof(cover_url));
    js_prop_int(ctx, argv[0], "cols", &cols);
    js_prop_int(ctx, argv[0], "rows", &rows);
    js_prop_int(ctx, argv[0], "progress", &progress);
    js_prop_color(ctx, argv[0], "bgColor", &bg_col);
    js_prop_color(ctx, argv[0], "accentColor", &ac_col);
    if (!name[0]) snprintf(name, sizeof(name), "%s", g_cur_app.name);
    if (!title[0]) snprintf(title, sizeof(title), "%s", name);
    bool ok = shelf_ext_widget_register(g_cur_app.id, id, name, cols, rows,
                                        title, subtitle, badge, icon,
                                        bg_col, ac_col, progress);
    if (ok && style[0])
        shelf_ext_widget_set_style_cover(g_cur_app.id, id, style, NULL);
    if (ok && cover_url[0])
        widget_cover_fetch_async(g_cur_app.id, id, cover_url);
    return JS_NewBool(ctx, ok);
}

static JSValue js_widget_update(JSContext * ctx, JSValueConst this_val, int argc, JSValueConst * argv)
{
    (void) this_val;
    if (argc < 2 || !JS_IsObject(argv[1])) return JS_NewBool(ctx, false);
    const char * id = JS_ToCString(ctx, argv[0]);
    if (!id) return JS_NewBool(ctx, false);
    char title[96] = "", subtitle[128] = "", badge[32] = "";
    char style[16] = "", cover_url[1024] = "";
    bool has_t = js_prop_str(ctx, argv[1], "title", title, sizeof(title));
    bool has_s = js_prop_str(ctx, argv[1], "subtitle", subtitle, sizeof(subtitle));
    bool has_b = js_prop_str(ctx, argv[1], "badge", badge, sizeof(badge));
    bool has_st = js_prop_str(ctx, argv[1], "style", style, sizeof(style));
    bool has_cu = js_prop_str(ctx, argv[1], "coverUrl", cover_url, sizeof(cover_url));
    int prog = -2;
    js_prop_int(ctx, argv[1], "progress", &prog);
    uint32_t bg = 0, ac = 0;
    bool has_bg = js_prop_color(ctx, argv[1], "bgColor", &bg);
    bool has_ac = js_prop_color(ctx, argv[1], "accentColor", &ac);
    bool ok = shelf_ext_widget_update(g_cur_app.id, id,
                                      has_t ? title : NULL,
                                      has_s ? subtitle : NULL,
                                      has_b ? badge : NULL,
                                      prog, has_bg, bg, has_ac, ac);
    if (ok && has_st && style[0])
        shelf_ext_widget_set_style_cover(g_cur_app.id, id, style, NULL);
    if (ok && has_cu && cover_url[0])
        widget_cover_fetch_async(g_cur_app.id, id, cover_url);
    JS_FreeCString(ctx, id);
    return JS_NewBool(ctx, ok);
}

static JSValue js_widget_remove(JSContext * ctx, JSValueConst this_val, int argc, JSValueConst * argv)
{
    (void) this_val;
    if (argc < 1) return JS_NewBool(ctx, false);
    const char * id = JS_ToCString(ctx, argv[0]);
    if (!id) return JS_NewBool(ctx, false);
    bool ok = shelf_ext_widget_remove(g_cur_app.id, id);
    JS_FreeCString(ctx, id);
    return JS_NewBool(ctx, ok);
}

static JSValue js_cc_register_tile(JSContext * ctx, JSValueConst this_val, int argc, JSValueConst * argv)
{
    (void) this_val;
    if (argc < 1 || !JS_IsObject(argv[0])) return JS_NewBool(ctx, false);
    char id[33] = "toggle", title[48] = "", state_text[48] = "", icon[32] = "inventory_2", action[64] = "";
    bool active = false, open_on_tap = false;
    uint32_t accent = g_cur_app.color ? g_cur_app.color : 0x6750A4;
    js_prop_str(ctx, argv[0], "id", id, sizeof(id));
    js_prop_str(ctx, argv[0], "title", title, sizeof(title));
    js_prop_str(ctx, argv[0], "stateText", state_text, sizeof(state_text));
    js_prop_str(ctx, argv[0], "icon", icon, sizeof(icon));
    js_prop_str(ctx, argv[0], "action", action, sizeof(action));
    js_prop_color(ctx, argv[0], "accentColor", &accent);
    JSValue va = JS_GetPropertyStr(ctx, argv[0], "active");
    if (JS_IsBool(va)) active = JS_ToBool(ctx, va) > 0;
    JS_FreeValue(ctx, va);
    JSValue vo = JS_GetPropertyStr(ctx, argv[0], "openOnTap");
    if (JS_IsBool(vo)) open_on_tap = JS_ToBool(ctx, vo) > 0;
    JS_FreeValue(ctx, vo);
    if (!title[0]) snprintf(title, sizeof(title), "%s", g_cur_app.name);

    JSValue cb = JS_GetPropertyStr(ctx, argv[0], "onToggle");
    if (JS_IsFunction(ctx, cb)) {
        int slot = -1;
        for (int i = 0; i < MINIAPP_MAX_CC_CBS; i++) {
            if (g_cc_cbs[i].used && strcmp(g_cc_cbs[i].tile_id, id) == 0) { slot = i; break; }
            if (!g_cc_cbs[i].used && slot < 0) slot = i;
        }
        if (slot >= 0) {
            if (g_cc_cbs[slot].used && !JS_IsUndefined(g_cc_cbs[slot].cb))
                JS_FreeValue(ctx, g_cc_cbs[slot].cb);
            g_cc_cbs[slot].used = true;
            snprintf(g_cc_cbs[slot].tile_id, sizeof(g_cc_cbs[slot].tile_id), "%s", id);
            g_cc_cbs[slot].cb = JS_DupValue(ctx, cb);
            shelf_ext_tile_set_live_handler(miniapp_cc_live_handler);
        }
    }
    JS_FreeValue(ctx, cb);

    bool ok = shelf_ext_tile_register(g_cur_app.id, id, title, state_text,
                                      icon, active, accent, open_on_tap, action);
    return JS_NewBool(ctx, ok);
}

static JSValue js_cc_set_tile_state(JSContext * ctx, JSValueConst this_val, int argc, JSValueConst * argv)
{
    (void) this_val;
    if (argc < 2 || !JS_IsObject(argv[1])) return JS_NewBool(ctx, false);
    const char * id = JS_ToCString(ctx, argv[0]);
    if (!id) return JS_NewBool(ctx, false);
    char title[48] = "", state_text[48] = "", icon[32] = "";
    bool has_t = js_prop_str(ctx, argv[1], "title", title, sizeof(title));
    bool has_s = js_prop_str(ctx, argv[1], "stateText", state_text, sizeof(state_text));
    bool has_i = js_prop_str(ctx, argv[1], "icon", icon, sizeof(icon));
    bool has_a = false, active = false;
    JSValue va = JS_GetPropertyStr(ctx, argv[1], "active");
    if (JS_IsBool(va)) { has_a = true; active = JS_ToBool(ctx, va) > 0; }
    JS_FreeValue(ctx, va);
    bool ok = shelf_ext_tile_set_state(g_cur_app.id, id, has_a, active,
                                       has_t ? title : NULL,
                                       has_s ? state_text : NULL,
                                       has_i ? icon : NULL);
    JS_FreeCString(ctx, id);
    return JS_NewBool(ctx, ok);
}

static JSValue js_cc_remove_tile(JSContext * ctx, JSValueConst this_val, int argc, JSValueConst * argv)
{
    (void) this_val;
    if (argc < 1) return JS_NewBool(ctx, false);
    const char * id = JS_ToCString(ctx, argv[0]);
    if (!id) return JS_NewBool(ctx, false);
    for (int i = 0; i < MINIAPP_MAX_CC_CBS; i++) {
        if (g_cc_cbs[i].used && strcmp(g_cc_cbs[i].tile_id, id) == 0) {
            if (g_ctx && !JS_IsUndefined(g_cc_cbs[i].cb)) JS_FreeValue(g_ctx, g_cc_cbs[i].cb);
            memset(&g_cc_cbs[i], 0, sizeof(g_cc_cbs[i]));
            g_cc_cbs[i].cb = JS_UNDEFINED;
        }
    }
    bool ok = shelf_ext_tile_remove(g_cur_app.id, id);
    JS_FreeCString(ctx, id);
    return JS_NewBool(ctx, ok);
}

static bool g_open_file_cb_set;
static JSValue g_open_file_cb;

static bool miniapp_live_open_file_cb(const char * app_id, const char * file_path)
{
    if (!g_running || !g_ctx || !app_id || !file_path || !file_path[0]) return false;
    if (strcmp(g_cur_app.id, app_id) != 0) return false;
    if (!g_open_file_cb_set || !JS_IsFunction(g_ctx, g_open_file_cb)) return false;
    JSValue arg = JS_NewString(g_ctx, file_path);
    JSValue r = JS_Call(g_ctx, g_open_file_cb, JS_UNDEFINED, 1, &arg);
    JS_FreeValue(g_ctx, arg);
    if (JS_IsException(r)) js_log_exception(g_ctx);
    JS_FreeValue(g_ctx, r);
    return true;
}

static JSValue js_files_register_handler(JSContext * ctx, JSValueConst this_val, int argc, JSValueConst * argv)
{
    (void) this_val;
    if (argc < 1) return JS_NewBool(ctx, false);
    char icon[192] = "", label[48] = "";
    uint32_t color = g_cur_app.color ? g_cur_app.color : shelf_color_for_id(g_cur_app.id);
    if (argc >= 2 && JS_IsObject(argv[1])) {
        js_prop_str(ctx, argv[1], "icon", icon, sizeof(icon));
        js_prop_str(ctx, argv[1], "label", label, sizeof(label));
        js_prop_color(ctx, argv[1], "color", &color);
    }
    if (!label[0]) snprintf(label, sizeof(label), "%s", g_cur_app.name);
    bool any = false;
    if (JS_IsString(argv[0])) {
        const char * ext = JS_ToCString(ctx, argv[0]);
        if (ext) {
            any = shelf_file_assoc_register(g_cur_app.id, ext, icon, color, label);
            JS_FreeCString(ctx, ext);
        }
    } else if (JS_IsArray(argv[0])) {
        JSValue jlen = JS_GetPropertyStr(ctx, argv[0], "length");
        uint32_t len = 0;
        JS_ToUint32(ctx, &len, jlen);
        JS_FreeValue(ctx, jlen);
        if (len > 32) len = 32;
        for (uint32_t i = 0; i < len; i++) {
            JSValue it = JS_GetPropertyUint32(ctx, argv[0], i);
            if (JS_IsString(it)) {
                const char * ext = JS_ToCString(ctx, it);
                if (ext) {
                    if (shelf_file_assoc_register(g_cur_app.id, ext, icon, color, label)) any = true;
                    JS_FreeCString(ctx, ext);
                }
            }
            JS_FreeValue(ctx, it);
        }
    }
    return JS_NewBool(ctx, any);
}

static JSValue js_files_unregister_handler(JSContext * ctx, JSValueConst this_val, int argc, JSValueConst * argv)
{
    (void) this_val;
    if (argc < 1) return JS_NewBool(ctx, false);
    const char * ext = JS_ToCString(ctx, argv[0]);
    if (!ext) return JS_NewBool(ctx, false);
    bool ok = shelf_file_assoc_unregister(g_cur_app.id, ext);
    JS_FreeCString(ctx, ext);
    return JS_NewBool(ctx, ok);
}

static JSValue js_files_take_open_file(JSContext * ctx, JSValueConst this_val, int argc, JSValueConst * argv)
{
    (void) this_val; (void) argc; (void) argv;
    char path[768] = "";
    if (!shelf_services_take_open_file(g_cur_app.id, path, sizeof(path)))
        return JS_NULL;
    return JS_NewString(ctx, path);
}

static JSValue js_files_on_open_file(JSContext * ctx, JSValueConst this_val, int argc, JSValueConst * argv)
{
    (void) this_val;
    if (g_open_file_cb_set) {
        JS_FreeValue(ctx, g_open_file_cb);
        g_open_file_cb_set = false;
    }
    if (argc >= 1 && JS_IsFunction(ctx, argv[0])) {
        g_open_file_cb = JS_DupValue(ctx, argv[0]);
        g_open_file_cb_set = true;
        shelf_services_set_open_file_live_cb(miniapp_live_open_file_cb);
        return JS_NewBool(ctx, true);
    }
    shelf_services_set_open_file_live_cb(NULL);
    return JS_NewBool(ctx, false);
}

static JSValue js_app_get_launch_action(JSContext * ctx, JSValueConst this_val, int argc, JSValueConst * argv)
{
    (void) this_val; (void) argc; (void) argv;
    char act[64] = "";
    if (!shelf_services_take_launch_action(g_cur_app.id, act, sizeof(act)))
        return JS_NULL;
    return JS_NewString(ctx, act);
}

/* ---------------- JS Bindings: Timers & App ---------------- */

static void timer_lv_cb(lv_timer_t * t)
{
    ma_timer_t * mt = (ma_timer_t *) lv_timer_get_user_data(t);
    if (!mt || !mt->used || !g_running || !g_ctx || mt->gen != atomic_load(&g_session_gen)) return;
    JSValue fn = JS_DupValue(g_ctx, mt->cb);
    bool rep = mt->repeat;
    if (!rep) {
        JS_FreeValue(g_ctx, mt->cb);
        mt->cb = JS_UNDEFINED;
        mt->used = false;
        lv_timer_delete(mt->timer);
        mt->timer = NULL;
    }
    JSValue r = JS_Call(g_ctx, fn, JS_UNDEFINED, 0, NULL);
    JS_FreeValue(g_ctx, fn);
    if (JS_IsException(r)) js_log_exception(g_ctx);
    JS_FreeValue(g_ctx, r);
}

static JSValue js_add_timer(JSContext * ctx, int argc, JSValueConst * argv, bool repeat)
{
    if (argc < 2 || !JS_IsFunction(ctx, argv[0])) return JS_NewInt32(ctx, 0);
    int32_t ms = 100;
    JS_ToInt32(ctx, &ms, argv[1]);
    if (ms < 16) ms = 16;
    shelf_ext_tile_set_live_handler(NULL);
    for (int i = 0; i < MINIAPP_MAX_CC_CBS; i++) {
        if (g_cc_cbs[i].used) {
            if (g_ctx && !JS_IsUndefined(g_cc_cbs[i].cb)) JS_FreeValue(g_ctx, g_cc_cbs[i].cb);
            memset(&g_cc_cbs[i], 0, sizeof(g_cc_cbs[i]));
            g_cc_cbs[i].cb = JS_UNDEFINED;
        }
    }

    for (int i = 0; i < MINIAPP_MAX_TIMERS; i++) {
        if (!g_timers[i].used) {
            g_timers[i].used = true;
            g_timers[i].id = g_next_timer_id++;
            g_timers[i].gen = atomic_load(&g_session_gen);
            g_timers[i].repeat = repeat;
            g_timers[i].cb = JS_DupValue(ctx, argv[0]);
            g_timers[i].timer = lv_timer_create(timer_lv_cb, (uint32_t) ms, &g_timers[i]);
            return JS_NewUint32(ctx, g_timers[i].id);
        }
    }
    return JS_NewInt32(ctx, 0);
}

static JSValue js_set_timeout(JSContext * ctx, JSValueConst this_val, int argc, JSValueConst * argv)
{
    (void) this_val;
    return js_add_timer(ctx, argc, argv, false);
}

static JSValue js_set_interval(JSContext * ctx, JSValueConst this_val, int argc, JSValueConst * argv)
{
    (void) this_val;
    return js_add_timer(ctx, argc, argv, true);
}

static JSValue js_clear_timer(JSContext * ctx, JSValueConst this_val, int argc, JSValueConst * argv)
{
    (void) this_val;
    uint32_t id = 0;
    if (argc < 1 || JS_ToUint32(ctx, &id, argv[0]) != 0 || id == 0) return JS_UNDEFINED;
    shelf_ext_tile_set_live_handler(NULL);
    for (int i = 0; i < MINIAPP_MAX_CC_CBS; i++) {
        if (g_cc_cbs[i].used) {
            if (g_ctx && !JS_IsUndefined(g_cc_cbs[i].cb)) JS_FreeValue(g_ctx, g_cc_cbs[i].cb);
            memset(&g_cc_cbs[i], 0, sizeof(g_cc_cbs[i]));
            g_cc_cbs[i].cb = JS_UNDEFINED;
        }
    }

    for (int i = 0; i < MINIAPP_MAX_TIMERS; i++) {
        if (g_timers[i].used && g_timers[i].id == id) {
            if (g_timers[i].timer) lv_timer_delete(g_timers[i].timer);
            if (g_ctx && !JS_IsUndefined(g_timers[i].cb)) JS_FreeValue(g_ctx, g_timers[i].cb);
            memset(&g_timers[i], 0, sizeof(g_timers[i]));
            g_timers[i].cb = JS_UNDEFINED;
            break;
        }
    }
    return JS_UNDEFINED;
}

static JSValue js_log(JSContext * ctx, JSValueConst this_val, int argc, JSValueConst * argv)
{
    (void) this_val;
    if (argc >= 1) {
        const char * s = JS_ToCString(ctx, argv[0]);
        if (s) {
            shelf_log("miniapp[%s]: %.400s", g_cur_app.id, s);
            JS_FreeCString(ctx, s);
        }
    }
    return JS_UNDEFINED;
}

static void app_close_async_cb(void * ud)
{
    (void) ud;
    shelf_ui_app_gesture(LV_DIR_TOP);
}

static JSValue js_app_close(JSContext * ctx, JSValueConst this_val, int argc, JSValueConst * argv)
{
    (void) ctx; (void) this_val; (void) argc; (void) argv;
    lv_async_call(app_close_async_cb, NULL);
    return JS_UNDEFINED;
}

/* ---------------- Mini-App lifecycle ---------------- */

static void miniapp_destroy(void)
{
    if (!g_running && !g_rt) return;
    g_running = false;
    atomic_fetch_add(&g_session_gen, 1u);
    img_queue_cancel_all();
    shelf_ime_hide();

    for (int i = 0; i < MINIAPP_MAX_HTTP; i++) {
        if (g_http_slots[i].used) {
            if (g_ctx && !JS_IsUndefined(g_http_slots[i].cb))
                JS_FreeValue(g_ctx, g_http_slots[i].cb);
            g_http_slots[i].cb = JS_UNDEFINED;
            g_http_slots[i].used = false;
        }
    }

    shelf_ext_tile_set_live_handler(NULL);
    for (int i = 0; i < MINIAPP_MAX_CC_CBS; i++) {
        if (g_cc_cbs[i].used) {
            if (g_ctx && !JS_IsUndefined(g_cc_cbs[i].cb)) JS_FreeValue(g_ctx, g_cc_cbs[i].cb);
            memset(&g_cc_cbs[i], 0, sizeof(g_cc_cbs[i]));
            g_cc_cbs[i].cb = JS_UNDEFINED;
        }
    }

    for (int i = 0; i < MINIAPP_MAX_TIMERS; i++) {
        if (g_timers[i].used) {
            if (g_timers[i].timer) lv_timer_delete(g_timers[i].timer);
            if (g_ctx && !JS_IsUndefined(g_timers[i].cb)) JS_FreeValue(g_ctx, g_timers[i].cb);
            memset(&g_timers[i], 0, sizeof(g_timers[i]));
            g_timers[i].cb = JS_UNDEFINED;
        }
    }

    /* Delete root container children cleanly while g_ctx is still alive so
     * LV_EVENT_DELETE frees all JS callback refs and RGB565 buffers safely. */
    if (g_widgets[0].used && g_widgets[0].obj) {
        lv_obj_clean(g_widgets[0].obj);
        lv_obj_delete(g_widgets[0].obj);
    }
    for (int i = 0; i < MINIAPP_MAX_WIDGETS; i++) {
        if (g_widgets[i].used) {
            if (g_ctx) {
                if (!JS_IsUndefined(g_widgets[i].on_click)) JS_FreeValue(g_ctx, g_widgets[i].on_click);
                if (!JS_IsUndefined(g_widgets[i].on_submit)) JS_FreeValue(g_ctx, g_widgets[i].on_submit);
            }
            if (g_widgets[i].img_px) {
                lv_image_cache_drop(&g_widgets[i].img_dsc);
                free(g_widgets[i].img_px);
            }
            memset(&g_widgets[i], 0, sizeof(g_widgets[i]));
            g_widgets[i].on_click = JS_UNDEFINED;
            g_widgets[i].on_submit = JS_UNDEFINED;
        }
    }

    shelf_services_set_open_file_live_cb(NULL);
    if (g_ctx && g_open_file_cb_set) {
        JS_FreeValue(g_ctx, g_open_file_cb);
        g_open_file_cb_set = false;
    }
    if (g_ctx) { JS_FreeContext(g_ctx); g_ctx = NULL; }
    if (g_rt) { JS_FreeRuntime(g_rt); g_rt = NULL; }
    shelf_log("miniapp[%s]: destroyed (JS runtime freed)", g_cur_app.id);
}

static void register_sdk(JSContext * ctx)
{
    JSValue global = JS_GetGlobalObject(ctx);
    JSValue shelf = JS_NewObject(ctx);

    JSValue ui = JS_NewObject(ctx);
    JS_SetPropertyStr(ctx, ui, "root", JS_NewCFunction(ctx, js_ui_root, "root", 0));
    JS_SetPropertyStr(ctx, ui, "box", JS_NewCFunction(ctx, js_ui_box, "box", 2));
    JS_SetPropertyStr(ctx, ui, "label", JS_NewCFunction(ctx, js_ui_label, "label", 2));
    JS_SetPropertyStr(ctx, ui, "button", JS_NewCFunction(ctx, js_ui_button, "button", 2));
    JS_SetPropertyStr(ctx, ui, "image", JS_NewCFunction(ctx, js_ui_image, "image", 2));
    JS_SetPropertyStr(ctx, ui, "input", JS_NewCFunction(ctx, js_ui_input, "input", 2));
    JS_SetPropertyStr(ctx, ui, "qrcode", JS_NewCFunction(ctx, js_ui_qrcode, "qrcode", 2));
    JS_SetPropertyStr(ctx, ui, "spinner", JS_NewCFunction(ctx, js_ui_spinner, "spinner", 2));
    JS_SetPropertyStr(ctx, ui, "clear", JS_NewCFunction(ctx, js_ui_clear, "clear", 1));
    JS_SetPropertyStr(ctx, ui, "remove", JS_NewCFunction(ctx, js_ui_remove, "remove", 1));
    JS_SetPropertyStr(ctx, ui, "setText", JS_NewCFunction(ctx, js_ui_set_text, "setText", 2));
    JS_SetPropertyStr(ctx, ui, "getText", JS_NewCFunction(ctx, js_ui_get_text, "getText", 1));
    JS_SetPropertyStr(ctx, ui, "setSrc", JS_NewCFunction(ctx, js_ui_set_src, "setSrc", 3));
    JS_SetPropertyStr(ctx, ui, "setStyle", JS_NewCFunction(ctx, js_ui_set_style, "setStyle", 2));
    JS_SetPropertyStr(ctx, ui, "toast", JS_NewCFunction(ctx, js_ui_toast, "toast", 2));
    JS_SetPropertyStr(ctx, shelf, "ui", ui);

    JSValue http = JS_NewObject(ctx);
    JS_SetPropertyStr(ctx, http, "request", JS_NewCFunction(ctx, js_http_request, "request", 2));
    JS_SetPropertyStr(ctx, shelf, "http", http);

    JSValue storage = JS_NewObject(ctx);
    JS_SetPropertyStr(ctx, storage, "get", JS_NewCFunction(ctx, js_storage_get, "get", 1));
    JS_SetPropertyStr(ctx, storage, "set", JS_NewCFunction(ctx, js_storage_set, "set", 2));
    JS_SetPropertyStr(ctx, storage, "remove", JS_NewCFunction(ctx, js_storage_remove, "remove", 1));
    JS_SetPropertyStr(ctx, shelf, "storage", storage);

    JSValue persist = JS_NewObject(ctx);
    JS_SetPropertyStr(ctx, persist, "registerCache",
                      JS_NewCFunction(ctx, js_persist_register_cache, "registerCache", 1));
    JS_SetPropertyStr(ctx, shelf, "persist", persist);

    JSValue media = JS_NewObject(ctx);
    JS_SetPropertyStr(ctx, media, "playQueue", JS_NewCFunction(ctx, js_media_play_queue, "playQueue", 3));
    JS_SetPropertyStr(ctx, media, "toggle", JS_NewCFunction(ctx, js_media_toggle, "toggle", 0));
    JS_SetPropertyStr(ctx, media, "next", JS_NewCFunction(ctx, js_media_next, "next", 0));
    JS_SetPropertyStr(ctx, media, "prev", JS_NewCFunction(ctx, js_media_prev, "prev", 0));
    JS_SetPropertyStr(ctx, media, "stop", JS_NewCFunction(ctx, js_media_stop, "stop", 0));
    JS_SetPropertyStr(ctx, media, "getState", JS_NewCFunction(ctx, js_media_get_state, "getState", 0));
    JS_SetPropertyStr(ctx, media, "openWps", JS_NewCFunction(ctx, js_media_open_wps, "openWps", 0));
    JS_SetPropertyStr(ctx, shelf, "media", media);

    JSValue notify = JS_NewObject(ctx);
    JS_SetPropertyStr(ctx, notify, "post", JS_NewCFunction(ctx, js_notify_post, "post", 1));
    JS_SetPropertyStr(ctx, notify, "cancel", JS_NewCFunction(ctx, js_notify_cancel, "cancel", 1));
    JS_SetPropertyStr(ctx, notify, "cancelAll", JS_NewCFunction(ctx, js_notify_cancel_all, "cancelAll", 0));
    JS_SetPropertyStr(ctx, shelf, "notify", notify);

    JSValue widget = JS_NewObject(ctx);
    JS_SetPropertyStr(ctx, widget, "register", JS_NewCFunction(ctx, js_widget_register, "register", 1));
    JS_SetPropertyStr(ctx, widget, "update", JS_NewCFunction(ctx, js_widget_update, "update", 2));
    JS_SetPropertyStr(ctx, widget, "remove", JS_NewCFunction(ctx, js_widget_remove, "remove", 1));
    JS_SetPropertyStr(ctx, shelf, "widget", widget);

    JSValue cc = JS_NewObject(ctx);
    JS_SetPropertyStr(ctx, cc, "registerTile", JS_NewCFunction(ctx, js_cc_register_tile, "registerTile", 1));
    JS_SetPropertyStr(ctx, cc, "setTileState", JS_NewCFunction(ctx, js_cc_set_tile_state, "setTileState", 2));
    JS_SetPropertyStr(ctx, cc, "removeTile", JS_NewCFunction(ctx, js_cc_remove_tile, "removeTile", 1));
    JS_SetPropertyStr(ctx, shelf, "cc", cc);

    JSValue files = JS_NewObject(ctx);
    JS_SetPropertyStr(ctx, files, "registerHandler", JS_NewCFunction(ctx, js_files_register_handler, "registerHandler", 2));
    JS_SetPropertyStr(ctx, files, "unregisterHandler", JS_NewCFunction(ctx, js_files_unregister_handler, "unregisterHandler", 1));
    JS_SetPropertyStr(ctx, files, "takeOpenFile", JS_NewCFunction(ctx, js_files_take_open_file, "takeOpenFile", 0));
    JS_SetPropertyStr(ctx, files, "onOpenFile", JS_NewCFunction(ctx, js_files_on_open_file, "onOpenFile", 1));
    JS_SetPropertyStr(ctx, shelf, "files", files);

    JSValue app = JS_NewObject(ctx);
    JS_SetPropertyStr(ctx, app, "id", JS_NewString(ctx, g_cur_app.id));
    JS_SetPropertyStr(ctx, app, "name", JS_NewString(ctx, g_cur_app.name));
    JS_SetPropertyStr(ctx, app, "version", JS_NewString(ctx, g_cur_app.version));
    JS_SetPropertyStr(ctx, app, "dir", JS_NewString(ctx, g_app_dir));
    JS_SetPropertyStr(ctx, app, "close", JS_NewCFunction(ctx, js_app_close, "close", 0));
    JS_SetPropertyStr(ctx, app, "getLaunchAction", JS_NewCFunction(ctx, js_app_get_launch_action, "getLaunchAction", 0));
    JS_SetPropertyStr(ctx, shelf, "app", app);

    JS_SetPropertyStr(ctx, shelf, "log", JS_NewCFunction(ctx, js_log, "log", 1));
    JS_SetPropertyStr(ctx, shelf, "setTimeout", JS_NewCFunction(ctx, js_set_timeout, "setTimeout", 2));
    JS_SetPropertyStr(ctx, shelf, "setInterval", JS_NewCFunction(ctx, js_set_interval, "setInterval", 2));
    JS_SetPropertyStr(ctx, shelf, "clearTimer", JS_NewCFunction(ctx, js_clear_timer, "clearTimer", 1));

    JS_SetPropertyStr(ctx, global, "shelf", shelf);
    JS_SetPropertyStr(ctx, global, "setTimeout", JS_NewCFunction(ctx, js_set_timeout, "setTimeout", 2));
    JS_SetPropertyStr(ctx, global, "setInterval", JS_NewCFunction(ctx, js_set_interval, "setInterval", 2));
    JS_SetPropertyStr(ctx, global, "clearTimeout", JS_NewCFunction(ctx, js_clear_timer, "clearTimeout", 1));
    JS_SetPropertyStr(ctx, global, "clearInterval", JS_NewCFunction(ctx, js_clear_timer, "clearInterval", 1));
    JS_FreeValue(ctx, global);
}

static void miniapp_create(lv_obj_t * parent, const shelf_app_t * app)
{
    miniapp_destroy();
    if (!parent || !app) return;

    g_cur_app = *app;
    atomic_fetch_add(&g_session_gen, 1u);
    img_queue_cancel_all();
    char rel[128];
    snprintf(rel, sizeof(rel), "/apps/%s", app->id);
    shelf_path(g_app_dir, sizeof(g_app_dir), rel);
    snprintf(rel, sizeof(rel), "/data/apps/%s", app->id);
    shelf_path(g_data_dir, sizeof(g_data_dir), rel);
    snprintf(g_cache_dir, sizeof(g_cache_dir), "%s/cache", g_data_dir);
    mkdir_p(g_cache_dir);
    cache_cleanup_temp_files(g_cache_dir);

    lv_obj_t * root = lv_obj_create(parent);
    lv_obj_remove_style_all(root);
    lv_obj_set_size(root, SHELF_W, SHELF_H);
    lv_obj_set_pos(root, 0, 0);
    lv_obj_clear_flag(root, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_clear_flag(root, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_add_flag(root, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_bg_color(root, lv_color_hex(0xFFFFFF), 0);
    lv_obj_set_style_bg_opa(root, LV_OPA_COVER, 0);

    for (int i = 0; i < MINIAPP_MAX_WIDGETS; i++) {
        g_widgets[i].used = false;
        g_widgets[i].on_click = JS_UNDEFINED;
        g_widgets[i].on_submit = JS_UNDEFINED;
    }
    shelf_ext_tile_set_live_handler(NULL);
    for (int i = 0; i < MINIAPP_MAX_CC_CBS; i++) {
        if (g_cc_cbs[i].used) {
            if (g_ctx && !JS_IsUndefined(g_cc_cbs[i].cb)) JS_FreeValue(g_ctx, g_cc_cbs[i].cb);
            memset(&g_cc_cbs[i], 0, sizeof(g_cc_cbs[i]));
            g_cc_cbs[i].cb = JS_UNDEFINED;
        }
    }

    for (int i = 0; i < MINIAPP_MAX_TIMERS; i++) {
        g_timers[i].used = false;
        g_timers[i].cb = JS_UNDEFINED;
    }
    for (int i = 0; i < MINIAPP_MAX_HTTP; i++) {
        g_http_slots[i].used = false;
        g_http_slots[i].cb = JS_UNDEFINED;
    }
    for (int i = 0; i < MINIAPP_MAX_CC_CBS; i++) {
        g_cc_cbs[i].used = false;
        g_cc_cbs[i].cb = JS_UNDEFINED;
    }
    widget_alloc(root); /* slot 0 = root */

    char entry_path[640];
    snprintf(entry_path, sizeof(entry_path), "%s/%s", g_app_dir,
             app->exec[0] ? app->exec : "main.js");
    FILE * f = fopen(entry_path, "rb");
    if (!f) {
        shelf_log("miniapp[%s]: cannot open %s", app->id, entry_path);
        lv_obj_t * err = lv_label_create(root);
        lv_label_set_text_fmt(err, "%s\n%s", TR("无法加载 Mini-App"), entry_path);
        lv_obj_set_style_text_font(err, g_font_18 ? g_font_18 : g_font_14, 0);
        lv_obj_set_style_text_color(err, lv_color_hex(LIGHT_INK), 0);
        lv_obj_center(err);
        return;
    }
    fseek(f, 0, SEEK_END);
    long sz = ftell(f);
    if (sz <= 0 || sz > 512 * 1024) { fclose(f); return; }
    fseek(f, 0, SEEK_SET);
    char * src = (char *) malloc((size_t) sz + 1);
    if (!src) { fclose(f); return; }
    size_t got = fread(src, 1, (size_t) sz, f);
    fclose(f);
    src[got] = '\0';

    g_rt = JS_NewRuntime();
    if (!g_rt) { free(src); return; }
    JS_SetMemoryLimit(g_rt, MINIAPP_JS_HEAP);
    JS_SetMaxStackSize(g_rt, MINIAPP_JS_STACK);
    g_ctx = JS_NewContext(g_rt);
    if (!g_ctx) { JS_FreeRuntime(g_rt); g_rt = NULL; free(src); return; }

    g_running = true;
    register_sdk(g_ctx);

    shelf_log("miniapp[%s]: starting %s (%zu bytes)", app->id, entry_path, got);
    JSValue res = JS_Eval(g_ctx, src, got, entry_path, JS_EVAL_TYPE_GLOBAL);
    free(src);
    if (JS_IsException(res)) js_log_exception(g_ctx);
    JS_FreeValue(g_ctx, res);
    shelf_ui_raise_home_bar();
}

static void miniapp_tick(void)
{
    if (!g_rt || !g_running) return;
    JSContext * pctx = NULL;
    int budget = 16;
    while (budget-- > 0 && JS_ExecutePendingJob(g_rt, &pctx) > 0) {}
}

bool shelf_miniapp_is_running(void)
{
    return g_running;
}

static void miniapp_on_pause(void)
{
    shelf_ime_hide();
}

static void miniapp_on_resume(void)
{
    shelf_ui_raise_home_bar();
}

static const shelf_app_ops_t g_miniapp_ops = {
    .id = "__miniapp__",
    .create = miniapp_create,
    .tick = miniapp_tick,
    .destroy = miniapp_destroy,
    .on_pause = miniapp_on_pause,
    .on_resume = miniapp_on_resume,
};

const shelf_app_ops_t * shelf_miniapp_ops(void)
{
    return &g_miniapp_ops;
}

/* ---------------- Generic External Native ELF App Launcher ---------------- */

static shelf_app_t g_ext_app;

static bool copy_exec_file(const char * src, const char * dst)
{
    int in = open(src, O_RDONLY);
    if (in < 0) return false;
    int out = open(dst, O_WRONLY | O_CREAT | O_TRUNC, 0755);
    if (out < 0) { close(in); return false; }
    char buf[65536];
    bool ok = true;
    for (;;) {
        ssize_t n = read(in, buf, sizeof(buf));
        if (n < 0) { if (errno == EINTR) continue; ok = false; break; }
        if (n == 0) break;
        ssize_t off = 0;
        while (off < n) {
            ssize_t w = write(out, buf + off, (size_t) (n - off));
            if (w < 0) { if (errno == EINTR) continue; ok = false; break; }
            off += w;
        }
        if (!ok) break;
    }
    close(in);
    if (fchmod(out, 0755) != 0) ok = false;
    if (close(out) != 0) ok = false;
    return ok;
}

static void ext_launch_async(void * ud)
{
    (void) ud;
#ifdef HOST_PREVIEW
    shelf_log("external[%s]: preview mode launch skipped", g_ext_app.id);
    (void) copy_exec_file;
    return;
#else
    char rel[256], src[640], dst[128], appdir[512];
    snprintf(rel, sizeof(rel), "/apps/%s", g_ext_app.id);
    shelf_path(appdir, sizeof(appdir), rel);
    snprintf(src, sizeof(src), "%s/%s", appdir, g_ext_app.exec);
    snprintf(dst, sizeof(dst), "/tmp/shelf_ext_%s", g_ext_app.id);

    if (access(src, R_OK) != 0 || !copy_exec_file(src, dst)) {
        shelf_log("external[%s]: cannot stage %s", g_ext_app.id, src);
        shelf_ui_toast(TR("无法启动外部应用"), 2200);
        shelf_ui_app_gesture(LV_DIR_TOP);
        return;
    }
    shelf_log("external[%s]: exec %s", g_ext_app.id, dst);
    pid_t pid = fork();
    if (pid == 0) {
        char ndir[512] = "";
        shelf_storage_notify_dir(ndir, sizeof(ndir));
        char lact[64] = "";
        shelf_services_take_launch_action(g_ext_app.id, lact, sizeof(lact));
        char open_file[768] = "";
        shelf_services_take_open_file(g_ext_app.id, open_file, sizeof(open_file));
        setenv("SHELF_ROOT", shelf_root(), 1);
        setenv("SHELF_APP_ID", g_ext_app.id, 1);
        setenv("SHELF_APP_DIR", appdir, 1);
        setenv("SHELF_MEDIA_SOCK", "/tmp/shelf-media.sock", 1);
        if (ndir[0]) setenv("SHELF_NOTIFY_DIR", ndir, 1);
        if (lact[0]) setenv("SHELF_LAUNCH_ACTION", lact, 1);
        if (open_file[0]) setenv("SHELF_OPEN_FILE", open_file, 1);
        if (chdir(appdir) != 0) (void) chdir("/");
        if (open_file[0]) execl(dst, g_ext_app.id, open_file, (char *) NULL);
        else execl(dst, g_ext_app.id, (char *) NULL);
        _exit(127);
    }
    if (pid > 0) {
        shelf_watchdog_set_paused(true);
        int status = 0;
        while (waitpid(pid, &status, 0) < 0 && errno == EINTR) {}
        shelf_watchdog_set_paused(false);
        shelf_log("external[%s]: exited status=0x%x", g_ext_app.id, status);
    }
    unlink(dst);
    shelf_keys_flush();
    lv_obj_invalidate(lv_screen_active());
    shelf_ui_app_gesture(LV_DIR_TOP);
#endif
}

static void ext_app_create(lv_obj_t * parent, const shelf_app_t * app)
{
    if (!parent || !app) return;
    g_ext_app = *app;
    lv_obj_t * bg = lv_obj_create(parent);
    lv_obj_remove_style_all(bg);
    lv_obj_set_size(bg, SHELF_W, SHELF_H);
    lv_obj_set_style_bg_color(bg, lv_color_hex(0x0E0F14), 0);
    lv_obj_set_style_bg_opa(bg, LV_OPA_COVER, 0);
    lv_obj_t * lbl = lv_label_create(bg);
    lv_label_set_text_fmt(lbl, "%s %s…", TR("正在启动"), app->name);
    lv_obj_set_style_text_color(lbl, lv_color_hex(0xEAEAF0), 0);
    lv_obj_set_style_text_font(lbl, g_font_24 ? g_font_24 : g_font_18, 0);
    lv_obj_center(lbl);
    lv_async_call(ext_launch_async, NULL);
}

static const shelf_app_ops_t g_ext_ops = {
    .id = "__external__",
    .create = ext_app_create,
    .tick = NULL,
    .destroy = NULL,
};

const shelf_app_ops_t * shelf_external_app_ops(void)
{
    return &g_ext_ops;
}
