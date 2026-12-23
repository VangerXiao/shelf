#ifndef SHELF_LIGHT_H
#define SHELF_LIGHT_H

#include "shelf.h"
#include "shelf_icon.h"
#include "shelf_ime.h"

/* Shared light surfaces and controls for the 480 x 800 app views. */
#define LIGHT_INK       0x1D1B20
#define LIGHT_MUTED     0x49454F
#define LIGHT_SURFACE   0xF3EDF7
#define LIGHT_FIELD     0xECE6F0
#define LIGHT_SELECTED  0xE8DEF8
#define LIGHT_PRIMARY   0x67508C
#define LIGHT_ROSE      0xFFD5D5
#define LIGHT_ERROR     0xB3261E

static inline void light_surface(lv_obj_t * obj, uint32_t color, int radius)
{
    lv_obj_set_style_bg_color(obj, lv_color_hex(color), 0);
    lv_obj_set_style_bg_opa(obj, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(obj, radius, 0);
}

static inline void light_page(lv_obj_t * parent)
{
    lv_obj_set_style_bg_grad_dir(parent, LV_GRAD_DIR_NONE, 0);
    light_surface(parent, 0xFFFFFF, 0);
}

static inline lv_obj_t * light_title(lv_obj_t * parent, const char * text, int y)
{
    lv_obj_t * label = lv_label_create(parent);
    lv_label_set_text(label, text);
    lv_font_t * font = g_font_48 ? g_font_48 : (g_font_40 ? g_font_40 : g_font_30);
    if (font) lv_obj_set_style_text_font(label, font, 0);
    lv_obj_set_style_text_color(label, lv_color_black(), 0);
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
    lv_obj_set_style_text_color(field, lv_color_hex(LIGHT_INK), 0);
    lv_obj_set_style_text_color(field, lv_color_hex(LIGHT_MUTED), LV_PART_TEXTAREA_PLACEHOLDER);
    lv_obj_set_style_border_width(field, 0, 0);
    lv_obj_set_style_border_color(field, lv_color_hex(LIGHT_PRIMARY), LV_PART_CURSOR);
    lv_obj_set_style_outline_color(field, lv_color_hex(LIGHT_PRIMARY), LV_STATE_FOCUSED);
    lv_obj_set_style_outline_width(field, 2, LV_STATE_FOCUSED);
    lv_obj_clear_flag(field, LV_OBJ_FLAG_GESTURE_BUBBLE);
    shelf_ime_attach(field);
}

static inline lv_obj_t * light_search(lv_obj_t * parent, int y, const char * hint,
                                      int limit, lv_event_cb_t changed)
{
    lv_obj_t * field = lv_textarea_create(parent);
    lv_textarea_set_one_line(field, true);
    lv_textarea_set_placeholder_text(field, hint);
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
