#ifndef SHELF_TAB_TRANSITION_H
#define SHELF_TAB_TRANSITION_H

#include "shelf.h"

typedef struct {
    lv_obj_t * snap_img;
    lv_draw_buf_t * snap_buf;
    lv_image_dsc_t * snap_dsc;
} shelf_tab_transition_t;

/* Bar/tab page transition using the same three styles as the system settings
 * transition (developer options): horizontal smooth snapshot slide, plain
 * horizontal slide, and vertical slide. Call prepare() before rebuilding the
 * content container and enter() immediately afterwards. */
void shelf_tab_transition_prepare(shelf_tab_transition_t * t, lv_obj_t * content);
void shelf_tab_transition_enter(shelf_tab_transition_t * t, lv_obj_t * content, int dir);
void shelf_tab_transition_cancel(shelf_tab_transition_t * t, lv_obj_t * content);

#endif
