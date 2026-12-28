#define _GNU_SOURCE
#include "shelf_image.h"
#include "shelf.h"

#include "libs/lodepng/lodepng.h"
#include "libs/tjpgd/tjpgd.h"

#ifdef SHELF_HAVE_LIBPNG
#include <png.h>
#endif

#ifndef HOST_PREVIEW
#include <stdio.h>
#include <setjmp.h>
#include <jpeglib.h>
#else
#include <setjmp.h>
#endif

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>

#ifdef SHELF_HAVE_LIBPNG
#define IMG_MAX_PNG_PIXELS  64000000u
#else
#define IMG_MAX_PNG_PIXELS  2500000u
#endif
#define IMG_MAX_BMP_PIXELS  2500000u
#define IMG_MAX_JPEG_PIXELS 1500000u
#define IMG_MAX_DIM         16384

static uint16_t rd16be(const uint8_t * p) { return (uint16_t) ((p[0] << 8) | p[1]); }
static uint32_t rd32be(const uint8_t * p)
{
    return ((uint32_t) p[0] << 24) | ((uint32_t) p[1] << 16) |
           ((uint32_t) p[2] << 8) | p[3];
}
static uint16_t rd16le(const uint8_t * p) { return (uint16_t) (p[0] | (p[1] << 8)); }
static uint32_t rd32le(const uint8_t * p)
{
    return (uint32_t) p[0] | ((uint32_t) p[1] << 8) |
           ((uint32_t) p[2] << 16) | ((uint32_t) p[3] << 24);
}

bool shelf_image_ext_supported(const char * name)
{
    if (!name) return false;
    const char * dot = strrchr(name, '.');
    if (!dot) return false;
    return strcasecmp(dot, ".jpg") == 0 || strcasecmp(dot, ".jpeg") == 0 ||
           strcasecmp(dot, ".png") == 0 || strcasecmp(dot, ".bmp") == 0;
}

const char * shelf_image_format_name(shelf_image_fmt_t fmt)
{
    switch (fmt) {
    case SHELF_IMAGE_FMT_JPEG: return "JPEG";
    case SHELF_IMAGE_FMT_PNG: return "PNG";
    case SHELF_IMAGE_FMT_BMP: return "BMP";
    default: return "未知";
    }
}

static int exif_parse_orientation(const uint8_t * p, size_t len)
{
    if (len < 16 || memcmp(p, "Exif\0\0", 6) != 0) return 1;
    size_t base = 6;
    const uint8_t * t = p + base;
    size_t tl = len - base;
    bool le;
    if (t[0] == 'I' && t[1] == 'I') le = true;
    else if (t[0] == 'M' && t[1] == 'M') le = false;
    else return 1;
    if (tl < 8) return 1;
    uint32_t magic = le ? rd16le(t + 2) : rd16be(t + 2);
    if (magic != 42) return 1;
    uint32_t ifd = le ? rd32le(t + 4) : rd32be(t + 4);
    if (ifd + 2 > tl) return 1;
    uint16_t n = le ? rd16le(t + ifd) : rd16be(t + ifd);
    for (uint16_t i = 0; i < n; i++) {
        size_t e = (size_t) ifd + 2 + (size_t) i * 12;
        if (e + 12 > tl) break;
        uint16_t tag = le ? rd16le(t + e) : rd16be(t + e);
        uint16_t type = le ? rd16le(t + e + 2) : rd16be(t + e + 2);
        uint32_t count = le ? rd32le(t + e + 4) : rd32be(t + e + 4);
        if (tag != 0x0112 || type != 3 || count != 1) continue;
        int v = le ? rd16le(t + e + 8) : rd16be(t + e + 8);
        return (v >= 1 && v <= 8) ? v : 1;
    }
    return 1;
}

static bool probe_jpeg(FILE * f, shelf_image_info_t * info)
{
    info->format = SHELF_IMAGE_FMT_JPEG;
    if (fseek(f, 2, SEEK_SET) != 0) return false;
    int c;
    while ((c = fgetc(f)) != EOF) {
        if (c != 0xFF) continue;
        do { c = fgetc(f); } while (c == 0xFF);
        if (c == EOF) break;
        uint8_t marker = (uint8_t) c;
        if (marker == 0xD8 || marker == 0xD9 || marker == 0x01 ||
            (marker >= 0xD0 && marker <= 0xD7))
            continue;
        uint8_t lb[2];
        if (fread(lb, 1, 2, f) != 2) break;
        uint16_t len = rd16be(lb);
        if (len < 2) break;
        size_t payload = (size_t) len - 2;
        if (marker == 0xE1 && payload > 8 && payload < 65000) {
            uint8_t * ex = (uint8_t *) malloc(payload);
            if (ex) {
                if (fread(ex, 1, payload, f) == payload) {
                    int o = exif_parse_orientation(ex, payload);
                    if (o >= 1 && o <= 8) info->orientation = o;
                }
                free(ex);
            } else {
                fseek(f, (long) payload, SEEK_CUR);
            }
        } else if (marker >= 0xC0 && marker <= 0xCF && marker != 0xC4 &&
                   marker != 0xC8 && marker != 0xCC) {
            info->progressive = marker == 0xC2;
            if (payload >= 6) {
                uint8_t sb[6];
                if (fread(sb, 1, 6, f) != 6) return false;
                info->height = rd16be(sb + 1);
                info->width = rd16be(sb + 3);
            }
            if (marker == 0xC0 || marker == 0xC2) {
                info->supported = info->width > 0 && info->height > 0 &&
                                  info->width <= IMG_MAX_DIM && info->height <= IMG_MAX_DIM;
                if (!info->supported) snprintf(info->note, sizeof(info->note), "JPEG 尺寸无效");
#ifdef HOST_PREVIEW
                if (marker == 0xC2) {
                    info->supported = false;
                    snprintf(info->note, sizeof(info->note), "主机预览不支持渐进式 JPEG");
                }
#endif
            } else {
                info->supported = false;
                snprintf(info->note, sizeof(info->note),
                         "仅支持 Baseline/渐进式 JPEG");
            }
            return info->width > 0 && info->height > 0;
        } else {
            if (fseek(f, (long) payload, SEEK_CUR) != 0) break;
        }
        if (marker == 0xDA) break;
    }
    return info->width > 0 && info->height > 0;
}

static bool probe_png(FILE * f, shelf_image_info_t * info)
{
    info->format = SHELF_IMAGE_FMT_PNG;
    uint8_t h[24];
    if (fseek(f, 0, SEEK_SET) != 0 || fread(h, 1, sizeof(h), f) != sizeof(h))
        return false;
    static const uint8_t sig[8] = {0x89, 'P', 'N', 'G', 0x0D, 0x0A, 0x1A, 0x0A};
    if (memcmp(h, sig, 8) != 0) return false;
    info->width = (int) rd32be(h + 16);
    info->height = (int) rd32be(h + 20);
    if (info->width <= 0 || info->height <= 0 ||
        info->width > IMG_MAX_DIM || info->height > IMG_MAX_DIM)
        return false;
    uint64_t px = (uint64_t) info->width * (uint64_t) info->height;
    info->supported = px <= IMG_MAX_PNG_PIXELS;
    if (!info->supported) snprintf(info->note, sizeof(info->note), "PNG 像素过大（>250 万）");
    return true;
}

static bool probe_bmp(FILE * f, shelf_image_info_t * info)
{
    info->format = SHELF_IMAGE_FMT_BMP;
    uint8_t h[54];
    if (fseek(f, 0, SEEK_SET) != 0 || fread(h, 1, sizeof(h), f) != sizeof(h))
        return false;
    if (h[0] != 'B' || h[1] != 'M') return false;
    uint32_t off = rd32le(h + 10);
    uint32_t dib = rd32le(h + 14);
    if (dib < 40) return false;
    int32_t w = (int32_t) rd32le(h + 18);
    int32_t ht = (int32_t) rd32le(h + 22);
    uint16_t bpp = rd16le(h + 28);
    uint32_t comp = rd32le(h + 30);
    if (w < 0) w = -w;
    if (ht < 0) ht = -ht;
    if (w <= 0 || ht <= 0 || w > IMG_MAX_DIM || ht > IMG_MAX_DIM) return false;
    info->width = w;
    info->height = ht;
    info->orientation = 1;
    uint64_t px = (uint64_t) w * (uint64_t) ht;
    if (comp != 0 || (bpp != 24 && bpp != 32)) {
        info->supported = false;
        snprintf(info->note, sizeof(info->note), "BMP 仅支持 24/32 位未压缩");
    } else if (px > IMG_MAX_BMP_PIXELS) {
        info->supported = false;
        snprintf(info->note, sizeof(info->note), "BMP 像素过大");
    } else if (off >= (uint32_t) (54 + ((dib - 40)))) {
        info->supported = true;
    } else {
        info->supported = false;
        snprintf(info->note, sizeof(info->note), "BMP 数据偏移无效");
    }
    return true;
}

bool shelf_image_probe(const char * path, shelf_image_info_t * out)
{
    if (!out) return false;
    memset(out, 0, sizeof(*out));
    out->orientation = 1;
    if (!path || !path[0]) return false;
    struct stat st;
    if (stat(path, &st) != 0 || !S_ISREG(st.st_mode)) return false;
    out->file_size = (uint64_t) st.st_size;
    FILE * f = fopen(path, "rb");
    if (!f) return false;
    uint8_t head[12] = {0};
    size_t n = fread(head, 1, sizeof(head), f);
    bool ok = false;
    if (n >= 3 && head[0] == 0xFF && head[1] == 0xD8 && head[2] == 0xFF) {
        ok = probe_jpeg(f, out);
    } else if (n >= 8 && head[0] == 0x89 && head[1] == 'P' &&
               head[2] == 'N' && head[3] == 'G') {
        ok = probe_png(f, out);
    } else if (n >= 2 && head[0] == 'B' && head[1] == 'M') {
        ok = probe_bmp(f, out);
    }
    fclose(f);
    if (!out->supported && !out->note[0] && out->format == SHELF_IMAGE_FMT_UNKNOWN)
        snprintf(out->note, sizeof(out->note), "不是支持的图片格式");
    return ok;
}

/* ------------------------------------------------------- JPEG decode */

typedef struct {
    FILE * f;
    uint8_t * out;
    int w;
    int h;
} jpeg_ctx_t;

static size_t jpeg_in(JDEC * jd, uint8_t * buf, size_t n)
{
    jpeg_ctx_t * ctx = (jpeg_ctx_t *) jd->device;
    if (!ctx || !ctx->f) return 0;
    if (buf) return fread(buf, 1, n, ctx->f);
    return fseeko(ctx->f, (off_t) n, SEEK_CUR) == 0 ? n : 0;
}

static int jpeg_out(JDEC * jd, void * bitmap, JRECT * rect)
{
    jpeg_ctx_t * ctx = (jpeg_ctx_t *) jd->device;
    if (!ctx || !ctx->out || !bitmap) return 0;
    int x0 = rect->left;
    int y0 = rect->top;
    int rw = (int) rect->right - x0 + 1;
    int rh = (int) rect->bottom - y0 + 1;
    if (rw <= 0 || rh <= 0 || x0 < 0 || y0 < 0 ||
        x0 + rw > ctx->w || y0 + rh > ctx->h)
        return 1;
    const uint8_t * src = (const uint8_t *) bitmap;
    for (int y = 0; y < rh; y++) {
        uint8_t * dst = ctx->out + ((size_t) (y0 + y) * (size_t) ctx->w + (size_t) x0) * 3;
        const uint8_t * row = src + (size_t) y * (size_t) rw * 3;
        for (int x = 0; x < rw; x++) {
            /* TJpgDec emits B,G,R bytes. */
            dst[0] = row[2];
            dst[1] = row[1];
            dst[2] = row[0];
            dst += 3;
            row += 3;
        }
    }
    return 1;
}

#ifndef HOST_PREVIEW
typedef struct {
    struct jpeg_error_mgr pub;
    jmp_buf jump;
    struct jpeg_decompress_struct cinfo;
} shelf_jpeg_ctx_t;

static void shelf_jpeg_error_exit(j_common_ptr cinfo)
{
    shelf_jpeg_ctx_t * ctx = (shelf_jpeg_ctx_t *) cinfo->err;
    longjmp(ctx->jump, 1);
}

static bool decode_jpeg_progressive(const char * path, uint8_t ** out,
                                    int * out_w, int * out_h)
{
    *out = NULL;
    *out_w = *out_h = 0;
    FILE * f = fopen(path, "rb");
    if (!f) return false;
    shelf_jpeg_ctx_t * ctx = (shelf_jpeg_ctx_t *) calloc(1, sizeof(*ctx));
    if (!ctx) {
        fclose(f);
        return false;
    }
    uint8_t * volatile rgb = NULL;
    volatile bool created = false;
    if (setjmp(ctx->jump)) {
        free(rgb);
        if (created) jpeg_destroy_decompress(&ctx->cinfo);
        fclose(f);
        free(ctx);
        return false;
    }
    ctx->cinfo.err = jpeg_std_error(&ctx->pub);
    ctx->pub.error_exit = shelf_jpeg_error_exit;
    jpeg_create_decompress(&ctx->cinfo);
    created = true;
    jpeg_stdio_src(&ctx->cinfo, f);
    jpeg_read_header(&ctx->cinfo, TRUE);
    ctx->cinfo.out_color_space = JCS_RGB;
    uint64_t px = (uint64_t) ctx->cinfo.image_width *
                  (uint64_t) ctx->cinfo.image_height;
    unsigned denom = 1;
    while (denom < 8 && px / ((uint64_t) denom * denom) > IMG_MAX_JPEG_PIXELS)
        denom <<= 1;
    ctx->cinfo.scale_num = 1;
    ctx->cinfo.scale_denom = denom;
    jpeg_start_decompress(&ctx->cinfo);
    int sw = (int) ctx->cinfo.output_width;
    int sh = (int) ctx->cinfo.output_height;
    if (sw <= 0 || sh <= 0 || sw > IMG_MAX_DIM || sh > IMG_MAX_DIM ||
        (uint64_t) sw * (uint64_t) sh > (uint64_t) IMG_MAX_JPEG_PIXELS * 4) {
        jpeg_destroy_decompress(&ctx->cinfo);
        created = false;
        fclose(f);
        free(ctx);
        return false;
    }
    rgb = (uint8_t *) malloc((size_t) sw * (size_t) sh * 3u);
    if (!rgb) {
        jpeg_destroy_decompress(&ctx->cinfo);
        created = false;
        fclose(f);
        free(ctx);
        return false;
    }
    while (ctx->cinfo.output_scanline < ctx->cinfo.output_height) {
        JSAMPROW row = rgb + (size_t) ctx->cinfo.output_scanline *
                             (size_t) sw * 3u;
        if (jpeg_read_scanlines(&ctx->cinfo, &row, 1) != 1) {
            free(rgb);
            jpeg_destroy_decompress(&ctx->cinfo);
            created = false;
            fclose(f);
            free(ctx);
            return false;
        }
    }
    jpeg_finish_decompress(&ctx->cinfo);
    jpeg_destroy_decompress(&ctx->cinfo);
    created = false;
    fclose(f);
    free(ctx);
    *out = rgb;
    *out_w = sw;
    *out_h = sh;
    return true;
}
#endif

static bool decode_jpeg_rgb(const char * path, int box_w, int box_h,
                            uint8_t ** out_rgb, int * out_w, int * out_h)
{
    *out_rgb = NULL;
    *out_w = *out_h = 0;
    FILE * f = fopen(path, "rb");
    if (!f) return false;
    jpeg_ctx_t ctx;
    memset(&ctx, 0, sizeof(ctx));
    ctx.f = f;
    void * pool = malloc(16384);
    if (!pool) { fclose(f); return false; }
    JDEC jd;
    JRESULT rc = jd_prepare(&jd, jpeg_in, pool, 16384, &ctx);
    if (rc != JDR_OK) {
        free(pool);
        fclose(f);
        return false;
    }
    int limit = box_w > box_h ? box_w : box_h;
    if (limit < 64) limit = 64;
    limit *= 2;
    uint8_t scale = 0;
    while (JD_USE_SCALE && scale < 3 && (jd.width > (unsigned) (limit << scale) ||
                         jd.height > (unsigned) (limit << scale)))
        scale++;
    int sw = (int) ((jd.width + (1u << scale) - 1u) >> scale);
    int sh = (int) ((jd.height + (1u << scale) - 1u) >> scale);
    while (JD_USE_SCALE && scale < 3 && (uint64_t) sw * (uint64_t) sh > IMG_MAX_JPEG_PIXELS) {
        scale++;
        sw = (int) ((jd.width + (1u << scale) - 1u) >> scale);
        sh = (int) ((jd.height + (1u << scale) - 1u) >> scale);
    }
    if (sw <= 0 || sh <= 0 || sw > 2048 || sh > 2048 ||
        (uint64_t) sw * (uint64_t) sh > IMG_MAX_JPEG_PIXELS) {
        free(pool);
        fclose(f);
        return false;
    }
    uint8_t * rgb = (uint8_t *) malloc((size_t) sw * (size_t) sh * 3);
    if (!rgb) {
        free(pool);
        fclose(f);
        return false;
    }
    ctx.out = rgb;
    ctx.w = sw;
    ctx.h = sh;
    rc = jd_decomp(&jd, jpeg_out, scale);
    free(pool);
    fclose(f);
    if (rc != JDR_OK) {
        free(rgb);
        return false;
    }
    *out_rgb = rgb;
    *out_w = sw;
    *out_h = sh;
    return true;
}

/* -------------------------------------------------------- BMP decode */

static bool decode_bmp_rgb(const char * path, uint8_t ** out_rgb, int * out_w, int * out_h)
{
    *out_rgb = NULL;
    *out_w = *out_h = 0;
    FILE * f = fopen(path, "rb");
    if (!f) return false;
    uint8_t h[54];
    if (fread(h, 1, sizeof(h), f) != sizeof(h)) { fclose(f); return false; }
    uint32_t off = rd32le(h + 10);
    int32_t w = (int32_t) rd32le(h + 18);
    int32_t ht = (int32_t) rd32le(h + 22);
    uint16_t bpp = rd16le(h + 28);
    uint32_t comp = rd32le(h + 30);
    bool top_down = ht < 0;
    if (w < 0) w = -w;
    if (ht < 0) ht = -ht;
    if (w <= 0 || ht <= 0 || comp != 0 || (bpp != 24 && bpp != 32) ||
        (uint64_t) w * (uint64_t) ht > IMG_MAX_BMP_PIXELS) {
        fclose(f);
        return false;
    }
    size_t bytes_pp = bpp / 8;
    size_t row_stride = (((size_t) w * bytes_pp + 3) / 4) * 4;
    if (row_stride * (size_t) ht > 32u * 1024u * 1024u) { fclose(f); return false; }
    uint8_t * row = (uint8_t *) malloc(row_stride);
    uint8_t * rgb = (uint8_t *) malloc((size_t) w * (size_t) ht * 3);
    if (!row || !rgb) {
        free(row);
        free(rgb);
        fclose(f);
        return false;
    }
    for (int y = 0; y < ht; y++) {
        int dst_y = top_down ? y : (ht - 1 - y);
        if (fseek(f, (long) (off + (uint32_t) y * row_stride), SEEK_SET) != 0 ||
            fread(row, 1, row_stride, f) != row_stride) {
            free(row);
            free(rgb);
            fclose(f);
            return false;
        }
        uint8_t * dst = rgb + (size_t) dst_y * (size_t) w * 3;
        for (int x = 0; x < w; x++) {
            const uint8_t * p = row + (size_t) x * bytes_pp;
            dst[0] = p[2];
            dst[1] = p[1];
            dst[2] = p[0];
            dst += 3;
        }
    }
    free(row);
    fclose(f);
    *out_rgb = rgb;
    *out_w = w;
    *out_h = ht;
    return true;
}

/* ------------------------------------------------------- resampling */

static void oriented_dims(int sw, int sh, int orient, int * ow, int * oh)
{
    if (orient >= 5 && orient <= 8) {
        *ow = sh;
        *oh = sw;
    } else {
        *ow = sw;
        *oh = sh;
    }
}

static void map_to_src(int ox, int oy, int sw, int sh, int orient, int * sx, int * sy)
{
    switch (orient) {
    case 2: *sx = sw - 1 - ox; *sy = oy; break;
    case 3: *sx = sw - 1 - ox; *sy = sh - 1 - oy; break;
    case 4: *sx = ox;          *sy = sh - 1 - oy; break;
    case 5: *sx = oy;          *sy = ox; break;
    case 6: *sx = oy;          *sy = sh - 1 - ox; break;
    case 7: *sx = sw - 1 - oy; *sy = sh - 1 - ox; break;
    case 8: *sx = sw - 1 - oy; *sy = ox; break;
    default: *sx = ox;         *sy = oy; break;
    }
}

static uint16_t * resample_fit(const uint8_t * src, int sw, int sh, int comp,
                               int orient, int box_w, int box_h,
                               int * out_w, int * out_h)
{
    int ow, oh;
    oriented_dims(sw, sh, orient, &ow, &oh);
    if (ow <= 0 || oh <= 0 || box_w <= 0 || box_h <= 0) return NULL;
    int tw, th;
    if ((int64_t) ow * box_h >= (int64_t) oh * box_w) {
        tw = box_w;
        th = (int) ((int64_t) oh * box_w / ow);
    } else {
        th = box_h;
        tw = (int) ((int64_t) ow * box_h / oh);
    }
    if (tw < 1) tw = 1;
    if (th < 1) th = 1;
    if (tw > box_w) tw = box_w;
    if (th > box_h) th = box_h;
    uint16_t * out = (uint16_t *) malloc((size_t) tw * (size_t) th * sizeof(uint16_t));
    if (!out) return NULL;

    int step_x = (ow / tw) / 6;
    int step_y = (oh / th) / 6;
    if (step_x < 1) step_x = 1;
    if (step_y < 1) step_y = 1;
    for (int y = 0; y < th; y++) {
        int oy0 = (int) ((int64_t) y * oh / th);
        int oy1 = (int) ((int64_t) (y + 1) * oh / th);
        if (oy1 <= oy0) oy1 = oy0 + 1;
        if (oy1 > oh) oy1 = oh;
        for (int x = 0; x < tw; x++) {
            int ox0 = (int) ((int64_t) x * ow / tw);
            int ox1 = (int) ((int64_t) (x + 1) * ow / tw);
            if (ox1 <= ox0) ox1 = ox0 + 1;
            if (ox1 > ow) ox1 = ow;
            unsigned sum_r = 0, sum_g = 0, sum_b = 0, n = 0;
            for (int oy = oy0; oy < oy1; oy += step_y) {
                for (int ox = ox0; ox < ox1; ox += step_x) {
                    int sx, sy;
                    map_to_src(ox, oy, sw, sh, orient, &sx, &sy);
                    if (sx < 0 || sy < 0 || sx >= sw || sy >= sh) continue;
                    const uint8_t * p = src + ((size_t) sy * (size_t) sw + (size_t) sx) * (size_t) comp;
                    unsigned r = p[0], g = p[1], b = p[2];
                    if (comp == 4) {
                        unsigned a = p[3];
                        r = (r * a + 11u * (255 - a)) / 255u;
                        g = (g * a + 16u * (255 - a)) / 255u;
                        b = (b * a + 24u * (255 - a)) / 255u;
                    }
                    sum_r += r;
                    sum_g += g;
                    sum_b += b;
                    n++;
                }
            }
            if (n == 0) n = 1;
            unsigned r8 = sum_r / n, g8 = sum_g / n, b8 = sum_b / n;
            out[(size_t) y * (size_t) tw + (size_t) x] =
                (uint16_t) (((r8 >> 3) << 11) | ((g8 >> 2) << 5) | (b8 >> 3));
        }
    }
    *out_w = tw;
    *out_h = th;
    return out;
}

#ifdef SHELF_HAVE_LIBPNG
/* Streaming row-by-row PNG decoder + on-the-fly box-filter downscaler.
 * Uses only O(width) RAM (~16 KB for 4000px wide PNG) instead of allocating
 * the full uncompressed RGBA image (which would be 18-64 MB on a 64 MB R1). */
static bool decode_png_stream_fit_rgb24(const char * path, int box_w, int box_h,
                                        uint8_t ** out_rgb, int * out_w, int * out_h)
{
    *out_rgb = NULL;
    *out_w = *out_h = 0;
    FILE * f = fopen(path, "rb");
    if (!f) return false;

    png_structp png = png_create_read_struct(PNG_LIBPNG_VER_STRING, NULL, NULL, NULL);
    if (!png) { fclose(f); return false; }
    png_infop info = png_create_info_struct(png);
    if (!info) { png_destroy_read_struct(&png, NULL, NULL); fclose(f); return false; }

    uint8_t * volatile row = NULL;
    uint32_t * volatile acc = NULL;
    uint8_t * volatile out = NULL;
    if (setjmp(png_jmpbuf(png))) {
        free(row);
        free(acc);
        free(out);
        png_destroy_read_struct(&png, &info, NULL);
        fclose(f);
        return false;
    }

    png_init_io(png, f);
    png_read_info(png, info);

    int sw = (int) png_get_image_width(png, info);
    int sh = (int) png_get_image_height(png, info);
    int color_type = png_get_color_type(png, info);
    int bit_depth = png_get_bit_depth(png, info);
    int interlace = png_get_interlace_type(png, info);

    if (sw <= 0 || sh <= 0 || sw > IMG_MAX_DIM || sh > IMG_MAX_DIM ||
        (uint64_t) sw * (uint64_t) sh > IMG_MAX_PNG_PIXELS) {
        png_destroy_read_struct(&png, &info, NULL);
        fclose(f);
        return false;
    }

    /* Convert any PNG format cleanly to 8-bit RGBA. */
    if (bit_depth == 16) png_set_strip_16(png);
    if (color_type == PNG_COLOR_TYPE_PALETTE) png_set_palette_to_rgb(png);
    if (color_type == PNG_COLOR_TYPE_GRAY && bit_depth < 8)
        png_set_expand_gray_1_2_4_to_8(png);
    if (png_get_valid(png, info, PNG_INFO_tRNS)) png_set_tRNS_to_alpha(png);
    if (color_type == PNG_COLOR_TYPE_GRAY || color_type == PNG_COLOR_TYPE_GRAY_ALPHA)
        png_set_gray_to_rgb(png);
    if (color_type == PNG_COLOR_TYPE_RGB || color_type == PNG_COLOR_TYPE_GRAY ||
        color_type == PNG_COLOR_TYPE_PALETTE)
        png_set_filler(png, 0xFF, PNG_FILLER_AFTER);

    int tw, th;
    if ((int64_t) sw * box_h >= (int64_t) sh * box_w) {
        tw = box_w;
        th = (int) ((int64_t) sh * box_w / sw);
    } else {
        th = box_h;
        tw = (int) ((int64_t) sw * box_h / sh);
    }
    if (tw < 1) tw = 1;
    if (th < 1) th = 1;
    if (tw > sw && th > sh) { tw = sw; th = sh; }

    int passes = (interlace != PNG_INTERLACE_NONE) ? png_set_interlace_handling(png) : 1;
    png_read_update_info(png, info);

    size_t rowbytes = png_get_rowbytes(png, info);
    if (passes > 1 && (uint64_t) sw * (uint64_t) sh > 2500000u) {
        /* Interlaced huge PNG would need full-frame buffer; reject safely. */
        png_destroy_read_struct(&png, &info, NULL);
        fclose(f);
        return false;
    }

    out = (uint8_t *) malloc((size_t) tw * (size_t) th * 3u);
    if (!out) {
        png_destroy_read_struct(&png, &info, NULL);
        fclose(f);
        return false;
    }

    if (passes == 1) {
        row = (uint8_t *) malloc(rowbytes);
        acc = (uint32_t *) calloc((size_t) tw * 4u, sizeof(uint32_t));
        if (!row || !acc) {
            free(row); free(acc); free(out);
            png_destroy_read_struct(&png, &info, NULL);
            fclose(f);
            return false;
        }
        int cur_ty = 0;
        int next_y_end = (int) ((int64_t) 1 * sh / th);
        if (next_y_end < 1) next_y_end = 1;

        for (int sy = 0; sy < sh; sy++) {
            png_read_row(png, row, NULL);
            /* Accumulate horizontally into tw buckets. */
            for (int tx = 0; tx < tw; tx++) {
                int x0 = (int) ((int64_t) tx * sw / tw);
                int x1 = (int) ((int64_t) (tx + 1) * sw / tw);
                if (x1 <= x0) x1 = x0 + 1;
                if (x1 > sw) x1 = sw;
                int step = (x1 - x0) / 4;
                if (step < 1) step = 1;
                uint32_t sr = 0, sg = 0, sb = 0, cnt = 0;
                for (int sx = x0; sx < x1; sx += step) {
                    const uint8_t * p = row + (size_t) sx * 4u;
                    unsigned a = p[3];
                    unsigned r = p[0], g = p[1], b = p[2];
                    if (a < 255) {
                        r = (r * a + 11u * (255u - a)) / 255u;
                        g = (g * a + 16u * (255u - a)) / 255u;
                        b = (b * a + 24u * (255u - a)) / 255u;
                    }
                    sr += r; sg += g; sb += b; cnt++;
                }
                acc[(size_t) tx * 4u + 0] += sr;
                acc[(size_t) tx * 4u + 1] += sg;
                acc[(size_t) tx * 4u + 2] += sb;
                acc[(size_t) tx * 4u + 3] += cnt;
            }
            while (cur_ty < th && sy + 1 >= next_y_end) {
                uint8_t * dst = out + (size_t) cur_ty * (size_t) tw * 3u;
                for (int tx = 0; tx < tw; tx++) {
                    uint32_t n = acc[(size_t) tx * 4u + 3];
                    if (n == 0) n = 1;
                    dst[(size_t) tx * 3u + 0] = (uint8_t) (acc[(size_t) tx * 4u + 0] / n);
                    dst[(size_t) tx * 3u + 1] = (uint8_t) (acc[(size_t) tx * 4u + 1] / n);
                    dst[(size_t) tx * 3u + 2] = (uint8_t) (acc[(size_t) tx * 4u + 2] / n);
                }
                cur_ty++;
                if (cur_ty < th) {
                    int ny = (int) ((int64_t) (cur_ty + 1) * sh / th);
                    if (ny <= next_y_end) ny = next_y_end + 1;
                    if (ny > sh) ny = sh;
                    next_y_end = ny;
                    memset(acc, 0, (size_t) tw * 4u * sizeof(uint32_t));
                }
            }
        }
    } else {
        /* Small interlaced PNG: decode full RGBA then downsample. */
        uint8_t * full = (uint8_t *) malloc(rowbytes * (size_t) sh);
        png_bytep * ptrs = (png_bytep *) malloc((size_t) sh * sizeof(png_bytep));
        if (!full || !ptrs) {
            free(full); free(ptrs); free(out);
            png_destroy_read_struct(&png, &info, NULL);
            fclose(f);
            return false;
        }
        for (int y = 0; y < sh; y++) ptrs[y] = full + (size_t) y * rowbytes;
        png_read_image(png, ptrs);
        for (int y = 0; y < th; y++) {
            int sy = (int) ((int64_t) y * sh / th);
            uint8_t * dst = out + (size_t) y * (size_t) tw * 3u;
            const uint8_t * srow = full + (size_t) sy * rowbytes;
            for (int x = 0; x < tw; x++) {
                int sx = (int) ((int64_t) x * sw / tw);
                const uint8_t * p = srow + (size_t) sx * 4u;
                unsigned a = p[3];
                dst[(size_t) x * 3u + 0] = (uint8_t) ((p[0] * a + 11u * (255u - a)) / 255u);
                dst[(size_t) x * 3u + 1] = (uint8_t) ((p[1] * a + 16u * (255u - a)) / 255u);
                dst[(size_t) x * 3u + 2] = (uint8_t) ((p[2] * a + 24u * (255u - a)) / 255u);
            }
        }
        free(ptrs);
        free(full);
    }

    png_read_end(png, NULL);
    free(row);
    free(acc);
    png_destroy_read_struct(&png, &info, NULL);
    fclose(f);
    *out_rgb = out;
    *out_w = tw;
    *out_h = th;
    return true;
}

static bool write_rgb24_png(const char * path, const uint8_t * rgb, int w, int h)
{
    FILE * f = fopen(path, "wb");
    if (!f) return false;
    png_structp png = png_create_write_struct(PNG_LIBPNG_VER_STRING, NULL, NULL, NULL);
    if (!png) { fclose(f); return false; }
    png_infop info = png_create_info_struct(png);
    if (!info) { png_destroy_write_struct(&png, NULL); fclose(f); return false; }
    if (setjmp(png_jmpbuf(png))) {
        png_destroy_write_struct(&png, &info);
        fclose(f);
        return false;
    }
    png_init_io(png, f);
    /* Fast zlib level 1: encodes 360x360 in ~15 ms on MIPS with ~90 KB output. */
    png_set_compression_level(png, 1);
    png_set_IHDR(png, info, (png_uint_32) w, (png_uint_32) h, 8,
                 PNG_COLOR_TYPE_RGB, PNG_INTERLACE_NONE,
                 PNG_COMPRESSION_TYPE_BASE, PNG_FILTER_TYPE_BASE);
    png_write_info(png, info);
    for (int y = 0; y < h; y++) {
        png_write_row(png, (png_const_bytep) (rgb + (size_t) y * (size_t) w * 3u));
    }
    png_write_end(png, NULL);
    png_destroy_write_struct(&png, &info);
    return fclose(f) == 0;
}
#endif

static uint8_t * resample_fit_rgb24(const uint8_t * src, int sw, int sh, int comp,
                                    int orient, int box_w, int box_h,
                                    int * out_w, int * out_h)
{
    int ow, oh;
    oriented_dims(sw, sh, orient, &ow, &oh);
    if (ow <= 0 || oh <= 0 || box_w <= 0 || box_h <= 0) return NULL;
    int tw, th;
    if ((int64_t) ow * box_h >= (int64_t) oh * box_w) {
        tw = box_w;
        th = (int) ((int64_t) oh * box_w / ow);
    } else {
        th = box_h;
        tw = (int) ((int64_t) ow * box_h / oh);
    }
    if (tw < 1) tw = 1;
    if (th < 1) th = 1;
    if (tw > ow && th > oh) { tw = ow; th = oh; }
    uint8_t * out = (uint8_t *) malloc((size_t) tw * (size_t) th * 3u);
    if (!out) return NULL;

    int step_x = (ow / tw) / 6;
    int step_y = (oh / th) / 6;
    if (step_x < 1) step_x = 1;
    if (step_y < 1) step_y = 1;
    for (int y = 0; y < th; y++) {
        int oy0 = (int) ((int64_t) y * oh / th);
        int oy1 = (int) ((int64_t) (y + 1) * oh / th);
        if (oy1 <= oy0) oy1 = oy0 + 1;
        if (oy1 > oh) oy1 = oh;
        for (int x = 0; x < tw; x++) {
            int ox0 = (int) ((int64_t) x * ow / tw);
            int ox1 = (int) ((int64_t) (x + 1) * ow / tw);
            if (ox1 <= ox0) ox1 = ox0 + 1;
            if (ox1 > ow) ox1 = ow;
            unsigned sum_r = 0, sum_g = 0, sum_b = 0, n = 0;
            for (int oy = oy0; oy < oy1; oy += step_y) {
                for (int ox = ox0; ox < ox1; ox += step_x) {
                    int sx, sy;
                    map_to_src(ox, oy, sw, sh, orient, &sx, &sy);
                    if (sx < 0 || sy < 0 || sx >= sw || sy >= sh) continue;
                    const uint8_t * p = src + ((size_t) sy * (size_t) sw + (size_t) sx) * (size_t) comp;
                    unsigned r = p[0], g = p[1], b = p[2];
                    if (comp == 4) {
                        unsigned a = p[3];
                        r = (r * a + 11u * (255 - a)) / 255u;
                        g = (g * a + 16u * (255 - a)) / 255u;
                        b = (b * a + 24u * (255 - a)) / 255u;
                    }
                    sum_r += r; sum_g += g; sum_b += b; n++;
                }
            }
            if (n == 0) n = 1;
            uint8_t * dst = out + ((size_t) y * (size_t) tw + (size_t) x) * 3u;
            dst[0] = (uint8_t) (sum_r / n);
            dst[1] = (uint8_t) (sum_g / n);
            dst[2] = (uint8_t) (sum_b / n);
        }
    }
    *out_w = tw;
    *out_h = th;
    return out;
}

#ifndef SHELF_HAVE_LIBPNG
static bool decode_png_rgb(const char * path, const shelf_image_info_t * info,
                           uint8_t ** out_rgb, int * out_w, int * out_h, int * out_comp,
                           lv_draw_buf_t ** out_buf)
{
    *out_rgb = NULL;
    *out_buf = NULL;
    *out_w = *out_h = 0;
    *out_comp = 0;
    uint64_t px = (uint64_t) info->width * (uint64_t) info->height;
    if (px == 0 || px > IMG_MAX_PNG_PIXELS) return false;
    char fs_path[820];
    if (snprintf(fs_path, sizeof(fs_path), "S:%s", path) >= (int) sizeof(fs_path))
        return false;
    unsigned w = 0, h = 0;
    unsigned char * data = NULL;
    unsigned err;
    int comp;
    if (px <= 1000000u) {
        err = lodepng_decode32_file(&data, &w, &h, fs_path);
        comp = 4;
    } else {
        err = lodepng_decode24_file(&data, &w, &h, fs_path);
        comp = 3;
    }
    lv_draw_buf_t * buf = (lv_draw_buf_t *) data;
    if (err != 0 || !buf || !buf->data || w == 0 || h == 0) {
        if (buf) lv_draw_buf_destroy(buf);
        return false;
    }
    *out_buf = buf;
    *out_rgb = buf->data;
    *out_w = (int) w;
    *out_h = (int) h;
    *out_comp = comp;
    return true;
}
#endif

bool shelf_image_decode_fit(const char * path, int box_w, int box_h,
                            uint16_t ** pixels, int * out_w, int * out_h)
{
    if (pixels) *pixels = NULL;
    if (out_w) *out_w = 0;
    if (out_h) *out_h = 0;
    if (!pixels || !out_w || !out_h || box_w <= 0 || box_h <= 0) return false;
    shelf_image_info_t info;
    if (!shelf_image_probe(path, &info) || !info.supported) return false;

#ifdef SHELF_HAVE_LIBPNG
    if (info.format == SHELF_IMAGE_FMT_PNG) {
        uint8_t * rgb = NULL;
        int tw = 0, th = 0;
        if (!decode_png_stream_fit_rgb24(path, box_w, box_h, &rgb, &tw, &th) || !rgb)
            return false;
        uint16_t * out = (uint16_t *) malloc((size_t) tw * (size_t) th * sizeof(uint16_t));
        if (!out) { free(rgb); return false; }
        size_t total = (size_t) tw * (size_t) th;
        for (size_t i = 0; i < total; i++) {
            const uint8_t * p = rgb + i * 3u;
            out[i] = (uint16_t) (((p[0] >> 3) << 11) | ((p[1] >> 2) << 5) | (p[2] >> 3));
        }
        free(rgb);
        *pixels = out;
        *out_w = tw;
        *out_h = th;
        return true;
    }
#endif

    uint8_t * src = NULL;
    int sw = 0, sh = 0, comp = 3;
    bool ok = false;
    lv_draw_buf_t * png_buf = NULL;
    if (info.format == SHELF_IMAGE_FMT_JPEG) {
        if (info.progressive) {
#ifndef HOST_PREVIEW
            ok = decode_jpeg_progressive(path, &src, &sw, &sh);
#else
            ok = false;
#endif
        } else {
            ok = decode_jpeg_rgb(path, box_w, box_h, &src, &sw, &sh);
        }
        comp = 3;
    }
#ifndef SHELF_HAVE_LIBPNG
    else if (info.format == SHELF_IMAGE_FMT_PNG) {
        ok = decode_png_rgb(path, &info, &src, &sw, &sh, &comp, &png_buf);
    }
#endif
    else if (info.format == SHELF_IMAGE_FMT_BMP) {
        ok = decode_bmp_rgb(path, &src, &sw, &sh);
        comp = 3;
    }
    if (!ok || !src) {
        if (png_buf) lv_draw_buf_destroy(png_buf);
        else free(src);
        return false;
    }
    int orient = info.orientation >= 1 && info.orientation <= 8 ? info.orientation : 1;
    uint16_t * out = resample_fit(src, sw, sh, comp, orient, box_w, box_h, out_w, out_h);
    if (png_buf) lv_draw_buf_destroy(png_buf);
    else free(src);
    if (!out) return false;
    *pixels = out;
    return true;
}

bool shelf_image_downscale_to_png(const char * src_path, const char * dst_png_path,
                                  int max_dim)
{
    if (!src_path || !src_path[0] || !dst_png_path || !dst_png_path[0] || max_dim <= 0)
        return false;
#ifndef SHELF_HAVE_LIBPNG
    return false;
#else
    shelf_image_info_t info;
    if (!shelf_image_probe(src_path, &info) || !info.supported) return false;

    uint8_t * fitted = NULL;
    int fw = 0, fh = 0;

    if (info.format == SHELF_IMAGE_FMT_PNG) {
        if (!decode_png_stream_fit_rgb24(src_path, max_dim, max_dim, &fitted, &fw, &fh))
            return false;
    } else {
        uint8_t * src = NULL;
        int sw = 0, sh = 0;
        bool ok = false;
        if (info.format == SHELF_IMAGE_FMT_JPEG) {
            if (info.progressive) {
#ifndef HOST_PREVIEW
                ok = decode_jpeg_progressive(src_path, &src, &sw, &sh);
#else
                ok = false;
#endif
            } else {
                ok = decode_jpeg_rgb(src_path, max_dim, max_dim, &src, &sw, &sh);
            }
        } else if (info.format == SHELF_IMAGE_FMT_BMP) {
            ok = decode_bmp_rgb(src_path, &src, &sw, &sh);
        }
        if (!ok || !src) { free(src); return false; }
        int orient = info.orientation >= 1 && info.orientation <= 8 ? info.orientation : 1;
        fitted = resample_fit_rgb24(src, sw, sh, 3, orient, max_dim, max_dim, &fw, &fh);
        free(src);
        if (!fitted) return false;
    }

    char tmp[640];
    snprintf(tmp, sizeof(tmp), "%s.tmp", dst_png_path);
    bool wrote = write_rgb24_png(tmp, fitted, fw, fh);
    free(fitted);
    if (!wrote) { remove(tmp); return false; }
    if (rename(tmp, dst_png_path) != 0) { remove(tmp); return false; }
    return true;
#endif
}
