#ifndef SHELF_LIGHT_H
#define SHELF_LIGHT_H

#include "shelf.h"
#include "shelf_i18n.h"
#include "shelf_icon.h"
#include "shelf_ime.h"
#include "shelf_ui_config.h"

/* Dynamic Material 3 Light / Dark theme palette shared across all 480x800 views.
 * Dark mode uses an obsidian-plum M3 surface ramp (#141218 -> #1D1B22 -> #24212B)
 * with a rich luminous lavender primary (#8E74D1) that achieves strong contrast
 * BOTH on dark cards AND behind white button text/knobs. */
static inline bool shelf_theme_is_dark(void)
{
    return shelf_ui_dark_mode();
}

#define LIGHT_BG         (shelf_theme_is_dark() ? 0x141218u : 0xFFFFFFu)
#define LIGHT_CARD       (shelf_theme_is_dark() ? 0x1D1B22u : 0xFAF9FCu)
#define LIGHT_INK        (shelf_theme_is_dark() ? 0xE8E2ECu : 0x1D1B20u)
#define LIGHT_MUTED      (shelf_theme_is_dark() ? 0xAEA7B8u : 0x49454Fu)
#define LIGHT_SURFACE    (shelf_theme_is_dark() ? 0x24212Bu : 0xF3EDF7u)
#define LIGHT_FIELD      (shelf_theme_is_dark() ? 0x2B2734u : 0xECE6F0u)
#define LIGHT_SELECTED   (shelf_theme_is_dark() ? 0x3E3254u : 0xE8DEF8u)
#define LIGHT_PRIMARY    (shelf_theme_is_dark() ? 0x8E74D1u : 0x67508Cu)
#define LIGHT_ACCENT     (shelf_theme_is_dark() ? 0xCBB6FFu : 0x6750A4u)
#define LIGHT_ROSE       (0xFFD5D5u) /* Soft rose pill on dark album-art cards */
#define LIGHT_ERROR      (shelf_theme_is_dark() ? 0xF28B82u : 0xB3261Eu)
#define LIGHT_BORDER     (shelf_theme_is_dark() ? 0x363140u : 0xE6E0F0u)
#define LIGHT_SWITCH_OFF (shelf_theme_is_dark() ? 0x3B3646u : 0xE6E0ECu)

/* Map common legacy M3 Light hex literals into cohesive M3 Dark surfaces when
 * Dark Mode is enabled, so every existing card/pill/sheet adapts cleanly. */
static inline uint32_t shelf_theme_surface_color(uint32_t color)
{
    if (!shelf_theme_is_dark()) return color;
    switch (color) {
    case 0xFFFFFFu: return 0x141218u;
    case 0xFAF9FCu:
    case 0xFAF8FDu:
    case 0xF9F7FCu:
    case 0xF8F6FCu: return 0x1D1B22u;
    case 0xF6F2FAu:
    case 0xF5F1FAu:
    case 0xF4F0FAu:
    case 0xF3EFF8u:
    case 0xF3EDF7u:
    case 0xF2EEF9u:
    case 0xEFEBF8u: return 0x24212Bu;
    case 0xEFEAF6u:
    case 0xEFEAF8u:
    case 0xEFEBF7u:
    case 0xECE6F0u:
    case 0xEAE4F3u:
    case 0xE7E1F0u: return 0x2D2938u;
    case 0xF3EDFAu:
    case 0xF1EAFAu:
    case 0xE8DEF8u:
    case 0xEADDFFu: return 0x3E3254u;
    case 0xFCE8E6u:
    case 0xFCEEEEu:
    case 0xF5E4E8u:
    case 0xFBE9EBu: return 0x4A2226u;
    case 0xD2F4EAu: return 0x163D34u;
    case 0xDAD4E2u:
    case 0xE6E0ECu:
    case 0xE0DAE9u:
    case 0xD6CEE4u: return 0x3B3646u;
    case 0x6750A4u:
    case 0x67508Cu: return 0x8E74D1u;
    default:        return color;
    }
}

static inline uint32_t shelf_theme_text_color(uint32_t color)
{
    if (!shelf_theme_is_dark()) return color;
    switch (color) {
    case 0x000000u:
    case 0x1C1B1Fu:
    case 0x1D1B20u:
    case 0x222028u:
    case 0x2B1E4Eu: return 0xE8E2ECu;
    case 0x49454Fu:
    case 0x5E5A68u:
    case 0x625B71u:
    case 0x6E6A78u:
    case 0x746F80u:
    case 0x7A7487u:
    case 0x888296u: return 0xAEA7B8u;
    case 0x6750A4u:
    case 0x67508Cu:
    case 0x4F378Bu:
    case 0x5E4B8Au: return 0xCBB6FFu;
    case 0xB3261Eu:
    case 0xDC362Eu: return 0xF28B82u;
    case 0x0B5D4Bu: return 0x7AD9C0u;
    default:        return color;
    }
}

static inline void light_surface(lv_obj_t * obj, uint32_t color, int radius)
{
    lv_obj_set_style_bg_color(obj, lv_color_hex(shelf_theme_surface_color(color)), 0);
    lv_obj_set_style_bg_opa(obj, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(obj, radius, 0);
}

static inline void light_page(lv_obj_t * parent)
{
    lv_obj_set_style_bg_grad_dir(parent, LV_GRAD_DIR_NONE, 0);
    light_surface(parent, 0xFFFFFFu, 0);
}

static inline lv_obj_t * light_title(lv_obj_t * parent, const char * text, int y)
{
    lv_obj_t * label = lv_label_create(parent);
    lv_label_set_text(label, shelf_tr(text));
    lv_font_t * font = g_font_48 ? g_font_48 : (g_font_40 ? g_font_40 : g_font_30);
    if (font) lv_obj_set_style_text_font(label, font, 0);
    lv_obj_set_style_text_color(label, lv_color_hex(LIGHT_INK), 0);
    lv_obj_set_pos(label, 28, y);
    return label;
}

static inline lv_obj_t * light_icon(lv_obj_t * parent, const char * name, int x, int y, int size)
{
    lv_obj_t * icon = shelf_icon_create(parent, name, x, y, size);
    lv_obj_set_style_image_recolor(icon, lv_color_hex(LIGHT_MUTED), 0);
    lv_obj_set_style_image_recolor_opa(icon, LV_OPA_COVER, 0);
    return icon;
}

static inline void light_input(lv_obj_t * field, int radius)
{
    light_surface(field, LIGHT_FIELD, radius);
    lv_obj_set_style_clip_corner(field, true, 0);
    lv_obj_set_style_text_color(field, lv_color_hex(LIGHT_INK), 0);
    lv_obj_set_style_text_color(field, lv_color_hex(LIGHT_MUTED), LV_PART_TEXTAREA_PLACEHOLDER);
    lv_obj_set_style_border_width(field, 0, 0);
    lv_obj_set_style_border_width(field, 2, LV_STATE_FOCUSED);
    lv_obj_set_style_border_color(field, lv_color_hex(LIGHT_PRIMARY), LV_STATE_FOCUSED);
    lv_obj_set_style_border_opa(field, LV_OPA_COVER, LV_STATE_FOCUSED);
    lv_obj_set_style_outline_width(field, 0, 0);
    lv_obj_set_style_outline_width(field, 0, LV_STATE_FOCUSED);
    lv_obj_set_style_shadow_width(field, 0, 0);
    lv_obj_set_style_shadow_width(field, 0, LV_STATE_FOCUSED);
    lv_obj_set_style_border_color(field, lv_color_hex(LIGHT_PRIMARY), LV_PART_CURSOR);
    lv_obj_clear_flag(field, LV_OBJ_FLAG_GESTURE_BUBBLE);
    shelf_ime_attach(field);
}

static inline lv_obj_t * light_search(lv_obj_t * parent, int y, const char * hint,
                                      int limit, lv_event_cb_t changed)
{
    lv_obj_t * field = lv_textarea_create(parent);
    lv_textarea_set_one_line(field, true);
    lv_textarea_set_placeholder_text(field, shelf_tr(hint));
    lv_textarea_set_max_length(field, limit);
    light_input(field, 28);
    if (g_font_18) lv_obj_set_style_text_font(field, g_font_18, 0);
    lv_obj_set_style_pad_hor(field, 54, 0);
    lv_obj_set_style_pad_ver(field, 21, 0);
    lv_obj_set_pos(field, 22, y);
    lv_obj_set_size(field, 436, 66);
    lv_obj_add_event_cb(field, changed, LV_EVENT_VALUE_CHANGED, NULL);
    light_icon(parent, "search", 416, y + 21, 24);
    return field;
}

#endif
