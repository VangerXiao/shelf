#include "shelf_keys.h"
#include "shelf_i18n.h"
#include "shelf.h"

#include <errno.h>
#include <fcntl.h>
#include <linux/input.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/ioctl.h>
#include <unistd.h>

#define MAX_KEY_FDS 12
#define KEY_DOUBLE_MS 320u

typedef struct {
    bool held;
    bool hold_fired;
    bool double_handled;
    uint32_t pressed_at;
    uint32_t next_repeat;
    bool tap_pending;
    uint32_t tap_time;
} key_state_t;

static int g_fds[MAX_KEY_FDS];
static int g_fd_dev[MAX_KEY_FDS];
static bool g_fd_avrcp[MAX_KEY_FDS];
static int g_fd_count;
static uint32_t g_last_rescan;
static key_state_t g_states[SHELF_KEY_COUNT];
static shelf_keys_config_t g_cfg;
static bool g_combo_fired;
static bool g_screenshot_request;

bool shelf_keys_take_screenshot_request(void)
{
    bool v = g_screenshot_request;
    g_screenshot_request = false;
    return v;
}

static const char * const key_names[SHELF_KEY_COUNT] = {
    "power", "play", "next", "vol_up", "vol_down"
};
static const char * const action_names[SHELF_ACT_COUNT] = {
    "none", "play_pause", "next", "prev", "volume_up", "volume_down",
    "screen_toggle", "power_off", "seek_forward", "seek_backward"
};
static const char * const action_titles[SHELF_ACT_COUNT] = {
    "无动作", "播放/暂停", "下一曲", "上一曲", "音量 +", "音量 -",
    "开关屏幕", "电源菜单", "快进", "快退"
};

static void set_defaults(shelf_keys_config_t * c)
{
    memset(c, 0, sizeof(*c));
    c->tap[SHELF_KEY_POWER] = SHELF_ACT_SCREEN_TOGGLE;
    c->double_tap[SHELF_KEY_POWER] = SHELF_ACT_NONE;
    c->hold[SHELF_KEY_POWER] = SHELF_ACT_POWER_OFF;
    c->tap[SHELF_KEY_PLAY] = SHELF_ACT_PLAY_PAUSE;
    c->double_tap[SHELF_KEY_PLAY] = SHELF_ACT_PREV;
    c->hold[SHELF_KEY_PLAY] = SHELF_ACT_NONE;
    c->tap[SHELF_KEY_NEXT] = SHELF_ACT_NEXT;
    c->double_tap[SHELF_KEY_NEXT] = SHELF_ACT_NONE;
    c->hold[SHELF_KEY_NEXT] = SHELF_ACT_SEEK_FWD;
    c->tap[SHELF_KEY_VOL_UP] = SHELF_ACT_VOL_UP;
    c->double_tap[SHELF_KEY_VOL_UP] = SHELF_ACT_NONE;
    c->hold[SHELF_KEY_VOL_UP] = SHELF_ACT_VOL_UP;
    c->tap[SHELF_KEY_VOL_DOWN] = SHELF_ACT_VOL_DOWN;
    c->double_tap[SHELF_KEY_VOL_DOWN] = SHELF_ACT_NONE;
    c->hold[SHELF_KEY_VOL_DOWN] = SHELF_ACT_VOL_DOWN;
}

static void enforce_power_defaults(shelf_keys_config_t * c)
{
    /* Power key is system-reserved (short press sleep/wake, long press power off). */
    c->tap[SHELF_KEY_POWER] = SHELF_ACT_SCREEN_TOGGLE;
    c->double_tap[SHELF_KEY_POWER] = SHELF_ACT_NONE;
    c->hold[SHELF_KEY_POWER] = SHELF_ACT_POWER_OFF;
}

static uint32_t action_hold_ms(shelf_key_t key, shelf_key_action_t act)
{
    if (key == SHELF_KEY_POWER) return 1500u;
    switch (act) {
    case SHELF_ACT_VOL_UP:
    case SHELF_ACT_VOL_DOWN: return 360u;
    case SHELF_ACT_SEEK_FWD:
    case SHELF_ACT_SEEK_BACK: return 450u;
    default: return 520u;
    }
}

static uint32_t action_repeat_ms(shelf_key_action_t act)
{
    switch (act) {
    case SHELF_ACT_VOL_UP:
    case SHELF_ACT_VOL_DOWN: return 70u;
    case SHELF_ACT_SEEK_FWD:
    case SHELF_ACT_SEEK_BACK: return 140u;
    default: return 0u; /* Non-repeatable actions fire once per hold */
    }
}

static void set_timing(void)
{
    memset(g_states, 0, sizeof(g_states));
}

const char * shelf_key_name(shelf_key_t key)
{
    if ((unsigned) key >= SHELF_KEY_COUNT) return "?";
    return key_names[key];
}

const char * shelf_key_action_name(shelf_key_action_t action)
{
    if ((unsigned) action >= SHELF_ACT_COUNT) return "none";
    return action_names[action];
}

const char * shelf_key_action_title(shelf_key_action_t action)
{
    if ((unsigned) action >= SHELF_ACT_COUNT) return TR("无动作");
    return TR(action_titles[action]);
}

shelf_key_action_t shelf_key_parse_action(const char * name)
{
    if (!name) return SHELF_ACT_NONE;
    for (int i = 0; i < SHELF_ACT_COUNT; i++)
        if (strcasecmp(name, action_names[i]) == 0) return (shelf_key_action_t) i;
    return SHELF_ACT_NONE;
}

const shelf_keys_config_t * shelf_keys_config(void)
{
    return &g_cfg;
}

void shelf_keys_set_binding(shelf_key_t key, int gesture, shelf_key_action_t action)
{
    if ((unsigned) key >= SHELF_KEY_COUNT || key == SHELF_KEY_POWER) return;
    if ((unsigned) action >= SHELF_ACT_COUNT || action == SHELF_ACT_POWER_OFF) return;
    if (gesture == 0) g_cfg.tap[key] = action;
    else if (gesture == 1) g_cfg.double_tap[key] = action;
    else if (gesture == 2) g_cfg.hold[key] = action;
}

void shelf_keys_load_config(void)
{
    set_defaults(&g_cfg);
    char path[512];
    shelf_path(path, sizeof(path), "/keys.cfg");
    FILE * f = fopen(path, "r");
    if (!f) return;
    char line[160];
    while (fgets(line, sizeof(line), f)) {
        char * nl = strpbrk(line, "\r\n");
        if (nl) *nl = '\0';
        if (!line[0] || line[0] == '#') continue;
        char * eq = strchr(line, '=');
        if (!eq) continue;
        *eq = '\0';
        const char * key = line;
        const char * val = eq + 1;
        for (int k = 0; k < SHELF_KEY_COUNT; k++) {
            if (k == SHELF_KEY_POWER) continue;
            char prefix[32];
            int n = snprintf(prefix, sizeof(prefix), "%s_", key_names[k]);
            if (strncmp(key, prefix, (size_t) n) != 0) continue;
            const char * g = key + n;
            shelf_key_action_t act = shelf_key_parse_action(val);
            if (act == SHELF_ACT_POWER_OFF) act = SHELF_ACT_NONE;
            if (strcmp(g, "tap") == 0) g_cfg.tap[k] = act;
            else if (strcmp(g, "double") == 0) g_cfg.double_tap[k] = act;
            else if (strcmp(g, "hold") == 0) g_cfg.hold[k] = act;
            break;
        }
    }
    fclose(f);
    enforce_power_defaults(&g_cfg);
}

bool shelf_keys_save_config(void)
{
    char path[512], tmp[540];
    shelf_path(path, sizeof(path), "/keys.cfg");
    snprintf(tmp, sizeof(tmp), "%s.tmp", path);
    FILE * f = fopen(tmp, "w");
    if (!f) return false;
    fprintf(f, "# shelf physical keys\n");
    for (int k = 0; k < SHELF_KEY_COUNT; k++) {
        fprintf(f, "%s_tap=%s\n", key_names[k], shelf_key_action_name(g_cfg.tap[k]));
        fprintf(f, "%s_double=%s\n", key_names[k], shelf_key_action_name(g_cfg.double_tap[k]));
        fprintf(f, "%s_hold=%s\n", key_names[k], shelf_key_action_name(g_cfg.hold[k]));
    }
    fflush(f);
    fclose(f);
    return rename(tmp, path) == 0;
}

void shelf_keys_reload(void)
{
    shelf_keys_load_config();
}

static bool bits_have_key(const unsigned long * bits, int code)
{
    if (code < 0) return false;
    size_t word = (size_t) code / (8u * sizeof(unsigned long));
    unsigned int bit = (unsigned int) code % (8u * sizeof(unsigned long));
    return (bits[word] & (1UL << bit)) != 0;
}

static bool device_has_our_keys(int fd)
{
    unsigned long bits[KEY_MAX / (8 * sizeof(unsigned long)) + 2];
    memset(bits, 0, sizeof(bits));
    if (ioctl(fd, EVIOCGBIT(EV_KEY, sizeof(bits)), bits) < 0) return false;
    static const int wanted[] = {
        KEY_POWER, KEY_PLAYPAUSE, KEY_NEXTSONG, KEY_VOLUMEUP, KEY_VOLUMEDOWN,
        KEY_PLAYCD, KEY_PAUSECD, KEY_PREVIOUSSONG
    };
    for (size_t i = 0; i < sizeof(wanted) / sizeof(wanted[0]); i++)
        if (bits_have_key(bits, wanted[i])) return true;
    return false;
}

static bool device_is_avrcp(int fd)
{
    char name[128] = "";
    if (ioctl(fd, EVIOCGNAME(sizeof(name) - 1), name) < 0) return false;
    name[sizeof(name) - 1] = '\0';
    return strstr(name, "(AVRCP)") != NULL;
}

static bool dev_index_open(int idx)
{
    for (int i = 0; i < g_fd_count; i++)
        if (g_fd_dev[i] == idx) return true;
    return false;
}

static void close_slot(int slot)
{
    if (slot < 0 || slot >= g_fd_count) return;
    close(g_fds[slot]);
    for (int i = slot; i + 1 < g_fd_count; i++) {
        g_fds[i] = g_fds[i + 1];
        g_fd_dev[i] = g_fd_dev[i + 1];
        g_fd_avrcp[i] = g_fd_avrcp[i + 1];
    }
    g_fd_count--;
}

static void open_event_device(int idx)
{
    if (dev_index_open(idx)) return;
    if (g_fd_count >= MAX_KEY_FDS) return;
    char path[64];
    snprintf(path, sizeof(path), "/dev/input/event%d", idx);
    int fd = open(path, O_RDONLY | O_NONBLOCK | O_CLOEXEC);
    if (fd < 0) return;
    if (!device_has_our_keys(fd)) {
        close(fd);
        return;
    }
    bool avrcp = device_is_avrcp(fd);
    g_fds[g_fd_count] = fd;
    g_fd_dev[g_fd_count] = idx;
    g_fd_avrcp[g_fd_count] = avrcp;
    g_fd_count++;
    shelf_log("keys: opened %s%s", path, avrcp ? " (AVRCP)" : "");
}

void shelf_keys_flush(void)
{
    for (int i = 0; i < g_fd_count; i++) {
        struct input_event ev;
        while (read(g_fds[i], &ev, sizeof(ev)) == (ssize_t) sizeof(ev)) { }
    }
    set_timing();
}

void shelf_keys_init(void)
{
    shelf_keys_load_config();
    set_timing();
    for (int i = 0; i < g_fd_count; i++) close(g_fds[i]);
    g_fd_count = 0;
    g_last_rescan = 0;
    for (int i = 0; i < 16 && g_fd_count < MAX_KEY_FDS; i++)
        open_event_device(i);
    if (g_fd_count == 0) shelf_log("keys: no physical key device found");
}

static int raw_code_to_key(unsigned short code)
{
    switch (code) {
    case KEY_POWER: return SHELF_KEY_POWER;
    case KEY_PLAYPAUSE:
    case KEY_PLAY:
    case KEY_PAUSE: return SHELF_KEY_PLAY;
    case KEY_NEXTSONG:
    case KEY_FASTFORWARD: return SHELF_KEY_NEXT;
    case KEY_VOLUMEUP: return SHELF_KEY_VOL_UP;
    case KEY_VOLUMEDOWN: return SHELF_KEY_VOL_DOWN;
    default: return -1;
    }
}

static void emit_action(const shelf_keys_config_t * cfg, shelf_key_action_t act,
                        shelf_key_t key, bool hold, int repeat,
                        void (*cb)(const shelf_key_event_t *, void *), void * user)
{
    (void) cfg;
    if (!cb || act == SHELF_ACT_NONE) return;
    if (repeat == 0) {
        shelf_log("keys: %s %s -> %s", shelf_key_name(key),
                  hold ? "hold" : "press", shelf_key_action_name(act));
    }
    shelf_key_event_t ev;
    ev.action = act;
    ev.key = key;
    ev.repeat = repeat;
    ev.hold = hold;
    ev.avrcp = false;
    cb(&ev, user);
}

static void on_key_down(shelf_key_t key, uint32_t now,
                        void (*cb)(const shelf_key_event_t *, void *), void * user)
{
    key_state_t * s = &g_states[key];
    if (s->held) return;
    /* Second press inside the double-tap window: replace the deferred tap. */
    if (s->tap_pending && now - s->tap_time <= KEY_DOUBLE_MS &&
        g_cfg.double_tap[key] != SHELF_ACT_NONE) {
        s->tap_pending = false;
        s->held = true;
        s->pressed_at = now;
        s->hold_fired = true; /* a double tap does not also trigger hold */
        s->double_handled = true;
        s->next_repeat = now + action_hold_ms(key, g_cfg.hold[key]);
        emit_action(&g_cfg, g_cfg.double_tap[key], key, false, 0, cb, user);
        return;
    }
    s->held = true;
    s->hold_fired = false;
    s->double_handled = false;
    s->pressed_at = now;
    s->next_repeat = now + action_hold_ms(key, g_cfg.hold[key]);
}

static void on_key_up(shelf_key_t key, uint32_t now,
                      void (*cb)(const shelf_key_event_t *, void *), void * user)
{
    key_state_t * s = &g_states[key];
    if (!s->held) return;
    s->held = false;
    if (s->double_handled) {
        s->double_handled = false;
        return;
    }
    if (s->hold_fired) return;
    /* If a double-tap binding is configured (even on Vol+/Vol- or when tap is NONE),
     * open the double-tap disambiguation window so double-tap always works! */
    if (g_cfg.double_tap[key] != SHELF_ACT_NONE) {
        s->tap_pending = true;
        s->tap_time = now;
    } else if (g_cfg.tap[key] != SHELF_ACT_NONE) {
        emit_action(&g_cfg, g_cfg.tap[key], key, false, 0, cb, user);
    }
}

static shelf_key_action_t avrcp_code_action(unsigned short code, shelf_key_t * key_out)
{
    switch (code) {
    case KEY_PLAYCD:
    case KEY_PAUSECD:
        if (key_out) *key_out = SHELF_KEY_PLAY;
        return SHELF_ACT_PLAY_PAUSE;
    case KEY_NEXTSONG:
        if (key_out) *key_out = SHELF_KEY_NEXT;
        return SHELF_ACT_NEXT;
    case KEY_PREVIOUSSONG:
        if (key_out) *key_out = SHELF_KEY_PLAY;
        return SHELF_ACT_PREV;
    default:
        return SHELF_ACT_NONE;
    }
}

void shelf_keys_poll(uint32_t now_ms, void (*cb)(const shelf_key_event_t *, void *),
                     void * user)
{
    /* Drain raw evdev events. */
    for (int i = g_fd_count - 1; i >= 0; i--) {
        for (;;) {
            struct input_event ev;
            ssize_t n = read(g_fds[i], &ev, sizeof(ev));
            if (n != (ssize_t) sizeof(ev)) {
                if (n == 0 || (n < 0 && errno != EAGAIN && errno != EWOULDBLOCK &&
                               errno != EINTR && errno != ENODEV)) {
                    close_slot(i);
                } else if (n < 0 && errno == ENODEV) {
                    close_slot(i);
                }
                break;
            }
            if (ev.type != EV_KEY) continue;
            if (g_fd_avrcp[i]) {
                if (ev.value != 1 || !cb) continue;
                shelf_key_t akey = SHELF_KEY_PLAY;
                shelf_key_action_t act = avrcp_code_action(ev.code, &akey);
                if (act != SHELF_ACT_NONE) {
                    shelf_key_event_t aev;
                    memset(&aev, 0, sizeof(aev));
                    aev.action = act;
                    aev.key = akey;
                    aev.avrcp = true;
                    cb(&aev, user);
                }
                continue;
            }
            int key = raw_code_to_key(ev.code);
            if (key < 0) continue;
            if (ev.value == 1) on_key_down((shelf_key_t) key, now_ms, cb, user);
            else if (ev.value == 0) on_key_up((shelf_key_t) key, now_ms, cb, user);
        }
    }
    if (now_ms - g_last_rescan >= 1000) {
        g_last_rescan = now_ms;
        for (int i = 0; i < 16 && g_fd_count < MAX_KEY_FDS; i++)
            open_event_device(i);
    }

    /* Power + volume-down is the system screenshot chord. Suppress the normal
     * power/volume tap and hold actions while the chord is held. */
    bool chord = g_states[SHELF_KEY_POWER].held && g_states[SHELF_KEY_VOL_DOWN].held;
    if (chord && !g_combo_fired) {
        g_combo_fired = true;
        g_screenshot_request = true;
        key_state_t * p = &g_states[SHELF_KEY_POWER];
        key_state_t * v = &g_states[SHELF_KEY_VOL_DOWN];
        p->tap_pending = false;
        v->tap_pending = false;
        p->hold_fired = true;
        v->hold_fired = true;
    } else if (!chord && g_combo_fired) {
        g_combo_fired = false;
    }

    for (int k = 0; k < SHELF_KEY_COUNT; k++) {
        shelf_key_t key = (shelf_key_t) k;
        key_state_t * s = &g_states[k];
        if (s->tap_pending && now_ms - s->tap_time >= KEY_DOUBLE_MS) {
            s->tap_pending = false;
            if (g_cfg.tap[k] != SHELF_ACT_NONE)
                emit_action(&g_cfg, g_cfg.tap[k], key, false, 0, cb, user);
        }
        shelf_key_action_t hact = g_cfg.hold[k];
        uint32_t rep_ms = action_repeat_ms(hact);
        if (s->held && !s->hold_fired && now_ms >= s->next_repeat) {
            s->hold_fired = true;
            if (hact != SHELF_ACT_NONE) {
                emit_action(&g_cfg, hact, key, true, 0, cb, user);
                if (rep_ms > 0) s->next_repeat = now_ms + rep_ms;
            }
        } else if (s->held && s->hold_fired && hact != SHELF_ACT_NONE &&
                   rep_ms > 0 && now_ms >= s->next_repeat) {
            int repeat = 1;
            while (now_ms >= s->next_repeat + rep_ms && repeat < 8) {
                repeat++;
                s->next_repeat += rep_ms;
            }
            s->next_repeat += rep_ms;
            emit_action(&g_cfg, hact, key, true, repeat, cb, user);
        }
    }
}
