#include "shelf_cover.h"
#include "shelf_embedded.h"

#include "libs/tjpgd/tjpgd.h"

#ifndef HOST_PREVIEW
#include <stdio.h>
#include <setjmp.h>
#include <jpeglib.h>
#endif

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <unistd.h>

#define COVER_MAX_SOURCE_BYTES (8u * 1024u * 1024u)

static bool read_file_bytes(const char * path, uint8_t ** data, size_t * size)
{
    *data = NULL;
    *size = 0;
    FILE * f = fopen(path, "rb");
    if (!f) return false;
    if (fseek(f, 0, SEEK_END) != 0) {
        fclose(f);
        return false;
    }
    long len = ftell(f);
    if (len <= 0 || (unsigned long) len > COVER_MAX_SOURCE_BYTES) {
        fclose(f);
        return false;
    }
    if (fseek(f, 0, SEEK_SET) != 0) {
        fclose(f);
        return false;
    }
    uint8_t * buf = (uint8_t *) malloc((size_t) len);
    if (!buf) {
        fclose(f);
        return false;
    }
    if (fread(buf, 1, (size_t) len, f) != (size_t) len) {
        free(buf);
        fclose(f);
        return false;
    }
    fclose(f);
    *data = buf;
    *size = (size_t) len;
    return true;
}

static bool bytes_are_jpeg(const uint8_t * data, size_t size)
{
    return data && size >= 3 && data[0] == 0xFF && data[1] == 0xD8 && data[2] == 0xFF;
}

static bool find_disk_cover(const char * key, char * found, size_t cap)
{
    found[0] = '\0';
    char dir[768];
    const char * slash = strrchr(key, '/');
    if (slash) {
        size_t n = (size_t) (slash - key);
        if (n >= sizeof(dir)) n = sizeof(dir) - 1;
        memcpy(dir, key, n);
        dir[n] = '\0';
    } else {
        snprintf(dir, sizeof(dir), ".");
    }
    static const char * const names[] = {
        "cover.jpg", "cover.jpeg", "cover.png",
        "folder.jpg", "folder.jpeg", "folder.png",
        "album.jpg", "album.png", "front.jpg", "front.png",
    };
    for (size_t i = 0; i < sizeof(names) / sizeof(names[0]); i++) {
        char full[820];
        if (snprintf(full, sizeof(full), "%s/%s", dir, names[i]) >= (int) sizeof(full))
            continue;
        if (access(full, R_OK) == 0) {
            snprintf(found, cap, "%s", full);
            return true;
        }
    }
    return false;
}

bool shelf_cover_load_source(const char * track_path, uint8_t ** data, size_t * size,
                             bool * is_jpeg)
{
    if (data) *data = NULL;
    if (size) *size = 0;
    if (is_jpeg) *is_jpeg = false;
    if (!track_path || !track_path[0] || !data || !size) return false;

    shelf_embedded_t emb;
    if (shelf_embedded_read(track_path, SHELF_EMBED_COVER, &emb)) {
        if (emb.cover && emb.cover_size >= 4 && emb.cover_size <= COVER_MAX_SOURCE_BYTES) {
            uint8_t * copy = (uint8_t *) malloc(emb.cover_size);
            if (copy) {
                memcpy(copy, emb.cover, emb.cover_size);
                *data = copy;
                *size = emb.cover_size;
                if (is_jpeg) *is_jpeg = bytes_are_jpeg(copy, emb.cover_size);
                shelf_embedded_free(&emb);
                return true;
            }
        }
        shelf_embedded_free(&emb);
    }

    char found[820];
    if (!find_disk_cover(track_path, found, sizeof(found))) return false;
    if (!read_file_bytes(found, data, size)) return false;
    if (is_jpeg) *is_jpeg = bytes_are_jpeg(*data, *size);
    return true;
}

bool shelf_cover_find_file(const char * track_path, char * out, size_t cap)
{
    if (!track_path || !track_path[0] || !out || cap == 0) return false;
    return find_disk_cover(track_path, out, cap);
}

bool shelf_cover_is_jpeg_file(const char * path)
{
    if (!path || !path[0]) return false;
    FILE * f = fopen(path, "rb");
    if (!f) return false;
    uint8_t head[3] = {0};
    size_t n = fread(head, 1, sizeof(head), f);
    fclose(f);
    return n == 3 && bytes_are_jpeg(head, 3);
}

typedef struct {
    const uint8_t * data;
    size_t size;
    size_t pos;
    uint8_t * out;
    int w;
    int h;
} jpg_mem_ctx_t;

static size_t jpg_mem_in(JDEC * jd, uint8_t * buf, size_t n)
{
    jpg_mem_ctx_t * ctx = (jpg_mem_ctx_t *) jd->device;
    if (!ctx) return 0;
    if (ctx->pos >= ctx->size) return 0;
    if (n > ctx->size - ctx->pos) n = ctx->size - ctx->pos;
    if (buf) memcpy(buf, ctx->data + ctx->pos, n);
    ctx->pos += n;
    return n;
}

static int jpg_mem_out(JDEC * jd, void * bitmap, JRECT * rect)
{
    jpg_mem_ctx_t * ctx = (jpg_mem_ctx_t *) jd->device;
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
        memcpy(ctx->out + ((size_t) (y0 + y) * (size_t) ctx->w + (size_t) x0) * 3,
               src + (size_t) y * (size_t) rw * 3, (size_t) rw * 3);
    }
    return 1;
}

static bool cover_decode_jpeg_mem_tjpgd(const uint8_t * data, size_t size,
                                        int side, uint16_t * out)
{
    if (!data || size < 4 || !out || side <= 0 || side > 512) return false;

    jpg_mem_ctx_t ctx;
    memset(&ctx, 0, sizeof(ctx));
    ctx.data = data;
    ctx.size = size;
    const size_t pool_size = 16384;
    void * pool = malloc(pool_size);
    if (!pool) return false;

    JDEC jd;
    JRESULT rc = jd_prepare(&jd, jpg_mem_in, pool, pool_size, &ctx);
    if (rc != JDR_OK) {
        free(pool);
        return false;
    }
    uint8_t scale = 0;
    unsigned limit = (unsigned) side * 2u;
    while (JD_USE_SCALE && scale < 3 && (jd.width > (limit << scale) || jd.height > (limit << scale)))
        scale++;
    unsigned factor = 1u << scale;
    int sw = (int) ((jd.width + factor - 1u) >> scale);
    int sh = (int) ((jd.height + factor - 1u) >> scale);
    if (sw <= 0 || sh <= 0 || sw > 1024 || sh > 1024 ||
        (size_t) sw * (size_t) sh > 640u * 640u) {
        free(pool);
        return false;
    }
    uint8_t * rgb = (uint8_t *) malloc((size_t) sw * (size_t) sh * 3);
    if (!rgb) {
        free(pool);
        return false;
    }
    ctx.out = rgb;
    ctx.w = sw;
    ctx.h = sh;
    rc = jd_decomp(&jd, jpg_mem_out, scale);
    free(pool);
    if (rc != JDR_OK) {
        free(rgb);
        return false;
    }
    for (int y = 0; y < side; y++) {
        int sy0 = y * sh / side;
        int sy1 = (y + 1) * sh / side;
        if (sy1 <= sy0) sy1 = sy0 + 1;
        if (sy1 > sh) sy1 = sh;
        for (int x = 0; x < side; x++) {
            int sx0 = x * sw / side;
            int sx1 = (x + 1) * sw / side;
            if (sx1 <= sx0) sx1 = sx0 + 1;
            if (sx1 > sw) sx1 = sw;
            unsigned r = 0, g = 0, b = 0, n = 0;
            for (int sy = sy0; sy < sy1; sy++) {
                const uint8_t * row = rgb + ((size_t) sy * (size_t) sw + (size_t) sx0) * 3;
                for (int sx = sx0; sx < sx1; sx++) {
                    /* TJpgDec outputs B,G,R bytes. */
                    b += row[0];
                    g += row[1];
                    r += row[2];
                    row += 3;
                    n++;
                }
            }
            if (n == 0) n = 1;
            unsigned r8 = r / n, g8 = g / n, b8 = b / n;
            out[(size_t) y * (size_t) side + (size_t) x] =
                (uint16_t) (((r8 >> 3) << 11) | ((g8 >> 2) << 5) | (b8 >> 3));
        }
    }
    free(rgb);
    return true;
}

#ifndef HOST_PREVIEW
typedef struct {
    struct jpeg_error_mgr pub;
    jmp_buf jump;
} cover_jpeg_err_t;

static void cover_jpeg_error_exit(j_common_ptr cinfo)
{
    cover_jpeg_err_t * err = (cover_jpeg_err_t *) cinfo->err;
    longjmp(err->jump, 1);
}

static bool cover_decode_jpeg_mem_libjpeg(const uint8_t * data, size_t size,
                                          int side, uint16_t * out)
{
    struct jpeg_decompress_struct cinfo;
    cover_jpeg_err_t err;
    memset(&cinfo, 0, sizeof(cinfo));
    memset(&err, 0, sizeof(err));
    cinfo.err = jpeg_std_error(&err.pub);
    err.pub.error_exit = cover_jpeg_error_exit;
    uint8_t * volatile rgb = NULL;
    volatile bool created = false;
    if (setjmp(err.jump)) {
        free(rgb);
        if (created) jpeg_destroy_decompress(&cinfo);
        return false;
    }
    jpeg_create_decompress(&cinfo);
    created = true;
    jpeg_mem_src(&cinfo, data, (unsigned long) size);
    jpeg_read_header(&cinfo, TRUE);
    cinfo.out_color_space = JCS_RGB;
    unsigned denom = 1;
    while (denom < 8 &&
           (cinfo.image_width / denom > (unsigned) side * 4u ||
            cinfo.image_height / denom > (unsigned) side * 4u))
        denom <<= 1;
    cinfo.scale_num = 1;
    cinfo.scale_denom = denom;
    jpeg_start_decompress(&cinfo);
    int sw = (int) cinfo.output_width;
    int sh = (int) cinfo.output_height;
    if (sw <= 0 || sh <= 0 || sw > 4096 || sh > 4096) {
        jpeg_destroy_decompress(&cinfo);
        created = false;
        return false;
    }
    rgb = (uint8_t *) malloc((size_t) sw * (size_t) sh * 3u);
    if (!rgb) {
        jpeg_destroy_decompress(&cinfo);
        created = false;
        return false;
    }
    while (cinfo.output_scanline < cinfo.output_height) {
        JSAMPROW row = rgb + (size_t) cinfo.output_scanline * (size_t) sw * 3u;
        if (jpeg_read_scanlines(&cinfo, &row, 1) != 1) {
            free(rgb);
            jpeg_destroy_decompress(&cinfo);
            created = false;
            return false;
        }
    }
    jpeg_finish_decompress(&cinfo);
    jpeg_destroy_decompress(&cinfo);
    created = false;
    int square = sw < sh ? sw : sh;
    int ox = (sw - square) / 2;
    int oy = (sh - square) / 2;
    for (int y = 0; y < side; y++) {
        int sy = oy + (int) (((int64_t) (2 * y + 1) * square) / (2 * side));
        if (sy >= oy + square) sy = oy + square - 1;
        for (int x = 0; x < side; x++) {
            int sx = ox + (int) (((int64_t) (2 * x + 1) * square) / (2 * side));
            if (sx >= ox + square) sx = ox + square - 1;
            const uint8_t * p = rgb + ((size_t) sy * (size_t) sw + (size_t) sx) * 3u;
            out[(size_t) y * (size_t) side + (size_t) x] =
                (uint16_t) (((p[0] >> 3) << 11) |
                            ((p[1] >> 2) << 5) | (p[2] >> 3));
        }
    }
    free(rgb);
    return true;
}
#endif

bool shelf_cover_decode_jpeg_mem(const uint8_t * data, size_t size, int side,
                                 uint16_t * out)
{
    if (cover_decode_jpeg_mem_tjpgd(data, size, side, out)) return true;
#ifndef HOST_PREVIEW
    return cover_decode_jpeg_mem_libjpeg(data, size, side, out);
#else
    return false;
#endif
}

bool shelf_cover_decode_jpeg_file(const char * path, int side, uint16_t * out)
{
    uint8_t * data = NULL;
    size_t size = 0;
    if (!read_file_bytes(path, &data, &size)) return false;
    bool ok = shelf_cover_decode_jpeg_mem(data, size, side, out);
    free(data);
    return ok;
}
