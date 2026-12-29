#include "shelf_blur.h"

#include <stdlib.h>
#include <string.h>

#define BLUR_WORK_W 60
#define BLUR_WORK_H 100

static uint16_t pack565(int r, int g, int b, int dither)
{
    r += (dither >> 3) - 4;
    g += (dither >> 4) - 2;
    b += (dither >> 3) - 4;
    if (r < 0) r = 0; else if (r > 255) r = 255;
    if (g < 0) g = 0; else if (g > 255) g = 255;
    if (b < 0) b = 0; else if (b > 255) b = 255;
    return (uint16_t) (((r >> 3) << 11) | ((g >> 2) << 5) | (b >> 3));
}

/* Stable coordinate hash dithering avoids visible RGB565 contour bands in a
 * large smooth gradient without shimmering between redraws. */
static int spatial_dither(int x, int y)
{
    uint32_t h = (uint32_t) x * 0x1f123bb5u ^ (uint32_t) y * 0x5f356495u;
    h ^= h >> 16;
    h *= 0x7feb352du;
    h ^= h >> 15;
    h *= 0x846ca68bu;
    h ^= h >> 16;
    return (int) (h >> 26);
}

static void box_blur_1d(const uint8_t * src, uint8_t * dst, int len, int stride, int radius)
{
    if (len <= 0) return;
    if (radius < 1) {
        for (int i = 0; i < len; i++) dst[i * stride] = src[i * stride];
        return;
    }
    int window = radius * 2 + 1;
    int sum = 0;
    for (int i = -radius; i <= radius; i++) {
        int idx = i < 0 ? 0 : (i >= len ? len - 1 : i);
        sum += src[idx * stride];
    }
    for (int i = 0; i < len; i++) {
        dst[i * stride] = (uint8_t) (sum / window);
        int add = i + radius + 1;
        if (add >= len) add = len - 1;
        int rem = i - radius;
        if (rem < 0) rem = 0;
        sum += src[add * stride] - src[rem * stride];
    }
}

static bool blur_plane(uint8_t * plane, uint8_t * tmp, int w, int h, int radius, int passes)
{
    for (int p = 0; p < passes; p++) {
        for (int y = 0; y < h; y++)
            box_blur_1d(plane + (size_t) y * w, tmp + (size_t) y * w, w, 1, radius);
        memcpy(plane, tmp, (size_t) w * h);
        for (int x = 0; x < w; x++)
            box_blur_1d(plane + x, tmp + x, h, w, radius);
        memcpy(plane, tmp, (size_t) w * h);
    }
    return true;
}

static uint16_t * blur_raw_rgb565(const uint8_t * src_data, int src_w, int src_h,
                                  uint32_t src_stride, int work_w, int work_h,
                                  int out_w, int out_h, int radius, int passes,
                                  int darken_pct, uint32_t tint_rgb, int tint_pct)
{
    if (!src_data || src_w <= 0 || src_h <= 0 || src_stride < (uint32_t) src_w * 2 ||
        work_w < 1 || work_h < 1 || out_w <= 0 || out_h <= 0) {
        return NULL;
    }
    if (work_w > 480) work_w = 480;
    if (work_h > 800) work_h = 800;
    if (radius < 0) radius = 0;
    if (radius > 48) radius = 48;
    if (passes < 1) passes = 1;
    if (passes > 6) passes = 6;
    if (darken_pct < 0) darken_pct = 0;
    if (darken_pct > 100) darken_pct = 100;
    if (tint_pct < 0) tint_pct = 0;
    if (tint_pct > 100) tint_pct = 100;

    const int w = work_w;
    const int h = work_h;
    size_t plane_bytes = (size_t) w * (size_t) h;
    uint8_t * planes = (uint8_t *) malloc(plane_bytes * 4);
    if (!planes) return NULL;
    uint8_t * r = planes;
    uint8_t * g = planes + plane_bytes;
    uint8_t * b = planes + plane_bytes * 2;
    uint8_t * tmp = planes + plane_bytes * 3;

    int32_t x0[480], x1[480];
    for (int x = 0; x < w; x++) {
        x0[x] = x * src_w / w;
        x1[x] = (x + 1) * src_w / w;
        if (x1[x] <= x0[x]) x1[x] = x0[x] + 1;
        if (x1[x] > src_w) x1[x] = src_w;
    }
    for (int y = 0; y < h; y++) {
        int sy0 = y * src_h / h;
        int sy1 = (y + 1) * src_h / h;
        if (sy1 <= sy0) sy1 = sy0 + 1;
        if (sy1 > src_h) sy1 = src_h;
        uint32_t acc_r[480], acc_g[480], acc_b[480];
        memset(acc_r, 0, sizeof(uint32_t) * (size_t) w);
        memset(acc_g, 0, sizeof(uint32_t) * (size_t) w);
        memset(acc_b, 0, sizeof(uint32_t) * (size_t) w);
        for (int sy = sy0; sy < sy1; sy++) {
            const uint16_t * row = (const uint16_t *) (src_data + (size_t) sy * src_stride);
            for (int x = 0; x < w; x++) {
                uint32_t rs = 0, gs = 0, bs = 0;
                for (int sx = x0[x]; sx < x1[x]; sx++) {
                    uint16_t px = row[sx];
                    rs += (px >> 11) & 0x1f;
                    gs += (px >> 5) & 0x3f;
                    bs += px & 0x1f;
                }
                acc_r[x] += rs;
                acc_g[x] += gs;
                acc_b[x] += bs;
            }
        }
        size_t off = (size_t) y * w;
        for (int x = 0; x < w; x++) {
            uint32_t count = (uint32_t) (x1[x] - x0[x]) * (uint32_t) (sy1 - sy0);
            if (count == 0) count = 1;
            r[off + x] = (uint8_t) ((uint64_t) acc_r[x] * 255u / ((uint64_t) count * 31u));
            g[off + x] = (uint8_t) ((uint64_t) acc_g[x] * 255u / ((uint64_t) count * 63u));
            b[off + x] = (uint8_t) ((uint64_t) acc_b[x] * 255u / ((uint64_t) count * 31u));
        }
    }

    if (radius >= 1) {
        blur_plane(r, tmp, w, h, radius, passes);
        blur_plane(g, tmp, w, h, radius, passes);
        blur_plane(b, tmp, w, h, radius, passes);
    }

    uint16_t * out = (uint16_t *) malloc((size_t) out_w * (size_t) out_h * sizeof(uint16_t));
    if (!out) {
        free(planes);
        return NULL;
    }
    int tr = (int) ((tint_rgb >> 16) & 0xff);
    int tg = (int) ((tint_rgb >> 8) & 0xff);
    int tb = (int) (tint_rgb & 0xff);
    for (int y = 0; y < out_h; y++) {
        uint32_t y_fp = out_h > 1 ? (uint32_t) (((uint64_t) y * (h - 1) << 16) / (out_h - 1)) : 0;
        int y0 = (int) (y_fp >> 16);
        int y1 = y0 + 1 < h ? y0 + 1 : y0;
        uint32_t fy = y_fp & 0xffffu;
        uint16_t * orow = out + (size_t) y * out_w;
        for (int x = 0; x < out_w; x++) {
            uint32_t x_fp = out_w > 1 ? (uint32_t) (((uint64_t) x * (w - 1) << 16) / (out_w - 1)) : 0;
            int x0v = (int) (x_fp >> 16);
            int x1v = x0v + 1 < w ? x0v + 1 : x0v;
            uint32_t fx = x_fp & 0xffffu;
            int vals[3] = {0, 0, 0};
            uint8_t * pl[3] = {r, g, b};
            int targ[3] = {tr, tg, tb};
            for (int c = 0; c < 3; c++) {
                uint32_t top = ((uint32_t) pl[c][y0 * w + x0v] * (65536u - fx) +
                                (uint32_t) pl[c][y0 * w + x1v] * fx) >> 16;
                uint32_t bot = ((uint32_t) pl[c][y1 * w + x0v] * (65536u - fx) +
                                (uint32_t) pl[c][y1 * w + x1v] * fx) >> 16;
                int v = (int) ((top * (65536u - fy) + bot * fy) >> 16);
                v = v * (100 - darken_pct) / 100;
                v = (v * (100 - tint_pct) + targ[c] * tint_pct) / 100;
                vals[c] = v;
            }
            orow[x] = pack565(vals[0], vals[1], vals[2], spatial_dither(x, y));
        }
    }
    free(planes);
    return out;
}

static uint16_t * blur_snapshot_rgb565(lv_draw_buf_t * snap, int work_w, int work_h,
                                       int out_w, int out_h, int radius, int passes,
                                       int darken_pct, uint32_t tint_rgb, int tint_pct)
{
    if (!snap) return NULL;
    uint16_t * out = blur_raw_rgb565(snap->data, (int) snap->header.w, (int) snap->header.h,
                                     snap->header.stride, work_w, work_h, out_w, out_h,
                                     radius < 1 ? 1 : radius, passes,
                                     darken_pct, tint_rgb, tint_pct);
    lv_draw_buf_destroy(snap);
    return out;
}

uint16_t * shelf_blur_rgb565_buf(const uint16_t * src, int src_w, int src_h,
                                 int work_w, int work_h, int out_w, int out_h,
                                 int radius, int passes, int darken_pct,
                                 uint32_t tint_rgb, int tint_pct)
{
    if (!src || src_w <= 0 || src_h <= 0) return NULL;
    return blur_raw_rgb565((const uint8_t *) src, src_w, src_h, (uint32_t) src_w * 2u,
                           work_w, work_h, out_w, out_h, radius, passes,
                           darken_pct, tint_rgb, tint_pct);
}

uint16_t * shelf_blur_screen_rgb565(lv_obj_t * source, int out_w, int out_h,
                                    int radius, int passes, int darken_pct,
                                    uint32_t tint_rgb, int tint_pct)
{
    if (!source) source = lv_screen_active();
    if (!source || out_w <= 0 || out_h <= 0) return NULL;
    lv_draw_buf_t * snap = lv_snapshot_take(source, LV_COLOR_FORMAT_RGB565);
    if (!snap) return NULL;
    return blur_snapshot_rgb565(snap, BLUR_WORK_W, BLUR_WORK_H, out_w, out_h,
                                radius, passes, darken_pct, tint_rgb, tint_pct);
}

/* Same blur with a caller-chosen working resolution.  Desktop wallpaper blur
 * uses a much larger work grid (240x400) than the backdrop blur (60x100) so
 * small radii stay subtle and the strength slider has a usable range. */
uint16_t * shelf_blur_screen_rgb565_res(lv_obj_t * source, int work_w, int work_h,
                                        int out_w, int out_h, int radius, int passes,
                                        int darken_pct, uint32_t tint_rgb, int tint_pct)
{
    if (!source) source = lv_screen_active();
    if (!source || out_w <= 0 || out_h <= 0 || work_w <= 0 || work_h <= 0) return NULL;
    lv_draw_buf_t * snap = lv_snapshot_take(source, LV_COLOR_FORMAT_RGB565);
    if (!snap) return NULL;
    return blur_snapshot_rgb565(snap, work_w, work_h, out_w, out_h,
                                radius, passes, darken_pct, tint_rgb, tint_pct);
}
