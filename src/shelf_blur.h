#ifndef SHELF_BLUR_H
#define SHELF_BLUR_H

#include "lvgl.h"

#include <stdint.h>

/* Snapshot `source` (or the active screen when NULL) and produce a heavily
 * blurred RGB565 backdrop of out_w x out_h pixels. The returned buffer is
 * malloc'd and owned by the caller; NULL when the snapshot or allocation
 * fails. Darken/tint are applied after the blur so the drawer panel stays
 * readable over bright and dark screens alike. */
uint16_t * shelf_blur_screen_rgb565(lv_obj_t * source, int out_w, int out_h,
                                    int radius, int passes, int darken_pct,
                                    uint32_t tint_rgb, int tint_pct);

/* Same blur with a caller-chosen working grid.  A 60x100 grid is fine for the
 * drawer backdrop, but desktop wallpaper blur needs 240x400 so small radii do
 * not wash out the image and the strength slider has a usable range. */
uint16_t * shelf_blur_screen_rgb565_res(lv_obj_t * source, int work_w, int work_h,
                                        int out_w, int out_h, int radius, int passes,
                                        int darken_pct, uint32_t tint_rgb, int tint_pct);

/* Blur an existing RGB565 pixel buffer directly.  Cheaper than snapshotting an
 * LVGL object when the source pixels (e.g. wallpaper) are already available. */
uint16_t * shelf_blur_rgb565_res(const void * pixels, int src_w, int src_h, int src_stride,
                                 int work_w, int work_h, int out_w, int out_h,
                                 int radius, int passes, int darken_pct,
                                 uint32_t tint_rgb, int tint_pct);

#endif
