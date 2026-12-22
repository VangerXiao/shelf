#include "shelf_app_api.h"
#include "shelf_audio.h"
#include "shelf_audioc.h"
#include "shelf_eq_ui.h"

#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>

enum {
    PAGE_ROOT = 0,
    PAGE_EQ,
    PAGE_AUDIO,
    PAGE_PLAY,
};

static const char * const g_rgain_keys[] = {"off", "track", "album"};
static const char * const g_rgain_titles[] = {"关闭", "按单曲增益", "按专辑增益"};
static const char * const g_rgain_subs[] = {
    "不调整音量，保持文件原始电平",
    "使用每首曲目的 ReplayGain 音轨增益",
    "使用 ReplayGain 专辑增益（整张专辑电平一致）",
};

static const shelf_app_t * g_app;
static lv_obj_t * g_root;
static lv_obj_t * g_volume_slider;
static lv_obj_t * g_volume_value;
static lv_obj_t * g_rgain_rows[3];
static lv_obj_t * g_rgain_marks[3];
static int g_page = PAGE_ROOT;
static int g_pending_page = -1;

static void build_root_page(void);
static void build_eq_page(void);
static void build_audio_page(void);
static void build_play_page(void);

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

static void switch_page_async(void * user_data)
{
    (void) user_data;
    if (!g_root || g_pending_page < 0) return;
    int page = g_pending_page;
    g_pending_page = -1;
    if (page == g_page) return;

    g_page = page;
    shelf_eq_ui_reset();
    lv_obj_clean(g_root);
    g_volume_slider = NULL;
    g_volume_value = NULL;
    for (int i = 0; i < 3; i++) {
        g_rgain_rows[i] = NULL;
        g_rgain_marks[i] = NULL;
    }

    if (g_page == PAGE_EQ) build_eq_page();
    else if (g_page == PAGE_AUDIO) build_audio_page();
    else if (g_page == PAGE_PLAY) build_play_page();
    else build_root_page();
}

static void request_page(int page)
{
    if (!g_root || page == g_page) return;
    g_pending_page = page;
    lv_async_call(switch_page_async, NULL);
}

static void back_cb(lv_event_t * e)
{
    (void) e;
    request_page(PAGE_ROOT);
}

static void row_cb(lv_event_t * e)
{
    lv_event_stop_bubbling(e);
    int page = (int) (intptr_t) lv_event_get_user_data(e);
    request_page(page);
}

static void volume_changed_cb(lv_event_t * e)
{
    (void) e;
    if (!g_volume_slider || !g_volume_value) return;
    int v = (int) lv_slider_get_value(g_volume_slider);
    char text[16];
    snprintf(text, sizeof(text), "%d%%", v);
    lv_label_set_text(g_volume_value, text);
    shelf_audioc_command("set_volume %d", v);
}

static void build_header(const char * title_text, const char * subtitle_text,
                         bool back)
{
    int title_x = 116;
    if (back) {
        lv_obj_t * b = ui_obj(g_root, 20, 44, 64, 40);
        lv_obj_add_flag(b, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_clear_flag(b, LV_OBJ_FLAG_GESTURE_BUBBLE);
        lv_obj_set_style_bg_color(b, lv_color_white(), 0);
        lv_obj_set_style_bg_opa(b, 10, 0);
        lv_obj_set_style_radius(b, 12, 0);
        lv_obj_set_style_border_width(b, 0, 0);
        lv_obj_add_event_cb(b, back_cb, LV_EVENT_SHORT_CLICKED, NULL);
        lv_obj_t * arrow = lv_label_create(b);
        lv_label_set_text(arrow, "<");
        set_font(arrow, g_font_30);
        lv_obj_set_style_text_color(arrow, lv_color_white(), 0);
        lv_obj_center(arrow);
        title_x = 98;
    } else if (g_app && g_app->icon[0] && access(g_app->icon, R_OK) == 0) {
        char src[640];
        snprintf(src, sizeof(src), "S:%s", g_app->icon);
        lv_obj_t * icon = lv_image_create(g_root);
        lv_image_set_src(icon, src);
        lv_obj_set_pos(icon, 20, 44);
        lv_obj_clear_flag(icon, LV_OBJ_FLAG_CLICKABLE);
    }

    lv_obj_t * title = lv_label_create(g_root);
    lv_label_set_text(title, title_text);
    set_font(title, g_font_30);
    lv_obj_set_style_text_color(title, lv_color_white(), 0);
    lv_obj_set_pos(title, title_x, 50);

    lv_obj_t * subtitle = lv_label_create(g_root);
    lv_label_set_text(subtitle, subtitle_text);
    set_font(subtitle, g_font_14);
    lv_obj_set_style_text_color(subtitle, lv_color_hex(0xB8C0CF), 0);
    lv_obj_set_pos(subtitle, title_x + 4, 102);
}

static void build_row(int y, const char * title_text, const char * subtitle_text,
                      int page)
{
    lv_obj_t * row = ui_obj(g_root, 20, y, 440, 92);
    lv_obj_add_flag(row, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(row, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_set_style_bg_color(row, lv_color_white(), 0);
    lv_obj_set_style_bg_opa(row, 8, 0);
    lv_obj_set_style_radius(row, 20, 0);
    lv_obj_add_event_cb(row, row_cb, LV_EVENT_SHORT_CLICKED,
                        (void *) (intptr_t) page);

    lv_obj_t * title = lv_label_create(row);
    lv_label_set_text(title, title_text);
    set_font(title, g_font_18 ? g_font_18 : g_font_14);
    lv_obj_set_style_text_color(title, lv_color_white(), 0);
    lv_obj_set_pos(title, 24, 17);

    lv_obj_t * subtitle = lv_label_create(row);
    lv_label_set_text(subtitle, subtitle_text);
    set_font(subtitle, g_font_12);
    lv_obj_set_style_text_color(subtitle, lv_color_hex(0x9AA6B8), 0);
    lv_obj_set_pos(subtitle, 24, 52);

    lv_obj_t * chevron = lv_label_create(row);
    lv_label_set_text(chevron, ">");
    set_font(chevron, g_font_30);
    lv_obj_set_style_text_color(chevron, lv_color_hex(0x9AA6B8), 0);
    lv_obj_set_pos(chevron, 392, 27);
}

static void build_root_page(void)
{
    build_header("设置", "系统与音频", false);
    build_row(150, "音效", "全局均衡器 · 影响所有播放源", PAGE_EQ);
    build_row(252, "音频输出", "系统音量与输出路由", PAGE_AUDIO);
    build_row(354, "播放", "ReplayGain 音量平衡", PAGE_PLAY);
}

static void build_eq_page(void)
{
    build_header("音效", "全局十段均衡器 · 单位 dB", true);
    shelf_eq_ui_build_panel(g_root);
}

static void build_audio_page(void)
{
    build_header("音频输出", "系统音量与输出路由", true);

    int volume = 60;
    shelf_audioc_state_t state;
    if (shelf_audioc_read_state(&state) &&
        state.volume >= 0 && state.volume <= 100)
        volume = state.volume;

    lv_obj_t * label = lv_label_create(g_root);
    lv_label_set_text(label, "系统音量");
    set_font(label, g_font_18 ? g_font_18 : g_font_14);
    lv_obj_set_style_text_color(label, lv_color_white(), 0);
    lv_obj_set_pos(label, 30, 150);

    g_volume_value = lv_label_create(g_root);
    char text[16];
    snprintf(text, sizeof(text), "%d%%", volume);
    lv_label_set_text(g_volume_value, text);
    set_font(g_volume_value, g_font_18 ? g_font_18 : g_font_14);
    lv_obj_set_style_text_color(g_volume_value, lv_color_hex(0x7FB8FF), 0);
    lv_obj_set_style_text_align(g_volume_value, LV_TEXT_ALIGN_RIGHT, 0);
    lv_obj_set_pos(g_volume_value, 360, 150);
    lv_obj_set_width(g_volume_value, 90);

    g_volume_slider = lv_slider_create(g_root);
    lv_obj_remove_style_all(g_volume_slider);
    lv_obj_set_pos(g_volume_slider, 30, 196);
    lv_obj_set_size(g_volume_slider, 420, 32);
    lv_slider_set_range(g_volume_slider, 0, 100);
    lv_slider_set_value(g_volume_slider, volume, LV_ANIM_OFF);
    lv_obj_set_style_bg_color(g_volume_slider, lv_color_white(), LV_PART_MAIN);
    lv_obj_set_style_bg_opa(g_volume_slider, 24, LV_PART_MAIN);
    lv_obj_set_style_radius(g_volume_slider, 15, LV_PART_MAIN);
    lv_obj_set_style_bg_color(g_volume_slider, lv_color_hex(0x7FB8FF),
                              LV_PART_INDICATOR);
    lv_obj_set_style_bg_opa(g_volume_slider, LV_OPA_COVER, LV_PART_INDICATOR);
    lv_obj_set_style_radius(g_volume_slider, 15, LV_PART_INDICATOR);
    lv_obj_set_style_bg_color(g_volume_slider, lv_color_white(), LV_PART_KNOB);
    lv_obj_set_style_bg_opa(g_volume_slider, LV_OPA_COVER, LV_PART_KNOB);
    lv_obj_set_style_radius(g_volume_slider, 15, LV_PART_KNOB);
    lv_obj_clear_flag(g_volume_slider, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_add_event_cb(g_volume_slider, volume_changed_cb,
                        LV_EVENT_VALUE_CHANGED, NULL);

    lv_obj_t * hint = lv_label_create(g_root);
    lv_label_set_text(hint, "全局音量 · 影响音乐和后续接入的应用");
    set_font(hint, g_font_12);
    lv_obj_set_style_text_color(hint, lv_color_hex(0x9AA6B8), 0);
    lv_obj_set_pos(hint, 30, 246);
}

static void rgain_apply_marks(int sel)
{
    for (int i = 0; i < 3; i++) {
        if (g_rgain_rows[i])
            lv_obj_set_style_bg_opa(g_rgain_rows[i], i == sel ? 20 : 8, 0);
        if (g_rgain_marks[i])
            lv_obj_set_style_text_opa(g_rgain_marks[i], i == sel ? LV_OPA_COVER : LV_OPA_TRANSP, 0);
    }
}

static void rgain_cb(lv_event_t * e)
{
    int idx = (int) (intptr_t) lv_event_get_user_data(e);
    if (idx < 0 || idx > 2) return;
    shelf_audio_command("rgain %s", g_rgain_keys[idx]);
    rgain_apply_marks(idx);
}

static void build_play_page(void)
{
    build_header("播放", "ReplayGain 音量平衡", true);

    lv_obj_t * desc = lv_label_create(g_root);
    lv_label_set_text(desc, "按文件标签自动调整播放音量");
    set_font(desc, g_font_12);
    lv_obj_set_style_text_color(desc, lv_color_hex(0x9AA6B8), 0);
    lv_obj_set_pos(desc, 30, 138);

    int sel = 0;
    shelf_audio_state_t st;
    if (shelf_audio_read_state(&st)) {
        for (int i = 0; i < 3; i++)
            if (strcmp(st.rgain, g_rgain_keys[i]) == 0) sel = i;
    }

    for (int i = 0; i < 3; i++) {
        lv_obj_t * row = ui_obj(g_root, 20, 174 + i * 96, 440, 82);
        lv_obj_add_flag(row, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_clear_flag(row, LV_OBJ_FLAG_GESTURE_BUBBLE);
        lv_obj_set_style_bg_color(row, lv_color_white(), 0);
        lv_obj_set_style_bg_opa(row, i == sel ? 20 : 8, 0);
        lv_obj_set_style_radius(row, 20, 0);
        lv_obj_add_event_cb(row, rgain_cb, LV_EVENT_SHORT_CLICKED,
                            (void *) (intptr_t) i);
        g_rgain_rows[i] = row;

        lv_obj_t * title = lv_label_create(row);
        lv_label_set_text(title, g_rgain_titles[i]);
        set_font(title, g_font_18 ? g_font_18 : g_font_14);
        lv_obj_set_style_text_color(title, lv_color_white(), 0);
        lv_obj_set_pos(title, 22, 12);

        lv_obj_t * sub = lv_label_create(row);
        lv_label_set_text(sub, g_rgain_subs[i]);
        set_font(sub, g_font_12);
        lv_obj_set_style_text_color(sub, lv_color_hex(0x9AA6B8), 0);
        lv_label_set_long_mode(sub, LV_LABEL_LONG_MODE_DOTS);
        lv_obj_set_pos(sub, 22, 46);
        lv_obj_set_size(sub, 350, 18);

        lv_obj_t * mark = lv_label_create(row);
        lv_label_set_text(mark, "已选");
        set_font(mark, g_font_12);
        lv_obj_set_style_text_color(mark, lv_color_hex(0x7FB8FF), 0);
        lv_obj_set_style_text_opa(mark, i == sel ? LV_OPA_COVER : LV_OPA_TRANSP, 0);
        lv_obj_set_pos(mark, 386, 32);
        g_rgain_marks[i] = mark;
    }
}

static void app_settings_create(lv_obj_t * parent, const shelf_app_t * app)
{
    g_app = app;
    g_page = PAGE_ROOT;
    g_pending_page = -1;
    g_volume_slider = NULL;
    g_volume_value = NULL;
    for (int i = 0; i < 3; i++) {
        g_rgain_rows[i] = NULL;
        g_rgain_marks[i] = NULL;
    }

    g_root = lv_obj_create(parent);
    lv_obj_remove_style_all(g_root);
    lv_obj_set_pos(g_root, 0, 0);
    lv_obj_set_size(g_root, SHELF_W, SHELF_H);
    lv_obj_clear_flag(g_root, LV_OBJ_FLAG_SCROLLABLE);
    build_root_page();
}

static void app_settings_destroy(void)
{
    if (g_pending_page >= 0) {
        lv_async_call_cancel(switch_page_async, NULL);
        g_pending_page = -1;
    }
    shelf_eq_ui_reset();
    g_root = NULL;
    g_volume_slider = NULL;
    g_volume_value = NULL;
    for (int i = 0; i < 3; i++) {
        g_rgain_rows[i] = NULL;
        g_rgain_marks[i] = NULL;
    }
    g_app = NULL;
}

static const shelf_app_ops_t g_settings_ops = {
    .id = "settings",
    .create = app_settings_create,
    .destroy = app_settings_destroy,
};
SHELF_APP_REGISTER(g_settings_ops);
