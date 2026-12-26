#ifndef SHELF_BT_H
#define SHELF_BT_H

#include <stdbool.h>
#include <stdint.h>

#define SHELF_BT_MAX_DEV 24

/* A2DP codec preference bits. SBC is mandatory and always enabled. */
#define SHELF_BT_CODEC_SBC      (1u << 0)
#define SHELF_BT_CODEC_SBC_XQ   (1u << 1)
#define SHELF_BT_CODEC_AAC      (1u << 2)
#define SHELF_BT_CODEC_APTX     (1u << 3)
#define SHELF_BT_CODEC_APTX_HD  (1u << 4)
#define SHELF_BT_CODEC_LDAC     (1u << 5)
#define SHELF_BT_CODEC_ALL      (SHELF_BT_CODEC_SBC | SHELF_BT_CODEC_SBC_XQ | \
                                 SHELF_BT_CODEC_AAC | SHELF_BT_CODEC_APTX | \
                                 SHELF_BT_CODEC_APTX_HD | SHELF_BT_CODEC_LDAC)

typedef struct {
    char mac[18];
    char name[65];
    bool paired;
    bool connected;
    int rssi;
} shelf_bt_dev_t;

typedef struct {
    bool enabled;
    bool busy;
    bool dac_mode;
    bool scanning;
    bool adapter_present;
    bool connected;
    bool audio_connected;
    char conn_mac[18];
    char conn_name[65];
    bool dac_receiving;
    bool dac_audio_suspended;
    char dac_mac[18];
    bool dac_phone_control;
    char dac_status[16];
    char dac_title[128];
    char dac_artist[96];
    char dac_album[96];
    char dac_lyric[192];
    uint32_t dac_duration_ms;
    uint32_t dac_position_ms;
    char dac_art_path[160];
    bool transmit_enabled;
    bool transmit_active;
    char message[80];
    int dev_count;
    shelf_bt_dev_t devs[SHELF_BT_MAX_DEV];
    uint32_t seq;
} shelf_bt_state_t;

void shelf_bt_init(void);
void shelf_bt_poll(void);
void shelf_bt_get_state(shelf_bt_state_t * out);
void shelf_bt_set_enabled(bool enabled);
void shelf_bt_scan(void);
void shelf_bt_device_action(const char * mac);
void shelf_bt_remove_device(const char * mac);
void shelf_bt_set_dac_mode(bool enabled);
void shelf_bt_set_transmit(bool enabled);
void shelf_bt_dac_control(int direction);
void shelf_bt_dac_suspend_audio(void);
void shelf_bt_dac_resume_audio(void);
void shelf_bt_post_avrcp_action(int action);
bool shelf_bt_take_avrcp_action(int * action);

/* Codec preference lists. `source` selects Bluetooth transmit (R1 -> headphone);
 * false selects DAC receive (phone -> R1). SBC is always enabled. */
uint32_t shelf_bt_codec_mask(bool source);
void shelf_bt_codec_set_mask(bool source, uint32_t mask);

#ifdef HOST_PREVIEW
void shelf_bt_preview_set(const shelf_bt_state_t * st);
#endif

#endif
