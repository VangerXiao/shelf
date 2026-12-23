#ifndef SHELF_ICON_H
#define SHELF_ICON_H

#include "shelf.h"

lv_obj_t * shelf_icon_create(lv_obj_t * parent, const char * name, int x, int y, int size);
void shelf_icon_set(lv_obj_t * image, const char * name);

#endif
