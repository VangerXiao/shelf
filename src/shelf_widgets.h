#ifndef SHELF_WIDGETS_H
#define SHELF_WIDGETS_H

#include "shelf.h"

#define SHELF_MAX_WIDGETS 24

/* Shared home desktop grid geometry (matches shelf_ui.c). */
#define SHELF_HOME_GRID_X 12
#define SHELF_HOME_GRID_Y 10
#define SHELF_HOME_CELL_W 116
#define SHELF_HOME_ROW_PITCH 124
#define SHELF_HOME_TV_Y 52

enum {
    SHELF_WIDGET_CLOCK_TRANSPARENT = 0, /* 4x2 */
    SHELF_WIDGET_CLOCK_2X2,             /* 2x2 */
    SHELF_WIDGET_CLOCK_4X4,             /* 4x4 */
    SHELF_WIDGET_FAV_ARTIST_4X2,        /* 4x2 (2x4 horizontal, stacked albums + artist name) */
    SHELF_WIDGET_GALLERY_PHOTO,         /* 2x2 */
    SHELF_WIDGET_FAV_ARTIST_2X2,        /* 2x2 (aurora + stacked album covers) */
    SHELF_WIDGET_MUSIC_COVER,           /* 4x2 (album cover bg music player) */
    SHELF_WIDGET_MUSIC_GLASS,           /* 4x2 (translucent glass music player) */
    SHELF_WIDGET_RANDOM_ALBUM,          /* 2x2 (cover bg + album/artist) */
    SHELF_WIDGET_RANDOM_SONG,           /* 2x2 (cover bg + song title) */
    SHELF_WIDGET_LYRICS,                /* 4x2 (aurora live lyrics card) */
    SHELF_WIDGET_MUSIC_PILL,            /* 4x1 (lockscreen translucent floating pill) */
    SHELF_WIDGET_MUSIC_COVER_4X1,       /* 4x1 (compact album cover music card) */
    SHELF_WIDGET_TYPE_COUNT,
};

/* Legacy alias kept for source compatibility. */
#define SHELF_WIDGET_FAV_ALBUM SHELF_WIDGET_FAV_ARTIST_4X2

/* Third-party declarative widget type (keyed by ext_key = "<app_id>:<widget_id>"). */
#define SHELF_WIDGET_EXT 100

typedef struct {
    int type;
    int page;
    int col;
    int row;
    char ext_key[68];
} shelf_widget_entry_t;

void shelf_widgets_load(void);
void shelf_widgets_save(void);
int shelf_widgets_count(void);
const shelf_widget_entry_t * shelf_widgets_get(int idx);
int shelf_widgets_max_page(void);
bool shelf_widgets_page_has_any(int page);
void shelf_widgets_shift_pages(int from_page, int delta);
void shelf_widgets_span(int type, int * out_cols, int * out_rows);
const char * shelf_widgets_name(int type);
const char * shelf_widgets_desc(int type);
const char * shelf_widgets_size_label(int type);

/* Unified grid occupancy checks (widgets + apps). */
bool shelf_widgets_cell_occupied(int page, int col, int row, int ignore_widget);
bool shelf_widgets_rect_free(int page, int col, int row, int cw, int ch, int ignore_widget);

/* Returns index added (or -1 if full). Automatically chooses free slot/page. */
int shelf_widgets_add(int type, int min_widget_page);
int shelf_widgets_add_ext(const char * ext_key, int min_widget_page);
void shelf_widgets_remove_ext_key(const char * ext_key);
bool shelf_widgets_move(int idx, int page, int col, int row);
void shelf_widgets_remove(int idx);

/* Build a lightweight pure-LVGL miniature preview inside `parent` (172x92)
 * for the Widget Picker sheet — zero disk I/O and minimal RAM. */
void shelf_widgets_build_preview(lv_obj_t * parent, int type);
void shelf_widgets_build_ext_preview(lv_obj_t * parent, const char * ext_key);

/* Build all placed widget objects onto tile_pages[0..page_count-1]. */
void shelf_widgets_build(lv_obj_t ** tile_pages, int page_count,
                         bool edit_mode,
                         void (*on_delete)(int widget_idx),
                         void (*on_open_app)(const char * app_id, lv_obj_t * source_obj));

void shelf_widgets_set_drag_callbacks(
    lv_obj_t * drag_layer,
    void (*on_drag_state)(bool dragging),
    int (*on_drag_edge)(int dir),
    void (*on_drop_rebuild)(int page),
    bool (*on_app_rect_occupied)(int page, int col, int row, int cw, int ch),
    void (*on_preview_slot)(bool show, int col, int row, int cw, int ch, bool valid),
    void (*on_goto_page)(int page, bool anim),
    void (*on_toast)(const char * msg),
    void (*on_enter_edit)(void));

void shelf_widgets_set_edit_mode(bool edit_mode);
void shelf_widgets_refresh_locale(void);
void shelf_widgets_boot_prewarm(bool force);
void shelf_widgets_tick(bool skip_media_poll);
void shelf_widgets_clear_ui(void);

#endif
