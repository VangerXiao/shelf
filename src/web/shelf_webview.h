#ifndef SHELF_WEBVIEW_H
#define SHELF_WEBVIEW_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define SHELF_WEB_VIEW_W 480
#define SHELF_WEB_VIEW_H 672

typedef struct shelf_webview shelf_webview_t;

typedef struct {
    void (*on_toast)(const char * msg, void * ud);
    void (*on_input_focus)(const char * initial_val, const char * placeholder,
                           bool is_password, void * ud);
    void (*on_state_change)(void * ud);
    void (*on_favicon_ready)(const char * host, void * ud);
    void * user_data;
} shelf_webview_callbacks_t;

shelf_webview_t * shelf_webview_create(int view_w, int view_h,
                                       const shelf_webview_callbacks_t * cbs);
void shelf_webview_destroy(shelf_webview_t * wv);

void shelf_webview_set_js_enabled(shelf_webview_t * wv, bool enabled);
bool shelf_webview_get_js_enabled(const shelf_webview_t * wv);

void shelf_webview_set_reader_mode(shelf_webview_t * wv, bool enabled);
bool shelf_webview_get_reader_mode(const shelf_webview_t * wv);
bool shelf_webview_reader_recommended(const shelf_webview_t * wv);
void shelf_webview_set_dark_mode(shelf_webview_t * wv, bool dark);
void shelf_webview_prefetch_favicon(shelf_webview_t * wv, const char * url);
bool shelf_webview_load_favicon_bgra(const char * url, uint8_t * out_bgra, int size);

void shelf_webview_set_zoom(shelf_webview_t * wv, int pct);
int  shelf_webview_get_zoom(const shelf_webview_t * wv);

void shelf_webview_load_url(shelf_webview_t * wv, const char * url);
void shelf_webview_load_html(shelf_webview_t * wv, const char * html, const char * base_url);
void shelf_webview_reload(shelf_webview_t * wv);
void shelf_webview_stop(shelf_webview_t * wv);

bool shelf_webview_can_back(const shelf_webview_t * wv);
bool shelf_webview_can_forward(const shelf_webview_t * wv);
void shelf_webview_back(shelf_webview_t * wv);
void shelf_webview_forward(shelf_webview_t * wv);

/* Pump async network fetches, image decodes, and JS timers.
 * Returns true if framebuffer or UI state changed. */
bool shelf_webview_poll(shelf_webview_t * wv);

void shelf_webview_scroll_by(shelf_webview_t * wv, int dx, int dy);
void shelf_webview_scroll_to(shelf_webview_t * wv, int x, int y);
void shelf_webview_get_scroll(const shelf_webview_t * wv,
                              int * x, int * y, int * content_w, int * content_h);

/* Tap inside viewport coordinates (0..view_w-1, 0..view_h-1). */
bool shelf_webview_click(shelf_webview_t * wv, int view_x, int view_y);

/* Update/submit active HTML <input> value (from shelf_ime). */
void shelf_webview_set_input_value(shelf_webview_t * wv, const char * text, bool submit);

/* Evaluate JavaScript inside the page's QuickJS context (for host apps / testing). */
bool shelf_webview_eval_js(shelf_webview_t * wv, const char * code,
                           char * out_buf, size_t out_sz);

const uint16_t * shelf_webview_framebuffer(const shelf_webview_t * wv);
void shelf_webview_render_now(shelf_webview_t * wv);

const char * shelf_webview_get_url(const shelf_webview_t * wv);
const char * shelf_webview_get_title(const shelf_webview_t * wv);
bool         shelf_webview_is_loading(const shelf_webview_t * wv);
int          shelf_webview_get_progress(const shelf_webview_t * wv);
const char * shelf_webview_get_status(const shelf_webview_t * wv);
size_t       shelf_webview_get_image_cache_bytes(const shelf_webview_t * wv);

#ifdef __cplusplus
}
#endif

#endif /* SHELF_WEBVIEW_H */
