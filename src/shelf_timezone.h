#ifndef SHELF_TIMEZONE_H
#define SHELF_TIMEZONE_H

#include <stdbool.h>
#include <time.h>

typedef struct {
    const char * id;
    const char * group;
    const char * label;
    const char * zone;
    const char * offset;
} shelf_region_t;

typedef struct {
    bool auto_enabled;
    bool syncing;
    bool synced_ok;
    time_t last_sync_time;
    char server[64];
    char status_msg[96];
} shelf_ntp_state_t;

void shelf_timezone_init(void);
int shelf_region_count(void);
const shelf_region_t * shelf_region_at(int index);
int shelf_region_current(void);
bool shelf_region_set(int index);
void shelf_region_format_offset(const shelf_region_t * r, char * out, size_t cap);

/* Network Auto Time Sync (SNTP over UDP + hardware RTC persistence). */
bool shelf_time_auto_ntp_get(void);
void shelf_time_auto_ntp_set(bool enabled);
void shelf_time_sync_now(void);
void shelf_time_poll_auto_sync(bool network_ready);
void shelf_time_get_ntp_state(shelf_ntp_state_t * out);

/* Manual local wall-clock date/time setter (persists to hardware RTC). */
bool shelf_time_set_manual(int year, int mon, int mday, int hour, int min);

#endif
