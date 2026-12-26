#ifndef SHELF_LYRICS_VIEW_H
#define SHELF_LYRICS_VIEW_H

#include "lvgl.h"
#include "shelf_lyrics.h"

#include <stdbool.h>
#include <stdint.h>

typedef struct shelf_lyrics_view shelf_lyrics_view_t;

typedef void (*shelf_lyrics_seek_cb_t)(void * user, uint64_t time_ms);

/* Creates a scrollable, multi-line, multi-language lyrics view inside `parent`
 * with smooth highlight enlargement, elastic overshoot auto-scroll, tap-to-seek,
 * and 3-second non-linear inertia auto-return after manual browsing. */
shelf_lyrics_view_t * shelf_lyrics_view_create(lv_obj_t * parent,
                                               int x, int y, int w, int h,
                                               shelf_lyrics_seek_cb_t on_seek,
                                               void * on_seek_user);

void shelf_lyrics_view_destroy(shelf_lyrics_view_t * v);
lv_obj_t * shelf_lyrics_view_obj(shelf_lyrics_view_t * v);

void shelf_lyrics_view_set_geometry(shelf_lyrics_view_t * v, int x, int y, int w, int h);
void shelf_lyrics_view_set_style(shelf_lyrics_view_t * v,
                                 lv_color_t active_color,
                                 lv_color_t normal_color,
                                 lv_text_align_t align,
                                 bool large_mode);

/* Bind a new lyrics object (rebuilds when `key` changes; incrementally appends
 * new lines when `key` matches and `lyrics->count` grew — ideal for BT lyrics). */
void shelf_lyrics_view_set_lyrics(shelf_lyrics_view_t * v,
                                  const shelf_lyrics_t * lyrics,
                                  const char * key,
                                  const char * empty_msg);

/* Update active line highlight & elastic scroll based on playback position. */
void shelf_lyrics_view_update_pos(shelf_lyrics_view_t * v,
                                  const shelf_lyrics_t * lyrics,
                                  uint64_t pos_ms,
                                  bool animate);

/* Immediately jump/re-center onto current active line (e.g. when opening lyrics view). */
void shelf_lyrics_view_recenter(shelf_lyrics_view_t * v, bool animate);

/* Returns true while user is manually dragging/browsing lyrics. */
bool shelf_lyrics_view_is_browsing(const shelf_lyrics_view_t * v);

/* Shared font resolver for Settings > Personalize > Lyrics live preview. */
void shelf_lyrics_view_pick_fonts(int size_level, bool large_mode, bool sub_smaller,
                                  lv_font_t ** out_pri_active,
                                  lv_font_t ** out_pri_inactive,
                                  lv_font_t ** out_sub_active,
                                  lv_font_t ** out_sub_inactive);

#endif
