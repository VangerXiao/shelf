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

#endif
