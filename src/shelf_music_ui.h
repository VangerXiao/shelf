#ifndef SHELF_MUSIC_UI_H
#define SHELF_MUSIC_UI_H

#include "shelf.h"

/* Builds the music app inside an app view (created by shelf_ui.c). */
void shelf_music_ui_build(lv_obj_t * parent, const shelf_app_t * app);
void shelf_music_ui_update(void);
void shelf_music_ui_reset(void);
void shelf_music_ui_bt_lyrics_bg_tick(void);
void shelf_music_ui_request_open_wps(void);
void shelf_music_ui_request_open_artist(const char * artist);
void shelf_music_ui_request_open_album(const char * album, const char * artist);

/* Decoupled system-level Now Playing (WPS) overlay: mounts directly over any
 * foreground app (NetEase, future 3rd-party Mini-Apps, etc.) without launching
 * Music App, and dismisses cleanly back to the exact caller state on Back. */
void shelf_wps_overlay_open(lv_obj_t * host_parent);
void shelf_wps_overlay_tick(void);
bool shelf_wps_overlay_is_open(void);
void shelf_wps_overlay_destroy(void);

#ifdef HOST_PREVIEW
void shelf_music_ui_preview_scroll(int y);
void shelf_music_ui_preview_home_scroll(int y);
void shelf_music_ui_preview_style(int style);
void shelf_music_ui_preview_list(void);
void shelf_music_ui_preview_wps(void);
void shelf_music_ui_preview_wps_lyrics(void);
void shelf_music_ui_preview_wps_layout(int layout);
void shelf_music_ui_preview_queue(void);
void shelf_music_ui_preview_search(const char * query, bool show_hist);
void shelf_music_ui_preview_artist_detail(void);
void shelf_music_ui_preview_album_detail(void);
void shelf_music_ui_preview_action_sheet(bool single_song);
#endif

#endif
