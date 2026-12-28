#ifndef SHELF_IMAGE_H
#define SHELF_IMAGE_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

typedef enum {
    SHELF_IMAGE_FMT_UNKNOWN = 0,
    SHELF_IMAGE_FMT_JPEG,
    SHELF_IMAGE_FMT_PNG,
    SHELF_IMAGE_FMT_BMP,
} shelf_image_fmt_t;

typedef struct {
    shelf_image_fmt_t format;
    int width;
    int height;
    int orientation;   /* EXIF orientation 1..8 (1 = normal) */
    bool progressive;
    bool supported;
    uint64_t file_size;
    char note[64];
} shelf_image_info_t;

bool shelf_image_ext_supported(const char * name_or_path);
bool shelf_image_probe(const char * path, shelf_image_info_t * out);
const char * shelf_image_format_name(shelf_image_fmt_t fmt);

/* Decodes and downscales the image to fit inside box_w x box_h (preserving
 * aspect ratio and applying EXIF orientation). Returns a malloc'ed RGB565
 * buffer in *pixels, with the fitted pixel dimensions in out_w/out_h. */
bool shelf_image_decode_fit(const char * path, int box_w, int box_h,
                            uint16_t ** pixels, int * out_w, int * out_h);

/* Decodes any supported JPEG/PNG/BMP (including huge 2K-8K PNGs via streaming
 * row-by-row libpng with minimal RAM), downscales to fit inside max_dim x max_dim,
 * and writes a fast-compressed RGB24 PNG to dst_png_path. */
bool shelf_image_downscale_to_png(const char * src_path, const char * dst_png_path,
                                  int max_dim);

#endif
