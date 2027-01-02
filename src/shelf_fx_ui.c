#include "shelf_light.h"
#include "shelf_fx_ui.h"
#include "shelf_audioc.h"
#include "shelf_eq.h"

#include <math.h>
#include <stdio.h>
#include <string.h>


static shelf_eq_config_t g_cfg;
static bool g_syncing;

enum {
    FX_FADE = 0,
    FX_CF,
    FX_WIDTH,
    FX_HAAS,
    FX_BASS,
    FX_ANTI,
    FX_COUNT,
};

static lv_obj_t * g_fx_state[FX_COUNT];
static lv_obj_t * g_fx_knob[FX_COUNT];
static lv_obj_t * g_fx_detail[FX_COUNT];
static lv_obj_t * g_fx_detail_body[FX_COUNT];
static lv_obj_t * g_fx_note[FX_COUNT];
static int g_fx_detail_target[FX_COUNT];
static int g_fx_anim_h0;
static int g_fx_anim_h1;
static int g_fx_anim_y0;
static int g_fx_anim_y1;
static lv_obj_t * g_fx_anim_note;
static lv_obj_t * g_fx_slider[FX_COUNT];
static lv_obj_t * g_fx_value[FX_COUNT];
static lv_obj_t * g_fx_mode_pills[3];
static lv_obj_t * g_fx_angle_pills[5];
static lv_obj_t * g_peq_switch;
static lv_obj_t * g_peq_knob;
static lv_obj_t * g_peq_lower;
static lv_obj_t * g_peq_parent;
static lv_obj_t * g_peq_preamp_slider;
static lv_obj_t * g_peq_preamp_value;
static lv_obj_t * g_peq_band_btns[SHELF_PEQ_BANDS];
static lv_obj_t * g_peq_band_title;
static lv_obj_t * g_peq_type_label;
static lv_obj_t * g_peq_freq_slider;
static lv_obj_t * g_peq_freq_value;
static lv_obj_t * g_peq_gain_slider;
static lv_obj_t * g_peq_gain_value;
static lv_obj_t * g_peq_q_slider;
static lv_obj_t * g_peq_q_value;
static int g_peq_sel;
static lv_obj_t * g_mseb_switch;
static lv_obj_t * g_mseb_knob;
static lv_obj_t * g_mseb_lower;
static lv_obj_t * g_mseb_parent;
static lv_obj_t * g_mseb_sliders[SHELF_MSEB_CONTROLS];
static lv_obj_t * g_mseb_values[SHELF_MSEB_CONTROLS];

static lv_obj_t * g_fade_parent;
static lv_obj_t * g_fade_lower;
static lv_obj_t * g_fade_sw_track[4];
static lv_obj_t * g_fade_sw_knob[4];
static lv_obj_t * g_fade_sliders[3];
static lv_obj_t * g_fade_vals[3];

static const char * const mseb_names[SHELF_MSEB_CONTROLS] = {
    "温度", "低音下潜", "低音质感", "厚度", "人声位置",
    "女声泛音", "低频齿音", "高频齿音", "瞬态冲击", "空气感",
};
static const int cf_angles[5] = {0, 30, 45, 60, 90};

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

static void load_cfg(void)
{
    shelf_eq_defaults(&g_cfg);
    shelf_eq_load(SHELF_AUDIOD_EQ, &g_cfg);
}

static lv_obj_t * new_card(lv_obj_t * parent, int y, int h)
{
    lv_obj_t * card = ui_obj(parent, 22, y, 436, h);
    lv_obj_set_style_bg_color(card, lv_color_hex(LIGHT_CARD), 0);
    lv_obj_set_style_bg_opa(card, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(card, 24, 0);
    return card;
}

static lv_obj_t * add_label(lv_obj_t * parent, int x, int y, int w, int h,
                            const char * text, lv_font_t * font, uint32_t color)
{
    lv_obj_t * l = lv_label_create(parent);
    lv_label_set_text(l, TR(text));
    set_font(l, font);
    lv_obj_set_style_text_color(l, lv_color_hex(color), 0);
    lv_obj_set_pos(l, x, y);
    lv_obj_set_size(l, w, h);
    lv_obj_clear_flag(l, LV_OBJ_FLAG_CLICKABLE);
    return l;
}

static void style_slider(lv_obj_t * s, int min, int max, int value, uint32_t accent)
{
    lv_slider_set_range(s, min, max);
    lv_slider_set_value(s, value, LV_ANIM_OFF);
    lv_obj_set_style_bg_color(s, lv_color_hex(LIGHT_PRIMARY), LV_PART_MAIN);
    lv_obj_set_style_bg_opa(s, 24, LV_PART_MAIN);
    lv_obj_set_style_radius(s, 14, LV_PART_MAIN);
    lv_obj_set_style_bg_color(s, lv_color_hex(accent), LV_PART_INDICATOR);
    lv_obj_set_style_bg_opa(s, LV_OPA_COVER, LV_PART_INDICATOR);
    lv_obj_set_style_radius(s, 14, LV_PART_INDICATOR);
    lv_obj_set_style_bg_color(s, lv_color_white(), LV_PART_KNOB);
    lv_obj_set_style_bg_opa(s, LV_OPA_COVER, LV_PART_KNOB);
    lv_obj_set_style_radius(s, 14, LV_PART_KNOB);
    lv_obj_set_style_border_width(s, 1, LV_PART_KNOB);
    lv_obj_set_style_border_color(s, lv_color_hex(0xB5ACC8), LV_PART_KNOB);
    lv_obj_set_style_border_opa(s, 175, LV_PART_KNOB);
    lv_obj_clear_flag(s, LV_OBJ_FLAG_GESTURE_BUBBLE);
}

/* ------------------------------------------------------- master FX page */

static const char * const tone_mode_cmds[3] = {"graphic", "peq", "mseb"};
static const char * const tone_mode_names[3] = {"图形 EQ", "参数 PEQ", "MSEB"};

static void update_mode_pills(void)
{
    for (int i = 0; i < 3; i++) {
        if (!g_fx_mode_pills[i]) continue;
        bool sel = g_cfg.tone_mode == i;
        lv_obj_set_style_bg_color(g_fx_mode_pills[i],
                                  lv_color_hex(sel ? LIGHT_SELECTED : LIGHT_SURFACE), 0);
        lv_obj_set_style_bg_opa(g_fx_mode_pills[i], LV_OPA_COVER, 0);
        lv_obj_t * lbl = lv_obj_get_child(g_fx_mode_pills[i], 0);
        if (lbl) lv_obj_set_style_text_color(lbl, lv_color_hex(sel ? LIGHT_PRIMARY : LIGHT_INK), 0);
    }
}

static void mode_cb(lv_event_t * e)
{
    int idx = (int) (intptr_t) lv_event_get_user_data(e);
    if (idx < 0 || idx > 2) return;
    g_cfg.tone_mode = idx;
    shelf_audioc_command("tone mode %s", tone_mode_cmds[idx]);
    update_mode_pills();
}

static void update_fx_state(int id);
static void update_fx_value(int id);

static int fx_enabled(int id)
{
    switch (id) {
    case FX_FADE: return g_cfg.fade_enabled;
    case FX_CF: return g_cfg.crossfeed_enabled;
    case FX_WIDTH: return g_cfg.width_enabled;
    case FX_HAAS: return g_cfg.haas_enabled;
    case FX_BASS: return g_cfg.bass_enabled;
    case FX_ANTI: return g_cfg.anti_enabled;
    default: return 0;
    }
}

static void fx_send_enable(int id, int on)
{
    switch (id) {
    case FX_FADE: shelf_audioc_command("fade %s", on ? "on" : "off"); break;
    case FX_CF: shelf_audioc_command("crossfeed %s", on ? "on" : "off"); break;
    case FX_WIDTH: shelf_audioc_command("width %s", on ? "on" : "off"); break;
    case FX_HAAS: shelf_audioc_command("haas %s", on ? "on" : "off"); break;
    case FX_BASS: shelf_audioc_command("bass %s", on ? "on" : "off"); break;
    case FX_ANTI: shelf_audioc_command("anti %s", on ? "on" : "off"); break;
    default: break;
    }
}

static void update_fx_state(int id)
{
    if (id < 0 || id >= FX_COUNT || !g_fx_state[id]) return;
    bool on = fx_enabled(id);
    lv_obj_set_style_bg_color(g_fx_state[id],
                              lv_color_hex(on ? LIGHT_PRIMARY : LIGHT_SWITCH_OFF), 0);
    lv_obj_set_style_bg_opa(g_fx_state[id], LV_OPA_COVER, 0);
    if (g_fx_knob[id]) lv_obj_set_x(g_fx_knob[id], on ? 23 : 3);
}

static void update_fx_value(int id)
{
    if (id < 0 || id >= FX_COUNT || !g_fx_value[id]) return;
    char buf[24];
    switch (id) {
    case FX_FADE:
        snprintf(buf, sizeof(buf), "%.1f s", (double) g_cfg.fade_in_ms / 1000.0);
        break;
    case FX_CF:
        snprintf(buf, sizeof(buf), "%d%%", (int) lroundf(g_cfg.crossfeed * 100.0f));
        break;
    case FX_WIDTH:
        snprintf(buf, sizeof(buf), "%d%%", (int) lroundf(g_cfg.width * 100.0f));
        break;
    case FX_HAAS:
        snprintf(buf, sizeof(buf), "%d%%", g_cfg.haas_level);
        break;
    case FX_BASS:
        snprintf(buf, sizeof(buf), "%d%%", g_cfg.bass_level);
        break;
    case FX_ANTI:
        snprintf(buf, sizeof(buf), "%d%%", g_cfg.anti_level);
        break;
    default:
        buf[0] = '\0';
    }
    lv_label_set_text(g_fx_value[id], buf);
}

static void fx_detail_anim_exec(void * var, int32_t value)
{
    lv_obj_t * card = (lv_obj_t *) var;
    if (!card) return;
    int h = g_fx_anim_h0 + (g_fx_anim_h1 - g_fx_anim_h0) * value / 1000;
    lv_obj_set_height(card, h);
    if (g_fx_anim_note)
        lv_obj_set_y(g_fx_anim_note,
                     g_fx_anim_y0 + (g_fx_anim_y1 - g_fx_anim_y0) * value / 1000);
    lv_obj_t * parent = lv_obj_get_parent(card);
    if (parent) lv_obj_update_layout(parent);
}

static void fx_detail_animate(int id, bool show)
{
    if (id < 0 || id >= FX_COUNT || !g_fx_detail[id]) return;
    lv_obj_t * card = g_fx_detail[id];
    lv_anim_delete(card, fx_detail_anim_exec);
    if (g_fx_detail_body[id]) {
        if (show) lv_obj_remove_flag(g_fx_detail_body[id], LV_OBJ_FLAG_HIDDEN);
        else lv_obj_add_flag(g_fx_detail_body[id], LV_OBJ_FLAG_HIDDEN);
    }
    int current = (int) lv_obj_get_height(card);
    int detail = show ? g_fx_detail_target[id] : 0;
    int target = 77 + detail;
    lv_obj_t * note = g_fx_note[id];
    int note_y = note ? (int) lv_obj_get_y(note) : 0;
    int note_target = target + 16;
    if (current == target && (!note || note_y == note_target)) return;
    g_fx_anim_h0 = current;
    g_fx_anim_h1 = target;
    g_fx_anim_y0 = note_y;
    g_fx_anim_y1 = note_target;
    g_fx_anim_note = note;
    lv_anim_t a;
    lv_anim_init(&a);
    lv_anim_set_var(&a, card);
    lv_anim_set_values(&a, 0, 1000);
    lv_anim_set_time(&a, 220);
    lv_anim_set_path_cb(&a, lv_anim_path_ease_out);
    lv_anim_set_exec_cb(&a, fx_detail_anim_exec);
    lv_anim_start(&a);
}

static void fade_refresh_ui(void)
{
    bool flags[4] = {
        g_cfg.fade_on_auto,
        g_cfg.fade_on_manual,
        g_cfg.fade_on_pause,
        g_cfg.fade_skip_album,
    };
    for (int i = 0; i < 4; i++) {
        if (g_fade_sw_track[i]) {
            lv_obj_set_style_bg_color(g_fade_sw_track[i],
                lv_color_hex(flags[i] ? LIGHT_PRIMARY : LIGHT_SWITCH_OFF), 0);
            lv_obj_set_style_bg_opa(g_fade_sw_track[i], LV_OPA_COVER, 0);
        }
        if (g_fade_sw_knob[i]) lv_obj_set_x(g_fade_sw_knob[i], flags[i] ? 23 : 3);
    }
    int vals[3] = { g_cfg.fade_in_ms, g_cfg.fade_out_ms, g_cfg.fade_overlap_ms };
    for (int i = 0; i < 3; i++) {
        if (g_fade_vals[i]) {
            char buf[24];
            snprintf(buf, sizeof(buf), "%.1f s", (double) vals[i] / 1000.0);
            lv_label_set_text(g_fade_vals[i], buf);
        }
        if (g_fade_sliders[i]) {
            g_syncing = true;
            lv_slider_set_value(g_fade_sliders[i], vals[i] / 500, LV_ANIM_OFF);
            g_syncing = false;
        }
    }
    if (g_fade_lower) {
        if (g_cfg.fade_enabled) lv_obj_remove_flag(g_fade_lower, LV_OBJ_FLAG_HIDDEN);
        else lv_obj_add_flag(g_fade_lower, LV_OBJ_FLAG_HIDDEN);
    }
    if (g_fade_parent) {
        lv_obj_set_height(g_fade_parent, g_cfg.fade_enabled ? 780 : 180);
        lv_obj_t * sc = lv_obj_get_parent(g_fade_parent);
        if (sc) lv_obj_update_layout(sc);
    }
}

static void fade_flag_cb(lv_event_t * e)
{
    lv_event_stop_bubbling(e);
    int idx = (int) (intptr_t) lv_event_get_user_data(e);
    if (idx == 0) {
        g_cfg.fade_on_auto = !g_cfg.fade_on_auto;
        shelf_audioc_command("fade auto %s", g_cfg.fade_on_auto ? "on" : "off");
    } else if (idx == 1) {
        g_cfg.fade_on_manual = !g_cfg.fade_on_manual;
        shelf_audioc_command("fade manual %s", g_cfg.fade_on_manual ? "on" : "off");
    } else if (idx == 2) {
        g_cfg.fade_on_pause = !g_cfg.fade_on_pause;
        shelf_audioc_command("fade pause %s", g_cfg.fade_on_pause ? "on" : "off");
    } else if (idx == 3) {
        g_cfg.fade_skip_album = !g_cfg.fade_skip_album;
        shelf_audioc_command("fade skip_album %s", g_cfg.fade_skip_album ? "on" : "off");
    }
    fade_refresh_ui();
}

static void fade_dur_slider_cb(lv_event_t * e)
{
    if (g_syncing) return;
    int idx = (int) (intptr_t) lv_event_get_user_data(e);
    if (idx < 0 || idx >= 3 || !g_fade_sliders[idx]) return;
    int steps = (int) lv_slider_get_value(g_fade_sliders[idx]);
    int ms = steps * 500;
    if (ms < 0) ms = 0;
    if (ms > 10000) ms = 10000;
    if (idx == 0) {
        g_cfg.fade_in_ms = ms;
        g_cfg.fade_ms = ms;
        shelf_audioc_command("fade in %d", ms);
    } else if (idx == 1) {
        g_cfg.fade_out_ms = ms;
        shelf_audioc_command("fade out %d", ms);
    } else {
        g_cfg.fade_overlap_ms = ms;
        shelf_audioc_command("fade overlap %d", ms);
    }
    if (g_fade_vals[idx]) {
        char buf[24];
        snprintf(buf, sizeof(buf), "%.1f s", (double) ms / 1000.0);
        lv_label_set_text(g_fade_vals[idx], buf);
    }
}

static void fx_header_cb(lv_event_t * e)
{
    lv_event_stop_bubbling(e);
    int id = (int) (intptr_t) lv_event_get_user_data(e);
    int on = !fx_enabled(id);
    switch (id) {
    case FX_FADE: g_cfg.fade_enabled = on; break;
    case FX_CF: g_cfg.crossfeed_enabled = on; break;
    case FX_WIDTH: g_cfg.width_enabled = on; break;
    case FX_HAAS: g_cfg.haas_enabled = on; break;
    case FX_BASS: g_cfg.bass_enabled = on; break;
    case FX_ANTI: g_cfg.anti_enabled = on; break;
    default: return;
    }
    fx_send_enable(id, on);
    update_fx_state(id);
    if (id == FX_FADE && g_fade_lower) {
        fade_refresh_ui();
    } else {
        fx_detail_animate(id, on);
    }
}

static int slider_to_fx_value(int id, int raw)
{
    switch (id) {
    case FX_FADE: return raw;
    case FX_CF: return raw;
    case FX_WIDTH: return raw;
    case FX_HAAS: return raw;
    case FX_BASS: return raw;
    case FX_ANTI: return raw;
    default: return raw;
    }
}

static int fx_cfg_slider_value(int id)
{
    switch (id) {
    case FX_FADE: return g_cfg.fade_in_ms;
    case FX_CF: return (int) lroundf(g_cfg.crossfeed * 100.0f);
    case FX_WIDTH: return (int) lroundf(g_cfg.width * 100.0f);
    case FX_HAAS: return g_cfg.haas_level;
    case FX_BASS: return g_cfg.bass_level;
    case FX_ANTI: return g_cfg.anti_level;
    default: return 0;
    }
}

static void fx_slider_cb(lv_event_t * e)
{
    if (g_syncing) return;
    int id = (int) (intptr_t) lv_event_get_user_data(e);
    if (id < 0 || id >= FX_COUNT || !g_fx_slider[id]) return;
    int v = slider_to_fx_value(id, (int) lv_slider_get_value(g_fx_slider[id]));
    switch (id) {
    case FX_FADE:
        g_cfg.fade_ms = v;
        g_cfg.fade_in_ms = v;
        g_cfg.fade_out_ms = v;
        g_cfg.fade_overlap_ms = v;
        shelf_audioc_command("fade %d", v);
        if (!g_cfg.fade_enabled) {
            g_cfg.fade_enabled = true;
            fx_send_enable(id, 1);
        }
        break;
    case FX_CF:
        g_cfg.crossfeed = (float) v / 100.0f;
        shelf_audioc_command("crossfeed %d", v);
        if (v > 0 && !g_cfg.crossfeed_enabled) {
            g_cfg.crossfeed_enabled = true;
            fx_send_enable(id, 1);
        }
        break;
    case FX_WIDTH:
        g_cfg.width = (float) v / 100.0f;
        shelf_audioc_command("width %.2f", (double) g_cfg.width);
        if (!g_cfg.width_enabled) {
            g_cfg.width_enabled = true;
            fx_send_enable(id, 1);
        }
        break;
    case FX_HAAS:
        g_cfg.haas_level = v;
        shelf_audioc_command("haas %d", v);
        if (v > 0 && !g_cfg.haas_enabled) {
            g_cfg.haas_enabled = true;
            fx_send_enable(id, 1);
        }
        break;
    case FX_BASS:
        g_cfg.bass_level = v;
        shelf_audioc_command("bass %d", v);
        if (v > 0 && !g_cfg.bass_enabled) {
            g_cfg.bass_enabled = true;
            fx_send_enable(id, 1);
        }
        break;
    case FX_ANTI:
        g_cfg.anti_level = v;
        shelf_audioc_command("anti %d", v);
        if (v > 0 && !g_cfg.anti_enabled) {
            g_cfg.anti_enabled = true;
            fx_send_enable(id, 1);
        }
        break;
    default:
        break;
    }
    update_fx_value(id);
    update_fx_state(id);
}

static void fx_angle_cb(lv_event_t * e)
{
    int angle = (int) (intptr_t) lv_event_get_user_data(e);
    g_cfg.crossfeed_angle = angle;
    shelf_audioc_command("crossfeed angle %d", angle);
    for (int i = 0; i < 5; i++) {
        if (!g_fx_angle_pills[i]) continue;
        bool sel = cf_angles[i] == angle;
        lv_obj_set_style_bg_color(g_fx_angle_pills[i],
                                  lv_color_hex(sel ? LIGHT_SELECTED : LIGHT_SURFACE), 0);
        lv_obj_set_style_bg_opa(g_fx_angle_pills[i], LV_OPA_COVER, 0);
        lv_obj_t * lbl = lv_obj_get_child(g_fx_angle_pills[i], 0);
        if (lbl) lv_obj_set_style_text_color(lbl, lv_color_hex(LIGHT_INK), 0);
    }
}

static void build_fx_block(lv_obj_t * parent, int y, int id, const char * title,
                           const char * sub, int min, int max, int height)
{
    lv_obj_t * card = new_card(parent, y, height);
    lv_obj_t * header = ui_obj(card, 0, 0, 436, 54);
    lv_obj_add_flag(header, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(header, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_add_event_cb(header, fx_header_cb, LV_EVENT_SHORT_CLICKED,
                        (void *) (intptr_t) id);
    add_label(header, 16, 8, 290, 24, title, g_font_18 ? g_font_18 : g_font_14, LIGHT_INK);
    add_label(header, 16, 32, 330, 16, sub, g_font_12, LIGHT_MUTED);
    g_fx_state[id] = ui_obj(header, 360, 11, 52, 32);
    lv_obj_clear_flag(g_fx_state[id], LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_radius(g_fx_state[id], 16, 0);
    lv_obj_set_style_bg_opa(g_fx_state[id], LV_OPA_COVER, 0);
    g_fx_knob[id] = ui_obj(g_fx_state[id], 3, 3, 26, 26);
    lv_obj_clear_flag(g_fx_knob[id], LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_radius(g_fx_knob[id], 13, 0);
    lv_obj_set_style_bg_color(g_fx_knob[id], lv_color_white(), 0);
    lv_obj_set_style_bg_opa(g_fx_knob[id], LV_OPA_COVER, 0);
    lv_obj_set_style_shadow_width(g_fx_knob[id], 6, 0);
    lv_obj_set_style_shadow_color(g_fx_knob[id], lv_color_hex(LIGHT_INK), 0);
    lv_obj_set_style_shadow_opa(g_fx_knob[id], 30, 0);

    int init = fx_cfg_slider_value(id);
    lv_obj_t * s = lv_slider_create(card);
    lv_obj_remove_style_all(s);
    lv_obj_set_pos(s, 20, 66);
    lv_obj_set_size(s, 330, 28);
    style_slider(s, min, max, init, LIGHT_PRIMARY);
    lv_obj_add_event_cb(s, fx_slider_cb, LV_EVENT_VALUE_CHANGED,
                        (void *) (intptr_t) id);
    g_fx_slider[id] = s;
    g_fx_value[id] = add_label(card, 360, 68, 72, 22, "", g_font_14, LIGHT_INK);
    lv_obj_set_style_text_align(g_fx_value[id], LV_TEXT_ALIGN_RIGHT, 0);

    if (id == FX_CF) {
        add_label(card, 20, 112, 90, 22, "延迟角度", g_font_12, LIGHT_MUTED);
        for (int i = 0; i < 5; i++) {
            char buf[24];
            if (cf_angles[i] == 0) snprintf(buf, sizeof(buf), "%s", TR("无延迟"));
            else snprintf(buf, sizeof(buf), "%d°", cf_angles[i]);
            lv_obj_t * p = ui_obj(card, 108 + i * 64, 108, 58, 32);
            lv_obj_add_flag(p, LV_OBJ_FLAG_CLICKABLE);
            lv_obj_clear_flag(p, LV_OBJ_FLAG_GESTURE_BUBBLE);
            bool sel = g_cfg.crossfeed_angle == cf_angles[i];
            lv_obj_set_style_bg_color(p, lv_color_hex(sel ? LIGHT_SELECTED : LIGHT_SURFACE), 0);
            lv_obj_set_style_bg_opa(p, LV_OPA_COVER, 0);
            lv_obj_set_style_radius(p, 12, 0);
            lv_obj_add_event_cb(p, fx_angle_cb, LV_EVENT_SHORT_CLICKED,
                                (void *) (intptr_t) cf_angles[i]);
            lv_obj_t * l = lv_label_create(p);
            lv_label_set_text(l, buf);
            set_font(l, g_font_12);
            lv_obj_set_style_text_color(l, lv_color_hex(LIGHT_INK), 0);
            lv_obj_center(l);
            g_fx_angle_pills[i] = p;
        }
    }
}

void shelf_fx_ui_build_master(lv_obj_t * parent)
{
    shelf_fx_ui_reset();
    load_cfg();
    add_label(parent, 20, 8, 200, 20, "音色引擎", g_font_12, LIGHT_MUTED);
    for (int i = 0; i < 3; i++) {
        lv_obj_t * p = ui_obj(parent, 16 + i * 152, 30, 144, 42);
        lv_obj_add_flag(p, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_clear_flag(p, LV_OBJ_FLAG_GESTURE_BUBBLE);
        lv_obj_set_style_bg_color(p, lv_color_hex(LIGHT_SURFACE), 0);
        lv_obj_set_style_bg_opa(p, LV_OPA_COVER, 0);
        lv_obj_set_style_radius(p, 18, 0);
        lv_obj_add_event_cb(p, mode_cb, LV_EVENT_SHORT_CLICKED, (void *) (intptr_t) i);
        lv_obj_t * l = lv_label_create(p);
        lv_label_set_text(l, TR(tone_mode_names[i]));
        set_font(l, g_font_14);
        lv_obj_set_style_text_color(l, lv_color_hex(LIGHT_INK), 0);
        lv_obj_center(l);
        g_fx_mode_pills[i] = p;
    }
    update_mode_pills();

    build_fx_block(parent, 86, FX_FADE, "淡入淡出", "曲目开始/结束与暂停恢复平滑过渡", 0, 10000, 112);
    build_fx_block(parent, 206, FX_CF, "交叉馈送", "近似音箱串扰，减轻耳机听感疲劳", 0, 100, 158);
    build_fx_block(parent, 372, FX_WIDTH, "立体声宽度", "0% 单声道 · 100% 原始 · 200% 加宽", 0, 200, 112);
    build_fx_block(parent, 492, FX_HAAS, "哈斯环绕", "延时对侧信号扩展声场", 0, 100, 112);
    build_fx_block(parent, 612, FX_BASS, "感知型低音增强", "提取低频并生成谐波，小单元也有低频感", 0, 100, 112);
    build_fx_block(parent, 732, FX_ANTI, "声学抗疲劳", "削减 3 kHz / 8.5 kHz 刺耳能量", 0, 100, 112);
    ui_obj(parent, 0, 856, 1, 60);

    for (int id = 0; id < FX_COUNT; id++) {
        update_fx_state(id);
        update_fx_value(id);
        g_syncing = true;
        if (g_fx_slider[id])
            lv_slider_set_value(g_fx_slider[id], fx_cfg_slider_value(id), LV_ANIM_OFF);
        g_syncing = false;
    }
}

static void fx_effect_detail_build(lv_obj_t * card, int id,
                                   int min, int max, int height)
{
    lv_obj_t * detail = ui_obj(card, 0, 77, 436, height);
    lv_obj_t * slider = lv_slider_create(detail);
    lv_obj_remove_style_all(slider);
    lv_obj_set_pos(slider, 20, 32);
    lv_obj_set_size(slider, 330, 28);
    style_slider(slider, min, max, fx_cfg_slider_value(id), LIGHT_PRIMARY);
    lv_obj_add_event_cb(slider, fx_slider_cb, LV_EVENT_VALUE_CHANGED,
                        (void *) (intptr_t) id);
    g_fx_slider[id] = slider;
    g_fx_value[id] = add_label(detail, 360, 34, 72, 22, "", g_font_14, LIGHT_INK);
    lv_obj_set_style_text_align(g_fx_value[id], LV_TEXT_ALIGN_RIGHT, 0);
    if (id == FX_CF) {
        add_label(detail, 20, 74, 140, 26, "延迟角度", g_font_18 ? g_font_18 : g_font_14, LIGHT_INK);
        for (int i = 0; i < 5; i++) {
            char buf[24];
            if (cf_angles[i] == 0) snprintf(buf, sizeof(buf), "%s", TR("无延迟"));
            else snprintf(buf, sizeof(buf), "%d°", cf_angles[i]);
            lv_obj_t * p = ui_obj(detail, 18 + i * 82, 108, 76, 40);
            lv_obj_add_flag(p, LV_OBJ_FLAG_CLICKABLE);
            lv_obj_clear_flag(p, LV_OBJ_FLAG_GESTURE_BUBBLE);
            bool sel = g_cfg.crossfeed_angle == cf_angles[i];
            lv_obj_set_style_bg_color(p, lv_color_hex(sel ? LIGHT_SELECTED : LIGHT_SURFACE), 0);
            lv_obj_set_style_bg_opa(p, LV_OPA_COVER, 0);
            lv_obj_set_style_radius(p, 20, 0);
            lv_obj_add_event_cb(p, fx_angle_cb, LV_EVENT_SHORT_CLICKED,
                                (void *) (intptr_t) cf_angles[i]);
            lv_obj_t * l = lv_label_create(p);
            lv_label_set_text(l, buf);
            set_font(l, g_font_12);
            lv_obj_set_style_text_color(l, lv_color_hex(LIGHT_INK), 0);
            lv_obj_center(l);
            g_fx_angle_pills[i] = p;
        }
    }
    g_fx_detail[id] = card;
    g_fx_detail_body[id] = detail;
    g_fx_detail_target[id] = height;
    if (!fx_enabled(id)) lv_obj_add_flag(detail, LV_OBJ_FLAG_HIDDEN);
}

static void build_fade_effect_page(lv_obj_t * parent)
{
    g_fade_parent = parent;
    lv_obj_t * card = new_card(parent, 0, 77);
    lv_obj_t * header = ui_obj(card, 0, 0, 436, 77);
    lv_obj_add_flag(header, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(header, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_add_event_cb(header, fx_header_cb, LV_EVENT_SHORT_CLICKED,
                        (void *) (intptr_t) FX_FADE);
    char title[96];
    const char * lc = shelf_i18n_lang();
    bool cjk = lc && (strncmp(lc, "zh", 2) == 0 || strcmp(lc, "ja") == 0);
    snprintf(title, sizeof(title), cjk ? "%s%s" : "%s %s", TR("启用"), TR("淡入淡出"));
    add_label(header, 18, 22, 326, 36, title,
              g_font_24 ? g_font_24 : g_font_18, LIGHT_INK);
    g_fx_state[FX_FADE] = ui_obj(header, 360, 22, 52, 32);
    lv_obj_clear_flag(g_fx_state[FX_FADE], LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_radius(g_fx_state[FX_FADE], 16, 0);
    lv_obj_set_style_bg_opa(g_fx_state[FX_FADE], LV_OPA_COVER, 0);
    g_fx_knob[FX_FADE] = ui_obj(g_fx_state[FX_FADE], 3, 3, 26, 26);
    lv_obj_clear_flag(g_fx_knob[FX_FADE], LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_radius(g_fx_knob[FX_FADE], 13, 0);
    lv_obj_set_style_bg_color(g_fx_knob[FX_FADE], lv_color_white(), 0);
    lv_obj_set_style_bg_opa(g_fx_knob[FX_FADE], LV_OPA_COVER, 0);

    lv_obj_t * lower = ui_obj(parent, 0, 96, SHELF_W, 680);
    g_fade_lower = lower;

    /* Section 1: Trigger scenarios */
    add_label(lower, 28, 0, 300, 26, "触发场景", g_font_18 ? g_font_18 : g_font_14, LIGHT_MUTED);
    lv_obj_t * trig = new_card(lower, 34, 256);
    static const char * const trig_names[4] = {
        "自动切歌时触发",
        "手动切歌时触发",
        "暂停与恢复柔和淡化",
        "同专辑连续播放跳过",
    };
    for (int i = 0; i < 4; i++) {
        lv_obj_t * row = ui_obj(trig, 0, i * 64, 436, 64);
        lv_obj_add_flag(row, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_clear_flag(row, LV_OBJ_FLAG_GESTURE_BUBBLE);
        lv_obj_set_style_bg_color(row, lv_color_hex(LIGHT_SELECTED), LV_PART_MAIN | LV_STATE_PRESSED);
        lv_obj_set_style_bg_opa(row, 110, LV_PART_MAIN | LV_STATE_PRESSED);
        lv_obj_add_event_cb(row, fade_flag_cb, LV_EVENT_SHORT_CLICKED, (void *) (intptr_t) i);

        lv_obj_t * lbl = lv_label_create(row);
        lv_label_set_text(lbl, TR(trig_names[i]));
        set_font(lbl, g_font_18 ? g_font_18 : g_font_14);
        lv_obj_set_style_text_color(lbl, lv_color_hex(LIGHT_INK), 0);
        lv_obj_set_pos(lbl, 20, 20);
        lv_obj_set_width(lbl, 326);
        lv_label_set_long_mode(lbl, LV_LABEL_LONG_MODE_DOTS);

        g_fade_sw_track[i] = ui_obj(row, 362, 16, 52, 32);
        lv_obj_clear_flag(g_fade_sw_track[i], LV_OBJ_FLAG_CLICKABLE);
        lv_obj_set_style_radius(g_fade_sw_track[i], 16, 0);
        lv_obj_set_style_bg_opa(g_fade_sw_track[i], LV_OPA_COVER, 0);
        g_fade_sw_knob[i] = ui_obj(g_fade_sw_track[i], 3, 3, 26, 26);
        lv_obj_clear_flag(g_fade_sw_knob[i], LV_OBJ_FLAG_CLICKABLE);
        lv_obj_set_style_radius(g_fade_sw_knob[i], 13, 0);
        lv_obj_set_style_bg_color(g_fade_sw_knob[i], lv_color_white(), 0);
        lv_obj_set_style_bg_opa(g_fade_sw_knob[i], LV_OPA_COVER, 0);

        if (i < 3) {
            lv_obj_t * line = ui_obj(row, 20, 63, 396, 1);
            lv_obj_clear_flag(line, LV_OBJ_FLAG_CLICKABLE);
            lv_obj_set_style_bg_color(line, lv_color_hex(LIGHT_MUTED), 0);
            lv_obj_set_style_bg_opa(line, 24, 0);
        }
    }

    /* Section 2: Duration sliders (0.0 s ~ 10.0 s, 0.5 s step) */
    add_label(lower, 28, 308, 300, 26, "时长调节", g_font_18 ? g_font_18 : g_font_14, LIGHT_MUTED);
    lv_obj_t * durs = new_card(lower, 342, 252);
    static const char * const dur_names[3] = {
        "淡入时长",
        "淡出时长",
        "交叉重叠时长",
    };
    for (int i = 0; i < 3; i++) {
        int ry = i * 84;
        add_label(durs, 20, ry + 14, 290, 24, dur_names[i],
                  g_font_18 ? g_font_18 : g_font_14, LIGHT_INK);
        g_fade_vals[i] = add_label(durs, 326, ry + 16, 90, 22, "",
                                   g_font_14, LIGHT_PRIMARY);
        lv_obj_set_style_text_align(g_fade_vals[i], LV_TEXT_ALIGN_RIGHT, 0);

        lv_obj_t * s = lv_slider_create(durs);
        lv_obj_remove_style_all(s);
        lv_obj_set_pos(s, 20, ry + 48);
        lv_obj_set_size(s, 396, 24);
        style_slider(s, 0, 20, 0, LIGHT_PRIMARY);
        lv_obj_add_event_cb(s, fade_dur_slider_cb, LV_EVENT_VALUE_CHANGED,
                            (void *) (intptr_t) i);
        g_fade_sliders[i] = s;

        if (i < 2) {
            lv_obj_t * line = ui_obj(durs, 20, ry + 83, 396, 1);
            lv_obj_clear_flag(line, LV_OBJ_FLAG_CLICKABLE);
            lv_obj_set_style_bg_color(line, lv_color_hex(LIGHT_MUTED), 0);
            lv_obj_set_style_bg_opa(line, 24, 0);
        }
    }

    lv_obj_t * note = lv_label_create(lower);
    lv_label_set_text(note, TR("交叉重叠为 0 秒时依次淡出再淡入；大于 0 秒时采用等功率曲线双轨混音叠加，切换无缝不掉响度。"));
    set_font(note, g_font_12);
    lv_label_set_long_mode(note, LV_LABEL_LONG_MODE_WRAP);
    lv_obj_set_style_text_color(note, lv_color_hex(LIGHT_MUTED), 0);
    lv_obj_set_style_text_line_space(note, 4, 0);
    lv_obj_set_pos(note, 28, 608);
    lv_obj_set_width(note, 424);

    update_fx_state(FX_FADE);
    fade_refresh_ui();
}

void shelf_fx_ui_build_effect(lv_obj_t * parent, int id)
{
    if (id < 0 || id >= FX_COUNT || !parent) return;
    if (id == FX_FADE) {
        shelf_fx_ui_reset();
        load_cfg();
        build_fade_effect_page(parent);
        return;
    }
    static const char * const titles[FX_COUNT] = {
        "淡入淡出", "交叉馈送", "立体声宽度", "哈斯环绕",
        "感知型低音增强", "声学抗疲劳",
    };
    static const char * const notes[FX_COUNT] = {
        NULL,
        "把左声道经过低通滤波与轻微延迟后的信号混入右声道，减少头中效应。",
        NULL,
        "延时对侧信号以拓展声场",
        "通过提取低频并生成谐波泛音，提升低音可辨识度。可能引入谐波染色与中频掩蔽",
        "削减特定频率的声音以减少刺激。",
    };
    static const int mins[FX_COUNT] = {0, 0, 0, 0, 0, 0};
    static const int maxs[FX_COUNT] = {2000, 100, 200, 100, 100, 100};
    static const int heights[FX_COUNT] = {112, 164, 112, 112, 112, 112};
    shelf_fx_ui_reset();
    load_cfg();
    int card_h = fx_enabled(id) ? 77 + heights[id] : 77;
    lv_obj_t * card = new_card(parent, 0, card_h);
    lv_obj_clear_flag(card, LV_OBJ_FLAG_OVERFLOW_VISIBLE);
    lv_obj_t * header = ui_obj(card, 0, 0, 436, 77);
    lv_obj_add_flag(header, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(header, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_add_event_cb(header, fx_header_cb, LV_EVENT_SHORT_CLICKED,
                        (void *) (intptr_t) id);
    char title[96];
    const char * lc = shelf_i18n_lang();
    bool cjk = lc && (strncmp(lc, "zh", 2) == 0 || strcmp(lc, "ja") == 0);
    snprintf(title, sizeof(title), cjk ? "%s%s" : "%s %s", TR("启用"), TR(titles[id]));
    add_label(header, 18, 20, 326, 36, title,
              g_font_24 ? g_font_24 : g_font_18, LIGHT_INK);
    g_fx_state[id] = ui_obj(header, 360, 22, 52, 32);
    lv_obj_clear_flag(g_fx_state[id], LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_radius(g_fx_state[id], 16, 0);
    lv_obj_set_style_bg_opa(g_fx_state[id], LV_OPA_COVER, 0);
    g_fx_knob[id] = ui_obj(g_fx_state[id], 3, 3, 26, 26);
    lv_obj_clear_flag(g_fx_knob[id], LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_radius(g_fx_knob[id], 13, 0);
    lv_obj_set_style_bg_color(g_fx_knob[id], lv_color_white(), 0);
    lv_obj_set_style_bg_opa(g_fx_knob[id], LV_OPA_COVER, 0);
    lv_obj_set_style_shadow_width(g_fx_knob[id], 6, 0);
    lv_obj_set_style_shadow_color(g_fx_knob[id], lv_color_hex(LIGHT_INK), 0);
    lv_obj_set_style_shadow_opa(g_fx_knob[id], 30, 0);
    fx_effect_detail_build(card, id, mins[id], maxs[id], heights[id]);
    if (notes[id]) {
        lv_obj_t * note = lv_label_create(parent);
        lv_label_set_text(note, TR(notes[id]));
        set_font(note, g_font_14);
        lv_label_set_long_mode(note, LV_LABEL_LONG_MODE_WRAP);
        lv_obj_set_style_text_color(note, lv_color_hex(LIGHT_MUTED), 0);
        lv_obj_set_pos(note, 32, card_h + 16);
        lv_obj_set_size(note, 424, 72);
        g_fx_note[id] = note;
    }
    update_fx_state(id);
    update_fx_value(id);
    g_syncing = true;
    if (g_fx_slider[id])
        lv_slider_set_value(g_fx_slider[id], fx_cfg_slider_value(id), LV_ANIM_OFF);
    g_syncing = false;
}

/* ------------------------------------------------------------ PEQ page */

static const char * peq_type_name(int type)
{
    if (type == SHELF_PEQ_TYPE_LOW_SHELF) return TR("低架");
    if (type == SHELF_PEQ_TYPE_HIGH_SHELF) return TR("高架");
    return TR("峰值");
}

static int freq_to_slider(int hz)
{
    if (hz < 20) hz = 20;
    if (hz > 20000) hz = 20000;
    return (int) lround(log((double) hz / 20.0) / log(1000.0) * 1000.0);
}

static int slider_to_freq(int v)
{
    double f = 20.0 * pow(1000.0, (double) v / 1000.0);
    return (int) lround(f);
}

static void peq_update_toggle(void)
{
    if (g_peq_switch) {
        lv_obj_set_style_bg_color(g_peq_switch,
                                  lv_color_hex(g_cfg.peq_enabled ? LIGHT_PRIMARY : LIGHT_SWITCH_OFF), 0);
        lv_obj_set_style_bg_opa(g_peq_switch, LV_OPA_COVER, 0);
    }
    if (g_peq_knob) lv_obj_set_x(g_peq_knob, g_cfg.peq_enabled ? 23 : 3);
}

static void peq_apply_expanded(bool expanded)
{
    if (g_peq_lower) {
        if (expanded) lv_obj_remove_flag(g_peq_lower, LV_OBJ_FLAG_HIDDEN);
        else lv_obj_add_flag(g_peq_lower, LV_OBJ_FLAG_HIDDEN);
    }
    if (g_peq_parent) {
        lv_obj_set_height(g_peq_parent, expanded ? 740 : 90);
        lv_obj_t * scroll = lv_obj_get_parent(g_peq_parent);
        if (scroll) lv_obj_update_layout(scroll);
    }
}

static void peq_ensure_active(void)
{
    if (!g_cfg.peq_enabled) {
        g_cfg.peq_enabled = true;
        shelf_audioc_command("peq on");
    }
    if (g_cfg.tone_mode != SHELF_TONE_PEQ) {
        g_cfg.tone_mode = SHELF_TONE_PEQ;
        shelf_audioc_command("tone mode peq");
    }
    peq_update_toggle();
    peq_apply_expanded(g_cfg.peq_enabled);
}

static void peq_send_band(void)
{
    const shelf_peq_band_t * b = &g_cfg.peq[g_peq_sel];
    peq_ensure_active();
    shelf_audioc_command("peq band %d %d %.1f %.2f %d", g_peq_sel,
                         b->freq_hz, (double) b->gain_db, (double) b->q, b->type);
}

static void peq_update_band_ui(void)
{
    const shelf_peq_band_t * b = &g_cfg.peq[g_peq_sel];
    char buf[64];
    snprintf(buf, sizeof(buf), "%s %d · %s", TR("频段"), g_peq_sel + 1, peq_type_name(b->type));
    if (g_peq_band_title) lv_label_set_text(g_peq_band_title, buf);
    if (g_peq_type_label) lv_label_set_text(g_peq_type_label, peq_type_name(b->type));
    g_syncing = true;
    if (g_peq_freq_slider)
        lv_slider_set_value(g_peq_freq_slider, freq_to_slider(b->freq_hz), LV_ANIM_OFF);
    if (g_peq_freq_value) {
        if (b->freq_hz >= 1000)
            snprintf(buf, sizeof(buf), "%.2f kHz", (double) b->freq_hz / 1000.0);
        else
            snprintf(buf, sizeof(buf), "%d Hz", b->freq_hz);
        lv_label_set_text(g_peq_freq_value, buf);
    }
    if (g_peq_gain_slider)
        lv_slider_set_value(g_peq_gain_slider, (int) lroundf(b->gain_db * 2.0f), LV_ANIM_OFF);
    if (g_peq_gain_value) {
        snprintf(buf, sizeof(buf), "%+.1f dB", (double) b->gain_db);
        lv_label_set_text(g_peq_gain_value, buf);
    }
    if (g_peq_q_slider)
        lv_slider_set_value(g_peq_q_slider, (int) lroundf(b->q * 100.0f), LV_ANIM_OFF);
    if (g_peq_q_value) {
        snprintf(buf, sizeof(buf), "%.2f", (double) b->q);
        lv_label_set_text(g_peq_q_value, buf);
    }
    g_syncing = false;
    for (int i = 0; i < SHELF_PEQ_BANDS; i++) {
        if (!g_peq_band_btns[i]) continue;
        bool sel = i == g_peq_sel;
        lv_obj_set_style_bg_color(g_peq_band_btns[i],
                                  lv_color_hex(sel ? LIGHT_SELECTED : LIGHT_SURFACE), 0);
        lv_obj_set_style_bg_opa(g_peq_band_btns[i], LV_OPA_COVER, 0);
    }
}

static void peq_toggle_cb(lv_event_t * e)
{
    (void) e;
    g_cfg.peq_enabled = !g_cfg.peq_enabled;
    if (g_cfg.peq_enabled) {
        g_cfg.tone_mode = SHELF_TONE_PEQ;
        shelf_audioc_command("eq off");
        shelf_audioc_command("mseb off");
        shelf_audioc_command("tone mode peq");
        shelf_audioc_command("peq on");
    } else {
        shelf_audioc_command("peq off");
    }
    peq_update_toggle();
    peq_apply_expanded(g_cfg.peq_enabled);
}

static void peq_preamp_cb(lv_event_t * e)
{
    (void) e;
    if (g_syncing || !g_peq_preamp_slider) return;
    float db = (float) lv_slider_get_value(g_peq_preamp_slider) / 10.0f;
    g_cfg.peq_preamp_db = db;
    shelf_audioc_command("peq preamp %.2f", (double) db);
    char buf[24];
    snprintf(buf, sizeof(buf), "%+.1f dB", (double) db);
    if (g_peq_preamp_value) lv_label_set_text(g_peq_preamp_value, buf);
}

static void peq_band_cb(lv_event_t * e)
{
    int idx = (int) (intptr_t) lv_event_get_user_data(e);
    if (idx < 0 || idx >= SHELF_PEQ_BANDS) return;
    g_peq_sel = idx;
    peq_update_band_ui();
}

static void peq_type_cb(lv_event_t * e)
{
    (void) e;
    shelf_peq_band_t * b = &g_cfg.peq[g_peq_sel];
    b->type = b->type == SHELF_PEQ_TYPE_PEAK ? SHELF_PEQ_TYPE_LOW_SHELF :
              b->type == SHELF_PEQ_TYPE_LOW_SHELF ? SHELF_PEQ_TYPE_HIGH_SHELF :
              SHELF_PEQ_TYPE_PEAK;
    peq_send_band();
    peq_update_band_ui();
}

static void peq_freq_cb(lv_event_t * e)
{
    (void) e;
    if (g_syncing || !g_peq_freq_slider) return;
    shelf_peq_band_t * b = &g_cfg.peq[g_peq_sel];
    b->freq_hz = slider_to_freq((int) lv_slider_get_value(g_peq_freq_slider));
    peq_send_band();
    peq_update_band_ui();
}

static void peq_gain_cb(lv_event_t * e)
{
    (void) e;
    if (g_syncing || !g_peq_gain_slider) return;
    shelf_peq_band_t * b = &g_cfg.peq[g_peq_sel];
    b->gain_db = (float) lv_slider_get_value(g_peq_gain_slider) / 2.0f;
    peq_send_band();
    peq_update_band_ui();
}

static void peq_q_cb(lv_event_t * e)
{
    (void) e;
    if (g_syncing || !g_peq_q_slider) return;
    shelf_peq_band_t * b = &g_cfg.peq[g_peq_sel];
    b->q = (float) lv_slider_get_value(g_peq_q_slider) / 100.0f;
    peq_send_band();
    peq_update_band_ui();
}

static void peq_reset_cb(lv_event_t * e)
{
    (void) e;
    shelf_audioc_command("peq reset");
    load_cfg();
    peq_update_toggle();
    g_syncing = true;
    if (g_peq_preamp_slider)
        lv_slider_set_value(g_peq_preamp_slider,
                            (int) lroundf(g_cfg.peq_preamp_db * 10.0f), LV_ANIM_OFF);
    if (g_peq_preamp_value) {
        char buf[24];
        snprintf(buf, sizeof(buf), "%+.1f dB", (double) g_cfg.peq_preamp_db);
        lv_label_set_text(g_peq_preamp_value, buf);
    }
    g_syncing = false;
    peq_update_band_ui();
}

static lv_obj_t * peq_slider_row(lv_obj_t * parent, int y, const char * title,
                                 int min, int max, int value, const char * value_text,
                                 lv_event_cb_t cb, lv_obj_t ** out_slider, lv_obj_t ** out_val)
{
    add_label(parent, 16, y, 160, 22, title, g_font_14, LIGHT_INK);
    *out_val = add_label(parent, 300, y, 132, 22, value_text, g_font_14, LIGHT_INK);
    lv_obj_set_style_text_align(*out_val, LV_TEXT_ALIGN_RIGHT, 0);
    lv_obj_t * s = lv_slider_create(parent);
    lv_obj_remove_style_all(s);
    lv_obj_set_pos(s, 16, y + 28);
    lv_obj_set_size(s, 416, 28);
    style_slider(s, min, max, value, LIGHT_PRIMARY);
    lv_obj_add_event_cb(s, cb, LV_EVENT_VALUE_CHANGED, NULL);
    *out_slider = s;
    return s;
}

void shelf_fx_ui_build_peq(lv_obj_t * parent)
{
    shelf_fx_ui_reset();
    load_cfg();
    if (g_cfg.tone_mode != SHELF_TONE_PEQ) g_cfg.peq_enabled = false;
    g_peq_sel = 0;

    lv_obj_t * top = new_card(parent, 8, 77);
    lv_obj_add_flag(top, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(top, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_add_event_cb(top, peq_toggle_cb, LV_EVENT_SHORT_CLICKED, NULL);
    add_label(top, 18, 20, 300, 36, "参数均衡 PEQ",
              g_font_24 ? g_font_24 : g_font_18, LIGHT_INK);
    g_peq_switch = ui_obj(top, 360, 22, 52, 32);
    lv_obj_clear_flag(g_peq_switch, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_radius(g_peq_switch, 16, 0);
    lv_obj_set_style_bg_opa(g_peq_switch, LV_OPA_COVER, 0);
    g_peq_knob = ui_obj(g_peq_switch, 3, 3, 26, 26);
    lv_obj_clear_flag(g_peq_knob, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_radius(g_peq_knob, 13, 0);
    lv_obj_set_style_bg_color(g_peq_knob, lv_color_white(), 0);
    lv_obj_set_style_bg_opa(g_peq_knob, LV_OPA_COVER, 0);
    lv_obj_set_style_shadow_width(g_peq_knob, 6, 0);
    lv_obj_set_style_shadow_color(g_peq_knob, lv_color_hex(LIGHT_INK), 0);
    lv_obj_set_style_shadow_opa(g_peq_knob, 30, 0);

    char buf[32];
    snprintf(buf, sizeof(buf), "%+.1f dB", (double) g_cfg.peq_preamp_db);
    lv_obj_t * lower = ui_obj(parent, 0, 95, SHELF_W, 650);
    g_peq_lower = lower;
    g_peq_parent = parent;
    lv_obj_t * pre = new_card(lower, 0, 74);
    peq_slider_row(pre, 10, "前级增益", -120, 120,
                   (int) lroundf(g_cfg.peq_preamp_db * 10.0f), buf,
                   peq_preamp_cb, &g_peq_preamp_slider, &g_peq_preamp_value);

    add_label(lower, 20, 86, 160, 22, "选择频段", g_font_14, LIGHT_INK);
    for (int i = 0; i < SHELF_PEQ_BANDS; i++) {
        int col = i % 5;
        int row = i / 5;
        lv_obj_t * b = ui_obj(lower, 16 + col * 90, 116 + row * 50, 84, 42);
        lv_obj_add_flag(b, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_clear_flag(b, LV_OBJ_FLAG_GESTURE_BUBBLE);
        lv_obj_set_style_bg_color(b, lv_color_hex(LIGHT_SURFACE), 0);
        lv_obj_set_style_bg_opa(b, LV_OPA_COVER, 0);
        lv_obj_set_style_radius(b, 16, 0);
        lv_obj_add_event_cb(b, peq_band_cb, LV_EVENT_SHORT_CLICKED, (void *) (intptr_t) i);
        char label[16];
        snprintf(label, sizeof(label), "%d", i + 1);
        lv_obj_t * l = lv_label_create(b);
        lv_label_set_text(l, label);
        set_font(l, g_font_14);
        lv_obj_set_style_text_color(l, lv_color_hex(LIGHT_INK), 0);
        lv_obj_center(l);
        g_peq_band_btns[i] = b;
    }

    lv_obj_t * card = new_card(lower, 226, 280);
    g_peq_band_title = add_label(card, 16, 12, 250, 24, "频段 1 · 低架",
                                 g_font_18 ? g_font_18 : g_font_14, LIGHT_INK);
    lv_obj_t * type = ui_obj(card, 322, 8, 98, 34);
    lv_obj_add_flag(type, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(type, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_set_style_bg_color(type, lv_color_hex(LIGHT_SURFACE), 0);
    lv_obj_set_style_bg_opa(type, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(type, 14, 0);
    lv_obj_add_event_cb(type, peq_type_cb, LV_EVENT_SHORT_CLICKED, NULL);
    g_peq_type_label = lv_label_create(type);
    lv_label_set_text(g_peq_type_label, peq_type_name(g_cfg.peq[0].type));
    set_font(g_peq_type_label, g_font_14);
    lv_obj_set_style_text_color(g_peq_type_label, lv_color_hex(LIGHT_INK), 0);
    lv_obj_center(g_peq_type_label);

    const shelf_peq_band_t * b = &g_cfg.peq[0];
    if (b->freq_hz >= 1000) snprintf(buf, sizeof(buf), "%.2f kHz", (double) b->freq_hz / 1000.0);
    else snprintf(buf, sizeof(buf), "%d Hz", b->freq_hz);
    add_label(card, 16, 62, 120, 22, "频率", g_font_14, LIGHT_INK);
    g_peq_freq_value = add_label(card, 300, 62, 132, 22, buf, g_font_14, LIGHT_INK);
    lv_obj_set_style_text_align(g_peq_freq_value, LV_TEXT_ALIGN_RIGHT, 0);
    g_peq_freq_slider = lv_slider_create(card);
    lv_obj_remove_style_all(g_peq_freq_slider);
    lv_obj_set_pos(g_peq_freq_slider, 16, 88);
    lv_obj_set_size(g_peq_freq_slider, 416, 28);
    style_slider(g_peq_freq_slider, 0, 1000, freq_to_slider(b->freq_hz), LIGHT_PRIMARY);
    lv_obj_add_event_cb(g_peq_freq_slider, peq_freq_cb, LV_EVENT_VALUE_CHANGED, NULL);

    snprintf(buf, sizeof(buf), "%+.1f dB", (double) b->gain_db);
    add_label(card, 16, 130, 120, 22, "增益", g_font_14, LIGHT_INK);
    g_peq_gain_value = add_label(card, 300, 130, 132, 22, buf, g_font_14, LIGHT_INK);
    lv_obj_set_style_text_align(g_peq_gain_value, LV_TEXT_ALIGN_RIGHT, 0);
    g_peq_gain_slider = lv_slider_create(card);
    lv_obj_remove_style_all(g_peq_gain_slider);
    lv_obj_set_pos(g_peq_gain_slider, 16, 156);
    lv_obj_set_size(g_peq_gain_slider, 416, 28);
    style_slider(g_peq_gain_slider, -24, 24, (int) lroundf(b->gain_db * 2.0f), LIGHT_PRIMARY);
    lv_obj_add_event_cb(g_peq_gain_slider, peq_gain_cb, LV_EVENT_VALUE_CHANGED, NULL);

    snprintf(buf, sizeof(buf), "%.2f", (double) b->q);
    add_label(card, 16, 198, 120, 22, "Q 值", g_font_14, LIGHT_INK);
    g_peq_q_value = add_label(card, 300, 198, 132, 22, buf, g_font_14, LIGHT_INK);
    lv_obj_set_style_text_align(g_peq_q_value, LV_TEXT_ALIGN_RIGHT, 0);
    g_peq_q_slider = lv_slider_create(card);
    lv_obj_remove_style_all(g_peq_q_slider);
    lv_obj_set_pos(g_peq_q_slider, 16, 224);
    lv_obj_set_size(g_peq_q_slider, 416, 28);
    style_slider(g_peq_q_slider, 20, 600, (int) lroundf(b->q * 100.0f), LIGHT_PRIMARY);
    lv_obj_add_event_cb(g_peq_q_slider, peq_q_cb, LV_EVENT_VALUE_CHANGED, NULL);

    lv_obj_t * reset = ui_obj(lower, 160, 522, 160, 44);
    lv_obj_add_flag(reset, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(reset, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_set_style_bg_color(reset, lv_color_hex(LIGHT_SURFACE), 0);
    lv_obj_set_style_bg_opa(reset, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(reset, 22, 0);
    lv_obj_add_event_cb(reset, peq_reset_cb, LV_EVENT_SHORT_CLICKED, NULL);
    lv_obj_t * rl = lv_label_create(reset);
    lv_label_set_text(rl, TR("恢复默认 PEQ"));
    set_font(rl, g_font_14);
    lv_obj_set_style_text_color(rl, lv_color_hex(LIGHT_INK), 0);
    lv_obj_center(rl);
    ui_obj(lower, 0, 582, 1, 40);
    peq_update_toggle();
    peq_update_band_ui();
    peq_apply_expanded(g_cfg.peq_enabled);
}

/* ----------------------------------------------------------- MSEB page */

static void mseb_update_toggle(void)
{
    if (g_mseb_switch) {
        lv_obj_set_style_bg_color(g_mseb_switch,
                                  lv_color_hex(g_cfg.mseb_enabled ? LIGHT_PRIMARY : LIGHT_SWITCH_OFF), 0);
        lv_obj_set_style_bg_opa(g_mseb_switch, LV_OPA_COVER, 0);
    }
    if (g_mseb_knob) lv_obj_set_x(g_mseb_knob, g_cfg.mseb_enabled ? 23 : 3);
}

static void mseb_apply_expanded(bool expanded)
{
    if (g_mseb_lower) {
        if (expanded) lv_obj_remove_flag(g_mseb_lower, LV_OBJ_FLAG_HIDDEN);
        else lv_obj_add_flag(g_mseb_lower, LV_OBJ_FLAG_HIDDEN);
    }
    if (g_mseb_parent) {
        lv_obj_set_height(g_mseb_parent, expanded ? 800 : 90);
        lv_obj_t * scroll = lv_obj_get_parent(g_mseb_parent);
        if (scroll) lv_obj_update_layout(scroll);
    }
}

static void mseb_ensure_active(void)
{
    bool changed = false;
    if (g_cfg.tone_mode != SHELF_TONE_MSEB) {
        g_cfg.tone_mode = SHELF_TONE_MSEB;
        shelf_audioc_command("eq off");
        shelf_audioc_command("peq off");
        shelf_audioc_command("tone mode mseb");
        changed = true;
    }
    if (!g_cfg.mseb_enabled) {
        g_cfg.mseb_enabled = true;
        if (!changed) {
            shelf_audioc_command("eq off");
            shelf_audioc_command("peq off");
            shelf_audioc_command("tone mode mseb");
        }
        shelf_audioc_command("mseb on");
    }
    mseb_update_toggle();
    mseb_apply_expanded(g_cfg.mseb_enabled);
}

static void mseb_toggle_cb(lv_event_t * e)
{
    (void) e;
    g_cfg.mseb_enabled = !g_cfg.mseb_enabled;
    if (g_cfg.mseb_enabled) {
        g_cfg.tone_mode = SHELF_TONE_MSEB;
        shelf_audioc_command("eq off");
        shelf_audioc_command("peq off");
        shelf_audioc_command("tone mode mseb");
        shelf_audioc_command("mseb on");
    } else {
        shelf_audioc_command("mseb off");
    }
    mseb_update_toggle();
    mseb_apply_expanded(g_cfg.mseb_enabled);
}

static void mseb_slider_cb(lv_event_t * e)
{
    if (g_syncing) return;
    int idx = (int) (intptr_t) lv_event_get_user_data(e);
    if (idx < 0 || idx >= SHELF_MSEB_CONTROLS || !g_mseb_sliders[idx]) return;
    int v = (int) lv_slider_get_value(g_mseb_sliders[idx]);
    g_cfg.mseb[idx] = v;
    shelf_audioc_command("mseb %d %d", idx, v);
    mseb_ensure_active();
    char buf[16];
    if (v > 0) snprintf(buf, sizeof(buf), "+%d", v);
    else snprintf(buf, sizeof(buf), "%d", v);
    if (g_mseb_values[idx]) lv_label_set_text(g_mseb_values[idx], buf);
}

static void mseb_reset_cb(lv_event_t * e)
{
    (void) e;
    shelf_audioc_command("mseb reset");
    load_cfg();
    g_syncing = true;
    for (int i = 0; i < SHELF_MSEB_CONTROLS; i++) {
        int v = g_cfg.mseb[i];
        if (g_mseb_sliders[i]) lv_slider_set_value(g_mseb_sliders[i], v, LV_ANIM_OFF);
        if (g_mseb_values[i]) {
            char buf[16];
            if (v > 0) snprintf(buf, sizeof(buf), "+%d", v);
            else snprintf(buf, sizeof(buf), "%d", v);
            lv_label_set_text(g_mseb_values[i], buf);
        }
    }
    g_syncing = false;
    mseb_update_toggle();
}

void shelf_fx_ui_build_mseb(lv_obj_t * parent)
{
    shelf_fx_ui_reset();
    load_cfg();
    if (g_cfg.tone_mode != SHELF_TONE_MSEB) g_cfg.mseb_enabled = false;

    lv_obj_t * top = new_card(parent, 8, 77);
    lv_obj_add_flag(top, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(top, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_add_event_cb(top, mseb_toggle_cb, LV_EVENT_SHORT_CLICKED, NULL);
    add_label(top, 18, 20, 320, 36, "MSEB 音色调节",
              g_font_24 ? g_font_24 : g_font_18, LIGHT_INK);
    g_mseb_switch = ui_obj(top, 360, 22, 52, 32);
    lv_obj_clear_flag(g_mseb_switch, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_radius(g_mseb_switch, 16, 0);
    lv_obj_set_style_bg_opa(g_mseb_switch, LV_OPA_COVER, 0);
    g_mseb_knob = ui_obj(g_mseb_switch, 3, 3, 26, 26);
    lv_obj_clear_flag(g_mseb_knob, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_radius(g_mseb_knob, 13, 0);
    lv_obj_set_style_bg_color(g_mseb_knob, lv_color_white(), 0);
    lv_obj_set_style_bg_opa(g_mseb_knob, LV_OPA_COVER, 0);
    lv_obj_set_style_shadow_width(g_mseb_knob, 6, 0);
    lv_obj_set_style_shadow_color(g_mseb_knob, lv_color_hex(LIGHT_INK), 0);
    lv_obj_set_style_shadow_opa(g_mseb_knob, 30, 0);

    lv_obj_t * lower = ui_obj(parent, 0, 96, SHELF_W, 720);
    g_mseb_lower = lower;
    g_mseb_parent = parent;
    add_label(lower, 20, 0, 400, 18, "每项 -100 ~ +100，调整时自动切换到 MSEB 引擎",
              g_font_12, LIGHT_MUTED);

    for (int i = 0; i < SHELF_MSEB_CONTROLS; i++) {
        int y = 28 + i * 56;
        lv_obj_t * row = new_card(lower, y, 48);
        add_label(row, 14, 14, 96, 20, mseb_names[i], g_font_14, LIGHT_INK);
        lv_obj_t * s = lv_slider_create(row);
        lv_obj_remove_style_all(s);
        lv_obj_set_pos(s, 116, 10);
        lv_obj_set_size(s, 246, 28);
        style_slider(s, -100, 100, g_cfg.mseb[i], LIGHT_PRIMARY);
        lv_obj_add_event_cb(s, mseb_slider_cb, LV_EVENT_VALUE_CHANGED,
                            (void *) (intptr_t) i);
        g_mseb_sliders[i] = s;
        char buf[16];
        int v = g_cfg.mseb[i];
        if (v > 0) snprintf(buf, sizeof(buf), "+%d", v);
        else snprintf(buf, sizeof(buf), "%d", v);
        g_mseb_values[i] = add_label(row, 368, 14, 64, 20, buf, g_font_12, LIGHT_INK);
        lv_obj_set_style_text_align(g_mseb_values[i], LV_TEXT_ALIGN_RIGHT, 0);
    }

    lv_obj_t * reset = ui_obj(lower, 160, 604, 160, 44);
    lv_obj_add_flag(reset, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(reset, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_set_style_bg_color(reset, lv_color_hex(LIGHT_SURFACE), 0);
    lv_obj_set_style_bg_opa(reset, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(reset, 22, 0);
    lv_obj_add_event_cb(reset, mseb_reset_cb, LV_EVENT_SHORT_CLICKED, NULL);
    lv_obj_t * rl = lv_label_create(reset);
    lv_label_set_text(rl, TR("恢复中性"));
    set_font(rl, g_font_14);
    lv_obj_set_style_text_color(rl, lv_color_hex(LIGHT_INK), 0);
    lv_obj_center(rl);
    ui_obj(lower, 0, 662, 1, 40);
    mseb_update_toggle();
    mseb_apply_expanded(g_cfg.mseb_enabled);
}

void shelf_fx_ui_reset(void)
{
    memset(g_fx_state, 0, sizeof(g_fx_state));
    memset(g_fx_knob, 0, sizeof(g_fx_knob));
    memset(g_fx_detail, 0, sizeof(g_fx_detail));
    memset(g_fx_detail_body, 0, sizeof(g_fx_detail_body));
    memset(g_fx_note, 0, sizeof(g_fx_note));
    g_fx_anim_note = NULL;
    memset(g_fx_detail_target, 0, sizeof(g_fx_detail_target));
    memset(g_fx_slider, 0, sizeof(g_fx_slider));
    memset(g_fx_value, 0, sizeof(g_fx_value));
    memset(g_fx_mode_pills, 0, sizeof(g_fx_mode_pills));
    memset(g_fx_angle_pills, 0, sizeof(g_fx_angle_pills));
    g_peq_switch = NULL;
    g_peq_knob = NULL;
    g_peq_lower = NULL;
    g_peq_parent = NULL;
    g_peq_preamp_slider = NULL;
    g_peq_preamp_value = NULL;
    memset(g_peq_band_btns, 0, sizeof(g_peq_band_btns));
    g_peq_band_title = NULL;
    g_peq_type_label = NULL;
    g_peq_freq_slider = NULL;
    g_peq_freq_value = NULL;
    g_peq_gain_slider = NULL;
    g_peq_gain_value = NULL;
    g_peq_q_slider = NULL;
    g_peq_q_value = NULL;
    g_mseb_switch = NULL;
    g_mseb_knob = NULL;
    g_mseb_lower = NULL;
    g_mseb_parent = NULL;
    memset(g_mseb_sliders, 0, sizeof(g_mseb_sliders));
    memset(g_mseb_values, 0, sizeof(g_mseb_values));
    g_fade_parent = NULL;
    g_fade_lower = NULL;
    memset(g_fade_sw_track, 0, sizeof(g_fade_sw_track));
    memset(g_fade_sw_knob, 0, sizeof(g_fade_sw_knob));
    memset(g_fade_sliders, 0, sizeof(g_fade_sliders));
    memset(g_fade_vals, 0, sizeof(g_fade_vals));
    g_syncing = false;
}
