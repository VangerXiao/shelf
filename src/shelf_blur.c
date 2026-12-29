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

static uint16_t * blur_data_rgb565(const uint8_t * data, int src_w, int src_h,
                                   uint32_t src_stride, int work_w, int work_h,
                                   int out_w, int out_h, int radius, int passes,
                                   int darken_pct, uint32_t tint_rgb, int tint_pct,
                                   int nearest)
{
    if (!data || src_w <= 0 || src_h <= 0 || src_stride < (uint32_t) src_w * 2 ||
        work_w < 1 || work_h < 1 || out_w <= 0 || out_h <= 0) return NULL;
    if (work_w > 480) work_w = 480;
    if (work_h > 800) work_h = 800;
    if (radius < 1) radius = 1;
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

    /* Nearest-sample downsample into the small work grid: the following
     * box blur removes any aliasing, and this is far cheaper than averaging
     * every source pixel on the MIPS core. */
    int sx_map[480];
    for (int x = 0; x < w; x++) {
        int sa = x * src_w / w;
        int sb = (x + 1) * src_w / w;
        if (sb <= sa) sb = sa + 1;
        if (sb > src_w) sb = src_w;
        int m = (sa + sb) / 2;
        if (m >= src_w) m = src_w - 1;
        sx_map[x] = m;
    }
    for (int y = 0; y < h; y++) {
        int ya = y * src_h / h;
        int yb = (y + 1) * src_h / h;
        if (yb <= ya) yb = ya + 1;
        if (yb > src_h) yb = src_h;
        int sy = (ya + yb) / 2;
        if (sy >= src_h) sy = src_h - 1;
        const uint16_t * row = (const uint16_t *) (data + (size_t) sy * src_stride);
        size_t off = (size_t) y * w;
        for (int x = 0; x < w; x++) {
            uint16_t px = row[sx_map[x]];
            r[off + x] = (uint8_t) ((((px >> 11) & 0x1f) * 255u + 15u) / 31u);
            g[off + x] = (uint8_t) ((((px >> 5) & 0x3f) * 255u + 31u) / 63u);
            b[off + x] = (uint8_t) (((px & 0x1f) * 255u + 15u) / 31u);
        }
    }
    blur_plane(r, tmp, w, h, radius, passes);
    blur_plane(g, tmp, w, h, radius, passes);
    blur_plane(b, tmp, w, h, radius, passes);

    if (nearest && out_w <= 480 && out_h <= 800) {
        /* Fast path for the desktop wallpaper: pack the small work grid once,
         * then expand it 1:1 into the output (nearest neighbour).  For a
         * blurred background the 2x blocks are invisible, and this avoids
         * per-output-pixel bilinear math on the MIPS core. */
        uint16_t * small = (uint16_t *) malloc((size_t) w * (size_t) h * sizeof(uint16_t));
        if (!small) {
            free(planes);
            return NULL;
        }
        int tr = (int) ((tint_rgb >> 16) & 0xff);
        int tg = (int) ((tint_rgb >> 8) & 0xff);
        int tb = (int) (tint_rgb & 0xff);
        for (int y = 0; y < h; y++) {
            size_t off = (size_t) y * w;
            for (int x = 0; x < w; x++) {
                int R = r[off + x];
                int G = g[off + x];
                int B = b[off + x];
                if (darken_pct) {
                    R = R * (100 - darken_pct) / 100;
                    G = G * (100 - darken_pct) / 100;
                    B = B * (100 - darken_pct) / 100;
                }
                if (tint_pct) {
                    R = (R * (100 - tint_pct) + tr * tint_pct) / 100;
                    G = (G * (100 - tint_pct) + tg * tint_pct) / 100;
                    B = (B * (100 - tint_pct) + tb * tint_pct) / 100;
                }
                small[off + x] = pack565(R, G, B, spatial_dither(x, y));
            }
        }
        int ox[480], oy[800];
        for (int x = 0; x < out_w; x++) {
            int v = out_w > 1 ? (x * w + (out_w - 1) / 2) / (out_w - 1) : 0;
            if (v >= w) v = w - 1;
            ox[x] = v;
        }
        for (int y = 0; y < out_h; y++) {
            int v = out_h > 1 ? (y * h + (out_h - 1) / 2) / (out_h - 1) : 0;
            if (v >= h) v = h - 1;
            oy[y] = v;
        }
        uint16_t * out = (uint16_t *) malloc((size_t) out_w * (size_t) out_h * sizeof(uint16_t));
        if (!out) {
            free(small);
            free(planes);
            return NULL;
        }
        for (int y = 0; y < out_h; y++) {
            const uint16_t * srow = small + (size_t) oy[y] * w;
            uint16_t * orow = out + (size_t) y * out_w;
            for (int x = 0; x < out_w; x++) orow[x] = srow[ox[x]];
        }
        free(small);
        free(planes);
        return out;
    }

    uint16_t * out = (uint16_t *) malloc((size_t) out_w * (size_t) out_h * sizeof(uint16_t));
    if (!out) {
        free(planes);
        return NULL;
    }
    int tr = (int) ((tint_rgb >> 16) & 0xff);
    int tg = (int) ((tint_rgb >> 8) & 0xff);
    int tb = (int) (tint_rgb & 0xff);
    /* Precompute the bilinear x/y maps once; the old loop did a 64-bit
     * division for every output pixel, which dominated the R1 render time. */
    int ox0[out_w], ox1[out_w];
    uint32_t ofx[out_w];
    for (int x = 0; x < out_w; x++) {
        uint32_t fp = out_w > 1 ? (uint32_t) (((uint64_t) x * (w - 1) << 16) / (out_w - 1)) : 0;
        int xa = (int) (fp >> 16);
        ox0[x] = xa;
        ox1[x] = xa + 1 < w ? xa + 1 : xa;
        ofx[x] = fp & 0xffffu;
    }
    int oy0[out_h], oy1[out_h];
    uint32_t ofy[out_h];
    for (int y = 0; y < out_h; y++) {
        uint32_t fp = out_h > 1 ? (uint32_t) (((uint64_t) y * (h - 1) << 16) / (out_h - 1)) : 0;
        int ya = (int) (fp >> 16);
        oy0[y] = ya;
        oy1[y] = ya + 1 < h ? ya + 1 : ya;
        ofy[y] = fp & 0xffffu;
    }
    for (int y = 0; y < out_h; y++) {
        int y0 = oy0[y], y1 = oy1[y];
        uint32_t fy = ofy[y], wy0 = 65536u - fy, wy1 = fy;
        const uint8_t * r0 = r + (size_t) y0 * w;
        const uint8_t * r1 = r + (size_t) y1 * w;
        const uint8_t * g0 = g + (size_t) y0 * w;
        const uint8_t * g1 = g + (size_t) y1 * w;
        const uint8_t * b0 = b + (size_t) y0 * w;
        const uint8_t * b1 = b + (size_t) y1 * w;
        uint16_t * orow = out + (size_t) y * out_w;
        for (int x = 0; x < out_w; x++) {
            int xa = ox0[x], xb = ox1[x];
            uint32_t fx = ofx[x], wx0 = 65536u - fx, wx1 = fx;
            int R = (int) ((((r0[xa] * wx0 + r0[xb] * wx1) >> 16) * wy0 +
                            ((r1[xa] * wx0 + r1[xb] * wx1) >> 16) * wy1) >> 16);
            int G = (int) ((((g0[xa] * wx0 + g0[xb] * wx1) >> 16) * wy0 +
                            ((g1[xa] * wx0 + g1[xb] * wx1) >> 16) * wy1) >> 16);
            int B = (int) ((((b0[xa] * wx0 + b0[xb] * wx1) >> 16) * wy0 +
                            ((b1[xa] * wx0 + b1[xb] * wx1) >> 16) * wy1) >> 16);
            if (darken_pct) {
                R = R * (100 - darken_pct) / 100;
                G = G * (100 - darken_pct) / 100;
                B = B * (100 - darken_pct) / 100;
            }
            if (tint_pct) {
                R = (R * (100 - tint_pct) + tr * tint_pct) / 100;
                G = (G * (100 - tint_pct) + tg * tint_pct) / 100;
                B = (B * (100 - tint_pct) + tb * tint_pct) / 100;
            }
            orow[x] = pack565(R, G, B, spatial_dither(x, y));
        }
    }
    free(planes);
    return out;
}

uint16_t * shelf_blur_screen_rgb565(lv_obj_t * source, int out_w, int out_h,
                                    int radius, int passes, int darken_pct,
                                    uint32_t tint_rgb, int tint_pct)
{
    if (!source) source = lv_screen_active();
    if (!source || out_w <= 0 || out_h <= 0) return NULL;
    lv_draw_buf_t * snap = lv_snapshot_take(source, LV_COLOR_FORMAT_RGB565);
    if (!snap) return NULL;
    uint16_t * out = blur_data_rgb565(snap->data, (int) snap->header.w,
                                      (int) snap->header.h, snap->header.stride,
                                      BLUR_WORK_W, BLUR_WORK_H, out_w, out_h,
                                      radius, passes, darken_pct, tint_rgb, tint_pct, 0);
    lv_draw_buf_destroy(snap);
    return out;
}

/* Same blur with a caller-chosen working resolution. */
uint16_t * shelf_blur_screen_rgb565_res(lv_obj_t * source, int work_w, int work_h,
                                        int out_w, int out_h, int radius, int passes,
                                        int darken_pct, uint32_t tint_rgb, int tint_pct)
{
    if (!source) source = lv_screen_active();
    if (!source || out_w <= 0 || out_h <= 0 || work_w <= 0 || work_h <= 0) return NULL;
    lv_draw_buf_t * snap = lv_snapshot_take(source, LV_COLOR_FORMAT_RGB565);
    if (!snap) return NULL;
    uint16_t * out = blur_data_rgb565(snap->data, (int) snap->header.w,
                                      (int) snap->header.h, snap->header.stride,
                                      work_w, work_h, out_w, out_h,
                                      radius, passes, darken_pct, tint_rgb, tint_pct, 0);
    lv_draw_buf_destroy(snap);
    return out;
}

/* Blur an existing RGB565 buffer directly (no LVGL snapshot/render pass). */
uint16_t * shelf_blur_rgb565_res(const void * pixels, int src_w, int src_h, int src_stride,
                                 int work_w, int work_h, int out_w, int out_h,
                                 int radius, int passes, int darken_pct,
                                 uint32_t tint_rgb, int tint_pct)
{
    if (!pixels || src_w <= 0 || src_h <= 0 || src_stride <= 0 ||
        out_w <= 0 || out_h <= 0 || work_w <= 0 || work_h <= 0) return NULL;
    return blur_data_rgb565((const uint8_t *) pixels, src_w, src_h,
                            (uint32_t) src_stride, work_w, work_h, out_w, out_h,
                            radius, passes, darken_pct, tint_rgb, tint_pct, 1);
}
