#include "shelf_widgets.h"
#include "shelf_artist.h"
#include "shelf_audio.h"
#include "shelf_bt.h"
#include "shelf_cover.h"
#include "shelf_cover_pak.h"
#include "shelf_dlna.h"
#include "shelf_airplay.h"
#include "shelf_icon.h"
#include "shelf_image.h"
#include "shelf_light.h"
#include "shelf_lyrics.h"
#include "shelf_media.h"
#include "shelf_music_ui.h"
#include "shelf_services.h"
#include "shelf_ui_config.h"
#include "misc/cache/instance/lv_image_cache.h"

#include <ctype.h>
#include <dirent.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <time.h>
#include <unistd.h>

#define W_GRID_X SHELF_HOME_GRID_X
#define W_GRID_Y SHELF_HOME_GRID_Y
#define W_CELL_W SHELF_HOME_CELL_W
#define W_ROW_PITCH SHELF_HOME_ROW_PITCH
#define W_TV_Y SHELF_HOME_TV_Y

#define W_MAX_PIX 3

typedef struct {
    lv_obj_t * root;
    lv_obj_t * del_btn;
    lv_obj_t * lbl_time;
    lv_obj_t * lbl_hour;
    lv_obj_t * lbl_min;
    lv_obj_t * lbl_date;
    lv_obj_t * lbl_title;
    lv_obj_t * lbl_sub;
    lv_obj_t * lbl_lyric;
    lv_obj_t * lbl_lyric_sub;
    lv_obj_t * play_icon;
    lv_obj_t * cover_img;
    lv_obj_t * cover_ph;
    lv_obj_t * prog_fill;
    lv_obj_t * badge_lbl;
    lv_obj_t * imgs[W_MAX_PIX];
    lv_image_dsc_t dscs[W_MAX_PIX];
    uint16_t * pixels[W_MAX_PIX];
    int pix_count;
    char action_arg1[192];
    char action_arg2[192];
    char ext_key[68];
    uint32_t ext_rev;
    int action_track;
    char cover_key[512];
    int type;
    int box_w;
    int box_h;
    int last_playing;
} widget_ui_t;

typedef struct {
    int type;
    time_t picked_at;
    int track_idx;
    char title[192];
    char artist[192];
    char album[192];
    char path[512];
} rand_widget_cache_t;

#define W_RANDOM_REFRESH_SEC 1800

static shelf_widget_entry_t g_widgets[SHELF_MAX_WIDGETS];
static int g_widget_count;
static bool g_loaded;
static widget_ui_t g_ui[SHELF_MAX_WIDGETS];
static rand_widget_cache_t g_rand_cache[SHELF_MAX_WIDGETS];
static void (*g_on_delete)(int);
static void (*g_on_open_app)(const char *, lv_obj_t *);
static bool g_edit_mode;
static int g_drag_idx = -1;
static int g_drag_start_x, g_drag_start_y;
static int g_drag_orig_x, g_drag_orig_y;
static int g_drag_orig_page = -1;
static int g_drag_orig_col = 0;
static int g_drag_orig_row = 0;
static int g_drag_page = -1;
static int g_drag_edge_dir = 0;
static uint32_t g_drag_edge_next_tick = 0;
static bool g_snap_animating = false;
static int g_snap_target_page = 0;
static lv_obj_t * g_drag_layer = NULL;
static void (*g_on_drag_state)(bool) = NULL;
static int (*g_on_drag_edge)(int) = NULL;
static void (*g_on_drop_rebuild)(int) = NULL;
static bool (*g_on_app_rect_occupied)(int, int, int, int, int) = NULL;
static void (*g_on_preview_slot)(bool, int, int, int, int, bool) = NULL;
static void (*g_on_goto_page)(int, bool) = NULL;
static void (*g_on_toast)(const char *) = NULL;
static void (*g_on_enter_edit)(void) = NULL;
static int g_last_min = -1;
static int g_last_mday = -1;
static uint32_t g_last_media_tick = 0;
static uint32_t g_last_ext_rev = 0;
static bool g_boot_refresh_done = false;
static bool g_built_with_tracks = false;
static uint32_t g_boot_start_tick = 0;

/* Shared 1:1 native RGB565 aurora gradient backdrop (456x236 = ~215 KB once).
 * Using 1:1 pixels with LV_IMAGE_ALIGN_TOP_LEFT avoids software bilinear scaling
 * on every tileview scroll frame, keeping desktop swipes smooth on MIPS. */
static uint16_t * g_aurora_px = NULL;
static lv_image_dsc_t g_aurora_dsc;
static bool g_aurora_ready = false;

/* Cached local Now-Playing track metadata so shelf_widgets_tick() never
 * re-parses the full music library file every tick. */
static int g_np_cached_track = -2;
static int g_np_cached_total = -1;
static char g_np_cached_title[192];
static char g_np_cached_artist[192];
static char g_np_cached_path[512];

/* Shared cached lyrics for the Live Lyrics widget. */
static shelf_lyrics_t g_w_lyrics;
static char g_w_lyrics_key[512];

void shelf_widgets_set_drag_callbacks(
    lv_obj_t * drag_layer,
    void (*on_drag_state)(bool dragging),
    int (*on_drag_edge)(int dir),
    void (*on_drop_rebuild)(int page),
    bool (*on_app_rect_occupied)(int page, int col, int row, int cw, int ch),
    void (*on_preview_slot)(bool show, int col, int row, int cw, int ch, bool valid),
    void (*on_goto_page)(int page, bool anim),
    void (*on_toast)(const char * msg),
    void (*on_enter_edit)(void))
{
    g_drag_layer = drag_layer;
    g_on_drag_state = on_drag_state;
    g_on_drag_edge = on_drag_edge;
    g_on_drop_rebuild = on_drop_rebuild;
    g_on_app_rect_occupied = on_app_rect_occupied;
    g_on_preview_slot = on_preview_slot;
    g_on_goto_page = on_goto_page;
    g_on_toast = on_toast;
    g_on_enter_edit = on_enter_edit;
}

static const char * const w_names[SHELF_WIDGET_TYPE_COUNT] = {
    "透明时间",
    "精致时钟",
    "大号时钟",
    "最近爱听的艺人",
    "随机照片",
    "最近爱听的艺人",
    "音乐卡片 · 封面",
    "音乐卡片 · 半透明",
    "随机专辑",
    "随机歌曲",
    "实时歌词卡片",
    "音乐胶囊 · 透明悬浮",
    "音乐条 · 封面背景",
};

static const char * const w_descs[SHELF_WIDGET_TYPE_COUNT] = {
    "桌面透明大字时间与日期",
    "紧凑不透明浅色时钟卡片",
    "醒目大号时间表达卡片",
    "极光叠层专辑封面与艺人名称",
    "随机展示一张图库照片",
    "极光背景与多专辑叠层封面",
    "专辑封面背景，直接控播切歌",
    "锁屏同款半透明毛玻璃音乐卡片",
    "专辑封面铺底，点击直达专辑",
    "专辑封面铺底，点击即播随机单曲",
    "极光半透明桌面实时同步歌词",
    "锁屏同款轻盈透明悬浮控制条",
    "紧凑 4×1 专辑封面背景音乐条",
};

static const char * const w_sizes[SHELF_WIDGET_TYPE_COUNT] = {
    "4×2", "2×2", "4×4", "2×4", "2×2", "2×2", "4×2", "4×2", "2×2", "2×2", "4×2", "4×1", "4×1",
};

static const int w_cols[SHELF_WIDGET_TYPE_COUNT] = { 4, 2, 4, 4, 2, 2, 4, 4, 2, 2, 4, 4, 4 };
static const int w_rows[SHELF_WIDGET_TYPE_COUNT] = { 2, 2, 4, 2, 2, 2, 2, 2, 2, 2, 2, 1, 1 };

static const char * const w_weekdays[7] = {
    "周日", "周一", "周二", "周三", "周四", "周五", "周六"
};

static lv_obj_t * w_obj(lv_obj_t * parent, int x, int y, int w, int h)
{
    lv_obj_t * o = lv_obj_create(parent);
    lv_obj_remove_style_all(o);
    lv_obj_set_pos(o, x, y);
    lv_obj_set_size(o, w, h);
    lv_obj_clear_flag(o, LV_OBJ_FLAG_SCROLLABLE);
    return o;
}

static uint16_t pack_rgb565(int r, int g, int b)
{
    if (r < 0) r = 0; else if (r > 255) r = 255;
    if (g < 0) g = 0; else if (g > 255) g = 255;
    if (b < 0) b = 0; else if (b > 255) b = 255;
    return (uint16_t) (((r & 0xF8) << 8) | ((g & 0xFC) << 3) | (b >> 3));
}

static const lv_image_dsc_t * get_aurora_dsc(void)
{
    if (g_aurora_ready && g_aurora_px) return &g_aurora_dsc;
    static const int8_t bayer4[4][4] = {
        { -7,  1, -5,  3 },
        {  5, -3,  7, -1 },
        { -4,  4, -6,  2 },
        {  8,  0,  6, -2 },
    };
    /* Match 4x2 widget dimensions (456x236) 1:1 so LVGL blits scanlines directly
     * without software bilinear scaling on every scroll frame. */
    const int aw = 456, ah = 236;
    g_aurora_px = (uint16_t *) malloc((size_t) aw * (size_t) ah * sizeof(uint16_t));
    if (!g_aurora_px) return NULL;
    for (int y = 0; y < ah; y++) {
        float ny = (float) y / (float) (ah - 1);
        for (int x = 0; x < aw; x++) {
            float nx = (float) x / (float) (aw - 1);
            /* Balanced twilight indigo + violet + cyan-emerald ribbons so both
             * full 456x236 and 1:1 sub-crops (224x236, 456x112) look vibrant. */
            float r = 24.0f + 22.0f * (1.0f - ny);
            float g = 24.0f + 22.0f * ny;
            float b = 58.0f + 36.0f * (1.0f - nx * 0.35f);

            float dx1 = (nx - 0.16f) * 1.65f, dy1 = (ny - 0.30f) * 1.55f;
            float b1 = expf(-(dx1 * dx1 + dy1 * dy1) * 2.4f);
            r += 116.0f * b1; g += 54.0f * b1; b += 156.0f * b1;

            float dx2 = (nx - 0.44f) * 1.85f, dy2 = (ny - 0.24f) * 1.65f;
            float b2 = expf(-(dx2 * dx2 + dy2 * dy2) * 2.7f);
            r += 18.0f * b2; g += 126.0f * b2; b += 144.0f * b2;

            float dx3 = (nx - 0.82f) * 1.55f, dy3 = (ny - 0.32f) * 1.65f;
            float b3 = expf(-(dx3 * dx3 + dy3 * dy3) * 2.4f);
            r += 26.0f * b3; g += 132.0f * b3; b += 150.0f * b3;

            float dx4 = (nx - 0.56f) * 1.35f, dy4 = (ny - 0.84f) * 1.65f;
            float b4 = expf(-(dx4 * dx4 + dy4 * dy4) * 2.5f);
            r += 92.0f * b4; g += 44.0f * b4; b += 142.0f * b4;

            int d = bayer4[y & 3][x & 3];
            g_aurora_px[y * aw + x] = pack_rgb565((int) r + d / 2,
                                                  (int) g + d / 4,
                                                  (int) b + d / 2);
        }
    }
    memset(&g_aurora_dsc, 0, sizeof(g_aurora_dsc));
    g_aurora_dsc.header.magic = LV_IMAGE_HEADER_MAGIC;
    g_aurora_dsc.header.cf = LV_COLOR_FORMAT_RGB565;
    g_aurora_dsc.header.w = (uint32_t) aw;
    g_aurora_dsc.header.h = (uint32_t) ah;
    g_aurora_dsc.header.stride = (uint32_t) aw * 2;
    g_aurora_dsc.data_size = (uint32_t) aw * (uint32_t) ah * 2;
    g_aurora_dsc.data = (const uint8_t *) g_aurora_px;
    g_aurora_ready = true;
    return &g_aurora_dsc;
}

static void attach_aurora_bg(lv_obj_t * parent, int w, int h)
{
    const lv_image_dsc_t * adsc = get_aurora_dsc();
    if (!adsc) {
        lv_obj_set_style_bg_color(parent, lv_color_hex(0x2B2150), 0);
        lv_obj_set_style_bg_grad_color(parent, lv_color_hex(0x16394E), 0);
        lv_obj_set_style_bg_grad_dir(parent, LV_GRAD_DIR_HOR, 0);
        lv_obj_set_style_bg_opa(parent, LV_OPA_COVER, 0);
        return;
    }
    lv_obj_t * bg = lv_image_create(parent);
    lv_image_set_src(bg, adsc);
    lv_obj_set_pos(bg, 0, 0);
    lv_obj_set_size(bg, w, h);
    /* Pure 1:1 unscaled crop blit — zero per-frame software scaling! */
    lv_image_set_inner_align(bg, LV_IMAGE_ALIGN_TOP_LEFT);
    lv_obj_clear_flag(bg, LV_OBJ_FLAG_CLICKABLE);
}

void shelf_widgets_span(int type, int * out_cols, int * out_rows)
{
    if (type < 0 || type >= SHELF_WIDGET_TYPE_COUNT) type = 0;
    if (out_cols) *out_cols = w_cols[type];
    if (out_rows) *out_rows = w_rows[type];
}

const char * shelf_widgets_name(int type)
{
    if (type < 0 || type >= SHELF_WIDGET_TYPE_COUNT) return "";
    return TR(w_names[type]);
}

const char * shelf_widgets_desc(int type)
{
    if (type < 0 || type >= SHELF_WIDGET_TYPE_COUNT) return "";
    return TR(w_descs[type]);
}

const char * shelf_widgets_size_label(int type)
{
    if (type < 0 || type >= SHELF_WIDGET_TYPE_COUNT) return "";
    return w_sizes[type];
}

static void widget_entry_span(const shelf_widget_entry_t * e, int * out_cols, int * out_rows)
{
    if (!e) {
        if (out_cols) *out_cols = 2;
        if (out_rows) *out_rows = 2;
        return;
    }
    if (e->type == SHELF_WIDGET_EXT) {
        const shelf_ext_widget_t * ew = shelf_ext_widget_find(e->ext_key);
        if (out_cols) *out_cols = ew ? ew->cols : 2;
        if (out_rows) *out_rows = ew ? ew->rows : 2;
        return;
    }
    shelf_widgets_span(e->type, out_cols, out_rows);
}

void shelf_widgets_load(void)
{
    if (g_loaded) return;
    g_loaded = true;
    g_widget_count = 0;
    char path[640];
    shelf_path(path, sizeof(path), "/home_widgets.cfg");
    FILE * f = fopen(path, "r");
    if (!f) {
        /* Curated out-of-box 3-page desktop widgets (matching HiBy R1 reference layout). */
        static const struct { int type, page, col, row; } k_def[] = {
            { SHELF_WIDGET_MUSIC_PILL,        1, 0, 2 },
            { SHELF_WIDGET_CLOCK_TRANSPARENT, 1, 0, 0 },
            { SHELF_WIDGET_RANDOM_SONG,       2, 2, 0 },
            { SHELF_WIDGET_RANDOM_ALBUM,      2, 0, 2 },
            { SHELF_WIDGET_MUSIC_COVER,       0, 0, 0 },
            { SHELF_WIDGET_FAV_ARTIST_2X2,    0, 0, 2 },
            { SHELF_WIDGET_CLOCK_2X2,         0, 2, 2 },
        };
        for (size_t i = 0; i < sizeof(k_def) / sizeof(k_def[0]); i++) {
            memset(&g_widgets[g_widget_count], 0, sizeof(g_widgets[g_widget_count]));
            g_widgets[g_widget_count].type = k_def[i].type;
            g_widgets[g_widget_count].page = k_def[i].page;
            g_widgets[g_widget_count].col  = k_def[i].col;
            g_widgets[g_widget_count].row  = k_def[i].row;
            g_widget_count++;
        }
        shelf_widgets_save();
        return;
    }
    char line[192];
    while (fgets(line, sizeof(line), f) && g_widget_count < SHELF_MAX_WIDGETS) {
        if (line[0] == '#' || line[0] == '\n' || line[0] == '\r') continue;
        int type = 0, page = 0, col = 0, row = 0;
        char ekey[68] = "";
        int got = sscanf(line, "%d,%d,%d,%d,%67s", &type, &page, &col, &row, ekey);
        if (got >= 4) {
            if (type == SHELF_WIDGET_EXT) {
                if (got < 5 || !ekey[0] || !shelf_ext_widget_find(ekey)) continue;
            } else if (type < 0 || type >= SHELF_WIDGET_TYPE_COUNT) {
                continue;
            }
            if (page < 0 || page >= SHELF_MAX_PAGES) continue;
            if (col < 0 || col >= SHELF_GRID_COLS) continue;
            if (row < 0 || row >= SHELF_GRID_ROWS) continue;
            memset(&g_widgets[g_widget_count], 0, sizeof(g_widgets[g_widget_count]));
            g_widgets[g_widget_count].type = type;
            g_widgets[g_widget_count].page = page;
            g_widgets[g_widget_count].col = col;
            g_widgets[g_widget_count].row = row;
            if (type == SHELF_WIDGET_EXT)
                snprintf(g_widgets[g_widget_count].ext_key,
                         sizeof(g_widgets[g_widget_count].ext_key), "%s", ekey);
            g_widget_count++;
        }
    }
    fclose(f);
}

void shelf_widgets_save(void)
{
    char path[640], tmp[650];
    shelf_path(path, sizeof(path), "/home_widgets.cfg");
    snprintf(tmp, sizeof(tmp), "%s.tmp", path);
    FILE * f = fopen(tmp, "w");
    if (!f) return;
    fprintf(f, "# shelf home widgets: type,page,col,row[,ext_key]\n");
    for (int i = 0; i < g_widget_count; i++) {
        if (g_widgets[i].type == SHELF_WIDGET_EXT) {
            fprintf(f, "%d,%d,%d,%d,%s\n",
                    g_widgets[i].type, g_widgets[i].page,
                    g_widgets[i].col, g_widgets[i].row,
                    g_widgets[i].ext_key);
        } else {
            fprintf(f, "%d,%d,%d,%d\n",
                    g_widgets[i].type, g_widgets[i].page,
                    g_widgets[i].col, g_widgets[i].row);
        }
    }
    fflush(f);
    int fd = fileno(f);
    if (fd >= 0) fsync(fd);
    fclose(f);
    if (rename(tmp, path) != 0) unlink(tmp);
}

int shelf_widgets_count(void)
{
    shelf_widgets_load();
    return g_widget_count;
}

const shelf_widget_entry_t * shelf_widgets_get(int idx)
{
    shelf_widgets_load();
    if (idx < 0 || idx >= g_widget_count) return NULL;
    return &g_widgets[idx];
}

int shelf_widgets_max_page(void)
{
    shelf_widgets_load();
    int maxp = -1;
    for (int i = 0; i < g_widget_count; i++) {
        if (g_widgets[i].page > maxp) maxp = g_widgets[i].page;
    }
    return maxp;
}

bool shelf_widgets_page_has_any(int page)
{
    shelf_widgets_load();
    for (int i = 0; i < g_widget_count; i++) {
        if (g_widgets[i].page == page) return true;
    }
    return false;
}

void shelf_widgets_shift_pages(int from_page, int delta)
{
    shelf_widgets_load();
    if (delta == 0) return;
    bool changed = false;
    for (int i = 0; i < g_widget_count; i++) {
        if (g_widgets[i].page >= from_page) {
            int np = g_widgets[i].page + delta;
            if (np < 0) np = 0;
            if (np >= SHELF_MAX_PAGES) np = SHELF_MAX_PAGES - 1;
            g_widgets[i].page = np;
            changed = true;
        }
    }
    if (changed) shelf_widgets_save();
}

static bool rect_overlaps(int c1, int r1, int w1, int h1,
                          int c2, int r2, int w2, int h2)
{
    return c1 < c2 + w2 && c1 + w1 > c2 && r1 < r2 + h2 && r1 + h1 > r2;
}

bool shelf_widgets_cell_occupied(int page, int col, int row, int ignore_widget)
{
    shelf_widgets_load();
    for (int i = 0; i < g_widget_count; i++) {
        if (i == ignore_widget || g_widgets[i].page != page) continue;
        int ec = 2, er = 2;
        widget_entry_span(&g_widgets[i], &ec, &er);
        if (rect_overlaps(col, row, 1, 1, g_widgets[i].col, g_widgets[i].row, ec, er))
            return true;
    }
    return false;
}

bool shelf_widgets_rect_free(int page, int col, int row, int cw, int ch, int ignore_widget)
{
    shelf_widgets_load();
    if (page < 0 || page >= SHELF_MAX_PAGES) return false;
    if (col < 0 || row < 0 || col + cw > SHELF_GRID_COLS || row + ch > SHELF_GRID_ROWS)
        return false;
    for (int i = 0; i < g_widget_count; i++) {
        if (i == ignore_widget || g_widgets[i].page != page) continue;
        int ec = 2, er = 2;
        widget_entry_span(&g_widgets[i], &ec, &er);
        if (rect_overlaps(col, row, cw, ch, g_widgets[i].col, g_widgets[i].row, ec, er))
            return false;
    }
    if (g_on_app_rect_occupied && g_on_app_rect_occupied(page, col, row, cw, ch))
        return false;
    return true;
}

int shelf_widgets_add(int type, int min_widget_page)
{
    shelf_widgets_load();
    if (type < 0 || type >= SHELF_WIDGET_TYPE_COUNT) return -1;
    if (g_widget_count >= SHELF_MAX_WIDGETS) return -1;
    int cw = w_cols[type], ch = w_rows[type];
    if (min_widget_page < 0) min_widget_page = 0;

    for (int p = min_widget_page; p < SHELF_MAX_PAGES; p++) {
        for (int r = 0; r <= SHELF_GRID_ROWS - ch; r++) {
            for (int c = 0; c <= SHELF_GRID_COLS - cw; c++) {
                if (shelf_widgets_rect_free(p, c, r, cw, ch, -1)) {
                    int idx = g_widget_count++;
                    memset(&g_widgets[idx], 0, sizeof(g_widgets[idx]));
                    g_widgets[idx].type = type;
                    g_widgets[idx].page = p;
                    g_widgets[idx].col = c;
                    g_widgets[idx].row = r;
                    shelf_widgets_save();
                    return idx;
                }
            }
        }
    }
    return -1;
}

int shelf_widgets_add_ext(const char * ext_key, int min_widget_page)
{
    shelf_widgets_load();
    if (!ext_key || !ext_key[0] || g_widget_count >= SHELF_MAX_WIDGETS) return -1;
    const shelf_ext_widget_t * ew = shelf_ext_widget_find(ext_key);
    if (!ew) return -1;
    int cw = ew->cols, ch = ew->rows;
    if (min_widget_page < 0) min_widget_page = 0;

    for (int p = min_widget_page; p < SHELF_MAX_PAGES; p++) {
        for (int r = 0; r <= SHELF_GRID_ROWS - ch; r++) {
            for (int c = 0; c <= SHELF_GRID_COLS - cw; c++) {
                if (shelf_widgets_rect_free(p, c, r, cw, ch, -1)) {
                    int idx = g_widget_count++;
                    memset(&g_widgets[idx], 0, sizeof(g_widgets[idx]));
                    g_widgets[idx].type = SHELF_WIDGET_EXT;
                    g_widgets[idx].page = p;
                    g_widgets[idx].col = c;
                    g_widgets[idx].row = r;
                    snprintf(g_widgets[idx].ext_key, sizeof(g_widgets[idx].ext_key), "%s", ext_key);
                    shelf_widgets_save();
                    return idx;
                }
            }
        }
    }
    return -1;
}

void shelf_widgets_remove_ext_key(const char * ext_key)
{
    shelf_widgets_load();
    if (!ext_key || !ext_key[0]) return;
    bool changed = false;
    for (int i = g_widget_count - 1; i >= 0; i--) {
        if (g_widgets[i].type == SHELF_WIDGET_EXT &&
            strcmp(g_widgets[i].ext_key, ext_key) == 0) {
            for (int j = i; j + 1 < g_widget_count; j++)
                g_widgets[j] = g_widgets[j + 1];
            g_widget_count--;
            changed = true;
        }
    }
    if (changed) shelf_widgets_save();
}

bool shelf_widgets_move(int idx, int page, int col, int row)
{
    shelf_widgets_load();
    if (idx < 0 || idx >= g_widget_count) return false;
    int cw = 2, ch = 2;
    widget_entry_span(&g_widgets[idx], &cw, &ch);
    if (page < 0 || page >= SHELF_MAX_PAGES) return false;
    if (col < 0) col = 0;
    if (col > SHELF_GRID_COLS - cw) col = SHELF_GRID_COLS - cw;
    if (row < 0) row = 0;
    if (row > SHELF_GRID_ROWS - ch) row = SHELF_GRID_ROWS - ch;
    if (!shelf_widgets_rect_free(page, col, row, cw, ch, idx))
        return false;
    g_widgets[idx].page = page;
    g_widgets[idx].col = col;
    g_widgets[idx].row = row;
    shelf_widgets_save();
    return true;
}

void shelf_widgets_remove(int idx)
{
    shelf_widgets_load();
    if (idx < 0 || idx >= g_widget_count) return;
    for (int i = idx; i + 1 < g_widget_count; i++)
        g_widgets[i] = g_widgets[i + 1];
    g_widget_count--;
    shelf_widgets_save();
}

/* ---------------- Data Helpers: Favorite Artist, Random Album/Song, Live Media ---------------- */

/* Aspect-fill center-crop + resize once at load time into exact (dw x dh)
 * RGB565 so LVGL blits 1:1 pixels with ZERO scaling during swipe. */
static uint16_t * crop_scale_rgb565(const uint16_t * src, int sw, int sh, int dw, int dh)
{
    if (!src || sw <= 0 || sh <= 0 || dw <= 0 || dh <= 0) return NULL;
    uint16_t * dst = (uint16_t *) malloc((size_t) dw * (size_t) dh * sizeof(uint16_t));
    if (!dst) return NULL;
    if (sw == dw && sh == dh) {
        memcpy(dst, src, (size_t) dw * (size_t) dh * sizeof(uint16_t));
        return dst;
    }
    /* Compute largest aspect-matched source crop rectangle (cover mode). */
    int cw = sw, ch = sh;
    if ((int64_t) sw * dh > (int64_t) dw * sh) {
        cw = (int) (((int64_t) sh * dw) / dh);
        if (cw < 1) cw = 1;
    } else {
        ch = (int) (((int64_t) sw * dh) / dw);
        if (ch < 1) ch = 1;
    }
    int cx = (sw - cw) / 2;
    int cy = (sh - ch) / 2;
    for (int y = 0; y < dh; y++) {
        int sy = cy + (int) (((int64_t) y * ch) / dh);
        if (sy >= sh) sy = sh - 1;
        const uint16_t * srow = src + (size_t) sy * (size_t) sw;
        uint16_t * drow = dst + (size_t) y * (size_t) dw;
        for (int x = 0; x < dw; x++) {
            int sx = cx + (int) (((int64_t) x * cw) / dw);
            if (sx >= sw) sx = sw - 1;
            drow[x] = srow[sx];
        }
    }
    return dst;
}

static uint16_t * decode_track_cover_exact(const char * apath, int dw, int dh)
{
    if (!apath || !apath[0] || dw <= 0 || dh <= 0) return NULL;
    int side = dw > dh ? dw : dh;
    if (side > 240) side = 240; /* fast decode cap, then aspect-fill once */
    uint16_t * px = NULL;
    int pw = 0, ph = 0;
    if (!shelf_cover_pak_get_by_path(apath, side, &px, &pw, &ph) || !px)
        return NULL;
    if (pw == dw && ph == dh) return px;
    uint16_t * exact = crop_scale_rgb565(px, pw, ph, dw, dh);
    free(px);
    return exact;
}

static uint16_t * decode_image_file_exact(const char * fpath, int dw, int dh)
{
    if (!fpath || !fpath[0] || dw <= 0 || dh <= 0) return NULL;
    int max_side = dw > dh ? dw : dh;
    if (max_side > 320) max_side = 320;
    uint16_t * px = NULL;
    int pw = 0, ph = 0;
    if (!shelf_image_decode_fit(fpath, max_side, max_side, &px, &pw, &ph) || !px) {
        free(px);
        return NULL;
    }
    if (pw == dw && ph == dh) return px;
    uint16_t * exact = crop_scale_rgb565(px, pw, ph, dw, dh);
    free(px);
    return exact;
}

static int bind_widget_pixels_slot(widget_ui_t * u, int slot, uint16_t * px, int w, int h)
{
    if (!u || slot < 0 || slot >= W_MAX_PIX || !px) {
        free(px);
        return -1;
    }
    if (u->imgs[slot]) lv_image_set_src(u->imgs[slot], NULL);
    if (u->pixels[slot]) {
        lv_image_cache_drop(&u->dscs[slot]);
        free(u->pixels[slot]);
    }
    u->pixels[slot] = px;
    memset(&u->dscs[slot], 0, sizeof(u->dscs[slot]));
    u->dscs[slot].header.magic = LV_IMAGE_HEADER_MAGIC;
    u->dscs[slot].header.cf = LV_COLOR_FORMAT_RGB565;
    u->dscs[slot].header.w = (uint32_t) w;
    u->dscs[slot].header.h = (uint32_t) h;
    u->dscs[slot].header.stride = (uint32_t) w * 2;
    u->dscs[slot].data_size = (uint32_t) w * (uint32_t) h * 2;
    u->dscs[slot].data = (const uint8_t *) px;
    if (slot + 1 > u->pix_count) u->pix_count = slot + 1;
    return slot;
}

typedef struct {
    char artist[192];
    int album_count;
    int track_count;
    char album_paths[3][512];
    char album_names[3][192];
} fav_artist_info_t;

static int split_track_artists(const shelf_audio_track_t * t,
                               char out[][SHELF_ARTIST_NAME_MAX], int max)
{
    const char * base = (t && t->artist[0]) ? t->artist : (t ? t->album_artist : "");
    if (!base || !base[0]) return 0;
    unsigned seps = shelf_artist_split_artists() ? shelf_artist_separators() : 0;
    int n = seps ? shelf_artist_split_names(base, seps, out, max) : 0;
    if (n <= 0) {
        snprintf(out[0], SHELF_ARTIST_NAME_MAX, "%s", base);
        return 1;
    }
    return n;
}

static bool is_unknown_artist_name(const char * s)
{
    if (!s || !s[0]) return true;
    return strcasecmp(s, "未知艺人") == 0 || strcasecmp(s, "Unknown") == 0 ||
           strcasecmp(s, "Unknown Artist") == 0;
}

static void pick_fav_artist(fav_artist_info_t * out)
{
    memset(out, 0, sizeof(*out));
    snprintf(out->artist, sizeof(out->artist), "未知艺人");

    /* Ensure user's artist-splitting config is loaded even before Music App opens. */
    shelf_artist_config_load();
    unsigned seps = shelf_artist_split_artists() ? shelf_artist_separators() : 0;

    shelf_audio_track_t * tracks = NULL;
    int count = 0;
    shelf_audio_read_list(&tracks, &count);
    if (!tracks || count <= 0) {
        shelf_audio_free_list(tracks, count);
        return;
    }
    g_built_with_tracks = true;

    /* 1. Try reading top artist persisted by Music App, normalizing via artist split. */
    char top_artist[SHELF_ARTIST_NAME_MAX] = "";
    char cfg[640];
    shelf_path(cfg, sizeof(cfg), "/data/music_top.cfg");
    FILE * tf = fopen(cfg, "r");
    if (tf) {
        char line[512];
        while (fgets(line, sizeof(line), tf)) {
            char * nl = strpbrk(line, "\r\n");
            if (nl) *nl = '\0';
            if (strncmp(line, "A\t", 2) == 0 && line[2]) {
                char parts[SHELF_ARTIST_PARTS_MAX][SHELF_ARTIST_NAME_MAX];
                int n = seps ? shelf_artist_split_names(line + 2, seps, parts, SHELF_ARTIST_PARTS_MAX) : 0;
                const char * cand = (n > 0 && parts[0][0]) ? parts[0] : (line + 2);
                if (!is_unknown_artist_name(cand)) {
                    snprintf(top_artist, sizeof(top_artist), "%s", cand);
                    break;
                }
            }
        }
        fclose(tf);
    }

    /* Verify persisted top_artist actually matches at least 1 split track in library. */
    if (top_artist[0]) {
        bool exists = false;
        for (int i = 0; i < count && !exists; i++) {
            char parts[SHELF_ARTIST_PARTS_MAX][SHELF_ARTIST_NAME_MAX];
            int n = split_track_artists(&tracks[i], parts, SHELF_ARTIST_PARTS_MAX);
            for (int p = 0; p < n; p++) {
                if (strcasecmp(parts[p], top_artist) == 0) { exists = true; break; }
            }
        }
        if (!exists) top_artist[0] = '\0';
    }

    /* 2. If no valid persisted top_artist, tally split artists across the library. */
    if (!top_artist[0]) {
        typedef struct { char name[SHELF_ARTIST_NAME_MAX]; int cnt; } ac_t;
        ac_t best[48];
        int bc = 0;
        for (int i = 0; i < count; i++) {
            char parts[SHELF_ARTIST_PARTS_MAX][SHELF_ARTIST_NAME_MAX];
            int n = split_track_artists(&tracks[i], parts, SHELF_ARTIST_PARTS_MAX);
            for (int p = 0; p < n; p++) {
                if (is_unknown_artist_name(parts[p])) continue;
                int found = -1;
                for (int j = 0; j < bc; j++) {
                    if (strcasecmp(best[j].name, parts[p]) == 0) { found = j; break; }
                }
                if (found >= 0) best[found].cnt++;
                else if (bc < 48) {
                    snprintf(best[bc].name, sizeof(best[bc].name), "%s", parts[p]);
                    best[bc].cnt = 1;
                    bc++;
                }
            }
        }
        int best_i = 0;
        for (int j = 1; j < bc; j++)
            if (best[j].cnt > best[best_i].cnt) best_i = j;
        if (bc > 0) snprintf(top_artist, sizeof(top_artist), "%s", best[best_i].name);
    }

    if (!top_artist[0]) {
        char parts[SHELF_ARTIST_PARTS_MAX][SHELF_ARTIST_NAME_MAX];
        int n = split_track_artists(&tracks[0], parts, SHELF_ARTIST_PARTS_MAX);
        snprintf(top_artist, sizeof(top_artist), "%s",
                 (n > 0 && parts[0][0]) ? parts[0] : "未知艺人");
    }
    snprintf(out->artist, sizeof(out->artist), "%s", top_artist);

    /* 3. Collect up to 3 distinct albums matching the split top_artist. */
    for (int i = 0; i < count; i++) {
        char parts[SHELF_ARTIST_PARTS_MAX][SHELF_ARTIST_NAME_MAX];
        int n = split_track_artists(&tracks[i], parts, SHELF_ARTIST_PARTS_MAX);
        bool match = false;
        for (int p = 0; p < n; p++) {
            if (strcasecmp(parts[p], top_artist) == 0) { match = true; break; }
        }
        if (!match) continue;
        out->track_count++;
        const char * alb = tracks[i].album[0] ? tracks[i].album : tracks[i].title;
        if (!alb || !alb[0]) alb = "未知专辑";
        bool seen = false;
        for (int k = 0; k < out->album_count; k++) {
            if (strcasecmp(out->album_names[k], alb) == 0) { seen = true; break; }
        }
        if (!seen && out->album_count < 3) {
            snprintf(out->album_names[out->album_count], sizeof(out->album_names[0]), "%s", alb);
            snprintf(out->album_paths[out->album_count], sizeof(out->album_paths[0]), "%s", tracks[i].path);
            out->album_count++;
        }
    }
    shelf_audio_free_list(tracks, count);
}

static bool pick_random_album_cached(int slot,
                                     char * album, size_t album_cap,
                                     char * artist, size_t artist_cap,
                                     char * apath, size_t path_cap)
{
    time_t now = time(NULL);
    if (slot >= 0 && slot < SHELF_MAX_WIDGETS) {
        rand_widget_cache_t * c = &g_rand_cache[slot];
        if (c->type == SHELF_WIDGET_RANDOM_ALBUM && c->path[0] &&
            (g_edit_mode || (now >= c->picked_at && (now - c->picked_at) < W_RANDOM_REFRESH_SEC))) {
            snprintf(album, album_cap, "%s", c->album);
            snprintf(artist, artist_cap, "%s", c->artist);
            snprintf(apath, path_cap, "%s", c->path);
            return true;
        }
    }
    snprintf(album, album_cap, "暂无专辑");
    snprintf(artist, artist_cap, "点击打开音乐");
    apath[0] = '\0';
    shelf_audio_track_t * tracks = NULL;
    int count = 0;
    shelf_audio_read_list(&tracks, &count);
    if (!tracks || count <= 0) {
        shelf_audio_free_list(tracks, count);
        return false;
    }
    g_built_with_tracks = true;
    unsigned seed = (unsigned) now ^ (unsigned) (slot * 2654435761u) ^ 0x5A3Cu;
    int pick = (int) (seed % (unsigned) count);
    const shelf_audio_track_t * t = &tracks[pick];
    snprintf(album, album_cap, "%s", t->album[0] ? t->album : (t->title[0] ? t->title : "未知专辑"));
    snprintf(artist, artist_cap, "%s", t->artist[0] ? t->artist : "未知艺人");
    snprintf(apath, path_cap, "%s", t->path);
    shelf_audio_free_list(tracks, count);
    if (slot >= 0 && slot < SHELF_MAX_WIDGETS) {
        rand_widget_cache_t * c = &g_rand_cache[slot];
        memset(c, 0, sizeof(*c));
        c->type = SHELF_WIDGET_RANDOM_ALBUM;
        c->picked_at = now;
        snprintf(c->album, sizeof(c->album), "%s", album);
        snprintf(c->artist, sizeof(c->artist), "%s", artist);
        snprintf(c->path, sizeof(c->path), "%s", apath);
    }
    return true;
}

static int pick_random_song_cached(int slot,
                                   char * title, size_t title_cap,
                                   char * artist, size_t artist_cap,
                                   char * apath, size_t path_cap)
{
    time_t now = time(NULL);
    if (slot >= 0 && slot < SHELF_MAX_WIDGETS) {
        rand_widget_cache_t * c = &g_rand_cache[slot];
        if (c->type == SHELF_WIDGET_RANDOM_SONG && c->path[0] &&
            (g_edit_mode || (now >= c->picked_at && (now - c->picked_at) < W_RANDOM_REFRESH_SEC))) {
            snprintf(title, title_cap, "%s", c->title);
            snprintf(artist, artist_cap, "%s", c->artist);
            snprintf(apath, path_cap, "%s", c->path);
            return c->track_idx;
        }
    }
    snprintf(title, title_cap, "暂无歌曲");
    snprintf(artist, artist_cap, "点击打开音乐");
    apath[0] = '\0';
    shelf_audio_track_t * tracks = NULL;
    int count = 0;
    shelf_audio_read_list(&tracks, &count);
    if (!tracks || count <= 0) {
        shelf_audio_free_list(tracks, count);
        return -1;
    }
    g_built_with_tracks = true;
    unsigned seed = (unsigned) now ^ (unsigned) ((slot + 7) * 2246822519u) ^ 0xA91Fu;
    int pick = (int) (seed % (unsigned) count);
    const shelf_audio_track_t * t = &tracks[pick];
    snprintf(title, title_cap, "%s", t->title[0] ? t->title : "未知曲目");
    snprintf(artist, artist_cap, "%s", t->artist[0] ? t->artist : "未知艺人");
    snprintf(apath, path_cap, "%s", t->path);
    shelf_audio_free_list(tracks, count);
    if (slot >= 0 && slot < SHELF_MAX_WIDGETS) {
        rand_widget_cache_t * c = &g_rand_cache[slot];
        memset(c, 0, sizeof(*c));
        c->type = SHELF_WIDGET_RANDOM_SONG;
        c->picked_at = now;
        c->track_idx = pick;
        snprintf(c->title, sizeof(c->title), "%s", title);
        snprintf(c->artist, sizeof(c->artist), "%s", artist);
        snprintf(c->path, sizeof(c->path), "%s", apath);
    }
    return pick;
}

static bool pick_random_photo_cached(int slot, char * out_path, size_t cap)
{
    time_t now = time(NULL);
    if (slot >= 0 && slot < SHELF_MAX_WIDGETS) {
        rand_widget_cache_t * c = &g_rand_cache[slot];
        if (c->type == SHELF_WIDGET_GALLERY_PHOTO && c->path[0] &&
            access(c->path, R_OK) == 0 &&
            (g_edit_mode || (now >= c->picked_at && (now - c->picked_at) < W_RANDOM_REFRESH_SEC))) {
            snprintf(out_path, cap, "%s", c->path);
            return true;
        }
    }
    static const char * const roots[] = { "/card/Pictures", "/card" };
    char candidates[32][512];
    int count = 0;
    for (int ri = 0; ri < 2 && count == 0; ri++) {
        DIR * d = opendir(roots[ri]);
        if (!d) continue;
        struct dirent * ent;
        while ((ent = readdir(d)) != NULL && count < 32) {
            if (ent->d_name[0] == '.') continue;
            if (!shelf_image_ext_supported(ent->d_name)) continue;
            if (snprintf(candidates[count], sizeof(candidates[count]),
                         "%s/%s", roots[ri], ent->d_name) < (int) sizeof(candidates[count]))
                count++;
        }
        closedir(d);
    }
    if (count == 0) {
        char fallback[512];
        shelf_path(fallback, sizeof(fallback), "/Pictures");
        DIR * d = opendir(fallback);
        if (d) {
            struct dirent * ent;
            while ((ent = readdir(d)) != NULL && count < 32) {
                if (ent->d_name[0] == '.') continue;
                if (!shelf_image_ext_supported(ent->d_name)) continue;
                if (snprintf(candidates[count], sizeof(candidates[count]),
                             "%s/%s", fallback, ent->d_name) < (int) sizeof(candidates[count]))
                    count++;
            }
            closedir(d);
        }
    }
    if (count == 0) return false;
    unsigned seed = (unsigned) now ^ (unsigned) (slot * 1315423911u);
    int pick = (int) (seed % (unsigned) count);
    snprintf(out_path, cap, "%s", candidates[pick]);
    if (slot >= 0 && slot < SHELF_MAX_WIDGETS) {
        rand_widget_cache_t * c = &g_rand_cache[slot];
        memset(c, 0, sizeof(*c));
        c->type = SHELF_WIDGET_GALLERY_PHOTO;
        c->picked_at = now;
        snprintf(c->path, sizeof(c->path), "%s", out_path);
    }
    return true;
}

typedef struct {
    int source; /* 0=local, 1=media3p, 2=bt, 3=dlna, 4=airplay */
    bool playing;
    bool active;
    char title[192];
    char artist[192];
    char cover_path[512];
    char track_path[512];
    char live_lyric[256];
    uint64_t pos_ms;
} w_now_playing_t;

static void read_now_playing(w_now_playing_t * np)
{
    memset(np, 0, sizeof(*np));
    snprintf(np->title, sizeof(np->title), "未在播放");
    snprintf(np->artist, sizeof(np->artist), "轻触打开音乐");

    if (shelf_media_is_active()) {
        shelf_media_state_t ms;
        shelf_media_get_state(&ms);
        if (ms.title[0]) {
            np->source = 1;
            np->active = true;
            np->playing = ms.playing;
            snprintf(np->title, sizeof(np->title), "%s", ms.title);
            snprintf(np->artist, sizeof(np->artist), "%s", ms.artist[0] ? ms.artist : "第三方音乐");
            snprintf(np->cover_path, sizeof(np->cover_path), "%s", ms.cover_path);
            if (ms.lrc_path[0]) snprintf(np->track_path, sizeof(np->track_path), "%s", ms.lrc_path);
            np->pos_ms = ms.position_ms;
            return;
        }
    }

    shelf_bt_state_t bt;
    memset(&bt, 0, sizeof(bt));
    shelf_bt_get_state(&bt);
    if (bt.dac_mode && bt.dac_receiving && !bt.dac_audio_suspended &&
        shelf_ui_bt_dac_show_np() && bt.dac_title[0]) {
        np->source = 2;
        np->active = true;
        np->playing = (strcasecmp(bt.dac_status, "playing") == 0);
        snprintf(np->title, sizeof(np->title), "%s", bt.dac_title);
        snprintf(np->artist, sizeof(np->artist), "%s", bt.dac_artist[0] ? bt.dac_artist : "蓝牙音频");
        snprintf(np->live_lyric, sizeof(np->live_lyric), "%s", bt.dac_lyric);
        np->pos_ms = bt.dac_position_ms;
        return;
    }

    shelf_dlna_state_t dl;
    memset(&dl, 0, sizeof(dl));
    shelf_dlna_get_state(&dl);
    if (dl.active && (dl.playing || dl.title[0])) {
        np->source = 3;
        np->active = true;
        np->playing = dl.playing;
        snprintf(np->title, sizeof(np->title), "%s", dl.title[0] ? dl.title : "DLNA 音频");
        snprintf(np->artist, sizeof(np->artist), "%s", dl.artist[0] ? dl.artist : "DLNA 投送");
        snprintf(np->cover_path, sizeof(np->cover_path), "%s", dl.cover_path);
        return;
    }

    shelf_airplay_state_t ap;
    memset(&ap, 0, sizeof(ap));
    shelf_airplay_get_state(&ap);
    if (ap.active && ap.streaming) {
        np->source = 4;
        np->active = true;
        np->playing = true;
        snprintf(np->title, sizeof(np->title), "%s", ap.title[0] ? ap.title : "AirPlay");
        snprintf(np->artist, sizeof(np->artist), "%s", ap.artist[0] ? ap.artist : "无线音频");
        snprintf(np->cover_path, sizeof(np->cover_path), "%s", ap.cover_path);
        return;
    }

    shelf_audio_state_t st;
    if (shelf_audio_read_state(&st) && st.total > 0 && st.track >= 0) {
        np->source = 0;
        np->active = (st.state != SHELF_AUDIO_STOPPED) || st.played;
        np->playing = (st.state == SHELF_AUDIO_PLAYING);
        np->pos_ms = st.position_ms;
        if (st.track != g_np_cached_track || st.total != g_np_cached_total) {
            g_np_cached_track = st.track;
            g_np_cached_total = st.total;
            g_np_cached_title[0] = '\0';
            g_np_cached_artist[0] = '\0';
            g_np_cached_path[0] = '\0';
            shelf_audio_track_t * tracks = NULL;
            int cnt = 0;
            shelf_audio_read_list(&tracks, &cnt);
            if (tracks && st.track >= 0 && st.track < cnt) {
                if (tracks[st.track].title[0])
                    snprintf(g_np_cached_title, sizeof(g_np_cached_title), "%s", tracks[st.track].title);
                snprintf(g_np_cached_artist, sizeof(g_np_cached_artist), "%s",
                         tracks[st.track].artist[0] ? tracks[st.track].artist : "本地音乐");
                snprintf(g_np_cached_path, sizeof(g_np_cached_path), "%s", tracks[st.track].path);
            }
            shelf_audio_free_list(tracks, cnt);
        }
        if (st.title[0]) snprintf(np->title, sizeof(np->title), "%s", st.title);
        else if (g_np_cached_title[0]) snprintf(np->title, sizeof(np->title), "%s", g_np_cached_title);
        if (g_np_cached_artist[0]) snprintf(np->artist, sizeof(np->artist), "%s", g_np_cached_artist);
        if (g_np_cached_path[0]) snprintf(np->track_path, sizeof(np->track_path), "%s", g_np_cached_path);
    }
}

/* ---------------- Widget Action Callbacks ---------------- */

static void w_del_cb(lv_event_t * e)
{
    lv_event_stop_bubbling(e);
    int idx = (int) (intptr_t) lv_event_get_user_data(e);
    if (g_on_delete) g_on_delete(idx);
}

static void w_open_music_wps_cb(lv_event_t * e)
{
    lv_event_stop_bubbling(e);
    if (g_edit_mode) return;
    lv_obj_t * src = lv_event_get_current_target_obj(e);
    w_now_playing_t np;
    read_now_playing(&np);
    if (np.active || np.source != 0) {
        shelf_ui_open_wps_overlay();
        return;
    }
    if (g_on_open_app) g_on_open_app("music", src);
}

static void w_media_btn_cb(lv_event_t * e)
{
    lv_event_stop_bubbling(e);
    if (g_edit_mode) return;
    int act = (int) (intptr_t) lv_event_get_user_data(e); /* -1=prev, 0=toggle, 1=next */
    w_now_playing_t np;
    read_now_playing(&np);
    if (np.source == 1) {
        if (act < 0) shelf_media_prev();
        else if (act > 0) shelf_media_next();
        else shelf_media_toggle_pause();
    } else if (np.source == 2) {
        shelf_bt_dac_control(act);
    } else {
        if (act < 0) shelf_audio_command("prev");
        else if (act > 0) shelf_audio_command("next");
        else shelf_audio_command("toggle");
    }
    g_last_media_tick = 0; /* refresh UI on next tick */
}

static void w_open_artist_cb(lv_event_t * e)
{
    lv_event_stop_bubbling(e);
    if (g_edit_mode) return;
    int idx = (int) (intptr_t) lv_event_get_user_data(e);
    lv_obj_t * src = lv_event_get_current_target_obj(e);
    if (idx >= 0 && idx < SHELF_MAX_WIDGETS && g_ui[idx].action_arg1[0])
        shelf_music_ui_request_open_artist(g_ui[idx].action_arg1);
    if (g_on_open_app) g_on_open_app("music", src);
}

static void w_open_album_cb(lv_event_t * e)
{
    lv_event_stop_bubbling(e);
    if (g_edit_mode) return;
    int idx = (int) (intptr_t) lv_event_get_user_data(e);
    lv_obj_t * src = lv_event_get_current_target_obj(e);
    if (idx >= 0 && idx < SHELF_MAX_WIDGETS && g_ui[idx].action_arg1[0])
        shelf_music_ui_request_open_album(g_ui[idx].action_arg1, g_ui[idx].action_arg2);
    if (g_on_open_app) g_on_open_app("music", src);
}

static void w_play_random_song_cb(lv_event_t * e)
{
    lv_event_stop_bubbling(e);
    if (g_edit_mode) return;
    int idx = (int) (intptr_t) lv_event_get_user_data(e);
    lv_obj_t * src = lv_event_get_current_target_obj(e);
    if (idx >= 0 && idx < SHELF_MAX_WIDGETS && g_ui[idx].action_track >= 0) {
        shelf_audio_command("play %d", g_ui[idx].action_track);
        shelf_music_ui_request_open_wps();
    }
    if (g_on_open_app) g_on_open_app("music", src);
}

static void w_open_photos_cb(lv_event_t * e)
{
    lv_event_stop_bubbling(e);
    if (g_edit_mode) return;
    lv_obj_t * src = lv_event_get_current_target_obj(e);
    if (g_on_open_app) g_on_open_app("photos", src);
}

/* ---------------- Live Updaters ---------------- */

static void update_clock_widget(widget_ui_t * u, const struct tm * tm)
{
    if (!u || !u->root) return;
    bool valid = (tm->tm_year + 1900 >= 2020);
    int hh = valid ? tm->tm_hour : 12;
    int mm = valid ? tm->tm_min : 0;
    char tbuf[16], hbuf[8], mbuf[8], dbuf[32];
    if (valid) {
        snprintf(tbuf, sizeof(tbuf), "%02d:%02d", hh, mm);
        snprintf(hbuf, sizeof(hbuf), "%02d", hh);
        snprintf(mbuf, sizeof(mbuf), "%02d", mm);
        const char * lc = shelf_i18n_lang();
        if (lc && (strncmp(lc, "zh", 2) == 0 || strcmp(lc, "ja") == 0))
            snprintf(dbuf, sizeof(dbuf), "%d月%d日 %s",
                     tm->tm_mon + 1, tm->tm_mday, TR(w_weekdays[tm->tm_wday % 7]));
        else
            snprintf(dbuf, sizeof(dbuf), "%02d/%02d %s",
                     tm->tm_mon + 1, tm->tm_mday, TR(w_weekdays[tm->tm_wday % 7]));
    } else {
        snprintf(tbuf, sizeof(tbuf), "--:--");
        snprintf(hbuf, sizeof(hbuf), "--");
        snprintf(mbuf, sizeof(mbuf), "--");
        snprintf(dbuf, sizeof(dbuf), "%s", TR("等待校时"));
    }
    if (u->lbl_time) lv_label_set_text(u->lbl_time, tbuf);
    if (u->lbl_hour) lv_label_set_text(u->lbl_hour, hbuf);
    if (u->lbl_min) lv_label_set_text(u->lbl_min, mbuf);
    if (u->lbl_date) lv_label_set_text(u->lbl_date, dbuf);
}

static void update_music_widget(widget_ui_t * u, const w_now_playing_t * np)
{
    if (!u || !u->root || !np) return;
    if (u->lbl_title && strcmp(lv_label_get_text(u->lbl_title), np->title) != 0)
        lv_label_set_text(u->lbl_title, np->title);
    if (u->lbl_sub && strcmp(lv_label_get_text(u->lbl_sub), np->artist) != 0)
        lv_label_set_text(u->lbl_sub, np->artist);
    int pstate = np->playing ? 1 : 0;
    if (u->play_icon && u->last_playing != pstate) {
        u->last_playing = pstate;
        shelf_icon_set(u->play_icon, np->playing ? "pause_fill" : "play_arrow_fill");
    }

    if (u->cover_img) {
        const char * key = np->cover_path[0] ? np->cover_path : np->track_path;
        if (strcmp(key, u->cover_key) != 0) {
            snprintf(u->cover_key, sizeof(u->cover_key), "%s", key);
            int dw = u->box_w > 0 ? u->box_w : 148;
            int dh = u->box_h > 0 ? u->box_h : 148;
            uint16_t * px = NULL;
            if (np->cover_path[0]) {
                px = decode_image_file_exact(np->cover_path, dw, dh);
            } else if (np->track_path[0]) {
                px = decode_track_cover_exact(np->track_path, dw, dh);
            }
            if (px) {
                bind_widget_pixels_slot(u, 0, px, dw, dh);
                lv_image_set_src(u->cover_img, &u->dscs[0]);
                lv_obj_remove_flag(u->cover_img, LV_OBJ_FLAG_HIDDEN);
                if (u->cover_ph) lv_obj_add_flag(u->cover_ph, LV_OBJ_FLAG_HIDDEN);
            } else {
                lv_obj_add_flag(u->cover_img, LV_OBJ_FLAG_HIDDEN);
                if (u->cover_ph) lv_obj_remove_flag(u->cover_ph, LV_OBJ_FLAG_HIDDEN);
            }
        }
    }
}

static void update_lyrics_widget(widget_ui_t * u, const w_now_playing_t * np)
{
    if (!u || !u->root || !np) return;
    if (u->lbl_title && strcmp(lv_label_get_text(u->lbl_title), np->title) != 0)
        lv_label_set_text(u->lbl_title, np->title);

    const char * pri = "轻触进入音乐，享受此刻旋律";
    const char * sub = "";

    if (np->source == 2 && np->live_lyric[0]) {
        pri = np->live_lyric;
    } else if (np->track_path[0]) {
        if (strcmp(g_w_lyrics_key, np->track_path) != 0) {
            shelf_lyrics_free(&g_w_lyrics);
            snprintf(g_w_lyrics_key, sizeof(g_w_lyrics_key), "%s", np->track_path);
            shelf_lyrics_load(np->track_path, np->title, &g_w_lyrics);
        }
        if (g_w_lyrics.count > 0) {
            int li = g_w_lyrics.synced ? shelf_lyrics_line_at(&g_w_lyrics, np->pos_ms) : 0;
            if (li < 0) li = 0;
            if (li < g_w_lyrics.count) {
                const shelf_lyric_line_t * ln = &g_w_lyrics.lines[li];
                if (ln->sub_count > 0 && ln->sub[0] && ln->sub[0][0]) {
                    pri = ln->sub[0];
                    if (ln->sub_count > 1 && ln->sub[1] && ln->sub[1][0])
                        sub = ln->sub[1];
                } else if (ln->text && ln->text[0]) {
                    pri = ln->text;
                }
            }
        } else if (np->active) {
            pri = np->title;
            sub = np->artist;
        }
    } else if (np->active) {
        pri = np->title;
        sub = np->artist;
    }

    if (u->lbl_lyric && strcmp(lv_label_get_text(u->lbl_lyric), pri) != 0)
        lv_label_set_text(u->lbl_lyric, pri);
    if (u->lbl_lyric_sub && strcmp(lv_label_get_text(u->lbl_lyric_sub), sub) != 0)
        lv_label_set_text(u->lbl_lyric_sub, sub);
}

void shelf_widgets_clear_ui(void)
{
    g_drag_idx = -1;
    g_snap_animating = false;
    for (int i = 0; i < SHELF_MAX_WIDGETS; i++) {
        if (g_ui[i].root) lv_anim_delete(g_ui[i].root, NULL);
        for (int s = 0; s < W_MAX_PIX; s++) {
            if (g_ui[i].imgs[s]) lv_image_set_src(g_ui[i].imgs[s], NULL);
            if (g_ui[i].pixels[s]) {
                lv_image_cache_drop(&g_ui[i].dscs[s]);
                free(g_ui[i].pixels[s]);
            }
        }
        if (g_ui[i].root) lv_obj_delete(g_ui[i].root);
        memset(&g_ui[i], 0, sizeof(g_ui[i]));
    }
    g_last_min = -1;
    g_last_mday = -1;
    g_last_media_tick = 0;
}

/* ---------------- Drag & Drop ---------------- */

static void w_anim_x_cb(void * var, int32_t v)
{
    lv_obj_set_x((lv_obj_t *) var, v);
}

static void w_anim_y_cb(void * var, int32_t v)
{
    lv_obj_set_y((lv_obj_t *) var, v);
}

static void w_snap_done_cb(lv_anim_t * a)
{
    (void) a;
    if (!g_snap_animating) return;
    g_snap_animating = false;
    int page = g_snap_target_page;
    if (g_on_drag_state) g_on_drag_state(false);
    if (g_on_drop_rebuild) g_on_drop_rebuild(page);
}

static void w_clamp_grid(int cur_x, int cur_y, int cw, int ch, int * out_col, int * out_row)
{
    int rel_y = g_drag_layer ? (cur_y - W_TV_Y) : cur_y;
    int col = (cur_x - W_GRID_X + W_CELL_W / 2) / W_CELL_W;
    int row = (rel_y - W_GRID_Y + W_ROW_PITCH / 2) / W_ROW_PITCH;
    if (col < 0) col = 0;
    if (col > SHELF_GRID_COLS - cw) col = SHELF_GRID_COLS - cw;
    if (row < 0) row = 0;
    if (row > SHELF_GRID_ROWS - ch) row = SHELF_GRID_ROWS - ch;
    *out_col = col;
    *out_row = row;
}

static void w_drag_cb(lv_event_t * e)
{
    if (g_snap_animating) return;
    lv_event_code_t code = lv_event_get_code(e);
    int idx = (int) (intptr_t) lv_event_get_user_data(e);
    if (idx < 0 || idx >= g_widget_count || !g_ui[idx].root) return;
    if (!g_edit_mode && code != LV_EVENT_LONG_PRESSED) return;
    lv_indev_t * indev = lv_event_get_indev(e);
    if (!indev) return;
    lv_point_t p;
    lv_indev_get_point(indev, &p);

    int cw = 2, ch = 2;
    widget_entry_span(&g_widgets[idx], &cw, &ch);

    if (code == LV_EVENT_LONG_PRESSED) {
        if (g_drag_idx >= 0) return;
        if (!g_edit_mode && g_on_enter_edit) {
            g_on_enter_edit();
            if (!g_edit_mode) return;
        }
        g_drag_idx = idx;
        g_drag_orig_page = g_widgets[idx].page;
        g_drag_orig_col = g_widgets[idx].col;
        g_drag_orig_row = g_widgets[idx].row;
        g_drag_page = g_drag_orig_page;
        g_drag_edge_dir = 0;
        g_drag_edge_next_tick = 0;
        lv_area_t ca;
        lv_obj_get_coords(g_ui[idx].root, &ca);
        g_drag_start_x = p.x;
        g_drag_start_y = p.y;
        g_drag_orig_x = ca.x1;
        g_drag_orig_y = ca.y1 - 6;
        if (g_drag_layer) {
            lv_obj_set_parent(g_ui[idx].root, g_drag_layer);
            lv_obj_set_pos(g_ui[idx].root, g_drag_orig_x, g_drag_orig_y);
        }
        lv_obj_move_foreground(g_ui[idx].root);
        lv_obj_set_style_border_width(g_ui[idx].root, 2, 0);
        lv_obj_set_style_border_color(g_ui[idx].root, lv_color_hex(LIGHT_PRIMARY), 0);
        lv_obj_set_style_border_opa(g_ui[idx].root, LV_OPA_COVER, 0);
        if (g_ui[idx].del_btn) lv_obj_add_flag(g_ui[idx].del_btn, LV_OBJ_FLAG_HIDDEN);
        if (g_on_drag_state) g_on_drag_state(true);
        if (g_on_preview_slot)
            g_on_preview_slot(true, g_drag_orig_col, g_drag_orig_row, cw, ch, true);
    } else if (code == LV_EVENT_PRESSING) {
        if (g_drag_idx != idx) return;
        int nx = g_drag_orig_x + (p.x - g_drag_start_x);
        int ny = g_drag_orig_y + (p.y - g_drag_start_y);
        lv_obj_set_pos(g_ui[idx].root, nx, ny);

        int col = 0, row = 0;
        w_clamp_grid(nx, ny, cw, ch, &col, &row);
        bool ok = shelf_widgets_rect_free(g_drag_page, col, row, cw, ch, idx);
        if (g_on_preview_slot) g_on_preview_slot(true, col, row, cw, ch, ok);

        int dir = (p.x < 46) ? -1 : (p.x > SHELF_W - 46 ? 1 : 0);
        if (dir != 0 && g_on_drag_edge) {
            uint32_t now = lv_tick_get();
            if (dir != g_drag_edge_dir) {
                g_drag_edge_dir = dir;
                g_drag_edge_next_tick = now + 600;
            } else if ((int32_t) (now - g_drag_edge_next_tick) >= 0) {
                int np = g_on_drag_edge(dir);
                if (np >= 0) {
                    g_drag_page = np;
                    bool ok2 = shelf_widgets_rect_free(g_drag_page, col, row, cw, ch, idx);
                    if (g_on_preview_slot) g_on_preview_slot(true, col, row, cw, ch, ok2);
                }
                g_drag_edge_next_tick = now + 1000;
            }
        } else {
            g_drag_edge_dir = 0;
        }
    } else if (code == LV_EVENT_RELEASED || code == LV_EVENT_PRESS_LOST) {
        if (g_drag_idx != idx) return;
        g_drag_idx = -1;
        g_drag_edge_dir = 0;
        if (g_on_preview_slot) g_on_preview_slot(false, 0, 0, 0, 0, false);

        int cur_x = lv_obj_get_x(g_ui[idx].root);
        int cur_y = lv_obj_get_y(g_ui[idx].root);
        int col = 0, row = 0;
        w_clamp_grid(cur_x, cur_y, cw, ch, &col, &row);
        int target_page = g_drag_page >= 0 ? g_drag_page : g_drag_orig_page;

        int final_page = g_drag_orig_page;
        int final_col = g_drag_orig_col;
        int final_row = g_drag_orig_row;
        bool bounced = false;

        if (code == LV_EVENT_RELEASED && shelf_widgets_move(idx, target_page, col, row)) {
            final_page = g_widgets[idx].page;
            final_col = g_widgets[idx].col;
            final_row = g_widgets[idx].row;
        } else {
            bounced = (code == LV_EVENT_RELEASED &&
                       (target_page != g_drag_orig_page ||
                        col != g_drag_orig_col || row != g_drag_orig_row));
            if (target_page != g_drag_orig_page && g_on_goto_page)
                g_on_goto_page(g_drag_orig_page, true);
            if (bounced && g_on_toast)
                g_on_toast("空间不足，已弹回原位");
        }

        int tx = W_GRID_X + final_col * W_CELL_W;
        int ty = (g_drag_layer ? W_TV_Y : 0) + W_GRID_Y + final_row * W_ROW_PITCH;
        g_snap_target_page = final_page;
        g_snap_animating = true;

        lv_anim_t ax;
        lv_anim_init(&ax);
        lv_anim_set_var(&ax, g_ui[idx].root);
        lv_anim_set_values(&ax, cur_x, tx);
        lv_anim_set_duration(&ax, bounced ? 260 : 220);
        lv_anim_set_path_cb(&ax, lv_anim_path_overshoot);
        lv_anim_set_exec_cb(&ax, w_anim_x_cb);
        lv_anim_start(&ax);

        lv_anim_t ay;
        lv_anim_init(&ay);
        lv_anim_set_var(&ay, g_ui[idx].root);
        lv_anim_set_values(&ay, cur_y, ty);
        lv_anim_set_duration(&ay, bounced ? 260 : 220);
        lv_anim_set_path_cb(&ay, lv_anim_path_overshoot);
        lv_anim_set_exec_cb(&ay, w_anim_y_cb);
        lv_anim_set_completed_cb(&ay, w_snap_done_cb);
        lv_anim_start(&ay);
    }
}

/* ---------------- Widget Builders ---------------- */

static void build_stacked_covers(lv_obj_t * parent, widget_ui_t * u,
                                 const fav_artist_info_t * fa,
                                 int base_x, int base_y, int front_sz)
{
    int n = fa->album_count;
    if (n <= 0) n = 1;
    static const uint32_t ph_cols[3] = { 0x7C63C4, 0x4E86A8, 0x9E5984 };

    /* Paint from back (k = n-1) to front (k = 0) so cover #2/#3 peek out cleanly on the right. */
    int step_x = front_sz > 136 ? 30 : 28;
    for (int k = n - 1; k >= 0; k--) {
        int sz = front_sz - k * 14;
        if (sz < 56) sz = 56;
        int dx = k * step_x;
        int dy = (front_sz - sz) / 2;
        lv_obj_t * box = w_obj(parent, base_x + dx, base_y + dy, sz, sz);
        lv_obj_set_style_bg_color(box, lv_color_hex(ph_cols[k % 3]), 0);
        lv_obj_set_style_bg_opa(box, k == 0 ? 255 : (k == 1 ? 235 : 210), 0);
        lv_obj_set_style_radius(box, k == 0 ? 18 : 14, 0);
        lv_obj_set_style_clip_corner(box, true, 0);
        lv_obj_set_style_border_width(box, k == 0 ? 2 : 1, 0);
        lv_obj_set_style_border_color(box, lv_color_white(), 0);
        lv_obj_set_style_border_opa(box, k == 0 ? 115 : 65, 0);
        lv_obj_clear_flag(box, LV_OBJ_FLAG_CLICKABLE);

        lv_obj_t * nic = shelf_icon_create(box, "music_note", (sz - 28) / 2, (sz - 28) / 2, 28);
        lv_obj_set_style_image_recolor(nic, lv_color_white(), 0);
        lv_obj_set_style_image_recolor_opa(nic, 175, 0);

        if (k < fa->album_count && fa->album_paths[k][0]) {
            uint16_t * px = decode_track_cover_exact(fa->album_paths[k], sz, sz);
            if (px) {
                bind_widget_pixels_slot(u, k, px, sz, sz);
                lv_obj_t * im = lv_image_create(box);
                lv_image_set_src(im, &u->dscs[k]);
                lv_obj_set_pos(im, 0, 0);
                lv_obj_set_size(im, sz, sz);
                lv_image_set_inner_align(im, LV_IMAGE_ALIGN_TOP_LEFT);
                lv_obj_clear_flag(im, LV_OBJ_FLAG_CLICKABLE);
                if (k > 0) lv_obj_set_style_image_opa(im, k == 1 ? 230 : 195, 0);
                u->imgs[k] = im;
                lv_obj_add_flag(nic, LV_OBJ_FLAG_HIDDEN);
            }
        }
    }
}

static lv_obj_t * make_w_ctrl_btn(lv_obj_t * parent, int x, int y, int sz,
                                  const char * icon, int ic_sz, bool filled, int act)
{
    lv_obj_t * b = w_obj(parent, x, y, sz, sz);
    lv_obj_add_flag(b, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(b, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_set_style_radius(b, sz / 2, 0);
    lv_obj_set_style_bg_color(b, lv_color_white(), 0);
    lv_obj_set_style_bg_opa(b, filled ? 235 : 32, 0);
    lv_obj_set_style_bg_opa(b, filled ? 255 : 64, LV_PART_MAIN | LV_STATE_PRESSED);
    lv_obj_add_event_cb(b, w_media_btn_cb, LV_EVENT_SHORT_CLICKED, (void *) (intptr_t) act);
    lv_obj_t * ic = shelf_icon_create(b, icon, (sz - ic_sz) / 2, (sz - ic_sz) / 2, ic_sz);
    lv_obj_set_style_image_recolor(ic, filled ? lv_color_hex(0x2B1E4E) : lv_color_white(), 0);
    lv_obj_set_style_image_recolor_opa(ic, LV_OPA_COVER, 0);
    return ic;
}

static void build_cover_card_scrim(lv_obj_t * root, int w, int h, int scrim_h)
{
    lv_obj_t * sc = w_obj(root, 0, h - scrim_h, w, scrim_h);
    lv_obj_clear_flag(sc, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_bg_color(sc, lv_color_hex(0x090714), 0);
    lv_obj_set_style_bg_grad_color(sc, lv_color_hex(0x090714), 0);
    lv_obj_set_style_bg_grad_dir(sc, LV_GRAD_DIR_VER, 0);
    lv_obj_set_style_bg_main_opa(sc, 0, 0);
    lv_obj_set_style_bg_grad_opa(sc, 218, 0);
    lv_obj_set_style_bg_opa(sc, LV_OPA_COVER, 0);
}

/* ---------------- Widget Picker Lightweight Miniature Previews ---------------- */

void shelf_widgets_build_preview(lv_obj_t * parent, int type)
{
    if (!parent) return;
    lv_obj_clear_flag(parent, LV_OBJ_FLAG_CLICKABLE);

    /* Host box is 172x92; pick proportional mini-card geometry inside it. */
    int pw = (w_cols[type] == 4 && w_rows[type] <= 2) ? 164 : 84;
    int ph = (w_rows[type] == 1) ? 46 : 84;
    int px = (172 - pw) / 2;
    int py = (92 - ph) / 2;

    lv_obj_t * card = w_obj(parent, px, py, pw, ph);
    lv_obj_clear_flag(card, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_clip_corner(card, true, 0);

    if (type == SHELF_WIDGET_CLOCK_TRANSPARENT) {
        lv_obj_set_style_bg_color(card, lv_color_hex(0x2B2444), 0);
        lv_obj_set_style_bg_grad_color(card, lv_color_hex(0x4E3D7A), 0);
        lv_obj_set_style_bg_grad_dir(card, LV_GRAD_DIR_VER, 0);
        lv_obj_set_style_bg_opa(card, LV_OPA_COVER, 0);
        lv_obj_set_style_radius(card, 16, 0);
        lv_obj_t * t = lv_label_create(card);
        lv_label_set_text(t, "14:38");
        if (g_font_30) lv_obj_set_style_text_font(t, g_font_30, 0);
        lv_obj_set_style_text_color(t, lv_color_white(), 0);
        lv_obj_align(t, LV_ALIGN_TOP_MID, 0, 14);
        lv_obj_t * d = lv_label_create(card);
        lv_label_set_text(d, TR("12月29日 周二"));
        if (g_font_12) lv_obj_set_style_text_font(d, g_font_12, 0);
        lv_obj_set_style_text_color(d, lv_color_hex(0xE6E0F5), 0);
        lv_obj_align(d, LV_ALIGN_BOTTOM_MID, 0, -14);
    } else if (type == SHELF_WIDGET_CLOCK_2X2) {
        light_surface(card, 0xFFFFFF, 18);
        lv_obj_set_style_border_width(card, 1, 0);
        lv_obj_set_style_border_color(card, lv_color_hex(0xE2DAEE), 0);
        lv_obj_t * h = lv_label_create(card);
        lv_label_set_text(h, "14");
        if (g_font_24) lv_obj_set_style_text_font(h, g_font_24, 0);
        lv_obj_set_style_text_color(h, lv_color_hex(LIGHT_INK), 0);
        lv_obj_align(h, LV_ALIGN_TOP_MID, 0, 8);
        lv_obj_t * m = lv_label_create(card);
        lv_label_set_text(m, "38");
        if (g_font_24) lv_obj_set_style_text_font(m, g_font_24, 0);
        lv_obj_set_style_text_color(m, lv_color_hex(LIGHT_PRIMARY), 0);
        lv_obj_align(m, LV_ALIGN_TOP_MID, 0, 34);
        lv_obj_t * pill = w_obj(card, 14, 62, 56, 14);
        light_surface(pill, LIGHT_SELECTED, 7);
    } else if (type == SHELF_WIDGET_CLOCK_4X4) {
        light_surface(card, 0xFFFFFF, 18);
        lv_obj_set_style_border_width(card, 1, 0);
        lv_obj_set_style_border_color(card, lv_color_hex(0xE2DAEE), 0);
        lv_obj_t * ring = w_obj(card, 14, 14, 56, 56);
        light_surface(ring, 0xF0EAF9, 28);
        lv_obj_t * t = lv_label_create(card);
        lv_label_set_text(t, "14:38");
        if (g_font_18) lv_obj_set_style_text_font(t, g_font_18, 0);
        lv_obj_set_style_text_color(t, lv_color_hex(0x4F378B), 0);
        lv_obj_center(t);
    } else if (type == SHELF_WIDGET_FAV_ARTIST_4X2 || type == SHELF_WIDGET_FAV_ARTIST_2X2) {
        attach_aurora_bg(card, pw, ph);
        lv_obj_set_style_radius(card, 16, 0);
        lv_obj_t * cap = lv_label_create(card);
        lv_label_set_text(cap, TR("爱听艺人"));
        if (g_font_12) lv_obj_set_style_text_font(cap, g_font_12, 0);
        lv_obj_set_style_text_color(cap, lv_color_white(), 0);
        lv_obj_set_style_text_opa(cap, 180, 0);
        lv_obj_set_pos(cap, 8, 5);
        /* 3 stacked album cover layers peeking to the right. */
        static const uint32_t sc[3] = { 0xC67BFA, 0x4FC3D9, 0x7A56B8 };
        for (int k = 2; k >= 0; k--) {
            int sz = 44 - k * 6;
            lv_obj_t * c = w_obj(card, 10 + k * 10, 26 + k * 3, sz, sz);
            lv_obj_set_style_bg_color(c, lv_color_hex(sc[k]), 0);
            lv_obj_set_style_bg_opa(c, k == 0 ? 255 : (k == 1 ? 225 : 190), 0);
            lv_obj_set_style_radius(c, 8, 0);
            lv_obj_set_style_border_width(c, 1, 0);
            lv_obj_set_style_border_color(c, lv_color_white(), 0);
            lv_obj_set_style_border_opa(c, 130, 0);
        }
        if (type == SHELF_WIDGET_FAV_ARTIST_4X2) {
            lv_obj_t * nm = lv_label_create(card);
            lv_label_set_text(nm, TR("艺人主页"));
            if (g_font_14) lv_obj_set_style_text_font(nm, g_font_14, 0);
            lv_obj_set_style_text_color(nm, lv_color_white(), 0);
            lv_obj_set_pos(nm, 88, 30);
            lv_obj_t * sb = lv_label_create(card);
            lv_label_set_text(sb, TR("3 张专辑"));
            if (g_font_12) lv_obj_set_style_text_font(sb, g_font_12, 0);
            lv_obj_set_style_text_color(sb, lv_color_hex(0xD8D2EC), 0);
            lv_obj_set_pos(sb, 88, 50);
        }
    } else if (type == SHELF_WIDGET_MUSIC_COVER) {
        lv_obj_set_style_bg_color(card, lv_color_hex(0x3E234E), 0);
        lv_obj_set_style_bg_grad_color(card, lv_color_hex(0x161425), 0);
        lv_obj_set_style_bg_grad_dir(card, LV_GRAD_DIR_VER, 0);
        lv_obj_set_style_bg_opa(card, LV_OPA_COVER, 0);
        lv_obj_set_style_radius(card, 16, 0);
        lv_obj_t * t = lv_label_create(card);
        lv_label_set_text(t, TR("正在播放"));
        if (g_font_14) lv_obj_set_style_text_font(t, g_font_14, 0);
        lv_obj_set_style_text_color(t, lv_color_white(), 0);
        lv_obj_set_pos(t, 12, 12);
        lv_obj_t * s = lv_label_create(card);
        lv_label_set_text(s, TR("封面背景卡片"));
        if (g_font_12) lv_obj_set_style_text_font(s, g_font_12, 0);
        lv_obj_set_style_text_color(s, lv_color_hex(0xCBC3DC), 0);
        lv_obj_set_pos(s, 12, 31);
        /* Mini play controls */
        lv_obj_t * pb = w_obj(card, 120, 46, 30, 30);
        lv_obj_set_style_bg_color(pb, lv_color_white(), 0);
        lv_obj_set_style_bg_opa(pb, LV_OPA_COVER, 0);
        lv_obj_set_style_radius(pb, 15, 0);
        lv_obj_t * pic = shelf_icon_create(pb, "play_arrow_fill", 7, 7, 16);
        lv_obj_set_style_image_recolor(pic, lv_color_hex(0x2B1E4E), 0);
        lv_obj_set_style_image_recolor_opa(pic, LV_OPA_COVER, 0);
        lv_obj_t * pr = shelf_icon_create(card, "skip_previous_fill", 12, 54, 16);
        lv_obj_set_style_image_recolor(pr, lv_color_white(), 0);
        lv_obj_set_style_image_recolor_opa(pr, 210, 0);
        lv_obj_t * nx = shelf_icon_create(card, "skip_next_fill", 42, 54, 16);
        lv_obj_set_style_image_recolor(nx, lv_color_white(), 0);
        lv_obj_set_style_image_recolor_opa(nx, 210, 0);
    } else if (type == SHELF_WIDGET_MUSIC_GLASS) {
        lv_obj_set_style_bg_color(card, lv_color_hex(0x60527F), 0);
        lv_obj_set_style_bg_opa(card, 185, 0);
        lv_obj_set_style_radius(card, 16, 0);
        lv_obj_set_style_border_width(card, 1, 0);
        lv_obj_set_style_border_color(card, lv_color_white(), 0);
        lv_obj_set_style_border_opa(card, 145, 0);
        lv_obj_t * cov = w_obj(card, 10, 14, 52, 52);
        light_surface(cov, 0x9B7FE0, 10);
        lv_obj_t * mc = shelf_icon_create(cov, "music_note", 14, 14, 24);
        lv_obj_set_style_image_recolor(mc, lv_color_white(), 0);
        lv_obj_set_style_image_recolor_opa(mc, LV_OPA_COVER, 0);
        lv_obj_t * t = lv_label_create(card);
        lv_label_set_text(t, TR("半透明卡片"));
        if (g_font_12) lv_obj_set_style_text_font(t, g_font_12, 0);
        lv_obj_set_style_text_color(t, lv_color_white(), 0);
        lv_obj_set_pos(t, 70, 16);
        lv_obj_t * pb = w_obj(card, 98, 44, 26, 26);
        lv_obj_set_style_bg_color(pb, lv_color_white(), 0);
        lv_obj_set_style_bg_opa(pb, LV_OPA_COVER, 0);
        lv_obj_set_style_radius(pb, 13, 0);
        lv_obj_t * pic = shelf_icon_create(pb, "pause_fill", 6, 6, 14);
        lv_obj_set_style_image_recolor(pic, lv_color_hex(0x3B2A66), 0);
        lv_obj_set_style_image_recolor_opa(pic, LV_OPA_COVER, 0);
    } else if (type == SHELF_WIDGET_RANDOM_ALBUM || type == SHELF_WIDGET_RANDOM_SONG) {
        lv_obj_set_style_bg_color(card, lv_color_hex(type == SHELF_WIDGET_RANDOM_ALBUM ? 0xD96B52 : 0x357CA5), 0);
        lv_obj_set_style_bg_grad_color(card, lv_color_hex(0x161224), 0);
        lv_obj_set_style_bg_grad_dir(card, LV_GRAD_DIR_VER, 0);
        lv_obj_set_style_bg_opa(card, LV_OPA_COVER, 0);
        lv_obj_set_style_radius(card, 16, 0);
        lv_obj_t * ic = shelf_icon_create(card,
            type == SHELF_WIDGET_RANDOM_ALBUM ? "album" : "music_note", 28, 12, 28);
        lv_obj_set_style_image_recolor(ic, lv_color_white(), 0);
        lv_obj_set_style_image_recolor_opa(ic, 185, 0);
        lv_obj_t * l1 = lv_label_create(card);
        lv_label_set_text(l1, TR(type == SHELF_WIDGET_RANDOM_ALBUM ? "专辑名称" : "随机歌曲"));
        if (g_font_12) lv_obj_set_style_text_font(l1, g_font_12, 0);
        lv_obj_set_style_text_color(l1, lv_color_white(), 0);
        lv_obj_set_pos(l1, 8, 52);
        if (type == SHELF_WIDGET_RANDOM_ALBUM) {
            lv_obj_t * l2 = lv_label_create(card);
            lv_label_set_text(l2, TR("艺人"));
            if (g_font_12) lv_obj_set_style_text_font(l2, g_font_12, 0);
            lv_obj_set_style_text_color(l2, lv_color_hex(0xD8D0E8), 0);
            lv_obj_set_pos(l2, 8, 66);
        }
    } else if (type == SHELF_WIDGET_LYRICS) {
        attach_aurora_bg(card, pw, ph);
        lv_obj_set_style_radius(card, 16, 0);
        lv_obj_t * b = w_obj(card, 10, 10, 42, 18);
        lv_obj_set_style_bg_color(b, lv_color_white(), 0);
        lv_obj_set_style_bg_opa(b, 48, 0);
        lv_obj_set_style_radius(b, 9, 0);
        lv_obj_t * bl = lv_label_create(b);
        lv_label_set_text(bl, TR("歌词"));
        if (g_font_12) lv_obj_set_style_text_font(bl, g_font_12, 0);
        lv_obj_set_style_text_color(bl, lv_color_white(), 0);
        lv_obj_center(bl);
        lv_obj_t * ly = lv_label_create(card);
        lv_label_set_text(ly, TR("此刻响起的一句词"));
        if (g_font_14) lv_obj_set_style_text_font(ly, g_font_14, 0);
        lv_obj_set_style_text_color(ly, lv_color_white(), 0);
        lv_obj_set_pos(ly, 10, 38);
    } else if (type == SHELF_WIDGET_MUSIC_PILL) {
        lv_obj_set_style_bg_color(card, lv_color_white(), 0);
        lv_obj_set_style_bg_opa(card, 38, 0);
        lv_obj_set_style_radius(card, 23, 0);
        lv_obj_set_style_border_width(card, 1, 0);
        lv_obj_set_style_border_color(card, lv_color_white(), 0);
        lv_obj_set_style_border_opa(card, 120, 0);
        lv_obj_t * t = lv_label_create(card);
        lv_label_set_text(t, TR("正在播放"));
        if (g_font_12) lv_obj_set_style_text_font(t, g_font_12, 0);
        lv_obj_set_style_text_color(t, lv_color_white(), 0);
        lv_obj_set_pos(t, 14, 9);
        lv_obj_t * s = lv_label_create(card);
        lv_label_set_text(s, TR("透明悬浮条"));
        if (g_font_12) lv_obj_set_style_text_font(s, g_font_12, 0);
        lv_obj_set_style_text_color(s, lv_color_hex(0xD8E0F4), 0);
        lv_obj_set_pos(s, 14, 24);
        lv_obj_t * p1 = shelf_icon_create(card, "skip_previous_fill", 104, 16, 14);
        lv_obj_set_style_image_recolor(p1, lv_color_white(), 0);
        lv_obj_set_style_image_recolor_opa(p1, 220, 0);
        lv_obj_t * p2 = shelf_icon_create(card, "pause_fill", 122, 15, 16);
        lv_obj_set_style_image_recolor(p2, lv_color_white(), 0);
        lv_obj_set_style_image_recolor_opa(p2, LV_OPA_COVER, 0);
        lv_obj_t * p3 = shelf_icon_create(card, "skip_next_fill", 142, 16, 14);
        lv_obj_set_style_image_recolor(p3, lv_color_white(), 0);
        lv_obj_set_style_image_recolor_opa(p3, 220, 0);
    } else if (type == SHELF_WIDGET_MUSIC_COVER_4X1) {
        lv_obj_set_style_bg_color(card, lv_color_hex(0x4E295E), 0);
        lv_obj_set_style_bg_grad_color(card, lv_color_hex(0x192344), 0);
        lv_obj_set_style_bg_grad_dir(card, LV_GRAD_DIR_HOR, 0);
        lv_obj_set_style_bg_opa(card, LV_OPA_COVER, 0);
        lv_obj_set_style_radius(card, 14, 0);
        lv_obj_t * t = lv_label_create(card);
        lv_label_set_text(t, TR("正在播放"));
        if (g_font_12) lv_obj_set_style_text_font(t, g_font_12, 0);
        lv_obj_set_style_text_color(t, lv_color_white(), 0);
        lv_obj_set_pos(t, 12, 9);
        lv_obj_t * s = lv_label_create(card);
        lv_label_set_text(s, TR("4×1 封面条"));
        if (g_font_12) lv_obj_set_style_text_font(s, g_font_12, 0);
        lv_obj_set_style_text_color(s, lv_color_hex(0xD8D0E8), 0);
        lv_obj_set_pos(s, 12, 24);
        lv_obj_t * pb = w_obj(card, 118, 11, 24, 24);
        lv_obj_set_style_bg_color(pb, lv_color_white(), 0);
        lv_obj_set_style_bg_opa(pb, LV_OPA_COVER, 0);
        lv_obj_set_style_radius(pb, 12, 0);
        lv_obj_t * pic = shelf_icon_create(pb, "play_arrow_fill", 5, 5, 14);
        lv_obj_set_style_image_recolor(pic, lv_color_hex(0x2B1E4E), 0);
        lv_obj_set_style_image_recolor_opa(pic, LV_OPA_COVER, 0);
        lv_obj_t * nx = shelf_icon_create(card, "skip_next_fill", 146, 16, 14);
        lv_obj_set_style_image_recolor(nx, lv_color_white(), 0);
        lv_obj_set_style_image_recolor_opa(nx, 220, 0);
    } else {
        /* Gallery photo */
        lv_obj_set_style_bg_color(card, lv_color_hex(0x2E3B55), 0);
        lv_obj_set_style_bg_grad_color(card, lv_color_hex(0x5B7B8C), 0);
        lv_obj_set_style_bg_grad_dir(card, LV_GRAD_DIR_VER, 0);
        lv_obj_set_style_bg_opa(card, LV_OPA_COVER, 0);
        lv_obj_set_style_radius(card, 16, 0);
        lv_obj_t * ic = shelf_icon_create(card, "photo_library", 26, 26, 32);
        lv_obj_set_style_image_recolor(ic, lv_color_white(), 0);
        lv_obj_set_style_image_recolor_opa(ic, 210, 0);
    }
}

static void w_open_ext_cb(lv_event_t * e)
{
    lv_event_stop_bubbling(e);
    if (g_edit_mode || g_drag_idx >= 0) return;
    int idx = (int) (intptr_t) lv_event_get_user_data(e);
    if (idx < 0 || idx >= SHELF_MAX_WIDGETS || !g_ui[idx].ext_key[0]) return;
    const shelf_ext_widget_t * ew = shelf_ext_widget_find(g_ui[idx].ext_key);
    if (!ew) return;
    shelf_services_set_launch_action(ew->app_id, ew->widget_id);
    if (g_on_open_app) g_on_open_app(ew->app_id, g_ui[idx].root);
}

static void update_ext_widget(widget_ui_t * u)
{
    if (!u || !u->root || u->type != SHELF_WIDGET_EXT) return;
    const shelf_ext_widget_t * ew = shelf_ext_widget_find(u->ext_key);
    if (!ew || ew->rev == u->ext_rev) return;
    u->ext_rev = ew->rev;

    bool is_cover = (strcmp(ew->style, "cover") == 0);
    if (is_cover) {
        if (!u->imgs[0]) {
            /* Switched from standard card to cover style: rebuild widget layout. */
            if (g_on_drop_rebuild) g_on_drop_rebuild(-1);
            return;
        }
        if (u->lbl_title) lv_label_set_text(u->lbl_title, ew->title[0] ? ew->title : ew->name);
        if (u->lbl_sub) lv_label_set_text(u->lbl_sub, ew->subtitle);
        if (ew->cover[0] && access(ew->cover, R_OK) == 0) {
            uint16_t * px = decode_image_file_exact(ew->cover, u->box_w, u->box_h);
            if (px) {
                bind_widget_pixels_slot(u, 0, px, u->box_w, u->box_h);
                lv_image_set_src(u->imgs[0], &u->dscs[0]);
                lv_obj_remove_flag(u->imgs[0], LV_OBJ_FLAG_HIDDEN);
                lv_obj_invalidate(u->imgs[0]);
                if (u->cover_ph) lv_obj_add_flag(u->cover_ph, LV_OBJ_FLAG_HIDDEN);
            }
        }
        return;
    }

    lv_obj_set_style_bg_color(u->root, lv_color_hex(ew->bg_color), 0);
    if (u->lbl_title) lv_label_set_text(u->lbl_title, ew->title[0] ? ew->title : ew->name);
    if (u->lbl_sub) lv_label_set_text(u->lbl_sub, ew->subtitle);
    if (u->badge_lbl) {
        lv_label_set_text(u->badge_lbl, ew->badge);
        lv_obj_t * bp = lv_obj_get_parent(u->badge_lbl);
        if (bp) {
            if (ew->badge[0]) lv_obj_remove_flag(bp, LV_OBJ_FLAG_HIDDEN);
            else lv_obj_add_flag(bp, LV_OBJ_FLAG_HIDDEN);
        }
    }
    if (u->prog_fill) {
        lv_obj_t * pt = lv_obj_get_parent(u->prog_fill);
        if (ew->progress >= 0) {
            if (pt) lv_obj_remove_flag(pt, LV_OBJ_FLAG_HIDDEN);
            int tw = pt ? (int) lv_obj_get_width(pt) : (u->box_w - 36);
            int fw = (tw * ew->progress) / 100;
            if (fw < 0) fw = 0;
            if (fw > tw) fw = tw;
            lv_obj_set_width(u->prog_fill, fw);
            lv_obj_set_style_bg_color(u->prog_fill, lv_color_hex(ew->accent_color), 0);
        } else if (pt) {
            lv_obj_add_flag(pt, LV_OBJ_FLAG_HIDDEN);
        }
    }
}

void shelf_widgets_build_ext_preview(lv_obj_t * parent, const char * ext_key)
{
    if (!parent || !ext_key) return;
    const shelf_ext_widget_t * ew = shelf_ext_widget_find(ext_key);
    if (!ew) return;
    int pw = (ew->cols == 4) ? 164 : 84;
    int ph = (ew->rows == 1) ? 46 : 84;
    int px = (172 - pw) / 2;
    int py = (92 - ph) / 2;
    lv_obj_t * card = w_obj(parent, px, py, pw, ph);
    lv_obj_clear_flag(card, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_bg_color(card, lv_color_hex(ew->bg_color), 0);
    lv_obj_set_style_bg_opa(card, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(card, ph <= 50 ? 14 : 16, 0);
    lv_obj_set_style_clip_corner(card, true, 0);
    lv_obj_set_style_border_width(card, 1, 0);
    lv_obj_set_style_border_color(card, lv_color_white(), 0);
    lv_obj_set_style_border_opa(card, 64, 0);

    if (strcmp(ew->style, "cover") == 0) {
        if (ew->cover[0] && access(ew->cover, R_OK) == 0) {
            char src[300];
            snprintf(src, sizeof(src), "S:%s", ew->cover);
            lv_obj_t * im = lv_image_create(card);
            lv_image_set_src(im, src);
            lv_obj_set_pos(im, 0, 0);
            lv_obj_set_size(im, pw, ph);
            lv_image_set_inner_align(im, LV_IMAGE_ALIGN_COVER);
            lv_obj_clear_flag(im, LV_OBJ_FLAG_CLICKABLE);
        } else {
            lv_obj_set_style_bg_grad_color(card, lv_color_hex(0x161224), 0);
            lv_obj_set_style_bg_grad_dir(card, LV_GRAD_DIR_VER, 0);
            lv_obj_t * ic = shelf_icon_create(card, ew->icon[0] ? ew->icon : "music_note",
                                              (pw - 26) / 2, 12, 26);
            lv_obj_set_style_image_recolor(ic, lv_color_white(), 0);
            lv_obj_set_style_image_recolor_opa(ic, 185, 0);
        }
        build_cover_card_scrim(card, pw, ph, ph / 2);
        lv_obj_t * tl = lv_label_create(card);
        lv_label_set_text(tl, ew->title[0] ? ew->title : ew->name);
        if (g_font_12) lv_obj_set_style_text_font(tl, g_font_12, 0);
        lv_obj_set_style_text_color(tl, lv_color_white(), 0);
        lv_label_set_long_mode(tl, LV_LABEL_LONG_MODE_DOTS);
        lv_obj_set_pos(tl, 7, ph - 22);
        lv_obj_set_width(tl, pw - 14);
        return;
    }

    lv_obj_t * ic = shelf_icon_create(card, ew->icon[0] ? ew->icon : "inventory_2", 10, ph <= 50 ? 14 : 10, 18);
    lv_obj_set_style_image_recolor(ic, lv_color_white(), 0);
    lv_obj_set_style_image_recolor_opa(ic, LV_OPA_COVER, 0);

    lv_obj_t * tl = lv_label_create(card);
    lv_label_set_text(tl, ew->title[0] ? ew->title : ew->name);
    if (g_font_12) lv_obj_set_style_text_font(tl, g_font_12, 0);
    lv_obj_set_style_text_color(tl, lv_color_white(), 0);
    lv_label_set_long_mode(tl, LV_LABEL_LONG_MODE_DOTS);
    if (ph <= 50) {
        lv_obj_set_pos(tl, 34, 15);
        lv_obj_set_width(tl, pw - 42);
    } else {
        lv_obj_set_pos(tl, 10, 36);
        lv_obj_set_width(tl, pw - 20);
        if (ew->subtitle[0]) {
            lv_obj_t * sl = lv_label_create(card);
            lv_label_set_text(sl, ew->subtitle);
            if (g_font_12) lv_obj_set_style_text_font(sl, g_font_12, 0);
            lv_obj_set_style_text_color(sl, lv_color_hex(0xE8DEF8), 0);
            lv_obj_set_style_text_opa(sl, 190, 0);
            lv_label_set_long_mode(sl, LV_LABEL_LONG_MODE_DOTS);
            lv_obj_set_pos(sl, 10, 56);
            lv_obj_set_width(sl, pw - 20);
        }
    }
}

void shelf_widgets_build(lv_obj_t ** tile_pages, int page_count,
                         bool edit_mode,
                         void (*on_delete)(int widget_idx),
                         void (*on_open_app)(const char * app_id, lv_obj_t * source_obj))
{
    shelf_widgets_clear_ui();
    shelf_widgets_load();
    g_edit_mode = edit_mode;
    g_drag_idx = -1;
    g_on_delete = on_delete;
    g_on_open_app = on_open_app;

    time_t now = time(NULL);
    struct tm tm;
    localtime_r(&now, &tm);

    w_now_playing_t np;
    bool np_loaded = false;

    for (int i = 0; i < g_widget_count; i++) {
        const shelf_widget_entry_t * e = &g_widgets[i];
        if (e->page < 0 || e->page >= page_count || !tile_pages[e->page]) continue;
        int cw = 2, ch = 2;
        widget_entry_span(e, &cw, &ch);
        int x = W_GRID_X + e->col * W_CELL_W;
        int y = W_GRID_Y + e->row * W_ROW_PITCH;
        int w = cw * W_CELL_W - 8;
        int h = ch * W_ROW_PITCH - 12;

        widget_ui_t * u = &g_ui[i];
        u->type = e->type;
        u->box_w = w;
        u->box_h = h;
        u->last_playing = -1;
        u->action_track = -1;
        lv_obj_t * root = w_obj(tile_pages[e->page], x, y, w, h);
        u->root = root;

        if (e->type == SHELF_WIDGET_CLOCK_TRANSPARENT) {
            lv_obj_set_style_bg_opa(root, LV_OPA_TRANSP, 0);
            lv_obj_t * tl = lv_label_create(root);
            if (g_font_72) lv_obj_set_style_text_font(tl, g_font_72, 0);
            else if (g_font_48) lv_obj_set_style_text_font(tl, g_font_48, 0);
            lv_obj_set_style_text_color(tl, lv_color_hex(0xFFFFFF), 0);
            lv_obj_set_style_text_align(tl, LV_TEXT_ALIGN_CENTER, 0);
            lv_obj_set_pos(tl, 0, 44);
            lv_obj_set_width(tl, w);
            u->lbl_time = tl;

            lv_obj_t * dl = lv_label_create(root);
            if (g_font_18) lv_obj_set_style_text_font(dl, g_font_18, 0);
            lv_obj_set_style_text_color(dl, lv_color_hex(0xE8E6F2), 0);
            lv_obj_set_style_text_opa(dl, 215, 0);
            lv_obj_set_style_text_align(dl, LV_TEXT_ALIGN_CENTER, 0);
            lv_obj_set_pos(dl, 0, 134);
            lv_obj_set_width(dl, w);
            u->lbl_date = dl;
            update_clock_widget(u, &tm);

        } else if (e->type == SHELF_WIDGET_CLOCK_2X2) {
            light_surface(root, 0xFAF9FC, 28);
            lv_obj_set_style_border_width(root, 1, 0);
            lv_obj_set_style_border_color(root, lv_color_hex(0xE6E0F0), 0);

            lv_obj_t * hl = lv_label_create(root);
            if (g_font_48) lv_obj_set_style_text_font(hl, g_font_48, 0);
            lv_obj_set_style_text_color(hl, lv_color_hex(LIGHT_INK), 0);
            lv_obj_set_style_text_align(hl, LV_TEXT_ALIGN_CENTER, 0);
            lv_obj_set_pos(hl, 0, 34);
            lv_obj_set_width(hl, w);
            u->lbl_hour = hl;

            lv_obj_t * ml = lv_label_create(root);
            if (g_font_48) lv_obj_set_style_text_font(ml, g_font_48, 0);
            lv_obj_set_style_text_color(ml, lv_color_hex(LIGHT_PRIMARY), 0);
            lv_obj_set_style_text_align(ml, LV_TEXT_ALIGN_CENTER, 0);
            lv_obj_set_pos(ml, 0, 96);
            lv_obj_set_width(ml, w);
            u->lbl_min = ml;

            lv_obj_t * pill = w_obj(root, (w - 136) / 2, 174, 136, 32);
            light_surface(pill, LIGHT_SELECTED, 16);
            lv_obj_t * dl = lv_label_create(pill);
            if (g_font_12) lv_obj_set_style_text_font(dl, g_font_12, 0);
            lv_obj_set_style_text_color(dl, lv_color_hex(LIGHT_PRIMARY), 0);
            lv_obj_center(dl);
            u->lbl_date = dl;
            update_clock_widget(u, &tm);

        } else if (e->type == SHELF_WIDGET_CLOCK_4X4) {
            light_surface(root, 0xFAF9FC, 32);
            lv_obj_set_style_border_width(root, 1, 0);
            lv_obj_set_style_border_color(root, lv_color_hex(0xE6E0F0), 0);

            lv_obj_t * ring = w_obj(root, (w - 280) / 2, (h - 280) / 2 - 20, 280, 280);
            light_surface(ring, 0xF0EAF9, 140);

            lv_obj_t * tl = lv_label_create(root);
            if (g_font_72) lv_obj_set_style_text_font(tl, g_font_72, 0);
            else if (g_font_48) lv_obj_set_style_text_font(tl, g_font_48, 0);
            lv_obj_set_style_text_color(tl, lv_color_hex(0x4F378B), 0);
            lv_obj_set_style_text_align(tl, LV_TEXT_ALIGN_CENTER, 0);
            lv_obj_set_pos(tl, 0, 172);
            lv_obj_set_width(tl, w);
            u->lbl_time = tl;

            lv_obj_t * dl = lv_label_create(root);
            if (g_font_24) lv_obj_set_style_text_font(dl, g_font_24, 0);
            else if (g_font_18) lv_obj_set_style_text_font(dl, g_font_18, 0);
            lv_obj_set_style_text_color(dl, lv_color_hex(LIGHT_MUTED), 0);
            lv_obj_set_style_text_align(dl, LV_TEXT_ALIGN_CENTER, 0);
            lv_obj_set_pos(dl, 0, 268);
            lv_obj_set_width(dl, w);
            u->lbl_date = dl;

            lv_obj_t * badge = w_obj(root, (w - 116) / 2, 408, 116, 34);
            light_surface(badge, LIGHT_SELECTED, 17);
            lv_obj_t * bl = lv_label_create(badge);
            lv_label_set_text(bl, "HiBy R1");
            if (g_font_14) lv_obj_set_style_text_font(bl, g_font_14, 0);
            lv_obj_set_style_text_color(bl, lv_color_hex(LIGHT_PRIMARY), 0);
            lv_obj_center(bl);
            update_clock_widget(u, &tm);

        } else if (e->type == SHELF_WIDGET_FAV_ARTIST_4X2 || e->type == SHELF_WIDGET_FAV_ARTIST_2X2) {
            lv_obj_set_style_radius(root, 28, 0);
            lv_obj_set_style_clip_corner(root, true, 0);
            lv_obj_set_style_border_width(root, 1, 0);
            lv_obj_set_style_border_color(root, lv_color_white(), 0);
            lv_obj_set_style_border_opa(root, 58, 0);
            attach_aurora_bg(root, w, h);

            fav_artist_info_t fa;
            pick_fav_artist(&fa);
            snprintf(u->action_arg1, sizeof(u->action_arg1), "%s", fa.artist);
            lv_obj_add_flag(root, LV_OBJ_FLAG_CLICKABLE);
            lv_obj_add_event_cb(root, w_open_artist_cb, LV_EVENT_SHORT_CLICKED,
                                (void *) (intptr_t) i);

            lv_obj_t * hdr = lv_label_create(root);
            lv_label_set_text(hdr, TR("最近爱听的艺人"));
            if (g_font_12) lv_obj_set_style_text_font(hdr, g_font_12, 0);
            lv_obj_set_style_text_color(hdr, lv_color_white(), 0);
            lv_obj_set_style_text_opa(hdr, 185, 0);
            lv_obj_set_pos(hdr, 18, 14);

            if (e->type == SHELF_WIDGET_FAV_ARTIST_2X2) {
                build_stacked_covers(root, u, &fa, 18, 42, 134);
                lv_obj_t * an = lv_label_create(root);
                lv_label_set_text(an, fa.artist);
                if (g_font_18) lv_obj_set_style_text_font(an, g_font_18, 0);
                else if (g_font_14) lv_obj_set_style_text_font(an, g_font_14, 0);
                lv_obj_set_style_text_color(an, lv_color_white(), 0);
                lv_label_set_long_mode(an, LV_LABEL_LONG_MODE_DOTS);
                lv_obj_set_pos(an, 18, h - 38);
                lv_obj_set_size(an, w - 36, 26);
            } else {
                /* 2x4 (4x2 horizontal): stacked covers on left, artist name + stats on right. */
                build_stacked_covers(root, u, &fa, 20, 44, 152);
                lv_obj_t * an = lv_label_create(root);
                lv_label_set_text(an, fa.artist);
                if (g_font_30) lv_obj_set_style_text_font(an, g_font_30, 0);
                else if (g_font_24) lv_obj_set_style_text_font(an, g_font_24, 0);
                lv_obj_set_style_text_color(an, lv_color_white(), 0);
                lv_label_set_long_mode(an, LV_LABEL_LONG_MODE_WRAP);
                lv_obj_set_pos(an, 232, 62);
                lv_obj_set_size(an, w - 250, 76);

                char meta[64];
                if (fa.track_count > 0)
                    snprintf(meta, sizeof(meta), "%d 张专辑 · %d 首曲目",
                             fa.album_count > 0 ? fa.album_count : 1, fa.track_count);
                else
                    snprintf(meta, sizeof(meta), "点击进入艺人主页");
                lv_obj_t * ml = lv_label_create(root);
                lv_label_set_text(ml, meta);
                if (g_font_14) lv_obj_set_style_text_font(ml, g_font_14, 0);
                lv_obj_set_style_text_color(ml, lv_color_hex(0xDCD6F0), 0);
                lv_obj_set_style_text_opa(ml, 215, 0);
                lv_label_set_long_mode(ml, LV_LABEL_LONG_MODE_DOTS);
                lv_obj_set_pos(ml, 232, 152);
                lv_obj_set_size(ml, w - 250, 24);
            }

        } else if (e->type == SHELF_WIDGET_MUSIC_COVER || e->type == SHELF_WIDGET_MUSIC_GLASS ||
                   e->type == SHELF_WIDGET_MUSIC_PILL || e->type == SHELF_WIDGET_MUSIC_COVER_4X1) {
            if (!np_loaded) { read_now_playing(&np); np_loaded = true; }
            lv_obj_add_flag(root, LV_OBJ_FLAG_CLICKABLE);
            lv_obj_add_event_cb(root, w_open_music_wps_cb, LV_EVENT_SHORT_CLICKED, NULL);

            if (e->type == SHELF_WIDGET_MUSIC_COVER) {
                /* Lockscreen Cover-bg style music player widget (4x2) */
                lv_obj_set_style_radius(root, 28, 0);
                lv_obj_set_style_clip_corner(root, true, 0);
                lv_obj_set_style_border_width(root, 1, 0);
                lv_obj_set_style_border_color(root, lv_color_white(), 0);
                lv_obj_set_style_border_opa(root, 56, 0);
                attach_aurora_bg(root, w, h);
                lv_obj_t * cim = lv_image_create(root);
                lv_obj_set_pos(cim, 0, 0);
                lv_obj_set_size(cim, w, h);
                lv_image_set_inner_align(cim, LV_IMAGE_ALIGN_TOP_LEFT);
                lv_obj_clear_flag(cim, LV_OBJ_FLAG_CLICKABLE);
                lv_obj_add_flag(cim, LV_OBJ_FLAG_HIDDEN);
                u->cover_img = cim;
                u->imgs[0] = cim;

                lv_obj_t * dim = w_obj(root, 0, 0, w, h);
                lv_obj_clear_flag(dim, LV_OBJ_FLAG_CLICKABLE);
                lv_obj_set_style_bg_color(dim, lv_color_hex(0x0B0816), 0);
                lv_obj_set_style_bg_opa(dim, 128, 0);

                lv_obj_t * tl = lv_label_create(root);
                if (g_font_24) lv_obj_set_style_text_font(tl, g_font_24, 0);
                else if (g_font_18) lv_obj_set_style_text_font(tl, g_font_18, 0);
                lv_obj_set_style_text_color(tl, lv_color_white(), 0);
                lv_label_set_long_mode(tl, LV_LABEL_LONG_MODE_DOTS);
                lv_obj_set_pos(tl, 24, 24);
                lv_obj_set_size(tl, w - 48, 34);
                u->lbl_title = tl;

                lv_obj_t * sl = lv_label_create(root);
                if (g_font_14) lv_obj_set_style_text_font(sl, g_font_14, 0);
                lv_obj_set_style_text_color(sl, lv_color_hex(0xE2DCF2), 0);
                lv_obj_set_style_text_opa(sl, 215, 0);
                lv_label_set_long_mode(sl, LV_LABEL_LONG_MODE_DOTS);
                lv_obj_set_pos(sl, 24, 62);
                lv_obj_set_size(sl, w - 48, 22);
                u->lbl_sub = sl;

                make_w_ctrl_btn(root, 24, h - 78, 52, "skip_previous_fill", 26, false, -1);
                u->play_icon = make_w_ctrl_btn(root, 90, h - 82, 60, "play_arrow_fill", 30, true, 0);
                make_w_ctrl_btn(root, 164, h - 78, 52, "skip_next_fill", 26, false, 1);
            } else if (e->type == SHELF_WIDGET_MUSIC_GLASS) {
                /* Lockscreen Translucent Frosted-Glass style music player widget (4x2) */
                lv_obj_set_style_radius(root, 28, 0);
                lv_obj_set_style_clip_corner(root, true, 0);
                lv_obj_set_style_bg_color(root, lv_color_hex(0x1E1832), 0);
                lv_obj_set_style_bg_opa(root, 148, 0);
                lv_obj_set_style_border_width(root, 1, 0);
                lv_obj_set_style_border_color(root, lv_color_white(), 0);
                lv_obj_set_style_border_opa(root, 92, 0);

                int csz = 148;
                int cy = (h - csz) / 2;
                u->box_w = csz;
                u->box_h = csz;
                lv_obj_t * cbox = w_obj(root, 22, cy, csz, csz);
                lv_obj_set_style_bg_color(cbox, lv_color_hex(0x4E3F78), 0);
                lv_obj_set_style_bg_opa(cbox, 200, 0);
                lv_obj_set_style_radius(cbox, 22, 0);
                lv_obj_set_style_clip_corner(cbox, true, 0);
                lv_obj_clear_flag(cbox, LV_OBJ_FLAG_CLICKABLE);
                lv_obj_t * ph = shelf_icon_create(cbox, "music_note", (csz - 48) / 2, (csz - 48) / 2, 48);
                lv_obj_set_style_image_recolor(ph, lv_color_white(), 0);
                lv_obj_set_style_image_recolor_opa(ph, 200, 0);
                u->cover_ph = ph;

                lv_obj_t * cim = lv_image_create(cbox);
                lv_obj_set_pos(cim, 0, 0);
                lv_obj_set_size(cim, csz, csz);
                lv_image_set_inner_align(cim, LV_IMAGE_ALIGN_TOP_LEFT);
                lv_obj_clear_flag(cim, LV_OBJ_FLAG_CLICKABLE);
                lv_obj_add_flag(cim, LV_OBJ_FLAG_HIDDEN);
                u->cover_img = cim;
                u->imgs[0] = cim;

                lv_obj_t * tl = lv_label_create(root);
                if (g_font_24) lv_obj_set_style_text_font(tl, g_font_24, 0);
                else if (g_font_18) lv_obj_set_style_text_font(tl, g_font_18, 0);
                lv_obj_set_style_text_color(tl, lv_color_white(), 0);
                lv_label_set_long_mode(tl, LV_LABEL_LONG_MODE_DOTS);
                lv_obj_set_pos(tl, 186, 52);
                lv_obj_set_size(tl, w - 204, 34);
                u->lbl_title = tl;

                lv_obj_t * sl = lv_label_create(root);
                if (g_font_14) lv_obj_set_style_text_font(sl, g_font_14, 0);
                lv_obj_set_style_text_color(sl, lv_color_hex(0xDCD5EE), 0);
                lv_obj_set_style_text_opa(sl, 215, 0);
                lv_label_set_long_mode(sl, LV_LABEL_LONG_MODE_DOTS);
                lv_obj_set_pos(sl, 186, 90);
                lv_obj_set_size(sl, w - 204, 22);
                u->lbl_sub = sl;

                make_w_ctrl_btn(root, 186, 134, 52, "skip_previous_fill", 26, false, -1);
                u->play_icon = make_w_ctrl_btn(root, 252, 130, 60, "play_arrow_fill", 30, true, 0);
                make_w_ctrl_btn(root, 326, 134, 52, "skip_next_fill", 26, false, 1);
            } else if (e->type == SHELF_WIDGET_MUSIC_PILL) {
                /* Lockscreen translucent floating pill bar (4x1 = 456x112) */
                lv_obj_set_style_bg_opa(root, LV_OPA_TRANSP, 0);
                int ph = 86;
                int py = (h - ph) / 2;
                lv_obj_t * pill = w_obj(root, 0, py, w, ph);
                lv_obj_clear_flag(pill, LV_OBJ_FLAG_CLICKABLE);
                lv_obj_set_style_bg_color(pill, lv_color_white(), 0);
                lv_obj_set_style_bg_opa(pill, 28, 0);
                lv_obj_set_style_radius(pill, ph / 2, 0);
                lv_obj_set_style_border_width(pill, 1, 0);
                lv_obj_set_style_border_color(pill, lv_color_white(), 0);
                lv_obj_set_style_border_opa(pill, 68, 0);

                lv_obj_t * tl = lv_label_create(root);
                if (g_font_18) lv_obj_set_style_text_font(tl, g_font_18, 0);
                else if (g_font_14) lv_obj_set_style_text_font(tl, g_font_14, 0);
                lv_obj_set_style_text_color(tl, lv_color_white(), 0);
                lv_label_set_long_mode(tl, LV_LABEL_LONG_MODE_DOTS);
                lv_obj_set_pos(tl, 26, py + 18);
                lv_obj_set_size(tl, 236, 26);
                u->lbl_title = tl;

                lv_obj_t * sl = lv_label_create(root);
                if (g_font_12) lv_obj_set_style_text_font(sl, g_font_12, 0);
                lv_obj_set_style_text_color(sl, lv_color_hex(0xDDE4F4), 0);
                lv_obj_set_style_text_opa(sl, 215, 0);
                lv_label_set_long_mode(sl, LV_LABEL_LONG_MODE_DOTS);
                lv_obj_set_pos(sl, 26, py + 48);
                lv_obj_set_size(sl, 236, 18);
                u->lbl_sub = sl;

                make_w_ctrl_btn(root, 276, py + 21, 44, "skip_previous_fill", 22, false, -1);
                u->play_icon = make_w_ctrl_btn(root, 328, py + 19, 48, "play_arrow_fill", 24, true, 0);
                make_w_ctrl_btn(root, 384, py + 21, 44, "skip_next_fill", 22, false, 1);
            } else {
                /* Compact 4x1 Album Cover background music bar (456x112) */
                lv_obj_set_style_radius(root, 28, 0);
                lv_obj_set_style_clip_corner(root, true, 0);
                lv_obj_set_style_border_width(root, 1, 0);
                lv_obj_set_style_border_color(root, lv_color_white(), 0);
                lv_obj_set_style_border_opa(root, 58, 0);
                attach_aurora_bg(root, w, h);

                lv_obj_t * cim = lv_image_create(root);
                lv_obj_set_pos(cim, 0, 0);
                lv_obj_set_size(cim, w, h);
                lv_image_set_inner_align(cim, LV_IMAGE_ALIGN_TOP_LEFT);
                lv_obj_clear_flag(cim, LV_OBJ_FLAG_CLICKABLE);
                lv_obj_add_flag(cim, LV_OBJ_FLAG_HIDDEN);
                u->cover_img = cim;
                u->imgs[0] = cim;

                lv_obj_t * dim = w_obj(root, 0, 0, w, h);
                lv_obj_clear_flag(dim, LV_OBJ_FLAG_CLICKABLE);
                lv_obj_set_style_bg_color(dim, lv_color_hex(0x0B0816), 0);
                lv_obj_set_style_bg_opa(dim, 136, 0);

                lv_obj_t * tl = lv_label_create(root);
                if (g_font_18) lv_obj_set_style_text_font(tl, g_font_18, 0);
                else if (g_font_14) lv_obj_set_style_text_font(tl, g_font_14, 0);
                lv_obj_set_style_text_color(tl, lv_color_white(), 0);
                lv_label_set_long_mode(tl, LV_LABEL_LONG_MODE_DOTS);
                lv_obj_set_pos(tl, 22, 26);
                lv_obj_set_size(tl, 240, 26);
                u->lbl_title = tl;

                lv_obj_t * sl = lv_label_create(root);
                if (g_font_14) lv_obj_set_style_text_font(sl, g_font_14, 0);
                lv_obj_set_style_text_color(sl, lv_color_hex(0xE2DCF2), 0);
                lv_obj_set_style_text_opa(sl, 215, 0);
                lv_label_set_long_mode(sl, LV_LABEL_LONG_MODE_DOTS);
                lv_obj_set_pos(sl, 22, 58);
                lv_obj_set_size(sl, 240, 22);
                u->lbl_sub = sl;

                make_w_ctrl_btn(root, 274, (h - 44) / 2, 44, "skip_previous_fill", 22, false, -1);
                u->play_icon = make_w_ctrl_btn(root, 326, (h - 50) / 2, 50, "play_arrow_fill", 26, true, 0);
                make_w_ctrl_btn(root, 384, (h - 44) / 2, 44, "skip_next_fill", 22, false, 1);
            }
            update_music_widget(u, &np);

        } else if (e->type == SHELF_WIDGET_RANDOM_ALBUM) {
            lv_obj_set_style_radius(root, 28, 0);
            lv_obj_set_style_clip_corner(root, true, 0);
            lv_obj_set_style_border_width(root, 1, 0);
            lv_obj_set_style_border_color(root, lv_color_white(), 0);
            lv_obj_set_style_border_opa(root, 52, 0);
            attach_aurora_bg(root, w, h);

            char alb[192], art[192], apath[512];
            pick_random_album_cached(i, alb, sizeof(alb), art, sizeof(art), apath, sizeof(apath));
            snprintf(u->action_arg1, sizeof(u->action_arg1), "%s", alb);
            snprintf(u->action_arg2, sizeof(u->action_arg2), "%s", art);
            lv_obj_add_flag(root, LV_OBJ_FLAG_CLICKABLE);
            lv_obj_add_event_cb(root, w_open_album_cb, LV_EVENT_SHORT_CLICKED,
                                (void *) (intptr_t) i);

            if (apath[0]) {
                uint16_t * px = decode_track_cover_exact(apath, w, h);
                if (px) {
                    bind_widget_pixels_slot(u, 0, px, w, h);
                    lv_obj_t * im = lv_image_create(root);
                    lv_image_set_src(im, &u->dscs[0]);
                    lv_obj_set_pos(im, 0, 0);
                    lv_obj_set_size(im, w, h);
                    lv_image_set_inner_align(im, LV_IMAGE_ALIGN_TOP_LEFT);
                    lv_obj_clear_flag(im, LV_OBJ_FLAG_CLICKABLE);
                    u->imgs[0] = im;
                }
            }
            build_cover_card_scrim(root, w, h, 108);

            lv_obj_t * al = lv_label_create(root);
            lv_label_set_text(al, alb);
            if (g_font_18) lv_obj_set_style_text_font(al, g_font_18, 0);
            else if (g_font_14) lv_obj_set_style_text_font(al, g_font_14, 0);
            lv_obj_set_style_text_color(al, lv_color_white(), 0);
            lv_label_set_long_mode(al, LV_LABEL_LONG_MODE_DOTS);
            lv_obj_set_pos(al, 16, h - 58);
            lv_obj_set_size(al, w - 32, 26);

            lv_obj_t * ar = lv_label_create(root);
            lv_label_set_text(ar, art);
            if (g_font_12) lv_obj_set_style_text_font(ar, g_font_12, 0);
            lv_obj_set_style_text_color(ar, lv_color_hex(0xE0DAEE), 0);
            lv_obj_set_style_text_opa(ar, 220, 0);
            lv_label_set_long_mode(ar, LV_LABEL_LONG_MODE_DOTS);
            lv_obj_set_pos(ar, 16, h - 30);
            lv_obj_set_size(ar, w - 32, 18);

        } else if (e->type == SHELF_WIDGET_RANDOM_SONG) {
            lv_obj_set_style_radius(root, 28, 0);
            lv_obj_set_style_clip_corner(root, true, 0);
            lv_obj_set_style_border_width(root, 1, 0);
            lv_obj_set_style_border_color(root, lv_color_white(), 0);
            lv_obj_set_style_border_opa(root, 52, 0);
            attach_aurora_bg(root, w, h);

            char title[192], art[192], apath[512];
            u->action_track = pick_random_song_cached(i, title, sizeof(title), art, sizeof(art),
                                                      apath, sizeof(apath));
            lv_obj_add_flag(root, LV_OBJ_FLAG_CLICKABLE);
            lv_obj_add_event_cb(root, w_play_random_song_cb, LV_EVENT_SHORT_CLICKED,
                                (void *) (intptr_t) i);

            if (apath[0]) {
                uint16_t * px = decode_track_cover_exact(apath, w, h);
                if (px) {
                    bind_widget_pixels_slot(u, 0, px, w, h);
                    lv_obj_t * im = lv_image_create(root);
                    lv_image_set_src(im, &u->dscs[0]);
                    lv_obj_set_pos(im, 0, 0);
                    lv_obj_set_size(im, w, h);
                    lv_image_set_inner_align(im, LV_IMAGE_ALIGN_TOP_LEFT);
                    lv_obj_clear_flag(im, LV_OBJ_FLAG_CLICKABLE);
                    u->imgs[0] = im;
                }
            }
            build_cover_card_scrim(root, w, h, 96);

            lv_obj_t * play_pill = w_obj(root, 14, 14, 34, 34);
            lv_obj_clear_flag(play_pill, LV_OBJ_FLAG_CLICKABLE);
            lv_obj_set_style_bg_color(play_pill, lv_color_hex(0x0E0A1A), 0);
            lv_obj_set_style_bg_opa(play_pill, 130, 0);
            lv_obj_set_style_radius(play_pill, 17, 0);
            lv_obj_t * pic = shelf_icon_create(play_pill, "play_arrow_fill", 8, 8, 18);
            lv_obj_set_style_image_recolor(pic, lv_color_white(), 0);
            lv_obj_set_style_image_recolor_opa(pic, LV_OPA_COVER, 0);

            lv_obj_t * tl = lv_label_create(root);
            lv_label_set_text(tl, title);
            if (g_font_18) lv_obj_set_style_text_font(tl, g_font_18, 0);
            else if (g_font_14) lv_obj_set_style_text_font(tl, g_font_14, 0);
            lv_obj_set_style_text_color(tl, lv_color_white(), 0);
            lv_label_set_long_mode(tl, LV_LABEL_LONG_MODE_WRAP);
            lv_obj_set_pos(tl, 16, h - 62);
            lv_obj_set_size(tl, w - 32, 48);

        } else if (e->type == SHELF_WIDGET_LYRICS) {
            if (!np_loaded) { read_now_playing(&np); np_loaded = true; }
            lv_obj_set_style_radius(root, 28, 0);
            lv_obj_set_style_clip_corner(root, true, 0);
            lv_obj_set_style_border_width(root, 1, 0);
            lv_obj_set_style_border_color(root, lv_color_white(), 0);
            lv_obj_set_style_border_opa(root, 78, 0);
            attach_aurora_bg(root, w, h);
            lv_obj_add_flag(root, LV_OBJ_FLAG_CLICKABLE);
            lv_obj_add_event_cb(root, w_open_music_wps_cb, LV_EVENT_SHORT_CLICKED, NULL);

            lv_obj_t * tag = w_obj(root, 20, 18, LV_SIZE_CONTENT, 24);
            lv_obj_set_style_pad_hor(tag, 12, 0);
            lv_obj_clear_flag(tag, LV_OBJ_FLAG_CLICKABLE);
            lv_obj_set_style_bg_color(tag, lv_color_white(), 0);
            lv_obj_set_style_bg_opa(tag, 46, 0);
            lv_obj_set_style_radius(tag, 12, 0);
            lv_obj_t * tagl = lv_label_create(tag);
            lv_label_set_text(tagl, TR("歌词"));
            if (g_font_12) lv_obj_set_style_text_font(tagl, g_font_12, 0);
            lv_obj_set_style_text_color(tagl, lv_color_white(), 0);
            lv_obj_center(tagl);

            lv_obj_t * tl = lv_label_create(root);
            if (g_font_14) lv_obj_set_style_text_font(tl, g_font_14, 0);
            lv_obj_set_style_text_color(tl, lv_color_hex(0xE0DAF2), 0);
            lv_obj_set_style_text_opa(tl, 215, 0);
            lv_label_set_long_mode(tl, LV_LABEL_LONG_MODE_DOTS);
            lv_obj_set_pos(tl, 86, 20);
            lv_obj_set_size(tl, w - 108, 22);
            u->lbl_title = tl;

            lv_obj_t * ly = lv_label_create(root);
            if (g_font_24) lv_obj_set_style_text_font(ly, g_font_24, 0);
            else if (g_font_18) lv_obj_set_style_text_font(ly, g_font_18, 0);
            lv_obj_set_style_text_color(ly, lv_color_white(), 0);
            lv_label_set_long_mode(ly, LV_LABEL_LONG_MODE_WRAP);
            lv_obj_set_pos(ly, 22, 60);
            lv_obj_set_size(ly, w - 44, 72);
            u->lbl_lyric = ly;

            lv_obj_t * lys = lv_label_create(root);
            if (g_font_14) lv_obj_set_style_text_font(lys, g_font_14, 0);
            lv_obj_set_style_text_color(lys, lv_color_hex(0xDCD5EE), 0);
            lv_obj_set_style_text_opa(lys, 205, 0);
            lv_label_set_long_mode(lys, LV_LABEL_LONG_MODE_DOTS);
            lv_obj_set_pos(lys, 22, 146);
            lv_obj_set_size(lys, w - 44, 24);
            u->lbl_lyric_sub = lys;

            update_lyrics_widget(u, &np);

        } else if (e->type == SHELF_WIDGET_EXT) {
            const shelf_ext_widget_t * ew = shelf_ext_widget_find(e->ext_key);
            snprintf(u->ext_key, sizeof(u->ext_key), "%s", e->ext_key);
            u->ext_rev = ew ? ew->rev : 0;
            bool is_cover = (ew && strcmp(ew->style, "cover") == 0);

            if (is_cover) {
                lv_obj_set_style_radius(root, h <= 120 ? 26 : 28, 0);
                lv_obj_set_style_clip_corner(root, true, 0);
                lv_obj_set_style_bg_color(root, lv_color_hex(ew->bg_color), 0);
                lv_obj_set_style_bg_grad_color(root, lv_color_hex(0x161224), 0);
                lv_obj_set_style_bg_grad_dir(root, LV_GRAD_DIR_VER, 0);
                lv_obj_set_style_bg_opa(root, LV_OPA_COVER, 0);
                lv_obj_set_style_border_width(root, 1, 0);
                lv_obj_set_style_border_color(root, lv_color_white(), 0);
                lv_obj_set_style_border_opa(root, 52, 0);
                lv_obj_add_flag(root, LV_OBJ_FLAG_CLICKABLE);
                lv_obj_add_event_cb(root, w_open_ext_cb, LV_EVENT_SHORT_CLICKED, (void *) (intptr_t) i);

                lv_obj_t * ph_ic = shelf_icon_create(root, ew->icon[0] ? ew->icon : "music_note",
                                                     (w - 52) / 2, (h - 52) / 2 - 14, 52);
                lv_obj_set_style_image_recolor(ph_ic, lv_color_white(), 0);
                lv_obj_set_style_image_recolor_opa(ph_ic, 165, 0);
                u->cover_ph = ph_ic;

                lv_obj_t * im = lv_image_create(root);
                lv_obj_set_pos(im, 0, 0);
                lv_obj_set_size(im, w, h);
                lv_image_set_inner_align(im, LV_IMAGE_ALIGN_TOP_LEFT);
                lv_obj_clear_flag(im, LV_OBJ_FLAG_CLICKABLE);
                lv_obj_add_flag(im, LV_OBJ_FLAG_HIDDEN);
                u->imgs[0] = im;

                if (ew->cover[0] && access(ew->cover, R_OK) == 0) {
                    uint16_t * px = decode_image_file_exact(ew->cover, w, h);
                    if (px) {
                        bind_widget_pixels_slot(u, 0, px, w, h);
                        lv_image_set_src(im, &u->dscs[0]);
                        lv_obj_remove_flag(im, LV_OBJ_FLAG_HIDDEN);
                        lv_obj_add_flag(ph_ic, LV_OBJ_FLAG_HIDDEN);
                    }
                }

                build_cover_card_scrim(root, w, h, 108);

                lv_obj_t * tl = lv_label_create(root);
                lv_label_set_text(tl, ew->title[0] ? ew->title : ew->name);
                if (g_font_18) lv_obj_set_style_text_font(tl, g_font_18, 0);
                else if (g_font_14) lv_obj_set_style_text_font(tl, g_font_14, 0);
                lv_obj_set_style_text_color(tl, lv_color_white(), 0);
                lv_label_set_long_mode(tl, LV_LABEL_LONG_MODE_DOTS);
                lv_obj_set_pos(tl, 16, h - 58);
                lv_obj_set_size(tl, w - 32, 26);
                u->lbl_title = tl;

                lv_obj_t * sl = lv_label_create(root);
                lv_label_set_text(sl, ew->subtitle);
                if (g_font_12) lv_obj_set_style_text_font(sl, g_font_12, 0);
                lv_obj_set_style_text_color(sl, lv_color_hex(0xE0DAEE), 0);
                lv_obj_set_style_text_opa(sl, 220, 0);
                lv_label_set_long_mode(sl, LV_LABEL_LONG_MODE_DOTS);
                lv_obj_set_pos(sl, 16, h - 30);
                lv_obj_set_size(sl, w - 32, 18);
                u->lbl_sub = sl;
            } else {
                light_surface(root, ew ? ew->bg_color : 0x2B2540, h <= 120 ? 26 : 28);
                lv_obj_set_style_border_width(root, 1, 0);
                lv_obj_set_style_border_color(root, lv_color_white(), 0);
                lv_obj_set_style_border_opa(root, 58, 0);
                lv_obj_add_flag(root, LV_OBJ_FLAG_CLICKABLE);
                lv_obj_add_event_cb(root, w_open_ext_cb, LV_EVENT_SHORT_CLICKED, (void *) (intptr_t) i);

                lv_obj_t * ic_bg = w_obj(root, 16, h <= 120 ? (h - 44) / 2 : 16, 44, 44);
                lv_obj_clear_flag(ic_bg, LV_OBJ_FLAG_CLICKABLE);
                lv_obj_set_style_bg_color(ic_bg, lv_color_white(), 0);
                lv_obj_set_style_bg_opa(ic_bg, 38, 0);
                lv_obj_set_style_radius(ic_bg, 22, 0);
                lv_obj_t * ic = shelf_icon_create(ic_bg, (ew && ew->icon[0]) ? ew->icon : "inventory_2", 10, 10, 24);
                lv_obj_set_style_image_recolor(ic, lv_color_white(), 0);
                lv_obj_set_style_image_recolor_opa(ic, LV_OPA_COVER, 0);

                lv_obj_t * bp = w_obj(root, w - 104, 18, 86, 24);
                lv_obj_clear_flag(bp, LV_OBJ_FLAG_CLICKABLE);
                lv_obj_set_style_bg_color(bp, lv_color_white(), 0);
                lv_obj_set_style_bg_opa(bp, 42, 0);
                lv_obj_set_style_radius(bp, 12, 0);
                lv_obj_t * bl = lv_label_create(bp);
                lv_label_set_text(bl, ew ? ew->badge : "");
                if (g_font_12) lv_obj_set_style_text_font(bl, g_font_12, 0);
                lv_obj_set_style_text_color(bl, lv_color_white(), 0);
                lv_label_set_long_mode(bl, LV_LABEL_LONG_MODE_DOTS);
                lv_obj_set_width(bl, 76);
                lv_obj_set_style_text_align(bl, LV_TEXT_ALIGN_CENTER, 0);
                lv_obj_center(bl);
                if (!ew || !ew->badge[0]) lv_obj_add_flag(bp, LV_OBJ_FLAG_HIDDEN);
                u->badge_lbl = bl;

                lv_obj_t * tl = lv_label_create(root);
                lv_label_set_text(tl, ew ? (ew->title[0] ? ew->title : ew->name) : "");
                if (g_font_24 && h > 120) lv_obj_set_style_text_font(tl, g_font_24, 0);
                else if (g_font_18) lv_obj_set_style_text_font(tl, g_font_18, 0);
                lv_obj_set_style_text_color(tl, lv_color_white(), 0);
                lv_label_set_long_mode(tl, LV_LABEL_LONG_MODE_DOTS);
                if (h <= 120) {
                    lv_obj_set_pos(tl, 72, 22);
                    lv_obj_set_size(tl, w - 92, 28);
                } else {
                    lv_obj_set_pos(tl, 18, 76);
                    lv_obj_set_size(tl, w - 36, 32);
                }
                u->lbl_title = tl;

                lv_obj_t * sl = lv_label_create(root);
                lv_label_set_text(sl, ew ? ew->subtitle : "");
                if (g_font_14) lv_obj_set_style_text_font(sl, g_font_14, 0);
                lv_obj_set_style_text_color(sl, lv_color_hex(0xE8DEF8), 0);
                lv_obj_set_style_text_opa(sl, 215, 0);
                lv_label_set_long_mode(sl, h <= 120 ? LV_LABEL_LONG_MODE_DOTS : LV_LABEL_LONG_MODE_WRAP);
                if (h <= 120) {
                    lv_obj_set_pos(sl, 72, 54);
                    lv_obj_set_size(sl, w - 92, 24);
                } else {
                    lv_obj_set_pos(sl, 18, 114);
                    lv_obj_set_size(sl, w - 36, 66);
                }
                u->lbl_sub = sl;

                int ptrack_w = w - 36;
                lv_obj_t * pt = w_obj(root, 18, h - 22, ptrack_w, 6);
                lv_obj_clear_flag(pt, LV_OBJ_FLAG_CLICKABLE);
                lv_obj_set_style_bg_color(pt, lv_color_white(), 0);
                lv_obj_set_style_bg_opa(pt, 54, 0);
                lv_obj_set_style_radius(pt, 3, 0);
                lv_obj_t * pf = w_obj(pt, 0, 0, ew && ew->progress >= 0 ? (ptrack_w * ew->progress) / 100 : 0, 6);
                lv_obj_clear_flag(pf, LV_OBJ_FLAG_CLICKABLE);
                lv_obj_set_style_bg_color(pf, lv_color_hex(ew ? ew->accent_color : 0xE8DEF8), 0);
                lv_obj_set_style_bg_opa(pf, LV_OPA_COVER, 0);
                lv_obj_set_style_radius(pf, 3, 0);
                if (!ew || ew->progress < 0) lv_obj_add_flag(pt, LV_OBJ_FLAG_HIDDEN);
                u->prog_fill = pf;
            }

        } else if (e->type == SHELF_WIDGET_GALLERY_PHOTO) {
            light_surface(root, 0x1E1B26, 28);
            lv_obj_set_style_clip_corner(root, true, 0);
            lv_obj_set_style_border_width(root, 1, 0);
            lv_obj_set_style_border_color(root, lv_color_white(), 0);
            lv_obj_set_style_border_opa(root, 48, 0);
            lv_obj_add_flag(root, LV_OBJ_FLAG_CLICKABLE);
            lv_obj_add_event_cb(root, w_open_photos_cb, LV_EVENT_SHORT_CLICKED, NULL);

            char ppath[512];
            bool loaded = false;
            if (pick_random_photo_cached(i, ppath, sizeof(ppath))) {
                uint16_t * px = decode_image_file_exact(ppath, w, h);
                if (px) {
                    bind_widget_pixels_slot(u, 0, px, w, h);
                    lv_obj_t * im = lv_image_create(root);
                    lv_image_set_src(im, &u->dscs[0]);
                    lv_obj_set_pos(im, 0, 0);
                    lv_obj_set_size(im, w, h);
                    lv_image_set_inner_align(im, LV_IMAGE_ALIGN_TOP_LEFT);
                    lv_obj_clear_flag(im, LV_OBJ_FLAG_CLICKABLE);
                    u->imgs[0] = im;
                    loaded = true;
                }
            }
            if (!loaded) {
                lv_obj_t * ic = shelf_icon_create(root, "photo_library", (w - 40) / 2, (h - 40) / 2 - 10, 40);
                lv_obj_set_style_image_recolor(ic, lv_color_hex(0x9E96B0), 0);
                lv_obj_set_style_image_recolor_opa(ic, LV_OPA_COVER, 0);
                lv_obj_t * pl = lv_label_create(root);
                lv_label_set_text(pl, TR("图库"));
                if (g_font_14) lv_obj_set_style_text_font(pl, g_font_14, 0);
                lv_obj_set_style_text_color(pl, lv_color_hex(0xBDB6CA), 0);
                lv_obj_set_style_text_align(pl, LV_TEXT_ALIGN_CENTER, 0);
                lv_obj_set_pos(pl, 0, (h / 2) + 22);
                lv_obj_set_width(pl, w);
            }
        }

        lv_obj_add_flag(root, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_add_event_cb(root, w_drag_cb, LV_EVENT_LONG_PRESSED, (void *) (intptr_t) i);
        lv_obj_add_event_cb(root, w_drag_cb, LV_EVENT_PRESSING, (void *) (intptr_t) i);
        lv_obj_add_event_cb(root, w_drag_cb, LV_EVENT_RELEASED, (void *) (intptr_t) i);
        lv_obj_add_event_cb(root, w_drag_cb, LV_EVENT_PRESS_LOST, (void *) (intptr_t) i);

        lv_obj_t * del = w_obj(root, w - 34, 6, 28, 28);
        light_surface(del, 0xE5484D, 14);
        lv_obj_add_flag(del, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_clear_flag(del, LV_OBJ_FLAG_GESTURE_BUBBLE);
        lv_obj_set_ext_click_area(del, 20);
        lv_obj_add_event_cb(del, w_del_cb, LV_EVENT_SHORT_CLICKED, (void *) (intptr_t) i);
        lv_obj_t * xl = shelf_icon_create(del, "close", 6, 6, 16);
        lv_obj_set_style_image_recolor(xl, lv_color_white(), 0);
        lv_obj_set_style_image_recolor_opa(xl, LV_OPA_COVER, 0);
        if (!edit_mode) lv_obj_add_flag(del, LV_OBJ_FLAG_HIDDEN);
        u->del_btn = del;
    }

    g_last_min = tm.tm_min;
    g_last_mday = tm.tm_mday;
}

void shelf_widgets_set_edit_mode(bool edit_mode)
{
    g_edit_mode = edit_mode;
    g_drag_idx = -1;
    for (int i = 0; i < SHELF_MAX_WIDGETS; i++) {
        if (!g_ui[i].del_btn) continue;
        if (edit_mode) lv_obj_remove_flag(g_ui[i].del_btn, LV_OBJ_FLAG_HIDDEN);
        else lv_obj_add_flag(g_ui[i].del_btn, LV_OBJ_FLAG_HIDDEN);
    }
}

void shelf_widgets_refresh_locale(void)
{
    g_last_min = -1;
    g_last_mday = -1;
    time_t now = time(NULL);
    struct tm tm;
    localtime_r(&now, &tm);
    for (int i = 0; i < SHELF_MAX_WIDGETS; i++) {
        if (g_ui[i].lbl_time || g_ui[i].lbl_hour || g_ui[i].lbl_date)
            update_clock_widget(&g_ui[i], &tm);
    }
    if (g_widget_count > 0 && g_on_drop_rebuild)
        g_on_drop_rebuild(-1);
}

void shelf_widgets_boot_prewarm(bool force)
{
    if (g_boot_refresh_done || g_edit_mode || g_widget_count <= 0 || !g_on_drop_rebuild)
        return;
    shelf_audio_state_t ast;
    bool music_ready = shelf_audio_read_state(&ast) && ast.total > 0;
    if (!music_ready && !force) return;
    g_boot_refresh_done = true;
    if (!g_built_with_tracks || music_ready) {
        memset(g_rand_cache, 0, sizeof(g_rand_cache));
        g_np_cached_track = -2;
        g_np_cached_total = -1;
        g_last_media_tick = 0;
        shelf_log("widgets: boot splash pre-warm done (tracks=%d force=%d)",
                  music_ready ? ast.total : 0, force ? 1 : 0);
        g_on_drop_rebuild(-1);
    }
}

void shelf_widgets_tick(bool skip_media_poll)
{
    time_t now = time(NULL);
    struct tm tm;
    localtime_r(&now, &tm);
    if (tm.tm_min != g_last_min || tm.tm_mday != g_last_mday) {
        g_last_min = tm.tm_min;
        g_last_mday = tm.tm_mday;
        for (int i = 0; i < SHELF_MAX_WIDGETS; i++) {
            if (g_ui[i].lbl_time || g_ui[i].lbl_hour || g_ui[i].lbl_date)
                update_clock_widget(&g_ui[i], &tm);
        }
    }

    uint32_t erev = shelf_ext_widget_global_rev();
    if (erev != g_last_ext_rev) {
        g_last_ext_rev = erev;
        for (int i = 0; i < SHELF_MAX_WIDGETS; i++) {
            if (g_ui[i].root && g_ui[i].type == SHELF_WIDGET_EXT)
                update_ext_widget(&g_ui[i]);
        }
    }

    if (skip_media_poll) return;

    uint32_t tk = lv_tick_get();
    if (g_boot_start_tick == 0) g_boot_start_tick = tk;

    /* Trigger one automatic widget data refresh after boot once musicd finishes
     * scanning (or after 2.5s post-boot) so widgets never stay stuck empty. */
    if (!g_boot_refresh_done && !g_edit_mode && g_widget_count > 0 && g_on_drop_rebuild) {
        uint32_t elapsed = (uint32_t) (tk - g_boot_start_tick);
        if (elapsed >= 1800) {
            shelf_audio_state_t ast;
            bool music_ready = shelf_audio_read_state(&ast) && ast.total > 0;
            if (music_ready || elapsed >= 6000) {
                g_boot_refresh_done = true;
                if (!g_built_with_tracks || music_ready) {
                    memset(g_rand_cache, 0, sizeof(g_rand_cache));
                    g_np_cached_track = -2;
                    g_np_cached_total = -1;
                    g_last_media_tick = 0;
                    shelf_log("widgets: boot refresh triggered (tracks=%d)",
                              music_ready ? ast.total : 0);
                    g_on_drop_rebuild(-1);
                    return;
                }
            }
        }
    }

    if (g_last_media_tick != 0 && (uint32_t) (tk - g_last_media_tick) < 750) return;

    bool have_media_widget = false;
    for (int i = 0; i < SHELF_MAX_WIDGETS; i++) {
        if (g_ui[i].root &&
            (g_ui[i].type == SHELF_WIDGET_MUSIC_COVER ||
             g_ui[i].type == SHELF_WIDGET_MUSIC_GLASS ||
             g_ui[i].type == SHELF_WIDGET_MUSIC_PILL ||
             g_ui[i].type == SHELF_WIDGET_MUSIC_COVER_4X1 ||
             g_ui[i].type == SHELF_WIDGET_LYRICS)) {
            have_media_widget = true;
            break;
        }
    }
    if (!have_media_widget) return;
    g_last_media_tick = tk;

    w_now_playing_t np;
    read_now_playing(&np);
    for (int i = 0; i < SHELF_MAX_WIDGETS; i++) {
        if (!g_ui[i].root) continue;
        if (g_ui[i].type == SHELF_WIDGET_MUSIC_COVER ||
            g_ui[i].type == SHELF_WIDGET_MUSIC_GLASS ||
            g_ui[i].type == SHELF_WIDGET_MUSIC_PILL ||
            g_ui[i].type == SHELF_WIDGET_MUSIC_COVER_4X1)
            update_music_widget(&g_ui[i], &np);
        else if (g_ui[i].type == SHELF_WIDGET_LYRICS)
            update_lyrics_widget(&g_ui[i], &np);
    }
}
