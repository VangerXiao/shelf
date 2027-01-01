#include "shelf_blur.h"

#ifndef HOST_PREVIEW
#include "src/drivers/display/fb/lv_linux_fbdev.h"
#endif

#include <stdlib.h>
#include <string.h>

#define BLUR_WORK_W 60
#define BLUR_WORK_H 100

static inline uint16_t pack565_fast(int r, int g, int b, int d)
{
    r += d;
    g += (d >> 1);
    b += d;
    if ((unsigned) r > 255u) r = r < 0 ? 0 : 255;
    if ((unsigned) g > 255u) g = g < 0 ? 0 : 255;
    if ((unsigned) b > 255u) b = b < 0 ? 0 : 255;
    return (uint16_t) (((r & 0xf8) << 8) | ((g & 0xfc) << 3) | (b >> 3));
}

/* 4x4 Bayer matrix (-4..+3) for zero-multiply ordered dithering on RGB565. */
static const int8_t k_bayer4[4][4] = {
    { -4,  0, -3,  1 },
    {  2, -2,  3, -1 },
    { -3,  1, -4,  0 },
    {  3, -1,  2, -2 },
};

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

    /* Apply linear darken + tint ONCE on the small work grid (e.g. 60x100 = 6,000 px)
     * instead of 384,000 output pixels — mathematically identical and 64x faster! */
    int tr = (int) ((tint_rgb >> 16) & 0xff);
    int tg = (int) ((tint_rgb >> 8) & 0xff);
    int tb = (int) (tint_rgb & 0xff);
    int keep_d = 100 - darken_pct;
    int keep_t = 100 - tint_pct;
    if (darken_pct > 0 || tint_pct > 0) {
        for (size_t i = 0; i < plane_bytes; i++) {
            int vr = (int) r[i] * keep_d / 100;
            int vg = (int) g[i] * keep_d / 100;
            int vb = (int) b[i] * keep_d / 100;
            if (tint_pct > 0) {
                vr = (vr * keep_t + tr * tint_pct) / 100;
                vg = (vg * keep_t + tg * tint_pct) / 100;
                vb = (vb * keep_t + tb * tint_pct) / 100;
            }
            r[i] = (uint8_t) vr;
            g[i] = (uint8_t) vg;
            b[i] = (uint8_t) vb;
        }
    }

    uint16_t * out = (uint16_t *) malloc((size_t) out_w * (size_t) out_h * sizeof(uint16_t));
    if (!out) {
        free(planes);
        return NULL;
    }

    /* Precompute X bilinear indices & 8-bit fractions once (zero divisions in inner loop). */
    int16_t ux0[480], ux1[480];
    uint16_t ufx[480];
    int safe_out_w = out_w > 480 ? 480 : out_w;
    for (int x = 0; x < safe_out_w; x++) {
        uint32_t x_fp = out_w > 1 ? ((uint32_t) x * (uint32_t) (w - 1) << 8) / (uint32_t) (out_w - 1) : 0;
        int xv = (int) (x_fp >> 8);
        ux0[x] = (int16_t) xv;
        ux1[x] = (int16_t) (xv + 1 < w ? xv + 1 : xv);
        ufx[x] = (uint16_t) (x_fp & 0xffu);
    }

    for (int y = 0; y < out_h; y++) {
        uint32_t y_fp = out_h > 1 ? ((uint32_t) y * (uint32_t) (h - 1) << 8) / (uint32_t) (out_h - 1) : 0;
        int y0 = (int) (y_fp >> 8);
        int y1 = y0 + 1 < h ? y0 + 1 : y0;
        uint32_t fy = y_fp & 0xffu;
        uint32_t ify = 256u - fy;
        const uint8_t * r0 = r + (size_t) y0 * w;
        const uint8_t * r1 = r + (size_t) y1 * w;
        const uint8_t * g0 = g + (size_t) y0 * w;
        const uint8_t * g1 = g + (size_t) y1 * w;
        const uint8_t * b0 = b + (size_t) y0 * w;
        const uint8_t * b1 = b + (size_t) y1 * w;
        const int8_t * brow = k_bayer4[y & 3];
        uint16_t * orow = out + (size_t) y * out_w;
        for (int x = 0; x < safe_out_w; x++) {
            int i0 = ux0[x];
            int i1 = ux1[x];
            uint32_t fx = ufx[x];
            uint32_t ifx = 256u - fx;
            uint32_t rt = ((uint32_t) r0[i0] * ifx + (uint32_t) r0[i1] * fx) >> 8;
            uint32_t rb = ((uint32_t) r1[i0] * ifx + (uint32_t) r1[i1] * fx) >> 8;
            uint32_t gt = ((uint32_t) g0[i0] * ifx + (uint32_t) g0[i1] * fx) >> 8;
            uint32_t gb = ((uint32_t) g1[i0] * ifx + (uint32_t) g1[i1] * fx) >> 8;
            uint32_t bt = ((uint32_t) b0[i0] * ifx + (uint32_t) b0[i1] * fx) >> 8;
            uint32_t bb = ((uint32_t) b1[i0] * ifx + (uint32_t) b1[i1] * fx) >> 8;
            int rv = (int) ((rt * ify + rb * fy) >> 8);
            int gv = (int) ((gt * ify + gb * fy) >> 8);
            int bv = (int) ((bt * ify + bb * fy) >> 8);
            orow[x] = pack565_fast(rv, gv, bv, brow[x & 3]);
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
#ifndef HOST_PREVIEW
    /* Fast path: read the live on-screen double-buffered fb0 page directly,
     * completely skipping lv_snapshot_take() (~120ms saved on MIPS!). */
    if (source == lv_screen_active()) {
        lv_display_t * disp = lv_display_get_default();
        if (disp && lv_display_get_rotation(disp) == LV_DISPLAY_ROTATION_0) {
            const void * fb = lv_linux_fbdev_get_active_page(disp);
            uint32_t stride = lv_linux_fbdev_get_stride(disp);
            int dw = (int) lv_display_get_horizontal_resolution(disp);
            int dh = (int) lv_display_get_vertical_resolution(disp);
            if (fb && stride >= (uint32_t) dw * 2u && dw > 0 && dh > 0) {
                return blur_raw_rgb565((const uint8_t *) fb, dw, dh, stride,
                                       BLUR_WORK_W, BLUR_WORK_H, out_w, out_h,
                                       radius < 1 ? 1 : radius, passes,
                                       darken_pct, tint_rgb, tint_pct);
            }
        }
    }
#endif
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
