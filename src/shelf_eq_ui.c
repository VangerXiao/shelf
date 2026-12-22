#include "shelf_eq_ui.h"
#include "shelf_app_api.h"
#include "shelf_audio.h"
#include "shelf_eq.h"

#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>

#define EQ_BANDS SHELF_EQ_BANDS

static shelf_eq_config_t g_cfg;
static lv_obj_t * g_preset_label;
static lv_obj_t * g_toggle_label;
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
    if (g_preset_label) lv_label_set_text(g_preset_label, shelf_eq_preset_name(g_cfg.preset));
}

static void update_toggle_label(void)
{
    if (!g_toggle_label) return;
    lv_label_set_text(g_toggle_label, g_cfg.enabled ? "已开启" : "已关闭");
    lv_obj_set_style_text_color(g_toggle_label,
                                lv_color_hex(g_cfg.enabled ? 0x7FB8FF : 0x9AA6B8), 0);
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
    shelf_audio_command("eq %s", g_cfg.enabled ? "on" : "off");
    update_toggle_label();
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
    shelf_audio_command("eq preset %d", next);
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
    shelf_audio_command("eq band %d %d", band, value);
}

static void reset_cb(lv_event_t * e)
{
    (void) e;
    bool enabled = g_cfg.enabled;
    shelf_eq_defaults(&g_cfg);
    g_cfg.enabled = enabled;
    shelf_audio_command("eq reset");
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

static void build_band_column(lv_obj_t * parent, int band, int x)
{
    lv_obj_t * col = ui_obj(parent, x, 292, 42, 330);
    lv_obj_set_style_bg_opa(col, LV_OPA_TRANSP, 0);

    lv_obj_t * s = lv_slider_create(col);
    lv_obj_remove_style_all(s);
    lv_obj_set_pos(s, 6, 0);
    lv_obj_set_size(s, 30, 280);
    lv_slider_set_orientation(s, LV_SLIDER_ORIENTATION_VERTICAL);
    lv_slider_set_range(s, SHELF_EQ_BAND_MIN_DB, SHELF_EQ_BAND_MAX_DB);
    lv_slider_set_value(s, g_cfg.gain_db[band], LV_ANIM_OFF);
    lv_obj_set_style_bg_color(s, lv_color_white(), LV_PART_MAIN);
    lv_obj_set_style_bg_opa(s, 24, LV_PART_MAIN);
    lv_obj_set_style_radius(s, 15, LV_PART_MAIN);
    lv_obj_set_style_bg_color(s, lv_color_hex(0x7FB8FF), LV_PART_INDICATOR);
    lv_obj_set_style_bg_opa(s, LV_OPA_COVER, LV_PART_INDICATOR);
    lv_obj_set_style_radius(s, 15, LV_PART_INDICATOR);
    lv_obj_set_style_bg_color(s, lv_color_white(), LV_PART_KNOB);
    lv_obj_set_style_bg_opa(s, LV_OPA_COVER, LV_PART_KNOB);
    lv_obj_set_style_radius(s, 15, LV_PART_KNOB);
    lv_obj_clear_flag(s, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_add_event_cb(s, band_cb, LV_EVENT_VALUE_CHANGED, (void *) (intptr_t) band);

    lv_obj_t * freq = lv_label_create(col);
    lv_label_set_text(freq, short_frequency(shelf_eq_frequency_hz(band)));
    set_font(freq, g_font_12);
    lv_obj_set_style_text_color(freq, lv_color_hex(0x9AA6B8), 0);
    lv_obj_set_style_text_align(freq, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_pos(freq, 0, 286);
    lv_obj_set_width(freq, 42);

    lv_obj_t * value = lv_label_create(col);
    lv_label_set_text(value, "+0");
    set_font(value, g_font_12);
    lv_obj_set_style_text_color(value, lv_color_hex(0xB9C2D2), 0);
    lv_obj_set_style_text_align(value, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_pos(value, 0, 308);
    lv_obj_set_width(value, 42);

    g_sliders[band] = s;
    g_value_labels[band] = value;
}

static void build_view(lv_obj_t * parent, const shelf_app_t * app)
{
    if (app->icon[0]) {
        char src[640];
        snprintf(src, sizeof(src), "S:%s", app->icon);
        if (access(app->icon, R_OK) == 0) {
            lv_obj_t * icon = lv_image_create(parent);
            lv_image_set_src(icon, src);
            lv_obj_set_pos(icon, 20, 44);
            lv_obj_clear_flag(icon, LV_OBJ_FLAG_CLICKABLE);
        }
    }

    lv_obj_t * title = lv_label_create(parent);
    lv_label_set_text(title, app->name);
    set_font(title, g_font_30);
    lv_obj_set_style_text_color(title, lv_color_white(), 0);
    lv_obj_set_pos(title, 116, 50);

    lv_obj_t * subtitle = lv_label_create(parent);
    lv_label_set_text(subtitle, "十段均衡器 · 单位 dB");
    set_font(subtitle, g_font_14);
    lv_obj_set_style_text_color(subtitle, lv_color_hex(0xB8C0CF), 0);
    lv_obj_set_pos(subtitle, 120, 102);

    lv_obj_t * toggle = ui_obj(parent, 20, 140, 440, 64);
    lv_obj_add_flag(toggle, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(toggle, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_set_style_bg_color(toggle, lv_color_white(), 0);
    lv_obj_set_style_bg_opa(toggle, 10, 0);
    lv_obj_set_style_radius(toggle, 20, 0);
    lv_obj_add_event_cb(toggle, toggle_cb, LV_EVENT_SHORT_CLICKED, NULL);

    lv_obj_t * tlabel = lv_label_create(toggle);
    lv_label_set_text(tlabel, "均衡器");
    set_font(tlabel, g_font_18 ? g_font_18 : g_font_14);
    lv_obj_set_style_text_color(tlabel, lv_color_white(), 0);
    lv_obj_set_pos(tlabel, 16, 19);

    g_toggle_label = lv_label_create(toggle);
    set_font(g_toggle_label, g_font_14);
    lv_obj_align(g_toggle_label, LV_ALIGN_RIGHT_MID, -18, 0);

    lv_obj_t * preset = ui_obj(parent, 20, 212, 440, 64);
    lv_obj_set_style_bg_color(preset, lv_color_white(), 0);
    lv_obj_set_style_bg_opa(preset, 10, 0);
    lv_obj_set_style_radius(preset, 20, 0);

    lv_obj_t * left = ui_obj(preset, 12, 12, 56, 40);
    lv_obj_add_flag(left, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(left, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_set_style_bg_color(left, lv_color_white(), 0);
    lv_obj_set_style_bg_opa(left, 12, 0);
    lv_obj_set_style_radius(left, 12, 0);
    lv_obj_add_event_cb(left, preset_arrow_cb, LV_EVENT_SHORT_CLICKED, (void *) &g_arrow_prev);
    lv_obj_t * ltext = lv_label_create(left);
    lv_label_set_text(ltext, "<");
    set_font(ltext, g_font_30);
    lv_obj_set_style_text_color(ltext, lv_color_white(), 0);
    lv_obj_align(ltext, LV_ALIGN_CENTER, 0, 0);

    lv_obj_t * right = ui_obj(preset, 372, 12, 56, 40);
    lv_obj_add_flag(right, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(right, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_set_style_bg_color(right, lv_color_white(), 0);
    lv_obj_set_style_bg_opa(right, 12, 0);
    lv_obj_set_style_radius(right, 12, 0);
    lv_obj_add_event_cb(right, preset_arrow_cb, LV_EVENT_SHORT_CLICKED, (void *) &g_arrow_next);
    lv_obj_t * rtext = lv_label_create(right);
    lv_label_set_text(rtext, ">");
    set_font(rtext, g_font_30);
    lv_obj_set_style_text_color(rtext, lv_color_white(), 0);
    lv_obj_align(rtext, LV_ALIGN_CENTER, 0, 0);

    lv_obj_t * plabel = lv_label_create(preset);
    lv_label_set_text(plabel, "预设");
    set_font(plabel, g_font_12);
    lv_obj_set_style_text_color(plabel, lv_color_hex(0x9AA6B8), 0);
    lv_obj_set_pos(plabel, 84, 9);

    g_preset_label = lv_label_create(preset);
    set_font(g_preset_label, g_font_18 ? g_font_18 : g_font_14);
    lv_obj_set_style_text_color(g_preset_label, lv_color_white(), 0);
    lv_obj_set_pos(g_preset_label, 84, 27);

    for (int i = 0; i < EQ_BANDS; i++)
        build_band_column(parent, i, 30 + i * 42);

    lv_obj_t * reset = ui_obj(parent, 160, 652, 160, 44);
    lv_obj_add_flag(reset, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(reset, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_set_style_bg_color(reset, lv_color_white(), 0);
    lv_obj_set_style_bg_opa(reset, 14, 0);
    lv_obj_set_style_radius(reset, 22, 0);
    lv_obj_add_event_cb(reset, reset_cb, LV_EVENT_SHORT_CLICKED, NULL);

    lv_obj_t * rlabel = lv_label_create(reset);
    lv_label_set_text(rlabel, "恢复平直");
    set_font(rlabel, g_font_14);
    lv_obj_set_style_text_color(rlabel, lv_color_hex(0xD8E0EE), 0);
    lv_obj_align(rlabel, LV_ALIGN_CENTER, 0, 0);
}

void shelf_eq_ui_build(lv_obj_t * parent, const shelf_app_t * app)
{
    shelf_eq_ui_reset();
    shelf_eq_defaults(&g_cfg);
    shelf_eq_load(SHELFD_EQ, &g_cfg);
    build_view(parent, app);
    apply_config_to_widgets();
}

void shelf_eq_ui_reset(void)
{
    g_preset_label = NULL;
    g_toggle_label = NULL;
    g_syncing = false;
    memset(g_sliders, 0, sizeof(g_sliders));
    memset(g_value_labels, 0, sizeof(g_value_labels));
}

static void app_eq_create(lv_obj_t * parent, const shelf_app_t * app)
{
    shelf_eq_ui_build(parent, app);
}

static const shelf_app_ops_t g_eq_app_ops = {
    .id = "eq",
    .create = app_eq_create,
    .destroy = shelf_eq_ui_reset,
};
SHELF_APP_REGISTER(g_eq_app_ops);
