/* Pull-down quick control drawer with a Gaussian-blurred backdrop.
 *
 * The backdrop is a downsampled, multi-pass box-blurred snapshot of the active
 * screen (a separable box blur is used as a fast Gaussian approximation). The
 * drawer panel is translucent so the blurred content remains visible behind
 * the tiles and sliders. Tiles/sliders drive shelf-audiod and shelf-musicd
 * through their normal runtime interfaces. */
#include "shelf_drawer.h"
#include "shelf_blur.h"
#include "shelf_audio.h"
#include "shelf_audioc.h"
#include "shelf_eq.h"
#include "shelf_power.h"
#include "shelf_notify.h"
#include "shelf_notify_ui.h"
#include "shelf_wifi.h"
#include "shelf_bt.h"
#include "shelf_icon.h"
#include "misc/cache/instance/lv_image_cache.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#define PANEL_X 16
#define PANEL_Y 14
#define PANEL_W 448
#define PANEL_H 672
#define TABS_Y 56
#define TABS_H 48

#define TILE_W 92
#define TILE_H 96
#define TILE_X0 20
#define TILE_Y0 106
#define TILE_COL_PITCH 105
#define TILE_ROW_PITCH 106

enum {
    TILE_EQ = 0,
    TILE_FADE,
    TILE_BASS,
    TILE_HAAS,
    TILE_CROSSFEED,
    TILE_ANTI,
    TILE_WIDTH,
    TILE_OUTPUT,
    TILE_COUNT
};

typedef struct {
    lv_obj_t * box;
    lv_obj_t * glyph_box;
    lv_obj_t * icon;
    lv_obj_t * title;
    lv_obj_t * state;
    uint32_t accent;
} drawer_tile_t;

typedef struct {
    int kind;
    lv_obj_t * row;
    lv_obj_t * slider;
    lv_obj_t * value;
} drawer_slider_t;

static shelf_drawer_open_app_cb g_open_app;
static bool g_open;
static lv_obj_t * g_root;
static lv_obj_t * g_bg_img;
static lv_obj_t * g_scrim;
static lv_obj_t * g_panel;
static lv_obj_t * g_hint;
static lv_obj_t * g_music_title;
static lv_obj_t * g_music_sub;
static lv_obj_t * g_play_icon;
static lv_obj_t * g_music_card;
static lv_obj_t * g_wifi_btn;
static lv_obj_t * g_wifi_icon;
static lv_obj_t * g_bt_btn;
static lv_obj_t * g_bt_icon;
static lv_obj_t * g_tab_control;
static lv_obj_t * g_tab_notify;
static lv_obj_t * g_tab_control_label;
static lv_obj_t * g_tab_notify_label;
static lv_obj_t * g_notify_page;
static lv_obj_t * g_notify_list;
static lv_obj_t * g_notify_count;
static int g_tab;
static drawer_tile_t g_tiles[TILE_COUNT];
static drawer_slider_t g_sliders[2];
static lv_image_dsc_t g_blur_dsc;
static uint16_t * g_blur_pixels;
static bool g_syncing;
static uint32_t g_last_refresh;

static void drawer_show_tab(int tab);
static void drawer_build_notify_page(void);

static const char * const tile_titles[TILE_COUNT] = {
    "音效", "淡入淡出", "低音增强", "哈斯环绕",
    "交叉馈送", "抗疲劳", "立体声", "输出",
};
static const char * const tile_icons[TILE_COUNT] = {
    "graphic_eq", "gradient", "waves", "surround_sound",
    "swap_horiz", "self_improvement", "spatial_audio", "speaker",
};
static const uint32_t tile_accents[TILE_COUNT] = {
    0x3B82F6, 0x2BB3A3, 0xF59E0B, 0x8B5CF6,
    0xEC4899, 0x10B981, 0x06B6D4, 0x64748B,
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
                                             8, 3, 38, 0x0B1526, 22);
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
    lv_obj_clear_flag(g_bg_img, LV_OBJ_FLAG_HIDDEN);
}

static void conn_button_state(lv_obj_t * box, lv_obj_t * icon, bool on, bool busy)
{
    if (!box || !icon) return;
    lv_obj_set_style_bg_color(box, on ? lv_color_hex(0x2F7CF6) : lv_color_white(), 0);
    lv_obj_set_style_bg_opa(box, on ? 220 : 12, 0);
    lv_obj_set_style_opa(icon, busy ? 120 : (on ? 255 : 170), 0);
}

static void update_notify_count(void)
{
    if (!g_notify_count) return;
    char buf[32];
    snprintf(buf, sizeof(buf), "%d 条通知", shelf_notify_ui_count());
    lv_label_set_text(g_notify_count, buf);
}

static void refresh_states(void)
{
    g_last_refresh = lv_tick_get();
    shelf_audioc_state_t st;
    memset(&st, 0, sizeof(st));
    shelf_audioc_read_state(&st);

    bool on[TILE_COUNT];
    char state_text[TILE_COUNT][24];
    bool tone_on = st.tone_mode == SHELF_TONE_PEQ ? st.peq_enabled :
                   st.tone_mode == SHELF_TONE_MSEB ? st.mseb_enabled : st.eq_enabled;
    on[TILE_EQ] = tone_on;
    snprintf(state_text[TILE_EQ], sizeof(state_text[TILE_EQ]), tone_on ? "已开启" : "已关闭");
    on[TILE_FADE] = st.fade_enabled;
    if (st.fade_enabled) snprintf(state_text[TILE_FADE], sizeof(state_text[TILE_FADE]), "%d ms", st.fade_ms);
    else snprintf(state_text[TILE_FADE], sizeof(state_text[TILE_FADE]), "关闭");
    on[TILE_BASS] = st.bass_enabled;
    if (st.bass_enabled) snprintf(state_text[TILE_BASS], sizeof(state_text[TILE_BASS]), "%d%%", st.bass_level);
    else snprintf(state_text[TILE_BASS], sizeof(state_text[TILE_BASS]), "关闭");
    on[TILE_HAAS] = st.haas_enabled;
    if (st.haas_enabled) snprintf(state_text[TILE_HAAS], sizeof(state_text[TILE_HAAS]), "%d%%", st.haas_level);
    else snprintf(state_text[TILE_HAAS], sizeof(state_text[TILE_HAAS]), "关闭");
    on[TILE_CROSSFEED] = st.crossfeed_enabled;
    if (st.crossfeed_enabled) snprintf(state_text[TILE_CROSSFEED], sizeof(state_text[TILE_CROSSFEED]), "%d%%", st.crossfeed);
    else snprintf(state_text[TILE_CROSSFEED], sizeof(state_text[TILE_CROSSFEED]), "关闭");
    on[TILE_ANTI] = st.anti_enabled;
    if (st.anti_enabled) snprintf(state_text[TILE_ANTI], sizeof(state_text[TILE_ANTI]), "%d%%", st.anti_level);
    else snprintf(state_text[TILE_ANTI], sizeof(state_text[TILE_ANTI]), "关闭");
    on[TILE_WIDTH] = st.width_enabled;
    if (st.width_enabled) snprintf(state_text[TILE_WIDTH], sizeof(state_text[TILE_WIDTH]), "%d%%", st.width_pct);
    else snprintf(state_text[TILE_WIDTH], sizeof(state_text[TILE_WIDTH]), "关闭");
    on[TILE_OUTPUT] = strcmp(st.output, "usb_dac") == 0;
    snprintf(state_text[TILE_OUTPUT], sizeof(state_text[TILE_OUTPUT]), "%s",
             on[TILE_OUTPUT] ? "USB DAC" : (st.usb_dac ? "内置" : "未接 DAC"));

    for (int i = 0; i < TILE_COUNT; i++) {
        if (!g_tiles[i].box) continue;
        if (i == TILE_OUTPUT && !st.usb_dac && !on[i]) {
            lv_obj_set_style_bg_opa(g_tiles[i].box, 18, 0);
        } else {
            lv_obj_set_style_bg_color(g_tiles[i].box,
                                      on[i] ? lv_color_hex(tile_accents[i]) : lv_color_white(), 0);
            lv_obj_set_style_bg_opa(g_tiles[i].box, on[i] ? 232 : 18, 0);
        }
        lv_obj_set_style_bg_opa(g_tiles[i].glyph_box, on[i] ? 54 : 24, 0);
        if (g_tiles[i].state) lv_label_set_text(g_tiles[i].state, state_text[i]);
    }

    g_syncing = true;
    if (g_sliders[0].slider) {
        if (!lv_obj_has_state(g_sliders[0].slider, LV_STATE_PRESSED))
            lv_slider_set_value(g_sliders[0].slider, st.volume, LV_ANIM_OFF);
        char buf[16];
        snprintf(buf, sizeof(buf), "%d%%", st.volume);
        if (g_sliders[0].value) lv_label_set_text(g_sliders[0].value, buf);
    }
    if (g_sliders[1].slider) {
        int bright = shelf_power_brightness_get();
        if (!lv_obj_has_state(g_sliders[1].slider, LV_STATE_PRESSED))
            lv_slider_set_value(g_sliders[1].slider, bright, LV_ANIM_OFF);
        char buf[16];
        snprintf(buf, sizeof(buf), "%d%%", bright);
        if (g_sliders[1].value) lv_label_set_text(g_sliders[1].value, buf);
    }
    g_syncing = false;

    shelf_audio_state_t mst;
    memset(&mst, 0, sizeof(mst));
    bool have_music = shelf_audio_read_state(&mst);
    const char * title = (have_music && mst.title[0]) ? mst.title : "未播放";
    if (g_music_title) lv_label_set_text(g_music_title, title);
    const char * sub = "未播放 · 点击打开音乐";
    if (have_music) {
        if (mst.state == SHELF_AUDIO_PLAYING) sub = "正在播放 · 点击打开音乐";
        else if (mst.state == SHELF_AUDIO_PAUSED) sub = "已暂停 · 点击打开音乐";
    }
    if (g_music_sub) lv_label_set_text(g_music_sub, sub);
    if (g_play_icon)
        shelf_icon_set(g_play_icon,
                       have_music && mst.state == SHELF_AUDIO_PLAYING ? "pause_fill" : "play_arrow_fill");
    if (g_hint) lv_label_set_text(g_hint, "下拉打开 · 上滑或点击空白收起");

    shelf_wifi_state_t wifi;
    shelf_wifi_get_state(&wifi);
    conn_button_state(g_wifi_btn, g_wifi_icon, wifi.enabled, wifi.busy);
    shelf_bt_state_t bt;
    shelf_bt_get_state(&bt);
    conn_button_state(g_bt_btn, g_bt_icon, bt.enabled, bt.busy);
    if (g_tab == 1) update_notify_count();
}

static void tile_clicked_cb(lv_event_t * e)
{
    lv_event_stop_bubbling(e);
    int id = (int) (intptr_t) lv_event_get_user_data(e);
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
    case TILE_FADE:
        shelf_audioc_command("fade %s", st.fade_enabled ? "off" : "on");
        break;
    case TILE_BASS:
        shelf_audioc_command("bass %s", st.bass_enabled ? "off" : "on");
        break;
    case TILE_HAAS:
        shelf_audioc_command("haas %s", st.haas_enabled ? "off" : "on");
        break;
    case TILE_CROSSFEED:
        shelf_audioc_command("crossfeed %s", st.crossfeed_enabled ? "off" : "on");
        break;
    case TILE_ANTI:
        shelf_audioc_command("anti %s", st.anti_enabled ? "off" : "on");
        break;
    case TILE_WIDTH:
        shelf_audioc_command("width %s", st.width_enabled ? "off" : "on");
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

static void slider_changed_cb(lv_event_t * e)
{
    drawer_slider_t * s = (drawer_slider_t *) lv_event_get_user_data(e);
    if (!s || !s->slider || g_syncing) return;
    int v = (int) lv_slider_get_value(s->slider);
    char buf[16];
    snprintf(buf, sizeof(buf), "%d%%", v);
    if (s->value) lv_label_set_text(s->value, buf);
    if (s->kind == 0)
        shelf_audioc_command("set_volume %d", v);
    else
        shelf_power_brightness_set(v);
}

static lv_obj_t * make_slider_row(lv_obj_t * parent, int y, const char * icon,
                                  const char * title, uint32_t accent, int kind,
                                  int initial, bool do_sync_cb)
{
    lv_obj_t * row = ui_obj(parent, 20, y, 408, 64);
    lv_obj_set_style_bg_color(row, lv_color_white(), 0);
    lv_obj_set_style_bg_opa(row, 16, 0);
    lv_obj_set_style_radius(row, 22, 0);
    lv_obj_set_style_clip_corner(row, true, 0);

    lv_obj_t * slider = lv_slider_create(row);
    lv_obj_remove_style_all(slider);
    lv_obj_set_pos(slider, 0, 0);
    lv_obj_set_size(slider, 408, 64);
    lv_slider_set_range(slider, 0, 100);
    lv_slider_set_value(slider, initial, LV_ANIM_OFF);
    lv_obj_set_style_bg_color(slider, lv_color_white(), LV_PART_MAIN);
    lv_obj_set_style_bg_opa(slider, LV_OPA_TRANSP, LV_PART_MAIN);
    lv_obj_set_style_bg_color(slider, lv_color_hex(accent), LV_PART_INDICATOR);
    lv_obj_set_style_bg_opa(slider, 210, LV_PART_INDICATOR);
    lv_obj_set_style_radius(slider, 22, LV_PART_INDICATOR);
    lv_obj_set_style_bg_opa(slider, LV_OPA_TRANSP, LV_PART_KNOB);
    lv_obj_set_style_border_width(slider, 0, LV_PART_KNOB);
    lv_obj_clear_flag(slider, LV_OBJ_FLAG_GESTURE_BUBBLE);

    drawer_slider_t * s = &g_sliders[kind];
    s->kind = kind;
    s->row = row;
    s->slider = slider;
    if (do_sync_cb)
        lv_obj_add_event_cb(slider, slider_changed_cb, LV_EVENT_VALUE_CHANGED, s);

    lv_obj_t * ib = ui_obj(row, 12, 14, 36, 36);
    lv_obj_clear_flag(ib, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_bg_color(ib, lv_color_white(), 0);
    lv_obj_set_style_bg_opa(ib, 26, 0);
    lv_obj_set_style_radius(ib, 18, 0);
    shelf_icon_create(ib, icon, 6, 6, 24);

    lv_obj_t * tl = lv_label_create(row);
    lv_label_set_text(tl, title);
    set_font(tl, g_font_14);
    lv_obj_set_style_text_color(tl, lv_color_white(), 0);
    lv_obj_set_pos(tl, 56, 18);
    lv_obj_clear_flag(tl, LV_OBJ_FLAG_CLICKABLE);

    lv_obj_t * vl = lv_label_create(row);
    char buf[16];
    snprintf(buf, sizeof(buf), "%d%%", initial);
    lv_label_set_text(vl, buf);
    set_font(vl, g_font_14);
    lv_obj_set_style_text_color(vl, lv_color_white(), 0);
    lv_obj_set_style_text_align(vl, LV_TEXT_ALIGN_RIGHT, 0);
    lv_obj_set_pos(vl, 330, 18);
    lv_obj_set_width(vl, 60);
    lv_obj_clear_flag(vl, LV_OBJ_FLAG_CLICKABLE);
    s->value = vl;
    return row;
}

static void build_tiles(lv_obj_t * panel)
{
    for (int i = 0; i < TILE_COUNT; i++) {
        int col = i % 4;
        int row = i / 4;
        int x = TILE_X0 + col * TILE_COL_PITCH;
        int y = TILE_Y0 + row * TILE_ROW_PITCH;
        lv_obj_t * box = ui_obj(panel, x, y, TILE_W, TILE_H);
        lv_obj_add_flag(box, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_clear_flag(box, LV_OBJ_FLAG_GESTURE_BUBBLE);
        lv_obj_set_style_bg_color(box, lv_color_white(), 0);
        lv_obj_set_style_bg_opa(box, 18, 0);
        lv_obj_set_style_bg_opa(box, 30, LV_PART_MAIN | LV_STATE_PRESSED);
        lv_obj_set_style_radius(box, 22, 0);
        lv_obj_set_style_border_width(box, 1, 0);
        lv_obj_set_style_border_color(box, lv_color_white(), 0);
        lv_obj_set_style_border_opa(box, 22, 0);
        lv_obj_add_event_cb(box, tile_clicked_cb, LV_EVENT_SHORT_CLICKED, (void *) (intptr_t) i);
        g_tiles[i].box = box;
        g_tiles[i].accent = tile_accents[i];

        lv_obj_t * gb = ui_obj(box, 12, 10, 34, 34);
        lv_obj_clear_flag(gb, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_set_style_bg_color(gb, lv_color_white(), 0);
        lv_obj_set_style_bg_opa(gb, 24, 0);
        lv_obj_set_style_radius(gb, 17, 0);
        g_tiles[i].glyph_box = gb;
        g_tiles[i].icon = shelf_icon_create(gb, tile_icons[i], 5, 5, 24);

        lv_obj_t * title = lv_label_create(box);
        lv_label_set_text(title, tile_titles[i]);
        set_font(title, g_font_14);
        lv_obj_set_style_text_color(title, lv_color_white(), 0);
        lv_obj_set_pos(title, 12, 50);
        lv_obj_set_size(title, 74, 18);
        lv_obj_clear_flag(title, LV_OBJ_FLAG_CLICKABLE);
        g_tiles[i].title = title;

        lv_obj_t * state = lv_label_create(box);
        lv_label_set_text(state, "关闭");
        set_font(state, g_font_12);
        lv_obj_set_style_text_color(state, lv_color_white(), 0);
        lv_obj_set_style_text_opa(state, 190, 0);
        lv_obj_set_pos(state, 12, 70);
        lv_obj_set_size(state, 74, 16);
        lv_obj_clear_flag(state, LV_OBJ_FLAG_CLICKABLE);
        g_tiles[i].state = state;
    }
}

static void music_card_cb(lv_event_t * e)
{
    lv_event_stop_bubbling(e);
    shelf_drawer_close();
    int idx = shelf_app_find("music");
    if (idx >= 0 && g_open_app) g_open_app(idx);
}

static void transport_cb(lv_event_t * e)
{
    lv_event_stop_bubbling(e);
    const char * cmd = (const char *) lv_event_get_user_data(e);
    if (cmd) shelf_audio_command("%s", cmd);
}

static lv_obj_t * make_transport_btn(lv_obj_t * parent, int x, int y, int w, int h,
                                     const char * icon, const char * cmd, uint32_t bg, lv_opa_t opa)
{
    lv_obj_t * b = ui_obj(parent, x, y, w, h);
    lv_obj_add_flag(b, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(b, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_set_style_bg_color(b, lv_color_hex(bg), 0);
    lv_obj_set_style_bg_opa(b, opa, 0);
    lv_obj_set_style_opa(b, 180, LV_STATE_PRESSED);
    lv_obj_set_style_radius(b, h / 2, 0);
    if (cmd) lv_obj_add_event_cb(b, transport_cb, LV_EVENT_SHORT_CLICKED, (void *) cmd);
    lv_obj_t * l = shelf_icon_create(b, icon, 0, 0, 24);
    lv_obj_center(l);
    return l;
}

static void build_music_card(lv_obj_t * panel)
{
    lv_obj_t * card = ui_obj(panel, 20, 480, 408, 158);
    lv_obj_add_flag(card, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(card, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_set_style_bg_color(card, lv_color_white(), 0);
    lv_obj_set_style_bg_opa(card, 14, 0);
    lv_obj_set_style_bg_opa(card, 24, LV_PART_MAIN | LV_STATE_PRESSED);
    lv_obj_set_style_radius(card, 24, 0);
    lv_obj_set_style_border_width(card, 1, 0);
    lv_obj_set_style_border_color(card, lv_color_white(), 0);
    lv_obj_set_style_border_opa(card, 24, 0);
    lv_obj_add_event_cb(card, music_card_cb, LV_EVENT_SHORT_CLICKED, NULL);
    g_music_card = card;

    lv_obj_t * cover = ui_obj(card, 16, 16, 76, 76);
    lv_obj_clear_flag(cover, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_bg_color(cover, lv_color_hex(0x27446E), 0);
    lv_obj_set_style_bg_grad_color(cover, lv_color_hex(0x2F7CF6), 0);
    lv_obj_set_style_bg_grad_dir(cover, LV_GRAD_DIR_VER, 0);
    lv_obj_set_style_bg_opa(cover, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(cover, 18, 0);
    shelf_icon_create(cover, "music_note", 22, 22, 32);

    g_music_title = lv_label_create(card);
    lv_label_set_text(g_music_title, "未播放");
    set_font(g_music_title, g_font_18);
    lv_obj_set_style_text_color(g_music_title, lv_color_white(), 0);
    lv_label_set_long_mode(g_music_title, LV_LABEL_LONG_MODE_DOTS);
    lv_obj_set_pos(g_music_title, 108, 18);
    lv_obj_set_size(g_music_title, 280, 26);
    lv_obj_clear_flag(g_music_title, LV_OBJ_FLAG_CLICKABLE);

    g_music_sub = lv_label_create(card);
    lv_label_set_text(g_music_sub, "未播放 · 点击打开音乐");
    set_font(g_music_sub, g_font_12);
    lv_obj_set_style_text_color(g_music_sub, lv_color_white(), 0);
    lv_obj_set_style_text_opa(g_music_sub, 160, 0);
    lv_obj_set_pos(g_music_sub, 108, 48);
    lv_obj_set_size(g_music_sub, 280, 18);
    lv_obj_clear_flag(g_music_sub, LV_OBJ_FLAG_CLICKABLE);

    make_transport_btn(card, 104, 88, 62, 38, "skip_previous_fill", "prev", 0xFFFFFF, 24);
    g_play_icon = make_transport_btn(card, 174, 86, 68, 42, "play_arrow_fill", "toggle", 0x2F7CF6, 225);
    make_transport_btn(card, 250, 88, 62, 38, "skip_next_fill", "next", 0xFFFFFF, 24);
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

static void close_anim_done(lv_anim_t * a)
{
    (void) a;
    if (!g_open) {
        if (g_root) lv_obj_add_flag(g_root, LV_OBJ_FLAG_HIDDEN);
        drawer_free_blur();
    }
}

static void tab_control_cb(lv_event_t * e)
{
    lv_event_stop_bubbling(e);
    drawer_show_tab(0);
}

static void tab_notify_cb(lv_event_t * e)
{
    lv_event_stop_bubbling(e);
    drawer_show_tab(1);
}

static void drawer_close_btn_cb(lv_event_t * e)
{
    lv_event_stop_bubbling(e);
    shelf_drawer_close();
}

static void notify_close_cb(void)
{
    shelf_drawer_close();
}

static void notify_clear_cb(lv_event_t * e)
{
    lv_event_stop_bubbling(e);
    shelf_notify_clear_all();
    shelf_notify_ui_update();
    update_notify_count();
}

static void tab_button_style(lv_obj_t * button, bool active)
{
    if (!button) return;
    lv_obj_set_style_bg_color(button, active ? lv_color_hex(0x2F7CF6)
                                             : lv_color_white(), 0);
    lv_obj_set_style_bg_opa(button, active ? 230 : 0, 0);
}

static void drawer_show_tab(int tab)
{
    if (tab < 0 || tab > 1) tab = 0;
    bool notify = tab != 0;
    g_tab = tab;
    shelf_log("drawer: tab %s", notify ? "notify" : "control");

    for (int i = 0; i < TILE_COUNT; i++) {
        if (!g_tiles[i].box) continue;
        if (notify) lv_obj_add_flag(g_tiles[i].box, LV_OBJ_FLAG_HIDDEN);
        else lv_obj_remove_flag(g_tiles[i].box, LV_OBJ_FLAG_HIDDEN);
    }
    for (int i = 0; i < 2; i++) {
        if (!g_sliders[i].row) continue;
        if (notify) lv_obj_add_flag(g_sliders[i].row, LV_OBJ_FLAG_HIDDEN);
        else lv_obj_remove_flag(g_sliders[i].row, LV_OBJ_FLAG_HIDDEN);
    }
    if (g_music_card) {
        if (notify) lv_obj_add_flag(g_music_card, LV_OBJ_FLAG_HIDDEN);
        else lv_obj_remove_flag(g_music_card, LV_OBJ_FLAG_HIDDEN);
    }
    if (g_notify_page) {
        if (notify) {
            lv_obj_remove_flag(g_notify_page, LV_OBJ_FLAG_HIDDEN);
            lv_obj_move_foreground(g_notify_page);
        } else {
            lv_obj_add_flag(g_notify_page, LV_OBJ_FLAG_HIDDEN);
        }
    }
    tab_button_style(g_tab_control, !notify);
    tab_button_style(g_tab_notify, notify);
    if (g_tab_control_label)
        lv_obj_set_style_text_opa(g_tab_control_label, notify ? 160 : 255, 0);
    if (g_tab_notify_label)
        lv_obj_set_style_text_opa(g_tab_notify_label, notify ? 255 : 160, 0);

    if (notify) {
        if (g_notify_list)
            shelf_notify_ui_embed(g_notify_list, notify_close_cb);
        update_notify_count();
    } else {
        shelf_notify_ui_embed_close();
    }
}

static void drawer_build_notify_page(void)
{
    g_notify_page = ui_obj(g_panel, 0, TILE_Y0, PANEL_W, 534);

    g_notify_count = lv_label_create(g_notify_page);
    lv_label_set_text(g_notify_count, "0 条通知");
    set_font(g_notify_count, g_font_14);
    lv_obj_set_style_text_color(g_notify_count, lv_color_hex(0x9AA6B8), 0);
    lv_obj_set_pos(g_notify_count, 24, 18);

    lv_obj_t * clear = ui_obj(g_notify_page, 324, 0, 104, 48);
    lv_obj_add_flag(clear, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(clear, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_set_style_bg_color(clear, lv_color_white(), 0);
    lv_obj_set_style_bg_opa(clear, 10, 0);
    lv_obj_set_style_bg_opa(clear, 24, LV_PART_MAIN | LV_STATE_PRESSED);
    lv_obj_set_style_radius(clear, 24, 0);
    lv_obj_add_event_cb(clear, notify_clear_cb, LV_EVENT_SHORT_CLICKED, NULL);
    shelf_icon_create(clear, "delete_sweep", 12, 12, 24);
    lv_obj_t * cl = lv_label_create(clear);
    lv_label_set_text(cl, "全部清除");
    set_font(cl, g_font_14);
    lv_obj_set_style_text_color(cl, lv_color_white(), 0);
    lv_obj_set_pos(cl, 40, 13);
    lv_obj_clear_flag(cl, LV_OBJ_FLAG_CLICKABLE);

    g_notify_list = ui_obj(g_notify_page, 4, 60, 440, 474);
    lv_obj_set_style_bg_opa(g_notify_list, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(g_notify_list, 0, 0);
    lv_obj_add_flag(g_notify_list, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_clear_flag(g_notify_list, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_set_scroll_dir(g_notify_list, LV_DIR_VER);
    lv_obj_set_scrollbar_mode(g_notify_list, LV_SCROLLBAR_MODE_OFF);

    lv_obj_add_flag(g_notify_page, LV_OBJ_FLAG_HIDDEN);
    update_notify_count();
}

static void wifi_quick_cb(lv_event_t * e)
{
    lv_event_stop_bubbling(e);
    shelf_wifi_state_t st;
    shelf_wifi_get_state(&st);
    if (!st.busy) shelf_wifi_set_enabled(!st.enabled);
    refresh_states();
}

static void bt_quick_cb(lv_event_t * e)
{
    lv_event_stop_bubbling(e);
    shelf_bt_state_t st;
    shelf_bt_get_state(&st);
    if (!st.busy) shelf_bt_set_enabled(!st.enabled);
    refresh_states();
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
    lv_obj_set_style_bg_color(g_scrim, lv_color_hex(0x040912), 0);
    lv_obj_set_style_bg_opa(g_scrim, 70, 0);

    g_panel = ui_obj(g_root, PANEL_X, PANEL_Y, PANEL_W, PANEL_H);
    lv_obj_add_flag(g_panel, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(g_panel, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_set_style_bg_color(g_panel, lv_color_hex(0x0B1320), 0);
    lv_obj_set_style_bg_opa(g_panel, 205, 0);
    lv_obj_set_style_radius(g_panel, 34, 0);
    lv_obj_set_style_border_width(g_panel, 1, 0);
    lv_obj_set_style_border_color(g_panel, lv_color_white(), 0);
    lv_obj_set_style_border_opa(g_panel, 34, 0);
    lv_obj_set_style_clip_corner(g_panel, true, 0);
    lv_obj_add_event_cb(g_panel, panel_cb, LV_EVENT_SHORT_CLICKED, NULL);
    lv_obj_add_event_cb(g_panel, drawer_gesture_cb, LV_EVENT_GESTURE, NULL);

    lv_obj_t * handle = ui_obj(g_panel, 195, 10, 58, 5);
    lv_obj_clear_flag(handle, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_bg_color(handle, lv_color_white(), 0);
    lv_obj_set_style_bg_opa(handle, 100, 0);
    lv_obj_set_style_radius(handle, 3, 0);

    lv_obj_t * title = lv_label_create(g_panel);
    lv_label_set_text(title, "控制中心");
    set_font(title, g_font_30);
    lv_obj_set_style_text_color(title, lv_color_white(), 0);
    lv_obj_set_style_text_letter_space(title, 1, 0);
    lv_obj_set_pos(title, 24, 14);

    lv_obj_t * tab_box = ui_obj(g_panel, 24, TABS_Y, 160, TABS_H);
    lv_obj_set_style_bg_color(tab_box, lv_color_white(), 0);
    lv_obj_set_style_bg_opa(tab_box, 10, 0);
    lv_obj_set_style_radius(tab_box, TABS_H / 2, 0);

    g_tab_control = ui_obj(tab_box, 0, 0, 80, TABS_H);
    lv_obj_add_flag(g_tab_control, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(g_tab_control, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_set_style_radius(g_tab_control, TABS_H / 2, 0);
    lv_obj_set_style_opa(g_tab_control, 170, LV_STATE_PRESSED);
    lv_obj_add_event_cb(g_tab_control, tab_control_cb, LV_EVENT_SHORT_CLICKED, NULL);
    g_tab_control_label = lv_label_create(g_tab_control);
    lv_label_set_text(g_tab_control_label, "控制");
    set_font(g_tab_control_label, g_font_14);
    lv_obj_set_style_text_color(g_tab_control_label, lv_color_white(), 0);
    lv_obj_center(g_tab_control_label);

    g_tab_notify = ui_obj(tab_box, 80, 0, 80, TABS_H);
    lv_obj_add_flag(g_tab_notify, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(g_tab_notify, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_set_style_radius(g_tab_notify, TABS_H / 2, 0);
    lv_obj_set_style_opa(g_tab_notify, 170, LV_STATE_PRESSED);
    lv_obj_add_event_cb(g_tab_notify, tab_notify_cb, LV_EVENT_SHORT_CLICKED, NULL);
    g_tab_notify_label = lv_label_create(g_tab_notify);
    lv_label_set_text(g_tab_notify_label, "通知");
    set_font(g_tab_notify_label, g_font_14);
    lv_obj_set_style_text_color(g_tab_notify_label, lv_color_white(), 0);
    lv_obj_center(g_tab_notify_label);

    lv_obj_t * close = ui_obj(g_panel, 384, 12, 48, 48);
    lv_obj_add_flag(close, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(close, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_set_style_bg_color(close, lv_color_white(), 0);
    lv_obj_set_style_bg_opa(close, 10, 0);
    lv_obj_set_style_bg_opa(close, 24, LV_PART_MAIN | LV_STATE_PRESSED);
    lv_obj_set_style_radius(close, 24, 0);
    lv_obj_add_event_cb(close, drawer_close_btn_cb, LV_EVENT_SHORT_CLICKED, NULL);
    shelf_icon_create(close, "close", 12, 12, 24);

    g_wifi_btn = ui_obj(g_panel, 280, 12, 48, 48);
    lv_obj_add_flag(g_wifi_btn, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(g_wifi_btn, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_set_style_bg_color(g_wifi_btn, lv_color_white(), 0);
    lv_obj_set_style_bg_opa(g_wifi_btn, 12, 0);
    lv_obj_set_style_bg_opa(g_wifi_btn, 24, LV_PART_MAIN | LV_STATE_PRESSED);
    lv_obj_set_style_radius(g_wifi_btn, 24, 0);
    lv_obj_add_event_cb(g_wifi_btn, wifi_quick_cb, LV_EVENT_SHORT_CLICKED, NULL);
    g_wifi_icon = shelf_icon_create(g_wifi_btn, "wifi", 12, 12, 24);

    g_bt_btn = ui_obj(g_panel, 332, 12, 48, 48);
    lv_obj_add_flag(g_bt_btn, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(g_bt_btn, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_set_style_bg_color(g_bt_btn, lv_color_white(), 0);
    lv_obj_set_style_bg_opa(g_bt_btn, 12, 0);
    lv_obj_set_style_bg_opa(g_bt_btn, 24, LV_PART_MAIN | LV_STATE_PRESSED);
    lv_obj_set_style_radius(g_bt_btn, 24, 0);
    lv_obj_add_event_cb(g_bt_btn, bt_quick_cb, LV_EVENT_SHORT_CLICKED, NULL);
    g_bt_icon = shelf_icon_create(g_bt_btn, "bluetooth", 12, 12, 24);

    g_hint = lv_label_create(g_panel);
    lv_label_set_text(g_hint, "下拉打开 · 上滑或点击空白收起");
    set_font(g_hint, g_font_12);
    lv_obj_set_style_text_color(g_hint, lv_color_white(), 0);
    lv_obj_set_style_text_opa(g_hint, 110, 0);
    lv_obj_set_pos(g_hint, 24, 646);
    lv_obj_set_width(g_hint, 400);
    lv_obj_set_style_text_align(g_hint, LV_TEXT_ALIGN_CENTER, 0);

    build_tiles(g_panel);
    make_slider_row(g_panel, 326, "volume_up", "系统音量", 0x3B82F6, 0, 60, true);
    make_slider_row(g_panel, 398, "brightness_6", "屏幕亮度", 0xF59E0B, 1,
                    shelf_power_brightness_get(), true);
    build_music_card(g_panel);
    drawer_build_notify_page();
    drawer_show_tab(0);

    lv_obj_add_flag(g_root, LV_OBJ_FLAG_HIDDEN);
}

void shelf_drawer_init(shelf_drawer_open_app_cb open_app)
{
    g_open_app = open_app;
    g_open = false;
    g_root = NULL;
    g_bg_img = NULL;
    g_scrim = NULL;
    g_panel = NULL;
    g_hint = NULL;
    g_music_title = NULL;
    g_music_sub = NULL;
    g_play_icon = NULL;
    g_music_card = NULL;
    g_wifi_btn = NULL;
    g_wifi_icon = NULL;
    g_bt_btn = NULL;
    g_bt_icon = NULL;
    g_tab_control = NULL;
    g_tab_notify = NULL;
    g_tab_control_label = NULL;
    g_tab_notify_label = NULL;
    g_notify_page = NULL;
    g_notify_list = NULL;
    g_notify_count = NULL;
    g_tab = 0;
    memset(g_sliders, 0, sizeof(g_sliders));
    memset(g_tiles, 0, sizeof(g_tiles));
    memset(&g_blur_dsc, 0, sizeof(g_blur_dsc));
    g_blur_pixels = NULL;
    drawer_build();
}

void shelf_drawer_update(void)
{
    if (!g_open || !g_root) return;
    uint32_t now = lv_tick_get();
    if (now - g_last_refresh < 300) return;
    refresh_states();
}

static void drawer_open_ex(int tab)
{
    if (!g_root) return;
    if (!g_open) {
        g_open = true;
        drawer_build_blur();
        refresh_states();
        lv_obj_remove_flag(g_root, LV_OBJ_FLAG_HIDDEN);
        lv_obj_move_foreground(g_root);
        lv_obj_set_style_opa(g_root, LV_OPA_COVER, 0);
        lv_anim_delete(g_panel, anim_y_cb);
        lv_obj_set_y(g_panel, -PANEL_H - 20);
        lv_anim_t a;
        lv_anim_init(&a);
        lv_anim_set_var(&a, g_panel);
        lv_anim_set_values(&a, -PANEL_H - 20, PANEL_Y);
        lv_anim_set_duration(&a, 220);
        lv_anim_set_path_cb(&a, lv_anim_path_ease_out);
        lv_anim_set_exec_cb(&a, anim_y_cb);
        lv_anim_start(&a);
    }
    drawer_show_tab(tab);
}

void shelf_drawer_open(void)
{
    drawer_open_ex(0);
}

void shelf_drawer_open_notifications(void)
{
    drawer_open_ex(1);
}

void shelf_drawer_close(void)
{
    if (!g_open) return;
    g_open = false;
    if (g_tab == 1) shelf_notify_ui_embed_close();
    if (!g_root) return;
    lv_anim_delete(g_panel, anim_y_cb);
    lv_anim_t a;
    lv_anim_init(&a);
    lv_anim_set_var(&a, g_panel);
    lv_anim_set_values(&a, lv_obj_get_y(g_panel), -PANEL_H - 20);
    lv_anim_set_duration(&a, 180);
    lv_anim_set_path_cb(&a, lv_anim_path_ease_out);
    lv_anim_set_exec_cb(&a, anim_y_cb);
    lv_anim_set_completed_cb(&a, close_anim_done);
    lv_anim_start(&a);
}

bool shelf_drawer_is_open(void)
{
    return g_open;
}
