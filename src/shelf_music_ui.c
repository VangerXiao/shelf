#include "shelf_music_ui.h"
#include "shelf_app_api.h"
#include "shelf_audio.h"
#include "shelf_artist.h"
#include "shelf_embedded.h"
#include "shelf_lyrics.h"
#include "shelf_music_style.h"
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
#define TAB_W 107
#define TAB_GAP 6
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

enum {
    VIEW_SONGS = 0,
    VIEW_ALBUMS = 1,
    VIEW_ARTISTS = 2,
    VIEW_SINGERS = 3,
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
    char name[SHELF_ARTIST_NAME_MAX];
    int track;
} artist_pair_t;

static lv_obj_t * g_bg_panel;
static lv_obj_t * g_title_big;
static lv_obj_t * g_title_small;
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
static lv_obj_t * g_tabs[4];
static lv_obj_t * g_tab_labels[4];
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
static char g_embed_cover_path[900];
static unsigned g_embed_cover_seq;
static char g_lyrics_track_key[800];
static uint16_t g_cover_pixels[84 * 84];
static lv_image_dsc_t g_cover_dsc;
static int g_style = SHELF_MUSIC_STYLE_APPLE;
#ifdef HOST_PREVIEW
static int g_preview_style = -1;
#endif
static int g_view = VIEW_SONGS;
static int g_drill;
static char g_filter_album[192];
static char g_filter_artist[192];
static int * g_visible_map;
static int g_visible_songs;
static group_t * g_groups;
static int g_group_count;
static shelf_lyrics_t g_lyrics;
static bool g_lyrics_open;
static int g_lyrics_start = -1;
static int g_lyrics_active = -2;
static bool g_lyrics_force;

static void update_visible_rows(bool force);
static void update_header_collapse(void);

static uint32_t style_accent(void)
{
    if (g_style == SHELF_MUSIC_STYLE_QQ) return 0x2BD8A0;
    if (g_style == SHELF_MUSIC_STYLE_CLASSIC) return 0x7FB8FF;
    return 0xFF375F;
}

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

static const char * track_singer_name(const shelf_audio_track_t * t)
{
    return t->artist[0] ? t->artist : "未知歌手";
}

static unsigned artist_separators_for_view(int view)
{
    if (!shelf_artist_split_artists()) return 0;
    if (view == VIEW_ARTISTS && !shelf_artist_split_album_artists()) return 0;
    return shelf_artist_separators();
}

static int track_view_names(const shelf_audio_track_t * t, int view,
                            char out[][SHELF_ARTIST_NAME_MAX])
{
    const char * base = view == VIEW_SINGERS ? track_singer_name(t)
                                             : track_album_artist(t);
    unsigned seps = artist_separators_for_view(view);
    int n = seps ? shelf_artist_split_names(base, seps, out, SHELF_ARTIST_PARTS_MAX) : 0;
    if (n <= 0) {
        snprintf(out[0], SHELF_ARTIST_NAME_MAX, "%s", base);
        return 1;
    }
    return n;
}

static bool track_matches_artist(const shelf_audio_track_t * t, int view, const char * name)
{
    char names[SHELF_ARTIST_PARTS_MAX][SHELF_ARTIST_NAME_MAX];
    int n = track_view_names(t, view, names);
    for (int i = 0; i < n; i++) {
        if (strcasecmp(names[i], name) == 0)
            return true;
    }
    return false;
}

static int artist_pair_cmp(const void * a, const void * b)
{
    const artist_pair_t * x = (const artist_pair_t *) a;
    const artist_pair_t * y = (const artist_pair_t *) b;
    int c = strcasecmp(x->name, y->name);
    if (c) return c;
    c = strcmp(x->name, y->name);
    if (c) return c;
    return x->track - y->track;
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
                bool match;
                if (g_view == VIEW_ALBUMS) {
                    match = strcasecmp(track_album_name(t), g_filter_album) == 0 &&
                            strcasecmp(track_album_artist(t), g_filter_artist) == 0;
                } else {
                    match = track_matches_artist(t, g_view, g_filter_artist);
                }
                if (match)
                    g_visible_map[g_visible_songs++] = i;
            }
        }
        if (g_visible_songs == 0) {
            free(g_visible_map);
            g_visible_map = NULL;
            g_drill = 0;
        }
    }

    if (g_view == VIEW_ALBUMS && g_drill == 0) {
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
                    if (strcasecmp(album, al2) != 0) break;
                    j++;
                }
                group_t * grp = &g_groups[g_group_count++];
                memset(grp, 0, sizeof(*grp));
                snprintf(grp->name, sizeof(grp->name), "%s", album);
                snprintf(grp->sub, sizeof(grp->sub), "%s", aname);
                grp->count = j - i;
                i = j;
            }
        }
    } else if (g_view != VIEW_SONGS && g_drill == 0) {
        artist_pair_t * pairs = NULL;
        int pc = 0, cap = 0;
        for (int i = 0; i < g_track_count; i++) {
            char names[SHELF_ARTIST_PARTS_MAX][SHELF_ARTIST_NAME_MAX];
            int n = track_view_names(&g_tracks[i], g_view, names);
            for (int k = 0; k < n; k++) {
                if (pc == cap) {
                    int ncap = cap ? cap * 2 : 64;
                    artist_pair_t * grown = (artist_pair_t *)
                        realloc(pairs, (size_t) ncap * sizeof(*grown));
                    if (!grown) { n = 0; break; }
                    pairs = grown;
                    cap = ncap;
                }
                snprintf(pairs[pc].name, sizeof(pairs[pc].name), "%.*s",
                         (int) sizeof(pairs[pc].name) - 1, names[k]);
                pairs[pc].track = i;
                pc++;
            }
        }
        if (pc > 0 && pairs) {
            qsort(pairs, (size_t) pc, sizeof(pairs[0]), artist_pair_cmp);
            g_groups = (group_t *) malloc((size_t) pc * sizeof(group_t));
            if (g_groups) {
                int i = 0;
                while (i < pc) {
                    int j = i + 1;
                    while (j < pc && strcasecmp(pairs[j].name, pairs[i].name) == 0)
                        j++;
                    group_t * grp = &g_groups[g_group_count++];
                    memset(grp, 0, sizeof(*grp));
                    snprintf(grp->name, sizeof(grp->name), "%s", pairs[i].name);
                    grp->count = j - i;
                    i = j;
                }
            }
        }
        free(pairs);
    }

    if (g_list_spacer)
        lv_obj_set_height(g_list_spacer, current_row_count() * LIST_ROW_H);
    g_row_first = -1;
    for (int i = 0; i < LIST_POOL; i++) g_row_track[i] = -1;
    if (g_list) {
        lv_obj_update_layout(g_list);
        lv_obj_scroll_to_y(g_list, 0, LV_ANIM_OFF);
    }
    update_header_collapse();
    update_visible_rows(true);
}

static void update_tabs(void)
{
    uint32_t accent = style_accent();
    for (int i = 0; i < 4; i++) {
        if (!g_tabs[i]) continue;
        bool sel = i == g_view;
        if (g_style == SHELF_MUSIC_STYLE_CLASSIC) {
            lv_obj_set_style_bg_color(g_tabs[i], lv_color_white(), 0);
            lv_obj_set_style_bg_opa(g_tabs[i], sel ? 26 : 8, 0);
            if (g_tab_labels[i])
                lv_obj_set_style_text_color(
                    g_tab_labels[i],
                    sel ? lv_color_white() : lv_color_hex(0xB9C2D2), 0);
        } else if (g_style == SHELF_MUSIC_STYLE_QQ) {
            lv_obj_set_style_bg_color(g_tabs[i], sel ? lv_color_hex(accent) : lv_color_white(), 0);
            lv_obj_set_style_bg_opa(g_tabs[i], sel ? LV_OPA_COVER : 10, 0);
            if (g_tab_labels[i])
                lv_obj_set_style_text_color(
                    g_tab_labels[i],
                    sel ? lv_color_hex(0x041418) : lv_color_hex(0xB9D2D9), 0);
        } else {
            lv_obj_set_style_bg_color(g_tabs[i], sel ? lv_color_hex(accent) : lv_color_white(), 0);
            lv_obj_set_style_bg_opa(g_tabs[i], sel ? LV_OPA_COVER : 8, 0);
            if (g_tab_labels[i])
                lv_obj_set_style_text_color(
                    g_tab_labels[i],
                    sel ? lv_color_white() : lv_color_hex(0x98989F), 0);
        }
    }
}

static void tab_clicked_cb(lv_event_t * e)
{
    int idx = (int) (intptr_t) lv_event_get_user_data(e);
    if (idx < 0 || idx > 3) return;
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
              g_view == VIEW_ARTISTS ? "artists" :
              g_view == VIEW_SINGERS ? "singers" : "songs");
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
            shelf_log("music UI: album %s / %s", grp->sub, grp->name);
        } else {
            snprintf(g_filter_artist, sizeof(g_filter_artist), "%s", grp->name);
            g_filter_album[0] = '\0';
            shelf_log(g_view == VIEW_SINGERS ? "music UI: singer %s" : "music UI: artist %s",
                      grp->name);
        }
        g_drill = 1;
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
                if (g_style == SHELF_MUSIC_STYLE_CLASSIC) {
                    char number[16];
                    snprintf(number, sizeof(number), "%d", index + 1);
                    lv_label_set_text(slot->number, number);
                } else {
                    lv_label_set_text(slot->number, "");
                }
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
        int hl_opa = g_style == SHELF_MUSIC_STYLE_CLASSIC ? 20 : 28;
        lv_obj_set_style_bg_opa(slot->row, hl ? hl_opa : 0, 0);
    }
}

static void list_scroll_cb(lv_event_t * e)
{
    if (lv_event_get_code(e) == LV_EVENT_SCROLL) {
        update_visible_rows(false);
        update_header_collapse();
    }
}

static void update_header_collapse(void)
{
    if (g_style != SHELF_MUSIC_STYLE_APPLE || !g_title_big || !g_title_small || !g_list)
        return;
    int sy = (int) lv_obj_get_scroll_y(g_list);
    if (sy < 0) sy = 0;
    if (sy > 60) sy = 60;
    int t = sy * 255 / 60;
    lv_obj_set_style_text_opa(g_title_big, (lv_opa_t) (255 - t), 0);
    lv_obj_set_style_text_opa(g_title_small, (lv_opa_t) t, 0);
    lv_obj_set_pos(g_title_big, 24, 46 - sy * 26 / 60);
}

/* ------------------------------------------------------------- lyrics */

static void lyrics_clear_loaded(void)
{
    shelf_lyrics_free(&g_lyrics);
    g_lyrics_track_key[0] = '\0';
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

static void lyrics_load_for(const char * track_path, const char * title)
{
    const char * key = (track_path && track_path[0]) ? track_path : "";
    if (strcmp(key, g_lyrics_track_key) == 0) return;
    shelf_lyrics_free(&g_lyrics);
    snprintf(g_lyrics_track_key, sizeof(g_lyrics_track_key), "%s", key);
    g_lyrics_start = -1;
    g_lyrics_active = -2;
    g_lyrics_force = true;
    if (!key[0]) return;
    if (shelf_lyrics_load(key, title, &g_lyrics)) {
        shelf_log("music UI: lyrics %d lines from %s", g_lyrics.count, g_lyrics.source);
    } else {
        shelf_log("music UI: no lyrics for %s", key);
    }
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

    if (stopped || g_lyrics.count == 0) {
        for (int i = 0; i < LYRIC_SLOTS; i++) {
            if (g_lyrics_labels[i]) lv_obj_add_flag(g_lyrics_labels[i], LV_OBJ_FLAG_HIDDEN);
        }
        if (g_lyrics_msg) {
            lv_label_set_text(g_lyrics_msg, stopped ? "暂无播放歌曲" :
                              "未找到歌词\n把同名 .lrc 或标签歌词放到文件");
            lv_obj_clear_flag(g_lyrics_msg, LV_OBJ_FLAG_HIDDEN);
        }
        g_lyrics_start = -1;
        g_lyrics_active = -2;
        return;
    }
    if (g_lyrics_msg) lv_obj_add_flag(g_lyrics_msg, LV_OBJ_FLAG_HIDDEN);

    int active = g_lyrics.synced ?
        shelf_lyrics_line_at(&g_lyrics, st->position_ms) : -1;
    int start = g_lyrics_start;
    if (active >= 0) {
        start = active - LYRIC_CENTER;
        if (start < 0) start = 0;
        if (start > g_lyrics.count - LYRIC_SLOTS) start = g_lyrics.count - LYRIC_SLOTS;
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
        if (idx < 0 || idx >= g_lyrics.count) {
            lv_obj_add_flag(label, LV_OBJ_FLAG_HIDDEN);
            continue;
        }
        lv_label_set_text(label, g_lyrics.lines[idx].text);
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

static void unlink_embed_cover(void)
{
    if (g_embed_cover_path[0]) {
        unlink(g_embed_cover_path);
        g_embed_cover_path[0] = '\0';
    }
}

static bool write_embed_cover(const shelf_embedded_t * emb, char * out, size_t out_size)
{
    if (!emb || !emb->cover || emb->cover_size < 8) return false;
    bool png = emb->cover[0] == 0x89 && emb->cover[1] == 'P' &&
               emb->cover[2] == 'N' && emb->cover[3] == 'G';
    bool jpg = emb->cover[0] == 0xFF && emb->cover[1] == 0xD8 &&
               emb->cover[2] == 0xFF;
    if (!png && !jpg) return false;
    unlink_embed_cover();
    g_embed_cover_seq++;
    int n = snprintf(g_embed_cover_path, sizeof(g_embed_cover_path),
                     "/tmp/shelf-cover-%u.%s", g_embed_cover_seq, png ? "png" : "jpg");
    if (n <= 0 || (size_t) n >= sizeof(g_embed_cover_path)) {
        g_embed_cover_path[0] = '\0';
        return false;
    }
    FILE * f = fopen(g_embed_cover_path, "wb");
    if (!f) {
        g_embed_cover_path[0] = '\0';
        return false;
    }
    bool ok = fwrite(emb->cover, 1, emb->cover_size, f) == emb->cover_size;
    if (ok) ok = fflush(f) == 0;
    fclose(f);
    if (!ok) {
        unlink(g_embed_cover_path);
        g_embed_cover_path[0] = '\0';
        return false;
    }
    if (snprintf(out, out_size, "%s", g_embed_cover_path) >= (int) out_size)
        return false;
    return true;
}

static bool decode_cover_path(const char * path)
{
    const char * ext = strrchr(path, '.');
    bool jpeg = ext && (strcasecmp(ext, ".jpg") == 0 ||
                        strcasecmp(ext, ".jpeg") == 0);
    if (jpeg) {
        /* tjpgd decodes by MCU blocks, which LVGL's transform path cannot
         * scale; decode ourselves and hand LVGL a pre-scaled RGB565 image. */
        if (!jpeg_cover_load(path)) {
            shelf_log("music UI: cannot decode cover %s", path);
            return false;
        }
        lv_image_set_src(g_cover_img, &g_cover_dsc);
        lv_obj_set_size(g_cover_img, 84, 84);
        lv_obj_set_pos(g_cover_img, 0, 0);
        lv_image_set_inner_align(g_cover_img, LV_IMAGE_ALIGN_DEFAULT);
        return true;
    }
    char src[900];
    snprintf(src, sizeof(src), "S:%s", path);
    lv_image_set_src(g_cover_img, src);
    lv_obj_set_size(g_cover_img, 84, 84);
    lv_obj_set_pos(g_cover_img, 0, 0);
    lv_image_set_inner_align(g_cover_img, LV_IMAGE_ALIGN_COVER);
    return true;
}

static bool find_disk_cover(const char * key, char * found, size_t found_size)
{
    found[0] = '\0';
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
    char base[800];
    if (lrc_base_path(key, base, sizeof(base))) {
        static const char * const side_ext[] = {
            ".jpg", ".jpeg", ".png", ".JPG", ".JPEG", ".PNG"
        };
        for (size_t i = 0; i < sizeof(side_ext) / sizeof(side_ext[0]); i++) {
            char full[820];
            if (snprintf(full, sizeof(full), "%s%s", base, side_ext[i]) >= (int) sizeof(full))
                continue;
            if (access(full, R_OK) == 0) {
                snprintf(found, found_size, "%s", full);
                return true;
            }
        }
    }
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
            snprintf(found, found_size, "%s", full);
            return true;
        }
    }
    return false;
}

static void update_cover(const char * track_path)
{
    if (!g_cover_box || !g_cover_img) return;
    const char * key = (track_path && track_path[0]) ? track_path : "";
    if (strcmp(key, g_cover_track) == 0) return;
    snprintf(g_cover_track, sizeof(g_cover_track), "%s", key);
    if (!key[0]) {
        unlink_embed_cover();
        lv_obj_add_flag(g_cover_box, LV_OBJ_FLAG_HIDDEN);
        if (g_icon_img) lv_obj_clear_flag(g_icon_img, LV_OBJ_FLAG_HIDDEN);
        return;
    }
    char found[820] = "";
    bool ok = false;
    bool embedded = false;
    shelf_embedded_t emb;
    if (shelf_embedded_read(key, SHELF_EMBED_COVER, &emb)) {
        if (emb.cover && write_embed_cover(&emb, found, sizeof(found))) {
            ok = decode_cover_path(found);
            if (ok) embedded = true;
            else unlink_embed_cover();
        }
        shelf_embedded_free(&emb);
    }
    if (!ok) {
        unlink_embed_cover();
        if (find_disk_cover(key, found, sizeof(found)))
            ok = decode_cover_path(found);
    }
    if (ok) {
        lv_obj_clear_flag(g_cover_box, LV_OBJ_FLAG_HIDDEN);
        if (g_icon_img) lv_obj_add_flag(g_icon_img, LV_OBJ_FLAG_HIDDEN);
        if (embedded) shelf_log("music UI: cover embedded %s", key);
        else shelf_log("music UI: cover %s", found);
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
    bool classic = g_style == SHELF_MUSIC_STYLE_CLASSIC;
    bool apple = g_style == SHELF_MUSIC_STYLE_APPLE;
    bool qq = g_style == SHELF_MUSIC_STYLE_QQ;
    int tabs_y = qq ? 196 : 130;
    int list_y = qq ? 240 : 170;
    int list_h = qq ? 336 : 406;
    int lyrics_y = qq ? 196 : 130;
    int lyrics_h = qq ? 380 : 446;
    uint32_t accent = style_accent();

    if (!classic) {
        g_bg_panel = ui_obj(parent, 0, 0, SHELF_W, SHELF_H);
        lv_obj_clear_flag(g_bg_panel, LV_OBJ_FLAG_CLICKABLE);
        if (apple) {
            lv_obj_set_style_bg_color(g_bg_panel, lv_color_hex(0x16171C), 0);
            lv_obj_set_style_bg_grad_color(g_bg_panel, lv_color_hex(0x050507), 0);
        } else {
            lv_obj_set_style_bg_color(g_bg_panel, lv_color_hex(0x081725), 0);
            lv_obj_set_style_bg_grad_color(g_bg_panel, lv_color_hex(0x020911), 0);
        }
        lv_obj_set_style_bg_grad_dir(g_bg_panel, LV_GRAD_DIR_VER, 0);
        lv_obj_set_style_bg_opa(g_bg_panel, LV_OPA_COVER, 0);
    }

    if (qq) {
        lv_obj_t * hero = ui_obj(parent, 16, 44, 448, 142);
        lv_obj_set_style_radius(hero, 28, 0);
        lv_obj_set_style_clip_corner(hero, true, 0);
        lv_obj_set_style_bg_color(hero, lv_color_hex(0x167C6B), 0);
        lv_obj_set_style_bg_grad_color(hero, lv_color_hex(0x1B3E8F), 0);
        lv_obj_set_style_bg_grad_dir(hero, LV_GRAD_DIR_HOR, 0);
        lv_obj_set_style_bg_opa(hero, LV_OPA_COVER, 0);
        lv_obj_t * c1 = ui_obj(hero, 300, -44, 164, 164);
        lv_obj_clear_flag(c1, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_set_style_radius(c1, 82, 0);
        lv_obj_set_style_bg_color(c1, lv_color_white(), 0);
        lv_obj_set_style_bg_opa(c1, 14, 0);
        lv_obj_t * c2 = ui_obj(hero, 250, 74, 96, 96);
        lv_obj_clear_flag(c2, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_set_style_radius(c2, 48, 0);
        lv_obj_set_style_bg_color(c2, lv_color_white(), 0);
        lv_obj_set_style_bg_opa(c2, 9, 0);

        lv_obj_t * hero_title = lv_label_create(hero);
        lv_label_set_text(hero_title, app->name);
        set_font(hero_title, g_font_30);
        lv_obj_set_style_text_color(hero_title, lv_color_white(), 0);
        lv_obj_set_pos(hero_title, 112, 16);

        g_subtitle = lv_label_create(hero);
        lv_label_set_text(g_subtitle, "发现好音乐");
        set_font(g_subtitle, g_font_14);
        lv_obj_set_style_text_color(g_subtitle, lv_color_hex(0xE2F6F1), 0);
        lv_obj_set_pos(g_subtitle, 116, 58);
        lv_label_set_long_mode(g_subtitle, LV_LABEL_LONG_MODE_DOTS);
        lv_obj_set_size(g_subtitle, 250, 20);

        lv_obj_t * hero_tag = lv_label_create(hero);
        lv_label_set_text(hero_tag, "本地音乐 · 无损播放");
        set_font(hero_tag, g_font_12);
        lv_obj_set_style_text_color(hero_tag, lv_color_hex(0xBDE8E0), 0);
        lv_obj_set_pos(hero_tag, 116, 90);
    } else if (apple) {
        g_title_big = lv_label_create(parent);
        lv_label_set_text(g_title_big, app->name);
        set_font(g_title_big, g_font_40 ? g_font_40 : g_font_30);
        lv_obj_set_style_text_color(g_title_big, lv_color_white(), 0);
        lv_obj_set_pos(g_title_big, 24, 46);

        g_title_small = lv_label_create(parent);
        lv_label_set_text(g_title_small, app->name);
        set_font(g_title_small, g_font_18 ? g_font_18 : g_font_14);
        lv_obj_set_style_text_color(g_title_small, lv_color_white(), 0);
        lv_obj_set_style_text_opa(g_title_small, LV_OPA_TRANSP, 0);
        lv_obj_set_pos(g_title_small, 24, 48);

        g_subtitle = lv_label_create(parent);
        lv_label_set_text(g_subtitle, "正在载入曲库…");
        set_font(g_subtitle, g_font_14);
        lv_obj_set_style_text_color(g_subtitle, lv_color_hex(0x98989F), 0);
        lv_obj_set_pos(g_subtitle, 26, 102);
        lv_label_set_long_mode(g_subtitle, LV_LABEL_LONG_MODE_DOTS);
        lv_obj_set_width(g_subtitle, 330);
    } else {
        g_subtitle = lv_label_create(parent);
        lv_label_set_text(g_subtitle, "后台音乐服务");
        set_font(g_subtitle, g_font_14);
        lv_obj_set_style_text_color(g_subtitle, lv_color_hex(0xB8C0CF), 0);
        lv_obj_set_pos(g_subtitle, 120, 102);
        lv_label_set_long_mode(g_subtitle, LV_LABEL_LONG_MODE_DOTS);
        lv_obj_set_width(g_subtitle, 320);

        lv_obj_t * title = lv_label_create(parent);
        lv_label_set_text(title, app->name);
        set_font(title, g_font_30);
        lv_obj_set_style_text_color(title, lv_color_white(), 0);
        lv_obj_set_pos(title, 116, 50);
    }

    int cover_x = qq ? 36 : apple ? 376 : 20;
    int cover_y = qq ? 74 : apple ? 46 : 44;
    if (app->icon[0]) {
        char src[640];
        snprintf(src, sizeof(src), "S:%s", app->icon);
        if (access(app->icon, R_OK) == 0) {
            g_icon_img = lv_image_create(parent);
            lv_image_set_src(g_icon_img, src);
            lv_obj_set_pos(g_icon_img, cover_x, cover_y);
            lv_obj_clear_flag(g_icon_img, LV_OBJ_FLAG_CLICKABLE);
        }
    }
    g_cover_box = ui_obj(parent, cover_x, cover_y, 84, 84);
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

    int lbtn_x = qq ? 358 : apple ? 292 : 376;
    int lbtn_y = qq ? 54 : apple ? 56 : 52;
    int lbtn_w = qq ? 84 : apple ? 76 : 84;
    int lbtn_h = qq ? 36 : apple ? 34 : 40;
    g_lyrics_btn = ui_obj(parent, lbtn_x, lbtn_y, lbtn_w, lbtn_h);
    lv_obj_add_flag(g_lyrics_btn, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(g_lyrics_btn, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_set_style_bg_color(g_lyrics_btn, lv_color_white(), 0);
    lv_obj_set_style_bg_opa(g_lyrics_btn, apple ? 10 : 14, 0);
    lv_obj_set_style_bg_opa(g_lyrics_btn, 90, LV_STATE_PRESSED);
    lv_obj_set_style_radius(g_lyrics_btn, lbtn_h / 2, 0);
    lv_obj_add_event_cb(g_lyrics_btn, lyrics_toggle_cb, LV_EVENT_SHORT_CLICKED, NULL);
    g_lyrics_btn_label = lv_label_create(g_lyrics_btn);
    lv_label_set_text(g_lyrics_btn_label, "歌词");
    set_font(g_lyrics_btn_label, g_font_14);
    lv_obj_set_style_text_color(g_lyrics_btn_label, lv_color_white(), 0);
    lv_obj_center(g_lyrics_btn_label);

    static const char * const tab_text[4] = {"歌曲", "专辑", "艺术家", "歌手"};
    for (int i = 0; i < 4; i++) {
        lv_obj_t * tab = ui_obj(parent, 16 + i * (TAB_W + TAB_GAP), tabs_y,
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
    lv_obj_set_pos(g_list, LIST_X, list_y);
    lv_obj_set_size(g_list, LIST_W, list_h);
    lv_obj_set_style_bg_opa(g_list, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(g_list, 0, 0);
    lv_obj_set_style_pad_all(g_list, 0, 0);
    lv_obj_add_flag(g_list, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_clear_flag(g_list, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_set_scroll_dir(g_list, LV_DIR_VER);
    lv_obj_set_scrollbar_mode(g_list, LV_SCROLLBAR_MODE_OFF);

    g_list_spacer = ui_obj(g_list, 0, 0, 1, 0);
    lv_obj_clear_flag(g_list_spacer, LV_OBJ_FLAG_CLICKABLE);

    int title_x = classic ? 46 : 18;
    int right_pad = classic ? 68 : 64;
    int time_x = classic ? LIST_W - 60 : LIST_W - 56;
    int time_w = classic ? 48 : 44;
    uint32_t artist_col = classic ? 0xB9C2D2 : (apple ? 0x98989F : 0x9EC3CC);
    uint32_t muted_col = classic ? 0x9AA6B8 : (apple ? 0x7C7C85 : 0x7E9AA3);
    for (int i = 0; i < LIST_POOL; i++) {
        row_slot_t * slot = &g_row_slots[i];
        memset(slot, 0, sizeof(*slot));
        slot->row = ui_obj(g_list, 0, 0, LIST_W, LIST_ROW_H);
        lv_obj_add_flag(slot->row, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_clear_flag(slot->row, LV_OBJ_FLAG_GESTURE_BUBBLE);
        lv_obj_set_style_radius(slot->row, 14, 0);
        lv_obj_set_style_bg_color(slot->row,
                                  classic ? lv_color_white() : lv_color_hex(accent), 0);
        lv_obj_set_style_bg_opa(slot->row, 0, 0);
        lv_obj_set_style_bg_opa(slot->row, 22, LV_STATE_PRESSED);
        lv_obj_add_event_cb(slot->row, row_clicked_cb, LV_EVENT_SHORT_CLICKED, slot);

        slot->number = lv_label_create(slot->row);
        set_font(slot->number, g_font_14);
        lv_obj_set_style_text_color(slot->number, lv_color_hex(muted_col), 0);
        lv_obj_set_pos(slot->number, 12, 21);

        slot->title = lv_label_create(slot->row);
        set_font(slot->title, g_font_18 ? g_font_18 : g_font_14);
        lv_obj_set_style_text_color(slot->title, lv_color_white(), 0);
        lv_label_set_long_mode(slot->title, LV_LABEL_LONG_MODE_DOTS);
        lv_obj_set_pos(slot->title, title_x, 8);
        lv_obj_set_size(slot->title, LIST_W - title_x - right_pad, 26);

        slot->artist = lv_label_create(slot->row);
        set_font(slot->artist, g_font_12);
        lv_obj_set_style_text_color(slot->artist, lv_color_hex(artist_col), 0);
        lv_label_set_long_mode(slot->artist, LV_LABEL_LONG_MODE_DOTS);
        lv_obj_set_pos(slot->artist, title_x, 34);
        lv_obj_set_size(slot->artist, LIST_W - title_x - right_pad, 18);

        slot->time = lv_label_create(slot->row);
        set_font(slot->time, g_font_12);
        lv_obj_set_style_text_color(slot->time, lv_color_hex(muted_col), 0);
        lv_obj_set_style_text_align(slot->time, LV_TEXT_ALIGN_RIGHT, 0);
        lv_obj_set_pos(slot->time, time_x, 34);
        lv_obj_set_size(slot->time, time_w, 18);

        g_row_track[i] = -1;
        lv_obj_add_flag(slot->row, LV_OBJ_FLAG_HIDDEN);
    }
    lv_obj_add_event_cb(g_list, list_scroll_cb, LV_EVENT_SCROLL, NULL);

    g_empty_label = lv_label_create(parent);
    set_font(g_empty_label, g_font_18 ? g_font_18 : g_font_14);
    lv_obj_set_style_text_color(g_empty_label, lv_color_hex(0xC6CFDF), 0);
    lv_obj_set_style_text_align(g_empty_label, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_pos(g_empty_label, LIST_X, qq ? 350 : 300);
    lv_obj_set_size(g_empty_label, LIST_W, 160);
    lv_label_set_text(g_empty_label, "等待后台音乐服务…");

    g_lyrics_panel = ui_obj(parent, LYRICS_X, lyrics_y, LYRICS_W, lyrics_h);
    lv_obj_set_style_bg_color(g_lyrics_panel,
                              lv_color_hex(apple ? 0x151517 : qq ? 0x0E2634 : 0x141D2E), 0);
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
    lv_obj_set_pos(g_lyrics_msg, 20, qq ? 160 : 190);
    lv_obj_set_size(g_lyrics_msg, LYRICS_W - 40, 80);
    lv_obj_add_flag(g_lyrics_msg, LV_OBJ_FLAG_HIDDEN);

    asset_src("music_play.png", g_play_src, sizeof(g_play_src));
    asset_src("music_pause.png", g_pause_src, sizeof(g_pause_src));

    lv_obj_t * panel = ui_obj(parent, PLAYER_X, PLAYER_Y, PLAYER_W, PLAYER_H);
    if (apple) {
        lv_obj_set_style_bg_color(panel, lv_color_hex(0x1C1C1E), 0);
        lv_obj_set_style_bg_opa(panel, LV_OPA_COVER, 0);
        lv_obj_set_style_border_opa(panel, 16, 0);
    } else if (qq) {
        lv_obj_set_style_bg_color(panel, lv_color_hex(0x0F2838), 0);
        lv_obj_set_style_bg_opa(panel, LV_OPA_COVER, 0);
        lv_obj_set_style_border_color(panel, lv_color_hex(accent), 0);
        lv_obj_set_style_border_opa(panel, 110, 0);
    } else {
        lv_obj_set_style_bg_color(panel, lv_color_white(), 0);
        lv_obj_set_style_bg_opa(panel, 12, 0);
        lv_obj_set_style_border_color(panel, lv_color_white(), 0);
        lv_obj_set_style_border_opa(panel, 18, 0);
    }
    lv_obj_set_style_radius(panel, 28, 0);
    lv_obj_set_style_border_width(panel, 1, 0);

    uint32_t sub_text_col = apple ? 0x98989F : qq ? 0x9FC0C8 : 0xB9C2D2;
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
    lv_obj_set_style_bg_color(g_progress_fill,
                              lv_color_hex(classic ? 0x7FB8FF : accent), 0);
    lv_obj_set_style_bg_opa(g_progress_fill, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(g_progress_fill, 2, 0);

    g_elapsed = lv_label_create(panel);
    lv_label_set_text(g_elapsed, "--:--");
    set_font(g_elapsed, g_font_12);
    lv_obj_set_style_text_color(g_elapsed, lv_color_hex(sub_text_col), 0);
    lv_obj_set_pos(g_elapsed, 16, 50);

    g_total_time = lv_label_create(panel);
    lv_label_set_text(g_total_time, "--:--");
    set_font(g_total_time, g_font_12);
    lv_obj_set_style_text_color(g_total_time, lv_color_hex(sub_text_col), 0);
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
    lv_obj_set_style_text_color(g_mode_label,
                                classic ? lv_color_hex(0xB9C2D2) : lv_color_hex(accent), 0);
    lv_obj_center(g_mode_label);
    update_header_collapse();
}

void shelf_music_ui_build(lv_obj_t * parent, const shelf_app_t * app)
{
    shelf_artist_config_load();
#ifdef HOST_PREVIEW
    g_style = g_preview_style >= 0 ? g_preview_style : shelf_music_style_get();
#else
    g_style = shelf_music_style_get();
#endif
    shelf_music_ui_reset();
    shelf_log("music UI: style %s", shelf_music_style_key(g_style));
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
    g_bg_panel = NULL;
    g_title_big = NULL;
    g_title_small = NULL;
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
    for (int i = 0; i < 4; i++) {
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
    unlink_embed_cover();
    g_view = VIEW_SONGS;
    g_drill = 0;
    g_filter_album[0] = '\0';
    g_filter_artist[0] = '\0';
    clear_view_data();
    lyrics_clear_loaded();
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
        if (g_drill == 1) {
            if (g_view == VIEW_ALBUMS)
                snprintf(sub, sizeof(sub), "专辑 · %s", g_filter_album);
            else if (g_view == VIEW_ARTISTS)
                snprintf(sub, sizeof(sub), "艺术家 · %s", g_filter_artist);
            else
                snprintf(sub, sizeof(sub), "歌手 · %s", g_filter_artist);
        } else if (g_view == VIEW_ALBUMS) {
            snprintf(sub, sizeof(sub), "%d 张专辑 · 点选查看", g_group_count);
        } else if (g_view == VIEW_ARTISTS) {
            snprintf(sub, sizeof(sub), "%d 位艺术家 · 点选查看", g_group_count);
        } else if (g_view == VIEW_SINGERS) {
            snprintf(sub, sizeof(sub), "%d 位歌手 · 点选查看", g_group_count);
        } else {
            snprintf(sub, sizeof(sub), "%d 首曲目 · 后台音乐服务", st.total);
        }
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
        lyrics_load_for(cur_path ? cur_path : "", st.title);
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

#ifdef HOST_PREVIEW
void shelf_music_ui_preview_scroll(int y)
{
    if (!g_list) return;
    lv_obj_scroll_to_y(g_list, y, LV_ANIM_OFF);
    update_visible_rows(true);
    update_header_collapse();
    shelf_log("music UI: preview scroll y=%d", (int) lv_obj_get_scroll_y(g_list));
}

void shelf_music_ui_preview_style(int style)
{
    g_preview_style = style;
}
#endif
