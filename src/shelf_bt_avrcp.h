#ifndef SHELF_BT_AVRCP_H
#define SHELF_BT_AVRCP_H

#include <stdbool.h>
#include <stdint.h>

typedef struct {
    bool available;
    char status[16];
    char title[128];
    char artist[96];
    char album[96];
    char lyric[192];
    uint32_t track_number;
    uint32_t duration_ms;
    uint32_t position_ms;
    char art_path[160];
} shelf_bt_remote_t;

enum {
    SHELF_BT_ACTION_PLAY_PAUSE = 0,
    SHELF_BT_ACTION_NEXT = 1,
    SHELF_BT_ACTION_PREV = 2,
};

void shelf_bt_avrcp_init(void);

/* Empty MAC clears the active DAC phone target and its cached metadata/art. */
void shelf_bt_avrcp_set_dac_target(const char * mac);
void shelf_bt_avrcp_control_phone(int direction);
void shelf_bt_avrcp_get_remote(shelf_bt_remote_t * out);

typedef void (*shelf_bt_scan_cb_t)(const char * mac, const char * name,
                                   bool paired, bool connected, int rssi, void * user);

/* Runs a BlueZ discovery through the system bus and reports every known
 * Device1 object (including paired/cached devices) via cb. */
bool shelf_bt_avrcp_scan(int duration_ms, shelf_bt_scan_cb_t cb, void * user);

/* Direct D-Bus helpers so shelf_bt does not depend on bluez-tools or
 * BlueZ-version-specific bluetoothctl subcommands. */
bool shelf_bt_dbus_bus_reachable(void);
bool shelf_bt_dbus_adapter_state(bool * present, bool * powered);
bool shelf_bt_dbus_set_adapter_bool(const char * prop, bool value);
bool shelf_bt_dbus_set_adapter_alias(const char * alias);
bool shelf_bt_dbus_list_devices(shelf_bt_scan_cb_t cb, void * user, bool include_le_unpaired);
bool shelf_bt_dbus_device_known(const char * mac, bool * paired, bool * connected);
bool shelf_bt_dbus_rediscover_device(const char * mac, int timeout_ms);
bool shelf_bt_dbus_device_pair_and_connect(const char * mac, bool already_paired);
bool shelf_bt_dbus_device_disconnect(const char * mac);
bool shelf_bt_dbus_device_remove(const char * mac);
bool shelf_bt_dbus_agent_registered(void);

/* Target-side transport actions coming from MPRIS methods or BlueZ's AVRCP
 * uinput node. Posting deduplicates a single headset button press that may
 * arrive through both paths. */
void shelf_bt_avrcp_post_action(int action);
bool shelf_bt_avrcp_take_action(int * action);

#endif
