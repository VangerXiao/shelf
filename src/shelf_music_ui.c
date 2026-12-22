#include "shelf_music_ui.h"
#include "shelf_audio.h"

#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>

#define MUSIC_MAX_ROWS 200
#define PLAYER_X 20
#define PLAYER_Y 588
#define PLAYER_W 440
#define PLAYER_H 140
#define PROGRESS_W 408

static lv_obj_t * g_list;
static lv_obj_t * g_subtitle;
static lv_obj_t * g_now_title;
static lv_obj_t * g_elapsed;
static lv_obj_t * g_total_time;
static lv_obj_t * g_progress_fill;
static lv_obj_t * g_play_hit;
static lv_obj_t * g_play_icon;
static lv_obj_t * g_prev_hit;
static lv_obj_t * g_next_hit;
static lv_obj_t * g_rows[MUSIC_MAX_ROWS];
static int g_row_count;
static char ** g_paths;
static int g_path_count;
static int g_list_state; /* 0 unknown, 1 missing, 2 empty, 3 loaded */
static int g_highlight = -1;
static int g_last_state = -1;
static uint64_t g_last_pos_sec = (uint64_t) -1;
static uint64_t g_last_dur_sec = (uint64_t) -1;
static char g_last_title[256];
static char g_last_error[256];
static char g_last_subtitle[160];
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

static void row_clicked_cb(lv_event_t * e)
{
    int index = (int) (intptr_t) lv_event_get_user_data(e);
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

static void update_highlight(int track)
{
    if (track == g_highlight) return;
    g_highlight = track;
    for (int i = 0; i < g_row_count; i++) {
        if (!g_rows[i]) continue;
        lv_obj_set_style_bg_opa(g_rows[i], i == track ? 20 : 0, 0);
    }
}

static void show_empty_message(const char * title, const char * hint)
{
    lv_obj_clean(g_list);
    g_row_count = 0;
    lv_obj_t * box = ui_obj(g_list, 0, 0, SHELF_W - 32, 240);
    lv_obj_set_style_bg_opa(box, LV_OPA_TRANSP, 0);

    lv_obj_t * t = lv_label_create(box);
    lv_label_set_text(t, title);
    set_font(t, g_font_18 ? g_font_18 : g_font_14);
    lv_obj_set_style_text_color(t, lv_color_white(), 0);
    lv_obj_align(t, LV_ALIGN_CENTER, 0, -18);

    lv_obj_t * h = lv_label_create(box);
    lv_label_set_text(h, hint);
    set_font(h, g_font_12);
    lv_obj_set_style_text_color(h, lv_color_hex(0xB9C2D2), 0);
    lv_obj_set_style_text_align(h, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_align(h, LV_ALIGN_CENTER, 0, 26);
}

static void build_rows(void)
{
    lv_obj_clean(g_list);
    g_row_count = 0;
    g_highlight = -1;

    int show = g_path_count;
    if (show > MUSIC_MAX_ROWS) show = MUSIC_MAX_ROWS;
    for (int i = 0; i < show; i++) {
        char title[256];
        shelf_audio_track_title(g_paths[i], title, sizeof(title));

        lv_obj_t * row = lv_obj_create(g_list);
        lv_obj_remove_style_all(row);
        lv_obj_set_size(row, SHELF_W - 32, 64);
        lv_obj_clear_flag(row, LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_add_flag(row, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_set_style_radius(row, 14, 0);
        lv_obj_set_style_bg_color(row, lv_color_white(), 0);
        lv_obj_set_style_bg_opa(row, 0, 0);
        lv_obj_set_style_bg_opa(row, 18, LV_STATE_PRESSED);
        lv_obj_add_event_cb(row, row_clicked_cb, LV_EVENT_SHORT_CLICKED, (void *) (intptr_t) i);

        char number[16];
        snprintf(number, sizeof(number), "%d", i + 1);
        lv_obj_t * num = lv_label_create(row);
        lv_label_set_text(num, number);
        set_font(num, g_font_14);
        lv_obj_set_style_text_color(num, lv_color_hex(0x9AA6B8), 0);
        lv_obj_set_pos(num, 12, 21);

        lv_obj_t * label = lv_label_create(row);
        lv_label_set_text(label, title);
        set_font(label, g_font_18 ? g_font_18 : g_font_14);
        lv_obj_set_style_text_color(label, lv_color_white(), 0);
        lv_label_set_long_mode(label, LV_LABEL_LONG_MODE_DOTS);
        lv_obj_set_pos(label, 48, 17);
        lv_obj_set_size(label, SHELF_W - 32 - 48 - 12, 30);

        g_rows[g_row_count++] = row;
    }
    if (g_path_count > MUSIC_MAX_ROWS)
        shelf_log("music UI: showing first %d of %d tracks", MUSIC_MAX_ROWS, g_path_count);
}

static void try_load_list(void)
{
    if (g_list_state == 2 || g_list_state == 3) return;
    if (access(SHELFD_LIST, F_OK) != 0) {
        g_list_state = 1;
        return;
    }

    char ** paths = NULL;
    int count = 0;
    shelf_audio_read_list(&paths, &count);
    if (count <= 0) {
        shelf_audio_free_list(paths, count);
        g_list_state = 2;
        show_empty_message("没有找到音乐", "把 .flac / .mp3 / .wav 放进\n.Firmware/shelf/music/");
        shelf_log("music UI: playlist is empty");
        return;
    }

    g_paths = paths;
    g_path_count = count;
    g_list_state = 3;
    build_rows();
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
    lv_obj_set_pos(g_list, 16, 144);
    lv_obj_set_size(g_list, SHELF_W - 32, 432);
    lv_obj_set_style_bg_opa(g_list, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(g_list, 0, 0);
    lv_obj_set_style_pad_all(g_list, 0, 0);
    lv_obj_set_style_pad_row(g_list, 0, 0);
    lv_obj_add_flag(g_list, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_scroll_dir(g_list, LV_DIR_VER);
    lv_obj_set_scrollbar_mode(g_list, LV_SCROLLBAR_MODE_OFF);
    lv_obj_set_flex_flow(g_list, LV_FLEX_FLOW_COLUMN);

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
    lv_obj_set_style_text_color(g_now_title, lv_color_white(), 0);
    lv_label_set_long_mode(g_now_title, LV_LABEL_LONG_MODE_DOTS);
    lv_obj_set_pos(g_now_title, 16, 10);
    lv_obj_set_size(g_now_title, PROGRESS_W, 26);

    lv_obj_t * track = ui_obj(panel, 16, 42, PROGRESS_W, 4);
    lv_obj_set_style_bg_color(track, lv_color_white(), 0);
    lv_obj_set_style_bg_opa(track, 36, 0);
    lv_obj_set_style_radius(track, 2, 0);
    g_progress_fill = ui_obj(track, 0, 0, 0, 4);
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
    lv_obj_add_event_cb(g_next_hit, next_clicked_cb, LV_EVENT_SHORT_CLICKED, NULL);
    char src_next[640];
    if (asset_src("music_next.png", src_next, sizeof(src_next))) {
        lv_obj_t * img = lv_image_create(g_next_hit);
        lv_image_set_src(img, src_next);
        lv_obj_set_pos(img, 12, 8);
        lv_obj_clear_flag(img, LV_OBJ_FLAG_CLICKABLE);
    }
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
    if (g_paths) {
        shelf_audio_free_list(g_paths, g_path_count);
        g_paths = NULL;
    }
    g_path_count = 0;
    g_row_count = 0;
    g_list = NULL;
    g_subtitle = NULL;
    g_now_title = NULL;
    g_elapsed = NULL;
    g_total_time = NULL;
    g_progress_fill = NULL;
    g_play_hit = NULL;
    g_play_icon = NULL;
    g_prev_hit = NULL;
    g_next_hit = NULL;
    g_list_state = 0;
    g_highlight = -1;
    g_last_state = -1;
    g_last_pos_sec = (uint64_t) -1;
    g_last_dur_sec = (uint64_t) -1;
    g_last_title[0] = '\0';
    g_last_error[0] = '\0';
    g_last_subtitle[0] = '\0';
    memset(g_rows, 0, sizeof(g_rows));
}

void shelf_music_ui_update(void)
{
    if (!g_list) return;

    try_load_list();

    shelf_audio_state_t st;
    bool have = shelf_audio_read_state(&st);
    if (!have) {
        set_label_if_changed(g_subtitle, g_last_subtitle, sizeof(g_last_subtitle),
                             "后台音乐服务未运行");
        return;
    }

    char sub[160];
    if (st.total > 0) snprintf(sub, sizeof(sub), "%d 首曲目 · 后台音乐服务", st.total);
    else snprintf(sub, sizeof(sub), "后台音乐服务");
    set_label_if_changed(g_subtitle, g_last_subtitle, sizeof(g_last_subtitle), sub);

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
    if (strcmp(st.error, g_last_error) != 0) {
        snprintf(g_last_error, sizeof(g_last_error), "%s", st.error);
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
    if (want_highlight >= 0 && want_highlight >= MUSIC_MAX_ROWS) want_highlight = -1;
    update_highlight(want_highlight);
}
