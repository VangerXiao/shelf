#define _GNU_SOURCE
#include "shelf_light.h"
#include "shelf_cover.h"
#include "misc/cache/instance/lv_image_cache.h"
#include "shelf_storage.h"
#include "shelf_music_ui.h"
#include "shelf_app_api.h"
#include "shelf_audio.h"
#include "shelf_icon.h"
#include "shelf_artist.h"
#include "shelf_database.h"
#include "shelf_embedded.h"
#include "shelf_lyrics.h"
#include "shelf_music_style.h"
#include "shelf_wps.h"
#include "shelf_wps_xml.h"
#include "shelf_image.h"
#include "shelf_pinyin_lut.inc"

#include <ctype.h>
#include <errno.h>
#include <limits.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <unistd.h>

static int shelf_index_slot_for_char(char letter)
{
    if (letter >= 'a' && letter <= 'z') letter = (char) (letter - 'a' + 'A');
    if (letter >= 'A' && letter <= 'Z') return letter - 'A';
    return 26;
}

static uint32_t utf8_decode_first(const char * s)
{
    if (!s || !s[0]) return 0;
    const unsigned char * u = (const unsigned char *) s;
    if (u[0] < 0x80) return u[0];
    if ((u[0] & 0xE0) == 0xC0 && (u[1] & 0xC0) == 0x80)
        return ((uint32_t) (u[0] & 0x1F) << 6) | (uint32_t) (u[1] & 0x3F);
    if ((u[0] & 0xF0) == 0xE0 && (u[1] & 0xC0) == 0x80 &&
        (u[2] & 0xC0) == 0x80)
        return ((uint32_t) (u[0] & 0x0F) << 12) |
               ((uint32_t) (u[1] & 0x3F) << 6) |
               (uint32_t) (u[2] & 0x3F);
    if ((u[0] & 0xF8) == 0xF0 && (u[1] & 0xC0) == 0x80 &&
        (u[2] & 0xC0) == 0x80 && (u[3] & 0xC0) == 0x80)
        return ((uint32_t) (u[0] & 0x07) << 18) |
               ((uint32_t) (u[1] & 0x3F) << 12) |
               ((uint32_t) (u[2] & 0x3F) << 6) |
               (uint32_t) (u[3] & 0x3F);
    return 0;
}

static char latin1_initial(uint32_t cp)
{
    if ((cp >= 0xC0 && cp <= 0xC5) || (cp >= 0xE0 && cp <= 0xE5)) return 'A';
    if (cp == 0xC7 || cp == 0xE7) return 'C';
    if ((cp >= 0xC8 && cp <= 0xCB) || (cp >= 0xE8 && cp <= 0xEB)) return 'E';
    if ((cp >= 0xCC && cp <= 0xCF) || (cp >= 0xEC && cp <= 0xEF)) return 'I';
    if (cp == 0xD1 || cp == 0xF1) return 'N';
    if ((cp >= 0xD2 && cp <= 0xD6) || cp == 0xD8 ||
        (cp >= 0xF2 && cp <= 0xF6) || cp == 0xF8) return 'O';
    if ((cp >= 0xD9 && cp <= 0xDC) || (cp >= 0xF9 && cp <= 0xFC)) return 'U';
    if (cp == 0xDD || cp == 0xFD || cp == 0xFF) return 'Y';
    return '#';
}

static char shelf_pinyin_initial(const char * utf8)
{
    if (!utf8) return '#';
    while (*utf8 == ' ' || *utf8 == '\t') utf8++;
    if (!*utf8) return '#';
    uint32_t cp = utf8_decode_first(utf8);
    if (cp >= 'a' && cp <= 'z') return (char) (cp - 'a' + 'A');
    if (cp >= 'A' && cp <= 'Z') return (char) cp;
    if (cp >= 0x00C0 && cp <= 0x00FF) return latin1_initial(cp);
    if (cp >= 0xFF21 && cp <= 0xFF3A) return (char) ('A' + (cp - 0xFF21));
    if (cp >= 0xFF41 && cp <= 0xFF5A) return (char) ('A' + (cp - 0xFF41));
    if (cp >= 0x4E00 && cp <= 0x9FA5) {
        if (!shelf_database_pinyin_sort()) return '#';
        return k_cjk_pinyin_lut[cp - 0x4E00];
    }
    return '#';
}

static void pinyin_initials(const char * s, char * out, size_t size)
{
    if (!out || !size) return;
    out[0] = '\0';
    if (!s) return;
    size_t n = 0;
    const unsigned char * p = (const unsigned char *) s;
    while (*p && n + 1 < size) {
        uint32_t cp;
        if (*p < 0x80) cp = *p;
        else if ((*p & 0xE0) == 0xC0 && (p[1] & 0xC0) == 0x80)
            cp = ((uint32_t) (p[0] & 0x1F) << 6) | (uint32_t) (p[1] & 0x3F);
        else if ((*p & 0xF0) == 0xE0 && (p[1] & 0xC0) == 0x80 &&
                 (p[2] & 0xC0) == 0x80)
            cp = ((uint32_t) (p[0] & 0x0F) << 12) |
                 ((uint32_t) (p[1] & 0x3F) << 6) | (uint32_t) (p[2] & 0x3F);
        else if ((*p & 0xF8) == 0xF0 && (p[1] & 0xC0) == 0x80 &&
                 (p[2] & 0xC0) == 0x80 && (p[3] & 0xC0) == 0x80)
            cp = ((uint32_t) (p[0] & 0x07) << 18) |
                 ((uint32_t) (p[1] & 0x3F) << 12) |
                 ((uint32_t) (p[2] & 0x3F) << 6) | (uint32_t) (p[3] & 0x3F);
        else cp = '?';
        if (cp >= 0x4E00 && cp <= 0x9FA5)
            out[n++] = k_cjk_pinyin_lut[cp - 0x4E00];
        if (cp < 0x80) p++;
        else if (cp < 0x800) p += 2;
        else if (cp < 0x10000) p += 3;
        else p += 4;
    }
    out[n] = '\0';
}

static bool search_ascii(const char * s)
{
    if (!s) return false;
    for (; *s; s++)
        if (((unsigned char) *s) >= 0x80) return false;
    return true;
}

static bool search_field_word(const char * field, const char * word, size_t len)
{
    const char * p = field;
    while (p && *p) {
        while (*p && !isalnum((unsigned char) *p)) p++;
        const char * start = p;
        while (*p && isalnum((unsigned char) *p)) p++;
        size_t n = (size_t) (p - start);
        if (n == len && !strncasecmp(start, word, len)) return true;
    }
    return false;
}

static bool search_english_exact(const char * field, const char * query)
{
    const char * p = query;
    bool any = false;
    while (p && *p) {
        while (*p && !isalnum((unsigned char) *p)) p++;
        const char * start = p;
        while (*p && isalnum((unsigned char) *p)) p++;
        size_t n = (size_t) (p - start);
        if (!n) break;
        any = true;
        if (!search_field_word(field, start, n)) return false;
    }
    return any;
}

static bool search_field_match(const char * field, const char * query, bool song_title)
{
    if (!query || !query[0]) return true;
    if (!field || !field[0]) return false;
    bool exact = song_title && shelf_database_exact_search() &&
                 search_ascii(field) && search_ascii(query);
    if (exact) {
        if (search_english_exact(field, query)) return true;
    } else if (strcasestr(field, query)) {
        return true;
    }
    if (shelf_database_pinyin_search() && search_ascii(query)) {
        char initials[256];
        pinyin_initials(field, initials, sizeof(initials));
        if (initials[0] && strcasestr(initials, query)) return true;
    }
    return false;
}

#define LIST_ROW_H 64
#define LIST_POOL 8
#define LIST_X 16
#define TABS_H 48
#define TAB_W 107
#define TAB_GAP 6
#define LIST_W (SHELF_W - 32)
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

static char g_cover_track[800];
static char g_embed_cover_path[900];
static unsigned g_embed_cover_seq;
static char g_lyrics_track_key[800];
static uint16_t * g_cover_pixels;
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

static lv_obj_t * g_parent_page;
static lv_obj_t * g_list_page;
static lv_obj_t * g_home_page;
static lv_obj_t * g_home_scroll;
static lv_obj_t * g_home_nav_bar;
static lv_obj_t * g_home_title_big;
static lv_obj_t * g_home_title_small;
static lv_obj_t * g_home_mini;
static lv_obj_t * g_home_mini_progress;
static lv_obj_t * g_home_mini_title;
static lv_obj_t * g_home_mini_sub;
static lv_obj_t * g_home_mini_play;
static lv_obj_t * g_home_mini_art;
static lv_obj_t * g_home_appbar;
static lv_obj_t * g_home_hero;
static lv_obj_t * g_home_hero_heading;
static lv_obj_t * g_home_hero_img;
static lv_obj_t * g_home_hero_title;
static lv_obj_t * g_home_hero_artist;
static lv_obj_t * g_home_hero_play_icon;
static lv_obj_t * g_home_hero_progress;
static lv_obj_t * g_home_thumb;
static lv_obj_t * g_home_like;
static lv_obj_t * g_home_shuffle;
static lv_obj_t * g_home_bar_title;
static lv_obj_t * g_home_bar_title_next;
static lv_obj_t * g_home_bar_title_box;
static lv_obj_t * g_home_bar_play;
typedef struct {
    lv_obj_t * out;
    lv_obj_t * in;
    int dir;
} home_bar_slide_t;
static home_bar_slide_t g_home_bar_slide;
static char g_home_bar_text_cache[512];
static int g_home_bar_last_track = -1;
static int g_home_bar_pending_dir;
static uint32_t g_home_bar_pending_until;
static bool g_home_bar_gesture_used;
static bool g_home_bar_slide_active;
static lv_obj_t * g_home_bar_drag;
static lv_obj_t * g_home_bar_drag_strip;
static lv_obj_t * g_home_bar_drag_prev;
static lv_obj_t * g_home_bar_drag_cur;
static lv_obj_t * g_home_bar_drag_next;
static int g_home_bar_drag_mode;
static bool g_home_bar_horizontal;
static bool g_home_bar_vertical;
static int g_home_bar_press_x;
static int g_home_bar_press_y;
static int g_home_bar_last_x;
static int g_home_bar_prev_x;
static uint32_t g_home_bar_last_t;
static uint32_t g_home_bar_prev_t;
static char g_home_bar_drag_target[512];
static int g_home_bar_drag_target_track = -1;
static int g_home_bar_drag_next_track = -1;
static int g_home_bar_drag_prev_track = -1;
static int g_home_bar_drag_move_dir;
static bool g_home_bar_drag_commit;
static lv_obj_t * g_artist_heading;
static lv_obj_t * g_album_heading;
static int g_home_current = -1;
static int g_home_playing = -1;
static char g_home_title_cache[256];
static char g_home_hero_heading_cache[32];
static lv_obj_t * g_home_artists_row;
static lv_obj_t * g_home_albums_row;
static bool g_home_appbar_shown;
static char g_home_hero_cover_key[1024];
static char g_home_hero_cover_src[1024];
static bool g_home_tracks_built;
static bool g_home_modules_loaded;
static char g_home_modules[4][16];
static int g_home_module_count;
static char g_cover_path_src[900];
static bool g_cover_pixels_mode;
static bool g_cover_valid;

static lv_obj_t * g_token_tip;
static lv_obj_t * g_token_tip_go;
static lv_obj_t * g_token_tip_hide;
static bool g_token_tip_seen_loaded;
static bool g_token_tip_seen_cache;
static bool token_tip_seen(void);
static void token_tip_build(lv_obj_t * parent);
static void token_tip_update_visibility(void);
static lv_obj_t * g_wps_root;
static lv_obj_t * g_wps_cover;
static lv_obj_t * g_wps_cover_img;
static lv_obj_t * g_wps_cover_art;
static lv_obj_t * g_wps_cover_art_label;
static lv_obj_t * g_wps_cover_title;
static lv_obj_t * g_wps_title;
static lv_obj_t * g_wps_artist;
static lv_obj_t * g_wps_lyrics_panel;
static lv_obj_t * g_wps_lyrics_labels[LYRIC_SLOTS];
static lv_obj_t * g_wps_lyrics_msg;
static lv_obj_t * g_wps_play_icon;
static lv_obj_t * g_wps_progress_fill;
static lv_obj_t * g_wps_elapsed;
static lv_obj_t * g_wps_total;
static lv_obj_t * g_wps_back_btn;
static lv_obj_t * g_wps_queue_btn;
static bool g_wps_open;
static bool g_wps_lyrics_mode;
static int g_wps_layout;
static shelf_wps_xml_t * g_wps_xml;
static bool g_wps_xml_mode;
static char g_wps_xml_path[640];
static int g_wps_last_state = -1;
static int g_wps_lyrics_start = -1;
static int g_wps_lyrics_active = -2;
static int g_wps_lyrics_next_start;
static int g_wps_lyrics_next_active;
static int g_wps_lyrics_anim_dir;
static bool g_wps_lyrics_animating;
static char g_wps_lyrics_track_key[800];

static lv_obj_t * g_queue_sheet;
static lv_obj_t * g_queue_list;
static lv_obj_t * g_queue_count_label;
static lv_obj_t * g_queue_confirm;
static bool g_queue_sheet_open;
static int g_queue_last_count = -1;
static int g_queue_last_qpos = -1;
static int g_queue_last_state = -1;
static int g_queue_last_selected = -1;

static void update_visible_rows(bool force);
static void update_header_collapse(void);
static void show_home_page(void);
static void show_list_page(void);
static void open_wps(void);
static void close_wps(void);
static void wps_build(void);
static void wps_update(const shelf_audio_state_t * st, bool have_track);
static void wps_sync_cover(void);
static void queue_build(void);
static void queue_open(void);
static void queue_refresh(void);
static void home_build_modules(void);
static void home_update_mini(const shelf_audio_state_t * st, bool have_track);
static void home_build_library_rows(void);
static void browse_filter(void);
static void home_update_hero(const shelf_audio_state_t * st, bool have_track);
static void home_bar_update(const shelf_audio_state_t * st);
static void browse_select(int tab);
static void home_bar_gesture_cb(lv_event_t * e);
static void home_bar_press_cb(lv_event_t * e);
static void home_bar_click_cb(lv_event_t * e);
static void home_bar_pressing_cb(lv_event_t * e);
static void home_bar_released_cb(lv_event_t * e);
static void home_bar_lost_cb(lv_event_t * e);
static void home_light_scroll_cb(lv_event_t * e);
static void home_appbar_anim_cb(void * var, int32_t v);
static void build_home_page_light(lv_obj_t * parent);
static void open_wps_cb(lv_event_t * e);
static void queue_open_cb(lv_event_t * e);
static void list_home_cb(lv_event_t * e);
static void home_library_cb(lv_event_t * e);
static void album_page_build(lv_obj_t * parent);
static void album_detail_open(const char * album, const char * artist, int return_to);
static void album_detail_back(void);
static void open_artist_albums_from_home(const char * artist);
static void return_home_from_artist_albums(void);
static void col_lib_switch(int view);
static void col_locate_update(const shelf_audio_state_t * st);
static void browse_menu_visible(bool show);
enum { ALBUM_RETURN_HOME = 0, ALBUM_RETURN_ARTIST = 1, ALBUM_RETURN_LIBRARY = 2 };
static void queue_refresh_cb(lv_event_t * e);
static void queue_row_play_cb(lv_event_t * e);
static void queue_row_remove_cb(lv_event_t * e);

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

static void play_with_queue(int id);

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
        play_with_queue(id);
}

static void play_with_queue(int id)
{
    if (id < 0 || id >= g_track_count) return;
    if (g_visible_map && g_visible_songs > 0) {
        if (shelf_audio_write_queue(g_visible_map, g_visible_songs) == 0)
            shelf_audio_command("queue_load");
    }
    shelf_audio_command("play %d", id);
}

static void maybe_restore_last_queue(void)
{
    shelf_audio_state_t st;
    memset(&st, 0, sizeof(st));
    if (!shelf_audio_read_state(&st)) return;
    if (st.queue > 0) return;
    shelf_audio_command("queue_restore");
}

static void play_clicked_cb(lv_event_t * e)
{
    (void) e;
    maybe_restore_last_queue();
    shelf_audio_command("toggle");
}

static void prev_clicked_cb(lv_event_t * e)
{
    (void) e;
    maybe_restore_last_queue();
    shelf_audio_command("prev");
}

static void next_clicked_cb(lv_event_t * e)
{
    (void) e;
    maybe_restore_last_queue();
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
    lv_obj_t * hit = lv_event_get_current_target(e);
    int width = lv_obj_get_width(hit);
    if (width <= 0 || g_duration_ms == 0) return;
    if (g_last_state == SHELF_AUDIO_STOPPED) return;
    lv_indev_t * indev = lv_indev_active();
    if (!indev) return;
    lv_point_t p;
    lv_indev_get_point(indev, &p);
    lv_area_t area;
    lv_obj_get_coords(hit, &area);
    int x = (int) (p.x - area.x1);
    if (x < 0) x = 0;
    if (x > width) x = width;
    uint64_t ms = g_duration_ms * (uint64_t) x / width;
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

static void describe_pixels(lv_image_dsc_t * dsc, uint16_t * pixels, int w, int h)
{
    memset(dsc, 0, sizeof(*dsc));
    dsc->header.magic = LV_IMAGE_HEADER_MAGIC;
    dsc->header.cf = LV_COLOR_FORMAT_RGB565;
    dsc->header.w = w;
    dsc->header.h = h;
    dsc->header.stride = w * 2;
    dsc->data_size = w * h * 2;
    dsc->data = (const uint8_t *) pixels;
}

static bool jpeg_cover_load(const char * path)
{
    /* One RGB565 source for the hero, the player and the 84px list tile. */
    uint16_t * pixels = NULL;
    int w, h;
    if (!shelf_image_decode_fit(path, 420, 420, &pixels, &w, &h)) return false;
    lv_image_cache_drop(&g_cover_dsc);
    free(g_cover_pixels);
    g_cover_pixels = pixels;
    describe_pixels(&g_cover_dsc, pixels, w, h);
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
        lv_image_set_inner_align(g_cover_img, LV_IMAGE_ALIGN_COVER);
        g_cover_pixels_mode = true;
        g_cover_path_src[0] = '\0';
        return true;
    }
    char src[900];
    snprintf(src, sizeof(src), "S:%s", path);
    lv_image_set_src(g_cover_img, src);
    lv_obj_set_size(g_cover_img, 84, 84);
    lv_obj_set_pos(g_cover_img, 0, 0);
    lv_image_set_inner_align(g_cover_img, LV_IMAGE_ALIGN_COVER);
    g_cover_pixels_mode = false;
    snprintf(g_cover_path_src, sizeof(g_cover_path_src), "%s", path);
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
        g_cover_valid = false;
        lv_obj_add_flag(g_cover_box, LV_OBJ_FLAG_HIDDEN);
        if (g_icon_img) lv_obj_clear_flag(g_icon_img, LV_OBJ_FLAG_HIDDEN);
        wps_sync_cover();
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
        g_cover_valid = true;
        lv_obj_clear_flag(g_cover_box, LV_OBJ_FLAG_HIDDEN);
        if (g_icon_img) lv_obj_add_flag(g_icon_img, LV_OBJ_FLAG_HIDDEN);
        if (embedded) shelf_log("music UI: cover embedded %s", key);
        else shelf_log("music UI: cover %s", found);
    } else {
        g_cover_valid = false;
        lv_obj_add_flag(g_cover_box, LV_OBJ_FLAG_HIDDEN);
        if (g_icon_img) lv_obj_clear_flag(g_icon_img, LV_OBJ_FLAG_HIDDEN);
    }
    wps_sync_cover();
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
    home_build_library_rows();
    browse_filter();
}

/* ------------------------------------------------------- home / wps / queue */

#define HOME_ITEMS 8
static char g_home_album_names[HOME_ITEMS][192];
static char g_home_album_artists[HOME_ITEMS][192];
static char g_home_artist_names[HOME_ITEMS][SHELF_ARTIST_NAME_MAX];
static int g_home_album_count;
static int g_home_artist_count;
static int g_queue_last_track = -1;
static uint32_t g_wps_at_elapsed = 0;

static void first_glyph(const char * s, char out[8])
{
    memset(out, 0, 8);
    if (!s || !s[0]) { out[0] = '?'; return; }
    unsigned char c = (unsigned char) s[0];
    int n = 1;
    if (c >= 0xF0) n = 4;
    else if (c >= 0xE0) n = 3;
    else if (c >= 0xC0) n = 2;
    int i = 0;
    while (i < n && s[i] && i < 7) { out[i] = s[i]; i++; }
}

static uint32_t name_color(const char * name, int salt)
{
    static const uint32_t palette[] = {
        0x4A7BF7, 0xE0663C, 0x2FA37E, 0x9B6BE8, 0xD95F8A,
        0x2E9E8F, 0xE0A23C, 0x5B6CC9, 0x3C86C9, 0xC0564F,
    };
    unsigned h = (unsigned) salt * 131u;
    if (name)
        for (const unsigned char * p = (const unsigned char *) name; *p; p++)
            h = h * 33u + *p;
    return palette[h % (sizeof(palette) / sizeof(palette[0]))];
}

static uint32_t mix_color(uint32_t a, uint32_t b, int t)
{
    int r1 = (a >> 16) & 255, g1 = (a >> 8) & 255, b1 = a & 255;
    int r2 = (b >> 16) & 255, g2 = (b >> 8) & 255, b2 = b & 255;
    return (uint32_t) (((r1 + (r2 - r1) * t / 100) << 16) |
                       ((g1 + (g2 - g1) * t / 100) << 8) |
                       (b1 + (b2 - b1) * t / 100));
}

static void home_modules_load(void)
{
    if (g_home_modules_loaded) return;
    g_home_modules_loaded = true;
    g_home_module_count = 0;
    char path[512];
    shelf_path(path, sizeof(path), "/music_home.cfg");
    FILE * f = fopen(path, "r");
    if (f) {
        char line[160];
        while (fgets(line, sizeof(line), f)) {
            char * nl = strpbrk(line, "\r\n");
            if (nl) *nl = '\0';
            char * p = line;
            while (*p) {
                while (*p == ' ' || *p == '\t' || *p == ',' || *p == '=') p++;
                if (!*p) break;
                char * start = p;
                while (*p && *p != ' ' && *p != '\t' && *p != ',' && *p != '=') p++;
                char tok[20];
                size_t n = (size_t) (p - start);
                if (n >= sizeof(tok)) n = sizeof(tok) - 1;
                memcpy(tok, start, n);
                tok[n] = '\0';
                const char * mod = NULL;
                if (strcmp(tok, "albums") == 0) mod = "albums";
                else if (strcmp(tok, "artists") == 0) mod = "artists";
                else if (strcmp(tok, "shortcuts") == 0) mod = "shortcuts";
                if (!mod) continue;
                bool exists = false;
                for (int i = 0; i < g_home_module_count; i++)
                    if (strcmp(g_home_modules[i], mod) == 0) exists = true;
                if (!exists && g_home_module_count < 4)
                    snprintf(g_home_modules[g_home_module_count++], 16, "%s", mod);
            }
        }
        fclose(f);
    }
    if (g_home_module_count == 0) {
        snprintf(g_home_modules[0], 16, "albums");
        snprintf(g_home_modules[1], 16, "artists");
        snprintf(g_home_modules[2], 16, "shortcuts");
        g_home_module_count = 3;
    }
}

/* Keep stable paths on disk. Library indices can change after a rescan. */
static char recent[HOME_ITEMS][SHELF_AUDIO_PATH_LEN];
static int artist_tracks[HOME_ITEMS], album_tracks[HOME_ITEMS];

static bool save_recent(void)
{
    char path[768], tmp[780];
    if (!shelf_storage_app_file("music", "recent.txt", path, sizeof(path))) return false;
    snprintf(tmp, sizeof(tmp), "%s.tmp", path);
    FILE * f = fopen(tmp, "w");
    if (!f) return false;
    for (int i = 0; i < HOME_ITEMS && recent[i][0]; i++) fprintf(f, "%s\n", recent[i]);
    bool ok = !ferror(f);
    if (fclose(f) == 0 && ok && rename(tmp, path) == 0) return true;
    unlink(tmp);
    return false;
}

static void load_recent(void)
{
    memset(recent, 0, sizeof(recent));
    char path[768];
    if (!shelf_storage_app_file("music", "recent.txt", path, sizeof(path))) return;
    FILE * f = fopen(path, "r");
    if (!f) return;
    char line[SHELF_AUDIO_PATH_LEN + 2];
    for (int i = 0; i < HOME_ITEMS && fgets(line, sizeof(line), f); i++) {
        line[strcspn(line, "\r\n")] = '\0';
        if (strlen(line) >= sizeof(recent[i])) break;
        strcpy(recent[i], line);
    }
    fclose(f);
}

static bool remember_track(int id)
{
    const char * path = g_tracks[id].path;
    if (!strcmp(path, recent[0])) return false;
    int i = 1;
    while (i < HOME_ITEMS - 1 && strcmp(path, recent[i])) i++;
    memmove(recent + 1, recent, (size_t) i * sizeof(recent[0]));
    snprintf(recent[0], sizeof(recent[0]), "%s", path);
    if (!save_recent()) shelf_log("music: unable to save recent tracks");
    return true;
}

static void singer_name(int id, char * out)
{
    char names[SHELF_ARTIST_PARTS_MAX][SHELF_ARTIST_NAME_MAX];
    track_view_names(&g_tracks[id], VIEW_SINGERS, names);
    snprintf(out, SHELF_ARTIST_NAME_MAX, "%s", names[0]);
}

static bool artist_favorite(const char * artist, bool toggle)
{
    char path[768], tmp[780], line[SHELF_ARTIST_NAME_MAX + 2];
    if (!shelf_storage_app_file("music", "artists.txt", path, sizeof(path))) return false;
    snprintf(tmp, sizeof(tmp), "%s.tmp", path);
    FILE * in = fopen(path, "r");
    if (!in && errno != ENOENT) return false;
    FILE * out = toggle ? fopen(tmp, "w") : NULL;
    bool found = false;
    while (in && fgets(line, sizeof(line), in)) {
        line[strcspn(line, "\r\n")] = '\0';
        if (!strcasecmp(line, artist)) found = true;
        else if (out) fprintf(out, "%s\n", line);
    }
    bool ok = !in || !ferror(in);
    if (in) fclose(in);
    if (out) {
        if (!found) fprintf(out, "%s\n", artist);
        ok = ok && !ferror(out);
        if (fclose(out) == 0 && ok && rename(tmp, path) == 0) return !found;
        unlink(tmp);
    }
    if (toggle) shelf_log("music: unable to save favorite artist");
    return found;
}

static void home_like_cb(lv_event_t * e)
{
    lv_event_stop_bubbling(e);
    if (g_home_current < 0 || !g_tracks[g_home_current].artist[0]) return;
    char artist[SHELF_ARTIST_NAME_MAX];
    singer_name(g_home_current, artist);
    bool liked = artist_favorite(artist, true);
    shelf_icon_set(g_home_like, liked ? "thumb_up_fill" : "thumb_up");
}

/* Load at most one thumbnail per timer tick. The first letter remains visible
 * for missing or unsupported artwork. Each image owns its decoded buffer. */
typedef struct {
    lv_obj_t * box;
    int track;
    int side;
    int display_side;
} art_request_t;

static art_request_t art_requests[HOME_ITEMS * 2];
static int art_count, art_next;
static lv_timer_t * art_timer;

static void art_free_cb(lv_event_t * e)
{
    lv_image_dsc_t * dsc = lv_event_get_user_data(e);
    lv_image_cache_drop(dsc);
    free((void *) dsc->data);
    free(dsc);
}

static void art_tick(lv_timer_t * timer)
{
    art_request_t req = art_requests[art_next++];
    if (art_next == art_count) {
        lv_timer_delete(timer);
        art_timer = NULL;
    }
    const char * path = g_tracks[req.track].path;
    char file[820];
    int side = req.side, w = side, h = side;
    int display = req.display_side > 0 ? req.display_side : side;
    uint16_t * pixels = NULL;
    if (!find_disk_cover(path, file, sizeof(file)) ||
        !shelf_image_decode_fit(file, side, side, &pixels, &w, &h)) {
        shelf_embedded_t emb;
        if (!shelf_embedded_read(path, SHELF_EMBED_COVER, &emb)) return;
        w = h = side;
        if (emb.cover) pixels = malloc((size_t) side * side * 2);
        bool ok = pixels && shelf_cover_decode_jpeg_mem(emb.cover, emb.cover_size, side, pixels);
        shelf_embedded_free(&emb);
        if (!ok) {
            free(pixels);
            return;
        }
    }
    lv_image_dsc_t * dsc = malloc(sizeof(*dsc));
    if (!dsc) { free(pixels); return; }
    describe_pixels(dsc, pixels, w, h);
    lv_obj_set_style_clip_corner(req.box, true, 0);
    lv_obj_t * image = lv_image_create(req.box);
    lv_obj_clear_flag(image, LV_OBJ_FLAG_CLICKABLE);
    lv_image_set_src(image, dsc);
    lv_obj_set_size(image, display, display);
    lv_image_set_inner_align(image, LV_IMAGE_ALIGN_COVER);
    lv_obj_add_event_cb(image, art_free_cb, LV_EVENT_DELETE, dsc);
}

static void cancel_art(void)
{
    if (art_timer) lv_timer_delete(art_timer);
    art_timer = NULL;
    art_count = art_next = 0;
}

static bool home_boot_id(char * out, size_t size)
{
    if (!out || size < 2) return false;
    out[0] = '\0';
    FILE * f = fopen("/proc/sys/kernel/random/boot_id", "r");
    if (!f) return false;
    if (fgets(out, (int) size, f))
        out[strcspn(out, "\r\n")] = '\0';
    fclose(f);
    return out[0] != '\0';
}

static bool home_unknown_name(const char * name)
{
    if (!name || !name[0]) return true;
    if (strncmp(name, "未知", strlen("未知")) == 0) return true;
    if (!strcasecmp(name, "unknown") ||
        !strcasecmp(name, "unknown artist") ||
        !strcasecmp(name, "unknown singer") ||
        !strcasecmp(name, "unknown album"))
        return true;
    return false;
}

static void home_clean_field(const char * in, char * out, size_t size)
{
    if (!out || !size) return;
    if (!in) { out[0] = '\0'; return; }
    size_t j = 0;
    for (size_t i = 0; in[i] && j + 1 < size; i++) {
        char c = in[i];
        if (c == '\t' || c == '\r' || c == '\n') c = ' ';
        out[j++] = c;
    }
    out[j] = '\0';
}

typedef struct {
    char path[SHELF_AUDIO_PATH_LEN];
    unsigned int count;
} home_play_count_t;

typedef struct {
    char name[192];
    char artist[192];
    unsigned long count;
    int rep;
} home_top_event_t;

static int home_path_index_cmp(const void * a, const void * b)
{
    int ia = *(const int *) a;
    int ib = *(const int *) b;
    return strcmp(g_tracks[ia].path, g_tracks[ib].path);
}

static int home_event_artist_cmp(const void * a, const void * b)
{
    const home_top_event_t * ea = (const home_top_event_t *) a;
    const home_top_event_t * eb = (const home_top_event_t *) b;
    return strcasecmp(ea->name, eb->name);
}

static int home_event_album_cmp(const void * a, const void * b)
{
    const home_top_event_t * ea = (const home_top_event_t *) a;
    const home_top_event_t * eb = (const home_top_event_t *) b;
    int c = strcasecmp(ea->name, eb->name);
    return c ? c : strcasecmp(ea->artist, eb->artist);
}

static int home_event_count_cmp(const void * a, const void * b)
{
    const home_top_event_t * ea = (const home_top_event_t *) a;
    const home_top_event_t * eb = (const home_top_event_t *) b;
    if (ea->count != eb->count) return ea->count < eb->count ? 1 : -1;
    int c = strcasecmp(ea->name, eb->name);
    return c ? c : strcasecmp(ea->artist, eb->artist);
}

static bool home_event_push(home_top_event_t ** list, int * used, int * cap,
                            const char * name, const char * artist,
                            unsigned long count, int rep)
{
    if (*used == *cap) {
        int ncap = *cap ? *cap * 2 : 64;
        home_top_event_t * grown = (home_top_event_t *) realloc(
            *list, (size_t) ncap * sizeof(*grown));
        if (!grown) return false;
        *list = grown;
        *cap = ncap;
    }
    home_top_event_t * e = &(*list)[(*used)++];
    snprintf(e->name, sizeof(e->name), "%s", name ? name : "");
    snprintf(e->artist, sizeof(e->artist), "%s", artist ? artist : "");
    e->count = count;
    e->rep = rep;
    return true;
}

static void home_top_write_snapshot(void)
{
    FILE * f = fopen("/tmp/shelf-home-top.tmp", "w");
    if (!f) return;
    char boot[64] = "";
    home_boot_id(boot, sizeof(boot));
    fprintf(f, "v1\nboot=%s\n", boot);
    for (int i = 0; i < g_home_artist_count; i++) {
        char name[192];
        home_clean_field(g_home_artist_names[i], name, sizeof(name));
        fprintf(f, "A\t%s\n", name);
    }
    for (int i = 0; i < g_home_album_count; i++) {
        char album[192], artist[192];
        home_clean_field(g_home_album_names[i], album, sizeof(album));
        home_clean_field(g_home_album_artists[i], artist, sizeof(artist));
        fprintf(f, "B\t%s\t%s\n", album, artist);
    }
    fclose(f);
    rename("/tmp/shelf-home-top.tmp", "/tmp/shelf-home-top");
}

static int home_find_artist_track(const char * name)
{
    for (int i = 0; i < g_track_count; i++)
        if (track_matches_artist(&g_tracks[i], VIEW_SINGERS, name)) return i;
    return -1;
}

static int home_find_album_track(const char * album, const char * artist)
{
    for (int i = 0; i < g_track_count; i++) {
        if (strcasecmp(track_album_name(&g_tracks[i]), album)) continue;
        if (strcasecmp(track_album_artist(&g_tracks[i]), artist)) continue;
        return i;
    }
    return -1;
}

static bool home_top_load_snapshot(void)
{
    FILE * f = fopen("/tmp/shelf-home-top", "r");
    if (!f) return false;
    char line[512];
    if (!fgets(line, sizeof(line), f) || strncmp(line, "v1", 2) != 0) {
        fclose(f);
        return false;
    }
    if (!fgets(line, sizeof(line), f) || strncmp(line, "boot=", 5) != 0) {
        fclose(f);
        return false;
    }
    line[strcspn(line, "\r\n")] = '\0';
    char boot[64];
    bool have_boot = home_boot_id(boot, sizeof(boot));
    if (have_boot && strcmp(boot, line + 5) != 0) {
        fclose(f);
        return false;
    }
    while (fgets(line, sizeof(line), f)) {
        line[strcspn(line, "\r\n")] = '\0';
        if (line[0] == 'A' && line[1] == '\t' && g_home_artist_count < HOME_ITEMS) {
            const char * name = line + 2;
            if (home_unknown_name(name)) continue;
            int idx = home_find_artist_track(name);
            if (idx < 0) continue;
            snprintf(g_home_artist_names[g_home_artist_count], SHELF_ARTIST_NAME_MAX,
                     "%s", name);
            artist_tracks[g_home_artist_count++] = idx;
        } else if (line[0] == 'B' && line[1] == '\t' && g_home_album_count < HOME_ITEMS) {
            char album[192], artist[192];
            const char * p = line + 2;
            const char * tab = strchr(p, '\t');
            if (!tab) continue;
            size_t alen = (size_t) (tab - p);
            if (alen >= sizeof(album)) alen = sizeof(album) - 1;
            memcpy(album, p, alen);
            album[alen] = '\0';
            snprintf(artist, sizeof(artist), "%s", tab + 1);
            if (home_unknown_name(album)) continue;
            int idx = home_find_album_track(album, artist);
            if (idx < 0) continue;
            snprintf(g_home_album_names[g_home_album_count],
                     sizeof(g_home_album_names[g_home_album_count]), "%s", album);
            snprintf(g_home_album_artists[g_home_album_count],
                     sizeof(g_home_album_artists[g_home_album_count]), "%s", artist);
            album_tracks[g_home_album_count++] = idx;
        }
    }
    fclose(f);
    return true;
}

static bool home_top_generate(void)
{
    if (g_track_count <= 0 || !g_tracks) return false;
    home_play_count_t * counts = NULL;
    int count_used = 0, count_cap = 0;
    char path[SHELF_AUDIO_PATH_LEN];
    shelf_path(path, sizeof(path), "/data/play_counts");
    FILE * f = fopen(path, "r");
    if (f) {
        char line[SHELF_AUDIO_PATH_LEN + 64];
        while (fgets(line, sizeof(line), f)) {
            char * tab = strchr(line, '\t');
            if (!tab) continue;
            *tab = '\0';
            unsigned long count = strtoul(line, NULL, 10);
            if (count == 0) continue;
            char * p = tab + 1;
            p[strcspn(p, "\r\n")] = '\0';
            if (!*p) continue;
            if (count_used == count_cap) {
                int ncap = count_cap ? count_cap * 2 : 64;
                home_play_count_t * grown = (home_play_count_t *) realloc(
                    counts, (size_t) ncap * sizeof(*grown));
                if (!grown) break;
                counts = grown;
                count_cap = ncap;
            }
            snprintf(counts[count_used].path, sizeof(counts[count_used].path), "%s", p);
            counts[count_used].count = count > UINT_MAX ? UINT_MAX : (unsigned int) count;
            count_used++;
        }
        fclose(f);
    }
    int * by_path = (int *) malloc((size_t) g_track_count * sizeof(int));
    if (!by_path) {
        free(counts);
        return false;
    }
    for (int i = 0; i < g_track_count; i++) by_path[i] = i;
    if (g_track_count > 1)
        qsort(by_path, (size_t) g_track_count, sizeof(int), home_path_index_cmp);

    home_top_event_t * artists = NULL;
    int artist_used = 0, artist_cap = 0;
    home_top_event_t * albums = NULL;
    int album_used = 0, album_cap = 0;
    bool ok = true;
    for (int ci = 0; ci < count_used && ok; ci++) {
        const char * want = counts[ci].path;
        int lo = 0, hi = g_track_count - 1, found = -1;
        while (lo <= hi) {
            int mid = lo + (hi - lo) / 2;
            int cmp = strcmp(g_tracks[by_path[mid]].path, want);
            if (!cmp) { found = by_path[mid]; break; }
            if (cmp < 0) lo = mid + 1;
            else hi = mid - 1;
        }
        if (found < 0) continue;
        char names[SHELF_ARTIST_PARTS_MAX][SHELF_ARTIST_NAME_MAX];
        int nnames = track_view_names(&g_tracks[found], VIEW_SINGERS, names);
        for (int k = 0; k < nnames && ok; k++) {
            if (home_unknown_name(names[k])) continue;
            ok = home_event_push(&artists, &artist_used, &artist_cap,
                                 names[k], "", counts[ci].count, found);
        }
        const char * album = track_album_name(&g_tracks[found]);
        const char * album_artist = track_album_artist(&g_tracks[found]);
        if (ok && !home_unknown_name(album))
            ok = home_event_push(&albums, &album_used, &album_cap,
                                 album, album_artist, counts[ci].count, found);
    }
    free(counts);
    free(by_path);
    if (!ok) {
        free(artists);
        free(albums);
        return false;
    }
    if (artist_used > 1) {
        qsort(artists, (size_t) artist_used, sizeof(*artists), home_event_artist_cmp);
        int merged = 0;
        for (int i = 0; i < artist_used; i++) {
            if (merged > 0 && strcasecmp(artists[merged - 1].name, artists[i].name) == 0) {
                artists[merged - 1].count += artists[i].count;
            } else {
                if (merged != i) artists[merged] = artists[i];
                merged++;
            }
        }
        artist_used = merged;
        qsort(artists, (size_t) artist_used, sizeof(*artists), home_event_count_cmp);
    }
    if (album_used > 1) {
        qsort(albums, (size_t) album_used, sizeof(*albums), home_event_album_cmp);
        int merged = 0;
        for (int i = 0; i < album_used; i++) {
            if (merged > 0 &&
                strcasecmp(albums[merged - 1].name, albums[i].name) == 0 &&
                strcasecmp(albums[merged - 1].artist, albums[i].artist) == 0) {
                albums[merged - 1].count += albums[i].count;
            } else {
                if (merged != i) albums[merged] = albums[i];
                merged++;
            }
        }
        album_used = merged;
        qsort(albums, (size_t) album_used, sizeof(*albums), home_event_count_cmp);
    }
    g_home_artist_count = 0;
    g_home_album_count = 0;
    for (int i = 0; i < artist_used && g_home_artist_count < HOME_ITEMS; i++) {
        snprintf(g_home_artist_names[g_home_artist_count], SHELF_ARTIST_NAME_MAX,
                 "%s", artists[i].name);
        artist_tracks[g_home_artist_count++] = artists[i].rep;
    }
    for (int i = 0; i < album_used && g_home_album_count < HOME_ITEMS; i++) {
        snprintf(g_home_album_names[g_home_album_count],
                 sizeof(g_home_album_names[g_home_album_count]), "%s", albums[i].name);
        snprintf(g_home_album_artists[g_home_album_count],
                 sizeof(g_home_album_artists[g_home_album_count]), "%s", albums[i].artist);
        album_tracks[g_home_album_count++] = albums[i].rep;
    }
    free(artists);
    free(albums);
    home_top_write_snapshot();
    return true;
}

static void home_collect_cards(void)
{
    g_home_artist_count = 0;
    g_home_album_count = 0;
    if (!home_top_load_snapshot() && g_track_count > 0)
        home_top_generate();
    lv_label_set_text(g_artist_heading, "爱听艺人");
    lv_label_set_text(g_album_heading, "最近播放");
}

static void home_album_cb(lv_event_t * e)
{
    lv_event_stop_bubbling(e);
    int idx = (int) (intptr_t) lv_event_get_user_data(e);
    if (idx < 0 || idx >= g_home_album_count) return;
    album_detail_open(g_home_album_names[idx], g_home_album_artists[idx],
                      ALBUM_RETURN_HOME);
}

static void home_artist_cb(lv_event_t * e)
{
    lv_event_stop_bubbling(e);
    int idx = (int) (intptr_t) lv_event_get_user_data(e);
    if (idx < 0 || idx >= g_home_artist_count) return;
    open_artist_albums_from_home(g_home_artist_names[idx]);
}

static void home_shortcut_cb(lv_event_t * e)
{
    lv_event_stop_bubbling(e);
    int code = (int) (intptr_t) lv_event_get_user_data(e);
    if (code == 3) {
        queue_open();
        return;
    }
    g_drill = 0;
    g_highlight = -1;
    g_filter_album[0] = '\0';
    g_filter_artist[0] = '\0';
    if (code == 0) g_view = VIEW_SONGS;
    else if (code == 1) g_view = VIEW_ALBUMS;
    else g_view = VIEW_SINGERS;
    g_last_subtitle[0] = '\0';
    update_tabs();
    build_view_data();
    if (g_list) lv_obj_scroll_to_y(g_list, 0, LV_ANIM_OFF);
    show_list_page();
}

static lv_obj_t * home_section_heading(lv_obj_t * parent, int y, const char * text)
{
    lv_obj_t * l = lv_label_create(parent);
    lv_label_set_text(l, text);
    set_font(l, g_font_18 ? g_font_18 : g_font_14);
    lv_obj_set_style_text_color(l, lv_color_white(), 0);
    lv_obj_set_pos(l, 24, y);
    return l;
}

static lv_obj_t * home_hscroll(lv_obj_t * parent, int y, int h)
{
    lv_obj_t * row = lv_obj_create(parent);
    lv_obj_remove_style_all(row);
    lv_obj_set_pos(row, 16, y);
    lv_obj_set_size(row, SHELF_W - 32, h);
    lv_obj_set_style_bg_opa(row, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(row, 0, 0);
    lv_obj_set_style_pad_all(row, 0, 0);
    lv_obj_add_flag(row, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_scroll_dir(row, LV_DIR_HOR);
    lv_obj_set_scrollbar_mode(row, LV_SCROLLBAR_MODE_OFF);
    lv_obj_clear_flag(row, LV_OBJ_FLAG_GESTURE_BUBBLE);
    return row;
}

static void home_build_modules(void)
{
    if (!g_home_scroll) return;
    home_modules_load();
    lv_obj_clean(g_home_scroll);
    lv_obj_scroll_to_y(g_home_scroll, 0, LV_ANIM_OFF);
    g_home_album_count = 0;
    g_home_artist_count = 0;

    if (g_tracks && g_track_count > 0) {
        for (int i = 0; i < g_track_count && g_home_album_count < 8; i++) {
            const char * al = g_tracks[i].album[0] ? g_tracks[i].album : "未知专辑";
            const char * ar = g_tracks[i].artist[0] ? g_tracks[i].artist : "未知艺术家";
            bool dup = false;
            for (int j = 0; j < g_home_album_count; j++)
                if (strcasecmp(g_home_album_names[j], al) == 0) dup = true;
            if (dup) continue;
            snprintf(g_home_album_names[g_home_album_count], 192, "%s", al);
            snprintf(g_home_album_artists[g_home_album_count], 192, "%s", ar);
            g_home_album_count++;
        }
        for (int i = 0; i < g_track_count && g_home_artist_count < 8; i++) {
            const char * ar = g_tracks[i].artist[0] ? g_tracks[i].artist : "未知艺术家";
            bool dup = false;
            for (int j = 0; j < g_home_artist_count; j++)
                if (strcasecmp(g_home_artist_names[j], ar) == 0) dup = true;
            if (dup) continue;
            snprintf(g_home_artist_names[g_home_artist_count], SHELF_ARTIST_NAME_MAX, "%s", ar);
            g_home_artist_count++;
        }
    }

    int cursor = 8;
    for (int m = 0; m < g_home_module_count; m++) {
        const char * mod = g_home_modules[m];
        if (strcmp(mod, "albums") == 0) {
            home_section_heading(g_home_scroll, cursor, "最近添加");
            cursor += 32;
            lv_obj_t * row = home_hscroll(g_home_scroll, cursor, 190);
            if (g_home_album_count == 0) {
                lv_obj_t * l = lv_label_create(row);
                lv_label_set_text(l, "等待曲库加载，或把音乐放进存储卡 Music");
                set_font(l, g_font_12);
                lv_obj_set_style_text_color(l, lv_color_hex(0x9AA6B8), 0);
                lv_obj_set_pos(l, 8, 40);
            }
            for (int i = 0; i < g_home_album_count; i++) {
                lv_obj_t * card = ui_obj(row, i * 160, 0, 148, 190);
                lv_obj_add_flag(card, LV_OBJ_FLAG_CLICKABLE);
                lv_obj_clear_flag(card, LV_OBJ_FLAG_GESTURE_BUBBLE);
                lv_obj_add_event_cb(card, home_album_cb, LV_EVENT_SHORT_CLICKED,
                                    (void *) (intptr_t) i);
                uint32_t c1 = name_color(g_home_album_names[i], 1);
                uint32_t c2 = mix_color(c1, 0x101018, 62);
                lv_obj_t * poster = ui_obj(card, 0, 0, 148, 130);
                lv_obj_clear_flag(poster, LV_OBJ_FLAG_CLICKABLE);
                lv_obj_set_style_radius(poster, 22, 0);
                lv_obj_set_style_bg_color(poster, lv_color_hex(c1), 0);
                lv_obj_set_style_bg_grad_color(poster, lv_color_hex(c2), 0);
                lv_obj_set_style_bg_grad_dir(poster, LV_GRAD_DIR_VER, 0);
                lv_obj_set_style_bg_opa(poster, LV_OPA_COVER, 0);
                lv_obj_t * glyph = lv_label_create(poster);
                char g[8];
                first_glyph(g_home_album_names[i], g);
                lv_label_set_text(glyph, g);
                set_font(glyph, g_font_40 ? g_font_40 : g_font_30);
                lv_obj_set_style_text_color(glyph, lv_color_white(), 0);
                lv_obj_center(glyph);
                lv_obj_t * tl = lv_label_create(card);
                lv_label_set_text(tl, g_home_album_names[i]);
                set_font(tl, g_font_14);
                lv_label_set_long_mode(tl, LV_LABEL_LONG_MODE_DOTS);
                lv_obj_set_style_text_color(tl, lv_color_white(), 0);
                lv_obj_set_pos(tl, 2, 136);
                lv_obj_set_size(tl, 144, 20);
                lv_obj_t * sl = lv_label_create(card);
                lv_label_set_text(sl, g_home_album_artists[i]);
                set_font(sl, g_font_12);
                lv_label_set_long_mode(sl, LV_LABEL_LONG_MODE_DOTS);
                lv_obj_set_style_text_color(sl, lv_color_hex(0x9AA6B8), 0);
                lv_obj_set_pos(sl, 2, 158);
                lv_obj_set_size(sl, 144, 18);
            }
            cursor += 204;
        } else if (strcmp(mod, "artists") == 0) {
            home_section_heading(g_home_scroll, cursor, "歌手");
            cursor += 32;
            lv_obj_t * row = home_hscroll(g_home_scroll, cursor, 136);
            if (g_home_artist_count == 0) {
                lv_obj_t * l = lv_label_create(row);
                lv_label_set_text(l, "曲库加载后显示歌手");
                set_font(l, g_font_12);
                lv_obj_set_style_text_color(l, lv_color_hex(0x9AA6B8), 0);
                lv_obj_set_pos(l, 8, 24);
            }
            for (int i = 0; i < g_home_artist_count; i++) {
                lv_obj_t * card = ui_obj(row, i * 112, 0, 100, 134);
                lv_obj_add_flag(card, LV_OBJ_FLAG_CLICKABLE);
                lv_obj_clear_flag(card, LV_OBJ_FLAG_GESTURE_BUBBLE);
                lv_obj_add_event_cb(card, home_artist_cb, LV_EVENT_SHORT_CLICKED,
                                    (void *) (intptr_t) i);
                uint32_t c1 = name_color(g_home_artist_names[i], 3);
                uint32_t c2 = mix_color(c1, 0x0E1016, 55);
                lv_obj_t * av = ui_obj(card, 13, 0, 74, 74);
                lv_obj_clear_flag(av, LV_OBJ_FLAG_CLICKABLE);
                lv_obj_set_style_radius(av, 37, 0);
                lv_obj_set_style_bg_color(av, lv_color_hex(c1), 0);
                lv_obj_set_style_bg_grad_color(av, lv_color_hex(c2), 0);
                lv_obj_set_style_bg_grad_dir(av, LV_GRAD_DIR_VER, 0);
                lv_obj_set_style_bg_opa(av, LV_OPA_COVER, 0);
                lv_obj_t * glyph = lv_label_create(av);
                char g[8];
                first_glyph(g_home_artist_names[i], g);
                lv_label_set_text(glyph, g);
                set_font(glyph, g_font_30);
                lv_obj_set_style_text_color(glyph, lv_color_white(), 0);
                lv_obj_center(glyph);
                lv_obj_t * nl = lv_label_create(card);
                lv_label_set_text(nl, g_home_artist_names[i]);
                set_font(nl, g_font_12);
                lv_label_set_long_mode(nl, LV_LABEL_LONG_MODE_DOTS);
                lv_obj_set_style_text_align(nl, LV_TEXT_ALIGN_CENTER, 0);
                lv_obj_set_style_text_color(nl, lv_color_hex(0xD6DCE8), 0);
                lv_obj_set_pos(nl, 0, 84);
                lv_obj_set_size(nl, 100, 18);
            }
            cursor += 150;
        } else if (strcmp(mod, "shortcuts") == 0) {
            home_section_heading(g_home_scroll, cursor, "快捷入口");
            cursor += 32;
            static const char * const titles[4] = {
                "本地音乐", "专辑", "歌手", "歌单 / 队列"
            };
            static const char * const subs[4] = {
                "全部歌曲", "按专辑浏览", "按歌手浏览", "当前播放列表"
            };
            static const uint32_t cols[4] = {
                0x4A7BF7, 0xE0663C, 0x2FA37E, 0x9B6BE8
            };
            static const char * const icons[4] = {
                "library_music", "album", "groups", "queue_music"
            };
            for (int i = 0; i < 4; i++) {
                int x = (i % 2) * 230;
                int y = cursor + (i / 2) * 88;
                lv_obj_t * tile = ui_obj(g_home_scroll, 10 + x, y, 218, 76);
                lv_obj_add_flag(tile, LV_OBJ_FLAG_CLICKABLE);
                lv_obj_clear_flag(tile, LV_OBJ_FLAG_GESTURE_BUBBLE);
                lv_obj_set_style_radius(tile, 20, 0);
                lv_obj_set_style_bg_color(tile, lv_color_white(), 0);
                lv_obj_set_style_bg_opa(tile, 12, 0);
                lv_obj_set_style_bg_opa(tile, 26, LV_PART_MAIN | LV_STATE_PRESSED);
                lv_obj_add_event_cb(tile, home_shortcut_cb, LV_EVENT_SHORT_CLICKED,
                                    (void *) (intptr_t) i);
                lv_obj_t * dot = ui_obj(tile, 14, 18, 40, 40);
                lv_obj_clear_flag(dot, LV_OBJ_FLAG_CLICKABLE);
                lv_obj_set_style_radius(dot, 20, 0);
                lv_obj_set_style_bg_color(dot, lv_color_hex(cols[i]), 0);
                lv_obj_set_style_bg_opa(dot, LV_OPA_COVER, 0);
                shelf_icon_create(dot, icons[i], 8, 8, 24);
                lv_obj_t * tl = lv_label_create(tile);
                lv_label_set_text(tl, titles[i]);
                set_font(tl, g_font_14);
                lv_obj_set_style_text_color(tl, lv_color_white(), 0);
                lv_obj_set_pos(tl, 64, 14);
                lv_obj_t * sl = lv_label_create(tile);
                lv_label_set_text(sl, subs[i]);
                set_font(sl, g_font_12);
                lv_obj_set_style_text_color(sl, lv_color_hex(0x9AA6B8), 0);
                lv_obj_set_pos(sl, 64, 40);
            }
            cursor += 184;
        }
        cursor += 8;
    }
    lv_obj_t * spacer = ui_obj(g_home_scroll, 0, cursor, 1, 80);
    lv_obj_clear_flag(spacer, LV_OBJ_FLAG_CLICKABLE);
    g_home_tracks_built = true;
}

static void home_scroll_cb(lv_event_t * e)
{
    if (lv_event_get_code(e) != LV_EVENT_SCROLL) return;
    if (!g_home_scroll) return;
    int sy = (int) lv_obj_get_scroll_y(g_home_scroll);
    if (sy < 0) sy = 0;
    if (sy > 70) sy = 70;
    int t = sy * 255 / 70;
    if (g_home_title_big) {
        lv_obj_set_style_text_opa(g_home_title_big, (lv_opa_t) (255 - t), 0);
        lv_obj_set_pos(g_home_title_big, 24, 56 - sy * 34 / 70);
    }
    if (g_home_title_small)
        lv_obj_set_style_text_opa(g_home_title_small, (lv_opa_t) t, 0);
}

static void home_mini_play_cb(lv_event_t * e)
{
    lv_event_stop_bubbling(e);
    maybe_restore_last_queue();
    shelf_audio_command("toggle");
}

static void home_mini_next_cb(lv_event_t * e)
{
    lv_event_stop_bubbling(e);
    maybe_restore_last_queue();
    shelf_audio_command("next");
}

static void build_home_page(lv_obj_t * parent)
{
    g_home_page = ui_obj(parent, 0, 0, SHELF_W, SHELF_H);
    lv_obj_clear_flag(g_home_page, LV_OBJ_FLAG_CLICKABLE);

    lv_obj_t * bg = ui_obj(g_home_page, 0, 0, SHELF_W, SHELF_H);
    lv_obj_clear_flag(bg, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_bg_color(bg, lv_color_hex(0x17181E), 0);
    lv_obj_set_style_bg_grad_color(bg, lv_color_hex(0x050507), 0);
    lv_obj_set_style_bg_grad_dir(bg, LV_GRAD_DIR_VER, 0);
    lv_obj_set_style_bg_opa(bg, LV_OPA_COVER, 0);

    g_home_title_big = lv_label_create(g_home_page);
    lv_label_set_text(g_home_title_big, "音乐");
    set_font(g_home_title_big, g_font_40 ? g_font_40 : g_font_30);
    lv_obj_set_style_text_color(g_home_title_big, lv_color_white(), 0);
    lv_obj_set_pos(g_home_title_big, 24, 56);

    g_home_title_small = lv_label_create(g_home_page);
    lv_label_set_text(g_home_title_small, "音乐");
    set_font(g_home_title_small, g_font_18 ? g_font_18 : g_font_14);
    lv_obj_set_style_text_color(g_home_title_small, lv_color_white(), 0);
    lv_obj_set_style_text_opa(g_home_title_small, LV_OPA_TRANSP, 0);
    lv_obj_set_pos(g_home_title_small, 24, 18);

    lv_obj_t * sub = lv_label_create(g_home_page);
    lv_label_set_text(sub, "本地曲库 · 发现你的音乐");
    set_font(sub, g_font_14);
    lv_obj_set_style_text_color(sub, lv_color_hex(0x98989F), 0);
    lv_obj_set_pos(sub, 26, 106);

    lv_obj_t * library_btn = ui_obj(g_home_page, 364, 54, 100, 48);
    lv_obj_add_flag(library_btn, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(library_btn, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_set_style_bg_color(library_btn, lv_color_white(), 0);
    lv_obj_set_style_bg_opa(library_btn, 12, 0);
    lv_obj_set_style_bg_opa(library_btn, 26, LV_PART_MAIN | LV_STATE_PRESSED);
    lv_obj_set_style_radius(library_btn, 24, 0);
    lv_obj_add_event_cb(library_btn, home_library_cb, LV_EVENT_SHORT_CLICKED, NULL);
    shelf_icon_create(library_btn, "library_music", 18, 12, 24);
    lv_obj_t * library_label = lv_label_create(library_btn);
    lv_label_set_text(library_label, "曲库");
    set_font(library_label, g_font_14);
    lv_obj_set_style_text_color(library_label, lv_color_white(), 0);
    lv_obj_set_pos(library_label, 48, 14);
    lv_obj_clear_flag(library_label, LV_OBJ_FLAG_CLICKABLE);

    g_home_scroll = lv_obj_create(g_home_page);
    lv_obj_remove_style_all(g_home_scroll);
    lv_obj_set_pos(g_home_scroll, 0, 146);
    lv_obj_set_size(g_home_scroll, SHELF_W, 500);
    lv_obj_set_style_bg_opa(g_home_scroll, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(g_home_scroll, 0, 0);
    lv_obj_set_style_pad_all(g_home_scroll, 0, 0);
    lv_obj_add_flag(g_home_scroll, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_clear_flag(g_home_scroll, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_set_scroll_dir(g_home_scroll, LV_DIR_VER);
    lv_obj_set_scrollbar_mode(g_home_scroll, LV_SCROLLBAR_MODE_OFF);
    lv_obj_add_event_cb(g_home_scroll, home_scroll_cb, LV_EVENT_SCROLL, NULL);
    home_build_modules();

    g_home_mini = ui_obj(g_home_page, 16, 652, 448, 82);
    lv_obj_add_flag(g_home_mini, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(g_home_mini, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_set_style_bg_color(g_home_mini, lv_color_hex(0x1C1E26), 0);
    lv_obj_set_style_bg_opa(g_home_mini, 244, 0);
    lv_obj_set_style_border_width(g_home_mini, 1, 0);
    lv_obj_set_style_border_color(g_home_mini, lv_color_white(), 0);
    lv_obj_set_style_border_opa(g_home_mini, 22, 0);
    lv_obj_set_style_radius(g_home_mini, 26, 0);
    lv_obj_set_style_opa(g_home_mini, 220, LV_STATE_PRESSED);
    lv_obj_add_event_cb(g_home_mini, open_wps_cb, LV_EVENT_SHORT_CLICKED, NULL);

    g_home_mini_art = ui_obj(g_home_mini, 12, 12, 58, 58);
    lv_obj_clear_flag(g_home_mini_art, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_radius(g_home_mini_art, 18, 0);
    lv_obj_set_style_bg_color(g_home_mini_art, lv_color_hex(0x4A7BF7), 0);
    lv_obj_set_style_bg_grad_color(g_home_mini_art, lv_color_hex(0x1C2B55), 0);
    lv_obj_set_style_bg_grad_dir(g_home_mini_art, LV_GRAD_DIR_VER, 0);
    lv_obj_set_style_bg_opa(g_home_mini_art, LV_OPA_COVER, 0);
    lv_obj_t * art_lbl = lv_label_create(g_home_mini_art);
    lv_label_set_text(art_lbl, "♪");
    set_font(art_lbl, g_font_18 ? g_font_18 : g_font_14);
    lv_obj_set_style_text_color(art_lbl, lv_color_white(), 0);
    lv_obj_center(art_lbl);

    g_home_mini_title = lv_label_create(g_home_mini);
    lv_label_set_text(g_home_mini_title, "未播放");
    set_font(g_home_mini_title, g_font_14);
    lv_label_set_long_mode(g_home_mini_title, LV_LABEL_LONG_MODE_DOTS);
    lv_obj_set_style_text_color(g_home_mini_title, lv_color_white(), 0);
    lv_obj_set_pos(g_home_mini_title, 82, 14);
    lv_obj_set_size(g_home_mini_title, 238, 22);

    g_home_mini_sub = lv_label_create(g_home_mini);
    lv_label_set_text(g_home_mini_sub, "Shelf 音乐");
    set_font(g_home_mini_sub, g_font_12);
    lv_label_set_long_mode(g_home_mini_sub, LV_LABEL_LONG_MODE_DOTS);
    lv_obj_set_style_text_color(g_home_mini_sub, lv_color_hex(0x9AA6B8), 0);
    lv_obj_set_pos(g_home_mini_sub, 82, 42);
    lv_obj_set_size(g_home_mini_sub, 238, 18);

    lv_obj_t * play = ui_obj(g_home_mini, 326, 17, 48, 48);
    lv_obj_add_flag(play, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(play, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_set_style_bg_color(play, lv_color_white(), 0);
    lv_obj_set_style_bg_opa(play, 18, 0);
    lv_obj_set_style_radius(play, 24, 0);
    lv_obj_add_event_cb(play, home_mini_play_cb, LV_EVENT_SHORT_CLICKED, NULL);
    g_home_mini_play = shelf_icon_create(play, "play_arrow_fill", 12, 12, 24);
    lv_obj_center(g_home_mini_play);

    lv_obj_t * next = ui_obj(g_home_mini, 380, 17, 48, 48);
    lv_obj_add_flag(next, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(next, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_set_style_bg_color(next, lv_color_white(), 0);
    lv_obj_set_style_bg_opa(next, 18, 0);
    lv_obj_set_style_radius(next, 24, 0);
    lv_obj_add_event_cb(next, home_mini_next_cb, LV_EVENT_SHORT_CLICKED, NULL);
    lv_obj_t * nl = shelf_icon_create(next, "skip_next_fill", 12, 12, 24);
    lv_obj_center(nl);

    lv_obj_t * track = ui_obj(g_home_mini, 12, 76, 424, 2);
    lv_obj_clear_flag(track, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_bg_color(track, lv_color_white(), 0);
    lv_obj_set_style_bg_opa(track, 28, 0);
    lv_obj_set_style_radius(track, 1, 0);
    g_home_mini_progress = ui_obj(track, 0, 0, 0, 2);
    lv_obj_clear_flag(g_home_mini_progress, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_bg_color(g_home_mini_progress, lv_color_white(), 0);
    lv_obj_set_style_bg_opa(g_home_mini_progress, 180, 0);
    lv_obj_set_style_radius(g_home_mini_progress, 1, 0);

    lv_obj_add_flag(g_home_mini, LV_OBJ_FLAG_HIDDEN);
}

static void home_update_mini(const shelf_audio_state_t * st, bool have_track)
{
    if (!g_home_mini) return;
    if (!have_track || st->state == SHELF_AUDIO_STOPPED) {
        lv_obj_add_flag(g_home_mini, LV_OBJ_FLAG_HIDDEN);
        return;
    }
    lv_obj_remove_flag(g_home_mini, LV_OBJ_FLAG_HIDDEN);
    const char * title = st->title[0] ? st->title : "未知曲目";
    lv_label_set_text(g_home_mini_title, title);
    char sub[256];
    if (st->track >= 0 && st->track < g_track_count && g_tracks) {
        const shelf_audio_track_t * t = &g_tracks[st->track];
        snprintf(sub, sizeof(sub), "%s · %s",
                 t->artist[0] ? t->artist : "未知艺术家",
                 t->album[0] ? t->album : "未知专辑");
    } else {
        snprintf(sub, sizeof(sub), "%s", st->state == SHELF_AUDIO_PLAYING ? "正在播放" : "已暂停");
    }
    lv_label_set_text(g_home_mini_sub, sub);
    shelf_icon_set(g_home_mini_play,
                   st->state == SHELF_AUDIO_PLAYING ? "pause_fill" : "play_arrow_fill");
    if (g_home_mini_progress) {
        uint64_t dur = st->duration_ms;
        int w = dur ? (int) ((st->position_ms * 424ull) / dur) : 0;
        if (w < 0) w = 0;
        if (w > 424) w = 424;
        lv_obj_set_width(g_home_mini_progress, w);
    }
    uint32_t c1 = name_color(title, 5);
    uint32_t c2 = mix_color(c1, 0x101018, 62);
    lv_obj_set_style_bg_color(g_home_mini_art, lv_color_hex(c1), 0);
    lv_obj_set_style_bg_grad_color(g_home_mini_art, lv_color_hex(c2), 0);
    lv_obj_t * art_lbl = lv_obj_get_child(g_home_mini_art, 0);
    if (art_lbl) {
        char g[8];
        first_glyph(title, g);
        lv_label_set_text(art_lbl, g);
    }
}

/* ---------------------------------------------------------- light home */
/* Lay out the new Material 3 music home from the Figma study while keeping
 * the real Shelf library/current-playback data and existing playback APIs. */

#define HOME_HERO_W 419
#define HOME_HERO_PROGRESS_W 163
#define HOME_NAV_Y 690
#define HOME_SCROLL_H SHELF_H

static lv_obj_t * home_light_hscroll(lv_obj_t * parent, int x, int y, int w, int h)
{
    lv_obj_t * row = ui_obj(parent, x, y, w, h);
    lv_obj_set_style_bg_opa(row, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(row, 0, 0);
    lv_obj_set_style_pad_all(row, 0, 0);
    lv_obj_add_flag(row, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_clear_flag(row, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_set_scroll_dir(row, LV_DIR_HOR);
    lv_obj_set_scrollbar_mode(row, LV_SCROLLBAR_MODE_OFF);
    return row;
}

static lv_obj_t * home_light_icon_button(lv_obj_t * parent, int x, int y,
                                         const char * icon, lv_event_cb_t cb)
{
    lv_obj_t * b = ui_obj(parent, x, y, 40, 44);
    lv_obj_add_flag(b, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(b, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_set_style_bg_color(b, lv_color_white(), 0);
    lv_obj_set_style_bg_opa(b, 0, 0);
    lv_obj_set_style_bg_opa(b, 20, LV_PART_MAIN | LV_STATE_PRESSED);
    lv_obj_set_style_radius(b, 24, 0);
    lv_obj_add_event_cb(b, cb, LV_EVENT_SHORT_CLICKED, NULL);
    return shelf_icon_create(b, icon, 9, 11, 22);
}

static void home_nav_home_cb(lv_event_t * e)
{
    lv_event_stop_bubbling(e);
    if (g_home_scroll) lv_obj_scroll_to_y(g_home_scroll, 0, LV_ANIM_ON);
}

static void home_bar_press_cb(lv_event_t * e)
{
    if (lv_event_get_target(e) != g_home_appbar) return;
    if (g_home_bar_drag_mode == 2) {
        g_home_bar_gesture_used = true;
        return;
    }
    g_home_bar_gesture_used = false;
    g_home_bar_horizontal = false;
    g_home_bar_vertical = false;
    lv_indev_t * indev = lv_indev_active();
    if (!indev) return;
    lv_point_t pt;
    lv_indev_get_point(indev, &pt);
    g_home_bar_press_x = g_home_bar_last_x = g_home_bar_prev_x = (int) pt.x;
    g_home_bar_press_y = (int) pt.y;
    g_home_bar_last_t = g_home_bar_prev_t = lv_tick_get();
}

static void home_bar_click_cb(lv_event_t * e)
{
    lv_event_stop_bubbling(e);
    if (g_home_bar_gesture_used) {
        g_home_bar_gesture_used = false;
        return;
    }
    open_wps();
}

static void home_bar_gesture_cb(lv_event_t * e)
{
    lv_indev_t * indev = lv_event_get_indev(e);
    if (!indev) return;
    lv_dir_t dir = lv_indev_get_gesture_dir(indev);
    g_home_bar_gesture_used = true;
    if (dir == LV_DIR_LEFT) {
        g_home_bar_pending_dir = 1;
        g_home_bar_pending_until = lv_tick_get() + 1200;
        shelf_audio_command("next");
    } else if (dir == LV_DIR_RIGHT) {
        g_home_bar_pending_dir = -1;
        g_home_bar_pending_until = lv_tick_get() + 1200;
        shelf_audio_command("prev");
    } else {
        shelf_ui_app_gesture(dir);
    }
}

static void home_hero_toggle_cb(lv_event_t * e)
{
    lv_event_stop_bubbling(e);
    maybe_restore_last_queue();
    shelf_audio_command("toggle");
}

static void home_hero_prev_cb(lv_event_t * e)
{
    lv_event_stop_bubbling(e);
    maybe_restore_last_queue();
    shelf_audio_command("prev");
}

static void home_hero_next_cb(lv_event_t * e)
{
    lv_event_stop_bubbling(e);
    maybe_restore_last_queue();
    shelf_audio_command("next");
}

static void home_hero_shuffle_cb(lv_event_t * e)
{
    lv_event_stop_bubbling(e);
    shelf_audio_state_t st;
    memset(&st, 0, sizeof(st));
    shelf_audio_read_state(&st);
    const char * mode = st.mode[0] ? st.mode : "repeat_all";
    shelf_audio_command("set_mode %s",
                        strcmp(mode, "shuffle") == 0 ? "repeat_all" : "shuffle");
}

static lv_obj_t * home_light_heading(lv_obj_t * parent, int x, int y, const char * text)
{
    lv_obj_t * l = lv_label_create(parent);
    lv_label_set_text(l, text);
    set_font(l, g_font_24 ? g_font_24 : (g_font_18 ? g_font_18 : g_font_14));
    lv_obj_set_style_text_color(l, lv_color_hex(0x000000), 0);
    lv_obj_set_pos(l, x, y);
    return l;
}

static void home_light_build_hero(lv_obj_t * parent)
{
    g_home_hero = ui_obj(parent, 26, 259, HOME_HERO_W, 176);
    lv_obj_add_flag(g_home_hero, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_radius(g_home_hero, 25, 0);
    lv_obj_set_style_clip_corner(g_home_hero, true, 0);
    lv_obj_set_style_bg_color(g_home_hero, lv_color_hex(0x4A7BF7), 0);
    lv_obj_set_style_bg_grad_color(g_home_hero, lv_color_hex(0x0B0D12), 0);
    lv_obj_set_style_bg_grad_dir(g_home_hero, LV_GRAD_DIR_VER, 0);
    lv_obj_set_style_bg_opa(g_home_hero, LV_OPA_COVER, 0);
    lv_obj_add_event_cb(g_home_hero, open_wps_cb, LV_EVENT_SHORT_CLICKED, NULL);

    g_home_hero_img = lv_image_create(g_home_hero);
    lv_obj_clear_flag(g_home_hero_img, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_pos(g_home_hero_img, 0, 0);
    lv_obj_set_size(g_home_hero_img, HOME_HERO_W, 176);
    lv_image_set_inner_align(g_home_hero_img, LV_IMAGE_ALIGN_COVER);
    lv_obj_add_flag(g_home_hero_img, LV_OBJ_FLAG_HIDDEN);

    lv_obj_t * shade = ui_obj(g_home_hero, 0, 0, HOME_HERO_W, 176);
    lv_obj_clear_flag(shade, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_bg_color(shade, lv_color_black(), 0);
    lv_obj_set_style_bg_opa(shade, 126, 0);

    g_home_hero_title = lv_label_create(g_home_hero);
    lv_label_set_text(g_home_hero_title, "暂无播放");
    set_font(g_home_hero_title, g_font_14);
    lv_label_set_long_mode(g_home_hero_title, LV_LABEL_LONG_MODE_DOTS);
    lv_obj_set_style_text_color(g_home_hero_title, lv_color_white(), 0);
    lv_obj_set_pos(g_home_hero_title, 28, 75);
    lv_obj_set_size(g_home_hero_title, 270, 22);

    g_home_hero_artist = lv_label_create(g_home_hero);
    lv_label_set_text(g_home_hero_artist, "从曲库选择音乐");
    set_font(g_home_hero_artist, g_font_12);
    lv_label_set_long_mode(g_home_hero_artist, LV_LABEL_LONG_MODE_DOTS);
    lv_obj_set_style_text_color(g_home_hero_artist, lv_color_white(), 0);
    lv_obj_set_style_text_opa(g_home_hero_artist, 190, 0);
    lv_obj_set_pos(g_home_hero_artist, 28, 96);
    lv_obj_set_size(g_home_hero_artist, 270, 18);

    lv_obj_t * play = ui_obj(g_home_hero, 324, 71, 67, 42);
    lv_obj_add_flag(play, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(play, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_set_style_bg_color(play, lv_color_hex(LIGHT_ROSE), 0);
    lv_obj_set_style_bg_opa(play, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(play, 14, 0);
    lv_obj_set_style_opa(play, 200, LV_STATE_PRESSED);
    lv_obj_add_event_cb(play, home_hero_toggle_cb, LV_EVENT_SHORT_CLICKED, NULL);
    g_home_hero_play_icon = shelf_icon_create(play, "play_arrow_fill", 21, 9, 24);
    lv_obj_set_style_image_recolor(g_home_hero_play_icon, lv_color_hex(0x7A4141), 0);
    lv_obj_set_style_image_recolor_opa(g_home_hero_play_icon, LV_OPA_COVER, 0);

    g_home_shuffle = home_light_icon_button(g_home_hero, 6, 112, "shuffle", home_hero_shuffle_cb);
    g_home_like = home_light_icon_button(g_home_hero, 46, 112, "thumb_up", home_like_cb);
    home_light_icon_button(g_home_hero, 86, 112, "skip_previous_fill", home_hero_prev_cb);
    home_light_icon_button(g_home_hero, 292, 112, "skip_next_fill", home_hero_next_cb);
    home_light_icon_button(g_home_hero, 350, 112, "queue_music", queue_open_cb);

    lv_obj_t * hit = ui_obj(g_home_hero, 127, 112, HOME_HERO_PROGRESS_W, 44);
    lv_obj_add_flag(hit, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(hit, progress_clicked_cb, LV_EVENT_SHORT_CLICKED, NULL);
    lv_obj_t * track = ui_obj(hit, 0, 21, HOME_HERO_PROGRESS_W, 2);
    lv_obj_clear_flag(track, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_bg_color(track, lv_color_white(), 0);
    lv_obj_set_style_bg_opa(track, 76, 0);
    g_home_hero_progress = ui_obj(hit, 0, 16, 0, 12);
    lv_obj_clear_flag(g_home_hero_progress, LV_OBJ_FLAG_CLICKABLE);
    static const lv_point_precise_t wave[] = {
        {0,6}, {12,8}, {24,8}, {42,5}, {57,4}, {72,5}, {88,8},
        {102,8}, {118,5}, {132,4}, {146,5}, {163,8}
    };
    lv_obj_t * line = lv_line_create(g_home_hero_progress);
    lv_line_set_points(line, wave, sizeof(wave) / sizeof(wave[0]));
    lv_obj_set_style_line_color(line, lv_color_hex(LIGHT_ROSE), 0);
    lv_obj_set_style_line_width(line, 2, 0);
    lv_obj_set_style_line_rounded(line, true, 0);
    g_home_thumb = ui_obj(hit, 0, 12, 5, 20);
    lv_obj_clear_flag(g_home_thumb, LV_OBJ_FLAG_CLICKABLE);
    light_surface(g_home_thumb, LIGHT_ROSE, 3);
}

static void home_light_build_appbar(lv_obj_t * parent)
{
    g_home_appbar = ui_obj(parent, 34, -72, 412, 72);
    lv_obj_set_style_bg_color(g_home_appbar, lv_color_hex(LIGHT_SURFACE), 0);
    lv_obj_set_style_bg_opa(g_home_appbar, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(g_home_appbar, 36, 0);

    lv_obj_t * lead = ui_obj(g_home_appbar, 12, 12, 48, 48);
    lv_obj_add_flag(lead, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(lead, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_set_style_bg_color(lead, lv_color_hex(LIGHT_INK), 0);
    lv_obj_set_style_bg_opa(lead, 0, 0);
    lv_obj_set_style_bg_opa(lead, 14, LV_PART_MAIN | LV_STATE_PRESSED);
    lv_obj_set_style_radius(lead, 24, 0);
    lv_obj_add_event_cb(lead, home_nav_home_cb, LV_EVENT_SHORT_CLICKED, NULL);
    lv_obj_t * li = shelf_icon_create(lead, "expand_less", 12, 12, 24);
    lv_obj_set_style_image_recolor(li, lv_color_hex(LIGHT_INK), 0);
    lv_obj_set_style_image_recolor_opa(li, LV_OPA_COVER, 0);

    g_home_bar_title_box = ui_obj(g_home_appbar, 66, 21, 280, 30);
    lv_obj_clear_flag(g_home_bar_title_box, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_clip_corner(g_home_bar_title_box, true, 0);
    lv_obj_clear_flag(g_home_bar_title_box, LV_OBJ_FLAG_OVERFLOW_VISIBLE);
    g_home_bar_title = lv_label_create(g_home_bar_title_box);
    lv_label_set_text(g_home_bar_title, "音乐");
    set_font(g_home_bar_title, g_font_24 ? g_font_24 : g_font_18);
    lv_label_set_long_mode(g_home_bar_title, LV_LABEL_LONG_MODE_SCROLL_CIRCULAR);
    lv_obj_set_style_text_color(g_home_bar_title, lv_color_hex(LIGHT_INK), 0);
    lv_obj_set_style_text_align(g_home_bar_title, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_size(g_home_bar_title, 280, 30);
    g_home_bar_title_next = lv_label_create(g_home_bar_title_box);
    lv_label_set_text(g_home_bar_title_next, "音乐");
    set_font(g_home_bar_title_next, g_font_24 ? g_font_24 : g_font_18);
    lv_label_set_long_mode(g_home_bar_title_next, LV_LABEL_LONG_MODE_SCROLL_CIRCULAR);
    lv_obj_set_style_text_color(g_home_bar_title_next, lv_color_hex(LIGHT_INK), 0);
    lv_obj_set_style_text_align(g_home_bar_title_next, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_size(g_home_bar_title_next, 280, 30);
    lv_obj_add_flag(g_home_bar_title_next, LV_OBJ_FLAG_HIDDEN);
    g_home_bar_drag = ui_obj(g_home_bar_title_box, 0, 0, 280, 30);
    lv_obj_clear_flag(g_home_bar_drag, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_clip_corner(g_home_bar_drag, true, 0);
    lv_obj_clear_flag(g_home_bar_drag, LV_OBJ_FLAG_OVERFLOW_VISIBLE);
    g_home_bar_drag_strip = ui_obj(g_home_bar_drag, -280, 0, 840, 30);
    lv_obj_clear_flag(g_home_bar_drag_strip, LV_OBJ_FLAG_CLICKABLE);
    g_home_bar_drag_prev = lv_label_create(g_home_bar_drag_strip);
    lv_label_set_text(g_home_bar_drag_prev, "");
    lv_label_set_long_mode(g_home_bar_drag_prev, LV_LABEL_LONG_MODE_SCROLL_CIRCULAR);
    set_font(g_home_bar_drag_prev, g_font_24 ? g_font_24 : g_font_18);
    lv_obj_set_style_text_color(g_home_bar_drag_prev, lv_color_hex(LIGHT_INK), 0);
    lv_obj_set_style_text_align(g_home_bar_drag_prev, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_pos(g_home_bar_drag_prev, 0, 0);
    lv_obj_set_size(g_home_bar_drag_prev, 280, 30);
    g_home_bar_drag_cur = lv_label_create(g_home_bar_drag_strip);
    lv_label_set_text(g_home_bar_drag_cur, "音乐");
    lv_label_set_long_mode(g_home_bar_drag_cur, LV_LABEL_LONG_MODE_SCROLL_CIRCULAR);
    set_font(g_home_bar_drag_cur, g_font_24 ? g_font_24 : g_font_18);
    lv_obj_set_style_text_color(g_home_bar_drag_cur, lv_color_hex(LIGHT_INK), 0);
    lv_obj_set_style_text_align(g_home_bar_drag_cur, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_pos(g_home_bar_drag_cur, 280, 0);
    lv_obj_set_size(g_home_bar_drag_cur, 280, 30);
    g_home_bar_drag_next = lv_label_create(g_home_bar_drag_strip);
    lv_label_set_text(g_home_bar_drag_next, "");
    lv_label_set_long_mode(g_home_bar_drag_next, LV_LABEL_LONG_MODE_SCROLL_CIRCULAR);
    set_font(g_home_bar_drag_next, g_font_24 ? g_font_24 : g_font_18);
    lv_obj_set_style_text_color(g_home_bar_drag_next, lv_color_hex(LIGHT_INK), 0);
    lv_obj_set_style_text_align(g_home_bar_drag_next, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_pos(g_home_bar_drag_next, 560, 0);
    lv_obj_set_size(g_home_bar_drag_next, 280, 30);
    lv_obj_add_flag(g_home_bar_drag, LV_OBJ_FLAG_HIDDEN);
    snprintf(g_home_bar_text_cache, sizeof(g_home_bar_text_cache), "音乐");
    g_home_bar_last_track = -1;
    g_home_bar_pending_dir = 0;
    g_home_bar_gesture_used = false;
    g_home_bar_slide_active = false;
    g_home_bar_slide.out = NULL;
    g_home_bar_slide.in = NULL;
    g_home_bar_drag_mode = 0;
    g_home_bar_horizontal = false;
    g_home_bar_vertical = false;
    g_home_bar_drag_target[0] = '\0';
    g_home_bar_drag_target_track = -1;
    g_home_bar_drag_move_dir = 0;
    g_home_bar_drag_commit = false;
    lv_obj_add_flag(g_home_appbar, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_flag(g_home_appbar, LV_OBJ_FLAG_PRESS_LOCK);
    lv_obj_clear_flag(g_home_appbar, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_add_event_cb(g_home_appbar, home_bar_press_cb, LV_EVENT_PRESSED, NULL);
    lv_obj_add_event_cb(g_home_appbar, home_bar_pressing_cb, LV_EVENT_PRESSING, NULL);
    lv_obj_add_event_cb(g_home_appbar, home_bar_released_cb, LV_EVENT_RELEASED, NULL);
    lv_obj_add_event_cb(g_home_appbar, home_bar_lost_cb, LV_EVENT_PRESS_LOST, NULL);
    lv_obj_add_event_cb(g_home_appbar, home_bar_click_cb, LV_EVENT_SHORT_CLICKED, NULL);

    lv_obj_t * trail = ui_obj(g_home_appbar, 352, 12, 48, 48);
    lv_obj_add_flag(trail, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(trail, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_set_style_bg_color(trail, lv_color_hex(LIGHT_INK), 0);
    lv_obj_set_style_bg_opa(trail, 0, 0);
    lv_obj_set_style_bg_opa(trail, 14, LV_PART_MAIN | LV_STATE_PRESSED);
    lv_obj_set_style_radius(trail, 24, 0);
    lv_obj_add_event_cb(trail, home_hero_toggle_cb, LV_EVENT_SHORT_CLICKED, NULL);
    g_home_bar_play = light_icon(trail, "play_arrow", 12, 12, 24);
}

enum { NAV_MUSIC, NAV_ARTISTS, NAV_LIBRARY, NAV_FOLDERS, NAV_COUNT };
#define BROWSE_ROWS 8
#define BROWSE_STEP 62

static struct {
    int tab, folder, count, first;
    int * matches;
    lv_obj_t * page;
    lv_obj_t * title;
    lv_obj_t * search;
    lv_obj_t * menu;
    lv_obj_t * list;
    lv_obj_t * spacer;
    lv_obj_t * empty;
    lv_obj_t * pills[NAV_COUNT];
    row_slot_t rows[BROWSE_ROWS];
} browse;

static const char * const nav_names[] = {"音乐", "艺人", "曲库", "文件夹"};

static size_t folder_len(int id)
{
    const char * path = g_tracks[id].path;
    const char * slash = strrchr(path, '/');
    return slash ? (size_t) (slash - path) : 0;
}

static int folder_cmp(const void * a, const void * b)
{
    int i = *(const int *) a, j = *(const int *) b;
    size_t x = folder_len(i), y = folder_len(j);
    int cmp = memcmp(g_tracks[i].path, g_tracks[j].path, x < y ? x : y);
    return cmp ? cmp : (int) x - (int) y;
}

static void folder_path(int id, char path[SHELF_AUDIO_PATH_LEN])
{
    size_t n = folder_len(id);
    if (!n) { strcpy(path, "/"); return; }
    memcpy(path, g_tracks[id].path, n);
    path[n] = '\0';
}

static bool browse_groups(void)
{
    return (browse.tab == NAV_ARTISTS && !g_drill) ||
           (browse.tab == NAV_FOLDERS && browse.folder < 0);
}

static void browse_render(void)
{
    int first = lv_obj_get_scroll_y(browse.list) / BROWSE_STEP;
    if (first < 0) first = 0;
    if (first == browse.first) return;
    browse.first = first;
    for (int i = 0; i < BROWSE_ROWS; i++) {
        row_slot_t * slot = &browse.rows[i];
        int index = first + i;
        if (index >= browse.count) {
            lv_obj_add_flag(slot->row, LV_OBJ_FLAG_HIDDEN);
            continue;
        }
        int id = browse.matches[index];
        lv_obj_remove_flag(slot->row, LV_OBJ_FLAG_HIDDEN);
        lv_obj_set_y(slot->row, index * BROWSE_STEP);
        const char * title;
        const char * subtitle;
        char info[SHELF_AUDIO_PATH_LEN], duration[24] = "";
        if (browse_groups() && browse.tab == NAV_ARTISTS) {
            title = g_groups[id].name;
            snprintf(info, sizeof(info), "%d 首曲目", g_groups[id].count);
            subtitle = info;
        } else if (browse_groups()) {
            folder_path(id, info);
            const char * slash = strrchr(info, '/');
            title = slash && slash[1] ? slash + 1 : info;
            subtitle = info;
        } else {
            const shelf_audio_track_t * track = &g_tracks[id];
            title = track->title;
            subtitle = track_singer_name(track);
            if (track->duration_ms)
                shelf_audio_format_time(track->duration_ms, duration, sizeof(duration));
        }
        lv_label_set_text(slot->title, title);
        lv_label_set_text(slot->artist, subtitle);
        lv_label_set_text(slot->time, duration);
        lv_obj_set_style_bg_color(slot->row,
            lv_color_hex(!browse_groups() && id == g_highlight ? LIGHT_SELECTED : LIGHT_SURFACE), 0);
    }
}

static void browse_filter(void)
{
    if (browse.tab == NAV_MUSIC) return;
    const char * q = lv_textarea_get_text(browse.search);
    bool artists = browse_groups() && browse.tab == NAV_ARTISTS;
    int n = artists ? g_group_count : g_visible_songs;
    free(browse.matches);
    browse.matches = n ? malloc((size_t) n * sizeof(int)) : NULL;
    browse.count = 0;
    for (int i = 0; browse.matches && i < n; i++) {
        int id = artists ? i : g_visible_map[i];
        if (artists) {
            if (*q && !strcasestr(g_groups[id].name, q)) continue;
        } else if (browse_groups()) {
            char path[SHELF_AUDIO_PATH_LEN];
            folder_path(id, path);
            if (*q && !strcasestr(path, q)) continue;
        } else {
            const shelf_audio_track_t * t = &g_tracks[id];
            if (browse.folder >= 0 && folder_cmp(&id, &browse.folder)) continue;
            if (*q && !strcasestr(t->title, q) && !strcasestr(t->artist, q) &&
                !strcasestr(t->album, q)) continue;
        }
        browse.matches[browse.count++] = id;
    }
    if (browse.tab == NAV_FOLDERS && browse_groups() && browse.count > 0) {
        qsort(browse.matches, browse.count, sizeof(int), folder_cmp);
        int unique = 1;
        for (int i = 1; i < browse.count; i++)
            if (folder_cmp(&browse.matches[i], &browse.matches[unique - 1]))
                browse.matches[unique++] = browse.matches[i];
        browse.count = unique;
    }
    lv_label_set_text(browse.empty, browse.count ? "" :
                      n && !browse.matches ? "内存不足" : *q ? "没有匹配的结果" : "暂无音乐");
    lv_obj_set_height(browse.spacer, browse.count ? browse.count * BROWSE_STEP - 6 : 0);
    browse.first = -1;
    lv_obj_scroll_to_y(browse.list, 0, LV_ANIM_OFF);
    browse_render();
}

static void browse_search_cb(lv_event_t * e)
{
    (void) e;
    browse_filter();
}

static void browse_scroll_cb(lv_event_t * e)
{
    (void) e;
    browse_render();
}

/* ------------------------------------------------ collection pages */
/* Light Artists / Artist-albums / Library pages. They share the A-Z
 * scrubber and a search header that collapses into a pinned search bar. */

#define COL_HEADER_H 252
#define COL_COLLAPSE 133
#define COL_CARD_W 196
#define COL_CARD_H 232
#define COL_CARD_GAP 12
#define COL_CARD_STEP 244
#define COL_CARD_X 22
#define COL_CARD_POOL 12
#define COL_ROW_X 22
#define COL_ROW_W 436
#define COL_ROW_H 92
#define COL_ROW_STEP 100
#define COL_ROW_POOL 8
#define COL_YEAR_LABEL_POOL 8
#define COL_INDEX_X 444
#define COL_INDEX_Y 80
#define COL_INDEX_W 36
#define COL_INDEX_H 604
#define COL_QUALITY_LOSSLESS 1u
#define COL_QUALITY_HIRES 2u

enum {
    COL_MODE_ARTISTS,
    COL_MODE_ALBUMS,
    COL_MODE_LIBRARY,
    COL_MODE_LIB_ALBUMS,
    COL_MODE_LIB_YEARS,
    COL_MODE_COUNT,
};

typedef struct {
    char name[256];
    char sub[256];
    char album[256];
    char initial;
    int count;
    int track;
    int year;
    uint32_t quality;
} col_item_t;

typedef struct {
    bool header;
    int year;
    int a;
    int b;
    int y;
    int h;
} col_year_row_t;

typedef struct {
    lv_obj_t * box;
    lv_obj_t * img;
    lv_obj_t * glyph;
    int track;
    int side;
    int display_side;
    int display_w;
    int display_h;
    uint32_t gen;
    bool need;
} col_art_slot_t;

typedef struct {
    lv_obj_t * box;
    lv_obj_t * title;
    lv_obj_t * sub;
    col_art_slot_t art;
    int bound;
    int slot_row;
} col_card_t;

typedef struct {
    lv_obj_t * box;
    lv_obj_t * title;
    lv_obj_t * artist;
    lv_obj_t * q_lossless;
    lv_obj_t * q_hires;
    col_art_slot_t art;
    int bound;
    int slot_row;
} col_row_t;

static lv_obj_t * g_col_page;
static lv_obj_t * g_col_scroll;
static lv_obj_t * g_col_header_bg;
static lv_obj_t * g_col_title;
static lv_obj_t * g_col_search;
static lv_obj_t * g_col_search_icon;
static lv_obj_t * g_col_menu;
static lv_obj_t * g_col_menu_icon;
static lv_obj_t * g_col_spacer;
static lv_obj_t * g_col_empty;
static lv_obj_t * g_col_index;
static lv_obj_t * g_col_index_letters[27];
static lv_obj_t * g_col_index_bubble;
static lv_obj_t * g_col_index_bubble_lbl;
static col_card_t g_col_cards[COL_CARD_POOL];
static col_row_t g_col_rows[COL_ROW_POOL];
static col_item_t * g_col_items;
static int * g_col_filtered;
static int g_col_count;
static int g_col_filtered_count;
static int g_col_mode = COL_MODE_ARTISTS;
static int g_col_content_top = COL_HEADER_H;
static int g_col_header_collapse = -1;
typedef struct {
    int scroll;
    char query[64];
} col_view_state_t;
static col_view_state_t g_col_view_state[COL_MODE_COUNT];
static int g_browse_scroll;
static int g_lib_view;
static lv_obj_t * g_col_toolbar;
static lv_obj_t * g_col_lib_btns[3];
static lv_obj_t * g_col_lib_icons[3];
static lv_obj_t * g_col_locate;
static lv_obj_t * g_col_locate_icon;
static bool g_col_locate_shown;
static lv_obj_t * g_col_year_labels[COL_YEAR_LABEL_POOL];
static col_year_row_t * g_col_year_rows;
static int g_col_year_row_count;
static int g_col_year_total_h;
static char g_col_artist[192];
static uint32_t g_col_mask;
static int g_col_index_current = -1;
static lv_timer_t * g_col_art_timer;
static uint32_t g_col_scroll_tick;
static bool g_col_search_ignore;
static bool g_col_back_to_home;

static lv_obj_t * g_album_page;
static lv_obj_t * g_album_scroll;
static lv_obj_t * g_album_rows;
static lv_obj_t * g_album_list;
static lv_obj_t * g_album_title_label;
static lv_obj_t * g_album_artist_label;
static lv_obj_t * g_album_count_label;
static lv_obj_t * g_album_play_all;
static lv_obj_t * g_album_back;
static col_art_slot_t g_album_art_slot;
static col_art_slot_t * g_album_row_arts;
static int g_album_row_art_count;
static int * g_album_tracks;
static int g_album_track_count;
static char g_album_name[192];
static char g_album_artist[192];
static int g_album_return = ALBUM_RETURN_HOME;

static bool col_format_lossless(const char * format)
{
    if (!format) return false;
    return !strcasecmp(format, "flac") || !strcasecmp(format, "wav") ||
           !strcasecmp(format, "wave") || !strcasecmp(format, "aiff") ||
           !strcasecmp(format, "aif") || !strcasecmp(format, "alac");
}

static uint32_t col_track_quality(const shelf_audio_track_t * t)
{
    uint32_t q = 0;
    if (!t) return 0;
    if (col_format_lossless(t->format)) {
        q |= COL_QUALITY_LOSSLESS;
        if (t->sample_rate >= 88200) q |= COL_QUALITY_HIRES;
    }
    return q;
}

static int col_item_cmp(const void * a, const void * b)
{
    const col_item_t * x = (const col_item_t *) a;
    const col_item_t * y = (const col_item_t *) b;
    if (shelf_database_pinyin_sort()) {
        int sx = shelf_index_slot_for_char(x->initial);
        int sy = shelf_index_slot_for_char(y->initial);
        if (sx != sy) return sx - sy;
    }
    int c = strcasecmp(x->name, y->name);
    if (c) return c;
    c = strcmp(x->name, y->name);
    if (c) return c;
    c = strcasecmp(x->sub, y->sub);
    if (c) return c;
    return x->track - y->track;
}

static void col_sort_items(void)
{
    if (g_col_items && g_col_count > 1)
        qsort(g_col_items, (size_t) g_col_count, sizeof(g_col_items[0]), col_item_cmp);
}

static void col_clear_items(void)
{
    free(g_col_items);
    g_col_items = NULL;
    g_col_count = 0;
}

static void col_build_artists(void)
{
    col_clear_items();
    if (!g_tracks || g_track_count <= 0) return;
    artist_pair_t * pairs = NULL;
    int pc = 0, cap = 0;
    for (int i = 0; i < g_track_count; i++) {
        char names[SHELF_ARTIST_PARTS_MAX][SHELF_ARTIST_NAME_MAX];
        int n = track_view_names(&g_tracks[i], VIEW_SINGERS, names);
        for (int k = 0; k < n; k++) {
            if (pc == cap) {
                int ncap = cap ? cap * 2 : 64;
                artist_pair_t * grown =
                    (artist_pair_t *) realloc(pairs, (size_t) ncap * sizeof(*grown));
                if (!grown) { free(pairs); return; }
                pairs = grown;
                cap = ncap;
            }
            snprintf(pairs[pc].name, sizeof(pairs[pc].name), "%s", names[k]);
            pairs[pc].track = i;
            pc++;
        }
    }
    if (!pc) { free(pairs); return; }
    qsort(pairs, (size_t) pc, sizeof(pairs[0]), artist_pair_cmp);
    g_col_items = (col_item_t *) calloc((size_t) pc, sizeof(*g_col_items));
    if (!g_col_items) { free(pairs); return; }
    for (int i = 0; i < pc;) {
        int j = i + 1;
        while (j < pc && !strcasecmp(pairs[j].name, pairs[i].name)) j++;
        col_item_t * it = &g_col_items[g_col_count++];
        snprintf(it->name, sizeof(it->name), "%s", pairs[i].name);
        it->count = j - i;
        it->track = pairs[i].track;
        it->initial = shelf_pinyin_initial(it->name);
        i = j;
    }
    free(pairs);
    col_sort_items();
}

static void col_build_albums(void)
{
    col_clear_items();
    if (!g_tracks || g_track_count <= 0 || !g_col_artist[0]) return;
    g_col_items = (col_item_t *) calloc((size_t) g_track_count, sizeof(*g_col_items));
    if (!g_col_items) return;
    for (int i = 0; i < g_track_count; i++) {
        const shelf_audio_track_t * t = &g_tracks[i];
        if (!track_matches_artist(t, VIEW_SINGERS, g_col_artist)) continue;
        const char * album = track_album_name(t);
        const char * artist = track_album_artist(t);
        if (!album || !album[0]) album = "未知专辑";
        if (!artist || !artist[0]) artist = g_col_artist;
        int found = -1;
        for (int k = 0; k < g_col_count; k++) {
            if (!strcasecmp(g_col_items[k].name, album) &&
                !strcasecmp(g_col_items[k].sub, artist)) {
                found = k;
                break;
            }
        }
        if (found < 0) {
            col_item_t * it = &g_col_items[g_col_count++];
            snprintf(it->name, sizeof(it->name), "%s", album);
            snprintf(it->sub, sizeof(it->sub), "%s", artist);
            it->count = 1;
            it->track = i;
            it->initial = shelf_pinyin_initial(it->name);
        } else {
            g_col_items[found].count++;
        }
    }
    col_sort_items();
}

static void col_build_library(void)
{
    col_clear_items();
    if (!g_tracks || g_track_count <= 0) return;
    g_col_items = (col_item_t *) calloc((size_t) g_track_count, sizeof(*g_col_items));
    if (!g_col_items) return;
    for (int i = 0; i < g_track_count; i++) {
        const shelf_audio_track_t * t = &g_tracks[i];
        col_item_t * it = &g_col_items[g_col_count++];
        const char * title = t->title;
        if (!title || !title[0]) {
            const char * slash = strrchr(t->path, '/');
            title = slash && slash[1] ? slash + 1 : t->path;
        }
        snprintf(it->name, sizeof(it->name), "%s", title ? title : "未知曲目");
        snprintf(it->sub, sizeof(it->sub), "%s",
                 t->artist[0] ? t->artist : "未知艺术家");
        snprintf(it->album, sizeof(it->album), "%s",
                 t->album[0] ? t->album : "未知专辑");
        it->track = i;
        it->quality = col_track_quality(t);
        it->initial = shelf_pinyin_initial(it->name);
    }
    col_sort_items();
}

static int col_year_item_cmp(const void * a, const void * b)
{
    const col_item_t * x = (const col_item_t *) a;
    const col_item_t * y = (const col_item_t *) b;
    int xyear = x->year > 0 ? x->year : -1;
    int yyear = y->year > 0 ? y->year : -1;
    if (xyear != yyear) return xyear < yyear ? 1 : -1;
    return col_item_cmp(a, b);
}

static void col_build_library_albums_common(bool by_year)
{
    col_clear_items();
    if (!g_tracks || g_track_count <= 0) return;
    g_col_items = (col_item_t *) calloc((size_t) g_track_count, sizeof(*g_col_items));
    if (!g_col_items) return;
    for (int i = 0; i < g_track_count; i++) {
        const shelf_audio_track_t * t = &g_tracks[i];
        const char * album = track_album_name(t);
        const char * artist = track_album_artist(t);
        if (!album || !album[0]) album = "未知专辑";
        if (!artist || !artist[0]) artist = "未知艺术家";
        int found = -1;
        for (int k = 0; k < g_col_count; k++) {
            if (!strcasecmp(g_col_items[k].name, album) &&
                !strcasecmp(g_col_items[k].sub, artist)) {
                found = k;
                break;
            }
        }
        if (found < 0) {
            col_item_t * it = &g_col_items[g_col_count++];
            snprintf(it->name, sizeof(it->name), "%s", album);
            snprintf(it->sub, sizeof(it->sub), "%s", artist);
            snprintf(it->album, sizeof(it->album), "%s", album);
            it->count = 1;
            it->track = i;
            it->year = t->year;
            it->initial = shelf_pinyin_initial(it->name);
        } else {
            g_col_items[found].count++;
            if (g_col_items[found].year <= 0 && t->year > 0)
                g_col_items[found].year = t->year;
        }
    }
    if (g_col_count > 1) {
        if (by_year)
            qsort(g_col_items, (size_t) g_col_count, sizeof(g_col_items[0]),
                  col_year_item_cmp);
        else
            col_sort_items();
    }
}

static void col_build_library_albums(void)
{
    col_build_library_albums_common(false);
}

static void col_build_library_years(void)
{
    col_build_library_albums_common(true);
}

static lv_image_dsc_t * col_cover_dsc(int track, int side)
{
    if (!g_tracks || track < 0 || track >= g_track_count || side <= 0) return NULL;
    const char * path = g_tracks[track].path;
    char file[820];
    int w = side, h = side;
    uint16_t * pixels = NULL;
    bool ok = find_disk_cover(path, file, sizeof(file)) &&
              shelf_image_decode_fit(file, side, side, &pixels, &w, &h);
    if (!ok) {
        shelf_embedded_t emb;
        if (!shelf_embedded_read(path, SHELF_EMBED_COVER, &emb)) return NULL;
        w = h = side;
        if (emb.cover) pixels = (uint16_t *) malloc((size_t) side * (size_t) side * 2);
        ok = pixels && shelf_cover_decode_jpeg_mem(emb.cover, emb.cover_size, side, pixels);
        shelf_embedded_free(&emb);
        if (!ok) {
            free(pixels);
            return NULL;
        }
    }
    lv_image_dsc_t * dsc = (lv_image_dsc_t *) malloc(sizeof(*dsc));
    if (!dsc) {
        free(pixels);
        return NULL;
    }
    memset(dsc, 0, sizeof(*dsc));
    describe_pixels(dsc, pixels, w, h);
    return dsc;
}

/* Small LRU of decoded covers, like the one GabagoolOS uses for its album
 * grid. Decoding is still done on the UI thread, but only on a miss. */
#define COL_COVER_CACHE_SLOTS 24
typedef struct {
    int track;
    int side;
    lv_image_dsc_t * dsc;
    int refs;
    uint32_t last_used;
    bool valid;
    bool missing;
    bool purge;
} col_cover_cache_t;

static col_cover_cache_t g_col_cover_cache[COL_COVER_CACHE_SLOTS];
static uint32_t g_col_cover_clock;

static void col_cover_cache_free_entry(col_cover_cache_t * e)
{
    if (!e) return;
    if (e->dsc) {
        lv_image_cache_drop(e->dsc);
        free((void *) e->dsc->data);
        free(e->dsc);
    }
    memset(e, 0, sizeof(*e));
}

static col_cover_cache_t * col_cover_cache_find(int track, int side)
{
    for (int i = 0; i < COL_COVER_CACHE_SLOTS; i++) {
        col_cover_cache_t * e = &g_col_cover_cache[i];
        if (!e->valid || e->purge || e->track != track || e->side != side) continue;
        e->last_used = ++g_col_cover_clock;
        return e;
    }
    return NULL;
}

static col_cover_cache_t * col_cover_cache_get(int track, int side)
{
    if (track < 0 || side <= 0) return NULL;
    col_cover_cache_t * found = col_cover_cache_find(track, side);
    if (found) return found;
    col_cover_cache_t * victim = NULL;
    for (int i = 0; i < COL_COVER_CACHE_SLOTS; i++) {
        col_cover_cache_t * e = &g_col_cover_cache[i];
        if (!e->valid) {
            victim = e;
            break;
        }
        if (e->refs > 0 || e->purge) continue;
        if (!victim || e->last_used < victim->last_used) victim = e;
    }
    if (!victim) return NULL;
    col_cover_cache_free_entry(victim);
    victim->valid = true;
    victim->track = track;
    victim->side = side;
    victim->last_used = ++g_col_cover_clock;
    victim->dsc = col_cover_dsc(track, side);
    victim->missing = victim->dsc == NULL;
    return victim;
}

static void col_cover_cache_reset(void)
{
    for (int i = 0; i < COL_COVER_CACHE_SLOTS; i++) {
        col_cover_cache_t * e = &g_col_cover_cache[i];
        if (!e->valid) continue;
        if (e->refs <= 0) col_cover_cache_free_entry(e);
        else e->purge = true;
    }
}

static void col_art_img_free_cb(lv_event_t * e)
{
    col_cover_cache_t * ce = (col_cover_cache_t *) lv_event_get_user_data(e);
    if (!ce) return;
    if (ce->refs > 0) ce->refs--;
    if (ce->refs == 0 && ce->purge) col_cover_cache_free_entry(ce);
}

static bool col_art_attach_entry(col_art_slot_t * s, col_cover_cache_t * ce)
{
    if (!s || !s->box || !ce || !ce->dsc) return false;
    if (s->img) {
        lv_obj_delete(s->img);
        s->img = NULL;
    }
    lv_obj_t * img = lv_image_create(s->box);
    lv_obj_clear_flag(img, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_pos(img, 0, 0);
    lv_obj_set_size(img,
                    s->display_w > 0 ? s->display_w : s->display_side,
                    s->display_h > 0 ? s->display_h : s->display_side);
    lv_image_set_src(img, ce->dsc);
    lv_image_set_inner_align(img, LV_IMAGE_ALIGN_COVER);
    lv_obj_add_event_cb(img, col_art_img_free_cb, LV_EVENT_DELETE, ce);
    ce->refs++;
    s->img = img;
    s->need = false;
    if (s->glyph) lv_obj_add_flag(s->glyph, LV_OBJ_FLAG_HIDDEN);
    return true;
}

static bool col_art_tick_slot(col_art_slot_t * s)
{
    if (!s || !s->need) return false;
    uint32_t gen = s->gen;
    int track = s->track, side = s->side;
    s->need = false;
    col_cover_cache_t * ce = col_cover_cache_get(track, side);
    if (ce && ce->dsc && s->gen == gen) col_art_attach_entry(s, ce);
    return true;
}

static void col_art_kick(void);

static void col_art_tick(lv_timer_t * timer)
{
    if (lv_tick_get() - g_col_scroll_tick < 100) return;
    if (g_album_page && !lv_obj_has_flag(g_album_page, LV_OBJ_FLAG_HIDDEN)) {
        if (col_art_tick_slot(&g_album_art_slot)) return;
        for (int i = 0; i < g_album_row_art_count; i++) {
            if (col_art_tick_slot(&g_album_row_arts[i])) return;
        }
    }
    for (int i = 0; i < COL_CARD_POOL; i++) {
        if (!g_col_cards[i].box ||
            lv_obj_has_flag(g_col_cards[i].box, LV_OBJ_FLAG_HIDDEN))
            continue;
        if (col_art_tick_slot(&g_col_cards[i].art)) return;
    }
    for (int i = 0; i < COL_ROW_POOL; i++) {
        if (!g_col_rows[i].box ||
            lv_obj_has_flag(g_col_rows[i].box, LV_OBJ_FLAG_HIDDEN))
            continue;
        if (col_art_tick_slot(&g_col_rows[i].art)) return;
    }
    lv_timer_delete(timer);
    g_col_art_timer = NULL;
}

static void col_art_kick(void)
{
    if (!g_col_art_timer)
        g_col_art_timer = lv_timer_create(col_art_tick, 45, NULL);
}

static void col_art_bind_sizes(col_art_slot_t * s, int track,
                               int display_w, int display_h,
                               int decode_side, const char * name)
{
    if (!s || !s->box) return;
    if (s->glyph) {
        char glyph[8];
        first_glyph(name, glyph);
        lv_label_set_text(s->glyph, glyph);
        lv_obj_remove_flag(s->glyph, LV_OBJ_FLAG_HIDDEN);
    }
    uint32_t c1 = name_color(name, 5);
    uint32_t c2 = mix_color(c1, 0x0E1016, 55);
    lv_obj_set_style_bg_color(s->box, lv_color_hex(c1), 0);
    lv_obj_set_style_bg_grad_color(s->box, lv_color_hex(c2), 0);
    lv_obj_set_style_bg_grad_dir(s->box, LV_GRAD_DIR_VER, 0);
    if (s->track == track && s->side == decode_side &&
        s->display_side == display_w && s->display_w == display_w &&
        s->display_h == display_h) {
        if (!s->img && !s->need) s->need = true;
    } else {
        s->gen++;
        if (s->img) { lv_obj_delete(s->img); s->img = NULL; }
        s->track = track;
        s->side = decode_side;
        s->display_side = display_w;
        s->display_w = display_w;
        s->display_h = display_h;
        s->need = track >= 0;
    }
    if (s->need) {
        col_cover_cache_t * ce = col_cover_cache_find(track, decode_side);
        if (ce && ce->dsc) col_art_attach_entry(s, ce);
    }
    if (s->need) col_art_kick();
}

static void col_art_bind(col_art_slot_t * s, int track, int side, const char * name)
{
    int decode_side = side >= 160 ? 128 : side;
    col_art_bind_sizes(s, track, side, side, decode_side, name);
}

static void col_art_bind_rect(col_art_slot_t * s, int track,
                              int display_w, int display_h, int decode_side,
                              const char * name)
{
    col_art_bind_sizes(s, track, display_w, display_h, decode_side, name);
}

static void col_open_artists(void);
static void col_open_library(void);
static void col_open_albums(const char * artist);
static void col_album_back(void);
static void col_filter(void);

static bool col_index_visible(void)
{
    if (g_col_mode == COL_MODE_LIB_YEARS) return false;
    return g_col_mask != 0 && g_col_filtered_count > 0;
}

static void col_index_refresh(void)
{
    for (int i = 0; i < 27; i++) {
        lv_obj_t * l = g_col_index_letters[i];
        if (!l) continue;
        bool active = (g_col_mask & (1u << i)) != 0;
        bool current = i == g_col_index_current;
        uint32_t color = current ? LIGHT_PRIMARY : LIGHT_MUTED;
        lv_obj_set_style_text_color(l, lv_color_hex(color), 0);
        lv_obj_set_style_text_opa(l, current ? LV_OPA_COVER :
                                      (active ? 210 : 90), 0);
    }
    bool show = col_index_visible();
    if (g_col_index) {
        if (show) lv_obj_remove_flag(g_col_index, LV_OBJ_FLAG_HIDDEN);
        else lv_obj_add_flag(g_col_index, LV_OBJ_FLAG_HIDDEN);
    }
    if (!show && g_col_index_bubble)
        lv_obj_add_flag(g_col_index_bubble, LV_OBJ_FLAG_HIDDEN);
}

static int col_item_y(int display_index)
{
    if (g_col_mode == COL_MODE_LIBRARY)
        return g_col_content_top + display_index * COL_ROW_STEP;
    return g_col_content_top + (display_index / 2) * COL_CARD_STEP;
}

static int col_nearest_slot(int want)
{
    if (want < 0) want = 0;
    if (want > 26) want = 26;
    if (g_col_mask & (1u << want)) return want;
    for (int d = 1; d < 27; d++) {
        if (want + d < 27 && (g_col_mask & (1u << (want + d)))) return want + d;
        if (want - d >= 0 && (g_col_mask & (1u << (want - d)))) return want - d;
    }
    return -1;
}

static void col_jump_slot(int slot)
{
    if (slot < 0 || slot > 26 || !g_col_filtered_count) return;
    int target = col_nearest_slot(slot);
    if (target < 0) return;
    char letter = target < 26 ? (char) ('A' + target) : '#';
    int display = -1;
    for (int i = 0; i < g_col_filtered_count; i++) {
        int idx = g_col_filtered[i];
        if (g_col_items[idx].initial == letter) {
            display = i;
            break;
        }
    }
    if (display < 0) return;
    g_col_index_current = target;
    col_index_refresh();
    int y = col_item_y(display) - 119;
    if (y < 0) y = 0;
    lv_obj_scroll_to_y(g_col_scroll, y, LV_ANIM_OFF);
    if (g_col_page) {
        lv_obj_send_event(g_col_scroll, LV_EVENT_SCROLL, NULL);
    }
}

static void col_index_event_cb(lv_event_t * e)
{
    lv_event_code_t code = lv_event_get_code(e);
    if (code == LV_EVENT_RELEASED || code == LV_EVENT_PRESS_LOST) {
        if (g_col_index_bubble) lv_obj_add_flag(g_col_index_bubble, LV_OBJ_FLAG_HIDDEN);
        return;
    }
    if (code != LV_EVENT_PRESSED && code != LV_EVENT_PRESSING) return;
    lv_indev_t * indev = lv_indev_active();
    if (!indev) return;
    lv_point_t pt;
    lv_indev_get_point(indev, &pt);
    lv_area_t coords;
    lv_obj_get_coords(g_col_index, &coords);
    int sh = (int) lv_area_get_height(&coords);
    if (sh <= 0) return;
    int rel = (int) pt.y - (int) coords.y1;
    if (rel < 0) rel = 0;
    if (rel >= sh) rel = sh - 1;
    int slot = (rel * 27) / sh;
    if (slot < 0) slot = 0;
    if (slot > 26) slot = 26;
    if (g_col_index_bubble && g_col_index_bubble_lbl) {
        char buf[2] = { slot < 26 ? (char) ('A' + slot) : '#', '\0' };
        lv_label_set_text(g_col_index_bubble_lbl, buf);
        int by = (int) coords.y1 + rel - 32;
        if (by < (int) coords.y1) by = (int) coords.y1;
        if (by > (int) coords.y1 + sh - 64) by = (int) coords.y1 + sh - 64;
        lv_obj_set_pos(g_col_index_bubble, COL_INDEX_X - 76, by);
        lv_obj_remove_flag(g_col_index_bubble, LV_OBJ_FLAG_HIDDEN);
        lv_obj_move_foreground(g_col_index_bubble);
    }
    if (slot != g_col_index_current || code == LV_EVENT_PRESSED)
        col_jump_slot(slot);
}

static void col_header_update(void)
{
    if (!g_col_scroll) return;
    int sy = (int) lv_obj_get_scroll_y(g_col_scroll);
    if (sy < 0) sy = 0;
    int collapse = sy;
    if (collapse > COL_COLLAPSE) collapse = COL_COLLAPSE;
    if (collapse == g_col_header_collapse) return;
    g_col_header_collapse = collapse;
    int title_y = 77 - collapse;
    int search_y = 166 - collapse;
    if (g_col_title) {
        lv_obj_set_y(g_col_title, title_y);
        if (collapse >= 120) lv_obj_add_flag(g_col_title, LV_OBJ_FLAG_HIDDEN);
        else lv_obj_remove_flag(g_col_title, LV_OBJ_FLAG_HIDDEN);
    }
    if (g_col_search) lv_obj_set_y(g_col_search, search_y);
    if (g_col_search_icon) lv_obj_set_y(g_col_search_icon, search_y + 21);
    if (g_col_menu) {
        int menu_y = g_col_mode == COL_MODE_ALBUMS ? 83 - collapse : search_y + 9;
        if (g_col_mode == COL_MODE_ALBUMS && menu_y < 18) menu_y = 18;
        lv_obj_set_y(g_col_menu, menu_y);
    }
    if (g_col_toolbar) {
        lv_obj_set_y(g_col_toolbar, 80 - collapse);
        bool lib = g_col_mode == COL_MODE_LIBRARY ||
                   g_col_mode == COL_MODE_LIB_ALBUMS ||
                   g_col_mode == COL_MODE_LIB_YEARS;
        if (collapse >= 120) lv_obj_add_flag(g_col_toolbar, LV_OBJ_FLAG_HIDDEN);
        else if (lib) lv_obj_remove_flag(g_col_toolbar, LV_OBJ_FLAG_HIDDEN);
    }
}

static void col_bind_card(col_card_t * card, int display_index)
{
    if (!card || !card->box) return;
    if (display_index < 0 || display_index >= g_col_filtered_count) {
        if (!lv_obj_has_flag(card->box, LV_OBJ_FLAG_HIDDEN))
            lv_obj_add_flag(card->box, LV_OBJ_FLAG_HIDDEN);
        card->bound = -1;
        return;
    }
    int idx = g_col_filtered[display_index];
    col_item_t * it = &g_col_items[idx];
    if (lv_obj_has_flag(card->box, LV_OBJ_FLAG_HIDDEN))
        lv_obj_remove_flag(card->box, LV_OBJ_FLAG_HIDDEN);
    if (card->bound != display_index) {
        card->bound = display_index;
        lv_label_set_text(card->title, it->name);
        char sub[32];
        snprintf(sub, sizeof(sub), "%d 首", it->count);
        lv_label_set_text(card->sub, sub);
        col_art_bind(&card->art, it->track, 164, it->name);
    }
}

static void col_bind_row(col_row_t * row, int display_index)
{
    if (!row || !row->box) return;
    if (display_index < 0 || display_index >= g_col_filtered_count) {
        if (!lv_obj_has_flag(row->box, LV_OBJ_FLAG_HIDDEN))
            lv_obj_add_flag(row->box, LV_OBJ_FLAG_HIDDEN);
        row->bound = -1;
        return;
    }
    int idx = g_col_filtered[display_index];
    col_item_t * it = &g_col_items[idx];
    if (lv_obj_has_flag(row->box, LV_OBJ_FLAG_HIDDEN))
        lv_obj_remove_flag(row->box, LV_OBJ_FLAG_HIDDEN);
    if (row->bound != display_index) {
        row->bound = display_index;
        lv_label_set_text(row->title, it->name);
        lv_label_set_text(row->artist, it->sub);
        bool lossless = (it->quality & COL_QUALITY_LOSSLESS) != 0;
        bool hires = (it->quality & COL_QUALITY_HIRES) != 0;
        int meta_x = 96;
        if (row->q_lossless) lv_obj_add_flag(row->q_lossless, LV_OBJ_FLAG_HIDDEN);
        if (row->q_hires) lv_obj_add_flag(row->q_hires, LV_OBJ_FLAG_HIDDEN);
        if (hires && row->q_hires) {
            lv_obj_remove_flag(row->q_hires, LV_OBJ_FLAG_HIDDEN);
            lv_obj_set_x(row->q_hires, meta_x);
            meta_x += 62;
        } else if (lossless && row->q_lossless) {
            lv_obj_remove_flag(row->q_lossless, LV_OBJ_FLAG_HIDDEN);
            lv_obj_set_x(row->q_lossless, meta_x);
            meta_x += 72;
        }
        if (row->artist) {
            lv_obj_set_x(row->artist, meta_x);
            lv_obj_set_size(row->artist, COL_ROW_W - meta_x - 16, 24);
        }
        col_art_bind(&row->art, it->track, 64, it->name);
    }
}

static void col_year_rows_reset(void)
{
    free(g_col_year_rows);
    g_col_year_rows = NULL;
    g_col_year_row_count = 0;
    g_col_year_total_h = 0;
}

static bool col_year_rows_push(bool header, int year, int a, int b)
{
    col_year_row_t * grown = (col_year_row_t *) realloc(
        g_col_year_rows, (size_t) (g_col_year_row_count + 1) * sizeof(*grown));
    if (!grown) return false;
    g_col_year_rows = grown;
    col_year_row_t * r = &g_col_year_rows[g_col_year_row_count++];
    memset(r, 0, sizeof(*r));
    r->header = header;
    r->year = year;
    r->a = a;
    r->b = b;
    r->h = header ? 44 : 244;
    r->y = g_col_year_total_h;
    g_col_year_total_h += r->h;
    return true;
}

static void col_build_year_rows(void)
{
    col_year_rows_reset();
    if (!g_col_filtered || g_col_filtered_count <= 0) return;
    int i = 0;
    while (i < g_col_filtered_count) {
        int year = g_col_items[g_col_filtered[i]].year;
        int j = i + 1;
        while (j < g_col_filtered_count &&
               g_col_items[g_col_filtered[j]].year == year)
            j++;
        if (!col_year_rows_push(true, year, -1, -1)) break;
        for (int k = i; k < j; k += 2) {
            int b = k + 1 < j ? k + 1 : -1;
            if (!col_year_rows_push(false, year, k, b)) break;
        }
        i = j;
    }
}

static int col_year_first_visible(int content_y)
{
    for (int i = 0; i < g_col_year_row_count; i++) {
        const col_year_row_t * r = &g_col_year_rows[i];
        if (r->y + r->h > content_y) return i;
    }
    return g_col_year_row_count;
}

static void col_render_year_rows(int sy, int header_bottom)
{
    for (int i = 0; i < COL_CARD_POOL; i++)
        if (g_col_cards[i].box) lv_obj_add_flag(g_col_cards[i].box, LV_OBJ_FLAG_HIDDEN);
    for (int i = 0; i < COL_ROW_POOL; i++)
        if (g_col_rows[i].box) lv_obj_add_flag(g_col_rows[i].box, LV_OBJ_FLAG_HIDDEN);
    for (int i = 0; i < COL_YEAR_LABEL_POOL; i++)
        if (g_col_year_labels[i]) lv_obj_add_flag(g_col_year_labels[i], LV_OBJ_FLAG_HIDDEN);
    if (g_col_year_row_count <= 0) return;
    int top = sy + header_bottom - COL_HEADER_H;
    if (top < 0) top = 0;
    int view_end = top + SHELF_H;
    int label_at = 0;
    int card_row = 0;
    int first = col_year_first_visible(top);
    for (int i = first; i < g_col_year_row_count; i++) {
        col_year_row_t * r = &g_col_year_rows[i];
        if (r->y >= view_end) break;
        if (r->header) {
            if (label_at < COL_YEAR_LABEL_POOL) {
                lv_obj_t * l = g_col_year_labels[label_at++];
                char text[24];
                if (r->year > 0) snprintf(text, sizeof(text), "%d", r->year);
                else snprintf(text, sizeof(text), "未知年份");
                lv_label_set_text(l, text);
                lv_obj_set_pos(l, 24, g_col_content_top + r->y);
                lv_obj_remove_flag(l, LV_OBJ_FLAG_HIDDEN);
            }
        } else if (card_row < COL_CARD_POOL / 2) {
            int slot0 = card_row * 2;
            int slot1 = slot0 + 1;
            lv_obj_t * c0 = g_col_cards[slot0].box;
            lv_obj_t * c1 = g_col_cards[slot1].box;
            if (c0) {
                lv_obj_remove_flag(c0, LV_OBJ_FLAG_HIDDEN);
                lv_obj_set_pos(c0, COL_CARD_X, g_col_content_top + r->y);
                g_col_cards[slot0].slot_row = i;
                col_bind_card(&g_col_cards[slot0], r->a);
            }
            if (c1) {
                if (r->b >= 0) {
                    lv_obj_remove_flag(c1, LV_OBJ_FLAG_HIDDEN);
                    lv_obj_set_pos(c1, COL_CARD_X + COL_CARD_W + COL_CARD_GAP,
                                   g_col_content_top + r->y);
                    g_col_cards[slot1].slot_row = i;
                    col_bind_card(&g_col_cards[slot1], r->b);
                } else {
                    lv_obj_add_flag(c1, LV_OBJ_FLAG_HIDDEN);
                    g_col_cards[slot1].bound = -1;
                }
            }
            card_row++;
        }
    }
}

static void col_render(void)
{
    if (!g_col_scroll) return;
    int count = g_col_filtered_count;
    int sy = (int) lv_obj_get_scroll_y(g_col_scroll);
    if (sy < 0) sy = 0;
    int search_y = g_col_search ? (int) lv_obj_get_y(g_col_search) : 99;
    int header_bottom = search_y + 66;

    if (g_col_mode != COL_MODE_LIB_YEARS) {
        for (int i = 0; i < COL_YEAR_LABEL_POOL; i++)
            if (g_col_year_labels[i]) lv_obj_add_flag(g_col_year_labels[i], LV_OBJ_FLAG_HIDDEN);
    }

    if (g_col_empty) {
        if (count > 0) lv_obj_add_flag(g_col_empty, LV_OBJ_FLAG_HIDDEN);
        else {
            const char * text = g_col_mode == COL_MODE_ARTISTS ? "暂无艺人" :
                                (g_col_mode == COL_MODE_ALBUMS ||
                                 g_col_mode == COL_MODE_LIB_ALBUMS) ? "暂无专辑" :
                                g_col_mode == COL_MODE_LIB_YEARS ? "暂无专辑" : "暂无歌曲";
            lv_label_set_text(g_col_empty, text);
            lv_obj_remove_flag(g_col_empty, LV_OBJ_FLAG_HIDDEN);
        }
    }

    int top = 0;
    if (g_col_mode == COL_MODE_LIB_YEARS) {
        col_render_year_rows(sy, header_bottom);
        if (g_col_index_current != -1) {
            g_col_index_current = -1;
            col_index_refresh();
        }
        return;
    }
    if (g_col_mode == COL_MODE_LIBRARY) {
        for (int i = 0; i < COL_CARD_POOL; i++)
            if (g_col_cards[i].box) lv_obj_add_flag(g_col_cards[i].box, LV_OBJ_FLAG_HIDDEN);
        int diff = sy + header_bottom - COL_HEADER_H;
        int first = diff > 0 ? diff / COL_ROW_STEP : 0;
        for (int i = 0; i < COL_ROW_POOL; i++) {
            int row = first + ((i - first) % COL_ROW_POOL + COL_ROW_POOL) % COL_ROW_POOL;
            col_bind_row(&g_col_rows[i], row < count ? row : -1);
            if (row < count && g_col_rows[i].slot_row != row) {
                lv_obj_set_pos(g_col_rows[i].box, COL_ROW_X,
                               g_col_content_top + row * COL_ROW_STEP);
                g_col_rows[i].slot_row = row;
            }
        }
        if (count > 0 && first < count) top = first;
    } else {
        for (int i = 0; i < COL_ROW_POOL; i++)
            if (g_col_rows[i].box) lv_obj_add_flag(g_col_rows[i].box, LV_OBJ_FLAG_HIDDEN);
        int diff = sy + header_bottom - COL_HEADER_H;
        int first_row = diff > 0 ? diff / COL_CARD_STEP : 0;
        const int card_rows = COL_CARD_POOL / 2;
        for (int i = 0; i < COL_CARD_POOL; i++) {
            int slot_row = i / 2;
            int row = first_row + ((slot_row - first_row) % card_rows + card_rows) % card_rows;
            int col = i % 2;
            int idx = row * 2 + col;
            col_bind_card(&g_col_cards[i], idx < count ? idx : -1);
            if (idx < count && g_col_cards[i].slot_row != row) {
                lv_obj_set_pos(g_col_cards[i].box,
                               COL_CARD_X + col * (COL_CARD_W + COL_CARD_GAP),
                               g_col_content_top + row * COL_CARD_STEP);
                g_col_cards[i].slot_row = row;
            }
        }
        if (count > 0 && first_row * 2 < count) top = first_row * 2;
    }
    if (count > 0 && top < count) {
        int slot = shelf_index_slot_for_char(g_col_items[g_col_filtered[top]].initial);
        if (slot != g_col_index_current) {
            g_col_index_current = slot;
            col_index_refresh();
        }
    } else if (g_col_index_current != -1) {
        g_col_index_current = -1;
        col_index_refresh();
    }
}

static void col_filter(void)
{
    if (!g_col_search) return;
    const char * q = lv_textarea_get_text(g_col_search);
    if (!q) q = "";
    free(g_col_filtered);
    g_col_filtered = g_col_count ? (int *) malloc((size_t) g_col_count * sizeof(int)) : NULL;
    g_col_filtered_count = 0;
    if (g_col_filtered && g_col_items) {
        bool songs = g_col_mode == COL_MODE_LIBRARY;
        for (int i = 0; i < g_col_count; i++) {
            col_item_t * it = &g_col_items[i];
            bool match = search_field_match(it->name, q, songs) ||
                         search_field_match(it->sub, q, false) ||
                         search_field_match(it->album, q, false);
            if (!match && *q && g_col_mode == COL_MODE_LIB_YEARS && it->year > 0) {
                char year_text[16];
                snprintf(year_text, sizeof(year_text), "%d", it->year);
                match = strcasestr(year_text, q) != NULL;
            }
            if (!match) continue;
            g_col_filtered[g_col_filtered_count++] = i;
        }
    }
    g_col_mask = 0;
    for (int i = 0; i < g_col_filtered_count; i++)
        g_col_mask |= 1u << shelf_index_slot_for_char(
            g_col_items[g_col_filtered[i]].initial);
    if (g_col_mode == COL_MODE_LIB_YEARS) col_build_year_rows();
    else col_year_rows_reset();
    if (g_col_spacer) {
        int h = COL_HEADER_H;
        if (g_col_mode == COL_MODE_LIBRARY)
            h += g_col_filtered_count * COL_ROW_STEP;
        else if (g_col_mode == COL_MODE_LIB_YEARS)
            h += g_col_year_total_h;
        else
            h += ((g_col_filtered_count + 1) / 2) * COL_CARD_STEP;
        lv_obj_set_height(g_col_spacer, h);
    }
    g_col_index_current = -1;
    g_col_header_collapse = -1;
    lv_obj_scroll_to_y(g_col_scroll, 0, LV_ANIM_OFF);
    col_header_update();
    col_render();
    col_index_refresh();
}

static void col_save_state(void)
{
    if (!g_col_page || lv_obj_has_flag(g_col_page, LV_OBJ_FLAG_HIDDEN) ||
        !g_col_scroll || !g_col_search)
        return;
    if (g_col_mode < COL_MODE_ARTISTS || g_col_mode >= COL_MODE_COUNT) return;
    col_view_state_t * s = &g_col_view_state[g_col_mode];
    s->scroll = (int) lv_obj_get_scroll_y(g_col_scroll);
    snprintf(s->query, sizeof(s->query), "%s", lv_textarea_get_text(g_col_search));
}

static void col_restore_state(int mode)
{
    if (mode < COL_MODE_ARTISTS || mode >= COL_MODE_COUNT || !g_col_scroll) return;
    col_view_state_t * s = &g_col_view_state[mode];
    const char * cur = g_col_search ? lv_textarea_get_text(g_col_search) : "";
    if (strcmp(cur, s->query) != 0) {
        g_col_search_ignore = true;
        lv_textarea_set_text(g_col_search, s->query);
        g_col_search_ignore = false;
        col_filter();
    }
    g_col_header_collapse = -1;
    lv_obj_scroll_to_y(g_col_scroll, s->scroll, LV_ANIM_OFF);
    col_header_update();
    col_render();
}

static void col_search_cb(lv_event_t * e)
{
    (void) e;
    if (g_col_search_ignore) return;
    col_filter();
}

static void col_index_build(lv_obj_t * parent)
{
    g_col_index = ui_obj(parent, COL_INDEX_X, COL_INDEX_Y, COL_INDEX_W, COL_INDEX_H);
    lv_obj_add_flag(g_col_index, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(g_col_index, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_add_event_cb(g_col_index, col_index_event_cb, LV_EVENT_PRESSED, NULL);
    lv_obj_add_event_cb(g_col_index, col_index_event_cb, LV_EVENT_PRESSING, NULL);
    lv_obj_add_event_cb(g_col_index, col_index_event_cb, LV_EVENT_RELEASED, NULL);
    lv_obj_add_event_cb(g_col_index, col_index_event_cb, LV_EVENT_PRESS_LOST, NULL);
    for (int i = 0; i < 27; i++) {
        char buf[2] = { i < 26 ? (char) ('A' + i) : '#', '\0' };
        lv_obj_t * l = lv_label_create(g_col_index);
        lv_label_set_text(l, buf);
        set_font(l, g_font_12);
        lv_obj_set_style_text_color(l, lv_color_hex(LIGHT_MUTED), 0);
        lv_obj_set_style_text_align(l, LV_TEXT_ALIGN_CENTER, 0);
        int ly = (i * COL_INDEX_H) / 27;
        lv_obj_set_pos(l, 10, ly);
        lv_obj_set_size(l, 16, 16);
        g_col_index_letters[i] = l;
    }
    g_col_index_bubble = ui_obj(parent, COL_INDEX_X - 76, COL_INDEX_Y, 64, 64);
    lv_obj_clear_flag(g_col_index_bubble, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_bg_color(g_col_index_bubble, lv_color_hex(LIGHT_PRIMARY), 0);
    lv_obj_set_style_bg_opa(g_col_index_bubble, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(g_col_index_bubble, 32, 0);
    lv_obj_add_flag(g_col_index_bubble, LV_OBJ_FLAG_HIDDEN);
    g_col_index_bubble_lbl = lv_label_create(g_col_index_bubble);
    lv_label_set_text(g_col_index_bubble_lbl, "A");
    set_font(g_col_index_bubble_lbl, g_font_30 ? g_font_30 : g_font_24);
    lv_obj_set_style_text_color(g_col_index_bubble_lbl, lv_color_white(), 0);
    lv_obj_center(g_col_index_bubble_lbl);
    col_index_refresh();
}

/* The top-level pages and the artist drilldown slide as a unit.  The old page
 * is captured once so the same-page Artist <-> Library and artist -> albums
 * transitions can still show both pages while they move. */
#define HOME_TRANS_MAX 3
typedef struct {
    lv_obj_t * img;
    lv_draw_buf_t * buf;
    lv_image_dsc_t * dsc;
    int base_x;
} home_trans_snap_t;

static home_trans_snap_t g_home_snaps[HOME_TRANS_MAX];
static int g_home_snap_count;
static lv_obj_t * g_home_new_objs[HOME_TRANS_MAX];
static int g_home_new_base_x[HOME_TRANS_MAX];
static int g_home_new_count;
static int g_home_trans_dir;
static int g_home_trans_nav_from, g_home_trans_nav_to;
static bool g_home_transitioning;
static bool g_home_suppress_transition;

static void home_transition_exec(void * var, int32_t v);

static bool home_page_is_top(void)
{
    if (!g_home_page || lv_obj_has_flag(g_home_page, LV_OBJ_FLAG_HIDDEN))
        return false;
    if (g_list_page && !lv_obj_has_flag(g_list_page, LV_OBJ_FLAG_HIDDEN))
        return false;
    return true;
}

static void home_transition_clear(void)
{
    for (int i = 0; i < g_home_snap_count; i++) {
        home_trans_snap_t * s = &g_home_snaps[i];
        if (s->img && lv_obj_is_valid(s->img)) lv_obj_delete(s->img);
        if (s->dsc) {
            lv_image_cache_drop(s->dsc);
            free(s->dsc);
        }
        if (s->buf) lv_draw_buf_destroy(s->buf);
        memset(s, 0, sizeof(*s));
    }
    g_home_snap_count = 0;
    g_home_new_count = 0;
    g_home_transitioning = false;
}

static void home_transition_cancel(void)
{
    if (g_home_transitioning && g_home_page && lv_obj_is_valid(g_home_page))
        lv_anim_delete(g_home_page, home_transition_exec);
    home_transition_clear();
}

static bool home_snapshot_add(lv_obj_t * obj)
{
    if (!obj || g_home_snap_count >= HOME_TRANS_MAX) return false;
    if (lv_obj_has_flag(obj, LV_OBJ_FLAG_HIDDEN)) return false;
    lv_draw_buf_t * buf = lv_snapshot_take(obj, LV_COLOR_FORMAT_RGB565);
    if (!buf) return false;
    lv_image_dsc_t * dsc = (lv_image_dsc_t *) calloc(1, sizeof(*dsc));
    if (!dsc) {
        lv_draw_buf_destroy(buf);
        return false;
    }
    dsc->header = buf->header;
    dsc->header.flags = 0;
    dsc->data_size = buf->data_size;
    dsc->data = buf->data;
    lv_obj_t * img = lv_image_create(g_home_page);
    lv_obj_clear_flag(img, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_pos(img, lv_obj_get_x(obj), lv_obj_get_y(obj));
    lv_obj_set_size(img, buf->header.w, buf->header.h);
    lv_image_set_src(img, dsc);
    home_trans_snap_t * s = &g_home_snaps[g_home_snap_count++];
    s->img = img;
    s->buf = buf;
    s->dsc = dsc;
    s->base_x = lv_obj_get_x(obj);
    return true;
}

static bool home_begin_tab_transition(int old_tab)
{
    if (g_home_transitioning || g_home_suppress_transition || !home_page_is_top())
        return false;
    home_transition_clear();
    if (old_tab == NAV_MUSIC) {
        if (g_home_scroll && !lv_obj_has_flag(g_home_scroll, LV_OBJ_FLAG_HIDDEN)) {
            lv_obj_set_style_bg_color(g_home_scroll, lv_color_white(), 0);
            lv_obj_set_style_bg_opa(g_home_scroll, LV_OPA_COVER, 0);
            home_snapshot_add(g_home_scroll);
            lv_obj_set_style_bg_opa(g_home_scroll, LV_OPA_TRANSP, 0);
        }
    } else if (old_tab == NAV_ARTISTS || old_tab == NAV_LIBRARY) {
        home_snapshot_add(g_col_page);
    } else if (old_tab == NAV_FOLDERS) {
        home_snapshot_add(browse.page);
    }
    return g_home_snap_count > 0;
}

static bool home_begin_single_transition(lv_obj_t * old_page)
{
    if (g_home_transitioning || g_home_suppress_transition || !home_page_is_top())
        return false;
    home_transition_clear();
    return home_snapshot_add(old_page);
}

static void home_add_new_obj(lv_obj_t * obj)
{
    if (!obj || g_home_new_count >= HOME_TRANS_MAX) return;
    g_home_new_objs[g_home_new_count] = obj;
    g_home_new_base_x[g_home_new_count] = lv_obj_get_x(obj);
    g_home_new_count++;
}

static void home_add_new_for_tab(int tab)
{
    if (tab == NAV_MUSIC) {
        home_add_new_obj(g_home_scroll);
        home_add_new_obj(g_home_appbar);
    } else if (tab == NAV_ARTISTS || tab == NAV_LIBRARY) {
        home_add_new_obj(g_col_page);
    } else if (tab == NAV_FOLDERS) {
        home_add_new_obj(browse.page);
    }
}

static void home_transition_exec(void * var, int32_t v)
{
    (void) var;
    for (int i = 0; i < g_home_snap_count; i++) {
        home_trans_snap_t * s = &g_home_snaps[i];
        if (s->img)
            lv_obj_set_x(s->img, s->base_x - g_home_trans_dir * SHELF_W * v / 1000);
    }
    for (int i = 0; i < g_home_new_count; i++) {
        lv_obj_set_x(g_home_new_objs[i],
                     g_home_new_base_x[i] +
                     g_home_trans_dir * SHELF_W * (1000 - v) / 1000);
    }
    if (g_home_nav_bar) {
        lv_obj_set_y(g_home_nav_bar,
                     g_home_trans_nav_from +
                     (g_home_trans_nav_to - g_home_trans_nav_from) * v / 1000);
    }
}

static void home_transition_done(lv_anim_t * a)
{
    (void) a;
    for (int i = 0; i < g_home_new_count; i++)
        lv_obj_set_x(g_home_new_objs[i], g_home_new_base_x[i]);
    if (g_home_nav_bar) lv_obj_set_y(g_home_nav_bar, g_home_trans_nav_to);
    home_transition_clear();
}

static void home_transition_start(int dir, int nav_to, int duration)
{
    if (!g_home_snap_count || !g_home_new_count ||
        !g_home_page || !home_page_is_top()) {
        home_transition_clear();
        return;
    }
    g_home_trans_dir = dir;
    for (int i = 0; i < g_home_new_count; i++)
        lv_obj_set_x(g_home_new_objs[i],
                     g_home_new_base_x[i] + dir * SHELF_W);
    for (int i = 0; i < g_home_snap_count; i++)
        if (g_home_snaps[i].img)
            lv_obj_set_x(g_home_snaps[i].img, g_home_snaps[i].base_x);
    g_home_trans_nav_from = g_home_nav_bar ?
                            (int) lv_obj_get_y(g_home_nav_bar) : nav_to;
    g_home_trans_nav_to = nav_to;
    g_home_transitioning = true;
    if (g_home_nav_bar) lv_obj_move_foreground(g_home_nav_bar);
    lv_anim_t a;
    lv_anim_init(&a);
    lv_anim_set_var(&a, g_home_page);
    lv_anim_set_values(&a, 0, 1000);
    lv_anim_set_time(&a, (uint32_t) duration);
    lv_anim_set_path_cb(&a, lv_anim_path_ease_out);
    lv_anim_set_exec_cb(&a, home_transition_exec);
    lv_anim_set_completed_cb(&a, home_transition_done);
    lv_anim_start(&a);
}

static void home_finish_tab_transition(int old_tab, int new_tab, bool started)
{
    if (!started) return;
    if (g_home_nav_bar) lv_obj_set_y(g_home_nav_bar, HOME_NAV_Y);
    home_add_new_for_tab(new_tab);
    home_transition_start(new_tab > old_tab ? 1 : -1, HOME_NAV_Y, 300);
}

static void home_finish_single_transition(lv_obj_t * new_page, int dir,
                                          int nav_to, int duration)
{
    home_add_new_obj(new_page);
    home_transition_start(dir, nav_to, duration);
}

static void col_clear_pools(void)
{
    if (g_col_art_timer) {
        lv_timer_delete(g_col_art_timer);
        g_col_art_timer = NULL;
    }
    for (int i = 0; i < COL_CARD_POOL; i++) {
        col_card_t * c = &g_col_cards[i];
        if (c->box) lv_obj_add_flag(c->box, LV_OBJ_FLAG_HIDDEN);
        c->bound = -1;
        c->slot_row = -1;
        c->art.gen++;
        c->art.need = false;
        if (c->art.img) {
            lv_obj_delete(c->art.img);
            c->art.img = NULL;
        }
        c->art.track = -1;
        if (c->art.glyph) lv_obj_remove_flag(c->art.glyph, LV_OBJ_FLAG_HIDDEN);
    }
    for (int i = 0; i < COL_ROW_POOL; i++) {
        col_row_t * r = &g_col_rows[i];
        if (r->box) lv_obj_add_flag(r->box, LV_OBJ_FLAG_HIDDEN);
        r->bound = -1;
        r->slot_row = -1;
        r->art.gen++;
        r->art.need = false;
        if (r->art.img) {
            lv_obj_delete(r->art.img);
            r->art.img = NULL;
        }
        r->art.track = -1;
        if (r->art.glyph) lv_obj_remove_flag(r->art.glyph, LV_OBJ_FLAG_HIDDEN);
    }
}

static bool col_is_library_mode(int mode)
{
    return mode == COL_MODE_LIBRARY || mode == COL_MODE_LIB_ALBUMS ||
           mode == COL_MODE_LIB_YEARS;
}

static int col_mode_for_lib_view(int view)
{
    if (view == 1) return COL_MODE_LIB_ALBUMS;
    if (view == 2) return COL_MODE_LIB_YEARS;
    return COL_MODE_LIBRARY;
}

static void col_toolbar_refresh(void)
{
    if (!g_col_toolbar) return;
    if (col_is_library_mode(g_col_mode))
        lv_obj_remove_flag(g_col_toolbar, LV_OBJ_FLAG_HIDDEN);
    else
        lv_obj_add_flag(g_col_toolbar, LV_OBJ_FLAG_HIDDEN);
    int selected = g_lib_view;
    for (int i = 0; i < 3; i++) {
        if (g_col_lib_btns[i]) {
            lv_obj_set_style_bg_opa(g_col_lib_btns[i],
                                    i == selected ? LV_OPA_COVER : LV_OPA_TRANSP, 0);
        }
        if (g_col_lib_icons[i]) {
            lv_obj_set_style_image_recolor(g_col_lib_icons[i],
                lv_color_hex(i == selected ? LIGHT_PRIMARY : LIGHT_MUTED), 0);
        }
    }
}

static void col_lib_toolbar_cb(lv_event_t * e)
{
    int view = (int) (intptr_t) lv_event_get_user_data(e);
    col_lib_switch(view);
}

static void col_locate_anim_exec(void * var, int32_t value)
{
    lv_obj_set_x((lv_obj_t *) var, value);
}

static void col_locate_hide_done(lv_anim_t * a)
{
    (void) a;
    if (g_col_locate) lv_obj_add_flag(g_col_locate, LV_OBJ_FLAG_HIDDEN);
}

static bool col_locate_wanted(const shelf_audio_state_t * st)
{
    if (!st || !g_col_page || lv_obj_has_flag(g_col_page, LV_OBJ_FLAG_HIDDEN))
        return false;
    if (!col_is_library_mode(g_col_mode)) return false;
    return st->played && st->state != SHELF_AUDIO_STOPPED &&
           st->track >= 0 && st->track < g_track_count;
}

static void col_locate_update(const shelf_audio_state_t * st)
{
    if (!g_col_locate) return;
    bool want = col_locate_wanted(st);
    if (want == g_col_locate_shown) return;
    lv_anim_delete(g_col_locate, col_locate_anim_exec);
    if (want) {
        lv_obj_remove_flag(g_col_locate, LV_OBJ_FLAG_HIDDEN);
        lv_obj_set_x(g_col_locate, SHELF_W);
        lv_anim_t a;
        lv_anim_init(&a);
        lv_anim_set_var(&a, g_col_locate);
        lv_anim_set_values(&a, SHELF_W, SHELF_W - 116);
        lv_anim_set_time(&a, 220);
        lv_anim_set_path_cb(&a, lv_anim_path_ease_out);
        lv_anim_set_exec_cb(&a, col_locate_anim_exec);
        lv_anim_start(&a);
        g_col_locate_shown = true;
    } else {
        lv_obj_t * obj = g_col_locate;
        lv_anim_t a;
        lv_anim_init(&a);
        lv_anim_set_var(&a, obj);
        lv_anim_set_values(&a, (int32_t) lv_obj_get_x(obj), SHELF_W);
        lv_anim_set_time(&a, 180);
        lv_anim_set_path_cb(&a, lv_anim_path_ease_in);
        lv_anim_set_exec_cb(&a, col_locate_anim_exec);
        lv_anim_set_completed_cb(&a, col_locate_hide_done);
        lv_anim_start(&a);
        g_col_locate_shown = false;
    }
}

static void col_scroll_anim_exec(void * var, int32_t value)
{
    lv_obj_scroll_to_y((lv_obj_t *) var, value, LV_ANIM_OFF);
}

static void col_scroll_ease_to(int target)
{
    if (!g_col_scroll) return;
    if (target < 0) target = 0;
    lv_anim_delete(g_col_scroll, col_scroll_anim_exec);
    int current = (int) lv_obj_get_scroll_y(g_col_scroll);
    if (current < 0) current = 0;
    if (current == target) return;
    lv_anim_t a;
    lv_anim_init(&a);
    lv_anim_set_var(&a, g_col_scroll);
    lv_anim_set_values(&a, current, target);
    lv_anim_set_time(&a, 360);
    lv_anim_set_path_cb(&a, lv_anim_path_ease_in_out);
    lv_anim_set_exec_cb(&a, col_scroll_anim_exec);
    lv_anim_start(&a);
}

static void col_locate_clear_search(void)
{
    if (!g_col_search) return;
    const char * text = lv_textarea_get_text(g_col_search);
    if (!text || !text[0]) return;
    g_col_search_ignore = true;
    lv_textarea_set_text(g_col_search, "");
    g_col_search_ignore = false;
    col_filter();
}

static int col_locate_album_display(void)
{
    shelf_audio_state_t st;
    if (!shelf_audio_read_state(&st) || st.track < 0 ||
        st.track >= g_track_count)
        return -1;
    const char * album = track_album_name(&g_tracks[st.track]);
    const char * artist = track_album_artist(&g_tracks[st.track]);
    for (int i = 0; i < g_col_filtered_count; i++) {
        const col_item_t * it = &g_col_items[g_col_filtered[i]];
        if (strcasecmp(it->name, album) == 0 &&
            strcasecmp(it->sub, artist) == 0)
            return i;
    }
    return -1;
}

static int col_locate_year_target(int display_index)
{
    if (!g_col_year_rows || display_index < 0) return -1;
    for (int i = 0; i < g_col_year_row_count; i++) {
        const col_year_row_t * r = &g_col_year_rows[i];
        if (r->header) continue;
        if (r->a != display_index && r->b != display_index) continue;
        int year = r->year;
        for (int j = i; j >= 0; j--) {
            if (g_col_year_rows[j].header && g_col_year_rows[j].year == year)
                return g_col_content_top + g_col_year_rows[j].y - 100;
        }
    }
    return -1;
}

static void col_locate_button_cb(lv_event_t * e)
{
    (void) e;
    shelf_audio_state_t st;
    if (!shelf_audio_read_state(&st) || st.track < 0 ||
        st.track >= g_track_count)
        return;
    shelf_ime_hide();
    if (g_col_mode == COL_MODE_LIBRARY) {
        int row = -1;
        for (int i = 0; i < g_col_filtered_count; i++) {
            if (g_col_items[g_col_filtered[i]].track == st.track) {
                row = i;
                break;
            }
        }
        if (row < 0) {
            col_locate_clear_search();
            for (int i = 0; i < g_col_filtered_count; i++) {
                if (g_col_items[g_col_filtered[i]].track == st.track) {
                    row = i;
                    break;
                }
            }
        }
        if (row < 0) return;
        col_scroll_ease_to(g_col_content_top + row * COL_ROW_STEP - 100);
    } else if (g_col_mode == COL_MODE_LIB_ALBUMS ||
               g_col_mode == COL_MODE_LIB_YEARS) {
        int display = col_locate_album_display();
        if (display < 0) {
            col_locate_clear_search();
            display = col_locate_album_display();
        }
        if (display < 0) return;
        if (g_col_mode == COL_MODE_LIB_ALBUMS) {
            int row = display / 2;
            col_scroll_ease_to(g_col_content_top + row * COL_CARD_STEP - 100);
        } else {
            int y = col_locate_year_target(display);
            if (y >= 0) col_scroll_ease_to(y);
        }
    }
}

static void col_toolbar_build(void)
{
    if (!g_col_page) return;
    g_col_toolbar = ui_obj(g_col_page, 300, 80, 136, 48);
    light_surface(g_col_toolbar, LIGHT_SURFACE, 24);
    lv_obj_add_flag(g_col_toolbar, LV_OBJ_FLAG_HIDDEN);
    static const char * const icons[3] = {"queue_music", "album", "calendar_month"};
    for (int i = 0; i < 3; i++) {
        lv_obj_t * b = ui_obj(g_col_toolbar, 4 + i * 43, 4, 40, 40);
        lv_obj_add_flag(b, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_clear_flag(b, LV_OBJ_FLAG_GESTURE_BUBBLE);
        lv_obj_set_style_bg_color(b, lv_color_hex(LIGHT_SELECTED), 0);
        lv_obj_set_style_bg_opa(b, LV_OPA_TRANSP, 0);
        lv_obj_set_style_radius(b, 20, 0);
        lv_obj_add_event_cb(b, col_lib_toolbar_cb, LV_EVENT_SHORT_CLICKED,
                            (void *) (intptr_t) i);
        g_col_lib_btns[i] = b;
        g_col_lib_icons[i] = light_icon(b, icons[i], 8, 8, 24);
    }
}

static void col_locate_build(void)
{
    if (!g_col_page) return;
    g_col_locate = ui_obj(g_col_page, SHELF_W, 570, 64, 64);
    light_surface(g_col_locate, LIGHT_SURFACE, 32);
    lv_obj_set_style_shadow_width(g_col_locate, 18, 0);
    lv_obj_set_style_shadow_color(g_col_locate, lv_color_hex(LIGHT_INK), 0);
    lv_obj_set_style_shadow_opa(g_col_locate, 28, 0);
    lv_obj_set_style_shadow_ofs_y(g_col_locate, 4, 0);
    lv_obj_add_flag(g_col_locate, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_HIDDEN);
    lv_obj_clear_flag(g_col_locate, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_add_event_cb(g_col_locate, col_locate_button_cb, LV_EVENT_SHORT_CLICKED, NULL);
    g_col_locate_icon = light_icon(g_col_locate, "my_location", 20, 20, 24);
    (void) g_col_locate_icon;
}

static void col_card_cb(lv_event_t * e)
{
    if (g_home_transitioning) return;
    int ci = (int) (intptr_t) lv_event_get_user_data(e);
    if (ci < 0 || ci >= COL_CARD_POOL) return;
    col_card_t * card = &g_col_cards[ci];
    if (card->bound < 0 || card->bound >= g_col_filtered_count) return;
    int idx = g_col_filtered[card->bound];
    if (idx < 0 || idx >= g_col_count) return;
    col_item_t * it = &g_col_items[idx];
    shelf_ime_hide();
    if (g_col_mode == COL_MODE_ARTISTS) {
        col_open_albums(it->name);
    } else if (g_col_mode == COL_MODE_ALBUMS) {
        album_detail_open(it->name, it->sub[0] ? it->sub : g_col_artist,
                          ALBUM_RETURN_ARTIST);
    } else if (g_col_mode == COL_MODE_LIB_ALBUMS ||
               g_col_mode == COL_MODE_LIB_YEARS) {
        album_detail_open(it->name, it->sub, ALBUM_RETURN_LIBRARY);
    }
}

static void col_row_cb(lv_event_t * e)
{
    int ri = (int) (intptr_t) lv_event_get_user_data(e);
    if (ri < 0 || ri >= COL_ROW_POOL) return;
    col_row_t * row = &g_col_rows[ri];
    if (row->bound < 0 || row->bound >= g_col_filtered_count) return;
    int idx = g_col_filtered[row->bound];
    if (idx < 0 || idx >= g_col_count) return;
    shelf_ime_hide();
    int n = g_col_filtered_count;
    int * ids = n > 0 ? (int *) malloc((size_t) n * sizeof(int)) : NULL;
    if (ids) {
        for (int i = 0; i < n; i++)
            ids[i] = g_col_items[g_col_filtered[i]].track;
        if (shelf_audio_write_queue(ids, n) == 0)
            shelf_audio_command("queue_load");
        free(ids);
    }
    shelf_audio_command("play %d", g_col_items[idx].track);
}

static void col_menu_cb(lv_event_t * e)
{
    (void) e;
    if (g_col_mode == COL_MODE_ALBUMS) col_album_back();
}

static void col_scroll_cb(lv_event_t * e)
{
    if (lv_event_get_code(e) != LV_EVENT_SCROLL) return;
    g_col_scroll_tick = lv_tick_get();
    col_header_update();
    col_render();
}

static void col_badge_style(lv_obj_t * l, uint32_t bg, uint32_t fg)
{
    lv_obj_set_style_bg_color(l, lv_color_hex(bg), 0);
    lv_obj_set_style_bg_opa(l, LV_OPA_COVER, 0);
    lv_obj_set_style_text_color(l, lv_color_hex(fg), 0);
    lv_obj_set_style_radius(l, 10, 0);
    lv_obj_set_style_pad_all(l, 0, 0);
    lv_obj_set_style_text_align(l, LV_TEXT_ALIGN_CENTER, 0);
    set_font(l, g_font_12);
}

static void col_init_glyph(col_art_slot_t * art, lv_obj_t * box, lv_font_t * font)
{
    art->box = ui_obj(box, 0, 0, 1, 1);
    lv_obj_clear_flag(art->box, LV_OBJ_FLAG_CLICKABLE);
    art->track = -1;
    art->side = 0;
    art->display_side = 0;
    art->display_w = 0;
    art->display_h = 0;
    art->gen = 0;
    art->need = false;
    art->img = NULL;
    art->glyph = lv_label_create(art->box);
    lv_label_set_text(art->glyph, "");
    set_font(art->glyph, font);
    lv_obj_set_style_text_color(art->glyph, lv_color_white(), 0);
    lv_obj_set_style_text_align(art->glyph, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_center(art->glyph);
}

static void col_build(lv_obj_t * parent)
{
    g_col_page = ui_obj(parent, 0, 0, SHELF_W, SHELF_H);
    light_page(g_col_page);
    lv_obj_add_flag(g_col_page, LV_OBJ_FLAG_HIDDEN);

    g_col_scroll = ui_obj(g_col_page, 0, 0, SHELF_W, SHELF_H);
    lv_obj_add_flag(g_col_scroll, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_clear_flag(g_col_scroll, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_set_scroll_dir(g_col_scroll, LV_DIR_VER);
    lv_obj_set_scrollbar_mode(g_col_scroll, LV_SCROLLBAR_MODE_OFF);
    lv_obj_add_event_cb(g_col_scroll, col_scroll_cb, LV_EVENT_SCROLL, NULL);
    g_col_spacer = ui_obj(g_col_scroll, 0, 0, 1, 0);

    for (int i = 0; i < COL_CARD_POOL; i++) {
        col_card_t * c = &g_col_cards[i];
        c->box = ui_obj(g_col_scroll, 0, 0, COL_CARD_W, COL_CARD_H);
        light_surface(c->box, LIGHT_SURFACE, 24);
        lv_obj_set_style_bg_color(c->box, lv_color_hex(LIGHT_SELECTED), LV_STATE_PRESSED);
        lv_obj_add_flag(c->box, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_HIDDEN);
        lv_obj_add_event_cb(c->box, col_card_cb, LV_EVENT_SHORT_CLICKED,
                            (void *) (intptr_t) i);
        col_init_glyph(&c->art, c->box, g_font_40 ? g_font_40 : g_font_30);
        c->art.box = lv_obj_get_child(c->box, 0);
        lv_obj_set_pos(c->art.box, 16, 14);
        lv_obj_set_size(c->art.box, 164, 164);
        lv_obj_set_style_radius(c->art.box, 16, 0);
        lv_obj_set_style_clip_corner(c->art.box, true, 0);
        lv_obj_set_style_bg_opa(c->art.box, LV_OPA_COVER, 0);
        c->title = lv_label_create(c->box);
        lv_label_set_text(c->title, "");
        lv_label_set_long_mode(c->title, LV_LABEL_LONG_MODE_DOTS);
        lv_obj_set_style_text_color(c->title, lv_color_hex(LIGHT_INK), 0);
        set_font(c->title, g_font_18 ? g_font_18 : g_font_14);
        lv_obj_set_pos(c->title, 16, 180);
        lv_obj_set_size(c->title, 164, 24);
        c->sub = lv_label_create(c->box);
        lv_label_set_text(c->sub, "");
        lv_obj_set_style_text_color(c->sub, lv_color_hex(LIGHT_MUTED), 0);
        set_font(c->sub, g_font_12);
        lv_obj_set_pos(c->sub, 16, 206);
        lv_obj_set_size(c->sub, 164, 18);
        c->bound = -1;
        c->slot_row = -1;
    }

    for (int i = 0; i < COL_ROW_POOL; i++) {
        col_row_t * r = &g_col_rows[i];
        r->box = ui_obj(g_col_scroll, 0, 0, COL_ROW_W, COL_ROW_H);
        light_surface(r->box, 0xF8F4FF, 24);
        lv_obj_set_style_bg_color(r->box, lv_color_hex(LIGHT_SELECTED), LV_STATE_PRESSED);
        lv_obj_add_flag(r->box, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_HIDDEN);
        lv_obj_add_event_cb(r->box, col_row_cb, LV_EVENT_SHORT_CLICKED,
                            (void *) (intptr_t) i);
        col_init_glyph(&r->art, r->box, g_font_30 ? g_font_30 : g_font_24);
        r->art.box = lv_obj_get_child(r->box, 0);
        lv_obj_set_pos(r->art.box, 16, 14);
        lv_obj_set_size(r->art.box, 64, 64);
        lv_obj_set_style_radius(r->art.box, 17, 0);
        lv_obj_set_style_clip_corner(r->art.box, true, 0);
        lv_obj_set_style_bg_opa(r->art.box, LV_OPA_COVER, 0);
        r->title = lv_label_create(r->box);
        lv_label_set_text(r->title, "");
        lv_label_set_long_mode(r->title, LV_LABEL_LONG_MODE_DOTS);
        lv_obj_set_style_text_color(r->title, lv_color_hex(LIGHT_INK), 0);
        set_font(r->title, g_font_24 ? g_font_24 : g_font_18);
        lv_obj_set_pos(r->title, 96, 8);
        lv_obj_set_size(r->title, 310, 30);
        r->artist = lv_label_create(r->box);
        lv_label_set_text(r->artist, "");
        lv_label_set_long_mode(r->artist, LV_LABEL_LONG_MODE_DOTS);
        lv_obj_set_style_text_color(r->artist, lv_color_hex(LIGHT_INK), 0);
        set_font(r->artist, g_font_18 ? g_font_18 : g_font_14);
        lv_obj_set_pos(r->artist, 96, 54);
        lv_obj_set_size(r->artist, 240, 24);
        r->q_lossless = lv_label_create(r->box);
        lv_label_set_text(r->q_lossless, "Lossless");
        col_badge_style(r->q_lossless, LIGHT_SELECTED, LIGHT_PRIMARY);
        lv_obj_set_style_bg_opa(r->q_lossless, LV_OPA_TRANSP, 0);
        set_font(r->q_lossless, g_font_14);
        lv_obj_set_pos(r->q_lossless, 96, 54);
        lv_obj_set_size(r->q_lossless, 66, 24);
        lv_obj_add_flag(r->q_lossless, LV_OBJ_FLAG_HIDDEN);
        r->q_hires = lv_label_create(r->box);
        lv_label_set_text(r->q_hires, "Hi-Res");
        col_badge_style(r->q_hires, LIGHT_ROSE, 0xD4AF37);
        lv_obj_set_style_bg_opa(r->q_hires, LV_OPA_TRANSP, 0);
        set_font(r->q_hires, g_font_14);
        lv_obj_set_pos(r->q_hires, 96, 54);
        lv_obj_set_size(r->q_hires, 56, 24);
        lv_obj_add_flag(r->q_hires, LV_OBJ_FLAG_HIDDEN);
        r->bound = -1;
        r->slot_row = -1;
    }

    for (int i = 0; i < COL_YEAR_LABEL_POOL; i++) {
        lv_obj_t * l = lv_label_create(g_col_scroll);
        lv_label_set_text(l, "");
        set_font(l, g_font_24 ? g_font_24 : g_font_18);
        lv_obj_set_style_text_color(l, lv_color_hex(LIGHT_INK), 0);
        lv_obj_set_pos(l, 24, 0);
        lv_obj_set_size(l, COL_ROW_W, 40);
        lv_obj_add_flag(l, LV_OBJ_FLAG_HIDDEN);
        g_col_year_labels[i] = l;
    }

    g_col_header_bg = ui_obj(g_col_page, 0, 0, SHELF_W, 232);
    lv_obj_clear_flag(g_col_header_bg, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_bg_opa(g_col_header_bg, LV_OPA_TRANSP, 0);
    g_col_title = light_title(g_col_page, "", 77);
    lv_obj_set_size(g_col_title, 424, 64);
    lv_label_set_long_mode(g_col_title, LV_LABEL_LONG_MODE_DOTS);
    g_col_search = light_search(g_col_page, 166, "", 64, col_search_cb);
    lv_obj_set_width(g_col_search, 420);
    lv_obj_set_style_pad_left(g_col_search, 24, 0);
    lv_obj_set_style_shadow_width(g_col_search, 14, 0);
    lv_obj_set_style_shadow_color(g_col_search, lv_color_hex(LIGHT_INK), 0);
    lv_obj_set_style_shadow_opa(g_col_search, 26, 0);
    lv_obj_set_style_shadow_ofs_y(g_col_search, 4, 0);
    g_col_search_icon = lv_obj_get_child(g_col_page, -1);
    g_col_menu = ui_obj(g_col_page, 26, 175, 48, 48);
    lv_obj_add_flag(g_col_menu, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(g_col_menu, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_add_event_cb(g_col_menu, col_menu_cb, LV_EVENT_SHORT_CLICKED, NULL);
    g_col_menu_icon = light_icon(g_col_menu, "menu", 12, 12, 24);
    g_col_empty = lv_label_create(g_col_page);
    lv_label_set_text(g_col_empty, "");
    set_font(g_col_empty, g_font_18 ? g_font_18 : g_font_14);
    lv_obj_set_style_text_color(g_col_empty, lv_color_hex(LIGHT_MUTED), 0);
    lv_obj_set_style_text_align(g_col_empty, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_pos(g_col_empty, 0, 360);
    lv_obj_set_size(g_col_empty, SHELF_W, 32);
    lv_obj_add_flag(g_col_empty, LV_OBJ_FLAG_HIDDEN);
    col_index_build(g_col_page);
    col_toolbar_build();
    col_locate_build();
    g_col_search_ignore = false;
}

static void col_open_mode(int mode)
{
    shelf_ime_hide();
    g_col_mode = mode;
    g_col_content_top = mode == COL_MODE_ALBUMS ? 150 : COL_HEADER_H;
    const char * title = "艺人";
    const char * hint = "搜索艺人";
    const char * icon = "menu";
    if (mode == COL_MODE_LIBRARY || mode == COL_MODE_LIB_ALBUMS ||
        mode == COL_MODE_LIB_YEARS) {
        title = "曲库";
        hint = mode == COL_MODE_LIB_ALBUMS ? "搜索专辑或艺人" :
               mode == COL_MODE_LIB_YEARS ? "搜索专辑、艺人或年份" :
               "搜索歌曲、艺人或专辑";
    } else if (mode == COL_MODE_ALBUMS) {
        title = g_col_artist;
        hint = "搜索专辑";
        icon = "arrow_back";
    }
    if (mode == COL_MODE_LIB_ALBUMS) g_lib_view = 1;
    else if (mode == COL_MODE_LIB_YEARS) g_lib_view = 2;
    else if (mode == COL_MODE_LIBRARY) g_lib_view = 0;
    if (g_col_title) {
        lv_label_set_text(g_col_title, title);
        lv_obj_set_x(g_col_title, mode == COL_MODE_ALBUMS ? 80 : 28);
        lv_obj_set_width(g_col_title,
                         mode == COL_MODE_ALBUMS ? 360 :
                         col_is_library_mode(mode) ? 252 : 412);
    }
    if (g_col_menu) {
        lv_obj_set_x(g_col_menu, mode == COL_MODE_ALBUMS ? 16 : 26);
        if (mode == COL_MODE_ALBUMS) lv_obj_remove_flag(g_col_menu, LV_OBJ_FLAG_HIDDEN);
        else lv_obj_add_flag(g_col_menu, LV_OBJ_FLAG_HIDDEN);
    }
    if (g_col_menu_icon) shelf_icon_set(g_col_menu_icon, icon);
    if (g_col_search) {
        g_col_search_ignore = true;
        lv_textarea_set_placeholder_text(g_col_search, hint);
        lv_textarea_set_text(g_col_search, "");
        g_col_search_ignore = false;
        if (mode == COL_MODE_ALBUMS) lv_obj_add_flag(g_col_search, LV_OBJ_FLAG_HIDDEN);
        else lv_obj_remove_flag(g_col_search, LV_OBJ_FLAG_HIDDEN);
    }
    if (g_col_search_icon) {
        if (mode == COL_MODE_ALBUMS)
            lv_obj_add_flag(g_col_search_icon, LV_OBJ_FLAG_HIDDEN);
        else
            lv_obj_remove_flag(g_col_search_icon, LV_OBJ_FLAG_HIDDEN);
    }
    col_clear_pools();
    col_clear_items();
    if (mode == COL_MODE_LIBRARY) col_build_library();
    else if (mode == COL_MODE_LIB_ALBUMS) col_build_library_albums();
    else if (mode == COL_MODE_LIB_YEARS) col_build_library_years();
    else if (mode == COL_MODE_ALBUMS) col_build_albums();
    else col_build_artists();
    g_col_mask = 0;
    g_col_filtered_count = 0;
    g_col_index_current = -1;
    col_filter();
    col_toolbar_refresh();
    col_header_update();
    if (g_col_page) lv_obj_remove_flag(g_col_page, LV_OBJ_FLAG_HIDDEN);
}

static void col_open_artists(void)
{
    g_col_artist[0] = '\0';
    col_open_mode(COL_MODE_ARTISTS);
    col_restore_state(COL_MODE_ARTISTS);
}

static void col_open_library(void)
{
    int mode = col_mode_for_lib_view(g_lib_view);
    col_open_mode(mode);
    col_restore_state(mode);
}

static void col_lib_switch(int view)
{
    if (g_home_transitioning) return;
    int mode = col_mode_for_lib_view(view);
    if (g_col_mode == mode) {
        col_toolbar_refresh();
        return;
    }
    col_save_state();
    g_lib_view = view;
    shelf_ime_hide();
    col_open_mode(mode);
    col_restore_state(mode);
    col_toolbar_refresh();
}

static void col_open_albums(const char * artist)
{
    g_col_back_to_home = false;
    col_save_state();
    bool transition = home_begin_single_transition(g_col_page);
    snprintf(g_col_artist, sizeof(g_col_artist), "%s", artist ? artist : "");
    col_open_mode(COL_MODE_ALBUMS);
    if (transition)
        home_finish_single_transition(g_col_page, 1, HOME_NAV_Y + 130, 300);
    else if (g_home_nav_bar)
        lv_obj_set_y(g_home_nav_bar, HOME_NAV_Y + 130);
}

static void col_album_back(void)
{
    if (g_home_transitioning) return;
    if (g_col_back_to_home) {
        return_home_from_artist_albums();
        return;
    }
    bool transition = home_begin_single_transition(g_col_page);
    col_open_artists();
    if (transition)
        home_finish_single_transition(g_col_page, -1, HOME_NAV_Y, 300);
    else if (g_home_nav_bar)
        lv_obj_set_y(g_home_nav_bar, HOME_NAV_Y);
}

static void album_page_play_track(int id)
{
    if (id < 0 || id >= g_track_count) return;
    if (g_album_track_count > 0 && g_album_tracks) {
        if (shelf_audio_write_queue(g_album_tracks, g_album_track_count) == 0)
            shelf_audio_command("queue_load");
    }
    shelf_audio_command("play %d", id);
}

static void album_track_cb(lv_event_t * e)
{
    lv_event_stop_bubbling(e);
    album_page_play_track((int) (intptr_t) lv_event_get_user_data(e));
}

static void album_play_all_cb(lv_event_t * e)
{
    lv_event_stop_bubbling(e);
    if (g_album_track_count > 0 && g_album_tracks)
        album_page_play_track(g_album_tracks[0]);
}

static void album_back_cb(lv_event_t * e)
{
    (void) e;
    album_detail_back();
}

static void album_populate(void)
{
    free(g_album_tracks);
    g_album_tracks = NULL;
    g_album_track_count = 0;
    if (g_track_count <= 0 || !g_tracks) return;
    int * list = (int *) malloc((size_t) g_track_count * sizeof(int));
    if (!list) return;
    int n = 0;
    for (int i = 0; i < g_track_count; i++) {
        if (strcasecmp(track_album_name(&g_tracks[i]), g_album_name)) continue;
        if (strcasecmp(track_album_artist(&g_tracks[i]), g_album_artist)) continue;
        list[n++] = i;
    }
    g_album_tracks = list;
    g_album_track_count = n;
}

static void album_build_rows(void)
{
    if (!g_album_rows) return;
    lv_obj_clean(g_album_rows);
    g_album_row_art_count = 0;
    free(g_album_row_arts);
    g_album_row_arts = NULL;
    if (g_album_track_count <= 0) {
        lv_obj_set_height(g_album_rows, 120);
        lv_obj_t * empty = lv_label_create(g_album_rows);
        lv_label_set_text(empty, "这张专辑没有可播放的歌曲");
        set_font(empty, g_font_14);
        lv_obj_set_style_text_color(empty, lv_color_hex(LIGHT_MUTED), 0);
        lv_obj_center(empty);
        return;
    }
    g_album_row_arts = (col_art_slot_t *) calloc((size_t) g_album_track_count,
                                                 sizeof(*g_album_row_arts));
    if (g_album_row_arts) g_album_row_art_count = g_album_track_count;
    lv_obj_set_height(g_album_rows, g_album_track_count * 100 + 100);
    int rep = g_album_tracks[0];
    for (int i = 0; i < g_album_track_count; i++) {
        int id = g_album_tracks[i];
        const shelf_audio_track_t * t = &g_tracks[id];
        lv_obj_t * row = ui_obj(g_album_rows, 14, i * 100, 440, 93);
        lv_obj_remove_style_all(row);
        lv_obj_set_pos(row, 14, i * 100);
        lv_obj_set_size(row, 440, 93);
        light_surface(row, 0xF8F4FF, 24);
        lv_obj_add_flag(row, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_clear_flag(row, LV_OBJ_FLAG_GESTURE_BUBBLE);
        lv_obj_set_style_bg_color(row, lv_color_hex(LIGHT_SELECTED), LV_STATE_PRESSED);
        lv_obj_add_event_cb(row, album_track_cb, LV_EVENT_SHORT_CLICKED,
                            (void *) (intptr_t) id);

        lv_obj_t * cover = ui_obj(row, 16, 14, 64, 64);
        lv_obj_remove_style_all(cover);
        lv_obj_set_pos(cover, 16, 14);
        lv_obj_set_size(cover, 64, 64);
        lv_obj_set_style_bg_opa(cover, LV_OPA_COVER, 0);
        lv_obj_set_style_radius(cover, 17, 0);
        lv_obj_set_style_clip_corner(cover, true, 0);
        lv_obj_clear_flag(cover, LV_OBJ_FLAG_CLICKABLE);
        if (g_album_row_arts) {
            col_art_slot_t * art = &g_album_row_arts[i];
            art->box = cover;
            art->track = -1;
            art->glyph = lv_label_create(cover);
            lv_label_set_text(art->glyph, "");
            set_font(art->glyph, g_font_24 ? g_font_24 : g_font_18);
            lv_obj_set_style_text_color(art->glyph, lv_color_white(), 0);
            lv_obj_center(art->glyph);
            col_art_bind(art, rep, 64, g_album_name);
        }

        lv_obj_t * title = lv_label_create(row);
        lv_label_set_text(title, t->title[0] ? t->title : t->path);
        set_font(title, g_font_24 ? g_font_24 : g_font_18);
        lv_label_set_long_mode(title, LV_LABEL_LONG_MODE_DOTS);
        lv_obj_set_style_text_color(title, lv_color_hex(LIGHT_INK), 0);
        lv_obj_set_pos(title, 96, 8);
        lv_obj_set_size(title, 324, 30);

        uint32_t quality = col_track_quality(t);
        bool hires = (quality & COL_QUALITY_HIRES) != 0;
        bool lossless = (quality & COL_QUALITY_LOSSLESS) != 0;
        int meta_x = 96;
        if (hires) {
            lv_obj_t * badge = lv_label_create(row);
            lv_label_set_text(badge, "Hi-Res");
            set_font(badge, g_font_14);
            lv_obj_set_style_text_color(badge, lv_color_hex(0xD4AF37), 0);
            lv_obj_set_pos(badge, meta_x, 54);
            meta_x += 58;
        } else if (lossless) {
            lv_obj_t * badge = lv_label_create(row);
            lv_label_set_text(badge, "Lossless");
            set_font(badge, g_font_14);
            lv_obj_set_style_text_color(badge, lv_color_hex(LIGHT_PRIMARY), 0);
            lv_obj_set_pos(badge, meta_x, 54);
            meta_x += 66;
        }
        lv_obj_t * artist = lv_label_create(row);
        lv_label_set_text(artist, t->artist[0] ? t->artist : "未知艺术家");
        set_font(artist, g_font_18 ? g_font_18 : g_font_14);
        lv_label_set_long_mode(artist, LV_LABEL_LONG_MODE_DOTS);
        lv_obj_set_style_text_color(artist, lv_color_hex(LIGHT_INK), 0);
        lv_obj_set_pos(artist, meta_x, 48);
        lv_obj_set_size(artist, 432 - meta_x, 28);
    }
}

static void album_refresh(void)
{
    if (g_album_title_label) lv_label_set_text(g_album_title_label, g_album_name);
    int rep = g_album_track_count > 0 ? g_album_tracks[0] : -1;
    col_art_bind_rect(&g_album_art_slot, rep, SHELF_W, 400, 320, g_album_name);
    if (rep >= 0) (void) col_cover_cache_get(rep, 64);
    album_build_rows();
    if (g_album_scroll) lv_obj_scroll_to_y(g_album_scroll, 0, LV_ANIM_OFF);
}

static void album_detail_open(const char * album, const char * artist, int return_to)
{
    if (!g_album_page || g_home_transitioning) return;
    bool from_home = return_to == ALBUM_RETURN_HOME;
    lv_obj_t * old_page = from_home ? g_home_scroll : g_col_page;
    bool transition = home_begin_single_transition(old_page);
    snprintf(g_album_name, sizeof(g_album_name), "%s", album ? album : "");
    snprintf(g_album_artist, sizeof(g_album_artist), "%s", artist ? artist : "");
    g_album_return = return_to;
    album_populate();
    album_refresh();
    shelf_ime_hide();
    if (from_home) {
        lv_obj_add_flag(g_home_scroll, LV_OBJ_FLAG_HIDDEN);
        lv_obj_add_flag(g_home_appbar, LV_OBJ_FLAG_HIDDEN);
    } else {
        lv_obj_add_flag(g_col_page, LV_OBJ_FLAG_HIDDEN);
    }
    lv_obj_add_flag(browse.page, LV_OBJ_FLAG_HIDDEN);
    if (g_list_page) lv_obj_add_flag(g_list_page, LV_OBJ_FLAG_HIDDEN);
    lv_obj_remove_flag(g_album_page, LV_OBJ_FLAG_HIDDEN);
    g_col_scroll_tick = 0;
    if (transition)
        home_finish_single_transition(g_album_page, 1, HOME_NAV_Y + 130, 300);
    else if (g_home_nav_bar)
        lv_obj_set_y(g_home_nav_bar, HOME_NAV_Y + 130);
    shelf_log("music UI: album %s", g_album_name);
}

static void album_detail_back(void)
{
    if (g_home_transitioning || !g_album_page ||
        lv_obj_has_flag(g_album_page, LV_OBJ_FLAG_HIDDEN))
        return;
    bool transition = home_begin_single_transition(g_album_page);
    lv_obj_add_flag(g_album_page, LV_OBJ_FLAG_HIDDEN);
    if (g_album_return == ALBUM_RETURN_HOME) {
        browse.tab = NAV_MUSIC;
        browse.folder = -1;
        for (int i = 0; i < NAV_COUNT; i++)
            lv_obj_set_style_bg_opa(browse.pills[i],
                                    i == NAV_MUSIC ? LV_OPA_COVER : LV_OPA_TRANSP, 0);
        browse_menu_visible(false);
        lv_obj_add_flag(browse.page, LV_OBJ_FLAG_HIDDEN);
        lv_obj_remove_flag(g_home_scroll, LV_OBJ_FLAG_HIDDEN);
        if (g_home_appbar_shown) lv_obj_remove_flag(g_home_appbar, LV_OBJ_FLAG_HIDDEN);
        else lv_obj_add_flag(g_home_appbar, LV_OBJ_FLAG_HIDDEN);
        if (transition)
            home_finish_single_transition(g_home_scroll, -1, HOME_NAV_Y, 300);
        else if (g_home_nav_bar)
            lv_obj_set_y(g_home_nav_bar, HOME_NAV_Y);
    } else if (g_album_return == ALBUM_RETURN_ARTIST) {
        lv_obj_remove_flag(g_col_page, LV_OBJ_FLAG_HIDDEN);
        if (transition)
            home_finish_single_transition(g_col_page, -1, HOME_NAV_Y + 130, 300);
        else if (g_home_nav_bar)
            lv_obj_set_y(g_home_nav_bar, HOME_NAV_Y + 130);
    } else {
        lv_obj_remove_flag(g_col_page, LV_OBJ_FLAG_HIDDEN);
        if (transition)
            home_finish_single_transition(g_col_page, -1, HOME_NAV_Y, 300);
        else if (g_home_nav_bar)
            lv_obj_set_y(g_home_nav_bar, HOME_NAV_Y);
    }
}

static void album_page_build(lv_obj_t * parent)
{
    g_album_page = ui_obj(parent, 0, 0, SHELF_W, SHELF_H);
    light_page(g_album_page);
    lv_obj_add_flag(g_album_page, LV_OBJ_FLAG_HIDDEN);

    g_album_scroll = ui_obj(g_album_page, 0, 0, SHELF_W, SHELF_H);
    lv_obj_remove_style_all(g_album_scroll);
    lv_obj_set_pos(g_album_scroll, 0, 0);
    lv_obj_set_size(g_album_scroll, SHELF_W, SHELF_H);
    lv_obj_set_style_bg_opa(g_album_scroll, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(g_album_scroll, 0, 0);
    lv_obj_set_style_pad_all(g_album_scroll, 0, 0);
    lv_obj_add_flag(g_album_scroll, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_clear_flag(g_album_scroll, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_set_scroll_dir(g_album_scroll, LV_DIR_VER);
    lv_obj_set_scrollbar_mode(g_album_scroll, LV_SCROLLBAR_MODE_OFF);

    lv_obj_t * cover = ui_obj(g_album_scroll, 0, 0, SHELF_W, 400);
    lv_obj_remove_style_all(cover);
    lv_obj_set_pos(cover, 0, 0);
    lv_obj_set_size(cover, SHELF_W, 400);
    lv_obj_set_style_bg_opa(cover, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(cover, 18, 0);
    lv_obj_set_style_clip_corner(cover, true, 0);
    lv_obj_clear_flag(cover, LV_OBJ_FLAG_CLICKABLE);
    memset(&g_album_art_slot, 0, sizeof(g_album_art_slot));
    g_album_art_slot.box = cover;
    g_album_art_slot.track = -1;
    g_album_art_slot.glyph = lv_label_create(cover);
    lv_label_set_text(g_album_art_slot.glyph, "");
    set_font(g_album_art_slot.glyph, g_font_72 ? g_font_72 : g_font_48);
    lv_obj_set_style_text_color(g_album_art_slot.glyph, lv_color_white(), 0);
    lv_obj_center(g_album_art_slot.glyph);

    g_album_title_label = lv_label_create(g_album_scroll);
    lv_label_set_text(g_album_title_label, "");
    set_font(g_album_title_label, g_font_48 ? g_font_48 : g_font_30);
    lv_label_set_long_mode(g_album_title_label, LV_LABEL_LONG_MODE_DOTS);
    lv_obj_set_style_text_color(g_album_title_label, lv_color_hex(LIGHT_INK), 0);
    lv_obj_set_pos(g_album_title_label, 26, 410);
    lv_obj_set_size(g_album_title_label, 428, 64);

    g_album_rows = ui_obj(g_album_scroll, 0, 478, SHELF_W, 1);
    lv_obj_remove_style_all(g_album_rows);
    lv_obj_set_pos(g_album_rows, 0, 478);
    lv_obj_set_size(g_album_rows, SHELF_W, 1);
    lv_obj_set_style_bg_opa(g_album_rows, LV_OPA_TRANSP, 0);
    lv_obj_clear_flag(g_album_rows, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(g_album_rows, LV_OBJ_FLAG_SCROLLABLE);

    g_album_back = ui_obj(g_album_page, 16, 20, 48, 48);
    lv_obj_remove_style_all(g_album_back);
    lv_obj_set_pos(g_album_back, 16, 20);
    lv_obj_set_size(g_album_back, 48, 48);
    light_surface(g_album_back, LIGHT_SURFACE, 24);
    lv_obj_set_style_bg_opa(g_album_back, 190, 0);
    lv_obj_add_flag(g_album_back, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(g_album_back, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_add_event_cb(g_album_back, album_back_cb, LV_EVENT_SHORT_CLICKED, NULL);
    light_icon(g_album_back, "arrow_back", 12, 12, 24);
    g_col_scroll_tick = 0;
}

static void open_artist_albums_from_home(const char * artist)
{
    if (!g_col_page || g_home_transitioning) return;
    bool transition = home_begin_single_transition(g_home_scroll);
    browse.tab = NAV_ARTISTS;
    browse.folder = -1;
    for (int i = 0; i < NAV_COUNT; i++)
        lv_obj_set_style_bg_opa(browse.pills[i], i == NAV_ARTISTS ? LV_OPA_COVER : LV_OPA_TRANSP, 0);
    browse_menu_visible(false);
    if (g_list_page) lv_obj_add_flag(g_list_page, LV_OBJ_FLAG_HIDDEN);
    lv_obj_add_flag(browse.page, LV_OBJ_FLAG_HIDDEN);
    lv_obj_add_flag(g_home_scroll, LV_OBJ_FLAG_HIDDEN);
    lv_obj_add_flag(g_home_appbar, LV_OBJ_FLAG_HIDDEN);
    if (g_album_page) lv_obj_add_flag(g_album_page, LV_OBJ_FLAG_HIDDEN);
    snprintf(g_col_artist, sizeof(g_col_artist), "%s", artist ? artist : "");
    g_col_back_to_home = true;
    col_open_mode(COL_MODE_ALBUMS);
    if (transition)
        home_finish_single_transition(g_col_page, 1, HOME_NAV_Y + 130, 300);
    else if (g_home_nav_bar)
        lv_obj_set_y(g_home_nav_bar, HOME_NAV_Y + 130);
}

static void return_home_from_artist_albums(void)
{
    if (g_home_transitioning) return;
    bool transition = home_begin_single_transition(g_col_page);
    lv_obj_add_flag(g_col_page, LV_OBJ_FLAG_HIDDEN);
    if (g_album_page) lv_obj_add_flag(g_album_page, LV_OBJ_FLAG_HIDDEN);
    g_col_back_to_home = false;
    browse.tab = NAV_MUSIC;
    browse.folder = -1;
    for (int i = 0; i < NAV_COUNT; i++)
        lv_obj_set_style_bg_opa(browse.pills[i], i == NAV_MUSIC ? LV_OPA_COVER : LV_OPA_TRANSP, 0);
    lv_obj_remove_flag(g_home_scroll, LV_OBJ_FLAG_HIDDEN);
    if (g_home_appbar_shown) lv_obj_remove_flag(g_home_appbar, LV_OBJ_FLAG_HIDDEN);
    else lv_obj_add_flag(g_home_appbar, LV_OBJ_FLAG_HIDDEN);
    if (transition)
        home_finish_single_transition(g_home_scroll, -1, HOME_NAV_Y, 300);
    else if (g_home_nav_bar)
        lv_obj_set_y(g_home_nav_bar, HOME_NAV_Y);
}

static void col_reset(void)
{
    if (g_col_art_timer) {
        lv_timer_delete(g_col_art_timer);
        g_col_art_timer = NULL;
    }
    free(g_col_items);
    g_col_items = NULL;
    free(g_col_filtered);
    g_col_filtered = NULL;
    g_col_count = 0;
    g_col_filtered_count = 0;
    g_col_mask = 0;
    g_col_index_current = -1;
    g_col_page = NULL;
    g_col_scroll = NULL;
    g_col_header_bg = NULL;
    g_col_title = NULL;
    g_col_search = NULL;
    g_col_search_icon = NULL;
    g_col_menu = NULL;
    g_col_menu_icon = NULL;
    g_col_spacer = NULL;
    g_col_empty = NULL;
    g_col_index = NULL;
    g_col_index_bubble = NULL;
    g_col_index_bubble_lbl = NULL;
    g_col_toolbar = NULL;
    memset(g_col_lib_btns, 0, sizeof(g_col_lib_btns));
    memset(g_col_lib_icons, 0, sizeof(g_col_lib_icons));
    g_col_locate = NULL;
    g_col_locate_icon = NULL;
    g_col_locate_shown = false;
    memset(g_col_year_labels, 0, sizeof(g_col_year_labels));
    col_year_rows_reset();
    g_lib_view = 0;
    memset(g_col_index_letters, 0, sizeof(g_col_index_letters));
    memset(g_col_cards, 0, sizeof(g_col_cards));
    memset(g_col_rows, 0, sizeof(g_col_rows));
    g_col_artist[0] = '\0';
    g_col_search_ignore = false;
    g_col_content_top = COL_HEADER_H;
    g_col_header_collapse = -1;
    memset(g_col_view_state, 0, sizeof(g_col_view_state));
    col_cover_cache_reset();
}

static void browse_menu_visible(bool show)
{
    if (browse.menu) {
        lv_obj_t * btn = lv_obj_get_parent(browse.menu);
        if (btn) {
            if (show) lv_obj_remove_flag(btn, LV_OBJ_FLAG_HIDDEN);
            else lv_obj_add_flag(btn, LV_OBJ_FLAG_HIDDEN);
        }
    }
    if (browse.search)
        lv_obj_set_style_pad_left(browse.search, show ? 54 : 24, 0);
}

static void browse_select(int tab)
{
    if (g_home_transitioning) return;
    g_col_back_to_home = false;
    int old_tab = browse.tab;
    if ((old_tab == NAV_ARTISTS || old_tab == NAV_LIBRARY) &&
        g_col_page && !lv_obj_has_flag(g_col_page, LV_OBJ_FLAG_HIDDEN))
        col_save_state();
    if (old_tab == NAV_FOLDERS && g_home_page &&
        !lv_obj_has_flag(g_home_page, LV_OBJ_FLAG_HIDDEN) && browse.list)
        g_browse_scroll = (int) lv_obj_get_scroll_y(browse.list);
    shelf_ime_hide();
    bool transition = old_tab != tab &&
                      home_begin_tab_transition(old_tab);
    browse.tab = tab;
    browse.folder = -1;
    browse_menu_visible(false);
    for (int i = 0; i < NAV_COUNT; i++)
        lv_obj_set_style_bg_opa(browse.pills[i], i == tab ? LV_OPA_COVER : LV_OPA_TRANSP, 0);
    if (g_col_page) lv_obj_add_flag(g_col_page, LV_OBJ_FLAG_HIDDEN);
    if (tab == NAV_ARTISTS || tab == NAV_LIBRARY) {
        lv_obj_add_flag(browse.page, LV_OBJ_FLAG_HIDDEN);
        lv_obj_add_flag(g_home_scroll, LV_OBJ_FLAG_HIDDEN);
        lv_obj_add_flag(g_home_appbar, LV_OBJ_FLAG_HIDDEN);
        if (tab == NAV_ARTISTS) col_open_artists();
        else col_open_library();
        if (g_home_nav_bar) lv_obj_set_y(g_home_nav_bar, HOME_NAV_Y);
        home_finish_tab_transition(old_tab, tab, transition);
        return;
    }
    if (tab == NAV_MUSIC) {
        lv_obj_add_flag(browse.page, LV_OBJ_FLAG_HIDDEN);
        lv_obj_remove_flag(g_home_scroll, LV_OBJ_FLAG_HIDDEN);
        lv_obj_remove_flag(g_home_appbar, LV_OBJ_FLAG_HIDDEN);
        free(browse.matches);
        browse.matches = NULL;
        browse.count = 0;
        if (g_home_nav_bar) lv_obj_set_y(g_home_nav_bar, HOME_NAV_Y);
        home_finish_tab_transition(old_tab, tab, transition);
        return;
    }
    lv_obj_add_flag(g_home_scroll, LV_OBJ_FLAG_HIDDEN);
    lv_obj_add_flag(g_home_appbar, LV_OBJ_FLAG_HIDDEN);
    lv_obj_remove_flag(browse.page, LV_OBJ_FLAG_HIDDEN);
    lv_label_set_text(browse.title, nav_names[tab]);
    lv_textarea_set_placeholder_text(browse.search, tab == NAV_ARTISTS ? "搜索艺人" :
                                     tab == NAV_FOLDERS ? "搜索文件夹" : "搜索歌曲、艺人或专辑");
    shelf_icon_set(browse.menu, "menu");
    g_view = tab == NAV_ARTISTS ? VIEW_SINGERS : VIEW_SONGS;
    g_drill = 0;
    g_last_subtitle[0] = '\0';
    update_tabs();
    build_view_data();
    if (*lv_textarea_get_text(browse.search)) lv_textarea_set_text(browse.search, "");
    else browse_filter();
    if (browse.list) {
        lv_obj_scroll_to_y(browse.list, g_browse_scroll, LV_ANIM_OFF);
        browse_render();
    }
    if (g_home_nav_bar) lv_obj_set_y(g_home_nav_bar, HOME_NAV_Y);
    home_finish_tab_transition(old_tab, tab, transition);
}

static void browse_nav_cb(lv_event_t * e)
{
    if (g_home_transitioning) return;
    int tab = (int) (intptr_t) lv_event_get_user_data(e);
    if (tab == NAV_MUSIC && browse.tab == tab) home_nav_home_cb(e);
    else browse_select(tab);
}

static void browse_menu_cb(lv_event_t * e)
{
    (void) e;
    if (!browse_groups()) browse_select(browse.tab);
}

static void browse_click_cb(lv_event_t * e)
{
    int index = browse.first + (int) (intptr_t) lv_event_get_user_data(e);
    if (index < 0 || index >= browse.count) return;
    int id = browse.matches[index];
    shelf_ime_hide();
    if (!browse_groups()) {
        if (shelf_audio_write_queue(browse.matches, browse.count) == 0)
            shelf_audio_command("queue_load");
        shelf_audio_command("play %d", id);
        return;
    }
    if (browse.tab == NAV_ARTISTS) {
        snprintf(g_filter_artist, sizeof(g_filter_artist), "%s", g_groups[id].name);
        lv_label_set_text(browse.title, g_filter_artist);
        g_drill = 1;
        g_last_subtitle[0] = '\0';
        build_view_data();
    } else {
        browse.folder = id;
        char path[SHELF_AUDIO_PATH_LEN];
        folder_path(id, path);
        const char * slash = strrchr(path, '/');
        lv_label_set_text(browse.title, slash && slash[1] ? slash + 1 : path);
    }
    shelf_icon_set(browse.menu, "arrow_back");
    browse_menu_visible(true);
    lv_textarea_set_placeholder_text(browse.search, "搜索歌曲");
    if (*lv_textarea_get_text(browse.search)) lv_textarea_set_text(browse.search, "");
    else browse_filter();
}

static lv_obj_t * browse_label(lv_obj_t * parent, int x, int y, int w,
                                lv_font_t * font, uint32_t color)
{
    lv_obj_t * label = lv_label_create(parent);
    lv_label_set_text(label, "");
    lv_label_set_long_mode(label, LV_LABEL_LONG_MODE_DOTS);
    lv_obj_set_pos(label, x, y);
    lv_obj_set_size(label, w, 24);
    set_font(label, font);
    lv_obj_set_style_text_color(label, lv_color_hex(color), 0);
    return label;
}

static void browse_build(lv_obj_t * parent)
{
    browse.page = ui_obj(parent, 0, 0, SHELF_W, SHELF_H);
    light_page(browse.page);
    lv_obj_add_flag(browse.page, LV_OBJ_FLAG_HIDDEN);
    browse.title = light_title(browse.page, "", 77);
    lv_obj_set_size(browse.title, 424, 64);
    lv_label_set_long_mode(browse.title, LV_LABEL_LONG_MODE_DOTS);
    browse.search = light_search(browse.page, 166, "", 64, browse_search_cb);
    lv_obj_set_style_pad_left(browse.search, 24, 0);
    lv_obj_t * menu = ui_obj(browse.page, 26, 175, 48, 48);
    lv_obj_add_flag(menu, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(menu, browse_menu_cb, LV_EVENT_SHORT_CLICKED, NULL);
    browse.menu = light_icon(menu, "menu", 12, 12, 24);
    lv_obj_add_flag(menu, LV_OBJ_FLAG_HIDDEN);
    browse.empty = browse_label(browse.page, 20, 376, 440, g_font_18, LIGHT_MUTED);
    lv_obj_set_style_text_align(browse.empty, LV_TEXT_ALIGN_CENTER, 0);
    browse.list = ui_obj(browse.page, 22, 252, 436, SHELF_H - 252);
    lv_obj_add_flag(browse.list, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_clear_flag(browse.list, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_set_scroll_dir(browse.list, LV_DIR_VER);
    lv_obj_set_scrollbar_mode(browse.list, LV_SCROLLBAR_MODE_OFF);
    browse.spacer = ui_obj(browse.list, 0, 0, 1, 0);
    for (int i = 0; i < BROWSE_ROWS; i++) {
        row_slot_t * slot = &browse.rows[i];
        slot->row = ui_obj(browse.list, 0, 0, 436, 56);
        light_surface(slot->row, LIGHT_SURFACE, 20);
        lv_obj_set_style_bg_color(slot->row, lv_color_hex(LIGHT_SELECTED), LV_STATE_PRESSED);
        lv_obj_add_flag(slot->row, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_HIDDEN);
        lv_obj_add_event_cb(slot->row, browse_click_cb, LV_EVENT_SHORT_CLICKED, (void *) (intptr_t) i);
        slot->title = browse_label(slot->row, 20, 6, 338, g_font_18, LIGHT_INK);
        slot->artist = browse_label(slot->row, 20, 31, 392, g_font_14, LIGHT_MUTED);
        slot->time = browse_label(slot->row, 350, 10, 66, g_font_12, LIGHT_MUTED);
        lv_obj_set_style_text_align(slot->time, LV_TEXT_ALIGN_RIGHT, 0);
    }
    lv_obj_add_event_cb(browse.list, browse_scroll_cb, LV_EVENT_SCROLL, NULL);
}

static void home_light_build_nav(lv_obj_t * parent)
{
    static const char * const icons[] = {"music_note", "groups", "list", "folder"};
    lv_obj_t * bar = ui_obj(parent, 8, HOME_NAV_Y, 464, 80);
    g_home_nav_bar = bar;
    light_surface(bar, LIGHT_SURFACE, 40);
    lv_obj_add_flag(bar, LV_OBJ_FLAG_CLICKABLE);

    for (int i = 0; i < NAV_COUNT; i++) {
        lv_obj_t * item = ui_obj(bar, 8 + i * 112, 0, 112, 80);
        lv_obj_add_flag(item, LV_OBJ_FLAG_CLICKABLE);
        /* Keep vertical swipes available to the app view's gesture handler;
         * a tab still responds to a normal short click. */
        lv_obj_add_flag(item, LV_OBJ_FLAG_GESTURE_BUBBLE);
        lv_obj_set_style_bg_color(item, lv_color_hex(LIGHT_INK), 0);
        lv_obj_set_style_bg_opa(item, 0, 0);
        lv_obj_set_style_bg_opa(item, 12, LV_PART_MAIN | LV_STATE_PRESSED);
        lv_obj_set_style_radius(item, 24, 0);
        lv_obj_add_event_cb(item, browse_nav_cb, LV_EVENT_SHORT_CLICKED, (void *) (intptr_t) i);

        lv_obj_t * pill = ui_obj(item, 24, 12, 64, 32);
        lv_obj_clear_flag(pill, LV_OBJ_FLAG_CLICKABLE);
        browse.pills[i] = pill;
        light_surface(pill, LIGHT_SELECTED, 16);
        if (i != NAV_MUSIC) lv_obj_set_style_bg_opa(pill, LV_OPA_TRANSP, 0);
        light_icon(pill, icons[i], 20, 4, 24);

        lv_obj_t * label = lv_label_create(item);
        lv_label_set_text(label, nav_names[i]);
        set_font(label, g_font_12);
        lv_obj_set_style_text_color(label,
                                    lv_color_hex(LIGHT_INK), 0);
        lv_obj_set_style_text_align(label, LV_TEXT_ALIGN_CENTER, 0);
        lv_obj_set_pos(label, 0, 48);
        lv_obj_set_size(label, 112, 18);
    }
}

static bool token_tip_seen(void)
{
    if (!g_token_tip_seen_loaded) {
        g_token_tip_seen_loaded = true;
        char path[700];
        if (shelf_storage_app_file("music", "token_tip_seen", path, sizeof(path)))
            g_token_tip_seen_cache = access(path, F_OK) == 0;
    }
    return g_token_tip_seen_cache;
}

static void token_tip_mark_seen(void)
{
    if (g_token_tip_seen_cache) return;
    g_token_tip_seen_cache = true;
    g_token_tip_seen_loaded = true;
    char path[700];
    if (!shelf_storage_app_file("music", "token_tip_seen", path, sizeof(path))) return;
    FILE * f = fopen(path, "w");
    if (f) fclose(f);
}

static void token_tip_hide(void)
{
    if (g_token_tip) lv_obj_add_flag(g_token_tip, LV_OBJ_FLAG_HIDDEN);
}

static void token_tip_hide_cb(lv_event_t * e)
{
    (void) e;
    token_tip_mark_seen();
    token_tip_hide();
}

static void token_tip_go_cb(lv_event_t * e)
{
    (void) e;
    token_tip_mark_seen();
    token_tip_hide();
    shelf_settings_open_database();
    int index = shelf_app_find("settings");
    if (index >= 0) shelf_ui_open_app_index(index);
}

static void token_tip_build(lv_obj_t * parent)
{
    g_token_tip = ui_obj(parent, 25, 531, 429, 141);
    light_surface(g_token_tip, LIGHT_SURFACE, 16);
    lv_obj_set_style_shadow_width(g_token_tip, 12, 0);
    lv_obj_set_style_shadow_color(g_token_tip, lv_color_hex(LIGHT_INK), 0);
    lv_obj_set_style_shadow_opa(g_token_tip, 24, 0);
    lv_obj_set_style_shadow_ofs_y(g_token_tip, 2, 0);
    lv_obj_add_flag(g_token_tip, LV_OBJ_FLAG_HIDDEN);

    lv_obj_t * title = lv_label_create(g_token_tip);
    lv_label_set_text(title, "分词");
    set_font(title, g_font_18 ? g_font_18 : g_font_14);
    lv_obj_set_style_text_color(title, lv_color_hex(LIGHT_INK), 0);
    lv_obj_set_pos(title, 16, 10);

    lv_obj_t * body = lv_label_create(g_token_tip);
    lv_label_set_text(body,
        "在设置 > 数据库里可以设置艺术家的分词符号，以便正确区分艺术家。");
    set_font(body, g_font_14);
    lv_label_set_long_mode(body, LV_LABEL_LONG_MODE_WRAP);
    lv_obj_set_style_text_color(body, lv_color_hex(LIGHT_MUTED), 0);
    lv_obj_set_pos(body, 16, 38);
    lv_obj_set_size(body, 397, 46);

    g_token_tip_go = ui_obj(g_token_tip, 16, 96, 86, 32);
    lv_obj_add_flag(g_token_tip_go, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(g_token_tip_go, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_set_style_bg_color(g_token_tip_go, lv_color_hex(LIGHT_SELECTED), 0);
    lv_obj_set_style_bg_opa(g_token_tip_go, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(g_token_tip_go, 16, 0);
    lv_obj_add_event_cb(g_token_tip_go, token_tip_go_cb, LV_EVENT_SHORT_CLICKED, NULL);
    lv_obj_t * go_label = lv_label_create(g_token_tip_go);
    lv_label_set_text(go_label, "去看看");
    set_font(go_label, g_font_14);
    lv_obj_set_style_text_color(go_label, lv_color_hex(LIGHT_PRIMARY), 0);
    lv_obj_center(go_label);

    g_token_tip_hide = ui_obj(g_token_tip, 116, 96, 96, 32);
    lv_obj_add_flag(g_token_tip_hide, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(g_token_tip_hide, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_add_event_cb(g_token_tip_hide, token_tip_hide_cb, LV_EVENT_SHORT_CLICKED, NULL);
    lv_obj_t * hide_label = lv_label_create(g_token_tip_hide);
    lv_label_set_text(hide_label, "不再显示");
    set_font(hide_label, g_font_14);
    lv_obj_set_style_text_color(hide_label, lv_color_hex(LIGHT_MUTED), 0);
    lv_obj_center(hide_label);
}

static void token_tip_update_visibility(void)
{
    if (!g_token_tip) return;
    bool show = !token_tip_seen() && g_home_page &&
                !lv_obj_has_flag(g_home_page, LV_OBJ_FLAG_HIDDEN) &&
                g_col_page && !lv_obj_has_flag(g_col_page, LV_OBJ_FLAG_HIDDEN) &&
                g_col_mode == COL_MODE_ARTISTS;
    if (show) lv_obj_remove_flag(g_token_tip, LV_OBJ_FLAG_HIDDEN);
    else lv_obj_add_flag(g_token_tip, LV_OBJ_FLAG_HIDDEN);
}

static void build_home_page_light(lv_obj_t * parent)
{
    g_home_page = ui_obj(parent, 0, 0, SHELF_W, SHELF_H);
    lv_obj_clear_flag(g_home_page, LV_OBJ_FLAG_CLICKABLE);
    light_page(g_home_page);

    g_home_scroll = lv_obj_create(g_home_page);
    lv_obj_remove_style_all(g_home_scroll);
    lv_obj_set_pos(g_home_scroll, 0, 0);
    lv_obj_set_size(g_home_scroll, SHELF_W, HOME_SCROLL_H);
    lv_obj_set_style_bg_opa(g_home_scroll, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(g_home_scroll, 0, 0);
    lv_obj_set_style_pad_all(g_home_scroll, 0, 0);
    lv_obj_add_flag(g_home_scroll, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_clear_flag(g_home_scroll, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_set_scroll_dir(g_home_scroll, LV_DIR_VER);
    lv_obj_set_scrollbar_mode(g_home_scroll, LV_SCROLLBAR_MODE_OFF);
    lv_obj_add_event_cb(g_home_scroll, home_light_scroll_cb, LV_EVENT_SCROLL, NULL);

    light_title(g_home_scroll, "音乐", 77);
    g_home_hero_heading = home_light_heading(g_home_scroll, 28, 205, "上一次播放");
    home_light_build_hero(g_home_scroll);

    g_artist_heading = home_light_heading(g_home_scroll, 26, 487, "爱听艺人");
    g_home_artists_row = home_light_hscroll(g_home_scroll, 26, 532, 408, 154);

    g_album_heading = home_light_heading(g_home_scroll, 26, 701, "最近播放");
    g_home_albums_row = home_light_hscroll(g_home_scroll, 26, 753, 454, 185);

    lv_obj_t * spacer = ui_obj(g_home_scroll, 0, 938, 1, 262);
    lv_obj_clear_flag(spacer, LV_OBJ_FLAG_CLICKABLE);

    load_recent();
    browse_build(g_home_page);
    col_build(g_home_page);
    home_light_build_nav(g_home_page);
    home_light_build_appbar(g_home_page);
    album_page_build(g_home_page);
    token_tip_build(g_home_page);
    g_home_appbar_shown = false;
    g_home_hero_cover_key[0] = '\0';
    lv_obj_scroll_to_y(g_home_scroll, 0, LV_ANIM_OFF);
    home_build_library_rows();
}

static void home_build_library_rows(void)
{
    if (!g_home_artists_row || !g_home_albums_row) return;
    cancel_art();
    lv_obj_clean(g_home_artists_row);
    lv_obj_clean(g_home_albums_row);
    g_home_album_count = 0;
    g_home_artist_count = 0;

    home_collect_cards();

    if (g_home_artist_count == 0) {
        lv_obj_t * l = lv_label_create(g_home_artists_row);
        lv_label_set_text(l, "这里将展示你播放最多的艺人。");
        set_font(l, g_font_14);
        lv_obj_set_style_text_color(l, lv_color_hex(LIGHT_MUTED), 0);
        lv_obj_center(l);
    }
    for (int i = 0; i < g_home_artist_count; i++) {
        lv_obj_t * card = ui_obj(g_home_artists_row, i * 140, 0, 128, 154);
        lv_obj_add_flag(card, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_clear_flag(card, LV_OBJ_FLAG_GESTURE_BUBBLE);
        lv_obj_set_style_opa(card, 190, LV_STATE_PRESSED);
        lv_obj_add_event_cb(card, home_artist_cb, LV_EVENT_SHORT_CLICKED,
                            (void *) (intptr_t) i);
        uint32_t c1 = name_color(g_home_artist_names[i], 3);
        uint32_t c2 = mix_color(c1, 0x0E1016, 55);
        lv_obj_t * av = ui_obj(card, 0, 0, 128, 128);
        lv_obj_clear_flag(av, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_set_style_radius(av, 64, 0);
        lv_obj_set_style_bg_color(av, lv_color_hex(c1), 0);
        lv_obj_set_style_bg_grad_color(av, lv_color_hex(c2), 0);
        lv_obj_set_style_bg_grad_dir(av, LV_GRAD_DIR_VER, 0);
        lv_obj_set_style_bg_opa(av, LV_OPA_COVER, 0);
        art_requests[art_count++] = (art_request_t) {av, artist_tracks[i], 128, 128};
        lv_obj_t * glyph = lv_label_create(av);
        char g[8];
        first_glyph(g_home_artist_names[i], g);
        lv_label_set_text(glyph, g);
        set_font(glyph, g_font_40 ? g_font_40 : g_font_30);
        lv_obj_set_style_text_color(glyph, lv_color_white(), 0);
        lv_obj_center(glyph);
        lv_obj_t * name = lv_label_create(card);
        lv_label_set_text(name, g_home_artist_names[i]);
        set_font(name, g_font_18 ? g_font_18 : g_font_14);
        lv_label_set_long_mode(name, LV_LABEL_LONG_MODE_DOTS);
        lv_obj_set_style_text_align(name, LV_TEXT_ALIGN_CENTER, 0);
        lv_obj_set_style_text_color(name, lv_color_hex(LIGHT_INK), 0);
        lv_obj_set_pos(name, 0, 130);
        lv_obj_set_size(name, 128, 24);
    }

    if (g_home_album_count == 0) {
        lv_obj_t * l = lv_label_create(g_home_albums_row);
        lv_label_set_text(l, "这里将展示你播放最多的专辑。");
        set_font(l, g_font_14);
        lv_obj_set_style_text_color(l, lv_color_hex(LIGHT_MUTED), 0);
        lv_obj_center(l);
    }
    for (int i = 0; i < g_home_album_count; i++) {
        lv_obj_t * card = ui_obj(g_home_albums_row, i * 168, 0, 156, 185);
        lv_obj_add_flag(card, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_clear_flag(card, LV_OBJ_FLAG_GESTURE_BUBBLE);
        lv_obj_set_style_opa(card, 190, LV_STATE_PRESSED);
        lv_obj_add_event_cb(card, home_album_cb, LV_EVENT_SHORT_CLICKED,
                            (void *) (intptr_t) i);
        const char * caption = g_home_album_names[i];
        uint32_t c1 = name_color(caption, 1);
        uint32_t c2 = mix_color(c1, 0x101018, 60);
        lv_obj_t * cover = ui_obj(card, 0, 0, 156, 156);
        lv_obj_clear_flag(cover, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_set_style_radius(cover, 6, 0);
        lv_obj_set_style_bg_color(cover, lv_color_hex(c1), 0);
        lv_obj_set_style_bg_grad_color(cover, lv_color_hex(c2), 0);
        lv_obj_set_style_bg_grad_dir(cover, LV_GRAD_DIR_VER, 0);
        lv_obj_set_style_bg_opa(cover, LV_OPA_COVER, 0);
        art_requests[art_count++] = (art_request_t) {cover, album_tracks[i], 128, 156};
        lv_obj_t * glyph = lv_label_create(cover);
        char g[8];
        first_glyph(caption, g);
        lv_label_set_text(glyph, g);
        set_font(glyph, g_font_40 ? g_font_40 : g_font_30);
        lv_obj_set_style_text_color(glyph, lv_color_white(), 0);
        lv_obj_center(glyph);
        lv_obj_t * title = lv_label_create(card);
        lv_label_set_text(title, caption);
        set_font(title, g_font_14);
        lv_label_set_long_mode(title, LV_LABEL_LONG_MODE_DOTS);
        lv_obj_set_style_text_color(title, lv_color_hex(LIGHT_INK), 0);
        lv_obj_set_pos(title, 0, 164);
        lv_obj_set_size(title, 156, 21);
    }
    if (art_count) art_timer = lv_timer_create(art_tick, 50, NULL);
    lv_obj_scroll_to_x(g_home_artists_row, 0, LV_ANIM_OFF);
    lv_obj_scroll_to_x(g_home_albums_row, 0, LV_ANIM_OFF);
}

static void home_bar_slide_exec(void * var, int32_t v)
{
    (void) var;
    if (!g_home_bar_slide.out || !g_home_bar_slide.in) return;
    lv_obj_set_style_translate_x(g_home_bar_slide.out, -g_home_bar_slide.dir * v, 0);
    lv_obj_set_style_translate_x(g_home_bar_slide.in,
                                 g_home_bar_slide.dir * (280 - v), 0);
}

static void home_bar_slide_finish(void)
{
    if (!g_home_bar_slide_active) return;
    lv_obj_t * out = g_home_bar_slide.out;
    lv_obj_t * in = g_home_bar_slide.in;
    if (out) {
        lv_obj_set_style_translate_x(out, 0, 0);
        lv_obj_add_flag(out, LV_OBJ_FLAG_HIDDEN);
    }
    if (in) {
        lv_obj_set_style_translate_x(in, 0, 0);
        lv_obj_remove_flag(in, LV_OBJ_FLAG_HIDDEN);
    }
    if (g_home_bar_title == out) {
        g_home_bar_title = in;
        g_home_bar_title_next = out;
    }
    g_home_bar_slide_active = false;
    g_home_bar_slide.out = NULL;
    g_home_bar_slide.in = NULL;
}

static void home_bar_slide_done(lv_anim_t * a)
{
    (void) a;
    home_bar_slide_finish();
}

static bool home_bar_visible(void)
{
    if (!g_home_appbar || lv_obj_has_flag(g_home_appbar, LV_OBJ_FLAG_HIDDEN))
        return false;
    return g_home_appbar_shown;
}

static void home_bar_set_title(const char * text, int dir)
{
    if (!g_home_bar_title || !g_home_bar_title_next) return;
    if (strcmp(g_home_bar_text_cache, text) == 0) return;
    snprintf(g_home_bar_text_cache, sizeof(g_home_bar_text_cache), "%s", text);
    if (g_home_bar_slide_active) {
        lv_anim_delete(g_home_appbar, home_bar_slide_exec);
        home_bar_slide_finish();
    }
    if (!home_bar_visible()) {
        lv_label_set_text(g_home_bar_title, text);
        lv_obj_add_flag(g_home_bar_title_next, LV_OBJ_FLAG_HIDDEN);
        lv_obj_set_style_translate_x(g_home_bar_title, 0, 0);
        lv_obj_set_style_translate_x(g_home_bar_title_next, 0, 0);
        return;
    }
    lv_label_set_text(g_home_bar_title_next, text);
    lv_obj_remove_flag(g_home_bar_title_next, LV_OBJ_FLAG_HIDDEN);
    lv_obj_set_style_translate_x(g_home_bar_title, 0, 0);
    lv_obj_set_style_translate_x(g_home_bar_title_next, dir * 280, 0);
    g_home_bar_slide.out = g_home_bar_title;
    g_home_bar_slide.in = g_home_bar_title_next;
    g_home_bar_slide.dir = dir;
    g_home_bar_slide_active = true;
    lv_anim_delete(g_home_appbar, home_bar_slide_exec);
    lv_anim_t a;
    lv_anim_init(&a);
    lv_anim_set_var(&a, g_home_appbar);
    lv_anim_set_values(&a, 0, 280);
    lv_anim_set_time(&a, 220);
    lv_anim_set_path_cb(&a, lv_anim_path_ease_out);
    lv_anim_set_exec_cb(&a, home_bar_slide_exec);
    lv_anim_set_completed_cb(&a, home_bar_slide_done);
    lv_anim_start(&a);
}

static void home_bar_track_text(int track, char * out, size_t size)
{
    if (!out || size == 0) return;
    out[0] = '\0';
    if (!g_tracks || track < 0 || track >= g_track_count) return;
    const shelf_audio_track_t * t = &g_tracks[track];
    const char * title = t->title[0] ? t->title : "未知曲目";
    if (t->artist[0])
        snprintf(out, size, "%s - %s", title, t->artist);
    else
        snprintf(out, size, "%s", title);
}

static bool home_bar_preview_titles(char * prev, size_t prev_size,
                                    char * next, size_t next_size,
                                    int * prev_track, int * next_track)
{
    if (!g_tracks || g_track_count <= 0) return false;
    shelf_audio_state_t st;
    memset(&st, 0, sizeof(st));
    shelf_audio_read_state(&st);
    int nid = -1, pid = -1;
    if (st.queue > 0) {
        int * queue = (int *) malloc((size_t) st.queue * sizeof(int));
        if (!queue) return false;
        int read = 0;
        int n = shelf_audio_read_queue(queue, st.queue, &read);
        if (n == st.queue && read == st.queue && st.qpos >= 0 && st.qpos < st.queue) {
            int np = (st.qpos + 1) % st.queue;
            int pp = (st.qpos - 1 + st.queue) % st.queue;
            nid = queue[np];
            pid = queue[pp];
        }
        free(queue);
    }
    if (nid < 0 || nid >= g_track_count || pid < 0 || pid >= g_track_count)
        return false;
    home_bar_track_text(pid, prev, prev_size);
    home_bar_track_text(nid, next, next_size);
    if (prev_track) *prev_track = pid;
    if (next_track) *next_track = nid;
    return true;
}

static bool home_bar_drag_begin(void)
{
    if (!g_home_bar_drag || g_home_bar_drag_mode != 0 || !home_bar_visible())
        return false;
    char prev[512], next[512];
    int prev_track = -1, next_track = -1;
    if (!home_bar_preview_titles(prev, sizeof(prev), next, sizeof(next),
                                 &prev_track, &next_track))
        return false;
    if (g_home_bar_slide_active) {
        lv_anim_delete(g_home_appbar, home_bar_slide_exec);
        home_bar_slide_finish();
    }
    lv_obj_add_flag(g_home_bar_title, LV_OBJ_FLAG_HIDDEN);
    lv_obj_add_flag(g_home_bar_title_next, LV_OBJ_FLAG_HIDDEN);
    lv_label_set_text(g_home_bar_drag_cur,
                      g_home_bar_text_cache[0] ? g_home_bar_text_cache : "音乐");
    lv_label_set_text(g_home_bar_drag_prev, prev);
    lv_label_set_text(g_home_bar_drag_next, next);
    lv_obj_set_x(g_home_bar_drag_strip, -280);
    lv_obj_remove_flag(g_home_bar_drag, LV_OBJ_FLAG_HIDDEN);
    g_home_bar_drag_mode = 1;
    g_home_bar_drag_commit = false;
    g_home_bar_drag_move_dir = 0;
    g_home_bar_drag_next_track = next_track;
    g_home_bar_drag_prev_track = prev_track;
    g_home_bar_drag_target[0] = '\0';
    g_home_bar_drag_target_track = -1;
    return true;
}

static void home_bar_drag_anim_exec(void * var, int32_t v)
{
    (void) var;
    if (g_home_bar_drag_strip) lv_obj_set_x(g_home_bar_drag_strip, v);
}

static void home_bar_drag_anim_done(lv_anim_t * a)
{
    (void) a;
    if (g_home_bar_drag_mode != 2) return;
    if (g_home_bar_drag_commit && g_home_bar_drag_target[0]) {
        if (g_home_bar_title) {
            lv_label_set_text(g_home_bar_title, g_home_bar_drag_target);
            lv_obj_set_style_translate_x(g_home_bar_title, 0, 0);
            lv_obj_remove_flag(g_home_bar_title, LV_OBJ_FLAG_HIDDEN);
        }
        if (g_home_bar_title_next)
            lv_obj_add_flag(g_home_bar_title_next, LV_OBJ_FLAG_HIDDEN);
        snprintf(g_home_bar_text_cache, sizeof(g_home_bar_text_cache), "%s",
                 g_home_bar_drag_target);
        g_home_bar_last_track = g_home_bar_drag_target_track;
    } else {
        if (g_home_bar_title) {
            lv_obj_set_style_translate_x(g_home_bar_title, 0, 0);
            lv_obj_remove_flag(g_home_bar_title, LV_OBJ_FLAG_HIDDEN);
        }
        if (g_home_bar_title_next)
            lv_obj_add_flag(g_home_bar_title_next, LV_OBJ_FLAG_HIDDEN);
    }
    if (g_home_bar_drag_strip) lv_obj_set_x(g_home_bar_drag_strip, -280);
    if (g_home_bar_drag) lv_obj_add_flag(g_home_bar_drag, LV_OBJ_FLAG_HIDDEN);
    g_home_bar_drag_mode = 0;
    g_home_bar_drag_commit = false;
    g_home_bar_drag_target[0] = '\0';
    g_home_bar_drag_target_track = -1;
}

static int home_bar_drag_apply(int dx)
{
    if (dx > 280) dx = 280 + (dx - 280) / 3;
    if (dx < -280) dx = -280 + (dx + 280) / 3;
    if (g_home_bar_drag_strip) lv_obj_set_x(g_home_bar_drag_strip, -280 + dx);
    return dx;
}

static void home_bar_drag_finish(int x, uint32_t now)
{
    if (g_home_bar_drag_mode != 1) return;
    int dx = x - g_home_bar_press_x;
    int dt = (int) (now - g_home_bar_last_t);
    int vx = 0;
    if (dt > 0) vx = (x - g_home_bar_last_x) / dt;
    int move_dir = dx < 0 ? 1 : -1;
    bool commit = abs(dx) >= 80 || (abs(dx) >= 20 && abs(vx) >= 1);
    if (abs(dx) < 20 && abs(vx) >= 1) move_dir = vx < 0 ? 1 : -1;
    g_home_bar_drag_commit = commit;
    g_home_bar_drag_move_dir = move_dir;
    if (commit) {
        if (move_dir > 0) {
            snprintf(g_home_bar_drag_target, sizeof(g_home_bar_drag_target),
                     "%s", lv_label_get_text(g_home_bar_drag_next));
            g_home_bar_drag_target_track = g_home_bar_drag_next_track;
        } else {
            snprintf(g_home_bar_drag_target, sizeof(g_home_bar_drag_target),
                     "%s", lv_label_get_text(g_home_bar_drag_prev));
            g_home_bar_drag_target_track = g_home_bar_drag_prev_track;
        }
        g_home_bar_pending_dir = move_dir;
        g_home_bar_pending_until = now + 1500;
        shelf_audio_command(move_dir > 0 ? "next" : "prev");
    } else {
        g_home_bar_drag_target[0] = '\0';
        g_home_bar_drag_target_track = -1;
    }
    int target_x = commit ? (move_dir > 0 ? -560 : 0) : -280;
    int from_x = g_home_bar_drag_strip ? (int) lv_obj_get_x(g_home_bar_drag_strip) : -280;
    g_home_bar_drag_mode = 2;
    g_home_bar_gesture_used = true;
    lv_anim_delete(g_home_bar_drag_strip, home_bar_drag_anim_exec);
    lv_anim_t a;
    lv_anim_init(&a);
    lv_anim_set_var(&a, g_home_bar_drag_strip);
    lv_anim_set_values(&a, from_x, target_x);
    lv_anim_set_time(&a, commit ? 230 : 170);
    lv_anim_set_path_cb(&a, lv_anim_path_ease_out);
    lv_anim_set_exec_cb(&a, home_bar_drag_anim_exec);
    lv_anim_set_completed_cb(&a, home_bar_drag_anim_done);
    lv_anim_start(&a);
}

static void home_bar_drag_restore_now(void)
{
    if (g_home_bar_drag_mode == 1) {
        lv_anim_delete(g_home_bar_drag_strip, home_bar_drag_anim_exec);
        if (g_home_bar_title) {
            lv_obj_set_style_translate_x(g_home_bar_title, 0, 0);
            lv_obj_remove_flag(g_home_bar_title, LV_OBJ_FLAG_HIDDEN);
        }
        if (g_home_bar_title_next)
            lv_obj_add_flag(g_home_bar_title_next, LV_OBJ_FLAG_HIDDEN);
        if (g_home_bar_drag_strip) lv_obj_set_x(g_home_bar_drag_strip, -280);
        if (g_home_bar_drag)
            lv_obj_add_flag(g_home_bar_drag, LV_OBJ_FLAG_HIDDEN);
        g_home_bar_drag_mode = 0;
        g_home_bar_drag_commit = false;
        g_home_bar_drag_target[0] = '\0';
        g_home_bar_drag_target_track = -1;
    }
}

static void home_bar_pressing_cb(lv_event_t * e)
{
    if (lv_event_get_target(e) != g_home_appbar) return;
    if (g_home_bar_drag_mode == 2) return;
    lv_indev_t * indev = lv_indev_active();
    if (!indev) return;
    lv_point_t pt;
    lv_indev_get_point(indev, &pt);
    int x = (int) pt.x, y = (int) pt.y;
    int dx = x - g_home_bar_press_x;
    int dy = y - g_home_bar_press_y;
    if (!g_home_bar_horizontal && !g_home_bar_vertical) {
        if (abs(dx) > 14 && abs(dx) > abs(dy) + 4) {
            g_home_bar_horizontal = true;
            home_bar_drag_begin();
        } else if (abs(dy) > 14 && abs(dy) > abs(dx) + 4) {
            g_home_bar_vertical = true;
        }
    }
    if (g_home_bar_horizontal && g_home_bar_drag_mode == 1)
        home_bar_drag_apply(dx);
    g_home_bar_prev_x = g_home_bar_last_x;
    g_home_bar_prev_t = g_home_bar_last_t;
    g_home_bar_last_x = x;
    g_home_bar_last_t = lv_tick_get();
}

static void home_bar_released_cb(lv_event_t * e)
{
    if (lv_event_get_target(e) != g_home_appbar) return;
    if (g_home_bar_drag_mode == 2) {
        g_home_bar_horizontal = false;
        g_home_bar_vertical = false;
        return;
    }
    lv_indev_t * indev = lv_indev_active();
    lv_point_t pt = { g_home_bar_press_x, g_home_bar_press_y };
    if (indev) lv_indev_get_point(indev, &pt);
    uint32_t now = lv_tick_get();
    if (g_home_bar_drag_mode == 1) {
        home_bar_drag_finish((int) pt.x, now);
    } else if (g_home_bar_vertical) {
        int dy = (int) pt.y - g_home_bar_press_y;
        if (abs(dy) >= 60) {
            shelf_ui_app_gesture(dy < 0 ? LV_DIR_TOP : LV_DIR_BOTTOM);
            g_home_bar_gesture_used = true;
        }
    } else if (g_home_bar_horizontal) {
        int dx = (int) pt.x - g_home_bar_press_x;
        if (abs(dx) >= 20) g_home_bar_gesture_used = true;
    }
    g_home_bar_horizontal = false;
    g_home_bar_vertical = false;
}

static void home_bar_lost_cb(lv_event_t * e)
{
    if (lv_event_get_target(e) != g_home_appbar) return;
    home_bar_drag_restore_now();
    g_home_bar_horizontal = false;
    g_home_bar_vertical = false;
}

static void home_bar_update(const shelf_audio_state_t * st)
{
    if (!g_home_bar_title || !g_home_bar_title_next) return;
    if (g_home_bar_drag_mode) return;
    if (!g_home_bar_slide_active) {
        if (lv_obj_has_flag(g_home_bar_title, LV_OBJ_FLAG_HIDDEN))
            lv_obj_remove_flag(g_home_bar_title, LV_OBJ_FLAG_HIDDEN);
        if (!lv_obj_has_flag(g_home_bar_title_next, LV_OBJ_FLAG_HIDDEN))
            lv_obj_add_flag(g_home_bar_title_next, LV_OBJ_FLAG_HIDDEN);
    }
    if (g_home_bar_drag && !lv_obj_has_flag(g_home_bar_drag, LV_OBJ_FLAG_HIDDEN))
        lv_obj_add_flag(g_home_bar_drag, LV_OBJ_FLAG_HIDDEN);
    char text[512] = "音乐";
    int track = -1;
    if (st && st->queue > 0) {
        const char * title = st->title[0] ? st->title : NULL;
        const char * artist = st->artist[0] ? st->artist : NULL;
        if (st->track >= 0 && st->track < g_track_count && g_tracks) {
            if (!title) title = g_tracks[st->track].title;
            if (!artist) artist = g_tracks[st->track].artist;
            track = st->track;
        }
        if (title && title[0]) {
            if (artist && artist[0])
                snprintf(text, sizeof(text), "%s - %s", title, artist);
            else
                snprintf(text, sizeof(text), "%s", title);
        }
    }
    if (g_home_bar_pending_dir && lv_tick_get() > g_home_bar_pending_until)
        g_home_bar_pending_dir = 0;
    int dir = g_home_bar_pending_dir;
    if (!dir) {
        if (track >= 0 && g_home_bar_last_track >= 0 &&
            track != g_home_bar_last_track)
            dir = track > g_home_bar_last_track ? 1 : -1;
        else
            dir = 1;
    }
    if (strcmp(text, g_home_bar_text_cache) != 0) {
        home_bar_set_title(text, dir);
        g_home_bar_pending_dir = 0;
    }
    g_home_bar_last_track = track;
}

static void home_update_hero(const shelf_audio_state_t * st, bool have_track)
{
    home_bar_update(st);
    if (g_home_hero_heading) {
        const char * heading = (st && st->played) ? "正在播放" : "上一次播放";
        set_label_if_changed(g_home_hero_heading, g_home_hero_heading_cache,
                             sizeof(g_home_hero_heading_cache), heading);
    }
    if (!g_home_hero || !g_home_hero_title || !g_home_hero_artist) return;
    const char * title = "暂无播放";
    const char * artist = "从曲库选择音乐";
    if (have_track && st) {
        title = st->title[0] ? st->title : "未知曲目";
        if (st->track >= 0 && st->track < g_track_count && g_tracks) {
            const shelf_audio_track_t * t = &g_tracks[st->track];
            artist = t->artist[0] ? t->artist : "未知艺术家";
        } else {
            artist = "未知艺术家";
        }
    }
    int id = have_track && st ? st->track : -1;
    bool playing = id >= 0 && st->state == SHELF_AUDIO_PLAYING;
    if (id != g_home_current || playing != g_home_playing ||
        strcmp(title, g_home_title_cache)) {
        snprintf(g_home_title_cache, sizeof(g_home_title_cache), "%s", title);
        g_home_current = id;
        g_home_playing = playing;
        lv_label_set_text(g_home_hero_title, title);
        lv_label_set_text(g_home_hero_artist, artist);
        shelf_icon_set(g_home_hero_play_icon, playing ? "pause_fill" : "play_arrow_fill");
        shelf_icon_set(g_home_bar_play, playing ? "pause_fill" : "play_arrow");
        bool liked = false;
        if (id >= 0 && g_tracks[id].artist[0]) {
            char name[SHELF_ARTIST_NAME_MAX];
            singer_name(id, name);
            liked = artist_favorite(name, false);
        }
        shelf_icon_set(g_home_like, liked ? "thumb_up_fill" : "thumb_up");
        lv_obj_set_style_opa(g_home_like, id < 0 || !g_tracks[id].artist[0] ? LV_OPA_50 : LV_OPA_COVER, 0);
        uint32_t c1 = name_color(title, 7);
        lv_obj_set_style_bg_color(g_home_hero, lv_color_hex(c1), 0);
        lv_obj_set_style_bg_grad_color(g_home_hero, lv_color_hex(mix_color(c1, 0x0B0D12, 65)), 0);
    }
    bool shuffled = st && !strcmp(st->mode, "shuffle");
    lv_obj_set_style_bg_opa(lv_obj_get_parent(g_home_shuffle), shuffled ? 72 : 0, 0);

    if (g_home_hero_img) {
        char key[1024];
        key[0] = '\0';
        if (g_cover_valid)
            snprintf(key, sizeof(key), "%d|%s", g_cover_pixels_mode ? 1 : 0,
                     g_cover_pixels_mode ? g_cover_track : g_cover_path_src);
        if (strcmp(key, g_home_hero_cover_key) != 0) {
            if (key[0]) {
                if (g_cover_pixels_mode) {
                    lv_image_set_src(g_home_hero_img, &g_cover_dsc);
                } else {
                    snprintf(g_home_hero_cover_src, sizeof(g_home_hero_cover_src),
                             "S:%s", g_cover_path_src);
                    lv_image_set_src(g_home_hero_img, g_home_hero_cover_src);
                }
                lv_obj_remove_flag(g_home_hero_img, LV_OBJ_FLAG_HIDDEN);
            } else {
                lv_obj_add_flag(g_home_hero_img, LV_OBJ_FLAG_HIDDEN);
            }
            snprintf(g_home_hero_cover_key, sizeof(g_home_hero_cover_key), "%s", key);
        }
    }

    if (g_home_hero_progress) {
        uint64_t dur = have_track && st ? st->duration_ms : 0;
        int w = dur ? (int) ((st->position_ms * HOME_HERO_PROGRESS_W) / dur) : 0;
        if (w < 0) w = 0;
        if (w > HOME_HERO_PROGRESS_W) w = HOME_HERO_PROGRESS_W;
        lv_obj_set_width(g_home_hero_progress, w);
        lv_obj_set_x(g_home_thumb, w * (HOME_HERO_PROGRESS_W - 5) / HOME_HERO_PROGRESS_W);
    }
}

static void home_appbar_anim_cb(void * var, int32_t v)
{
    if (var) lv_obj_set_y((lv_obj_t *) var, v);
}

static void home_appbar_set(bool show)
{
    if (!g_home_appbar || g_home_appbar_shown == show) return;
    g_home_appbar_shown = show;
    int from = lv_obj_get_y(g_home_appbar);
    int to = show ? 24 : -72;
    lv_anim_delete(g_home_appbar, home_appbar_anim_cb);
    lv_anim_t a;
    lv_anim_init(&a);
    lv_anim_set_var(&a, g_home_appbar);
    lv_anim_set_values(&a, from, to);
    lv_anim_set_time(&a, 190);
    lv_anim_set_path_cb(&a, show ? lv_anim_path_ease_out : lv_anim_path_ease_in);
    lv_anim_set_exec_cb(&a, home_appbar_anim_cb);
    lv_anim_start(&a);
    shelf_log("music UI: home appbar %s", show ? "show" : "hide");
}

static void home_light_scroll_cb(lv_event_t * e)
{
    if (lv_event_get_code(e) != LV_EVENT_SCROLL) return;
    if (!g_home_scroll || !g_home_appbar) return;
    int sy = (int) lv_obj_get_scroll_y(g_home_scroll);
    if (sy < 0) sy = 0;
    if (!g_home_appbar_shown && sy >= 120) home_appbar_set(true);
    else if (g_home_appbar_shown && sy <= 60) home_appbar_set(false);
}

static void show_home_page(void)
{
    if (!g_home_page) return;
    /* Keep the shell home indicator above both full-screen pages. */
    if (browse.tab != NAV_MUSIC) browse_select(NAV_MUSIC);
    if (g_list_page) lv_obj_add_flag(g_list_page, LV_OBJ_FLAG_HIDDEN);
    lv_obj_remove_flag(g_home_page, LV_OBJ_FLAG_HIDDEN);
    if (g_wps_root) lv_obj_move_foreground(g_wps_root);
    if (g_queue_sheet) lv_obj_move_foreground(g_queue_sheet);
    shelf_log("music UI: home");
}

static void show_list_page(void)
{
    if (g_list_page) lv_obj_remove_flag(g_list_page, LV_OBJ_FLAG_HIDDEN);
    if (g_home_page) lv_obj_add_flag(g_home_page, LV_OBJ_FLAG_HIDDEN);
    if (g_wps_root) lv_obj_move_foreground(g_wps_root);
    if (g_queue_sheet) lv_obj_move_foreground(g_queue_sheet);
    shelf_log("music UI: list");
}

static void list_home_cb(lv_event_t * e)
{
    (void) e;
    show_home_page();
}

static void home_library_cb(lv_event_t * e)
{
    lv_event_stop_bubbling(e);
    show_list_page();
}

static void open_wps_cb(lv_event_t * e)
{
    lv_event_stop_bubbling(e);
    open_wps();
}

/* ---------------- WPS ---------------- */

typedef struct {
    int sx, sy, sw, sh;
    int ex, ey, ew, eh;
} wps_rect_anim_t;

static wps_rect_anim_t g_wps_rect;
static int g_wps_press_y;
static bool g_wps_dragging;
static int g_wps_drag_dy;

static void wps_cover_resize_inner(int w, int h)
{
    if (g_wps_cover_img) {
        lv_obj_set_pos(g_wps_cover_img, 0, 0);
        lv_obj_set_size(g_wps_cover_img, w, h);
        lv_image_set_scale(g_wps_cover_img, 256);
        lv_image_set_inner_align(g_wps_cover_img, LV_IMAGE_ALIGN_COVER);
    }
    if (g_wps_cover_art) lv_obj_set_size(g_wps_cover_art, w, h);
    if (g_wps_cover_art_label) lv_obj_center(g_wps_cover_art_label);
}

static void wps_cover_anim_exec(void * var, int32_t v)
{
    lv_obj_t * obj = (lv_obj_t *) var;
    int x = g_wps_rect.sx + (g_wps_rect.ex - g_wps_rect.sx) * v / 1000;
    int y = g_wps_rect.sy + (g_wps_rect.ey - g_wps_rect.sy) * v / 1000;
    int w = g_wps_rect.sw + (g_wps_rect.ew - g_wps_rect.sw) * v / 1000;
    int h = g_wps_rect.sh + (g_wps_rect.eh - g_wps_rect.sh) * v / 1000;
    lv_obj_set_pos(obj, x, y);
    lv_obj_set_size(obj, w, h);
    wps_cover_resize_inner(w, h);
}

static void wps_cover_target(bool lyrics, int * x, int * y, int * w, int * h)
{
    if (lyrics) {
        *x = 24; *y = 86; *w = 92; *h = 92;
        return;
    }
    if (g_wps_layout == 1) {
        *x = 70; *y = 126; *w = 340; *h = 340;
    } else if (g_wps_layout == 2) {
        *x = 150; *y = 140; *w = 180; *h = 180;
    } else {
        *x = 90; *y = 140; *w = 300; *h = 300;
    }
}

static void wps_cover_move(int x, int y, int w, int h, bool animate)
{
    if (!g_wps_cover) return;
    lv_anim_delete(g_wps_cover, wps_cover_anim_exec);
    g_wps_rect.sx = lv_obj_get_x(g_wps_cover);
    g_wps_rect.sy = lv_obj_get_y(g_wps_cover);
    g_wps_rect.sw = lv_obj_get_width(g_wps_cover);
    g_wps_rect.sh = lv_obj_get_height(g_wps_cover);
    g_wps_rect.ex = x; g_wps_rect.ey = y;
    g_wps_rect.ew = w; g_wps_rect.eh = h;
    if (!animate) {
        lv_obj_set_pos(g_wps_cover, x, y);
        lv_obj_set_size(g_wps_cover, w, h);
        wps_cover_resize_inner(w, h);
        return;
    }
    lv_anim_t a;
    lv_anim_init(&a);
    lv_anim_set_var(&a, g_wps_cover);
    lv_anim_set_values(&a, 0, 1000);
    lv_anim_set_duration(&a, 220);
    lv_anim_set_path_cb(&a, lv_anim_path_ease_out);
    lv_anim_set_exec_cb(&a, wps_cover_anim_exec);
    lv_anim_start(&a);
}

static void wps_sync_cover(void)
{
    if (!g_wps_cover_img) return;
    if (g_cover_valid && g_cover_track[0]) {
        if (g_cover_pixels_mode) {
            lv_image_set_src(g_wps_cover_img, &g_cover_dsc);
            wps_cover_resize_inner(lv_obj_get_width(g_wps_cover), lv_obj_get_height(g_wps_cover));
        } else if (g_cover_path_src[0]) {
            char src[920];
            snprintf(src, sizeof(src), "S:%s", g_cover_path_src);
            lv_image_set_src(g_wps_cover_img, src);
            wps_cover_resize_inner(lv_obj_get_width(g_wps_cover), lv_obj_get_height(g_wps_cover));
        }
        lv_obj_clear_flag(g_wps_cover_img, LV_OBJ_FLAG_HIDDEN);
        if (g_wps_cover_art_label) lv_obj_add_flag(g_wps_cover_art_label, LV_OBJ_FLAG_HIDDEN);
    } else {
        lv_obj_add_flag(g_wps_cover_img, LV_OBJ_FLAG_HIDDEN);
        if (g_wps_cover_art_label) lv_obj_remove_flag(g_wps_cover_art_label, LV_OBJ_FLAG_HIDDEN);
    }
}

static void wps_apply_layout(void)
{
    if (!g_wps_root) return;
    uint32_t bg1 = 0x16171C, bg2 = 0x050507, art1 = 0x4A7BF7, art2 = 0x1D2E63;
    if (g_wps_layout == 1) {
        bg1 = 0x1D1533; bg2 = 0x07040E;
        art1 = 0xA35BD6; art2 = 0x2B1B4A;
    } else if (g_wps_layout == 2) {
        bg1 = 0x10151A; bg2 = 0x050708;
        art1 = 0x2FA37E; art2 = 0x11332A;
    }
    lv_obj_set_style_bg_color(g_wps_root, lv_color_hex(bg1), 0);
    lv_obj_set_style_bg_grad_color(g_wps_root, lv_color_hex(bg2), 0);
    lv_obj_set_style_bg_grad_dir(g_wps_root, LV_GRAD_DIR_VER, 0);
    if (g_wps_cover_art) {
        lv_obj_set_style_bg_color(g_wps_cover_art, lv_color_hex(art1), 0);
        lv_obj_set_style_bg_grad_color(g_wps_cover_art, lv_color_hex(art2), 0);
    }
    int x, y, w, h;
    wps_cover_target(g_wps_lyrics_mode, &x, &y, &w, &h);
    wps_cover_move(x, y, w, h, false);
    if (g_wps_lyrics_mode) {
        lv_obj_set_pos(g_wps_title, 132, 92);
        lv_obj_set_size(g_wps_title, 324, 30);
        lv_obj_set_style_text_align(g_wps_title, LV_TEXT_ALIGN_LEFT, 0);
        set_font(g_wps_title, g_font_18 ? g_font_18 : g_font_14);
        lv_obj_set_pos(g_wps_artist, 132, 128);
        lv_obj_set_size(g_wps_artist, 324, 20);
        lv_obj_set_style_text_align(g_wps_artist, LV_TEXT_ALIGN_LEFT, 0);
    } else {
        int ty = g_wps_layout == 1 ? 486 : (g_wps_layout == 2 ? 344 : 468);
        lv_obj_set_pos(g_wps_title, 30, ty);
        lv_obj_set_size(g_wps_title, 420, 40);
        lv_obj_set_style_text_align(g_wps_title, LV_TEXT_ALIGN_CENTER, 0);
        set_font(g_wps_title, g_font_30);
        lv_obj_set_pos(g_wps_artist, 30, ty + 42);
        lv_obj_set_size(g_wps_artist, 420, 22);
        lv_obj_set_style_text_align(g_wps_artist, LV_TEXT_ALIGN_CENTER, 0);
    }
}

static void wps_set_lyrics_mode(bool lyrics, bool animate)
{
    if (!g_wps_root) return;
    if (lyrics && g_wps_xml_mode && g_wps_xml && !shelf_wps_xml_lyrics_enabled(g_wps_xml))
        return;
    g_wps_lyrics_mode = lyrics;
    if (g_wps_xml_mode && g_wps_xml) {
        shelf_wps_xml_set_lyrics(g_wps_xml, lyrics, animate);
        return;
    }
    if (g_wps_lyrics_panel) {
        lv_obj_set_style_opa(g_wps_lyrics_panel, LV_OPA_COVER, 0);
        if (lyrics) {
            lv_obj_remove_flag(g_wps_lyrics_panel, LV_OBJ_FLAG_HIDDEN);
            lv_obj_move_foreground(g_wps_cover);
        } else {
            lv_obj_add_flag(g_wps_lyrics_panel, LV_OBJ_FLAG_HIDDEN);
        }
    }
    wps_apply_layout();
    if (g_wps_cover_img && !g_cover_valid)
        lv_obj_add_flag(g_wps_cover_img, LV_OBJ_FLAG_HIDDEN);
}

static void wps_cover_clicked_cb(lv_event_t * e)
{
    lv_event_stop_bubbling(e);
    if (g_wps_dragging && (g_wps_drag_dy > 40 || g_wps_drag_dy < -40)) return;
    wps_set_lyrics_mode(!g_wps_lyrics_mode, true);
}

static void wps_xml_cover_cb(void * user)
{
    (void) user;
    wps_set_lyrics_mode(!g_wps_lyrics_mode, true);
}

static void wps_xml_play_cb(void * user)
{
    (void) user;
    play_clicked_cb(NULL);
}

static void wps_xml_prev_cb(void * user)
{
    (void) user;
    prev_clicked_cb(NULL);
}

static void wps_xml_next_cb(void * user)
{
    (void) user;
    next_clicked_cb(NULL);
}

static void wps_xml_seek_cb(void * user, uint64_t ms)
{
    (void) user;
    shelf_audio_command("seek %llu", (unsigned long long) ms);
}

static void wps_xml_order_cb(void * user)
{
    (void) user;
    mode_clicked_cb(NULL);
}

static void wps_xml_more_cb(void * user)
{
    (void) user;
    queue_open();
}

static void wps_xml_dismiss_cb(void * user)
{
    (void) user;
    close_wps();
}

static const shelf_wps_xml_ops_t g_wps_xml_ops = {
    .cover_clicked = wps_xml_cover_cb,
    .play = wps_xml_play_cb,
    .prev = wps_xml_prev_cb,
    .next = wps_xml_next_cb,
    .seek = wps_xml_seek_cb,
    .order = wps_xml_order_cb,
    .more = wps_xml_more_cb,
    .dismiss = wps_xml_dismiss_cb,
    .user = NULL,
};

static void wps_gesture_cb(lv_event_t * e)
{
    lv_indev_t * indev = lv_event_get_indev(e);
    if (!indev) return;
    lv_dir_t dir = lv_indev_get_gesture_dir(indev);
    if (dir == LV_DIR_LEFT) {
        maybe_restore_last_queue();
        shelf_audio_command("next");
    } else if (dir == LV_DIR_RIGHT) {
        maybe_restore_last_queue();
        shelf_audio_command("prev");
    }
}

static void wps_press_cb(lv_event_t * e)
{
    lv_event_code_t code = lv_event_get_code(e);
    if (code == LV_EVENT_PRESSED) {
        lv_indev_t * indev = lv_indev_active();
        if (!indev) return;
        lv_point_t p;
        lv_indev_get_point(indev, &p);
        g_wps_press_y = (int) p.y;
        g_wps_dragging = true;
        g_wps_drag_dy = 0;
        return;
    }
    if (!g_wps_dragging) return;
    if (code == LV_EVENT_PRESSING) {
        lv_indev_t * indev = lv_indev_active();
        if (!indev) return;
        lv_point_t p;
        lv_indev_get_point(indev, &p);
        int dy = (int) p.y - g_wps_press_y;
        g_wps_drag_dy = dy;
        int tx, ty, tw, th;
        if (!g_wps_lyrics_mode && dy < 0) {
            wps_cover_target(false, &tx, &ty, &tw, &th);
            int off = dy / 4;
            if (off < -42) off = -42;
            lv_obj_set_y(g_wps_cover, ty + off);
            if (g_wps_lyrics_panel) {
                if (-dy > 30) {
                    lv_obj_remove_flag(g_wps_lyrics_panel, LV_OBJ_FLAG_HIDDEN);
                    lv_obj_set_style_opa(g_wps_lyrics_panel,
                                         (lv_opa_t) (-dy * 2 > 220 ? 220 : -dy * 2), 0);
                }
            }
        } else if (g_wps_lyrics_mode && dy > 0) {
            wps_cover_target(true, &tx, &ty, &tw, &th);
            int off = dy / 5;
            if (off > 26) off = 26;
            lv_obj_set_pos(g_wps_cover, tx + off, ty);
        }
    } else if (code == LV_EVENT_RELEASED || code == LV_EVENT_PRESS_LOST) {
        int dy = g_wps_drag_dy;
        g_wps_dragging = false;
        if (!g_wps_lyrics_mode && dy < -64) {
            wps_set_lyrics_mode(true, true);
        } else if (g_wps_lyrics_mode && dy > 64) {
            wps_set_lyrics_mode(false, true);
        } else {
            wps_cover_target(g_wps_lyrics_mode, &g_wps_rect.ex, &g_wps_rect.ey,
                             &g_wps_rect.ew, &g_wps_rect.eh);
            int x, y, w, h;
            wps_cover_target(g_wps_lyrics_mode, &x, &y, &w, &h);
            wps_cover_move(x, y, w, h, true);
            if (!g_wps_lyrics_mode && g_wps_lyrics_panel) {
                lv_obj_set_style_opa(g_wps_lyrics_panel, LV_OPA_COVER, 0);
                lv_obj_add_flag(g_wps_lyrics_panel, LV_OBJ_FLAG_HIDDEN);
            }
        }
        g_wps_drag_dy = 0;
    }
}

static void wps_close_cb(lv_event_t * e)
{
    lv_event_stop_bubbling(e);
    close_wps();
}

static void wps_build(void)
{
    if (g_wps_root) return;
    const char * xml_sel = shelf_wps_xml_selected();
    if (xml_sel && xml_sel[0]) {
        g_wps_xml = shelf_wps_xml_create(g_parent_page, xml_sel, &g_wps_xml_ops);
        if (g_wps_xml) {
            g_wps_root = shelf_wps_xml_root(g_wps_xml);
            g_wps_xml_mode = true;
            snprintf(g_wps_xml_path, sizeof(g_wps_xml_path), "%s", xml_sel);
            if (g_wps_root) {
                lv_obj_add_flag(g_wps_root, LV_OBJ_FLAG_HIDDEN);
                shelf_log("music UI: WPS XML %s", xml_sel);
                return;
            }
            shelf_wps_xml_destroy(g_wps_xml);
            g_wps_xml = NULL;
        }
        shelf_log("music UI: XML layout failed, fallback to built-in (%s)", xml_sel);
    }
    g_wps_xml_mode = false;
    g_wps_xml_path[0] = '\0';
    g_wps_lyrics_start = -1;
    g_wps_lyrics_active = -2;
    g_wps_lyrics_track_key[0] = '\0';
    g_wps_root = ui_obj(g_parent_page, 0, 0, SHELF_W, SHELF_H);
    lv_obj_add_flag(g_wps_root, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(g_wps_root, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_set_style_bg_color(g_wps_root, lv_color_hex(0x16171C), 0);
    lv_obj_set_style_bg_grad_color(g_wps_root, lv_color_hex(0x050507), 0);
    lv_obj_set_style_bg_grad_dir(g_wps_root, LV_GRAD_DIR_VER, 0);
    lv_obj_set_style_bg_opa(g_wps_root, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(g_wps_root, 0, 0);
    lv_obj_add_event_cb(g_wps_root, wps_press_cb, LV_EVENT_PRESSED, NULL);
    lv_obj_add_event_cb(g_wps_root, wps_press_cb, LV_EVENT_PRESSING, NULL);
    lv_obj_add_event_cb(g_wps_root, wps_press_cb, LV_EVENT_RELEASED, NULL);
    lv_obj_add_event_cb(g_wps_root, wps_press_cb, LV_EVENT_PRESS_LOST, NULL);
    lv_obj_add_event_cb(g_wps_root, wps_gesture_cb, LV_EVENT_GESTURE, NULL);

    g_wps_back_btn = ui_obj(g_wps_root, 16, 28, 48, 48);
    lv_obj_add_flag(g_wps_back_btn, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(g_wps_back_btn, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_set_style_bg_color(g_wps_back_btn, lv_color_white(), 0);
    lv_obj_set_style_bg_opa(g_wps_back_btn, 14, 0);
    lv_obj_set_style_bg_opa(g_wps_back_btn, 26, LV_PART_MAIN | LV_STATE_PRESSED);
    lv_obj_set_style_radius(g_wps_back_btn, 24, 0);
    lv_obj_add_event_cb(g_wps_back_btn, wps_close_cb, LV_EVENT_SHORT_CLICKED, NULL);
    shelf_icon_create(g_wps_back_btn, "expand_more", 12, 12, 24);

    lv_obj_t * heading = lv_label_create(g_wps_root);
    lv_label_set_text(heading, "正在播放");
    set_font(heading, g_font_14);
    lv_obj_set_style_text_color(heading, lv_color_hex(0xAEB7C8), 0);
    lv_obj_set_pos(heading, 116, 44);

    g_wps_queue_btn = ui_obj(g_wps_root, 412, 28, 48, 48);
    lv_obj_add_flag(g_wps_queue_btn, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(g_wps_queue_btn, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_set_style_bg_color(g_wps_queue_btn, lv_color_white(), 0);
    lv_obj_set_style_bg_opa(g_wps_queue_btn, 14, 0);
    lv_obj_set_style_bg_opa(g_wps_queue_btn, 26, LV_PART_MAIN | LV_STATE_PRESSED);
    lv_obj_set_style_radius(g_wps_queue_btn, 24, 0);
    lv_obj_add_event_cb(g_wps_queue_btn, queue_open_cb, LV_EVENT_SHORT_CLICKED, NULL);
    shelf_icon_create(g_wps_queue_btn, "queue_music", 12, 12, 24);

    g_wps_cover = ui_obj(g_wps_root, 90, 140, 300, 300);
    lv_obj_add_flag(g_wps_cover, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(g_wps_cover, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_set_style_radius(g_wps_cover, 28, 0);
    lv_obj_set_style_clip_corner(g_wps_cover, true, 0);
    lv_obj_set_style_bg_opa(g_wps_cover, LV_OPA_TRANSP, 0);
    lv_obj_add_event_cb(g_wps_cover, wps_cover_clicked_cb, LV_EVENT_SHORT_CLICKED, NULL);

    g_wps_cover_art = ui_obj(g_wps_cover, 0, 0, 300, 300);
    lv_obj_clear_flag(g_wps_cover_art, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_radius(g_wps_cover_art, 28, 0);
    lv_obj_set_style_bg_color(g_wps_cover_art, lv_color_hex(0x4A7BF7), 0);
    lv_obj_set_style_bg_grad_color(g_wps_cover_art, lv_color_hex(0x1D2E63), 0);
    lv_obj_set_style_bg_grad_dir(g_wps_cover_art, LV_GRAD_DIR_VER, 0);
    lv_obj_set_style_bg_opa(g_wps_cover_art, LV_OPA_COVER, 0);
    g_wps_cover_art_label = lv_label_create(g_wps_cover_art);
    lv_label_set_text(g_wps_cover_art_label, "♪");
    set_font(g_wps_cover_art_label, g_font_40 ? g_font_40 : g_font_30);
    lv_obj_set_style_text_color(g_wps_cover_art_label, lv_color_white(), 0);
    lv_obj_center(g_wps_cover_art_label);

    g_wps_cover_img = lv_image_create(g_wps_cover);
    lv_obj_set_pos(g_wps_cover_img, 0, 0);
    lv_obj_set_size(g_wps_cover_img, 300, 300);
    lv_obj_clear_flag(g_wps_cover_img, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_flag(g_wps_cover_img, LV_OBJ_FLAG_HIDDEN);

    g_wps_title = lv_label_create(g_wps_root);
    lv_label_set_text(g_wps_title, "未播放");
    set_font(g_wps_title, g_font_30);
    lv_label_set_long_mode(g_wps_title, LV_LABEL_LONG_MODE_DOTS);
    lv_obj_set_style_text_color(g_wps_title, lv_color_white(), 0);
    lv_obj_set_style_text_align(g_wps_title, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_pos(g_wps_title, 30, 468);
    lv_obj_set_size(g_wps_title, 420, 40);

    g_wps_artist = lv_label_create(g_wps_root);
    lv_label_set_text(g_wps_artist, "Shelf 音乐");
    set_font(g_wps_artist, g_font_14);
    lv_label_set_long_mode(g_wps_artist, LV_LABEL_LONG_MODE_DOTS);
    lv_obj_set_style_text_color(g_wps_artist, lv_color_hex(0xA9B2C2), 0);
    lv_obj_set_style_text_align(g_wps_artist, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_pos(g_wps_artist, 30, 510);
    lv_obj_set_size(g_wps_artist, 420, 22);

    g_wps_lyrics_panel = ui_obj(g_wps_root, 24, 184, 432, 356);
    lv_obj_set_style_bg_color(g_wps_lyrics_panel, lv_color_white(), 0);
    lv_obj_set_style_bg_opa(g_wps_lyrics_panel, 5, 0);
    lv_obj_set_style_radius(g_wps_lyrics_panel, 22, 0);
    lv_obj_add_flag(g_wps_lyrics_panel, LV_OBJ_FLAG_HIDDEN);
    for (int i = 0; i < LYRIC_SLOTS; i++) {
        lv_obj_t * lbl = lv_label_create(g_wps_lyrics_panel);
        lv_label_set_text(lbl, "");
        set_font(lbl, g_font_14);
        lv_label_set_long_mode(lbl, LV_LABEL_LONG_MODE_DOTS);
        lv_obj_set_style_text_align(lbl, LV_TEXT_ALIGN_CENTER, 0);
        lv_obj_set_style_text_color(lbl, lv_color_hex(0x9AA6B8), 0);
        lv_obj_set_pos(lbl, 12, 6 + i * 48);
        lv_obj_set_size(lbl, 408, 34);
        lv_obj_add_flag(lbl, LV_OBJ_FLAG_HIDDEN);
        g_wps_lyrics_labels[i] = lbl;
    }
    g_wps_lyrics_msg = lv_label_create(g_wps_lyrics_panel);
    lv_label_set_text(g_wps_lyrics_msg, "暂无歌词");
    set_font(g_wps_lyrics_msg, g_font_14);
    lv_obj_set_style_text_align(g_wps_lyrics_msg, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_style_text_color(g_wps_lyrics_msg, lv_color_hex(0xB9C2D2), 0);
    lv_obj_set_pos(g_wps_lyrics_msg, 20, 140);
    lv_obj_set_size(g_wps_lyrics_msg, 392, 70);

    lv_obj_t * ptrack = ui_obj(g_wps_root, 48, 590, 384, 4);
    lv_obj_clear_flag(ptrack, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_bg_color(ptrack, lv_color_white(), 0);
    lv_obj_set_style_bg_opa(ptrack, 28, 0);
    lv_obj_set_style_radius(ptrack, 2, 0);
    g_wps_progress_fill = ui_obj(ptrack, 0, 0, 0, 4);
    lv_obj_clear_flag(g_wps_progress_fill, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_bg_color(g_wps_progress_fill, lv_color_white(), 0);
    lv_obj_set_style_bg_opa(g_wps_progress_fill, 230, 0);
    lv_obj_set_style_radius(g_wps_progress_fill, 2, 0);

    g_wps_elapsed = lv_label_create(g_wps_root);
    lv_label_set_text(g_wps_elapsed, "--:--");
    set_font(g_wps_elapsed, g_font_12);
    lv_obj_set_style_text_color(g_wps_elapsed, lv_color_hex(0xA9B2C2), 0);
    lv_obj_set_pos(g_wps_elapsed, 46, 604);

    g_wps_total = lv_label_create(g_wps_root);
    lv_label_set_text(g_wps_total, "--:--");
    set_font(g_wps_total, g_font_12);
    lv_obj_set_style_text_color(g_wps_total, lv_color_hex(0xA9B2C2), 0);
    lv_obj_set_style_text_align(g_wps_total, LV_TEXT_ALIGN_RIGHT, 0);
    lv_obj_set_pos(g_wps_total, 354, 604);
    lv_obj_set_size(g_wps_total, 80, 18);

    lv_obj_t * prev = ui_obj(g_wps_root, 112, 642, 72, 62);
    lv_obj_add_flag(prev, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(prev, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_set_style_bg_color(prev, lv_color_white(), 0);
    lv_obj_set_style_bg_opa(prev, 12, 0);
    lv_obj_set_style_bg_opa(prev, 30, LV_PART_MAIN | LV_STATE_PRESSED);
    lv_obj_set_style_radius(prev, 22, 0);
    lv_obj_add_event_cb(prev, prev_clicked_cb, LV_EVENT_SHORT_CLICKED, NULL);
    shelf_icon_create(prev, "skip_previous_fill", 20, 15, 32);

    lv_obj_t * play = ui_obj(g_wps_root, 202, 638, 76, 70);
    lv_obj_add_flag(play, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(play, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_set_style_bg_color(play, lv_color_white(), 0);
    lv_obj_set_style_bg_opa(play, 240, 0);
    lv_obj_set_style_bg_opa(play, 195, LV_PART_MAIN | LV_STATE_PRESSED);
    lv_obj_set_style_radius(play, 35, 0);
    lv_obj_add_event_cb(play, play_clicked_cb, LV_EVENT_SHORT_CLICKED, NULL);
    g_wps_play_icon = shelf_icon_create(play, "play_arrow_fill", 14, 11, 48);
    lv_obj_set_style_image_recolor(g_wps_play_icon, lv_color_hex(0x0B1220), 0);
    lv_obj_set_style_image_recolor_opa(g_wps_play_icon, LV_OPA_COVER, 0);

    lv_obj_t * next = ui_obj(g_wps_root, 296, 642, 72, 62);
    lv_obj_add_flag(next, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(next, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_set_style_bg_color(next, lv_color_white(), 0);
    lv_obj_set_style_bg_opa(next, 12, 0);
    lv_obj_set_style_bg_opa(next, 30, LV_PART_MAIN | LV_STATE_PRESSED);
    lv_obj_set_style_radius(next, 22, 0);
    lv_obj_add_event_cb(next, next_clicked_cb, LV_EVENT_SHORT_CLICKED, NULL);
    shelf_icon_create(next, "skip_next_fill", 20, 15, 32);

    lv_obj_add_flag(g_wps_root, LV_OBJ_FLAG_HIDDEN);
    wps_apply_layout();
}

static void wps_lyrics_apply(int start, int active, bool set_y)
{
    for (int i = 0; i < LYRIC_SLOTS; i++) {
        lv_obj_t * lbl = g_wps_lyrics_labels[i];
        if (!lbl) continue;
        int idx = start + i;
        if (idx < 0 || idx >= g_lyrics.count) {
            lv_obj_add_flag(lbl, LV_OBJ_FLAG_HIDDEN);
            if (set_y) lv_obj_set_y(lbl, 6 + i * 48);
            continue;
        }
        lv_obj_remove_flag(lbl, LV_OBJ_FLAG_HIDDEN);
        lv_label_set_text(lbl, g_lyrics.lines[idx].text);
        if (set_y) lv_obj_set_y(lbl, 6 + i * 48);
        bool cur = idx == active;
        set_font(lbl, cur && g_font_18 ? g_font_18 : g_font_14);
        lv_obj_set_style_text_color(lbl, cur ? lv_color_white() : lv_color_hex(0x9AA6B8), 0);
        lv_obj_set_style_text_opa(lbl, cur ? LV_OPA_COVER : 180, 0);
    }
}

static void wps_lyrics_anim_exec(void * var, int32_t v)
{
    (void) var;
    for (int i = 0; i < LYRIC_SLOTS; i++) {
        lv_obj_t * lbl = g_wps_lyrics_labels[i];
        if (!lbl) continue;
        lv_obj_set_y(lbl, 6 + i * 48 + g_wps_lyrics_anim_dir * 48 * v / 1000);
    }
}

static void wps_lyrics_anim_done(lv_anim_t * a)
{
    (void) a;
    if (g_wps_lyrics_anim_dir < 0) {
        lv_obj_t * first = g_wps_lyrics_labels[0];
        for (int i = 0; i < LYRIC_SLOTS - 1; i++)
            g_wps_lyrics_labels[i] = g_wps_lyrics_labels[i + 1];
        g_wps_lyrics_labels[LYRIC_SLOTS - 1] = first;
    } else {
        lv_obj_t * last = g_wps_lyrics_labels[LYRIC_SLOTS - 1];
        for (int i = LYRIC_SLOTS - 1; i > 0; i--)
            g_wps_lyrics_labels[i] = g_wps_lyrics_labels[i - 1];
        g_wps_lyrics_labels[0] = last;
    }
    g_wps_lyrics_start = g_wps_lyrics_next_start;
    g_wps_lyrics_active = g_wps_lyrics_next_active;
    g_wps_lyrics_animating = false;
    wps_lyrics_apply(g_wps_lyrics_start, g_wps_lyrics_active, true);
}

static void wps_lyrics_scroll_start(int new_start, int new_active)
{
    if (!g_wps_lyrics_panel || g_wps_lyrics_animating) return;
    g_wps_lyrics_next_start = new_start;
    g_wps_lyrics_next_active = new_active;
    g_wps_lyrics_anim_dir = new_start > g_wps_lyrics_start ? -1 : 1;
    g_wps_lyrics_animating = true;
    lv_anim_t a;
    lv_anim_init(&a);
    lv_anim_set_var(&a, g_wps_lyrics_panel);
    lv_anim_set_values(&a, 0, 1000);
    lv_anim_set_time(&a, 220);
    lv_anim_set_path_cb(&a, lv_anim_path_ease_out);
    lv_anim_set_exec_cb(&a, wps_lyrics_anim_exec);
    lv_anim_set_completed_cb(&a, wps_lyrics_anim_done);
    lv_anim_start(&a);
}

static void wps_render_lyrics(const shelf_audio_state_t * st, bool have_track)
{
    if (!g_wps_lyrics_panel) return;
    if (strcmp(g_wps_lyrics_track_key, g_lyrics_track_key) != 0) {
        snprintf(g_wps_lyrics_track_key, sizeof(g_wps_lyrics_track_key), "%s",
                 g_lyrics_track_key);
        lv_anim_delete(g_wps_lyrics_panel, wps_lyrics_anim_exec);
        g_wps_lyrics_animating = false;
        g_wps_lyrics_start = -1;
        g_wps_lyrics_active = -2;
    }
    bool stopped = !have_track || st->state == SHELF_AUDIO_STOPPED;
    if (stopped || g_lyrics.count == 0) {
        lv_anim_delete(g_wps_lyrics_panel, wps_lyrics_anim_exec);
        g_wps_lyrics_animating = false;
        g_wps_lyrics_start = -1;
        g_wps_lyrics_active = -2;
        for (int i = 0; i < LYRIC_SLOTS; i++) {
            if (g_wps_lyrics_labels[i])
                lv_obj_add_flag(g_wps_lyrics_labels[i], LV_OBJ_FLAG_HIDDEN);
        }
        if (g_wps_lyrics_msg) {
            lv_label_set_text(g_wps_lyrics_msg,
                              stopped ? "暂无播放歌曲" : "暂无歌词\n把同名 .lrc 放到歌曲目录");
            lv_obj_clear_flag(g_wps_lyrics_msg, LV_OBJ_FLAG_HIDDEN);
        }
        return;
    }
    if (g_wps_lyrics_msg) lv_obj_add_flag(g_wps_lyrics_msg, LV_OBJ_FLAG_HIDDEN);
    int active = g_lyrics.synced ? shelf_lyrics_line_at(&g_lyrics, st->position_ms) : -1;
    int start = g_lyrics.count > LYRIC_SLOTS ? (active >= 0 ? active - LYRIC_CENTER : 0) : 0;
    if (start < 0) start = 0;
    int max_start = g_lyrics.count - LYRIC_SLOTS;
    if (max_start < 0) max_start = 0;
    if (start > max_start) start = max_start;
    if (g_wps_lyrics_animating) return;
    if (g_wps_lyrics_start >= 0 && g_lyrics.count > LYRIC_SLOTS &&
        (start == g_wps_lyrics_start + 1 || start == g_wps_lyrics_start - 1)) {
        wps_lyrics_scroll_start(start, active);
        return;
    }
    g_wps_lyrics_start = start;
    g_wps_lyrics_active = active;
    wps_lyrics_apply(start, active, true);
}

static void wps_update(const shelf_audio_state_t * st, bool have_track)
{
    if (!g_wps_root) return;
    if (g_wps_xml_mode && g_wps_xml) {
        shelf_wps_xml_state_t xs;
        memset(&xs, 0, sizeof(xs));
        xs.have_track = have_track;
        xs.playing = have_track && st->state == SHELF_AUDIO_PLAYING;
        xs.position_ms = st->position_ms;
        xs.duration_ms = st->duration_ms;
        xs.title = have_track && st->title[0] ? st->title : "未播放";
        xs.artist = have_track && st->artist[0] ? st->artist : "Shelf 音乐";
        xs.album = have_track ? st->album : "";
        xs.format = "";
        xs.track_no = st->track;
        xs.total = st->total;
        if (have_track && st->track >= 0 && st->track < g_track_count && g_tracks) {
            const shelf_audio_track_t * t = &g_tracks[st->track];
            if (t->artist[0]) xs.artist = t->artist;
            if (t->album[0]) xs.album = t->album;
            xs.format = t->format;
            xs.track_no = t->track;
        }
        xs.lyrics = &g_lyrics;
        xs.lyrics_key = g_lyrics_track_key;
        xs.cover_valid = have_track && g_cover_valid;
        xs.cover_pixels = g_cover_pixels_mode;
        xs.cover_path = g_cover_path_src;
        xs.cover_id = g_cover_track;
        xs.cover_dsc = &g_cover_dsc;
        shelf_wps_xml_update(g_wps_xml, &xs);
        return;
    }
    const char * title = (have_track && st->title[0]) ? st->title : "未播放";
    lv_label_set_text(g_wps_title, title);
    char artist[256] = "Shelf 音乐";
    if (have_track && st->track >= 0 && st->track < g_track_count && g_tracks) {
        const shelf_audio_track_t * t = &g_tracks[st->track];
        snprintf(artist, sizeof(artist), "%s · %s",
                 t->artist[0] ? t->artist : "未知艺术家",
                 t->album[0] ? t->album : "未知专辑");
    }
    lv_label_set_text(g_wps_artist, artist);

    char g[8];
    first_glyph(title, g);
    if (g_wps_cover_art_label) lv_label_set_text(g_wps_cover_art_label, g);
    if (g_wps_cover_art) {
        uint32_t c1 = name_color(title, 7);
        uint32_t c2 = mix_color(c1, 0x0C0D12, 60);
        lv_obj_set_style_bg_color(g_wps_cover_art, lv_color_hex(c1), 0);
        lv_obj_set_style_bg_grad_color(g_wps_cover_art, lv_color_hex(c2), 0);
    }
    wps_sync_cover();

    uint64_t dur = st->duration_ms;
    uint64_t pos = st->position_ms;
    if (!have_track || st->state == SHELF_AUDIO_STOPPED || dur == 0) {
        lv_obj_set_width(g_wps_progress_fill, 0);
        lv_label_set_text(g_wps_elapsed, "--:--");
        lv_label_set_text(g_wps_total, "--:--");
    } else {
        if (pos > dur) pos = dur;
        lv_obj_set_width(g_wps_progress_fill, (int) ((uint64_t) 384 * pos / dur));
        char b[32];
        shelf_audio_format_time(pos, b, sizeof(b));
        lv_label_set_text(g_wps_elapsed, b);
        shelf_audio_format_time(dur, b, sizeof(b));
        lv_label_set_text(g_wps_total, b);
    }
    if (g_wps_play_icon)
        shelf_icon_set(g_wps_play_icon,
                       st->state == SHELF_AUDIO_PLAYING ? "pause_fill" : "play_arrow_fill");
    wps_render_lyrics(st, have_track);
}

static void wps_root_anim_exec(void * var, int32_t v)
{
    lv_obj_set_y((lv_obj_t *) var, v);
}

static void wps_close_anim_done(lv_anim_t * a)
{
    (void) a;
    if (!g_wps_open && g_wps_root)
        lv_obj_add_flag(g_wps_root, LV_OBJ_FLAG_HIDDEN);
}

static void open_wps(void)
{
    const char * xml_sel = shelf_wps_xml_selected();
    bool want_xml = xml_sel && xml_sel[0];
    bool need_xml_rebuild = g_wps_root &&
        (want_xml ? (!g_wps_xml_mode || strcmp(g_wps_xml_path, xml_sel) != 0) : g_wps_xml_mode);
    if (need_xml_rebuild) {
        lv_obj_delete(g_wps_root);
        g_wps_root = NULL;
        g_wps_xml_mode = false;
        g_wps_xml_path[0] = '\0';
        if (g_wps_xml) {
            shelf_wps_xml_destroy(g_wps_xml);
            g_wps_xml = NULL;
        }
        g_wps_cover = NULL;
        g_wps_cover_img = NULL;
        g_wps_cover_art = NULL;
        g_wps_cover_art_label = NULL;
        g_wps_cover_title = NULL;
        g_wps_title = NULL;
        g_wps_artist = NULL;
        g_wps_lyrics_panel = NULL;
        for (int i = 0; i < LYRIC_SLOTS; i++) g_wps_lyrics_labels[i] = NULL;
        g_wps_lyrics_msg = NULL;
        g_wps_play_icon = NULL;
        g_wps_progress_fill = NULL;
        g_wps_elapsed = NULL;
        g_wps_total = NULL;
        g_wps_back_btn = NULL;
        g_wps_queue_btn = NULL;
    }
    if (!g_wps_root) wps_build();
    if (!g_wps_root) return;
    maybe_restore_last_queue();
    g_wps_open = true;
    g_wps_lyrics_mode = false;
    g_wps_layout = shelf_wps_get();
    lv_obj_remove_flag(g_wps_root, LV_OBJ_FLAG_HIDDEN);
    lv_obj_move_foreground(g_wps_root);
    if (g_queue_sheet) lv_obj_move_foreground(g_queue_sheet);
    wps_set_lyrics_mode(false, false);
    shelf_audio_state_t st;
    bool have = shelf_audio_read_state(&st);
    wps_update(&st, have && st.state != SHELF_AUDIO_STOPPED && st.track >= 0);
    lv_anim_delete(g_wps_root, wps_root_anim_exec);
    lv_obj_set_y(g_wps_root, 140);
    lv_anim_t a;
    lv_anim_init(&a);
    lv_anim_set_var(&a, g_wps_root);
    lv_anim_set_values(&a, 140, 0);
    lv_anim_set_duration(&a, 220);
    lv_anim_set_path_cb(&a, lv_anim_path_ease_out);
    lv_anim_set_exec_cb(&a, wps_root_anim_exec);
    lv_anim_start(&a);
    shelf_log("music UI: WPS open layout=%s", shelf_wps_key(g_wps_layout));
}

static void close_wps(void)
{
    if (!g_wps_root) return;
    g_wps_open = false;
    if (g_wps_lyrics_mode) wps_set_lyrics_mode(false, false);
    lv_anim_delete(g_wps_root, wps_root_anim_exec);
    lv_anim_t a;
    lv_anim_init(&a);
    lv_anim_set_var(&a, g_wps_root);
    lv_anim_set_values(&a, lv_obj_get_y(g_wps_root), 800);
    lv_anim_set_duration(&a, 180);
    lv_anim_set_path_cb(&a, lv_anim_path_ease_in);
    lv_anim_set_exec_cb(&a, wps_root_anim_exec);
    lv_anim_set_completed_cb(&a, wps_close_anim_done);
    lv_anim_start(&a);
    shelf_log("music UI: WPS close");
}

/* ---------------- current queue sheet ---------------- */

static void queue_refresh(void)
{
    if (!g_queue_list) return;
    shelf_audio_state_t st;
    bool have = shelf_audio_read_state(&st);
    lv_obj_clean(g_queue_list);
    int indices[2048];
    int count = 0;
    if (have && st.queue > 0)
        shelf_audio_read_queue(indices, 2048, &count);
    if (count > 2048) count = 2048;
    if (g_queue_count_label) {
        char buf[48];
        snprintf(buf, sizeof(buf), "%d 首 · 当前播放列表", count);
        lv_label_set_text(g_queue_count_label, buf);
    }
    g_queue_last_count = have ? st.queue : 0;
    g_queue_last_qpos = have ? st.qpos : -1;
    g_queue_last_state = have ? st.state : -1;
    g_queue_last_track = have ? st.track : -1;

    if (count == 0) {
        lv_obj_t * msg = lv_label_create(g_queue_list);
        lv_label_set_text(msg, "当前没有播放队列\n从歌曲 / 专辑列表点歌后会生成当前队列");
        set_font(msg, g_font_14);
        lv_obj_set_style_text_align(msg, LV_TEXT_ALIGN_CENTER, 0);
        lv_obj_set_style_text_color(msg, lv_color_hex(0x9AA6B8), 0);
        lv_obj_set_pos(msg, 0, 120);
        lv_obj_set_size(msg, 448, 70);
        if (have && st.total > 0) {
            lv_obj_t * all = ui_obj(g_queue_list, 84, 220, 280, 50);
            lv_obj_add_flag(all, LV_OBJ_FLAG_CLICKABLE);
            lv_obj_clear_flag(all, LV_OBJ_FLAG_GESTURE_BUBBLE);
            lv_obj_set_style_bg_color(all, lv_color_hex(0x2F7CF6), 0);
            lv_obj_set_style_bg_opa(all, LV_OPA_COVER, 0);
            lv_obj_set_style_radius(all, 18, 0);
            lv_obj_add_event_cb(all, queue_refresh_cb, LV_EVENT_SHORT_CLICKED, NULL);
            lv_obj_t * al = lv_label_create(all);
            lv_label_set_text(al, "使用全部歌曲作为队列");
            set_font(al, g_font_14);
            lv_obj_set_style_text_color(al, lv_color_white(), 0);
            lv_obj_center(al);
        }
        return;
    }
    for (int i = 0; i < count; i++) {
        int idx = indices[i];
        if (idx < 0 || idx >= g_track_count || !g_tracks) continue;
        const shelf_audio_track_t * t = &g_tracks[idx];
        int y = i * 68;
        bool cur = have && st.state != SHELF_AUDIO_STOPPED && i == st.qpos;
        lv_obj_t * row = ui_obj(g_queue_list, 0, y, 448, 60);
        lv_obj_add_flag(row, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_clear_flag(row, LV_OBJ_FLAG_GESTURE_BUBBLE);
        lv_obj_set_style_bg_color(row, lv_color_white(), 0);
        lv_obj_set_style_bg_opa(row, cur ? 26 : 8, 0);
        lv_obj_set_style_border_width(row, cur ? 1 : 0, 0);
        lv_obj_set_style_border_color(row, lv_color_hex(0x7FB8FF), 0);
        lv_obj_set_style_radius(row, 16, 0);
        lv_obj_add_event_cb(row, queue_row_play_cb, LV_EVENT_SHORT_CLICKED,
                            (void *) (intptr_t) i);
        lv_obj_t * num = lv_label_create(row);
        if (cur) {
            lv_obj_t * ic = shelf_icon_create(row, "play_arrow_fill", 14, 18, 20);
            lv_obj_set_style_image_recolor(ic, lv_color_hex(0x7FB8FF), 0);
            lv_obj_set_style_image_recolor_opa(ic, LV_OPA_COVER, 0);
            lv_obj_add_flag(num, LV_OBJ_FLAG_HIDDEN);
        } else {
            char nb[16];
            snprintf(nb, sizeof(nb), "%d", i + 1);
            lv_label_set_text(num, nb);
        }
        set_font(num, g_font_12);
        lv_obj_set_style_text_color(num, lv_color_hex(cur ? 0x7FB8FF : 0x8F9BB0), 0);
        lv_obj_set_pos(num, 14, 20);
        lv_obj_t * tl = lv_label_create(row);
        lv_label_set_text(tl, t->title[0] ? t->title : "未知曲目");
        set_font(tl, g_font_14);
        lv_label_set_long_mode(tl, LV_LABEL_LONG_MODE_DOTS);
        lv_obj_set_style_text_color(tl, cur ? lv_color_white() : lv_color_hex(0xE3E8F2), 0);
        lv_obj_set_pos(tl, 48, 8);
        lv_obj_set_size(tl, 320, 22);
        lv_obj_t * al = lv_label_create(row);
        lv_label_set_text(al, t->artist[0] ? t->artist : "未知艺术家");
        set_font(al, g_font_12);
        lv_label_set_long_mode(al, LV_LABEL_LONG_MODE_DOTS);
        lv_obj_set_style_text_color(al, lv_color_hex(0x9AA6B8), 0);
        lv_obj_set_pos(al, 48, 32);
        lv_obj_set_size(al, 320, 18);
        lv_obj_t * rm = ui_obj(row, 390, 6, 48, 48);
        lv_obj_add_flag(rm, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_clear_flag(rm, LV_OBJ_FLAG_GESTURE_BUBBLE);
        lv_obj_set_style_bg_color(rm, lv_color_white(), 0);
        lv_obj_set_style_bg_opa(rm, 10, 0);
        lv_obj_set_style_bg_opa(rm, 24, LV_PART_MAIN | LV_STATE_PRESSED);
        lv_obj_set_style_radius(rm, 24, 0);
        lv_obj_add_event_cb(rm, queue_row_remove_cb, LV_EVENT_SHORT_CLICKED,
                            (void *) (intptr_t) i);
        lv_obj_t * rl = shelf_icon_create(rm, "close", 12, 12, 24);
        lv_obj_set_style_opa(rl, 200, 0);
    }
    lv_obj_t * spacer = ui_obj(g_queue_list, 0, count * 68 + 10, 1, 40);
    lv_obj_clear_flag(spacer, LV_OBJ_FLAG_CLICKABLE);
}

static void queue_backdrop_cb(lv_event_t * e)
{
    (void) e;
    if (g_queue_sheet) lv_obj_add_flag(g_queue_sheet, LV_OBJ_FLAG_HIDDEN);
    if (g_queue_confirm) lv_obj_add_flag(g_queue_confirm, LV_OBJ_FLAG_HIDDEN);
    g_queue_sheet_open = false;
}

static void queue_card_cb(lv_event_t * e)
{
    lv_event_stop_bubbling(e);
}

static void queue_close_cb(lv_event_t * e)
{
    lv_event_stop_bubbling(e);
    queue_backdrop_cb(e);
}

static void queue_open_cb(lv_event_t * e)
{
    lv_event_stop_bubbling(e);
    queue_open();
}

static void queue_row_play_cb(lv_event_t * e)
{
    lv_event_stop_bubbling(e);
    int pos = (int) (intptr_t) lv_event_get_user_data(e);
    shelf_audio_command("queue_play %d", pos);
}

static void queue_row_remove_cb(lv_event_t * e)
{
    lv_event_stop_bubbling(e);
    int pos = (int) (intptr_t) lv_event_get_user_data(e);
    shelf_audio_command("queue_remove %d", pos);
}

static void queue_refresh_cb(lv_event_t * e)
{
    lv_event_stop_bubbling(e);
    shelf_audio_state_t st;
    if (!shelf_audio_read_state(&st) || st.total <= 0) return;
    int total = st.total;
    if (total > 2048) total = 2048;
    int * idx = (int *) malloc((size_t) total * sizeof(int));
    if (!idx) return;
    for (int i = 0; i < total; i++) idx[i] = i;
    if (shelf_audio_write_queue(idx, total) == 0) {
        shelf_audio_command("queue_load");
        if (st.state == SHELF_AUDIO_STOPPED) shelf_audio_command("play");
        else shelf_audio_command("play %d", st.track);
    }
    free(idx);
}

static void queue_clear_confirm_cb(lv_event_t * e)
{
    lv_event_stop_bubbling(e);
    shelf_audio_command("queue_clear");
    if (g_queue_confirm) lv_obj_add_flag(g_queue_confirm, LV_OBJ_FLAG_HIDDEN);
}

static void queue_confirm_cancel_cb(lv_event_t * e)
{
    lv_event_stop_bubbling(e);
    if (g_queue_confirm) lv_obj_add_flag(g_queue_confirm, LV_OBJ_FLAG_HIDDEN);
}

static void queue_confirm_card_cb(lv_event_t * e)
{
    lv_event_stop_bubbling(e);
}

static void queue_clear_cb(lv_event_t * e)
{
    lv_event_stop_bubbling(e);
    if (!g_queue_confirm) return;
    lv_obj_clean(g_queue_confirm);
    lv_obj_add_flag(g_queue_confirm, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_bg_color(g_queue_confirm, lv_color_hex(0x000000), 0);
    lv_obj_set_style_bg_opa(g_queue_confirm, 150, 0);
    lv_obj_add_event_cb(g_queue_confirm, queue_confirm_cancel_cb,
                        LV_EVENT_SHORT_CLICKED, NULL);
    lv_obj_t * card = ui_obj(g_queue_confirm, 50, 270, 380, 190);
    lv_obj_add_flag(card, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(card, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_set_style_bg_color(card, lv_color_hex(0x1C2436), 0);
    lv_obj_set_style_bg_opa(card, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(card, 24, 0);
    lv_obj_add_event_cb(card, queue_confirm_card_cb, LV_EVENT_SHORT_CLICKED, NULL);
    lv_obj_t * t = lv_label_create(card);
    lv_label_set_text(t, "清空播放队列？");
    set_font(t, g_font_18 ? g_font_18 : g_font_14);
    lv_obj_set_style_text_color(t, lv_color_white(), 0);
    lv_obj_set_pos(t, 24, 26);
    lv_obj_t * s = lv_label_create(card);
    lv_label_set_text(s, "将停止播放并清空当前队列");
    set_font(s, g_font_12);
    lv_obj_set_style_text_color(s, lv_color_hex(0x9AA6B8), 0);
    lv_obj_set_pos(s, 24, 58);
    lv_obj_t * cancel = ui_obj(card, 24, 112, 156, 48);
    lv_obj_add_flag(cancel, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(cancel, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_set_style_bg_color(cancel, lv_color_white(), 0);
    lv_obj_set_style_bg_opa(cancel, 14, 0);
    lv_obj_set_style_radius(cancel, 18, 0);
    lv_obj_add_event_cb(cancel, queue_confirm_cancel_cb, LV_EVENT_SHORT_CLICKED, NULL);
    lv_obj_t * cl = lv_label_create(cancel);
    lv_label_set_text(cl, "取消");
    set_font(cl, g_font_14);
    lv_obj_set_style_text_color(cl, lv_color_white(), 0);
    lv_obj_center(cl);
    lv_obj_t * ok = ui_obj(card, 200, 112, 156, 48);
    lv_obj_add_flag(ok, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(ok, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_set_style_bg_color(ok, lv_color_hex(0xE5484D), 0);
    lv_obj_set_style_bg_opa(ok, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(ok, 18, 0);
    lv_obj_add_event_cb(ok, queue_clear_confirm_cb, LV_EVENT_SHORT_CLICKED, NULL);
    lv_obj_t * ol = lv_label_create(ok);
    lv_label_set_text(ol, "清空");
    set_font(ol, g_font_14);
    lv_obj_set_style_text_color(ol, lv_color_white(), 0);
    lv_obj_center(ol);
    lv_obj_remove_flag(g_queue_confirm, LV_OBJ_FLAG_HIDDEN);
    lv_obj_move_foreground(g_queue_confirm);
}

static void queue_build(void)
{
    if (g_queue_sheet) return;
    g_queue_sheet = ui_obj(g_parent_page, 0, 0, SHELF_W, SHELF_H);
    lv_obj_add_flag(g_queue_sheet, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_bg_color(g_queue_sheet, lv_color_hex(0x000000), 0);
    lv_obj_set_style_bg_opa(g_queue_sheet, 130, 0);
    lv_obj_add_event_cb(g_queue_sheet, queue_backdrop_cb, LV_EVENT_SHORT_CLICKED, NULL);

    lv_obj_t * card = ui_obj(g_queue_sheet, 0, 160, SHELF_W, 640);
    lv_obj_add_flag(card, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(card, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_set_style_bg_color(card, lv_color_hex(0x151922), 0);
    lv_obj_set_style_bg_opa(card, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(card, 28, 0);
    lv_obj_set_style_border_width(card, 1, 0);
    lv_obj_set_style_border_color(card, lv_color_white(), 0);
    lv_obj_set_style_border_opa(card, 20, 0);
    lv_obj_add_event_cb(card, queue_card_cb, LV_EVENT_SHORT_CLICKED, NULL);

    lv_obj_t * title = lv_label_create(card);
    lv_label_set_text(title, "当前播放队列");
    set_font(title, g_font_18 ? g_font_18 : g_font_14);
    lv_obj_set_style_text_color(title, lv_color_white(), 0);
    lv_obj_set_pos(title, 24, 18);

    g_queue_count_label = lv_label_create(card);
    lv_label_set_text(g_queue_count_label, "0 首");
    set_font(g_queue_count_label, g_font_12);
    lv_obj_set_style_text_color(g_queue_count_label, lv_color_hex(0x9AA6B8), 0);
    lv_obj_set_pos(g_queue_count_label, 24, 46);

    lv_obj_t * close = ui_obj(card, 284, 14, 48, 48);
    lv_obj_add_flag(close, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(close, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_set_style_bg_color(close, lv_color_white(), 0);
    lv_obj_set_style_bg_opa(close, 12, 0);
    lv_obj_set_style_bg_opa(close, 28, LV_PART_MAIN | LV_STATE_PRESSED);
    lv_obj_set_style_radius(close, 24, 0);
    lv_obj_add_event_cb(close, queue_close_cb, LV_EVENT_SHORT_CLICKED, NULL);
    shelf_icon_create(close, "expand_more", 12, 12, 24);

    lv_obj_t * clear = ui_obj(card, 340, 14, 112, 48);
    lv_obj_add_flag(clear, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(clear, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_set_style_bg_color(clear, lv_color_hex(0xE5484D), 0);
    lv_obj_set_style_bg_opa(clear, 200, 0);
    lv_obj_set_style_bg_opa(clear, 255, LV_PART_MAIN | LV_STATE_PRESSED);
    lv_obj_set_style_radius(clear, 24, 0);
    lv_obj_add_event_cb(clear, queue_clear_cb, LV_EVENT_SHORT_CLICKED, NULL);
    shelf_icon_create(clear, "delete_sweep", 28, 12, 24);
    lv_obj_t * rl = lv_label_create(clear);
    lv_label_set_text(rl, "清空");
    set_font(rl, g_font_14);
    lv_obj_set_style_text_color(rl, lv_color_white(), 0);
    lv_obj_set_pos(rl, 56, 14);

    g_queue_list = lv_obj_create(card);
    lv_obj_remove_style_all(g_queue_list);
    lv_obj_set_pos(g_queue_list, 16, 86);
    lv_obj_set_size(g_queue_list, 448, 536);
    lv_obj_set_style_bg_opa(g_queue_list, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(g_queue_list, 0, 0);
    lv_obj_set_style_pad_all(g_queue_list, 0, 0);
    lv_obj_add_flag(g_queue_list, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_clear_flag(g_queue_list, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_set_scroll_dir(g_queue_list, LV_DIR_VER);
    lv_obj_set_scrollbar_mode(g_queue_list, LV_SCROLLBAR_MODE_OFF);

    g_queue_confirm = ui_obj(g_queue_sheet, 0, 0, SHELF_W, SHELF_H);
    lv_obj_add_flag(g_queue_confirm, LV_OBJ_FLAG_HIDDEN);
    lv_obj_add_flag(g_queue_sheet, LV_OBJ_FLAG_HIDDEN);
}

static void queue_open(void)
{
    if (!g_queue_sheet) queue_build();
    if (!g_queue_sheet) return;
    g_queue_sheet_open = true;
    lv_obj_remove_flag(g_queue_sheet, LV_OBJ_FLAG_HIDDEN);
    lv_obj_move_foreground(g_queue_sheet);
    if (g_queue_confirm) lv_obj_add_flag(g_queue_confirm, LV_OBJ_FLAG_HIDDEN);
    queue_refresh();
    shelf_log("music UI: queue open");
}

static void build_music_view(lv_obj_t * parent, const shelf_app_t * app)
{
    g_list_page = ui_obj(parent, 0, 0, SHELF_W, SHELF_H);
    lv_obj_clear_flag(g_list_page, LV_OBJ_FLAG_CLICKABLE);
    parent = g_list_page;
    bool classic = g_style == SHELF_MUSIC_STYLE_CLASSIC;
    bool apple = g_style == SHELF_MUSIC_STYLE_APPLE;
    bool qq = g_style == SHELF_MUSIC_STYLE_QQ;
    int tabs_y = qq ? 196 : 130;
    int list_y = qq ? 250 : 184;
    int list_h = qq ? 330 : 396;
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
    lv_obj_add_flag(g_cover_box, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(g_cover_box, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_add_event_cb(g_cover_box, open_wps_cb, LV_EVENT_SHORT_CLICKED, NULL);
    g_cover_img = lv_image_create(g_cover_box);
    lv_obj_set_pos(g_cover_img, 0, 0);
    lv_obj_set_size(g_cover_img, 84, 84);
    lv_image_set_inner_align(g_cover_img, LV_IMAGE_ALIGN_COVER);
    lv_obj_clear_flag(g_cover_img, LV_OBJ_FLAG_CLICKABLE);

    int lbtn_x = qq ? 358 : apple ? 292 : 376;
    int lbtn_y = qq ? 50 : apple ? 52 : 48;
    int lbtn_w = qq ? 84 : apple ? 76 : 84;
    int lbtn_h = 48;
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
        lv_obj_set_style_radius(tab, TABS_H / 2, 0);
        lv_obj_set_style_opa(tab, 170, LV_STATE_PRESSED);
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
    lv_obj_set_size(g_now_title, PROGRESS_W - 90, 26);
    lv_obj_set_style_opa(g_now_title, 180, LV_STATE_PRESSED);
    lv_obj_add_flag(g_now_title, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(g_now_title, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_add_event_cb(g_now_title, open_wps_cb, LV_EVENT_SHORT_CLICKED, NULL);
    lv_obj_t * expand_btn = ui_obj(panel, PROGRESS_W - 66, 8, 82, 28);
    lv_obj_add_flag(expand_btn, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(expand_btn, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_set_style_bg_color(expand_btn, lv_color_white(), 0);
    lv_obj_set_style_bg_opa(expand_btn, 12, 0);
    lv_obj_set_style_bg_opa(expand_btn, 26, LV_PART_MAIN | LV_STATE_PRESSED);
    lv_obj_set_style_radius(expand_btn, 14, 0);
    lv_obj_add_event_cb(expand_btn, open_wps_cb, LV_EVENT_SHORT_CLICKED, NULL);
    lv_obj_t * el = lv_label_create(expand_btn);
    lv_label_set_text(el, "展开");
    set_font(el, g_font_12);
    lv_obj_set_style_text_color(el, lv_color_hex(0xCFD7E6), 0);
    lv_obj_center(el);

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
    lv_obj_set_style_radius(g_prev_hit, 32, 0);
    lv_obj_set_style_bg_color(g_prev_hit, lv_color_white(), 0);
    lv_obj_set_style_bg_opa(g_prev_hit, 14, LV_PART_MAIN | LV_STATE_PRESSED);
    shelf_icon_create(g_prev_hit, "skip_previous_fill", 20, 16, 32);

    g_play_hit = ui_obj(panel, 188, 64, 64, 64);
    lv_obj_add_flag(g_play_hit, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(g_play_hit, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_set_style_radius(g_play_hit, 32, 0);
    lv_obj_set_style_bg_color(g_play_hit, lv_color_white(), 0);
    lv_obj_set_style_bg_opa(g_play_hit, 22, 0);
    lv_obj_set_style_bg_opa(g_play_hit, 38, LV_PART_MAIN | LV_STATE_PRESSED);
    lv_obj_add_event_cb(g_play_hit, play_clicked_cb, LV_EVENT_SHORT_CLICKED, NULL);
    g_play_icon = shelf_icon_create(g_play_hit, "play_arrow_fill", 8, 8, 48);

    g_next_hit = ui_obj(panel, 256, 68, 72, 64);
    lv_obj_add_flag(g_next_hit, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(g_next_hit, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_add_event_cb(g_next_hit, next_clicked_cb, LV_EVENT_SHORT_CLICKED, NULL);
    lv_obj_set_style_radius(g_next_hit, 32, 0);
    lv_obj_set_style_bg_color(g_next_hit, lv_color_white(), 0);
    lv_obj_set_style_bg_opa(g_next_hit, 14, LV_PART_MAIN | LV_STATE_PRESSED);
    shelf_icon_create(g_next_hit, "skip_next_fill", 20, 16, 32);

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

    lv_obj_t * qbtn = ui_obj(panel, 16, 84, 76, 44);
    lv_obj_add_flag(qbtn, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(qbtn, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_set_style_bg_color(qbtn, lv_color_white(), 0);
    lv_obj_set_style_bg_opa(qbtn, 12, 0);
    lv_obj_set_style_bg_opa(qbtn, 60, LV_STATE_PRESSED);
    lv_obj_set_style_radius(qbtn, 14, 0);
    lv_obj_add_event_cb(qbtn, queue_open_cb, LV_EVENT_SHORT_CLICKED, NULL);
    lv_obj_t * ql = lv_label_create(qbtn);
    lv_label_set_text(ql, "列表");
    set_font(ql, g_font_12);
    lv_obj_set_style_text_color(ql, lv_color_hex(0xCFD7E6), 0);
    lv_obj_center(ql);

    lv_obj_t * home_btn = ui_obj(g_list_page, 16, 0, 88, 44);
    lv_obj_add_flag(home_btn, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(home_btn, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_set_style_bg_color(home_btn, lv_color_white(), 0);
    lv_obj_set_style_bg_opa(home_btn, 14, 0);
    lv_obj_set_style_bg_opa(home_btn, 28, LV_PART_MAIN | LV_STATE_PRESSED);
    lv_obj_set_style_radius(home_btn, 22, 0);
    lv_obj_add_event_cb(home_btn, list_home_cb, LV_EVENT_SHORT_CLICKED, NULL);
    shelf_icon_create(home_btn, "home", 18, 10, 24);
    lv_obj_t * hbl = lv_label_create(home_btn);
    lv_label_set_text(hbl, "主页");
    set_font(hbl, g_font_14);
    lv_obj_set_style_text_color(hbl, lv_color_hex(0xDCE3F0), 0);
    lv_obj_set_pos(hbl, 46, 12);

    update_header_collapse();
}

void shelf_music_ui_build(lv_obj_t * parent, const shelf_app_t * app)
{
    shelf_artist_config_load();
    shelf_database_config_load();
#ifdef HOST_PREVIEW
    g_style = g_preview_style >= 0 ? g_preview_style : shelf_music_style_get();
#else
    g_style = shelf_music_style_get();
#endif
    shelf_music_ui_reset();
    shelf_log("music UI: style %s", shelf_music_style_key(g_style));
    g_last_pos_sec = (uint64_t) -1;
    g_last_dur_sec = (uint64_t) -1;
    g_parent_page = parent;
    build_music_view(parent, app);
    build_home_page_light(parent);
    wps_build();
    queue_build();
    show_home_page();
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
    if (g_cover_pixels) lv_image_cache_drop(&g_cover_dsc);
    free(g_cover_pixels);
    g_cover_pixels = NULL;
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
    g_cover_valid = false;
    g_cover_pixels_mode = false;
    g_cover_path_src[0] = '\0';
    g_parent_page = NULL;
    g_list_page = NULL;
    cancel_art();
    home_transition_cancel();
    col_reset();
    free(browse.matches);
    memset(&browse, 0, sizeof(browse));
    g_browse_scroll = 0;
    g_home_current = -1;
    g_home_playing = -1;
    g_home_page = NULL;
    g_home_scroll = NULL;
    g_home_nav_bar = NULL;
    g_home_title_big = NULL;
    g_home_title_small = NULL;
    g_home_mini = NULL;
    g_home_mini_progress = NULL;
    g_home_mini_title = NULL;
    g_home_mini_sub = NULL;
    g_home_mini_play = NULL;
    g_home_mini_art = NULL;
    g_home_appbar = NULL;
    g_home_hero = NULL;
    g_home_hero_heading = NULL;
    g_home_hero_img = NULL;
    g_home_hero_title = NULL;
    g_home_hero_artist = NULL;
    g_home_hero_play_icon = NULL;
    g_home_hero_progress = NULL;
    g_home_thumb = NULL;
    g_home_like = NULL;
    g_home_shuffle = NULL;
    g_home_bar_title = NULL;
    g_home_bar_title_next = NULL;
    g_home_bar_title_box = NULL;
    g_home_bar_play = NULL;
    g_home_bar_text_cache[0] = '\0';
    g_home_bar_last_track = -1;
    g_home_bar_pending_dir = 0;
    g_home_bar_gesture_used = false;
    g_home_bar_slide_active = false;
    g_home_bar_slide.out = NULL;
    g_home_bar_slide.in = NULL;
    g_home_bar_drag = NULL;
    g_home_bar_drag_strip = NULL;
    g_home_bar_drag_prev = NULL;
    g_home_bar_drag_cur = NULL;
    g_home_bar_drag_next = NULL;
    g_home_bar_drag_mode = 0;
    g_home_bar_horizontal = false;
    g_home_bar_vertical = false;
    g_home_bar_drag_commit = false;
    g_home_bar_drag_move_dir = 0;
    g_home_bar_drag_target[0] = '\0';
    g_home_bar_drag_target_track = -1;
    g_home_bar_drag_next_track = -1;
    g_home_bar_drag_prev_track = -1;
    g_artist_heading = NULL;
    g_album_heading = NULL;
    g_home_artists_row = NULL;
    g_home_albums_row = NULL;
    g_token_tip = NULL;
    g_token_tip_go = NULL;
    g_token_tip_hide = NULL;
    g_album_page = NULL;
    g_album_scroll = NULL;
    g_album_rows = NULL;
    g_album_list = NULL;
    g_album_title_label = NULL;
    g_album_artist_label = NULL;
    g_album_count_label = NULL;
    g_album_play_all = NULL;
    g_album_back = NULL;
    memset(&g_album_art_slot, 0, sizeof(g_album_art_slot));
    g_album_row_art_count = 0;
    free(g_album_row_arts);
    g_album_row_arts = NULL;
    free(g_album_tracks);
    g_album_tracks = NULL;
    g_album_track_count = 0;
    g_album_name[0] = '\0';
    g_album_artist[0] = '\0';
    g_col_back_to_home = false;
    g_home_appbar_shown = false;
    g_home_hero_heading_cache[0] = '\0';
    g_home_hero_cover_key[0] = '\0';
    g_home_hero_cover_src[0] = '\0';
    g_home_tracks_built = false;
    if (g_wps_xml) {
        shelf_wps_xml_destroy(g_wps_xml);
        g_wps_xml = NULL;
    }
    g_wps_xml_mode = false;
    g_wps_xml_path[0] = '\0';
    g_wps_root = NULL;
    g_wps_cover = NULL;
    g_wps_cover_img = NULL;
    g_wps_cover_art = NULL;
    g_wps_cover_art_label = NULL;
    g_wps_cover_title = NULL;
    g_wps_title = NULL;
    g_wps_artist = NULL;
    g_wps_lyrics_panel = NULL;
    for (int i = 0; i < LYRIC_SLOTS; i++) g_wps_lyrics_labels[i] = NULL;
    g_wps_lyrics_msg = NULL;
    g_wps_play_icon = NULL;
    g_wps_progress_fill = NULL;
    g_wps_elapsed = NULL;
    g_wps_total = NULL;
    g_wps_back_btn = NULL;
    g_wps_queue_btn = NULL;
    g_wps_open = false;
    g_wps_lyrics_mode = false;
    g_wps_dragging = false;
    g_wps_drag_dy = 0;
    g_wps_last_state = -1;
    g_queue_sheet = NULL;
    g_queue_list = NULL;
    g_queue_count_label = NULL;
    g_queue_confirm = NULL;
    g_queue_sheet_open = false;
    g_queue_last_count = -1;
    g_queue_last_qpos = -1;
    g_queue_last_state = -1;
    g_queue_last_track = -1;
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
    token_tip_update_visibility();

    shelf_audio_state_t st;
    bool have = shelf_audio_read_state(&st);

    if (!have) {
        g_duration_ms = 0;
        update_cover(NULL);
        col_locate_update(NULL);
        home_update_hero(NULL, false);
        set_label_if_changed(g_subtitle, g_last_subtitle, sizeof(g_last_subtitle),
                             "后台音乐服务未运行");
        set_empty_label("等待后台音乐服务…");
        return;
    }

    col_locate_update(&st);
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
        if (g_play_icon)
            shelf_icon_set(g_play_icon,
                           st.state == SHELF_AUDIO_PLAYING ? "pause_fill" : "play_arrow_fill");
    }

    const char * cur_path = NULL;
    if (st.state != SHELF_AUDIO_STOPPED && st.track >= 0 &&
        st.track < g_track_count && g_tracks)
        cur_path = g_tracks[st.track].path;
    if (cur_path) lyrics_load_for(cur_path, st.title);
    update_cover(cur_path);
    if (g_lyrics_open) {
        lyrics_render(&st, cur_path != NULL);
    }
    home_update_hero(&st, cur_path != NULL);
    if (g_wps_open) wps_update(&st, cur_path != NULL);
    if (g_queue_sheet_open) {
        if (st.queue != g_queue_last_count || st.qpos != g_queue_last_qpos ||
            st.track != g_queue_last_track || st.state != g_queue_last_state)
            queue_refresh();
    }

    int want_highlight = st.state == SHELF_AUDIO_STOPPED ? -1 : st.track;
    if (want_highlight >= g_track_count) want_highlight = -1;
    if (want_highlight != g_highlight) {
        g_highlight = want_highlight;
        update_visible_rows(true);
        if (browse.tab != NAV_MUSIC && !lv_obj_has_flag(g_home_page, LV_OBJ_FLAG_HIDDEN)) {
            browse.first = -1;
            browse_render();
        }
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
void shelf_music_ui_preview_home_scroll(int y)
{
    if (!g_home_scroll) return;
    lv_obj_scroll_to_y(g_home_scroll, y, LV_ANIM_OFF);
    lv_obj_send_event(g_home_scroll, LV_EVENT_SCROLL, NULL);
    shelf_log("music UI: preview home scroll y=%d appbar=%d",
              (int) lv_obj_get_scroll_y(g_home_scroll), g_home_appbar_shown ? 1 : 0);
}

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

void shelf_music_ui_preview_list(void)
{
    show_list_page();
    shelf_music_ui_update();
}

void shelf_music_ui_preview_wps(void)
{
    open_wps();
}

void shelf_music_ui_preview_wps_lyrics(void)
{
    if (!g_wps_open) open_wps();
    wps_set_lyrics_mode(true, false);
}

void shelf_music_ui_preview_wps_layout(int layout)
{
    g_wps_layout = layout;
    if (g_wps_root) wps_set_lyrics_mode(g_wps_lyrics_mode, false);
}

void shelf_music_ui_preview_queue(void)
{
    queue_open();
}
#endif
