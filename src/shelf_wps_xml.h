#ifndef SHELF_WPS_XML_H
#define SHELF_WPS_XML_H

#include <stdbool.h>
#include <stdint.h>

#include "lvgl.h"
#include "shelf_lyrics.h"

typedef struct shelf_wps_xml shelf_wps_xml_t;

typedef struct {
    void (*cover_clicked)(void * user);
    void (*play)(void * user);
    void (*prev)(void * user);
    void (*next)(void * user);
    void (*seek)(void * user, uint64_t ms);
    void (*order)(void * user);
    void (*favorite)(void * user);
    void (*more)(void * user);
    void (*dismiss)(void * user);
    void * user;
} shelf_wps_xml_ops_t;

typedef struct {
    const char * title;
    const char * artist;
    const char * album;
    const char * format;
    const char * mode;
    const char * quality_label;
    uint32_t quality_color;
    uint32_t quality_light_fg;
    uint32_t quality_light_bg;
    uint32_t quality_light_bd;
    bool quality_filled;
    bool favorite;
    bool have_track;
    bool playing;
    uint64_t position_ms;
    uint64_t duration_ms;
    int track_no;
    int total;
    const shelf_lyrics_t * lyrics;
    const char * lyrics_key;
    const char * cover_path;
    const char * cover_id;
    const lv_image_dsc_t * cover_dsc;
    bool cover_pixels;
    bool cover_valid;
} shelf_wps_xml_state_t;

void shelf_wps_xml_init(void);
int shelf_wps_xml_scan(void);
int shelf_wps_xml_count(void);
const char * shelf_wps_xml_layout_path(int index);
const char * shelf_wps_xml_layout_title(int index);
const char * shelf_wps_xml_layout_preview(int index);
const char * shelf_wps_xml_find_title(const char * xml_path);
const char * shelf_wps_xml_find_preview(const char * xml_path);
const char * shelf_wps_xml_selected(void);
void shelf_wps_xml_select(const char * path);

shelf_wps_xml_t * shelf_wps_xml_create(lv_obj_t * parent, const char * path,
                                       const shelf_wps_xml_ops_t * ops);
void shelf_wps_xml_destroy(shelf_wps_xml_t * xml);
lv_obj_t * shelf_wps_xml_root(shelf_wps_xml_t * xml);
void shelf_wps_xml_update(shelf_wps_xml_t * xml, const shelf_wps_xml_state_t * state);
void shelf_wps_xml_set_mode(shelf_wps_xml_t * xml, const char * mode);
void shelf_wps_xml_set_favorite(shelf_wps_xml_t * xml, bool favorite);
void shelf_wps_xml_set_lyrics(shelf_wps_xml_t * xml, bool open, bool animate);
bool shelf_wps_xml_lyrics_enabled(shelf_wps_xml_t * xml);

/* Shared fast Gaussian-blurred 480x800 RGB565 backdrop generators (Bayer-dithered). */
bool shelf_wps_make_blur_backdrop(const lv_image_dsc_t * src_dsc, uint16_t * out_480x800);
bool shelf_wps_make_aurora_backdrop(uint16_t * out_480x800);
bool shelf_wps_make_green_aurora_backdrop(uint16_t * out_480x800);
bool shelf_wps_make_ambient_backdrop(uint16_t * out_480x800);

#endif
