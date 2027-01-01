#include "shelf_light.h"
#include "shelf_eq_ui.h"
#include "shelf_audioc.h"
#include "shelf_eq.h"
#include "shelf_icon.h"

#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>

#define EQ_BANDS SHELF_EQ_BANDS

static shelf_eq_config_t g_cfg;
static lv_obj_t * g_preset_label;
static lv_obj_t * g_eq_switch;
static lv_obj_t * g_eq_knob;
static lv_obj_t * g_eq_lower;
static lv_obj_t * g_eq_parent;
static lv_obj_t * g_sliders[EQ_BANDS];
static lv_obj_t * g_value_labels[EQ_BANDS];
static bool g_syncing;
static const int g_arrow_prev = -1;
static const int g_arrow_next = 1;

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

static void update_value_label(int band)
{
    if (!g_value_labels[band]) return;
    char text[16];
    snprintf(text, sizeof(text), "%+d", g_cfg.gain_db[band]);
    lv_label_set_text(g_value_labels[band], text);
}

static void update_preset_label(void)
{
    if (g_preset_label) lv_label_set_text(g_preset_label, TR(shelf_eq_preset_name(g_cfg.preset)));
}

static void update_toggle_label(void)
{
    if (g_eq_switch) {
        lv_obj_set_style_bg_color(g_eq_switch,
                                  lv_color_hex(g_cfg.enabled ? LIGHT_PRIMARY : LIGHT_SWITCH_OFF), 0);
        lv_obj_set_style_bg_opa(g_eq_switch, LV_OPA_COVER, 0);
    }
    if (g_eq_knob) lv_obj_set_x(g_eq_knob, g_cfg.enabled ? 23 : 3);
}

static void eq_apply_expanded(bool expanded)
{
    if (g_eq_lower) {
        if (expanded) lv_obj_remove_flag(g_eq_lower, LV_OBJ_FLAG_HIDDEN);
        else lv_obj_add_flag(g_eq_lower, LV_OBJ_FLAG_HIDDEN);
    }
    if (g_eq_parent) {
        lv_obj_set_height(g_eq_parent, expanded ? 900 : 230);
        lv_obj_t * scroll = lv_obj_get_parent(g_eq_parent);
        if (scroll) lv_obj_update_layout(scroll);
    }
}

static void apply_config_to_widgets(void)
{
    g_syncing = true;
    for (int i = 0; i < EQ_BANDS; i++) {
        if (g_sliders[i])
            lv_slider_set_value(g_sliders[i], g_cfg.gain_db[i], LV_ANIM_OFF);
        update_value_label(i);
    }
    g_syncing = false;
    update_preset_label();
    update_toggle_label();
}

static void toggle_cb(lv_event_t * e)
{
    (void) e;
    g_cfg.enabled = !g_cfg.enabled;
    if (g_cfg.enabled) {
        g_cfg.tone_mode = SHELF_TONE_GRAPHIC;
        shelf_audioc_command("peq off");
        shelf_audioc_command("mseb off");
        shelf_audioc_command("tone mode graphic");
        shelf_audioc_command("eq on");
    } else {
        shelf_audioc_command("eq off");
    }
    update_toggle_label();
    eq_apply_expanded(g_cfg.enabled);
}

static void preset_arrow_cb(lv_event_t * e)
{
    const int * dir = (const int *) lv_event_get_user_data(e);
    if (!dir) return;
    int count = shelf_eq_preset_count();
    int next;
    if (g_cfg.preset < 0) next = *dir > 0 ? 0 : count - 1;
    else next = (g_cfg.preset + *dir + count) % count;
    shelf_eq_set_preset(&g_cfg, next);
    shelf_audioc_command("eq preset %d", next);
    apply_config_to_widgets();
}

static void band_cb(lv_event_t * e)
{
    if (g_syncing) return;
    int band = (int) (intptr_t) lv_event_get_user_data(e);
    if (band < 0 || band >= EQ_BANDS || !g_sliders[band]) return;
    int value = (int) lv_slider_get_value(g_sliders[band]);
    g_cfg.gain_db[band] = value;
    g_cfg.preset = -1;
    update_value_label(band);
    update_preset_label();
    shelf_audioc_command("eq band %d %d", band, value);
}

static void reset_cb(lv_event_t * e)
{
    (void) e;
    bool enabled = g_cfg.enabled;
    shelf_eq_defaults(&g_cfg);
    g_cfg.enabled = enabled;
    shelf_audioc_command("eq reset");
    apply_config_to_widgets();
}

static const char * short_frequency(int hz)
{
    switch (hz) {
    case 31: return "31";
    case 62: return "62";
    case 125: return "125";
    case 250: return "250";
    case 500: return "500";
    case 1000: return "1k";
    case 2000: return "2k";
    case 4000: return "4k";
    case 8000: return "8k";
    case 16000: return "16k";
    default: return "";
    }
}

static void build_band_column(lv_obj_t * parent, int band, int x, int y)
{
    lv_obj_t * col = ui_obj(parent, x, y, 42, 330);
    lv_obj_set_style_bg_opa(col, LV_OPA_TRANSP, 0);

    lv_obj_t * s = lv_slider_create(col);
    lv_obj_remove_style_all(s);
    lv_obj_set_pos(s, 6, 0);
    lv_obj_set_size(s, 30, 280);
    lv_slider_set_orientation(s, LV_SLIDER_ORIENTATION_VERTICAL);
    lv_slider_set_range(s, SHELF_EQ_BAND_MIN_DB, SHELF_EQ_BAND_MAX_DB);
    lv_slider_set_value(s, g_cfg.gain_db[band], LV_ANIM_OFF);
    lv_obj_set_style_bg_color(s, lv_color_hex(LIGHT_PRIMARY), LV_PART_MAIN);
    lv_obj_set_style_bg_opa(s, 24, LV_PART_MAIN);
    lv_obj_set_style_radius(s, 15, LV_PART_MAIN);
    lv_obj_set_style_bg_color(s, lv_color_hex(LIGHT_PRIMARY), LV_PART_INDICATOR);
    lv_obj_set_style_bg_opa(s, LV_OPA_COVER, LV_PART_INDICATOR);
    lv_obj_set_style_radius(s, 15, LV_PART_INDICATOR);
    lv_obj_set_style_bg_color(s, lv_color_white(), LV_PART_KNOB);
    lv_obj_set_style_bg_opa(s, LV_OPA_COVER, LV_PART_KNOB);
    lv_obj_set_style_radius(s, 15, LV_PART_KNOB);
    lv_obj_set_style_border_width(s, 1, LV_PART_KNOB);
    lv_obj_set_style_border_color(s, lv_color_hex(0xB5ACC8), LV_PART_KNOB);
    lv_obj_set_style_border_opa(s, 175, LV_PART_KNOB);
    lv_obj_clear_flag(s, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_add_event_cb(s, band_cb, LV_EVENT_VALUE_CHANGED, (void *) (intptr_t) band);

    lv_obj_t * freq = lv_label_create(col);
    lv_label_set_text(freq, short_frequency(shelf_eq_frequency_hz(band)));
    set_font(freq, g_font_12);
    lv_obj_set_style_text_color(freq, lv_color_hex(LIGHT_MUTED), 0);
    lv_obj_set_style_text_align(freq, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_pos(freq, 0, 286);
    lv_obj_set_width(freq, 42);

    lv_obj_t * value = lv_label_create(col);
    lv_label_set_text(value, "+0");
    set_font(value, g_font_12);
    lv_obj_set_style_text_color(value, lv_color_hex(LIGHT_MUTED), 0);
    lv_obj_set_style_text_align(value, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_pos(value, 0, 308);
    lv_obj_set_width(value, 42);

    g_sliders[band] = s;
    g_value_labels[band] = value;
}

static void build_panel(lv_obj_t * parent)
{
    lv_obj_t * toggle = ui_obj(parent, 22, 140, 436, 77);
    lv_obj_add_flag(toggle, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(toggle, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_set_style_bg_color(toggle, lv_color_hex(LIGHT_CARD), 0);
    lv_obj_set_style_bg_opa(toggle, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(toggle, 24, 0);
    lv_obj_add_event_cb(toggle, toggle_cb, LV_EVENT_SHORT_CLICKED, NULL);

    lv_obj_t * tlabel = lv_label_create(toggle);
    lv_label_set_text(tlabel, TR("均衡器"));
    set_font(tlabel, g_font_24 ? g_font_24 : g_font_18);
    lv_obj_set_style_text_color(tlabel, lv_color_hex(LIGHT_INK), 0);
    lv_obj_set_pos(tlabel, 18, 20);

    g_eq_switch = ui_obj(toggle, 360, 22, 52, 32);
    lv_obj_clear_flag(g_eq_switch, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_radius(g_eq_switch, 16, 0);
    lv_obj_set_style_bg_opa(g_eq_switch, LV_OPA_COVER, 0);
    g_eq_knob = ui_obj(g_eq_switch, 3, 3, 26, 26);
    lv_obj_clear_flag(g_eq_knob, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_radius(g_eq_knob, 13, 0);
    lv_obj_set_style_bg_color(g_eq_knob, lv_color_white(), 0);
    lv_obj_set_style_bg_opa(g_eq_knob, LV_OPA_COVER, 0);
    lv_obj_set_style_shadow_width(g_eq_knob, 6, 0);
    lv_obj_set_style_shadow_color(g_eq_knob, lv_color_hex(LIGHT_INK), 0);
    lv_obj_set_style_shadow_opa(g_eq_knob, 30, 0);

    lv_obj_t * lower = ui_obj(parent, 0, 230, SHELF_W, 560);
    g_eq_lower = lower;
    g_eq_parent = parent;

    lv_obj_t * preset = ui_obj(lower, 22, 0, 436, 64);
    lv_obj_set_style_bg_color(preset, lv_color_hex(LIGHT_CARD), 0);
    lv_obj_set_style_bg_opa(preset, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(preset, 24, 0);

    lv_obj_t * left = ui_obj(preset, 8, 8, 48, 48);
    lv_obj_add_flag(left, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(left, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_set_style_bg_color(left, lv_color_hex(LIGHT_SURFACE), 0);
    lv_obj_set_style_bg_opa(left, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_opa(left, 24, LV_PART_MAIN | LV_STATE_PRESSED);
    lv_obj_set_style_radius(left, 24, 0);
    lv_obj_add_event_cb(left, preset_arrow_cb, LV_EVENT_SHORT_CLICKED, (void *) &g_arrow_prev);
    light_icon(left, "chevron_left", 12, 12, 24);

    lv_obj_t * right = ui_obj(preset, 376, 8, 48, 48);
    lv_obj_add_flag(right, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(right, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_set_style_bg_color(right, lv_color_hex(LIGHT_SURFACE), 0);
    lv_obj_set_style_bg_opa(right, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_opa(right, 24, LV_PART_MAIN | LV_STATE_PRESSED);
    lv_obj_set_style_radius(right, 24, 0);
    lv_obj_add_event_cb(right, preset_arrow_cb, LV_EVENT_SHORT_CLICKED, (void *) &g_arrow_next);
    light_icon(right, "chevron_right", 12, 12, 24);

    lv_obj_t * plabel = lv_label_create(preset);
    lv_label_set_text(plabel, TR("预设"));
    set_font(plabel, g_font_12);
    lv_obj_set_style_text_color(plabel, lv_color_hex(LIGHT_MUTED), 0);
    lv_obj_set_pos(plabel, 84, 9);

    g_preset_label = lv_label_create(preset);
    set_font(g_preset_label, g_font_18 ? g_font_18 : g_font_14);
    lv_obj_set_style_text_color(g_preset_label, lv_color_hex(LIGHT_INK), 0);
    lv_obj_set_pos(g_preset_label, 84, 27);

    for (int i = 0; i < EQ_BANDS; i++)
        build_band_column(lower, i, 30 + i * 42, 80);

    lv_obj_t * reset = ui_obj(lower, 160, 440, 160, 44);
    lv_obj_add_flag(reset, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(reset, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_set_style_bg_color(reset, lv_color_hex(LIGHT_SURFACE), 0);
    lv_obj_set_style_bg_opa(reset, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(reset, 22, 0);
    lv_obj_add_event_cb(reset, reset_cb, LV_EVENT_SHORT_CLICKED, NULL);

    lv_obj_t * rlabel = lv_label_create(reset);
    lv_label_set_text(rlabel, TR("恢复平直"));
    set_font(rlabel, g_font_14);
    lv_obj_set_style_text_color(rlabel, lv_color_hex(LIGHT_INK), 0);
    lv_obj_align(rlabel, LV_ALIGN_CENTER, 0, 0);
    ui_obj(lower, 0, 510, 1, 40);
    eq_apply_expanded(g_cfg.enabled);
}

void shelf_eq_ui_build_panel(lv_obj_t * parent)
{
    shelf_eq_ui_reset();
    shelf_eq_defaults(&g_cfg);
    shelf_eq_load(SHELF_AUDIOD_EQ, &g_cfg);
    if (g_cfg.tone_mode != SHELF_TONE_GRAPHIC) g_cfg.enabled = false;
    build_panel(parent);
    apply_config_to_widgets();
}

void shelf_eq_ui_reset(void)
{
    g_preset_label = NULL;
    g_eq_switch = NULL;
    g_eq_knob = NULL;
    g_eq_lower = NULL;
    g_eq_parent = NULL;
    g_syncing = false;
    memset(g_sliders, 0, sizeof(g_sliders));
    memset(g_value_labels, 0, sizeof(g_value_labels));
}
