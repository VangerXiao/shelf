#include "shelf_music_ui.h"
#include "shelf_app_api.h"
#include "shelf_audio.h"
#include "libs/tjpgd/tjpgd.h"

#include <ctype.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <unistd.h>

#define LIST_ROW_H 64
#define LIST_POOL 8
#define LIST_X 16
#define TABS_Y 130
#define TABS_H 34
#define TAB_W 144
#define TAB_GAP 8
#define LIST_Y 170
#define LIST_W (SHELF_W - 32)
#define LIST_H 406
#define PLAYER_X 20
#define PLAYER_Y 588
#define PLAYER_W 440
#define PLAYER_H 140
#define PROGRESS_W 408

#define LYRICS_X 16
#define LYRICS_Y 130
#define LYRICS_W (SHELF_W - 32)
#define LYRICS_H 446
#define LYRIC_SLOTS 7
#define LYRIC_CENTER 3
#define LRC_MAX_LINES 240
#define LRC_TEXT_MAX 256

enum {
    VIEW_SONGS = 0,
    VIEW_ALBUMS = 1,
    VIEW_ARTISTS = 2,
};

typedef struct {
    lv_obj_t * row;
    lv_obj_t * number;
    lv_obj_t * title;
    lv_obj_t * artist;
    lv_obj_t * time;
} row_slot_t;

typedef struct {
    char name[192];
    char sub[192];
    int count;
} group_t;

typedef struct {
    uint64_t time_ms;
    char text[LRC_TEXT_MAX];
} lrc_line_t;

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
static lv_obj_t * g_icon_img;
static lv_obj_t * g_cover_box;
static lv_obj_t * g_cover_img;
static lv_obj_t * g_tabs[3];
static lv_obj_t * g_tab_labels[3];
static lv_obj_t * g_lyrics_btn;
static lv_obj_t * g_lyrics_btn_label;
static lv_obj_t * g_lyrics_panel;
static lv_obj_t * g_lyrics_title;
static lv_obj_t * g_lyrics_msg;
static lv_obj_t * g_lyrics_labels[LYRIC_SLOTS];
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
static char g_last_subtitle[256];
static char g_last_empty[256];
static char g_last_lyrics_title[320];
static char g_play_src[640];
static char g_pause_src[640];
static char g_cover_track[800];
static char g_lrc_track[800];
static uint16_t g_cover_pixels[84 * 84];
static lv_image_dsc_t g_cover_dsc;
static int g_view = VIEW_SONGS;
static int g_drill; /* 0 none, 1 album detail, 2 artist detail */
static char g_filter_album[192];
static char g_filter_artist[192];
static int * g_visible_map;
static int g_visible_songs;
static group_t * g_groups;
static int g_group_count;
static lrc_line_t * g_lrc_lines;
static int g_lrc_count;
static bool g_lrc_timed;
static bool g_lyrics_open;
static int g_lyrics_start = -1;
static int g_lyrics_active = -2;
static bool g_lyrics_force;

static void update_visible_rows(bool force);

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
    if (!label) return;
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

static void clear_view_data(void)
{
    free(g_visible_map);
    g_visible_map = NULL;
    g_visible_songs = 0;
    free(g_groups);
    g_groups = NULL;
    g_group_count = 0;
}

static bool group_mode(void)
{
    return g_view != VIEW_SONGS && g_drill == 0;
}

static int current_row_count(void)
{
    return group_mode() ? g_group_count : g_visible_songs;
}

static const char * track_album_artist(const shelf_audio_track_t * t)
{
    if (t->album_artist[0]) return t->album_artist;
    if (t->artist[0]) return t->artist;
    return "未知艺术家";
}

static const char * track_album_name(const shelf_audio_track_t * t)
{
    return t->album[0] ? t->album : "未知专辑";
}

static void build_view_data(void)
{
    clear_view_data();
    if (!g_tracks || g_track_count <= 0) {
        if (g_list_spacer) lv_obj_set_height(g_list_spacer, 0);
        g_row_first = -1;
        for (int i = 0; i < LIST_POOL; i++) g_row_track[i] = -1;
        update_visible_rows(true);
        return;
    }

    if (g_view == VIEW_SONGS) {
        g_drill = 0;
        g_visible_map = (int *) malloc((size_t) g_track_count * sizeof(int));
        if (g_visible_map) {
            for (int i = 0; i < g_track_count; i++) g_visible_map[i] = i;
            g_visible_songs = g_track_count;
        }
    } else if (g_drill) {
        g_visible_map = (int *) malloc((size_t) g_track_count * sizeof(int));
        if (g_visible_map) {
            for (int i = 0; i < g_track_count; i++) {
                const shelf_audio_track_t * t = &g_tracks[i];
                if (g_drill == 1) {
                    if (strcasecmp(track_album_name(t), g_filter_album) != 0 ||
                        strcasecmp(track_album_artist(t), g_filter_artist) != 0)
                        continue;
                } else if (strcasecmp(track_album_artist(t), g_filter_artist) != 0) {
                    continue;
                }
                g_visible_map[g_visible_songs++] = i;
            }
        }
        if (g_visible_songs == 0) {
            free(g_visible_map);
            g_visible_map = NULL;
            g_drill = 0;
        }
    }

    if (g_view != VIEW_SONGS && g_drill == 0) {
        g_groups = (group_t *) malloc((size_t) g_track_count * sizeof(group_t));
        if (g_groups) {
            int i = 0;
            while (i < g_track_count) {
                const char * aname = track_album_artist(&g_tracks[i]);
                const char * album = track_album_name(&g_tracks[i]);
                int j = i + 1;
                while (j < g_track_count) {
                    const char * an2 = track_album_artist(&g_tracks[j]);
                    const char * al2 = track_album_name(&g_tracks[j]);
                    if (strcasecmp(aname, an2) != 0) break;
                    if (g_view == VIEW_ALBUMS && strcasecmp(album, al2) != 0) break;
                    j++;
                }
                group_t * grp = &g_groups[g_group_count++];
                memset(grp, 0, sizeof(*grp));
                if (g_view == VIEW_ALBUMS) {
                    snprintf(grp->name, sizeof(grp->name), "%s", album);
                    snprintf(grp->sub, sizeof(grp->sub), "%s", aname);
                } else {
                    snprintf(grp->name, sizeof(grp->name), "%s", aname);
                }
                grp->count = j - i;
                i = j;
            }
        }
    }

    if (g_list_spacer)
        lv_obj_set_height(g_list_spacer, current_row_count() * LIST_ROW_H);
    g_row_first = -1;
    for (int i = 0; i < LIST_POOL; i++) g_row_track[i] = -1;
    if (g_list) {
        lv_obj_update_layout(g_list);
        lv_obj_scroll_to_y(g_list, 0, LV_ANIM_OFF);
    }
    update_visible_rows(true);
}

static void update_tabs(void)
{
    for (int i = 0; i < 3; i++) {
        if (!g_tabs[i]) continue;
        bool sel = i == g_view;
        lv_obj_set_style_bg_opa(g_tabs[i], sel ? 26 : 8, 0);
        if (g_tab_labels[i]) {
            lv_obj_set_style_text_color(g_tab_labels[i],
                                        sel ? lv_color_white() : lv_color_hex(0xB9C2D2), 0);
        }
    }
}

static void tab_clicked_cb(lv_event_t * e)
{
    int idx = (int) (intptr_t) lv_event_get_user_data(e);
    if (idx < 0 || idx > 2) return;
    int new_view = idx;
    int new_drill = 0;
    if (idx != VIEW_SONGS && g_view == idx && g_drill != 0)
        new_drill = 0;
    if (new_view == g_view && new_drill == g_drill) return;
    g_view = new_view;
    g_drill = new_drill;
    g_highlight = -1;
    g_last_subtitle[0] = '\0';
    update_tabs();
    build_view_data();
    shelf_log("music UI: view %s",
              g_view == VIEW_ALBUMS ? "albums" :
              g_view == VIEW_ARTISTS ? "artists" : "songs");
}

static void row_clicked_cb(lv_event_t * e)
{
    row_slot_t * slot = (row_slot_t *) lv_event_get_user_data(e);
    int slot_index = (int) (slot - g_row_slots);
    if (slot_index < 0 || slot_index >= LIST_POOL) return;
    int id = g_row_track[slot_index];
    if (id < 0) return;
    if (group_mode()) {
        if (id >= g_group_count) return;
        const group_t * grp = &g_groups[id];
        if (g_view == VIEW_ALBUMS) {
            snprintf(g_filter_album, sizeof(g_filter_album), "%s", grp->name);
            snprintf(g_filter_artist, sizeof(g_filter_artist), "%s", grp->sub);
            g_drill = 1;
            shelf_log("music UI: album %s / %s", grp->sub, grp->name);
        } else {
            snprintf(g_filter_artist, sizeof(g_filter_artist), "%s", grp->name);
            g_filter_album[0] = '\0';
            g_drill = 2;
            shelf_log("music UI: artist %s", grp->name);
        }
        g_last_subtitle[0] = '\0';
        build_view_data();
        return;
    }
    if (id >= 0 && id < g_track_count)
        shelf_audio_command("play %d", id);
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
    int n = current_row_count();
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

    bool groups = group_mode();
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
        int id = groups ? index : g_visible_map[index];
        if (g_row_track[i] != id) {
            g_row_track[i] = id;
            if (groups) {
                const group_t * grp = &g_groups[id];
                char sub[192] = "";
                char count[32] = "";
                if (g_view == VIEW_ALBUMS) {
                    snprintf(sub, sizeof(sub), "%s", grp->sub);
                    snprintf(count, sizeof(count), "%d 首", grp->count);
                } else {
                    snprintf(sub, sizeof(sub), "%d 首曲目", grp->count);
                }
                lv_label_set_text(slot->number, "");
                lv_label_set_text(slot->title, grp->name);
                lv_label_set_text(slot->artist, sub);
                lv_label_set_text(slot->time, count);
            } else {
                const shelf_audio_track_t * t = &g_tracks[id];
                char number[16];
                snprintf(number, sizeof(number), "%d", index + 1);
                lv_label_set_text(slot->number, number);
                lv_label_set_text(slot->title, t->title);
                const char * sub = t->artist[0] ? t->artist : t->album;
                lv_label_set_text(slot->artist, sub);
                char duration[32] = "";
                if (t->duration_ms > 0)
                    shelf_audio_format_time(t->duration_ms, duration, sizeof(duration));
                lv_label_set_text(slot->time, duration);
            }
        }
        bool hl = !groups && id == g_highlight;
        lv_obj_set_style_bg_opa(slot->row, hl ? 20 : 0, 0);
    }
}

static void list_scroll_cb(lv_event_t * e)
{
    if (lv_event_get_code(e) == LV_EVENT_SCROLL) update_visible_rows(false);
}

/* ------------------------------------------------------------- lyrics */

static void lrc_clear(void)
{
    free(g_lrc_lines);
    g_lrc_lines = NULL;
    g_lrc_count = 0;
    g_lrc_timed = false;
    g_lyrics_start = -1;
    g_lyrics_active = -2;
    g_lyrics_force = true;
}

static bool lrc_add_line(lrc_line_t ** arr, int * count, int * cap,
                         uint64_t time_ms, const char * text)
{
    if (*count >= LRC_MAX_LINES) return false;
    if (*count == *cap) {
        int ncap = *cap ? *cap * 2 : 32;
        if (ncap > LRC_MAX_LINES) ncap = LRC_MAX_LINES;
        lrc_line_t * grown = (lrc_line_t *) realloc(*arr, (size_t) ncap * sizeof(*grown));
        if (!grown) return false;
        *arr = grown;
        *cap = ncap;
    }
    lrc_line_t * line = &(*arr)[(*count)++];
    line->time_ms = time_ms;
    snprintf(line->text, sizeof(line->text), "%s", text);
    return true;
}

static bool lrc_parse_stamp(const char * s, uint64_t * out_ms)
{
    while (*s == ' ' || *s == '\t') s++;
    if (!isdigit((unsigned char) *s)) return false;
    int mm = 0;
    while (isdigit((unsigned char) *s)) { mm = mm * 10 + (*s - '0'); s++; }
    if (*s != ':') return false;
    s++;
    if (!isdigit((unsigned char) *s)) return false;
    int ss = 0;
    while (isdigit((unsigned char) *s)) { ss = ss * 10 + (*s - '0'); s++; }
    if (ss >= 60) return false;
    int ms = 0;
    if (*s == '.' || *s == ':') {
        s++;
        int digits = 0;
        while (isdigit((unsigned char) *s) && digits < 3) {
            ms = ms * 10 + (*s - '0');
            digits++;
            s++;
        }
        while (isdigit((unsigned char) *s)) s++;
        while (digits < 3) { ms *= 10; digits++; }
    }
    while (*s == ' ' || *s == '\t') s++;
    if (*s) return false;
    *out_ms = ((uint64_t) mm * 60ull + (uint64_t) ss) * 1000ull + (uint64_t) ms;
    return true;
}

static int lrc_cmp(const void * a, const void * b)
{
    const lrc_line_t * x = (const lrc_line_t *) a;
    const lrc_line_t * y = (const lrc_line_t *) b;
    if (x->time_ms < y->time_ms) return -1;
    if (x->time_ms > y->time_ms) return 1;
    return 0;
}

static void lrc_trim(char * s)
{
    size_t n = strlen(s);
    while (n > 0 && (s[n - 1] == '\n' || s[n - 1] == '\r' ||
                     s[n - 1] == ' ' || s[n - 1] == '\t'))
        s[--n] = '\0';
}

static void lrc_parse_file(FILE * f)
{
    lrc_line_t * lines = NULL;
    int count = 0, cap = 0;
    int offset_ms = 0;
    bool timed_any = false;
    bool first = true;
    char buf[1024];

    while (fgets(buf, sizeof(buf), f)) {
        char * s = buf;
        if (first) {
            first = false;
            if ((unsigned char) s[0] == 0xEF && (unsigned char) s[1] == 0xBB &&
                (unsigned char) s[2] == 0xBF)
                s += 3;
        }
        lrc_trim(s);
        while (*s == ' ' || *s == '\t') s++;
        if (!*s) continue;

        uint64_t stamps[16];
        int ns = 0;
        bool saw_bracket = false;
        bool is_meta = false;
        char * p = s;
        while (*p == '[') {
            saw_bracket = true;
            char * end = strchr(p, ']');
            if (!end) break;
            *end = '\0';
            char * inner = p + 1;
            if (inner[0] && !isdigit((unsigned char) inner[0]) && strchr(inner, ':')) {
                char * colon = strchr(inner, ':');
                *colon = '\0';
                const char * val = colon + 1;
                if (strcasecmp(inner, "offset") == 0)
                    offset_ms = atoi(val);
                is_meta = true;
            } else {
                uint64_t ms = 0;
                if (lrc_parse_stamp(inner, &ms) && ns < 16)
                    stamps[ns++] = ms;
            }
            p = end + 1;
            while (*p == ' ' || *p == '\t') p++;
        }

        char * text = p;
        lrc_trim(text);
        if (!text[0]) continue;
        if (ns == 0) {
            if (is_meta || saw_bracket) continue;
            if (!lrc_add_line(&lines, &count, &cap, 0, text)) break;
        } else {
            timed_any = true;
            for (int i = 0; i < ns; i++) {
                if (!lrc_add_line(&lines, &count, &cap, stamps[i], text)) break;
            }
            if (count >= LRC_MAX_LINES) break;
        }
    }

    for (int i = 0; i < count; i++) {
        int64_t t = (int64_t) lines[i].time_ms + (int64_t) offset_ms;
        if (t < 0) t = 0;
        lines[i].time_ms = (uint64_t) t;
    }
    if (timed_any && count > 1)
        qsort(lines, (size_t) count, sizeof(lines[0]), lrc_cmp);
    g_lrc_lines = lines;
    g_lrc_count = count;
    g_lrc_timed = timed_any;
    g_lyrics_start = -1;
    g_lyrics_active = -2;
    g_lyrics_force = true;
}

static bool lrc_base_path(const char * track_path, char * out, size_t size)
{
    if (!track_path || !track_path[0]) return false;
    const char * slash = strrchr(track_path, '/');
    const char * base = slash ? slash + 1 : track_path;
    const char * dot = strrchr(base, '.');
    size_t prefix = (dot && dot != base) ? (size_t) (dot - track_path) : strlen(track_path);
    if (prefix + 1 > size) return false;
    memcpy(out, track_path, prefix);
    out[prefix] = '\0';
    return true;
}

static void lyrics_load_for(const char * track_path)
{
    const char * key = (track_path && track_path[0]) ? track_path : "";
    if (strcmp(key, g_lrc_track) == 0) return;
    lrc_clear();
    snprintf(g_lrc_track, sizeof(g_lrc_track), "%s", key);
    if (!key[0]) return;

    char base[800];
    if (!lrc_base_path(key, base, sizeof(base))) return;
    char path[820];
    snprintf(path, sizeof(path), "%s.lrc", base);
    FILE * f = fopen(path, "rb");
    if (!f) {
        snprintf(path, sizeof(path), "%s.LRC", base);
        f = fopen(path, "rb");
    }
    if (!f) {
        shelf_log("music UI: no lyrics for %s", key);
        return;
    }
    lrc_parse_file(f);
    fclose(f);
    shelf_log("music UI: lyrics %d lines from %s", g_lrc_count, path);
}

static int lrc_find_active(uint64_t pos_ms)
{
    if (!g_lrc_timed || g_lrc_count <= 0) return -1;
    int lo = 0, hi = g_lrc_count - 1, ans = -1;
    while (lo <= hi) {
        int mid = (lo + hi) / 2;
        if (g_lrc_lines[mid].time_ms <= pos_ms) {
            ans = mid;
            lo = mid + 1;
        } else {
            hi = mid - 1;
        }
    }
    return ans;
}

static void lyrics_render(const shelf_audio_state_t * st, bool have_track)
{
    if (!g_lyrics_panel) return;
    bool stopped = !have_track || st->state == SHELF_AUDIO_STOPPED;
    char title[320];
    if (stopped) snprintf(title, sizeof(title), "歌词 · 未播放");
    else snprintf(title, sizeof(title), "歌词 · %s", st->title[0] ? st->title : "未知曲目");
    set_label_if_changed(g_lyrics_title, g_last_lyrics_title,
                         sizeof(g_last_lyrics_title), title);

    if (stopped || g_lrc_count == 0) {
        for (int i = 0; i < LYRIC_SLOTS; i++) {
            if (g_lyrics_labels[i]) lv_obj_add_flag(g_lyrics_labels[i], LV_OBJ_FLAG_HIDDEN);
        }
        if (g_lyrics_msg) {
            lv_label_set_text(g_lyrics_msg, stopped ? "暂无播放歌曲" :
                              "未找到歌词\n把同名 .lrc 文件放到歌曲目录");
            lv_obj_clear_flag(g_lyrics_msg, LV_OBJ_FLAG_HIDDEN);
        }
        g_lyrics_start = -1;
        g_lyrics_active = -2;
        return;
    }
    if (g_lyrics_msg) lv_obj_add_flag(g_lyrics_msg, LV_OBJ_FLAG_HIDDEN);

    int active = g_lrc_timed ? lrc_find_active(st->position_ms) : -1;
    int start = g_lyrics_start;
    if (active >= 0) {
        start = active - LYRIC_CENTER;
        if (start < 0) start = 0;
        if (start > g_lrc_count - LYRIC_SLOTS) start = g_lrc_count - LYRIC_SLOTS;
        if (start < 0) start = 0;
    } else if (start < 0) {
        start = 0;
    }
    if (!g_lyrics_force && start == g_lyrics_start && active == g_lyrics_active)
        return;
    g_lyrics_start = start;
    g_lyrics_active = active;
    g_lyrics_force = false;
    for (int i = 0; i < LYRIC_SLOTS; i++) {
        lv_obj_t * label = g_lyrics_labels[i];
        if (!label) continue;
        int idx = start + i;
        if (idx < 0 || idx >= g_lrc_count) {
            lv_obj_add_flag(label, LV_OBJ_FLAG_HIDDEN);
            continue;
        }
        lv_label_set_text(label, g_lrc_lines[idx].text);
        lv_obj_clear_flag(label, LV_OBJ_FLAG_HIDDEN);
        bool cur = idx == active;
        set_font(label, cur && g_font_18 ? g_font_18 : g_font_14);
        lv_obj_set_style_text_color(label, cur ? lv_color_white()
                                               : lv_color_hex(0x9AA6B8), 0);
        lv_obj_set_style_text_opa(label, cur ? LV_OPA_COVER : 190, 0);
    }
}

static void lyrics_toggle_cb(lv_event_t * e)
{
    (void) e;
    if (!g_lyrics_panel) return;
    g_lyrics_open = !g_lyrics_open;
    if (g_lyrics_open) {
        lv_obj_clear_flag(g_lyrics_panel, LV_OBJ_FLAG_HIDDEN);
        if (g_lyrics_btn_label) lv_label_set_text(g_lyrics_btn_label, "返回");
        g_lyrics_force = true;
    } else {
        lv_obj_add_flag(g_lyrics_panel, LV_OBJ_FLAG_HIDDEN);
        if (g_lyrics_btn_label) lv_label_set_text(g_lyrics_btn_label, "歌词");
    }
    shelf_music_ui_update();
}

/* ------------------------------------------------------------- cover */

typedef struct {
    FILE * f;
    uint8_t * out;
    int w;
    int h;
} jpg_ctx_t;

static size_t jpg_cover_in(JDEC * jd, uint8_t * buf, size_t n)
{
    jpg_ctx_t * ctx = (jpg_ctx_t *) jd->device;
    if (!ctx || !ctx->f) return 0;
    if (buf) return fread(buf, 1, n, ctx->f);
    return fseeko(ctx->f, (off_t) n, SEEK_CUR) == 0 ? n : 0;
}

static int jpg_cover_out(JDEC * jd, void * bitmap, JRECT * rect)
{
    jpg_ctx_t * ctx = (jpg_ctx_t *) jd->device;
    if (!ctx || !ctx->out || !bitmap) return 0;
    int x0 = rect->left;
    int y0 = rect->top;
    int rw = (int) rect->right - x0 + 1;
    int rh = (int) rect->bottom - y0 + 1;
    if (rw <= 0 || rh <= 0 || x0 < 0 || y0 < 0 ||
        x0 + rw > ctx->w || y0 + rh > ctx->h)
        return 1;
    const uint8_t * src = (const uint8_t *) bitmap;
    for (int y = 0; y < rh; y++) {
        memcpy(ctx->out + ((size_t) (y0 + y) * (size_t) ctx->w + (size_t) x0) * 3,
               src + (size_t) y * (size_t) rw * 3, (size_t) rw * 3);
    }
    return 1;
}

static bool jpeg_cover_load(const char * path)
{
    FILE * f = fopen(path, "rb");
    if (!f) return false;
    jpg_ctx_t ctx;
    memset(&ctx, 0, sizeof(ctx));
    ctx.f = f;
    const size_t pool_size = 16384;
    void * pool = malloc(pool_size);
    if (!pool) {
        fclose(f);
        return false;
    }
    JDEC jd;
    JRESULT rc = jd_prepare(&jd, jpg_cover_in, pool, pool_size, &ctx);
    if (rc != JDR_OK) {
        free(pool);
        fclose(f);
        return false;
    }
    uint8_t scale = 0;
    while (scale < 3 && (jd.width > (168u << scale) || jd.height > (168u << scale)))
        scale++;
    unsigned factor = 1u << scale;
    int sw = (int) ((jd.width + factor - 1u) >> scale);
    int sh = (int) ((jd.height + factor - 1u) >> scale);
    if (sw <= 0 || sh <= 0 || sw > 256 || sh > 256) {
        free(pool);
        fclose(f);
        return false;
    }
    uint8_t * rgb = (uint8_t *) malloc((size_t) sw * (size_t) sh * 3);
    if (!rgb) {
        free(pool);
        fclose(f);
        return false;
    }
    ctx.out = rgb;
    ctx.w = sw;
    ctx.h = sh;
    rc = jd_decomp(&jd, jpg_cover_out, scale);
    free(pool);
    fclose(f);
    if (rc != JDR_OK) {
        free(rgb);
        return false;
    }
    for (int y = 0; y < 84; y++) {
        int sy0 = y * sh / 84;
        int sy1 = (y + 1) * sh / 84;
        if (sy1 <= sy0) sy1 = sy0 + 1;
        if (sy1 > sh) sy1 = sh;
        for (int x = 0; x < 84; x++) {
            int sx0 = x * sw / 84;
            int sx1 = (x + 1) * sw / 84;
            if (sx1 <= sx0) sx1 = sx0 + 1;
            if (sx1 > sw) sx1 = sw;
            unsigned r = 0, g = 0, b = 0, n = 0;
            for (int sy = sy0; sy < sy1; sy++) {
                const uint8_t * row = rgb + ((size_t) sy * (size_t) sw + (size_t) sx0) * 3;
                for (int sx = sx0; sx < sx1; sx++) {
                    /* TJpgDec outputs B,G,R bytes (see tjpgd.c). */
                    b += row[0];
                    g += row[1];
                    r += row[2];
                    row += 3;
                    n++;
                }
            }
            if (n == 0) n = 1;
            unsigned r8 = r / n, g8 = g / n, b8 = b / n;
            g_cover_pixels[y * 84 + x] = (uint16_t) (((r8 >> 3) << 11) |
                                                     ((g8 >> 2) << 5) |
                                                     (b8 >> 3));
        }
    }
    free(rgb);
    memset(&g_cover_dsc, 0, sizeof(g_cover_dsc));
    g_cover_dsc.header.magic = LV_IMAGE_HEADER_MAGIC;
    g_cover_dsc.header.cf = LV_COLOR_FORMAT_RGB565;
    g_cover_dsc.header.w = 84;
    g_cover_dsc.header.h = 84;
    g_cover_dsc.header.stride = 84 * 2;
    g_cover_dsc.data_size = 84 * 84 * 2;
    g_cover_dsc.data = (const uint8_t *) g_cover_pixels;
    return true;
}

static void update_cover(const char * track_path)
{
    if (!g_cover_box || !g_cover_img) return;
    const char * key = (track_path && track_path[0]) ? track_path : "";
    if (strcmp(key, g_cover_track) == 0) return;
    snprintf(g_cover_track, sizeof(g_cover_track), "%s", key);
    if (!key[0]) {
        lv_obj_add_flag(g_cover_box, LV_OBJ_FLAG_HIDDEN);
        if (g_icon_img) lv_obj_clear_flag(g_icon_img, LV_OBJ_FLAG_HIDDEN);
        return;
    }
    char dir[768];
    const char * slash = strrchr(key, '/');
    if (slash) {
        size_t n = (size_t) (slash - key);
        if (n >= sizeof(dir)) n = sizeof(dir) - 1;
        memcpy(dir, key, n);
        dir[n] = '\0';
    } else {
        snprintf(dir, sizeof(dir), ".");
    }
    char found[820] = "";
    char base[800];
    if (lrc_base_path(key, base, sizeof(base))) {
        static const char * const side_ext[] = {
            ".jpg", ".jpeg", ".png", ".JPG", ".JPEG", ".PNG"
        };
        for (size_t i = 0; i < sizeof(side_ext) / sizeof(side_ext[0]); i++) {
            char full[820];
            if (snprintf(full, sizeof(full), "%s%s", base, side_ext[i]) >= (int) sizeof(found))
                continue;
            if (access(full, R_OK) == 0) {
                snprintf(found, sizeof(found), "%s", full);
                break;
            }
        }
    }
    if (!found[0]) {
        static const char * const names[] = {
            "cover.jpg", "cover.jpeg", "cover.png",
            "folder.jpg", "folder.jpeg", "folder.png",
            "album.jpg", "album.png",
            "front.jpg", "front.png",
        };
        for (size_t i = 0; i < sizeof(names) / sizeof(names[0]); i++) {
            char full[800];
            if (snprintf(full, sizeof(full), "%s/%s", dir, names[i]) >= (int) sizeof(full))
                continue;
            if (access(full, R_OK) == 0) {
                snprintf(found, sizeof(found), "%s", full);
                break;
            }
        }
    }
    if (found[0]) {
        const char * ext = strrchr(found, '.');
        bool jpeg = ext && (strcasecmp(ext, ".jpg") == 0 ||
                            strcasecmp(ext, ".jpeg") == 0);
        bool ok = false;
        if (jpeg) {
            /* tjpgd decodes by MCU blocks, which LVGL's transform path cannot
             * scale; decode ourselves and hand LVGL a pre-scaled RGB565 image. */
            ok = jpeg_cover_load(found);
            if (ok) {
                lv_image_set_src(g_cover_img, &g_cover_dsc);
                lv_obj_set_size(g_cover_img, 84, 84);
                lv_obj_set_pos(g_cover_img, 0, 0);
                lv_image_set_inner_align(g_cover_img, LV_IMAGE_ALIGN_DEFAULT);
            } else {
                shelf_log("music UI: cannot decode cover %s", found);
            }
        } else {
            char src[840];
            snprintf(src, sizeof(src), "S:%s", found);
            lv_image_set_src(g_cover_img, src);
            lv_obj_set_size(g_cover_img, 84, 84);
            lv_obj_set_pos(g_cover_img, 0, 0);
            lv_image_set_inner_align(g_cover_img, LV_IMAGE_ALIGN_COVER);
            ok = true;
        }
        if (ok) {
            lv_obj_clear_flag(g_cover_box, LV_OBJ_FLAG_HIDDEN);
            if (g_icon_img) lv_obj_add_flag(g_icon_img, LV_OBJ_FLAG_HIDDEN);
            shelf_log("music UI: cover %s", found);
        } else {
            lv_obj_add_flag(g_cover_box, LV_OBJ_FLAG_HIDDEN);
            if (g_icon_img) lv_obj_clear_flag(g_icon_img, LV_OBJ_FLAG_HIDDEN);
        }
    } else {
        lv_obj_add_flag(g_cover_box, LV_OBJ_FLAG_HIDDEN);
        if (g_icon_img) lv_obj_clear_flag(g_icon_img, LV_OBJ_FLAG_HIDDEN);
    }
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
        clear_view_data();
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
    shelf_log("music UI: loaded %d tracks", count);
    update_tabs();
    build_view_data();
    g_last_subtitle[0] = '\0';
}

static void build_music_view(lv_obj_t * parent, const shelf_app_t * app)
{
    if (app->icon[0]) {
        char src[640];
        snprintf(src, sizeof(src), "S:%s", app->icon);
        if (access(app->icon, R_OK) == 0) {
            g_icon_img = lv_image_create(parent);
            lv_image_set_src(g_icon_img, src);
            lv_obj_set_pos(g_icon_img, 20, 44);
            lv_obj_clear_flag(g_icon_img, LV_OBJ_FLAG_CLICKABLE);
        }
    }
    g_cover_box = ui_obj(parent, 20, 44, 84, 84);
    lv_obj_set_style_radius(g_cover_box, 18, 0);
    lv_obj_set_style_clip_corner(g_cover_box, true, 0);
    lv_obj_set_style_bg_opa(g_cover_box, LV_OPA_TRANSP, 0);
    lv_obj_add_flag(g_cover_box, LV_OBJ_FLAG_HIDDEN);
    g_cover_img = lv_image_create(g_cover_box);
    lv_obj_set_pos(g_cover_img, 0, 0);
    lv_obj_set_size(g_cover_img, 84, 84);
    lv_image_set_inner_align(g_cover_img, LV_IMAGE_ALIGN_COVER);
    lv_obj_clear_flag(g_cover_img, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(g_cover_box, LV_OBJ_FLAG_CLICKABLE);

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

    g_lyrics_btn = ui_obj(parent, 376, 52, 84, 40);
    lv_obj_add_flag(g_lyrics_btn, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(g_lyrics_btn, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_set_style_bg_color(g_lyrics_btn, lv_color_white(), 0);
    lv_obj_set_style_bg_opa(g_lyrics_btn, 14, 0);
    lv_obj_set_style_bg_opa(g_lyrics_btn, 90, LV_STATE_PRESSED);
    lv_obj_set_style_radius(g_lyrics_btn, 14, 0);
    lv_obj_add_event_cb(g_lyrics_btn, lyrics_toggle_cb, LV_EVENT_SHORT_CLICKED, NULL);
    g_lyrics_btn_label = lv_label_create(g_lyrics_btn);
    lv_label_set_text(g_lyrics_btn_label, "歌词");
    set_font(g_lyrics_btn_label, g_font_14);
    lv_obj_set_style_text_color(g_lyrics_btn_label, lv_color_white(), 0);
    lv_obj_center(g_lyrics_btn_label);

    static const char * const tab_text[3] = {"歌曲", "专辑", "艺术家"};
    for (int i = 0; i < 3; i++) {
        lv_obj_t * tab = ui_obj(parent, 16 + i * (TAB_W + TAB_GAP), TABS_Y,
                                TAB_W, TABS_H);
        lv_obj_add_flag(tab, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_clear_flag(tab, LV_OBJ_FLAG_GESTURE_BUBBLE);
        lv_obj_set_style_bg_color(tab, lv_color_white(), 0);
        lv_obj_set_style_bg_opa(tab, 8, 0);
        lv_obj_set_style_radius(tab, 17, 0);
        lv_obj_add_event_cb(tab, tab_clicked_cb, LV_EVENT_SHORT_CLICKED,
                            (void *) (intptr_t) i);
        g_tabs[i] = tab;
        lv_obj_t * lbl = lv_label_create(tab);
        lv_label_set_text(lbl, tab_text[i]);
        set_font(lbl, g_font_14);
        lv_obj_set_style_text_color(lbl, lv_color_hex(0xB9C2D2), 0);
        lv_obj_center(lbl);
        g_tab_labels[i] = lbl;
    }
    update_tabs();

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
        lv_obj_set_size(slot->title, LIST_W - 46 - 68, 26);

        slot->artist = lv_label_create(slot->row);
        set_font(slot->artist, g_font_12);
        lv_obj_set_style_text_color(slot->artist, lv_color_hex(0xB9C2D2), 0);
        lv_label_set_long_mode(slot->artist, LV_LABEL_LONG_MODE_DOTS);
        lv_obj_set_pos(slot->artist, 46, 34);
        lv_obj_set_size(slot->artist, LIST_W - 46 - 68, 18);

        slot->time = lv_label_create(slot->row);
        set_font(slot->time, g_font_12);
        lv_obj_set_style_text_color(slot->time, lv_color_hex(0x9AA6B8), 0);
        lv_obj_set_style_text_align(slot->time, LV_TEXT_ALIGN_RIGHT, 0);
        lv_obj_set_pos(slot->time, LIST_W - 60, 34);
        lv_obj_set_size(slot->time, 48, 18);

        g_row_track[i] = -1;
        lv_obj_add_flag(slot->row, LV_OBJ_FLAG_HIDDEN);
    }
    lv_obj_add_event_cb(g_list, list_scroll_cb, LV_EVENT_SCROLL, NULL);

    g_empty_label = lv_label_create(parent);
    set_font(g_empty_label, g_font_18 ? g_font_18 : g_font_14);
    lv_obj_set_style_text_color(g_empty_label, lv_color_hex(0xC6CFDF), 0);
    lv_obj_set_style_text_align(g_empty_label, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_pos(g_empty_label, LIST_X, 300);
    lv_obj_set_size(g_empty_label, LIST_W, 160);
    lv_label_set_text(g_empty_label, "等待后台音乐服务…");

    g_lyrics_panel = ui_obj(parent, LYRICS_X, LYRICS_Y, LYRICS_W, LYRICS_H);
    lv_obj_set_style_bg_color(g_lyrics_panel, lv_color_hex(0x141D2E), 0);
    lv_obj_set_style_bg_opa(g_lyrics_panel, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(g_lyrics_panel, 24, 0);
    lv_obj_set_style_border_width(g_lyrics_panel, 1, 0);
    lv_obj_set_style_border_color(g_lyrics_panel, lv_color_white(), 0);
    lv_obj_set_style_border_opa(g_lyrics_panel, 24, 0);
    lv_obj_add_flag(g_lyrics_panel, LV_OBJ_FLAG_HIDDEN);
    g_lyrics_title = lv_label_create(g_lyrics_panel);
    lv_label_set_text(g_lyrics_title, "歌词");
    set_font(g_lyrics_title, g_font_14);
    lv_label_set_long_mode(g_lyrics_title, LV_LABEL_LONG_MODE_DOTS);
    lv_obj_set_style_text_color(g_lyrics_title, lv_color_hex(0xB8C0CF), 0);
    lv_obj_set_pos(g_lyrics_title, 22, 16);
    lv_obj_set_size(g_lyrics_title, LYRICS_W - 44, 20);
    for (int i = 0; i < LYRIC_SLOTS; i++) {
        lv_obj_t * lbl = lv_label_create(g_lyrics_panel);
        lv_label_set_text(lbl, "");
        set_font(lbl, g_font_14);
        lv_label_set_long_mode(lbl, LV_LABEL_LONG_MODE_DOTS);
        lv_obj_set_style_text_align(lbl, LV_TEXT_ALIGN_CENTER, 0);
        lv_obj_set_style_text_color(lbl, lv_color_hex(0x9AA6B8), 0);
        lv_obj_set_pos(lbl, 20, 58 + i * 46);
        lv_obj_set_size(lbl, LYRICS_W - 40, 28);
        lv_obj_add_flag(lbl, LV_OBJ_FLAG_HIDDEN);
        g_lyrics_labels[i] = lbl;
    }
    g_lyrics_msg = lv_label_create(g_lyrics_panel);
    lv_label_set_text(g_lyrics_msg, "未找到歌词\n把同名 .lrc 文件放到歌曲目录");
    set_font(g_lyrics_msg, g_font_14);
    lv_obj_set_style_text_align(g_lyrics_msg, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_style_text_color(g_lyrics_msg, lv_color_hex(0xB9C2D2), 0);
    lv_obj_set_pos(g_lyrics_msg, 20, 190);
    lv_obj_set_size(g_lyrics_msg, LYRICS_W - 40, 80);
    lv_obj_add_flag(g_lyrics_msg, LV_OBJ_FLAG_HIDDEN);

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
    g_icon_img = NULL;
    g_cover_box = NULL;
    g_cover_img = NULL;
    for (int i = 0; i < 3; i++) {
        g_tabs[i] = NULL;
        g_tab_labels[i] = NULL;
    }
    g_lyrics_btn = NULL;
    g_lyrics_btn_label = NULL;
    g_lyrics_panel = NULL;
    g_lyrics_title = NULL;
    g_lyrics_msg = NULL;
    for (int i = 0; i < LYRIC_SLOTS; i++) g_lyrics_labels[i] = NULL;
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
    g_last_lyrics_title[0] = '\0';
    g_cover_track[0] = '\0';
    g_lrc_track[0] = '\0';
    g_view = VIEW_SONGS;
    g_drill = 0;
    g_filter_album[0] = '\0';
    g_filter_artist[0] = '\0';
    clear_view_data();
    lrc_clear();
    g_lrc_track[0] = '\0';
    g_lyrics_open = false;
    g_lyrics_force = true;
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
        update_cover(NULL);
        set_label_if_changed(g_subtitle, g_last_subtitle, sizeof(g_last_subtitle),
                             "后台音乐服务未运行");
        set_empty_label("等待后台音乐服务…");
        return;
    }

    char sub[256];
    if (st.scanning) {
        snprintf(sub, sizeof(sub), "正在扫描曲库…");
    } else if (st.total > 0) {
        if (g_drill == 1)
            snprintf(sub, sizeof(sub), "专辑 · %s", g_filter_album);
        else if (g_drill == 2)
            snprintf(sub, sizeof(sub), "艺术家 · %s", g_filter_artist);
        else if (g_view == VIEW_ALBUMS)
            snprintf(sub, sizeof(sub), "%d 张专辑 · 点选查看", g_group_count);
        else if (g_view == VIEW_ARTISTS)
            snprintf(sub, sizeof(sub), "%d 位艺术家 · 点选查看", g_group_count);
        else
            snprintf(sub, sizeof(sub), "%d 首曲目 · 后台音乐服务", st.total);
    } else {
        snprintf(sub, sizeof(sub), "没有找到音乐");
    }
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

    const char * cur_path = NULL;
    if (st.state != SHELF_AUDIO_STOPPED && st.track >= 0 &&
        st.track < g_track_count && g_tracks)
        cur_path = g_tracks[st.track].path;
    update_cover(cur_path);
    if (g_lyrics_open) {
        lyrics_load_for(cur_path ? cur_path : "");
        lyrics_render(&st, cur_path != NULL);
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
