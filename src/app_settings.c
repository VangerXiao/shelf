#include "shelf_app_api.h"
#include "shelf_audio.h"
#include "shelf_audioc.h"
#include "shelf_artist.h"
#include "shelf_eq_ui.h"
#include "shelf_fx_ui.h"
#include "shelf_music_style.h"

#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>

enum {
    PAGE_ROOT = 0,
    PAGE_EQ,
    PAGE_PEQ,
    PAGE_MSEB,
    PAGE_FX,
    PAGE_AUDIO,
    PAGE_PLAY,
    PAGE_ARTIST,
    PAGE_MUSIC_UI,
};

static const char * const g_rgain_keys[] = {"off", "track", "album"};
static const char * const g_rgain_titles[] = {"关闭", "按单曲增益", "按专辑增益"};
static const char * const g_rgain_subs[] = {
    "不调整音量，保持文件原始电平",
    "使用每首曲目的 ReplayGain 音轨增益",
    "使用 ReplayGain 专辑增益（整张专辑电平一致）",
};
static const char * const g_output_keys[] = {"internal", "usb_dac"};
static const char * const g_output_titles[] = {"内置音频", "外接 USB DAC"};

static const shelf_app_t * g_app;
static lv_obj_t * g_root;
static lv_obj_t * g_volume_slider;
static lv_obj_t * g_volume_value;
static lv_obj_t * g_rgain_rows[3];
static lv_obj_t * g_rgain_marks[3];
static lv_obj_t * g_output_rows[2];
static lv_obj_t * g_output_marks[2];
static lv_obj_t * g_output_subs[2];
static lv_obj_t * g_artist_rows[2];
static lv_obj_t * g_artist_marks[2];
static lv_obj_t * g_artist_pills[10];
static lv_obj_t * g_style_rows[3];
static lv_obj_t * g_style_marks[3];
static lv_obj_t * g_set_scroll;
static lv_obj_t * g_set_bg;
static lv_obj_t * g_set_title_big;
static lv_obj_t * g_set_title_small;
static lv_obj_t * g_set_subtitle;
static const unsigned g_artist_pill_bits[10] = {
    SHELF_ARTIST_SEP_SEMICOLON, SHELF_ARTIST_SEP_SLASH, SHELF_ARTIST_SEP_AMPERSAND,
    SHELF_ARTIST_SEP_COMMA, SHELF_ARTIST_SEP_FEAT, SHELF_ARTIST_SEP_VS,
    SHELF_ARTIST_SEP_X, SHELF_ARTIST_SEP_PLUS, SHELF_ARTIST_SEP_WITH,
    SHELF_ARTIST_SEP_AND,
};
static const char * const g_artist_pill_labels[10] = {
    ";", "/", "&", ",", "feat.", "vs.", "x", "+", "with", "and",
};
static uint32_t g_last_refresh;
static int g_page = PAGE_ROOT;
static int g_pending_page = -1;

static void build_root_page(void);
static void build_eq_page(void);
static void build_peq_page(void);
static void build_mseb_page(void);
static void build_fx_page(void);
static void build_audio_page(void);
static void build_play_page(void);
static void build_artist_page(void);
static void build_music_ui_page(void);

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
    shelf_fx_ui_reset();
    lv_obj_clean(g_root);
    g_volume_slider = NULL;
    g_volume_value = NULL;
    for (int i = 0; i < 3; i++) {
        g_rgain_rows[i] = NULL;
        g_rgain_marks[i] = NULL;
    }
    for (int i = 0; i < 2; i++) {
        g_output_rows[i] = NULL;
        g_output_marks[i] = NULL;
        g_output_subs[i] = NULL;
        g_artist_rows[i] = NULL;
        g_artist_marks[i] = NULL;
    }
    for (int i = 0; i < 3; i++) {
        g_style_rows[i] = NULL;
        g_style_marks[i] = NULL;
    }
    for (int i = 0; i < 10; i++) g_artist_pills[i] = NULL;
    g_set_scroll = NULL;
    g_set_bg = NULL;
    g_set_title_big = NULL;
    g_set_title_small = NULL;
    g_set_subtitle = NULL;
    g_last_refresh = lv_tick_get();

    if (g_page == PAGE_EQ) build_eq_page();
    else if (g_page == PAGE_PEQ) build_peq_page();
    else if (g_page == PAGE_MSEB) build_mseb_page();
    else if (g_page == PAGE_FX) build_fx_page();
    else if (g_page == PAGE_AUDIO) build_audio_page();
    else if (g_page == PAGE_PLAY) build_play_page();
    else if (g_page == PAGE_ARTIST) build_artist_page();
    else if (g_page == PAGE_MUSIC_UI) build_music_ui_page();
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

static void audio_output_refresh(void)
{
    shelf_audioc_state_t st;
    bool ok = shelf_audioc_read_state(&st);
    int sel = (ok && strcmp(st.output, "usb_dac") == 0) ? 1 : 0;
    for (int i = 0; i < 2; i++) {
        if (g_output_rows[i])
            lv_obj_set_style_bg_opa(g_output_rows[i],
                                    ok && i == sel ? 20 : 8, 0);
        if (g_output_marks[i])
            lv_obj_set_style_text_opa(g_output_marks[i],
                                      ok && i == sel ? LV_OPA_COVER : LV_OPA_TRANSP, 0);
    }
    if (g_output_subs[1]) {
        char text[80];
        if (!ok || !st.usb_dac)
            snprintf(text, sizeof(text), "未检测到 USB DAC");
        else if (st.usb_dac_name[0])
            snprintf(text, sizeof(text), "%s", st.usb_dac_name);
        else
            snprintf(text, sizeof(text), "已连接");
        lv_label_set_text(g_output_subs[1], text);
        lv_obj_set_style_text_color(g_output_subs[1],
                                    lv_color_hex(st.usb_dac ? 0x9AA6B8 : 0x6B7385), 0);
    }
}

static void output_cb(lv_event_t * e)
{
    int idx = (int) (intptr_t) lv_event_get_user_data(e);
    if (idx < 0 || idx > 1) return;
    if (idx == 1) {
        shelf_audioc_state_t st;
        if (!shelf_audioc_read_state(&st) || !st.usb_dac) {
            audio_output_refresh();
            return;
        }
    }
    shelf_audioc_command("set_output %s", g_output_keys[idx]);
    audio_output_refresh();
}

static void build_output_row(int idx, int y)
{
    lv_obj_t * row = ui_obj(g_root, 20, y, 440, 78);
    lv_obj_add_flag(row, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(row, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_set_style_bg_color(row, lv_color_white(), 0);
    lv_obj_set_style_bg_opa(row, 8, 0);
    lv_obj_set_style_radius(row, 20, 0);
    lv_obj_add_event_cb(row, output_cb, LV_EVENT_SHORT_CLICKED,
                        (void *) (intptr_t) idx);
    g_output_rows[idx] = row;

    lv_obj_t * title = lv_label_create(row);
    lv_label_set_text(title, g_output_titles[idx]);
    set_font(title, g_font_18 ? g_font_18 : g_font_14);
    lv_obj_set_style_text_color(title, lv_color_white(), 0);
    lv_obj_set_pos(title, 22, 12);

    lv_obj_t * sub = lv_label_create(row);
    lv_label_set_text(sub, idx == 0 ? "耳机 / 线路输出" : "未检测到 USB DAC");
    set_font(sub, g_font_12);
    lv_obj_set_style_text_color(sub, lv_color_hex(0x9AA6B8), 0);
    lv_label_set_long_mode(sub, LV_LABEL_LONG_MODE_DOTS);
    lv_obj_set_pos(sub, 22, 44);
    lv_obj_set_size(sub, 340, 18);
    g_output_subs[idx] = sub;

    lv_obj_t * mark = lv_label_create(row);
    lv_label_set_text(mark, "已选");
    set_font(mark, g_font_12);
    lv_obj_set_style_text_color(mark, lv_color_hex(0x7FB8FF), 0);
    lv_obj_set_pos(mark, 386, 30);
    g_output_marks[idx] = mark;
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

typedef struct {
    uint32_t color;
    const char * glyph;
    const char * title;
    const char * value;
    int page;
} setting_item_t;

static void build_row(lv_obj_t * parent, int y, const setting_item_t * item, bool last)
{
    lv_obj_t * row = ui_obj(parent, 0, y, 448, 62);
    lv_obj_add_flag(row, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(row, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_add_event_cb(row, row_cb, LV_EVENT_SHORT_CLICKED,
                        (void *) (intptr_t) item->page);

    lv_obj_t * icon = ui_obj(row, 16, 11, 40, 40);
    lv_obj_clear_flag(icon, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_radius(icon, 20, 0);
    lv_obj_set_style_bg_color(icon, lv_color_hex(item->color), 0);
    lv_obj_set_style_bg_opa(icon, LV_OPA_COVER, 0);
    lv_obj_t * glyph = lv_label_create(icon);
    lv_label_set_text(glyph, item->glyph);
    set_font(glyph, g_font_12);
    lv_obj_set_style_text_color(glyph, lv_color_white(), 0);
    lv_obj_center(glyph);

    lv_obj_t * title = lv_label_create(row);
    lv_label_set_text(title, item->title);
    set_font(title, g_font_18 ? g_font_18 : g_font_14);
    lv_obj_set_style_text_color(title, lv_color_hex(0x15171B), 0);
    lv_obj_set_pos(title, 78, 18);

    if (item->value && item->value[0]) {
        lv_obj_t * value = lv_label_create(row);
        lv_label_set_text(value, item->value);
        set_font(value, g_font_14);
        lv_obj_set_style_text_color(value, lv_color_hex(0x8B9099), 0);
        lv_obj_set_style_text_align(value, LV_TEXT_ALIGN_RIGHT, 0);
        lv_obj_set_pos(value, 230, 20);
        lv_obj_set_size(value, 160, 18);
    }

    lv_obj_t * chevron = lv_label_create(row);
    lv_label_set_text(chevron, ">");
    set_font(chevron, g_font_30);
    lv_obj_set_style_text_color(chevron, lv_color_hex(0xB9BEC7), 0);
    lv_obj_set_pos(chevron, 414, 17);

    if (!last) {
        lv_obj_t * line = ui_obj(row, 78, 61, 354, 1);
        lv_obj_clear_flag(line, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_set_style_bg_color(line, lv_color_hex(0xE5E7EB), 0);
        lv_obj_set_style_bg_opa(line, LV_OPA_COVER, 0);
    }
}

static void build_group(lv_obj_t * parent, int y,
                        const setting_item_t * items, int count)
{
    lv_obj_t * card = ui_obj(parent, 16, y, 448, count * 62);
    lv_obj_set_style_bg_color(card, lv_color_white(), 0);
    lv_obj_set_style_bg_opa(card, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(card, 16, 0);
    for (int i = 0; i < count; i++)
        build_row(card, i * 60, &items[i], i == count - 1);
}

static void set_collapse_update(void)
{
    if (!g_set_scroll || !g_set_title_big || !g_set_title_small) return;
    int sy = (int) lv_obj_get_scroll_y(g_set_scroll);
    if (sy < 0) sy = 0;
    if (sy > 60) sy = 60;
    int t = sy * 255 / 60;
    lv_obj_set_style_text_opa(g_set_title_big, (lv_opa_t) (255 - t), 0);
    lv_obj_set_style_text_opa(g_set_title_small, (lv_opa_t) t, 0);
    if (g_set_subtitle)
        lv_obj_set_style_text_opa(g_set_subtitle, (lv_opa_t) (255 - t), 0);
    lv_obj_set_pos(g_set_title_big, 30, 96 - sy * 70 / 60);
}

static void set_scroll_cb(lv_event_t * e)
{
    if (lv_event_get_code(e) == LV_EVENT_SCROLL)
        set_collapse_update();
}

static void build_root_page(void)
{
    g_set_bg = ui_obj(g_root, 0, 0, SHELF_W, SHELF_H);
    lv_obj_clear_flag(g_set_bg, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_bg_color(g_set_bg, lv_color_hex(0xF2F3F7), 0);
    lv_obj_set_style_bg_opa(g_set_bg, LV_OPA_COVER, 0);

    g_set_title_big = lv_label_create(g_root);
    lv_label_set_text(g_set_title_big, "设置");
    set_font(g_set_title_big, g_font_40 ? g_font_40 : g_font_30);
    lv_obj_set_style_text_color(g_set_title_big, lv_color_hex(0x111318), 0);
    lv_obj_set_style_text_outline_stroke_color(g_set_title_big,
                                               lv_color_hex(0x111318), 0);
    lv_obj_set_style_text_outline_stroke_width(g_set_title_big, 1, 0);
    lv_obj_set_pos(g_set_title_big, 30, 96);

    g_set_title_small = lv_label_create(g_root);
    lv_label_set_text(g_set_title_small, "设置");
    set_font(g_set_title_small, g_font_18 ? g_font_18 : g_font_14);
    lv_obj_set_style_text_color(g_set_title_small, lv_color_hex(0x111318), 0);
    lv_obj_set_style_text_opa(g_set_title_small, LV_OPA_TRANSP, 0);
    lv_obj_set_pos(g_set_title_small, 30, 48);

    g_set_scroll = lv_obj_create(g_root);
    lv_obj_remove_style_all(g_set_scroll);
    lv_obj_set_pos(g_set_scroll, 0, 140);
    lv_obj_set_size(g_set_scroll, SHELF_W, SHELF_H - 204);
    lv_obj_set_style_bg_opa(g_set_scroll, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(g_set_scroll, 0, 0);
    lv_obj_set_style_pad_all(g_set_scroll, 0, 0);
    lv_obj_add_flag(g_set_scroll, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_clear_flag(g_set_scroll, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_set_scroll_dir(g_set_scroll, LV_DIR_VER);
    lv_obj_set_scrollbar_mode(g_set_scroll, LV_SCROLLBAR_MODE_OFF);

    lv_obj_t * search = ui_obj(g_set_scroll, 16, 26, 448, 38);
    lv_obj_clear_flag(search, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_bg_color(search, lv_color_hex(0xE6E8EC), 0);
    lv_obj_set_style_bg_opa(search, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(search, 19, 0);
    lv_obj_t * ring = ui_obj(search, 14, 11, 12, 12);
    lv_obj_clear_flag(ring, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_radius(ring, 7, 0);
    lv_obj_set_style_border_color(ring, lv_color_hex(0x9DA4AD), 0);
    lv_obj_set_style_border_width(ring, 2, 0);
    lv_obj_set_style_bg_opa(ring, LV_OPA_TRANSP, 0);
    lv_obj_t * handle = ui_obj(search, 25, 20, 3, 8);
    lv_obj_clear_flag(handle, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_bg_color(handle, lv_color_hex(0x9DA4AD), 0);
    lv_obj_set_style_bg_opa(handle, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(handle, 1, 0);
    lv_obj_set_style_transform_rotation(handle, 450, 0);
    lv_obj_t * hint = lv_label_create(search);
    lv_label_set_text(hint, "搜索设置项");
    set_font(hint, g_font_14);
    lv_obj_set_style_text_color(hint, lv_color_hex(0x8A9098), 0);
    lv_obj_set_pos(hint, 42, 11);

    lv_obj_t * account = ui_obj(g_set_scroll, 16, 84, 448, 72);
    lv_obj_clear_flag(account, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_bg_color(account, lv_color_white(), 0);
    lv_obj_set_style_bg_opa(account, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(account, 16, 0);

    lv_obj_t * avatar_box = ui_obj(account, 16, 4, 64, 64);
    lv_obj_clear_flag(avatar_box, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_radius(avatar_box, 32, 0);
    lv_obj_set_style_clip_corner(avatar_box, true, 0);
    lv_obj_set_style_bg_opa(avatar_box, LV_OPA_TRANSP, 0);
    char avatar_path[640];
    shelf_path(avatar_path, sizeof(avatar_path), "/assets/avatar.png");
    if (access(avatar_path, R_OK) != 0)
        shelf_path(avatar_path, sizeof(avatar_path), "/apps/music/icon.png");
    if (access(avatar_path, R_OK) == 0) {
        char src[700];
        snprintf(src, sizeof(src), "S:%s", avatar_path);
        lv_obj_t * img = lv_image_create(avatar_box);
        lv_image_set_src(img, src);
        lv_obj_set_pos(img, 0, 0);
        lv_obj_set_size(img, 64, 64);
        lv_image_set_inner_align(img, LV_IMAGE_ALIGN_COVER);
        lv_obj_clear_flag(img, LV_OBJ_FLAG_CLICKABLE);
    }

    lv_obj_t * name = lv_label_create(account);
    lv_label_set_text(name, "VangerXiao");
    set_font(name, g_font_18 ? g_font_18 : g_font_14);
    lv_obj_set_style_text_color(name, lv_color_hex(0x15171B), 0);
    lv_obj_set_pos(name, 100, 12);
    lv_obj_t * dot = ui_obj(account, 222, 18, 8, 8);
    lv_obj_clear_flag(dot, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_radius(dot, 4, 0);
    lv_obj_set_style_bg_color(dot, lv_color_hex(0xE5484D), 0);
    lv_obj_set_style_bg_opa(dot, LV_OPA_COVER, 0);

    lv_obj_t * asub = lv_label_create(account);
    lv_label_set_text(asub, "荣耀账号、查找设备、会员中心等");
    set_font(asub, g_font_14);
    lv_obj_set_style_text_color(asub, lv_color_hex(0x8B9099), 0);
    lv_obj_set_pos(asub, 100, 42);

    lv_obj_t * achev = lv_label_create(account);
    lv_label_set_text(achev, ">");
    set_font(achev, g_font_30);
    lv_obj_set_style_text_color(achev, lv_color_hex(0xB9BEC7), 0);
    lv_obj_set_pos(achev, 414, 22);

    static const setting_item_t items[8] = {
        {0xE0A23C, "EQ", "音效", "", PAGE_EQ},
        {0x7C5CFF, "参", "参数均衡", "10 段 PEQ", PAGE_PEQ},
        {0x2FA3B8, "M", "MSEB", "10 项音色", PAGE_MSEB},
        {0xE0603C, "增", "音质增强", "声场/低音", PAGE_FX},
        {0x3478F6, "音", "音频输出", "内置音频", PAGE_AUDIO},
        {0x2FA37E, "播", "播放", "ReplayGain", PAGE_PLAY},
        {0x2FA3B8, "歌", "歌手", "已选", PAGE_ARTIST},
        {0x4A7BF7, "UI", "音乐界面", "苹果风格", PAGE_MUSIC_UI},
    };
    build_group(g_set_scroll, 170, items, 8);

    lv_obj_t * about = ui_obj(g_set_scroll, 16, 682, 448, 100);
    lv_obj_clear_flag(about, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_bg_color(about, lv_color_white(), 0);
    lv_obj_set_style_bg_opa(about, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(about, 16, 0);
    lv_obj_t * ct = lv_label_create(about);
    lv_label_set_text(ct, "Shelf 原型");
    set_font(ct, g_font_18 ? g_font_18 : g_font_14);
    lv_obj_set_style_text_color(ct, lv_color_hex(0x15171B), 0);
    lv_obj_set_pos(ct, 24, 16);
    lv_obj_t * cs = lv_label_create(about);
    lv_label_set_text(cs, "系统音频 · 音乐服务 · 本地曲库");
    set_font(cs, g_font_12);
    lv_obj_set_style_text_color(cs, lv_color_hex(0x8B9099), 0);
    lv_obj_set_pos(cs, 24, 48);
    lv_obj_t * ch = lv_label_create(about);
    lv_label_set_text(ch, "更多设置项将在后续版本加入");
    set_font(ch, g_font_12);
    lv_obj_set_style_text_color(ch, lv_color_hex(0x9AA0AA), 0);
    lv_obj_set_pos(ch, 24, 72);

    ui_obj(g_set_scroll, 0, 798, 1, 160);
    lv_obj_add_event_cb(g_set_scroll, set_scroll_cb, LV_EVENT_SCROLL, NULL);
    lv_obj_update_layout(g_set_scroll);
    set_collapse_update();
}

static void build_eq_page(void)
{
    build_header("音效", "全局十段均衡器 · 单位 dB", true);
    shelf_eq_ui_build_panel(g_root);
}

static lv_obj_t * build_scroll_content(void)
{
    lv_obj_t * sc = lv_obj_create(g_root);
    lv_obj_remove_style_all(sc);
    lv_obj_set_pos(sc, 0, 132);
    lv_obj_set_size(sc, SHELF_W, SHELF_H - 150);
    lv_obj_set_style_bg_opa(sc, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(sc, 0, 0);
    lv_obj_set_style_pad_all(sc, 0, 0);
    lv_obj_add_flag(sc, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_clear_flag(sc, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_set_scroll_dir(sc, LV_DIR_VER);
    lv_obj_set_scrollbar_mode(sc, LV_SCROLLBAR_MODE_OFF);
    return sc;
}

static void build_peq_page(void)
{
    build_header("参数均衡", "10 段可调频率 / 增益 / Q 值", true);
    shelf_fx_ui_build_peq(build_scroll_content());
}

static void build_mseb_page(void)
{
    build_header("MSEB", "10 项音色调节 · 自动切换音色引擎", true);
    shelf_fx_ui_build_mseb(build_scroll_content());
}

static void build_fx_page(void)
{
    build_header("音质增强", "声场、低音、抗疲劳与淡入淡出", true);
    shelf_fx_ui_build_master(build_scroll_content());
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
    lv_obj_set_pos(label, 30, 140);

    g_volume_value = lv_label_create(g_root);
    char text[16];
    snprintf(text, sizeof(text), "%d%%", volume);
    lv_label_set_text(g_volume_value, text);
    set_font(g_volume_value, g_font_18 ? g_font_18 : g_font_14);
    lv_obj_set_style_text_color(g_volume_value, lv_color_hex(0x7FB8FF), 0);
    lv_obj_set_style_text_align(g_volume_value, LV_TEXT_ALIGN_RIGHT, 0);
    lv_obj_set_pos(g_volume_value, 360, 140);
    lv_obj_set_width(g_volume_value, 90);

    g_volume_slider = lv_slider_create(g_root);
    lv_obj_remove_style_all(g_volume_slider);
    lv_obj_set_pos(g_volume_slider, 30, 184);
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
    lv_obj_set_pos(hint, 30, 228);

    lv_obj_t * out_title = lv_label_create(g_root);
    lv_label_set_text(out_title, "输出设备");
    set_font(out_title, g_font_18 ? g_font_18 : g_font_14);
    lv_obj_set_style_text_color(out_title, lv_color_white(), 0);
    lv_obj_set_pos(out_title, 30, 284);

    build_output_row(0, 322);
    build_output_row(1, 410);

    lv_obj_t * out_hint = lv_label_create(g_root);
    lv_label_set_text(out_hint, "USB DAC 使用软件音量 · 切换输出不中断当前播放");
    set_font(out_hint, g_font_12);
    lv_obj_set_style_text_color(out_hint, lv_color_hex(0x9AA6B8), 0);
    lv_obj_set_pos(out_hint, 30, 504);

    audio_output_refresh();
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
    for (int i = 0; i < 2; i++) {
        g_output_rows[i] = NULL;
        g_output_marks[i] = NULL;
        g_output_subs[i] = NULL;
        g_artist_rows[i] = NULL;
        g_artist_marks[i] = NULL;
    }
    for (int i = 0; i < 3; i++) {
        g_style_rows[i] = NULL;
        g_style_marks[i] = NULL;
    }
    for (int i = 0; i < 10; i++) g_artist_pills[i] = NULL;
    g_set_scroll = NULL;
    g_set_bg = NULL;
    g_set_title_big = NULL;
    g_set_title_small = NULL;
    g_set_subtitle = NULL;
    g_last_refresh = lv_tick_get();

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
    shelf_fx_ui_reset();
    g_root = NULL;
    g_volume_slider = NULL;
    g_volume_value = NULL;
    for (int i = 0; i < 3; i++) {
        g_rgain_rows[i] = NULL;
        g_rgain_marks[i] = NULL;
    }
    for (int i = 0; i < 2; i++) {
        g_output_rows[i] = NULL;
        g_output_marks[i] = NULL;
        g_output_subs[i] = NULL;
        g_artist_rows[i] = NULL;
        g_artist_marks[i] = NULL;
    }
    for (int i = 0; i < 3; i++) {
        g_style_rows[i] = NULL;
        g_style_marks[i] = NULL;
    }
    for (int i = 0; i < 10; i++) g_artist_pills[i] = NULL;
    g_set_scroll = NULL;
    g_set_bg = NULL;
    g_set_title_big = NULL;
    g_set_title_small = NULL;
    g_set_subtitle = NULL;
    g_app = NULL;
}

static void artist_refresh(void)
{
    bool on[2] = {
        shelf_artist_split_artists(),
        shelf_artist_split_album_artists(),
    };
    for (int i = 0; i < 2; i++) {
        if (g_artist_rows[i])
            lv_obj_set_style_bg_opa(g_artist_rows[i], on[i] ? 20 : 8, 0);
        if (g_artist_marks[i]) {
            lv_label_set_text(g_artist_marks[i], on[i] ? "已选" : "关闭");
            lv_obj_set_style_text_color(g_artist_marks[i],
                                        on[i] ? lv_color_hex(0x7FB8FF)
                                              : lv_color_hex(0x7F8A9D), 0);
        }
    }
    unsigned seps = shelf_artist_separators();
    for (int i = 0; i < 10; i++) {
        if (!g_artist_pills[i]) continue;
        bool sel = (seps & g_artist_pill_bits[i]) != 0;
        lv_obj_set_style_bg_opa(g_artist_pills[i], sel ? 80 : 10, 0);
    }
}

static void artist_toggle_cb(lv_event_t * e)
{
    int idx = (int) (intptr_t) lv_event_get_user_data(e);
    if (idx == 0)
        shelf_artist_set_split_artists(!shelf_artist_split_artists());
    else if (idx == 1)
        shelf_artist_set_split_album_artists(!shelf_artist_split_album_artists());
    artist_refresh();
}

static void artist_pill_cb(lv_event_t * e)
{
    unsigned bit = (unsigned) (uintptr_t) lv_event_get_user_data(e);
    shelf_artist_set_separators(shelf_artist_separators() ^ bit);
    artist_refresh();
}

static void build_artist_page(void)
{
    build_header("歌手", "多位歌手拆分与艺术家分组", true);

    lv_obj_t * desc = lv_label_create(g_root);
    lv_label_set_text(desc, "按分隔符拆分多位歌手标签（如 A & B、A feat. B）");
    set_font(desc, g_font_12);
    lv_obj_set_style_text_color(desc, lv_color_hex(0x9AA6B8), 0);
    lv_obj_set_pos(desc, 30, 138);

    static const char * const titles[2] = {"拆分歌手", "拆分专辑艺术家"};
    static const char * const subs[2] = {
        "歌手页按拆分后的姓名归类",
        "艺术家页同样拆分专辑艺术家标签",
    };
    for (int i = 0; i < 2; i++) {
        lv_obj_t * row = ui_obj(g_root, 20, 174 + i * 76, 440, 68);
        lv_obj_add_flag(row, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_clear_flag(row, LV_OBJ_FLAG_GESTURE_BUBBLE);
        lv_obj_set_style_bg_color(row, lv_color_white(), 0);
        lv_obj_set_style_bg_opa(row, 8, 0);
        lv_obj_set_style_radius(row, 20, 0);
        lv_obj_add_event_cb(row, artist_toggle_cb, LV_EVENT_SHORT_CLICKED,
                            (void *) (intptr_t) i);
        g_artist_rows[i] = row;

        lv_obj_t * title = lv_label_create(row);
        lv_label_set_text(title, titles[i]);
        set_font(title, g_font_18 ? g_font_18 : g_font_14);
        lv_obj_set_style_text_color(title, lv_color_white(), 0);
        lv_obj_set_pos(title, 22, 10);

        lv_obj_t * sub = lv_label_create(row);
        lv_label_set_text(sub, subs[i]);
        set_font(sub, g_font_12);
        lv_obj_set_style_text_color(sub, lv_color_hex(0x9AA6B8), 0);
        lv_label_set_long_mode(sub, LV_LABEL_LONG_MODE_DOTS);
        lv_obj_set_pos(sub, 22, 40);
        lv_obj_set_size(sub, 320, 18);

        lv_obj_t * mark = lv_label_create(row);
        lv_label_set_text(mark, "关闭");
        set_font(mark, g_font_12);
        lv_obj_set_style_text_color(mark, lv_color_hex(0x7F8A9D), 0);
        lv_obj_set_pos(mark, 384, 25);
        g_artist_marks[i] = mark;
    }

    lv_obj_t * sep_title = lv_label_create(g_root);
    lv_label_set_text(sep_title, "分隔符");
    set_font(sep_title, g_font_18 ? g_font_18 : g_font_14);
    lv_obj_set_style_text_color(sep_title, lv_color_white(), 0);
    lv_obj_set_pos(sep_title, 30, 336);

    for (int i = 0; i < 10; i++) {
        int col = i % 5;
        int row = i / 5;
        lv_obj_t * pill = ui_obj(g_root, 20 + col * 86, 370 + row * 44, 80, 36);
        lv_obj_add_flag(pill, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_clear_flag(pill, LV_OBJ_FLAG_GESTURE_BUBBLE);
        lv_obj_set_style_bg_color(pill, lv_color_white(), 0);
        lv_obj_set_style_bg_opa(pill, 10, 0);
        lv_obj_set_style_radius(pill, 16, 0);
        lv_obj_add_event_cb(pill, artist_pill_cb, LV_EVENT_SHORT_CLICKED,
                            (void *) (uintptr_t) g_artist_pill_bits[i]);
        g_artist_pills[i] = pill;
        lv_obj_t * lbl = lv_label_create(pill);
        lv_label_set_text(lbl, g_artist_pill_labels[i]);
        set_font(lbl, g_font_14);
        lv_obj_set_style_text_color(lbl, lv_color_white(), 0);
        lv_obj_center(lbl);
    }

    lv_obj_t * hint = lv_label_create(g_root);
    lv_label_set_text(hint, "全角符号自动识别；例外名单见卡根 artist_exceptions.txt（默认 AC/DC）");
    set_font(hint, g_font_12);
    lv_label_set_long_mode(hint, LV_LABEL_LONG_MODE_WRAP);
    lv_obj_set_style_text_color(hint, lv_color_hex(0x9AA6B8), 0);
    lv_obj_set_pos(hint, 30, 470);
    lv_obj_set_size(hint, 420, 60);

    artist_refresh();
}

static void style_apply_marks(int sel)
{
    for (int i = 0; i < 3; i++) {
        if (g_style_rows[i])
            lv_obj_set_style_bg_opa(g_style_rows[i], i == sel ? 20 : 8, 0);
        if (g_style_marks[i])
            lv_obj_set_style_text_opa(g_style_marks[i], i == sel ? LV_OPA_COVER : LV_OPA_TRANSP, 0);
    }
}

static void style_cb(lv_event_t * e)
{
    int idx = (int) (intptr_t) lv_event_get_user_data(e);
    if (idx < 0 || idx >= SHELF_MUSIC_STYLE_COUNT) return;
    shelf_music_style_set(idx);
    style_apply_marks(idx);
}

static void build_music_ui_page(void)
{
    build_header("音乐界面", "选择音乐主界面外观", true);

    lv_obj_t * desc = lv_label_create(g_root);
    lv_label_set_text(desc, "修改后重新进入音乐应用生效");
    set_font(desc, g_font_12);
    lv_obj_set_style_text_color(desc, lv_color_hex(0x9AA6B8), 0);
    lv_obj_set_pos(desc, 30, 138);

    static const char * const titles[3] = {
        "苹果风格 Apple Music",
        "QQ 音乐风格",
        "经典列表",
    };
    static const char * const subs[3] = {
        "大标题随列表滚动收缩到顶部",
        "彩色推荐卡片与胶囊标签",
        "简洁列表 · 原有布局",
    };
    int sel = shelf_music_style_get();
    for (int i = 0; i < SHELF_MUSIC_STYLE_COUNT; i++) {
        lv_obj_t * row = ui_obj(g_root, 20, 174 + i * 96, 440, 82);
        lv_obj_add_flag(row, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_clear_flag(row, LV_OBJ_FLAG_GESTURE_BUBBLE);
        lv_obj_set_style_bg_color(row, lv_color_white(), 0);
        lv_obj_set_style_bg_opa(row, i == sel ? 20 : 8, 0);
        lv_obj_set_style_radius(row, 20, 0);
        lv_obj_add_event_cb(row, style_cb, LV_EVENT_SHORT_CLICKED,
                            (void *) (intptr_t) i);
        g_style_rows[i] = row;

        lv_obj_t * title = lv_label_create(row);
        lv_label_set_text(title, titles[i]);
        set_font(title, g_font_18 ? g_font_18 : g_font_14);
        lv_obj_set_style_text_color(title, lv_color_white(), 0);
        lv_obj_set_pos(title, 22, 12);

        lv_obj_t * sub = lv_label_create(row);
        lv_label_set_text(sub, subs[i]);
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
        g_style_marks[i] = mark;
    }
}

static void app_settings_tick(void)
{
    if (g_page != PAGE_AUDIO) return;
    uint32_t now = lv_tick_get();
    if (now - g_last_refresh < 500) return;
    g_last_refresh = now;
    audio_output_refresh();
}

static const shelf_app_ops_t g_settings_ops = {
    .id = "settings",
    .create = app_settings_create,
    .tick = app_settings_tick,
    .destroy = app_settings_destroy,
};
SHELF_APP_REGISTER(g_settings_ops);

#ifdef HOST_PREVIEW
void shelf_settings_preview_scroll(int y)
{
    if (!g_set_scroll) return;
    lv_obj_scroll_to_y(g_set_scroll, y, LV_ANIM_OFF);
    set_collapse_update();
    shelf_log("settings UI: preview scroll y=%d",
              (int) lv_obj_get_scroll_y(g_set_scroll));
}
#endif
