#ifndef SHELF_GALLERY_H
#define SHELF_GALLERY_H

#include "shelf.h"

/* Opens the full-screen image viewer on lv_layer_top(). `paths` is an array of
 * image paths; `index` selects the initial image. Duplicate paths are ignored
 * beyond the viewer's internal limit. */
void shelf_gallery_open_viewer(const char * const * paths, int count, int index);
void shelf_gallery_open_viewer_zoom(const char * const * paths, int count, int index,
                                    int x, int y, int width, int height);
bool shelf_gallery_viewer_is_open(void);

typedef bool (*shelf_gallery_return_rect_cb_t)(int index, int * x, int * y,
                                               int * width, int * height,
                                               void * user);
void shelf_gallery_set_return_rect_cb(shelf_gallery_return_rect_cb_t cb, void * user);

typedef bool (*shelf_gallery_thumb_cb_t)(int index, const uint16_t ** pixels,
                                         int * w, int * h, void * user);
void shelf_gallery_set_thumb_cb(shelf_gallery_thumb_cb_t cb, void * user);

typedef void (*shelf_gallery_delete_cb_t)(const char * path, void * user);
void shelf_gallery_set_delete_cb(shelf_gallery_delete_cb_t cb, void * user);

#endif
