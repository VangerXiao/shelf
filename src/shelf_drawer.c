/* Material 3 Android-style pull-down Control Center with long-press
 * reorderable Quick Settings tiles, brightness slider, and empty notification
 * section. */
#include "shelf_drawer.h"
#include "shelf_blur.h"
#include "shelf_audioc.h"
#include "shelf_eq.h"
#include "shelf_power.h"
#include "shelf_wifi.h"
#include "shelf_bt.h"
#include "shelf_icon.h"
#include "shelf_light.h"
#include "shelf_ui_config.h"
#include "misc/cache/instance/lv_image_cache.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define PANEL_X 16
#define PANEL_Y 18
#define PANEL_W 448
#define PANEL_H 704

#define TILE_COUNT 8
#define TILE_W 206
#define TILE_H 68
#define TILE_GAP_X 12
#define TILE_GAP_Y 12
#define TILE_X0 12
#define TILE_Y0 84

#define BRIGHT_Y 412
#define BRIGHT_H 54

#define NOTIF_Y 484
#define NOTIF_H 198

enum {
    TILE_WIFI = 0,
    TILE_BT,
    TILE_EQ,
    TILE_BASS,
    TILE_CROSSFEED,
    TILE_HAAS,
    TILE_FADE,
    TILE_OUTPUT,
};

typedef struct {
    lv_obj_t * box;
    lv_obj_t * icon_bg;
    lv_obj_t * icon;
    lv_obj_t * title;
    lv_obj_t * state;
    lv_obj_t * spinner;
} drawer_tile_t;

static shelf_drawer_open_app_cb g_open_app;
static bool g_open;
static lv_obj_t * g_root;
static lv_obj_t * g_bg_img;
static lv_obj_t * g_scrim;
static lv_obj_t * g_panel;
static lv_obj_t * g_header_title;
static lv_obj_t * g_done_btn;
static lv_obj_t * g_close_btn;
static lv_obj_t * g_bright_slider;
static lv_obj_t * g_bright_value;
static lv_obj_t * g_bright_icon;
static drawer_tile_t g_tiles[TILE_COUNT];
static int g_order[TILE_COUNT] = { 0, 1, 2, 3, 4, 5, 6, 7 };
static bool g_reorder_mode;
static int g_reorder_sel = -1;
static bool g_skip_next_click;

static bool g_wifi_pending;
static bool g_wifi_pending_target;
static uint32_t g_wifi_pending_ms;
static bool g_bt_pending;
static bool g_bt_pending_target;
static uint32_t g_bt_pending_ms;

static lv_image_dsc_t g_blur_dsc;
static uint16_t * g_blur_pixels;
static bool g_syncing;
static uint32_t g_last_refresh;

static const char * const tile_titles[TILE_COUNT] = {
    "WLAN", "蓝牙", "音效", "低音增强",
    "交叉馈送", "哈斯环绕", "淡入淡出", "输出",
};
static const char * const tile_icons[TILE_COUNT] = {
    "wifi", "bluetooth", "graphic_eq", "waves",
    "swap_horiz", "surround_sound", "gradient", "speaker",
};

static lv_obj_t * ui_obj(lv_obj_t * parent, int x, int y, int w, int h)
{
    lv_obj_t * o = lv_obj_create(parent);
    lv_obj_remove_style_all(o);
    lv_obj_set_pos(o, x, y);
    lv_obj_set_size(o, w, h);
    lv_obj_clear_flag(o, LV_OBJ_FLAG_SCROLLABLE);
    return o;
}

static void set_font(lv_obj_t * label, lv_font_t * font)
{
    if (font) lv_obj_set_style_text_font(label, font, 0);
}

static void anim_y_cb(void * var, int32_t v)
{
    lv_obj_set_y((lv_obj_t *) var, v);
}

static void spin_exec(void * var, int32_t v)
{
    lv_arc_set_rotation((lv_obj_t *) var, v);
}

static lv_obj_t * make_spinner(lv_obj_t * parent, int x, int y, int size)
{
    lv_obj_t * arc = lv_arc_create(parent);
    lv_obj_remove_style_all(arc);
    lv_obj_set_pos(arc, x, y);
    lv_obj_set_size(arc, size, size);
    lv_arc_set_bg_angles(arc, 0, 360);
    lv_arc_set_angles(arc, 0, 100);
    lv_obj_set_style_arc_width(arc, 3, LV_PART_MAIN);
    lv_obj_set_style_arc_color(arc, lv_color_hex(0x6750A4), LV_PART_MAIN);
    lv_obj_set_style_arc_opa(arc, 45, LV_PART_MAIN);
    lv_obj_set_style_arc_width(arc, 3, LV_PART_INDICATOR);
    lv_obj_set_style_arc_color(arc, lv_color_hex(LIGHT_PRIMARY), LV_PART_INDICATOR);
    lv_obj_set_style_arc_opa(arc, LV_OPA_COVER, LV_PART_INDICATOR);
    lv_obj_set_style_arc_rounded(arc, true, LV_PART_INDICATOR);
    lv_obj_clear_flag(arc, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_flag(arc, LV_OBJ_FLAG_HIDDEN);
    return arc;
}

static void spinner_set_active(lv_obj_t * arc, bool active)
{
    if (!arc) return;
    if (active) {
        if (lv_obj_has_flag(arc, LV_OBJ_FLAG_HIDDEN)) {
            lv_obj_remove_flag(arc, LV_OBJ_FLAG_HIDDEN);
            lv_anim_delete(arc, spin_exec);
            lv_anim_t a;
            lv_anim_init(&a);
            lv_anim_set_var(&a, arc);
            lv_anim_set_values(&a, 0, 360);
            lv_anim_set_time(&a, 900);
            lv_anim_set_repeat_count(&a, LV_ANIM_REPEAT_INFINITE);
            lv_anim_set_exec_cb(&a, spin_exec);
            lv_anim_start(&a);
        }
    } else {
        lv_anim_delete(arc, spin_exec);
        lv_obj_add_flag(arc, LV_OBJ_FLAG_HIDDEN);
    }
}

static void drawer_free_blur(void)
{
    if (g_bg_img) lv_image_set_src(g_bg_img, NULL);
    lv_image_cache_drop(&g_blur_dsc);
    free(g_blur_pixels);
    g_blur_pixels = NULL;
    memset(&g_blur_dsc, 0, sizeof(g_blur_dsc));
}

static void drawer_build_blur(void)
{
    drawer_free_blur();
    if (!g_bg_img) return;
    uint16_t * px = shelf_blur_screen_rgb565(lv_screen_active(), SHELF_W, SHELF_H,
                                             8, 3, 28, 0x261E38, 16);
    if (!px) {
        lv_obj_add_flag(g_bg_img, LV_OBJ_FLAG_HIDDEN);
        return;
    }
    g_blur_pixels = px;
    memset(&g_blur_dsc, 0, sizeof(g_blur_dsc));
    g_blur_dsc.header.magic = LV_IMAGE_HEADER_MAGIC;
    g_blur_dsc.header.cf = LV_COLOR_FORMAT_RGB565;
    g_blur_dsc.header.w = SHELF_W;
    g_blur_dsc.header.h = SHELF_H;
    g_blur_dsc.header.stride = SHELF_W * 2;
    g_blur_dsc.data_size = SHELF_W * SHELF_H * 2;
    g_blur_dsc.data = (const uint8_t *) px;
    lv_image_set_src(g_bg_img, &g_blur_dsc);
    lv_obj_remove_flag(g_bg_img, LV_OBJ_FLAG_HIDDEN);
}

static void layout_tiles(void)
{
    for (int slot = 0; slot < TILE_COUNT; slot++) {
        int id = g_order[slot];
        if (id < 0 || id >= TILE_COUNT) continue;
        drawer_tile_t * t = &g_tiles[id];
        if (!t->box) continue;
        int col = slot % 2;
        int row = slot / 2;
        int x = TILE_X0 + col * (TILE_W + TILE_GAP_X);
        int y = TILE_Y0 + row * (TILE_H + TILE_GAP_Y);
        lv_obj_set_pos(t->box, x, y);
    }
}

static void update_reorder_header(void)
{
    if (g_header_title)
        lv_label_set_text(g_header_title, g_reorder_mode ? "点击目标交换位置" : "控制中心");
    if (g_done_btn) {
        if (g_reorder_mode) lv_obj_remove_flag(g_done_btn, LV_OBJ_FLAG_HIDDEN);
        else lv_obj_add_flag(g_done_btn, LV_OBJ_FLAG_HIDDEN);
    }
    if (g_close_btn) {
        if (g_reorder_mode) lv_obj_add_flag(g_close_btn, LV_OBJ_FLAG_HIDDEN);
        else lv_obj_remove_flag(g_close_btn, LV_OBJ_FLAG_HIDDEN);
    }
}

static void refresh_states(void)
{
    uint32_t now = lv_tick_get();
    g_last_refresh = now;

    shelf_wifi_state_t wifi;
    shelf_wifi_get_state(&wifi);
    if (g_wifi_pending && !wifi.busy &&
        (wifi.enabled == g_wifi_pending_target || now - g_wifi_pending_ms > 3500))
        g_wifi_pending = false;
    bool wifi_busy = wifi.busy || g_wifi_pending;
    bool wifi_on = g_wifi_pending ? g_wifi_pending_target : wifi.enabled;

    shelf_bt_state_t bt;
    shelf_bt_get_state(&bt);
    if (g_bt_pending && !bt.busy &&
        (bt.enabled == g_bt_pending_target || now - g_bt_pending_ms > 3500))
        g_bt_pending = false;
    bool bt_busy = bt.busy || g_bt_pending;
    bool bt_on = g_bt_pending ? g_bt_pending_target : bt.enabled;

    shelf_audioc_state_t st;
    memset(&st, 0, sizeof(st));
    shelf_audioc_read_state(&st);

    bool on[TILE_COUNT];
    bool busy[TILE_COUNT] = {0};
    char state_text[TILE_COUNT][28];

    on[TILE_WIFI] = wifi_on;
    busy[TILE_WIFI] = wifi_busy;
    if (wifi_busy) snprintf(state_text[TILE_WIFI], sizeof(state_text[TILE_WIFI]), "切换中…");
    else if (wifi.associated && wifi.ssid[0]) snprintf(state_text[TILE_WIFI], sizeof(state_text[TILE_WIFI]), "%s", wifi.ssid);
    else snprintf(state_text[TILE_WIFI], sizeof(state_text[TILE_WIFI]), wifi_on ? "已开启" : "已关闭");

    on[TILE_BT] = bt_on;
    busy[TILE_BT] = bt_busy;
    if (bt_busy) snprintf(state_text[TILE_BT], sizeof(state_text[TILE_BT]), "切换中…");
    else if (bt.connected && bt.conn_name[0]) snprintf(state_text[TILE_BT], sizeof(state_text[TILE_BT]), "%s", bt.conn_name);
    else snprintf(state_text[TILE_BT], sizeof(state_text[TILE_BT]), bt_on ? "已开启" : "已关闭");

    bool tone_on = st.tone_mode == SHELF_TONE_PEQ ? st.peq_enabled :
                   st.tone_mode == SHELF_TONE_MSEB ? st.mseb_enabled : st.eq_enabled;
    on[TILE_EQ] = tone_on;
    snprintf(state_text[TILE_EQ], sizeof(state_text[TILE_EQ]), tone_on ? "已开启" : "已关闭");

    on[TILE_BASS] = st.bass_enabled;
    if (st.bass_enabled) snprintf(state_text[TILE_BASS], sizeof(state_text[TILE_BASS]), "%d%%", st.bass_level);
    else snprintf(state_text[TILE_BASS], sizeof(state_text[TILE_BASS]), "已关闭");

    on[TILE_CROSSFEED] = st.crossfeed_enabled;
    if (st.crossfeed_enabled) snprintf(state_text[TILE_CROSSFEED], sizeof(state_text[TILE_CROSSFEED]), "%d%%", st.crossfeed);
    else snprintf(state_text[TILE_CROSSFEED], sizeof(state_text[TILE_CROSSFEED]), "已关闭");

    on[TILE_HAAS] = st.haas_enabled;
    if (st.haas_enabled) snprintf(state_text[TILE_HAAS], sizeof(state_text[TILE_HAAS]), "%d%%", st.haas_level);
    else snprintf(state_text[TILE_HAAS], sizeof(state_text[TILE_HAAS]), "已关闭");

    on[TILE_FADE] = st.fade_enabled;
    if (st.fade_enabled) snprintf(state_text[TILE_FADE], sizeof(state_text[TILE_FADE]), "%d ms", st.fade_ms);
    else snprintf(state_text[TILE_FADE], sizeof(state_text[TILE_FADE]), "已关闭");

    on[TILE_OUTPUT] = strcmp(st.output, "usb_dac") == 0;
    snprintf(state_text[TILE_OUTPUT], sizeof(state_text[TILE_OUTPUT]), "%s",
             on[TILE_OUTPUT] ? "USB DAC" : (st.usb_dac ? "内置音频" : "未接 DAC"));

    for (int i = 0; i < TILE_COUNT; i++) {
        drawer_tile_t * t = &g_tiles[i];
        if (!t->box) continue;
        bool sel = g_reorder_mode && g_reorder_sel == i;
        uint32_t bg = busy[i] ? 0xD2CCD9 :
                      on[i] ? LIGHT_PRIMARY : 0xE6E0F0;
        uint32_t fg = on[i] && !busy[i] ? 0xFFFFFF :
                      busy[i] ? 0x5B5566 : LIGHT_INK;
        uint32_t sub = on[i] && !busy[i] ? 0xE8DEF8 :
                       busy[i] ? 0x6A6475 : LIGHT_MUTED;
        uint32_t ibg = on[i] && !busy[i] ? 0x7D67B8 : 0xD7D0E4;

        lv_obj_set_style_bg_color(t->box, lv_color_hex(sel ? LIGHT_SELECTED : bg), 0);
        lv_obj_set_style_bg_opa(t->box, LV_OPA_COVER, 0);
        lv_obj_set_style_border_width(t->box, sel ? 2 : (g_reorder_mode ? 1 : 0), 0);
        lv_obj_set_style_border_color(t->box, lv_color_hex(sel ? LIGHT_PRIMARY : 0xB8AEC9), 0);
        lv_obj_set_style_border_opa(t->box, sel ? LV_OPA_COVER : 150, 0);

        lv_obj_set_style_bg_color(t->icon_bg, lv_color_hex(sel ? LIGHT_PRIMARY : ibg), 0);
        lv_obj_set_style_image_recolor(t->icon, lv_color_hex(sel ? 0xFFFFFF : fg), 0);
        lv_obj_set_style_image_recolor_opa(t->icon, LV_OPA_COVER, 0);
        lv_obj_set_style_text_color(t->title, lv_color_hex(sel ? LIGHT_INK : fg), 0);
        lv_obj_set_style_text_color(t->state, lv_color_hex(sel ? LIGHT_PRIMARY : sub), 0);
        lv_label_set_text(t->state, state_text[i]);
        spinner_set_active(t->spinner, busy[i]);
    }

    g_syncing = true;
    if (g_bright_slider) {
        int bright = shelf_power_brightness_get();
        if (!lv_obj_has_state(g_bright_slider, LV_STATE_PRESSED))
            lv_slider_set_value(g_bright_slider, bright, LV_ANIM_OFF);
        if (g_bright_value) {
            char buf[16];
            snprintf(buf, sizeof(buf), "%d%%", bright);
            lv_label_set_text(g_bright_value, buf);
            lv_obj_set_style_text_color(g_bright_value,
                                        lv_color_hex(bright >= 86 ? 0xFFFFFF : LIGHT_INK), 0);
        }
        if (g_bright_icon)
            lv_obj_set_style_image_recolor(g_bright_icon,
                                           lv_color_hex(bright >= 14 ? 0xFFFFFF : LIGHT_INK), 0);
    }
    g_syncing = false;
    update_reorder_header();
}

static void exit_reorder_mode(void)
{
    g_reorder_mode = false;
    g_reorder_sel = -1;
    update_reorder_header();
    refresh_states();
}

static void tile_long_press_cb(lv_event_t * e)
{
    lv_event_stop_bubbling(e);
    int id = (int) (intptr_t) lv_event_get_user_data(e);
    g_reorder_mode = true;
    g_reorder_sel = id;
    g_skip_next_click = true;
    refresh_states();
}

static void swap_tile_ids(int a_id, int b_id)
{
    int sa = -1, sb = -1;
    for (int i = 0; i < TILE_COUNT; i++) {
        if (g_order[i] == a_id) sa = i;
        if (g_order[i] == b_id) sb = i;
    }
    if (sa < 0 || sb < 0 || sa == sb) return;
    int tmp = g_order[sa];
    g_order[sa] = g_order[sb];
    g_order[sb] = tmp;
    shelf_ui_set_drawer_order(g_order);
    layout_tiles();
}

static void tile_clicked_cb(lv_event_t * e)
{
    lv_event_stop_bubbling(e);
    if (g_skip_next_click) {
        g_skip_next_click = false;
        return;
    }
    int id = (int) (intptr_t) lv_event_get_user_data(e);

    if (g_reorder_mode) {
        if (g_reorder_sel < 0) {
            g_reorder_sel = id;
        } else if (g_reorder_sel == id) {
            g_reorder_sel = -1;
        } else {
            swap_tile_ids(g_reorder_sel, id);
            g_reorder_sel = -1;
        }
        refresh_states();
        return;
    }

    if (id == TILE_WIFI) {
        shelf_wifi_state_t wst;
        shelf_wifi_get_state(&wst);
        if (!wst.busy && !g_wifi_pending) {
            g_wifi_pending = true;
            g_wifi_pending_target = !wst.enabled;
            g_wifi_pending_ms = lv_tick_get();
            shelf_wifi_set_enabled(g_wifi_pending_target);
        }
        refresh_states();
        return;
    }
    if (id == TILE_BT) {
        shelf_bt_state_t bst;
        shelf_bt_get_state(&bst);
        if (!bst.busy && !g_bt_pending) {
            g_bt_pending = true;
            g_bt_pending_target = !bst.enabled;
            g_bt_pending_ms = lv_tick_get();
            shelf_bt_set_enabled(g_bt_pending_target);
        }
        refresh_states();
        return;
    }

    shelf_audioc_state_t st;
    memset(&st, 0, sizeof(st));
    shelf_audioc_read_state(&st);
    switch (id) {
    case TILE_EQ:
        if (st.tone_mode == SHELF_TONE_PEQ)
            shelf_audioc_command("peq %s", st.peq_enabled ? "off" : "on");
        else if (st.tone_mode == SHELF_TONE_MSEB)
            shelf_audioc_command("mseb %s", st.mseb_enabled ? "off" : "on");
        else
            shelf_audioc_command("eq %s", st.eq_enabled ? "off" : "on");
        break;
    case TILE_BASS:
        shelf_audioc_command("bass %s", st.bass_enabled ? "off" : "on");
        break;
    case TILE_CROSSFEED:
        shelf_audioc_command("crossfeed %s", st.crossfeed_enabled ? "off" : "on");
        break;
    case TILE_HAAS:
        shelf_audioc_command("haas %s", st.haas_enabled ? "off" : "on");
        break;
    case TILE_FADE:
        shelf_audioc_command("fade %s", st.fade_enabled ? "off" : "on");
        break;
    case TILE_OUTPUT:
        if (st.usb_dac) {
            const char * target = strcmp(st.output, "usb_dac") == 0 ? "internal" : "usb_dac";
            shelf_audioc_command("set_output %s", target);
        }
        break;
    default:
        break;
    }
    refresh_states();
}

static void bright_changed_cb(lv_event_t * e)
{
    (void) e;
    if (!g_bright_slider || g_syncing) return;
    int v = (int) lv_slider_get_value(g_bright_slider);
    shelf_power_brightness_set(v);
    if (g_bright_value) {
        char buf[16];
        snprintf(buf, sizeof(buf), "%d%%", v);
        lv_label_set_text(g_bright_value, buf);
        lv_obj_set_style_text_color(g_bright_value,
                                    lv_color_hex(v >= 86 ? 0xFFFFFF : LIGHT_INK), 0);
    }
    if (g_bright_icon)
        lv_obj_set_style_image_recolor(g_bright_icon,
                                       lv_color_hex(v >= 14 ? 0xFFFFFF : LIGHT_INK), 0);
}

static void build_tiles(lv_obj_t * panel)
{
    for (int i = 0; i < TILE_COUNT; i++) {
        lv_obj_t * box = ui_obj(panel, 0, 0, TILE_W, TILE_H);
        lv_obj_add_flag(box, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_clear_flag(box, LV_OBJ_FLAG_GESTURE_BUBBLE);
        lv_obj_set_style_bg_color(box, lv_color_hex(0xE6E0F0), 0);
        lv_obj_set_style_bg_opa(box, LV_OPA_COVER, 0);
        lv_obj_set_style_radius(box, 28, 0);
        lv_obj_add_event_cb(box, tile_clicked_cb, LV_EVENT_SHORT_CLICKED, (void *) (intptr_t) i);
        lv_obj_add_event_cb(box, tile_long_press_cb, LV_EVENT_LONG_PRESSED, (void *) (intptr_t) i);

        lv_obj_t * ib = ui_obj(box, 12, 14, 40, 40);
        lv_obj_clear_flag(ib, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_set_style_bg_color(ib, lv_color_hex(0xD7D0E4), 0);
        lv_obj_set_style_bg_opa(ib, LV_OPA_COVER, 0);
        lv_obj_set_style_radius(ib, 20, 0);

        lv_obj_t * ic = shelf_icon_create(ib, tile_icons[i], 9, 9, 22);
        lv_obj_clear_flag(ic, LV_OBJ_FLAG_CLICKABLE);

        lv_obj_t * title = lv_label_create(box);
        lv_label_set_text(title, tile_titles[i]);
        set_font(title, g_font_14);
        lv_obj_set_style_text_color(title, lv_color_hex(LIGHT_INK), 0);
        lv_obj_set_pos(title, 62, 14);
        lv_obj_set_size(title, 114, 20);
        lv_label_set_long_mode(title, LV_LABEL_LONG_MODE_DOTS);
        lv_obj_clear_flag(title, LV_OBJ_FLAG_CLICKABLE);

        lv_obj_t * state = lv_label_create(box);
        lv_label_set_text(state, "已关闭");
        set_font(state, g_font_12);
        lv_obj_set_style_text_color(state, lv_color_hex(LIGHT_MUTED), 0);
        lv_obj_set_pos(state, 62, 36);
        lv_obj_set_size(state, 114, 18);
        lv_label_set_long_mode(state, LV_LABEL_LONG_MODE_DOTS);
        lv_obj_clear_flag(state, LV_OBJ_FLAG_CLICKABLE);

        lv_obj_t * sp = make_spinner(box, 170, 22, 24);

        g_tiles[i].box = box;
        g_tiles[i].icon_bg = ib;
        g_tiles[i].icon = ic;
        g_tiles[i].title = title;
        g_tiles[i].state = state;
        g_tiles[i].spinner = sp;
    }
    layout_tiles();
}

static void build_brightness_bar(lv_obj_t * panel)
{
    lv_obj_t * row = ui_obj(panel, 12, BRIGHT_Y, 424, BRIGHT_H);
    lv_obj_set_style_bg_color(row, lv_color_hex(0xE6E0F0), 0);
    lv_obj_set_style_bg_opa(row, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(row, BRIGHT_H / 2, 0);
    lv_obj_set_style_clip_corner(row, true, 0);

    int initial = shelf_power_brightness_get();
    lv_obj_t * slider = lv_slider_create(row);
    lv_obj_remove_style_all(slider);
    lv_obj_set_pos(slider, 0, 0);
    lv_obj_set_size(slider, 424, BRIGHT_H);
    lv_slider_set_range(slider, 0, 100);
    lv_slider_set_value(slider, initial, LV_ANIM_OFF);
    lv_obj_set_style_bg_opa(slider, LV_OPA_TRANSP, LV_PART_MAIN);
    lv_obj_set_style_bg_color(slider, lv_color_hex(LIGHT_PRIMARY), LV_PART_INDICATOR);
    lv_obj_set_style_bg_opa(slider, LV_OPA_COVER, LV_PART_INDICATOR);
    lv_obj_set_style_radius(slider, BRIGHT_H / 2, LV_PART_INDICATOR);
    lv_obj_set_style_bg_opa(slider, LV_OPA_TRANSP, LV_PART_KNOB);
    lv_obj_set_style_border_width(slider, 0, LV_PART_KNOB);
    lv_obj_clear_flag(slider, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_add_event_cb(slider, bright_changed_cb, LV_EVENT_VALUE_CHANGED, NULL);
    g_bright_slider = slider;

    g_bright_icon = shelf_icon_create(row, "brightness_6", 18, 15, 24);
    lv_obj_clear_flag(g_bright_icon, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_image_recolor(g_bright_icon, lv_color_hex(0xFFFFFF), 0);
    lv_obj_set_style_image_recolor_opa(g_bright_icon, LV_OPA_COVER, 0);

    lv_obj_t * tl = lv_label_create(row);
    lv_label_set_text(tl, "亮度");
    set_font(tl, g_font_14);
    lv_obj_set_style_text_color(tl, lv_color_hex(0xFFFFFF), 0);
    lv_obj_set_pos(tl, 52, 17);
    lv_obj_clear_flag(tl, LV_OBJ_FLAG_CLICKABLE);

    g_bright_value = lv_label_create(row);
    char buf[16];
    snprintf(buf, sizeof(buf), "%d%%", initial);
    lv_label_set_text(g_bright_value, buf);
    set_font(g_bright_value, g_font_14);
    lv_obj_set_style_text_color(g_bright_value, lv_color_hex(LIGHT_INK), 0);
    lv_obj_set_style_text_align(g_bright_value, LV_TEXT_ALIGN_RIGHT, 0);
    lv_obj_set_pos(g_bright_value, 344, 17);
    lv_obj_set_width(g_bright_value, 60);
    lv_obj_clear_flag(g_bright_value, LV_OBJ_FLAG_CLICKABLE);
}

static void build_notifications_placeholder(lv_obj_t * panel)
{
    lv_obj_t * card = ui_obj(panel, 12, NOTIF_Y, 424, NOTIF_H);
    lv_obj_clear_flag(card, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_bg_color(card, lv_color_hex(0xFAF9FC), 0);
    lv_obj_set_style_bg_opa(card, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(card, 26, 0);
    lv_obj_set_style_border_width(card, 1, 0);
    lv_obj_set_style_border_color(card, lv_color_hex(0xE6E0F0), 0);
    lv_obj_set_style_border_opa(card, LV_OPA_COVER, 0);

    lv_obj_t * hdr = lv_label_create(card);
    lv_label_set_text(hdr, "通知");
    set_font(hdr, g_font_18 ? g_font_18 : g_font_14);
    lv_obj_set_style_text_color(hdr, lv_color_hex(LIGHT_INK), 0);
    lv_obj_set_pos(hdr, 20, 16);

    lv_obj_t * ic = shelf_icon_create(card, "notifications", 196, 74, 32);
    lv_obj_set_style_image_recolor(ic, lv_color_hex(0xB3A9C5), 0);
    lv_obj_set_style_image_recolor_opa(ic, LV_OPA_COVER, 0);

    lv_obj_t * empty = lv_label_create(card);
    lv_label_set_text(empty, "暂无通知");
    set_font(empty, g_font_14);
    lv_obj_set_style_text_color(empty, lv_color_hex(LIGHT_MUTED), 0);
    lv_obj_set_style_text_align(empty, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_pos(empty, 0, 118);
    lv_obj_set_width(empty, 424);
}

static void backdrop_cb(lv_event_t * e)
{
    (void) e;
    shelf_drawer_close();
}

static void panel_cb(lv_event_t * e)
{
    lv_event_stop_bubbling(e);
}

static void drawer_gesture_cb(lv_event_t * e)
{
    lv_indev_t * indev = lv_event_get_indev(e);
    if (!indev) return;
    if (lv_indev_get_gesture_dir(indev) == LV_DIR_TOP)
        shelf_drawer_close();
}

static void done_btn_cb(lv_event_t * e)
{
    lv_event_stop_bubbling(e);
    exit_reorder_mode();
}

static void close_btn_cb(lv_event_t * e)
{
    lv_event_stop_bubbling(e);
    shelf_drawer_close();
}

static void close_anim_done(lv_anim_t * a)
{
    (void) a;
    if (!g_open) {
        if (g_root) lv_obj_add_flag(g_root, LV_OBJ_FLAG_HIDDEN);
        drawer_free_blur();
    }
}

static void drawer_build(void)
{
    g_root = ui_obj(lv_layer_top(), 0, 0, SHELF_W, SHELF_H);
    lv_obj_add_flag(g_root, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(g_root, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_add_event_cb(g_root, backdrop_cb, LV_EVENT_SHORT_CLICKED, NULL);
    lv_obj_add_event_cb(g_root, drawer_gesture_cb, LV_EVENT_GESTURE, NULL);

    g_bg_img = lv_image_create(g_root);
    lv_obj_remove_style_all(g_bg_img);
    lv_obj_set_pos(g_bg_img, 0, 0);
    lv_obj_set_size(g_bg_img, SHELF_W, SHELF_H);
    lv_obj_clear_flag(g_bg_img, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);

    g_scrim = ui_obj(g_root, 0, 0, SHELF_W, SHELF_H);
    lv_obj_clear_flag(g_scrim, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_bg_color(g_scrim, lv_color_hex(0x211936), 0);
    lv_obj_set_style_bg_opa(g_scrim, 58, 0);

    g_panel = ui_obj(g_root, PANEL_X, PANEL_Y, PANEL_W, PANEL_H);
    lv_obj_add_flag(g_panel, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(g_panel, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_set_style_bg_color(g_panel, lv_color_hex(0xF3EFF8), 0);
    lv_obj_set_style_bg_opa(g_panel, 240, 0);
    lv_obj_set_style_radius(g_panel, 32, 0);
    lv_obj_set_style_border_width(g_panel, 1, 0);
    lv_obj_set_style_border_color(g_panel, lv_color_hex(0xDDD6EA), 0);
    lv_obj_set_style_border_opa(g_panel, LV_OPA_COVER, 0);
    lv_obj_set_style_shadow_width(g_panel, 28, 0);
    lv_obj_set_style_shadow_color(g_panel, lv_color_hex(0x1D1530), 0);
    lv_obj_set_style_shadow_opa(g_panel, 50, 0);
    lv_obj_set_style_clip_corner(g_panel, true, 0);
    lv_obj_add_event_cb(g_panel, panel_cb, LV_EVENT_SHORT_CLICKED, NULL);
    lv_obj_add_event_cb(g_panel, drawer_gesture_cb, LV_EVENT_GESTURE, NULL);

    lv_obj_t * handle = ui_obj(g_panel, (PANEL_W - 44) / 2, 10, 44, 4);
    lv_obj_clear_flag(handle, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_bg_color(handle, lv_color_hex(0xBDB6CA), 0);
    lv_obj_set_style_bg_opa(handle, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(handle, 2, 0);

    g_header_title = lv_label_create(g_panel);
    lv_label_set_text(g_header_title, "控制中心");
    set_font(g_header_title, g_font_24 ? g_font_24 : g_font_18);
    lv_obj_set_style_text_color(g_header_title, lv_color_hex(LIGHT_INK), 0);
    lv_obj_set_pos(g_header_title, 20, 30);

    g_done_btn = ui_obj(g_panel, 360, 26, 72, 36);
    lv_obj_add_flag(g_done_btn, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_HIDDEN);
    lv_obj_clear_flag(g_done_btn, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_set_style_bg_color(g_done_btn, lv_color_hex(LIGHT_PRIMARY), 0);
    lv_obj_set_style_bg_opa(g_done_btn, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(g_done_btn, 18, 0);
    lv_obj_add_event_cb(g_done_btn, done_btn_cb, LV_EVENT_SHORT_CLICKED, NULL);
    lv_obj_t * dl = lv_label_create(g_done_btn);
    lv_label_set_text(dl, "完成");
    set_font(dl, g_font_14);
    lv_obj_set_style_text_color(dl, lv_color_white(), 0);
    lv_obj_center(dl);

    g_close_btn = ui_obj(g_panel, 396, 26, 36, 36);
    lv_obj_add_flag(g_close_btn, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(g_close_btn, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_set_style_bg_color(g_close_btn, lv_color_hex(0xE6E0F0), 0);
    lv_obj_set_style_bg_opa(g_close_btn, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(g_close_btn, 18, 0);
    lv_obj_add_event_cb(g_close_btn, close_btn_cb, LV_EVENT_SHORT_CLICKED, NULL);
    lv_obj_t * ci = shelf_icon_create(g_close_btn, "close", 8, 8, 20);
    lv_obj_set_style_image_recolor(ci, lv_color_hex(LIGHT_INK), 0);
    lv_obj_set_style_image_recolor_opa(ci, LV_OPA_COVER, 0);

    build_tiles(g_panel);
    build_brightness_bar(g_panel);
    build_notifications_placeholder(g_panel);

    lv_obj_add_flag(g_root, LV_OBJ_FLAG_HIDDEN);
}

void shelf_drawer_init(shelf_drawer_open_app_cb open_app)
{
    g_open_app = open_app;
    g_open = false;
    g_reorder_mode = false;
    g_reorder_sel = -1;
    g_skip_next_click = false;
    g_wifi_pending = false;
    g_bt_pending = false;
    shelf_ui_drawer_order(g_order);
    memset(g_tiles, 0, sizeof(g_tiles));
    memset(&g_blur_dsc, 0, sizeof(g_blur_dsc));
    g_blur_pixels = NULL;
    drawer_build();
}

void shelf_drawer_update(void)
{
    if (!g_open || !g_root) return;
    uint32_t now = lv_tick_get();
    if (now - g_last_refresh < 250) return;
    refresh_states();
}

void shelf_drawer_open(void)
{
    if (!g_root) return;
    if (!g_open) {
        g_open = true;
        g_reorder_mode = false;
        g_reorder_sel = -1;
        g_skip_next_click = false;
        shelf_ui_drawer_order(g_order);
        layout_tiles();
        drawer_build_blur();
        refresh_states();
        lv_obj_remove_flag(g_root, LV_OBJ_FLAG_HIDDEN);
        lv_obj_move_foreground(g_root);
        lv_anim_delete(g_panel, anim_y_cb);
        lv_obj_set_y(g_panel, -PANEL_H - 20);
        lv_anim_t a;
        lv_anim_init(&a);
        lv_anim_set_var(&a, g_panel);
        lv_anim_set_values(&a, -PANEL_H - 20, PANEL_Y);
        lv_anim_set_duration(&a, 240);
        lv_anim_set_path_cb(&a, lv_anim_path_ease_out);
        lv_anim_set_exec_cb(&a, anim_y_cb);
        lv_anim_start(&a);
    }
}

void shelf_drawer_open_notifications(void)
{
    shelf_drawer_open();
}

void shelf_drawer_close(void)
{
    if (!g_open) return;
    g_open = false;
    g_reorder_mode = false;
    g_reorder_sel = -1;
    if (!g_root) return;
    lv_anim_delete(g_panel, anim_y_cb);
    lv_anim_t a;
    lv_anim_init(&a);
    lv_anim_set_var(&a, g_panel);
    lv_anim_set_values(&a, lv_obj_get_y(g_panel), -PANEL_H - 20);
    lv_anim_set_duration(&a, 180);
    lv_anim_set_path_cb(&a, lv_anim_path_ease_in);
    lv_anim_set_exec_cb(&a, anim_y_cb);
    lv_anim_set_completed_cb(&a, close_anim_done);
    lv_anim_start(&a);
}

bool shelf_drawer_is_open(void)
{
    return g_open;
}

#ifdef HOST_PREVIEW
void shelf_drawer_preview_reorder(int tile_id)
{
    g_reorder_mode = true;
    g_reorder_sel = tile_id;
    refresh_states();
}
#endif
