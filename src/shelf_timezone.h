#ifndef SHELF_TIMEZONE_H
#define SHELF_TIMEZONE_H

#include <stdbool.h>

typedef struct {
    const char * id;
    const char * label;
    const char * zone;
    const char * offset;
} shelf_region_t;

void shelf_timezone_init(void);
int shelf_region_count(void);
const shelf_region_t * shelf_region_at(int index);
int shelf_region_current(void);
bool shelf_region_set(int index);

#endif
