#include "shelf_music_ui.h"
#include "shelf_app_api.h"
#include "shelf_audio.h"

#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>

#define LIST_ROW_H 64
#define LIST_POOL 8
#define LIST_X 16
#define LIST_Y 144
#define LIST_W (SHELF_W - 32)
#define LIST_H 432
#define PLAYER_X 20
#define PLAYER_Y 588
#define PLAYER_W 440
#define PLAYER_H 140
#define PROGRESS_W 408

typedef struct {
    lv_obj_t * row;
    lv_obj_t * number;
    lv_obj_t * title;
    lv_obj_t * artist;
    lv_obj_t * time;
} row_slot_t;

static lv_obj_t * g_list;
static lv_obj_t * g_list_spacer;
static lv_obj_t * g_empty_label;
static lv_obj_t * g_subtitle;
static lv_obj_t * g_now_title;
static lv_obj_t * g_elapsed;
static lv_obj_t * g_total_time;
static lv_obj_t * g_progress_hit;
static lv_obj_t * g_progress_fill;
static lv_obj_t * g_mode_hit;
static lv_obj_t * g_mode_label;
static lv_obj_t * g_play_hit;
static lv_obj_t * g_play_icon;
static lv_obj_t * g_prev_hit;
static lv_obj_t * g_next_hit;
static char g_last_mode[16];
static uint64_t g_duration_ms;
static row_slot_t g_row_slots[LIST_POOL];
static int g_row_track[LIST_POOL];
static shelf_audio_track_t * g_tracks;
static int g_track_count;
static int g_list_state; /* 0 unknown, 1 missing, 2 empty, 3 loaded */
static int g_row_first = -1;
static int g_highlight = -1;
static int g_last_state = -1;
static uint64_t g_last_pos_sec = (uint64_t) -1;
static uint64_t g_last_dur_sec = (uint64_t) -1;
static char g_last_title[256];
static char g_last_subtitle[160];
static char g_last_empty[256];
static char g_play_src[640];
static char g_pause_src[640];

static lv_obj_t * ui_obj(lv_obj_t * parent, int x, int y, int w, int h)
{
    lv_obj_t * o = lv_obj_create(parent);
    lv_obj_remove_style_all(o);
    lv_obj_set_pos(o, x, y);
    lv_obj_set_size(o, w, h);
    lv_obj_clear_flag(o, LV_OBJ_FLAG_SCROLLABLE);
    return o;
}

static bool asset_src(const char * name, char * out, size_t size)
{
    char rel[160];
    char path[600];
    snprintf(rel, sizeof(rel), "/assets/%s", name);
    shelf_path(path, sizeof(path), rel);
    if (access(path, R_OK) != 0) return false;
    snprintf(out, size, "S:%s", path);
    return true;
}

static void set_font(lv_obj_t * label, lv_font_t * font)
{
    if (font) lv_obj_set_style_text_font(label, font, 0);
}

static void set_label_if_changed(lv_obj_t * label, char * cache, size_t cache_size, const char * text)
{
    if (strcmp(cache, text) == 0) return;
    snprintf(cache, cache_size, "%s", text);
    lv_label_set_text(label, text);
}

static void set_empty_label(const char * text)
{
    if (!g_empty_label) return;
    if (!text || !text[0]) {
        lv_obj_add_flag(g_empty_label, LV_OBJ_FLAG_HIDDEN);
        return;
    }
    if (strcmp(g_last_empty, text) != 0) {
        snprintf(g_last_empty, sizeof(g_last_empty), "%s", text);
        lv_label_set_text(g_empty_label, text);
    }
    lv_obj_clear_flag(g_empty_label, LV_OBJ_FLAG_HIDDEN);
}

static void update_visible_rows(bool force);

static void row_clicked_cb(lv_event_t * e)
{
    row_slot_t * slot = (row_slot_t *) lv_event_get_user_data(e);
    int slot_index = (int) (slot - g_row_slots);
    if (slot_index < 0 || slot_index >= LIST_POOL) return;
    int index = g_row_track[slot_index];
    if (index >= 0 && index < g_track_count)
        shelf_audio_command("play %d", index);
}

static void play_clicked_cb(lv_event_t * e)
{
    (void) e;
    shelf_audio_command("toggle");
}

static void prev_clicked_cb(lv_event_t * e)
{
    (void) e;
    shelf_audio_command("prev");
}

static void next_clicked_cb(lv_event_t * e)
{
    (void) e;
    shelf_audio_command("next");
}

static const char * mode_label(const char * mode)
{
    if (strcmp(mode, "sequential") == 0) return "顺序播放";
    if (strcmp(mode, "repeat_one") == 0) return "单曲循环";
    if (strcmp(mode, "shuffle") == 0) return "随机播放";
    return "列表循环";
}

static const char * mode_next(const char * mode)
{
    if (strcmp(mode, "repeat_all") == 0) return "sequential";
    if (strcmp(mode, "sequential") == 0) return "repeat_one";
    if (strcmp(mode, "repeat_one") == 0) return "shuffle";
    return "repeat_all";
}

static void mode_clicked_cb(lv_event_t * e)
{
    (void) e;
    const char * cur = g_last_mode[0] ? g_last_mode : "repeat_all";
    shelf_audio_command("set_mode %s", mode_next(cur));
}

static void progress_clicked_cb(lv_event_t * e)
{
    (void) e;
    if (!g_progress_hit || g_duration_ms == 0) return;
    if (g_last_state == SHELF_AUDIO_STOPPED) return;
    lv_indev_t * indev = lv_indev_active();
    if (!indev) return;
    lv_point_t p;
    lv_indev_get_point(indev, &p);
    lv_area_t area;
    lv_obj_get_coords(g_progress_hit, &area);
    int x = (int) (p.x - area.x1);
    if (x < 0) x = 0;
    if (x > PROGRESS_W) x = PROGRESS_W;
    uint64_t ms = g_duration_ms * (uint64_t) x / PROGRESS_W;
    shelf_audio_command("seek %llu", (unsigned long long) ms);
}

static void update_visible_rows(bool force)
{
    if (!g_list || !g_list_spacer) return;
    int n = g_track_count;
    if (g_list_state != 3 || n <= 0) {
        for (int i = 0; i < LIST_POOL; i++) {
            if (g_row_slots[i].row) lv_obj_add_flag(g_row_slots[i].row, LV_OBJ_FLAG_HIDDEN);
            g_row_track[i] = -1;
        }
        g_row_first = -1;
        return;
    }

    int scroll_y = (int) lv_obj_get_scroll_y(g_list);
    if (scroll_y < 0) scroll_y = 0;
    int first = scroll_y / LIST_ROW_H;
    if (first > n - 1) first = n - 1;
    if (first < 0) first = 0;
    if (!force && first == g_row_first) return;
    g_row_first = first;

    for (int i = 0; i < LIST_POOL; i++) {
        row_slot_t * slot = &g_row_slots[i];
        if (!slot->row) continue;
        int index = first + i;
        if (index >= n) {
            lv_obj_add_flag(slot->row, LV_OBJ_FLAG_HIDDEN);
            g_row_track[i] = -1;
            continue;
        }
        lv_obj_clear_flag(slot->row, LV_OBJ_FLAG_HIDDEN);
        lv_obj_set_pos(slot->row, 0, index * LIST_ROW_H);
        if (g_row_track[i] != index) {
            g_row_track[i] = index;
            char number[16];
            snprintf(number, sizeof(number), "%d", index + 1);
            lv_label_set_text(slot->number, number);
            lv_label_set_text(slot->title, g_tracks[index].title);
            const char * sub = g_tracks[index].artist[0] ? g_tracks[index].artist
                                                          : g_tracks[index].album;
            lv_label_set_text(slot->artist, sub);
            char duration[32] = "";
            if (g_tracks[index].duration_ms > 0)
                shelf_audio_format_time(g_tracks[index].duration_ms, duration, sizeof(duration));
            lv_label_set_text(slot->time, duration);
        }
        lv_obj_set_style_bg_opa(slot->row, index == g_highlight ? 20 : 0, 0);
    }
}

static void list_scroll_cb(lv_event_t * e)
{
    if (lv_event_get_code(e) == LV_EVENT_SCROLL) update_visible_rows(false);
}

static void try_load_list(void)
{
    if (!g_list) return;
    if (g_list_state == 2 || g_list_state == 3) return;
    if (access(SHELFD_LIST, F_OK) != 0) {
        g_list_state = 1;
        return;
    }

    shelf_audio_track_t * tracks = NULL;
    int count = 0;
    shelf_audio_read_list(&tracks, &count);
    if (count <= 0) {
        shelf_audio_free_list(tracks, count);
        g_list_state = 2;
        g_tracks = NULL;
        g_track_count = 0;
        g_row_first = -1;
        if (g_list_spacer) lv_obj_set_height(g_list_spacer, 0);
        update_visible_rows(true);
        shelf_log("music UI: playlist is empty");
        return;
    }

    shelf_audio_free_list(g_tracks, g_track_count);
    g_tracks = tracks;
    g_track_count = count;
    g_list_state = 3;
    g_row_first = -1;
    for (int i = 0; i < LIST_POOL; i++) g_row_track[i] = -1;
    if (g_list_spacer) lv_obj_set_height(g_list_spacer, count * LIST_ROW_H);
    lv_obj_update_layout(g_list);
    lv_obj_scroll_to_y(g_list, 0, LV_ANIM_OFF);
    update_visible_rows(true);
    shelf_log("music UI: loaded %d tracks", count);
}

static void build_music_view(lv_obj_t * parent, const shelf_app_t * app)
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

    g_subtitle = lv_label_create(parent);
    lv_label_set_text(g_subtitle, "后台音乐服务");
    set_font(g_subtitle, g_font_14);
    lv_obj_set_style_text_color(g_subtitle, lv_color_hex(0xB8C0CF), 0);
    lv_obj_set_pos(g_subtitle, 120, 102);
    lv_label_set_long_mode(g_subtitle, LV_LABEL_LONG_MODE_DOTS);
    lv_obj_set_width(g_subtitle, 320);

    g_list = lv_obj_create(parent);
    lv_obj_remove_style_all(g_list);
    lv_obj_set_pos(g_list, LIST_X, LIST_Y);
    lv_obj_set_size(g_list, LIST_W, LIST_H);
    lv_obj_set_style_bg_opa(g_list, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(g_list, 0, 0);
    lv_obj_set_style_pad_all(g_list, 0, 0);
    lv_obj_add_flag(g_list, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_clear_flag(g_list, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_set_scroll_dir(g_list, LV_DIR_VER);
    lv_obj_set_scrollbar_mode(g_list, LV_SCROLLBAR_MODE_OFF);

    g_list_spacer = ui_obj(g_list, 0, 0, 1, 0);
    lv_obj_clear_flag(g_list_spacer, LV_OBJ_FLAG_CLICKABLE);

    for (int i = 0; i < LIST_POOL; i++) {
        row_slot_t * slot = &g_row_slots[i];
        memset(slot, 0, sizeof(*slot));
        slot->row = ui_obj(g_list, 0, 0, LIST_W, LIST_ROW_H);
        lv_obj_add_flag(slot->row, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_clear_flag(slot->row, LV_OBJ_FLAG_GESTURE_BUBBLE);
        lv_obj_set_style_radius(slot->row, 14, 0);
        lv_obj_set_style_bg_color(slot->row, lv_color_white(), 0);
        lv_obj_set_style_bg_opa(slot->row, 0, 0);
        lv_obj_set_style_bg_opa(slot->row, 18, LV_STATE_PRESSED);
        lv_obj_add_event_cb(slot->row, row_clicked_cb, LV_EVENT_SHORT_CLICKED, slot);

        slot->number = lv_label_create(slot->row);
        set_font(slot->number, g_font_14);
        lv_obj_set_style_text_color(slot->number, lv_color_hex(0x9AA6B8), 0);
        lv_obj_set_pos(slot->number, 12, 21);

        slot->title = lv_label_create(slot->row);
        set_font(slot->title, g_font_18 ? g_font_18 : g_font_14);
        lv_obj_set_style_text_color(slot->title, lv_color_white(), 0);
        lv_label_set_long_mode(slot->title, LV_LABEL_LONG_MODE_DOTS);
        lv_obj_set_pos(slot->title, 46, 7);
        lv_obj_set_size(slot->title, LIST_W - 46 - 58, 26);

        slot->artist = lv_label_create(slot->row);
        set_font(slot->artist, g_font_12);
        lv_obj_set_style_text_color(slot->artist, lv_color_hex(0xB9C2D2), 0);
        lv_label_set_long_mode(slot->artist, LV_LABEL_LONG_MODE_DOTS);
        lv_obj_set_pos(slot->artist, 46, 34);
        lv_obj_set_size(slot->artist, LIST_W - 46 - 58, 18);

        slot->time = lv_label_create(slot->row);
        set_font(slot->time, g_font_12);
        lv_obj_set_style_text_color(slot->time, lv_color_hex(0x9AA6B8), 0);
        lv_obj_set_style_text_align(slot->time, LV_TEXT_ALIGN_RIGHT, 0);
        lv_obj_set_pos(slot->time, LIST_W - 52, 34);
        lv_obj_set_size(slot->time, 40, 18);

        g_row_track[i] = -1;
        lv_obj_add_flag(slot->row, LV_OBJ_FLAG_HIDDEN);
    }
    lv_obj_add_event_cb(g_list, list_scroll_cb, LV_EVENT_SCROLL, NULL);

    g_empty_label = lv_label_create(parent);
    set_font(g_empty_label, g_font_18 ? g_font_18 : g_font_14);
    lv_obj_set_style_text_color(g_empty_label, lv_color_hex(0xC6CFDF), 0);
    lv_obj_set_style_text_align(g_empty_label, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_pos(g_empty_label, LIST_X, 280);
    lv_obj_set_size(g_empty_label, LIST_W, 160);
    lv_label_set_text(g_empty_label, "等待后台音乐服务…");

    asset_src("music_play.png", g_play_src, sizeof(g_play_src));
    asset_src("music_pause.png", g_pause_src, sizeof(g_pause_src));

    lv_obj_t * panel = ui_obj(parent, PLAYER_X, PLAYER_Y, PLAYER_W, PLAYER_H);
    lv_obj_set_style_bg_color(panel, lv_color_white(), 0);
    lv_obj_set_style_bg_opa(panel, 12, 0);
    lv_obj_set_style_radius(panel, 28, 0);
    lv_obj_set_style_border_width(panel, 1, 0);
    lv_obj_set_style_border_color(panel, lv_color_white(), 0);
    lv_obj_set_style_border_opa(panel, 18, 0);

    g_now_title = lv_label_create(panel);
    lv_label_set_text(g_now_title, "未播放");
    set_font(g_now_title, g_font_18 ? g_font_18 : g_font_14);
    lv_label_set_long_mode(g_now_title, LV_LABEL_LONG_MODE_DOTS);
    lv_obj_set_style_text_color(g_now_title, lv_color_white(), 0);
    lv_obj_set_pos(g_now_title, 16, 10);
    lv_obj_set_size(g_now_title, PROGRESS_W, 26);

    g_progress_hit = ui_obj(panel, 16, 30, PROGRESS_W, 28);
    lv_obj_add_flag(g_progress_hit, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(g_progress_hit, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_add_event_cb(g_progress_hit, progress_clicked_cb, LV_EVENT_SHORT_CLICKED, NULL);

    lv_obj_t * track = ui_obj(g_progress_hit, 0, 12, PROGRESS_W, 4);
    lv_obj_clear_flag(track, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_bg_color(track, lv_color_white(), 0);
    lv_obj_set_style_bg_opa(track, 36, 0);
    lv_obj_set_style_radius(track, 2, 0);
    g_progress_fill = ui_obj(track, 0, 0, 0, 4);
    lv_obj_clear_flag(g_progress_fill, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_bg_color(g_progress_fill, lv_color_hex(0x7FB8FF), 0);
    lv_obj_set_style_bg_opa(g_progress_fill, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(g_progress_fill, 2, 0);

    g_elapsed = lv_label_create(panel);
    lv_label_set_text(g_elapsed, "--:--");
    set_font(g_elapsed, g_font_12);
    lv_obj_set_style_text_color(g_elapsed, lv_color_hex(0xB9C2D2), 0);
    lv_obj_set_pos(g_elapsed, 16, 50);

    g_total_time = lv_label_create(panel);
    lv_label_set_text(g_total_time, "--:--");
    set_font(g_total_time, g_font_12);
    lv_obj_set_style_text_color(g_total_time, lv_color_hex(0xB9C2D2), 0);
    lv_obj_align(g_total_time, LV_ALIGN_TOP_RIGHT, -16, 50);

    g_prev_hit = ui_obj(panel, 112, 68, 72, 64);
    lv_obj_add_flag(g_prev_hit, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(g_prev_hit, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_add_event_cb(g_prev_hit, prev_clicked_cb, LV_EVENT_SHORT_CLICKED, NULL);
    char src_prev[640];
    if (asset_src("music_prev.png", src_prev, sizeof(src_prev))) {
        lv_obj_t * img = lv_image_create(g_prev_hit);
        lv_image_set_src(img, src_prev);
        lv_obj_set_pos(img, 12, 8);
        lv_obj_clear_flag(img, LV_OBJ_FLAG_CLICKABLE);
    }

    g_play_hit = ui_obj(panel, 188, 64, 64, 64);
    lv_obj_add_flag(g_play_hit, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(g_play_hit, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_set_style_radius(g_play_hit, 32, 0);
    lv_obj_set_style_bg_color(g_play_hit, lv_color_white(), 0);
    lv_obj_set_style_bg_opa(g_play_hit, 22, 0);
    lv_obj_add_event_cb(g_play_hit, play_clicked_cb, LV_EVENT_SHORT_CLICKED, NULL);
    g_play_icon = lv_image_create(g_play_hit);
    if (g_play_src[0]) lv_image_set_src(g_play_icon, g_play_src);
    lv_obj_set_pos(g_play_icon, 8, 8);
    lv_obj_clear_flag(g_play_icon, LV_OBJ_FLAG_CLICKABLE);

    g_next_hit = ui_obj(panel, 256, 68, 72, 64);
    lv_obj_add_flag(g_next_hit, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(g_next_hit, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_add_event_cb(g_next_hit, next_clicked_cb, LV_EVENT_SHORT_CLICKED, NULL);
    char src_next[640];
    if (asset_src("music_next.png", src_next, sizeof(src_next))) {
        lv_obj_t * img = lv_image_create(g_next_hit);
        lv_image_set_src(img, src_next);
        lv_obj_set_pos(img, 12, 8);
        lv_obj_clear_flag(img, LV_OBJ_FLAG_CLICKABLE);
    }

    g_mode_hit = ui_obj(panel, 330, 68, 90, 64);
    lv_obj_add_flag(g_mode_hit, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(g_mode_hit, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_set_style_bg_color(g_mode_hit, lv_color_white(), 0);
    lv_obj_set_style_bg_opa(g_mode_hit, 12, LV_STATE_PRESSED);
    lv_obj_set_style_radius(g_mode_hit, 16, 0);
    lv_obj_add_event_cb(g_mode_hit, mode_clicked_cb, LV_EVENT_SHORT_CLICKED, NULL);
    g_mode_label = lv_label_create(g_mode_hit);
    lv_label_set_text(g_mode_label, "列表循环");
    set_font(g_mode_label, g_font_12);
    lv_obj_set_style_text_color(g_mode_label, lv_color_hex(0xB9C2D2), 0);
    lv_obj_center(g_mode_label);
    (void) 0;
}

void shelf_music_ui_build(lv_obj_t * parent, const shelf_app_t * app)
{
    shelf_music_ui_reset();
    g_play_src[0] = '\0';
    g_pause_src[0] = '\0';
    g_last_pos_sec = (uint64_t) -1;
    g_last_dur_sec = (uint64_t) -1;
    build_music_view(parent, app);
    try_load_list();
    shelf_music_ui_update();
}

void shelf_music_ui_reset(void)
{
    shelf_audio_free_list(g_tracks, g_track_count);
    g_tracks = NULL;
    g_track_count = 0;
    g_list = NULL;
    g_list_spacer = NULL;
    g_empty_label = NULL;
    g_subtitle = NULL;
    g_now_title = NULL;
    g_elapsed = NULL;
    g_total_time = NULL;
    g_progress_hit = NULL;
    g_progress_fill = NULL;
    g_mode_hit = NULL;
    g_mode_label = NULL;
    g_play_hit = NULL;
    g_play_icon = NULL;
    g_prev_hit = NULL;
    g_next_hit = NULL;
    g_list_state = 0;
    g_row_first = -1;
    g_highlight = -1;
    g_last_state = -1;
    g_last_mode[0] = '\0';
    g_duration_ms = 0;
    g_last_pos_sec = (uint64_t) -1;
    g_last_dur_sec = (uint64_t) -1;
    g_last_title[0] = '\0';
    g_last_subtitle[0] = '\0';
    g_last_empty[0] = '\0';
    memset(g_row_slots, 0, sizeof(g_row_slots));
    for (int i = 0; i < LIST_POOL; i++) g_row_track[i] = -1;
}

void shelf_music_ui_update(void)
{
    if (!g_list) return;

    try_load_list();

    shelf_audio_state_t st;
    bool have = shelf_audio_read_state(&st);

    if (!have) {
        g_duration_ms = 0;
        set_label_if_changed(g_subtitle, g_last_subtitle, sizeof(g_last_subtitle),
                             "后台音乐服务未运行");
        set_empty_label("等待后台音乐服务…");
        return;
    }

    char sub[160];
    if (st.scanning) snprintf(sub, sizeof(sub), "正在扫描曲库…");
    else if (st.total > 0) snprintf(sub, sizeof(sub), "%d 首曲目 · 后台音乐服务", st.total);
    else snprintf(sub, sizeof(sub), "没有找到音乐");
    set_label_if_changed(g_subtitle, g_last_subtitle, sizeof(g_last_subtitle), sub);

    g_duration_ms = st.duration_ms;
    if (st.mode[0] && strcmp(st.mode, g_last_mode) != 0) {
        snprintf(g_last_mode, sizeof(g_last_mode), "%s", st.mode);
        if (g_mode_label) lv_label_set_text(g_mode_label, mode_label(st.mode));
    }

    if (g_list_state == 3 && g_track_count > 0) {
        set_empty_label("");
    } else if (st.scanning) {
        set_empty_label("正在扫描曲库…\n\n首次扫描会读取标签，请稍候");
    } else if (g_list_state == 2) {
        set_empty_label("没有找到音乐\n\n把音乐放进卡根 Music\n或 .Firmware/shelf/music/");
    } else if (st.total > 0) {
        set_empty_label("正在载入曲库…");
    } else {
        set_empty_label("等待曲库…");
    }

    char now[256];
    if (st.state == SHELF_AUDIO_STOPPED) {
        if (st.error[0]) snprintf(now, sizeof(now), "%s", st.error);
        else snprintf(now, sizeof(now), "未播放");
    } else if (st.title[0]) {
        snprintf(now, sizeof(now), "%s", st.title);
    } else {
        snprintf(now, sizeof(now), "未知曲目");
    }
    if (strcmp(now, g_last_title) != 0) {
        snprintf(g_last_title, sizeof(g_last_title), "%s", now);
        lv_label_set_text(g_now_title, now);
    }

    if (st.state == SHELF_AUDIO_STOPPED || st.duration_ms == 0) {
        lv_obj_set_width(g_progress_fill, 0);
    } else {
        uint64_t pos = st.position_ms;
        if (pos > st.duration_ms) pos = st.duration_ms;
        int w = (int) ((uint64_t) PROGRESS_W * pos / st.duration_ms);
        lv_obj_set_width(g_progress_fill, w);
    }

    uint64_t pos_sec = (st.duration_ms > 0 && st.state != SHELF_AUDIO_STOPPED) ? st.position_ms / 1000 : (uint64_t) -1;
    uint64_t dur_sec = (st.duration_ms > 0 && st.state != SHELF_AUDIO_STOPPED) ? st.duration_ms / 1000 : (uint64_t) -1;
    if (pos_sec != g_last_pos_sec) {
        g_last_pos_sec = pos_sec;
        if (pos_sec == (uint64_t) -1) {
            lv_label_set_text(g_elapsed, "--:--");
        } else {
            char buf[32];
            shelf_audio_format_time(st.position_ms, buf, sizeof(buf));
            lv_label_set_text(g_elapsed, buf);
        }
    }
    if (dur_sec != g_last_dur_sec) {
        g_last_dur_sec = dur_sec;
        if (dur_sec == (uint64_t) -1) {
            lv_label_set_text(g_total_time, "--:--");
        } else {
            char buf[32];
            shelf_audio_format_time(st.duration_ms, buf, sizeof(buf));
            lv_label_set_text(g_total_time, buf);
        }
    }

    if (st.state != g_last_state) {
        g_last_state = st.state;
        const char * src = st.state == SHELF_AUDIO_PLAYING ? g_pause_src : g_play_src;
        if (src && src[0]) lv_image_set_src(g_play_icon, src);
    }

    int want_highlight = st.state == SHELF_AUDIO_STOPPED ? -1 : st.track;
    if (want_highlight >= g_track_count) want_highlight = -1;
    if (want_highlight != g_highlight) {
        g_highlight = want_highlight;
        update_visible_rows(true);
    }
}
static void app_music_create(lv_obj_t * parent, const shelf_app_t * app)
{
    shelf_music_ui_build(parent, app);
}

static const shelf_app_ops_t g_music_app_ops = {
    .id = "music",
    .create = app_music_create,
    .tick = shelf_music_ui_update,
    .destroy = shelf_music_ui_reset,
};
SHELF_APP_REGISTER(g_music_app_ops);