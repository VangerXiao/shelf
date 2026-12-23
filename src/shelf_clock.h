#ifndef SHELF_CLOCK_H
#define SHELF_CLOCK_H

#include <stdbool.h>

#define SHELF_CLOCK_MAX_ALARMS 8

typedef struct {
    int hour;
    int minute;
    bool enabled;
} shelf_alarm_t;

void shelf_clock_init(void);
int shelf_clock_alarm_count(void);
const shelf_alarm_t * shelf_clock_alarm_get(int index);
bool shelf_clock_alarm_add(int hour, int minute);
bool shelf_clock_alarm_set_enabled(int index, bool enabled);
bool shelf_clock_alarm_remove(int index);
bool shelf_clock_alarm_due(int * hour, int * minute);

#endif
