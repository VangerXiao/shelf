#ifndef SHELF_WPS_H
#define SHELF_WPS_H

#include <stdbool.h>

#define SHELF_WPS_COUNT 3

const char * shelf_wps_key(int index);
const char * shelf_wps_title(int index);
const char * shelf_wps_subtitle(int index);
int shelf_wps_get(void);
void shelf_wps_set(int index);
void shelf_wps_load(void);

#endif
