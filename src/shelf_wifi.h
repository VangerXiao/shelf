#ifndef SHELF_WIFI_H
#define SHELF_WIFI_H

#include <stdbool.h>
#include <stdint.h>

#define SHELF_WIFI_MAX_AP 24
#define SHELF_WIFI_MAX_SAVED 8

typedef struct {
    char ssid[33];
    int signal;      /* 0..4 */
    bool secured;
    bool saved;
    int saved_id;
} shelf_wifi_ap_t;

typedef struct {
    char ssid[33];
    int id;
    bool current;
} shelf_wifi_saved_t;

typedef struct {
    bool enabled;
    bool busy;
    bool associated;
    bool scanning;
    bool connecting;
    char ssid[33];
    char ip[16];
    char mac[18];
    int signal;
    char message[80];
    int ap_count;
    shelf_wifi_ap_t aps[SHELF_WIFI_MAX_AP];
    int saved_count;
    shelf_wifi_saved_t saved[SHELF_WIFI_MAX_SAVED];
    uint32_t seq;
} shelf_wifi_state_t;

void shelf_wifi_init(void);
void shelf_wifi_poll(void);
void shelf_wifi_get_state(shelf_wifi_state_t * out);
void shelf_wifi_set_enabled(bool enabled);
void shelf_wifi_scan(void);
bool shelf_wifi_connect(const char * ssid, const char * password);
bool shelf_wifi_connect_saved(int id);
void shelf_wifi_disconnect(void);
bool shelf_wifi_forget_current(void);

#ifdef HOST_PREVIEW
void shelf_wifi_preview_set(const shelf_wifi_state_t * st);
bool shelf_wifi_preview_psk(const char * passphrase, const char * ssid, char out[65]);
#endif

#endif
