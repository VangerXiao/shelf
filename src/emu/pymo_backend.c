#define _GNU_SOURCE
#include "pymo_emu.h"

#include <cpymo_backend_image.h>
#include <cpymo_backend_masktrans.h>
#include <cpymo_backend_save.h>
#include <cpymo_backend_text.h>
#include <cpymo_utils.h>
#include <stb_truetype.h>

#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <unistd.h>

int g_emu_logical_w = 540;
int g_emu_logical_h = 360;
int g_emu_target_w = 720;
int g_emu_target_h = 480;
uint16_t * g_emu_target;

typedef struct {
    int w, h;
    uint16_t * rgb;
    uint8_t * alpha;
} emu_img_t;

typedef struct {
    int w, h;
    float baseline;
    uint8_t * px;
} emu_text_t;

typedef struct {
    int w, h;
    uint8_t * mask;
} emu_mask_t;

static unsigned char * g_ttf;
static stbtt_fontinfo g_font;
static bool g_font_ok;

void emu_log(const char * fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    vfprintf(stderr, fmt, ap);
    va_end(ap);
    fputc('\n', stderr);
    fflush(stderr);
}

/* ------------------------------------------------------------ font */

static bool try_load_font(const char * path)
{
    if (!path || !path[0]) return false;
    char * buf = NULL;
    size_t len = 0;
    if (cpymo_utils_loadfile(path, &buf, &len) != CPYMO_ERR_SUCC || !buf)
        return false;
    if (len < 12) {
        free(buf);
        return false;
    }
    int off = stbtt_GetFontOffsetForIndex((const unsigned char *) buf, 0);
    if (off < 0 || !stbtt_InitFont(&g_font, (const unsigned char *) buf, off)) {
        emu_log("[pymo] invalid font: %s", path);
        free(buf);
        return false;
    }
    g_ttf = (unsigned char *) buf;
    g_font_ok = true;
    emu_log("[pymo] loaded font: %s", path);
    return true;
}

static void font_init(const char * gamedir)
{
    const char * env = getenv("SHELF_EMU_FONT");
    if (env && try_load_font(env)) return;

    char path[1024];
    if (gamedir && gamedir[0]) {
        snprintf(path, sizeof(path), "%s/default.ttf", gamedir);
        if (try_load_font(path)) return;
        snprintf(path, sizeof(path), "%s/system/default.ttf", gamedir);
        if (try_load_font(path)) return;
        snprintf(path, sizeof(path), "%s/system/default.otf", gamedir);
        if (try_load_font(path)) return;
    }

    static const char * const candidates[] = {
        "/opt/shelf/assets/fonts/ui.ttf",
        "/card/assets/fonts/ui.ttf",
        "/card/.Firmware/shelf/assets/fonts/ui.ttf",
        "/r1fw/work/shelf_card/assets/fonts/ui.ttf",
        "/usr/share/fonts/opentype/noto/NotoSansCJK-Regular.ttc",
        "/usr/share/fonts/truetype/noto/NotoSansCJK-Regular.ttc",
    };
    for (size_t i = 0; i < sizeof(candidates) / sizeof(candidates[0]); i++)
        if (try_load_font(candidates[i])) return;

    emu_log("[pymo] no usable font found (set SHELF_EMU_FONT or put default.ttf in system/)");
}

static void font_render(void * out, int * w, int * h, cpymo_str text,
                        float scale, float baseline)
{
    float xpos = 0;
    int width = 0, height = 0;
    float y_base = 0;
    while (text.len > 0) {
        uint32_t codepoint = cpymo_str_utf8_try_head_to_utf32(&text);
        int x0 = 0, y0 = 0, x1 = 0, y1 = 0;
        int advance_width = 0, lsb = 0;
        float x_shift = xpos - floorf(xpos);
        stbtt_GetCodepointHMetrics(&g_font, (int) codepoint, &advance_width, &lsb);

        if (codepoint == '\n') {
            xpos = 0;
            y_base += baseline;
            continue;
        }

        stbtt_GetCodepointBitmapBoxSubpixel(&g_font, (int) codepoint, scale, scale,
                                            x_shift, 0, &x0, &y0, &x1, &y1);
        if (out) {
            int gw = x1 - x0;
            int gh = y1 - y0;
            int gx = (int) xpos + x0;
            int gy = (int) (baseline + y0 + y_base);
            if (gw > 0 && gh > 0) {
                stbtt_MakeCodepointBitmapSubpixel(
                    &g_font,
                    (unsigned char *) out + gx + gy * *w,
                    gw, gh, *w, scale, scale, x_shift, 0, (int) codepoint);
            }
        }

        xpos += advance_width * scale;
        cpymo_str next = text;
        uint32_t next_cp = cpymo_str_utf8_try_head_to_utf32(&next);
        if (next_cp)
            xpos += scale * stbtt_GetCodepointKernAdvance(&g_font, codepoint, next_cp);

        int nw = (int) ceilf(xpos);
        if (nw > width) width = nw;
        int nh = (int) ((y1 - y0) + baseline + y_base);
        if (nh > height) height = nh;
    }
    *w = width;
    *h = height;
}

/* ----------------------------------------------------------- images */

static inline uint16_t rgb565_blend(uint16_t dst, uint16_t src, unsigned a)
{
    if (a >= 255) return src;
    if (a == 0) return dst;
    unsigned ia = 255 - a;
    unsigned sr = (src >> 11) & 31, sg = (src >> 5) & 63, sb = src & 31;
    unsigned dr = (dst >> 11) & 31, dg = (dst >> 5) & 63, db = dst & 31;
    unsigned r = (sr * a + dr * ia + 127) / 255;
    unsigned g = (sg * a + dg * ia + 127) / 255;
    unsigned b = (sb * a + db * ia + 127) / 255;
    return (uint16_t) ((r << 11) | (g << 5) | b);
}

static inline uint16_t rgb565_make(uint8_t r, uint8_t g, uint8_t b)
{
    return (uint16_t) (((r & 0xf8) << 8) | ((g & 0xfc) << 3) | (b >> 3));
}

static inline int clamp_int(int v, int lo, int hi)
{
    if (v < lo) return lo;
    if (v > hi) return hi;
    return v;
}

error_t cpymo_backend_image_load(
    cpymo_backend_image * out_image,
    void * pixels_moveintoimage,
    int width, int height,
    enum cpymo_backend_image_format format)
{
    if (!out_image || !pixels_moveintoimage || width <= 0 || height <= 0)
        return CPYMO_ERR_INVALID_ARG;

    int channels = format == cpymo_backend_image_format_rgba ? 4 : 3;
    emu_img_t * img = (emu_img_t *) malloc(sizeof(*img));
    if (!img) return CPYMO_ERR_OUT_OF_MEM;
    memset(img, 0, sizeof(*img));
    size_t n = (size_t) width * (size_t) height;
    img->rgb = (uint16_t *) malloc(n * sizeof(uint16_t));
    if (format == cpymo_backend_image_format_rgba)
        img->alpha = (uint8_t *) malloc(n);
    if (!img->rgb || (format == cpymo_backend_image_format_rgba && !img->alpha)) {
        free(img->rgb);
        free(img->alpha);
        free(img);
        return CPYMO_ERR_OUT_OF_MEM;
    }
    const uint8_t * src = (const uint8_t *) pixels_moveintoimage;
    for (size_t i = 0; i < n; i++) {
        const uint8_t * p = src + i * (size_t) channels;
        img->rgb[i] = rgb565_make(p[0], p[1], p[2]);
        if (img->alpha) img->alpha[i] = p[3];
    }
    free(pixels_moveintoimage);

    img->w = width;
    img->h = height;
    *out_image = img;
    return CPYMO_ERR_SUCC;
}

error_t cpymo_backend_image_load_with_mask(
    cpymo_backend_image * out_image,
    void * px_rgbx32_moveinto,
    void * mask_a8_moveinto,
    int w, int h, int mask_w, int mask_h)
{
    if (!px_rgbx32_moveinto || !mask_a8_moveinto)
        return CPYMO_ERR_INVALID_ARG;
    cpymo_utils_attach_mask_to_rgba_ex(px_rgbx32_moveinto, w, h,
                                       mask_a8_moveinto, mask_w, mask_h);
    error_t err = cpymo_backend_image_load(out_image, px_rgbx32_moveinto, w, h,
                                           cpymo_backend_image_format_rgba);
    if (err == CPYMO_ERR_SUCC) free(mask_a8_moveinto);
    return err;
}

void cpymo_backend_image_free(cpymo_backend_image image)
{
    emu_img_t * img = (emu_img_t *) image;
    if (!img) return;
    free(img->rgb);
    free(img->alpha);
    free(img);
}

static inline float logical_to_target_x(float x)
{
    return x * (float) g_emu_target_w / (float) g_emu_logical_w;
}

static inline float logical_to_target_y(float y)
{
    return y * (float) g_emu_target_h / (float) g_emu_logical_h;
}

void cpymo_backend_image_draw(
    float dstx, float dsty, float dstw, float dsth,
    cpymo_backend_image src_image,
    int srcx, int srcy, int srcw, int srch, float alpha,
    enum cpymo_backend_image_draw_type draw_type)
{
    (void) draw_type;
    emu_img_t * src = (emu_img_t *) src_image;
    if (!src || !src->rgb || !g_emu_target) return;

    int rx1 = (int) floorf(logical_to_target_x(dstx) + 0.5f);
    int ry1 = (int) floorf(logical_to_target_y(dsty) + 0.5f);
    int rx2 = (int) floorf(logical_to_target_x(dstx + dstw) + 0.5f);
    int ry2 = (int) floorf(logical_to_target_y(dsty + dsth) + 0.5f);
    if (rx2 <= rx1 || ry2 <= ry1) return;

    int cx1 = clamp_int(rx1, 0, g_emu_target_w);
    int cy1 = clamp_int(ry1, 0, g_emu_target_h);
    int cx2 = clamp_int(rx2, 0, g_emu_target_w);
    int cy2 = clamp_int(ry2, 0, g_emu_target_h);
    if (cx2 <= cx1 || cy2 <= cy1) return;

    srcx = clamp_int(srcx, 0, src->w);
    srcy = clamp_int(srcy, 0, src->h);
    if (srcx + srcw > src->w) srcw = src->w - srcx;
    if (srcy + srch > src->h) srch = src->h - srcy;
    if (srcw <= 0 || srch <= 0) return;

    int dest_w = rx2 - rx1;
    int dest_h = ry2 - ry1;
    uint32_t step_x = ((uint32_t) srcw << 16) / (uint32_t) dest_w;
    uint32_t step_y = ((uint32_t) srch << 16) / (uint32_t) dest_h;
    uint32_t sx_base = ((uint32_t) srcx << 16) + (uint32_t) (cx1 - rx1) * step_x;
    uint32_t sy_acc = ((uint32_t) srcy << 16) + (uint32_t) (cy1 - ry1) * step_y;

    unsigned ga = alpha <= 0.0f ? 0 : alpha >= 1.0f ? 255 : (unsigned) (alpha * 255.0f + 0.5f);
    if (ga == 0) return;

    for (int y = cy1; y < cy2; y++) {
        int sy = (int) (sy_acc >> 16);
        sy_acc += step_y;
        if (sy < 0) sy = 0;
        if (sy >= src->h) sy = src->h - 1;
        const uint16_t * srow = src->rgb + (size_t) sy * (size_t) src->w;
        const uint8_t * arow = src->alpha ? src->alpha + (size_t) sy * (size_t) src->w : NULL;
        uint16_t * drow = g_emu_target + (size_t) y * (size_t) g_emu_target_w;
        uint32_t sx_acc = sx_base;
        for (int x = cx1; x < cx2; x++) {
            int sx = (int) (sx_acc >> 16);
            sx_acc += step_x;
            if (sx < 0) sx = 0;
            if (sx >= src->w) sx = src->w - 1;
            uint16_t sp = srow[sx];
            unsigned a = arow ? (unsigned) arow[sx] * ga / 255 : ga;
            if (a >= 255) drow[x] = sp;
            else if (a) drow[x] = rgb565_blend(drow[x], sp, a);
        }
    }
}

void cpymo_backend_image_fill_rects(
    const float * xywh, size_t count,
    cpymo_color color, float alpha,
    enum cpymo_backend_image_draw_type draw_type)
{
    (void) draw_type;
    if (!xywh || !g_emu_target || alpha <= 0.0f) return;
    unsigned ga = alpha >= 1.0f ? 255 : (unsigned) (alpha * 255.0f + 0.5f);
    if (ga == 0) return;
    uint16_t sc = rgb565_make(color.r, color.g, color.b);
    for (size_t i = 0; i < count; i++) {
        const float * r = xywh + i * 4;
        int x1 = (int) floorf(logical_to_target_x(r[0]) + 0.5f);
        int y1 = (int) floorf(logical_to_target_y(r[1]) + 0.5f);
        int x2 = (int) floorf(logical_to_target_x(r[0] + r[2]) + 0.5f);
        int y2 = (int) floorf(logical_to_target_y(r[1] + r[3]) + 0.5f);
        int cx1 = clamp_int(x1, 0, g_emu_target_w);
        int cy1 = clamp_int(y1, 0, g_emu_target_h);
        int cx2 = clamp_int(x2, 0, g_emu_target_w);
        int cy2 = clamp_int(y2, 0, g_emu_target_h);
        for (int y = cy1; y < cy2; y++) {
            uint16_t * row = g_emu_target + (size_t) y * (size_t) g_emu_target_w;
            if (ga >= 255) {
                for (int x = cx1; x < cx2; x++) row[x] = sc;
            } else {
                for (int x = cx1; x < cx2; x++) row[x] = rgb565_blend(row[x], sc, ga);
            }
        }
    }
}

bool cpymo_backend_image_album_ui_writable(void)
{
    return true;
}

/* ------------------------------------------------------ masktrans */

error_t cpymo_backend_masktrans_create(cpymo_backend_masktrans * out,
                                       void * mask_singlechannel_moveinto,
                                       int w, int h)
{
    if (!out || !mask_singlechannel_moveinto || w <= 0 || h <= 0) {
        free(mask_singlechannel_moveinto);
        return CPYMO_ERR_INVALID_ARG;
    }
    emu_mask_t * m = (emu_mask_t *) malloc(sizeof(*m));
    if (!m) {
        free(mask_singlechannel_moveinto);
        return CPYMO_ERR_OUT_OF_MEM;
    }
    m->w = w;
    m->h = h;
    m->mask = (uint8_t *) mask_singlechannel_moveinto;
    *out = m;
    return CPYMO_ERR_SUCC;
}

void cpymo_backend_masktrans_free(cpymo_backend_masktrans mt)
{
    emu_mask_t * m = (emu_mask_t *) mt;
    if (!m) return;
    free(m->mask);
    free(m);
}

void cpymo_backend_masktrans_draw(cpymo_backend_masktrans mt, float t, bool is_fade_in)
{
    emu_mask_t * m = (emu_mask_t *) mt;
    if (!m || !m->mask || !g_emu_target) return;
    if (!is_fade_in) t = 1.0f - t;
    const float radius = 0.25f;
    float t_top = t + radius;
    float t_bottom = t - radius;
    for (int y = 0; y < g_emu_target_h; y++) {
        int my = y * m->h / g_emu_target_h;
        if (my < 0) my = 0;
        if (my >= m->h) my = m->h - 1;
        const uint8_t * mrow = m->mask + (size_t) my * (size_t) m->w;
        uint16_t * row = g_emu_target + (size_t) y * (size_t) g_emu_target_w;
        for (int x = 0; x < g_emu_target_w; x++) {
            int mx = x * m->w / g_emu_target_w;
            if (mx < 0) mx = 0;
            if (mx >= m->w) mx = m->w - 1;
            float v = (float) mrow[mx] / 255.0f;
            if (!is_fade_in) v = 1.0f - v;
            float a;
            if (v > t_top) a = 1.0f;
            else if (v < t_bottom) a = 0.0f;
            else a = (v - t_bottom) / (2.0f * radius);
            if (a <= 0.0f) continue;
            unsigned ia = a >= 1.0f ? 255 : (unsigned) (a * 255.0f + 0.5f);
            row[x] = rgb565_blend(row[x], 0, ia);
        }
    }
}

/* ------------------------------------------------------------ text */

error_t cpymo_backend_text_create(
    cpymo_backend_text * out,
    float * out_width,
    cpymo_str utf8_string,
    float single_character_size_in_logical_screen)
{
    if (!out || !out_width || utf8_string.len == 0 || !g_font_ok)
        return CPYMO_ERR_INVALID_ARG;
    emu_text_t * t = (emu_text_t *) malloc(sizeof(*t));
    if (!t) return CPYMO_ERR_OUT_OF_MEM;

    float pixel_h = single_character_size_in_logical_screen *
                    (float) g_emu_target_h / (float) g_emu_logical_h;
    if (pixel_h < 1.0f) pixel_h = 1.0f;
    float scale = stbtt_ScaleForPixelHeight(&g_font, pixel_h);
    int ascent = 0;
    stbtt_GetFontVMetrics(&g_font, &ascent, NULL, NULL);
    float baseline = scale * (float) ascent;

    int w = 0, h = 0;
    font_render(NULL, &w, &h, utf8_string, scale, baseline);
    if (w < 1) w = 1;
    if (h < 1) h = 1;
    int alloc_h = h + 4;
    uint8_t * px = (uint8_t *) calloc((size_t) w * (size_t) alloc_h, 1);
    if (!px) {
        free(t);
        return CPYMO_ERR_OUT_OF_MEM;
    }
    int ww = w, hh = alloc_h;
    font_render(px, &ww, &hh, utf8_string, scale, baseline);

    t->w = w;
    t->h = alloc_h;
    t->baseline = baseline;
    t->px = px;
    *out = t;
    *out_width = (float) w * (float) g_emu_logical_w / (float) g_emu_target_w;
    return CPYMO_ERR_SUCC;
}

void cpymo_backend_text_free(cpymo_backend_text text)
{
    emu_text_t * t = (emu_text_t *) text;
    if (!t) return;
    free(t->px);
    free(t);
}

static void draw_glyph(emu_text_t * t, int base_x, int base_y,
                       cpymo_color col, unsigned alpha)
{
    if (!t || !t->px || alpha == 0) return;
    unsigned cr = col.r * 257u, cg = col.g * 257u, cb = col.b * 257u;
    (void) cr; (void) cg; (void) cb;
    for (int y = 0; y < t->h; y++) {
        int dy = base_y + y;
        if (dy < 0 || dy >= g_emu_target_h) continue;
        const uint8_t * srow = t->px + (size_t) y * (size_t) t->w;
        uint16_t * drow = g_emu_target + (size_t) dy * (size_t) g_emu_target_w;
        for (int x = 0; x < t->w; x++) {
            int dx = base_x + x;
            if (dx < 0 || dx >= g_emu_target_w) continue;
            unsigned a = (unsigned) srow[x] * alpha / 255u;
            if (!a) continue;
            uint16_t sc = rgb565_make(col.r, col.g, col.b);
            if (a >= 255) drow[dx] = sc;
            else drow[dx] = rgb565_blend(drow[dx], sc, a);
        }
    }
}

void cpymo_backend_text_draw(
    cpymo_backend_text text,
    float x, float y_baseline,
    cpymo_color col, float alpha,
    enum cpymo_backend_image_draw_type draw_type)
{
    (void) draw_type;
    emu_text_t * t = (emu_text_t *) text;
    if (!t || !t->px || !g_emu_target || alpha <= 0.0f) return;
    unsigned ga = alpha >= 1.0f ? 255 : (unsigned) (alpha * 255.0f + 0.5f);
    if (!ga) return;
    int px = (int) floorf(logical_to_target_x(x) + 0.5f);
    int py = (int) floorf(logical_to_target_y(y_baseline) + 0.5f);
    int top = py - (int) floorf(t->baseline + 0.5f);

    cpymo_color inv = cpymo_color_inv(col);
    draw_glyph(t, px + 1, top + 1, inv, ga);
    draw_glyph(t, px, top, col, ga);
}

float cpymo_backend_text_width(cpymo_str s, float single_character_size_in_logical_screen)
{
    if (s.len == 0 || !g_font_ok) return 0.0f;
    float pixel_h = single_character_size_in_logical_screen *
                    (float) g_emu_target_h / (float) g_emu_logical_h;
    if (pixel_h < 1.0f) pixel_h = 1.0f;
    float scale = stbtt_ScaleForPixelHeight(&g_font, pixel_h);
    int ascent = 0;
    stbtt_GetFontVMetrics(&g_font, &ascent, NULL, NULL);
    float baseline = scale * (float) ascent;
    int w = 0, h = 0;
    font_render(NULL, &w, &h, s, scale, baseline);
    return (float) w * (float) g_emu_logical_w / (float) g_emu_target_w;
}

/* ------------------------------------------------------------ save */

FILE * cpymo_backend_read_save(const char * gamedir, const char * name)
{
    const char * override = getenv("SHELF_EMU_SAVE_DIR");
    char path[1200];
    if (override && override[0])
        snprintf(path, sizeof(path), "%s/%s", override, name);
    else
        snprintf(path, sizeof(path), "%s/save/%s", gamedir, name);
    return fopen(path, "rb");
}

FILE * cpymo_backend_write_save(const char * gamedir, const char * name)
{
    const char * override = getenv("SHELF_EMU_SAVE_DIR");
    char path[1200];
    if (override && override[0]) {
        mkdir(override, 0777);
        snprintf(path, sizeof(path), "%s/%s", override, name);
    } else {
        char dir[1024];
        snprintf(dir, sizeof(dir), "%s/save", gamedir);
        mkdir(dir, 0777);
        snprintf(path, sizeof(path), "%s/%s", dir, name);
    }
    return fopen(path, "wb");
}

/* --------------------------------------------------------- lifecycle */

bool emu_backend_init(int logical_w, int logical_h, int target_w, int target_h,
                      const char * gamedir)
{
    if (logical_w <= 0 || logical_h <= 0 || target_w <= 0 || target_h <= 0)
        return false;
    g_emu_logical_w = logical_w;
    g_emu_logical_h = logical_h;
    g_emu_target_w = target_w;
    g_emu_target_h = target_h;
    g_emu_target = (uint16_t *) calloc((size_t) target_w * (size_t) target_h,
                                       sizeof(uint16_t));
    if (!g_emu_target) return false;
    font_init(gamedir);
    emu_log("[pymo] backend %dx%d logical -> %dx%d target, font=%s",
            logical_w, logical_h, target_w, target_h, g_font_ok ? "ok" : "missing");
    return true;
}

void emu_backend_shutdown(void)
{
    free(g_emu_target);
    g_emu_target = NULL;
    free(g_ttf);
    g_ttf = NULL;
    g_font_ok = false;
}

void emu_target_clear(void)
{
    if (g_emu_target)
        memset(g_emu_target, 0,
               (size_t) g_emu_target_w * (size_t) g_emu_target_h * sizeof(uint16_t));
}
