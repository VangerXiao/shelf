#ifndef SHELF_KEYS_H
#define SHELF_KEYS_H

#include <stdbool.h>
#include <stdint.h>

typedef enum {
    SHELF_KEY_POWER = 0,
    SHELF_KEY_PLAY,
    SHELF_KEY_NEXT,
    SHELF_KEY_VOL_UP,
    SHELF_KEY_VOL_DOWN,
    SHELF_KEY_COUNT
} shelf_key_t;

typedef enum {
    SHELF_ACT_NONE = 0,
    SHELF_ACT_PLAY_PAUSE,
    SHELF_ACT_NEXT,
    SHELF_ACT_PREV,
    SHELF_ACT_VOL_UP,
    SHELF_ACT_VOL_DOWN,
    SHELF_ACT_SCREEN_TOGGLE,
    SHELF_ACT_POWER_OFF,
    SHELF_ACT_SEEK_FWD,
    SHELF_ACT_SEEK_BACK,
    SHELF_ACT_COUNT
} shelf_key_action_t;

typedef struct {
    shelf_key_action_t tap[SHELF_KEY_COUNT];
    shelf_key_action_t double_tap[SHELF_KEY_COUNT];
    shelf_key_action_t hold[SHELF_KEY_COUNT];
} shelf_keys_config_t;

typedef struct {
    shelf_key_action_t action;
    shelf_key_t key;
    int repeat;       /* 0 = tap/first hold, 1.. = hold repeats */
    bool hold;
    bool avrcp;       /* true for BlueZ "<device> (AVRCP)" uinput transport keys */
} shelf_key_event_t;

void shelf_keys_init(void);
void shelf_keys_flush(void);
void shelf_keys_reload(void);
void shelf_keys_load_config(void);
bool shelf_keys_save_config(void);
const shelf_keys_config_t * shelf_keys_config(void);
void shelf_keys_set_binding(shelf_key_t key, int gesture, shelf_key_action_t action);

const char * shelf_key_name(shelf_key_t key);
const char * shelf_key_action_name(shelf_key_action_t action);
const char * shelf_key_action_title(shelf_key_action_t action);
shelf_key_action_t shelf_key_parse_action(const char * name);

/* Poll raw evdev events and timers; invokes cb for recognized actions. */
void shelf_keys_poll(uint32_t now_ms, void (*cb)(const shelf_key_event_t * ev, void * user),
                     void * user);

/* True once after power + volume-down is pressed together. */
bool shelf_keys_take_screenshot_request(void);

#endif
