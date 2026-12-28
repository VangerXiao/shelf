#define _GNU_SOURCE
#include "ns_shelf_plot.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include <ft2build.h>
#include FT_FREETYPE_H
#include FT_SYNTHESIS_H

#include "utils/log.h"
#include "netsurf/content.h"
#include "netsurf/plot_style.h"

/* ---------------- Viewport & Clip ---------------- */

static uint16_t g_fb[NS_VIEW_W * NS_VIEW_H];
static int g_clip_x0 = 0;
static int g_clip_y0 = 0;
static int g_clip_x1 = NS_VIEW_W;
static int g_clip_y1 = NS_VIEW_H;

uint16_t * ns_shelf_plot_buffer(void)
{
    return g_fb;
}

static inline uint16_t ns_col_to_rgb565(colour c)
{
    uint32_t r = red_from_colour(c);
    uint32_t g = green_from_colour(c);
    uint32_t b = blue_from_colour(c);
    return (uint16_t) (((r >> 3) << 11) | ((g >> 2) << 5) | (b >> 3));
}

static inline uint16_t rgb_to_rgb565(uint8_t r, uint8_t g, uint8_t b)
{
    return (uint16_t) (((uint32_t)(r >> 3) << 11) |
                       ((uint32_t)(g >> 2) << 5) |
                       (uint32_t)(b >> 3));
}

static inline uint16_t blend_rgb565(uint16_t dst, uint8_t sr, uint8_t sg, uint8_t sb, uint8_t a)
{
    if (a == 0) return dst;
    if (a == 255) return rgb_to_rgb565(sr, sg, sb);
    uint32_t dr = ((dst >> 11) & 0x1F) * 255 / 31;
    uint32_t dg = ((dst >> 5) & 0x3F) * 255 / 63;
    uint32_t db = (dst & 0x1F) * 255 / 31;
    uint32_t ia = 255 - a;
    uint8_t r = (uint8_t) ((sr * a + dr * ia + 127) / 255);
    uint8_t g = (uint8_t) ((sg * a + dg * ia + 127) / 255);
    uint8_t b = (uint8_t) ((sb * a + db * ia + 127) / 255);
    return rgb_to_rgb565(r, g, b);
}

static inline void put_px(int x, int y, uint16_t px)
{
    if (x < g_clip_x0 || x >= g_clip_x1 || y < g_clip_y0 || y >= g_clip_y1) return;
    g_fb[y * NS_VIEW_W + x] = px;
}

static void fill_rect_raw(int x0, int y0, int x1, int y1, uint16_t px)
{
    if (x0 < g_clip_x0) x0 = g_clip_x0;
    if (y0 < g_clip_y0) y0 = g_clip_y0;
    if (x1 > g_clip_x1) x1 = g_clip_x1;
    if (y1 > g_clip_y1) y1 = g_clip_y1;
    if (x0 >= x1 || y0 >= y1) return;
    for (int y = y0; y < y1; y++) {
        uint16_t * row = g_fb + y * NS_VIEW_W + x0;
        int w = x1 - x0;
        for (int i = 0; i < w; i++) row[i] = px;
    }
}

void ns_shelf_plot_clear(uint32_t rgb24)
{
    uint16_t px = rgb_to_rgb565((rgb24 >> 16) & 0xFF, (rgb24 >> 8) & 0xFF, rgb24 & 0xFF);
    for (int i = 0; i < NS_VIEW_W * NS_VIEW_H; i++) g_fb[i] = px;
}

void ns_shelf_plot_draw_caret(int x, int y, int h)
{
    g_clip_x0 = 0; g_clip_y0 = 0;
    g_clip_x1 = NS_VIEW_W; g_clip_y1 = NS_VIEW_H;
    uint16_t col = rgb_to_rgb565(0x67, 0x50, 0xA4);
    fill_rect_raw(x, y, x + 2, y + (h > 2 ? h : 16), col);
}

/* ---------------- FreeType Font Engine + LRU Glyph Cache ---------------- */

#define GLYPH_CACHE_SIZE 1024

typedef struct {
    uint32_t cp;
    uint16_t px;
    uint8_t bold;
    uint8_t valid;
    int16_t adv;
    int16_t left;
    int16_t top;
    uint16_t w;
    uint16_t h;
    uint32_t stamp;
    uint8_t * alpha;
} glyph_entry_t;

static FT_Library g_ft;
static FT_Face g_face_primary;
static FT_Face g_face_cjk;
static FT_Face g_face_mono;
static glyph_entry_t g_gcache[GLYPH_CACHE_SIZE];
static uint32_t g_gstamp = 1;

static void glyph_cache_clear(void)
{
    for (int i = 0; i < GLYPH_CACHE_SIZE; i++) {
        free(g_gcache[i].alpha);
        g_gcache[i].alpha = NULL;
        g_gcache[i].valid = 0;
    }
}

static FT_Face load_face_try(const char * dir, const char * name)
{
    if (!dir || !name) return NULL;
    char path[512];
    snprintf(path, sizeof(path), "%s/%s", dir, name);
    if (access(path, R_OK) != 0) return NULL;
    FT_Face face = NULL;
    if (FT_New_Face(g_ft, path, 0, &face) == 0) return face;
    return NULL;
}

bool ns_shelf_plot_init(const char * font_dir)
{
    ns_shelf_plot_clear(0xFFFFFF);
    if (FT_Init_FreeType(&g_ft) != 0) {
        fprintf(stderr, "ns_shelf: FT_Init_FreeType failed\n");
        return false;
    }
    g_face_primary = load_face_try(font_dir, "ui.ttf");
    if (!g_face_primary) g_face_primary = load_face_try(font_dir, "latin.ttf");
    g_face_cjk = load_face_try(font_dir, "cjk.ttf");
    if (!g_face_primary) g_face_primary = g_face_cjk;
    if (!g_face_cjk) g_face_cjk = g_face_primary;
    g_face_mono = load_face_try(font_dir, "mono.ttf");
    if (!g_face_mono) g_face_mono = g_face_primary;

    if (!g_face_primary) {
        /* Fallback to system DejaVu font on Linux host */
        FT_New_Face(g_ft, "/usr/share/fonts/truetype/dejavu/DejaVuSans.ttf", 0, &g_face_primary);
        g_face_cjk = g_face_primary;
        g_face_mono = g_face_primary;
    }
    return g_face_primary != NULL;
}

void ns_shelf_plot_shutdown(void)
{
    glyph_cache_clear();
    if (g_face_mono && g_face_mono != g_face_primary && g_face_mono != g_face_cjk)
        FT_Done_Face(g_face_mono);
    if (g_face_cjk && g_face_cjk != g_face_primary)
        FT_Done_Face(g_face_cjk);
    if (g_face_primary)
        FT_Done_Face(g_face_primary);
    g_face_primary = g_face_cjk = g_face_mono = NULL;
    if (g_ft) {
        FT_Done_FreeType(g_ft);
        g_ft = NULL;
    }
}

static inline int fstyle_to_px(const plot_font_style_t * fstyle)
{
    if (!fstyle) return 16;
    /* size is 22:10 fixed-point in pt; at 96 dpi, px = pt * 96 / 72 = pt * 4 / 3 */
    int px = (int) (((int64_t) fstyle->size * 4) / (3 * PLOT_STYLE_SCALE));
    if (px < 10) px = 10;
    if (px > 48) px = 48;
    return px;
}

static size_t utf8_next(const char * s, size_t len, uint32_t * out_cp)
{
    if (len == 0) { *out_cp = 0; return 0; }
    const uint8_t * u = (const uint8_t *) s;
    uint8_t c0 = u[0];
    if (c0 < 0x80) { *out_cp = c0; return 1; }
    if ((c0 & 0xE0) == 0xC0 && len >= 2) {
        *out_cp = ((uint32_t)(c0 & 0x1F) << 6) | (u[1] & 0x3F);
        return 2;
    }
    if ((c0 & 0xF0) == 0xE0 && len >= 3) {
        *out_cp = ((uint32_t)(c0 & 0x0F) << 12) |
                  ((uint32_t)(u[1] & 0x3F) << 6) |
                  (u[2] & 0x3F);
        return 3;
    }
    if ((c0 & 0xF8) == 0xF0 && len >= 4) {
        *out_cp = ((uint32_t)(c0 & 0x07) << 18) |
                  ((uint32_t)(u[1] & 0x3F) << 12) |
                  ((uint32_t)(u[2] & 0x3F) << 6) |
                  (u[3] & 0x3F);
        return 4;
    }
    *out_cp = 0xFFFD;
    return 1;
}

static bool is_cjk_breakable(uint32_t cp)
{
    return (cp >= 0x2E80 && cp <= 0x9FFF) ||
           (cp >= 0xF900 && cp <= 0xFAFF) ||
           (cp >= 0xFF00 && cp <= 0xFFEF) ||
           (cp >= 0x3000 && cp <= 0x30FF) ||
           (cp >= 0xAC00 && cp <= 0xD7AF);
}

static const glyph_entry_t * get_glyph(uint32_t cp, int px, bool bold)
{
    uint32_t hash = (cp * 2654435761u) ^ ((uint32_t) px << 7) ^ (bold ? 0x5555u : 0u);
    int base = (int) (hash & (GLYPH_CACHE_SIZE - 1));
    int victim = base;
    uint32_t best_stamp = 0xFFFFFFFFu;
    for (int i = 0; i < 8; i++) {
        int idx = (base + i) & (GLYPH_CACHE_SIZE - 1);
        glyph_entry_t * e = &g_gcache[idx];
        if (e->valid && e->cp == cp && e->px == (uint16_t) px && e->bold == (uint8_t) bold) {
            e->stamp = ++g_gstamp;
            return e;
        }
        if (!e->valid) {
            victim = idx;
            break;
        }
        if (e->stamp < best_stamp) {
            best_stamp = e->stamp;
            victim = idx;
        }
    }

    glyph_entry_t * slot = &g_gcache[victim];
    free(slot->alpha);
    memset(slot, 0, sizeof(*slot));
    slot->cp = cp;
    slot->px = (uint16_t) px;
    slot->bold = (uint8_t) bold;
    slot->valid = 1;
    slot->stamp = ++g_gstamp;

    FT_Face face = g_face_primary;
    FT_UInt gid = face ? FT_Get_Char_Index(face, cp) : 0;
    if (gid == 0 && g_face_cjk && g_face_cjk != face) {
        FT_UInt cgid = FT_Get_Char_Index(g_face_cjk, cp);
        if (cgid != 0) {
            face = g_face_cjk;
            gid = cgid;
        }
    }
    if (!face) {
        slot->adv = (int16_t) (px / 2);
        return slot;
    }

    FT_Set_Pixel_Sizes(face, 0, (FT_UInt) px);
    if (FT_Load_Glyph(face, gid, FT_LOAD_DEFAULT) != 0) {
        slot->adv = (int16_t) (px / 2);
        return slot;
    }
    if (bold && face->glyph->format == FT_GLYPH_FORMAT_OUTLINE) {
        FT_GlyphSlot_Embolden(face->glyph);
    }
    if (FT_Render_Glyph(face->glyph, FT_RENDER_MODE_NORMAL) != 0) {
        slot->adv = (int16_t) (px / 2);
        return slot;
    }

    FT_Bitmap * bm = &face->glyph->bitmap;
    slot->adv = (int16_t) ((face->glyph->advance.x + 32) >> 6);
    if (slot->adv <= 0 && cp == ' ') slot->adv = (int16_t) (px / 3 + 1);
    slot->left = (int16_t) face->glyph->bitmap_left;
    slot->top = (int16_t) face->glyph->bitmap_top;
    slot->w = (uint16_t) bm->width;
    slot->h = (uint16_t) bm->rows;
    if (slot->w > 0 && slot->h > 0 && bm->buffer) {
        size_t sz = (size_t) slot->w * slot->h;
        slot->alpha = (uint8_t *) malloc(sz);
        if (slot->alpha) {
            int pitch = bm->pitch < 0 ? -bm->pitch : bm->pitch;
            for (int r = 0; r < (int) slot->h; r++) {
                memcpy(slot->alpha + (size_t) r * slot->w,
                       bm->buffer + (size_t) r * pitch, slot->w);
            }
        }
    }
    return slot;
}

/* ---------------- NetSurf Layout Table ---------------- */

static nserror shelf_layout_width(const plot_font_style_t * fstyle,
                                  const char * string, size_t length, int * width)
{
    int px = fstyle_to_px(fstyle);
    bool bold = fstyle && fstyle->weight >= 600;
    int w = 0;
    size_t pos = 0;
    while (pos < length) {
        uint32_t cp = 0;
        size_t step = utf8_next(string + pos, length - pos, &cp);
        if (step == 0) break;
        const glyph_entry_t * g = get_glyph(cp, px, bold);
        w += g ? g->adv : (px / 2);
        pos += step;
    }
    *width = w;
    return NSERROR_OK;
}

static nserror shelf_layout_position(const plot_font_style_t * fstyle,
                                     const char * string, size_t length, int x,
                                     size_t * char_offset, int * actual_x)
{
    int px = fstyle_to_px(fstyle);
    bool bold = fstyle && fstyle->weight >= 600;
    int w = 0;
    size_t pos = 0;
    while (pos < length) {
        uint32_t cp = 0;
        size_t step = utf8_next(string + pos, length - pos, &cp);
        if (step == 0) break;
        const glyph_entry_t * g = get_glyph(cp, px, bold);
        int adv = g ? g->adv : (px / 2);
        if (w + adv / 2 >= x) {
            *char_offset = pos;
            *actual_x = w;
            return NSERROR_OK;
        }
        w += adv;
        pos += step;
    }
    *char_offset = length;
    *actual_x = w;
    return NSERROR_OK;
}

static nserror shelf_layout_split(const plot_font_style_t * fstyle,
                                  const char * string, size_t length, int x,
                                  size_t * char_offset, int * actual_x)
{
    int px = fstyle_to_px(fstyle);
    bool bold = fstyle && fstyle->weight >= 600;
    int w = 0;
    size_t pos = 0;
    size_t last_break = 0;
    int last_break_x = 0;

    while (pos < length) {
        uint32_t cp = 0;
        size_t step = utf8_next(string + pos, length - pos, &cp);
        if (step == 0) break;
        const glyph_entry_t * g = get_glyph(cp, px, bold);
        int adv = g ? g->adv : (px / 2);

        if (w + adv > x && pos > 0) {
            if (last_break > 0) {
                *char_offset = last_break;
                *actual_x = last_break_x;
                return NSERROR_OK;
            }
            /* CJK or long unbreakable token: split before current char if CJK,
             * otherwise keep scanning for the first space or breakable CJK. */
            if (is_cjk_breakable(cp)) {
                *char_offset = pos;
                *actual_x = w;
                return NSERROR_OK;
            }
            /* Look ahead for next space or CJK */
            w += adv;
            pos += step;
            while (pos < length) {
                uint32_t ncp = 0;
                size_t nstep = utf8_next(string + pos, length - pos, &ncp);
                if (nstep == 0) break;
                if (ncp == ' ' || is_cjk_breakable(ncp)) {
                    *char_offset = pos;
                    *actual_x = w;
                    return NSERROR_OK;
                }
                const glyph_entry_t * ng = get_glyph(ncp, px, bold);
                w += ng ? ng->adv : (px / 2);
                pos += nstep;
            }
            *char_offset = length;
            *actual_x = w;
            return NSERROR_OK;
        }

        if (cp == ' ') {
            last_break = pos;
            last_break_x = w;
        } else if (is_cjk_breakable(cp)) {
            /* Allow wrapping right after CJK character */
            last_break = pos + step;
            last_break_x = w + adv;
        }
        w += adv;
        pos += step;
    }

    *char_offset = length;
    *actual_x = w;
    return NSERROR_OK;
}

struct gui_layout_table ns_shelf_layout_table = {
    .width = shelf_layout_width,
    .position = shelf_layout_position,
    .split = shelf_layout_split,
};

/* ---------------- NetSurf Bitmap Table ---------------- */

struct bitmap {
    int width;
    int height;
    bool opaque;
    size_t bytes;
    uint8_t * pixdata;
};

#define MAX_SINGLE_BITMAP_PIXELS (768LL * 768LL)
#define MAX_TOTAL_BITMAP_BYTES   (6u * 1024u * 1024u)
static size_t g_total_bitmap_bytes;

static void * shelf_bitmap_create(int width, int height, enum gui_bitmap_flags flags)
{
    if (width <= 0 || height <= 0) return NULL;
    /* Guard against huge hero images (e.g. Apple product pages) OOM-killing
     * the 64 MiB R1 device. */
    if ((int64_t) width * (int64_t) height > MAX_SINGLE_BITMAP_PIXELS) return NULL;
    size_t sz = (size_t) width * (size_t) height * 4u;
    if (g_total_bitmap_bytes + sz > MAX_TOTAL_BITMAP_BYTES) return NULL;
    struct bitmap * bm = (struct bitmap *) calloc(1, sizeof(*bm));
    if (!bm) return NULL;
    bm->pixdata = (flags & BITMAP_CLEAR) ? (uint8_t *) calloc(1, sz) : (uint8_t *) malloc(sz);
    if (!bm->pixdata) {
        free(bm);
        return NULL;
    }
    bm->width = width;
    bm->height = height;
    bm->bytes = sz;
    bm->opaque = (flags & BITMAP_OPAQUE) != 0;
    g_total_bitmap_bytes += sz;
    return bm;
}

static void shelf_bitmap_destroy(void * bitmap)
{
    struct bitmap * bm = (struct bitmap *) bitmap;
    if (!bm) return;
    if (g_total_bitmap_bytes >= bm->bytes) g_total_bitmap_bytes -= bm->bytes;
    else g_total_bitmap_bytes = 0;
    free(bm->pixdata);
    free(bm);
}

static void shelf_bitmap_set_opaque(void * bitmap, bool opaque)
{
    struct bitmap * bm = (struct bitmap *) bitmap;
    if (bm) bm->opaque = opaque;
}

static bool shelf_bitmap_get_opaque(void * bitmap)
{
    struct bitmap * bm = (struct bitmap *) bitmap;
    return bm ? bm->opaque : false;
}

static unsigned char * shelf_bitmap_get_buffer(void * bitmap)
{
    struct bitmap * bm = (struct bitmap *) bitmap;
    return bm ? bm->pixdata : NULL;
}

static size_t shelf_bitmap_get_rowstride(void * bitmap)
{
    struct bitmap * bm = (struct bitmap *) bitmap;
    return bm ? (size_t) bm->width * 4u : 0;
}

static int shelf_bitmap_get_width(void * bitmap)
{
    struct bitmap * bm = (struct bitmap *) bitmap;
    return bm ? bm->width : 0;
}

static int shelf_bitmap_get_height(void * bitmap)
{
    struct bitmap * bm = (struct bitmap *) bitmap;
    return bm ? bm->height : 0;
}

static void shelf_bitmap_modified(void * bitmap)
{
    (void) bitmap;
}

static nserror shelf_bitmap_render(struct bitmap * bitmap, struct hlcache_handle * content)
{
    (void) bitmap;
    (void) content;
    return NSERROR_NOT_IMPLEMENTED;
}

struct gui_bitmap_table ns_shelf_bitmap_table = {
    .create = shelf_bitmap_create,
    .destroy = shelf_bitmap_destroy,
    .set_opaque = shelf_bitmap_set_opaque,
    .get_opaque = shelf_bitmap_get_opaque,
    .get_buffer = shelf_bitmap_get_buffer,
    .get_rowstride = shelf_bitmap_get_rowstride,
    .get_width = shelf_bitmap_get_width,
    .get_height = shelf_bitmap_get_height,
    .modified = shelf_bitmap_modified,
    .render = shelf_bitmap_render,
};

/* ---------------- NetSurf Plotters (Direct RGB565) ---------------- */

static nserror plot_clip(const struct redraw_context * ctx, const struct rect * clip)
{
    (void) ctx;
    if (!clip) {
        g_clip_x0 = 0; g_clip_y0 = 0;
        g_clip_x1 = NS_VIEW_W; g_clip_y1 = NS_VIEW_H;
        return NSERROR_OK;
    }
    g_clip_x0 = clip->x0 < 0 ? 0 : (clip->x0 > NS_VIEW_W ? NS_VIEW_W : clip->x0);
    g_clip_y0 = clip->y0 < 0 ? 0 : (clip->y0 > NS_VIEW_H ? NS_VIEW_H : clip->y0);
    g_clip_x1 = clip->x1 < 0 ? 0 : (clip->x1 > NS_VIEW_W ? NS_VIEW_W : clip->x1);
    g_clip_y1 = clip->y1 < 0 ? 0 : (clip->y1 > NS_VIEW_H ? NS_VIEW_H : clip->y1);
    return NSERROR_OK;
}

static void draw_line_raw(int x0, int y0, int x1, int y1, uint16_t px, int sw,
                          plot_operation_type_t style)
{
    if (sw < 1) sw = 1;
    if (y0 == y1 && style == PLOT_OP_TYPE_SOLID) {
        if (x0 > x1) { int t = x0; x0 = x1; x1 = t; }
        fill_rect_raw(x0, y0 - sw / 2, x1 + 1, y0 - sw / 2 + sw, px);
        return;
    }
    if (x0 == x1 && style == PLOT_OP_TYPE_SOLID) {
        if (y0 > y1) { int t = y0; y0 = y1; y1 = t; }
        fill_rect_raw(x0 - sw / 2, y0, x0 - sw / 2 + sw, y1 + 1, px);
        return;
    }
    int dx = abs(x1 - x0), sx = x0 < x1 ? 1 : -1;
    int dy = -abs(y1 - y0), sy = y0 < y1 ? 1 : -1;
    int err = dx + dy;
    int step = 0;
    for (;;) {
        bool draw = true;
        if (style == PLOT_OP_TYPE_DOT) draw = ((step / 2) & 1) == 0;
        else if (style == PLOT_OP_TYPE_DASH) draw = ((step / 5) & 1) == 0;
        if (draw) {
            if (sw == 1) put_px(x0, y0, px);
            else fill_rect_raw(x0 - sw / 2, y0 - sw / 2, x0 - sw / 2 + sw, y0 - sw / 2 + sw, px);
        }
        if (x0 == x1 && y0 == y1) break;
        int e2 = 2 * err;
        if (e2 >= dy) { err += dy; x0 += sx; }
        if (e2 <= dx) { err += dx; y0 += sy; }
        step++;
    }
}

static nserror plot_line(const struct redraw_context * ctx,
                         const plot_style_t * pstyle, const struct rect * line)
{
    (void) ctx;
    if (!pstyle || !line || pstyle->stroke_type == PLOT_OP_TYPE_NONE) return NSERROR_OK;
    if (pstyle->stroke_colour == NS_TRANSPARENT) return NSERROR_OK;
    int sw = plot_style_fixed_to_int(pstyle->stroke_width);
    draw_line_raw(line->x0, line->y0, line->x1, line->y1,
                  ns_col_to_rgb565(pstyle->stroke_colour), sw, pstyle->stroke_type);
    return NSERROR_OK;
}

static nserror plot_rectangle(const struct redraw_context * ctx,
                              const plot_style_t * pstyle, const struct rect * r)
{
    (void) ctx;
    if (!pstyle || !r) return NSERROR_OK;
    if (pstyle->fill_type != PLOT_OP_TYPE_NONE && pstyle->fill_colour != NS_TRANSPARENT) {
        fill_rect_raw(r->x0, r->y0, r->x1, r->y1, ns_col_to_rgb565(pstyle->fill_colour));
    }
    if (pstyle->stroke_type != PLOT_OP_TYPE_NONE && pstyle->stroke_colour != NS_TRANSPARENT) {
        int sw = plot_style_fixed_to_int(pstyle->stroke_width);
        if (sw < 1) sw = 1;
        uint16_t sc = ns_col_to_rgb565(pstyle->stroke_colour);
        draw_line_raw(r->x0, r->y0, r->x1 - 1, r->y0, sc, sw, pstyle->stroke_type);
        draw_line_raw(r->x0, r->y1 - 1, r->x1 - 1, r->y1 - 1, sc, sw, pstyle->stroke_type);
        draw_line_raw(r->x0, r->y0, r->x0, r->y1 - 1, sc, sw, pstyle->stroke_type);
        draw_line_raw(r->x1 - 1, r->y0, r->x1 - 1, r->y1 - 1, sc, sw, pstyle->stroke_type);
    }
    return NSERROR_OK;
}

static nserror plot_disc(const struct redraw_context * ctx,
                         const plot_style_t * pstyle, int x, int y, int radius)
{
    (void) ctx;
    if (!pstyle || radius <= 0) return NSERROR_OK;
    if (radius > 2048) radius = 2048;
    if (pstyle->fill_type != PLOT_OP_TYPE_NONE && pstyle->fill_colour != NS_TRANSPARENT) {
        uint16_t fc = ns_col_to_rgb565(pstyle->fill_colour);
        int64_t r2 = (int64_t) radius * (int64_t) radius;
        int dy0 = -radius;
        int dy1 = radius;
        if (y + dy0 < g_clip_y0) dy0 = g_clip_y0 - y;
        if (y + dy1 >= g_clip_y1) dy1 = g_clip_y1 - 1 - y;
        for (int dy = dy0; dy <= dy1; dy++) {
            int64_t rem = r2 - (int64_t) dy * (int64_t) dy;
            if (rem < 0) continue;
            int dx = (int) sqrt((double) rem);
            fill_rect_raw(x - dx, y + dy, x + dx + 1, y + dy + 1, fc);
        }
    }
    if (pstyle->stroke_type != PLOT_OP_TYPE_NONE && pstyle->stroke_colour != NS_TRANSPARENT) {
        uint16_t sc = ns_col_to_rgb565(pstyle->stroke_colour);
        int cx = radius, cy = 0, err = 1 - cx;
        while (cx >= cy) {
            put_px(x + cx, y + cy, sc); put_px(x + cy, y + cx, sc);
            put_px(x - cy, y + cx, sc); put_px(x - cx, y + cy, sc);
            put_px(x - cx, y - cy, sc); put_px(x - cy, y - cx, sc);
            put_px(x + cy, y - cx, sc); put_px(x + cx, y - cy, sc);
            cy++;
            if (err < 0) err += 2 * cy + 1;
            else { cx--; err += 2 * (cy - cx + 1); }
        }
    }
    return NSERROR_OK;
}

static nserror plot_arc(const struct redraw_context * ctx,
                        const plot_style_t * pstyle, int x, int y,
                        int radius, int angle1, int angle2)
{
    (void) ctx;
    if (!pstyle || radius <= 0 || pstyle->stroke_type == PLOT_OP_TYPE_NONE) return NSERROR_OK;
    uint16_t sc = ns_col_to_rgb565(pstyle->stroke_colour);
    if (angle2 < angle1) angle2 += 360;
    int steps = radius * 2;
    if (steps < 12) steps = 12;
    if (steps > 120) steps = 120;
    int px0 = 0, py0 = 0;
    for (int i = 0; i <= steps; i++) {
        float deg = angle1 + (float) (angle2 - angle1) * i / steps;
        float rad = deg * 3.14159265f / 180.0f;
        int px1 = x + (int) lroundf(cosf(rad) * radius);
        int py1 = y - (int) lroundf(sinf(rad) * radius);
        if (i > 0) draw_line_raw(px0, py0, px1, py1, sc, 1, pstyle->stroke_type);
        px0 = px1; py0 = py1;
    }
    return NSERROR_OK;
}

static nserror plot_polygon(const struct redraw_context * ctx,
                            const plot_style_t * pstyle, const int * p, unsigned int n)
{
    (void) ctx;
    if (!pstyle || !p || n < 3 || pstyle->fill_type == PLOT_OP_TYPE_NONE) return NSERROR_OK;
    if (pstyle->fill_colour == NS_TRANSPARENT) return NSERROR_OK;
    uint16_t fc = ns_col_to_rgb565(pstyle->fill_colour);
    int min_y = p[1], max_y = p[1];
    for (unsigned int i = 1; i < n; i++) {
        int yy = p[i * 2 + 1];
        if (yy < min_y) min_y = yy;
        if (yy > max_y) max_y = yy;
    }
    if (min_y < g_clip_y0) min_y = g_clip_y0;
    if (max_y >= g_clip_y1) max_y = g_clip_y1 - 1;
    int nodes[64];
    for (int y = min_y; y <= max_y; y++) {
        int nc = 0;
        unsigned int j = n - 1;
        for (unsigned int i = 0; i < n; i++) {
            int yi = p[i * 2 + 1], yj = p[j * 2 + 1];
            int xi = p[i * 2], xj = p[j * 2];
            if ((yi < y && yj >= y) || (yj < y && yi >= y)) {
                if (nc < 64) {
                    int64_t num = (int64_t)(y - yi) * (int64_t)(xj - xi);
                    nodes[nc++] = xi + (int)(num / (yj - yi));
                }
            }
            j = i;
        }
        for (int a = 0; a < nc - 1; a++) {
            for (int b = a + 1; b < nc; b++) {
                if (nodes[b] < nodes[a]) { int t = nodes[a]; nodes[a] = nodes[b]; nodes[b] = t; }
            }
        }
        for (int k = 0; k + 1 < nc; k += 2) {
            fill_rect_raw(nodes[k], y, nodes[k + 1] + 1, y + 1, fc);
        }
    }
    return NSERROR_OK;
}

static nserror plot_path(const struct redraw_context * ctx,
                         const plot_style_t * pstyle, const float * p,
                         unsigned int n, const float transform[6])
{
    if (!pstyle || !p || n == 0) return NSERROR_OK;
    int pts[128 * 2];
    unsigned int pc = 0;
    float cx = 0, cy = 0;
    unsigned int i = 0;
    while (i < n && pc < 128) {
        int cmd = (int) p[i++];
        if (cmd == PLOTTER_PATH_MOVE && i + 1 < n) {
            cx = p[i]; cy = p[i + 1]; i += 2;
            float tx = transform ? (cx * transform[0] + cy * transform[2] + transform[4]) : cx;
            float ty = transform ? (cx * transform[1] + cy * transform[3] + transform[5]) : cy;
            pts[pc * 2] = (int) lroundf(tx);
            pts[pc * 2 + 1] = (int) lroundf(ty);
            pc++;
        } else if (cmd == PLOTTER_PATH_LINE && i + 1 < n) {
            cx = p[i]; cy = p[i + 1]; i += 2;
            float tx = transform ? (cx * transform[0] + cy * transform[2] + transform[4]) : cx;
            float ty = transform ? (cx * transform[1] + cy * transform[3] + transform[5]) : cy;
            pts[pc * 2] = (int) lroundf(tx);
            pts[pc * 2 + 1] = (int) lroundf(ty);
            pc++;
        } else if (cmd == PLOTTER_PATH_BEZIER && i + 5 < n) {
            cx = p[i + 4]; cy = p[i + 5]; i += 6;
            float tx = transform ? (cx * transform[0] + cy * transform[2] + transform[4]) : cx;
            float ty = transform ? (cx * transform[1] + cy * transform[3] + transform[5]) : cy;
            pts[pc * 2] = (int) lroundf(tx);
            pts[pc * 2 + 1] = (int) lroundf(ty);
            pc++;
        } else if (cmd == PLOTTER_PATH_CLOSE) {
            break;
        } else {
            break;
        }
    }
    if (pc >= 3 && pstyle->fill_type != PLOT_OP_TYPE_NONE && pstyle->fill_colour != NS_TRANSPARENT) {
        plot_polygon(ctx, pstyle, pts, pc);
    }
    if (pc >= 2 && pstyle->stroke_type != PLOT_OP_TYPE_NONE && pstyle->stroke_colour != NS_TRANSPARENT) {
        uint16_t sc = ns_col_to_rgb565(pstyle->stroke_colour);
        int sw = plot_style_fixed_to_int(pstyle->stroke_width);
        for (unsigned int k = 0; k + 1 < pc; k++) {
            draw_line_raw(pts[k * 2], pts[k * 2 + 1], pts[(k + 1) * 2], pts[(k + 1) * 2 + 1],
                          sc, sw, pstyle->stroke_type);
        }
    }
    return NSERROR_OK;
}

static void blit_bitmap_once(const struct bitmap * bm, int dx, int dy, int dw, int dh)
{
    if (!bm || !bm->pixdata || bm->width <= 0 || bm->height <= 0 || dw <= 0 || dh <= 0) return;
    int x0 = dx < g_clip_x0 ? g_clip_x0 : dx;
    int y0 = dy < g_clip_y0 ? g_clip_y0 : dy;
    int x1 = dx + dw > g_clip_x1 ? g_clip_x1 : dx + dw;
    int y1 = dy + dh > g_clip_y1 ? g_clip_y1 : dy + dh;
    if (x0 >= x1 || y0 >= y1) return;

    int sw = bm->width;
    int sh = bm->height;
    bool opaque = bm->opaque;

    for (int y = y0; y < y1; y++) {
        int sy = (int) (((int64_t)(y - dy) * sh) / dh);
        if (sy < 0) sy = 0;
        if (sy >= sh) sy = sh - 1;
        const uint8_t * srow = bm->pixdata + (size_t) sy * sw * 4u;
        uint16_t * drow = g_fb + y * NS_VIEW_W;
        for (int x = x0; x < x1; x++) {
            int sx = (int) (((int64_t)(x - dx) * sw) / dw);
            if (sx < 0) sx = 0;
            if (sx >= sw) sx = sw - 1;
            const uint8_t * sp = srow + sx * 4;
            if (opaque || sp[3] == 255) {
                drow[x] = rgb_to_rgb565(sp[0], sp[1], sp[2]);
            } else if (sp[3] > 0) {
                drow[x] = blend_rgb565(drow[x], sp[0], sp[1], sp[2], sp[3]);
            }
        }
    }
}

static nserror plot_bitmap(const struct redraw_context * ctx,
                           struct bitmap * bitmap, int x, int y,
                           int width, int height, colour bg, bitmap_flags_t flags)
{
    (void) ctx;
    (void) bg;
    if (!bitmap || width <= 0 || height <= 0) return NSERROR_OK;
    bool rx = (flags & BITMAPF_REPEAT_X) != 0;
    bool ry = (flags & BITMAPF_REPEAT_Y) != 0;
    if (!rx && !ry) {
        blit_bitmap_once(bitmap, x, y, width, height);
        return NSERROR_OK;
    }
    int start_x = x, end_x = x + width;
    int start_y = y, end_y = y + height;
    if (rx) {
        while (start_x > g_clip_x0) start_x -= width;
        end_x = g_clip_x1;
    }
    if (ry) {
        while (start_y > g_clip_y0) start_y -= height;
        end_y = g_clip_y1;
    }
    for (int ty = start_y; ty < end_y; ty += height) {
        for (int tx = start_x; tx < end_x; tx += width) {
            blit_bitmap_once(bitmap, tx, ty, width, height);
        }
    }
    return NSERROR_OK;
}

static nserror plot_text(const struct redraw_context * ctx,
                         const plot_font_style_t * fstyle,
                         int x, int y, const char * text, size_t length)
{
    (void) ctx;
    if (!fstyle || !text || length == 0) return NSERROR_OK;
    if (fstyle->foreground == NS_TRANSPARENT) return NSERROR_OK;

    int px = fstyle_to_px(fstyle);
    bool bold = fstyle->weight >= 600;
    uint8_t fr = (uint8_t) red_from_colour(fstyle->foreground);
    uint8_t fg = (uint8_t) green_from_colour(fstyle->foreground);
    uint8_t fb = (uint8_t) blue_from_colour(fstyle->foreground);

    int pen_x = x;
    size_t pos = 0;
    while (pos < length) {
        uint32_t cp = 0;
        size_t step = utf8_next(text + pos, length - pos, &cp);
        if (step == 0) break;
        const glyph_entry_t * g = get_glyph(cp, px, bold);
        if (g) {
            if (g->alpha && g->w > 0 && g->h > 0) {
                int gx0 = pen_x + g->left;
                int gy0 = y - g->top;
                int rx0 = gx0 < g_clip_x0 ? g_clip_x0 : gx0;
                int ry0 = gy0 < g_clip_y0 ? g_clip_y0 : gy0;
                int rx1 = gx0 + g->w > g_clip_x1 ? g_clip_x1 : gx0 + g->w;
                int ry1 = gy0 + g->h > g_clip_y1 ? g_clip_y1 : gy0 + g->h;
                for (int py = ry0; py < ry1; py++) {
                    const uint8_t * arow = g->alpha + (size_t)(py - gy0) * g->w;
                    uint16_t * drow = g_fb + py * NS_VIEW_W;
                    for (int px_i = rx0; px_i < rx1; px_i++) {
                        uint8_t a = arow[px_i - gx0];
                        if (a > 0) drow[px_i] = blend_rgb565(drow[px_i], fr, fg, fb, a);
                    }
                }
            }
            pen_x += g->adv;
        }
        pos += step;
    }
    return NSERROR_OK;
}

const struct plotter_table ns_shelf_plotters = {
    .clip = plot_clip,
    .arc = plot_arc,
    .disc = plot_disc,
    .line = plot_line,
    .rectangle = plot_rectangle,
    .polygon = plot_polygon,
    .path = plot_path,
    .bitmap = plot_bitmap,
    .text = plot_text,
    .option_knockout = true,
};
