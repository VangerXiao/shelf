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

uint16_t * shelf_blur_screen_rgb565_res(lv_obj_t * source, int work_w, int work_h,
                                        int out_w, int out_h, int radius, int passes,
                                        int darken_pct, uint32_t tint_rgb, int tint_pct);

/* Directly blur an in-memory RGB565 pixel buffer without requiring an LVGL
 * layout/snapshot pass (used for desktop wallpaper blur). */
uint16_t * shelf_blur_rgb565_buf(const uint16_t * src, int src_w, int src_h,
                                 int work_w, int work_h, int out_w, int out_h,
                                 int radius, int passes, int darken_pct,
                                 uint32_t tint_rgb, int tint_pct);

#endif
