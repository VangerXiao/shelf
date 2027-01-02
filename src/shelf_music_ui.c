#define _GNU_SOURCE
#include "shelf_light.h"
#include "shelf_cover.h"
#include "shelf_cover_pak.h"
#include "src/core/lv_refr.h"
#include "misc/cache/instance/lv_image_cache.h"
#include "shelf_storage.h"
#include "shelf_music_ui.h"
#include "shelf_app_api.h"
#include "shelf_audio.h"
#include "shelf_sdb.h"
#include "shelf_icon.h"
#include "shelf_artist.h"
#include "shelf_database.h"
#include "shelf_embedded.h"
#include "shelf_lyrics.h"
#include "shelf_lyrics_view.h"
#include "shelf_music_style.h"
#include "shelf_wps.h"
#include "shelf_wps_xml.h"
#include "shelf_image.h"
#include "shelf_ui_config.h"
#include "shelf_power.h"
#include "shelf_persist.h"
#include "shelf_services.h"
#include "shelf_bt.h"
#include "shelf_airplay.h"
#include "shelf_dlna.h"
#include "shelf_media.h"
#include "shelf_pinyin_lut.inc"

#include <ctype.h>
#include <dirent.h>
#include <errno.h>
#include <limits.h>
#include <pthread.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <unistd.h>
#include <utime.h>

#define BT_LYRIC_CAP 128

static shelf_bt_state_t g_bt_dac_st;
static shelf_dlna_state_t g_dlna_st;
static shelf_airplay_state_t g_airplay_st;
static shelf_media_state_t g_media_st;
static shelf_lyrics_t g_media_lyrics;
static char g_media_lyrics_path[512];
static char g_media_lyrics_key[560];
static unsigned g_media_lyrics_cfg_rev;
static char g_media_heading_buf[64];
static char g_bt_lyrics_track[256];
static char g_bt_lyrics_title[128];
static char g_bt_lyrics_artist[96];
static char g_bt_lyrics_last[192];
static char g_bt_lyric_raw[BT_LYRIC_CAP][192];
static char g_bt_lyric_buf[BT_LYRIC_CAP][192];
static uint64_t g_bt_lyric_ts[BT_LYRIC_CAP];
static shelf_lyric_line_t g_bt_lyric_lines[BT_LYRIC_CAP];
static shelf_lyrics_t g_bt_lyrics;
static char g_bt_lyrics_key[320];
static unsigned g_bt_lyrics_seq;
static unsigned g_bt_lyrics_cfg_rev;
static bool g_bt_lyrics_from_cache;
static bool g_bt_lyrics_dirty;
static int g_bt_lyrics_live_idx = -1;
static uint32_t g_bt_bg_last_tick;
static char g_wps_bt_art_src[600];
static char g_wps_cover_applied_key[640];
static uint16_t * g_ext_cover_pixels;
static lv_image_dsc_t g_ext_cover_dsc;
static char g_ext_cover_path[512];
static bool g_ext_cover_valid;
static bool g_wps_animating;
static bool g_wps_has_real_cover;
static bool g_open_wps_on_init;
static char g_open_artist_on_init[192];
static char g_open_album_on_init[192];
static char g_open_album_artist_on_init[192];
static lv_obj_t * g_wps_overlay_host;
static bool g_wps_overlay_mode;
static int g_queue_last_media_idx = -1;
static unsigned int g_queue_last_media_seq;

void shelf_music_ui_request_open_wps(void)
{
    g_open_wps_on_init = true;
    g_open_artist_on_init[0] = '\0';
    g_open_album_on_init[0] = '\0';
}

void shelf_music_ui_request_open_artist(const char * artist)
{
    g_open_wps_on_init = false;
    g_open_album_on_init[0] = '\0';
    snprintf(g_open_artist_on_init, sizeof(g_open_artist_on_init), "%s", artist ? artist : "");
}

void shelf_music_ui_request_open_album(const char * album, const char * artist)
{
    g_open_wps_on_init = false;
    g_open_artist_on_init[0] = '\0';
    snprintf(g_open_album_on_init, sizeof(g_open_album_on_init), "%s", album ? album : "");
    snprintf(g_open_album_artist_on_init, sizeof(g_open_album_artist_on_init), "%s", artist ? artist : "");
}

static void ext_cover_clear(void)
{
    if (g_ext_cover_pixels) {
        lv_image_cache_drop(&g_ext_cover_dsc);
        free(g_ext_cover_pixels);
        g_ext_cover_pixels = NULL;
    }
    memset(&g_ext_cover_dsc, 0, sizeof(g_ext_cover_dsc));
    g_ext_cover_path[0] = '\0';
    g_ext_cover_valid = false;
}

/* Decode DLNA/AirPlay/BT cover ONCE into native 16-bit RGB565 in RAM (259 KB
 * max at 360x360) so Music Home, WPS cover, and WPS morph blit at 2-3x the
 * speed of ARGB8888 PNGs with zero per-frame alpha blending or PNG re-decode. */
static const lv_image_dsc_t * ext_cover_get_dsc(const char * path)
{
    if (!path || !path[0]) {
        if (g_ext_cover_valid) ext_cover_clear();
        return NULL;
    }
    if (g_ext_cover_valid && strcmp(g_ext_cover_path, path) == 0)
        return &g_ext_cover_dsc;
    ext_cover_clear();
    uint16_t * px = NULL;
    int w = 0, h = 0;
    if (!shelf_image_decode_fit(path, 360, 360, &px, &w, &h) || !px || w <= 0 || h <= 0) {
        free(px);
        return NULL;
    }
    g_ext_cover_pixels = px;
    g_ext_cover_dsc.header.magic = LV_IMAGE_HEADER_MAGIC;
    g_ext_cover_dsc.header.cf = LV_COLOR_FORMAT_RGB565;
    g_ext_cover_dsc.header.w = (uint32_t) w;
    g_ext_cover_dsc.header.h = (uint32_t) h;
    g_ext_cover_dsc.header.stride = (uint32_t) w * 2u;
    g_ext_cover_dsc.data_size = (uint32_t) w * (uint32_t) h * 2u;
    g_ext_cover_dsc.data = (const uint8_t *) px;
    snprintf(g_ext_cover_path, sizeof(g_ext_cover_path), "%s", path);
    g_ext_cover_valid = true;
    return &g_ext_cover_dsc;
}

typedef enum {
    NP_EXT_NONE = 0,
    NP_EXT_AIRPLAY = 1,
    NP_EXT_DLNA = 2,
    NP_EXT_BT_DAC = 3,
    NP_EXT_MEDIA = 4,
} np_ext_kind_t;

typedef struct {
    np_ext_kind_t kind;
    const char * heading;
    const char * title;
    const char * artist;
    const char * album;
    const char * cover_path;
    const char * badge_text;
    uint32_t badge_color;
    char spec[96];
    bool playing;
    bool buffering;
    bool can_seek;
    uint64_t pos_ms;
    uint64_t dur_ms;
} np_ext_info_t;

static bool bt_dac_should_show(void)
{
    if (!shelf_ui_bt_dac_show_np()) return false;
    if (!g_bt_dac_st.dac_mode) return false;
    if (g_bt_dac_st.dac_audio_suspended) return false;
    return g_bt_dac_st.dac_receiving || g_bt_dac_st.dac_phone_control ||
           g_bt_dac_st.dac_title[0] != '\0';
}

static bool bt_dac_is_playing(void)
{
    return strcasecmp(g_bt_dac_st.dac_status, "playing") == 0;
}

static void media_lyrics_sync(void)
{
    unsigned rev = shelf_ui_lyrics_config_rev();
    if (!g_media_st.active || !g_media_st.lrc_path[0]) {
        if (g_media_lyrics_path[0]) {
            shelf_lyrics_free(&g_media_lyrics);
            g_media_lyrics_path[0] = '\0';
            g_media_lyrics_key[0] = '\0';
        }
        return;
    }
    if (strcmp(g_media_lyrics_path, g_media_st.lrc_path) == 0 &&
        g_media_lyrics_cfg_rev == rev)
        return;
    shelf_lyrics_free(&g_media_lyrics);
    g_media_lyrics_path[0] = '\0';
    g_media_lyrics_key[0] = '\0';
    FILE * f = fopen(g_media_st.lrc_path, "rb");
    if (!f) return;
    if (fseek(f, 0, SEEK_END) != 0) { fclose(f); return; }
    long sz = ftell(f);
    if (sz <= 0 || sz > 256 * 1024) { fclose(f); return; }
    if (fseek(f, 0, SEEK_SET) != 0) { fclose(f); return; }
    char * buf = (char *) malloc((size_t) sz + 1);
    if (!buf) { fclose(f); return; }
    size_t got = fread(buf, 1, (size_t) sz, f);
    fclose(f);
    buf[got] = '\0';
    shelf_lyrics_parse_string(buf, &g_media_lyrics);
    free(buf);
    snprintf(g_media_lyrics_path, sizeof(g_media_lyrics_path), "%s", g_media_st.lrc_path);
    g_media_lyrics_cfg_rev = rev;
    snprintf(g_media_lyrics_key, sizeof(g_media_lyrics_key), "MED|%u|%s", rev, g_media_lyrics_path);
}

static void np_ext_refresh_states(void)
{
    shelf_bt_get_state(&g_bt_dac_st);
    shelf_dlna_get_state(&g_dlna_st);
    shelf_airplay_get_state(&g_airplay_st);
    shelf_media_get_state(&g_media_st);
    media_lyrics_sync();
}

static np_ext_kind_t np_ext_get(np_ext_info_t * out)
{
    if (out) memset(out, 0, sizeof(*out));
    if (g_media_st.active) {
        if (out) {
            out->kind = NP_EXT_MEDIA;
            const char * b = g_media_st.badge[0] ? g_media_st.badge : "在线";
            snprintf(g_media_heading_buf, sizeof(g_media_heading_buf), "%s · %s",
                     g_media_st.buffering ? "正在缓冲" : "正在播放", b);
            out->heading = g_media_heading_buf;
            out->title = g_media_st.title[0] ? g_media_st.title : "在线音频";
            out->artist = g_media_st.artist[0] ? g_media_st.artist :
                          (g_media_st.buffering ? "正在缓冲音频…" : b);
            out->album = g_media_st.album;
            out->cover_path = g_media_st.cover_path;
            out->badge_text = b;
            out->badge_color = g_media_st.badge_color ? g_media_st.badge_color : 0xEC4141;
            if (g_media_st.buffering)
                snprintf(out->spec, sizeof(out->spec), "%s 缓冲中…", b);
            else if (g_media_st.format[0])
                snprintf(out->spec, sizeof(out->spec), "%s · %s", b, g_media_st.format);
            else
                snprintf(out->spec, sizeof(out->spec), "%s 在线播放", b);
            out->playing = g_media_st.playing;
            out->buffering = g_media_st.buffering;
            out->can_seek = !g_media_st.buffering &&
                            (g_media_st.caps & SHELF_MEDIA_CAP_SEEK) != 0 &&
                            g_media_st.duration_ms > 0;
            out->pos_ms = g_media_st.position_ms;
            out->dur_ms = g_media_st.duration_ms;
        }
        return NP_EXT_MEDIA;
    }
    if (g_airplay_st.streaming) {
        if (out) {
            out->kind = NP_EXT_AIRPLAY;
            out->heading = "正在播放 · AirPlay";
            out->title = g_airplay_st.title[0] ? g_airplay_st.title : "AirPlay 音频";
            out->artist = g_airplay_st.artist[0] ? g_airplay_st.artist : "隔空投送";
            out->album = g_airplay_st.album;
            out->cover_path = g_airplay_st.cover_path;
            out->badge_text = "AirPlay";
            out->badge_color = 0x6EC6FF;
            snprintf(out->spec, sizeof(out->spec), "AirPlay · 44.1kHz PCM");
            out->playing = true;
            out->buffering = false;
            out->can_seek = false;
            out->pos_ms = g_airplay_st.position_ms;
            out->dur_ms = g_airplay_st.duration_ms;
        }
        return NP_EXT_AIRPLAY;
    }
    if (g_dlna_st.playing) {
        if (out) {
            out->kind = NP_EXT_DLNA;
            out->heading = g_dlna_st.buffering ? "正在缓冲 · DLNA" : "正在播放 · DLNA";
            out->title = g_dlna_st.title[0] ? g_dlna_st.title : "DLNA 音频";
            out->artist = g_dlna_st.artist[0] ? g_dlna_st.artist :
                          (g_dlna_st.buffering ? "正在缓冲音频…" : "DLNA 无线投送");
            out->album = g_dlna_st.album;
            out->cover_path = g_dlna_st.cover_path;
            out->badge_text = "DLNA";
            out->badge_color = 0x5AD2C5;
            if (g_dlna_st.buffering)
                snprintf(out->spec, sizeof(out->spec), "DLNA 缓冲中…");
            else if (g_dlna_st.format[0] && strcasecmp(g_dlna_st.format, "DLNA") != 0)
                snprintf(out->spec, sizeof(out->spec), "DLNA · %s", g_dlna_st.format);
            else
                snprintf(out->spec, sizeof(out->spec), "DLNA 无线投送");
            out->playing = !g_dlna_st.paused;
            out->buffering = g_dlna_st.buffering;
            out->can_seek = !g_dlna_st.buffering && g_dlna_st.duration_ms > 0;
            out->pos_ms = g_dlna_st.position_ms;
            out->dur_ms = g_dlna_st.duration_ms;
        }
        return NP_EXT_DLNA;
    }
    if (bt_dac_should_show()) {
        if (out) {
            out->kind = NP_EXT_BT_DAC;
            out->heading = "正在播放 · 蓝牙DAC";
            out->title = g_bt_dac_st.dac_title[0] ? g_bt_dac_st.dac_title : "蓝牙音频";
            out->artist = g_bt_dac_st.dac_artist[0] ? g_bt_dac_st.dac_artist :
                          (g_bt_dac_st.conn_name[0] ? g_bt_dac_st.conn_name : "蓝牙DAC");
            out->album = g_bt_dac_st.dac_album;
            out->cover_path = g_bt_dac_st.dac_art_path;
            out->badge_text = "BT DAC";
            out->badge_color = 0xB8A6F8;
            snprintf(out->spec, sizeof(out->spec), "蓝牙无线音频");
            out->playing = bt_dac_is_playing();
            out->buffering = false;
            out->can_seek = false;
            out->pos_ms = g_bt_dac_st.dac_position_ms;
            out->dur_ms = g_bt_dac_st.dac_duration_ms;
        }
        return NP_EXT_BT_DAC;
    }
    return NP_EXT_NONE;
}

static bool bt_lyrics_cache_path(const char * title, const char * artist,
                                 char * out, size_t out_cap)
{
    if (!title || !title[0] || strcmp(title, "蓝牙音频") == 0) return false;
    uint64_t h = 14695981039346656037ull;
    const char * parts[2] = { title, artist ? artist : "" };
    for (int p = 0; p < 2; p++) {
        for (const unsigned char * s = (const unsigned char *) parts[p]; *s; s++) {
            unsigned char c = *s;
            if (c >= 'A' && c <= 'Z') c = (unsigned char) (c - 'A' + 'a');
            if (c == ' ' || c == '\t' || c == '\r' || c == '\n') continue;
            h ^= (uint64_t) c;
            h *= 1099511628211ull;
        }
        h ^= (uint64_t) '|';
        h *= 1099511628211ull;
    }
    char rel[96];
    snprintf(rel, sizeof(rel), "/data/bt_lyrics/%016llx.lrc", (unsigned long long) h);
    shelf_path(out, out_cap, rel);
    return true;
}

static void bt_format_lyric_slot(int idx)
{
    if (idx < 0 || idx >= BT_LYRIC_CAP) return;
    snprintf(g_bt_lyric_buf[idx], sizeof(g_bt_lyric_buf[idx]), "%s", g_bt_lyric_raw[idx]);
    /* Cached tracks use real song timestamps so seeking/progress stays synced;
     * live first-time streaming uses monotonic synthetic timestamps so the
     * newest incoming line never jumps when AVRCP position jitters. */
    g_bt_lyric_lines[idx].time_ms = g_bt_lyrics_from_cache
        ? g_bt_lyric_ts[idx]
        : (uint64_t) (idx + 1) * 1000ull;
    if (shelf_ui_lyrics_split_trans() && shelf_ui_lyrics_smart_split()) {
        int n = shelf_lyrics_split_inline(g_bt_lyric_buf[idx],
                                          g_bt_lyric_lines[idx].sub,
                                          SHELF_LYRIC_MAX_SUB);
        if (n <= 0) {
            g_bt_lyric_lines[idx].sub[0] = g_bt_lyric_buf[idx];
            n = 1;
        }
        g_bt_lyric_lines[idx].sub_count = n;
        shelf_lyrics_apply_lang_order(g_bt_lyric_lines[idx].sub, n,
                                      shelf_ui_lyrics_sys_lang_first());
    } else {
        g_bt_lyric_lines[idx].sub[0] = g_bt_lyric_buf[idx];
        g_bt_lyric_lines[idx].sub_count = 1;
    }
    g_bt_lyric_lines[idx].text = g_bt_lyric_lines[idx].sub[0];
}

typedef struct {
    char name[48];
    time_t mtime;
} bt_cache_ent_t;

static int bt_cache_ent_cmp(const void * a, const void * b)
{
    const bt_cache_ent_t * ea = (const bt_cache_ent_t *) a;
    const bt_cache_ent_t * eb = (const bt_cache_ent_t *) b;
    if (ea->mtime < eb->mtime) return -1;
    if (ea->mtime > eb->mtime) return 1;
    return strcmp(ea->name, eb->name);
}

static void bt_lyrics_cache_enforce_lru(int max_entries)
{
    if (max_entries < 50) max_entries = 50;
    char dir[640];
    shelf_path(dir, sizeof(dir), "/data/bt_lyrics");
    DIR * d = opendir(dir);
    if (!d) return;
    int cap = 128, cnt = 0;
    bt_cache_ent_t * arr = (bt_cache_ent_t *) malloc((size_t) cap * sizeof(*arr));
    if (!arr) { closedir(d); return; }
    struct dirent * e;
    while ((e = readdir(d)) != NULL) {
        size_t n = strlen(e->d_name);
        if (n < 5 || strcmp(e->d_name + n - 4, ".lrc") != 0) continue;
        if (cnt >= cap) {
            cap *= 2;
            bt_cache_ent_t * nb = (bt_cache_ent_t *) realloc(arr, (size_t) cap * sizeof(*arr));
            if (!nb) break;
            arr = nb;
        }
        char full[720];
        snprintf(full, sizeof(full), "%s/%s", dir, e->d_name);
        struct stat st;
        time_t mt = (stat(full, &st) == 0) ? st.st_mtime : 0;
        snprintf(arr[cnt].name, sizeof(arr[cnt].name), "%s", e->d_name);
        arr[cnt].mtime = mt;
        cnt++;
    }
    closedir(d);
    if (cnt > max_entries) {
        qsort(arr, (size_t) cnt, sizeof(*arr), bt_cache_ent_cmp);
        int del = cnt - max_entries;
        for (int i = 0; i < del; i++) {
            char full[720];
            snprintf(full, sizeof(full), "%s/%s", dir, arr[i].name);
            unlink(full);
        }
    }
    free(arr);
}

static void bt_lyrics_cache_stats(int * out_count, uint64_t * out_bytes)
{
    int cnt = 0;
    uint64_t bytes = 0;
    char dir[640];
    shelf_path(dir, sizeof(dir), "/data/bt_lyrics");
    DIR * d = opendir(dir);
    if (d) {
        struct dirent * e;
        while ((e = readdir(d)) != NULL) {
            size_t n = strlen(e->d_name);
            if (n < 5 || strcmp(e->d_name + n - 4, ".lrc") != 0) continue;
            char full[720];
            snprintf(full, sizeof(full), "%s/%s", dir, e->d_name);
            struct stat st;
            if (stat(full, &st) == 0) {
                cnt++;
                bytes += (uint64_t) st.st_size;
            }
        }
        closedir(d);
    }
    if (out_count) *out_count = cnt;
    if (out_bytes) *out_bytes = bytes;
}

static void bt_lyrics_cache_clear_all(void)
{
    char dir[640];
    shelf_path(dir, sizeof(dir), "/data/bt_lyrics");
    DIR * d = opendir(dir);
    if (d) {
        struct dirent * e;
        while ((e = readdir(d)) != NULL) {
            size_t n = strlen(e->d_name);
            if (n < 5 || strcmp(e->d_name + n - 4, ".lrc") != 0) continue;
            char full[720];
            snprintf(full, sizeof(full), "%s/%s", dir, e->d_name);
            unlink(full);
        }
        closedir(d);
    }
    g_bt_lyrics_dirty = false;
    g_bt_lyrics_from_cache = false;
}

static void bt_lyrics_cache_set_limit(int v)
{
    shelf_ui_set_bt_lyrics_cache_max(v);
    bt_lyrics_cache_enforce_lru(shelf_ui_bt_lyrics_cache_max());
}

static bool pak_cover_cache_always_on(void) { return true; }
static void pak_cover_cache_stats(int * out_count, uint64_t * out_bytes)
{
    shelf_pak_stats_t st;
    shelf_cover_pak_get_stats(&st);
    if (out_count) *out_count = (int) st.hit_entries;
    if (out_bytes) *out_bytes = st.pak_bytes;
}
static void pak_cover_cache_clear(void)
{
    shelf_cover_pak_clear_disk();
    shelf_audio_state_t ast;
    if (shelf_audio_read_state(&ast) && ast.db_rev > 0)
        shelf_cover_pak_sync_db(ast.db_rev);
}

static const shelf_persist_item_t g_music_persist_items[] = {
    {
        .id = "bt_lyrics_cache",
        .title = "蓝牙 DAC 歌词缓存",
        .toggle_title = "开启歌词缓存",
        .limit_title = "缓存条目数",
        .limit_unit = "首",
        .note = "缓存来自蓝牙播放端的歌词，以便重复播放时可以快速匹配并显示全量歌词。",
        .limit_min = 50,
        .limit_max = 1000,
        .limit_step = 50,
        .get_enabled = shelf_ui_bt_lyrics_cache_enabled,
        .set_enabled = shelf_ui_set_bt_lyrics_cache_enabled,
        .get_limit = shelf_ui_bt_lyrics_cache_max,
        .set_limit = bt_lyrics_cache_set_limit,
        .get_stats = bt_lyrics_cache_stats,
        .clear_cache = bt_lyrics_cache_clear_all,
    },
    {
        .id = "cover_pak_cache",
        .title = "专辑封面磁盘缓存",
        .toggle_title = "启用封面缓存",
        .limit_title = NULL,
        .limit_unit = "张",
        .note = "预烘焙 76px 与 164px 双级封面包（.pak），实现曲库列表零解码丝滑滚动。清除后会在后台静默重建。",
        .limit_min = 0,
        .limit_max = 0,
        .limit_step = 0,
        .get_enabled = pak_cover_cache_always_on,
        .set_enabled = NULL,
        .get_limit = NULL,
        .set_limit = NULL,
        .get_stats = pak_cover_cache_stats,
        .clear_cache = pak_cover_cache_clear,
    },
};

static const shelf_persist_app_t g_music_persist_app = {
    .app_id = "music",
    .app_name = "音乐",
    .icon_fallback = "music_note",
    .items = g_music_persist_items,
    .item_count = (int) (sizeof(g_music_persist_items) / sizeof(g_music_persist_items[0])),
};
SHELF_PERSIST_REGISTER(g_music_persist_app);

static void bt_lyrics_cache_save(void)
{
    if (!g_bt_lyrics_dirty || g_bt_lyrics.count <= 0) return;
    if (!shelf_ui_bt_lyrics_cache_enabled()) {
        g_bt_lyrics_dirty = false;
        return;
    }
    char dir[640], path[640], tmp[656];
    if (!bt_lyrics_cache_path(g_bt_lyrics_title, g_bt_lyrics_artist, path, sizeof(path))) {
        g_bt_lyrics_dirty = false;
        return;
    }
    shelf_path(dir, sizeof(dir), "/data");
    mkdir(dir, 0755);
    shelf_path(dir, sizeof(dir), "/data/bt_lyrics");
    mkdir(dir, 0755);
    bool is_new = (access(path, F_OK) != 0);
    snprintf(tmp, sizeof(tmp), "%s.tmp", path);
    FILE * f = fopen(tmp, "wb");
    if (!f) return;
    fprintf(f, "[ti:%s]\n[ar:%s]\n", g_bt_lyrics_title, g_bt_lyrics_artist);
    for (int i = 0; i < g_bt_lyrics.count; i++) {
        uint64_t ms = g_bt_lyric_ts[i];
        unsigned mm = (unsigned) (ms / 60000ull);
        unsigned ss = (unsigned) ((ms % 60000ull) / 1000ull);
        unsigned cs = (unsigned) ((ms % 1000ull) / 10ull);
        fprintf(f, "[%02u:%02u.%02u]%s\n", mm, ss, cs, g_bt_lyric_raw[i]);
    }
    fclose(f);
    rename(tmp, path);
    g_bt_lyrics_dirty = false;
    if (is_new) bt_lyrics_cache_enforce_lru(shelf_ui_bt_lyrics_cache_max());
}

static bool bt_lyrics_cache_load(const char * title, const char * artist)
{
    if (!shelf_ui_bt_lyrics_cache_enabled()) return false;
    char path[640];
    if (!bt_lyrics_cache_path(title, artist, path, sizeof(path))) return false;
    FILE * f = fopen(path, "rb");
    if (!f) return false;
    int cnt = 0;
    char line[256];
    while (cnt < BT_LYRIC_CAP && fgets(line, sizeof(line), f)) {
        size_t len = strlen(line);
        while (len > 0 && (line[len - 1] == '\n' || line[len - 1] == '\r'))
            line[--len] = '\0';
        if (line[0] != '[') continue;
        unsigned mm = 0, ss = 0, cs = 0;
        int nread = 0;
        if (sscanf(line, "[%u:%u.%u]%n", &mm, &ss, &cs, &nread) < 3 || nread <= 0)
            continue;
        const char * txt = line + nread;
        while (*txt == ' ' || *txt == '\t') txt++;
        if (!*txt) continue;
        g_bt_lyric_ts[cnt] = (uint64_t) mm * 60000ull + (uint64_t) ss * 1000ull + (uint64_t) cs * 10ull;
        snprintf(g_bt_lyric_raw[cnt], sizeof(g_bt_lyric_raw[cnt]), "%s", txt);
        cnt++;
    }
    fclose(f);
    if (cnt <= 0) return false;
    /* Touch mtime so LRU keeps frequently played songs cached. */
    utime(path, NULL);
    g_bt_lyrics.count = cnt;
    g_bt_lyrics_from_cache = true;
    g_bt_lyrics_live_idx = -1;
    for (int i = 0; i < cnt; i++)
        bt_format_lyric_slot(i);
    g_bt_lyrics.lines = g_bt_lyric_lines;
    g_bt_lyrics.synced = true;
    shelf_log("music UI: loaded %d cached BT lyrics for %s", cnt, title);
    return true;
}

static uint64_t bt_lyrics_display_pos_ms(void)
{
    if (g_bt_lyrics.count <= 0) return g_bt_dac_st.dac_position_ms;
    if (g_bt_lyrics_from_cache) {
        if (g_bt_lyrics_live_idx >= 0 && g_bt_lyrics_live_idx < g_bt_lyrics.count)
            return g_bt_lyric_lines[g_bt_lyrics_live_idx].time_ms;
        return g_bt_dac_st.dac_position_ms;
    }
    return (uint64_t) g_bt_lyrics.count * 1000ull;
}

static void bt_lyrics_sync(void)
{
    if (!bt_dac_should_show()) {
        if (g_bt_lyrics_dirty) bt_lyrics_cache_save();
        /* Only clear RAM cache when BT DAC mode itself is turned OFF;
         * keep current song's cached lyrics alive across home/app switches! */
        if (!g_bt_dac_st.dac_mode) {
            g_bt_lyrics.count = 0;
            g_bt_lyrics_track[0] = '\0';
            g_bt_lyrics_last[0] = '\0';
            g_bt_lyrics_from_cache = false;
            g_bt_lyrics_live_idx = -1;
        }
        return;
    }
    unsigned cfg_rev = shelf_ui_lyrics_config_rev();
    char tk[256];
    snprintf(tk, sizeof(tk), "%s|%s|%u", g_bt_dac_st.dac_title,
             g_bt_dac_st.dac_artist, g_bt_dac_st.dac_duration_ms);
    if (strcmp(tk, g_bt_lyrics_track) != 0) {
        if (g_bt_lyrics_dirty) bt_lyrics_cache_save();
        snprintf(g_bt_lyrics_track, sizeof(g_bt_lyrics_track), "%s", tk);
        snprintf(g_bt_lyrics_title, sizeof(g_bt_lyrics_title), "%s", g_bt_dac_st.dac_title);
        snprintf(g_bt_lyrics_artist, sizeof(g_bt_lyrics_artist), "%s", g_bt_dac_st.dac_artist);
        g_bt_lyrics.count = 0;
        g_bt_lyrics.lines = g_bt_lyric_lines;
        g_bt_lyrics.synced = true;
        g_bt_lyrics_last[0] = '\0';
        g_bt_lyrics_from_cache = false;
        g_bt_lyrics_dirty = false;
        g_bt_lyrics_live_idx = -1;
        g_bt_lyrics_cfg_rev = cfg_rev;
        bt_lyrics_cache_load(g_bt_lyrics_title, g_bt_lyrics_artist);
        snprintf(g_bt_lyrics_key, sizeof(g_bt_lyrics_key), "bt:%u:%s",
                 ++g_bt_lyrics_seq, tk);
    } else if (g_bt_lyrics_cfg_rev != cfg_rev) {
        g_bt_lyrics_cfg_rev = cfg_rev;
        for (int i = 0; i < g_bt_lyrics.count; i++)
            bt_format_lyric_slot(i);
        g_bt_lyrics.lines = g_bt_lyric_lines;
        g_bt_lyrics.synced = true;
        snprintf(g_bt_lyrics_key, sizeof(g_bt_lyrics_key), "bt:%u:%s",
                 ++g_bt_lyrics_seq, tk);
    }
    if (g_bt_dac_st.dac_lyric[0] &&
        strcmp(g_bt_dac_st.dac_lyric, g_bt_lyrics_last) != 0 &&
        strcmp(g_bt_dac_st.dac_lyric, g_bt_dac_st.dac_title) != 0) {
        snprintf(g_bt_lyrics_last, sizeof(g_bt_lyrics_last), "%s",
                 g_bt_dac_st.dac_lyric);
        uint64_t pos = g_bt_dac_st.dac_position_ms;

        if (g_bt_lyrics_from_cache && g_bt_lyrics.count > 0) {
            /* Match incoming live lyric against cached lines (closest in time) */
            int best = -1;
            uint64_t best_diff = UINT64_MAX;
            for (int i = 0; i < g_bt_lyrics.count; i++) {
                if (strcmp(g_bt_lyric_raw[i], g_bt_dac_st.dac_lyric) == 0) {
                    uint64_t d = pos > g_bt_lyric_ts[i] ? pos - g_bt_lyric_ts[i] : g_bt_lyric_ts[i] - pos;
                    if (best < 0 || d < best_diff) { best = i; best_diff = d; }
                }
            }
            if (best >= 0) {
                g_bt_lyrics_live_idx = best;
            } else if (g_bt_lyrics.count < BT_LYRIC_CAP) {
                /* New line not yet in cache: insert in timestamp order & save */
                int ins = g_bt_lyrics.count;
                if (pos > 0) {
                    while (ins > 0 && g_bt_lyric_ts[ins - 1] > pos) ins--;
                } else if (g_bt_lyrics.count > 0) {
                    pos = g_bt_lyric_ts[g_bt_lyrics.count - 1] + 2000ull;
                }
                for (int i = g_bt_lyrics.count; i > ins; i--) {
                    snprintf(g_bt_lyric_raw[i], sizeof(g_bt_lyric_raw[i]), "%s", g_bt_lyric_raw[i - 1]);
                    g_bt_lyric_ts[i] = g_bt_lyric_ts[i - 1];
                }
                snprintf(g_bt_lyric_raw[ins], sizeof(g_bt_lyric_raw[ins]), "%s", g_bt_dac_st.dac_lyric);
                g_bt_lyric_ts[ins] = pos;
                g_bt_lyrics.count++;
                for (int i = 0; i < g_bt_lyrics.count; i++)
                    bt_format_lyric_slot(i);
                g_bt_lyrics.lines = g_bt_lyric_lines;
                g_bt_lyrics_live_idx = ins;
                g_bt_lyrics_dirty = true;
                snprintf(g_bt_lyrics_key, sizeof(g_bt_lyrics_key), "bt:%u:%s",
                         ++g_bt_lyrics_seq, tk);
                bt_lyrics_cache_save();
            }
        } else {
            /* First-time live streaming: avoid immediate duplicate packets */
            bool dup = false;
            int start = g_bt_lyrics.count > 3 ? g_bt_lyrics.count - 3 : 0;
            for (int i = start; i < g_bt_lyrics.count; i++) {
                if (strcmp(g_bt_lyric_raw[i], g_bt_dac_st.dac_lyric) == 0) {
                    dup = true;
                    break;
                }
            }
            if (!dup) {
                if (g_bt_lyrics.count > 0 && pos <= g_bt_lyric_ts[g_bt_lyrics.count - 1])
                    pos = g_bt_lyric_ts[g_bt_lyrics.count - 1] + 1500ull;
                if (g_bt_lyrics.count < BT_LYRIC_CAP) {
                    /* Incremental append: keep g_bt_lyrics_key stable so lyrics_view
                     * appends only the new row without resetting scroll_y. */
                    int idx = g_bt_lyrics.count++;
                    snprintf(g_bt_lyric_raw[idx], sizeof(g_bt_lyric_raw[idx]), "%s",
                             g_bt_dac_st.dac_lyric);
                    g_bt_lyric_ts[idx] = pos;
                    bt_format_lyric_slot(idx);
                    g_bt_lyrics.lines = g_bt_lyric_lines;
                    g_bt_lyrics.synced = true;
                } else {
                    for (int i = 0; i < BT_LYRIC_CAP - 1; i++) {
                        snprintf(g_bt_lyric_raw[i], sizeof(g_bt_lyric_raw[i]), "%s",
                                 g_bt_lyric_raw[i + 1]);
                        g_bt_lyric_ts[i] = g_bt_lyric_ts[i + 1];
                    }
                    snprintf(g_bt_lyric_raw[BT_LYRIC_CAP - 1],
                             sizeof(g_bt_lyric_raw[BT_LYRIC_CAP - 1]), "%s",
                             g_bt_dac_st.dac_lyric);
                    g_bt_lyric_ts[BT_LYRIC_CAP - 1] = pos;
                    for (int i = 0; i < BT_LYRIC_CAP; i++)
                        bt_format_lyric_slot(i);
                    g_bt_lyrics.lines = g_bt_lyric_lines;
                    g_bt_lyrics.synced = true;
                    snprintf(g_bt_lyrics_key, sizeof(g_bt_lyrics_key), "bt:%u:%s",
                             ++g_bt_lyrics_seq, tk);
                }
                g_bt_lyrics_dirty = true;
                bt_lyrics_cache_save();
            }
        }
    }
}

void shelf_music_ui_bt_lyrics_bg_tick(void)
{
    uint32_t now = lv_tick_get();
    if (now - g_bt_bg_last_tick < 400) return;
    g_bt_bg_last_tick = now;
    shelf_bt_get_state(&g_bt_dac_st);
    bt_lyrics_sync();
}

static void music_take_local_focus(void)
{
    if (g_bt_dac_st.dac_mode && !g_bt_dac_st.dac_audio_suspended) {
        shelf_bt_dac_suspend_audio();
    }
    if (shelf_dlna_is_playing()) {
        shelf_dlna_suspend_audio();
    }
    if (shelf_airplay_is_streaming()) {
        shelf_airplay_suspend_audio();
    }
    if (shelf_media_is_active()) {
        shelf_media_suspend_audio();
    }
    np_ext_refresh_states();
}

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
static uint32_t g_mode_lock_until;
static uint64_t g_duration_ms;
static row_slot_t g_row_slots[LIST_POOL];
static int g_row_track[LIST_POOL];
static shelf_audio_track_t * g_tracks;
static int g_track_count;
static int g_list_state; /* 0 unknown, 1 missing, 2 empty, 3 loaded */
static uint32_t g_loaded_db_rev;
static lv_obj_t * g_scan_overlay;
static lv_obj_t * g_scan_ov_bar;
static lv_obj_t * g_scan_ov_count;
static lv_obj_t * g_scan_ov_sub;
static int g_scan_ov_pulse;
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
static char g_home_artist_cache[256];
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
static bool g_cover_loading;
static bool g_cover_is_preview;
static uint32_t g_cover_gen;
static int g_prefetched_for_track = -1;
static char g_wps_xml_cov_id[840];

static lv_obj_t * g_token_tip;
static lv_obj_t * g_token_tip_go;
static lv_obj_t * g_token_tip_hide;
static bool g_token_tip_seen_loaded;
static bool g_token_tip_seen_cache;
static bool token_tip_seen(void);
static void token_tip_build(lv_obj_t * parent);
static void token_tip_update_visibility(void);
static lv_obj_t * g_wps_root;
static lv_obj_t * g_wps_bg_img;
static uint16_t * g_wps_bg_pixels;
static lv_image_dsc_t g_wps_bg_dsc;
static char g_wps_bg_key[900];
static lv_obj_t * g_wps_cover;
static lv_obj_t * g_wps_cover_img;
static lv_obj_t * g_wps_cover_art;
static lv_obj_t * g_wps_cover_art_label;
static lv_obj_t * g_wps_cover_art_emblem;
static lv_obj_t * g_wps_cover_title;
static lv_obj_t * g_wps_title;
static lv_obj_t * g_wps_q_badge;
static lv_obj_t * g_wps_q_lbl;
static int g_wps_q_badge_w = 56;
static lv_obj_t * g_wps_spec_lbl;
static lv_obj_t * g_wps_artist;
static lv_obj_t * g_wps_album;
static lv_obj_t * g_wps_mini_lyr_box;
static lv_obj_t * g_wps_mini_lyr_pri;
static lv_obj_t * g_wps_mini_lyr_sub;
static lv_obj_t * g_wps_controls_box;
static lv_obj_t * g_wps_slider;
static bool g_wps_slider_dragging;
static uint64_t g_wps_dur_ms;
static bool g_wps_seek_lock;
static uint64_t g_wps_seek_target_ms;
static uint32_t g_wps_seek_start_tick;
static int g_wps_seek_track_id = -1;
static lv_obj_t * g_wps_mode_icon;
static lv_obj_t * g_wps_mode_badge;
static lv_obj_t * g_wps_fav_icon;
static const shelf_app_t * g_music_app_ref;

/* Shared 3-bar animated equalizer badge for active song/album/artist cards
 * and the morphed Now-Playing floating button. */
typedef struct {
    lv_obj_t * wrap;
    lv_obj_t * bars[3];
    int max_h;
} eq_bars_t;

static int g_playing_track = -1;
static bool g_playing_is_playing = false;
static lv_timer_t * g_eq_anim_timer = NULL;
static uint32_t g_eq_anim_phase = 0;

static lv_obj_t * ui_obj(lv_obj_t * parent, int x, int y, int w, int h);
static void browse_build(lv_obj_t * parent);
static void album_page_build(lv_obj_t * parent);
static void build_music_view(lv_obj_t * parent, const shelf_app_t * app);
static void col_locate_refresh_visual(void);
static void music_on_list_loaded_views(void);

static void eq_bars_init(eq_bars_t * eq, lv_obj_t * parent,
                         int x, int y, int w, int h,
                         uint32_t bar_color, uint32_t pill_color, lv_opa_t pill_opa, int radius)
{
    memset(eq, 0, sizeof(*eq));
    eq->wrap = ui_obj(parent, x, y, w, h);
    lv_obj_clear_flag(eq->wrap, LV_OBJ_FLAG_CLICKABLE);
    if (pill_opa > 0) {
        lv_obj_set_style_bg_color(eq->wrap, lv_color_hex(pill_color), 0);
        lv_obj_set_style_bg_opa(eq->wrap, pill_opa, 0);
        lv_obj_set_style_radius(eq->wrap, radius, 0);
    }
    int bw = 3, gap = 3;
    int total_w = bw * 3 + gap * 2;
    int bx0 = (w - total_w) / 2;
    int pad_v = pill_opa > 0 ? 5 : 3;
    int mh = h - pad_v * 2;
    if (mh < 8) mh = 8;
    eq->max_h = mh;
    for (int i = 0; i < 3; i++) {
        lv_obj_t * b = ui_obj(eq->wrap, bx0 + i * (bw + gap), h - pad_v - 6, bw, 6);
        lv_obj_clear_flag(b, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_set_style_bg_color(b, lv_color_hex(bar_color), 0);
        lv_obj_set_style_bg_opa(b, LV_OPA_COVER, 0);
        lv_obj_set_style_radius(b, 2, 0);
        eq->bars[i] = b;
    }
    lv_obj_add_flag(eq->wrap, LV_OBJ_FLAG_HIDDEN);
}

static void eq_bars_apply_phase(eq_bars_t * eq, uint32_t phase, bool playing)
{
    if (!eq || !eq->wrap || lv_obj_has_flag(eq->wrap, LV_OBJ_FLAG_HIDDEN)) return;
    static const uint8_t lut[12][3] = {
        { 35,  95,  55},
        { 55,  80,  85},
        { 85,  50, 100},
        {100,  35,  70},
        { 75,  65,  40},
        { 45,  95,  60},
        { 30,  70,  90},
        { 65,  45,  75},
        { 95,  80,  45},
        { 70, 100,  35},
        { 40,  60,  80},
        { 60,  35,  95},
    };
    int h_wrap = (int) lv_obj_get_height(eq->wrap);
    int pad_v = (h_wrap - eq->max_h) / 2;
    if (pad_v < 2) pad_v = 2;
    const uint8_t * pct = lut[phase % 12];
    for (int i = 0; i < 3; i++) {
        if (!eq->bars[i]) continue;
        int bh = playing ? (eq->max_h * pct[i] / 100)
                         : (i == 1 ? (eq->max_h * 52 / 100) : (eq->max_h * 34 / 100));
        if (bh < 4) bh = 4;
        if (bh > eq->max_h) bh = eq->max_h;
        lv_obj_set_y(eq->bars[i], h_wrap - pad_v - bh);
        lv_obj_set_height(eq->bars[i], bh);
    }
}

static void sync_all_mode_visuals(const char * mode);
static void sync_all_favorite_visuals(const shelf_audio_state_t * st);
static void toggle_current_favorite_cb(lv_event_t * e);
static void eq_anim_refresh_all(void);
static void ensure_browse_built(void);
static void ensure_col_built(void);
static void ensure_album_page_built(void);
static void ensure_token_tip_built(void);
static void ensure_list_page_built(void);
static void queue_close(void);
static void queue_cancel_load_timer(void);
static void queue_raise_if_open(void);
static void queue_hide_immediate(void);
static void queue_destroy_objs(void);
static lv_obj_t * g_wps_lyrics_panel;
static shelf_lyrics_view_t * g_wps_lyr_view;
static lv_obj_t * g_wps_lyr_fade_top;
static lv_obj_t * g_wps_lyr_fade_bot;
static uint8_t * g_wps_lyr_fade_top_px;
static uint8_t * g_wps_lyr_fade_bot_px;
static lv_image_dsc_t g_wps_lyr_fade_top_dsc;
static lv_image_dsc_t g_wps_lyr_fade_bot_dsc;
static unsigned g_local_lyrics_cfg_rev;
static char g_lyrics_view_key[832];
static lv_obj_t * g_wps_play_icon;
static lv_obj_t * g_wps_progress_fill;
static lv_obj_t * g_wps_elapsed;
static lv_obj_t * g_wps_total;
static lv_obj_t * g_wps_back_btn;
static lv_obj_t * g_wps_down_btn;
static lv_obj_t * g_wps_queue_btn;
static int32_t g_wps_morph_t; /* 0 = Cover View, 1000 = Fullscreen Lyrics */
static bool g_wps_open;
static bool g_wps_lyrics_mode;
static int g_wps_layout;
static shelf_wps_xml_t * g_wps_xml;
static bool g_wps_xml_mode;
static char g_wps_xml_path[640];
static int g_wps_last_state = -1;
static int g_wps_lyrics_active = -2;
static char g_wps_lyrics_track_key[800];

static lv_obj_t * g_queue_sheet;
static lv_obj_t * g_queue_card;
static lv_obj_t * g_queue_handle;
static lv_obj_t * g_queue_title_lbl;
static lv_obj_t * g_queue_mode_btn;
static lv_obj_t * g_queue_mode_ic;
static lv_obj_t * g_queue_mode_lbl;
static lv_obj_t * g_queue_clear_btn;
static lv_obj_t * g_queue_clear_ic;
static lv_obj_t * g_queue_close_btn;
static lv_obj_t * g_queue_close_ic;
static lv_obj_t * g_queue_list;
static lv_obj_t * g_queue_count_label;
static lv_obj_t * g_queue_confirm;
static bool g_queue_sheet_open;
static bool g_queue_dark_mode = true;
static int g_queue_drag_y0;
static bool g_queue_drag_fired;
static bool g_music_ui_paused;
static int g_queue_last_count = -1;
static int g_queue_last_qpos = -1;
static int g_queue_last_state = -1;
static int g_queue_last_selected = -1;

static void music_sync_lyrics_keep_awake(void)
{
    bool lyrics_ui = false;
    if (g_wps_open && g_wps_lyrics_mode && (g_wps_overlay_mode || !g_music_ui_paused)) {
        lyrics_ui = true;
    } else if (!g_wps_open && !g_music_ui_paused && g_lyrics_open &&
               g_lyrics_panel &&
               !lv_obj_has_flag(g_lyrics_panel, LV_OBJ_FLAG_HIDDEN)) {
        lyrics_ui = true;
    }
    shelf_power_set_auto_sleep_inhibit(lyrics_ui && shelf_ui_lyrics_keep_awake());
}

/* Play Queue virtualized 12-slot row pool (full-list scroll, zero-destroy drag & swipe) */
#define QUEUE_ROW_W 460
#define QUEUE_ROW_H 76
#define QUEUE_ROW_PITCH 84
#define QUEUE_ROW_POOL 12
#define QUEUE_MAX_DOM 2048
#define QUEUE_META_CACHE 64

typedef struct {
    lv_obj_t * slot;
    lv_obj_t * del_ic;
    lv_obj_t * card;
    lv_obj_t * badge;
    lv_obj_t * num_lbl;
    lv_obj_t * eq_ic;
    lv_obj_t * title;
    lv_obj_t * artist;
    lv_obj_t * dh;
    lv_obj_t * dh_ic;
    int bound_qpos;
    int visual_pos;
} queue_pool_row_t;

typedef struct {
    int track_idx;
    char title[128];
    char artist[96];
} queue_meta_entry_t;

static int g_queue_indices[QUEUE_MAX_DOM];
static int g_queue_total_count;
static bool g_queue_is_media_mode;
static int g_queue_cur_pos = -1;
static queue_pool_row_t g_qpool[QUEUE_ROW_POOL];
static bool g_qpool_built;
static lv_obj_t * g_queue_spacer;
static lv_obj_t * g_queue_empty_box;
static lv_obj_t * g_queue_empty_ic;
static lv_obj_t * g_queue_empty_msg;
static lv_obj_t * g_queue_empty_btn;
static queue_meta_entry_t g_qmeta_cache[QUEUE_META_CACHE];

static bool g_qdrag_active;
static int g_qdrag_pool_idx = -1;
static int g_qdrag_orig_q;
static int g_qdrag_cur_q;
static int g_qdrag_start_pt_y;
static int g_qdrag_last_pt_y;
static int g_qdrag_base_y;
static int g_qdrag_cur_y;
static lv_timer_t * g_qdrag_scroll_timer;

static bool g_qswipe_active;
static bool g_qswipe_fired;
static int g_qswipe_pool_idx = -1;
static int g_qswipe_x0;
static int g_qswipe_y0;
static int g_qswipe_last_dx;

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
    music_take_local_focus();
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

static int g_qfb_last_q = -1;
static int g_qfb_last_qpos = -2;
static int g_qfb_last_tc = -1;
static int g_qfb_first_id = -1;

/* Lightweight single-track cache used when WPS runs in decoupled overlay mode
 * (opened from Control Center or Desktop Music Widget without loading the full
 * Music App track array g_tracks). */
static shelf_audio_track_t g_ov_local_track;
static int g_ov_local_tid = -2;
static int g_ov_local_total = -1;
static bool g_ov_local_valid = false;
static int g_ov_qfb_q = -1;
static int g_ov_qfb_qp = -2;
static int g_ov_qfb_tid = -1;
static int queue_fallback_track(const shelf_audio_state_t * st);

static int overlay_fallback_track_id(const shelf_audio_state_t * st)
{
    if (!st) return -1;
    if (st->track >= 0 && (st->total <= 0 || st->track < st->total))
        return st->track;
    int q = st->queue;
    int qp = st->qpos;
    if (q != g_ov_qfb_q || qp != g_ov_qfb_qp) {
        g_ov_qfb_q = q;
        g_ov_qfb_qp = qp;
        g_ov_qfb_tid = -1;
        if (q > 0) {
            int cap = q > 8192 ? 8192 : q;
            int * qids = (int *) malloc((size_t) cap * sizeof(int));
            int cnt = 0;
            if (qids && shelf_audio_read_queue(qids, cap, &cnt) && cnt > 0) {
                int filled = cnt < cap ? cnt : cap;
                int pick = (qp >= 0 && qp < filled) ? qids[qp] : qids[0];
                if (pick >= 0 && (st->total <= 0 || pick < st->total))
                    g_ov_qfb_tid = pick;
            }
            free(qids);
        }
    }
    return g_ov_qfb_tid;
}

static const shelf_audio_track_t * wps_resolve_local_track(const shelf_audio_state_t * st,
                                                           int * out_tid)
{
    if (out_tid) *out_tid = -1;
    if (g_tracks && g_track_count > 0) {
        int active_tid = (st && st->state != SHELF_AUDIO_STOPPED &&
                          st->track >= 0 && st->track < g_track_count)
                         ? st->track : -1;
        int tid = (active_tid >= 0) ? active_tid : queue_fallback_track(st);
        if (tid >= 0 && tid < g_track_count) {
            if (out_tid) *out_tid = tid;
            return &g_tracks[tid];
        }
        return NULL;
    }

    int tid = overlay_fallback_track_id(st);
    if (tid < 0) return NULL;
    int tot = st ? st->total : -1;
    if (!g_ov_local_valid || g_ov_local_tid != tid || g_ov_local_total != tot) {
        memset(&g_ov_local_track, 0, sizeof(g_ov_local_track));
        bool ok = shelf_audio_read_track(tid, &g_ov_local_track);
        g_ov_local_tid = tid;
        g_ov_local_total = tot;
        if (!ok && st && (st->title[0] || st->path[0])) {
            snprintf(g_ov_local_track.path, sizeof(g_ov_local_track.path), "%s", st->path);
            snprintf(g_ov_local_track.title, sizeof(g_ov_local_track.title), "%s", st->title);
            snprintf(g_ov_local_track.artist, sizeof(g_ov_local_track.artist), "%s", st->artist);
            snprintf(g_ov_local_track.album, sizeof(g_ov_local_track.album), "%s", st->album);
            g_ov_local_track.duration_ms = st->duration_ms;
            g_ov_local_track.track = st->track_no;
            ok = true;
        }
        g_ov_local_valid = ok;
    }
    if (!g_ov_local_valid) return NULL;
    if (st && st->track == tid) {
        if (!g_ov_local_track.title[0] && st->title[0])
            snprintf(g_ov_local_track.title, sizeof(g_ov_local_track.title), "%s", st->title);
        if (!g_ov_local_track.artist[0] && st->artist[0])
            snprintf(g_ov_local_track.artist, sizeof(g_ov_local_track.artist), "%s", st->artist);
        if (!g_ov_local_track.album[0] && st->album[0])
            snprintf(g_ov_local_track.album, sizeof(g_ov_local_track.album), "%s", st->album);
        if (!g_ov_local_track.path[0] && st->path[0])
            snprintf(g_ov_local_track.path, sizeof(g_ov_local_track.path), "%s", st->path);
        if (g_ov_local_track.duration_ms == 0 && st->duration_ms > 0)
            g_ov_local_track.duration_ms = st->duration_ms;
    }
    if (out_tid) *out_tid = tid;
    return &g_ov_local_track;
}

static int queue_fallback_track(const shelf_audio_state_t * st)
{
    if (!g_tracks || g_track_count <= 0) return -1;
    /* Prefer the daemon's persisted/current track directly (restored from
     * last_path in music.cfg on boot) — O(1) and never truncates large queues. */
    if (st && st->track >= 0 && st->track < g_track_count)
        return st->track;
    int q = st ? st->queue : 0;
    int qp = st ? st->qpos : 0;
    if (q != g_qfb_last_q || qp != g_qfb_last_qpos || g_track_count != g_qfb_last_tc) {
        g_qfb_last_q = q;
        g_qfb_last_qpos = qp;
        g_qfb_last_tc = g_track_count;
        g_qfb_first_id = -1;
        if (q > 0) {
            int cap = q > 8192 ? 8192 : q;
            int * qids = (int *) malloc((size_t) cap * sizeof(int));
            int cnt = 0;
            if (qids && shelf_audio_read_queue(qids, cap, &cnt) && cnt > 0) {
                /* shelf_audio_read_queue returns total lines in file; strictly
                 * clamp to allocated buffer size `cap` to prevent heap OOB! */
                int filled = cnt < cap ? cnt : cap;
                int pick = (qp >= 0 && qp < filled) ? qids[qp] : qids[0];
                if (pick >= 0 && pick < g_track_count)
                    g_qfb_first_id = pick;
            }
            free(qids);
        }
        /* Do NOT fall back to arbitrary track 0 ("demo") when the queue is
         * genuinely empty on boot or while stopped! */
    }
    return g_qfb_first_id;
}

static void play_clicked_cb(lv_event_t * e)
{
    (void) e;
    np_ext_kind_t ext = np_ext_get(NULL);
    if (ext == NP_EXT_MEDIA) { shelf_media_toggle_pause(); return; }
    if (ext == NP_EXT_AIRPLAY) return;
    if (ext == NP_EXT_DLNA) { shelf_dlna_toggle_pause(); return; }
    if (ext == NP_EXT_BT_DAC) { shelf_bt_dac_control(0); return; }
    music_take_local_focus();
    maybe_restore_last_queue();
    shelf_audio_command("toggle");
}

static void prev_clicked_cb(lv_event_t * e)
{
    (void) e;
    np_ext_kind_t ext = np_ext_get(NULL);
    if (ext == NP_EXT_MEDIA) { shelf_media_prev(); return; }
    if (ext == NP_EXT_AIRPLAY || ext == NP_EXT_DLNA) return;
    if (ext == NP_EXT_BT_DAC) { shelf_bt_dac_control(-1); return; }
    music_take_local_focus();
    maybe_restore_last_queue();
    shelf_audio_command("prev");
}

static void next_clicked_cb(lv_event_t * e)
{
    (void) e;
    np_ext_kind_t ext = np_ext_get(NULL);
    if (ext == NP_EXT_MEDIA) { shelf_media_next(); return; }
    if (ext == NP_EXT_AIRPLAY || ext == NP_EXT_DLNA) return;
    if (ext == NP_EXT_BT_DAC) { shelf_bt_dac_control(1); return; }
    music_take_local_focus();
    maybe_restore_last_queue();
    shelf_audio_command("next");
}

static const char * mode_label(const char * mode)
{
    if (!mode || !mode[0]) return TR("列表循环");
    if (strcmp(mode, "sequential") == 0) return TR("顺序播放");
    if (strcmp(mode, "repeat_one") == 0) return TR("单曲循环");
    if (strcmp(mode, "shuffle") == 0) return TR("随机播放");
    return TR("列表循环");
}

static const char * mode_icon_name(const char * mode)
{
    if (!mode || !mode[0]) return "repeat";
    if (strcmp(mode, "shuffle") == 0) return "shuffle";
    if (strcmp(mode, "repeat_one") == 0) return "repeat_one";
    if (strcmp(mode, "sequential") == 0) return "list";
    return "repeat";
}

static const char * mode_next(const char * mode)
{
    if (strcmp(mode, "repeat_all") == 0) return "sequential";
    if (strcmp(mode, "sequential") == 0) return "repeat_one";
    if (strcmp(mode, "repeat_one") == 0) return "shuffle";
    return "repeat_all";
}

static const char * effective_mode(const shelf_audio_state_t * st)
{
    if (g_mode_lock_until != 0) {
        if (st && st->mode[0] && strcmp(st->mode, g_last_mode) == 0) {
            g_mode_lock_until = 0;
        } else if ((int32_t) (lv_tick_get() - g_mode_lock_until) < 0) {
            return g_last_mode[0] ? g_last_mode : "repeat_all";
        } else {
            g_mode_lock_until = 0;
        }
    }
    if (st && st->mode[0]) {
        if (strcmp(st->mode, g_last_mode) != 0)
            snprintf(g_last_mode, sizeof(g_last_mode), "%s", st->mode);
        return st->mode;
    }
    return g_last_mode[0] ? g_last_mode : "repeat_all";
}

static void sync_all_mode_visuals(const char * mode)
{
    static lv_obj_t * s_last_wps_obj = NULL;
    static char s_last_wps_mode[16] = "";
    static lv_obj_t * s_last_home_obj = NULL;
    static char s_last_home_mode[16] = "";
    static lv_obj_t * s_last_queue_obj = NULL;
    static char s_last_queue_mode[16] = "";

    const char * m = (mode && mode[0]) ? mode : "repeat_all";
    const char * ic = mode_icon_name(m);
    if (g_mode_label) {
        const char * lbl = mode_label(m);
        if (strcmp(lv_label_get_text(g_mode_label), lbl) != 0)
            lv_label_set_text(g_mode_label, lbl);
    }
    if (g_wps_mode_icon && (s_last_wps_obj != g_wps_mode_icon || strcmp(s_last_wps_mode, m) != 0)) {
        s_last_wps_obj = g_wps_mode_icon;
        snprintf(s_last_wps_mode, sizeof(s_last_wps_mode), "%s", m);
        shelf_icon_set(g_wps_mode_icon, ic);
        lv_obj_set_style_image_recolor_opa(g_wps_mode_icon, 235, 0);
        if (g_wps_mode_badge) lv_obj_add_flag(g_wps_mode_badge, LV_OBJ_FLAG_HIDDEN);
    }
    if (g_home_shuffle && (s_last_home_obj != g_home_shuffle || strcmp(s_last_home_mode, m) != 0)) {
        s_last_home_obj = g_home_shuffle;
        snprintf(s_last_home_mode, sizeof(s_last_home_mode), "%s", m);
        shelf_icon_set(g_home_shuffle, ic);
        lv_obj_set_style_image_recolor(g_home_shuffle, lv_color_white(), 0);
        lv_obj_set_style_image_recolor_opa(g_home_shuffle, 235, 0);
        lv_obj_t * parent = lv_obj_get_parent(g_home_shuffle);
        if (parent) lv_obj_set_style_bg_opa(parent, 0, 0);
    }
    if (g_queue_mode_ic && (s_last_queue_obj != g_queue_mode_ic || strcmp(s_last_queue_mode, m) != 0)) {
        s_last_queue_obj = g_queue_mode_ic;
        snprintf(s_last_queue_mode, sizeof(s_last_queue_mode), "%s", m);
        shelf_icon_set(g_queue_mode_ic, ic);
    }
    if (g_wps_xml_mode && g_wps_xml) {
        shelf_wps_xml_set_mode(g_wps_xml, m);
    }
}

static void mode_clicked_cb(lv_event_t * e)
{
    if (e) lv_event_stop_bubbling(e);
    if (!g_last_mode[0]) {
        shelf_audio_state_t st;
        if (shelf_audio_read_state(&st) && st.mode[0])
            snprintf(g_last_mode, sizeof(g_last_mode), "%s", st.mode);
    }
    const char * cur = g_last_mode[0] ? g_last_mode : "repeat_all";
    const char * nxt = mode_next(cur);
    snprintf(g_last_mode, sizeof(g_last_mode), "%s", nxt);
    g_mode_lock_until = lv_tick_get() + 800u;
    shelf_audio_command("set_mode %s", nxt);
    sync_all_mode_visuals(nxt);
    shelf_ui_toast_from("music", mode_label(nxt), 1200);
}

static void progress_clicked_cb(lv_event_t * e)
{
    if (bt_dac_should_show()) return; /* Progress bar is read-only in BT DAC mode */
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
    g_wps_seek_lock = true;
    g_wps_seek_target_ms = ms;
    g_wps_seek_start_tick = lv_tick_get();
    g_wps_seek_track_id = g_playing_track;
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
    unsigned rev = shelf_ui_lyrics_config_rev();
    if (strcmp(key, g_lyrics_track_key) == 0 && g_local_lyrics_cfg_rev == rev) return;
    shelf_lyrics_free(&g_lyrics);
    snprintf(g_lyrics_track_key, sizeof(g_lyrics_track_key), "%s", key);
    g_local_lyrics_cfg_rev = rev;
    if (key[0]) snprintf(g_lyrics_view_key, sizeof(g_lyrics_view_key), "%s#%u", key, rev);
    else g_lyrics_view_key[0] = '\0';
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
        if (g_lyrics_btn_label) lv_label_set_text(g_lyrics_btn_label, TR("返回"));
        g_lyrics_force = true;
    } else {
        lv_obj_add_flag(g_lyrics_panel, LV_OBJ_FLAG_HIDDEN);
        if (g_lyrics_btn_label) lv_label_set_text(g_lyrics_btn_label, TR("歌词"));
    }
    music_sync_lyrics_keep_awake();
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
    /* Pre-decode ALL supported cover formats (JPEG, PNG, BMP) into a bounded
     * <= 420x420 RGB565 buffer (~352 KB). Passing raw large PNGs (>720px) to
     * LVGL lodepng exceeds LV_CACHE_DEF_SIZE (2 MiB) and forces a full PNG
     * re-decode on every 1s tick / animation frame, freezing the 64 MiB R1. */
    if (shelf_image_ext_supported(path)) {
        if (!jpeg_cover_load(path)) {
            shelf_log("music UI: cannot decode cover %s", path);
            return false;
        }
        if (g_cover_img) {
            lv_image_set_src(g_cover_img, NULL);
            lv_image_set_src(g_cover_img, &g_cover_dsc);
            lv_obj_set_size(g_cover_img, 84, 84);
            lv_obj_set_pos(g_cover_img, 0, 0);
            lv_image_set_inner_align(g_cover_img, LV_IMAGE_ALIGN_COVER);
        }
        g_cover_pixels_mode = true;
        g_cover_path_src[0] = '\0';
        return true;
    }
    if (g_cover_img) {
        char src[900];
        snprintf(src, sizeof(src), "S:%s", path);
        lv_image_set_src(g_cover_img, src);
        lv_obj_set_size(g_cover_img, 84, 84);
        lv_obj_set_pos(g_cover_img, 0, 0);
        lv_image_set_inner_align(g_cover_img, LV_IMAGE_ALIGN_COVER);
    }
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

/* ---------------- Async Hero Cover & Home Thumbnail Worker ---------------- */
static pthread_mutex_t g_home_art_mu = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t g_home_art_cv = PTHREAD_COND_INITIALIZER;
static bool g_home_art_started;
static uint32_t g_home_art_epoch;
static bool g_hero_req_pending;
static uint32_t g_hero_req_epoch;
static char g_hero_req_path[SHELF_AUDIO_PATH_LEN];
static bool g_hero_res_ready;
static uint32_t g_hero_res_epoch;
static char g_hero_res_path[SHELF_AUDIO_PATH_LEN];
static uint16_t * g_hero_res_px;
static int g_hero_res_w;
static int g_hero_res_h;
static bool g_hero_res_ok;

static bool g_thumb_req_pending;
static uint32_t g_thumb_req_epoch;
static int g_thumb_req_idx;
static int g_thumb_req_side;
static char g_thumb_req_path[SHELF_AUDIO_PATH_LEN];
static bool g_thumb_res_ready;
static uint32_t g_thumb_res_epoch;
static int g_thumb_res_idx;
static uint16_t * g_thumb_res_px;
static int g_thumb_res_w;
static int g_thumb_res_h;
static bool g_thumb_res_ok;

static bool decode_cover_offthread(const char * key, int max_side,
                                   uint16_t ** out_px, int * out_w, int * out_h)
{
    if (out_px) *out_px = NULL;
    if (out_w) *out_w = 0;
    if (out_h) *out_h = 0;
    if (!key || !key[0] || max_side <= 0) return false;
    return shelf_cover_pak_get_by_path(key, max_side, out_px, out_w, out_h);
}

static void * home_art_worker_thread(void * arg)
{
    (void) arg;
    for (;;) {
        bool is_hero = false;
        uint32_t epoch = 0;
        int idx = -1, side = 128;
        char path[SHELF_AUDIO_PATH_LEN];
        pthread_mutex_lock(&g_home_art_mu);
        while (!g_hero_req_pending && !g_thumb_req_pending)
            pthread_cond_wait(&g_home_art_cv, &g_home_art_mu);
        if (g_hero_req_pending) {
            is_hero = true;
            g_hero_req_pending = false;
            epoch = g_hero_req_epoch;
            side = 360;
            snprintf(path, sizeof(path), "%s", g_hero_req_path);
        } else {
            g_thumb_req_pending = false;
            epoch = g_thumb_req_epoch;
            idx = g_thumb_req_idx;
            side = g_thumb_req_side;
            snprintf(path, sizeof(path), "%s", g_thumb_req_path);
        }
        pthread_mutex_unlock(&g_home_art_mu);

        uint16_t * px = NULL;
        int w = 0, h = 0;
        bool ok = decode_cover_offthread(path, side, &px, &w, &h);

        pthread_mutex_lock(&g_home_art_mu);
        if (epoch != g_home_art_epoch) {
            free(px);
        } else if (is_hero) {
            free(g_hero_res_px);
            g_hero_res_epoch = epoch;
            snprintf(g_hero_res_path, sizeof(g_hero_res_path), "%s", path);
            g_hero_res_px = ok ? px : NULL;
            g_hero_res_w = w;
            g_hero_res_h = h;
            g_hero_res_ok = ok && px != NULL;
            g_hero_res_ready = true;
            if (!ok) free(px);
        } else {
            free(g_thumb_res_px);
            g_thumb_res_epoch = epoch;
            g_thumb_res_idx = idx;
            g_thumb_res_px = ok ? px : NULL;
            g_thumb_res_w = w;
            g_thumb_res_h = h;
            g_thumb_res_ok = ok && px != NULL;
            g_thumb_res_ready = true;
            if (!ok) free(px);
        }
        pthread_mutex_unlock(&g_home_art_mu);
    }
    return NULL;
}

static void home_art_worker_ensure(void)
{
    pthread_mutex_lock(&g_home_art_mu);
    if (!g_home_art_started) {
        pthread_attr_t attr;
        pthread_attr_init(&attr);
        pthread_attr_setdetachstate(&attr, PTHREAD_CREATE_DETACHED);
        pthread_attr_setstacksize(&attr, 256 * 1024);
        pthread_t tid;
        if (pthread_create(&tid, &attr, home_art_worker_thread, NULL) == 0)
            g_home_art_started = true;
        pthread_attr_destroy(&attr);
    }
    pthread_mutex_unlock(&g_home_art_mu);
}

static void home_art_worker_cancel(void)
{
    pthread_mutex_lock(&g_home_art_mu);
    g_home_art_epoch++;
    g_hero_req_pending = false;
    g_hero_res_ready = false;
    free(g_hero_res_px);
    g_hero_res_px = NULL;
    g_thumb_req_pending = false;
    g_thumb_res_ready = false;
    free(g_thumb_res_px);
    g_thumb_res_px = NULL;
    pthread_mutex_unlock(&g_home_art_mu);
}

static void apply_hero_cover_pixels(uint16_t * px, int w, int h, bool is_preview,
                                    bool keep_blur_bg)
{
    if (g_cover_img) lv_image_set_src(g_cover_img, NULL);
    if (g_home_hero_img) lv_image_set_src(g_home_hero_img, NULL);
    if (g_wps_cover_img) lv_image_set_src(g_wps_cover_img, NULL);
    if (g_cover_pixels) lv_image_cache_drop(&g_cover_dsc);
    free(g_cover_pixels);
    g_cover_pixels = px;
    describe_pixels(&g_cover_dsc, px, w, h);
    g_cover_pixels_mode = true;
    g_cover_path_src[0] = '\0';
    g_cover_valid = true;
    g_cover_loading = false;
    g_cover_is_preview = is_preview;
    g_cover_gen++;
    g_home_hero_cover_key[0] = '\0';
    g_wps_cover_applied_key[0] = '\0';
    if (!keep_blur_bg) g_wps_bg_key[0] = '\0';
    if (g_cover_img) {
        lv_image_set_src(g_cover_img, &g_cover_dsc);
        lv_obj_set_size(g_cover_img, 84, 84);
        lv_obj_set_pos(g_cover_img, 0, 0);
        lv_image_set_inner_align(g_cover_img, LV_IMAGE_ALIGN_COVER);
    }
    if (g_cover_box) lv_obj_clear_flag(g_cover_box, LV_OBJ_FLAG_HIDDEN);
    if (g_icon_img) lv_obj_add_flag(g_icon_img, LV_OBJ_FLAG_HIDDEN);
    wps_sync_cover();
}

static void apply_hero_cover_none(void)
{
    g_cover_loading = false;
    g_cover_is_preview = false;
    g_cover_valid = false;
    g_cover_gen++;
    g_home_hero_cover_key[0] = '\0';
    g_wps_cover_applied_key[0] = '\0';
    g_wps_bg_key[0] = '\0';
    if (g_cover_box) lv_obj_add_flag(g_cover_box, LV_OBJ_FLAG_HIDDEN);
    if (g_icon_img) lv_obj_clear_flag(g_icon_img, LV_OBJ_FLAG_HIDDEN);
    wps_sync_cover();
}

static void home_art_poll_hero(void)
{
    uint16_t * px = NULL;
    int w = 0, h = 0;
    bool ok = false, ready = false;
    char path[SHELF_AUDIO_PATH_LEN] = "";
    pthread_mutex_lock(&g_home_art_mu);
    if (g_hero_res_ready && g_hero_res_epoch == g_home_art_epoch) {
        ready = true;
        ok = g_hero_res_ok;
        px = g_hero_res_px;
        g_hero_res_px = NULL;
        w = g_hero_res_w;
        h = g_hero_res_h;
        snprintf(path, sizeof(path), "%s", g_hero_res_path);
        g_hero_res_ready = false;
    }
    pthread_mutex_unlock(&g_home_art_mu);
    if (!ready) return;
    if (strcmp(path, g_cover_track) != 0) {
        free(px);
        return;
    }
    if (ok && px) {
        /* If backdrop was already blurred from L1 128px preview of this exact
         * track, keep it intact and only sharpen the cover image to 360px HD! */
        bool keep_bg = g_cover_is_preview && g_wps_bg_key[0] != '\0';
        apply_hero_cover_pixels(px, w, h, false, keep_bg);
    } else {
        free(px);
        if (!g_cover_is_preview) apply_hero_cover_none();
        else g_cover_is_preview = false;
    }
}

static void update_cover(const char * track_path)
{
    const char * key = (track_path && track_path[0]) ? track_path : "";
    if (strcmp(key, g_cover_track) == 0) return;
    snprintf(g_cover_track, sizeof(g_cover_track), "%s", key);
    if (!key[0]) {
        unlink_embed_cover();
        apply_hero_cover_none();
        return;
    }
#ifndef HOST_PREVIEW
    /* Stage B Three-Tier Progressive Cover Load:
     *  Tier 0: L2 Hot RAM LRU (360px HD, e.g. from next-track prefetch) -> 0 ms instant HD!
     *  Tier 1: L1 .pak (128px RGB565) -> <0.2 ms instant cover + blur backdrop, then
     *          background upgrade to 360px HD!
     *  Tier 2: Cold miss -> hold previous cover while background worker decodes & backfills. */
    uint64_t ck = shelf_cover_pak_key_for_path(key);
    uint16_t * hd_px = NULL;
    int hdw = 0, hdh = 0;
    if (shelf_cover_pak_lookup_l2(ck, 360, &hd_px, &hdw, &hdh) && hd_px) {
        apply_hero_cover_pixels(hd_px, hdw, hdh, false, false);
        return;
    }

    uint16_t * px164 = NULL;
    shelf_pak_status_t pst = shelf_cover_pak_lookup_164(ck, &px164);
    if (pst == SHELF_PAK_NOCOVER) {
        apply_hero_cover_none();
        return;
    }
    if (pst == SHELF_PAK_HIT && px164) {
        /* Instant 164x164 preview + Gaussian blur backdrop on frame 0! */
        apply_hero_cover_pixels(px164, SHELF_PAK_LARGE_SIDE, SHELF_PAK_LARGE_SIDE, true, false);
    } else {
        /* Cold miss: hold previous cover & backdrop intact until worker finishes. */
        g_cover_loading = true;
        g_cover_is_preview = false;
    }

    /* Dispatch background 360px HD decode (upgrades preview or resolves cold miss). */
    home_art_worker_ensure();
    pthread_mutex_lock(&g_home_art_mu);
    snprintf(g_hero_req_path, sizeof(g_hero_req_path), "%s", key);
    g_hero_req_epoch = g_home_art_epoch;
    g_hero_req_pending = true;
    pthread_cond_signal(&g_home_art_cv);
    pthread_mutex_unlock(&g_home_art_mu);
#else
    g_cover_loading = false;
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
        if (g_cover_box) lv_obj_clear_flag(g_cover_box, LV_OBJ_FLAG_HIDDEN);
        if (g_icon_img) lv_obj_add_flag(g_icon_img, LV_OBJ_FLAG_HIDDEN);
        if (embedded) shelf_log("music UI: cover embedded %s", key);
        else shelf_log("music UI: cover %s", found);
    } else {
        g_cover_valid = false;
        if (g_cover_box) lv_obj_add_flag(g_cover_box, LV_OBJ_FLAG_HIDDEN);
        if (g_icon_img) lv_obj_clear_flag(g_icon_img, LV_OBJ_FLAG_HIDDEN);
    }
    wps_sync_cover();
#endif
}

/* ---------------- Async Tracklist Loader (eliminates open stall) ---------------- */
static pthread_mutex_t g_list_load_mu = PTHREAD_MUTEX_INITIALIZER;
static uint32_t g_list_load_epoch;
static bool g_list_load_inflight;
static bool g_list_load_ready;
static uint32_t g_list_load_res_epoch;
static shelf_audio_track_t * g_list_load_tracks;
static int g_list_load_count;

static void list_load_cancel(void)
{
    pthread_mutex_lock(&g_list_load_mu);
    g_list_load_epoch++;
    g_list_load_ready = false;
    if (g_list_load_tracks) {
        shelf_audio_free_list(g_list_load_tracks, g_list_load_count);
        g_list_load_tracks = NULL;
        g_list_load_count = 0;
    }
    pthread_mutex_unlock(&g_list_load_mu);
}

static void * list_load_worker_thread(void * arg)
{
    uint32_t epoch = (uint32_t) (uintptr_t) arg;
    shelf_audio_track_t * tracks = NULL;
    int count = 0;
    shelf_audio_read_list(&tracks, &count);
    pthread_mutex_lock(&g_list_load_mu);
    g_list_load_inflight = false;
    if (epoch != g_list_load_epoch) {
        shelf_audio_free_list(tracks, count);
    } else {
        if (g_list_load_tracks)
            shelf_audio_free_list(g_list_load_tracks, g_list_load_count);
        g_list_load_tracks = tracks;
        g_list_load_count = count;
        g_list_load_res_epoch = epoch;
        g_list_load_ready = true;
    }
    pthread_mutex_unlock(&g_list_load_mu);
    return NULL;
}

static void apply_loaded_list(shelf_audio_track_t * tracks, int count)
{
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
    maybe_restore_last_queue();
    if (g_list_page && !lv_obj_has_flag(g_list_page, LV_OBJ_FLAG_HIDDEN)) {
        update_tabs();
        build_view_data();
    }
    g_last_subtitle[0] = '\0';
    home_build_library_rows();
    music_on_list_loaded_views();
}

static void try_load_list(void)
{
    if (!g_home_page && !g_list) return;
    if (g_list_state == 2 || g_list_state == 3) return;

    /* Check if background list load finished first. */
    shelf_audio_track_t * done_tracks = NULL;
    int done_count = 0;
    bool ready = false;
    pthread_mutex_lock(&g_list_load_mu);
    if (g_list_load_ready && g_list_load_res_epoch == g_list_load_epoch) {
        ready = true;
        done_tracks = g_list_load_tracks;
        done_count = g_list_load_count;
        g_list_load_tracks = NULL;
        g_list_load_count = 0;
        g_list_load_ready = false;
    }
    bool inflight = g_list_load_inflight;
    pthread_mutex_unlock(&g_list_load_mu);
    if (ready) {
        apply_loaded_list(done_tracks, done_count);
        return;
    }
    if (inflight) return;

    char sdb_path[SHELF_PATH_LEN];
    shelf_sdb_default_path(sdb_path, sizeof(sdb_path));
    if (access(sdb_path, F_OK) != 0 && access(SHELFD_LIST, F_OK) != 0) {
        g_list_state = 1;
        return;
    }

#ifndef HOST_PREVIEW
    pthread_mutex_lock(&g_list_load_mu);
    g_list_load_inflight = true;
    uint32_t ep = g_list_load_epoch;
    pthread_mutex_unlock(&g_list_load_mu);
    pthread_attr_t attr;
    pthread_attr_init(&attr);
    pthread_attr_setdetachstate(&attr, PTHREAD_CREATE_DETACHED);
    pthread_attr_setstacksize(&attr, 256 * 1024);
    pthread_t tid;
    if (pthread_create(&tid, &attr, list_load_worker_thread, (void *) (uintptr_t) ep) != 0) {
        pthread_mutex_lock(&g_list_load_mu);
        g_list_load_inflight = false;
        pthread_mutex_unlock(&g_list_load_mu);
        shelf_audio_track_t * tracks = NULL;
        int count = 0;
        shelf_audio_read_list(&tracks, &count);
        apply_loaded_list(tracks, count);
    }
    pthread_attr_destroy(&attr);
#else
    shelf_audio_track_t * tracks = NULL;
    int count = 0;
    shelf_audio_read_list(&tracks, &count);
    apply_loaded_list(tracks, count);
#endif
}

/* ------------------------------------------------------- home / wps / queue */

#define HOME_ITEMS 8
static char g_home_album_names[HOME_ITEMS][192];
static char g_home_album_artists[HOME_ITEMS][192];
static char g_home_artist_names[HOME_ITEMS][SHELF_ARTIST_NAME_MAX];
static eq_bars_t g_home_artist_eq[HOME_ITEMS];
static eq_bars_t g_home_album_eq[HOME_ITEMS];
static lv_obj_t * g_home_artist_titles[HOME_ITEMS];
static lv_obj_t * g_home_album_titles[HOME_ITEMS];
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

/* ---------------------------------------------------- track favorites DB */
/* Persistent favorite tracks database stored atomically at
 * <shelf_root>/data/music/favorites.db as UTF-8 TSV:
 *   <key>\t<title>\t<artist>\t<added_ts>\n
 */
typedef struct {
    char * key;
    char * title;
    char * artist;
    uint64_t ts;
} fav_entry_t;

static fav_entry_t * g_favs;
static int g_fav_count;
static int g_fav_cap;
static bool g_fav_loaded;

static void fav_clean_field(char * dst, size_t cap, const char * src)
{
    if (!dst || cap == 0) return;
    if (!src) { dst[0] = '\0'; return; }
    size_t j = 0;
    for (size_t i = 0; src[i] && j + 1 < cap; i++) {
        char c = src[i];
        if (c == '\t' || c == '\r' || c == '\n') c = ' ';
        dst[j++] = c;
    }
    dst[j] = '\0';
}

static void fav_db_load(void)
{
    if (g_fav_loaded) return;
    g_fav_loaded = true;
    char path[768];
    if (!shelf_storage_app_file("music", "favorites.db", path, sizeof(path))) return;
    FILE * f = fopen(path, "r");
    if (!f) return;
    char line[1536];
    while (fgets(line, sizeof(line), f)) {
        line[strcspn(line, "\r\n")] = '\0';
        if (!line[0]) continue;
        char * t1 = strchr(line, '\t');
        const char * key = line;
        const char * title = "";
        const char * artist = "";
        uint64_t ts = 0;
        if (t1) {
            *t1 = '\0';
            title = t1 + 1;
            char * t2 = strchr(t1 + 1, '\t');
            if (t2) {
                *t2 = '\0';
                artist = t2 + 1;
                char * t3 = strchr(t2 + 1, '\t');
                if (t3) {
                    *t3 = '\0';
                    ts = strtoull(t3 + 1, NULL, 10);
                }
            }
        }
        if (!key[0]) continue;
        if (g_fav_count == g_fav_cap) {
            int ncap = g_fav_cap ? g_fav_cap * 2 : 32;
            fav_entry_t * g = (fav_entry_t *) realloc(g_favs, (size_t) ncap * sizeof(*g));
            if (!g) break;
            g_favs = g;
            g_fav_cap = ncap;
        }
        g_favs[g_fav_count].key = strdup(key);
        g_favs[g_fav_count].title = strdup(title);
        g_favs[g_fav_count].artist = strdup(artist);
        g_favs[g_fav_count].ts = ts;
        if (g_favs[g_fav_count].key && g_favs[g_fav_count].title && g_favs[g_fav_count].artist) {
            g_fav_count++;
        } else {
            free(g_favs[g_fav_count].key);
            free(g_favs[g_fav_count].title);
            free(g_favs[g_fav_count].artist);
        }
    }
    fclose(f);
}

static bool fav_db_save(void)
{
    char path[768], tmp[784];
    if (!shelf_storage_app_file("music", "favorites.db", path, sizeof(path))) return false;
    snprintf(tmp, sizeof(tmp), "%s.tmp", path);
    FILE * f = fopen(tmp, "w");
    if (!f) {
        shelf_log("music: unable to open %s for favorites save", tmp);
        return false;
    }
    for (int i = 0; i < g_fav_count; i++) {
        fprintf(f, "%s\t%s\t%s\t%llu\n",
                g_favs[i].key ? g_favs[i].key : "",
                g_favs[i].title ? g_favs[i].title : "",
                g_favs[i].artist ? g_favs[i].artist : "",
                (unsigned long long) g_favs[i].ts);
    }
    bool ok = !ferror(f) && fflush(f) == 0;
    if (ok) (void) fsync(fileno(f));
    if (fclose(f) == 0 && ok && rename(tmp, path) == 0) return true;
    unlink(tmp);
    shelf_log("music: failed to save favorites db");
    return false;
}

static int fav_db_find(const char * key)
{
    if (!key || !key[0]) return -1;
    fav_db_load();
    for (int i = 0; i < g_fav_count; i++) {
        if (g_favs[i].key && strcmp(g_favs[i].key, key) == 0) return i;
    }
    return -1;
}

static bool fav_db_contains(const char * key)
{
    return fav_db_find(key) >= 0;
}

static bool fav_db_toggle(const char * key, const char * title, const char * artist)
{
    if (!key || !key[0]) return false;
    fav_db_load();
    int idx = fav_db_find(key);
    if (idx >= 0) {
        free(g_favs[idx].key);
        free(g_favs[idx].title);
        free(g_favs[idx].artist);
        for (int i = idx; i + 1 < g_fav_count; i++) g_favs[i] = g_favs[i + 1];
        g_fav_count--;
        fav_db_save();
        return false;
    }
    if (g_fav_count == g_fav_cap) {
        int ncap = g_fav_cap ? g_fav_cap * 2 : 32;
        fav_entry_t * g = (fav_entry_t *) realloc(g_favs, (size_t) ncap * sizeof(*g));
        if (!g) return false;
        g_favs = g;
        g_fav_cap = ncap;
    }
    char ck[SHELF_AUDIO_PATH_LEN + 64], ct[256], ca[256];
    fav_clean_field(ck, sizeof(ck), key);
    fav_clean_field(ct, sizeof(ct), title);
    fav_clean_field(ca, sizeof(ca), artist);
    g_favs[g_fav_count].key = strdup(ck);
    g_favs[g_fav_count].title = strdup(ct);
    g_favs[g_fav_count].artist = strdup(ca);
    g_favs[g_fav_count].ts = (uint64_t) time(NULL);
    if (!g_favs[g_fav_count].key || !g_favs[g_fav_count].title || !g_favs[g_fav_count].artist) {
        free(g_favs[g_fav_count].key);
        free(g_favs[g_fav_count].title);
        free(g_favs[g_fav_count].artist);
        return false;
    }
    g_fav_count++;
    fav_db_save();
    return true;
}

static bool fav_current_track_info(const shelf_audio_state_t * st,
                                   char * key, size_t key_cap,
                                   char * title, size_t title_cap,
                                   char * artist, size_t artist_cap)
{
    if (key && key_cap) key[0] = '\0';
    if (title && title_cap) title[0] = '\0';
    if (artist && artist_cap) artist[0] = '\0';

    np_ext_info_t ext;
    if (np_ext_get(&ext) != NP_EXT_NONE) {
        if (!ext.title || !ext.title[0]) return false;
        if (key && key_cap)
            snprintf(key, key_cap, "ext:%s|%s", ext.title, ext.artist ? ext.artist : "");
        if (title && title_cap) snprintf(title, title_cap, "%s", ext.title);
        if (artist && artist_cap) snprintf(artist, artist_cap, "%s", ext.artist ? ext.artist : "");
        return true;
    }

    int tid = -1;
    const shelf_audio_track_t * lt = wps_resolve_local_track(st, &tid);
    if (!lt && g_tracks && g_home_current >= 0 && g_home_current < g_track_count)
        lt = &g_tracks[g_home_current];
    if (lt && lt->path[0]) {
        if (key && key_cap) snprintf(key, key_cap, "%s", lt->path);
        if (title && title_cap) snprintf(title, title_cap, "%s", lt->title);
        if (artist && artist_cap) snprintf(artist, artist_cap, "%s", lt->artist);
        return true;
    }
    if (st && st->path[0]) {
        if (key && key_cap) snprintf(key, key_cap, "%s", st->path);
        if (title && title_cap) snprintf(title, title_cap, "%s", st->title);
        if (artist && artist_cap) snprintf(artist, artist_cap, "%s", st->artist);
        return true;
    }
    return false;
}

static void fav_apply_icon(lv_obj_t * ic, bool liked, bool enabled,
                           lv_obj_t ** last_obj, int * last_state)
{
    if (!ic) return;
    int st_code = (enabled ? 2 : 0) | (liked ? 1 : 0);
    if (last_obj && last_state && *last_obj == ic && *last_state == st_code) return;
    if (last_obj) *last_obj = ic;
    if (last_state) *last_state = st_code;
    shelf_icon_set(ic, liked ? "favorite_fill" : "favorite");
    if (liked) {
        lv_obj_set_style_image_recolor(ic, lv_color_hex(0xFF4D6D), 0);
        lv_obj_set_style_image_recolor_opa(ic, LV_OPA_COVER, 0);
        lv_obj_set_style_opa(ic, LV_OPA_COVER, 0);
    } else {
        lv_obj_set_style_image_recolor(ic, lv_color_white(), 0);
        lv_obj_set_style_image_recolor_opa(ic, enabled ? 235 : 130, 0);
        lv_obj_set_style_opa(ic, enabled ? LV_OPA_COVER : LV_OPA_50, 0);
    }
}

static void sync_all_favorite_visuals(const shelf_audio_state_t * st)
{
    static lv_obj_t * s_last_home_ic = NULL;
    static int s_last_home_st = -1;
    static lv_obj_t * s_last_wps_ic = NULL;
    static int s_last_wps_st = -1;

    char key[SHELF_AUDIO_PATH_LEN + 64];
    bool has = fav_current_track_info(st, key, sizeof(key), NULL, 0, NULL, 0);
    bool liked = has && fav_db_contains(key);
    fav_apply_icon(g_home_like, liked, has, &s_last_home_ic, &s_last_home_st);
    fav_apply_icon(g_wps_fav_icon, liked, has, &s_last_wps_ic, &s_last_wps_st);
    if (g_wps_xml_mode && g_wps_xml) {
        shelf_wps_xml_set_favorite(g_wps_xml, liked);
    }
}

static void toggle_current_favorite_cb(lv_event_t * e)
{
    if (e) lv_event_stop_bubbling(e);
    shelf_audio_state_t st;
    bool have = shelf_audio_read_state(&st);
    char key[SHELF_AUDIO_PATH_LEN + 64], title[256], artist[256];
    if (!fav_current_track_info(have ? &st : NULL,
                                key, sizeof(key),
                                title, sizeof(title),
                                artist, sizeof(artist)))
        return;
    bool liked = fav_db_toggle(key, title, artist);
    sync_all_favorite_visuals(have ? &st : NULL);
    shelf_ui_toast_from("music", liked ? TR("已添加到我喜欢") : TR("已取消收藏"), 1100);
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

static bool art_inflight;

static void art_commit_pixels(int idx, uint16_t * pixels, int w, int h)
{
    if (!pixels || idx < 0 || idx >= art_count) {
        free(pixels);
        return;
    }
    art_request_t * req = &art_requests[idx];
    if (!req->box) {
        free(pixels);
        return;
    }
    int display = req->display_side > 0 ? req->display_side : req->side;
    lv_image_dsc_t * dsc = malloc(sizeof(*dsc));
    if (!dsc) { free(pixels); return; }
    describe_pixels(dsc, pixels, w, h);
    lv_obj_set_style_clip_corner(req->box, true, 0);
    lv_obj_t * image = lv_image_create(req->box);
    lv_obj_clear_flag(image, LV_OBJ_FLAG_CLICKABLE);
    lv_image_set_src(image, dsc);
    lv_obj_set_size(image, display, display);
    lv_image_set_inner_align(image, LV_IMAGE_ALIGN_COVER);
    lv_obj_add_event_cb(image, art_free_cb, LV_EVENT_DELETE, dsc);
    /* Keep any playing badge sitting above the newly decoded thumbnail. */
    for (int i = 0; i < g_home_artist_count; i++)
        if (g_home_artist_eq[i].wrap && lv_obj_get_parent(g_home_artist_eq[i].wrap) == req->box)
            lv_obj_move_foreground(g_home_artist_eq[i].wrap);
    for (int i = 0; i < g_home_album_count; i++)
        if (g_home_album_eq[i].wrap && lv_obj_get_parent(g_home_album_eq[i].wrap) == req->box)
            lv_obj_move_foreground(g_home_album_eq[i].wrap);
}

static void art_tick(lv_timer_t * timer)
{
    /* Defer hidden home-thumbnail decoding while Now Playing is on screen or
     * while the app-close zoom animation is running. */
    if (g_wps_open || shelf_ui_is_closing()) return;
#ifndef HOST_PREVIEW
    /* Check if worker finished the previous thumbnail request. */
    if (art_inflight) {
        bool ready = false, ok = false;
        int ridx = -1, rw = 0, rh = 0;
        uint16_t * rpx = NULL;
        pthread_mutex_lock(&g_home_art_mu);
        if (g_thumb_res_ready && g_thumb_res_epoch == g_home_art_epoch) {
            ready = true;
            ok = g_thumb_res_ok;
            ridx = g_thumb_res_idx;
            rw = g_thumb_res_w;
            rh = g_thumb_res_h;
            rpx = g_thumb_res_px;
            g_thumb_res_px = NULL;
            g_thumb_res_ready = false;
        }
        pthread_mutex_unlock(&g_home_art_mu);
        if (!ready) return;
        art_inflight = false;
        if (ok && rpx) art_commit_pixels(ridx, rpx, rw, rh);
        else free(rpx);
    }
    if (art_next >= art_count) {
        lv_timer_delete(timer);
        art_timer = NULL;
        return;
    }
    int idx = art_next++;
    if (!g_tracks || art_requests[idx].track < 0 || art_requests[idx].track >= g_track_count)
        return;
    home_art_worker_ensure();
    pthread_mutex_lock(&g_home_art_mu);
    g_thumb_req_epoch = g_home_art_epoch;
    g_thumb_req_idx = idx;
    g_thumb_req_side = art_requests[idx].side;
    snprintf(g_thumb_req_path, sizeof(g_thumb_req_path), "%s", g_tracks[art_requests[idx].track].path);
    g_thumb_req_pending = true;
    pthread_cond_signal(&g_home_art_cv);
    pthread_mutex_unlock(&g_home_art_mu);
    art_inflight = true;
#else
    int idx = art_next++;
    if (art_next >= art_count) {
        lv_timer_delete(timer);
        art_timer = NULL;
    }
    if (!g_tracks || art_requests[idx].track < 0 || art_requests[idx].track >= g_track_count)
        return;
    uint16_t * pixels = NULL;
    int w = 0, h = 0;
    if (decode_cover_offthread(g_tracks[art_requests[idx].track].path,
                               art_requests[idx].side, &pixels, &w, &h))
        art_commit_pixels(idx, pixels, w, h);
#endif
}

static void cancel_art(void)
{
    if (art_timer) lv_timer_delete(art_timer);
    art_timer = NULL;
    art_count = art_next = 0;
    art_inflight = false;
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
    lv_label_set_text(g_artist_heading, TR("爱听艺人"));
    lv_label_set_text(g_album_heading, TR("最近播放"));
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
    lv_label_set_text(g_home_title_big, TR("音乐"));
    set_font(g_home_title_big, g_font_40 ? g_font_40 : g_font_30);
    lv_obj_set_style_text_color(g_home_title_big, lv_color_white(), 0);
    lv_obj_set_pos(g_home_title_big, 24, 56);

    g_home_title_small = lv_label_create(g_home_page);
    lv_label_set_text(g_home_title_small, TR("音乐"));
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
    lv_label_set_text(library_label, TR("曲库"));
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
#define HOME_HERO_PROGRESS_W 171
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
    lv_obj_t * b = ui_obj(parent, x, y, 40, 40);
    lv_obj_add_flag(b, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(b, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_set_ext_click_area(b, 6);
    lv_obj_set_style_bg_color(b, lv_color_white(), 0);
    lv_obj_set_style_bg_opa(b, 0, 0);
    lv_obj_set_style_bg_opa(b, 28, LV_PART_MAIN | LV_STATE_PRESSED);
    lv_obj_set_style_radius(b, 20, 0);
    lv_obj_add_event_cb(b, cb, LV_EVENT_SHORT_CLICKED, NULL);
    lv_obj_t * ic = shelf_icon_create(b, icon, 0, 0, 22);
    lv_obj_center(ic);
    lv_obj_set_style_image_recolor(ic, lv_color_white(), 0);
    lv_obj_set_style_image_recolor_opa(ic, 235, 0);
    return ic;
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
        if (bt_dac_should_show()) shelf_bt_dac_control(1);
        else { music_take_local_focus(); maybe_restore_last_queue(); shelf_audio_command("next"); }
    } else if (dir == LV_DIR_RIGHT) {
        g_home_bar_pending_dir = -1;
        g_home_bar_pending_until = lv_tick_get() + 1200;
        if (bt_dac_should_show()) shelf_bt_dac_control(-1);
        else { music_take_local_focus(); maybe_restore_last_queue(); shelf_audio_command("prev"); }
    } else {
        shelf_ui_app_gesture(dir);
    }
}

static void home_hero_toggle_cb(lv_event_t * e)
{
    lv_event_stop_bubbling(e);
    if (bt_dac_should_show()) { shelf_bt_dac_control(0); return; }
    music_take_local_focus();
    maybe_restore_last_queue();
    shelf_audio_command("toggle");
}

static void home_hero_prev_cb(lv_event_t * e)
{
    lv_event_stop_bubbling(e);
    if (bt_dac_should_show()) { shelf_bt_dac_control(-1); return; }
    music_take_local_focus();
    maybe_restore_last_queue();
    shelf_audio_command("prev");
}

static void home_hero_next_cb(lv_event_t * e)
{
    lv_event_stop_bubbling(e);
    if (bt_dac_should_show()) { shelf_bt_dac_control(1); return; }
    music_take_local_focus();
    maybe_restore_last_queue();
    shelf_audio_command("next");
}

static lv_obj_t * home_light_heading(lv_obj_t * parent, int x, int y, const char * text)
{
    lv_obj_t * l = lv_label_create(parent);
    lv_label_set_text(l, TR(text));
    set_font(l, g_font_24 ? g_font_24 : (g_font_18 ? g_font_18 : g_font_14));
    lv_obj_set_style_text_color(l, lv_color_hex(LIGHT_INK), 0);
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
    lv_label_set_text(g_home_hero_title, TR("暂无播放"));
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

    g_home_shuffle = home_light_icon_button(g_home_hero, 12, 116,
                                            mode_icon_name(g_last_mode), mode_clicked_cb);
    g_home_like = home_light_icon_button(g_home_hero, 54, 116, "favorite", toggle_current_favorite_cb);
    home_light_icon_button(g_home_hero, 96, 116, "skip_previous_fill", home_hero_prev_cb);
    home_light_icon_button(g_home_hero, 325, 116, "skip_next_fill", home_hero_next_cb);
    home_light_icon_button(g_home_hero, 367, 116, "queue_music", queue_open_cb);

    lv_obj_t * hit = ui_obj(g_home_hero, 145, 114, HOME_HERO_PROGRESS_W, 44);
    lv_obj_add_flag(hit, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(hit, progress_clicked_cb, LV_EVENT_SHORT_CLICKED, NULL);
    lv_obj_t * track = ui_obj(hit, 0, 21, HOME_HERO_PROGRESS_W, 2);
    lv_obj_clear_flag(track, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_bg_color(track, lv_color_white(), 0);
    lv_obj_set_style_bg_opa(track, 76, 0);
    g_home_hero_progress = ui_obj(hit, 0, 16, 0, 12);
    lv_obj_clear_flag(g_home_hero_progress, LV_OBJ_FLAG_CLICKABLE);
    static const lv_point_precise_t wave[] = {
        {0,6}, {13,8}, {26,8}, {44,5}, {60,4}, {76,5}, {92,8},
        {108,8}, {124,5}, {139,4}, {154,5}, {171,8}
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
    lv_label_set_text(g_home_bar_title, TR("音乐"));
    set_font(g_home_bar_title, g_font_24 ? g_font_24 : g_font_18);
    lv_label_set_long_mode(g_home_bar_title, LV_LABEL_LONG_MODE_SCROLL_CIRCULAR);
    lv_obj_set_style_text_color(g_home_bar_title, lv_color_hex(LIGHT_INK), 0);
    lv_obj_set_style_text_align(g_home_bar_title, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_size(g_home_bar_title, 280, 30);
    g_home_bar_title_next = lv_label_create(g_home_bar_title_box);
    lv_label_set_text(g_home_bar_title_next, TR("音乐"));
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
    lv_label_set_text(g_home_bar_drag_cur, TR("音乐"));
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
#define BROWSE_ROWS       12
#define BROWSE_ROW_H      76
#define BROWSE_STEP       84
#define BROWSE_CONTENT_Y  252
#define BROWSE_COLLAPSE   133

enum {
    BROWSE_KIND_PARENT = 0,
    BROWSE_KIND_DIR    = 1,
    BROWSE_KIND_TRACK  = 2,
};

typedef struct {
    int kind;
    int track_id;
    int track_count;
    char name[192];
    char path[SHELF_AUDIO_PATH_LEN];
} browse_item_t;

typedef struct {
    lv_obj_t * row;
    lv_obj_t * ic_box;
    lv_obj_t * ic_img;
    lv_obj_t * title;
    lv_obj_t * artist;
    lv_obj_t * time;
} browse_slot_t;

static struct {
    int tab, folder, count, first;
    int header_collapse;
    bool long_fired;
    char root_dir[SHELF_AUDIO_PATH_LEN];
    char cur_dir[SHELF_AUDIO_PATH_LEN];
    browse_item_t * items;
    lv_obj_t * page;
    lv_obj_t * title;
    lv_obj_t * search;
    lv_obj_t * search_icon;
    lv_obj_t * menu_btn;
    lv_obj_t * menu;
    lv_obj_t * list;
    lv_obj_t * spacer;
    lv_obj_t * empty;
    lv_obj_t * pills[NAV_COUNT];
    browse_slot_t rows[BROWSE_ROWS];
} browse;

static const char * const nav_names[] = {"音乐", "艺人", "曲库", "文件夹"};

static size_t folder_len(int id)
{
    const char * path = g_tracks[id].path;
    const char * slash = strrchr(path, '/');
    return slash ? (size_t) (slash - path) : 0;
}

static void browse_compute_root(void)
{
    browse.root_dir[0] = '\0';
    if (g_visible_songs <= 0 || !g_tracks) {
        snprintf(browse.root_dir, sizeof(browse.root_dir), "/card");
        return;
    }
    char common[SHELF_AUDIO_PATH_LEN];
    int first_id = g_visible_map[0];
    size_t n = folder_len(first_id);
    if (n >= sizeof(common)) n = sizeof(common) - 1;
    memcpy(common, g_tracks[first_id].path, n);
    common[n] = '\0';
    if (!common[0]) snprintf(common, sizeof(common), "/");

    for (int i = 1; i < g_visible_songs; i++) {
        const char * p = g_tracks[g_visible_map[i]].path;
        size_t j = 0;
        while (common[j] && p[j] && common[j] == p[j]) j++;
        if (common[j] == '\0' && (p[j] == '/' || p[j] == '\0')) continue;
        while (j > 1 && common[j - 1] != '/') j--;
        if (j > 1 && common[j - 1] == '/') j--;
        common[j] = '\0';
        if (j == 0) { snprintf(common, sizeof(common), "/"); break; }
    }
    /* Prefer showing at least one level of folders if all tracks sit in one leaf. */
    bool has_sub = false;
    size_t clen = strlen(common);
    for (int i = 0; i < g_visible_songs; i++) {
        const char * p = g_tracks[g_visible_map[i]].path;
        if (strncmp(p, common, clen) == 0 && p[clen] == '/') {
            if (strchr(p + clen + 1, '/') != NULL) { has_sub = true; break; }
        }
    }
    if (!has_sub && clen > 1) {
        char * sl = strrchr(common, '/');
        if (sl && sl != common) *sl = '\0';
    }
    snprintf(browse.root_dir, sizeof(browse.root_dir), "%s", common[0] ? common : "/");
}

static bool browse_in_sub(void)
{
    return browse.cur_dir[0] && browse.root_dir[0] &&
           strcmp(browse.cur_dir, browse.root_dir) != 0;
}

static int browse_item_cmp(const void * a, const void * b)
{
    const browse_item_t * x = (const browse_item_t *) a;
    const browse_item_t * y = (const browse_item_t *) b;
    if (x->kind != y->kind) return x->kind - y->kind;
    return strcasecmp(x->name, y->name);
}

static void browse_update_header(void)
{
    if (!browse.list) return;
    int sy = (int) lv_obj_get_scroll_y(browse.list);
    if (sy < 0) sy = 0;
    int collapse = sy > BROWSE_COLLAPSE ? BROWSE_COLLAPSE : sy;
    if (collapse == browse.header_collapse) return;
    browse.header_collapse = collapse;
    int title_y = 77 - collapse;
    int search_y = 166 - collapse;
    if (browse.title) {
        lv_obj_set_y(browse.title, title_y);
        if (collapse >= 120) lv_obj_add_flag(browse.title, LV_OBJ_FLAG_HIDDEN);
        else lv_obj_remove_flag(browse.title, LV_OBJ_FLAG_HIDDEN);
    }
    if (browse.search) lv_obj_set_y(browse.search, search_y);
    if (browse.search_icon) lv_obj_set_y(browse.search_icon, search_y + 21);
    if (browse.menu_btn) lv_obj_set_y(browse.menu_btn, search_y + 9);
}

static void browse_render(void)
{
    if (!browse.page || !browse.list) return;
    browse_update_header();
    int sy = (int) lv_obj_get_scroll_y(browse.list);
    int rel_y = sy - BROWSE_CONTENT_Y;
    int first = rel_y > 0 ? (rel_y / BROWSE_STEP) : 0;
    if (first > 0) first--;
    if (first == browse.first) return;
    browse.first = first;
    bool dark = shelf_theme_is_dark();

    for (int i = 0; i < BROWSE_ROWS; i++) {
        browse_slot_t * slot = &browse.rows[i];
        int index = first + i;
        if (index >= browse.count || !browse.items) {
            lv_obj_add_flag(slot->row, LV_OBJ_FLAG_HIDDEN);
            continue;
        }
        const browse_item_t * it = &browse.items[index];
        lv_obj_remove_flag(slot->row, LV_OBJ_FLAG_HIDDEN);
        lv_obj_set_y(slot->row, BROWSE_CONTENT_Y + index * BROWSE_STEP);

        char subtitle[256] = "";
        char duration[24] = "";
        const char * title = it->name;
        const char * ic_name = "folder";
        uint32_t ic_bg = dark ? 0x3B2F14u : 0xFEF3C7u;
        uint32_t ic_fg = dark ? 0xFBBF24u : 0xD97706u;
        bool is_playing = false;

        if (it->kind == BROWSE_KIND_PARENT) {
            title = "..";
            snprintf(subtitle, sizeof(subtitle), "%s", TR("返回上一级"));
            ic_name = "arrow_back";
            ic_bg = LIGHT_FIELD;
            ic_fg = LIGHT_MUTED;
        } else if (it->kind == BROWSE_KIND_DIR) {
            snprintf(subtitle, sizeof(subtitle), TR("%d 首曲目"), it->track_count);
            ic_name = "folder";
            ic_bg = dark ? 0x3B2F14u : 0xFEF3C7u;
            ic_fg = dark ? 0xFBBF24u : 0xD97706u;
        } else {
            const shelf_audio_track_t * track = &g_tracks[it->track_id];
            title = track->title;
            snprintf(subtitle, sizeof(subtitle), "%s", track_singer_name(track));
            if (track->duration_ms)
                shelf_audio_format_time(track->duration_ms, duration, sizeof(duration));
            ic_name = "music_note";
            ic_bg = dark ? 0x1D2D4Au : 0xDBEAFEu;
            ic_fg = dark ? 0x60A5FAu : 0x2563EBu;
            is_playing = (it->track_id == g_highlight);
        }

        if (slot->ic_box)
            lv_obj_set_style_bg_color(slot->ic_box, lv_color_hex(ic_bg), 0);
        if (slot->ic_img) {
            shelf_icon_set(slot->ic_img, ic_name);
            lv_obj_set_style_image_recolor(slot->ic_img, lv_color_hex(ic_fg), 0);
        }
        lv_label_set_text(slot->title, title);
        lv_label_set_text(slot->artist, subtitle);
        lv_label_set_text(slot->time, duration);
        lv_obj_set_style_bg_color(slot->row,
            lv_color_hex(is_playing ? LIGHT_SELECTED : LIGHT_SURFACE), 0);
    }
}

static void browse_filter(void)
{
    if (browse.tab != NAV_FOLDERS || !browse.page || !browse.search) return;
    if (!browse.root_dir[0]) browse_compute_root();
    if (!browse.cur_dir[0]) snprintf(browse.cur_dir, sizeof(browse.cur_dir), "%s", browse.root_dir);

    const char * q = lv_textarea_get_text(browse.search);
    bool has_q = (q && q[0] != '\0');
    bool in_sub = browse_in_sub();

    free(browse.items);
    browse.items = NULL;
    browse.count = 0;

    int cap = g_visible_songs + 32;
    browse_item_t * arr = (browse_item_t *) calloc((size_t) cap, sizeof(browse_item_t));
    if (!arr) {
        lv_label_set_text(browse.empty, TR("内存不足"));
        return;
    }
    int cnt = 0;

    /* 1. Linux-style ".." parent folder entry at top of every subfolder */
    if (in_sub && !has_q) {
        browse_item_t * up = &arr[cnt++];
        up->kind = BROWSE_KIND_PARENT;
        up->track_id = -1;
        snprintf(up->name, sizeof(up->name), "..");
    }

    size_t clen = strlen(browse.cur_dir);
    bool root_is_slash = (clen == 1 && browse.cur_dir[0] == '/');

    /* 2. Collect immediate child folders + direct tracks under cur_dir */
    int dir_start = cnt;
    for (int i = 0; i < g_visible_songs; i++) {
        int id = g_visible_map[i];
        const shelf_audio_track_t * t = &g_tracks[id];
        const char * p = t->path;
        const char * rest = NULL;
        if (root_is_slash) {
            if (p[0] == '/') rest = p + 1;
        } else {
            if (strncmp(p, browse.cur_dir, clen) == 0 && p[clen] == '/')
                rest = p + clen + 1;
        }
        if (!rest || !rest[0]) continue;

        const char * sl = strchr(rest, '/');
        if (sl) {
            /* Belongs to a child directory */
            size_t dlen = (size_t) (sl - rest);
            if (dlen == 0) continue;
            if (dlen >= sizeof(arr[0].name)) dlen = sizeof(arr[0].name) - 1;
            char dname[192];
            memcpy(dname, rest, dlen);
            dname[dlen] = '\0';
            if (has_q && !strcasestr(dname, q) && !strcasestr(p, q)) continue;

            int found = -1;
            for (int k = dir_start; k < cnt; k++) {
                if (arr[k].kind == BROWSE_KIND_DIR && strcmp(arr[k].name, dname) == 0) {
                    found = k;
                    break;
                }
            }
            if (found >= 0) {
                arr[found].track_count++;
            } else if (cnt < cap) {
                browse_item_t * di = &arr[cnt++];
                di->kind = BROWSE_KIND_DIR;
                di->track_id = id;
                di->track_count = 1;
                snprintf(di->name, sizeof(di->name), "%s", dname);
                if (root_is_slash) snprintf(di->path, sizeof(di->path), "/%s", dname);
                else snprintf(di->path, sizeof(di->path), "%s/%s", browse.cur_dir, dname);
            }
        } else {
            /* Direct audio file in cur_dir */
            if (has_q && !strcasestr(t->title, q) && !strcasestr(t->artist, q) &&
                !strcasestr(t->album, q) && !strcasestr(rest, q))
                continue;
            if (cnt < cap) {
                browse_item_t * fi = &arr[cnt++];
                fi->kind = BROWSE_KIND_TRACK;
                fi->track_id = id;
                snprintf(fi->name, sizeof(fi->name), "%s", t->title);
                snprintf(fi->path, sizeof(fi->path), "%s", t->path);
            }
        }
    }

    if (cnt - dir_start > 1)
        qsort(arr + dir_start, (size_t) (cnt - dir_start), sizeof(browse_item_t), browse_item_cmp);

    browse.items = arr;
    browse.count = cnt;

    /* Update title & top-return button */
    if (browse.title) {
        if (!in_sub) {
            lv_label_set_text(browse.title, TR("文件夹"));
        } else {
            const char * sl = strrchr(browse.cur_dir, '/');
            lv_label_set_text(browse.title, (sl && sl[1]) ? sl + 1 : browse.cur_dir);
        }
    }
    browse_menu_visible(in_sub);
    if (browse.menu) shelf_icon_set(browse.menu, "home");

    lv_label_set_text(browse.empty, browse.count ? "" :
                      has_q ? TR("没有匹配的结果") : TR("暂无音乐"));
    lv_obj_set_height(browse.spacer,
                      browse.count ? (BROWSE_CONTENT_Y + browse.count * BROWSE_STEP + 128) : 0);
    browse.first = -1;
    browse.header_collapse = -1;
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
#define COL_SCROLL_Y 0
#define COL_SCROLL_H SHELF_H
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
#define COL_ROW_POOL 10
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
    char pinyin[64];
    char pinyin_sub[48];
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

enum {
    COL_Q_NONE = 0,
    COL_Q_STD,
    COL_Q_HQ,
    COL_Q_OPUS_HQ,
    COL_Q_OPUS_HQP,
    COL_Q_SQ,
    COL_Q_HIRES,
};

typedef struct {
    lv_obj_t * box;
    lv_obj_t * img;
    lv_obj_t * glyph;
    lv_obj_t * ph_icon;
    int ph_icon_sz;
    int track;
    uint64_t cover_key;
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
    eq_bars_t eq;
    int bound;
    int slot_row;
    int8_t active_styled;
} col_card_t;

typedef struct {
    lv_obj_t * box;
    lv_obj_t * title;
    lv_obj_t * artist;
    lv_obj_t * q_badge;
    lv_obj_t * q_badge_lbl;
    col_art_slot_t art;
    eq_bars_t eq;
    int bound;
    int slot_row;
    int8_t active_styled;
} col_row_t;

static lv_obj_t * g_col_page;
static lv_obj_t * g_col_scroll;
static lv_obj_t * g_col_header_bg;
static lv_obj_t * g_col_title;
static lv_obj_t * g_col_search;
static lv_obj_t * g_col_search_icon;
static lv_obj_t * g_col_search_clear;
static lv_obj_t * g_col_hist_bar;
static lv_obj_t * g_col_artist_actions;
static lv_obj_t * g_col_top_btn;
static lv_obj_t * g_col_menu;
static lv_obj_t * g_col_menu_icon;
static lv_timer_t * g_col_search_timer;
static bool g_col_search_focused;
static bool g_col_long_fired;
#define COL_SEARCH_HIST_MAX 6
static char g_search_hist[COL_SEARCH_HIST_MAX][64];
static int g_search_hist_count;
static bool g_search_hist_loaded;

static lv_obj_t * g_act_sheet;
static lv_obj_t * g_act_card;
static bool g_act_sheet_open;
static int * g_act_tracks;
static int g_act_track_count;
static char g_act_jump_album[192];
static char g_act_jump_artist[192];
static lv_obj_t * g_music_toast;
static lv_obj_t * g_music_toast_lbl;
static lv_timer_t * g_music_toast_timer;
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
static int g_col_content_top = COL_HEADER_H - COL_SCROLL_Y;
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
static lv_obj_t * g_col_locate_play;
static bool g_col_locate_shown;
static bool g_col_locate_in_view;
static int32_t g_col_locate_morph_t;
static bool g_col_locate_long_fired;
static bool g_col_locate_tucked;
static lv_timer_t * g_col_locate_untuck_timer;

/* Cached playing-track artist split & collection display index so scrolling
 * Artists / Albums / Songs is strictly O(1) with zero per-pixel artist splitting. */
static int g_playing_cache_track = -2;
static char g_playing_artist_parts[SHELF_ARTIST_PARTS_MAX][SHELF_ARTIST_NAME_MAX];
static int g_playing_artist_count;
static int g_col_playing_disp_idx = -1;
static int g_col_playing_year_y = -1;

/* Cached sorted Artists items so switching back to Artists tab is instant. */
static col_item_t * g_artists_cache;
static int g_artists_cache_count;
static int g_artists_cache_track_count = -1;
static lv_obj_t * g_col_year_labels[COL_YEAR_LABEL_POOL];
static col_year_row_t * g_col_year_rows;
static int g_col_year_row_count;
static int g_col_year_total_h;
static char g_col_artist[192];
static uint32_t g_col_mask;
static int g_col_letter_pos[27];
static int g_col_index_current = -1;
static int g_col_index_pending_slot = -1;
static bool g_col_index_jumped;
static bool g_col_index_dragging;
static lv_timer_t * g_col_index_dwell_timer;
static int g_col_last_render_mode = -1;
static lv_point_t g_col_press_pt;
static int g_col_press_scroll_y;
static bool g_col_press_was_scrolling;
static bool g_col_press_valid;
static lv_timer_t * g_col_art_timer;
static lv_timer_t * g_music_init_timer;
static uint32_t g_col_scroll_tick;
static int g_col_last_scroll_y;
static int g_col_scroll_dir = 1;
static int g_col_vis_first;
static int g_col_vis_last;
static bool g_col_search_ignore;
static bool g_col_back_to_home;
static int g_col_album_return_mode = COL_MODE_ARTISTS;
static int g_col_album_return_tab = NAV_ARTISTS;
static char g_art_pick_names[SHELF_ARTIST_PARTS_MAX][SHELF_ARTIST_NAME_MAX];
static int g_art_pick_count;
static int g_art_pick_ret_mode = COL_MODE_ARTISTS;
static int g_art_pick_ret_tab = NAV_ARTISTS;

static lv_obj_t * g_album_page;
static lv_obj_t * g_album_scroll;
static lv_obj_t * g_album_rows;
static lv_obj_t * g_album_list;
static lv_obj_t * g_album_title_label;
static lv_obj_t * g_album_artist_label;
static lv_obj_t * g_album_count_label;
static lv_obj_t * g_album_play_all;
static lv_obj_t * g_album_actions;
static lv_obj_t * g_album_back;
static lv_obj_t * g_album_fab;
static lv_obj_t * g_album_fab_icon;
static lv_obj_t * g_album_fab_play;
static bool g_album_fab_in_view;
static bool g_album_fab_long_fired;
static col_art_slot_t g_album_art_slot;
static col_art_slot_t * g_album_row_arts;
static int g_album_row_art_count;
static lv_obj_t ** g_album_row_boxes;
static lv_obj_t ** g_album_row_titles;
static lv_obj_t ** g_album_row_artists;
static eq_bars_t * g_album_row_eqs;
static int g_album_row_ui_count;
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

static uint32_t col_track_quality_tier(const shelf_audio_track_t * t, bool allow_stat)
{
    if (!t) return COL_Q_NONE;
    if (col_format_lossless(t->format)) {
        return t->sample_rate >= 88200 ? COL_Q_HIRES : COL_Q_SQ;
    }
    if (!allow_stat) return COL_Q_NONE;
    uint32_t kbps = 0;
    if (t->duration_ms >= 1000) {
        uint64_t fsz = t->file_size;
        if (fsz == 0 && allow_stat && t->path[0]) {
            struct stat st;
            if (stat(t->path, &st) == 0 && st.st_size > 0)
                fsz = (uint64_t) st.st_size;
        }
        if (fsz > 0) {
            uint64_t b = fsz * 8ull / t->duration_ms;
            if (b > 0 && b < 20000) kbps = (uint32_t) b;
        }
    }
    if (t->format[0] && !strcasecmp(t->format, "opus")) {
        if (kbps >= 160) return COL_Q_OPUS_HQP;
        if (kbps >= 96) return COL_Q_OPUS_HQ;
        return COL_Q_STD;
    }
    if (t->format[0] && !strcasecmp(t->format, "mp3")) {
        return kbps >= 256 ? COL_Q_HQ : COL_Q_STD;
    }
    if (t->format[0] && (!strcasecmp(t->format, "aac") ||
                         !strcasecmp(t->format, "m4a") ||
                         !strcasecmp(t->format, "ogg") ||
                         !strcasecmp(t->format, "oga") ||
                         !strcasecmp(t->format, "vorbis"))) {
        return kbps >= 192 ? COL_Q_HQ : COL_Q_STD;
    }
    return COL_Q_STD;
}

static uint32_t col_track_quality(const shelf_audio_track_t * t)
{
    return col_track_quality_tier(t, true);
}

static int col_apply_quality_badge(lv_obj_t * pill, lv_obj_t * lbl, uint32_t tier)
{
    const char * txt = "STD";
    uint32_t fg = 0x787482, bg = 0xECEAF0, bd = 0xC5C0D0;
    switch (tier) {
    case COL_Q_HIRES:
        txt = "Hi-Res";   fg = 0xB8860B; bg = 0xFDF3D7; bd = 0xD4AF37; break;
    case COL_Q_SQ:
        txt = "SQ";       fg = 0x6750A4; bg = 0xEFE8FA; bd = 0x9A82DB; break;
    case COL_Q_OPUS_HQP:
        txt = "OPUS HQ+"; fg = 0x00796B; bg = 0xE0F2F1; bd = 0x26A69A; break;
    case COL_Q_OPUS_HQ:
        txt = "OPUS HQ";  fg = 0x0277BD; bg = 0xE1F5FE; bd = 0x29B6F6; break;
    case COL_Q_HQ:
        txt = "HQ";       fg = 0xD86A14; bg = 0xFEF0E1; bd = 0xF39C4F; break;
    case COL_Q_STD:
    default:
        txt = "STD";      fg = 0x787482; bg = 0xECEAF0; bd = 0xC5C0D0; break;
    }
    int w = 44;
    if (g_font_12) {
        lv_point_t sz;
        lv_text_get_size(&sz, txt, g_font_12, 0, 0, LV_COORD_MAX, LV_TEXT_FLAG_EXPAND);
        w = (int) sz.x + 14;
    } else {
        w = (int) strlen(txt) * 8 + 14;
    }
    if (w < 34) w = 34;
    if (pill) {
        lv_obj_set_size(pill, w, 22);
        lv_obj_set_style_bg_color(pill, lv_color_hex(bg), 0);
        lv_obj_set_style_bg_opa(pill, LV_OPA_COVER, 0);
        lv_obj_set_style_border_color(pill, lv_color_hex(bd), 0);
        lv_obj_set_style_border_width(pill, 1, 0);
        lv_obj_set_style_border_opa(pill, 220, 0);
        lv_obj_set_style_radius(pill, 6, 0);
        lv_obj_remove_flag(pill, LV_OBJ_FLAG_HIDDEN);
    }
    if (lbl) {
        lv_label_set_text(lbl, txt);
        lv_obj_set_style_text_color(lbl, lv_color_hex(fg), 0);
        lv_obj_center(lbl);
    }
    return w;
}

static void music_apply_placeholder(lv_obj_t * box, lv_obj_t * glyph,
                                    lv_obj_t ** ph_icon, int icon_sz,
                                    const char * name, int salt)
{
    if (!box) return;
    bool gray = shelf_ui_cover_placeholder() == SHELF_COVER_PLACEHOLDER_GRAY_MINIMAL;
    if (gray) {
        lv_obj_set_style_bg_color(box, lv_color_hex(0xECEAF2), 0);
        lv_obj_set_style_bg_grad_color(box, lv_color_hex(0xECEAF2), 0);
        lv_obj_set_style_bg_grad_dir(box, LV_GRAD_DIR_NONE, 0);
        lv_obj_set_style_bg_opa(box, LV_OPA_COVER, 0);
        lv_obj_set_style_border_width(box, 1, 0);
        lv_obj_set_style_border_color(box, lv_color_hex(0xDDD9E6), 0);
        lv_obj_set_style_border_opa(box, 180, 0);
        if (glyph) lv_obj_add_flag(glyph, LV_OBJ_FLAG_HIDDEN);
        if (ph_icon) {
            if (!*ph_icon) {
                int sz = icon_sz > 0 ? icon_sz : 28;
                *ph_icon = shelf_icon_create(box, "music_note", 0, 0, sz);
                lv_obj_clear_flag(*ph_icon, LV_OBJ_FLAG_CLICKABLE);
                lv_obj_set_style_image_recolor(*ph_icon, lv_color_hex(0x9E99A8), 0);
                lv_obj_set_style_image_recolor_opa(*ph_icon, LV_OPA_COVER, 0);
                lv_obj_center(*ph_icon);
            }
            lv_obj_remove_flag(*ph_icon, LV_OBJ_FLAG_HIDDEN);
        }
    } else {
        uint32_t c1 = name_color(name, salt);
        uint32_t c2 = mix_color(c1, 0x0E1016, 55);
        lv_obj_set_style_bg_color(box, lv_color_hex(c1), 0);
        lv_obj_set_style_bg_grad_color(box, lv_color_hex(c2), 0);
        lv_obj_set_style_bg_grad_dir(box, LV_GRAD_DIR_VER, 0);
        lv_obj_set_style_bg_opa(box, LV_OPA_COVER, 0);
        lv_obj_set_style_border_width(box, 0, 0);
        if (ph_icon && *ph_icon) lv_obj_add_flag(*ph_icon, LV_OBJ_FLAG_HIDDEN);
        if (glyph) {
            char g[8];
            first_glyph(name, g);
            lv_label_set_text(glyph, g);
            lv_obj_remove_flag(glyph, LV_OBJ_FLAG_HIDDEN);
        }
    }
}

static int col_item_cmp(const void * a, const void * b)
{
    const col_item_t * x = (const col_item_t *) a;
    const col_item_t * y = (const col_item_t *) b;
    /* Always group by A-Z (slots 0..25) followed by # (slot 26) so the
     * alphabet index bar stays strictly monotonic whether pinyin sort is
     * enabled (CJK mapped to A-Z) or disabled (digits/symbols/CJK all in #). */
    int sx = shelf_index_slot_for_char(x->initial);
    int sy = shelf_index_slot_for_char(y->initial);
    if (sx != sy) return sx - sy;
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

static void col_item_cache_pinyin(col_item_t * it)
{
    if (!it) return;
    if (it->name[0]) pinyin_initials(it->name, it->pinyin, sizeof(it->pinyin));
    else it->pinyin[0] = '\0';
    if (it->sub[0]) pinyin_initials(it->sub, it->pinyin_sub, sizeof(it->pinyin_sub));
    else it->pinyin_sub[0] = '\0';
}

static void col_build_artists(void)
{
    col_clear_items();
    if (!g_tracks || g_track_count <= 0) return;
    if (g_artists_cache && g_artists_cache_count > 0 &&
        g_artists_cache_track_count == g_track_count) {
        g_col_items = (col_item_t *) malloc((size_t) g_artists_cache_count * sizeof(*g_col_items));
        if (g_col_items) {
            memcpy(g_col_items, g_artists_cache,
                   (size_t) g_artists_cache_count * sizeof(*g_col_items));
            g_col_count = g_artists_cache_count;
            return;
        }
    }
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
        col_item_cache_pinyin(it);
        i = j;
    }
    free(pairs);
    col_sort_items();
    free(g_artists_cache);
    g_artists_cache = NULL;
    g_artists_cache_count = 0;
    g_artists_cache_track_count = -1;
    if (g_col_count > 0) {
        g_artists_cache = (col_item_t *) malloc((size_t) g_col_count * sizeof(*g_col_items));
        if (g_artists_cache) {
            memcpy(g_artists_cache, g_col_items,
                   (size_t) g_col_count * sizeof(*g_col_items));
            g_artists_cache_count = g_col_count;
            g_artists_cache_track_count = g_track_count;
        }
    }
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
            col_item_cache_pinyin(it);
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
        /* Lossless tier is free (sample_rate is already in memory); lossy
         * bitrate stat() is computed lazily in col_bind_row() on visible rows. */
        it->quality = col_track_quality_tier(t, false);
        it->initial = shelf_pinyin_initial(it->name);
        col_item_cache_pinyin(it);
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
            col_item_cache_pinyin(it);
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

static bool col_cover_decode_pixels(uint64_t cover_key, const char * path, int side,
                                    uint16_t ** out_px, int * out_w, int * out_h)
{
    if (out_px) *out_px = NULL;
    if (out_w) *out_w = 0;
    if (out_h) *out_h = 0;
    if (!path || !path[0] || side <= 0 || !out_px || !out_w || !out_h) return false;
    return shelf_cover_pak_get(cover_key, path, side, out_px, out_w, out_h);
}

static lv_image_dsc_t * col_cover_dsc(int track, int side)
{
    if (!g_tracks || track < 0 || track >= g_track_count || side <= 0) return NULL;
    uint16_t * pixels = NULL;
    int w = 0, h = 0;
    if (!col_cover_decode_pixels(g_tracks[track].cover_key, g_tracks[track].path,
                                 side, &pixels, &w, &h) || !pixels)
        return NULL;
    lv_image_dsc_t * dsc = (lv_image_dsc_t *) malloc(sizeof(*dsc));
    if (!dsc) {
        free(pixels);
        return NULL;
    }
    memset(dsc, 0, sizeof(*dsc));
    describe_pixels(dsc, pixels, w, h);
    return dsc;
}

/* LRU of decoded covers backed by a low-priority background decode thread so
 * scrolling and lookahead prefetching never block the UI thread.
 * Keyed by cover_key so all tracks in an album share a single RAM slot! */
#define COL_COVER_CACHE_SLOTS 64
typedef struct {
    int track;
    uint64_t cover_key;
    int side;
    lv_image_dsc_t * dsc;
    int refs;
    uint32_t last_used;
    bool valid;
    bool missing;
    bool purge;
} col_cover_cache_t;

static uint64_t col_track_cover_key(int track)
{
    if (!g_tracks || track < 0 || track >= g_track_count) return 0;
    if (g_tracks[track].cover_key != 0) return g_tracks[track].cover_key;
    return shelf_cover_pak_key_for_path(g_tracks[track].path);
}

static col_cover_cache_t g_col_cover_cache[COL_COVER_CACHE_SLOTS];
static uint32_t g_col_cover_clock;

static pthread_mutex_t g_col_worker_mu = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t g_col_worker_cv = PTHREAD_COND_INITIALIZER;
static bool g_col_worker_started;
static bool g_col_worker_busy;
static bool g_col_worker_has_req;
static bool g_col_worker_has_res;
static uint32_t g_col_worker_epoch;
static int g_col_req_track;
static int g_col_req_side;
static uint64_t g_col_req_ckey;
static uint32_t g_col_req_epoch;
static char g_col_req_path[SHELF_AUDIO_PATH_LEN];
static int g_col_res_track;
static int g_col_res_side;
static uint32_t g_col_res_epoch;
static uint16_t * g_col_res_px;
static int g_col_res_w;
static int g_col_res_h;
static bool g_col_res_ok;

static void * col_cover_worker_thread(void * arg)
{
    (void) arg;
    for (;;) {
        int track = -1, side = 0;
        uint64_t ckey = 0;
        uint32_t epoch = 0;
        char path[SHELF_AUDIO_PATH_LEN];
        pthread_mutex_lock(&g_col_worker_mu);
        while (!g_col_worker_has_req)
            pthread_cond_wait(&g_col_worker_cv, &g_col_worker_mu);
        g_col_worker_has_req = false;
        g_col_worker_busy = true;
        track = g_col_req_track;
        side = g_col_req_side;
        ckey = g_col_req_ckey;
        epoch = g_col_req_epoch;
        snprintf(path, sizeof(path), "%s", g_col_req_path);
        pthread_mutex_unlock(&g_col_worker_mu);

        uint16_t * px = NULL;
        int w = 0, h = 0;
        bool ok = col_cover_decode_pixels(ckey, path, side, &px, &w, &h);

        pthread_mutex_lock(&g_col_worker_mu);
        if (epoch != g_col_worker_epoch) {
            free(px);
        } else {
            free(g_col_res_px);
            g_col_res_track = track;
            g_col_res_side = side;
            g_col_res_epoch = epoch;
            g_col_res_px = ok ? px : NULL;
            g_col_res_w = w;
            g_col_res_h = h;
            g_col_res_ok = ok && px != NULL;
            g_col_worker_has_res = true;
            if (!ok) free(px);
        }
        g_col_worker_busy = false;
        pthread_mutex_unlock(&g_col_worker_mu);
    }
    return NULL;
}

static void col_worker_ensure_started(void)
{
    pthread_mutex_lock(&g_col_worker_mu);
    if (!g_col_worker_started) {
        pthread_attr_t attr;
        pthread_attr_init(&attr);
        pthread_attr_setdetachstate(&attr, PTHREAD_CREATE_DETACHED);
        pthread_t tid;
        if (pthread_create(&tid, &attr, col_cover_worker_thread, NULL) == 0)
            g_col_worker_started = true;
        pthread_attr_destroy(&attr);
    }
    pthread_mutex_unlock(&g_col_worker_mu);
}

static void col_worker_cancel(void)
{
    pthread_mutex_lock(&g_col_worker_mu);
    g_col_worker_epoch++;
    g_col_worker_has_req = false;
    g_col_worker_has_res = false;
    free(g_col_res_px);
    g_col_res_px = NULL;
    g_col_res_ok = false;
    pthread_mutex_unlock(&g_col_worker_mu);
}

static bool col_worker_submit(int track, int side)
{
    if (!g_tracks || track < 0 || track >= g_track_count || side <= 0) return false;
    col_worker_ensure_started();
    pthread_mutex_lock(&g_col_worker_mu);
    if (!g_col_worker_started || g_col_worker_busy || g_col_worker_has_req) {
        pthread_mutex_unlock(&g_col_worker_mu);
        return false;
    }
    g_col_req_track = track;
    g_col_req_side = side;
    g_col_req_ckey = g_tracks[track].cover_key;
    g_col_req_epoch = g_col_worker_epoch;
    snprintf(g_col_req_path, sizeof(g_col_req_path), "%s", g_tracks[track].path);
    g_col_worker_has_req = true;
    pthread_cond_signal(&g_col_worker_cv);
    pthread_mutex_unlock(&g_col_worker_mu);
    return true;
}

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
    uint64_t ck = col_track_cover_key(track);
    for (int i = 0; i < COL_COVER_CACHE_SLOTS; i++) {
        col_cover_cache_t * e = &g_col_cover_cache[i];
        if (!e->valid || e->purge || e->side != side) continue;
        bool match = (ck != 0 && e->cover_key != 0)
            ? (e->cover_key == ck)
            : (e->track == track);
        if (!match) continue;
        e->last_used = ++g_col_cover_clock;
        return e;
    }
    return NULL;
}

static col_cover_cache_t * col_cover_cache_alloc_slot(int track, int side)
{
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
    victim->cover_key = col_track_cover_key(track);
    victim->side = side;
    victim->last_used = ++g_col_cover_clock;
    return victim;
}

/* Pre-round the 4 corners of an RGB565 cover buffer ONCE in RAM against the card
 * surface color (~220 pixels, <0.01 ms). Eliminates LVGL's runtime clip_corner
 * (which allocates two ARGB8888 offscreen layers per visible cover EVERY frame)
 * and lets LVGL hit its pure 1:1 RGB565 memcpy fast path! */
static void rgb565_round_corners(uint16_t * px, int w, int h, int r, uint32_t bg_hex)
{
    if (!px || w < 2 * r || h < 2 * r || r <= 0) return;
    uint32_t br = (bg_hex >> 16) & 0xFFu;
    uint32_t bg = (bg_hex >> 8) & 0xFFu;
    uint32_t bb = bg_hex & 0xFFu;
    uint16_t bg565 = (uint16_t) (((br >> 3) << 11) | ((bg >> 2) << 5) | (bb >> 3));
    float rf = (float) r;
    float r_in = rf - 0.75f;
    float r_out = rf + 0.75f;
    float r_in2 = r_in * r_in;
    float r_out2 = r_out * r_out;

    for (int dy = 0; dy < r; dy++) {
        float fy = rf - 0.5f - (float) dy;
        float fy2 = fy * fy;
        for (int dx = 0; dx < r; dx++) {
            float fx = rf - 0.5f - (float) dx;
            float d2 = fx * fx + fy2;
            if (d2 <= r_in2) continue;
            uint32_t alpha = 0;
            if (d2 < r_out2) {
                /* Smooth linear AA ramp across the 1.5px circle edge */
                float d = (d2 - r_in2) / (r_out2 - r_in2);
                int a = (int) ((1.0f - d) * 255.0f + 0.5f);
                if (a < 0) a = 0;
                if (a > 255) a = 255;
                alpha = (uint32_t) a;
            }
            int coords[4][2] = {
                { dx, dy },
                { w - 1 - dx, dy },
                { dx, h - 1 - dy },
                { w - 1 - dx, h - 1 - dy },
            };
            for (int c = 0; c < 4; c++) {
                uint16_t * cell = &px[(size_t) coords[c][1] * (size_t) w + (size_t) coords[c][0]];
                if (alpha == 0) {
                    *cell = bg565;
                } else {
                    uint16_t p = *cell;
                    uint32_t sr = ((p >> 11) & 31u) * 255u / 31u;
                    uint32_t sg = ((p >> 5) & 63u) * 255u / 63u;
                    uint32_t sb = (p & 31u) * 255u / 31u;
                    uint32_t inv = 255u - alpha;
                    uint32_t mr = (sr * alpha + br * inv) / 255u;
                    uint32_t mg = (sg * alpha + bg * inv) / 255u;
                    uint32_t mb = (sb * alpha + bb * inv) / 255u;
                    *cell = (uint16_t) (((mr >> 3) << 11) | ((mg >> 2) << 5) | (mb >> 3));
                }
            }
        }
    }
}

static col_cover_cache_t * col_cover_cache_insert(int track, int side,
                                                  uint16_t * px, int w, int h, bool ok)
{
    col_cover_cache_t * e = col_cover_cache_find(track, side);
    if (e) {
        free(px);
        return e;
    }
    e = col_cover_cache_alloc_slot(track, side);
    if (!e) {
        free(px);
        return NULL;
    }
    if (ok && px && w > 0 && h > 0) {
        if (side == 76 && w == 76 && h == 76) {
            uint32_t rbg = shelf_ui_dark_mode() ? LIGHT_CARD : 0xF8F4FF;
            rgb565_round_corners(px, w, h, 16, rbg);
        } else if (side == 164 && w == 164 && h == 164) {
            rgb565_round_corners(px, w, h, 16, LIGHT_SURFACE);
        }
        lv_image_dsc_t * dsc = (lv_image_dsc_t *) malloc(sizeof(*dsc));
        if (dsc) {
            memset(dsc, 0, sizeof(*dsc));
            describe_pixels(dsc, px, w, h);
            e->dsc = dsc;
            e->missing = false;
            return e;
        }
    }
    free(px);
    e->dsc = NULL;
    e->missing = true;
    return e;
}

static col_cover_cache_t * col_cover_cache_get(int track, int side)
{
    if (track < 0 || side <= 0) return NULL;
    col_cover_cache_t * found = col_cover_cache_find(track, side);
    if (found) return found;
    col_cover_cache_t * victim = col_cover_cache_alloc_slot(track, side);
    if (!victim) return NULL;
    victim->dsc = col_cover_dsc(track, side);
    victim->missing = victim->dsc == NULL;
    return victim;
}

static void col_cover_cache_reset(void)
{
    col_worker_cancel();
    for (int i = 0; i < COL_COVER_CACHE_SLOTS; i++) {
        col_cover_cache_t * e = &g_col_cover_cache[i];
        if (!e->valid) continue;
        if (e->refs <= 0) col_cover_cache_free_entry(e);
        else e->purge = true;
    }
}

static void col_art_img_free_cb(lv_event_t * e)
{
    lv_obj_t * img = lv_event_get_target(e);
    if (!img) return;
    col_cover_cache_t * ce = (col_cover_cache_t *) lv_obj_get_user_data(img);
    if (!ce) return;
    lv_obj_set_user_data(img, NULL);
    if (ce->refs > 0) ce->refs--;
    if (ce->refs == 0 && ce->purge) col_cover_cache_free_entry(ce);
}

static void col_art_detach_entry(col_art_slot_t * s)
{
    if (!s || !s->img) return;
    col_cover_cache_t * old = (col_cover_cache_t *) lv_obj_get_user_data(s->img);
    if (old) {
        lv_obj_set_user_data(s->img, NULL);
        lv_image_set_src(s->img, NULL);
        if (old->refs > 0) old->refs--;
        if (old->refs == 0 && old->purge) col_cover_cache_free_entry(old);
    }
    if (!lv_obj_has_flag(s->img, LV_OBJ_FLAG_HIDDEN))
        lv_obj_add_flag(s->img, LV_OBJ_FLAG_HIDDEN);
}

static bool col_art_attach_entry(col_art_slot_t * s, col_cover_cache_t * ce)
{
    if (!s || !s->box || !ce || !ce->dsc) return false;
    int dw = s->display_w > 0 ? s->display_w : s->display_side;
    int dh = s->display_h > 0 ? s->display_h : s->display_side;
    if (!s->img) {
        lv_obj_t * img = lv_image_create(s->box);
        lv_obj_clear_flag(img, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_set_pos(img, 0, 0);
        lv_obj_set_size(img, dw, dh);
        lv_obj_set_user_data(img, NULL);
        lv_obj_add_event_cb(img, col_art_img_free_cb, LV_EVENT_DELETE, NULL);
        s->img = img;
    } else if ((int) lv_obj_get_width(s->img) != dw || (int) lv_obj_get_height(s->img) != dh) {
        lv_obj_set_size(s->img, dw, dh);
    }

    col_cover_cache_t * old = (col_cover_cache_t *) lv_obj_get_user_data(s->img);
    ce->refs++;
    if (old) {
        if (old->refs > 0) old->refs--;
        if (old->refs == 0 && old->purge) col_cover_cache_free_entry(old);
    }
    lv_obj_set_user_data(s->img, ce);
    lv_image_set_src(s->img, ce->dsc);
    /* Exact 1:1 raw RGB565 fast path (ZERO LVGL software affine scaling!). */
    if (ce->dsc->header.w == (uint32_t) dw && ce->dsc->header.h == (uint32_t) dh)
        lv_image_set_inner_align(s->img, LV_IMAGE_ALIGN_TOP_LEFT);
    else
        lv_image_set_inner_align(s->img, LV_IMAGE_ALIGN_COVER);
    if (lv_obj_has_flag(s->img, LV_OBJ_FLAG_HIDDEN))
        lv_obj_remove_flag(s->img, LV_OBJ_FLAG_HIDDEN);
    s->need = false;
    if (s->glyph && !lv_obj_has_flag(s->glyph, LV_OBJ_FLAG_HIDDEN))
        lv_obj_add_flag(s->glyph, LV_OBJ_FLAG_HIDDEN);
    if (s->ph_icon && !lv_obj_has_flag(s->ph_icon, LV_OBJ_FLAG_HIDDEN))
        lv_obj_add_flag(s->ph_icon, LV_OBJ_FLAG_HIDDEN);
    return true;
}

static void col_art_try_attach_slot(col_art_slot_t * s, col_cover_cache_t * ce)
{
    if (!s || !s->need || !ce) return;
    if (s->side != ce->side) return;
    bool match = (s->cover_key != 0 && ce->cover_key != 0)
        ? (s->cover_key == ce->cover_key)
        : (s->track == ce->track);
    if (!match) return;
    if (ce->dsc) col_art_attach_entry(s, ce);
    else s->need = false;
}

static void col_art_harvest(void)
{
    bool have = false;
    int track = -1, side = 0, w = 0, h = 0;
    uint32_t epoch = 0;
    uint16_t * px = NULL;
    bool ok = false;
    pthread_mutex_lock(&g_col_worker_mu);
    if (g_col_worker_has_res) {
        have = true;
        track = g_col_res_track;
        side = g_col_res_side;
        epoch = g_col_res_epoch;
        px = g_col_res_px;
        w = g_col_res_w;
        h = g_col_res_h;
        ok = g_col_res_ok;
        g_col_res_px = NULL;
        g_col_res_ok = false;
        g_col_worker_has_res = false;
    }
    pthread_mutex_unlock(&g_col_worker_mu);
    if (!have) return;
    if (epoch != g_col_worker_epoch) {
        free(px);
        return;
    }
    col_cover_cache_t * ce = col_cover_cache_insert(track, side, px, w, h, ok);
    if (!ce) return;
    if (g_album_page && !lv_obj_has_flag(g_album_page, LV_OBJ_FLAG_HIDDEN)) {
        col_art_try_attach_slot(&g_album_art_slot, ce);
        for (int i = 0; i < g_album_row_art_count; i++)
            col_art_try_attach_slot(&g_album_row_arts[i], ce);
    }
    for (int i = 0; i < COL_CARD_POOL; i++) {
        if (g_col_cards[i].box && !lv_obj_has_flag(g_col_cards[i].box, LV_OBJ_FLAG_HIDDEN))
            col_art_try_attach_slot(&g_col_cards[i].art, ce);
    }
    for (int i = 0; i < COL_ROW_POOL; i++) {
        if (g_col_rows[i].box && !lv_obj_has_flag(g_col_rows[i].box, LV_OBJ_FLAG_HIDDEN))
            col_art_try_attach_slot(&g_col_rows[i].art, ce);
    }
}

static bool col_pick_visible_job(int * out_track, int * out_side)
{
    if (g_album_page && !lv_obj_has_flag(g_album_page, LV_OBJ_FLAG_HIDDEN)) {
        if (g_album_art_slot.need && g_album_art_slot.track >= 0) {
            col_cover_cache_t * ce = col_cover_cache_find(g_album_art_slot.track, g_album_art_slot.side);
            if (ce) col_art_try_attach_slot(&g_album_art_slot, ce);
            else { *out_track = g_album_art_slot.track; *out_side = g_album_art_slot.side; return true; }
        }
        for (int i = 0; i < g_album_row_art_count; i++) {
            col_art_slot_t * s = &g_album_row_arts[i];
            if (!s->need || s->track < 0) continue;
            col_cover_cache_t * ce = col_cover_cache_find(s->track, s->side);
            if (ce) col_art_try_attach_slot(s, ce);
            else { *out_track = s->track; *out_side = s->side; return true; }
        }
    }
    for (int i = 0; i < COL_CARD_POOL; i++) {
        if (!g_col_cards[i].box || lv_obj_has_flag(g_col_cards[i].box, LV_OBJ_FLAG_HIDDEN))
            continue;
        col_art_slot_t * s = &g_col_cards[i].art;
        if (!s->need || s->track < 0) continue;
        col_cover_cache_t * ce = col_cover_cache_find(s->track, s->side);
        if (ce) col_art_try_attach_slot(s, ce);
        else { *out_track = s->track; *out_side = s->side; return true; }
    }
    for (int i = 0; i < COL_ROW_POOL; i++) {
        if (!g_col_rows[i].box || lv_obj_has_flag(g_col_rows[i].box, LV_OBJ_FLAG_HIDDEN))
            continue;
        col_art_slot_t * s = &g_col_rows[i].art;
        if (!s->need || s->track < 0) continue;
        col_cover_cache_t * ce = col_cover_cache_find(s->track, s->side);
        if (ce) col_art_try_attach_slot(s, ce);
        else { *out_track = s->track; *out_side = s->side; return true; }
    }
    return false;
}

static bool col_pick_lookahead_job(int * out_track, int * out_side)
{
    int rows = shelf_ui_cover_prefetch_rows();
    if (rows <= 0 || !g_col_page || lv_obj_has_flag(g_col_page, LV_OBJ_FLAG_HIDDEN))
        return false;
    if (!g_col_filtered || !g_col_items || g_col_filtered_count <= 0) return false;
    bool is_lib = g_col_mode == COL_MODE_LIBRARY;
    int step = is_lib ? 1 : 2;
    int count = rows * step;
    int side = is_lib ? 76 : 164;
    int dir = g_col_scroll_dir < 0 ? -1 : 1;
    int start = dir > 0 ? (g_col_vis_last + 1) : (g_col_vis_first - 1);
    for (int k = 0; k < count; k++) {
        int idx = start + k * dir;
        if (idx < 0 || idx >= g_col_filtered_count) break;
        int item_idx = g_col_filtered[idx];
        if (item_idx < 0 || item_idx >= g_col_count) continue;
        int track = g_col_items[item_idx].track;
        if (track < 0 || track >= g_track_count) continue;
        if (!col_cover_cache_find(track, side)) {
            *out_track = track;
            *out_side = side;
            return true;
        }
    }
    return false;
}

static void col_art_kick(void);

static void col_art_tick(lv_timer_t * timer)
{
    if (g_wps_open || shelf_ui_is_closing()) return;
    col_art_harvest();

    bool busy = false;
    pthread_mutex_lock(&g_col_worker_mu);
    busy = g_col_worker_busy || g_col_worker_has_req;
    pthread_mutex_unlock(&g_col_worker_mu);
    if (busy) return;

    int lazy_ms = shelf_ui_cover_lazy_ms();
    if (lazy_ms > 0 && lv_tick_get() - g_col_scroll_tick < (uint32_t) lazy_ms)
        return;

    int mode = shelf_ui_cover_prefetch_mode();
    int track = -1, side = 0;
    bool have = false;
    if (mode == SHELF_COVER_PREFETCH_LOOKAHEAD_FIRST) {
        have = col_pick_lookahead_job(&track, &side);
        if (!have) have = col_pick_visible_job(&track, &side);
    } else if (mode == SHELF_COVER_PREFETCH_VISIBLE_FIRST) {
        have = col_pick_visible_job(&track, &side);
        if (!have) have = col_pick_lookahead_job(&track, &side);
    } else {
        have = col_pick_visible_job(&track, &side);
    }
    if (have) {
        (void) col_worker_submit(track, side);
        return;
    }
    lv_timer_delete(timer);
    g_col_art_timer = NULL;
}

static void col_art_kick(void)
{
    if (!g_col_art_timer)
        g_col_art_timer = lv_timer_create(col_art_tick, 25, NULL);
}

static void col_art_bind_sizes(col_art_slot_t * s, int track,
                               int display_w, int display_h,
                               int decode_side, const char * name)
{
    if (!s || !s->box) return;
    uint64_t ck = col_track_cover_key(track);
    bool same = (s->track == track && s->side == decode_side &&
                 s->display_side == display_w && s->display_w == display_w &&
                 s->display_h == display_h);
    if (same && s->img && !lv_obj_has_flag(s->img, LV_OBJ_FLAG_HIDDEN) && !s->need)
        return;

    s->gen++;
    s->track = track;
    s->cover_key = ck;
    s->side = decode_side;
    s->display_side = display_w;
    s->display_w = display_w;
    s->display_h = display_h;
    s->need = (track >= 0);

    /* Fast cache-first path: check RAM LRU, then 0-CPU exact 1:1 L1 .pak (76/164).
     * On HIT we attach immediately and SKIP placeholder styling & widget churn! */
    col_cover_cache_t * ce = (track >= 0) ? col_cover_cache_find(track, decode_side) : NULL;
    if (!ce && track >= 0 && ck != 0) {
        uint16_t * px = NULL;
        int pw = 0, ph = 0;
        shelf_pak_status_t pst = shelf_cover_pak_get_cached_only(
            ck, decode_side, &px, &pw, &ph);
        if (pst == SHELF_PAK_HIT && px) {
            ce = col_cover_cache_insert(track, decode_side, px, pw, ph, true);
        } else if (pst == SHELF_PAK_NOCOVER) {
            ce = col_cover_cache_insert(track, decode_side, NULL, 0, 0, false);
        }
    }

    if (ce && ce->dsc) {
        col_art_attach_entry(s, ce);
        return;
    }

    /* Cache miss or confirmed NOCOVER: hide persistent img (never delete!) and show placeholder. */
    col_art_detach_entry(s);
    int icon_sz = display_w >= 140 ? 48 : (display_w >= 72 ? 32 : 26);
    music_apply_placeholder(s->box, s->glyph, &s->ph_icon, icon_sz, name, 5);
    if (ce && ce->missing) {
        s->need = false;
    } else if (s->need) {
        col_art_kick();
    }
}

static void col_art_bind(col_art_slot_t * s, int track, int side, const char * name)
{
    int decode_side = side >= 164 ? 164 : side;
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

static void col_index_style_one(int i)
{
    if (i < 0 || i >= 27) return;
    lv_obj_t * l = g_col_index_letters[i];
    if (!l) return;
    bool active = (g_col_mask & (1u << i)) != 0;
    bool current = (i == g_col_index_current);
    uint32_t color = current ? LIGHT_PRIMARY : LIGHT_MUTED;
    lv_obj_set_style_text_color(l, lv_color_hex(color), 0);
    lv_obj_set_style_text_opa(l, current ? LV_OPA_COVER :
                                  (active ? 210 : 90), 0);
}

static void col_index_set_highlight(int new_slot)
{
    if (new_slot == g_col_index_current) return;
    int old_slot = g_col_index_current;
    g_col_index_current = new_slot;
    col_index_style_one(old_slot);
    col_index_style_one(new_slot);
}

static void col_index_refresh(void)
{
    for (int i = 0; i < 27; i++)
        col_index_style_one(i);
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
    int display = g_col_letter_pos[target];
    if (display < 0 || display >= g_col_filtered_count) return;
    col_index_set_highlight(target);
    int y = col_item_y(display) - 2;
    if (y < 0) y = 0;
    lv_obj_scroll_to_y(g_col_scroll, y, LV_ANIM_OFF);
    if (g_col_page) {
        lv_obj_send_event(g_col_scroll, LV_EVENT_SCROLL, NULL);
    }
}

static void col_index_dwell_cancel(void)
{
    if (g_col_index_dwell_timer) {
        lv_timer_delete(g_col_index_dwell_timer);
        g_col_index_dwell_timer = NULL;
    }
}

static void col_index_dwell_cb(lv_timer_t * t)
{
    (void) t;
    g_col_index_dwell_timer = NULL;
    if (g_col_index_pending_slot >= 0) {
        col_jump_slot(g_col_index_pending_slot);
        g_col_index_jumped = true;
    }
}

static void col_index_event_cb(lv_event_t * e)
{
    lv_event_code_t code = lv_event_get_code(e);
    if (code == LV_EVENT_RELEASED || code == LV_EVENT_PRESS_LOST) {
        col_index_dwell_cancel();
        g_col_index_dragging = false;
        if (g_col_index_bubble) lv_obj_add_flag(g_col_index_bubble, LV_OBJ_FLAG_HIDDEN);
        if (!g_col_index_jumped && g_col_index_pending_slot >= 0) {
            col_jump_slot(g_col_index_pending_slot);
            g_col_index_jumped = true;
        }
        g_col_index_pending_slot = -1;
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

    bool slot_changed = (slot != g_col_index_pending_slot) || (code == LV_EVENT_PRESSED);
    g_col_index_dragging = true;

    /* 60 FPS bubble-only tracking while finger sweeps A..Z: dirty-rect is only ~90x64 px! */
    if (g_col_index_bubble && g_col_index_bubble_lbl) {
        if (slot_changed) {
            char buf[2] = { slot < 26 ? (char) ('A' + slot) : '#', '\0' };
            lv_label_set_text(g_col_index_bubble_lbl, buf);
        }
        int by = (int) coords.y1 + rel - 32;
        if (by < (int) coords.y1) by = (int) coords.y1;
        if (by > (int) coords.y1 + sh - 64) by = (int) coords.y1 + sh - 64;
        lv_obj_set_pos(g_col_index_bubble, COL_INDEX_X - 76, by);
        if (lv_obj_has_flag(g_col_index_bubble, LV_OBJ_FLAG_HIDDEN)) {
            lv_obj_remove_flag(g_col_index_bubble, LV_OBJ_FLAG_HIDDEN);
            lv_obj_move_foreground(g_col_index_bubble);
        }
    }

    if (slot_changed) {
        g_col_index_pending_slot = slot;
        g_col_index_jumped = false;
        int nearest = col_nearest_slot(slot);
        if (nearest >= 0) col_index_set_highlight(nearest);
        /* 130 ms dwell preview: pause on any letter to preview songs; release jumps instantly! */
        col_index_dwell_cancel();
        g_col_index_dwell_timer = lv_timer_create(col_index_dwell_cb, 130, NULL);
        if (g_col_index_dwell_timer) lv_timer_set_repeat_count(g_col_index_dwell_timer, 1);
    }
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
    if (g_col_search_clear) lv_obj_set_y(g_col_search_clear, search_y + 11);
    if (g_col_hist_bar) lv_obj_set_y(g_col_hist_bar, search_y + 70);
    if (g_col_top_btn) lv_obj_set_y(g_col_top_btn, search_y + 11);
    if (g_col_artist_actions) {
        lv_obj_set_y(g_col_artist_actions, 148 - collapse);
        if (g_col_mode != COL_MODE_ALBUMS || collapse >= 120)
            lv_obj_add_flag(g_col_artist_actions, LV_OBJ_FLAG_HIDDEN);
        else
            lv_obj_remove_flag(g_col_artist_actions, LV_OBJ_FLAG_HIDDEN);
    }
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

static void playing_artist_cache_ensure(void)
{
    if (g_playing_cache_track == g_playing_track) return;
    g_playing_cache_track = g_playing_track;
    g_playing_artist_count = 0;
    if (g_playing_track >= 0 && g_playing_track < g_track_count && g_tracks) {
        g_playing_artist_count = track_view_names(&g_tracks[g_playing_track],
                                                  VIEW_SINGERS, g_playing_artist_parts);
    }
}

static bool track_matches_primary_artist(const shelf_audio_track_t * t, const char * name)
{
    if (!t || !name || !name[0]) return false;
    if (g_tracks && g_playing_track >= 0 && g_playing_track < g_track_count &&
        t == &g_tracks[g_playing_track]) {
        playing_artist_cache_ensure();
        if (g_playing_artist_count > 0)
            return strcasecmp(g_playing_artist_parts[0], name) == 0;
        if (t->artist[0]) return strcasecmp(t->artist, name) == 0;
        if (t->album_artist[0]) return strcasecmp(t->album_artist, name) == 0;
        return false;
    }
    char parts[SHELF_ARTIST_PARTS_MAX][SHELF_ARTIST_NAME_MAX];
    int np = track_view_names(t, VIEW_SINGERS, parts);
    if (np > 0) return strcasecmp(parts[0], name) == 0;
    if (t->artist[0]) return strcasecmp(t->artist, name) == 0;
    if (t->album_artist[0]) return strcasecmp(t->album_artist, name) == 0;
    return false;
}

static bool track_matches_artist_name(const shelf_audio_track_t * t, const char * name)
{
    if (!t || !name || !name[0]) return false;
    if (g_tracks && g_playing_track >= 0 && g_playing_track < g_track_count &&
        t == &g_tracks[g_playing_track]) {
        playing_artist_cache_ensure();
        for (int i = 0; i < g_playing_artist_count; i++) {
            if (strcasecmp(g_playing_artist_parts[i], name) == 0) return true;
        }
        if (t->artist[0] && strcasecmp(t->artist, name) == 0) return true;
        if (t->album_artist[0] && strcasecmp(t->album_artist, name) == 0) return true;
        return false;
    }
    char parts[SHELF_ARTIST_PARTS_MAX][SHELF_ARTIST_NAME_MAX];
    int np = track_view_names(t, VIEW_SINGERS, parts);
    for (int i = 0; i < np; i++) {
        if (strcasecmp(parts[i], name) == 0) return true;
    }
    if (t->artist[0] && strcasecmp(t->artist, name) == 0) return true;
    if (t->album_artist[0] && strcasecmp(t->album_artist, name) == 0) return true;
    return false;
}

static void col_playing_disp_recompute(void)
{
    g_col_playing_disp_idx = -1;
    g_col_playing_year_y = -1;
    if (g_playing_track < 0 || g_playing_track >= g_track_count ||
        !g_tracks || !g_col_filtered || !g_col_items || g_col_filtered_count <= 0)
        return;
    const shelf_audio_track_t * cur = &g_tracks[g_playing_track];
    if (g_col_mode == COL_MODE_LIBRARY) {
        for (int i = 0; i < g_col_filtered_count; i++) {
            if (g_col_items[g_col_filtered[i]].track == g_playing_track) {
                g_col_playing_disp_idx = i;
                break;
            }
        }
    } else if (g_col_mode == COL_MODE_ARTISTS) {
        playing_artist_cache_ensure();
        for (int i = 0; i < g_col_filtered_count; i++) {
            if (track_matches_primary_artist(cur, g_col_items[g_col_filtered[i]].name)) {
                g_col_playing_disp_idx = i;
                break;
            }
        }
    } else {
        const char * alb = track_album_name(cur);
        const char * art = track_album_artist(cur);
        for (int i = 0; i < g_col_filtered_count; i++) {
            const col_item_t * it = &g_col_items[g_col_filtered[i]];
            if (strcasecmp(it->name, alb) == 0 &&
                (!it->sub[0] || strcasecmp(it->sub, art) == 0)) {
                g_col_playing_disp_idx = i;
                break;
            }
        }
    }
    if (g_col_playing_disp_idx >= 0 && g_col_mode == COL_MODE_LIB_YEARS && g_col_year_rows) {
        for (int i = 0; i < g_col_year_row_count; i++) {
            const col_year_row_t * r = &g_col_year_rows[i];
            if (!r->header && (r->a == g_col_playing_disp_idx || r->b == g_col_playing_disp_idx)) {
                g_col_playing_year_y = r->y;
                break;
            }
        }
    }
}

static bool col_item_is_playing(const col_item_t * it)
{
    if (!it || g_playing_track < 0 || g_playing_track >= g_track_count || !g_tracks)
        return false;
    const shelf_audio_track_t * cur = &g_tracks[g_playing_track];
    if (g_col_mode == COL_MODE_LIBRARY)
        return it->track == g_playing_track;
    if (g_col_mode == COL_MODE_ARTISTS)
        return track_matches_primary_artist(cur, it->name);
    const char * alb = track_album_name(cur);
    const char * art = track_album_artist(cur);
    if (strcasecmp(it->name, alb) != 0) return false;
    if (it->sub[0]) return strcasecmp(it->sub, art) == 0;
    if (g_col_mode == COL_MODE_ALBUMS && g_col_artist[0])
        return track_matches_artist_name(cur, g_col_artist);
    return true;
}

static void col_card_apply_playing(col_card_t * card, const col_item_t * it, bool force)
{
    if (!card || !card->box) return;
    int8_t act = col_item_is_playing(it) ? 1 : 0;
    if (!force && card->active_styled == act) return;
    card->active_styled = act;
    if (card->title)
        lv_obj_set_style_text_color(card->title, lv_color_hex(act ? LIGHT_PRIMARY : LIGHT_INK), 0);
    lv_obj_set_style_border_width(card->box, act ? 2 : 0, 0);
    lv_obj_set_style_border_color(card->box, lv_color_hex(LIGHT_PRIMARY), 0);
    lv_obj_set_style_border_opa(card->box, act ? 110 : 0, 0);
    if (card->eq.wrap) {
        if (act) {
            lv_obj_remove_flag(card->eq.wrap, LV_OBJ_FLAG_HIDDEN);
            lv_obj_move_foreground(card->eq.wrap);
            eq_bars_apply_phase(&card->eq, g_eq_anim_phase, g_playing_is_playing);
        } else {
            lv_obj_add_flag(card->eq.wrap, LV_OBJ_FLAG_HIDDEN);
        }
    }
}

static void col_row_apply_playing(col_row_t * row, const col_item_t * it, bool force)
{
    if (!row || !row->box) return;
    int8_t act = col_item_is_playing(it) ? 1 : 0;
    if (!force && row->active_styled == act) return;
    row->active_styled = act;
    uint32_t row_bg_norm = shelf_ui_dark_mode() ? LIGHT_CARD : 0xF8F4FF;
    uint32_t row_bg_act = shelf_ui_dark_mode() ? LIGHT_SELECTED : 0xEDE7F8;
    lv_obj_set_style_bg_color(row->box, lv_color_hex(act ? row_bg_act : row_bg_norm), 0);
    /* Cached 76x76 RGB565 covers have corners pre-baked against row_bg_norm for
     * zero-layer scrolling. Only the single currently-playing row switches to
     * row_bg_act, so enable clip_corner (r=17) exclusively on that active row
     * to cleanly hide the pre-baked dark corners with negligible cost. */
    if (row->art.box) {
        lv_obj_set_style_radius(row->art.box, act ? 17 : 16, 0);
        lv_obj_set_style_clip_corner(row->art.box, act != 0, 0);
    }
    if (row->title) {
        lv_obj_set_style_text_color(row->title, lv_color_hex(act ? LIGHT_PRIMARY : LIGHT_INK), 0);
        lv_obj_set_width(row->title, act ? (COL_ROW_W - 144) : (COL_ROW_W - 110));
    }
    if (row->artist) {
        int ax = (int) lv_obj_get_x(row->artist);
        int right_margin = act ? 48 : 14;
        int w = COL_ROW_W - ax - right_margin;
        if (w < 40) w = 40;
        lv_obj_set_width(row->artist, w);
    }
    if (row->eq.wrap) {
        if (act) {
            lv_obj_remove_flag(row->eq.wrap, LV_OBJ_FLAG_HIDDEN);
            lv_obj_move_foreground(row->eq.wrap);
            eq_bars_apply_phase(&row->eq, g_eq_anim_phase, g_playing_is_playing);
        } else {
            lv_obj_add_flag(row->eq.wrap, LV_OBJ_FLAG_HIDDEN);
        }
    }
}

static void col_bind_card(col_card_t * card, int display_index)
{
    if (!card || !card->box) return;
    if (display_index < 0 || display_index >= g_col_filtered_count) {
        if (!lv_obj_has_flag(card->box, LV_OBJ_FLAG_HIDDEN))
            lv_obj_add_flag(card->box, LV_OBJ_FLAG_HIDDEN);
        card->bound = -1;
        card->active_styled = -1;
        return;
    }
    int idx = g_col_filtered[display_index];
    col_item_t * it = &g_col_items[idx];
    if (lv_obj_has_flag(card->box, LV_OBJ_FLAG_HIDDEN))
        lv_obj_remove_flag(card->box, LV_OBJ_FLAG_HIDDEN);
    bool rebound = (card->bound != display_index);
    if (rebound) {
        card->bound = display_index;
        lv_label_set_text(card->title, it->name);
        char sub[32];
        snprintf(sub, sizeof(sub), TR("%d 首"), it->count);
        lv_label_set_text(card->sub, sub);
        col_art_bind(&card->art, it->track, 164, it->name);
        col_card_apply_playing(card, it, false);
    }
}

static void col_bind_row(col_row_t * row, int display_index)
{
    if (!row || !row->box) return;
    if (display_index < 0 || display_index >= g_col_filtered_count) {
        if (!lv_obj_has_flag(row->box, LV_OBJ_FLAG_HIDDEN))
            lv_obj_add_flag(row->box, LV_OBJ_FLAG_HIDDEN);
        row->bound = -1;
        row->active_styled = -1;
        return;
    }
    int idx = g_col_filtered[display_index];
    col_item_t * it = &g_col_items[idx];
    if (lv_obj_has_flag(row->box, LV_OBJ_FLAG_HIDDEN))
        lv_obj_remove_flag(row->box, LV_OBJ_FLAG_HIDDEN);
    bool rebound = (row->bound != display_index);
    if (rebound) {
        row->bound = display_index;
        lv_label_set_text(row->title, it->name);
        lv_label_set_text(row->artist, it->sub);
        if (it->quality == COL_Q_NONE && g_tracks && it->track >= 0 && it->track < g_track_count)
            it->quality = col_track_quality_tier(&g_tracks[it->track], true);
        int badge_w = col_apply_quality_badge(row->q_badge, row->q_badge_lbl, it->quality);
        int meta_x = 96 + badge_w + 8;
        if (row->artist) {
            lv_obj_set_x(row->artist, meta_x);
            lv_obj_set_size(row->artist, COL_ROW_W - meta_x - 14, 24);
        }
        col_art_bind(&row->art, it->track, 76, it->name);
        row->active_styled = -1; /* force width recalculation after meta_x update */
        col_row_apply_playing(row, it, true);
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
    (void) header_bottom;
    int top = sy - g_col_content_top;
    if (top < 0) top = 0;
    int view_end = top + (int) lv_obj_get_height(g_col_scroll) + 80;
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

    bool mode_changed = (g_col_last_render_mode != g_col_mode);
    g_col_last_render_mode = g_col_mode;

    if (mode_changed && g_col_mode != COL_MODE_LIB_YEARS) {
        for (int i = 0; i < COL_YEAR_LABEL_POOL; i++)
            if (g_col_year_labels[i] && !lv_obj_has_flag(g_col_year_labels[i], LV_OBJ_FLAG_HIDDEN))
                lv_obj_add_flag(g_col_year_labels[i], LV_OBJ_FLAG_HIDDEN);
    }

    if (g_col_empty) {
        if (count > 0) {
            if (!lv_obj_has_flag(g_col_empty, LV_OBJ_FLAG_HIDDEN))
                lv_obj_add_flag(g_col_empty, LV_OBJ_FLAG_HIDDEN);
        } else {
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
            col_index_set_highlight(-1);
        }
        return;
    }
    if (g_col_mode == COL_MODE_LIBRARY) {
        if (mode_changed) {
            for (int i = 0; i < COL_CARD_POOL; i++)
                if (g_col_cards[i].box && !lv_obj_has_flag(g_col_cards[i].box, LV_OBJ_FLAG_HIDDEN))
                    lv_obj_add_flag(g_col_cards[i].box, LV_OBJ_FLAG_HIDDEN);
        }
        int diff = sy - g_col_content_top;
        int first = diff > 0 ? diff / COL_ROW_STEP : 0;
        g_col_vis_first = first;
        g_col_vis_last = first + COL_ROW_POOL - 1;
        if (g_col_vis_last >= count) g_col_vis_last = count - 1;
        for (int i = 0; i < COL_ROW_POOL; i++) {
            int row = first + ((i - first) % COL_ROW_POOL + COL_ROW_POOL) % COL_ROW_POOL;
            if (row < count && g_col_rows[i].slot_row != row) {
                lv_obj_set_pos(g_col_rows[i].box, COL_ROW_X,
                               g_col_content_top + row * COL_ROW_STEP);
                g_col_rows[i].slot_row = row;
            }
            col_bind_row(&g_col_rows[i], row < count ? row : -1);
        }
        int idx_diff = sy + header_bottom - g_col_content_top;
        int idx_row = idx_diff > 0 ? idx_diff / COL_ROW_STEP : 0;
        if (count > 0 && idx_row < count) top = idx_row;
    } else {
        if (mode_changed) {
            for (int i = 0; i < COL_ROW_POOL; i++)
                if (g_col_rows[i].box && !lv_obj_has_flag(g_col_rows[i].box, LV_OBJ_FLAG_HIDDEN))
                    lv_obj_add_flag(g_col_rows[i].box, LV_OBJ_FLAG_HIDDEN);
        }
        int diff = sy - g_col_content_top;
        int first_row = diff > 0 ? diff / COL_CARD_STEP : 0;
        const int card_rows = COL_CARD_POOL / 2;
        g_col_vis_first = first_row * 2;
        g_col_vis_last = first_row * 2 + COL_CARD_POOL - 1;
        if (g_col_vis_last >= count) g_col_vis_last = count - 1;
        for (int i = 0; i < COL_CARD_POOL; i++) {
            int slot_row = i / 2;
            int row = first_row + ((slot_row - first_row) % card_rows + card_rows) % card_rows;
            int col = i % 2;
            int idx = row * 2 + col;
            if (idx < count && g_col_cards[i].slot_row != row) {
                lv_obj_set_pos(g_col_cards[i].box,
                               COL_CARD_X + col * (COL_CARD_W + COL_CARD_GAP),
                               g_col_content_top + row * COL_CARD_STEP);
                g_col_cards[i].slot_row = row;
            }
            col_bind_card(&g_col_cards[i], idx < count ? idx : -1);
        }
        int idx_diff = sy + header_bottom - g_col_content_top;
        int idx_row = idx_diff > 0 ? idx_diff / COL_CARD_STEP : 0;
        if (count > 0 && idx_row * 2 < count) top = idx_row * 2;
    }
    if (!g_col_index_dragging) {
        if (count > 0 && top < count) {
            int slot = shelf_index_slot_for_char(g_col_items[g_col_filtered[top]].initial);
            col_index_set_highlight(slot);
        } else if (g_col_index_current != -1) {
            col_index_set_highlight(-1);
        }
    }
}

typedef struct {
    int idx;
    int score;
} col_score_entry_t;

static int col_score_cmp(const void * a, const void * b)
{
    const col_score_entry_t * x = (const col_score_entry_t *) a;
    const col_score_entry_t * y = (const col_score_entry_t *) b;
    if (x->score != y->score) return y->score - x->score;
    return x->idx - y->idx;
}

static int col_search_score_field(const char * field, const char * pinyin_cached,
                                  const char * tok, size_t tok_len,
                                  bool is_title, bool exact_mode)
{
    if (!field || !field[0] || !tok || !tok_len) return 0;
    char tbuf[64];
    if (tok_len >= sizeof(tbuf)) tok_len = sizeof(tbuf) - 1;
    memcpy(tbuf, tok, tok_len);
    tbuf[tok_len] = '\0';

    int best = 0;
    bool use_exact = is_title && exact_mode && search_ascii(field) && search_ascii(tbuf);
    if (use_exact) {
        if (strcasecmp(field, tbuf) == 0) best = 120;
        else if (search_field_word(field, tbuf, tok_len))
            best = (strncasecmp(field, tbuf, tok_len) == 0) ? 95 : 75;
    } else {
        if (strcasecmp(field, tbuf) == 0) best = 120;
        else if (strncasecmp(field, tbuf, tok_len) == 0) best = 90;
        else if (search_field_word(field, tbuf, tok_len)) best = 72;
        else if (strcasestr(field, tbuf)) best = 48;
    }

    if (best < 80 && shelf_database_pinyin_search() && search_ascii(tbuf)) {
        char py_local[64];
        const char * py = pinyin_cached;
        if (!py) {
            pinyin_initials(field, py_local, sizeof(py_local));
            py = py_local;
        }
        if (py && py[0]) {
            int ps = 0;
            if (strcasecmp(py, tbuf) == 0) ps = 80;
            else if (strncasecmp(py, tbuf, tok_len) == 0) ps = 68;
            else if (strcasestr(py, tbuf)) ps = 54;
            if (ps > best) best = ps;
        }
    }
    return best;
}

static int col_search_score_item(const col_item_t * it, const char * query, bool songs)
{
    if (!query || !query[0]) return 1;
    if (!it) return 0;
    const char * toks[6];
    size_t lens[6];
    int ntok = 0;
    const char * p = query;
    while (*p && ntok < 6) {
        while (*p == ' ' || *p == '\t' || *p == '\r' || *p == '\n') p++;
        if (!*p) break;
        const char * st = p;
        while (*p && *p != ' ' && *p != '\t' && *p != '\r' && *p != '\n') p++;
        toks[ntok] = st;
        lens[ntok] = (size_t) (p - st);
        ntok++;
    }
    if (ntok == 0) return 1;

    bool exact = shelf_database_exact_search();
    int total = 0;
    for (int k = 0; k < ntok; k++) {
        int sn = col_search_score_field(it->name, it->pinyin, toks[k], lens[k], songs, exact);
        int ss = col_search_score_field(it->sub, it->pinyin_sub, toks[k], lens[k], false, false) * 3 / 4;
        int sa = col_search_score_field(it->album, NULL, toks[k], lens[k], false, false) * 3 / 5;
        int sy = 0;
        if (g_col_mode == COL_MODE_LIB_YEARS && it->year > 0) {
            char ybuf[16];
            snprintf(ybuf, sizeof(ybuf), "%d", it->year);
            char tb[16];
            size_t tl = lens[k] < sizeof(tb) - 1 ? lens[k] : sizeof(tb) - 1;
            memcpy(tb, toks[k], tl);
            tb[tl] = '\0';
            if (strcmp(ybuf, tb) == 0) sy = 80;
            else if (strstr(ybuf, tb)) sy = 40;
        }
        int best = sn;
        if (ss > best) best = ss;
        if (sa > best) best = sa;
        if (sy > best) best = sy;
        if (best <= 0) return 0;
        total += best;
    }
    if (ntok > 1) {
        const char * trim = query;
        while (*trim == ' ' || *trim == '\t') trim++;
        if (*trim) {
            if (strncasecmp(it->name, trim, strlen(trim)) == 0) total += 40;
            else if (strcasestr(it->name, trim)) total += 20;
        }
    }
    return total > 0 ? total : 1;
}

static void col_search_hist_load(void)
{
    if (g_search_hist_loaded) return;
    g_search_hist_loaded = true;
    g_search_hist_count = 0;
    char path[512];
    shelf_path(path, sizeof(path), "/data/music_search_hist.cfg");
    FILE * f = fopen(path, "r");
    if (!f) return;
    char line[128];
    while (g_search_hist_count < COL_SEARCH_HIST_MAX && fgets(line, sizeof(line), f)) {
        size_t n = strlen(line);
        while (n > 0 && (line[n - 1] == '\n' || line[n - 1] == '\r' || line[n - 1] == ' '))
            line[--n] = '\0';
        char * s = line;
        while (*s == ' ' || *s == '\t') s++;
        if (!*s) continue;
        snprintf(g_search_hist[g_search_hist_count++], sizeof(g_search_hist[0]), "%s", s);
    }
    fclose(f);
}

static void col_search_hist_save(void)
{
    char dir[512], path[512];
    shelf_path(dir, sizeof(dir), "/data");
    mkdir(dir, 0755);
    shelf_path(path, sizeof(path), "/data/music_search_hist.cfg");
    FILE * f = fopen(path, "w");
    if (!f) return;
    for (int i = 0; i < g_search_hist_count; i++)
        fprintf(f, "%s\n", g_search_hist[i]);
    fclose(f);
}

static void col_search_hist_add(const char * q)
{
    if (!q) return;
    while (*q == ' ' || *q == '\t') q++;
    char clean[64];
    snprintf(clean, sizeof(clean), "%s", q);
    size_t n = strlen(clean);
    while (n > 0 && (clean[n - 1] == ' ' || clean[n - 1] == '\t')) clean[--n] = '\0';
    if (!clean[0]) return;
    col_search_hist_load();
    int dup = -1;
    for (int i = 0; i < g_search_hist_count; i++) {
        if (strcasecmp(g_search_hist[i], clean) == 0) { dup = i; break; }
    }
    if (dup == 0) return;
    if (dup > 0) {
        for (int i = dup; i > 0; i--)
            memcpy(g_search_hist[i], g_search_hist[i - 1], sizeof(g_search_hist[0]));
        snprintf(g_search_hist[0], sizeof(g_search_hist[0]), "%s", clean);
    } else {
        int lim = g_search_hist_count < COL_SEARCH_HIST_MAX ? g_search_hist_count : (COL_SEARCH_HIST_MAX - 1);
        for (int i = lim; i > 0; i--)
            memcpy(g_search_hist[i], g_search_hist[i - 1], sizeof(g_search_hist[0]));
        snprintf(g_search_hist[0], sizeof(g_search_hist[0]), "%s", clean);
        if (g_search_hist_count < COL_SEARCH_HIST_MAX) g_search_hist_count++;
    }
    col_search_hist_save();
}

static void col_hist_bar_refresh(void);
static void col_search_clear_sync(void);

static void col_hist_chip_cb(lv_event_t * e)
{
    lv_event_stop_bubbling(e);
    int idx = (int) (intptr_t) lv_event_get_user_data(e);
    if (idx < 0 || idx >= g_search_hist_count || !g_col_search) return;
    if (g_col_search_timer) {
        lv_timer_delete(g_col_search_timer);
        g_col_search_timer = NULL;
    }
    g_col_search_ignore = true;
    lv_textarea_set_text(g_col_search, g_search_hist[idx]);
    g_col_search_ignore = false;
    col_search_clear_sync();
    col_hist_bar_refresh();
    col_filter();
}

static void col_hist_clear_cb(lv_event_t * e)
{
    lv_event_stop_bubbling(e);
    g_search_hist_count = 0;
    col_search_hist_save();
    col_hist_bar_refresh();
}

static void col_hist_bar_refresh(void)
{
    if (!g_col_hist_bar) return;
    col_search_hist_load();
    const char * q = g_col_search ? lv_textarea_get_text(g_col_search) : "";
    bool show = g_col_mode != COL_MODE_ALBUMS &&
                g_col_search_focused &&
                (!q || !q[0]) &&
                g_search_hist_count > 0;
    if (!show) {
        lv_obj_add_flag(g_col_hist_bar, LV_OBJ_FLAG_HIDDEN);
        return;
    }
    lv_obj_clean(g_col_hist_bar);
    int x = 0;
    for (int i = 0; i < g_search_hist_count; i++) {
        lv_obj_t * chip = lv_obj_create(g_col_hist_bar);
        lv_obj_remove_style_all(chip);
        light_surface(chip, LIGHT_SURFACE, 17);
        lv_obj_set_style_bg_color(chip, lv_color_hex(LIGHT_SELECTED), LV_STATE_PRESSED);
        lv_obj_set_style_pad_hor(chip, 14, 0);
        lv_obj_set_style_pad_ver(chip, 7, 0);
        lv_obj_set_size(chip, LV_SIZE_CONTENT, 34);
        lv_obj_set_pos(chip, x, 8);
        lv_obj_add_flag(chip, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_clear_flag(chip, LV_OBJ_FLAG_GESTURE_BUBBLE);
        lv_obj_add_event_cb(chip, col_hist_chip_cb, LV_EVENT_SHORT_CLICKED,
                            (void *) (intptr_t) i);
        lv_obj_t * lbl = lv_label_create(chip);
        lv_label_set_text(lbl, g_search_hist[i]);
        set_font(lbl, g_font_14);
        lv_obj_set_style_text_color(lbl, lv_color_hex(LIGHT_INK), 0);
        lv_obj_update_layout(chip);
        x += (int) lv_obj_get_width(chip) + 8;
    }
    lv_obj_t * clr = lv_obj_create(g_col_hist_bar);
    lv_obj_remove_style_all(clr);
    lv_obj_set_style_bg_color(clr, lv_color_hex(LIGHT_FIELD), LV_STATE_PRESSED);
    lv_obj_set_style_bg_opa(clr, LV_OPA_TRANSP, 0);
    lv_obj_set_style_bg_opa(clr, LV_OPA_COVER, LV_STATE_PRESSED);
    lv_obj_set_style_radius(clr, 17, 0);
    lv_obj_set_style_pad_hor(clr, 12, 0);
    lv_obj_set_style_pad_ver(clr, 7, 0);
    lv_obj_set_size(clr, LV_SIZE_CONTENT, 34);
    lv_obj_set_pos(clr, x, 8);
    lv_obj_add_flag(clr, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(clr, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_add_event_cb(clr, col_hist_clear_cb, LV_EVENT_SHORT_CLICKED, NULL);
    lv_obj_t * clbl = lv_label_create(clr);
    lv_label_set_text(clbl, "清除历史");
    set_font(clbl, g_font_14);
    lv_obj_set_style_text_color(clbl, lv_color_hex(LIGHT_MUTED), 0);
    lv_obj_remove_flag(g_col_hist_bar, LV_OBJ_FLAG_HIDDEN);
    lv_obj_move_foreground(g_col_hist_bar);
}

static void col_search_clear_sync(void)
{
    const char * q = g_col_search ? lv_textarea_get_text(g_col_search) : "";
    bool has_text = (q && q[0] != '\0');
    bool show_search = (g_col_mode != COL_MODE_ALBUMS);
    if (g_col_search_icon) {
        if (show_search && !has_text) lv_obj_remove_flag(g_col_search_icon, LV_OBJ_FLAG_HIDDEN);
        else lv_obj_add_flag(g_col_search_icon, LV_OBJ_FLAG_HIDDEN);
    }
    if (g_col_search_clear) {
        if (show_search && has_text) lv_obj_remove_flag(g_col_search_clear, LV_OBJ_FLAG_HIDDEN);
        else lv_obj_add_flag(g_col_search_clear, LV_OBJ_FLAG_HIDDEN);
    }
}

static void col_filter(void)
{
    if (!g_col_search) return;
    const char * q = lv_textarea_get_text(g_col_search);
    if (!q) q = "";
    col_search_clear_sync();
    col_hist_bar_refresh();
    free(g_col_filtered);
    g_col_filtered = g_col_count ? (int *) malloc((size_t) g_col_count * sizeof(int)) : NULL;
    g_col_filtered_count = 0;
    if (g_col_filtered && g_col_items) {
        bool songs = g_col_mode == COL_MODE_LIBRARY;
        if (!q[0]) {
            for (int i = 0; i < g_col_count; i++)
                g_col_filtered[g_col_filtered_count++] = i;
        } else {
            col_score_entry_t * scored = (col_score_entry_t *) malloc(
                (size_t) g_col_count * sizeof(*scored));
            int n = 0;
            for (int i = 0; i < g_col_count; i++) {
                int sc = col_search_score_item(&g_col_items[i], q, songs);
                if (sc <= 0) continue;
                if (scored) {
                    scored[n].idx = i;
                    scored[n].score = sc;
                    n++;
                } else {
                    g_col_filtered[g_col_filtered_count++] = i;
                }
            }
            if (scored) {
                if (n > 1) qsort(scored, (size_t) n, sizeof(*scored), col_score_cmp);
                for (int i = 0; i < n; i++) g_col_filtered[i] = scored[i].idx;
                g_col_filtered_count = n;
                free(scored);
            }
        }
    }
    col_index_dwell_cancel();
    g_col_index_pending_slot = -1;
    g_col_index_dragging = false;
    g_col_mask = 0;
    for (int i = 0; i < 27; i++) g_col_letter_pos[i] = -1;
    for (int i = 0; i < g_col_filtered_count; i++) {
        int s = shelf_index_slot_for_char(g_col_items[g_col_filtered[i]].initial);
        if (s >= 0 && s < 27) {
            g_col_mask |= (1u << s);
            if (g_col_letter_pos[s] < 0) g_col_letter_pos[s] = i;
        }
    }
    g_col_last_render_mode = -1;
    if (g_col_mode == COL_MODE_LIB_YEARS) col_build_year_rows();
    else col_year_rows_reset();
    if (g_col_spacer) {
        int h = g_col_content_top + (g_col_mode == COL_MODE_ALBUMS ? 48 : 128);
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
    col_playing_disp_recompute();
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
    if (g_col_locate_shown) col_locate_refresh_visual();
}

static void col_search_timer_cb(lv_timer_t * t)
{
    (void) t;
    g_col_search_timer = NULL;
    col_filter();
}

static void col_search_cb(lv_event_t * e)
{
    (void) e;
    if (g_col_search_ignore) return;
    col_search_clear_sync();
    col_hist_bar_refresh();
    const char * q = g_col_search ? lv_textarea_get_text(g_col_search) : "";
    if (g_col_search_timer) {
        lv_timer_delete(g_col_search_timer);
        g_col_search_timer = NULL;
    }
    if (!q || !q[0]) {
        col_filter();
        return;
    }
    g_col_search_timer = lv_timer_create(col_search_timer_cb, 150, NULL);
    if (g_col_search_timer) lv_timer_set_repeat_count(g_col_search_timer, 1);
}

static void col_search_clear_cb(lv_event_t * e)
{
    lv_event_stop_bubbling(e);
    if (!g_col_search) return;
    if (g_col_search_timer) {
        lv_timer_delete(g_col_search_timer);
        g_col_search_timer = NULL;
    }
    g_col_search_ignore = true;
    lv_textarea_set_text(g_col_search, "");
    g_col_search_ignore = false;
    col_filter();
}

static void col_search_ready_cb(lv_event_t * e)
{
    (void) e;
    if (g_col_search_timer) {
        lv_timer_delete(g_col_search_timer);
        g_col_search_timer = NULL;
    }
    const char * q = g_col_search ? lv_textarea_get_text(g_col_search) : "";
    if (q && q[0]) col_search_hist_add(q);
    g_col_search_focused = false;
    col_filter();
    shelf_ime_hide();
}

static void col_search_focus_cb(lv_event_t * e)
{
    lv_event_code_t code = lv_event_get_code(e);
    g_col_search_focused = (code == LV_EVENT_FOCUSED);
    col_hist_bar_refresh();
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
    /* Always snap in-flight pages back to their target resting x/y so parking
     * Music mid-transition (e.g. accidental swipe to desktop) can NEVER strand
     * g_col_page off-screen at x = -415! */
    for (int i = 0; i < g_home_new_count; i++) {
        if (g_home_new_objs[i] && lv_obj_is_valid(g_home_new_objs[i]))
            lv_obj_set_x(g_home_new_objs[i], g_home_new_base_x[i]);
    }
    if (g_home_transitioning && g_home_nav_bar && lv_obj_is_valid(g_home_nav_bar))
        lv_obj_set_y(g_home_nav_bar, g_home_trans_nav_to);
    home_transition_clear();
}

static bool home_snapshot_add(lv_obj_t * obj)
{
    if (!obj || g_home_snap_count >= HOME_TRANS_MAX) return false;
    if (lv_obj_has_flag(obj, LV_OBJ_FLAG_HIDDEN)) return false;
    /* Transparent scroll views (g_home_scroll, g_album_scroll, etc.) render
     * transparent pixels as 0x0000 black in RGB565 snapshots. Temporarily fill
     * with LIGHT_BG so horizontal slide-outs never flash a black backdrop. */
    lv_opa_t prev_opa = lv_obj_get_style_bg_opa(obj, LV_PART_MAIN);
    lv_color_t prev_col = lv_obj_get_style_bg_color(obj, LV_PART_MAIN);
    bool forced_bg = (prev_opa < LV_OPA_COVER);
    if (forced_bg) {
        lv_obj_set_style_bg_color(obj, lv_color_hex(LIGHT_BG), 0);
        lv_obj_set_style_bg_opa(obj, LV_OPA_COVER, 0);
    }
    lv_draw_buf_t * buf = lv_snapshot_take(obj, LV_COLOR_FORMAT_RGB565);
    if (forced_bg) {
        lv_obj_set_style_bg_color(obj, prev_col, 0);
        lv_obj_set_style_bg_opa(obj, prev_opa, 0);
    }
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
            lv_obj_set_style_bg_color(g_home_scroll, lv_color_hex(LIGHT_BG), 0);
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
    col_index_dwell_cancel();
    g_col_index_pending_slot = -1;
    g_col_index_dragging = false;
    g_col_last_render_mode = -1;
    if (g_col_art_timer) {
        lv_timer_delete(g_col_art_timer);
        g_col_art_timer = NULL;
    }
    if (g_col_search_timer) {
        lv_timer_delete(g_col_search_timer);
        g_col_search_timer = NULL;
    }
    g_col_search_focused = false;
    g_col_long_fired = false;
    for (int i = 0; i < COL_CARD_POOL; i++) {
        col_card_t * c = &g_col_cards[i];
        if (c->box) lv_obj_add_flag(c->box, LV_OBJ_FLAG_HIDDEN);
        c->bound = -1;
        c->slot_row = -1;
        c->active_styled = -1;
        c->art.gen++;
        c->art.need = false;
        col_art_detach_entry(&c->art);
        c->art.track = -1;
        c->art.cover_key = 0;
        if (c->art.glyph) lv_obj_remove_flag(c->art.glyph, LV_OBJ_FLAG_HIDDEN);
    }
    for (int i = 0; i < COL_ROW_POOL; i++) {
        col_row_t * r = &g_col_rows[i];
        if (r->box) lv_obj_add_flag(r->box, LV_OBJ_FLAG_HIDDEN);
        r->bound = -1;
        r->slot_row = -1;
        r->active_styled = -1;
        r->art.gen++;
        r->art.need = false;
        col_art_detach_entry(&r->art);
        r->art.track = -1;
        r->art.cover_key = 0;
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

static bool col_locate_find_geom(int track_idx, int * out_y, int * out_h)
{
    if (track_idx < 0 || track_idx >= g_track_count || !g_tracks)
        return false;
    if (track_idx != g_playing_track) {
        g_playing_track = track_idx;
        col_playing_disp_recompute();
    }
    if (g_col_playing_disp_idx < 0) return false;
    if (g_col_mode == COL_MODE_LIBRARY) {
        if (out_y) *out_y = g_col_content_top + g_col_playing_disp_idx * COL_ROW_STEP;
        if (out_h) *out_h = COL_ROW_H;
        return true;
    }
    if (g_col_mode == COL_MODE_LIB_YEARS) {
        if (g_col_playing_year_y < 0) return false;
        if (out_y) *out_y = g_col_content_top + g_col_playing_year_y;
        if (out_h) *out_h = COL_CARD_H;
        return true;
    }
    int row = g_col_playing_disp_idx / 2;
    if (out_y) *out_y = g_col_content_top + row * COL_CARD_STEP;
    if (out_h) *out_h = COL_CARD_H;
    return true;
}

static bool col_playing_item_visible(int track_idx)
{
    if (!g_col_scroll || track_idx < 0) return false;
    int iy = 0, ih = 0;
    if (!col_locate_find_geom(track_idx, &iy, &ih)) return false;
    int sy = (int) lv_obj_get_scroll_y(g_col_scroll);
    if (sy < 0) sy = 0;
    int search_y = (g_col_search && !lv_obj_has_flag(g_col_search, LV_OBJ_FLAG_HIDDEN))
        ? (int) lv_obj_get_y(g_col_search) : 84;
    int vis_top = sy + search_y + 64;
    int vis_bot = sy + (g_col_mode == COL_MODE_ALBUMS ? (SHELF_H - 28) : (HOME_NAV_Y - 8));
    int mid = iy + ih / 2;
    return mid >= vis_top && mid <= vis_bot;
}

static void col_locate_morph_apply(int32_t t)
{
    if (!g_col_locate) return;
    if (t < 0) t = 0;
    if (t > 1000) t = 1000;
    g_col_locate_morph_t = t;

    /* Smooth RGB interpolation from LIGHT_SURFACE to LIGHT_PRIMARY. */
    uint32_t c0 = LIGHT_SURFACE, c1 = LIGHT_PRIMARY;
    int r = ((int) ((c0 >> 16) & 0xFF) * (1000 - t) + (int) ((c1 >> 16) & 0xFF) * t) / 1000;
    int g = ((int) ((c0 >> 8) & 0xFF) * (1000 - t) + (int) ((c1 >> 8) & 0xFF) * t) / 1000;
    int b = ((int) (c0 & 0xFF) * (1000 - t) + (int) (c1 & 0xFF) * t) / 1000;
    lv_obj_set_style_bg_color(g_col_locate,
        lv_color_hex(((uint32_t) r << 16) | ((uint32_t) g << 8) | (uint32_t) b), 0);

    /* Subtle tactile pulse (64 -> 58 -> 66 -> 64) keeping center anchored. */
    int sz = 64;
    if (t > 0 && t < 1000) {
        if (t < 450) {
            sz = 64 - (6 * t) / 450;
        } else if (t < 820) {
            sz = 58 + (8 * (t - 450)) / 370;
        } else {
            sz = 66 - (2 * (t - 820)) / 180;
        }
    }
    int ofs = (64 - sz) / 2;
    lv_obj_set_size(g_col_locate, sz, sz);
    lv_obj_set_style_radius(g_col_locate, sz / 2, 0);
    if (g_col_locate_shown && !lv_anim_get(g_col_locate, col_locate_anim_exec)) {
        lv_obj_set_pos(g_col_locate, SHELF_W - 116 + ofs, 570 + ofs);
    } else {
        lv_obj_set_y(g_col_locate, 570 + ofs);
    }

    if (g_col_locate_icon) {
        int iopa = t >= 520 ? 0 : (255 * (520 - t)) / 520;
        if (iopa <= 2) {
            lv_obj_add_flag(g_col_locate_icon, LV_OBJ_FLAG_HIDDEN);
        } else {
            lv_obj_remove_flag(g_col_locate_icon, LV_OBJ_FLAG_HIDDEN);
            lv_obj_set_style_image_opa(g_col_locate_icon, (lv_opa_t) iopa, 0);
            int dy = -(8 * t) / 520;
            lv_obj_set_pos(g_col_locate_icon, (sz - 24) / 2, (sz - 24) / 2 + dy);
        }
    }
    if (g_col_locate_play) {
        int eopa = t <= 380 ? 0 : (255 * (t - 380)) / 620;
        if (eopa <= 2) {
            lv_obj_add_flag(g_col_locate_play, LV_OBJ_FLAG_HIDDEN);
        } else {
            lv_obj_remove_flag(g_col_locate_play, LV_OBJ_FLAG_HIDDEN);
            shelf_icon_set(g_col_locate_play, g_playing_is_playing ? "pause_fill" : "play_arrow_fill");
            lv_obj_set_style_image_opa(g_col_locate_play, (lv_opa_t) eopa, 0);
            int dy = (8 * (1000 - t)) / 620;
            lv_obj_set_pos(g_col_locate_play, (sz - 28) / 2, (sz - 28) / 2 + dy);
        }
    }
}

static void col_locate_morph_anim_exec(void * var, int32_t value)
{
    (void) var;
    col_locate_morph_apply(value);
}

static void col_locate_morph_to(bool in_view, bool animate)
{
    if (!g_col_locate) return;
    int32_t dst = in_view ? 1000 : 0;
    if (!animate) {
        lv_anim_delete(g_col_locate, col_locate_morph_anim_exec);
        col_locate_morph_apply(dst);
        return;
    }
    if (g_col_locate_morph_t == dst) return;
    lv_anim_delete(g_col_locate, col_locate_morph_anim_exec);
    lv_anim_t a;
    lv_anim_init(&a);
    lv_anim_set_var(&a, g_col_locate);
    lv_anim_set_values(&a, g_col_locate_morph_t, dst);
    lv_anim_set_time(&a, 260);
    lv_anim_set_path_cb(&a, lv_anim_path_ease_out);
    lv_anim_set_exec_cb(&a, col_locate_morph_anim_exec);
    lv_anim_start(&a);
}

static void col_locate_refresh_visual(void)
{
    if (!g_col_locate) return;
    bool in_view = (g_playing_track >= 0) && col_playing_item_visible(g_playing_track);
    if (in_view != g_col_locate_in_view) {
        g_col_locate_in_view = in_view;
        col_locate_morph_to(in_view, g_col_locate_shown);
    } else if (in_view && g_col_locate_play) {
        shelf_icon_set(g_col_locate_play, g_playing_is_playing ? "pause_fill" : "play_arrow_fill");
    }
}

static bool col_locate_wanted(const shelf_audio_state_t * st)
{
    if (!st || !g_col_page || lv_obj_has_flag(g_col_page, LV_OBJ_FLAG_HIDDEN))
        return false;
    bool has_track = st->played && st->state != SHELF_AUDIO_STOPPED &&
                     st->track >= 0 && st->track < g_track_count;
    if (!has_track) return false;
    if (col_is_library_mode(g_col_mode) || g_col_mode == COL_MODE_ARTISTS)
        return true;
    if (g_col_mode == COL_MODE_ALBUMS && g_tracks &&
        track_matches_artist_name(&g_tracks[st->track], g_col_artist))
        return true;
    return false;
}

static void col_locate_untuck_cancel(void)
{
    if (g_col_locate_untuck_timer) {
        lv_timer_delete(g_col_locate_untuck_timer);
        g_col_locate_untuck_timer = NULL;
    }
    g_col_locate_tucked = false;
}

static void col_locate_untuck_cb(lv_timer_t * t)
{
    (void) t;
    g_col_locate_untuck_timer = NULL;
    g_col_locate_tucked = false;
    if (g_col_locate && g_col_locate_shown &&
        g_col_page && !lv_obj_has_flag(g_col_page, LV_OBJ_FLAG_HIDDEN)) {
        col_locate_refresh_visual();
        lv_obj_remove_flag(g_col_locate, LV_OBJ_FLAG_HIDDEN);
    }
}

static void col_locate_tuck_for_scroll(void)
{
    if (!g_col_locate || !g_col_locate_shown) return;
    if (!lv_obj_has_flag(g_col_locate, LV_OBJ_FLAG_HIDDEN))
        lv_obj_add_flag(g_col_locate, LV_OBJ_FLAG_HIDDEN);
    g_col_locate_tucked = true;
    if (g_col_locate_untuck_timer) {
        lv_timer_reset(g_col_locate_untuck_timer);
    } else {
        g_col_locate_untuck_timer = lv_timer_create(col_locate_untuck_cb, 220, NULL);
        if (g_col_locate_untuck_timer) lv_timer_set_repeat_count(g_col_locate_untuck_timer, 1);
    }
}

static void col_locate_update(const shelf_audio_state_t * st)
{
    if (!g_col_locate) return;
    bool want = col_locate_wanted(st);
    if (want && !g_col_locate_tucked) col_locate_refresh_visual();
    if (want == g_col_locate_shown) return;
    col_locate_untuck_cancel();
    lv_anim_delete(g_col_locate, col_locate_anim_exec);
    if (want) {
        col_locate_morph_to(g_col_locate_in_view, false);
        lv_obj_remove_flag(g_col_locate, LV_OBJ_FLAG_HIDDEN);
        lv_obj_set_x(g_col_locate, SHELF_W);
        lv_anim_t a;
        lv_anim_init(&a);
        lv_anim_set_var(&a, g_col_locate);
        lv_anim_set_values(&a, SHELF_W, SHELF_W - 116);
        lv_anim_set_time(&a, 240);
        lv_anim_set_path_cb(&a, lv_anim_path_overshoot);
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

static int col_max_scroll_y(void)
{
    if (!g_col_scroll) return 0;
    int max_y = (int) lv_obj_get_scroll_y(g_col_scroll) +
                (int) lv_obj_get_scroll_bottom(g_col_scroll);
    return max_y > 0 ? max_y : 0;
}

static void col_scroll_anim_exec(void * var, int32_t value)
{
    lv_obj_t * sc = (lv_obj_t *) var;
    if (!sc) return;
    int max_y = (int) lv_obj_get_scroll_y(sc) + (int) lv_obj_get_scroll_bottom(sc);
    if (max_y < 0) max_y = 0;
    if (value < 0) value = 0;
    if (value > max_y) value = max_y;
    lv_obj_scroll_to_y(sc, value, LV_ANIM_OFF);
}

static void col_scroll_ease_to(int target)
{
    if (!g_col_scroll) return;
    lv_obj_update_layout(g_col_scroll);
    int max_y = col_max_scroll_y();
    if (target < 0) target = 0;
    if (target > max_y) target = max_y;
    lv_anim_delete(g_col_scroll, col_scroll_anim_exec);
    int current = (int) lv_obj_get_scroll_y(g_col_scroll);
    if (current < 0) current = 0;
    if (abs(current - target) <= 2) {
        lv_obj_scroll_to_y(g_col_scroll, target, LV_ANIM_OFF);
        col_locate_refresh_visual();
        return;
    }
    int dist = abs(target - current);
    int dur = 500 + (dist / 20);
    if (dur > 760) dur = 760;
    lv_anim_t a;
    lv_anim_init(&a);
    lv_anim_set_var(&a, g_col_scroll);
    lv_anim_set_values(&a, current, target);
    lv_anim_set_time(&a, (uint32_t) dur);
    lv_anim_set_path_cb(&a, lv_anim_path_overshoot);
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

static void col_locate_event_cb(lv_event_t * e)
{
    lv_event_code_t code = lv_event_get_code(e);
    if (code == LV_EVENT_PRESSED) {
        g_col_locate_long_fired = false;
        return;
    }
    if (code == LV_EVENT_LONG_PRESSED) {
        lv_event_stop_bubbling(e);
        g_col_locate_long_fired = true;
        shelf_ime_hide();
        open_wps();
        return;
    }
    if (code != LV_EVENT_SHORT_CLICKED || g_col_locate_long_fired) return;
    if (e) lv_event_stop_bubbling(e);
    shelf_ime_hide();
    /* When active item is already in view, short tap toggles play/pause;
     * long press (above) jumps straight into WPS. */
    if (g_col_locate_in_view) {
        shelf_audio_command("toggle");
        g_playing_is_playing = !g_playing_is_playing;
        eq_anim_refresh_all();
        return;
    }
    shelf_audio_state_t st;
    if (!shelf_audio_read_state(&st) || st.track < 0 ||
        st.track >= g_track_count)
        return;
    int iy = 0, ih = 0;
    if (!col_locate_find_geom(st.track, &iy, &ih)) {
        col_locate_clear_search();
        if (!col_locate_find_geom(st.track, &iy, &ih)) return;
    }
    /* Land item center at ~2/5 of screen height (320px). */
    int target = iy + ih / 2 - (SHELF_H * 2 / 5 - COL_SCROLL_Y);
    col_scroll_ease_to(target);
}

static void col_top_btn_cb(lv_event_t * e)
{
    lv_event_stop_bubbling(e);
    shelf_ime_hide();
    col_scroll_ease_to(0);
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
    lv_obj_add_event_cb(g_col_locate, col_locate_event_cb, LV_EVENT_PRESSED, NULL);
    lv_obj_add_event_cb(g_col_locate, col_locate_event_cb, LV_EVENT_LONG_PRESSED, NULL);
    lv_obj_add_event_cb(g_col_locate, col_locate_event_cb, LV_EVENT_SHORT_CLICKED, NULL);
    g_col_locate_icon = light_icon(g_col_locate, "my_location", 20, 20, 24);
    g_col_locate_play = shelf_icon_create(g_col_locate, "pause_fill", 18, 18, 28);
    lv_obj_set_style_image_recolor(g_col_locate_play, lv_color_white(), 0);
    lv_obj_set_style_image_recolor_opa(g_col_locate_play, LV_OPA_COVER, 0);
    lv_obj_add_flag(g_col_locate_play, LV_OBJ_FLAG_HIDDEN);
    g_col_locate_in_view = false;
    g_col_locate_morph_t = 0;
    g_col_locate_long_fired = false;
}

enum {
    BATCH_ACT_REPLACE_PLAY = 0,
    BATCH_ACT_PLAY_NEXT,
    BATCH_ACT_APPEND,
    BATCH_ACT_SHUFFLE_PLAY,
};

static void music_toast_timer_cb(lv_timer_t * t)
{
    (void) t;
    g_music_toast_timer = NULL;
    if (g_music_toast) lv_obj_add_flag(g_music_toast, LV_OBJ_FLAG_HIDDEN);
}

static void music_toast_show(const char * msg)
{
    if (!g_home_page || !msg || !msg[0]) return;
    if (!shelf_app_perm_toast("music")) return;
    if (!g_music_toast) {
        g_music_toast = lv_obj_create(g_home_page);
        lv_obj_remove_style_all(g_music_toast);
        lv_obj_set_style_bg_color(g_music_toast, lv_color_hex(0x322F35), 0);
        lv_obj_set_style_bg_opa(g_music_toast, 240, 0);
        lv_obj_set_style_radius(g_music_toast, 22, 0);
        lv_obj_set_style_pad_hor(g_music_toast, 20, 0);
        lv_obj_set_style_pad_ver(g_music_toast, 10, 0);
        lv_obj_set_size(g_music_toast, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
        lv_obj_clear_flag(g_music_toast, LV_OBJ_FLAG_CLICKABLE);
        g_music_toast_lbl = lv_label_create(g_music_toast);
        set_font(g_music_toast_lbl, g_font_14);
        lv_obj_set_style_text_color(g_music_toast_lbl, lv_color_white(), 0);
    }
    lv_label_set_text(g_music_toast_lbl, msg);
    lv_obj_update_layout(g_music_toast);
    lv_obj_align(g_music_toast, LV_ALIGN_BOTTOM_MID, 0, -118);
    lv_obj_remove_flag(g_music_toast, LV_OBJ_FLAG_HIDDEN);
    lv_obj_move_foreground(g_music_toast);
    if (g_music_toast_timer) lv_timer_delete(g_music_toast_timer);
    g_music_toast_timer = lv_timer_create(music_toast_timer_cb, 1800, NULL);
    if (g_music_toast_timer) lv_timer_set_repeat_count(g_music_toast_timer, 1);
}

static int collect_artist_tracks(const char * artist, int ** out_ids)
{
    if (out_ids) *out_ids = NULL;
    if (!artist || !artist[0] || !g_tracks || g_track_count <= 0) return 0;
    int * ids = (int *) malloc((size_t) g_track_count * sizeof(int));
    if (!ids) return 0;
    int n = 0;
    for (int i = 0; i < g_track_count; i++) {
        if (track_matches_artist(&g_tracks[i], VIEW_SINGERS, artist))
            ids[n++] = i;
    }
    if (n == 0) { free(ids); return 0; }
    if (out_ids) *out_ids = ids;
    else free(ids);
    return n;
}

static int collect_album_tracks(const char * album, const char * artist, int ** out_ids)
{
    if (out_ids) *out_ids = NULL;
    if (!album || !album[0] || !g_tracks || g_track_count <= 0) return 0;
    int * ids = (int *) malloc((size_t) g_track_count * sizeof(int));
    if (!ids) return 0;
    int n = 0;
    for (int i = 0; i < g_track_count; i++) {
        if (strcasecmp(track_album_name(&g_tracks[i]), album) != 0) continue;
        if (artist && artist[0] && strcasecmp(track_album_artist(&g_tracks[i]), artist) != 0) continue;
        ids[n++] = i;
    }
    if (n == 0) { free(ids); return 0; }
    if (out_ids) *out_ids = ids;
    else free(ids);
    return n;
}

static void music_exec_batch_queue(const int * ids, int count, int action)
{
    if (!ids || count <= 0) return;
    if (action == BATCH_ACT_REPLACE_PLAY) {
        music_take_local_focus();
        if (shelf_audio_write_queue(ids, count) == 0)
            shelf_audio_command("queue_replace_play");
    } else if (action == BATCH_ACT_SHUFFLE_PLAY) {
        int * shuf = (int *) malloc((size_t) count * sizeof(int));
        if (!shuf) return;
        memcpy(shuf, ids, (size_t) count * sizeof(int));
        uint32_t seed = lv_tick_get() ^ (uint32_t) time(NULL) ^ 0x9E3779B9u;
        for (int i = count - 1; i > 0; i--) {
            seed = seed * 1664525u + 1013904223u;
            int j = (int) (seed % (uint32_t) (i + 1));
            int tmp = shuf[i]; shuf[i] = shuf[j]; shuf[j] = tmp;
        }
        music_take_local_focus();
        if (shelf_audio_write_queue(shuf, count) == 0)
            shelf_audio_command("queue_replace_play");
        free(shuf);
    } else if (action == BATCH_ACT_PLAY_NEXT) {
        if (shelf_audio_write_queue(ids, count) == 0) {
            shelf_audio_command("queue_insert_next");
            char msg[64];
            if (count == 1) snprintf(msg, sizeof(msg), "已插入到下一首播放");
            else snprintf(msg, sizeof(msg), "已将 %d 首插入下一首播放", count);
            music_toast_show(msg);
        }
    } else if (action == BATCH_ACT_APPEND) {
        if (shelf_audio_write_queue(ids, count) == 0) {
            shelf_audio_command("queue_append_req");
            char msg[64];
            if (count == 1) snprintf(msg, sizeof(msg), "已添加到播放队列末尾");
            else snprintf(msg, sizeof(msg), "已添加 %d 首到队列末尾", count);
            music_toast_show(msg);
        }
    }
}

static bool g_act_sheet_closing;

static void action_sheet_anim_y(void * var, int32_t y)
{
    lv_obj_set_y((lv_obj_t *) var, y);
}

static void action_sheet_scrim_opa(void * var, int32_t v)
{
    lv_obj_set_style_bg_opa((lv_obj_t *) var, (lv_opa_t) v, 0);
}

static void action_sheet_close(void)
{
    g_act_sheet_closing = false;
    if (g_act_card) lv_anim_delete(g_act_card, action_sheet_anim_y);
    if (g_act_sheet) {
        lv_anim_delete(g_act_sheet, action_sheet_scrim_opa);
        lv_obj_add_flag(g_act_sheet, LV_OBJ_FLAG_HIDDEN);
    }
    g_act_sheet_open = false;
    free(g_act_tracks);
    g_act_tracks = NULL;
    g_act_track_count = 0;
    g_act_jump_album[0] = '\0';
    g_act_jump_artist[0] = '\0';
}

static void action_sheet_close_done_cb(lv_anim_t * a)
{
    (void) a;
    if (g_act_sheet_closing) action_sheet_close();
}

static void action_sheet_close_anim(void)
{
    if (!g_act_sheet_open || !g_act_sheet || !g_act_card) {
        action_sheet_close();
        return;
    }
    if (g_act_sheet_closing) return;
    g_act_sheet_closing = true;
    lv_anim_delete(g_act_card, action_sheet_anim_y);
    lv_anim_delete(g_act_sheet, action_sheet_scrim_opa);

    lv_anim_t ay;
    lv_anim_init(&ay);
    lv_anim_set_var(&ay, g_act_card);
    lv_anim_set_values(&ay, lv_obj_get_y(g_act_card), SHELF_H + 12);
    lv_anim_set_duration(&ay, 180);
    lv_anim_set_path_cb(&ay, lv_anim_path_ease_in);
    lv_anim_set_exec_cb(&ay, action_sheet_anim_y);
    lv_anim_set_completed_cb(&ay, action_sheet_close_done_cb);
    lv_anim_start(&ay);

    lv_anim_t ao;
    lv_anim_init(&ao);
    lv_anim_set_var(&ao, g_act_sheet);
    lv_anim_set_values(&ao, lv_obj_get_style_bg_opa(g_act_sheet, 0), 0);
    lv_anim_set_duration(&ao, 160);
    lv_anim_set_path_cb(&ao, lv_anim_path_ease_in);
    lv_anim_set_exec_cb(&ao, action_sheet_scrim_opa);
    lv_anim_start(&ao);
}

static void action_sheet_card_cb(lv_event_t * e)
{
    lv_event_stop_bubbling(e);
}

static void action_sheet_scrim_cb(lv_event_t * e)
{
    (void) e;
    action_sheet_close_anim();
}

static void track_detail_sheet_open(int track_id)
{
    if (!g_home_page || !g_tracks || track_id < 0 || track_id >= g_track_count) return;
    const shelf_audio_track_t * tr = &g_tracks[track_id];
    shelf_ime_hide();
    action_sheet_close();

    if (!g_act_sheet) {
        g_act_sheet = ui_obj(g_home_page, 0, 0, SHELF_W, SHELF_H);
        lv_obj_set_style_bg_color(g_act_sheet, lv_color_black(), 0);
        lv_obj_add_flag(g_act_sheet, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_clear_flag(g_act_sheet, LV_OBJ_FLAG_GESTURE_BUBBLE);
        lv_obj_add_event_cb(g_act_sheet, action_sheet_scrim_cb, LV_EVENT_SHORT_CLICKED, NULL);
    }
    lv_obj_clean(g_act_sheet);
    lv_obj_set_style_bg_opa(g_act_sheet, 115, 0);
    lv_obj_set_style_bg_opa(g_act_sheet, 0, 0);

    char dur_s[24] = "--", sz_s[32] = "--", fmt_s[64] = "--", yt_s[48] = "";
    if (tr->duration_ms > 0) shelf_audio_format_time(tr->duration_ms, dur_s, sizeof(dur_s));
    if (tr->file_size >= 1048576ull)
        snprintf(sz_s, sizeof(sz_s), "%.2f MB", (double) tr->file_size / 1048576.0);
    else if (tr->file_size >= 1024ull)
        snprintf(sz_s, sizeof(sz_s), "%.1f KB", (double) tr->file_size / 1024.0);
    else if (tr->file_size > 0)
        snprintf(sz_s, sizeof(sz_s), "%llu B", (unsigned long long) tr->file_size);

    char fup[12] = "";
    for (size_t i = 0; tr->format[i] && i + 1 < sizeof(fup); i++)
        fup[i] = (char) toupper((unsigned char) tr->format[i]);
    if (fup[0] && tr->sample_rate > 0)
        snprintf(fmt_s, sizeof(fmt_s), "%s   %.1f kHz", fup, (double) tr->sample_rate / 1000.0);
    else if (fup[0])
        snprintf(fmt_s, sizeof(fmt_s), "%s", fup);
    else if (tr->sample_rate > 0)
        snprintf(fmt_s, sizeof(fmt_s), "%.1f kHz", (double) tr->sample_rate / 1000.0);

    if (tr->year > 0 && tr->track > 0)
        snprintf(yt_s, sizeof(yt_s), "%d   #%02d", tr->year, tr->track);
    else if (tr->year > 0)
        snprintf(yt_s, sizeof(yt_s), "%d", tr->year);
    else if (tr->track > 0)
        snprintf(yt_s, sizeof(yt_s), "#%02d", tr->track);

    const char * keys[7];
    const char * vals[7];
    int rows = 0;
    keys[rows] = TR("艺人"); vals[rows++] = tr->artist[0] ? tr->artist : "--";
    keys[rows] = TR("专辑"); vals[rows++] = tr->album[0] ? tr->album : "--";
    keys[rows] = TR("格式"); vals[rows++] = fmt_s;
    keys[rows] = TR("时长"); vals[rows++] = dur_s;
    keys[rows] = TR("大小"); vals[rows++] = sz_s;
    if (yt_s[0]) { keys[rows] = TR("年份与音轨"); vals[rows++] = yt_s; }
    keys[rows] = TR("文件路径"); vals[rows++] = tr->path[0] ? tr->path : "--";

    int list_h = rows * 44;
    if (list_h > 360) list_h = 360;
    int card_h = 104 + list_h + 24;
    int target_y = SHELF_H - card_h - 28;

    g_act_card = ui_obj(g_act_sheet, 12, SHELF_H, 456, card_h);
    light_surface(g_act_card, LIGHT_CARD, 28);
    lv_obj_set_style_shadow_width(g_act_card, 28, 0);
    lv_obj_set_style_shadow_color(g_act_card, lv_color_black(), 0);
    lv_obj_set_style_shadow_opa(g_act_card, 48, 0);
    lv_obj_set_style_shadow_ofs_y(g_act_card, -2, 0);
    lv_obj_add_flag(g_act_card, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(g_act_card, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_add_event_cb(g_act_card, action_sheet_card_cb, LV_EVENT_SHORT_CLICKED, NULL);

    lv_obj_t * handle = ui_obj(g_act_card, 210, 12, 36, 4);
    light_surface(handle, LIGHT_BORDER, 2);

    lv_obj_t * t = lv_label_create(g_act_card);
    lv_label_set_text(t, TR("歌曲详细信息"));
    set_font(t, g_font_24 ? g_font_24 : g_font_18);
    lv_obj_set_style_text_color(t, lv_color_hex(LIGHT_INK), 0);
    lv_obj_set_pos(t, 24, 26);

    lv_obj_t * s = lv_label_create(g_act_card);
    lv_label_set_text(s, tr->title[0] ? tr->title : "--");
    set_font(s, g_font_14);
    lv_label_set_long_mode(s, LV_LABEL_LONG_MODE_DOTS);
    lv_obj_set_style_text_color(s, lv_color_hex(LIGHT_MUTED), 0);
    lv_obj_set_pos(s, 24, 60);
    lv_obj_set_size(s, 408, 22);

    lv_obj_t * div = ui_obj(g_act_card, 20, 92, 416, 1);
    light_surface(div, LIGHT_BORDER, 0);

    lv_obj_t * list = lv_obj_create(g_act_card);
    lv_obj_remove_style_all(list);
    lv_obj_set_pos(list, 0, 102);
    lv_obj_set_size(list, 456, list_h);
    lv_obj_add_flag(list, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_scroll_dir(list, LV_DIR_VER);
    lv_obj_set_scrollbar_mode(list, LV_SCROLLBAR_MODE_OFF);

    for (int i = 0; i < rows; i++) {
        int ry = i * 44 + 8;
        lv_obj_t * kl = lv_label_create(list);
        lv_label_set_text(kl, keys[i]);
        set_font(kl, g_font_14);
        lv_obj_set_style_text_color(kl, lv_color_hex(LIGHT_MUTED), 0);
        lv_obj_set_pos(kl, 24, ry);

        lv_obj_t * vl = lv_label_create(list);
        lv_label_set_text(vl, vals[i]);
        set_font(vl, g_font_14);
        lv_label_set_long_mode(vl, LV_LABEL_LONG_MODE_DOTS);
        lv_obj_set_style_text_align(vl, LV_TEXT_ALIGN_RIGHT, 0);
        lv_obj_set_style_text_color(vl, lv_color_hex(LIGHT_INK), 0);
        lv_obj_set_pos(vl, 130, ry);
        lv_obj_set_size(vl, 302, 22);
    }

    lv_obj_remove_flag(g_act_sheet, LV_OBJ_FLAG_HIDDEN);
    lv_obj_move_foreground(g_act_sheet);
    g_act_sheet_open = true;

    lv_anim_t ay;
    lv_anim_init(&ay);
    lv_anim_set_var(&ay, g_act_card);
    lv_anim_set_values(&ay, SHELF_H, target_y);
    lv_anim_set_duration(&ay, 220);
    lv_anim_set_path_cb(&ay, lv_anim_path_ease_out);
    lv_anim_set_exec_cb(&ay, action_sheet_anim_y);
    lv_anim_start(&ay);

    lv_anim_t ao;
    lv_anim_init(&ao);
    lv_anim_set_var(&ao, g_act_sheet);
    lv_anim_set_values(&ao, 0, 115);
    lv_anim_set_duration(&ao, 180);
    lv_anim_set_path_cb(&ao, lv_anim_path_ease_out);
    lv_anim_set_exec_cb(&ao, action_sheet_scrim_opa);
    lv_anim_start(&ao);
}

static void artist_pick_row_cb(lv_event_t * e)
{
    lv_event_stop_bubbling(e);
    int idx = (int) (intptr_t) lv_event_get_user_data(e);
    if (idx < 0 || idx >= g_art_pick_count) {
        action_sheet_close();
        return;
    }
    char chosen[SHELF_ARTIST_NAME_MAX];
    snprintf(chosen, sizeof(chosen), "%s", g_art_pick_names[idx]);
    int ret_mode = g_art_pick_ret_mode;
    int ret_tab = g_art_pick_ret_tab;
    action_sheet_close();
    if (g_album_page && !lv_obj_has_flag(g_album_page, LV_OBJ_FLAG_HIDDEN))
        lv_obj_add_flag(g_album_page, LV_OBJ_FLAG_HIDDEN);
    ensure_col_built();
    g_col_album_return_mode = ret_mode;
    g_col_album_return_tab = ret_tab;
    col_open_albums(chosen);
}

static void artist_picker_open(char names[][SHELF_ARTIST_NAME_MAX], int count,
                               int ret_mode, int ret_tab)
{
    if (!g_home_page || count <= 0) return;
    shelf_ime_hide();
    action_sheet_close();
    if (count > SHELF_ARTIST_PARTS_MAX) count = SHELF_ARTIST_PARTS_MAX;
    g_art_pick_count = count;
    g_art_pick_ret_mode = ret_mode;
    g_art_pick_ret_tab = ret_tab;
    for (int i = 0; i < count; i++)
        snprintf(g_art_pick_names[i], sizeof(g_art_pick_names[i]), "%s", names[i]);

    if (!g_act_sheet) {
        g_act_sheet = ui_obj(g_home_page, 0, 0, SHELF_W, SHELF_H);
        lv_obj_set_style_bg_color(g_act_sheet, lv_color_black(), 0);
        lv_obj_set_style_bg_opa(g_act_sheet, 115, 0);
        lv_obj_add_flag(g_act_sheet, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_clear_flag(g_act_sheet, LV_OBJ_FLAG_GESTURE_BUBBLE);
        lv_obj_add_event_cb(g_act_sheet, action_sheet_scrim_cb, LV_EVENT_SHORT_CLICKED, NULL);
    }
    lv_obj_clean(g_act_sheet);
    lv_obj_set_style_bg_opa(g_act_sheet, 115, 0);

    int vis_rows = count > 6 ? 6 : count;
    int list_h = vis_rows * 58;
    int card_h = 84 + list_h + 18;
    int target_y = SHELF_H - card_h - 28;

    g_act_card = ui_obj(g_act_sheet, 12, SHELF_H, 456, card_h);
    light_surface(g_act_card, LIGHT_CARD, 28);
    lv_obj_set_style_shadow_width(g_act_card, 28, 0);
    lv_obj_set_style_shadow_color(g_act_card, lv_color_black(), 0);
    lv_obj_set_style_shadow_opa(g_act_card, 48, 0);
    lv_obj_set_style_shadow_ofs_y(g_act_card, -2, 0);
    lv_obj_add_flag(g_act_card, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(g_act_card, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_add_event_cb(g_act_card, action_sheet_card_cb, LV_EVENT_SHORT_CLICKED, NULL);

    lv_obj_t * handle = ui_obj(g_act_card, 210, 12, 36, 4);
    light_surface(handle, LIGHT_BORDER, 2);

    lv_obj_t * t = lv_label_create(g_act_card);
    lv_label_set_text(t, TR("选择艺人"));
    set_font(t, g_font_24 ? g_font_24 : g_font_18);
    lv_obj_set_style_text_color(t, lv_color_hex(LIGHT_INK), 0);
    lv_obj_set_pos(t, 24, 28);

    lv_obj_t * list = lv_obj_create(g_act_card);
    lv_obj_remove_style_all(list);
    lv_obj_set_pos(list, 14, 74);
    lv_obj_set_size(list, 428, list_h);
    lv_obj_add_flag(list, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_scroll_dir(list, LV_DIR_VER);
    lv_obj_set_scrollbar_mode(list, LV_SCROLLBAR_MODE_OFF);

    for (int i = 0; i < count; i++) {
        lv_obj_t * row = ui_obj(list, 0, i * 58, 428, 54);
        lv_obj_set_style_bg_color(row, lv_color_hex(LIGHT_SELECTED), LV_STATE_PRESSED);
        lv_obj_set_style_bg_opa(row, LV_OPA_TRANSP, 0);
        lv_obj_set_style_bg_opa(row, LV_OPA_COVER, LV_STATE_PRESSED);
        lv_obj_set_style_radius(row, 16, 0);
        lv_obj_add_flag(row, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_clear_flag(row, LV_OBJ_FLAG_GESTURE_BUBBLE);
        lv_obj_add_event_cb(row, artist_pick_row_cb, LV_EVENT_SHORT_CLICKED,
                            (void *) (intptr_t) i);
        lv_obj_t * ic = shelf_icon_create(row, "person", 14, 15, 24);
        lv_obj_set_style_image_recolor(ic, lv_color_hex(LIGHT_PRIMARY), 0);
        lv_obj_set_style_image_recolor_opa(ic, LV_OPA_COVER, 0);
        lv_obj_t * lbl = lv_label_create(row);
        lv_label_set_text(lbl, g_art_pick_names[i]);
        set_font(lbl, g_font_18 ? g_font_18 : g_font_14);
        lv_label_set_long_mode(lbl, LV_LABEL_LONG_MODE_DOTS);
        lv_obj_set_style_text_color(lbl, lv_color_hex(LIGHT_INK), 0);
        lv_obj_set_pos(lbl, 52, 15);
        lv_obj_set_size(lbl, 340, 26);
        lv_obj_t * chev = shelf_icon_create(row, "chevron_right", 394, 15, 22);
        lv_obj_set_style_image_recolor(chev, lv_color_hex(LIGHT_MUTED), 0);
        lv_obj_set_style_image_recolor_opa(chev, 180, 0);
    }

    lv_obj_remove_flag(g_act_sheet, LV_OBJ_FLAG_HIDDEN);
    lv_obj_move_foreground(g_act_sheet);
    g_act_sheet_open = true;

    lv_anim_t a;
    lv_anim_init(&a);
    lv_anim_set_var(&a, g_act_card);
    lv_anim_set_values(&a, SHELF_H, target_y);
    lv_anim_set_duration(&a, 220);
    lv_anim_set_path_cb(&a, lv_anim_path_ease_out);
    lv_anim_set_exec_cb(&a, action_sheet_anim_y);
    lv_anim_start(&a);
}

static void action_sheet_btn_cb(lv_event_t * e)
{
    lv_event_stop_bubbling(e);
    int code = (int) (intptr_t) lv_event_get_user_data(e);
    if (code >= 0 && code <= 3) {
        int * copy = g_act_track_count > 0 && g_act_tracks
            ? (int *) malloc((size_t) g_act_track_count * sizeof(int)) : NULL;
        int n = copy ? g_act_track_count : 0;
        if (copy) memcpy(copy, g_act_tracks, (size_t) n * sizeof(int));
        action_sheet_close_anim();
        if (copy && n > 0) music_exec_batch_queue(copy, n, code);
        free(copy);
        return;
    }
    if (code == 12 && g_act_track_count == 1 && g_act_tracks) {
        int tid = g_act_tracks[0];
        track_detail_sheet_open(tid);
        return;
    }
    if (code == 10 && g_act_jump_album[0]) {
        char alb[192], art[192];
        snprintf(alb, sizeof(alb), "%s", g_act_jump_album);
        snprintf(art, sizeof(art), "%s", g_act_jump_artist);
        action_sheet_close();
        album_detail_open(alb, art, ALBUM_RETURN_LIBRARY);
        return;
    }
    if (code == 11 && g_act_jump_artist[0]) {
        char art[192];
        snprintf(art, sizeof(art), "%s", g_act_jump_artist);
        /* Remember which collection mode & nav tab launched this jump so Back
         * returns cleanly to Library (with nav bar intact) instead of stranding
         * the user on Artists while the bottom bar still highlights Library. */
        int ret_mode = (g_col_page && !lv_obj_has_flag(g_col_page, LV_OBJ_FLAG_HIDDEN) &&
                        g_col_mode != COL_MODE_ALBUMS)
                       ? g_col_mode
                       : ((g_album_page && !lv_obj_has_flag(g_album_page, LV_OBJ_FLAG_HIDDEN) &&
                           g_album_return == ALBUM_RETURN_LIBRARY)
                          ? COL_MODE_LIBRARY
                          : COL_MODE_ARTISTS);
        int ret_tab = (ret_mode == COL_MODE_LIBRARY || ret_mode == COL_MODE_LIB_ALBUMS ||
                       ret_mode == COL_MODE_LIB_YEARS) ? NAV_LIBRARY : NAV_ARTISTS;
        action_sheet_close();
        char parts[SHELF_ARTIST_PARTS_MAX][SHELF_ARTIST_NAME_MAX];
        int nparts = shelf_artist_split_artists()
            ? shelf_artist_split_names(art, shelf_artist_separators(),
                                       parts, SHELF_ARTIST_PARTS_MAX)
            : 0;
        if (nparts > 1) {
            artist_picker_open(parts, nparts, ret_mode, ret_tab);
            return;
        }
        const char * target_art = (nparts == 1 && parts[0][0]) ? parts[0] : art;
        if (g_album_page && !lv_obj_has_flag(g_album_page, LV_OBJ_FLAG_HIDDEN))
            lv_obj_add_flag(g_album_page, LV_OBJ_FLAG_HIDDEN);
        ensure_col_built();
        g_col_album_return_mode = ret_mode;
        g_col_album_return_tab = ret_tab;
        col_open_albums(target_art);
        return;
    }
}

static lv_obj_t * action_sheet_add_row(lv_obj_t * card, int y, const char * icon,
                                       const char * text, int code)
{
    lv_obj_t * row = ui_obj(card, 14, y, 428, 56);
    lv_obj_set_style_bg_color(row, lv_color_hex(LIGHT_SELECTED), LV_STATE_PRESSED);
    lv_obj_set_style_bg_opa(row, LV_OPA_TRANSP, 0);
    lv_obj_set_style_bg_opa(row, LV_OPA_COVER, LV_STATE_PRESSED);
    lv_obj_set_style_radius(row, 16, 0);
    lv_obj_add_flag(row, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(row, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_add_event_cb(row, action_sheet_btn_cb, LV_EVENT_SHORT_CLICKED,
                        (void *) (intptr_t) code);
    lv_obj_t * ic = shelf_icon_create(row, icon, 14, 16, 24);
    lv_obj_set_style_image_recolor(ic, lv_color_hex(LIGHT_PRIMARY), 0);
    lv_obj_set_style_image_recolor_opa(ic, LV_OPA_COVER, 0);
    lv_obj_t * lbl = lv_label_create(row);
    lv_label_set_text(lbl, TR(text));
    set_font(lbl, g_font_18 ? g_font_18 : g_font_14);
    lv_obj_set_style_text_color(lbl, lv_color_hex(LIGHT_INK), 0);
    lv_obj_set_pos(lbl, 54, 16);
    lv_obj_set_size(lbl, 360, 26);
    return row;
}

static void action_sheet_open(const char * title, const char * sub,
                              const int * ids, int count,
                              const char * jump_album, const char * jump_artist)
{
    if (!g_home_page || !ids || count <= 0) return;
    shelf_ime_hide();
    action_sheet_close();
    g_act_tracks = (int *) malloc((size_t) count * sizeof(int));
    if (!g_act_tracks) return;
    memcpy(g_act_tracks, ids, (size_t) count * sizeof(int));
    g_act_track_count = count;
    snprintf(g_act_jump_album, sizeof(g_act_jump_album), "%s", jump_album ? jump_album : "");
    snprintf(g_act_jump_artist, sizeof(g_act_jump_artist), "%s", jump_artist ? jump_artist : "");

    if (!g_act_sheet) {
        g_act_sheet = ui_obj(g_home_page, 0, 0, SHELF_W, SHELF_H);
        lv_obj_set_style_bg_color(g_act_sheet, lv_color_black(), 0);
        lv_obj_set_style_bg_opa(g_act_sheet, 115, 0);
        lv_obj_add_flag(g_act_sheet, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_clear_flag(g_act_sheet, LV_OBJ_FLAG_GESTURE_BUBBLE);
        lv_obj_add_event_cb(g_act_sheet, action_sheet_scrim_cb, LV_EVENT_SHORT_CLICKED, NULL);
    }
    lv_obj_clean(g_act_sheet);
    lv_obj_set_style_bg_opa(g_act_sheet, 115, 0);

    bool has_alb = g_act_jump_album[0] != '\0';
    bool has_art = g_act_jump_artist[0] != '\0';
    bool has_detail = (count == 1 && g_tracks && ids[0] >= 0 && ids[0] < g_track_count);
    int rows = 3 + (has_alb ? 1 : 0) + (has_art ? 1 : 0) + (has_detail ? 1 : 0);
    int card_h = 104 + rows * 58 + 20;
    int target_y = SHELF_H - card_h - 28;

    g_act_card = ui_obj(g_act_sheet, 12, SHELF_H, 456, card_h);
    light_surface(g_act_card, LIGHT_CARD, 28);
    lv_obj_set_style_shadow_width(g_act_card, 28, 0);
    lv_obj_set_style_shadow_color(g_act_card, lv_color_black(), 0);
    lv_obj_set_style_shadow_opa(g_act_card, 48, 0);
    lv_obj_set_style_shadow_ofs_y(g_act_card, -2, 0);
    lv_obj_add_flag(g_act_card, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(g_act_card, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_add_event_cb(g_act_card, action_sheet_card_cb, LV_EVENT_SHORT_CLICKED, NULL);

    lv_obj_t * handle = ui_obj(g_act_card, 210, 12, 36, 4);
    light_surface(handle, 0xCAC4D0, 2);

    lv_obj_t * t = lv_label_create(g_act_card);
    lv_label_set_text(t, title && title[0] ? title : TR("播放操作"));
    set_font(t, g_font_24 ? g_font_24 : g_font_18);
    lv_label_set_long_mode(t, LV_LABEL_LONG_MODE_DOTS);
    lv_obj_set_style_text_color(t, lv_color_hex(LIGHT_INK), 0);
    lv_obj_set_pos(t, 24, 26);
    lv_obj_set_size(t, 408, 30);

    lv_obj_t * s = lv_label_create(g_act_card);
    char sbuf[96];
    if (sub && sub[0]) snprintf(sbuf, sizeof(sbuf), "%s", sub);
    else snprintf(sbuf, sizeof(sbuf), TR("共 %d 首曲目"), count);
    lv_label_set_text(s, sbuf);
    set_font(s, g_font_14);
    lv_label_set_long_mode(s, LV_LABEL_LONG_MODE_DOTS);
    lv_obj_set_style_text_color(s, lv_color_hex(LIGHT_MUTED), 0);
    lv_obj_set_pos(s, 24, 60);
    lv_obj_set_size(s, 408, 22);

    lv_obj_t * div = ui_obj(g_act_card, 20, 92, 416, 1);
    light_surface(div, LIGHT_BORDER, 0);

    int ry = 102;
    action_sheet_add_row(g_act_card, ry, "play_arrow_fill", "替换队列并播放", BATCH_ACT_REPLACE_PLAY);
    ry += 58;
    action_sheet_add_row(g_act_card, ry, "skip_next_fill", "接下来播放", BATCH_ACT_PLAY_NEXT);
    ry += 58;
    action_sheet_add_row(g_act_card, ry, "queue_music", "添加到播放队列末尾", BATCH_ACT_APPEND);
    ry += 58;
    if (has_alb) {
        action_sheet_add_row(g_act_card, ry, "album", "查看所属专辑", 10);
        ry += 58;
    }
    if (has_art) {
        action_sheet_add_row(g_act_card, ry, "groups", "查看艺人", 11);
        ry += 58;
    }
    if (has_detail) {
        action_sheet_add_row(g_act_card, ry, "description", "歌曲详细信息", 12);
    }

    lv_obj_set_style_bg_opa(g_act_sheet, 0, 0);
    lv_obj_remove_flag(g_act_sheet, LV_OBJ_FLAG_HIDDEN);
    lv_obj_move_foreground(g_act_sheet);
    g_act_sheet_open = true;

    lv_anim_t a;
    lv_anim_init(&a);
    lv_anim_set_var(&a, g_act_card);
    lv_anim_set_values(&a, SHELF_H, target_y);
    lv_anim_set_time(&a, 220);
    lv_anim_set_path_cb(&a, lv_anim_path_ease_out);
    lv_anim_set_exec_cb(&a, action_sheet_anim_y);
    lv_anim_start(&a);

    lv_anim_t ao;
    lv_anim_init(&ao);
    lv_anim_set_var(&ao, g_act_sheet);
    lv_anim_set_values(&ao, 0, 115);
    lv_anim_set_duration(&ao, 180);
    lv_anim_set_path_cb(&ao, lv_anim_path_ease_out);
    lv_anim_set_exec_cb(&ao, action_sheet_scrim_opa);
    lv_anim_start(&ao);
}

static void col_artist_action_cb(lv_event_t * e)
{
    lv_event_stop_bubbling(e);
    if (!g_col_artist[0]) return;
    int act = (int) (intptr_t) lv_event_get_user_data(e);
    int * ids = NULL;
    int n = collect_artist_tracks(g_col_artist, &ids);
    if (n <= 0 || !ids) return;
    if (act == 99) {
        char sub[48];
        snprintf(sub, sizeof(sub), "共 %d 首曲目", n);
        action_sheet_open(g_col_artist, sub, ids, n, NULL, NULL);
    } else {
        music_exec_batch_queue(ids, n, act);
    }
    free(ids);
}

static void col_record_press(void)
{
    g_col_long_fired = false;
    g_col_press_valid = false;
    lv_indev_t * indev = lv_indev_active();
    if (indev) {
        lv_indev_get_point(indev, &g_col_press_pt);
        g_col_press_valid = true;
    }
    g_col_press_scroll_y = g_col_scroll ? (int) lv_obj_get_scroll_y(g_col_scroll) : 0;
    bool active_scroll = g_col_scroll && lv_obj_is_scrolling(g_col_scroll);
    bool recent_scroll = g_col_scroll_tick != 0 && lv_tick_elaps(g_col_scroll_tick) < 120u;
    g_col_press_was_scrolling = active_scroll || recent_scroll;
}

static bool col_click_blocked_by_scroll(void)
{
    if (g_col_press_was_scrolling) return true;
    if (g_col_scroll && lv_obj_is_scrolling(g_col_scroll)) return true;
    if (g_col_scroll_tick != 0 && lv_tick_elaps(g_col_scroll_tick) < 120u) return true;
    int sy = g_col_scroll ? (int) lv_obj_get_scroll_y(g_col_scroll) : 0;
    if (abs(sy - g_col_press_scroll_y) > 4) return true;
    if (g_col_press_valid) {
        lv_indev_t * indev = lv_indev_active();
        if (indev) {
            lv_point_t pt;
            lv_indev_get_point(indev, &pt);
            if (abs((int) pt.y - (int) g_col_press_pt.y) > 10 ||
                abs((int) pt.x - (int) g_col_press_pt.x) > 12)
                return true;
        }
    }
    return false;
}

static void col_card_press_cb(lv_event_t * e)
{
    (void) e;
    col_record_press();
}

static void col_card_long_cb(lv_event_t * e)
{
    if (g_home_transitioning || col_click_blocked_by_scroll()) return;
    lv_event_stop_bubbling(e);
    g_col_long_fired = true;
    int ci = (int) (intptr_t) lv_event_get_user_data(e);
    if (ci < 0 || ci >= COL_CARD_POOL) return;
    col_card_t * card = &g_col_cards[ci];
    if (card->bound < 0 || card->bound >= g_col_filtered_count) return;
    int idx = g_col_filtered[card->bound];
    if (idx < 0 || idx >= g_col_count) return;
    col_item_t * it = &g_col_items[idx];
    int * ids = NULL;
    int n = 0;
    if (g_col_mode == COL_MODE_ARTISTS) {
        n = collect_artist_tracks(it->name, &ids);
    } else {
        const char * art = it->sub[0] ? it->sub : g_col_artist;
        n = collect_album_tracks(it->name, art, &ids);
    }
    if (n > 0 && ids) {
        char sub[48];
        snprintf(sub, sizeof(sub), "共 %d 首曲目", n);
        action_sheet_open(it->name, sub, ids, n, NULL, NULL);
        free(ids);
    }
}

static void col_card_cb(lv_event_t * e)
{
    if (g_col_long_fired) { g_col_long_fired = false; return; }
    if (g_home_transitioning || col_click_blocked_by_scroll()) return;
    int ci = (int) (intptr_t) lv_event_get_user_data(e);
    if (ci < 0 || ci >= COL_CARD_POOL) return;
    col_card_t * card = &g_col_cards[ci];
    if (card->bound < 0 || card->bound >= g_col_filtered_count) return;
    int idx = g_col_filtered[card->bound];
    if (idx < 0 || idx >= g_col_count) return;
    col_item_t * it = &g_col_items[idx];
    const char * q = g_col_search ? lv_textarea_get_text(g_col_search) : "";
    if (q && q[0]) col_search_hist_add(q);
    shelf_ime_hide();
    if (g_col_mode == COL_MODE_ARTISTS) {
        g_col_album_return_mode = COL_MODE_ARTISTS;
        g_col_album_return_tab = NAV_ARTISTS;
        col_open_albums(it->name);
    } else if (g_col_mode == COL_MODE_ALBUMS) {
        album_detail_open(it->name, it->sub[0] ? it->sub : g_col_artist,
                          ALBUM_RETURN_ARTIST);
    } else if (g_col_mode == COL_MODE_LIB_ALBUMS ||
               g_col_mode == COL_MODE_LIB_YEARS) {
        album_detail_open(it->name, it->sub, ALBUM_RETURN_LIBRARY);
    }
}

static void col_row_press_cb(lv_event_t * e)
{
    (void) e;
    col_record_press();
}

static void col_row_long_cb(lv_event_t * e)
{
    if (col_click_blocked_by_scroll()) return;
    lv_event_stop_bubbling(e);
    g_col_long_fired = true;
    int ri = (int) (intptr_t) lv_event_get_user_data(e);
    if (ri < 0 || ri >= COL_ROW_POOL) return;
    col_row_t * row = &g_col_rows[ri];
    if (row->bound < 0 || row->bound >= g_col_filtered_count) return;
    int idx = g_col_filtered[row->bound];
    if (idx < 0 || idx >= g_col_count) return;
    col_item_t * it = &g_col_items[idx];
    int tid = it->track;
    const char * alb = (g_tracks && tid >= 0 && tid < g_track_count) ? track_album_name(&g_tracks[tid]) : NULL;
    const char * art = (g_tracks && tid >= 0 && tid < g_track_count) ? track_album_artist(&g_tracks[tid]) : NULL;
    action_sheet_open(it->name, it->sub[0] ? it->sub : "曲目", &tid, 1, alb, art);
}

static void col_row_cb(lv_event_t * e)
{
    if (g_col_long_fired) { g_col_long_fired = false; return; }
    if (col_click_blocked_by_scroll()) return;
    int ri = (int) (intptr_t) lv_event_get_user_data(e);
    if (ri < 0 || ri >= COL_ROW_POOL) return;
    col_row_t * row = &g_col_rows[ri];
    if (row->bound < 0 || row->bound >= g_col_filtered_count) return;
    int idx = g_col_filtered[row->bound];
    if (idx < 0 || idx >= g_col_count) return;
    const char * q = g_col_search ? lv_textarea_get_text(g_col_search) : "";
    if (q && q[0]) col_search_hist_add(q);
    shelf_ime_hide();
    music_take_local_focus();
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
    int sy = g_col_scroll ? (int) lv_obj_get_scroll_y(g_col_scroll) : 0;
    if (sy > g_col_last_scroll_y) g_col_scroll_dir = 1;
    else if (sy < g_col_last_scroll_y) g_col_scroll_dir = -1;
    g_col_last_scroll_y = sy;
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
    art->ph_icon = NULL;
    art->ph_icon_sz = 0;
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

    g_col_scroll = ui_obj(g_col_page, 0, COL_SCROLL_Y, SHELF_W, COL_SCROLL_H);
    lv_obj_add_flag(g_col_scroll, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_clear_flag(g_col_scroll, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_set_scroll_dir(g_col_scroll, LV_DIR_VER);
    lv_obj_set_scrollbar_mode(g_col_scroll, LV_SCROLLBAR_MODE_OFF);
    lv_obj_set_scroll_blit(g_col_scroll, true);
    lv_obj_add_event_cb(g_col_scroll, col_scroll_cb, LV_EVENT_SCROLL, NULL);
    g_col_spacer = ui_obj(g_col_scroll, 0, 0, 1, 0);

    for (int i = 0; i < COL_CARD_POOL; i++) {
        col_card_t * c = &g_col_cards[i];
        c->box = ui_obj(g_col_scroll, 0, 0, COL_CARD_W, COL_CARD_H);
        light_surface(c->box, LIGHT_SURFACE, 24);
        lv_obj_set_style_bg_color(c->box, lv_color_hex(LIGHT_SELECTED), LV_STATE_PRESSED);
        lv_obj_add_flag(c->box, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_HIDDEN);
        lv_obj_add_event_cb(c->box, col_card_press_cb, LV_EVENT_PRESSED, NULL);
        lv_obj_add_event_cb(c->box, col_card_long_cb, LV_EVENT_LONG_PRESSED,
                            (void *) (intptr_t) i);
        lv_obj_add_event_cb(c->box, col_card_cb, LV_EVENT_SHORT_CLICKED,
                            (void *) (intptr_t) i);
        col_init_glyph(&c->art, c->box, g_font_40 ? g_font_40 : g_font_30);
        c->art.box = lv_obj_get_child(c->box, 0);
        lv_obj_set_pos(c->art.box, 16, 14);
        lv_obj_set_size(c->art.box, 164, 164);
        lv_obj_set_style_radius(c->art.box, 16, 0);
        /* No runtime clip_corner (avoids 2 ARGB8888 layers/card/frame); corners
         * are anti-aliased once into RGB565 inside col_cover_cache_insert()! */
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
        /* Place playing badge directly on c->box above c->art.box so lazy-loaded
         * cover images created inside c->art.box can NEVER cover the bars! */
        eq_bars_init(&c->eq, c->box, 16 + 122, 14 + 132, 34, 24, 0xFFFFFF, LIGHT_PRIMARY, 232, 12);
        c->bound = -1;
        c->slot_row = -1;
        c->active_styled = -1;
        c->active_styled = -1;
    }

    for (int i = 0; i < COL_ROW_POOL; i++) {
        col_row_t * r = &g_col_rows[i];
        r->box = ui_obj(g_col_scroll, 0, 0, COL_ROW_W, COL_ROW_H);
        light_surface(r->box, shelf_ui_dark_mode() ? LIGHT_CARD : 0xF8F4FF, 24);
        lv_obj_set_style_bg_color(r->box, lv_color_hex(LIGHT_SELECTED), LV_STATE_PRESSED);
        lv_obj_add_flag(r->box, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_HIDDEN);
        lv_obj_add_event_cb(r->box, col_row_press_cb, LV_EVENT_PRESSED, NULL);
        lv_obj_add_event_cb(r->box, col_row_long_cb, LV_EVENT_LONG_PRESSED,
                            (void *) (intptr_t) i);
        lv_obj_add_event_cb(r->box, col_row_cb, LV_EVENT_SHORT_CLICKED,
                            (void *) (intptr_t) i);
        col_init_glyph(&r->art, r->box, g_font_30 ? g_font_30 : g_font_24);
        r->art.box = lv_obj_get_child(r->box, 0);
        lv_obj_set_pos(r->art.box, 8, 8);
        lv_obj_set_size(r->art.box, 76, 76);
        lv_obj_set_style_radius(r->art.box, 16, 0);
        /* No runtime clip_corner; corners are pre-rounded once in RGB565! */
        lv_obj_set_style_bg_opa(r->art.box, LV_OPA_COVER, 0);
        r->title = lv_label_create(r->box);
        lv_label_set_text(r->title, "");
        lv_label_set_long_mode(r->title, LV_LABEL_LONG_MODE_DOTS);
        lv_obj_set_style_text_color(r->title, lv_color_hex(LIGHT_INK), 0);
        set_font(r->title, g_font_24 ? g_font_24 : g_font_18);
        lv_obj_set_pos(r->title, 96, 13);
        lv_obj_set_size(r->title, COL_ROW_W - 110, 30);
        r->q_badge = ui_obj(r->box, 96, 51, 48, 22);
        lv_obj_clear_flag(r->q_badge, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_set_style_radius(r->q_badge, 6, 0);
        lv_obj_set_style_border_width(r->q_badge, 1, 0);
        lv_obj_set_style_bg_opa(r->q_badge, LV_OPA_COVER, 0);
        lv_obj_add_flag(r->q_badge, LV_OBJ_FLAG_HIDDEN);
        r->q_badge_lbl = lv_label_create(r->q_badge);
        lv_label_set_text(r->q_badge_lbl, "");
        set_font(r->q_badge_lbl, g_font_12);
        lv_obj_center(r->q_badge_lbl);
        r->artist = lv_label_create(r->box);
        lv_label_set_text(r->artist, "");
        lv_label_set_long_mode(r->artist, LV_LABEL_LONG_MODE_DOTS);
        lv_obj_set_style_text_color(r->artist, lv_color_hex(LIGHT_MUTED), 0);
        set_font(r->artist, g_font_18 ? g_font_18 : g_font_14);
        lv_obj_set_pos(r->artist, 152, 50);
        lv_obj_set_size(r->artist, COL_ROW_W - 166, 24);
        eq_bars_init(&r->eq, r->box, COL_ROW_W - 38, 32, 26, 28, LIGHT_PRIMARY, 0, 0, 0);
        r->bound = -1;
        r->slot_row = -1;
        r->active_styled = -1;
        r->active_styled = -1;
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
    lv_obj_set_style_pad_left(g_col_search, 54, 0);
    lv_obj_set_style_pad_right(g_col_search, 52, 0);
    lv_obj_set_style_shadow_width(g_col_search, 14, 0);
    lv_obj_set_style_shadow_color(g_col_search, lv_color_hex(LIGHT_INK), 0);
    lv_obj_set_style_shadow_opa(g_col_search, 26, 0);
    lv_obj_set_style_shadow_ofs_y(g_col_search, 4, 0);
    lv_obj_add_event_cb(g_col_search, col_search_ready_cb, LV_EVENT_READY, NULL);
    lv_obj_add_event_cb(g_col_search, col_search_focus_cb, LV_EVENT_FOCUSED, NULL);
    lv_obj_add_event_cb(g_col_search, col_search_focus_cb, LV_EVENT_DEFOCUSED, NULL);
    g_col_search_icon = lv_obj_get_child(g_col_page, -1);
    lv_obj_set_x(g_col_search_icon, 404);
    /* Right-side clear button inside search bar (swaps with search icon when non-empty). */
    g_col_search_clear = ui_obj(g_col_page, 394, 177, 44, 44);
    lv_obj_add_flag(g_col_search_clear, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_HIDDEN);
    lv_obj_clear_flag(g_col_search_clear, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_set_style_bg_color(g_col_search_clear, lv_color_hex(LIGHT_SELECTED), 0);
    lv_obj_set_style_bg_opa(g_col_search_clear, 0, 0);
    lv_obj_set_style_bg_opa(g_col_search_clear, LV_OPA_COVER, LV_PART_MAIN | LV_STATE_PRESSED);
    lv_obj_set_style_radius(g_col_search_clear, 22, 0);
    lv_obj_add_event_cb(g_col_search_clear, col_search_clear_cb, LV_EVENT_SHORT_CLICKED, NULL);
    light_icon(g_col_search_clear, "close", 10, 10, 24);
    /* Recent search history strip right below search bar (shown when focused & empty). */
    g_col_hist_bar = ui_obj(g_col_page, 0, 236, 442, 50);
    light_surface(g_col_hist_bar, 0xFFFFFF, 0);
    lv_obj_set_style_border_side(g_col_hist_bar, LV_BORDER_SIDE_BOTTOM, 0);
    lv_obj_set_style_border_width(g_col_hist_bar, 1, 0);
    lv_obj_set_style_border_color(g_col_hist_bar, lv_color_hex(0xEFEAF5), 0);
    lv_obj_set_style_shadow_width(g_col_hist_bar, 10, 0);
    lv_obj_set_style_shadow_color(g_col_hist_bar, lv_color_hex(LIGHT_INK), 0);
    lv_obj_set_style_shadow_opa(g_col_hist_bar, 18, 0);
    lv_obj_set_style_shadow_ofs_y(g_col_hist_bar, 3, 0);
    lv_obj_set_style_pad_left(g_col_hist_bar, 22, 0);
    lv_obj_set_style_pad_right(g_col_hist_bar, 12, 0);
    lv_obj_add_flag(g_col_hist_bar, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_HIDDEN);
    lv_obj_set_scroll_dir(g_col_hist_bar, LV_DIR_HOR);
    lv_obj_set_scrollbar_mode(g_col_hist_bar, LV_SCROLLBAR_MODE_OFF);
    /* Artist Detail batch action bar (Play All + Shuffle + More). */
    g_col_artist_actions = ui_obj(g_col_page, 22, 148, 416, 48);
    lv_obj_add_flag(g_col_artist_actions, LV_OBJ_FLAG_HIDDEN);
    {
        lv_obj_t * b_play = ui_obj(g_col_artist_actions, 0, 0, 176, 48);
        light_surface(b_play, LIGHT_PRIMARY, 24);
        lv_obj_set_style_bg_color(b_play, lv_color_hex(0x4F378B), LV_STATE_PRESSED);
        lv_obj_set_style_bg_opa(b_play, 235, LV_STATE_PRESSED);
        lv_obj_set_style_translate_y(b_play, 1, LV_STATE_PRESSED);
        lv_obj_add_flag(b_play, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_clear_flag(b_play, LV_OBJ_FLAG_GESTURE_BUBBLE);
        lv_obj_add_event_cb(b_play, col_artist_action_cb, LV_EVENT_SHORT_CLICKED,
                            (void *) (intptr_t) BATCH_ACT_REPLACE_PLAY);
        lv_obj_t * ic1 = shelf_icon_create(b_play, "play_arrow_fill", 28, 12, 24);
        lv_obj_set_style_image_recolor(ic1, lv_color_white(), 0);
        lv_obj_set_style_image_recolor_opa(ic1, LV_OPA_COVER, 0);
        lv_obj_t * lb1 = lv_label_create(b_play);
        lv_label_set_text(lb1, TR("播放全部"));
        set_font(lb1, g_font_18 ? g_font_18 : g_font_14);
        lv_obj_set_style_text_color(lb1, lv_color_white(), 0);
        lv_obj_set_pos(lb1, 60, 13);

        lv_obj_t * b_shuf = ui_obj(g_col_artist_actions, 188, 0, 164, 48);
        light_surface(b_shuf, LIGHT_SELECTED, 24);
        lv_obj_set_style_bg_color(b_shuf, lv_color_hex(0xD0BCFF), LV_STATE_PRESSED);
        lv_obj_set_style_translate_y(b_shuf, 1, LV_STATE_PRESSED);
        lv_obj_add_flag(b_shuf, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_clear_flag(b_shuf, LV_OBJ_FLAG_GESTURE_BUBBLE);
        lv_obj_add_event_cb(b_shuf, col_artist_action_cb, LV_EVENT_SHORT_CLICKED,
                            (void *) (intptr_t) BATCH_ACT_SHUFFLE_PLAY);
        lv_obj_t * ic2 = shelf_icon_create(b_shuf, "shuffle", 22, 12, 24);
        lv_obj_set_style_image_recolor(ic2, lv_color_hex(LIGHT_PRIMARY), 0);
        lv_obj_set_style_image_recolor_opa(ic2, LV_OPA_COVER, 0);
        lv_obj_t * lb2 = lv_label_create(b_shuf);
        lv_label_set_text(lb2, TR("随机播放"));
        set_font(lb2, g_font_18 ? g_font_18 : g_font_14);
        lv_obj_set_style_text_color(lb2, lv_color_hex(LIGHT_PRIMARY), 0);
        lv_obj_set_pos(lb2, 54, 13);

        lv_obj_t * b_more = ui_obj(g_col_artist_actions, 364, 0, 48, 48);
        light_surface(b_more, LIGHT_SURFACE, 24);
        lv_obj_set_style_bg_color(b_more, lv_color_hex(LIGHT_SELECTED), LV_STATE_PRESSED);
        lv_obj_set_style_translate_y(b_more, 1, LV_STATE_PRESSED);
        lv_obj_add_flag(b_more, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_clear_flag(b_more, LV_OBJ_FLAG_GESTURE_BUBBLE);
        lv_obj_add_event_cb(b_more, col_artist_action_cb, LV_EVENT_SHORT_CLICKED,
                            (void *) (intptr_t) 99);
        light_icon(b_more, "more_vert", 12, 12, 24);
    }
    /* Left-side quick scroll-to-top button inside search bar. */
    g_col_top_btn = ui_obj(g_col_page, 34, 177, 44, 44);
    lv_obj_add_flag(g_col_top_btn, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(g_col_top_btn, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_set_style_bg_color(g_col_top_btn, lv_color_hex(LIGHT_SELECTED), 0);
    lv_obj_set_style_bg_opa(g_col_top_btn, 0, 0);
    lv_obj_set_style_bg_opa(g_col_top_btn, LV_OPA_COVER, LV_PART_MAIN | LV_STATE_PRESSED);
    lv_obj_set_style_radius(g_col_top_btn, 22, 0);
    lv_obj_add_event_cb(g_col_top_btn, col_top_btn_cb, LV_EVENT_SHORT_CLICKED, NULL);
    lv_obj_t * top_ic = shelf_icon_create(g_col_top_btn, "expand_less", 10, 10, 24);
    lv_obj_set_style_image_recolor(top_ic, lv_color_hex(LIGHT_PRIMARY), 0);
    lv_obj_set_style_image_recolor_opa(top_ic, LV_OPA_COVER, 0);
    g_col_menu = ui_obj(g_col_page, 26, 175, 48, 48);
    lv_obj_add_flag(g_col_menu, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(g_col_menu, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_set_style_radius(g_col_menu, 24, 0);
    lv_obj_set_style_bg_color(g_col_menu, lv_color_hex(LIGHT_SELECTED), LV_STATE_PRESSED);
    lv_obj_set_style_bg_opa(g_col_menu, LV_OPA_COVER, LV_STATE_PRESSED);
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
    if (g_col_scroll && g_col_index)
        lv_obj_set_scroll_blit_fixed_column(g_col_scroll, g_col_index);
    col_toolbar_build();
    col_locate_build();
    g_col_search_ignore = false;
}

static void col_open_mode(int mode)
{
    shelf_ime_hide();
    col_locate_untuck_cancel();
    g_col_mode = mode;
    g_col_content_top = (mode == COL_MODE_ALBUMS ? 214 : COL_HEADER_H) - COL_SCROLL_Y;
    if (g_col_scroll) {
        lv_obj_set_height(g_col_scroll, SHELF_H);
    }
    g_col_search_focused = false;
    if (g_col_search_timer) {
        lv_timer_delete(g_col_search_timer);
        g_col_search_timer = NULL;
    }
    const char * title = TR("艺人");
    const char * hint = TR("搜索艺人");
    const char * icon = "menu";
    if (mode == COL_MODE_LIBRARY || mode == COL_MODE_LIB_ALBUMS ||
        mode == COL_MODE_LIB_YEARS) {
        title = TR("曲库");
        hint = mode == COL_MODE_LIB_ALBUMS ? TR("搜索专辑或艺人") :
               mode == COL_MODE_LIB_YEARS ? TR("搜索专辑、艺人或年份") :
               TR("搜索歌曲、艺人或专辑");
    } else if (mode == COL_MODE_ALBUMS) {
        title = g_col_artist;
        hint = TR("搜索专辑");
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
    if (g_col_top_btn) {
        if (mode == COL_MODE_ALBUMS)
            lv_obj_add_flag(g_col_top_btn, LV_OBJ_FLAG_HIDDEN);
        else
            lv_obj_remove_flag(g_col_top_btn, LV_OBJ_FLAG_HIDDEN);
    }
    if (g_col_artist_actions) {
        if (mode == COL_MODE_ALBUMS) lv_obj_remove_flag(g_col_artist_actions, LV_OBJ_FLAG_HIDDEN);
        else lv_obj_add_flag(g_col_artist_actions, LV_OBJ_FLAG_HIDDEN);
    }
    col_search_clear_sync();
    col_hist_bar_refresh();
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
    int ret_mode = g_col_album_return_mode;
    int ret_tab = g_col_album_return_tab;
    g_col_album_return_mode = COL_MODE_ARTISTS;
    g_col_album_return_tab = NAV_ARTISTS;
    bool transition = home_begin_single_transition(g_col_page);
    if (ret_mode == COL_MODE_LIBRARY || ret_mode == COL_MODE_LIB_ALBUMS ||
        ret_mode == COL_MODE_LIB_YEARS) {
        browse.tab = ret_tab;
        for (int i = 0; i < NAV_COUNT; i++)
            lv_obj_set_style_bg_opa(browse.pills[i],
                                    i == ret_tab ? LV_OPA_COVER : LV_OPA_TRANSP, 0);
        col_open_mode(ret_mode);
        col_restore_state(ret_mode);
        col_toolbar_refresh();
    } else {
        browse.tab = NAV_ARTISTS;
        for (int i = 0; i < NAV_COUNT; i++)
            lv_obj_set_style_bg_opa(browse.pills[i],
                                    i == NAV_ARTISTS ? LV_OPA_COVER : LV_OPA_TRANSP, 0);
        col_open_artists();
    }
    if (transition)
        home_finish_single_transition(g_col_page, -1, HOME_NAV_Y, 300);
    else if (g_home_nav_bar)
        lv_obj_set_y(g_home_nav_bar, HOME_NAV_Y);
}

static void album_page_play_track(int id)
{
    if (id < 0 || id >= g_track_count) return;
    music_take_local_focus();
    if (g_album_track_count > 0 && g_album_tracks) {
        if (shelf_audio_write_queue(g_album_tracks, g_album_track_count) == 0)
            shelf_audio_command("queue_load");
    }
    shelf_audio_command("play %d", id);
}

static void album_track_press_cb(lv_event_t * e)
{
    (void) e;
    g_col_long_fired = false;
}

static void album_track_long_cb(lv_event_t * e)
{
    lv_event_stop_bubbling(e);
    g_col_long_fired = true;
    int id = (int) (intptr_t) lv_event_get_user_data(e);
    if (id < 0 || id >= g_track_count || !g_tracks) return;
    const shelf_audio_track_t * t = &g_tracks[id];
    const char * title = t->title[0] ? t->title : t->path;
    const char * art = t->artist[0] ? t->artist : g_album_artist;
    action_sheet_open(title, art && art[0] ? art : "曲目", &id, 1, NULL,
                      (art && art[0]) ? art : NULL);
}

static void album_track_cb(lv_event_t * e)
{
    lv_event_stop_bubbling(e);
    if (g_col_long_fired) { g_col_long_fired = false; return; }
    album_page_play_track((int) (intptr_t) lv_event_get_user_data(e));
}

static void album_action_cb(lv_event_t * e)
{
    lv_event_stop_bubbling(e);
    if (g_album_track_count <= 0 || !g_album_tracks) return;
    int act = (int) (intptr_t) lv_event_get_user_data(e);
    if (act == 99) {
        char sub[48];
        snprintf(sub, sizeof(sub), "共 %d 首曲目", g_album_track_count);
        action_sheet_open(g_album_name, sub, g_album_tracks, g_album_track_count, NULL, NULL);
    } else {
        music_exec_batch_queue(g_album_tracks, g_album_track_count, act);
    }
}

static void album_play_all_cb(lv_event_t * e)
{
    lv_event_stop_bubbling(e);
    if (g_album_track_count > 0 && g_album_tracks)
        music_exec_batch_queue(g_album_tracks, g_album_track_count, BATCH_ACT_REPLACE_PLAY);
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

static void album_scroll_anim_exec(void * var, int32_t v)
{
    lv_obj_t * sc = (lv_obj_t *) var;
    if (sc) lv_obj_scroll_to_y(sc, v, LV_ANIM_OFF);
}

static void album_fab_refresh(void)
{
    if (!g_album_fab || !g_album_page || lv_obj_has_flag(g_album_page, LV_OBJ_FLAG_HIDDEN))
        return;
    bool has_playing = (g_playing_track >= 0);
    if (!has_playing) {
        lv_obj_add_flag(g_album_fab, LV_OBJ_FLAG_HIDDEN);
        return;
    }
    lv_obj_remove_flag(g_album_fab, LV_OBJ_FLAG_HIDDEN);
    int cur_row = -1;
    for (int i = 0; i < g_album_track_count; i++) {
        if (g_album_tracks[i] == g_playing_track) { cur_row = i; break; }
    }
    bool in_view = true;
    if (cur_row >= 0 && g_album_scroll) {
        int sy = (int) lv_obj_get_scroll_y(g_album_scroll);
        int ry = 548 + cur_row * 100;
        in_view = (ry + 93 > sy + 72) && (ry < sy + SHELF_H - 40);
    }
    g_album_fab_in_view = in_view;
    if (in_view) {
        lv_obj_set_style_bg_color(g_album_fab, lv_color_hex(LIGHT_PRIMARY), 0);
        if (g_album_fab_icon) lv_obj_add_flag(g_album_fab_icon, LV_OBJ_FLAG_HIDDEN);
        if (g_album_fab_play) {
            shelf_icon_set(g_album_fab_play, g_playing_is_playing ? "pause_fill" : "play_arrow_fill");
            lv_obj_remove_flag(g_album_fab_play, LV_OBJ_FLAG_HIDDEN);
        }
    } else {
        lv_obj_set_style_bg_color(g_album_fab, lv_color_hex(LIGHT_SURFACE), 0);
        if (g_album_fab_play) lv_obj_add_flag(g_album_fab_play, LV_OBJ_FLAG_HIDDEN);
        if (g_album_fab_icon) lv_obj_remove_flag(g_album_fab_icon, LV_OBJ_FLAG_HIDDEN);
    }
}

static void album_scroll_cb(lv_event_t * e)
{
    if (lv_event_get_code(e) == LV_EVENT_SCROLL) album_fab_refresh();
}

static void album_fab_event_cb(lv_event_t * e)
{
    lv_event_code_t code = lv_event_get_code(e);
    if (code == LV_EVENT_PRESSED) {
        g_album_fab_long_fired = false;
        return;
    }
    if (code == LV_EVENT_LONG_PRESSED) {
        lv_event_stop_bubbling(e);
        g_album_fab_long_fired = true;
        open_wps();
        return;
    }
    if (code != LV_EVENT_SHORT_CLICKED || g_album_fab_long_fired) return;
    lv_event_stop_bubbling(e);
    if (g_album_fab_in_view) {
        shelf_audio_command("toggle");
        g_playing_is_playing = !g_playing_is_playing;
        eq_anim_refresh_all();
        return;
    }
    int cur_row = -1;
    for (int i = 0; i < g_album_track_count; i++) {
        if (g_album_tracks[i] == g_playing_track) { cur_row = i; break; }
    }
    if (cur_row >= 0 && g_album_scroll) {
        int cur_y = (int) lv_obj_get_scroll_y(g_album_scroll);
        int target = 548 + cur_row * 100 + 46 - (SHELF_H * 2 / 5);
        if (target < 0) target = 0;
        lv_anim_delete(g_album_scroll, album_scroll_anim_exec);
        lv_anim_t a;
        lv_anim_init(&a);
        lv_anim_set_var(&a, g_album_scroll);
        lv_anim_set_values(&a, cur_y, target);
        lv_anim_set_duration(&a, 420);
        lv_anim_set_path_cb(&a, lv_anim_path_overshoot);
        lv_anim_set_exec_cb(&a, album_scroll_anim_exec);
        lv_anim_start(&a);
    }
}

static void album_refresh_playing_badges(void)
{
    uint32_t row_bg_norm = shelf_ui_dark_mode() ? LIGHT_CARD : 0xF8F4FF;
    uint32_t row_bg_act = shelf_ui_dark_mode() ? LIGHT_SELECTED : 0xEDE7F8;
    for (int i = 0; i < g_album_row_ui_count && i < g_album_track_count; i++) {
        bool act = (g_playing_track >= 0 && g_album_tracks[i] == g_playing_track);
        if (g_album_row_boxes && g_album_row_boxes[i]) {
            lv_obj_set_style_bg_color(g_album_row_boxes[i],
                lv_color_hex(act ? row_bg_act : row_bg_norm), 0);
            if (g_album_row_arts && i < g_album_row_art_count && g_album_row_arts[i].box)
                lv_obj_set_style_radius(g_album_row_arts[i].box, act ? 17 : 16, 0);
        }
        if (g_album_row_titles && g_album_row_titles[i]) {
            lv_obj_set_style_text_color(g_album_row_titles[i],
                lv_color_hex(act ? LIGHT_PRIMARY : LIGHT_INK), 0);
            lv_obj_set_width(g_album_row_titles[i], act ? 296 : 326);
        }
        if (g_album_row_artists && g_album_row_artists[i]) {
            int ax = (int) lv_obj_get_x(g_album_row_artists[i]);
            int w = (act ? 392 : 422) - ax;
            if (w < 40) w = 40;
            lv_obj_set_width(g_album_row_artists[i], w);
        }
        if (g_album_row_eqs && g_album_row_eqs[i].wrap) {
            if (act) {
                lv_obj_remove_flag(g_album_row_eqs[i].wrap, LV_OBJ_FLAG_HIDDEN);
                lv_obj_move_foreground(g_album_row_eqs[i].wrap);
                eq_bars_apply_phase(&g_album_row_eqs[i], g_eq_anim_phase, g_playing_is_playing);
            } else {
                lv_obj_add_flag(g_album_row_eqs[i].wrap, LV_OBJ_FLAG_HIDDEN);
            }
        }
    }
    album_fab_refresh();
}

static void album_build_rows(void)
{
    if (!g_album_rows) return;
    lv_obj_clean(g_album_rows);
    g_album_row_art_count = 0;
    free(g_album_row_arts);
    g_album_row_arts = NULL;
    free(g_album_row_boxes); g_album_row_boxes = NULL;
    free(g_album_row_titles); g_album_row_titles = NULL;
    free(g_album_row_artists); g_album_row_artists = NULL;
    free(g_album_row_eqs); g_album_row_eqs = NULL;
    g_album_row_ui_count = 0;
    if (g_album_track_count <= 0) {
        lv_obj_set_height(g_album_rows, 120);
        lv_obj_t * empty = lv_label_create(g_album_rows);
        lv_label_set_text(empty, TR("这张专辑没有可播放的歌曲"));
        set_font(empty, g_font_14);
        lv_obj_set_style_text_color(empty, lv_color_hex(LIGHT_MUTED), 0);
        lv_obj_center(empty);
        return;
    }
    g_album_row_arts = (col_art_slot_t *) calloc((size_t) g_album_track_count,
                                                 sizeof(*g_album_row_arts));
    if (g_album_row_arts) g_album_row_art_count = g_album_track_count;
    g_album_row_boxes = (lv_obj_t **) calloc((size_t) g_album_track_count, sizeof(lv_obj_t *));
    g_album_row_titles = (lv_obj_t **) calloc((size_t) g_album_track_count, sizeof(lv_obj_t *));
    g_album_row_artists = (lv_obj_t **) calloc((size_t) g_album_track_count, sizeof(lv_obj_t *));
    g_album_row_eqs = (eq_bars_t *) calloc((size_t) g_album_track_count, sizeof(eq_bars_t));
    if (g_album_row_boxes && g_album_row_titles && g_album_row_artists && g_album_row_eqs)
        g_album_row_ui_count = g_album_track_count;
    lv_obj_set_height(g_album_rows, g_album_track_count * 100 + 120);
    uint32_t row_bg_norm = shelf_ui_dark_mode() ? LIGHT_CARD : 0xF8F4FF;
    int rep = g_album_tracks[0];
    for (int i = 0; i < g_album_track_count; i++) {
        int id = g_album_tracks[i];
        const shelf_audio_track_t * t = &g_tracks[id];
        lv_obj_t * row = ui_obj(g_album_rows, 14, i * 100, 440, 93);
        lv_obj_remove_style_all(row);
        lv_obj_set_pos(row, 14, i * 100);
        lv_obj_set_size(row, 440, 93);
        light_surface(row, row_bg_norm, 24);
        lv_obj_add_flag(row, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_clear_flag(row, LV_OBJ_FLAG_GESTURE_BUBBLE);
        lv_obj_set_style_bg_color(row, lv_color_hex(LIGHT_SELECTED), LV_STATE_PRESSED);
        lv_obj_add_event_cb(row, album_track_press_cb, LV_EVENT_PRESSED, NULL);
        lv_obj_add_event_cb(row, album_track_long_cb, LV_EVENT_LONG_PRESSED,
                            (void *) (intptr_t) id);
        lv_obj_add_event_cb(row, album_track_cb, LV_EVENT_SHORT_CLICKED,
                            (void *) (intptr_t) id);

        lv_obj_t * cover = ui_obj(row, 8, 8, 76, 76);
        lv_obj_remove_style_all(cover);
        lv_obj_set_pos(cover, 8, 8);
        lv_obj_set_size(cover, 76, 76);
        lv_obj_set_style_bg_opa(cover, LV_OPA_COVER, 0);
        lv_obj_set_style_radius(cover, 16, 0);
        lv_obj_set_style_clip_corner(cover, true, 0);
        lv_obj_clear_flag(cover, LV_OBJ_FLAG_CLICKABLE);
        if (g_album_row_arts) {
            col_art_slot_t * art = &g_album_row_arts[i];
            art->box = cover;
            art->track = -1;
            art->ph_icon = NULL;
            art->glyph = lv_label_create(cover);
            lv_label_set_text(art->glyph, "");
            set_font(art->glyph, g_font_24 ? g_font_24 : g_font_18);
            lv_obj_set_style_text_color(art->glyph, lv_color_white(), 0);
            lv_obj_center(art->glyph);
            col_art_bind(art, rep, 76, g_album_name);
        }

        lv_obj_t * title = lv_label_create(row);
        lv_label_set_text(title, t->title[0] ? t->title : t->path);
        set_font(title, g_font_24 ? g_font_24 : g_font_18);
        lv_label_set_long_mode(title, LV_LABEL_LONG_MODE_DOTS);
        lv_obj_set_style_text_color(title, lv_color_hex(LIGHT_INK), 0);
        lv_obj_set_pos(title, 96, 13);
        lv_obj_set_size(title, 326, 30);

        uint32_t tier = col_track_quality(t);
        lv_obj_t * q_pill = ui_obj(row, 96, 51, 48, 22);
        lv_obj_clear_flag(q_pill, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_t * q_lbl = lv_label_create(q_pill);
        set_font(q_lbl, g_font_12);
        int badge_w = col_apply_quality_badge(q_pill, q_lbl, tier);
        int meta_x = 96 + badge_w + 8;
        lv_obj_t * artist = lv_label_create(row);
        lv_label_set_text(artist, t->artist[0] ? t->artist : TR("未知艺术家"));
        set_font(artist, g_font_18 ? g_font_18 : g_font_14);
        lv_label_set_long_mode(artist, LV_LABEL_LONG_MODE_DOTS);
        lv_obj_set_style_text_color(artist, lv_color_hex(LIGHT_MUTED), 0);
        lv_obj_set_pos(artist, meta_x, 50);
        lv_obj_set_size(artist, 422 - meta_x, 24);

        if (g_album_row_ui_count == g_album_track_count) {
            g_album_row_boxes[i] = row;
            g_album_row_titles[i] = title;
            g_album_row_artists[i] = artist;
            eq_bars_init(&g_album_row_eqs[i], row, 440 - 38, 32, 26, 28, LIGHT_PRIMARY, 0, 0, 0);
        }
    }
    album_refresh_playing_badges();
}

static void album_refresh(void)
{
    if (g_album_title_label) lv_label_set_text(g_album_title_label, g_album_name);
    int rep = g_album_track_count > 0 ? g_album_tracks[0] : -1;
    col_art_bind_rect(&g_album_art_slot, rep, SHELF_W, 400, 320, g_album_name);
    album_build_rows();
    if (g_album_scroll) lv_obj_scroll_to_y(g_album_scroll, 0, LV_ANIM_OFF);
}

static void music_consume_pending_deeplink(void)
{
    if (g_open_artist_on_init[0] && g_list_state == 3) {
        char artist[192];
        snprintf(artist, sizeof(artist), "%s", g_open_artist_on_init);
        g_open_artist_on_init[0] = '\0';
        g_home_suppress_transition = true;
        open_artist_albums_from_home(artist);
        g_home_suppress_transition = false;
        return;
    }
    if (g_open_album_on_init[0] && g_list_state == 3) {
        char alb[192], art[192];
        snprintf(alb, sizeof(alb), "%s", g_open_album_on_init);
        snprintf(art, sizeof(art), "%s", g_open_album_artist_on_init);
        g_open_album_on_init[0] = '\0';
        g_open_album_artist_on_init[0] = '\0';
        g_home_suppress_transition = true;
        album_detail_open(alb, art, ALBUM_RETURN_HOME);
        g_home_suppress_transition = false;
        return;
    }
}

static void music_on_list_loaded_views(void)
{
    if (browse.page && browse.tab != NAV_MUSIC) {
        build_view_data();
        browse_filter();
    }
    if (g_col_page && !lv_obj_has_flag(g_col_page, LV_OBJ_FLAG_HIDDEN)) {
        col_open_mode(g_col_mode);
        col_restore_state(g_col_mode);
    }
    music_consume_pending_deeplink();
}

static void ensure_browse_built(void)
{
    if (browse.page || !g_home_page) return;
    browse_build(g_home_page);
    if (g_home_nav_bar) lv_obj_move_foreground(g_home_nav_bar);
    if (g_home_appbar) lv_obj_move_foreground(g_home_appbar);
    if (g_album_page) lv_obj_move_foreground(g_album_page);
    if (g_token_tip) lv_obj_move_foreground(g_token_tip);
    if (g_wps_root) lv_obj_move_foreground(g_wps_root);
    queue_raise_if_open();
    if (g_act_sheet) lv_obj_move_foreground(g_act_sheet);
    if (g_music_toast) lv_obj_move_foreground(g_music_toast);
}

static void ensure_col_built(void)
{
    if (g_col_page || !g_home_page) return;
    col_build(g_home_page);
    if (g_home_nav_bar) lv_obj_move_foreground(g_home_nav_bar);
    if (g_home_appbar) lv_obj_move_foreground(g_home_appbar);
    if (g_album_page) lv_obj_move_foreground(g_album_page);
    if (g_token_tip) lv_obj_move_foreground(g_token_tip);
    if (g_wps_root) lv_obj_move_foreground(g_wps_root);
    queue_raise_if_open();
    if (g_act_sheet) lv_obj_move_foreground(g_act_sheet);
    if (g_music_toast) lv_obj_move_foreground(g_music_toast);
}

static void ensure_album_page_built(void)
{
    if (g_album_page || !g_home_page) return;
    album_page_build(g_home_page);
    if (g_token_tip) lv_obj_move_foreground(g_token_tip);
    if (g_wps_root) lv_obj_move_foreground(g_wps_root);
    queue_raise_if_open();
    if (g_act_sheet) lv_obj_move_foreground(g_act_sheet);
    if (g_music_toast) lv_obj_move_foreground(g_music_toast);
}

static void ensure_token_tip_built(void)
{
    if (g_token_tip || !g_home_page) return;
    token_tip_build(g_home_page);
    if (g_wps_root) lv_obj_move_foreground(g_wps_root);
    queue_raise_if_open();
    if (g_act_sheet) lv_obj_move_foreground(g_act_sheet);
    if (g_music_toast) lv_obj_move_foreground(g_music_toast);
}

static void ensure_list_page_built(void)
{
    if (g_list_page || !g_parent_page) return;
    build_music_view(g_parent_page, g_music_app_ref);
    if (g_home_page) lv_obj_move_foreground(g_home_page);
    if (g_wps_root) lv_obj_move_foreground(g_wps_root);
    queue_raise_if_open();
    if (g_act_sheet) lv_obj_move_foreground(g_act_sheet);
    if (g_music_toast) lv_obj_move_foreground(g_music_toast);
}

static void home_refresh_playing_badges(void)
{
    const shelf_audio_track_t * cur = (g_playing_track >= 0 && g_playing_track < g_track_count && g_tracks)
        ? &g_tracks[g_playing_track] : NULL;
    for (int i = 0; i < g_home_artist_count; i++) {
        bool act = cur && track_matches_artist_name(cur, g_home_artist_names[i]);
        if (g_home_artist_titles[i])
            lv_obj_set_style_text_color(g_home_artist_titles[i],
                lv_color_hex(act ? LIGHT_PRIMARY : LIGHT_INK), 0);
        if (g_home_artist_eq[i].wrap) {
            if (act) {
                lv_obj_remove_flag(g_home_artist_eq[i].wrap, LV_OBJ_FLAG_HIDDEN);
                lv_obj_move_foreground(g_home_artist_eq[i].wrap);
                eq_bars_apply_phase(&g_home_artist_eq[i], g_eq_anim_phase, g_playing_is_playing);
            } else {
                lv_obj_add_flag(g_home_artist_eq[i].wrap, LV_OBJ_FLAG_HIDDEN);
            }
        }
    }
    for (int i = 0; i < g_home_album_count; i++) {
        bool act = cur &&
            strcasecmp(g_home_album_names[i], track_album_name(cur)) == 0 &&
            (!g_home_album_artists[i][0] ||
             strcasecmp(g_home_album_artists[i], track_album_artist(cur)) == 0);
        if (g_home_album_titles[i])
            lv_obj_set_style_text_color(g_home_album_titles[i],
                lv_color_hex(act ? LIGHT_PRIMARY : LIGHT_INK), 0);
        if (g_home_album_eq[i].wrap) {
            if (act) {
                lv_obj_remove_flag(g_home_album_eq[i].wrap, LV_OBJ_FLAG_HIDDEN);
                lv_obj_move_foreground(g_home_album_eq[i].wrap);
                eq_bars_apply_phase(&g_home_album_eq[i], g_eq_anim_phase, g_playing_is_playing);
            } else {
                lv_obj_add_flag(g_home_album_eq[i].wrap, LV_OBJ_FLAG_HIDDEN);
            }
        }
    }
}

static void col_refresh_playing_badges(void)
{
    col_playing_disp_recompute();
    if (!g_col_page || lv_obj_has_flag(g_col_page, LV_OBJ_FLAG_HIDDEN)) return;
    if (g_col_mode == COL_MODE_LIBRARY) {
        for (int i = 0; i < COL_ROW_POOL; i++) {
            col_row_t * r = &g_col_rows[i];
            if (!r->box || lv_obj_has_flag(r->box, LV_OBJ_FLAG_HIDDEN)) continue;
            if (r->bound >= 0 && r->bound < g_col_filtered_count)
                col_row_apply_playing(r, &g_col_items[g_col_filtered[r->bound]], true);
        }
    } else {
        for (int i = 0; i < COL_CARD_POOL; i++) {
            col_card_t * c = &g_col_cards[i];
            if (!c->box || lv_obj_has_flag(c->box, LV_OBJ_FLAG_HIDDEN)) continue;
            if (c->bound >= 0 && c->bound < g_col_filtered_count)
                col_card_apply_playing(c, &g_col_items[g_col_filtered[c->bound]], true);
        }
    }
    if (g_col_locate_shown && g_col_locate_in_view && g_col_locate_play)
        shelf_icon_set(g_col_locate_play, g_playing_is_playing ? "pause_fill" : "play_arrow_fill");
}

static void eq_anim_timer_cb(lv_timer_t * t)
{
    (void) t;
    if (!g_playing_is_playing || g_wps_open || shelf_ui_is_closing()) return;
    g_eq_anim_phase = (g_eq_anim_phase + 1) % 12;
    if (g_home_scroll && !lv_obj_has_flag(g_home_scroll, LV_OBJ_FLAG_HIDDEN)) {
        for (int i = 0; i < g_home_artist_count; i++)
            eq_bars_apply_phase(&g_home_artist_eq[i], g_eq_anim_phase, true);
        for (int i = 0; i < g_home_album_count; i++)
            eq_bars_apply_phase(&g_home_album_eq[i], g_eq_anim_phase, true);
    }
    if (g_col_page && !lv_obj_has_flag(g_col_page, LV_OBJ_FLAG_HIDDEN) &&
        (g_col_scroll_tick == 0 || lv_tick_elaps(g_col_scroll_tick) >= 180u)) {
        for (int i = 0; i < COL_ROW_POOL; i++)
            if (g_col_rows[i].eq.wrap) eq_bars_apply_phase(&g_col_rows[i].eq, g_eq_anim_phase, true);
        for (int i = 0; i < COL_CARD_POOL; i++)
            if (g_col_cards[i].eq.wrap) eq_bars_apply_phase(&g_col_cards[i].eq, g_eq_anim_phase, true);
    }
    if (g_album_page && !lv_obj_has_flag(g_album_page, LV_OBJ_FLAG_HIDDEN) && g_album_row_eqs) {
        for (int i = 0; i < g_album_row_ui_count; i++)
            if (g_album_row_eqs[i].wrap && !lv_obj_has_flag(g_album_row_eqs[i].wrap, LV_OBJ_FLAG_HIDDEN))
                eq_bars_apply_phase(&g_album_row_eqs[i], g_eq_anim_phase, true);
    }
}

static void eq_anim_refresh_all(void)
{
    home_refresh_playing_badges();
    col_refresh_playing_badges();
    album_refresh_playing_badges();
    if (g_playing_is_playing && g_playing_track >= 0 && !g_eq_anim_timer) {
        g_eq_anim_timer = lv_timer_create(eq_anim_timer_cb, 110, NULL);
    } else if ((!g_playing_is_playing || g_playing_track < 0) && g_eq_anim_timer) {
        lv_timer_delete(g_eq_anim_timer);
        g_eq_anim_timer = NULL;
    }
}

static void album_detail_open(const char * album, const char * artist, int return_to)
{
    ensure_album_page_built();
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
    if (browse.page) lv_obj_add_flag(browse.page, LV_OBJ_FLAG_HIDDEN);
    if (g_list_page) lv_obj_add_flag(g_list_page, LV_OBJ_FLAG_HIDDEN);
    lv_obj_remove_flag(g_album_page, LV_OBJ_FLAG_HIDDEN);
    album_refresh_playing_badges();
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
        if (browse.page) lv_obj_add_flag(browse.page, LV_OBJ_FLAG_HIDDEN);
        lv_obj_remove_flag(g_home_scroll, LV_OBJ_FLAG_HIDDEN);
        if (g_home_appbar_shown) lv_obj_remove_flag(g_home_appbar, LV_OBJ_FLAG_HIDDEN);
        else lv_obj_add_flag(g_home_appbar, LV_OBJ_FLAG_HIDDEN);
        if (transition)
            home_finish_single_transition(g_home_scroll, -1, HOME_NAV_Y, 300);
        else if (g_home_nav_bar)
            lv_obj_set_y(g_home_nav_bar, HOME_NAV_Y);
    } else if (g_album_return == ALBUM_RETURN_ARTIST) {
        lv_obj_remove_flag(g_col_page, LV_OBJ_FLAG_HIDDEN);
        col_refresh_playing_badges();
        if (transition)
            home_finish_single_transition(g_col_page, -1, HOME_NAV_Y + 130, 300);
        else if (g_home_nav_bar)
            lv_obj_set_y(g_home_nav_bar, HOME_NAV_Y + 130);
    } else {
        lv_obj_remove_flag(g_col_page, LV_OBJ_FLAG_HIDDEN);
        col_refresh_playing_badges();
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
    lv_obj_set_scroll_blit(g_album_scroll, true);
    lv_obj_add_event_cb(g_album_scroll, album_scroll_cb, LV_EVENT_SCROLL, NULL);

    lv_obj_t * cover = ui_obj(g_album_scroll, 0, 0, SHELF_W, 400);
    lv_obj_remove_style_all(cover);
    lv_obj_set_pos(cover, 0, 0);
    lv_obj_set_size(cover, SHELF_W, 400);
    lv_obj_set_style_bg_opa(cover, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(cover, 0, 0);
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

    /* Album Detail batch action bar (Play All + Shuffle + More). */
    g_album_actions = ui_obj(g_album_scroll, 22, 482, 436, 48);
    {
        lv_obj_t * b_play = ui_obj(g_album_actions, 0, 0, 186, 48);
        light_surface(b_play, LIGHT_PRIMARY, 24);
        lv_obj_set_style_bg_color(b_play, lv_color_hex(0x4F378B), LV_STATE_PRESSED);
        lv_obj_set_style_bg_opa(b_play, 235, LV_STATE_PRESSED);
        lv_obj_set_style_translate_y(b_play, 1, LV_STATE_PRESSED);
        lv_obj_add_flag(b_play, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_clear_flag(b_play, LV_OBJ_FLAG_GESTURE_BUBBLE);
        lv_obj_add_event_cb(b_play, album_action_cb, LV_EVENT_SHORT_CLICKED,
                            (void *) (intptr_t) BATCH_ACT_REPLACE_PLAY);
        lv_obj_t * ic1 = shelf_icon_create(b_play, "play_arrow_fill", 32, 12, 24);
        lv_obj_set_style_image_recolor(ic1, lv_color_white(), 0);
        lv_obj_set_style_image_recolor_opa(ic1, LV_OPA_COVER, 0);
        lv_obj_t * lb1 = lv_label_create(b_play);
        lv_label_set_text(lb1, TR("播放全部"));
        set_font(lb1, g_font_18 ? g_font_18 : g_font_14);
        lv_obj_set_style_text_color(lb1, lv_color_white(), 0);
        lv_obj_set_pos(lb1, 64, 13);

        lv_obj_t * b_shuf = ui_obj(g_album_actions, 198, 0, 176, 48);
        light_surface(b_shuf, LIGHT_SELECTED, 24);
        lv_obj_set_style_bg_color(b_shuf, lv_color_hex(0xD0BCFF), LV_STATE_PRESSED);
        lv_obj_set_style_translate_y(b_shuf, 1, LV_STATE_PRESSED);
        lv_obj_add_flag(b_shuf, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_clear_flag(b_shuf, LV_OBJ_FLAG_GESTURE_BUBBLE);
        lv_obj_add_event_cb(b_shuf, album_action_cb, LV_EVENT_SHORT_CLICKED,
                            (void *) (intptr_t) BATCH_ACT_SHUFFLE_PLAY);
        lv_obj_t * ic2 = shelf_icon_create(b_shuf, "shuffle", 28, 12, 24);
        lv_obj_set_style_image_recolor(ic2, lv_color_hex(LIGHT_PRIMARY), 0);
        lv_obj_set_style_image_recolor_opa(ic2, LV_OPA_COVER, 0);
        lv_obj_t * lb2 = lv_label_create(b_shuf);
        lv_label_set_text(lb2, TR("随机播放"));
        set_font(lb2, g_font_18 ? g_font_18 : g_font_14);
        lv_obj_set_style_text_color(lb2, lv_color_hex(LIGHT_PRIMARY), 0);
        lv_obj_set_pos(lb2, 60, 13);

        lv_obj_t * b_more = ui_obj(g_album_actions, 386, 0, 48, 48);
        light_surface(b_more, LIGHT_SURFACE, 24);
        lv_obj_set_style_bg_color(b_more, lv_color_hex(LIGHT_SELECTED), LV_STATE_PRESSED);
        lv_obj_set_style_translate_y(b_more, 1, LV_STATE_PRESSED);
        lv_obj_add_flag(b_more, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_clear_flag(b_more, LV_OBJ_FLAG_GESTURE_BUBBLE);
        lv_obj_add_event_cb(b_more, album_action_cb, LV_EVENT_SHORT_CLICKED,
                            (void *) (intptr_t) 99);
        light_icon(b_more, "more_vert", 12, 12, 24);
    }

    g_album_rows = ui_obj(g_album_scroll, 0, 548, SHELF_W, 1);
    lv_obj_remove_style_all(g_album_rows);
    lv_obj_set_pos(g_album_rows, 0, 548);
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
    lv_obj_set_style_bg_color(g_album_back, lv_color_hex(LIGHT_SELECTED), LV_STATE_PRESSED);
    lv_obj_set_style_bg_opa(g_album_back, LV_OPA_COVER, LV_STATE_PRESSED);
    lv_obj_add_flag(g_album_back, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(g_album_back, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_add_event_cb(g_album_back, album_back_cb, LV_EVENT_SHORT_CLICKED, NULL);
    light_icon(g_album_back, "arrow_back", 12, 12, 24);

    g_album_fab = ui_obj(g_album_page, SHELF_W - 84, SHELF_H - 96, 64, 64);
    light_surface(g_album_fab, LIGHT_SURFACE, 32);
    lv_obj_set_style_shadow_width(g_album_fab, 18, 0);
    lv_obj_set_style_shadow_color(g_album_fab, lv_color_hex(LIGHT_INK), 0);
    lv_obj_set_style_shadow_opa(g_album_fab, 28, 0);
    lv_obj_set_style_shadow_ofs_y(g_album_fab, 4, 0);
    lv_obj_add_flag(g_album_fab, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_HIDDEN);
    lv_obj_clear_flag(g_album_fab, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_add_event_cb(g_album_fab, album_fab_event_cb, LV_EVENT_PRESSED, NULL);
    lv_obj_add_event_cb(g_album_fab, album_fab_event_cb, LV_EVENT_LONG_PRESSED, NULL);
    lv_obj_add_event_cb(g_album_fab, album_fab_event_cb, LV_EVENT_SHORT_CLICKED, NULL);
    g_album_fab_icon = light_icon(g_album_fab, "my_location", 20, 20, 24);
    g_album_fab_play = shelf_icon_create(g_album_fab, "pause_fill", 18, 18, 28);
    lv_obj_set_style_image_recolor(g_album_fab_play, lv_color_white(), 0);
    lv_obj_set_style_image_recolor_opa(g_album_fab_play, LV_OPA_COVER, 0);
    lv_obj_add_flag(g_album_fab_play, LV_OBJ_FLAG_HIDDEN);
    g_album_fab_in_view = false;
    g_album_fab_long_fired = false;
    g_col_scroll_tick = 0;
}

static void open_artist_albums_from_home(const char * artist)
{
    ensure_col_built();
    if (!g_col_page || g_home_transitioning) return;
    bool transition = home_begin_single_transition(g_home_scroll);
    browse.tab = NAV_ARTISTS;
    browse.folder = -1;
    for (int i = 0; i < NAV_COUNT; i++)
        lv_obj_set_style_bg_opa(browse.pills[i], i == NAV_ARTISTS ? LV_OPA_COVER : LV_OPA_TRANSP, 0);
    browse_menu_visible(false);
    if (g_list_page) lv_obj_add_flag(g_list_page, LV_OBJ_FLAG_HIDDEN);
    if (browse.page) lv_obj_add_flag(browse.page, LV_OBJ_FLAG_HIDDEN);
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
    col_index_dwell_cancel();
    col_locate_untuck_cancel();
    g_col_index_pending_slot = -1;
    g_col_index_dragging = false;
    g_col_last_render_mode = -1;
    if (g_col_art_timer) {
        lv_timer_delete(g_col_art_timer);
        g_col_art_timer = NULL;
    }
    if (g_col_search_timer) {
        lv_timer_delete(g_col_search_timer);
        g_col_search_timer = NULL;
    }
    g_col_search_focused = false;
    g_col_long_fired = false;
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
    g_col_search_clear = NULL;
    g_col_hist_bar = NULL;
    g_col_artist_actions = NULL;
    g_col_top_btn = NULL;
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
    g_col_locate_play = NULL;
    g_col_locate_shown = false;
    g_col_locate_in_view = false;
    g_col_locate_morph_t = 0;
    g_col_locate_long_fired = false;
    g_col_playing_disp_idx = -1;
    g_col_playing_year_y = -1;
    g_playing_cache_track = -2;
    g_playing_artist_count = 0;
    free(g_artists_cache);
    g_artists_cache = NULL;
    g_artists_cache_count = 0;
    g_artists_cache_track_count = -1;
    memset(g_col_year_labels, 0, sizeof(g_col_year_labels));
    col_year_rows_reset();
    g_lib_view = 0;
    memset(g_col_index_letters, 0, sizeof(g_col_index_letters));
    memset(g_col_cards, 0, sizeof(g_col_cards));
    memset(g_col_rows, 0, sizeof(g_col_rows));
    g_col_artist[0] = '\0';
    g_col_search_ignore = false;
    g_col_content_top = COL_HEADER_H - COL_SCROLL_Y;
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
        ensure_col_built();
        if (browse.page) lv_obj_add_flag(browse.page, LV_OBJ_FLAG_HIDDEN);
        lv_obj_add_flag(g_home_scroll, LV_OBJ_FLAG_HIDDEN);
        lv_obj_add_flag(g_home_appbar, LV_OBJ_FLAG_HIDDEN);
        if (tab == NAV_ARTISTS) col_open_artists();
        else col_open_library();
        if (g_home_nav_bar) lv_obj_set_y(g_home_nav_bar, HOME_NAV_Y);
        home_finish_tab_transition(old_tab, tab, transition);
        return;
    }
    if (tab == NAV_MUSIC) {
        if (browse.page) lv_obj_add_flag(browse.page, LV_OBJ_FLAG_HIDDEN);
        lv_obj_remove_flag(g_home_scroll, LV_OBJ_FLAG_HIDDEN);
        lv_obj_remove_flag(g_home_appbar, LV_OBJ_FLAG_HIDDEN);
        free(browse.items);
        browse.items = NULL;
        browse.count = 0;
        if (g_home_nav_bar) lv_obj_set_y(g_home_nav_bar, HOME_NAV_Y);
        home_finish_tab_transition(old_tab, tab, transition);
        return;
    }
    ensure_browse_built();
    lv_obj_add_flag(g_home_scroll, LV_OBJ_FLAG_HIDDEN);
    lv_obj_add_flag(g_home_appbar, LV_OBJ_FLAG_HIDDEN);
    lv_obj_remove_flag(browse.page, LV_OBJ_FLAG_HIDDEN);
    browse_compute_root();
    if (!browse.cur_dir[0] || strncmp(browse.cur_dir, browse.root_dir, strlen(browse.root_dir)) != 0)
        snprintf(browse.cur_dir, sizeof(browse.cur_dir), "%s", browse.root_dir);
    lv_textarea_set_placeholder_text(browse.search, TR("搜索文件夹或歌曲"));
    g_view = VIEW_SONGS;
    g_drill = 0;
    g_last_subtitle[0] = '\0';
    update_tabs();
    build_view_data();
    if (*lv_textarea_get_text(browse.search)) lv_textarea_set_text(browse.search, "");
    else browse_filter();
    if (browse.list && g_browse_scroll > 0) {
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
    /* Jump straight back to the top-level music root folder. */
    if (!browse_in_sub()) return;
    snprintf(browse.cur_dir, sizeof(browse.cur_dir), "%s", browse.root_dir);
    g_browse_scroll = 0;
    if (*lv_textarea_get_text(browse.search)) lv_textarea_set_text(browse.search, "");
    else browse_filter();
}

static void browse_collect_dir_tracks(const char * dir_path, int ** out_ids, int * out_count)
{
    *out_ids = NULL;
    *out_count = 0;
    if (!dir_path || !dir_path[0] || g_visible_songs <= 0) return;
    int * ids = (int *) malloc((size_t) g_visible_songs * sizeof(int));
    if (!ids) return;
    int n = 0;
    size_t dlen = strlen(dir_path);
    bool is_slash = (dlen == 1 && dir_path[0] == '/');
    for (int i = 0; i < g_visible_songs; i++) {
        int tid = g_visible_map[i];
        const char * p = g_tracks[tid].path;
        if (is_slash ? (p[0] == '/') : (strncmp(p, dir_path, dlen) == 0 && p[dlen] == '/'))
            ids[n++] = tid;
    }
    if (n == 0) { free(ids); return; }
    *out_ids = ids;
    *out_count = n;
}

static void browse_press_cb(lv_event_t * e)
{
    (void) e;
    browse.long_fired = false;
}

static void browse_long_cb(lv_event_t * e)
{
    lv_event_stop_bubbling(e);
    browse.long_fired = true;
    int index = browse.first + (int) (intptr_t) lv_event_get_user_data(e);
    if (index < 0 || index >= browse.count || !browse.items) return;
    const browse_item_t * it = &browse.items[index];
    if (it->kind == BROWSE_KIND_PARENT) return;
    if (it->kind == BROWSE_KIND_DIR) {
        int * ids = NULL;
        int n = 0;
        browse_collect_dir_tracks(it->path, &ids, &n);
        if (ids && n > 0) {
            char sub[64];
            snprintf(sub, sizeof(sub), TR("共 %d 首曲目"), n);
            action_sheet_open(it->name, sub, ids, n, NULL, NULL);
        }
        free(ids);
        return;
    }
    int tid = it->track_id;
    if (tid >= 0 && tid < g_track_count) {
        const shelf_audio_track_t * tr = &g_tracks[tid];
        const char * alb = tr->album[0] ? tr->album : NULL;
        const char * art = tr->artist[0] ? tr->artist : NULL;
        action_sheet_open(tr->title, art ? art : TR("曲目"), &tid, 1, alb, art);
    }
}

static void browse_click_cb(lv_event_t * e)
{
    if (browse.long_fired) {
        browse.long_fired = false;
        return;
    }
    int index = browse.first + (int) (intptr_t) lv_event_get_user_data(e);
    if (index < 0 || index >= browse.count || !browse.items) return;
    const browse_item_t * it = &browse.items[index];
    shelf_ime_hide();

    if (it->kind == BROWSE_KIND_PARENT) {
        if (!browse_in_sub()) return;
        char tmp[SHELF_AUDIO_PATH_LEN];
        snprintf(tmp, sizeof(tmp), "%s", browse.cur_dir);
        char * sl = strrchr(tmp, '/');
        if (!sl || sl == tmp) snprintf(tmp, sizeof(tmp), "/");
        else *sl = '\0';
        if (strlen(tmp) < strlen(browse.root_dir))
            snprintf(tmp, sizeof(tmp), "%s", browse.root_dir);
        snprintf(browse.cur_dir, sizeof(browse.cur_dir), "%s", tmp);
        g_browse_scroll = 0;
        if (*lv_textarea_get_text(browse.search)) lv_textarea_set_text(browse.search, "");
        else browse_filter();
        return;
    }

    if (it->kind == BROWSE_KIND_DIR) {
        snprintf(browse.cur_dir, sizeof(browse.cur_dir), "%s", it->path);
        g_browse_scroll = 0;
        if (*lv_textarea_get_text(browse.search)) lv_textarea_set_text(browse.search, "");
        else browse_filter();
        return;
    }

    /* Queue all direct tracks shown in this folder and start playback. */
    int * q = (int *) malloc((size_t) browse.count * sizeof(int));
    int qn = 0;
    for (int i = 0; q && i < browse.count; i++) {
        if (browse.items[i].kind == BROWSE_KIND_TRACK)
            q[qn++] = browse.items[i].track_id;
    }
    music_take_local_focus();
    if (q && qn > 0 && shelf_audio_write_queue(q, qn) == 0)
        shelf_audio_command("queue_load");
    free(q);
    shelf_audio_command("play %d", it->track_id);
}

static lv_obj_t * browse_label(lv_obj_t * parent, int x, int y, int w,
                                lv_font_t * font, uint32_t color)
{
    lv_obj_t * label = lv_label_create(parent);
    lv_label_set_text(label, "");
    lv_label_set_long_mode(label, LV_LABEL_LONG_MODE_DOTS);
    lv_obj_set_pos(label, x, y);
    lv_obj_set_size(label, w, 28);
    set_font(label, font);
    lv_obj_set_style_text_color(label, lv_color_hex(color), 0);
    return label;
}

static void browse_build(lv_obj_t * parent)
{
    browse.page = ui_obj(parent, 0, 0, SHELF_W, SHELF_H);
    light_page(browse.page);
    lv_obj_add_flag(browse.page, LV_OBJ_FLAG_HIDDEN);

    /* Full-height scrollable list so items glide smoothly beneath the floating
     * translucent-surround search bar, matching Artists & Library. */
    browse.list = ui_obj(browse.page, 0, 0, SHELF_W, SHELF_H);
    lv_obj_add_flag(browse.list, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_clear_flag(browse.list, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_set_scroll_dir(browse.list, LV_DIR_VER);
    lv_obj_set_scrollbar_mode(browse.list, LV_SCROLLBAR_MODE_OFF);
    lv_obj_set_scroll_blit(browse.list, true);
    browse.spacer = ui_obj(browse.list, 0, 0, 1, 0);

    for (int i = 0; i < BROWSE_ROWS; i++) {
        browse_slot_t * slot = &browse.rows[i];
        slot->row = ui_obj(browse.list, 22, 0, 436, BROWSE_ROW_H);
        light_surface(slot->row, LIGHT_SURFACE, 22);
        lv_obj_set_style_bg_color(slot->row, lv_color_hex(LIGHT_SELECTED), LV_STATE_PRESSED);
        lv_obj_add_flag(slot->row, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_HIDDEN);
        lv_obj_clear_flag(slot->row, LV_OBJ_FLAG_GESTURE_BUBBLE);
        lv_obj_add_event_cb(slot->row, browse_press_cb, LV_EVENT_PRESSED, NULL);
        lv_obj_add_event_cb(slot->row, browse_long_cb, LV_EVENT_LONG_PRESSED, (void *) (intptr_t) i);
        lv_obj_add_event_cb(slot->row, browse_click_cb, LV_EVENT_SHORT_CLICKED, (void *) (intptr_t) i);

        slot->ic_box = ui_obj(slot->row, 14, 16, 44, 44);
        lv_obj_clear_flag(slot->ic_box, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_set_style_bg_opa(slot->ic_box, LV_OPA_COVER, 0);
        lv_obj_set_style_radius(slot->ic_box, 14, 0);
        slot->ic_img = shelf_icon_create(slot->ic_box, "folder", 10, 10, 24);
        lv_obj_set_style_image_recolor_opa(slot->ic_img, LV_OPA_COVER, 0);

        slot->title = browse_label(slot->row, 70, 11, 300,
                                   g_font_24 ? g_font_24 : g_font_18, LIGHT_INK);
        lv_obj_set_height(slot->title, 30);
        slot->artist = browse_label(slot->row, 70, 44, 300, g_font_14, LIGHT_MUTED);
        lv_obj_set_height(slot->artist, 20);
        slot->time = browse_label(slot->row, 372, 26, 56, g_font_12, LIGHT_MUTED);
        lv_obj_set_style_text_align(slot->time, LV_TEXT_ALIGN_RIGHT, 0);
    }
    lv_obj_add_event_cb(browse.list, browse_scroll_cb, LV_EVENT_SCROLL, NULL);

    /* Collapsible floating title + search bar (transparent surroundings) */
    browse.title = light_title(browse.page, "", 77);
    lv_obj_set_size(browse.title, 424, 64);
    lv_label_set_long_mode(browse.title, LV_LABEL_LONG_MODE_DOTS);

    browse.search = light_search(browse.page, 166, "", 64, browse_search_cb);
    lv_obj_set_style_pad_left(browse.search, 24, 0);
    lv_obj_set_style_shadow_width(browse.search, 14, 0);
    lv_obj_set_style_shadow_color(browse.search, lv_color_hex(LIGHT_INK), 0);
    lv_obj_set_style_shadow_opa(browse.search, 26, 0);
    browse.search_icon = lv_obj_get_child(browse.page, lv_obj_get_child_count(browse.page) - 1);

    browse.menu_btn = ui_obj(browse.page, 26, 175, 48, 48);
    lv_obj_add_flag(browse.menu_btn, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(browse.menu_btn, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_add_event_cb(browse.menu_btn, browse_menu_cb, LV_EVENT_SHORT_CLICKED, NULL);
    browse.menu = light_icon(browse.menu_btn, "home", 12, 12, 24);
    lv_obj_add_flag(browse.menu_btn, LV_OBJ_FLAG_HIDDEN);

    browse.empty = browse_label(browse.page, 20, 376, 440, g_font_18, LIGHT_MUTED);
    lv_obj_set_style_text_align(browse.empty, LV_TEXT_ALIGN_CENTER, 0);
    browse.header_collapse = -1;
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
        lv_obj_clear_flag(item, LV_OBJ_FLAG_GESTURE_BUBBLE);
        lv_obj_set_ext_click_area(item, 6);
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
        lv_label_set_text(label, TR(nav_names[i]));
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
    g_token_tip = ui_obj(parent, 25, 524, 429, 148);
    light_surface(g_token_tip, LIGHT_SURFACE, 18);
    lv_obj_add_flag(g_token_tip, LV_OBJ_FLAG_HIDDEN);

    lv_obj_t * title = lv_label_create(g_token_tip);
    lv_label_set_text(title, TR("分词"));
    set_font(title, g_font_18 ? g_font_18 : g_font_14);
    lv_obj_set_style_text_color(title, lv_color_hex(LIGHT_INK), 0);
    lv_obj_set_pos(title, 16, 12);

    lv_obj_t * body = lv_label_create(g_token_tip);
    lv_label_set_text(body,
        TR("在设置 > 数据库里可以设置艺术家的分词符号，以便正确区分艺术家。"));
    set_font(body, g_font_14);
    lv_label_set_long_mode(body, LV_LABEL_LONG_MODE_WRAP);
    lv_obj_set_style_text_color(body, lv_color_hex(LIGHT_MUTED), 0);
    lv_obj_set_pos(body, 16, 40);
    lv_obj_set_size(body, 397, 54);

    lv_obj_t * btn_row = ui_obj(g_token_tip, 16, 102, 397, 34);
    lv_obj_set_flex_flow(btn_row, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(btn_row, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(btn_row, 10, 0);

    g_token_tip_go = lv_obj_create(btn_row);
    lv_obj_remove_style_all(g_token_tip_go);
    lv_obj_set_size(g_token_tip_go, LV_SIZE_CONTENT, 32);
    lv_obj_set_style_pad_left(g_token_tip_go, 14, 0);
    lv_obj_set_style_pad_right(g_token_tip_go, 14, 0);
    lv_obj_clear_flag(g_token_tip_go, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_add_flag(g_token_tip_go, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_bg_color(g_token_tip_go, lv_color_hex(LIGHT_SELECTED), 0);
    lv_obj_set_style_bg_opa(g_token_tip_go, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(g_token_tip_go, 16, 0);
    lv_obj_add_event_cb(g_token_tip_go, token_tip_go_cb, LV_EVENT_SHORT_CLICKED, NULL);
    lv_obj_t * go_label = lv_label_create(g_token_tip_go);
    lv_label_set_text(go_label, TR("去看看"));
    set_font(go_label, g_font_14);
    lv_obj_set_style_text_color(go_label, lv_color_hex(LIGHT_PRIMARY), 0);
    lv_obj_center(go_label);

    g_token_tip_hide = lv_obj_create(btn_row);
    lv_obj_remove_style_all(g_token_tip_hide);
    lv_obj_set_size(g_token_tip_hide, LV_SIZE_CONTENT, 32);
    lv_obj_set_style_pad_left(g_token_tip_hide, 12, 0);
    lv_obj_set_style_pad_right(g_token_tip_hide, 12, 0);
    lv_obj_clear_flag(g_token_tip_hide, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_add_flag(g_token_tip_hide, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(g_token_tip_hide, token_tip_hide_cb, LV_EVENT_SHORT_CLICKED, NULL);
    lv_obj_t * hide_label = lv_label_create(g_token_tip_hide);
    lv_label_set_text(hide_label, TR("不再显示"));
    set_font(hide_label, g_font_14);
    lv_obj_set_style_text_color(hide_label, lv_color_hex(LIGHT_MUTED), 0);
    lv_obj_center(hide_label);
}

static void token_tip_update_visibility(void)
{
    bool show = !token_tip_seen() && g_home_page &&
                !lv_obj_has_flag(g_home_page, LV_OBJ_FLAG_HIDDEN) &&
                g_col_page && !lv_obj_has_flag(g_col_page, LV_OBJ_FLAG_HIDDEN) &&
                g_col_mode == COL_MODE_ARTISTS;
    if (show) {
        ensure_token_tip_built();
        if (g_token_tip) lv_obj_remove_flag(g_token_tip, LV_OBJ_FLAG_HIDDEN);
    } else if (g_token_tip) {
        lv_obj_add_flag(g_token_tip, LV_OBJ_FLAG_HIDDEN);
    }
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

    g_artist_heading = home_light_heading(g_home_scroll, 26, 487, "最爱艺人");
    g_home_artists_row = home_light_hscroll(g_home_scroll, 26, 532, 408, 154);

    g_album_heading = home_light_heading(g_home_scroll, 26, 701, "最近播放");
    g_home_albums_row = home_light_hscroll(g_home_scroll, 26, 753, 454, 185);

    lv_obj_t * spacer = ui_obj(g_home_scroll, 0, 938, 1, 262);
    lv_obj_clear_flag(spacer, LV_OBJ_FLAG_CLICKABLE);

    load_recent();
    home_light_build_nav(g_home_page);
    home_light_build_appbar(g_home_page);
    g_home_appbar_shown = false;
    g_home_hero_cover_key[0] = '\0';
    lv_obj_scroll_to_y(g_home_scroll, 0, LV_ANIM_OFF);
    /* Sub-pages (col_build, browse_build, album_page_build, token_tip_build)
     * are built lazily on first tab switch so opening Music is instant. */
}

static void home_build_library_rows(void)
{
    if (!g_home_artists_row || !g_home_albums_row) return;
    cancel_art();
    lv_obj_clean(g_home_artists_row);
    lv_obj_clean(g_home_albums_row);
    g_home_album_count = 0;
    g_home_artist_count = 0;
    memset(g_home_artist_eq, 0, sizeof(g_home_artist_eq));
    memset(g_home_album_eq, 0, sizeof(g_home_album_eq));
    memset(g_home_artist_titles, 0, sizeof(g_home_artist_titles));
    memset(g_home_album_titles, 0, sizeof(g_home_album_titles));

    home_collect_cards();

    if (g_home_artist_count == 0) {
        lv_obj_t * l = lv_label_create(g_home_artists_row);
        lv_label_set_text(l, TR("这里将展示你播放最多的艺人。"));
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
        lv_obj_t * av = ui_obj(card, 0, 0, 128, 128);
        lv_obj_clear_flag(av, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_set_style_radius(av, 64, 0);
        lv_obj_set_style_bg_opa(av, LV_OPA_COVER, 0);
        art_requests[art_count++] = (art_request_t) {av, artist_tracks[i], 128, 128};
        lv_obj_t * glyph = lv_label_create(av);
        set_font(glyph, g_font_40 ? g_font_40 : g_font_30);
        lv_obj_set_style_text_color(glyph, lv_color_white(), 0);
        lv_obj_center(glyph);
        lv_obj_t * ph_icon = NULL;
        music_apply_placeholder(av, glyph, &ph_icon, 44, g_home_artist_names[i], 3);
        eq_bars_init(&g_home_artist_eq[i], card, 48, 92, 32, 24, 0xFFFFFF, LIGHT_PRIMARY, 232, 12);
        lv_obj_t * name = lv_label_create(card);
        g_home_artist_titles[i] = name;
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
        lv_label_set_text(l, TR("这里将展示你播放最多的专辑。"));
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
        lv_obj_t * cover = ui_obj(card, 0, 0, 156, 156);
        lv_obj_clear_flag(cover, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_set_style_radius(cover, 6, 0);
        lv_obj_set_style_bg_opa(cover, LV_OPA_COVER, 0);
        art_requests[art_count++] = (art_request_t) {cover, album_tracks[i], 128, 156};
        lv_obj_t * glyph = lv_label_create(cover);
        set_font(glyph, g_font_40 ? g_font_40 : g_font_30);
        lv_obj_set_style_text_color(glyph, lv_color_white(), 0);
        lv_obj_center(glyph);
        lv_obj_t * ph_icon = NULL;
        music_apply_placeholder(cover, glyph, &ph_icon, 52, caption, 1);
        eq_bars_init(&g_home_album_eq[i], card, 114, 124, 34, 24, 0xFFFFFF, LIGHT_PRIMARY, 232, 12);
        lv_obj_t * title = lv_label_create(card);
        g_home_album_titles[i] = title;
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
    home_refresh_playing_badges();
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
        if (bt_dac_should_show()) shelf_bt_dac_control(move_dir > 0 ? 1 : -1);
        else { music_take_local_focus(); maybe_restore_last_queue(); shelf_audio_command(move_dir > 0 ? "next" : "prev"); }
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
    np_ext_info_t ext;
    if (np_ext_get(&ext) != NP_EXT_NONE) {
        snprintf(text, sizeof(text), "%s - %s", ext.title, ext.artist);
    } else if (st && st->queue > 0) {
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
    np_ext_info_t ext;
    bool ext_np = (np_ext_get(&ext) != NP_EXT_NONE);
    if (g_home_hero_heading) {
        const char * heading = ext_np ? TR(ext.heading) :
                               TR((st && st->played) ? "正在播放" : "上一次播放");
        set_label_if_changed(g_home_hero_heading, g_home_hero_heading_cache,
                             sizeof(g_home_hero_heading_cache), heading);
    }
    if (!g_home_hero || !g_home_hero_title || !g_home_hero_artist) return;
    const char * title = TR("暂无播放");
    const char * artist = TR("轻触打开音乐");
    int id = -1;
    bool playing = false;
    if (ext_np) {
        title = ext.title;
        artist = ext.artist;
        id = -1 - (int) ext.kind;
        playing = ext.playing;
    } else if (have_track && st) {
        title = st->title[0] ? st->title : "未知曲目";
        if (st->track >= 0 && st->track < g_track_count && g_tracks) {
            const shelf_audio_track_t * t = &g_tracks[st->track];
            artist = t->artist[0] ? t->artist : "未知艺术家";
        } else {
            artist = "未知艺术家";
        }
        id = st->track;
        playing = id >= 0 && st->state == SHELF_AUDIO_PLAYING;
    } else {
        int qid = queue_fallback_track(st);
        if (qid >= 0) {
            const shelf_audio_track_t * t = &g_tracks[qid];
            title = t->title[0] ? t->title : "未知曲目";
            artist = t->artist[0] ? t->artist : "未知艺术家";
            id = qid;
            playing = false;
        }
    }
    if (id != g_home_current || playing != g_home_playing ||
        strcmp(title, g_home_title_cache) != 0 ||
        strcmp(artist, g_home_artist_cache) != 0) {
        snprintf(g_home_title_cache, sizeof(g_home_title_cache), "%s", title);
        snprintf(g_home_artist_cache, sizeof(g_home_artist_cache), "%s", artist);
        g_home_current = id;
        g_home_playing = playing;
        lv_label_set_text(g_home_hero_title, title);
        lv_label_set_text(g_home_hero_artist, artist);
        shelf_icon_set(g_home_hero_play_icon, playing ? "pause_fill" : "play_arrow_fill");
        shelf_icon_set(g_home_bar_play, playing ? "pause_fill" : "play_arrow");
        uint32_t c1 = name_color(title, 7);
        lv_obj_set_style_bg_color(g_home_hero, lv_color_hex(c1), 0);
        lv_obj_set_style_bg_grad_color(g_home_hero, lv_color_hex(mix_color(c1, 0x0B0D12, 65)), 0);
    }
    sync_all_favorite_visuals(st);
    sync_all_mode_visuals(effective_mode(st));

    if (g_home_hero_img) {
        char key[1024];
        key[0] = '\0';
        if (ext_np && ext.cover_path && ext.cover_path[0]) {
            snprintf(key, sizeof(key), "EXT%d|%s", (int) ext.kind, ext.cover_path);
        } else if (!ext_np && g_cover_valid) {
            snprintf(key, sizeof(key), "%u|%d|%s", g_cover_gen, g_cover_pixels_mode ? 1 : 0,
                     g_cover_pixels_mode ? g_cover_track : g_cover_path_src);
        }
        if (strcmp(key, g_home_hero_cover_key) != 0) {
            if (key[0]) {
                if (ext_np && ext.cover_path && ext.cover_path[0]) {
                    const lv_image_dsc_t * edsc = ext_cover_get_dsc(ext.cover_path);
                    if (edsc) {
                        lv_image_set_src(g_home_hero_img, edsc);
                    } else {
                        snprintf(g_home_hero_cover_src, sizeof(g_home_hero_cover_src),
                                 "S:%s", ext.cover_path);
                        lv_image_set_src(g_home_hero_img, g_home_hero_cover_src);
                    }
                } else if (g_cover_pixels_mode) {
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
        uint64_t dur = ext_np ? ext.dur_ms : (have_track && st ? st->duration_ms : 0);
        uint64_t pos = ext_np ? ext.pos_ms : (have_track && st ? st->position_ms : 0);
        int w = dur ? (int) ((pos * HOME_HERO_PROGRESS_W) / dur) : 0;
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
    queue_raise_if_open();
    shelf_log("music UI: home");
}

static void show_list_page(void)
{
    ensure_list_page_built();
    if (g_list_page) {
        update_tabs();
        build_view_data();
        lv_obj_remove_flag(g_list_page, LV_OBJ_FLAG_HIDDEN);
    }
    if (g_home_page) lv_obj_add_flag(g_home_page, LV_OBJ_FLAG_HIDDEN);
    if (g_wps_root) lv_obj_move_foreground(g_wps_root);
    queue_raise_if_open();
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

/* ---------------- Built-in WPS ("AriaOS 默认") ---------------- */

#define WPS_LYR_X      20
#define WPS_LYR_Y      92
#define WPS_LYR_W      440
#define WPS_LYR_H      692
#define WPS_LYR_FADE_H 60

/* Zero-offscreen-layer FadeEdge: instead of bitmap_mask_src (which allocates a
 * 1.22 MiB ARGB8888 layer and masks all 304,480 pixels every scroll frame), we
 * bake two 440x60 RGB565A8 strips directly from g_wps_bg_pixels with inverse
 * smoothstep alpha. Because LVGL's lv_color_16_16_mix_internal() short-circuits
 * `if (c1 == c2) return c1;` (unlike ARGB8888's truncating `>> 8` blend), all
 * background pixels stay bit-exact with zero seam while text fades smoothly! */
static void wps_rebuild_lyr_fades(void)
{
    if (!g_wps_lyr_fade_top || !g_wps_lyr_fade_bot) return;
    if (!g_wps_bg_pixels) {
        lv_image_set_src(g_wps_lyr_fade_top, NULL);
        lv_image_set_src(g_wps_lyr_fade_bot, NULL);
        lv_obj_add_flag(g_wps_lyr_fade_top, LV_OBJ_FLAG_HIDDEN);
        lv_obj_add_flag(g_wps_lyr_fade_bot, LV_OBJ_FLAG_HIDDEN);
        return;
    }
    const size_t rgb_bytes = (size_t) WPS_LYR_W * WPS_LYR_FADE_H * 2u;
    const size_t tot_bytes = (size_t) WPS_LYR_W * WPS_LYR_FADE_H * 3u;
    if (!g_wps_lyr_fade_top_px)
        g_wps_lyr_fade_top_px = (uint8_t *) malloc(tot_bytes);
    if (!g_wps_lyr_fade_bot_px)
        g_wps_lyr_fade_bot_px = (uint8_t *) malloc(tot_bytes);
    if (!g_wps_lyr_fade_top_px || !g_wps_lyr_fade_bot_px) return;

    lv_image_set_src(g_wps_lyr_fade_top, NULL);
    lv_image_set_src(g_wps_lyr_fade_bot, NULL);
    lv_image_cache_drop(&g_wps_lyr_fade_top_dsc);
    lv_image_cache_drop(&g_wps_lyr_fade_bot_dsc);

    uint16_t * top_rgb = (uint16_t *) g_wps_lyr_fade_top_px;
    uint8_t * top_a = g_wps_lyr_fade_top_px + rgb_bytes;
    uint16_t * bot_rgb = (uint16_t *) g_wps_lyr_fade_bot_px;
    uint8_t * bot_a = g_wps_lyr_fade_bot_px + rgb_bytes;

    int bot_y0 = WPS_LYR_Y + WPS_LYR_H - WPS_LYR_FADE_H;
    for (int y = 0; y < WPS_LYR_FADE_H; y++) {
        uint8_t ta;
        if (y < 4) {
            ta = 255;
        } else {
            float t = (float) (y - 4) / (float) (WPS_LYR_FADE_H - 4);
            float s = t * t * (3.0f - 2.0f * t);
            int iv = (int) ((1.0f - s) * 255.0f + 0.5f);
            ta = (uint8_t) (iv < 0 ? 0 : (iv > 255 ? 255 : iv));
        }
        uint8_t ba;
        if (y >= WPS_LYR_FADE_H - 4) {
            ba = 255;
        } else {
            float t = (float) y / (float) (WPS_LYR_FADE_H - 4);
            float s = t * t * (3.0f - 2.0f * t);
            int iv = (int) (s * 255.0f + 0.5f);
            ba = (uint8_t) (iv < 0 ? 0 : (iv > 255 ? 255 : iv));
        }
        memcpy(top_rgb + (size_t) y * WPS_LYR_W,
               g_wps_bg_pixels + (size_t) (WPS_LYR_Y + y) * SHELF_W + WPS_LYR_X,
               (size_t) WPS_LYR_W * 2u);
        memset(top_a + (size_t) y * WPS_LYR_W, ta, (size_t) WPS_LYR_W);

        memcpy(bot_rgb + (size_t) y * WPS_LYR_W,
               g_wps_bg_pixels + (size_t) (bot_y0 + y) * SHELF_W + WPS_LYR_X,
               (size_t) WPS_LYR_W * 2u);
        memset(bot_a + (size_t) y * WPS_LYR_W, ba, (size_t) WPS_LYR_W);
    }

    memset(&g_wps_lyr_fade_top_dsc, 0, sizeof(g_wps_lyr_fade_top_dsc));
    g_wps_lyr_fade_top_dsc.header.magic = LV_IMAGE_HEADER_MAGIC;
    g_wps_lyr_fade_top_dsc.header.cf = LV_COLOR_FORMAT_RGB565A8;
    g_wps_lyr_fade_top_dsc.header.w = WPS_LYR_W;
    g_wps_lyr_fade_top_dsc.header.h = WPS_LYR_FADE_H;
    g_wps_lyr_fade_top_dsc.header.stride = WPS_LYR_W * 2;
    g_wps_lyr_fade_top_dsc.data_size = (uint32_t) tot_bytes;
    g_wps_lyr_fade_top_dsc.data = g_wps_lyr_fade_top_px;
    lv_image_set_src(g_wps_lyr_fade_top, &g_wps_lyr_fade_top_dsc);

    memset(&g_wps_lyr_fade_bot_dsc, 0, sizeof(g_wps_lyr_fade_bot_dsc));
    g_wps_lyr_fade_bot_dsc.header.magic = LV_IMAGE_HEADER_MAGIC;
    g_wps_lyr_fade_bot_dsc.header.cf = LV_COLOR_FORMAT_RGB565A8;
    g_wps_lyr_fade_bot_dsc.header.w = WPS_LYR_W;
    g_wps_lyr_fade_bot_dsc.header.h = WPS_LYR_FADE_H;
    g_wps_lyr_fade_bot_dsc.header.stride = WPS_LYR_W * 2;
    g_wps_lyr_fade_bot_dsc.data_size = (uint32_t) tot_bytes;
    g_wps_lyr_fade_bot_dsc.data = g_wps_lyr_fade_bot_px;
    lv_image_set_src(g_wps_lyr_fade_bot, &g_wps_lyr_fade_bot_dsc);

    if (g_wps_morph_t > 440) {
        lv_obj_remove_flag(g_wps_lyr_fade_top, LV_OBJ_FLAG_HIDDEN);
        lv_obj_remove_flag(g_wps_lyr_fade_bot, LV_OBJ_FLAG_HIDDEN);
    } else {
        lv_obj_add_flag(g_wps_lyr_fade_top, LV_OBJ_FLAG_HIDDEN);
        lv_obj_add_flag(g_wps_lyr_fade_bot, LV_OBJ_FLAG_HIDDEN);
    }
}

static void wps_builtin_cleanup(void)
{
    if (g_wps_root) lv_anim_delete(g_wps_root, NULL);
    if (g_wps_lyr_fade_top) lv_image_set_src(g_wps_lyr_fade_top, NULL);
    if (g_wps_lyr_fade_bot) lv_image_set_src(g_wps_lyr_fade_bot, NULL);
    if (g_wps_lyr_view) {
        shelf_lyrics_view_destroy(g_wps_lyr_view);
        g_wps_lyr_view = NULL;
    }
    if (g_wps_lyr_fade_top_px) {
        lv_image_cache_drop(&g_wps_lyr_fade_top_dsc);
        free(g_wps_lyr_fade_top_px);
        g_wps_lyr_fade_top_px = NULL;
        memset(&g_wps_lyr_fade_top_dsc, 0, sizeof(g_wps_lyr_fade_top_dsc));
    }
    if (g_wps_lyr_fade_bot_px) {
        lv_image_cache_drop(&g_wps_lyr_fade_bot_dsc);
        free(g_wps_lyr_fade_bot_px);
        g_wps_lyr_fade_bot_px = NULL;
        memset(&g_wps_lyr_fade_bot_dsc, 0, sizeof(g_wps_lyr_fade_bot_dsc));
    }
    g_wps_lyr_fade_top = NULL;
    g_wps_lyr_fade_bot = NULL;
    if (g_wps_bg_img) lv_image_set_src(g_wps_bg_img, NULL);
    if (g_wps_bg_pixels) {
        lv_image_cache_drop(&g_wps_bg_dsc);
        free(g_wps_bg_pixels);
        g_wps_bg_pixels = NULL;
        memset(&g_wps_bg_dsc, 0, sizeof(g_wps_bg_dsc));
    }
    g_wps_bg_key[0] = '\0';
    g_wps_bg_img = NULL;
    g_wps_cover = NULL;
    g_wps_cover_img = NULL;
    g_wps_cover_art = NULL;
    g_wps_cover_art_label = NULL;
    g_wps_cover_art_emblem = NULL;
    g_wps_cover_title = NULL;
    g_wps_title = NULL;
    g_wps_q_badge = NULL;
    g_wps_q_lbl = NULL;
    g_wps_spec_lbl = NULL;
    g_wps_artist = NULL;
    g_wps_album = NULL;
    g_wps_mini_lyr_box = NULL;
    g_wps_mini_lyr_pri = NULL;
    g_wps_mini_lyr_sub = NULL;
    g_wps_controls_box = NULL;
    g_wps_slider = NULL;
    g_wps_slider_dragging = false;
    g_wps_dur_ms = 0;
    g_wps_mode_icon = NULL;
    g_wps_mode_badge = NULL;
    g_wps_fav_icon = NULL;
    g_wps_lyrics_panel = NULL;
    g_wps_play_icon = NULL;
    g_wps_progress_fill = NULL;
    g_wps_elapsed = NULL;
    g_wps_total = NULL;
    g_wps_back_btn = NULL;
    g_wps_down_btn = NULL;
    g_wps_queue_btn = NULL;
    g_wps_morph_t = 0;
    g_wps_animating = false;
    g_wps_has_real_cover = false;
    g_wps_cover_applied_key[0] = '\0';
}

static void wps_refresh_blur_bg(void)
{
    if (!g_wps_bg_img) return;
    np_ext_info_t ext;
    bool ext_np = (np_ext_get(&ext) != NP_EXT_NONE);
    if (!ext_np && g_cover_loading) {
        /* While the next track's cover is decoding asynchronously, hold the
         * existing blurred backdrop (or stay clean dark on cold open) instead
         * of flashing the green no-cover aurora! */
        return;
    }
    char key_buf[900];
    const char * key = "__local_aurora__";
    if (ext_np) {
        key = (ext.cover_path && ext.cover_path[0]) ? ext.cover_path : "__bt_aurora__";
    } else if (g_cover_valid && g_cover_track[0]) {
        /* Key blur backdrop by track path (not g_cover_gen), so sharpening from
         * L1 128px preview to 360px HD reuses the exact same Gaussian blur! */
        snprintf(key_buf, sizeof(key_buf), "LOC|%s", g_cover_track);
        key = key_buf;
    }
    if (strcmp(g_wps_bg_key, key) == 0) return;
    snprintf(g_wps_bg_key, sizeof(g_wps_bg_key), "%s", key);

    const lv_image_dsc_t * src_dsc = NULL;
    uint16_t * tmp_px = NULL;
    lv_image_dsc_t tmp_dsc;
    memset(&tmp_dsc, 0, sizeof(tmp_dsc));

    if (strcmp(key, "__bt_aurora__") != 0 && strcmp(key, "__local_aurora__") != 0) {
        if (ext_np) {
            const lv_image_dsc_t * edsc = ext_cover_get_dsc(ext.cover_path);
            if (edsc && edsc->data) src_dsc = edsc;
        } else if (g_cover_pixels_mode && g_cover_dsc.data) {
            src_dsc = &g_cover_dsc;
        }
        if (!src_dsc) {
            const char * path = ext_np ? ext.cover_path : g_cover_path_src;
            int pw = 0, ph = 0;
            if (path && path[0] && shelf_image_decode_fit(path, 160, 160, &tmp_px, &pw, &ph) && tmp_px) {
                tmp_dsc.header.magic = LV_IMAGE_HEADER_MAGIC;
                tmp_dsc.header.cf = LV_COLOR_FORMAT_RGB565;
                tmp_dsc.header.w = (uint32_t) pw;
                tmp_dsc.header.h = (uint32_t) ph;
                tmp_dsc.header.stride = (uint32_t) pw * 2;
                tmp_dsc.data_size = (uint32_t) pw * (uint32_t) ph * 2;
                tmp_dsc.data = (const uint8_t *) tmp_px;
                src_dsc = &tmp_dsc;
            }
        }
    }

    lv_image_set_src(g_wps_bg_img, NULL);
    lv_image_cache_drop(&g_wps_bg_dsc);
    if (!g_wps_bg_pixels)
        g_wps_bg_pixels = (uint16_t *) malloc(480u * 800u * 2u);
    bool ok = false;
    if (g_wps_bg_pixels) {
        if (src_dsc) ok = shelf_wps_make_blur_backdrop(src_dsc, g_wps_bg_pixels);
        else if (ext_np) ok = shelf_wps_make_aurora_backdrop(g_wps_bg_pixels);
        else ok = shelf_wps_make_green_aurora_backdrop(g_wps_bg_pixels);
    }
    free(tmp_px);
    if (ok) {
        memset(&g_wps_bg_dsc, 0, sizeof(g_wps_bg_dsc));
        g_wps_bg_dsc.header.magic = LV_IMAGE_HEADER_MAGIC;
        g_wps_bg_dsc.header.cf = LV_COLOR_FORMAT_RGB565;
        g_wps_bg_dsc.header.w = 480;
        g_wps_bg_dsc.header.h = 800;
        g_wps_bg_dsc.header.stride = 480 * 2;
        g_wps_bg_dsc.data_size = 480 * 800 * 2;
        g_wps_bg_dsc.data = (const uint8_t *) g_wps_bg_pixels;
        lv_image_set_src(g_wps_bg_img, &g_wps_bg_dsc);
        lv_obj_remove_flag(g_wps_bg_img, LV_OBJ_FLAG_HIDDEN);
        wps_rebuild_lyr_fades();
        return;
    }
    lv_obj_add_flag(g_wps_bg_img, LV_OBJ_FLAG_HIDDEN);
    if (g_wps_lyr_fade_top) lv_obj_add_flag(g_wps_lyr_fade_top, LV_OBJ_FLAG_HIDDEN);
    if (g_wps_lyr_fade_bot) lv_obj_add_flag(g_wps_lyr_fade_bot, LV_OBJ_FLAG_HIDDEN);
}

static void wps_apply_cover_placeholder(const char * title, bool has_real_cover)
{
    (void) title;
    g_wps_has_real_cover = has_real_cover;
    if (g_wps_cover) {
        lv_obj_set_style_shadow_opa(g_wps_cover,
            (has_real_cover && !g_wps_animating && g_wps_morph_t == 0) ? 105 : 0, 0);
    }
    if (g_wps_cover_art) lv_obj_add_flag(g_wps_cover_art, LV_OBJ_FLAG_HIDDEN);
    if (g_wps_cover_art_label) lv_obj_add_flag(g_wps_cover_art_label, LV_OBJ_FLAG_HIDDEN);
    if (g_wps_cover_art_emblem) lv_obj_add_flag(g_wps_cover_art_emblem, LV_OBJ_FLAG_HIDDEN);
}

static void wps_sync_cover(void)
{
    if (!g_wps_cover_img) return;
    const char * title = g_wps_title ? lv_label_get_text(g_wps_title) : "";
    np_ext_info_t ext;
    bool ext_np = (np_ext_get(&ext) != NP_EXT_NONE);
    if (!ext_np && g_cover_loading) {
        /* Wait for async cover decode before replacing current cover/backdrop. */
        return;
    }

    char key[640];
    if (ext_np) {
        if (ext.cover_path && ext.cover_path[0])
            snprintf(key, sizeof(key), "EXT|%s", ext.cover_path);
        else
            snprintf(key, sizeof(key), "EXT|NONE");
    } else if (g_cover_valid && g_cover_track[0]) {
        snprintf(key, sizeof(key), "LOC|%u|%d|%s", g_cover_gen, g_cover_pixels_mode ? 1 : 0,
                 g_cover_pixels_mode ? g_cover_track : g_cover_path_src);
    } else {
        snprintf(key, sizeof(key), "LOC|%u|NONE", g_cover_gen);
    }

    if (strcmp(key, g_wps_cover_applied_key) == 0) {
        wps_refresh_blur_bg();
        return;
    }
    snprintf(g_wps_cover_applied_key, sizeof(g_wps_cover_applied_key), "%s", key);

    if (ext_np) {
        if (ext.cover_path && ext.cover_path[0]) {
            const lv_image_dsc_t * edsc = ext_cover_get_dsc(ext.cover_path);
            if (edsc) {
                lv_image_set_src(g_wps_cover_img, edsc);
            } else {
                snprintf(g_wps_bt_art_src, sizeof(g_wps_bt_art_src), "S:%s", ext.cover_path);
                lv_image_set_src(g_wps_cover_img, g_wps_bt_art_src);
            }
            lv_image_set_inner_align(g_wps_cover_img, LV_IMAGE_ALIGN_COVER);
            lv_obj_clear_flag(g_wps_cover_img, LV_OBJ_FLAG_HIDDEN);
            wps_apply_cover_placeholder(title, true);
        } else {
            lv_image_set_src(g_wps_cover_img, NULL);
            lv_obj_add_flag(g_wps_cover_img, LV_OBJ_FLAG_HIDDEN);
            wps_apply_cover_placeholder(title, false);
        }
        wps_refresh_blur_bg();
        return;
    }
    if (g_cover_valid && g_cover_track[0]) {
        if (g_cover_pixels_mode) {
            lv_image_set_src(g_wps_cover_img, &g_cover_dsc);
        } else if (g_cover_path_src[0]) {
            char src[920];
            snprintf(src, sizeof(src), "S:%s", g_cover_path_src);
            lv_image_set_src(g_wps_cover_img, src);
        }
        lv_image_set_inner_align(g_wps_cover_img, LV_IMAGE_ALIGN_COVER);
        lv_obj_clear_flag(g_wps_cover_img, LV_OBJ_FLAG_HIDDEN);
        wps_apply_cover_placeholder(title, true);
    } else {
        lv_image_set_src(g_wps_cover_img, NULL);
        lv_obj_add_flag(g_wps_cover_img, LV_OBJ_FLAG_HIDDEN);
        wps_apply_cover_placeholder(title, false);
    }
    wps_refresh_blur_bg();
}

/* Smooth coherent morph between Cover View (t=0) and Fullscreen Lyrics View (t=1000).
 * Non-overlapping cross-fade (cover 0..440, lyrics 440..1000) + drop-shadow disabled
 * in-flight so LVGL never composites a 360x360 shadowed cover and the full-screen
 * A8-masked lyrics container on the same MIPS software frame. */
static void wps_apply_morph(int32_t t)
{
    if (!g_wps_root) return;
    if (t < 0) t = 0;
    if (t > 1000) t = 1000;
    g_wps_morph_t = t;

    lv_opa_t cover_opa = (lv_opa_t) (t < 440 ? (440 - t) * 255 / 440 : 0);
    lv_opa_t lyr_opa = (lv_opa_t) (t > 440 ? (t - 440) * 255 / 560 : 0);

    /* Album Cover: glides up and fades cleanly away; shadow only at rest (t==0). */
    if (g_wps_cover) {
        int cy = 86 - (42 * t) / 1000;
        lv_obj_set_y(g_wps_cover, cy);
        lv_obj_set_style_shadow_opa(g_wps_cover,
            (t == 0 && !g_wps_animating && g_wps_has_real_cover) ? 105 : 0, 0);
        lv_obj_set_style_opa(g_wps_cover, cover_opa, 0);
        if (cover_opa == 0) lv_obj_add_flag(g_wps_cover, LV_OBJ_FLAG_HIDDEN);
        else lv_obj_remove_flag(g_wps_cover, LV_OBJ_FLAG_HIDDEN);
    }

    /* Quality Badge: glides smoothly from (36, 496) up to header (72, 41) */
    int bw = g_wps_q_badge_w > 0 ? g_wps_q_badge_w : 56;
    if (g_wps_q_badge) {
        int qx = 36 + (72 - 36) * t / 1000;
        int qy = 496 + (41 - 496) * t / 1000;
        lv_obj_set_pos(g_wps_q_badge, qx, qy);
    }

    /* MusicName: glides smoothly from (36, 452) up to header right of badge and scales down */
    if (g_wps_title) {
        int tx0 = 36, ty0 = 452, tw0 = 408;
        int tx1 = 72 + bw + 12, ty1 = 38, tw1 = 480 - tx1 - 22;
        if (tw1 < 120) tw1 = 120;
        lv_obj_set_pos(g_wps_title,
                       tx0 + (tx1 - tx0) * t / 1000,
                       ty0 + (ty1 - ty0) * t / 1000);
        lv_obj_set_width(g_wps_title, tw0 + (tw1 - tw0) * t / 1000);
        set_font(g_wps_title, (t >= 520 && g_font_24) ? g_font_24 : (g_font_30 ? g_font_30 : g_font_24));
    }

    /* Cover-only metadata, lyric preview, bottom controls, queue btn fade out */
    lv_obj_t * cover_only[] = {
        g_wps_spec_lbl, g_wps_artist, g_wps_album,
        g_wps_mini_lyr_box, g_wps_controls_box, g_wps_queue_btn,
    };
    for (size_t i = 0; i < sizeof(cover_only) / sizeof(cover_only[0]); i++) {
        if (!cover_only[i]) continue;
        lv_obj_set_style_opa(cover_only[i], cover_opa, 0);
        if (cover_opa == 0) lv_obj_add_flag(cover_only[i], LV_OBJ_FLAG_HIDDEN);
        else lv_obj_remove_flag(cover_only[i], LV_OBJ_FLAG_HIDDEN);
    }

    /* Top-left arrow cross-fades: ← (dismiss) <-> ⌄ (return to cover) */
    if (g_wps_back_btn) {
        lv_obj_set_style_opa(g_wps_back_btn, cover_opa, 0);
        if (t >= 500) lv_obj_add_flag(g_wps_back_btn, LV_OBJ_FLAG_HIDDEN);
        else lv_obj_remove_flag(g_wps_back_btn, LV_OBJ_FLAG_HIDDEN);
    }
    if (g_wps_down_btn) {
        lv_obj_set_style_opa(g_wps_down_btn, lyr_opa, 0);
        if (t < 500) lv_obj_add_flag(g_wps_down_btn, LV_OBJ_FLAG_HIDDEN);
        else lv_obj_remove_flag(g_wps_down_btn, LV_OBJ_FLAG_HIDDEN);
    }

    /* Fullscreen lyrics view (zero offscreen layer; exact-backdrop FadeEdge strips on top) */
    lv_obj_t * lyr_obj = shelf_lyrics_view_obj(g_wps_lyr_view);
    int ly = 132 + (WPS_LYR_Y - 132) * t / 1000;
    if (lyr_obj) {
        lv_obj_set_y(lyr_obj, ly);
        lv_obj_set_style_opa(lyr_obj, lyr_opa, 0);
        if (lyr_opa == 0) lv_obj_add_flag(lyr_obj, LV_OBJ_FLAG_HIDDEN);
        else lv_obj_remove_flag(lyr_obj, LV_OBJ_FLAG_HIDDEN);
    }
    bool show_fades = (lyr_opa > 0 && g_wps_bg_pixels != NULL && g_wps_lyr_fade_top_px != NULL);
    if (g_wps_lyr_fade_top) {
        if (show_fades) lv_obj_remove_flag(g_wps_lyr_fade_top, LV_OBJ_FLAG_HIDDEN);
        else lv_obj_add_flag(g_wps_lyr_fade_top, LV_OBJ_FLAG_HIDDEN);
    }
    if (g_wps_lyr_fade_bot) {
        if (show_fades) lv_obj_remove_flag(g_wps_lyr_fade_bot, LV_OBJ_FLAG_HIDDEN);
        else lv_obj_add_flag(g_wps_lyr_fade_bot, LV_OBJ_FLAG_HIDDEN);
    }
}

static void wps_morph_anim_exec(void * var, int32_t v)
{
    (void) var;
    wps_apply_morph(v);
}

static void wps_morph_anim_done(lv_anim_t * a)
{
    (void) a;
    g_wps_animating = false;
    if (g_wps_cover && g_wps_morph_t == 0 && g_wps_has_real_cover)
        lv_obj_set_style_shadow_opa(g_wps_cover, 105, 0);
}

static void wps_set_lyrics_mode(bool lyrics, bool animate)
{
    if (!g_wps_root) return;
    if (lyrics && g_wps_xml_mode && g_wps_xml && !shelf_wps_xml_lyrics_enabled(g_wps_xml))
        return;
    g_wps_lyrics_mode = lyrics;
    music_sync_lyrics_keep_awake();
    if (g_wps_xml_mode && g_wps_xml) {
        shelf_wps_xml_set_lyrics(g_wps_xml, lyrics, animate);
        return;
    }
    if (lyrics && g_wps_lyr_view)
        shelf_lyrics_view_recenter(g_wps_lyr_view, false);

    lv_anim_delete(g_wps_root, wps_morph_anim_exec);
    int32_t target = lyrics ? 1000 : 0;
    if (!animate) {
        g_wps_animating = false;
        wps_apply_morph(target);
        return;
    }
    g_wps_animating = true;
    lv_anim_t a;
    lv_anim_init(&a);
    lv_anim_set_var(&a, g_wps_root);
    lv_anim_set_values(&a, g_wps_morph_t, target);
    lv_anim_set_duration(&a, 280);
    lv_anim_set_path_cb(&a, lv_anim_path_ease_out);
    lv_anim_set_exec_cb(&a, wps_morph_anim_exec);
    lv_anim_set_completed_cb(&a, wps_morph_anim_done);
    lv_anim_start(&a);
}

static void wps_cover_clicked_cb(lv_event_t * e)
{
    lv_event_stop_bubbling(e);
    wps_set_lyrics_mode(true, true);
}

static void wps_down_clicked_cb(lv_event_t * e)
{
    lv_event_stop_bubbling(e);
    wps_set_lyrics_mode(false, true);
}

static uint64_t wps_effective_pos_ms(uint64_t raw_pos, int track_id)
{
    if (!g_wps_seek_lock) return raw_pos;
    if (track_id >= 0 && g_wps_seek_track_id >= 0 && track_id != g_wps_seek_track_id) {
        g_wps_seek_lock = false;
        return raw_pos;
    }
    uint32_t el = lv_tick_elaps(g_wps_seek_start_tick);
    if (el >= 1500u) {
        g_wps_seek_lock = false;
        return raw_pos;
    }
    uint64_t diff = raw_pos > g_wps_seek_target_ms ? (raw_pos - g_wps_seek_target_ms)
                                                   : (g_wps_seek_target_ms - raw_pos);
    if (diff <= 1500u) {
        g_wps_seek_lock = false;
        return raw_pos;
    }
    return g_wps_seek_target_ms;
}

static void wps_commit_seek(uint64_t ms)
{
    np_ext_info_t ext;
    np_ext_kind_t ek = np_ext_get(&ext);
    if (ek == NP_EXT_MEDIA) {
        if (!ext.can_seek) return;
        shelf_media_seek_ms(ms);
    } else if (ek == NP_EXT_DLNA) {
        if (!ext.can_seek) return;
        shelf_dlna_seek_ms(ms);
    } else if (ek != NP_EXT_NONE) {
        return;
    } else {
        shelf_audio_command("seek %llu", (unsigned long long) ms);
    }

    if (g_wps_dur_ms > 0 && ms > g_wps_dur_ms) ms = g_wps_dur_ms;
    g_wps_seek_lock = true;
    g_wps_seek_target_ms = ms;
    g_wps_seek_start_tick = lv_tick_get();
    g_wps_seek_track_id = (ek == NP_EXT_NONE) ? g_playing_track : -1;

    /* Immediately reflect seek target in slider, elapsed time, and lyrics (0ms visual latency). */
    if (g_wps_slider && g_wps_dur_ms > 0)
        lv_slider_set_value(g_wps_slider, (int32_t) (ms * 1000ull / g_wps_dur_ms), LV_ANIM_OFF);
    if (g_wps_elapsed) {
        char b[32];
        shelf_audio_format_time(ms, b, sizeof(b));
        lv_label_set_text(g_wps_elapsed, b);
    }
    const shelf_lyrics_t * lyr = (ek == NP_EXT_MEDIA && g_media_lyrics.count > 0)
        ? &g_media_lyrics
        : ((ek == NP_EXT_NONE && g_lyrics_track_key[0] != '\0') ? &g_lyrics : NULL);
    if (g_wps_lyr_view && lyr && lyr->count > 0)
        shelf_lyrics_view_update_pos(g_wps_lyr_view, lyr, ms, true);
    if (g_wps_mini_lyr_pri && g_wps_mini_lyr_sub && lyr && lyr->count > 0) {
        int idx = lyr->synced ? shelf_lyrics_line_at(lyr, ms) : 0;
        if (idx < 0) {
            lv_label_set_text(g_wps_mini_lyr_pri, "");
            lv_obj_add_flag(g_wps_mini_lyr_sub, LV_OBJ_FLAG_HIDDEN);
        } else {
            if (idx >= lyr->count) idx = lyr->count - 1;
            const shelf_lyric_line_t * ln = &lyr->lines[idx];
            const char * pri = (ln->sub_count > 0 && ln->sub[0]) ? ln->sub[0] : (ln->text ? ln->text : "");
            const char * sub = (ln->sub_count >= 2 && ln->sub[1]) ? ln->sub[1] : "";
            lv_label_set_text(g_wps_mini_lyr_pri, pri);
            lv_label_set_text(g_wps_mini_lyr_sub, sub);
            if (sub[0]) lv_obj_remove_flag(g_wps_mini_lyr_sub, LV_OBJ_FLAG_HIDDEN);
            else lv_obj_add_flag(g_wps_mini_lyr_sub, LV_OBJ_FLAG_HIDDEN);
        }
    }
}

static void wps_slider_cb(lv_event_t * e)
{
    lv_event_code_t code = lv_event_get_code(e);
    np_ext_info_t ext;
    np_ext_kind_t ek = np_ext_get(&ext);
    if ((ek != NP_EXT_NONE && !ext.can_seek) || g_wps_dur_ms == 0) {
        g_wps_slider_dragging = false;
        return;
    }
    if (code == LV_EVENT_PRESSED) {
        g_wps_slider_dragging = true;
    } else if (code == LV_EVENT_VALUE_CHANGED && g_wps_slider_dragging && g_wps_elapsed) {
        int32_t v = lv_slider_get_value(g_wps_slider);
        uint64_t ms = g_wps_dur_ms * (uint64_t) v / 1000ull;
        char b[32];
        shelf_audio_format_time(ms, b, sizeof(b));
        lv_label_set_text(g_wps_elapsed, b);
    } else if (code == LV_EVENT_RELEASED || code == LV_EVENT_PRESS_LOST) {
        if (g_wps_slider_dragging && code == LV_EVENT_RELEASED) {
            int32_t v = lv_slider_get_value(g_wps_slider);
            uint64_t ms = g_wps_dur_ms * (uint64_t) v / 1000ull;
            wps_commit_seek(ms);
        }
        g_wps_slider_dragging = false;
    }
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
    wps_commit_seek(ms);
}

static void wps_xml_order_cb(void * user)
{
    (void) user;
    mode_clicked_cb(NULL);
}

static void wps_xml_favorite_cb(void * user)
{
    (void) user;
    toggle_current_favorite_cb(NULL);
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
    .favorite = wps_xml_favorite_cb,
    .more = wps_xml_more_cb,
    .dismiss = wps_xml_dismiss_cb,
    .user = NULL,
};

static void wps_gesture_cb(lv_event_t * e)
{
    if (g_wps_lyrics_mode) return; /* Do not steal swipes inside fullscreen lyrics */
    lv_indev_t * indev = lv_event_get_indev(e);
    if (!indev) return;
    lv_dir_t dir = lv_indev_get_gesture_dir(indev);
    if (dir == LV_DIR_LEFT) {
        np_ext_kind_t ek = np_ext_get(NULL);
        if (ek == NP_EXT_MEDIA) { shelf_media_next(); return; }
        if (ek == NP_EXT_AIRPLAY || ek == NP_EXT_DLNA) return;
        if (ek == NP_EXT_BT_DAC) shelf_bt_dac_control(1);
        else { music_take_local_focus(); maybe_restore_last_queue(); shelf_audio_command("next"); }
    } else if (dir == LV_DIR_RIGHT) {
        np_ext_kind_t ek = np_ext_get(NULL);
        if (ek == NP_EXT_MEDIA) { shelf_media_prev(); return; }
        if (ek == NP_EXT_AIRPLAY || ek == NP_EXT_DLNA) return;
        if (ek == NP_EXT_BT_DAC) shelf_bt_dac_control(-1);
        else { music_take_local_focus(); maybe_restore_last_queue(); shelf_audio_command("prev"); }
    }
}

static int g_wps_ov_home_x0;
static int g_wps_ov_home_y0;
static bool g_wps_ov_home_fired;

static void wps_overlay_home_cb(lv_event_t * e)
{
    lv_event_code_t code = lv_event_get_code(e);
    lv_indev_t * indev = lv_event_get_indev(e);
    if (!indev) return;
    if (code == LV_EVENT_PRESSED) {
        lv_point_t p;
        lv_indev_get_point(indev, &p);
        g_wps_ov_home_x0 = p.x;
        g_wps_ov_home_y0 = p.y;
        g_wps_ov_home_fired = false;
    } else if (code == LV_EVENT_PRESSING) {
        if (g_wps_ov_home_fired) return;
        lv_point_t p;
        lv_indev_get_point(indev, &p);
        int dy = p.y - g_wps_ov_home_y0;
        int dx = p.x - g_wps_ov_home_x0;
        if (dy <= -28 && -dy > abs(dx)) {
            g_wps_ov_home_fired = true;
            close_wps();
        }
    } else if (code == LV_EVENT_GESTURE) {
        if (g_wps_ov_home_fired) return;
        if (lv_indev_get_gesture_dir(indev) == LV_DIR_TOP) {
            g_wps_ov_home_fired = true;
            close_wps();
        }
    } else if (code == LV_EVENT_RELEASED || code == LV_EVENT_PRESS_LOST) {
        g_wps_ov_home_fired = false;
    }
}

static void wps_close_cb(lv_event_t * e)
{
    lv_event_stop_bubbling(e);
    close_wps();
}

typedef struct {
    const char * txt;
    uint32_t dark_fg;
    uint32_t light_fg;
    uint32_t light_bg;
    uint32_t light_bd;
    bool filled;
} wps_quality_spec_t;

static wps_quality_spec_t wps_quality_spec(uint32_t tier, const np_ext_info_t * ext)
{
    wps_quality_spec_t q = { "STD", 0xD0CCD8, 0x787482, 0xECEAF0, 0xC5C0D0, false };
    if (ext && ext->kind != NP_EXT_NONE) {
        q.txt = ext->badge_text ? ext->badge_text : "WIRELESS";
        q.dark_fg = ext->badge_color ? ext->badge_color : 0xB8A6F8;
        q.light_fg = q.dark_fg;
        q.light_bg = 0xEFE8FA;
        q.light_bd = q.dark_fg;
        q.filled = (ext->kind == NP_EXT_MEDIA);
        return q;
    }
    switch (tier) {
    case COL_Q_HIRES:
        q.txt = "Hi-Res";   q.dark_fg = 0xF0C65A;
        q.light_fg = 0xB8860B; q.light_bg = 0xFDF3D7; q.light_bd = 0xD4AF37; break;
    case COL_Q_SQ:
        q.txt = "SQ";       q.dark_fg = 0xCBB7FF;
        q.light_fg = 0x6750A4; q.light_bg = 0xEFE8FA; q.light_bd = 0x9A82DB; break;
    case COL_Q_OPUS_HQP:
        q.txt = "OPUS HQ+"; q.dark_fg = 0x5AD2C5;
        q.light_fg = 0x00796B; q.light_bg = 0xE0F2F1; q.light_bd = 0x26A69A; break;
    case COL_Q_OPUS_HQ:
        q.txt = "OPUS HQ";  q.dark_fg = 0x6EC6FF;
        q.light_fg = 0x0277BD; q.light_bg = 0xE1F5FE; q.light_bd = 0x29B6F6; break;
    case COL_Q_HQ:
        q.txt = "HQ";       q.dark_fg = 0xFFB86C;
        q.light_fg = 0xD86A14; q.light_bg = 0xFEF0E1; q.light_bd = 0xF39C4F; break;
    case COL_Q_STD:
    default:
        break;
    }
    return q;
}

static int wps_apply_dark_quality_badge(lv_obj_t * pill, lv_obj_t * lbl, uint32_t tier,
                                        const np_ext_info_t * ext)
{
    if (!pill || !lbl) return 56;
    wps_quality_spec_t q = wps_quality_spec(tier, ext);
    const char * txt = q.txt;
    uint32_t fg = q.dark_fg;
    lv_label_set_text(lbl, txt);
    bool filled_brand = q.filled;
    lv_obj_set_style_text_color(lbl, lv_color_hex(filled_brand ? 0xFFFFFF : fg), 0);
    lv_obj_set_style_border_color(pill, lv_color_hex(fg), 0);
    lv_obj_set_style_bg_color(pill, lv_color_hex(fg), 0);
    lv_obj_set_style_bg_opa(pill, filled_brand ? 215 : 28, 0);
    int w = 0;
    const lv_font_t * f = lv_obj_get_style_text_font(lbl, LV_PART_MAIN);
    if (f) {
        lv_point_t pt;
        lv_text_get_size(&pt, txt, f, 0, 0, LV_COORD_MAX, LV_TEXT_FLAG_NONE);
        w = (int) pt.x + 16;
    } else {
        w = (int) strlen(txt) * 8 + 14;
    }
    if (w < 38) w = 38;
    lv_obj_set_width(pill, w);
    lv_obj_center(lbl);
    return w;
}

static lv_obj_t * wps_host_parent(void)
{
    return g_wps_overlay_mode ? g_wps_overlay_host : g_parent_page;
}

static void wps_build(void)
{
    if (g_wps_root) return;
    lv_obj_t * host = wps_host_parent();
    if (!host) return;
    const char * xml_sel = shelf_wps_xml_selected();
    if (xml_sel && xml_sel[0]) {
        g_wps_xml = shelf_wps_xml_create(host, xml_sel, &g_wps_xml_ops);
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
    g_wps_lyrics_active = -2;
    g_wps_lyrics_track_key[0] = '\0';
    g_wps_bg_key[0] = '\0';
    g_wps_morph_t = 0;

    g_wps_root = ui_obj(host, 0, 0, SHELF_W, SHELF_H);
    lv_obj_add_flag(g_wps_root, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(g_wps_root, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_set_style_bg_color(g_wps_root, lv_color_hex(0x28213B), 0);
    lv_obj_set_style_bg_grad_color(g_wps_root, lv_color_hex(0x0E0B18), 0);
    lv_obj_set_style_bg_grad_dir(g_wps_root, LV_GRAD_DIR_VER, 0);
    lv_obj_set_style_bg_opa(g_wps_root, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(g_wps_root, 0, 0);
    lv_obj_add_event_cb(g_wps_root, wps_gesture_cb, LV_EVENT_GESTURE, NULL);

    /* Fullscreen Gaussian-blurred album art backdrop (like Image 3). */
    g_wps_bg_img = lv_image_create(g_wps_root);
    lv_obj_set_pos(g_wps_bg_img, 0, 0);
    lv_obj_set_size(g_wps_bg_img, SHELF_W, SHELF_H);
    lv_obj_clear_flag(g_wps_bg_img, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_flag(g_wps_bg_img, LV_OBJ_FLAG_HIDDEN);

    /* Top-left Back arrow (Cover View -> dismiss WPS) */
    g_wps_back_btn = ui_obj(g_wps_root, 16, 28, 48, 48);
    lv_obj_add_flag(g_wps_back_btn, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(g_wps_back_btn, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_set_ext_click_area(g_wps_back_btn, 10);
    lv_obj_set_style_bg_color(g_wps_back_btn, lv_color_white(), 0);
    lv_obj_set_style_bg_opa(g_wps_back_btn, 0, 0);
    lv_obj_set_style_bg_opa(g_wps_back_btn, 28, LV_PART_MAIN | LV_STATE_PRESSED);
    lv_obj_set_style_radius(g_wps_back_btn, 24, 0);
    lv_obj_add_event_cb(g_wps_back_btn, wps_close_cb, LV_EVENT_SHORT_CLICKED, NULL);
    lv_obj_t * bic = shelf_icon_create(g_wps_back_btn, "arrow_back", 11, 11, 26);
    lv_obj_set_style_image_recolor(bic, lv_color_white(), 0);
    lv_obj_set_style_image_recolor_opa(bic, LV_OPA_COVER, 0);

    /* Top-left Down chevron (Fullscreen Lyrics View -> morph back to Cover View) */
    g_wps_down_btn = ui_obj(g_wps_root, 16, 28, 48, 48);
    lv_obj_add_flag(g_wps_down_btn, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_HIDDEN);
    lv_obj_clear_flag(g_wps_down_btn, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_set_ext_click_area(g_wps_down_btn, 12);
    lv_obj_set_style_bg_color(g_wps_down_btn, lv_color_white(), 0);
    lv_obj_set_style_bg_opa(g_wps_down_btn, 0, 0);
    lv_obj_set_style_bg_opa(g_wps_down_btn, 28, LV_PART_MAIN | LV_STATE_PRESSED);
    lv_obj_set_style_radius(g_wps_down_btn, 24, 0);
    lv_obj_add_event_cb(g_wps_down_btn, wps_down_clicked_cb, LV_EVENT_SHORT_CLICKED, NULL);
    lv_obj_t * dic = shelf_icon_create(g_wps_down_btn, "expand_more", 10, 10, 28);
    lv_obj_set_style_image_recolor(dic, lv_color_white(), 0);
    lv_obj_set_style_image_recolor_opa(dic, LV_OPA_COVER, 0);

    /* Top-right Queue button (Cover View) */
    g_wps_queue_btn = ui_obj(g_wps_root, 416, 28, 48, 48);
    lv_obj_add_flag(g_wps_queue_btn, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(g_wps_queue_btn, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_set_ext_click_area(g_wps_queue_btn, 10);
    lv_obj_set_style_bg_color(g_wps_queue_btn, lv_color_white(), 0);
    lv_obj_set_style_bg_opa(g_wps_queue_btn, 0, 0);
    lv_obj_set_style_bg_opa(g_wps_queue_btn, 28, LV_PART_MAIN | LV_STATE_PRESSED);
    lv_obj_set_style_radius(g_wps_queue_btn, 24, 0);
    lv_obj_add_event_cb(g_wps_queue_btn, queue_open_cb, LV_EVENT_SHORT_CLICKED, NULL);
    lv_obj_t * qic = shelf_icon_create(g_wps_queue_btn, "queue_music", 12, 12, 24);
    lv_obj_set_style_image_recolor(qic, lv_color_white(), 0);
    lv_obj_set_style_image_recolor_opa(qic, 220, 0);

    /* Large rounded square Album Cover (tap -> Fullscreen Lyrics) */
    g_wps_cover = ui_obj(g_wps_root, 66, 86, 348, 348);
    lv_obj_add_flag(g_wps_cover, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(g_wps_cover, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_set_style_radius(g_wps_cover, 24, 0);
    lv_obj_set_style_clip_corner(g_wps_cover, true, 0);
    lv_obj_set_style_bg_opa(g_wps_cover, LV_OPA_TRANSP, 0);
    lv_obj_set_style_shadow_width(g_wps_cover, 28, 0);
    lv_obj_set_style_shadow_color(g_wps_cover, lv_color_hex(0x06040C), 0);
    lv_obj_set_style_shadow_opa(g_wps_cover, 105, 0);
    lv_obj_set_style_shadow_ofs_y(g_wps_cover, 10, 0);
    lv_obj_add_event_cb(g_wps_cover, wps_cover_clicked_cb, LV_EVENT_SHORT_CLICKED, NULL);

    g_wps_cover_art = ui_obj(g_wps_cover, 0, 0, 348, 348);
    lv_obj_clear_flag(g_wps_cover_art, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_radius(g_wps_cover_art, 24, 0);
    lv_obj_set_style_bg_color(g_wps_cover_art, lv_color_hex(0x5B4B8A), 0);
    lv_obj_set_style_bg_grad_color(g_wps_cover_art, lv_color_hex(0x1E1833), 0);
    lv_obj_set_style_bg_grad_dir(g_wps_cover_art, LV_GRAD_DIR_VER, 0);
    lv_obj_set_style_bg_opa(g_wps_cover_art, LV_OPA_COVER, 0);
    g_wps_cover_art_label = lv_label_create(g_wps_cover_art);
    lv_label_set_text(g_wps_cover_art_label, "♪");
    set_font(g_wps_cover_art_label, g_font_72 ? g_font_72 : (g_font_48 ? g_font_48 : g_font_30));
    lv_obj_set_style_text_color(g_wps_cover_art_label, lv_color_white(), 0);
    lv_obj_center(g_wps_cover_art_label);

    /* High-res crisp vector emblem for GRAY_MINIMAL default cover (no blurry upscaling) */
    g_wps_cover_art_emblem = ui_obj(g_wps_cover_art, 0, 0, 184, 184);
    lv_obj_clear_flag(g_wps_cover_art_emblem, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_radius(g_wps_cover_art_emblem, 92, 0);
    lv_obj_set_style_bg_color(g_wps_cover_art_emblem, lv_color_hex(0xE1DDEB), 0);
    lv_obj_set_style_bg_opa(g_wps_cover_art_emblem, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(g_wps_cover_art_emblem, 2, 0);
    lv_obj_set_style_border_color(g_wps_cover_art_emblem, lv_color_hex(0xCFC9DF), 0);
    lv_obj_set_style_border_opa(g_wps_cover_art_emblem, 210, 0);
    lv_obj_center(g_wps_cover_art_emblem);
    lv_obj_t * inner_disc = ui_obj(g_wps_cover_art_emblem, 0, 0, 114, 114);
    lv_obj_clear_flag(inner_disc, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_radius(inner_disc, 57, 0);
    lv_obj_set_style_bg_color(inner_disc, lv_color_hex(0xF5F3FA), 0);
    lv_obj_set_style_bg_opa(inner_disc, LV_OPA_COVER, 0);
    lv_obj_set_style_shadow_width(inner_disc, 14, 0);
    lv_obj_set_style_shadow_color(inner_disc, lv_color_hex(0xABA4BF), 0);
    lv_obj_set_style_shadow_opa(inner_disc, 60, 0);
    lv_obj_center(inner_disc);
    lv_obj_t * em_ic = shelf_icon_create(inner_disc, "music_note", 0, 0, 48);
    lv_obj_clear_flag(em_ic, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_image_recolor(em_ic, lv_color_hex(0x8D869E), 0);
    lv_obj_set_style_image_recolor_opa(em_ic, LV_OPA_COVER, 0);
    lv_obj_center(em_ic);
    lv_obj_add_flag(g_wps_cover_art_emblem, LV_OBJ_FLAG_HIDDEN);

    g_wps_cover_img = lv_image_create(g_wps_cover);
    lv_obj_set_pos(g_wps_cover_img, 0, 0);
    lv_obj_set_size(g_wps_cover_img, 348, 348);
    lv_image_set_inner_align(g_wps_cover_img, LV_IMAGE_ALIGN_COVER);
    lv_obj_clear_flag(g_wps_cover_img, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_flag(g_wps_cover_img, LV_OBJ_FLAG_HIDDEN);

    /* Bold Left-aligned MusicName (morphs smoothly up to top header in Lyrics View) */
    g_wps_title = lv_label_create(g_wps_root);
    lv_label_set_text(g_wps_title, "未播放");
    set_font(g_wps_title, g_font_30 ? g_font_30 : g_font_24);
    lv_label_set_long_mode(g_wps_title, LV_LABEL_LONG_MODE_SCROLL_CIRCULAR);
    lv_obj_set_style_text_color(g_wps_title, lv_color_white(), 0);
    lv_obj_set_style_text_align(g_wps_title, LV_TEXT_ALIGN_LEFT, 0);
    lv_obj_set_pos(g_wps_title, 36, 452);
    lv_obj_set_width(g_wps_title, 408);

    /* Quality Badge pill (morphs smoothly up beside ⌄ in Lyrics View) */
    g_wps_q_badge = ui_obj(g_wps_root, 36, 496, 56, 22);
    lv_obj_clear_flag(g_wps_q_badge, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_radius(g_wps_q_badge, 6, 0);
    lv_obj_set_style_border_width(g_wps_q_badge, 1, 0);
    lv_obj_set_style_border_opa(g_wps_q_badge, 230, 0);
    g_wps_q_lbl = lv_label_create(g_wps_q_badge);
    lv_label_set_text(g_wps_q_lbl, "SQ");
    set_font(g_wps_q_lbl, g_font_12);
    lv_obj_center(g_wps_q_lbl);

    /* Format Spec right beside Quality Badge (e.g. FLAC 24Bit 96kHz) */
    g_wps_spec_lbl = lv_label_create(g_wps_root);
    lv_label_set_text(g_wps_spec_lbl, "");
    set_font(g_wps_spec_lbl, g_font_14 ? g_font_14 : g_font_12);
    lv_label_set_long_mode(g_wps_spec_lbl, LV_LABEL_LONG_MODE_DOTS);
    lv_obj_set_style_text_color(g_wps_spec_lbl, lv_color_white(), 0);
    lv_obj_set_style_text_opa(g_wps_spec_lbl, 200, 0);
    lv_obj_set_pos(g_wps_spec_lbl, 104, 498);
    lv_obj_set_width(g_wps_spec_lbl, 340);

    /* Artist & Album (Left-aligned, matching Image 1) */
    g_wps_artist = lv_label_create(g_wps_root);
    lv_label_set_text(g_wps_artist, "Shelf 音乐");
    set_font(g_wps_artist, g_font_18 ? g_font_18 : g_font_14);
    lv_label_set_long_mode(g_wps_artist, LV_LABEL_LONG_MODE_DOTS);
    lv_obj_set_style_text_color(g_wps_artist, lv_color_white(), 0);
    lv_obj_set_style_text_opa(g_wps_artist, 235, 0);
    lv_obj_set_pos(g_wps_artist, 36, 526);
    lv_obj_set_size(g_wps_artist, 408, 26);

    g_wps_album = lv_label_create(g_wps_root);
    lv_label_set_text(g_wps_album, "");
    set_font(g_wps_album, g_font_14 ? g_font_14 : g_font_12);
    lv_label_set_long_mode(g_wps_album, LV_LABEL_LONG_MODE_DOTS);
    lv_obj_set_style_text_color(g_wps_album, lv_color_white(), 0);
    lv_obj_set_style_text_opa(g_wps_album, 175, 0);
    lv_obj_set_pos(g_wps_album, 36, 554);
    lv_obj_set_size(g_wps_album, 408, 22);

    /* Cover View inline active lyric + translation preview (tap -> Fullscreen Lyrics) */
    g_wps_mini_lyr_box = ui_obj(g_wps_root, 36, 582, 408, 88);
    lv_obj_add_flag(g_wps_mini_lyr_box, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(g_wps_mini_lyr_box, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_set_layout(g_wps_mini_lyr_box, LV_LAYOUT_FLEX);
    lv_obj_set_flex_flow(g_wps_mini_lyr_box, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(g_wps_mini_lyr_box, 4, 0);
    lv_obj_add_event_cb(g_wps_mini_lyr_box, wps_cover_clicked_cb, LV_EVENT_SHORT_CLICKED, NULL);

    g_wps_mini_lyr_pri = lv_label_create(g_wps_mini_lyr_box);
    lv_label_set_text(g_wps_mini_lyr_pri, "");
    set_font(g_wps_mini_lyr_pri, g_font_18 ? g_font_18 : g_font_14);
    lv_label_set_long_mode(g_wps_mini_lyr_pri, LV_LABEL_LONG_MODE_WRAP);
    lv_obj_set_width(g_wps_mini_lyr_pri, 408);
    lv_obj_set_style_text_color(g_wps_mini_lyr_pri, lv_color_white(), 0);
    lv_obj_set_style_text_opa(g_wps_mini_lyr_pri, 240, 0);
    lv_obj_clear_flag(g_wps_mini_lyr_pri, LV_OBJ_FLAG_CLICKABLE);

    g_wps_mini_lyr_sub = lv_label_create(g_wps_mini_lyr_box);
    lv_label_set_text(g_wps_mini_lyr_sub, "");
    set_font(g_wps_mini_lyr_sub, g_font_14 ? g_font_14 : g_font_12);
    lv_label_set_long_mode(g_wps_mini_lyr_sub, LV_LABEL_LONG_MODE_WRAP);
    lv_obj_set_width(g_wps_mini_lyr_sub, 408);
    lv_obj_set_style_text_color(g_wps_mini_lyr_sub, lv_color_white(), 0);
    lv_obj_set_style_text_opa(g_wps_mini_lyr_sub, 180, 0);
    lv_obj_clear_flag(g_wps_mini_lyr_sub, LV_OBJ_FLAG_CLICKABLE);

    /* Minimalist Bottom Progress Slider & Transport Controls (Cover View) */
    g_wps_controls_box = ui_obj(g_wps_root, 0, 676, SHELF_W, 114);
    lv_obj_clear_flag(g_wps_controls_box, LV_OBJ_FLAG_CLICKABLE);

    g_wps_slider = lv_slider_create(g_wps_controls_box);
    lv_slider_set_range(g_wps_slider, 0, 1000);
    lv_slider_set_value(g_wps_slider, 0, LV_ANIM_OFF);
    lv_obj_set_pos(g_wps_slider, 36, 10);
    lv_obj_set_size(g_wps_slider, 408, 6);
    lv_obj_clear_flag(g_wps_slider, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_set_ext_click_area(g_wps_slider, 14);
    lv_obj_set_style_bg_color(g_wps_slider, lv_color_white(), LV_PART_MAIN);
    lv_obj_set_style_bg_opa(g_wps_slider, 55, LV_PART_MAIN);
    lv_obj_set_style_radius(g_wps_slider, 3, LV_PART_MAIN);
    lv_obj_set_style_bg_color(g_wps_slider, lv_color_white(), LV_PART_INDICATOR);
    lv_obj_set_style_bg_opa(g_wps_slider, 235, LV_PART_INDICATOR);
    lv_obj_set_style_radius(g_wps_slider, 3, LV_PART_INDICATOR);
    lv_obj_set_style_bg_color(g_wps_slider, lv_color_white(), LV_PART_KNOB);
    lv_obj_set_style_bg_opa(g_wps_slider, LV_OPA_COVER, LV_PART_KNOB);
    lv_obj_set_style_pad_all(g_wps_slider, 4, LV_PART_KNOB);
    lv_obj_add_event_cb(g_wps_slider, wps_slider_cb, LV_EVENT_PRESSED, NULL);
    lv_obj_add_event_cb(g_wps_slider, wps_slider_cb, LV_EVENT_VALUE_CHANGED, NULL);
    lv_obj_add_event_cb(g_wps_slider, wps_slider_cb, LV_EVENT_RELEASED, NULL);
    lv_obj_add_event_cb(g_wps_slider, wps_slider_cb, LV_EVENT_PRESS_LOST, NULL);

    g_wps_elapsed = lv_label_create(g_wps_controls_box);
    lv_label_set_text(g_wps_elapsed, "--:--");
    set_font(g_wps_elapsed, g_font_12);
    lv_obj_set_style_text_color(g_wps_elapsed, lv_color_white(), 0);
    lv_obj_set_style_text_opa(g_wps_elapsed, 175, 0);
    lv_obj_set_pos(g_wps_elapsed, 36, 22);

    g_wps_total = lv_label_create(g_wps_controls_box);
    lv_label_set_text(g_wps_total, "--:--");
    set_font(g_wps_total, g_font_12);
    lv_obj_set_style_text_color(g_wps_total, lv_color_white(), 0);
    lv_obj_set_style_text_opa(g_wps_total, 175, 0);
    lv_obj_set_style_text_align(g_wps_total, LV_TEXT_ALIGN_RIGHT, 0);
    lv_obj_set_pos(g_wps_total, 364, 22);
    lv_obj_set_size(g_wps_total, 80, 18);

    lv_obj_t * mode_btn = ui_obj(g_wps_controls_box, 36, 48, 48, 48);
    lv_obj_add_flag(mode_btn, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(mode_btn, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_set_ext_click_area(mode_btn, 8);
    lv_obj_set_style_bg_color(mode_btn, lv_color_white(), 0);
    lv_obj_set_style_bg_opa(mode_btn, 0, 0);
    lv_obj_set_style_bg_opa(mode_btn, 28, LV_PART_MAIN | LV_STATE_PRESSED);
    lv_obj_set_style_radius(mode_btn, 24, 0);
    lv_obj_add_event_cb(mode_btn, mode_clicked_cb, LV_EVENT_SHORT_CLICKED, NULL);
    g_wps_mode_icon = shelf_icon_create(mode_btn, mode_icon_name(g_last_mode), 0, 0, 30);
    lv_obj_center(g_wps_mode_icon);
    lv_obj_set_style_image_recolor(g_wps_mode_icon, lv_color_white(), 0);
    lv_obj_set_style_image_recolor_opa(g_wps_mode_icon, 235, 0);
    g_wps_mode_badge = lv_label_create(mode_btn);
    lv_label_set_text(g_wps_mode_badge, "1");
    set_font(g_wps_mode_badge, g_font_12);
    lv_obj_set_style_text_color(g_wps_mode_badge, lv_color_white(), 0);
    lv_obj_set_style_bg_color(g_wps_mode_badge, lv_color_hex(LIGHT_PRIMARY), 0);
    lv_obj_set_style_bg_opa(g_wps_mode_badge, 230, 0);
    lv_obj_set_style_radius(g_wps_mode_badge, 7, 0);
    lv_obj_set_style_pad_hor(g_wps_mode_badge, 4, 0);
    lv_obj_set_pos(g_wps_mode_badge, 28, 6);
    lv_obj_add_flag(g_wps_mode_badge, LV_OBJ_FLAG_HIDDEN);

    lv_obj_t * prev = ui_obj(g_wps_controls_box, 118, 44, 56, 56);
    lv_obj_add_flag(prev, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(prev, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_set_style_bg_color(prev, lv_color_white(), 0);
    lv_obj_set_style_bg_opa(prev, 0, 0);
    lv_obj_set_style_bg_opa(prev, 28, LV_PART_MAIN | LV_STATE_PRESSED);
    lv_obj_set_style_radius(prev, 28, 0);
    lv_obj_add_event_cb(prev, prev_clicked_cb, LV_EVENT_SHORT_CLICKED, NULL);
    lv_obj_t * pric = shelf_icon_create(prev, "skip_previous_fill", 12, 12, 32);
    lv_obj_set_style_image_recolor(pric, lv_color_white(), 0);
    lv_obj_set_style_image_recolor_opa(pric, 240, 0);

    lv_obj_t * play = ui_obj(g_wps_controls_box, 212, 44, 56, 56);
    lv_obj_add_flag(play, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(play, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_set_style_bg_color(play, lv_color_white(), 0);
    lv_obj_set_style_bg_opa(play, 235, 0);
    lv_obj_set_style_bg_opa(play, 185, LV_PART_MAIN | LV_STATE_PRESSED);
    lv_obj_set_style_radius(play, 28, 0);
    lv_obj_add_event_cb(play, play_clicked_cb, LV_EVENT_SHORT_CLICKED, NULL);
    g_wps_play_icon = shelf_icon_create(play, "play_arrow_fill", 11, 11, 34);
    lv_obj_set_style_image_recolor(g_wps_play_icon, lv_color_hex(0x161224), 0);
    lv_obj_set_style_image_recolor_opa(g_wps_play_icon, LV_OPA_COVER, 0);

    lv_obj_t * next = ui_obj(g_wps_controls_box, 306, 44, 56, 56);
    lv_obj_add_flag(next, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(next, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_set_style_bg_color(next, lv_color_white(), 0);
    lv_obj_set_style_bg_opa(next, 0, 0);
    lv_obj_set_style_bg_opa(next, 28, LV_PART_MAIN | LV_STATE_PRESSED);
    lv_obj_set_style_radius(next, 28, 0);
    lv_obj_add_event_cb(next, next_clicked_cb, LV_EVENT_SHORT_CLICKED, NULL);
    lv_obj_t * nxic = shelf_icon_create(next, "skip_next_fill", 12, 12, 32);
    lv_obj_set_style_image_recolor(nxic, lv_color_white(), 0);
    lv_obj_set_style_image_recolor_opa(nxic, 240, 0);

    lv_obj_t * fav_btn = ui_obj(g_wps_controls_box, 396, 48, 48, 48);
    lv_obj_add_flag(fav_btn, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(fav_btn, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_set_ext_click_area(fav_btn, 8);
    lv_obj_set_style_bg_color(fav_btn, lv_color_white(), 0);
    lv_obj_set_style_bg_opa(fav_btn, 0, 0);
    lv_obj_set_style_bg_opa(fav_btn, 28, LV_PART_MAIN | LV_STATE_PRESSED);
    lv_obj_set_style_radius(fav_btn, 24, 0);
    lv_obj_add_event_cb(fav_btn, toggle_current_favorite_cb, LV_EVENT_SHORT_CLICKED, NULL);
    g_wps_fav_icon = shelf_icon_create(fav_btn, "favorite", 0, 0, 30);
    lv_obj_center(g_wps_fav_icon);
    lv_obj_set_style_image_recolor(g_wps_fav_icon, lv_color_white(), 0);
    lv_obj_set_style_image_recolor_opa(g_wps_fav_icon, 235, 0);

    /* Fullscreen Smooth Elastic Lyrics View with zero-offscreen-layer FadeEdge strips. */
    g_wps_lyr_view = shelf_lyrics_view_create(g_wps_root, WPS_LYR_X, WPS_LYR_Y,
                                              WPS_LYR_W, WPS_LYR_H,
                                              wps_xml_seek_cb, NULL);
    if (g_wps_lyr_view) {
        shelf_lyrics_view_set_style(g_wps_lyr_view,
                                    lv_color_white(),
                                    lv_color_hex(0xE0E4EE),
                                    LV_TEXT_ALIGN_LEFT, true);
        lv_obj_t * vo = shelf_lyrics_view_obj(g_wps_lyr_view);
        if (vo) lv_obj_add_flag(vo, LV_OBJ_FLAG_HIDDEN);
    }
    g_wps_lyr_fade_top = lv_image_create(g_wps_root);
    lv_obj_set_pos(g_wps_lyr_fade_top, WPS_LYR_X, WPS_LYR_Y);
    lv_obj_set_size(g_wps_lyr_fade_top, WPS_LYR_W, WPS_LYR_FADE_H);
    lv_obj_clear_flag(g_wps_lyr_fade_top, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_flag(g_wps_lyr_fade_top, LV_OBJ_FLAG_HIDDEN);

    g_wps_lyr_fade_bot = lv_image_create(g_wps_root);
    lv_obj_set_pos(g_wps_lyr_fade_bot, WPS_LYR_X, WPS_LYR_Y + WPS_LYR_H - WPS_LYR_FADE_H);
    lv_obj_set_size(g_wps_lyr_fade_bot, WPS_LYR_W, WPS_LYR_FADE_H);
    lv_obj_clear_flag(g_wps_lyr_fade_bot, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_flag(g_wps_lyr_fade_bot, LV_OBJ_FLAG_HIDDEN);

    if (g_wps_overlay_mode && !g_parent_page && host == lv_screen_active()) {
        lv_obj_t * oh = ui_obj(g_wps_root, (SHELF_W - 240) / 2, 766, 240, 34);
        lv_obj_add_flag(oh, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_clear_flag(oh, LV_OBJ_FLAG_GESTURE_BUBBLE);
        lv_obj_add_event_cb(oh, wps_overlay_home_cb, LV_EVENT_PRESSED, NULL);
        lv_obj_add_event_cb(oh, wps_overlay_home_cb, LV_EVENT_PRESSING, NULL);
        lv_obj_add_event_cb(oh, wps_overlay_home_cb, LV_EVENT_RELEASED, NULL);
        lv_obj_add_event_cb(oh, wps_overlay_home_cb, LV_EVENT_PRESS_LOST, NULL);
        lv_obj_add_event_cb(oh, wps_overlay_home_cb, LV_EVENT_GESTURE, NULL);
        lv_obj_t * ob = ui_obj(oh, (240 - 120) / 2, 18, 120, 5);
        lv_obj_clear_flag(ob, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_set_style_bg_color(ob, lv_color_white(), 0);
        lv_obj_set_style_bg_opa(ob, 160, 0);
        lv_obj_set_style_radius(ob, 3, 0);
    }

    lv_obj_add_flag(g_wps_root, LV_OBJ_FLAG_HIDDEN);
    wps_apply_morph(0);
}

static void wps_render_lyrics(const shelf_audio_state_t * st, bool have_track)
{
    np_ext_info_t ext;
    np_ext_kind_t ek = np_ext_get(&ext);
    const shelf_lyrics_t * lyr = NULL;
    const char * key = "";
    const char * empty_msg = TR("暂无歌词");
    uint64_t pos_ms = 0;

    if (ek == NP_EXT_MEDIA) {
        lyr = g_media_lyrics.count > 0 ? &g_media_lyrics : NULL;
        key = g_media_lyrics.count > 0 ? g_media_lyrics_key : "";
        empty_msg = ext.buffering ? TR("正在缓冲音频与歌词…") : TR("暂无在线歌词");
        pos_ms = wps_effective_pos_ms(ext.pos_ms, -1);
    } else if (ek == NP_EXT_BT_DAC) {
        lyr = &g_bt_lyrics;
        key = g_bt_lyrics_key;
        empty_msg = TR("蓝牙 DAC 播放中\n在手机端开启蓝牙歌词可实时显示");
        pos_ms = bt_lyrics_display_pos_ms();
    } else if (ek == NP_EXT_DLNA) {
        lyr = NULL;
        key = "";
        empty_msg = ext.buffering ? TR("DLNA 正在缓冲音频…\n即将开始播放") : TR("DLNA 无线投送播放中");
        pos_ms = wps_effective_pos_ms(ext.pos_ms, -1);
    } else if (ek == NP_EXT_AIRPLAY) {
        lyr = NULL;
        key = "";
        empty_msg = TR("AirPlay 隔空投送播放中");
        pos_ms = ext.pos_ms;
    } else {
        int qfb = !have_track ? queue_fallback_track(st) : -1;
        bool has_local = (have_track || qfb >= 0) && g_lyrics_track_key[0] != '\0';
        lyr = has_local ? &g_lyrics : NULL;
        key = has_local ? g_lyrics_view_key : "";
        empty_msg = (have_track || qfb >= 0)
            ? TR("暂无歌词\n把同名 .lrc 放到歌曲目录")
            : TR("暂无播放歌曲");
        uint64_t raw_pos = (st && st->state != SHELF_AUDIO_STOPPED) ? st->position_ms : 0;
        pos_ms = wps_effective_pos_ms(raw_pos, st ? st->track : -1);
    }

    if (g_wps_lyr_view) {
        shelf_lyrics_view_set_lyrics(g_wps_lyr_view, lyr, key, empty_msg);
        if (lyr && lyr->count > 0)
            shelf_lyrics_view_update_pos(g_wps_lyr_view, lyr, pos_ms, true);
    }

    /* Update Cover View inline current lyric + translation preview */
    if (g_wps_mini_lyr_pri && g_wps_mini_lyr_sub) {
        if (lyr && lyr->count > 0) {
            int idx = lyr->synced ? shelf_lyrics_line_at(lyr, pos_ms) : 0;
            if (idx < 0) {
                /* Song intro before first lyric timestamp: keep blank cleanly */
                if (lv_label_get_text(g_wps_mini_lyr_pri)[0] != '\0')
                    lv_label_set_text(g_wps_mini_lyr_pri, "");
                lv_obj_add_flag(g_wps_mini_lyr_sub, LV_OBJ_FLAG_HIDDEN);
            } else {
                if (idx >= lyr->count) idx = lyr->count - 1;
                const shelf_lyric_line_t * ln = &lyr->lines[idx];
                const char * pri = (ln->sub_count > 0 && ln->sub[0]) ? ln->sub[0] : (ln->text ? ln->text : "");
                const char * sub = (ln->sub_count >= 2 && ln->sub[1]) ? ln->sub[1] : "";
                if (strcmp(lv_label_get_text(g_wps_mini_lyr_pri), pri) != 0)
                    lv_label_set_text(g_wps_mini_lyr_pri, pri);
                if (strcmp(lv_label_get_text(g_wps_mini_lyr_sub), sub) != 0)
                    lv_label_set_text(g_wps_mini_lyr_sub, sub);
                if (sub[0]) lv_obj_remove_flag(g_wps_mini_lyr_sub, LV_OBJ_FLAG_HIDDEN);
                else lv_obj_add_flag(g_wps_mini_lyr_sub, LV_OBJ_FLAG_HIDDEN);
            }
        } else {
            if (lv_label_get_text(g_wps_mini_lyr_pri)[0] != '\0')
                lv_label_set_text(g_wps_mini_lyr_pri, "");
            lv_obj_add_flag(g_wps_mini_lyr_sub, LV_OBJ_FLAG_HIDDEN);
        }
    }
}

static void wps_update(const shelf_audio_state_t * st, bool have_track)
{
    if (!g_wps_root) return;
    np_ext_info_t ext;
    np_ext_kind_t ek = np_ext_get(&ext);
    bool ext_np = (ek != NP_EXT_NONE);
    if (g_wps_xml_mode && g_wps_xml) {
        shelf_wps_xml_state_t xs;
        memset(&xs, 0, sizeof(xs));
        char fav_key[SHELF_AUDIO_PATH_LEN + 64];
        bool has_fav_key = fav_current_track_info(st, fav_key, sizeof(fav_key), NULL, 0, NULL, 0);
        xs.mode = effective_mode(st);
        xs.favorite = has_fav_key && fav_db_contains(fav_key);
        if (ext_np) {
            wps_quality_spec_t qs = wps_quality_spec(COL_Q_STD, &ext);
            xs.have_track = true;
            xs.playing = ext.playing;
            xs.position_ms = (ek == NP_EXT_BT_DAC) ? bt_lyrics_display_pos_ms()
                                                   : wps_effective_pos_ms(ext.pos_ms, -1);
            xs.duration_ms = ext.dur_ms;
            xs.title = ext.title;
            xs.artist = ext.artist;
            xs.album = ext.album ? ext.album : "";
            xs.format = qs.txt;
            xs.quality_label = qs.txt;
            xs.quality_color = qs.dark_fg;
            xs.quality_light_fg = qs.light_fg;
            xs.quality_light_bg = qs.light_bg;
            xs.quality_light_bd = qs.light_bd;
            xs.quality_filled = qs.filled;
            if (ek == NP_EXT_MEDIA && shelf_media_queue_count() > 0) {
                int qi = shelf_media_queue_index();
                xs.track_no = qi >= 0 ? qi : 0;
                xs.total = shelf_media_queue_count();
            } else {
                xs.track_no = 0;
                xs.total = 1;
            }
            xs.lyrics = (ek == NP_EXT_MEDIA && g_media_lyrics.count > 0) ? &g_media_lyrics :
                        ((ek == NP_EXT_BT_DAC) ? &g_bt_lyrics : NULL);
            xs.lyrics_key = (ek == NP_EXT_MEDIA && g_media_lyrics.count > 0) ? g_media_lyrics_key :
                            ((ek == NP_EXT_BT_DAC) ? g_bt_lyrics_key : "");
            xs.cover_valid = ext.cover_path && ext.cover_path[0] != '\0';
            xs.cover_pixels = false;
            xs.cover_path = ext.cover_path ? ext.cover_path : "";
            xs.cover_id = ext.cover_path ? ext.cover_path : "";
            xs.cover_dsc = NULL;
            shelf_wps_xml_update(g_wps_xml, &xs);
            return;
        }
        int tid = -1;
        const shelf_audio_track_t * lt = wps_resolve_local_track(st, &tid);
        bool show_local = (lt != NULL);
        bool is_live = (show_local && st && st->state != SHELF_AUDIO_STOPPED &&
                        st->track >= 0 && st->track == tid);
        if (show_local) {
            const char * tp = lt->path;
            const char * tt = (is_live && st->title[0]) ? st->title : lt->title;
            if (tp && tp[0]) {
                lyrics_load_for(tp, tt);
                update_cover(tp);
            }
        }
        xs.have_track = show_local;
        xs.playing = is_live && st->state == SHELF_AUDIO_PLAYING;
        xs.position_ms = is_live ? wps_effective_pos_ms(st->position_ms, st->track) : 0;
        xs.duration_ms = (is_live && st->duration_ms > 0) ? st->duration_ms :
                         (show_local ? lt->duration_ms : 0);
        xs.title = (is_live && st->title[0]) ? st->title :
                   (show_local && lt->title[0] ? lt->title : "未播放");
        xs.artist = (is_live && st->artist[0]) ? st->artist : "Shelf 音乐";
        xs.album = (is_live && st->album[0]) ? st->album : "";
        xs.format = "";
        if (st && st->queue > 0) {
            xs.track_no = (st->qpos >= 0 && st->qpos < st->queue) ? st->qpos : 0;
            xs.total = st->queue;
        } else {
            xs.track_no = (is_live && st && st->track >= 0) ? st->track : (tid >= 0 ? tid : 0);
            xs.total = (st && st->total > 0) ? st->total : g_track_count;
        }
        if (show_local) {
            wps_quality_spec_t qs = wps_quality_spec(col_track_quality(lt), NULL);
            if (lt->artist[0]) xs.artist = lt->artist;
            if (lt->album[0]) xs.album = lt->album;
            xs.format = qs.txt;
            xs.quality_label = qs.txt;
            xs.quality_color = qs.dark_fg;
            xs.quality_light_fg = qs.light_fg;
            xs.quality_light_bg = qs.light_bg;
            xs.quality_light_bd = qs.light_bd;
            xs.quality_filled = qs.filled;
        }
        xs.lyrics = show_local ? &g_lyrics : NULL;
        xs.lyrics_key = show_local ? g_lyrics_view_key : "";
        xs.cover_valid = show_local && g_cover_valid;
        xs.cover_pixels = g_cover_pixels_mode;
        xs.cover_path = g_cover_path_src;
        snprintf(g_wps_xml_cov_id, sizeof(g_wps_xml_cov_id), "%u|%s", g_cover_gen, g_cover_track);
        xs.cover_id = g_wps_xml_cov_id;
        xs.cover_dsc = &g_cover_dsc;
        shelf_wps_xml_update(g_wps_xml, &xs);
        return;
    }

    int tid = -1;
    const shelf_audio_track_t * lt = ext_np ? NULL : wps_resolve_local_track(st, &tid);
    bool show_local = (!ext_np && lt != NULL);
    bool is_live = (show_local && st && st->state != SHELF_AUDIO_STOPPED &&
                    st->track >= 0 && st->track == tid);
    if (show_local) {
        const char * tp = lt->path;
        const char * tt = (is_live && st->title[0]) ? st->title : lt->title;
        if (tp && tp[0]) {
            lyrics_load_for(tp, tt);
            update_cover(tp);
        }
    }
    const char * title = ext_np ? ext.title
                                : ((is_live && st->title[0]) ? st->title :
                                   (show_local && lt->title[0]
                                    ? lt->title : "未播放"));
    if (strcmp(lv_label_get_text(g_wps_title), title) != 0)
        lv_label_set_text(g_wps_title, title);

    const char * artist = "Shelf 音乐";
    const char * album = "";
    char spec[96] = "";
    uint32_t qtier = COL_Q_STD;

    if (ext_np) {
        artist = ext.artist;
        album = ext.album ? ext.album : "";
        snprintf(spec, sizeof(spec), "%s", ext.spec);
    } else if (show_local) {
        const shelf_audio_track_t * t = lt;
        artist = t->artist[0] ? t->artist : "未知艺术家";
        album = t->album[0] ? t->album : "未知专辑";
        qtier = col_track_quality(t);
        char fmt_up[16] = "";
        for (size_t i = 0; i < sizeof(fmt_up) - 1 && t->format[i]; i++)
            fmt_up[i] = (char) toupper((unsigned char) t->format[i]);
        if (t->sample_rate > 0) {
            int khz10 = (int) ((t->sample_rate + 50u) / 100u);
            if (col_format_lossless(t->format)) {
                int bits = t->sample_rate >= 88200 ? 24 : 16;
                if (khz10 % 10 == 0)
                    snprintf(spec, sizeof(spec), "%s %dBit %dkHz", fmt_up, bits, khz10 / 10);
                else
                    snprintf(spec, sizeof(spec), "%s %dBit %d.%dkHz", fmt_up, bits, khz10 / 10, khz10 % 10);
            } else {
                if (khz10 % 10 == 0)
                    snprintf(spec, sizeof(spec), "%s %dkHz", fmt_up, khz10 / 10);
                else
                    snprintf(spec, sizeof(spec), "%s %d.%dkHz", fmt_up, khz10 / 10, khz10 % 10);
            }
        } else if (fmt_up[0]) {
            snprintf(spec, sizeof(spec), "%s", fmt_up);
        }
    }

    if (strcmp(lv_label_get_text(g_wps_artist), artist) != 0)
        lv_label_set_text(g_wps_artist, artist);
    if (g_wps_album && strcmp(lv_label_get_text(g_wps_album), album) != 0)
        lv_label_set_text(g_wps_album, album);

    int bw = wps_apply_dark_quality_badge(g_wps_q_badge, g_wps_q_lbl, qtier, ext_np ? &ext : NULL);
    if (bw != g_wps_q_badge_w) {
        g_wps_q_badge_w = bw;
        if (g_wps_spec_lbl) lv_obj_set_x(g_wps_spec_lbl, 36 + bw + 10);
        if (g_wps_morph_t > 0) wps_apply_morph(g_wps_morph_t);
    } else if (g_wps_spec_lbl) {
        lv_obj_set_x(g_wps_spec_lbl, 36 + bw + 10);
    }
    if (g_wps_spec_lbl && strcmp(lv_label_get_text(g_wps_spec_lbl), spec) != 0)
        lv_label_set_text(g_wps_spec_lbl, spec);

    wps_sync_cover();

    uint64_t dur = ext_np ? ext.dur_ms : ((is_live && st->duration_ms > 0) ? st->duration_ms :
                                          (show_local ? lt->duration_ms : 0));
    uint64_t pos = ext_np ? wps_effective_pos_ms(ext.pos_ms, -1)
                          : (is_live ? wps_effective_pos_ms(st->position_ms, st->track) : 0);
    g_wps_dur_ms = dur;
    bool show_prog = ext_np ? (dur > 0) : (show_local && dur > 0);
    if (g_wps_slider) {
        if (ext_np && !ext.can_seek) lv_obj_clear_flag(g_wps_slider, LV_OBJ_FLAG_CLICKABLE);
        else lv_obj_add_flag(g_wps_slider, LV_OBJ_FLAG_CLICKABLE);
    }
    if (!g_wps_slider_dragging) {
        if (!show_prog) {
            if (g_wps_slider) lv_slider_set_value(g_wps_slider, 0, LV_ANIM_OFF);
            lv_label_set_text(g_wps_elapsed, "--:--");
            lv_label_set_text(g_wps_total, "--:--");
        } else {
            if (pos > dur) pos = dur;
            if (g_wps_slider) lv_slider_set_value(g_wps_slider, (int32_t) (pos * 1000ull / dur), LV_ANIM_OFF);
            char b[32];
            shelf_audio_format_time(pos, b, sizeof(b));
            lv_label_set_text(g_wps_elapsed, b);
            shelf_audio_format_time(dur, b, sizeof(b));
            lv_label_set_text(g_wps_total, b);
        }
    }
    sync_all_mode_visuals(effective_mode(st));
    sync_all_favorite_visuals(st);
    bool playing_now = ext_np ? ext.playing : (is_live && st->state == SHELF_AUDIO_PLAYING);
    if (g_wps_play_icon)
        shelf_icon_set(g_wps_play_icon, playing_now ? "pause_fill" : "play_arrow_fill");
    wps_render_lyrics(st, have_track || show_local);
}

static void wps_root_anim_exec(void * var, int32_t v)
{
    lv_obj_set_y((lv_obj_t *) var, v);
}

static void wps_open_anim_done(lv_anim_t * a)
{
    (void) a;
    g_wps_animating = false;
    if (g_wps_cover && g_wps_morph_t == 0 && g_wps_has_real_cover)
        lv_obj_set_style_shadow_opa(g_wps_cover, 105, 0);
}

static void wps_overlay_destroy_async(void * ud)
{
    (void) ud;
    if (g_wps_overlay_mode && !g_wps_open) shelf_wps_overlay_destroy();
}

static void wps_close_anim_done(lv_anim_t * a)
{
    (void) a;
    g_wps_animating = false;
    if (!g_wps_open && g_wps_root)
        lv_obj_add_flag(g_wps_root, LV_OBJ_FLAG_HIDDEN);
    if (g_wps_overlay_mode && !g_wps_open)
        lv_async_call(wps_overlay_destroy_async, NULL);
}

static void open_wps(void)
{
    const char * xml_sel = shelf_wps_xml_selected();
    bool want_xml = xml_sel && xml_sel[0];
    bool need_xml_rebuild = g_wps_root &&
        (want_xml ? (!g_wps_xml_mode || strcmp(g_wps_xml_path, xml_sel) != 0) : g_wps_xml_mode);
    if (need_xml_rebuild) {
        if (g_wps_xml) {
            shelf_wps_xml_destroy(g_wps_xml);
            g_wps_xml = NULL;
        } else if (g_wps_root) {
            wps_builtin_cleanup();
            lv_obj_delete(g_wps_root);
        }
        g_wps_root = NULL;
        g_wps_xml_mode = false;
        g_wps_xml_path[0] = '\0';
        wps_builtin_cleanup();
    }
    if (!g_wps_root) wps_build();
    if (!g_wps_root) return;
    np_ext_refresh_states();
    bt_lyrics_sync();
    if (np_ext_get(NULL) == NP_EXT_NONE) maybe_restore_last_queue();
    g_wps_open = true;
    g_wps_lyrics_mode = false;
    g_wps_layout = shelf_wps_get();
    lv_obj_remove_flag(g_wps_root, LV_OBJ_FLAG_HIDDEN);
    lv_obj_move_foreground(g_wps_root);
    shelf_ui_raise_home_bar();
    queue_raise_if_open();
    wps_set_lyrics_mode(false, false);
    music_sync_lyrics_keep_awake();
    shelf_audio_state_t st;
    bool have = shelf_audio_read_state(&st);
    bool ext_active = (np_ext_get(NULL) != NP_EXT_NONE);
    const char * cur_path = NULL;
    const char * cur_title = have ? st.title : "";
    if (!ext_active) {
        int tid = -1;
        const shelf_audio_track_t * lt = wps_resolve_local_track(have ? &st : NULL, &tid);
        if (lt) {
            cur_path = lt->path;
            if (!cur_title[0]) cur_title = lt->title;
        }
    }
    if (cur_path && cur_path[0]) {
        lyrics_load_for(cur_path, cur_title);
        update_cover(cur_path);
    }
    wps_update(&st, cur_path != NULL && cur_path[0] != '\0');
    lv_anim_delete(g_wps_root, wps_root_anim_exec);
    g_wps_animating = true;
    if (g_wps_cover) lv_obj_set_style_shadow_opa(g_wps_cover, 0, 0);
    lv_obj_set_y(g_wps_root, 140);
    lv_anim_t a;
    lv_anim_init(&a);
    lv_anim_set_var(&a, g_wps_root);
    lv_anim_set_values(&a, 140, 0);
    lv_anim_set_duration(&a, 200);
    lv_anim_set_path_cb(&a, lv_anim_path_ease_out);
    lv_anim_set_exec_cb(&a, wps_root_anim_exec);
    lv_anim_set_completed_cb(&a, wps_open_anim_done);
    lv_anim_start(&a);
    shelf_log("music UI: WPS open layout=%s", shelf_wps_key(g_wps_layout));
}

static void close_wps(void)
{
    if (!g_wps_root) return;
    g_wps_open = false;
    if (g_wps_lyrics_mode) wps_set_lyrics_mode(false, false);
    music_sync_lyrics_keep_awake();
    lv_anim_delete(g_wps_root, wps_root_anim_exec);
    g_wps_animating = true;
    if (g_wps_cover) lv_obj_set_style_shadow_opa(g_wps_cover, 0, 0);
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

/* ---------------- Adaptive M3 Playback Queue Bottom Sheet ---------------- */

typedef struct {
    uint32_t card_bg;
    lv_opa_t card_opa;
    uint32_t card_border;
    lv_opa_t card_border_opa;
    uint32_t handle;
    uint32_t title;
    uint32_t muted;
    uint32_t chip_bg;
    uint32_t chip_pressed;
    uint32_t chip_fg;
    uint32_t clear_bg;
    uint32_t clear_pressed;
    uint32_t clear_fg;
    uint32_t row_bg;
    lv_opa_t row_opa;
    uint32_t row_pressed;
    uint32_t row_active_bg;
    lv_opa_t row_active_opa;
    uint32_t row_active_border;
    uint32_t accent;
    uint32_t num_bg;
    uint32_t rm_bg;
    uint32_t rm_pressed;
} queue_palette_t;

static queue_palette_t queue_palette(bool dark)
{
    /* Solid LV_OPA_COVER card & row surfaces (pre-blended equivalent tones) so
     * LVGL occludes the blurred WPS backdrop and activates sb_popup_card_scan
     * hardware-speed Scroll-Blit for 60+ FPS Play Queue scrolling. */
    if (dark || shelf_ui_dark_mode()) {
        return (queue_palette_t){
            .card_bg = 0x1A1626, .card_opa = LV_OPA_COVER,
            .card_border = 0x2F2940, .card_border_opa = LV_OPA_COVER,
            .handle = 0x8F86A8,
            .title = 0xFFFFFF, .muted = 0xACA4C4,
            .chip_bg = 0x2D2640, .chip_pressed = 0x3D3457, .chip_fg = 0xE8DEF8,
            .clear_bg = 0x3A2130, .clear_pressed = 0x522B41, .clear_fg = 0xFF8A94,
            .row_bg = 0x241F35, .row_opa = LV_OPA_COVER, .row_pressed = 0x342D4B,
            .row_active_bg = 0x3F3166, .row_active_opa = LV_OPA_COVER, .row_active_border = 0xD0BCFF,
            .accent = 0xD0BCFF,
            .num_bg = 0x322B46,
            .rm_bg = 0x322B46, .rm_pressed = 0x4A4066,
        };
    }
    return (queue_palette_t){
        .card_bg = 0xF7F4FC, .card_opa = LV_OPA_COVER,
        .card_border = 0xE2DAEF, .card_border_opa = LV_OPA_COVER,
        .handle = 0xC4BCD4,
        .title = LIGHT_INK, .muted = LIGHT_MUTED,
        .chip_bg = 0xECE6F6, .chip_pressed = LIGHT_SELECTED, .chip_fg = LIGHT_PRIMARY,
        .clear_bg = 0xFBE9EB, .clear_pressed = 0xF5D0D4, .clear_fg = 0xC62828,
        .row_bg = 0xFFFFFF, .row_opa = LV_OPA_COVER, .row_pressed = 0xEFEAF8,
        .row_active_bg = LIGHT_SELECTED, .row_active_opa = LV_OPA_COVER, .row_active_border = LIGHT_PRIMARY,
        .accent = LIGHT_PRIMARY,
        .num_bg = 0xF1ECF9,
        .rm_bg = 0xF1ECF9, .rm_pressed = 0xE2D8F2,
    };
}

static void queue_sheet_opa_exec(void * var, int32_t v)
{
    lv_obj_set_style_bg_opa((lv_obj_t *) var, (lv_opa_t) v, 0);
}

static void queue_card_y_exec(void * var, int32_t v)
{
    lv_obj_set_y((lv_obj_t *) var, v);
}

static void queue_raise_if_open(void)
{
    if (!g_queue_sheet_open) return;
    if (g_queue_sheet) lv_obj_move_foreground(g_queue_sheet);
    if (g_queue_card) lv_obj_move_foreground(g_queue_card);
    if (g_queue_confirm && !lv_obj_has_flag(g_queue_confirm, LV_OBJ_FLAG_HIDDEN))
        lv_obj_move_foreground(g_queue_confirm);
}

static void queue_hide_immediate(void)
{
    queue_cancel_load_timer();
    g_queue_sheet_open = false;
    if (g_queue_sheet) {
        lv_anim_delete(g_queue_sheet, queue_sheet_opa_exec);
        lv_obj_add_flag(g_queue_sheet, LV_OBJ_FLAG_HIDDEN);
    }
    if (g_queue_card) {
        lv_anim_delete(g_queue_card, queue_card_y_exec);
        lv_obj_add_flag(g_queue_card, LV_OBJ_FLAG_HIDDEN);
    }
    if (g_queue_confirm) lv_obj_add_flag(g_queue_confirm, LV_OBJ_FLAG_HIDDEN);
}

static void queue_destroy_objs(void)
{
    queue_cancel_load_timer();
    if (g_queue_confirm) {
        lv_obj_delete(g_queue_confirm);
        g_queue_confirm = NULL;
    }
    if (g_queue_card) {
        lv_anim_delete(g_queue_card, queue_card_y_exec);
        lv_obj_delete(g_queue_card);
        g_queue_card = NULL;
    }
    if (g_queue_sheet) {
        lv_anim_delete(g_queue_sheet, queue_sheet_opa_exec);
        lv_obj_delete(g_queue_sheet);
        g_queue_sheet = NULL;
    }
    g_queue_handle = NULL;
    g_queue_title_lbl = NULL;
    g_queue_mode_btn = NULL;
    g_queue_mode_ic = NULL;
    g_queue_mode_lbl = NULL;
    g_queue_clear_btn = NULL;
    g_queue_clear_ic = NULL;
    g_queue_close_btn = NULL;
    g_queue_close_ic = NULL;
    g_queue_list = NULL;
    g_queue_count_label = NULL;
    g_qpool_built = false;
    memset(g_qpool, 0, sizeof(g_qpool));
    g_queue_spacer = NULL;
    g_queue_empty_box = NULL;
    g_queue_sheet_open = false;
}

static void queue_close_anim_done(lv_anim_t * a)
{
    (void) a;
    if (!g_queue_sheet_open) {
        if (g_queue_sheet) lv_obj_add_flag(g_queue_sheet, LV_OBJ_FLAG_HIDDEN);
        if (g_queue_card) lv_obj_add_flag(g_queue_card, LV_OBJ_FLAG_HIDDEN);
    }
}

static void queue_close(void)
{
    if (!g_queue_sheet) return;
    queue_cancel_load_timer();
    g_queue_sheet_open = false;
    if (g_queue_confirm) lv_obj_add_flag(g_queue_confirm, LV_OBJ_FLAG_HIDDEN);
    lv_anim_delete(g_queue_sheet, queue_sheet_opa_exec);
    if (g_queue_card) lv_anim_delete(g_queue_card, queue_card_y_exec);

    lv_anim_t ab;
    lv_anim_init(&ab);
    lv_anim_set_var(&ab, g_queue_sheet);
    lv_anim_set_values(&ab, lv_obj_get_style_bg_opa(g_queue_sheet, LV_PART_MAIN), 0);
    lv_anim_set_duration(&ab, 180);
    lv_anim_set_path_cb(&ab, lv_anim_path_ease_in);
    lv_anim_set_exec_cb(&ab, queue_sheet_opa_exec);
    lv_anim_start(&ab);

    if (g_queue_card) {
        lv_anim_t ac;
        lv_anim_init(&ac);
        lv_anim_set_var(&ac, g_queue_card);
        lv_anim_set_values(&ac, lv_obj_get_y(g_queue_card), SHELF_H);
        lv_anim_set_duration(&ac, 210);
        lv_anim_set_path_cb(&ac, lv_anim_path_ease_in);
        lv_anim_set_exec_cb(&ac, queue_card_y_exec);
        lv_anim_set_completed_cb(&ac, queue_close_anim_done);
        lv_anim_start(&ac);
    } else {
        lv_obj_add_flag(g_queue_sheet, LV_OBJ_FLAG_HIDDEN);
    }
}

static void queue_apply_theme(bool dark)
{
    g_queue_dark_mode = dark;
    queue_palette_t p = queue_palette(dark);
    if (g_queue_card) {
        lv_obj_set_style_bg_color(g_queue_card, lv_color_hex(p.card_bg), 0);
        lv_obj_set_style_bg_opa(g_queue_card, p.card_opa, 0);
        lv_obj_set_style_border_color(g_queue_card, lv_color_hex(p.card_border), 0);
        lv_obj_set_style_border_opa(g_queue_card, p.card_border_opa, 0);
    }
    if (g_queue_handle) lv_obj_set_style_bg_color(g_queue_handle, lv_color_hex(p.handle), 0);
    if (g_queue_title_lbl) lv_obj_set_style_text_color(g_queue_title_lbl, lv_color_hex(p.title), 0);
    if (g_queue_count_label) lv_obj_set_style_text_color(g_queue_count_label, lv_color_hex(p.muted), 0);
    if (g_queue_mode_btn) {
        lv_obj_set_style_bg_color(g_queue_mode_btn, lv_color_hex(p.chip_bg), 0);
        lv_obj_set_style_bg_color(g_queue_mode_btn, lv_color_hex(p.chip_pressed), LV_STATE_PRESSED);
    }
    if (g_queue_mode_ic) {
        lv_obj_set_style_image_recolor(g_queue_mode_ic, lv_color_hex(p.chip_fg), 0);
        lv_obj_set_style_image_recolor_opa(g_queue_mode_ic, LV_OPA_COVER, 0);
    }
    if (g_queue_mode_lbl) lv_obj_set_style_text_color(g_queue_mode_lbl, lv_color_hex(p.chip_fg), 0);
    if (g_queue_clear_btn) {
        lv_obj_set_style_bg_color(g_queue_clear_btn, lv_color_hex(p.clear_bg), 0);
        lv_obj_set_style_bg_color(g_queue_clear_btn, lv_color_hex(p.clear_pressed), LV_STATE_PRESSED);
    }
    if (g_queue_clear_ic) {
        lv_obj_set_style_image_recolor(g_queue_clear_ic, lv_color_hex(p.clear_fg), 0);
        lv_obj_set_style_image_recolor_opa(g_queue_clear_ic, LV_OPA_COVER, 0);
    }
    if (g_queue_close_btn) {
        lv_obj_set_style_bg_color(g_queue_close_btn, lv_color_hex(p.chip_bg), 0);
        lv_obj_set_style_bg_color(g_queue_close_btn, lv_color_hex(p.chip_pressed), LV_STATE_PRESSED);
    }
    if (g_queue_close_ic) {
        lv_obj_set_style_image_recolor(g_queue_close_ic, lv_color_hex(p.title), 0);
        lv_obj_set_style_image_recolor_opa(g_queue_close_ic, LV_OPA_COVER, 0);
    }
}

static void queue_sync_mode_chip(const shelf_audio_state_t * st, bool is_media)
{
    if (!g_queue_mode_btn) return;
    if (is_media) {
        lv_obj_add_flag(g_queue_mode_btn, LV_OBJ_FLAG_HIDDEN);
        return;
    }
    lv_obj_remove_flag(g_queue_mode_btn, LV_OBJ_FLAG_HIDDEN);
    const char * m = effective_mode(st);
    if (g_queue_mode_ic) shelf_icon_set(g_queue_mode_ic, mode_icon_name(m));
}

static void queue_mode_btn_cb(lv_event_t * e)
{
    lv_event_stop_bubbling(e);
    mode_clicked_cb(NULL);
}

static void queue_header_drag_cb(lv_event_t * e)
{
    lv_event_code_t code = lv_event_get_code(e);
    lv_indev_t * indev = lv_event_get_indev(e);
    if (!indev) return;
    lv_point_t pt;
    lv_indev_get_point(indev, &pt);
    if (code == LV_EVENT_PRESSED) {
        g_queue_drag_y0 = pt.y;
        g_queue_drag_fired = false;
    } else if (code == LV_EVENT_PRESSING) {
        if (g_queue_drag_fired) return;
        int dy = pt.y - g_queue_drag_y0;
        if (dy > 0 && g_queue_card) {
            lv_obj_set_y(g_queue_card, 152 + dy / 2);
        }
        if (dy >= 56) {
            g_queue_drag_fired = true;
            queue_close();
        }
    } else if (code == LV_EVENT_RELEASED || code == LV_EVENT_PRESS_LOST) {
        if (!g_queue_drag_fired && g_queue_card && g_queue_sheet_open) {
            lv_anim_t ac;
            lv_anim_init(&ac);
            lv_anim_set_var(&ac, g_queue_card);
            lv_anim_set_values(&ac, lv_obj_get_y(g_queue_card), 152);
            lv_anim_set_duration(&ac, 160);
            lv_anim_set_path_cb(&ac, lv_anim_path_ease_out);
            lv_anim_set_exec_cb(&ac, queue_card_y_exec);
            lv_anim_start(&ac);
        }
        g_queue_drag_fired = false;
    }
}

static void queue_cancel_load_timer(void)
{
    if (g_qdrag_scroll_timer) {
        lv_timer_delete(g_qdrag_scroll_timer);
        g_qdrag_scroll_timer = NULL;
    }
    g_qdrag_active = false;
    g_qdrag_pool_idx = -1;
    g_qswipe_active = false;
    g_qswipe_fired = false;
    g_qswipe_pool_idx = -1;
}

static void queue_slot_y_exec(void * var, int32_t v)
{
    lv_obj_set_y((lv_obj_t *) var, v);
}

static void queue_card_x_exec(void * var, int32_t v)
{
    lv_obj_set_x((lv_obj_t *) var, v);
}

static void queue_meta_cache_clear(void)
{
    for (int i = 0; i < QUEUE_META_CACHE; i++)
        g_qmeta_cache[i].track_idx = -1;
}

static void queue_get_item_text(int qpos, char * title_out, size_t tcap,
                                char * artist_out, size_t acap)
{
    title_out[0] = '\0';
    artist_out[0] = '\0';
    if (qpos < 0 || qpos >= g_queue_total_count) return;
    if (g_queue_is_media_mode) {
        shelf_media_track_t tr;
        if (shelf_media_queue_get(qpos, &tr)) {
            snprintf(title_out, tcap, "%s", tr.title[0] ? tr.title : TR("未知曲目"));
            snprintf(artist_out, acap, "%s", tr.artist[0] ? tr.artist : TR("未知艺术家"));
        }
        return;
    }
    int idx = g_queue_indices[qpos];
    if (g_tracks && idx >= 0 && idx < g_track_count) {
        const shelf_audio_track_t * t = &g_tracks[idx];
        snprintf(title_out, tcap, "%s", t->title[0] ? t->title : TR("未知曲目"));
        snprintf(artist_out, acap, "%s", t->artist[0] ? t->artist : TR("未知艺术家"));
        return;
    }
    if (idx >= 0) {
        queue_meta_entry_t * ent = &g_qmeta_cache[idx & (QUEUE_META_CACHE - 1)];
        if (ent->track_idx != idx) {
            shelf_audio_track_t ov_t;
            if (shelf_audio_read_track(idx, &ov_t)) {
                ent->track_idx = idx;
                snprintf(ent->title, sizeof(ent->title), "%s",
                         ov_t.title[0] ? ov_t.title : TR("未知曲目"));
                snprintf(ent->artist, sizeof(ent->artist), "%s",
                         ov_t.artist[0] ? ov_t.artist : TR("未知艺术家"));
            } else {
                snprintf(title_out, tcap, "%s", TR("未知曲目"));
                snprintf(artist_out, acap, "%s", TR("未知艺术家"));
                return;
            }
        }
        snprintf(title_out, tcap, "%s", ent->title);
        snprintf(artist_out, acap, "%s", ent->artist);
    }
}

static void queue_pool_render(bool force_rebind);

static void queue_bind_pool_row(int pool_idx, int qpos, int visual_pos,
                                const queue_palette_t * p, uint32_t accent,
                                bool allow_anim)
{
    if (pool_idx < 0 || pool_idx >= QUEUE_ROW_POOL) return;
    queue_pool_row_t * r = &g_qpool[pool_idx];
    if (!r->slot || !r->card) return;

    bool cur = (qpos == g_queue_cur_pos);
    char t_title[160], t_artist[128];
    queue_get_item_text(qpos, t_title, sizeof(t_title), t_artist, sizeof(t_artist));

    int target_y = visual_pos * QUEUE_ROW_PITCH;
    bool was_hidden = lv_obj_has_flag(r->slot, LV_OBJ_FLAG_HIDDEN);
    if (was_hidden) {
        lv_anim_delete(r->slot, queue_slot_y_exec);
        lv_obj_set_y(r->slot, target_y);
        lv_obj_remove_flag(r->slot, LV_OBJ_FLAG_HIDDEN);
    } else if (lv_obj_get_y(r->slot) != target_y) {
        lv_anim_delete(r->slot, queue_slot_y_exec);
        if (allow_anim && abs(visual_pos - g_qdrag_cur_q) <= 8) {
            lv_anim_t a;
            lv_anim_init(&a);
            lv_anim_set_var(&a, r->slot);
            lv_anim_set_values(&a, lv_obj_get_y(r->slot), target_y);
            lv_anim_set_duration(&a, 110);
            lv_anim_set_path_cb(&a, lv_anim_path_ease_out);
            lv_anim_set_exec_cb(&a, queue_slot_y_exec);
            lv_anim_start(&a);
        } else {
            lv_obj_set_y(r->slot, target_y);
        }
    }

    if (!g_qswipe_active || g_qswipe_pool_idx != pool_idx) {
        lv_anim_delete(r->card, queue_card_x_exec);
        if (lv_obj_get_x(r->card) != 0) lv_obj_set_x(r->card, 0);
        if (lv_obj_get_style_clip_corner(r->slot, LV_PART_MAIN))
            lv_obj_set_style_clip_corner(r->slot, false, 0);
        lv_obj_set_style_bg_opa(r->slot, LV_OPA_TRANSP, 0);
        if (r->del_ic) lv_obj_add_flag(r->del_ic, LV_OBJ_FLAG_HIDDEN);
    }

    lv_obj_set_style_bg_color(r->card, lv_color_hex(cur ? p->row_active_bg : p->row_bg), 0);
    lv_obj_set_style_bg_opa(r->card, cur ? p->row_active_opa : p->row_opa, 0);
    lv_obj_set_style_bg_color(r->card, lv_color_hex(p->row_pressed), LV_STATE_PRESSED);
    if (!g_qdrag_active || g_qdrag_pool_idx != pool_idx) {
        lv_obj_set_style_border_width(r->card, cur ? 1 : 0, 0);
        lv_obj_set_style_border_color(r->card,
            lv_color_hex(g_queue_is_media_mode ? accent : p->row_active_border), 0);
        lv_obj_set_style_shadow_opa(r->card, 0, 0);
    }

    lv_obj_set_style_bg_color(r->badge, lv_color_hex(cur ? accent : p->num_bg), 0);
    lv_obj_set_style_bg_opa(r->badge, cur ? (g_queue_dark_mode ? 54 : 36) : LV_OPA_COVER, 0);
    if (cur) {
        lv_obj_add_flag(r->num_lbl, LV_OBJ_FLAG_HIDDEN);
        lv_obj_remove_flag(r->eq_ic, LV_OBJ_FLAG_HIDDEN);
        lv_obj_set_style_image_recolor(r->eq_ic, lv_color_hex(accent), 0);
    } else {
        lv_obj_add_flag(r->eq_ic, LV_OBJ_FLAG_HIDDEN);
        lv_obj_remove_flag(r->num_lbl, LV_OBJ_FLAG_HIDDEN);
        char nb[16];
        snprintf(nb, sizeof(nb), "%d", visual_pos + 1);
        if (strcmp(lv_label_get_text(r->num_lbl), nb) != 0)
            lv_label_set_text(r->num_lbl, nb);
        lv_obj_set_style_text_color(r->num_lbl, lv_color_hex(p->muted), 0);
    }

    int txt_w = g_queue_is_media_mode ? 380 : 334;
    if (strcmp(lv_label_get_text(r->title), t_title) != 0)
        lv_label_set_text(r->title, t_title);
    lv_obj_set_style_text_color(r->title, lv_color_hex(cur ? accent : p->title), 0);
    lv_obj_set_width(r->title, txt_w);

    if (strcmp(lv_label_get_text(r->artist), t_artist) != 0)
        lv_label_set_text(r->artist, t_artist);
    lv_obj_set_style_text_color(r->artist, lv_color_hex(p->muted), 0);
    lv_obj_set_width(r->artist, txt_w);

    if (g_queue_is_media_mode) {
        lv_obj_add_flag(r->dh, LV_OBJ_FLAG_HIDDEN);
    } else {
        lv_obj_remove_flag(r->dh, LV_OBJ_FLAG_HIDDEN);
        lv_obj_set_style_image_recolor(r->dh_ic, lv_color_hex(p->muted), 0);
    }

    r->bound_qpos = qpos;
    r->visual_pos = visual_pos;
}

static int queue_orig_for_visual(int v)
{
    if (!g_qdrag_active) return v;
    if (v == g_qdrag_cur_q) return -1; /* gap held by pinned dragged row */
    if (g_qdrag_orig_q < g_qdrag_cur_q) {
        if (v >= g_qdrag_orig_q && v < g_qdrag_cur_q) return v + 1;
        return v;
    } else if (g_qdrag_orig_q > g_qdrag_cur_q) {
        if (v > g_qdrag_cur_q && v <= g_qdrag_orig_q) return v - 1;
        return v;
    }
    return v;
}

static void queue_pool_render(bool force_rebind)
{
    if (!g_queue_list || !g_qpool_built) return;
    if (g_queue_total_count <= 0) {
        for (int k = 0; k < QUEUE_ROW_POOL; k++) {
            if (g_qpool[k].slot) lv_obj_add_flag(g_qpool[k].slot, LV_OBJ_FLAG_HIDDEN);
            g_qpool[k].bound_qpos = -1;
        }
        if (g_queue_spacer) lv_obj_set_size(g_queue_spacer, 1, 1);
        return;
    }

    queue_palette_t p = queue_palette(g_queue_dark_mode);
    uint32_t accent = p.accent;
    if (g_queue_is_media_mode) {
        np_ext_info_t ext;
        if (np_ext_get(&ext) == NP_EXT_MEDIA && ext.badge_color) accent = ext.badge_color;
    }

    int sy = (int) lv_obj_get_scroll_y(g_queue_list);
    if (sy < 0) sy = 0;
    int first = sy / QUEUE_ROW_PITCH - 2;
    if (first < 0) first = 0;
    int last = (sy + 540) / QUEUE_ROW_PITCH + 2;
    if (last >= g_queue_total_count) last = g_queue_total_count - 1;
    int max_slots = g_qdrag_active ? (QUEUE_ROW_POOL - 1) : QUEUE_ROW_POOL;
    if (last - first + 1 > max_slots) last = first + max_slots - 1;
    if (last >= g_queue_total_count) last = g_queue_total_count - 1;

    /* Map desired visual positions [first..last] to original queue indices. */
    int want_q[QUEUE_ROW_POOL];
    int want_v[QUEUE_ROW_POOL];
    int want_n = 0;
    for (int v = first; v <= last && want_n < max_slots; v++) {
        int oq = queue_orig_for_visual(v);
        if (oq < 0 || oq >= g_queue_total_count) continue;
        want_q[want_n] = oq;
        want_v[want_n] = v;
        want_n++;
    }

    bool pool_used[QUEUE_ROW_POOL];
    bool want_done[QUEUE_ROW_POOL];
    memset(pool_used, 0, sizeof(pool_used));
    memset(want_done, 0, sizeof(want_done));

    if (g_qdrag_active && g_qdrag_pool_idx >= 0 && g_qdrag_pool_idx < QUEUE_ROW_POOL)
        pool_used[g_qdrag_pool_idx] = true;

    /* Pass 1: Keep already-bound pool rows in place (smoothly shifting Y during drag). */
    for (int wi = 0; wi < want_n; wi++) {
        for (int k = 0; k < QUEUE_ROW_POOL; k++) {
            if (pool_used[k]) continue;
            if (g_qpool[k].bound_qpos == want_q[wi]) {
                pool_used[k] = true;
                want_done[wi] = true;
                if (force_rebind || g_qpool[k].visual_pos != want_v[wi] ||
                    lv_obj_has_flag(g_qpool[k].slot, LV_OBJ_FLAG_HIDDEN)) {
                    queue_bind_pool_row(k, want_q[wi], want_v[wi], &p, accent, g_qdrag_active);
                }
                break;
            }
        }
    }

    /* Pass 2: Assign free/recycled pool rows to newly visible queue items. */
    for (int wi = 0; wi < want_n; wi++) {
        if (want_done[wi]) continue;
        for (int k = 0; k < QUEUE_ROW_POOL; k++) {
            if (pool_used[k]) continue;
            pool_used[k] = true;
            want_done[wi] = true;
            /* Hidden first so newly recycled rows snap to Y without flying across screen */
            lv_obj_add_flag(g_qpool[k].slot, LV_OBJ_FLAG_HIDDEN);
            queue_bind_pool_row(k, want_q[wi], want_v[wi], &p, accent, false);
            break;
        }
    }

    /* Pass 3: Hide any unused pool slots. */
    for (int k = 0; k < QUEUE_ROW_POOL; k++) {
        if (!pool_used[k] && g_qpool[k].slot) {
            lv_anim_delete(g_qpool[k].slot, queue_slot_y_exec);
            lv_obj_add_flag(g_qpool[k].slot, LV_OBJ_FLAG_HIDDEN);
            g_qpool[k].bound_qpos = -1;
        }
    }

    if (g_qdrag_active && g_qdrag_pool_idx >= 0 && g_qdrag_pool_idx < QUEUE_ROW_POOL &&
        g_qpool[g_qdrag_pool_idx].slot) {
        lv_obj_move_foreground(g_qpool[g_qdrag_pool_idx].slot);
    }
}

static void queue_drag_update_pos(void)
{
    if (!g_qdrag_active || g_qdrag_pool_idx < 0 || g_qdrag_pool_idx >= QUEUE_ROW_POOL) return;
    int dy = g_qdrag_last_pt_y - g_qdrag_start_pt_y;
    int cur_y = g_qdrag_base_y + dy;
    int max_y = (g_queue_total_count - 1) * QUEUE_ROW_PITCH;
    if (max_y < 0) max_y = 0;
    if (cur_y < 0) cur_y = 0;
    if (cur_y > max_y) cur_y = max_y;
    g_qdrag_cur_y = cur_y;
    if (g_qpool[g_qdrag_pool_idx].slot)
        lv_obj_set_y(g_qpool[g_qdrag_pool_idx].slot, cur_y);

    int target = (cur_y + QUEUE_ROW_PITCH / 2) / QUEUE_ROW_PITCH;
    if (target < 0) target = 0;
    if (target >= g_queue_total_count) target = g_queue_total_count - 1;
    if (target != g_qdrag_cur_q) {
        g_qdrag_cur_q = target;
        queue_pool_render(false);
    }
}

static void queue_drag_scroll_timer_cb(lv_timer_t * t)
{
    (void) t;
    if (!g_qdrag_active || !g_queue_list || !g_queue_sheet_open) {
        if (g_qdrag_scroll_timer) {
            lv_timer_delete(g_qdrag_scroll_timer);
            g_qdrag_scroll_timer = NULL;
        }
        return;
    }
    int list_top = 152 + 86;
    int list_bot = 152 + 86 + 540;
    int sy = (int) lv_obj_get_scroll_y(g_queue_list);
    int max_sy = g_queue_total_count * QUEUE_ROW_PITCH + 44 - 540;
    if (max_sy < 0) max_sy = 0;

    int step = 0;
    if (g_qdrag_last_pt_y < list_top + 68 && sy > 0) {
        int dist = (list_top + 68) - g_qdrag_last_pt_y;
        step = -(6 + dist / 5);
        if (step < -22) step = -22;
    } else if (g_qdrag_last_pt_y > list_bot - 68 && sy < max_sy) {
        int dist = g_qdrag_last_pt_y - (list_bot - 68);
        step = 6 + dist / 5;
        if (step > 22) step = 22;
    }
    if (step != 0) {
        int ns = sy + step;
        if (ns < 0) ns = 0;
        if (ns > max_sy) ns = max_sy;
        if (ns != sy) {
            lv_obj_scroll_to_y(g_queue_list, ns, LV_ANIM_OFF);
            g_qdrag_base_y += (ns - sy);
            queue_drag_update_pos();
            queue_pool_render(false);
        }
    }
}

static void queue_drag_handle_cb(lv_event_t * e)
{
    lv_event_code_t code = lv_event_get_code(e);
    int pool_idx = (int) (intptr_t) lv_event_get_user_data(e);
    if (pool_idx < 0 || pool_idx >= QUEUE_ROW_POOL) return;
    queue_pool_row_t * r = &g_qpool[pool_idx];
    lv_indev_t * indev = lv_event_get_indev(e);
    lv_point_t pt = {0, 0};
    if (indev) lv_indev_get_point(indev, &pt);

    if (code == LV_EVENT_PRESSED) {
        lv_event_stop_bubbling(e);
        if (g_qswipe_active || g_queue_is_media_mode || r->bound_qpos < 0) return;
        if (g_queue_list) {
            lv_obj_stop_scroll_anim(g_queue_list);
            lv_obj_clear_flag(g_queue_list, LV_OBJ_FLAG_SCROLLABLE);
        }
        g_qdrag_active = true;
        g_qdrag_pool_idx = pool_idx;
        g_qdrag_orig_q = r->bound_qpos;
        g_qdrag_cur_q = r->bound_qpos;
        g_qdrag_start_pt_y = pt.y;
        g_qdrag_last_pt_y = pt.y;
        g_qdrag_base_y = lv_obj_get_y(r->slot);
        g_qdrag_cur_y = g_qdrag_base_y;
        lv_anim_delete(r->slot, queue_slot_y_exec);
        lv_obj_move_foreground(r->slot);
        queue_palette_t p = queue_palette(g_queue_dark_mode);
        lv_obj_set_style_border_width(r->card, 2, 0);
        lv_obj_set_style_border_color(r->card, lv_color_hex(p.accent), 0);
        lv_obj_set_style_shadow_width(r->card, 18, 0);
        lv_obj_set_style_shadow_color(r->card, lv_color_black(), 0);
        lv_obj_set_style_shadow_opa(r->card, 90, 0);
        if (!g_qdrag_scroll_timer)
            g_qdrag_scroll_timer = lv_timer_create(queue_drag_scroll_timer_cb, 25, NULL);
    } else if (code == LV_EVENT_PRESSING) {
        if (!g_qdrag_active || pool_idx != g_qdrag_pool_idx) return;
        lv_event_stop_bubbling(e);
        g_qdrag_last_pt_y = pt.y;
        queue_drag_update_pos();
    } else if (code == LV_EVENT_RELEASED || code == LV_EVENT_PRESS_LOST) {
        if (!g_qdrag_active || pool_idx != g_qdrag_pool_idx) return;
        lv_event_stop_bubbling(e);
        if (g_qdrag_scroll_timer) {
            lv_timer_delete(g_qdrag_scroll_timer);
            g_qdrag_scroll_timer = NULL;
        }
        int from_q = g_qdrag_orig_q;
        int to_q = g_qdrag_cur_q;
        g_qdrag_active = false;
        g_qdrag_pool_idx = -1;
        if (g_queue_list) lv_obj_add_flag(g_queue_list, LV_OBJ_FLAG_SCROLLABLE);

        if (from_q != to_q && from_q >= 0 && from_q < g_queue_total_count &&
            to_q >= 0 && to_q < g_queue_total_count) {
            int moved = g_queue_indices[from_q];
            if (from_q < to_q) {
                for (int i = from_q; i < to_q; i++) g_queue_indices[i] = g_queue_indices[i + 1];
            } else {
                for (int i = from_q; i > to_q; i--) g_queue_indices[i] = g_queue_indices[i - 1];
            }
            g_queue_indices[to_q] = moved;
            if (g_queue_cur_pos == from_q) g_queue_cur_pos = to_q;
            else if (from_q < g_queue_cur_pos && to_q >= g_queue_cur_pos) g_queue_cur_pos--;
            else if (from_q > g_queue_cur_pos && to_q <= g_queue_cur_pos) g_queue_cur_pos++;
            /* Keep this pool row bound to its new queue position (ZERO object deletion!) */
            r->bound_qpos = to_q;
            r->visual_pos = to_q;
            lv_obj_set_y(r->slot, to_q * QUEUE_ROW_PITCH);
            for (int k = 0; k < QUEUE_ROW_POOL; k++) {
                if (k != pool_idx) g_qpool[k].bound_qpos = -1;
            }
            shelf_audio_command("queue_move %d %d", from_q, to_q);
            queue_pool_render(true);
        } else {
            bool cur = (from_q == g_queue_cur_pos);
            lv_obj_set_style_border_width(r->card, cur ? 1 : 0, 0);
            lv_obj_set_style_shadow_opa(r->card, 0, 0);
            lv_anim_t a;
            lv_anim_init(&a);
            lv_anim_set_var(&a, r->slot);
            lv_anim_set_values(&a, lv_obj_get_y(r->slot), from_q * QUEUE_ROW_PITCH);
            lv_anim_set_duration(&a, 140);
            lv_anim_set_path_cb(&a, lv_anim_path_ease_out);
            lv_anim_set_exec_cb(&a, queue_slot_y_exec);
            lv_anim_start(&a);
            queue_pool_render(true);
        }
    }
}

static void queue_swipe_reset_done(lv_anim_t * a)
{
    int pool_idx = (int) (intptr_t) lv_anim_get_user_data(a);
    if (pool_idx < 0 || pool_idx >= QUEUE_ROW_POOL) return;
    if (g_qpool[pool_idx].slot) {
        lv_obj_set_style_clip_corner(g_qpool[pool_idx].slot, false, 0);
        lv_obj_set_style_bg_opa(g_qpool[pool_idx].slot, LV_OPA_TRANSP, 0);
    }
    if (g_qpool[pool_idx].del_ic)
        lv_obj_add_flag(g_qpool[pool_idx].del_ic, LV_OBJ_FLAG_HIDDEN);
}

static void queue_swipe_delete_done(lv_anim_t * a)
{
    int pool_idx = (int) (intptr_t) lv_anim_get_user_data(a);
    if (pool_idx < 0 || pool_idx >= QUEUE_ROW_POOL) return;
    int qpos = g_qpool[pool_idx].bound_qpos;
    if (g_qpool[pool_idx].card) lv_obj_set_x(g_qpool[pool_idx].card, 0);
    if (g_qpool[pool_idx].slot) {
        lv_obj_set_style_clip_corner(g_qpool[pool_idx].slot, false, 0);
        lv_obj_set_style_bg_opa(g_qpool[pool_idx].slot, LV_OPA_TRANSP, 0);
    }
    if (g_qpool[pool_idx].del_ic) lv_obj_add_flag(g_qpool[pool_idx].del_ic, LV_OBJ_FLAG_HIDDEN);
    if (qpos < 0 || qpos >= g_queue_total_count) return;
    for (int i = qpos; i + 1 < g_queue_total_count; i++)
        g_queue_indices[i] = g_queue_indices[i + 1];
    g_queue_total_count--;
    if (g_queue_cur_pos > qpos) g_queue_cur_pos--;
    else if (g_queue_cur_pos >= g_queue_total_count) g_queue_cur_pos = g_queue_total_count - 1;
    shelf_audio_command("queue_remove %d", qpos);
    for (int k = 0; k < QUEUE_ROW_POOL; k++) g_qpool[k].bound_qpos = -1;
    if (g_queue_total_count <= 0) {
        if (g_queue_spacer) lv_obj_set_size(g_queue_spacer, 1, 1);
        if (g_queue_empty_box) lv_obj_remove_flag(g_queue_empty_box, LV_OBJ_FLAG_HIDDEN);
        queue_pool_render(true);
    } else {
        if (g_queue_spacer)
            lv_obj_set_size(g_queue_spacer, 1, g_queue_total_count * QUEUE_ROW_PITCH + 44);
        queue_pool_render(true);
    }
}

static void queue_card_swipe_cb(lv_event_t * e)
{
    lv_event_code_t code = lv_event_get_code(e);
    int pool_idx = (int) (intptr_t) lv_event_get_user_data(e);
    if (pool_idx < 0 || pool_idx >= QUEUE_ROW_POOL) return;
    queue_pool_row_t * r = &g_qpool[pool_idx];
    lv_indev_t * indev = lv_event_get_indev(e);
    lv_point_t pt = {0, 0};
    if (indev) lv_indev_get_point(indev, &pt);

    if (code == LV_EVENT_PRESSED) {
        g_qswipe_active = false;
        g_qswipe_fired = false;
        g_qswipe_pool_idx = pool_idx;
        g_qswipe_x0 = pt.x;
        g_qswipe_y0 = pt.y;
        g_qswipe_last_dx = 0;
    } else if (code == LV_EVENT_PRESSING) {
        if (g_qdrag_active || g_queue_is_media_mode || pool_idx != g_qswipe_pool_idx || r->bound_qpos < 0)
            return;
        int dx = pt.x - g_qswipe_x0;
        int dy = pt.y - g_qswipe_y0;
        if (!g_qswipe_active) {
            if (dx > 16 && dx * 2 > abs(dy) * 3) {
                g_qswipe_active = true;
                g_qswipe_fired = true;
                if (g_queue_list) {
                    lv_obj_stop_scroll_anim(g_queue_list);
                    lv_obj_clear_flag(g_queue_list, LV_OBJ_FLAG_SCROLLABLE);
                }
                lv_obj_set_style_clip_corner(r->slot, true, 0);
                lv_obj_set_style_bg_color(r->slot, lv_color_hex(0xD93848), 0);
                lv_obj_set_style_bg_opa(r->slot, LV_OPA_COVER, 0);
                lv_obj_remove_flag(r->del_ic, LV_OBJ_FLAG_HIDDEN);
            }
        }
        if (g_qswipe_active) {
            int cx = dx < 0 ? 0 : (dx > QUEUE_ROW_W ? QUEUE_ROW_W : dx);
            g_qswipe_last_dx = cx;
            lv_obj_set_x(r->card, cx);
        }
    } else if (code == LV_EVENT_RELEASED || code == LV_EVENT_PRESS_LOST) {
        if (!g_qswipe_active || pool_idx != g_qswipe_pool_idx) return;
        g_qswipe_active = false;
        g_qswipe_pool_idx = -1;
        if (g_queue_list) lv_obj_add_flag(g_queue_list, LV_OBJ_FLAG_SCROLLABLE);
        if (code == LV_EVENT_RELEASED && g_qswipe_last_dx >= 115) {
            lv_anim_t a;
            lv_anim_init(&a);
            lv_anim_set_var(&a, r->card);
            lv_anim_set_values(&a, lv_obj_get_x(r->card), QUEUE_ROW_W);
            lv_anim_set_duration(&a, 150);
            lv_anim_set_path_cb(&a, lv_anim_path_ease_in);
            lv_anim_set_exec_cb(&a, queue_card_x_exec);
            lv_anim_set_user_data(&a, (void *) (intptr_t) pool_idx);
            lv_anim_set_completed_cb(&a, queue_swipe_delete_done);
            lv_anim_start(&a);
        } else {
            lv_anim_t a;
            lv_anim_init(&a);
            lv_anim_set_var(&a, r->card);
            lv_anim_set_values(&a, lv_obj_get_x(r->card), 0);
            lv_anim_set_duration(&a, 170);
            lv_anim_set_path_cb(&a, lv_anim_path_ease_out);
            lv_anim_set_exec_cb(&a, queue_card_x_exec);
            lv_anim_set_user_data(&a, (void *) (intptr_t) pool_idx);
            lv_anim_set_completed_cb(&a, queue_swipe_reset_done);
            lv_anim_start(&a);
        }
    } else if (code == LV_EVENT_SHORT_CLICKED) {
        lv_event_stop_bubbling(e);
        if (g_qswipe_fired || g_qdrag_active) {
            g_qswipe_fired = false;
            return;
        }
        int qpos = r->bound_qpos;
        if (qpos < 0 || qpos >= g_queue_total_count) return;
        if (g_queue_is_media_mode) {
            shelf_media_play_index(qpos);
            queue_close();
        } else {
            music_take_local_focus();
            shelf_audio_command("queue_play %d", qpos);
        }
    }
}

static void queue_list_scroll_cb(lv_event_t * e)
{
    if (lv_event_get_code(e) != LV_EVENT_SCROLL || !g_queue_list) return;
    if (g_qdrag_active || g_qswipe_active) return;
    queue_pool_render(false);
}

static void queue_refresh_cb(lv_event_t * e);

static void queue_pool_build_once(void)
{
    if (!g_queue_list || g_qpool_built) return;
    queue_meta_cache_clear();

    g_queue_spacer = ui_obj(g_queue_list, 0, 0, 1, 1);
    lv_obj_clear_flag(g_queue_spacer, LV_OBJ_FLAG_CLICKABLE);

    /* Static empty-state view (toggled via HIDDEN flag, never cleaned) */
    g_queue_empty_box = ui_obj(g_queue_list, 0, 0, QUEUE_ROW_W, 320);
    lv_obj_clear_flag(g_queue_empty_box, LV_OBJ_FLAG_CLICKABLE);
    g_queue_empty_ic = shelf_icon_create(g_queue_empty_box, "queue_music", (QUEUE_ROW_W - 40) / 2, 112, 40);
    lv_obj_set_style_image_recolor_opa(g_queue_empty_ic, 160, 0);
    g_queue_empty_msg = lv_label_create(g_queue_empty_box);
    lv_label_set_text(g_queue_empty_msg, TR("当前播放队列为空\n从歌曲或专辑点歌后会生成队列"));
    set_font(g_queue_empty_msg, g_font_14);
    lv_obj_set_style_text_align(g_queue_empty_msg, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_pos(g_queue_empty_msg, 0, 166);
    lv_obj_set_size(g_queue_empty_msg, QUEUE_ROW_W, 56);
    g_queue_empty_btn = ui_obj(g_queue_empty_box, (QUEUE_ROW_W - 260) / 2, 240, 260, 48);
    lv_obj_add_flag(g_queue_empty_btn, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(g_queue_empty_btn, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_set_style_bg_color(g_queue_empty_btn, lv_color_hex(LIGHT_PRIMARY), 0);
    lv_obj_set_style_bg_color(g_queue_empty_btn, lv_color_hex(0x4F378B), LV_STATE_PRESSED);
    lv_obj_set_style_bg_opa(g_queue_empty_btn, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(g_queue_empty_btn, 24, 0);
    lv_obj_add_event_cb(g_queue_empty_btn, queue_refresh_cb, LV_EVENT_SHORT_CLICKED, NULL);
    lv_obj_t * al = lv_label_create(g_queue_empty_btn);
    lv_label_set_text(al, TR("播放全部曲库歌曲"));
    set_font(al, g_font_14);
    lv_obj_set_style_text_color(al, lv_color_white(), 0);
    lv_obj_center(al);
    lv_obj_add_flag(g_queue_empty_box, LV_OBJ_FLAG_HIDDEN);

    /* Create the 12 reusable row objects ONCE. */
    for (int k = 0; k < QUEUE_ROW_POOL; k++) {
        queue_pool_row_t * r = &g_qpool[k];
        memset(r, 0, sizeof(*r));
        r->bound_qpos = -1;
        r->visual_pos = -1;

        r->slot = ui_obj(g_queue_list, 0, 0, QUEUE_ROW_W, QUEUE_ROW_H);
        lv_obj_clear_flag(r->slot, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_set_style_bg_opa(r->slot, LV_OPA_TRANSP, 0);
        lv_obj_set_style_radius(r->slot, 22, 0);
        /* clip_corner stays OFF at rest (zero offscreen ARGB8888 layers & enables Scroll-Blit);
         * enabled dynamically ONLY on the single row actively being right-swiped. */
        lv_obj_add_flag(r->slot, LV_OBJ_FLAG_HIDDEN);

        r->del_ic = shelf_icon_create(r->slot, "delete_sweep", 22, 26, 24);
        lv_obj_set_style_image_recolor(r->del_ic, lv_color_white(), 0);
        lv_obj_set_style_image_recolor_opa(r->del_ic, LV_OPA_COVER, 0);
        lv_obj_add_flag(r->del_ic, LV_OBJ_FLAG_HIDDEN);

        r->card = ui_obj(r->slot, 0, 0, QUEUE_ROW_W, QUEUE_ROW_H);
        lv_obj_add_flag(r->card, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_clear_flag(r->card, LV_OBJ_FLAG_GESTURE_BUBBLE);
        lv_obj_set_style_radius(r->card, 22, 0);
        lv_obj_add_event_cb(r->card, queue_card_swipe_cb, LV_EVENT_PRESSED, (void *) (intptr_t) k);
        lv_obj_add_event_cb(r->card, queue_card_swipe_cb, LV_EVENT_PRESSING, (void *) (intptr_t) k);
        lv_obj_add_event_cb(r->card, queue_card_swipe_cb, LV_EVENT_RELEASED, (void *) (intptr_t) k);
        lv_obj_add_event_cb(r->card, queue_card_swipe_cb, LV_EVENT_PRESS_LOST, (void *) (intptr_t) k);
        lv_obj_add_event_cb(r->card, queue_card_swipe_cb, LV_EVENT_SHORT_CLICKED, (void *) (intptr_t) k);

        r->badge = ui_obj(r->card, 14, 19, 38, 38);
        lv_obj_clear_flag(r->badge, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_set_style_radius(r->badge, 12, 0);
        r->eq_ic = shelf_icon_create(r->badge, "graphic_eq", 9, 9, 20);
        lv_obj_set_style_image_recolor_opa(r->eq_ic, LV_OPA_COVER, 0);
        lv_obj_add_flag(r->eq_ic, LV_OBJ_FLAG_HIDDEN);
        r->num_lbl = lv_label_create(r->badge);
        lv_label_set_text(r->num_lbl, "");
        set_font(r->num_lbl, g_font_14);
        lv_obj_center(r->num_lbl);

        r->title = lv_label_create(r->card);
        lv_label_set_text(r->title, "");
        set_font(r->title, g_font_18 ? g_font_18 : g_font_14);
        lv_label_set_long_mode(r->title, LV_LABEL_LONG_MODE_DOTS);
        lv_obj_set_pos(r->title, 64, 12);
        lv_obj_set_size(r->title, 334, 26);

        r->artist = lv_label_create(r->card);
        lv_label_set_text(r->artist, "");
        set_font(r->artist, g_font_14);
        lv_label_set_long_mode(r->artist, LV_LABEL_LONG_MODE_DOTS);
        lv_obj_set_pos(r->artist, 64, 42);
        lv_obj_set_size(r->artist, 334, 22);

        r->dh = ui_obj(r->card, QUEUE_ROW_W - 56, 8, 52, 60);
        lv_obj_add_flag(r->dh, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_clear_flag(r->dh, LV_OBJ_FLAG_GESTURE_BUBBLE);
        lv_obj_set_ext_click_area(r->dh, 6);
        lv_obj_set_style_bg_opa(r->dh, LV_OPA_TRANSP, 0);
        lv_obj_add_event_cb(r->dh, queue_drag_handle_cb, LV_EVENT_PRESSED, (void *) (intptr_t) k);
        lv_obj_add_event_cb(r->dh, queue_drag_handle_cb, LV_EVENT_PRESSING, (void *) (intptr_t) k);
        lv_obj_add_event_cb(r->dh, queue_drag_handle_cb, LV_EVENT_RELEASED, (void *) (intptr_t) k);
        lv_obj_add_event_cb(r->dh, queue_drag_handle_cb, LV_EVENT_PRESS_LOST, (void *) (intptr_t) k);
        r->dh_ic = shelf_icon_create(r->dh, "drag_handle", 14, 18, 24);
        lv_obj_clear_flag(r->dh_ic, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_set_style_image_recolor_opa(r->dh_ic, 195, 0);
    }
    g_qpool_built = true;
}

static void queue_refresh(void)
{
    if (!g_queue_list || g_qdrag_active || g_qswipe_active) return;
    queue_pool_build_once();
    queue_palette_t p = queue_palette(g_queue_dark_mode);
    np_ext_refresh_states();
    np_ext_info_t ext;
    np_ext_kind_t ek = np_ext_get(&ext);

    bool scroll_to_cur = (g_queue_last_count < 0);
    if (ek == NP_EXT_MEDIA && shelf_media_queue_count() > 0) {
        queue_sync_mode_chip(NULL, true);
        int count = shelf_media_queue_count();
        int cur_idx = shelf_media_queue_index();
        if (cur_idx != g_queue_last_media_idx) scroll_to_cur = true;
        g_queue_last_media_idx = cur_idx;
        g_queue_last_media_seq = g_media_st.seq;
        g_queue_is_media_mode = true;
        g_queue_total_count = count > QUEUE_MAX_DOM ? QUEUE_MAX_DOM : count;
        g_queue_cur_pos = cur_idx;
        if (g_queue_empty_box) lv_obj_add_flag(g_queue_empty_box, LV_OBJ_FLAG_HIDDEN);
        if (g_queue_spacer)
            lv_obj_set_size(g_queue_spacer, 1, g_queue_total_count * QUEUE_ROW_PITCH + 44);
        if (scroll_to_cur && cur_idx >= 0 && cur_idx < g_queue_total_count) {
            int sy = cur_idx * QUEUE_ROW_PITCH - 120;
            if (sy < 0) sy = 0;
            lv_obj_scroll_to_y(g_queue_list, sy, LV_ANIM_OFF);
        }
        queue_pool_render(true);
        return;
    }

    shelf_audio_state_t st;
    bool have = shelf_audio_read_state(&st);
    queue_sync_mode_chip(have ? &st : NULL, false);
    g_queue_is_media_mode = false;
    int count = 0;
    if (have && st.queue > 0)
        shelf_audio_read_queue(g_queue_indices, QUEUE_MAX_DOM, &count);
    if (count > QUEUE_MAX_DOM) count = QUEUE_MAX_DOM;
    if (count != g_queue_total_count) scroll_to_cur = true;
    g_queue_total_count = count;
    g_queue_last_count = have ? st.queue : 0;
    g_queue_last_qpos = have ? st.qpos : -1;
    g_queue_last_state = have ? st.state : -1;
    g_queue_last_track = have ? st.track : -1;
    g_queue_cur_pos = (have && st.state != SHELF_AUDIO_STOPPED) ? st.qpos : -1;

    if (count == 0) {
        if (g_queue_empty_box) {
            lv_obj_remove_flag(g_queue_empty_box, LV_OBJ_FLAG_HIDDEN);
            if (g_queue_empty_ic) lv_obj_set_style_image_recolor(g_queue_empty_ic, lv_color_hex(p.muted), 0);
            if (g_queue_empty_msg) lv_obj_set_style_text_color(g_queue_empty_msg, lv_color_hex(p.muted), 0);
            if (g_queue_empty_btn) {
                if (have && st.total > 0) lv_obj_remove_flag(g_queue_empty_btn, LV_OBJ_FLAG_HIDDEN);
                else lv_obj_add_flag(g_queue_empty_btn, LV_OBJ_FLAG_HIDDEN);
            }
        }
        lv_obj_scroll_to_y(g_queue_list, 0, LV_ANIM_OFF);
        queue_pool_render(true);
        return;
    }

    if (g_queue_empty_box) lv_obj_add_flag(g_queue_empty_box, LV_OBJ_FLAG_HIDDEN);
    if (g_queue_spacer)
        lv_obj_set_size(g_queue_spacer, 1, count * QUEUE_ROW_PITCH + 44);
    if (scroll_to_cur && g_queue_cur_pos >= 0 && g_queue_cur_pos < count) {
        int sy = g_queue_cur_pos * QUEUE_ROW_PITCH - 120;
        if (sy < 0) sy = 0;
        lv_obj_scroll_to_y(g_queue_list, sy, LV_ANIM_OFF);
    }
    queue_pool_render(true);
}

static void queue_backdrop_cb(lv_event_t * e)
{
    (void) e;
    queue_close();
}

static void queue_card_cb(lv_event_t * e)
{
    lv_event_stop_bubbling(e);
}

static void queue_close_cb(lv_event_t * e)
{
    lv_event_stop_bubbling(e);
    queue_close();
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
    music_take_local_focus();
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
    if (np_ext_get(NULL) == NP_EXT_MEDIA) {
        shelf_media_suspend_audio();
        if (g_queue_confirm) lv_obj_add_flag(g_queue_confirm, LV_OBJ_FLAG_HIDDEN);
        queue_close();
        if (g_wps_overlay_mode) close_wps();
        return;
    }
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
    if (e) lv_event_stop_bubbling(e);
    if (!g_queue_confirm) return;
    queue_palette_t p = queue_palette(g_queue_dark_mode);
    lv_obj_clean(g_queue_confirm);
    lv_obj_add_flag(g_queue_confirm, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_bg_color(g_queue_confirm, lv_color_hex(0x000000), 0);
    lv_obj_set_style_bg_opa(g_queue_confirm, 145, 0);
    lv_obj_add_event_cb(g_queue_confirm, queue_confirm_cancel_cb,
                        LV_EVENT_SHORT_CLICKED, NULL);
    lv_obj_t * card = ui_obj(g_queue_confirm, 40, 270, 400, 218);
    lv_obj_add_flag(card, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(card, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_set_style_bg_color(card, lv_color_hex(p.card_bg), 0);
    lv_obj_set_style_bg_opa(card, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(card, 28, 0);
    lv_obj_set_style_border_width(card, 1, 0);
    lv_obj_set_style_border_color(card, lv_color_hex(p.card_border), 0);
    lv_obj_set_style_border_opa(card, p.card_border_opa, 0);
    lv_obj_add_event_cb(card, queue_confirm_card_cb, LV_EVENT_SHORT_CLICKED, NULL);

    lv_obj_t * t = lv_label_create(card);
    lv_label_set_text(t, TR("清空播放队列？"));
    set_font(t, g_font_24 ? g_font_24 : g_font_18);
    lv_label_set_long_mode(t, LV_LABEL_LONG_MODE_DOTS);
    lv_obj_set_width(t, 348);
    lv_obj_set_style_text_color(t, lv_color_hex(p.title), 0);
    lv_obj_set_pos(t, 26, 26);

    lv_obj_t * s = lv_label_create(card);
    lv_label_set_text(s, TR("将停止当前播放并清空队列中的曲目"));
    set_font(s, g_font_14);
    lv_label_set_long_mode(s, LV_LABEL_LONG_MODE_WRAP);
    lv_obj_set_width(s, 348);
    lv_obj_set_style_text_color(s, lv_color_hex(p.muted), 0);
    lv_obj_set_pos(s, 26, 66);

    lv_obj_t * cancel = ui_obj(card, 24, 144, 168, 50);
    lv_obj_add_flag(cancel, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(cancel, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_set_style_bg_color(cancel, lv_color_hex(p.chip_bg), 0);
    lv_obj_set_style_bg_color(cancel, lv_color_hex(p.chip_pressed), LV_STATE_PRESSED);
    lv_obj_set_style_bg_opa(cancel, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(cancel, 25, 0);
    lv_obj_add_event_cb(cancel, queue_confirm_cancel_cb, LV_EVENT_SHORT_CLICKED, NULL);
    lv_obj_t * cl = lv_label_create(cancel);
    lv_label_set_text(cl, TR("取消"));
    set_font(cl, g_font_14);
    lv_obj_set_style_text_color(cl, lv_color_hex(p.title), 0);
    lv_obj_center(cl);

    lv_obj_t * ok = ui_obj(card, 208, 144, 168, 50);
    lv_obj_add_flag(ok, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(ok, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_set_style_bg_color(ok, lv_color_hex(0xD93848), 0);
    lv_obj_set_style_bg_color(ok, lv_color_hex(0xB32836), LV_STATE_PRESSED);
    lv_obj_set_style_bg_opa(ok, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(ok, 25, 0);
    lv_obj_add_event_cb(ok, queue_clear_confirm_cb, LV_EVENT_SHORT_CLICKED, NULL);
    lv_obj_t * ol = lv_label_create(ok);
    lv_label_set_text(ol, TR("清空队列"));
    set_font(ol, g_font_14);
    lv_obj_set_style_text_color(ol, lv_color_white(), 0);
    lv_obj_center(ol);

    lv_obj_remove_flag(g_queue_confirm, LV_OBJ_FLAG_HIDDEN);
    lv_obj_move_foreground(g_queue_confirm);
}

static void queue_build(void)
{
    if (g_queue_sheet) return;
    /* Mount backdrop & opaque card directly on lv_layer_top() so LVGL's
     * sb_popup_card_scan() shields g_queue_list from WPS behind it and enables
     * full hardware-speed Scroll-Blit! */
    lv_obj_t * top = lv_layer_top();
    if (!top) return;
    g_queue_sheet = ui_obj(top, 0, 0, SHELF_W, SHELF_H);
    lv_obj_add_flag(g_queue_sheet, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_bg_color(g_queue_sheet, lv_color_hex(0x000000), 0);
    lv_obj_set_style_bg_opa(g_queue_sheet, 0, 0);
    lv_obj_add_event_cb(g_queue_sheet, queue_backdrop_cb, LV_EVENT_SHORT_CLICKED, NULL);

    /* Height 680 extends 32px past bottom edge so bottom corners stay square and
     * g_queue_list fits strictly inside the rounded interior for Scroll-Blit. */
    lv_obj_t * card = ui_obj(top, 0, 152, SHELF_W, 680);
    g_queue_card = card;
    lv_obj_add_flag(card, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(card, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_set_style_radius(card, 32, 0);
    lv_obj_set_style_border_width(card, 1, 0);
    lv_obj_add_event_cb(card, queue_card_cb, LV_EVENT_SHORT_CLICKED, NULL);

    /* Top drag handle & swipe-down dismiss strip */
    lv_obj_t * hdr_drag = ui_obj(card, 0, 0, SHELF_W, 84);
    lv_obj_add_flag(hdr_drag, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(hdr_drag, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_add_event_cb(hdr_drag, queue_header_drag_cb, LV_EVENT_PRESSED, NULL);
    lv_obj_add_event_cb(hdr_drag, queue_header_drag_cb, LV_EVENT_PRESSING, NULL);
    lv_obj_add_event_cb(hdr_drag, queue_header_drag_cb, LV_EVENT_RELEASED, NULL);
    lv_obj_add_event_cb(hdr_drag, queue_header_drag_cb, LV_EVENT_PRESS_LOST, NULL);

    g_queue_handle = ui_obj(hdr_drag, (SHELF_W - 44) / 2, 12, 44, 4);
    lv_obj_clear_flag(g_queue_handle, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_bg_opa(g_queue_handle, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(g_queue_handle, 2, 0);

    g_queue_title_lbl = lv_label_create(hdr_drag);
    lv_label_set_text(g_queue_title_lbl, TR("播放队列"));
    set_font(g_queue_title_lbl, g_font_24 ? g_font_24 : g_font_18);
    lv_obj_set_pos(g_queue_title_lbl, 22, 32);
    g_queue_count_label = NULL;

    /* Pure-icon Playback Mode / Shuffle button (slightly enlarged 48x48) */
    g_queue_mode_btn = ui_obj(card, 290, 24, 48, 48);
    lv_obj_add_flag(g_queue_mode_btn, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(g_queue_mode_btn, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_set_style_bg_opa(g_queue_mode_btn, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(g_queue_mode_btn, 24, 0);
    lv_obj_add_event_cb(g_queue_mode_btn, queue_mode_btn_cb, LV_EVENT_SHORT_CLICKED, NULL);
    g_queue_mode_ic = shelf_icon_create(g_queue_mode_btn, "repeat", 12, 12, 24);
    lv_obj_clear_flag(g_queue_mode_ic, LV_OBJ_FLAG_CLICKABLE);
    g_queue_mode_lbl = NULL;

    /* Clean circular Clear icon button */
    g_queue_clear_btn = ui_obj(card, 350, 26, 44, 44);
    lv_obj_add_flag(g_queue_clear_btn, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(g_queue_clear_btn, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_set_style_bg_opa(g_queue_clear_btn, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(g_queue_clear_btn, 22, 0);
    lv_obj_add_event_cb(g_queue_clear_btn, queue_clear_cb, LV_EVENT_SHORT_CLICKED, NULL);
    g_queue_clear_ic = shelf_icon_create(g_queue_clear_btn, "delete_sweep", 11, 11, 22);

    /* Clean circular Close chevron button */
    g_queue_close_btn = ui_obj(card, 406, 26, 44, 44);
    lv_obj_add_flag(g_queue_close_btn, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(g_queue_close_btn, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_set_style_bg_opa(g_queue_close_btn, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(g_queue_close_btn, 22, 0);
    lv_obj_add_event_cb(g_queue_close_btn, queue_close_cb, LV_EVENT_SHORT_CLICKED, NULL);
    g_queue_close_ic = shelf_icon_create(g_queue_close_btn, "expand_more", 11, 11, 22);

    g_queue_list = lv_obj_create(card);
    lv_obj_remove_style_all(g_queue_list);
    lv_obj_set_pos(g_queue_list, 10, 86);
    lv_obj_set_size(g_queue_list, QUEUE_ROW_W, 540);
    lv_obj_set_style_bg_opa(g_queue_list, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(g_queue_list, 0, 0);
    lv_obj_set_style_pad_all(g_queue_list, 0, 0);
    lv_obj_add_flag(g_queue_list, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_clear_flag(g_queue_list, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_set_scroll_dir(g_queue_list, LV_DIR_VER);
    lv_obj_set_scrollbar_mode(g_queue_list, LV_SCROLLBAR_MODE_OFF);
    lv_obj_set_scroll_blit(g_queue_list, true);
    lv_obj_add_event_cb(g_queue_list, queue_list_scroll_cb, LV_EVENT_SCROLL, NULL);
    queue_pool_build_once();

    g_queue_confirm = ui_obj(top, 0, 0, SHELF_W, SHELF_H);
    lv_obj_add_flag(g_queue_confirm, LV_OBJ_FLAG_HIDDEN);
    lv_obj_add_flag(card, LV_OBJ_FLAG_HIDDEN);
    lv_obj_add_flag(g_queue_sheet, LV_OBJ_FLAG_HIDDEN);
}

static void queue_open(void)
{
    if (!g_queue_sheet) queue_build();
    if (!g_queue_sheet) return;
    /* Adaptive light/dark theme: dark M3 from WPS, light M3 from Music Home. */
    queue_apply_theme(g_wps_open);
    g_queue_sheet_open = true;
    lv_obj_remove_flag(g_queue_sheet, LV_OBJ_FLAG_HIDDEN);
    if (g_queue_card) lv_obj_remove_flag(g_queue_card, LV_OBJ_FLAG_HIDDEN);
    lv_obj_move_foreground(g_queue_sheet);
    if (g_queue_card) lv_obj_move_foreground(g_queue_card);
    shelf_ui_raise_home_bar();
    if (g_queue_confirm) lv_obj_add_flag(g_queue_confirm, LV_OBJ_FLAG_HIDDEN);
    g_queue_last_count = -1;
    queue_refresh();

    lv_anim_delete(g_queue_sheet, queue_sheet_opa_exec);
    if (g_queue_card) lv_anim_delete(g_queue_card, queue_card_y_exec);

    lv_obj_set_style_bg_opa(g_queue_sheet, 0, 0);
    lv_anim_t ab;
    lv_anim_init(&ab);
    lv_anim_set_var(&ab, g_queue_sheet);
    lv_anim_set_values(&ab, 0, g_queue_dark_mode ? 148 : 115);
    lv_anim_set_duration(&ab, 200);
    lv_anim_set_path_cb(&ab, lv_anim_path_ease_out);
    lv_anim_set_exec_cb(&ab, queue_sheet_opa_exec);
    lv_anim_start(&ab);

    if (g_queue_card) {
        lv_obj_set_y(g_queue_card, SHELF_H);
        lv_anim_t ac;
        lv_anim_init(&ac);
        lv_anim_set_var(&ac, g_queue_card);
        lv_anim_set_values(&ac, SHELF_H, 152);
        lv_anim_set_duration(&ac, 260);
        lv_anim_set_path_cb(&ac, lv_anim_path_ease_out);
        lv_anim_set_exec_cb(&ac, queue_card_y_exec);
        lv_anim_start(&ac);
    }
    shelf_log("music UI: queue open dark=%d", g_queue_dark_mode ? 1 : 0);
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
    lv_label_set_text(g_lyrics_btn_label, TR("歌词"));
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
    lv_label_set_text(g_lyrics_title, TR("歌词"));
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
    lv_label_set_text(g_mode_label, TR("列表循环"));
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

static void music_init_timer_cb(lv_timer_t * t)
{
    (void) t;
    g_music_init_timer = NULL;
    if (!g_parent_page || shelf_ui_is_closing()) return;
    shelf_artist_config_load();
    shelf_database_config_load();
    try_load_list();
    shelf_music_ui_update();
    if (g_open_wps_on_init) {
        g_open_wps_on_init = false;
        open_wps();
    } else {
        music_consume_pending_deeplink();
    }
}

void shelf_music_ui_build(lv_obj_t * parent, const shelf_app_t * app)
{
    shelf_ui_config_load();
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
    g_music_app_ref = app;
    g_music_ui_paused = false;
    build_home_page_light(parent);
    /* If launched via Desktop Artist / Album widget deep-link, land DIRECTLY
     * on the target page on frame 1 (zero Music Home flash, zero slide). */
    if (g_open_artist_on_init[0]) {
        show_home_page();
        g_home_suppress_transition = true;
        open_artist_albums_from_home(g_open_artist_on_init);
        g_home_suppress_transition = false;
    } else if (g_open_album_on_init[0]) {
        show_home_page();
        g_home_suppress_transition = true;
        album_detail_open(g_open_album_on_init, g_open_album_artist_on_init, ALBUM_RETURN_HOME);
        g_home_suppress_transition = false;
    } else {
        show_home_page();
    }
#ifndef HOST_PREVIEW
    try_load_list();
#endif
    g_music_init_timer = lv_timer_create(music_init_timer_cb, 24, NULL);
    if (g_music_init_timer) lv_timer_set_repeat_count(g_music_init_timer, 1);
}

void shelf_music_ui_reset(void)
{
    if (g_music_init_timer) {
        lv_timer_delete(g_music_init_timer);
        g_music_init_timer = NULL;
    }
    if (g_eq_anim_timer) {
        lv_timer_delete(g_eq_anim_timer);
        g_eq_anim_timer = NULL;
    }
    if (g_music_toast_timer) {
        lv_timer_delete(g_music_toast_timer);
        g_music_toast_timer = NULL;
    }
    free(g_act_tracks);
    g_act_tracks = NULL;
    g_act_track_count = 0;
    g_act_sheet = NULL;
    g_act_card = NULL;
    g_act_sheet_open = false;
    g_act_jump_album[0] = '\0';
    g_act_jump_artist[0] = '\0';
    g_music_toast = NULL;
    g_music_toast_lbl = NULL;
    g_playing_track = -1;
    g_playing_is_playing = false;
    memset(g_home_artist_eq, 0, sizeof(g_home_artist_eq));
    memset(g_home_album_eq, 0, sizeof(g_home_album_eq));
    memset(g_home_artist_titles, 0, sizeof(g_home_artist_titles));
    memset(g_home_album_titles, 0, sizeof(g_home_album_titles));
    home_art_worker_cancel();
    list_load_cancel();
    col_worker_cancel();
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
    if (g_home_hero_img) lv_image_set_src(g_home_hero_img, NULL);
    if (g_wps_cover_img) lv_image_set_src(g_wps_cover_img, NULL);
    ext_cover_clear();
    g_wps_animating = false;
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
    g_loaded_db_rev = 0;
    g_scan_overlay = NULL;
    g_scan_ov_bar = NULL;
    g_scan_ov_count = NULL;
    g_scan_ov_sub = NULL;
    g_scan_ov_pulse = 0;
    g_qfb_last_q = -1;
    g_qfb_last_qpos = -2;
    g_qfb_last_tc = -1;
    g_qfb_first_id = -1;
    g_row_first = -1;
    g_highlight = -1;
    g_last_state = -1;
    g_last_mode[0] = '\0';
    g_mode_lock_until = 0;
    g_duration_ms = 0;
    g_last_pos_sec = (uint64_t) -1;
    g_last_dur_sec = (uint64_t) -1;
    g_last_title[0] = '\0';
    g_last_subtitle[0] = '\0';
    g_last_empty[0] = '\0';
    g_last_lyrics_title[0] = '\0';
    g_cover_track[0] = '\0';
    g_cover_valid = false;
    g_cover_loading = false;
    g_cover_pixels_mode = false;
    g_cover_path_src[0] = '\0';
    g_parent_page = NULL;
    g_list_page = NULL;
    cancel_art();
    home_transition_cancel();
    col_reset();
    free(browse.items);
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
    g_album_actions = NULL;
    g_album_back = NULL;
    g_album_fab = NULL;
    g_album_fab_icon = NULL;
    g_album_fab_play = NULL;
    g_album_fab_in_view = false;
    g_album_fab_long_fired = false;
    memset(&g_album_art_slot, 0, sizeof(g_album_art_slot));
    g_album_row_art_count = 0;
    free(g_album_row_arts);
    g_album_row_arts = NULL;
    free(g_album_row_boxes); g_album_row_boxes = NULL;
    free(g_album_row_titles); g_album_row_titles = NULL;
    free(g_album_row_artists); g_album_row_artists = NULL;
    free(g_album_row_eqs); g_album_row_eqs = NULL;
    g_album_row_ui_count = 0;
    free(g_album_tracks);
    g_album_tracks = NULL;
    g_album_track_count = 0;
    g_album_name[0] = '\0';
    g_album_artist[0] = '\0';
    g_col_back_to_home = false;
    g_col_album_return_mode = COL_MODE_ARTISTS;
    g_col_album_return_tab = NAV_ARTISTS;
    g_art_pick_count = 0;
    g_home_appbar_shown = false;
    g_home_hero_heading_cache[0] = '\0';
    g_home_hero_cover_key[0] = '\0';
    g_home_hero_cover_src[0] = '\0';
    g_home_tracks_built = false;
    if (g_wps_xml) {
        shelf_wps_xml_destroy(g_wps_xml);
        g_wps_xml = NULL;
    }
    wps_builtin_cleanup();
    g_wps_xml_mode = false;
    g_wps_xml_path[0] = '\0';
    g_wps_root = NULL;
    g_wps_open = false;
    g_wps_overlay_mode = false;
    g_wps_overlay_host = NULL;
    g_wps_lyrics_mode = false;
    g_wps_last_state = -1;
    queue_destroy_objs();
    g_music_ui_paused = false;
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
    /* Flush dirty BT lyrics to disk, but preserve RAM cache across Home switches! */
    if (g_bt_lyrics_dirty) bt_lyrics_cache_save();
    music_sync_lyrics_keep_awake();
}

static void music_scan_overlay_update(const shelf_audio_state_t * st)
{
    bool show = (st && st->scanning && st->major_scan);
    if (!show) {
        if (g_scan_overlay && !lv_obj_has_flag(g_scan_overlay, LV_OBJ_FLAG_HIDDEN))
            lv_obj_add_flag(g_scan_overlay, LV_OBJ_FLAG_HIDDEN);
        return;
    }
    if (!g_parent_page) return;
    if (!g_scan_overlay) {
        bool dark = shelf_ui_dark_mode();
        uint32_t bg = dark ? 0x141218 : 0xFEF7FF;
        uint32_t card = dark ? 0x24202D : 0xF3EDF7;
        uint32_t ink = dark ? 0xE6E1E5 : 0x1D1B20;
        uint32_t muted = dark ? 0xCAC4D0 : 0x49454F;
        uint32_t acc = dark ? 0xD0BCFF : 0x6750A4;
        uint32_t pill = dark ? 0x381E72 : 0xEADDFF;

        g_scan_overlay = ui_obj(g_parent_page, 0, 0, SHELF_W, SHELF_H);
        lv_obj_add_flag(g_scan_overlay, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_set_style_bg_color(g_scan_overlay, lv_color_hex(bg), 0);
        lv_obj_set_style_bg_opa(g_scan_overlay, LV_OPA_COVER, 0);

        lv_obj_t * badge = ui_obj(g_scan_overlay, (SHELF_W - 96) / 2, 196, 96, 96);
        lv_obj_set_style_bg_color(badge, lv_color_hex(pill), 0);
        lv_obj_set_style_bg_opa(badge, LV_OPA_COVER, 0);
        lv_obj_set_style_radius(badge, 48, 0);
        lv_obj_t * ic = shelf_icon_create(badge, "library_music", 0, 0, 44);
        lv_obj_center(ic);
        lv_obj_set_style_image_recolor(ic, lv_color_hex(acc), 0);
        lv_obj_set_style_image_recolor_opa(ic, LV_OPA_COVER, 0);

        lv_obj_t * title = lv_label_create(g_scan_overlay);
        lv_label_set_text(title, TR("正在更新曲库"));
        set_font(title, g_font_24 ? g_font_24 : g_font_18);
        lv_obj_set_style_text_color(title, lv_color_hex(ink), 0);
        lv_obj_set_style_text_align(title, LV_TEXT_ALIGN_CENTER, 0);
        lv_obj_set_pos(title, 32, 320);
        lv_obj_set_width(title, SHELF_W - 64);

        g_scan_ov_sub = lv_label_create(g_scan_overlay);
        lv_label_set_text(g_scan_ov_sub, TR("检测到曲库有较大变动，正在建立索引…"));
        set_font(g_scan_ov_sub, g_font_14 ? g_font_14 : g_font_12);
        lv_obj_set_style_text_color(g_scan_ov_sub, lv_color_hex(muted), 0);
        lv_obj_set_style_text_align(g_scan_ov_sub, LV_TEXT_ALIGN_CENTER, 0);
        lv_label_set_long_mode(g_scan_ov_sub, LV_LABEL_LONG_MODE_WRAP);
        lv_obj_set_pos(g_scan_ov_sub, 40, 360);
        lv_obj_set_width(g_scan_ov_sub, SHELF_W - 80);

        lv_obj_t * box = ui_obj(g_scan_overlay, 36, 430, SHELF_W - 72, 92);
        lv_obj_set_style_bg_color(box, lv_color_hex(card), 0);
        lv_obj_set_style_bg_opa(box, LV_OPA_COVER, 0);
        lv_obj_set_style_radius(box, 20, 0);

        g_scan_ov_bar = lv_bar_create(box);
        lv_bar_set_range(g_scan_ov_bar, 0, 1000);
        lv_bar_set_value(g_scan_ov_bar, 0, LV_ANIM_OFF);
        lv_obj_set_pos(g_scan_ov_bar, 24, 28);
        lv_obj_set_size(g_scan_ov_bar, SHELF_W - 120, 10);
        lv_obj_set_style_radius(g_scan_ov_bar, 5, LV_PART_MAIN);
        lv_obj_set_style_bg_color(g_scan_ov_bar, lv_color_hex(dark ? 0x3A3546 : 0xE2DAEE), LV_PART_MAIN);
        lv_obj_set_style_bg_opa(g_scan_ov_bar, LV_OPA_COVER, LV_PART_MAIN);
        lv_obj_set_style_radius(g_scan_ov_bar, 5, LV_PART_INDICATOR);
        lv_obj_set_style_bg_color(g_scan_ov_bar, lv_color_hex(acc), LV_PART_INDICATOR);
        lv_obj_set_style_bg_opa(g_scan_ov_bar, LV_OPA_COVER, LV_PART_INDICATOR);

        g_scan_ov_count = lv_label_create(box);
        lv_label_set_text(g_scan_ov_count, TR("正在检查文件目录…"));
        set_font(g_scan_ov_count, g_font_14 ? g_font_14 : g_font_12);
        lv_obj_set_style_text_color(g_scan_ov_count, lv_color_hex(muted), 0);
        lv_obj_set_style_text_align(g_scan_ov_count, LV_TEXT_ALIGN_CENTER, 0);
        lv_obj_set_pos(g_scan_ov_count, 16, 52);
        lv_obj_set_width(g_scan_ov_count, SHELF_W - 104);

        lv_obj_t * tip = lv_label_create(g_scan_overlay);
        lv_label_set_text(tip, TR("您可以先返回桌面使用其他应用，扫描将在后台继续"));
        set_font(tip, g_font_12);
        lv_obj_set_style_text_color(tip, lv_color_hex(muted), 0);
        lv_obj_set_style_text_opa(tip, 190, 0);
        lv_obj_set_style_text_align(tip, LV_TEXT_ALIGN_CENTER, 0);
        lv_label_set_long_mode(tip, LV_LABEL_LONG_MODE_WRAP);
        lv_obj_set_pos(tip, 44, 650);
        lv_obj_set_width(tip, SHELF_W - 88);
    }

    if (lv_obj_has_flag(g_scan_overlay, LV_OBJ_FLAG_HIDDEN)) {
        lv_obj_remove_flag(g_scan_overlay, LV_OBJ_FLAG_HIDDEN);
        lv_obj_move_foreground(g_scan_overlay);
    }
    if (st->scan_total > 0) {
        int pct = (int) ((int64_t) st->scan_done * 1000 / st->scan_total);
        if (pct < 0) pct = 0;
        if (pct > 1000) pct = 1000;
        if (g_scan_ov_bar) lv_bar_set_value(g_scan_ov_bar, pct, LV_ANIM_OFF);
        if (g_scan_ov_count) {
            char buf[96];
            snprintf(buf, sizeof(buf), "%d / %d (%d%%)", st->scan_done, st->scan_total, pct / 10);
            if (strcmp(lv_label_get_text(g_scan_ov_count), buf) != 0)
                lv_label_set_text(g_scan_ov_count, buf);
        }
    } else {
        g_scan_ov_pulse = (g_scan_ov_pulse + 18) % 1000;
        if (g_scan_ov_bar) lv_bar_set_value(g_scan_ov_bar, 120 + (g_scan_ov_pulse * 7 / 10), LV_ANIM_OFF);
    }
}

void shelf_music_ui_update(void)
{
    if (!g_home_page && !g_list) return;
    music_sync_lyrics_keep_awake();
    if (g_wps_animating) return;

    np_ext_refresh_states();
    bt_lyrics_sync();
    shelf_audio_state_t st;
    bool have = shelf_audio_read_state(&st);

    music_scan_overlay_update(have ? &st : NULL);
    if (have && st.scanning && st.major_scan) {
        /* Hold cleanly on full-page scan overlay; avoid partial list churn. */
        return;
    }

    /* Atomic single-swap reload when music.sdb commits a new revision! */
    if (have && !st.scanning && st.db_rev != 0 && g_loaded_db_rev != st.db_rev) {
        if (g_list_state == 2 || g_list_state == 3) {
            g_list_state = 0;
        }
        g_loaded_db_rev = st.db_rev;
        shelf_cover_pak_sync_db(st.db_rev);
    }

    try_load_list();
    home_art_poll_hero();
    token_tip_update_visibility();

    if (!have) {
        g_duration_ms = 0;
        update_cover(NULL);
        col_locate_update(NULL);
        home_update_hero(NULL, false);
        if (g_wps_open) wps_update(NULL, false);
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
    sync_all_mode_visuals(effective_mode(&st));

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
        if (g_now_title) lv_label_set_text(g_now_title, now);
    }

    if (g_progress_fill) {
        if (st.state == SHELF_AUDIO_STOPPED || st.duration_ms == 0) {
            lv_obj_set_width(g_progress_fill, 0);
        } else {
            uint64_t pos = st.position_ms;
            if (pos > st.duration_ms) pos = st.duration_ms;
            int w = (int) ((uint64_t) PROGRESS_W * pos / st.duration_ms);
            lv_obj_set_width(g_progress_fill, w);
        }
    }

    uint64_t pos_sec = (st.duration_ms > 0 && st.state != SHELF_AUDIO_STOPPED) ? st.position_ms / 1000 : (uint64_t) -1;
    uint64_t dur_sec = (st.duration_ms > 0 && st.state != SHELF_AUDIO_STOPPED) ? st.duration_ms / 1000 : (uint64_t) -1;
    if (pos_sec != g_last_pos_sec) {
        g_last_pos_sec = pos_sec;
        if (g_elapsed) {
            if (pos_sec == (uint64_t) -1) {
                lv_label_set_text(g_elapsed, "--:--");
            } else {
                char buf[32];
                shelf_audio_format_time(st.position_ms, buf, sizeof(buf));
                lv_label_set_text(g_elapsed, buf);
            }
        }
    }
    if (dur_sec != g_last_dur_sec) {
        g_last_dur_sec = dur_sec;
        if (g_total_time) {
            if (dur_sec == (uint64_t) -1) {
                lv_label_set_text(g_total_time, "--:--");
            } else {
                char buf[32];
                shelf_audio_format_time(st.duration_ms, buf, sizeof(buf));
                lv_label_set_text(g_total_time, buf);
            }
        }
    }

    if (st.state != g_last_state) {
        g_last_state = st.state;
        if (g_play_icon)
            shelf_icon_set(g_play_icon,
                           st.state == SHELF_AUDIO_PLAYING ? "pause_fill" : "play_arrow_fill");
    }

    bool ext_active = (np_ext_get(NULL) != NP_EXT_NONE);
    const char * cur_path = NULL;
    const char * cur_title = st.title;
    if (!ext_active && st.state != SHELF_AUDIO_STOPPED && st.track >= 0 &&
        st.track < g_track_count && g_tracks) {
        cur_path = g_tracks[st.track].path;
        if (!cur_title[0]) cur_title = g_tracks[st.track].title;
    } else if (!ext_active) {
        int qid = queue_fallback_track(&st);
        if (qid >= 0 && qid < g_track_count && g_tracks) {
            cur_path = g_tracks[qid].path;
            cur_title = g_tracks[qid].title;
        }
    }
    if (cur_path) lyrics_load_for(cur_path, cur_title);
    update_cover(cur_path);

    /* Background Next-Track 360px HD cover prefetch into L2 RAM LRU so tapping
     * Next or gapless auto-advance hits 0 ms HD cover + blur! */
    if (!ext_active && g_tracks && g_track_count > 1 &&
        st.state != SHELF_AUDIO_STOPPED && st.track >= 0 &&
        st.track != g_prefetched_for_track && strcmp(st.mode, "shuffle") != 0) {
        g_prefetched_for_track = st.track;
        int next_idx = -1;
        if (st.queue > 1 && st.qpos >= 0) {
            int qtmp[512];
            int qn = 0;
            if (shelf_audio_read_queue(qtmp, 512, &qn) > 1 && qn > 1) {
                int np = (st.qpos + 1) % qn;
                if (qtmp[np] >= 0 && qtmp[np] < g_track_count)
                    next_idx = qtmp[np];
            }
        } else {
            next_idx = (st.track + 1) % g_track_count;
        }
        if (next_idx >= 0 && next_idx < g_track_count && next_idx != st.track) {
            shelf_cover_pak_prefetch_hd(g_tracks[next_idx].cover_key,
                                        g_tracks[next_idx].path, 360);
        }
    }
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

    int want_highlight = (!ext_active && st.state != SHELF_AUDIO_STOPPED) ? st.track : -1;
    if (want_highlight >= g_track_count) want_highlight = -1;
    bool want_playing = (!ext_active && want_highlight >= 0 && st.state == SHELF_AUDIO_PLAYING);
    if (want_highlight != g_playing_track || want_playing != g_playing_is_playing) {
        g_playing_track = want_highlight;
        g_playing_is_playing = want_playing;
        eq_anim_refresh_all();
        col_locate_update(&st);
    }
    if (want_highlight != g_highlight) {
        g_highlight = want_highlight;
        update_visible_rows(true);
        if (browse.tab != NAV_MUSIC && browse.page &&
            !lv_obj_has_flag(g_home_page, LV_OBJ_FLAG_HIDDEN)) {
            browse.first = -1;
            browse_render();
        }
    }
}

static void app_music_create(lv_obj_t * parent, const shelf_app_t * app)
{
    shelf_wps_overlay_destroy();
    shelf_music_ui_build(parent, app);
}

void shelf_wps_overlay_destroy(void)
{
    if (!g_wps_overlay_mode) return;
    if (g_wps_root) lv_anim_delete(g_wps_root, wps_root_anim_exec);
    if (g_wps_xml) {
        shelf_wps_xml_destroy(g_wps_xml);
        g_wps_xml = NULL;
    } else if (g_wps_root) {
        wps_builtin_cleanup();
        lv_obj_delete(g_wps_root);
    }
    queue_destroy_objs();
    g_wps_root = NULL;
    g_wps_xml_mode = false;
    g_wps_xml_path[0] = '\0';
    g_wps_open = false;
    g_wps_animating = false;
    g_wps_lyrics_mode = false;
    g_wps_last_state = -1;
    ext_cover_clear();
    g_wps_overlay_mode = false;
    g_wps_overlay_host = NULL;
    music_sync_lyrics_keep_awake();
    shelf_log("wps overlay: destroyed");
}

void shelf_wps_overlay_open(lv_obj_t * host_parent)
{
    if (!host_parent) return;
    if (g_parent_page && !g_music_ui_paused) {
        open_wps();
        return;
    }
    /* If Music App is parked (hidden) in the recent-app LRU cache, detach any
     * existing Music-owned WPS/Queue objects before mounting overlay on host_parent
     * so opening WPS from Desktop or Control Center stays visible without
     * disturbing Music's parked tab/scroll state! */
    if (g_parent_page && g_music_ui_paused && !g_wps_overlay_mode) {
        if (g_wps_root) lv_anim_delete(g_wps_root, wps_root_anim_exec);
        if (g_wps_xml) {
            shelf_wps_xml_destroy(g_wps_xml);
            g_wps_xml = NULL;
        } else if (g_wps_root) {
            wps_builtin_cleanup();
            lv_obj_delete(g_wps_root);
        }
        queue_destroy_objs();
        g_wps_root = NULL; g_wps_xml_mode = false; g_wps_xml_path[0] = '\0';
        g_wps_open = false; g_wps_animating = false; g_wps_lyrics_mode = false;
    }
    if (g_wps_overlay_mode && g_wps_overlay_host != host_parent)
        shelf_wps_overlay_destroy();
    shelf_ui_config_load();
    g_wps_cover_applied_key[0] = '\0';
    g_wps_bg_key[0] = '\0';
    if (!g_cover_valid) g_cover_track[0] = '\0';
    g_wps_overlay_mode = true;
    g_wps_overlay_host = host_parent;
    open_wps();
    shelf_log("wps overlay: opened");
}

void shelf_wps_overlay_tick(void)
{
    if (!g_wps_overlay_mode || !g_wps_open) return;
    music_sync_lyrics_keep_awake();
    home_art_poll_hero();
    np_ext_refresh_states();
    media_lyrics_sync();
    bt_lyrics_sync();
    shelf_audio_state_t st;
    memset(&st, 0, sizeof(st));
    bool have = shelf_audio_read_state(&st);
    wps_update(&st, have && st.track >= 0);
    if (g_queue_sheet_open) {
        if (g_media_st.seq != g_queue_last_media_seq ||
            shelf_media_queue_index() != g_queue_last_media_idx ||
            (have && (st.queue != g_queue_last_count || st.qpos != g_queue_last_qpos ||
                      st.track != g_queue_last_track || st.state != g_queue_last_state))) {
            queue_refresh();
        }
    }
}

bool shelf_wps_overlay_is_open(void)
{
    return g_wps_overlay_mode && g_wps_open;
}

static void app_music_on_pause(void)
{
    g_music_ui_paused = true;
    music_sync_lyrics_keep_awake();
    shelf_ime_hide();
    home_transition_cancel();
    queue_hide_immediate();
    if (g_eq_anim_timer) lv_timer_pause(g_eq_anim_timer);
}

static void app_music_on_resume(void)
{
    shelf_wps_overlay_destroy();
    home_transition_cancel();
    /* Defensively ensure every root Music page sits cleanly at x=0 on resume. */
    if (g_col_page && lv_obj_is_valid(g_col_page)) lv_obj_set_x(g_col_page, 0);
    if (g_home_scroll && lv_obj_is_valid(g_home_scroll)) lv_obj_set_x(g_home_scroll, 0);
    if (g_album_page && lv_obj_is_valid(g_album_page)) lv_obj_set_x(g_album_page, 0);
    if (browse.page && lv_obj_is_valid(browse.page)) lv_obj_set_x(browse.page, 0);
    g_music_ui_paused = false;
    music_sync_lyrics_keep_awake();
    if (g_eq_anim_timer) lv_timer_resume(g_eq_anim_timer);
    eq_anim_refresh_all();
    shelf_music_ui_update();
    if (g_open_wps_on_init) {
        g_open_wps_on_init = false;
        open_wps();
    } else if (g_open_artist_on_init[0] || g_open_album_on_init[0]) {
        /* If Music was already cached and user tapped a Desktop Artist/Album
         * widget, dismiss any open overlays and jump directly to that page! */
        if (g_queue_sheet_open) queue_hide_immediate();
        action_sheet_close();
        if (g_wps_open) {
            g_wps_open = false;
            if (g_wps_root) {
                lv_anim_delete(g_wps_root, wps_root_anim_exec);
                lv_obj_add_flag(g_wps_root, LV_OBJ_FLAG_HIDDEN);
            }
        }
        music_consume_pending_deeplink();
    }
    shelf_ui_raise_home_bar();
}

static const shelf_app_ops_t g_music_app_ops = {
    .id = "music",
    .create = app_music_create,
    .tick = shelf_music_ui_update,
    .destroy = shelf_music_ui_reset,
    .on_pause = app_music_on_pause,
    .on_resume = app_music_on_resume,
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

void shelf_music_ui_preview_col(int mode, int scroll_y)
{
    ensure_col_built();
    if (!g_col_page) return;
    if (g_home_scroll) lv_obj_add_flag(g_home_scroll, LV_OBJ_FLAG_HIDDEN);
    if (g_home_appbar) lv_obj_add_flag(g_home_appbar, LV_OBJ_FLAG_HIDDEN);
    if (browse.page) lv_obj_add_flag(browse.page, LV_OBJ_FLAG_HIDDEN);
    col_open_mode(mode);
    if (g_col_scroll && scroll_y >= 0) {
        lv_obj_scroll_to_y(g_col_scroll, scroll_y, LV_ANIM_OFF);
        col_header_update();
        col_render();
    }
    shelf_music_ui_update();
    col_locate_refresh_visual();
    eq_anim_refresh_all();
}

void shelf_music_ui_preview_locate(void)
{
    g_col_locate_long_fired = false;
    if (g_col_locate) lv_obj_send_event(g_col_locate, LV_EVENT_SHORT_CLICKED, NULL);
}

void shelf_music_ui_preview_search(const char * query, bool show_hist)
{
    ensure_col_built();
    if (!g_col_page || !g_col_search) return;
    if (g_home_scroll) lv_obj_add_flag(g_home_scroll, LV_OBJ_FLAG_HIDDEN);
    if (g_home_appbar) lv_obj_add_flag(g_home_appbar, LV_OBJ_FLAG_HIDDEN);
    if (browse.page) lv_obj_add_flag(browse.page, LV_OBJ_FLAG_HIDDEN);
    col_open_mode(COL_MODE_LIBRARY);
    if (show_hist && g_search_hist_count == 0) {
        g_search_hist_loaded = true;
        snprintf(g_search_hist[0], sizeof(g_search_hist[0]), "周杰伦");
        snprintf(g_search_hist[1], sizeof(g_search_hist[1]), "夜曲");
        snprintf(g_search_hist[2], sizeof(g_search_hist[2]), "FLAC");
        g_search_hist_count = 3;
    }
    g_col_search_focused = show_hist;
    g_col_search_ignore = true;
    lv_textarea_set_text(g_col_search, query ? query : "");
    g_col_search_ignore = false;
    col_filter();
}

void shelf_music_ui_preview_artist_detail(void)
{
    ensure_col_built();
    if (!g_col_page) return;
    if (g_home_scroll) lv_obj_add_flag(g_home_scroll, LV_OBJ_FLAG_HIDDEN);
    if (g_home_appbar) lv_obj_add_flag(g_home_appbar, LV_OBJ_FLAG_HIDDEN);
    if (browse.page) lv_obj_add_flag(browse.page, LV_OBJ_FLAG_HIDDEN);
    col_open_mode(COL_MODE_ARTISTS);
    if (g_col_count > 0 && g_col_items) {
        snprintf(g_col_artist, sizeof(g_col_artist), "%s", g_col_items[0].name);
        col_open_mode(COL_MODE_ALBUMS);
    }
}

void shelf_music_ui_preview_library(void)
{
    ensure_col_built();
    if (!g_col_page) return;
    if (g_home_scroll) lv_obj_add_flag(g_home_scroll, LV_OBJ_FLAG_HIDDEN);
    if (g_home_appbar) lv_obj_add_flag(g_home_appbar, LV_OBJ_FLAG_HIDDEN);
    if (browse.page) lv_obj_add_flag(browse.page, LV_OBJ_FLAG_HIDDEN);
    g_playing_track = 0;
    g_playing_is_playing = true;
    col_open_mode(COL_MODE_LIBRARY);
    eq_anim_refresh_all();
}

void shelf_music_ui_preview_album_detail(void)
{
    action_sheet_close();
    if (g_track_count <= 0 || !g_tracks) return;
    g_playing_track = 0;
    g_playing_is_playing = true;
    g_home_suppress_transition = true;
    album_detail_open(track_album_name(&g_tracks[0]),
                      track_album_artist(&g_tracks[0]), ALBUM_RETURN_HOME);
    g_home_suppress_transition = false;
    eq_anim_refresh_all();
}

void shelf_music_ui_preview_action_sheet(bool single_song)
{
    if (g_track_count <= 0 || !g_tracks) return;
    if (single_song) {
        int id = 0;
        action_sheet_open(g_tracks[0].title[0] ? g_tracks[0].title : "Demo Song",
                          g_tracks[0].artist[0] ? g_tracks[0].artist : "Demo Artist",
                          &id, 1,
                          track_album_name(&g_tracks[0]),
                          track_album_artist(&g_tracks[0]));
    } else {
        int * ids = NULL;
        const char * art = track_album_artist(&g_tracks[0]);
        int n = collect_artist_tracks(art, &ids);
        if (n > 0 && ids) {
            char sub[48];
            snprintf(sub, sizeof(sub), "共 %d 首曲目", n);
            action_sheet_open(art, sub, ids, n, NULL, NULL);
            free(ids);
        }
    }
    if (g_act_card) {
        lv_anim_delete(g_act_card, action_sheet_anim_y);
        int ch = (int) lv_obj_get_height(g_act_card);
        lv_obj_set_y(g_act_card, SHELF_H - ch - 28);
    }
}

void shelf_music_ui_preview_queue_r30(bool show_clear_modal)
{
    open_wps();
    if (g_wps_root) {
        lv_anim_delete(g_wps_root, wps_root_anim_exec);
        lv_obj_set_y(g_wps_root, 0);
        g_wps_animating = false;
    }
    queue_open();
    if (g_queue_card) {
        lv_anim_delete(g_queue_card, queue_card_y_exec);
        lv_obj_set_y(g_queue_card, 152);
    }
    if (g_queue_sheet) {
        lv_anim_delete(g_queue_sheet, queue_sheet_opa_exec);
        lv_obj_set_style_bg_opa(g_queue_sheet, g_queue_dark_mode ? 148 : 115, 0);
    }
    /* Populate synthetic queue preview (500 tracks!) if audio daemon has no active queue */
    if (g_queue_total_count == 0 && g_track_count > 0) {
        g_queue_total_count = 500;
        for (int i = 0; i < g_queue_total_count; i++) g_queue_indices[i] = i % g_track_count;
        g_queue_cur_pos = 1;
        if (g_queue_empty_box) lv_obj_add_flag(g_queue_empty_box, LV_OBJ_FLAG_HIDDEN);
        if (g_queue_spacer)
            lv_obj_set_size(g_queue_spacer, 1, g_queue_total_count * QUEUE_ROW_PITCH + 44);
        lv_obj_scroll_to_y(g_queue_list, 0, LV_ANIM_OFF);
        queue_pool_render(true);
    }
    if (show_clear_modal) queue_clear_cb(NULL);
}
#endif
