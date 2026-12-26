#include "shelf_widgets.h"
#include "shelf_image.h"
#include "shelf_cover.h"
#include "shelf_icon.h"
#include "shelf_light.h"
#include "misc/cache/instance/lv_image_cache.h"

#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#define W_GRID_X SHELF_HOME_GRID_X
#define W_GRID_Y SHELF_HOME_GRID_Y
#define W_CELL_W SHELF_HOME_CELL_W
#define W_ROW_PITCH SHELF_HOME_ROW_PITCH
#define W_TV_Y SHELF_HOME_TV_Y

typedef struct {
    lv_obj_t * root;
    lv_obj_t * del_btn;
    lv_obj_t * lbl_time;
    lv_obj_t * lbl_hour;
    lv_obj_t * lbl_min;
    lv_obj_t * lbl_date;
    lv_obj_t * img;
    lv_image_dsc_t dsc;
    uint16_t * pixels;
    int type;
} widget_ui_t;

static shelf_widget_entry_t g_widgets[SHELF_MAX_WIDGETS];
static int g_widget_count;
static bool g_loaded;
static widget_ui_t g_ui[SHELF_MAX_WIDGETS];
static void (*g_on_delete)(int);
static void (*g_on_open_app)(const char *);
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
    "最近爱听的专辑",
    "随机照片",
};
static const char * const w_sizes[SHELF_WIDGET_TYPE_COUNT] = {
    "4×2", "2×2", "4×4", "4×2", "2×2",
};
static const int w_cols[SHELF_WIDGET_TYPE_COUNT] = { 4, 2, 4, 4, 2 };
static const int w_rows[SHELF_WIDGET_TYPE_COUNT] = { 2, 2, 4, 2, 2 };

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

void shelf_widgets_span(int type, int * out_cols, int * out_rows)
{
    if (type < 0 || type >= SHELF_WIDGET_TYPE_COUNT) type = 0;
    if (out_cols) *out_cols = w_cols[type];
    if (out_rows) *out_rows = w_rows[type];
}

const char * shelf_widgets_name(int type)
{
    if (type < 0 || type >= SHELF_WIDGET_TYPE_COUNT) return "";
    return w_names[type];
}

const char * shelf_widgets_size_label(int type)
{
    if (type < 0 || type >= SHELF_WIDGET_TYPE_COUNT) return "";
    return w_sizes[type];
}

void shelf_widgets_load(void)
{
    if (g_loaded) return;
    g_loaded = true;
    g_widget_count = 0;
    char path[640];
    shelf_path(path, sizeof(path), "/home_widgets.cfg");
    FILE * f = fopen(path, "r");
    if (!f) return;
    char line[128];
    while (fgets(line, sizeof(line), f) && g_widget_count < SHELF_MAX_WIDGETS) {
        if (line[0] == '#' || line[0] == '\n' || line[0] == '\r') continue;
        int type = 0, page = 0, col = 0, row = 0;
        if (sscanf(line, "%d,%d,%d,%d", &type, &page, &col, &row) == 4) {
            if (type < 0 || type >= SHELF_WIDGET_TYPE_COUNT) continue;
            if (page < 0 || page >= SHELF_MAX_PAGES) continue;
            if (col < 0 || col >= SHELF_GRID_COLS) continue;
            if (row < 0 || row >= SHELF_GRID_ROWS) continue;
            g_widgets[g_widget_count].type = type;
            g_widgets[g_widget_count].page = page;
            g_widgets[g_widget_count].col = col;
            g_widgets[g_widget_count].row = row;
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
    fprintf(f, "# shelf home widgets: type,page,col,row\n");
    for (int i = 0; i < g_widget_count; i++) {
        fprintf(f, "%d,%d,%d,%d\n",
                g_widgets[i].type, g_widgets[i].page,
                g_widgets[i].col, g_widgets[i].row);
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
        int ec = w_cols[g_widgets[i].type];
        int er = w_rows[g_widgets[i].type];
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
        int ec = w_cols[g_widgets[i].type];
        int er = w_rows[g_widgets[i].type];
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

bool shelf_widgets_move(int idx, int page, int col, int row)
{
    shelf_widgets_load();
    if (idx < 0 || idx >= g_widget_count) return false;
    int type = g_widgets[idx].type;
    int cw = w_cols[type], ch = w_rows[type];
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

static void w_del_cb(lv_event_t * e)
{
    lv_event_stop_bubbling(e);
    int idx = (int) (intptr_t) lv_event_get_user_data(e);
    if (g_on_delete) g_on_delete(idx);
}

static void w_open_music_cb(lv_event_t * e)
{
    lv_event_stop_bubbling(e);
    if (g_on_open_app) g_on_open_app("music");
}

static void w_open_photos_cb(lv_event_t * e)
{
    lv_event_stop_bubbling(e);
    if (g_on_open_app) g_on_open_app("photos");
}

static bool pick_fav_album(char * album, size_t album_cap,
                           char * artist, size_t artist_cap,
                           char * audio_path, size_t path_cap)
{
    snprintf(album, album_cap, "暂无曲目");
    snprintf(artist, artist_cap, "点击打开音乐");
    audio_path[0] = '\0';
    FILE * f = fopen("/tmp/shelfd.list", "r");
    if (!f) return false;
    char line[1024];
    int n = 0;
    while (fgets(line, sizeof(line), f)) {
        char * nl = strpbrk(line, "\r\n");
        if (nl) *nl = '\0';
        char * p1 = strchr(line, '\t');
        if (!p1) continue;
        *p1++ = '\0';
        char * p2 = strchr(p1, '\t');
        if (!p2) continue;
        *p2++ = '\0';
        char * p3 = strchr(p2, '\t');
        if (!p3) continue;
        *p3++ = '\0';
        char * p4 = strchr(p3, '\t');
        if (p4) *p4 = '\0';
        if (n == 0) {
            snprintf(audio_path, path_cap, "%s", line);
            snprintf(artist, artist_cap, "%s", p2[0] ? p2 : "未知艺人");
            snprintf(album, album_cap, "%s", p3[0] ? p3 : p1);
        }
        n++;
        break;
    }
    fclose(f);
    return n > 0;
}

static bool pick_random_photo(char * out_path, size_t cap)
{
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
    unsigned seed = (unsigned) time(NULL) ^ (unsigned) lv_tick_get();
    int pick = (int) (seed % (unsigned) count);
    snprintf(out_path, cap, "%s", candidates[pick]);
    return true;
}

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
        snprintf(dbuf, sizeof(dbuf), "%d月%d日 %s",
                 tm->tm_mon + 1, tm->tm_mday, w_weekdays[tm->tm_wday % 7]);
    } else {
        snprintf(tbuf, sizeof(tbuf), "--:--");
        snprintf(hbuf, sizeof(hbuf), "--");
        snprintf(mbuf, sizeof(mbuf), "--");
        snprintf(dbuf, sizeof(dbuf), "等待校时");
    }
    if (u->lbl_time) lv_label_set_text(u->lbl_time, tbuf);
    if (u->lbl_hour) lv_label_set_text(u->lbl_hour, hbuf);
    if (u->lbl_min) lv_label_set_text(u->lbl_min, mbuf);
    if (u->lbl_date) lv_label_set_text(u->lbl_date, dbuf);
}

static void bind_widget_pixels(widget_ui_t * u, uint16_t * px, int w, int h)
{
    u->pixels = px;
    memset(&u->dsc, 0, sizeof(u->dsc));
    u->dsc.header.magic = LV_IMAGE_HEADER_MAGIC;
    u->dsc.header.cf = LV_COLOR_FORMAT_RGB565;
    u->dsc.header.w = (uint32_t) w;
    u->dsc.header.h = (uint32_t) h;
    u->dsc.header.stride = (uint32_t) w * 2;
    u->dsc.data_size = (uint32_t) w * (uint32_t) h * 2;
    u->dsc.data = (const uint8_t *) px;
}

void shelf_widgets_clear_ui(void)
{
    g_drag_idx = -1;
    g_snap_animating = false;
    for (int i = 0; i < SHELF_MAX_WIDGETS; i++) {
        if (g_ui[i].root) lv_anim_delete(g_ui[i].root, NULL);
        if (g_ui[i].img) lv_image_set_src(g_ui[i].img, NULL);
        if (g_ui[i].pixels) {
            lv_image_cache_drop(&g_ui[i].dsc);
            free(g_ui[i].pixels);
        }
        if (g_ui[i].root) lv_obj_delete(g_ui[i].root);
        memset(&g_ui[i], 0, sizeof(g_ui[i]));
    }
    g_last_min = -1;
    g_last_mday = -1;
}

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

    int cw = w_cols[g_widgets[idx].type];
    int ch = w_rows[g_widgets[idx].type];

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
        g_drag_orig_y = ca.y1 - 6; /* subtle visual lift */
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

        /* Cross-page edge dwell detection (wrap-safe: 600ms initial, 1000ms between flips). */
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
            /* Not enough free space -> bounce back elastically to original page & cell. */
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

void shelf_widgets_build(lv_obj_t ** tile_pages, int page_count,
                         bool edit_mode,
                         void (*on_delete)(int widget_idx),
                         void (*on_open_app)(const char * app_id))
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

    for (int i = 0; i < g_widget_count; i++) {
        const shelf_widget_entry_t * e = &g_widgets[i];
        if (e->page < 0 || e->page >= page_count || !tile_pages[e->page]) continue;
        int cw = w_cols[e->type], ch = w_rows[e->type];
        int x = W_GRID_X + e->col * W_CELL_W;
        int y = W_GRID_Y + e->row * W_ROW_PITCH;
        int w = cw * W_CELL_W - 8;
        int h = ch * W_ROW_PITCH - 12;

        widget_ui_t * u = &g_ui[i];
        u->type = e->type;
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
            lv_obj_set_style_shadow_width(root, 18, 0);
            lv_obj_set_style_shadow_color(root, lv_color_hex(0x140E26), 0);
            lv_obj_set_style_shadow_opa(root, 36, 0);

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
            lv_obj_set_style_shadow_width(root, 20, 0);
            lv_obj_set_style_shadow_color(root, lv_color_hex(0x140E26), 0);
            lv_obj_set_style_shadow_opa(root, 40, 0);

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
        } else if (e->type == SHELF_WIDGET_FAV_ALBUM) {
            light_surface(root, 0xFAF9FC, 28);
            lv_obj_set_style_border_width(root, 1, 0);
            lv_obj_set_style_border_color(root, lv_color_hex(0xE6E0F0), 0);
            lv_obj_set_style_shadow_width(root, 18, 0);
            lv_obj_set_style_shadow_color(root, lv_color_hex(0x140E26), 0);
            lv_obj_set_style_shadow_opa(root, 36, 0);
            lv_obj_add_flag(root, LV_OBJ_FLAG_CLICKABLE);
            lv_obj_add_event_cb(root, w_open_music_cb, LV_EVENT_SHORT_CLICKED, NULL);

            /* Top-left faint translucent gray subtitle per user spec. */
            lv_obj_t * hdr = lv_label_create(root);
            lv_label_set_text(hdr, "最近爱听的专辑");
            if (g_font_12) lv_obj_set_style_text_font(hdr, g_font_12, 0);
            lv_obj_set_style_text_color(hdr, lv_color_hex(0x8E889B), 0);
            lv_obj_set_style_text_opa(hdr, 165, 0);
            lv_obj_set_pos(hdr, 22, 16);

            lv_obj_t * cov = w_obj(root, 22, 46, 156, 156);
            light_surface(cov, 0xECEAF2, 22);
            lv_obj_set_style_clip_corner(cov, true, 0);
            lv_obj_t * nic = shelf_icon_create(cov, "music_note", 54, 54, 48);
            lv_obj_set_style_image_recolor(nic, lv_color_hex(0x9E99A8), 0);
            lv_obj_set_style_image_recolor_opa(nic, LV_OPA_COVER, 0);

            char album[192], artist[192], apath[512];
            pick_fav_album(album, sizeof(album), artist, sizeof(artist), apath, sizeof(apath));

            if (apath[0]) {
                uint8_t * raw = NULL;
                size_t raw_sz = 0;
                bool is_jpg = false;
                uint16_t * px = NULL;
                int pw = 156, ph = 156;
                if (shelf_cover_load_source(apath, &raw, &raw_sz, &is_jpg) && raw && is_jpg) {
                    px = (uint16_t *) malloc(156 * 156 * sizeof(uint16_t));
                    if (px && !shelf_cover_decode_jpeg_mem(raw, raw_sz, 156, px)) {
                        free(px);
                        px = NULL;
                    }
                }
                free(raw);
                if (!px) {
                    char sidecar[512];
                    if (shelf_cover_find_file(apath, sidecar, sizeof(sidecar))) {
                        if (!shelf_image_decode_fit(sidecar, 156, 156, &px, &pw, &ph)) {
                            free(px);
                            px = NULL;
                        }
                    }
                }
                if (px) {
                    bind_widget_pixels(u, px, pw, ph);
                    lv_obj_t * im = lv_image_create(cov);
                    lv_image_set_src(im, &u->dsc);
                    lv_obj_set_size(im, 156, 156);
                    lv_image_set_inner_align(im, LV_IMAGE_ALIGN_COVER);
                    lv_obj_clear_flag(im, LV_OBJ_FLAG_CLICKABLE);
                    u->img = im;
                    lv_obj_add_flag(nic, LV_OBJ_FLAG_HIDDEN);
                }
            }

            lv_obj_t * al = lv_label_create(root);
            lv_label_set_text(al, album);
            if (g_font_24) lv_obj_set_style_text_font(al, g_font_24, 0);
            else if (g_font_18) lv_obj_set_style_text_font(al, g_font_18, 0);
            lv_obj_set_style_text_color(al, lv_color_hex(LIGHT_INK), 0);
            lv_label_set_long_mode(al, LV_LABEL_LONG_MODE_WRAP);
            lv_obj_set_pos(al, 198, 72);
            lv_obj_set_size(al, 236, 70);

            lv_obj_t * ar = lv_label_create(root);
            lv_label_set_text(ar, artist);
            if (g_font_14) lv_obj_set_style_text_font(ar, g_font_14, 0);
            lv_obj_set_style_text_color(ar, lv_color_hex(LIGHT_MUTED), 0);
            lv_label_set_long_mode(ar, LV_LABEL_LONG_MODE_DOTS);
            lv_obj_set_pos(ar, 198, 152);
            lv_obj_set_size(ar, 236, 24);
        } else if (e->type == SHELF_WIDGET_GALLERY_PHOTO) {
            light_surface(root, 0x1E1B26, 28);
            lv_obj_set_style_clip_corner(root, true, 0);
            lv_obj_set_style_shadow_width(root, 18, 0);
            lv_obj_set_style_shadow_color(root, lv_color_hex(0x0D0A18), 0);
            lv_obj_set_style_shadow_opa(root, 48, 0);
            lv_obj_add_flag(root, LV_OBJ_FLAG_CLICKABLE);
            lv_obj_add_event_cb(root, w_open_photos_cb, LV_EVENT_SHORT_CLICKED, NULL);

            char ppath[512];
            bool loaded = false;
            if (pick_random_photo(ppath, sizeof(ppath))) {
                uint16_t * px = NULL;
                int pw = 0, ph = 0;
                if (shelf_image_decode_fit(ppath, w, h, &px, &pw, &ph) && px) {
                    bind_widget_pixels(u, px, pw, ph);
                    lv_obj_t * im = lv_image_create(root);
                    lv_image_set_src(im, &u->dsc);
                    lv_obj_set_pos(im, 0, 0);
                    lv_obj_set_size(im, w, h);
                    lv_image_set_inner_align(im, LV_IMAGE_ALIGN_COVER);
                    lv_obj_clear_flag(im, LV_OBJ_FLAG_CLICKABLE);
                    u->img = im;
                    loaded = true;
                }
            }
            if (!loaded) {
                lv_obj_t * ic = shelf_icon_create(root, "photo_library", (w - 40) / 2, (h - 40) / 2 - 10, 40);
                lv_obj_set_style_image_recolor(ic, lv_color_hex(0x9E96B0), 0);
                lv_obj_set_style_image_recolor_opa(ic, LV_OPA_COVER, 0);
                lv_obj_t * pl = lv_label_create(root);
                lv_label_set_text(pl, "图库");
                if (g_font_14) lv_obj_set_style_text_font(pl, g_font_14, 0);
                lv_obj_set_style_text_color(pl, lv_color_hex(0xBDB6CA), 0);
                lv_obj_set_style_text_align(pl, LV_TEXT_ALIGN_CENTER, 0);
                lv_obj_set_pos(pl, 0, (h / 2) + 22);
                lv_obj_set_width(pl, w);
            }
        }

        /* Enable long-press free grid & cross-page drag-reordering in edit mode. */
        lv_obj_add_flag(root, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_add_event_cb(root, w_drag_cb, LV_EVENT_LONG_PRESSED, (void *) (intptr_t) i);
        lv_obj_add_event_cb(root, w_drag_cb, LV_EVENT_PRESSING, (void *) (intptr_t) i);
        lv_obj_add_event_cb(root, w_drag_cb, LV_EVENT_RELEASED, (void *) (intptr_t) i);
        lv_obj_add_event_cb(root, w_drag_cb, LV_EVENT_PRESS_LOST, (void *) (intptr_t) i);

        /* Delete badge shown in edit mode (visual 28x28, enlarged touch hit area). */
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

void shelf_widgets_tick(void)
{
    time_t now = time(NULL);
    struct tm tm;
    localtime_r(&now, &tm);
    if (tm.tm_min == g_last_min && tm.tm_mday == g_last_mday) return;
    g_last_min = tm.tm_min;
    g_last_mday = tm.tm_mday;
    for (int i = 0; i < SHELF_MAX_WIDGETS; i++) {
        if (g_ui[i].lbl_time || g_ui[i].lbl_hour || g_ui[i].lbl_date)
            update_clock_widget(&g_ui[i], &tm);
    }
}
