#ifndef SHELF_WIDGETS_H
#define SHELF_WIDGETS_H

#include "shelf.h"

#define SHELF_MAX_WIDGETS 12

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
    SHELF_WIDGET_FAV_ALBUM,             /* 4x2 */
    SHELF_WIDGET_GALLERY_PHOTO,         /* 2x2 */
    SHELF_WIDGET_TYPE_COUNT,
};

typedef struct {
    int type;
    int page;
    int col;
    int row;
} shelf_widget_entry_t;

void shelf_widgets_load(void);
void shelf_widgets_save(void);
int shelf_widgets_count(void);
const shelf_widget_entry_t * shelf_widgets_get(int idx);
int shelf_widgets_max_page(void);
void shelf_widgets_span(int type, int * out_cols, int * out_rows);
const char * shelf_widgets_name(int type);
const char * shelf_widgets_size_label(int type);

/* Unified grid occupancy checks (widgets + apps). */
bool shelf_widgets_cell_occupied(int page, int col, int row, int ignore_widget);
bool shelf_widgets_rect_free(int page, int col, int row, int cw, int ch, int ignore_widget);

/* Returns index added (or -1 if full). Automatically chooses free slot/page. */
int shelf_widgets_add(int type, int min_widget_page);
bool shelf_widgets_move(int idx, int page, int col, int row);
void shelf_widgets_remove(int idx);

/* Build all placed widget objects onto tile_pages[0..page_count-1]. */
void shelf_widgets_build(lv_obj_t ** tile_pages, int page_count,
                         bool edit_mode,
                         void (*on_delete)(int widget_idx),
                         void (*on_open_app)(const char * app_id));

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
void shelf_widgets_tick(void);
void shelf_widgets_clear_ui(void);

#endif
