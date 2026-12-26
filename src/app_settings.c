#define _GNU_SOURCE
#include "shelf_light.h"
#include "shelf_app_api.h"
#include "shelf_audio.h"
#include "shelf_audioc.h"
#include "shelf_airplay.h"
#include "shelf_dlna.h"
#include "shelf_artist.h"
#include "shelf_database.h"
#include "shelf_ui_config.h"
#include "shelf_bt.h"
#include "shelf_cover.h"
#include "shelf_eq_ui.h"
#include "shelf_fx_ui.h"
#include "shelf_ime.h"
#include "shelf_lockscreen.h"
#include "shelf_keys.h"
#include "shelf_music_style.h"
#include "shelf_otg.h"
#include "shelf_wifi.h"
#include "shelf_wps.h"
#include "shelf_wps_xml.h"
#include "shelf_icon.h"
#include "misc/cache/instance/lv_image_cache.h"

#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>

enum {
    PAGE_ROOT = 0,
    PAGE_EQ,
    PAGE_PEQ,
    PAGE_MSEB,
    PAGE_FX_FADE,
    PAGE_FX_CF,
    PAGE_FX_WIDTH,
    PAGE_FX_HAAS,
    PAGE_FX_BASS,
    PAGE_FX_ANTI,
    PAGE_AUDIO,
    PAGE_PLAY,
    PAGE_ARTIST,
    PAGE_MUSIC_UI,
    PAGE_WPS,
    PAGE_WPS_XML,
    PAGE_KEYS,
    PAGE_WIFI,
    PAGE_BT,
    PAGE_BT_CODEC,
    PAGE_OTG,
    PAGE_RECEIVERS,
    PAGE_LOCK,
    PAGE_EQ_MENU,
    PAGE_FX_MENU,
    PAGE_AUDIO_MENU,
    PAGE_DATABASE,
    PAGE_DEVELOPER,
    PAGE_UI_TRANSITION,
    PAGE_GROUP_AUDIO,
    PAGE_GROUP_MUSIC,
    PAGE_GROUP_CONNECT,
    PAGE_GROUP_SYSTEM,
};

static const char * const g_rgain_keys[] = {"off", "track", "album"};
static const char * const g_rgain_titles[] = {"关闭", "按单曲增益", "按专辑增益"};
static const char * const g_rgain_subs[] = {
    "不调整音量，保持文件原始电平",
    "使用每首曲目的 ReplayGain 音轨增益",
    "使用 ReplayGain 专辑增益（整张专辑电平一致）",
};
static const char * const g_output_keys[] = {"internal", "usb_dac", "bluetooth"};
static const char * const g_output_titles[] = {"内置音频", "外接 USB DAC", "蓝牙耳机"};

static lv_obj_t * g_root;
static lv_obj_t * g_volume_slider;
static lv_obj_t * g_volume_value;
static lv_obj_t * g_rgain_rows[3];
static lv_obj_t * g_rgain_marks[3];
static lv_obj_t * g_output_rows[3];
static lv_obj_t * g_output_marks[3];
static lv_obj_t * g_output_subs[3];
static lv_obj_t * g_artist_rows[2];
static lv_obj_t * g_artist_marks[2];
static lv_obj_t * g_artist_pills[10];
static lv_obj_t * g_style_rows[3];
static lv_obj_t * g_style_marks[3];
static lv_obj_t * g_wps_rows[SHELF_WPS_COUNT];
static lv_obj_t * g_wps_marks[SHELF_WPS_COUNT];
static lv_obj_t * g_wps_xml_rows[48];
static lv_obj_t * g_wps_xml_marks[48];
static lv_obj_t * g_key_rows[SHELF_KEY_COUNT][3];
static lv_obj_t * g_key_action_labels[SHELF_KEY_COUNT][3];
static lv_obj_t * g_search_ta;
static lv_obj_t * g_search_results;
static lv_obj_t * g_root_groups;
static lv_obj_t * g_set_scroll;
static const unsigned g_artist_pill_bits[10] = {
    SHELF_ARTIST_SEP_SEMICOLON, SHELF_ARTIST_SEP_SLASH, SHELF_ARTIST_SEP_AMPERSAND,
    SHELF_ARTIST_SEP_COMMA, SHELF_ARTIST_SEP_FEAT, SHELF_ARTIST_SEP_VS,
    SHELF_ARTIST_SEP_X, SHELF_ARTIST_SEP_PLUS, SHELF_ARTIST_SEP_WITH,
    SHELF_ARTIST_SEP_AND,
};
static const char * const g_artist_pill_labels[10] = {
    "；", "/", "&", "，、", "feat.", "vs.", "x", "+", "with", "and",
};
static uint32_t g_last_refresh;
static int g_page = PAGE_ROOT;
static int g_pending_page = -1;
static int g_nav_stack[16];
static int g_nav_sp;
static bool g_nav_reverse;
static int g_initial_page = -1;

static lv_obj_t * g_db_switches[4];
static lv_obj_t * g_db_knobs[4];
static lv_obj_t * g_db_sep_box;
static lv_obj_t * g_db_sep_chips[10];
static lv_obj_t * g_db_scroll;
static lv_obj_t * g_settings_title;
static lv_obj_t * g_settings_search_icon;
static lv_obj_t * g_page_title;
static lv_obj_t * g_page_snap_img;
static lv_draw_buf_t * g_page_snap_buf;
static lv_image_dsc_t * g_page_snap_dsc;
static lv_obj_t * g_transition_rows[3];
static lv_obj_t * g_transition_marks[3];
static int g_settings_collapse = -1;
static bool g_db_sep_open;
#define DB_SEP_HEIGHT 152

static void build_root_page(void);
static bool is_group_page(int page);
static void build_eq_page(void);
static void build_peq_page(void);
static void build_mseb_page(void);
static void build_fx_effect_page(int id);
static void build_audio_page(void);
static void build_play_page(void);
static void build_artist_page(void);
static void build_music_ui_page(void);
static void build_wps_page(void);
static void build_wps_xml_page(void);
static void build_keys_page(void);
static void build_wifi_page(void);
static void build_bt_page(void);
static void build_bt_codec_page(void);
static void build_otg_page(void);
static void build_receivers_page(void);
static void build_lock_page(void);
static void build_eq_menu_page(void);
static void build_fx_menu_page(void);
static void build_audio_menu_page(void);
static void build_database_page(void);
static void build_developer_page(void);
static void build_ui_transition_page(void);
static void build_group_page(int group_index);

static lv_obj_t * g_wifi_toggle_lbl;
static lv_obj_t * g_wifi_status_lbl;
static lv_obj_t * g_wifi_hint_lbl;
static lv_obj_t * g_wifi_list;
static lv_obj_t * g_wifi_modal;
static lv_obj_t * g_wifi_modal_input;
static char g_wifi_pending_ssid[33];
static uint32_t g_wifi_sig;
static shelf_wifi_state_t g_wifi_ui;

static lv_obj_t * g_bt_toggle_lbl;
static lv_obj_t * g_bt_dac_lbl;
static lv_obj_t * g_bt_transmit_lbl;
static lv_obj_t * g_bt_transmit_sub;
static lv_obj_t * g_bt_status_lbl;
static lv_obj_t * g_bt_hint_lbl;
static lv_obj_t * g_bt_list;
static lv_obj_t * g_bt_now_card;
static lv_obj_t * g_bt_now_source;
static lv_obj_t * g_bt_now_title;
static lv_obj_t * g_bt_now_sub;
static lv_obj_t * g_bt_now_play_lbl;
static lv_obj_t * g_bt_art_img;
static lv_obj_t * g_bt_art_ph;
static lv_obj_t * g_bt_scan_btn;
static uint16_t g_bt_art_pixels[92 * 92];
static lv_image_dsc_t g_bt_art_dsc;
static char g_bt_art_shown[180];
static bool g_bt_now_shown;
static uint32_t g_bt_sig;
static shelf_bt_state_t g_bt_ui;

static lv_obj_t * g_otg_toggle_lbl;
static lv_obj_t * g_otg_status_lbl;
static lv_obj_t * g_otg_list;
static uint32_t g_otg_sig;
static shelf_otg_state_t g_otg_ui;

static lv_obj_t * g_lock_toggle_lbl;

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

static void page_fade_exec(void * var, int32_t value)
{
    lv_obj_set_style_opa((lv_obj_t *) var, (lv_opa_t) value, 0);
}

/* Material-style fade-through for local Settings page changes. */
static void page_fade_in(void)
{
    lv_anim_delete(g_root, page_fade_exec);
    lv_obj_set_style_opa(g_root, LV_OPA_TRANSP, 0);
    lv_anim_t a;
    lv_anim_init(&a);
    lv_anim_set_var(&a, g_root);
    lv_anim_set_values(&a, LV_OPA_TRANSP, LV_OPA_COVER);
    lv_anim_set_duration(&a, 200);
    lv_anim_set_path_cb(&a, lv_anim_path_ease_out);
    lv_anim_set_exec_cb(&a, page_fade_exec);
    lv_anim_start(&a);
}

static void page_snapshot_clear(void)
{
    if (g_page_snap_img) {
        lv_obj_delete(g_page_snap_img);
        g_page_snap_img = NULL;
    }
    if (g_page_snap_dsc) {
        lv_image_cache_drop(g_page_snap_dsc);
        free(g_page_snap_dsc);
        g_page_snap_dsc = NULL;
    }
    if (g_page_snap_buf) {
        lv_draw_buf_destroy(g_page_snap_buf);
        g_page_snap_buf = NULL;
    }
}

static bool page_snapshot_begin(void)
{
    page_snapshot_clear();
    if (shelf_ui_transition_style() != SHELF_UI_TRANSITION_HORIZONTAL_SMOOTH ||
        !g_root)
        return false;
    lv_obj_set_x(g_root, 0);
    lv_obj_set_y(g_root, 0);
    lv_obj_set_style_bg_color(g_root, lv_color_white(), 0);
    lv_obj_set_style_bg_opa(g_root, LV_OPA_COVER, 0);
    lv_draw_buf_t * buf = lv_snapshot_take(g_root, LV_COLOR_FORMAT_RGB565);
    lv_obj_set_style_bg_opa(g_root, LV_OPA_TRANSP, 0);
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
    lv_obj_t * parent = lv_obj_get_parent(g_root);
    lv_obj_t * img = lv_image_create(parent);
    lv_obj_clear_flag(img, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_pos(img, 0, 0);
    lv_obj_set_size(img, buf->header.w, buf->header.h);
    lv_image_set_src(img, dsc);
    g_page_snap_img = img;
    g_page_snap_buf = buf;
    g_page_snap_dsc = dsc;
    return true;
}

static void page_snap_x_exec(void * var, int32_t value)
{
    lv_obj_set_x((lv_obj_t *) var, value);
}

static void page_scroll_exec(void * var, int32_t value)
{
    lv_obj_set_y((lv_obj_t *) var, value);
}

static void page_hscroll_exec(void * var, int32_t value)
{
    lv_obj_set_x((lv_obj_t *) var, value);
}

static void page_title_scroll_exec(void * var, int32_t value)
{
    lv_obj_set_style_translate_y((lv_obj_t *) var, value, 0);
}

static void page_title_hscroll_exec(void * var, int32_t value)
{
    lv_obj_set_style_translate_x((lv_obj_t *) var, value, 0);
}

static void page_scroll_done(lv_anim_t * a)
{
    (void) a;
    lv_obj_set_x(g_root, 0);
    lv_obj_set_y(g_root, 0);
    if (g_page_title) {
        lv_obj_set_style_translate_x(g_page_title, 0, 0);
        lv_obj_set_style_translate_y(g_page_title, 0, 0);
    }
    page_snapshot_clear();
}

static void page_scroll_in(void)
{
    lv_anim_delete(g_root, page_scroll_exec);
    lv_anim_delete(g_root, page_hscroll_exec);
    lv_obj_set_style_opa(g_root, LV_OPA_COVER, 0);
    lv_obj_set_x(g_root, 0);
    lv_obj_set_y(g_root, 0);
    if (g_page_title) {
        lv_anim_delete(g_page_title, page_title_scroll_exec);
        lv_anim_delete(g_page_title, page_title_hscroll_exec);
        lv_obj_set_style_translate_x(g_page_title, 0, 0);
        lv_obj_set_style_translate_y(g_page_title, 0, 0);
    }

    if (shelf_ui_transition_style() == SHELF_UI_TRANSITION_HORIZONTAL_SMOOTH &&
        g_page_snap_img) {
        int dir = g_nav_reverse ? -1 : 1;
        int title_extra = -dir * 36;
        lv_obj_set_x(g_root, dir * SHELF_W);
        lv_obj_set_x(g_page_snap_img, 0);
        lv_anim_t old;
        lv_anim_init(&old);
        lv_anim_set_var(&old, g_page_snap_img);
        lv_anim_set_values(&old, 0, -dir * SHELF_W);
        lv_anim_set_duration(&old, 340);
        lv_anim_set_path_cb(&old, lv_anim_path_ease_in_out);
        lv_anim_set_exec_cb(&old, page_snap_x_exec);
        lv_anim_start(&old);
        lv_anim_t a;
        lv_anim_init(&a);
        lv_anim_set_var(&a, g_root);
        lv_anim_set_values(&a, dir * SHELF_W, 0);
        lv_anim_set_duration(&a, 340);
        lv_anim_set_path_cb(&a, lv_anim_path_ease_in_out);
        lv_anim_set_exec_cb(&a, page_hscroll_exec);
        lv_anim_set_completed_cb(&a, page_scroll_done);
        lv_anim_start(&a);
        if (g_page_title) {
            lv_obj_set_style_translate_x(g_page_title, title_extra, 0);
            lv_anim_t t;
            lv_anim_init(&t);
            lv_anim_set_var(&t, g_page_title);
            lv_anim_set_values(&t, title_extra, 0);
            lv_anim_set_duration(&t, 340);
            lv_anim_set_path_cb(&t, lv_anim_path_ease_in_out);
            lv_anim_set_exec_cb(&t, page_title_hscroll_exec);
            lv_anim_start(&t);
        }
    } else if (shelf_ui_transition_style() == SHELF_UI_TRANSITION_VERTICAL) {
        lv_obj_set_y(g_root, 64);
        lv_anim_t a;
        lv_anim_init(&a);
        lv_anim_set_var(&a, g_root);
        lv_anim_set_values(&a, 64, 0);
        lv_anim_set_duration(&a, 280);
        lv_anim_set_path_cb(&a, lv_anim_path_ease_out);
        lv_anim_set_exec_cb(&a, page_scroll_exec);
        lv_anim_set_completed_cb(&a, page_scroll_done);
        lv_anim_start(&a);
        if (g_page_title) {
            lv_obj_set_style_translate_y(g_page_title, -28, 0);
            lv_anim_t t;
            lv_anim_init(&t);
            lv_anim_set_var(&t, g_page_title);
            lv_anim_set_values(&t, -28, 0);
            lv_anim_set_duration(&t, 280);
            lv_anim_set_path_cb(&t, lv_anim_path_ease_out);
            lv_anim_set_exec_cb(&t, page_title_scroll_exec);
            lv_anim_start(&t);
        }
    } else {
        lv_obj_set_x(g_root, 64);
        lv_anim_t a;
        lv_anim_init(&a);
        lv_anim_set_var(&a, g_root);
        lv_anim_set_values(&a, 64, 0);
        lv_anim_set_duration(&a, 280);
        lv_anim_set_path_cb(&a, lv_anim_path_ease_out);
        lv_anim_set_exec_cb(&a, page_hscroll_exec);
        lv_anim_set_completed_cb(&a, page_scroll_done);
        lv_anim_start(&a);
        if (g_page_title) {
            lv_obj_set_style_translate_x(g_page_title, -28, 0);
            lv_anim_t t;
            lv_anim_init(&t);
            lv_anim_set_var(&t, g_page_title);
            lv_anim_set_values(&t, -28, 0);
            lv_anim_set_duration(&t, 280);
            lv_anim_set_path_cb(&t, lv_anim_path_ease_out);
            lv_anim_set_exec_cb(&t, page_title_hscroll_exec);
            lv_anim_start(&t);
        }
    }
}

static void switch_page_async(void * user_data)
{
    (void) user_data;
    if (!g_root || g_pending_page < 0) return;
    int page = g_pending_page;
    g_pending_page = -1;
    if (page == g_page) return;

    g_page = page;
    shelf_eq_ui_reset();
    shelf_fx_ui_reset();
    lv_anim_delete(g_root, page_scroll_exec);
    lv_anim_delete(g_root, page_hscroll_exec);
    if (g_page_title) {
        lv_anim_delete(g_page_title, page_title_scroll_exec);
        lv_anim_delete(g_page_title, page_title_hscroll_exec);
    }
    page_snapshot_begin();
    lv_obj_clean(g_root);
    g_volume_slider = NULL;
    g_volume_value = NULL;
    for (int i = 0; i < 3; i++) {
        g_rgain_rows[i] = NULL;
        g_rgain_marks[i] = NULL;
    }
    for (int i = 0; i < 3; i++) {
        g_output_rows[i] = NULL;
        g_output_marks[i] = NULL;
        g_output_subs[i] = NULL;
    }
    for (int i = 0; i < 2; i++) {
        g_artist_rows[i] = NULL;
        g_artist_marks[i] = NULL;
    }
    for (int i = 0; i < 3; i++) {
        g_style_rows[i] = NULL;
        g_style_marks[i] = NULL;
    }
    for (int i = 0; i < SHELF_WPS_COUNT; i++) {
        g_wps_rows[i] = NULL;
        g_wps_marks[i] = NULL;
    }
    for (int k = 0; k < SHELF_KEY_COUNT; k++)
        for (int j = 0; j < 3; j++) {
            g_key_rows[k][j] = NULL;
            g_key_action_labels[k][j] = NULL;
        }
    g_search_ta = NULL;
    g_search_results = NULL;
    g_root_groups = NULL;
    g_wifi_toggle_lbl = NULL;
    g_wifi_status_lbl = NULL;
    g_wifi_hint_lbl = NULL;
    g_wifi_list = NULL;
    g_wifi_modal = NULL;
    g_wifi_modal_input = NULL;
    g_bt_toggle_lbl = NULL;
    g_bt_dac_lbl = NULL;
    g_bt_transmit_lbl = NULL;
    g_bt_transmit_sub = NULL;
    g_bt_status_lbl = NULL;
    g_bt_hint_lbl = NULL;
    g_bt_list = NULL;
    g_bt_now_card = NULL;
    g_bt_now_source = NULL;
    g_bt_now_title = NULL;
    g_bt_now_sub = NULL;
    g_bt_now_play_lbl = NULL;
    g_bt_art_img = NULL;
    g_bt_art_ph = NULL;
    g_bt_scan_btn = NULL;
    g_bt_now_shown = false;
    g_bt_art_shown[0] = '\0';
    g_otg_toggle_lbl = NULL;
    g_otg_status_lbl = NULL;
    g_otg_list = NULL;
    g_lock_toggle_lbl = NULL;
    g_wifi_sig = 0;
    g_bt_sig = 0;
    g_otg_sig = 0;
    for (int i = 0; i < 10; i++) {
        g_artist_pills[i] = NULL;
        g_db_sep_chips[i] = NULL;
    }
    memset(g_db_switches, 0, sizeof(g_db_switches));
    memset(g_db_knobs, 0, sizeof(g_db_knobs));
    g_db_sep_box = NULL;
    g_db_scroll = NULL;
    g_page_title = NULL;
    g_set_scroll = NULL;
    g_last_refresh = lv_tick_get();

    if (g_page == PAGE_EQ) build_eq_page();
    else if (g_page == PAGE_PEQ) build_peq_page();
    else if (g_page == PAGE_MSEB) build_mseb_page();
    else if (g_page >= PAGE_FX_FADE && g_page <= PAGE_FX_ANTI)
        build_fx_effect_page(g_page - PAGE_FX_FADE);
    else if (g_page == PAGE_AUDIO) build_audio_page();
    else if (g_page == PAGE_PLAY) build_play_page();
    else if (g_page == PAGE_ARTIST) build_artist_page();
    else if (g_page == PAGE_MUSIC_UI) build_music_ui_page();
    else if (g_page == PAGE_WPS) build_wps_page();
    else if (g_page == PAGE_WPS_XML) build_wps_xml_page();
    else if (g_page == PAGE_KEYS) build_keys_page();
    else if (g_page == PAGE_WIFI) build_wifi_page();
    else if (g_page == PAGE_BT) build_bt_page();
    else if (g_page == PAGE_BT_CODEC) build_bt_codec_page();
    else if (g_page == PAGE_OTG) build_otg_page();
    else if (g_page == PAGE_RECEIVERS) build_receivers_page();
    else if (g_page == PAGE_LOCK) build_lock_page();
    else if (g_page == PAGE_EQ_MENU) build_eq_menu_page();
    else if (g_page == PAGE_FX_MENU) build_fx_menu_page();
    else if (g_page == PAGE_AUDIO_MENU) build_audio_menu_page();
    else if (g_page == PAGE_DATABASE) build_database_page();
    else if (g_page == PAGE_DEVELOPER) build_developer_page();
    else if (g_page == PAGE_UI_TRANSITION) build_ui_transition_page();
    else if (is_group_page(g_page)) build_group_page(g_page - PAGE_GROUP_AUDIO);
    else build_root_page();
    page_scroll_in();
}

static void request_page(int page)
{
    if (!g_root || page == g_page) return;
    g_pending_page = page;
    lv_async_call(switch_page_async, NULL);
}

static bool is_group_page(int page)
{
    return page >= PAGE_GROUP_AUDIO && page <= PAGE_GROUP_SYSTEM;
}

static void nav_push(int page)
{
    if (g_nav_sp < (int) (sizeof(g_nav_stack) / sizeof(g_nav_stack[0])))
        g_nav_stack[g_nav_sp++] = page;
}

static int nav_pop(void)
{
    if (g_nav_sp > 0) return g_nav_stack[--g_nav_sp];
    return PAGE_ROOT;
}

static void back_cb(lv_event_t * e)
{
    (void) e;
    g_nav_reverse = true;
    int target = nav_pop();
    shelf_log("settings: back %d -> %d", g_page, target);
    request_page(target);
}

static void row_cb(lv_event_t * e)
{
    lv_event_stop_bubbling(e);
    int page = (int) (intptr_t) lv_event_get_user_data(e);
    nav_push(g_page);
    g_nav_reverse = false;
    shelf_log("settings: row %d -> %d", g_page, page);
    request_page(page);
}

static void group_row_cb(lv_event_t * e)
{
    lv_event_stop_bubbling(e);
    int group = (int) (intptr_t) lv_event_get_user_data(e);
    nav_push(g_page);
    g_nav_reverse = false;
    request_page(PAGE_GROUP_AUDIO + group);
}

static void volume_changed_cb(lv_event_t * e)
{
    (void) e;
    if (!g_volume_slider || !g_volume_value) return;
    int v = (int) lv_slider_get_value(g_volume_slider);
    char text[16];
    snprintf(text, sizeof(text), "%d%%", v);
    lv_label_set_text(g_volume_value, text);
    shelf_audioc_command("set_volume %d", v);
}

static void audio_output_refresh(void)
{
    shelf_audioc_state_t st;
    bool ok = shelf_audioc_read_state(&st);
    int sel = 0;
    if (ok) {
        if (strcmp(st.output, "usb_dac") == 0) sel = 1;
        else if (strcmp(st.output, "bluetooth") == 0) sel = 2;
    }
    for (int i = 0; i < 3; i++) {
        if (g_output_rows[i])
            lv_obj_set_style_bg_opa(g_output_rows[i],
                                    ok && i == sel ? 20 : 8, 0);
        if (g_output_marks[i])
            lv_obj_set_style_text_opa(g_output_marks[i],
                                      ok && i == sel ? LV_OPA_COVER : LV_OPA_TRANSP, 0);
    }
    if (g_output_subs[1]) {
        char text[80];
        if (!ok || !st.usb_dac)
            snprintf(text, sizeof(text), "未检测到 USB DAC");
        else if (st.usb_dac_name[0])
            snprintf(text, sizeof(text), "%s", st.usb_dac_name);
        else
            snprintf(text, sizeof(text), "已连接");
        lv_label_set_text(g_output_subs[1], text);
        lv_obj_set_style_text_color(g_output_subs[1],
                                    lv_color_hex(st.usb_dac ? LIGHT_MUTED : 0x6B7385), 0);
    }
    if (g_output_subs[2]) {
        shelf_bt_state_t bt;
        shelf_bt_get_state(&bt);
        char text[96];
        if (bt.dac_mode)
            snprintf(text, sizeof(text), "蓝牙 DAC 模式中");
        else if (bt.audio_connected)
            snprintf(text, sizeof(text), "%s", bt.conn_name[0] ? bt.conn_name : bt.conn_mac);
        else
            snprintf(text, sizeof(text), "未连接蓝牙音频（先在蓝牙页配对）");
        lv_label_set_text(g_output_subs[2], text);
    }
}

static void output_cb(lv_event_t * e)
{
    int idx = (int) (intptr_t) lv_event_get_user_data(e);
    if (idx < 0 || idx > 2) return;
    if (idx == 1) {
        shelf_audioc_state_t st;
        if (!shelf_audioc_read_state(&st) || !st.usb_dac) {
            audio_output_refresh();
            return;
        }
    }
    if (idx == 2) {
        shelf_bt_state_t bt;
        shelf_bt_get_state(&bt);
        if (!bt.audio_connected || bt.dac_mode) {
            audio_output_refresh();
            return;
        }
    }
    shelf_audioc_command("set_output %s", g_output_keys[idx]);
    audio_output_refresh();
}

static void build_output_row(int idx, int y)
{
    lv_obj_t * row = ui_obj(g_root, 20, y, 440, 78);
    lv_obj_add_flag(row, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(row, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_set_style_bg_color(row, lv_color_hex(LIGHT_PRIMARY), 0);
    lv_obj_set_style_bg_opa(row, 8, 0);
    lv_obj_set_style_radius(row, 20, 0);
    lv_obj_add_event_cb(row, output_cb, LV_EVENT_SHORT_CLICKED,
                        (void *) (intptr_t) idx);
    g_output_rows[idx] = row;

    lv_obj_t * title = lv_label_create(row);
    lv_label_set_text(title, g_output_titles[idx]);
    set_font(title, g_font_18 ? g_font_18 : g_font_14);
    lv_obj_set_style_text_color(title, lv_color_hex(LIGHT_INK), 0);
    lv_obj_set_pos(title, 22, 12);

    lv_obj_t * sub = lv_label_create(row);
    const char * sub_text = idx == 0 ? "耳机 / 线路输出" :
                            idx == 1 ? "未检测到 USB DAC" : "未连接蓝牙音频";
    lv_label_set_text(sub, sub_text);
    set_font(sub, g_font_12);
    lv_obj_set_style_text_color(sub, lv_color_hex(LIGHT_MUTED), 0);
    lv_label_set_long_mode(sub, LV_LABEL_LONG_MODE_DOTS);
    lv_obj_set_pos(sub, 22, 44);
    lv_obj_set_size(sub, 340, 18);
    g_output_subs[idx] = sub;

    lv_obj_t * mark = lv_label_create(row);
    lv_label_set_text(mark, "已选");
    set_font(mark, g_font_12);
    lv_obj_set_style_text_color(mark, lv_color_hex(LIGHT_PRIMARY), 0);
    lv_obj_set_pos(mark, 386, 30);
    g_output_marks[idx] = mark;
}

static void build_header(const char * title_text, const char * subtitle_text)
{
    lv_obj_t * b = ui_obj(g_root, 16, 40, 48, 48);
    lv_obj_add_flag(b, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(b, LV_OBJ_FLAG_GESTURE_BUBBLE);
    light_surface(b, LIGHT_SURFACE, 24);
    lv_obj_set_style_bg_color(b, lv_color_hex(LIGHT_SELECTED), LV_STATE_PRESSED);
    lv_obj_add_event_cb(b, back_cb, LV_EVENT_SHORT_CLICKED, NULL);
    light_icon(b, "arrow_back", 12, 12, 24);

    lv_obj_t * title = lv_label_create(g_root);
    lv_label_set_text(title, title_text);
    set_font(title, g_font_48 ? g_font_48 : g_font_30);
    lv_obj_set_style_text_color(title, lv_color_hex(LIGHT_INK), 0);
    lv_obj_set_pos(title, 84, 30);
    g_page_title = title;
    (void) subtitle_text;
}

static lv_obj_t * build_db_scroll_page(const char * title_text)
{
    lv_obj_t * sc = lv_obj_create(g_root);
    lv_obj_remove_style_all(sc);
    lv_obj_set_pos(sc, 0, 0);
    lv_obj_set_size(sc, SHELF_W, SHELF_H);
    lv_obj_set_style_bg_opa(sc, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(sc, 0, 0);
    lv_obj_set_style_pad_all(sc, 0, 0);
    lv_obj_add_flag(sc, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_clear_flag(sc, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_set_scroll_dir(sc, LV_DIR_VER);
    lv_obj_set_scrollbar_mode(sc, LV_SCROLLBAR_MODE_OFF);

    lv_obj_t * title = lv_label_create(sc);
    lv_label_set_text(title, title_text);
    set_font(title, g_font_48 ? g_font_48 : g_font_30);
    lv_obj_set_style_text_color(title, lv_color_hex(LIGHT_INK), 0);
    lv_obj_set_pos(title, 72, 78);
    g_page_title = title;

    lv_obj_t * back = ui_obj(g_root, 8, 84, 48, 48);
    lv_obj_add_flag(back, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(back, LV_OBJ_FLAG_GESTURE_BUBBLE);
    light_surface(back, LIGHT_SURFACE, 24);
    lv_obj_add_event_cb(back, back_cb, LV_EVENT_SHORT_CLICKED, NULL);
    light_icon(back, "arrow_back", 12, 12, 24);
    return sc;
}

static lv_obj_t * build_db_scroll_body(lv_obj_t * sc, int y, int height)
{
    lv_obj_t * body = ui_obj(sc, 0, y, SHELF_W, height);
    lv_obj_clear_flag(body, LV_OBJ_FLAG_CLICKABLE);
    return body;
}

#define SETTINGS_COLOR_AUDIO 0xB0781D
#define SETTINGS_COLOR_MUSIC 0x3D69D6
#define SETTINGS_COLOR_CONNECT 0x237E65
#define SETTINGS_COLOR_SYSTEM 0x6B7385
#define SETTINGS_COLOR_DB 0x6750A4

typedef struct {
    uint32_t color;
    const char * icon;
    const char * title;
    const char * value;
    int page;
    const char * keywords;
} setting_item_t;

static const setting_item_t g_setting_items[] = {
    {SETTINGS_COLOR_AUDIO, "graphic_eq", "音效", "", PAGE_EQ, "均衡器 equalizer audio"},
    {SETTINGS_COLOR_AUDIO, "tune", "参数均衡", "10 段 PEQ", PAGE_PEQ, "peq equalizer 十段"},
    {SETTINGS_COLOR_AUDIO, "waves", "MSEB", "10 项音色", PAGE_MSEB, "音色 低音 人声"},
    {SETTINGS_COLOR_AUDIO, "surround_sound", "音质增强", "声场/低音", PAGE_FX_MENU, "交叉馈送 哈斯 低音 抗疲劳 淡入淡出"},
    {SETTINGS_COLOR_AUDIO, "speaker", "音频输出", "内置音频", PAGE_AUDIO, "音量 输出 usb dac 扬声器"},
    {SETTINGS_COLOR_MUSIC, "balance", "播放", "ReplayGain", PAGE_PLAY, "音量平衡 replaygain"},
    {SETTINGS_COLOR_MUSIC, "groups", "歌手", "已选", PAGE_ARTIST, "艺术家 拆分 分隔符"},
    {SETTINGS_COLOR_MUSIC, "palette", "音乐界面", "苹果风格", PAGE_MUSIC_UI, "欢迎页 风格 外观"},
    {SETTINGS_COLOR_MUSIC, "queue_music", "播放界面", "经典封面", PAGE_WPS, "wps 封面 歌词 播放器 布局"},
    {SETTINGS_COLOR_SYSTEM, "keyboard", "按键设置", "物理按键", PAGE_KEYS, "按键 手势 电源 音量 双击 长按"},
    {SETTINGS_COLOR_CONNECT, "wifi", "无线网络", "WiFi", PAGE_WIFI, "wifi 无线 网络 wlan 热点 密码"},
    {SETTINGS_COLOR_CONNECT, "bluetooth", "蓝牙", "蓝牙 / DAC", PAGE_BT, "bt 蓝牙 耳机 音箱 dac 配对"},
    {SETTINGS_COLOR_CONNECT, "usb", "USB OTG", "外接存储", PAGE_OTG, "otg usb u盘 移动硬盘 外接 存储"},
    {SETTINGS_COLOR_SYSTEM, "lock", "锁屏", "上滑解锁", PAGE_LOCK, "锁屏 解锁 息屏 电源键 时钟"},
    {SETTINGS_COLOR_DB, "graphic_eq", "均衡器", "均衡器 / PEQ", PAGE_EQ_MENU, "均衡器 equalizer peq 参数均衡"},
    {SETTINGS_COLOR_DB, "surround_sound", "音质增强", "交叉馈送 / 声场", PAGE_FX_MENU, "交叉馈送 立体声宽度 哈斯环绕 感知型低音增强 声学抗疲劳"},
    {SETTINGS_COLOR_DB, "speaker", "音频设置", "音频输出", PAGE_AUDIO_MENU, "音频设置 音频输出 音量"},
    {SETTINGS_COLOR_DB, "database", "数据库", "排序 / 搜索 / 分词", PAGE_DATABASE, "数据库 排序 搜索 分词 拼音"},
    {SETTINGS_COLOR_SYSTEM, "settings", "开发者选项", "", PAGE_DEVELOPER, "开发者 developer 调试 动画 过渡 选项"},
    {SETTINGS_COLOR_SYSTEM, "swap_horiz", "界面动画过渡", "", PAGE_UI_TRANSITION, "界面 动画 过渡 纵向 横向 页面"},
    {SETTINGS_COLOR_CONNECT, "cast", "接收服务", "AirPlay / DLNA", PAGE_RECEIVERS, "airplay dlna 接收 投送 投放 无线 音乐 推送"},
};
#define SETTING_ITEM_COUNT ((int) (sizeof(g_setting_items) / sizeof(g_setting_items[0])))

static void build_row(lv_obj_t * parent, int y, const setting_item_t * item, bool last);
static bool text_matches(const char * hay, const char * needle)
{
    if (!needle || !needle[0]) return true;
    if (!hay || !hay[0]) return false;
    char a[192], b[64];
    snprintf(a, sizeof(a), "%s", hay);
    snprintf(b, sizeof(b), "%s", needle);
    return strcasestr(a, b) != NULL;
}

static bool item_matches(const setting_item_t * it, const char * q)
{
    return text_matches(it->title, q) || text_matches(it->value, q) ||
           text_matches(it->keywords, q);
}

static void search_apply(void)
{
    if (!g_search_ta && !g_search_results) return;
    const char * q = g_search_ta ? lv_textarea_get_text(g_search_ta) : "";
    bool filtering = q && q[0];
    if (g_set_scroll) lv_obj_scroll_to_y(g_set_scroll, 0, LV_ANIM_OFF);
    if (g_root_groups) {
        if (filtering) lv_obj_add_flag(g_root_groups, LV_OBJ_FLAG_HIDDEN);
        else lv_obj_remove_flag(g_root_groups, LV_OBJ_FLAG_HIDDEN);
    }
    if (!g_search_results) return;
    lv_obj_clean(g_search_results);
    if (!filtering) {
        lv_obj_add_flag(g_search_results, LV_OBJ_FLAG_HIDDEN);
        return;
    }
    int shown = 0;
    for (int i = 0; i < SETTING_ITEM_COUNT; i++) {
        if (!item_matches(&g_setting_items[i], q)) continue;
        build_row(g_search_results, shown * 62, &g_setting_items[i], false);
        shown++;
    }
    if (shown == 0) {
        lv_obj_t * none = lv_label_create(g_search_results);
        lv_label_set_text(none, "没有匹配的设置项");
        set_font(none, g_font_14);
        lv_obj_set_style_text_color(none, lv_color_hex(LIGHT_MUTED), 0);
        lv_obj_set_pos(none, 24, 20);
        lv_obj_set_size(g_search_results, 448, 70);
    } else {
        lv_obj_set_height(g_search_results, shown * 62);
    }
    lv_obj_remove_flag(g_search_results, LV_OBJ_FLAG_HIDDEN);
}

static void search_changed_cb(lv_event_t * e)
{
    (void) e;
    search_apply();
}

static void build_row(lv_obj_t * parent, int y, const setting_item_t * item, bool last)
{
    lv_obj_t * row = ui_obj(parent, 0, y, 448, 62);
    lv_obj_add_flag(row, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(row, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_set_style_radius(row, 12, 0);
    lv_obj_set_style_bg_color(row, lv_color_hex(LIGHT_PRIMARY),
                              LV_PART_MAIN | LV_STATE_PRESSED);
    lv_obj_set_style_bg_opa(row, 14, LV_PART_MAIN | LV_STATE_PRESSED);
    lv_obj_add_event_cb(row, row_cb, LV_EVENT_SHORT_CLICKED,
                        (void *) (intptr_t) item->page);

    lv_obj_t * icon = ui_obj(row, 16, 11, 40, 40);
    lv_obj_clear_flag(icon, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_radius(icon, 20, 0);
    lv_obj_set_style_bg_color(icon, lv_color_hex(item->color), 0);
    lv_obj_set_style_bg_opa(icon, LV_OPA_COVER, 0);
    shelf_icon_create(icon, item->icon, 8, 8, 24);

    lv_obj_t * title = lv_label_create(row);
    lv_label_set_text(title, item->title);
    set_font(title, g_font_18 ? g_font_18 : g_font_14);
    lv_obj_set_style_text_color(title, lv_color_hex(LIGHT_INK), 0);
    lv_obj_set_pos(title, 78, 18);

    if (item->value && item->value[0]) {
        lv_obj_t * value = lv_label_create(row);
        lv_label_set_text(value, item->value);
        set_font(value, g_font_14);
        lv_obj_set_style_text_color(value, lv_color_hex(LIGHT_MUTED), 0);
        lv_obj_set_style_text_align(value, LV_TEXT_ALIGN_RIGHT, 0);
        lv_obj_set_pos(value, 230, 20);
        lv_obj_set_size(value, 160, 18);
    }

    lv_obj_t * chevron = light_icon(row, "chevron_right", 412, 19, 24);
    lv_obj_set_style_opa(chevron, 170, 0);

    if (!last) {
        lv_obj_t * line = ui_obj(row, 78, 61, 354, 1);
        lv_obj_clear_flag(line, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_set_style_bg_color(line, lv_color_hex(LIGHT_SELECTED), 0);
        lv_obj_set_style_bg_opa(line, LV_OPA_COVER, 0);
    }
}

static lv_obj_t * build_main_block(lv_obj_t * parent, int y, int rows)
{
    lv_obj_t * card = ui_obj(parent, 22, y, 436, rows * 84);
    lv_obj_set_style_bg_color(card, lv_color_hex(0xFAF9FC), 0);
    lv_obj_set_style_bg_opa(card, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(card, 24, 0);
    lv_obj_set_style_border_width(card, 0, 0);
    return card;
}

static void build_main_row(lv_obj_t * card, int y, const char * title,
                           const char * subtitle, const char * icon,
                           uint32_t color, int page, bool last)
{
    (void) subtitle;
    lv_obj_t * row = ui_obj(card, 0, y, 436, 84);
    lv_obj_add_flag(row, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(row, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_set_style_bg_color(row, lv_color_hex(LIGHT_SELECTED),
                              LV_PART_MAIN | LV_STATE_PRESSED);
    lv_obj_set_style_bg_opa(row, 120, LV_PART_MAIN | LV_STATE_PRESSED);
    lv_obj_add_event_cb(row, row_cb, LV_EVENT_SHORT_CLICKED,
                        (void *) (intptr_t) page);

    lv_obj_t * ic = ui_obj(row, 16, 18, 48, 48);
    lv_obj_clear_flag(ic, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_bg_color(ic, lv_color_hex(color), 0);
    lv_obj_set_style_bg_opa(ic, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(ic, 24, 0);
    shelf_icon_create(ic, icon, 12, 12, 24);

    lv_obj_t * t = lv_label_create(row);
    lv_label_set_text(t, title);
    set_font(t, g_font_18 ? g_font_18 : g_font_14);
    lv_obj_set_style_text_color(t, lv_color_hex(LIGHT_INK), 0);
    lv_obj_set_pos(t, 80, 30);

    lv_obj_t * chevron = light_icon(row, "chevron_right", 412, 30, 24);
    lv_obj_set_style_opa(chevron, 150, 0);
    if (!last) {
        lv_obj_t * line = ui_obj(row, 80, 83, 352, 1);
        lv_obj_clear_flag(line, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_set_style_bg_color(line, lv_color_hex(LIGHT_MUTED), 0);
        lv_obj_set_style_bg_opa(line, 26, 0);
    }
}

static const int g_group_audio[] = {0, 1, 2, 3, 4};
static const int g_group_music[] = {5, 6, 7, 8};
static const int g_group_connect[] = {10, 11, 12, 20};
static const int g_group_system[] = {9, 13};

typedef struct {
    const char * title;
    const char * subtitle;
    const char * icon;
    uint32_t color;
    const int * items;
    int count;
} setting_group_t;

static const setting_group_t g_setting_groups[] = {
    {"音频", "音效、均衡与输出", "headphones", SETTINGS_COLOR_AUDIO, g_group_audio, 5},
    {"音乐与界面", "播放、歌手与界面外观", "music_note", SETTINGS_COLOR_MUSIC, g_group_music, 4},
    {"连接", "无线网络、蓝牙、USB OTG 与接收服务", "devices", SETTINGS_COLOR_CONNECT, g_group_connect, 4},
    {"系统", "按键与锁屏", "settings", SETTINGS_COLOR_SYSTEM, g_group_system, 2},
};

#define SETTING_GROUP_COUNT ((int) (sizeof(g_setting_groups) / sizeof(g_setting_groups[0])))

static void build_group(lv_obj_t * parent, int y,
                        const int * indices, int count)
{
    lv_obj_t * card = ui_obj(parent, 16, y, 448, count * 62);
    lv_obj_set_style_bg_color(card, lv_color_hex(LIGHT_SURFACE), 0);
    lv_obj_set_style_bg_opa(card, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(card, 24, 0);
    lv_obj_set_style_border_width(card, 1, 0);
    lv_obj_set_style_border_color(card, lv_color_white(), 0);
    lv_obj_set_style_border_opa(card, 12, 0);
    for (int i = 0; i < count; i++)
        build_row(card, i * 62, &g_setting_items[indices[i]], i == count - 1);
}

static void build_group_card(lv_obj_t * parent, int y, int group_index)
{
    const setting_group_t * group = &g_setting_groups[group_index];
    lv_obj_t * card = ui_obj(parent, 16, y, 448, 84);
    lv_obj_add_flag(card, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(card, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_set_style_bg_color(card, lv_color_hex(LIGHT_SURFACE), 0);
    lv_obj_set_style_bg_opa(card, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(card, lv_color_hex(LIGHT_SELECTED),
                              LV_PART_MAIN | LV_STATE_PRESSED);
    lv_obj_set_style_radius(card, 24, 0);
    lv_obj_set_style_border_width(card, 1, 0);
    lv_obj_set_style_border_color(card, lv_color_white(), 0);
    lv_obj_set_style_border_opa(card, 12, 0);
    lv_obj_add_event_cb(card, group_row_cb, LV_EVENT_SHORT_CLICKED,
                        (void *) (intptr_t) group_index);

    lv_obj_t * icon = ui_obj(card, 16, 18, 48, 48);
    lv_obj_clear_flag(icon, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_bg_color(icon, lv_color_hex(group->color), 0);
    lv_obj_set_style_bg_opa(icon, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(icon, 24, 0);
    shelf_icon_create(icon, group->icon, 12, 12, 24);

    lv_obj_t * title = lv_label_create(card);
    lv_label_set_text(title, group->title);
    set_font(title, g_font_18);
    lv_obj_set_style_text_color(title, lv_color_hex(LIGHT_INK), 0);
    lv_obj_set_pos(title, 80, 16);

    lv_obj_t * subtitle = lv_label_create(card);
    lv_label_set_text(subtitle, group->subtitle);
    set_font(subtitle, g_font_12);
    lv_obj_set_style_text_color(subtitle, lv_color_hex(LIGHT_MUTED), 0);
    lv_label_set_long_mode(subtitle, LV_LABEL_LONG_MODE_DOTS);
    lv_obj_set_pos(subtitle, 80, 49);
    lv_obj_set_size(subtitle, 310, 18);

    lv_obj_t * chevron = light_icon(card, "chevron_right", 408, 30, 24);
    lv_obj_set_style_opa(chevron, 170, 0);
}

static lv_obj_t * build_root_section_label(lv_obj_t * parent, int y, const char * text)
{
    lv_obj_t * l = lv_label_create(parent);
    lv_label_set_text(l, text);
    set_font(l, g_font_14);
    lv_obj_set_style_text_color(l, lv_color_hex(LIGHT_MUTED), 0);
    lv_obj_set_pos(l, 28, y);
    return l;
}

static void settings_root_scroll_cb(lv_event_t * e)
{
    if (lv_event_get_code(e) != LV_EVENT_SCROLL || !g_set_scroll) return;
    int sy = (int) lv_obj_get_scroll_y(g_set_scroll);
    if (sy < 0) sy = 0;
    int collapse = sy > 128 ? 128 : sy;
    if (collapse == g_settings_collapse) return;
    g_settings_collapse = collapse;
    if (g_settings_title) {
        lv_obj_set_y(g_settings_title, 77 - collapse);
        if (collapse >= 120) lv_obj_add_flag(g_settings_title, LV_OBJ_FLAG_HIDDEN);
        else lv_obj_remove_flag(g_settings_title, LV_OBJ_FLAG_HIDDEN);
    }
    if (g_search_ta) lv_obj_set_y(g_search_ta, 161 - collapse);
    if (g_settings_search_icon) lv_obj_set_y(g_settings_search_icon, 182 - collapse);
}

static void build_root_page(void)
{
    g_set_scroll = lv_obj_create(g_root);
    lv_obj_remove_style_all(g_set_scroll);
    lv_obj_set_pos(g_set_scroll, 0, 0);
    lv_obj_set_size(g_set_scroll, SHELF_W, SHELF_H);
    lv_obj_set_style_bg_opa(g_set_scroll, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(g_set_scroll, 0, 0);
    lv_obj_set_style_pad_all(g_set_scroll, 0, 0);
    lv_obj_add_flag(g_set_scroll, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_clear_flag(g_set_scroll, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_set_scroll_dir(g_set_scroll, LV_DIR_VER);
    lv_obj_set_scrollbar_mode(g_set_scroll, LV_SCROLLBAR_MODE_OFF);
    lv_obj_add_event_cb(g_set_scroll, settings_root_scroll_cb, LV_EVENT_SCROLL, NULL);

    g_settings_collapse = -1;
    g_settings_title = light_title(g_root, "设置", 77);
    g_page_title = g_settings_title;
    g_search_ta = light_search(g_root, 161, "搜索设置项", 32, search_changed_cb);
    lv_obj_set_style_pad_left(g_search_ta, 24, 0);
    g_settings_search_icon = lv_obj_get_child(g_root, -1);

    g_search_results = ui_obj(g_set_scroll, 16, 252, 448, 70);
    lv_obj_set_style_bg_color(g_search_results, lv_color_hex(0xFAF9FC), 0);
    lv_obj_set_style_bg_opa(g_search_results, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(g_search_results, 18, 0);
    lv_obj_set_style_border_width(g_search_results, 1, 0);
    lv_obj_set_style_border_color(g_search_results, lv_color_white(), 0);
    lv_obj_set_style_border_opa(g_search_results, 12, 0);
    lv_obj_add_flag(g_search_results, LV_OBJ_FLAG_HIDDEN);

    g_root_groups = ui_obj(g_set_scroll, 0, 252, SHELF_W, 100);
    lv_obj_clear_flag(g_root_groups, LV_OBJ_FLAG_CLICKABLE);

    int y = 0;
    lv_obj_t * b1 = build_main_block(g_root_groups, y, 2);
    build_main_row(b1, 0, "WLAN", "无线网络", "wifi", SETTINGS_COLOR_DB,
                   PAGE_WIFI, false);
    build_main_row(b1, 84, "蓝牙", "蓝牙 / DAC", "bluetooth", SETTINGS_COLOR_DB,
                   PAGE_BT, true);
    y += 168 + 12;

    lv_obj_t * b2 = build_main_block(g_root_groups, y, 4);
    build_main_row(b2, 0, "均衡器", "均衡器 / PEQ", "graphic_eq",
                   SETTINGS_COLOR_DB, PAGE_EQ_MENU, false);
    build_main_row(b2, 84, "音质增强", "交叉馈送 / 声场", "surround_sound",
                   SETTINGS_COLOR_DB, PAGE_FX_MENU, false);
    build_main_row(b2, 168, "MSEB", "10 项音色", "waves",
                   SETTINGS_COLOR_DB, PAGE_MSEB, false);
    build_main_row(b2, 252, "音频设置", "音频输出", "speaker",
                   SETTINGS_COLOR_DB, PAGE_AUDIO_MENU, true);
    y += 336 + 12;

    lv_obj_t * b3 = build_main_block(g_root_groups, y, 1);
    build_main_row(b3, 0, "数据库", "排序 / 搜索 / 分词", "database",
                   SETTINGS_COLOR_DB, PAGE_DATABASE, true);
    y += 84 + 16;

    static const int extra[8] = {5, 6, 7, 8, 9, 12, 13, 18};
    lv_obj_t * b4 = build_main_block(g_root_groups, y, 8);
    for (int i = 0; i < 8; i++) {
        const setting_item_t * it = &g_setting_items[extra[i]];
        build_main_row(b4, i * 84, it->title, NULL, it->icon, it->color,
                       it->page, i == 7);
    }
    y += 672 + 12;
    lv_obj_set_height(g_root_groups, y);
    lv_obj_update_layout(g_set_scroll);
}

static void build_eq_page(void)
{
    lv_obj_t * sc = build_db_scroll_page("均衡器");
    shelf_eq_ui_build_panel(build_db_scroll_body(sc, 87, 900));
}

static void build_group_page(int group_index)
{
    if (group_index < 0 || group_index >= SETTING_GROUP_COUNT) {
        build_root_page();
        return;
    }
    const setting_group_t * group = &g_setting_groups[group_index];
    build_header(group->title, group->subtitle);
    build_group(g_root, 140, group->items, group->count);
}

static lv_obj_t * build_scroll_content(void)
{
    lv_obj_t * sc = lv_obj_create(g_root);
    lv_obj_remove_style_all(sc);
    lv_obj_set_pos(sc, 0, 132);
    lv_obj_set_size(sc, SHELF_W, SHELF_H - 132);
    lv_obj_set_style_bg_opa(sc, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(sc, 0, 0);
    lv_obj_set_style_pad_all(sc, 0, 0);
    lv_obj_add_flag(sc, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_clear_flag(sc, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_set_scroll_dir(sc, LV_DIR_VER);
    lv_obj_set_scrollbar_mode(sc, LV_SCROLLBAR_MODE_OFF);
    return sc;
}

static void build_peq_page(void)
{
    lv_obj_t * sc = build_db_scroll_page("参数均衡");
    shelf_fx_ui_build_peq(build_db_scroll_body(sc, 219, 740));
}

static void build_mseb_page(void)
{
    lv_obj_t * sc = build_db_scroll_page("MSEB");
    shelf_fx_ui_build_mseb(build_db_scroll_body(sc, 219, 800));
}

static void build_fx_effect_page(int id)
{
    static const char * const titles[6] = {
        "淡入淡出", "交叉馈送", "立体声宽度", "哈斯环绕",
        "感知型低音增强", "声学抗疲劳",
    };
    if (id < 0 || id >= 6) return;
    lv_obj_t * sc = build_db_scroll_page(titles[id]);
    shelf_fx_ui_build_effect(build_db_scroll_body(sc, 227, 430), id);
}

static void build_audio_page(void)
{
    build_header("音频输出", "系统音量与输出路由");

    int volume = 60;
    shelf_audioc_state_t state;
    if (shelf_audioc_read_state(&state) &&
        state.volume >= 0 && state.volume <= 100)
        volume = state.volume;

    lv_obj_t * label = lv_label_create(g_root);
    lv_label_set_text(label, "系统音量");
    set_font(label, g_font_18 ? g_font_18 : g_font_14);
    lv_obj_set_style_text_color(label, lv_color_hex(LIGHT_INK), 0);
    lv_obj_set_pos(label, 30, 140);

    g_volume_value = lv_label_create(g_root);
    char text[16];
    snprintf(text, sizeof(text), "%d%%", volume);
    lv_label_set_text(g_volume_value, text);
    set_font(g_volume_value, g_font_18 ? g_font_18 : g_font_14);
    lv_obj_set_style_text_color(g_volume_value, lv_color_hex(LIGHT_PRIMARY), 0);
    lv_obj_set_style_text_align(g_volume_value, LV_TEXT_ALIGN_RIGHT, 0);
    lv_obj_set_pos(g_volume_value, 360, 140);
    lv_obj_set_width(g_volume_value, 90);

    g_volume_slider = lv_slider_create(g_root);
    lv_obj_remove_style_all(g_volume_slider);
    lv_obj_set_pos(g_volume_slider, 30, 184);
    lv_obj_set_size(g_volume_slider, 420, 32);
    lv_slider_set_range(g_volume_slider, 0, 100);
    lv_slider_set_value(g_volume_slider, volume, LV_ANIM_OFF);
    lv_obj_set_style_bg_color(g_volume_slider, lv_color_hex(LIGHT_PRIMARY), LV_PART_MAIN);
    lv_obj_set_style_bg_opa(g_volume_slider, 24, LV_PART_MAIN);
    lv_obj_set_style_radius(g_volume_slider, 15, LV_PART_MAIN);
    lv_obj_set_style_bg_color(g_volume_slider, lv_color_hex(LIGHT_PRIMARY),
                              LV_PART_INDICATOR);
    lv_obj_set_style_bg_opa(g_volume_slider, LV_OPA_COVER, LV_PART_INDICATOR);
    lv_obj_set_style_radius(g_volume_slider, 15, LV_PART_INDICATOR);
    lv_obj_set_style_bg_color(g_volume_slider, lv_color_hex(LIGHT_PRIMARY), LV_PART_KNOB);
    lv_obj_set_style_bg_opa(g_volume_slider, LV_OPA_COVER, LV_PART_KNOB);
    lv_obj_set_style_radius(g_volume_slider, 15, LV_PART_KNOB);
    lv_obj_clear_flag(g_volume_slider, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_add_event_cb(g_volume_slider, volume_changed_cb,
                        LV_EVENT_VALUE_CHANGED, NULL);

    lv_obj_t * hint = lv_label_create(g_root);
    lv_label_set_text(hint, "全局音量 · 影响音乐和后续接入的应用");
    set_font(hint, g_font_12);
    lv_obj_set_style_text_color(hint, lv_color_hex(LIGHT_MUTED), 0);
    lv_obj_set_pos(hint, 30, 228);

    lv_obj_t * out_title = lv_label_create(g_root);
    lv_label_set_text(out_title, "输出设备");
    set_font(out_title, g_font_18 ? g_font_18 : g_font_14);
    lv_obj_set_style_text_color(out_title, lv_color_hex(LIGHT_INK), 0);
    lv_obj_set_pos(out_title, 30, 284);

    build_output_row(0, 322);
    build_output_row(1, 410);
    build_output_row(2, 498);

    lv_obj_t * out_hint = lv_label_create(g_root);
    lv_label_set_text(out_hint, "USB DAC 与蓝牙使用软件音量 · 切换输出不中断当前播放");
    set_font(out_hint, g_font_12);
    lv_obj_set_style_text_color(out_hint, lv_color_hex(LIGHT_MUTED), 0);
    lv_obj_set_pos(out_hint, 30, 608);

    audio_output_refresh();
}

static void rgain_apply_marks(int sel)
{
    for (int i = 0; i < 3; i++) {
        if (g_rgain_rows[i])
            lv_obj_set_style_bg_opa(g_rgain_rows[i], i == sel ? 20 : 8, 0);
        if (g_rgain_marks[i])
            lv_obj_set_style_text_opa(g_rgain_marks[i], i == sel ? LV_OPA_COVER : LV_OPA_TRANSP, 0);
    }
}

static void rgain_cb(lv_event_t * e)
{
    int idx = (int) (intptr_t) lv_event_get_user_data(e);
    if (idx < 0 || idx > 2) return;
    shelf_audio_command("rgain %s", g_rgain_keys[idx]);
    rgain_apply_marks(idx);
}

static void build_eq_menu_page(void)
{
    lv_obj_t * sc = build_db_scroll_page("均衡器");
    lv_obj_t * b = build_main_block(sc, 227, 2);
    build_main_row(b, 0, "均衡器", "十段均衡器", "graphic_eq",
                   SETTINGS_COLOR_DB, PAGE_EQ, false);
    build_main_row(b, 84, "PEQ", "十段参数均衡", "tune",
                   SETTINGS_COLOR_DB, PAGE_PEQ, true);
}

static void build_fx_menu_page(void)
{
    lv_obj_t * sc = build_db_scroll_page("音质增强");
    lv_obj_t * b = build_main_block(sc, 227, 6);
    static const char * const titles[6] = {
        "交叉馈送", "立体声宽度", "哈斯环绕", "感知型低音增强",
        "声学抗疲劳", "淡入淡出",
    };
    static const char * const subs[6] = {
        "减少耳机听感疲劳", "调整声场宽度", "延时对侧信号",
        "小单元也能有低频感", "削弱刺耳频段", "平滑开始、结束与暂停恢复",
    };
    static const int pages[6] = {
        PAGE_FX_CF, PAGE_FX_WIDTH, PAGE_FX_HAAS,
        PAGE_FX_BASS, PAGE_FX_ANTI, PAGE_FX_FADE,
    };
    for (int i = 0; i < 6; i++)
        build_main_row(b, i * 84, titles[i], subs[i], "surround_sound",
                       SETTINGS_COLOR_DB, pages[i], i == 5);
}

static void build_audio_menu_page(void)
{
    lv_obj_t * sc = build_db_scroll_page("音频设置");
    lv_obj_t * b = build_main_block(sc, 227, 1);
    build_main_row(b, 0, "音频输出", "音量与输出路由", "speaker",
                   SETTINGS_COLOR_DB, PAGE_AUDIO, true);
}

enum {
    DB_SW_PINYIN_SORT = 0,
    DB_SW_EXACT_SEARCH,
    DB_SW_PINYIN_SEARCH,
    DB_SW_ARTIST_SPLIT,
    DB_SW_COUNT,
};

static bool db_switch_state(int id)
{
    if (id == DB_SW_PINYIN_SORT) return shelf_database_pinyin_sort();
    if (id == DB_SW_EXACT_SEARCH) return shelf_database_exact_search();
    if (id == DB_SW_PINYIN_SEARCH) return shelf_database_pinyin_search();
    if (id == DB_SW_ARTIST_SPLIT) return shelf_artist_split_artists();
    return false;
}

static void db_switch_refresh(int id)
{
    if (id < 0 || id >= DB_SW_COUNT) return;
    bool on = db_switch_state(id);
    lv_obj_t * track = g_db_switches[id];
    lv_obj_t * knob = g_db_knobs[id];
    if (track) {
        lv_obj_set_style_bg_color(track,
                                  lv_color_hex(on ? LIGHT_PRIMARY : 0xDAD4E2), 0);
        lv_obj_set_style_bg_opa(track, LV_OPA_COVER, 0);
    }
    if (knob) lv_obj_set_x(knob, on ? 23 : 3);
}

static void db_sep_anim_exec(void * var, int32_t value);
static void db_sep_hide_done(lv_anim_t * a);

static void db_sep_animate(bool show)
{
    if (!g_db_sep_box) return;
    lv_anim_delete(g_db_sep_box, db_sep_anim_exec);
    int current = (int) lv_obj_get_height(g_db_sep_box);
    int target = show ? DB_SEP_HEIGHT : 0;
    if (show) lv_obj_remove_flag(g_db_sep_box, LV_OBJ_FLAG_HIDDEN);
    if (current == target) {
        if (!show) lv_obj_add_flag(g_db_sep_box, LV_OBJ_FLAG_HIDDEN);
        return;
    }
    lv_anim_t a;
    lv_anim_init(&a);
    lv_anim_set_var(&a, g_db_sep_box);
    lv_anim_set_values(&a, current, target);
    lv_anim_set_time(&a, 220);
    lv_anim_set_path_cb(&a, lv_anim_path_ease_out);
    lv_anim_set_exec_cb(&a, db_sep_anim_exec);
    if (!show) lv_anim_set_completed_cb(&a, db_sep_hide_done);
    lv_anim_start(&a);
}

static void db_sep_anim_exec(void * var, int32_t value)
{
    lv_obj_set_height((lv_obj_t *) var, value);
    if (g_db_scroll) lv_obj_update_layout(g_db_scroll);
}

static void db_sep_hide_done(lv_anim_t * a)
{
    (void) a;
    if (g_db_sep_box) lv_obj_add_flag(g_db_sep_box, LV_OBJ_FLAG_HIDDEN);
}

static void db_toggle_cb(lv_event_t * e)
{
    int id = (int) (intptr_t) lv_event_get_user_data(e);
    if (id == DB_SW_PINYIN_SORT) {
        shelf_database_set_pinyin_sort(!shelf_database_pinyin_sort());
    } else if (id == DB_SW_EXACT_SEARCH) {
        shelf_database_set_exact_search(!shelf_database_exact_search());
    } else if (id == DB_SW_PINYIN_SEARCH) {
        shelf_database_set_pinyin_search(!shelf_database_pinyin_search());
    } else if (id == DB_SW_ARTIST_SPLIT) {
        bool on = !shelf_artist_split_artists();
        shelf_artist_set_split_artists(on);
        db_sep_animate(on);
    }
    db_switch_refresh(id);
}

static void db_switch_build(lv_obj_t * card, int x, int y, int id)
{
    lv_obj_t * track = ui_obj(card, x, y, 52, 32);
    lv_obj_clear_flag(track, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_radius(track, 16, 0);
    lv_obj_set_style_bg_opa(track, LV_OPA_COVER, 0);
    g_db_switches[id] = track;
    lv_obj_t * knob = ui_obj(track, 3, 3, 26, 26);
    lv_obj_clear_flag(knob, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_radius(knob, 13, 0);
    lv_obj_set_style_bg_color(knob, lv_color_white(), 0);
    lv_obj_set_style_bg_opa(knob, LV_OPA_COVER, 0);
    lv_obj_set_style_shadow_width(knob, 6, 0);
    lv_obj_set_style_shadow_color(knob, lv_color_hex(LIGHT_INK), 0);
    lv_obj_set_style_shadow_opa(knob, 30, 0);
    g_db_knobs[id] = knob;
    db_switch_refresh(id);
}

static void db_card_build(lv_obj_t * parent, int y, const char * title, int id)
{
    lv_obj_t * card = ui_obj(parent, 22, y, 436, 77);
    light_surface(card, 0xFAF9FC, 24);
    lv_obj_add_flag(card, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(card, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_add_event_cb(card, db_toggle_cb, LV_EVENT_SHORT_CLICKED,
                        (void *) (intptr_t) id);
    lv_obj_t * label = lv_label_create(card);
    lv_label_set_text(label, title);
    set_font(label, g_font_24 ? g_font_24 : g_font_18);
    lv_obj_set_style_text_color(label, lv_color_hex(LIGHT_INK), 0);
    lv_obj_set_pos(label, 18, 20);
    lv_obj_set_size(label, 320, 36);
    db_switch_build(card, 360, 22, id);
}

static void db_note_build(lv_obj_t * parent, int y, int height, const char * text)
{
    lv_obj_t * l = lv_label_create(parent);
    lv_label_set_text(l, text);
    set_font(l, g_font_14);
    lv_label_set_long_mode(l, LV_LABEL_LONG_MODE_WRAP);
    lv_obj_set_style_text_color(l, lv_color_hex(LIGHT_MUTED), 0);
    lv_obj_set_pos(l, 28, y);
    lv_obj_set_size(l, 424, height);
}

static void db_sep_refresh(void)
{
    unsigned seps = shelf_artist_separators();
    for (int i = 0; i < 10; i++) {
        lv_obj_t * chip = g_db_sep_chips[i];
        if (!chip) continue;
        bool on = (seps & g_artist_pill_bits[i]) != 0;
        lv_obj_set_style_bg_color(chip,
                                  lv_color_hex(on ? LIGHT_PRIMARY : LIGHT_SELECTED), 0);
        lv_obj_set_style_bg_opa(chip, LV_OPA_COVER, 0);
        lv_obj_t * label = lv_obj_get_child(chip, 0);
        if (label)
            lv_obj_set_style_text_color(label,
                lv_color_hex(on ? 0xFFFFFF : LIGHT_INK), 0);
    }
}

static void db_sep_chip_cb(lv_event_t * e)
{
    unsigned bit = (unsigned) (uintptr_t) lv_event_get_user_data(e);
    shelf_artist_set_separators(shelf_artist_separators() ^ bit);
    db_sep_refresh();
}

static lv_obj_t * db_sep_build(lv_obj_t * parent, int y)
{
    lv_obj_t * box = ui_obj(parent, 22, y, 436, DB_SEP_HEIGHT);
    light_surface(box, 0xFAF9FC, 24);
    lv_obj_clear_flag(box, LV_OBJ_FLAG_OVERFLOW_VISIBLE);
    lv_obj_t * title = lv_label_create(box);
    lv_label_set_text(title, "选择的分词");
    set_font(title, g_font_14);
    lv_obj_set_style_text_color(title, lv_color_hex(LIGHT_MUTED), 0);
    lv_obj_set_pos(title, 16, 12);
    for (int i = 0; i < 10; i++) {
        int col = i % 5;
        int row = i / 5;
        lv_obj_t * chip = ui_obj(box, 12 + col * 82, 46 + row * 42, 76, 36);
        lv_obj_add_flag(chip, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_clear_flag(chip, LV_OBJ_FLAG_GESTURE_BUBBLE);
        lv_obj_set_style_radius(chip, 18, 0);
        lv_obj_set_style_bg_opa(chip, LV_OPA_COVER, 0);
        lv_obj_add_event_cb(chip, db_sep_chip_cb, LV_EVENT_SHORT_CLICKED,
                            (void *) (uintptr_t) g_artist_pill_bits[i]);
        g_db_sep_chips[i] = chip;
        lv_obj_t * label = lv_label_create(chip);
        lv_label_set_text(label, g_artist_pill_labels[i]);
        set_font(label, g_font_14);
        lv_obj_center(label);
    }
    db_sep_refresh();
    if (!shelf_artist_split_artists()) {
        lv_obj_set_height(box, 0);
        lv_obj_add_flag(box, LV_OBJ_FLAG_HIDDEN);
    }
    return box;
}

static void build_database_page(void)
{
    shelf_database_config_load();
    shelf_artist_config_load();
    memset(g_db_switches, 0, sizeof(g_db_switches));
    memset(g_db_knobs, 0, sizeof(g_db_knobs));
    memset(g_db_sep_chips, 0, sizeof(g_db_sep_chips));
    g_db_sep_box = NULL;
    g_db_scroll = NULL;

    g_db_scroll = lv_obj_create(g_root);
    lv_obj_remove_style_all(g_db_scroll);
    lv_obj_set_pos(g_db_scroll, 0, 0);
    lv_obj_set_size(g_db_scroll, SHELF_W, SHELF_H);
    lv_obj_set_style_bg_opa(g_db_scroll, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(g_db_scroll, 0, 0);
    lv_obj_set_style_pad_all(g_db_scroll, 0, 0);
    lv_obj_add_flag(g_db_scroll, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_clear_flag(g_db_scroll, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_set_scroll_dir(g_db_scroll, LV_DIR_VER);
    lv_obj_set_scrollbar_mode(g_db_scroll, LV_SCROLLBAR_MODE_OFF);

    lv_obj_t * title = lv_label_create(g_db_scroll);
    lv_label_set_text(title, "数据库");
    set_font(title, g_font_48 ? g_font_48 : g_font_30);
    lv_obj_set_style_text_color(title, lv_color_hex(LIGHT_INK), 0);
    lv_obj_set_pos(title, 72, 78);
    g_page_title = title;

    lv_obj_t * back = ui_obj(g_root, 8, 84, 48, 48);
    lv_obj_add_flag(back, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(back, LV_OBJ_FLAG_GESTURE_BUBBLE);
    light_surface(back, LIGHT_SURFACE, 24);
    lv_obj_add_event_cb(back, back_cb, LV_EVENT_SHORT_CLICKED, NULL);
    light_icon(back, "arrow_back", 12, 12, 24);

    lv_obj_t * h = lv_label_create(g_db_scroll);
    lv_label_set_text(h, "排序");
    set_font(h, g_font_30);
    lv_obj_set_style_text_color(h, lv_color_hex(LIGHT_INK), 0);
    lv_obj_set_pos(h, 28, 218);
    db_card_build(g_db_scroll, 266, "启用汉语拼音排序", DB_SW_PINYIN_SORT);
    db_note_build(g_db_scroll, 353, 92,
        "对汉语首字母进行排序并混合到已有排序里。此选项会同时影响所有使用汉字的歌名（包括日语和韩语）。如果关闭，将按照 UTF 字符顺序默认排序。该选项可以与其他排序叠加作用。");

    h = lv_label_create(g_db_scroll);
    lv_label_set_text(h, "搜索");
    set_font(h, g_font_30);
    lv_obj_set_style_text_color(h, lv_color_hex(LIGHT_INK), 0);
    lv_obj_set_pos(h, 28, 460);
    db_card_build(g_db_scroll, 506, "精准搜索", DB_SW_EXACT_SEARCH);
    db_note_build(g_db_scroll, 593, 62,
        "仅作用于英语的歌曲名。开启精准搜索后，除非单个词语与之完全匹配，否则不会显示结果。");
    db_card_build(g_db_scroll, 663, "启用汉语首字母搜索", DB_SW_PINYIN_SEARCH);

    h = lv_label_create(g_db_scroll);
    lv_label_set_text(h, "分词");
    set_font(h, g_font_30);
    lv_obj_set_style_text_color(h, lv_color_hex(LIGHT_INK), 0);
    lv_obj_set_pos(h, 28, 758);
    db_card_build(g_db_scroll, 804, "启用歌手拆分", DB_SW_ARTIST_SPLIT);
    g_db_sep_box = db_sep_build(g_db_scroll, 891);
}

static void transition_style_refresh(void)
{
    int style = shelf_ui_transition_style();
    for (int i = 0; i < 3; i++) {
        if (g_transition_rows[i]) {
            lv_obj_set_style_bg_opa(g_transition_rows[i],
                                    i == style ? 80 : 0, 0);
        }
        if (g_transition_marks[i]) {
            if (i == style) lv_obj_remove_flag(g_transition_marks[i], LV_OBJ_FLAG_HIDDEN);
            else lv_obj_add_flag(g_transition_marks[i], LV_OBJ_FLAG_HIDDEN);
        }
    }
}

static void transition_choice_cb(lv_event_t * e)
{
    lv_event_stop_bubbling(e);
    int style = (int) (intptr_t) lv_event_get_user_data(e);
    shelf_ui_set_transition_style(style);
    transition_style_refresh();
}

static void build_transition_choice(lv_obj_t * card, int y, const char * title,
                                    const char * icon, int style, bool last)
{
    lv_obj_t * row = ui_obj(card, 0, y, 436, 84);
    lv_obj_add_flag(row, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(row, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_set_style_bg_color(row, lv_color_hex(LIGHT_SELECTED), 0);
    lv_obj_set_style_bg_opa(row, 0, 0);
    lv_obj_add_event_cb(row, transition_choice_cb, LV_EVENT_SHORT_CLICKED,
                        (void *) (intptr_t) style);
    lv_obj_t * ic = ui_obj(row, 16, 18, 48, 48);
    lv_obj_clear_flag(ic, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_bg_color(ic, lv_color_hex(LIGHT_PRIMARY), 0);
    lv_obj_set_style_bg_opa(ic, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(ic, 24, 0);
    shelf_icon_create(ic, icon, 12, 12, 24);
    lv_obj_t * t = lv_label_create(row);
    lv_label_set_text(t, title);
    set_font(t, g_font_18 ? g_font_18 : g_font_14);
    lv_obj_set_style_text_color(t, lv_color_hex(LIGHT_INK), 0);
    lv_obj_set_pos(t, 80, 30);
    lv_obj_t * mark = lv_label_create(row);
    lv_label_set_text(mark, "使用中");
    set_font(mark, g_font_14);
    lv_obj_set_style_text_color(mark, lv_color_hex(LIGHT_PRIMARY), 0);
    lv_obj_set_style_text_align(mark, LV_TEXT_ALIGN_RIGHT, 0);
    lv_obj_set_pos(mark, 320, 30);
    lv_obj_set_size(mark, 96, 24);
    lv_obj_add_flag(mark, LV_OBJ_FLAG_HIDDEN);
    g_transition_rows[style] = row;
    g_transition_marks[style] = mark;
    if (!last) {
        lv_obj_t * line = ui_obj(row, 80, 83, 352, 1);
        lv_obj_clear_flag(line, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_set_style_bg_color(line, lv_color_hex(LIGHT_MUTED), 0);
        lv_obj_set_style_bg_opa(line, 26, 0);
    }
}

static void build_developer_page(void)
{
    build_header("开发者选项", "");
    lv_obj_t * b = build_main_block(g_root, 140, 1);
    build_main_row(b, 0, "界面动画过渡", NULL, "swap_horiz",
                   SETTINGS_COLOR_DB, PAGE_UI_TRANSITION, true);
}

static void build_ui_transition_page(void)
{
    build_header("界面动画过渡", "");
    memset(g_transition_rows, 0, sizeof(g_transition_rows));
    memset(g_transition_marks, 0, sizeof(g_transition_marks));
    lv_obj_t * b = build_main_block(g_root, 140, 3);
    build_transition_choice(b, 0, "横向平滑滚动", "swap_horiz",
                            SHELF_UI_TRANSITION_HORIZONTAL_SMOOTH, false);
    build_transition_choice(b, 84, "横向过渡", "swap_horiz",
                            SHELF_UI_TRANSITION_HORIZONTAL, false);
    build_transition_choice(b, 168, "纵向过渡", "more_vert",
                            SHELF_UI_TRANSITION_VERTICAL, true);
    transition_style_refresh();
}

static void build_play_page(void)
{
    build_header("播放", "ReplayGain 音量平衡");

    lv_obj_t * desc = lv_label_create(g_root);
    lv_label_set_text(desc, "按文件标签自动调整播放音量");
    set_font(desc, g_font_12);
    lv_obj_set_style_text_color(desc, lv_color_hex(LIGHT_MUTED), 0);
    lv_obj_set_pos(desc, 30, 138);

    int sel = 0;
    shelf_audio_state_t st;
    if (shelf_audio_read_state(&st)) {
        for (int i = 0; i < 3; i++)
            if (strcmp(st.rgain, g_rgain_keys[i]) == 0) sel = i;
    }

    for (int i = 0; i < 3; i++) {
        lv_obj_t * row = ui_obj(g_root, 20, 174 + i * 96, 440, 82);
        lv_obj_add_flag(row, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_clear_flag(row, LV_OBJ_FLAG_GESTURE_BUBBLE);
        lv_obj_set_style_bg_color(row, lv_color_hex(LIGHT_PRIMARY), 0);
        lv_obj_set_style_bg_opa(row, i == sel ? 20 : 8, 0);
        lv_obj_set_style_radius(row, 20, 0);
        lv_obj_add_event_cb(row, rgain_cb, LV_EVENT_SHORT_CLICKED,
                            (void *) (intptr_t) i);
        g_rgain_rows[i] = row;

        lv_obj_t * title = lv_label_create(row);
        lv_label_set_text(title, g_rgain_titles[i]);
        set_font(title, g_font_18 ? g_font_18 : g_font_14);
        lv_obj_set_style_text_color(title, lv_color_hex(LIGHT_INK), 0);
        lv_obj_set_pos(title, 22, 12);

        lv_obj_t * sub = lv_label_create(row);
        lv_label_set_text(sub, g_rgain_subs[i]);
        set_font(sub, g_font_12);
        lv_obj_set_style_text_color(sub, lv_color_hex(LIGHT_MUTED), 0);
        lv_label_set_long_mode(sub, LV_LABEL_LONG_MODE_DOTS);
        lv_obj_set_pos(sub, 22, 46);
        lv_obj_set_size(sub, 350, 18);

        lv_obj_t * mark = lv_label_create(row);
        lv_label_set_text(mark, "已选");
        set_font(mark, g_font_12);
        lv_obj_set_style_text_color(mark, lv_color_hex(LIGHT_PRIMARY), 0);
        lv_obj_set_style_text_opa(mark, i == sel ? LV_OPA_COVER : LV_OPA_TRANSP, 0);
        lv_obj_set_pos(mark, 386, 32);
        g_rgain_marks[i] = mark;
    }
}

static void app_settings_create(lv_obj_t * parent, const shelf_app_t * app)
{
    (void) app;
    g_page = PAGE_ROOT;
    g_pending_page = -1;
    g_nav_sp = 0;
    g_nav_reverse = false;
    g_db_sep_box = NULL;
    g_db_scroll = NULL;
    g_db_sep_open = false;
    g_volume_slider = NULL;
    g_volume_value = NULL;
    for (int i = 0; i < 3; i++) {
        g_rgain_rows[i] = NULL;
        g_rgain_marks[i] = NULL;
    }
    for (int i = 0; i < 3; i++) {
        g_output_rows[i] = NULL;
        g_output_marks[i] = NULL;
        g_output_subs[i] = NULL;
    }
    for (int i = 0; i < 2; i++) {
        g_artist_rows[i] = NULL;
        g_artist_marks[i] = NULL;
    }
    for (int i = 0; i < 3; i++) {
        g_style_rows[i] = NULL;
        g_style_marks[i] = NULL;
    }
    for (int i = 0; i < 10; i++) g_artist_pills[i] = NULL;
    g_set_scroll = NULL;
    g_last_refresh = lv_tick_get();

    light_page(parent);
    shelf_ui_config_load();
    g_root = lv_obj_create(parent);
    lv_obj_remove_style_all(g_root);
    lv_obj_set_pos(g_root, 0, 0);
    lv_obj_set_size(g_root, SHELF_W, SHELF_H);
    lv_obj_clear_flag(g_root, LV_OBJ_FLAG_SCROLLABLE);
    build_root_page();
    if (g_initial_page >= 0) {
        nav_push(PAGE_ROOT);
        g_pending_page = g_initial_page;
        g_initial_page = -1;
        lv_async_call(switch_page_async, NULL);
    }
}

static void app_settings_destroy(void)
{
    if (g_pending_page >= 0) {
        lv_async_call_cancel(switch_page_async, NULL);
        g_pending_page = -1;
    }
    if (g_root) {
        lv_anim_delete(g_root, page_fade_exec);
        lv_anim_delete(g_root, page_scroll_exec);
        lv_anim_delete(g_root, page_hscroll_exec);
        page_snapshot_clear();
    }
    shelf_eq_ui_reset();
    shelf_fx_ui_reset();
    g_root = NULL;
    g_volume_slider = NULL;
    g_volume_value = NULL;
    for (int i = 0; i < 3; i++) {
        g_rgain_rows[i] = NULL;
        g_rgain_marks[i] = NULL;
    }
    for (int i = 0; i < 3; i++) {
        g_output_rows[i] = NULL;
        g_output_marks[i] = NULL;
        g_output_subs[i] = NULL;
    }
    for (int i = 0; i < 2; i++) {
        g_artist_rows[i] = NULL;
        g_artist_marks[i] = NULL;
    }
    for (int i = 0; i < 3; i++) {
        g_style_rows[i] = NULL;
        g_style_marks[i] = NULL;
    }
    for (int i = 0; i < 10; i++) g_artist_pills[i] = NULL;
    g_set_scroll = NULL;
}

static void artist_refresh(void)
{
    bool on[2] = {
        shelf_artist_split_artists(),
        shelf_artist_split_album_artists(),
    };
    for (int i = 0; i < 2; i++) {
        if (g_artist_rows[i])
            lv_obj_set_style_bg_opa(g_artist_rows[i], on[i] ? 20 : 8, 0);
        if (g_artist_marks[i]) {
            lv_label_set_text(g_artist_marks[i], on[i] ? "已选" : "关闭");
            lv_obj_set_style_text_color(g_artist_marks[i],
                                        on[i] ? lv_color_hex(LIGHT_PRIMARY)
                                              : lv_color_hex(LIGHT_MUTED), 0);
        }
    }
    unsigned seps = shelf_artist_separators();
    for (int i = 0; i < 10; i++) {
        if (!g_artist_pills[i]) continue;
        bool sel = (seps & g_artist_pill_bits[i]) != 0;
        lv_obj_set_style_bg_color(g_artist_pills[i], lv_color_hex(sel ? LIGHT_SELECTED : LIGHT_SURFACE), 0);
    }
}

static void artist_toggle_cb(lv_event_t * e)
{
    int idx = (int) (intptr_t) lv_event_get_user_data(e);
    if (idx == 0)
        shelf_artist_set_split_artists(!shelf_artist_split_artists());
    else if (idx == 1)
        shelf_artist_set_split_album_artists(!shelf_artist_split_album_artists());
    artist_refresh();
}

static void artist_pill_cb(lv_event_t * e)
{
    unsigned bit = (unsigned) (uintptr_t) lv_event_get_user_data(e);
    shelf_artist_set_separators(shelf_artist_separators() ^ bit);
    artist_refresh();
}

static void build_artist_page(void)
{
    build_header("歌手", "多位歌手拆分与艺术家分组");

    lv_obj_t * desc = lv_label_create(g_root);
    lv_label_set_text(desc, "按分隔符拆分多位歌手标签（如 A & B、A feat. B）");
    set_font(desc, g_font_12);
    lv_obj_set_style_text_color(desc, lv_color_hex(LIGHT_MUTED), 0);
    lv_obj_set_pos(desc, 30, 138);

    static const char * const titles[2] = {"拆分歌手", "拆分专辑艺术家"};
    static const char * const subs[2] = {
        "歌手页按拆分后的姓名归类",
        "艺术家页同样拆分专辑艺术家标签",
    };
    for (int i = 0; i < 2; i++) {
        lv_obj_t * row = ui_obj(g_root, 20, 174 + i * 76, 440, 68);
        lv_obj_add_flag(row, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_clear_flag(row, LV_OBJ_FLAG_GESTURE_BUBBLE);
        lv_obj_set_style_bg_color(row, lv_color_hex(LIGHT_PRIMARY), 0);
        lv_obj_set_style_bg_opa(row, 8, 0);
        lv_obj_set_style_radius(row, 20, 0);
        lv_obj_add_event_cb(row, artist_toggle_cb, LV_EVENT_SHORT_CLICKED,
                            (void *) (intptr_t) i);
        g_artist_rows[i] = row;

        lv_obj_t * title = lv_label_create(row);
        lv_label_set_text(title, titles[i]);
        set_font(title, g_font_18 ? g_font_18 : g_font_14);
        lv_obj_set_style_text_color(title, lv_color_hex(LIGHT_INK), 0);
        lv_obj_set_pos(title, 22, 10);

        lv_obj_t * sub = lv_label_create(row);
        lv_label_set_text(sub, subs[i]);
        set_font(sub, g_font_12);
        lv_obj_set_style_text_color(sub, lv_color_hex(LIGHT_MUTED), 0);
        lv_label_set_long_mode(sub, LV_LABEL_LONG_MODE_DOTS);
        lv_obj_set_pos(sub, 22, 40);
        lv_obj_set_size(sub, 320, 18);

        lv_obj_t * mark = lv_label_create(row);
        lv_label_set_text(mark, "关闭");
        set_font(mark, g_font_12);
        lv_obj_set_style_text_color(mark, lv_color_hex(LIGHT_MUTED), 0);
        lv_obj_set_pos(mark, 384, 25);
        g_artist_marks[i] = mark;
    }

    lv_obj_t * sep_title = lv_label_create(g_root);
    lv_label_set_text(sep_title, "分隔符");
    set_font(sep_title, g_font_18 ? g_font_18 : g_font_14);
    lv_obj_set_style_text_color(sep_title, lv_color_hex(LIGHT_INK), 0);
    lv_obj_set_pos(sep_title, 30, 336);

    for (int i = 0; i < 10; i++) {
        int col = i % 5;
        int row = i / 5;
        lv_obj_t * pill = ui_obj(g_root, 20 + col * 86, 370 + row * 44, 80, 36);
        lv_obj_add_flag(pill, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_clear_flag(pill, LV_OBJ_FLAG_GESTURE_BUBBLE);
        lv_obj_set_style_bg_color(pill, lv_color_hex(LIGHT_SURFACE), 0);
        lv_obj_set_style_bg_opa(pill, LV_OPA_COVER, 0);
        lv_obj_set_style_radius(pill, 16, 0);
        lv_obj_add_event_cb(pill, artist_pill_cb, LV_EVENT_SHORT_CLICKED,
                            (void *) (uintptr_t) g_artist_pill_bits[i]);
        g_artist_pills[i] = pill;
        lv_obj_t * lbl = lv_label_create(pill);
        lv_label_set_text(lbl, g_artist_pill_labels[i]);
        set_font(lbl, g_font_14);
        lv_obj_set_style_text_color(lbl, lv_color_hex(LIGHT_INK), 0);
        lv_obj_center(lbl);
    }

    lv_obj_t * hint = lv_label_create(g_root);
    lv_label_set_text(hint, "全角符号自动识别；例外名单见卡根 artist_exceptions.txt（默认 AC/DC）");
    set_font(hint, g_font_12);
    lv_label_set_long_mode(hint, LV_LABEL_LONG_MODE_WRAP);
    lv_obj_set_style_text_color(hint, lv_color_hex(LIGHT_MUTED), 0);
    lv_obj_set_pos(hint, 30, 470);
    lv_obj_set_size(hint, 420, 60);

    artist_refresh();
}

static void style_apply_marks(int sel)
{
    for (int i = 0; i < 3; i++) {
        if (g_style_rows[i])
            lv_obj_set_style_bg_opa(g_style_rows[i], i == sel ? 20 : 8, 0);
        if (g_style_marks[i])
            lv_obj_set_style_text_opa(g_style_marks[i], i == sel ? LV_OPA_COVER : LV_OPA_TRANSP, 0);
    }
}

static void style_cb(lv_event_t * e)
{
    int idx = (int) (intptr_t) lv_event_get_user_data(e);
    if (idx < 0 || idx >= SHELF_MUSIC_STYLE_COUNT) return;
    shelf_music_style_set(idx);
    style_apply_marks(idx);
}

static void music_ui_wps_open_cb(lv_event_t * e)
{
    lv_event_stop_bubbling(e);
    nav_push(g_page);
    request_page(PAGE_WPS);
}

static void build_music_ui_page(void)
{
    build_header("音乐界面", "选择音乐主界面外观");

    lv_obj_t * desc = lv_label_create(g_root);
    lv_label_set_text(desc, "修改后重新进入音乐应用生效");
    set_font(desc, g_font_12);
    lv_obj_set_style_text_color(desc, lv_color_hex(LIGHT_MUTED), 0);
    lv_obj_set_pos(desc, 30, 138);

    static const char * const titles[3] = {
        "苹果风格 Apple Music",
        "QQ 音乐风格",
        "经典列表",
    };
    static const char * const subs[3] = {
        "大标题随列表滚动收缩到顶部",
        "彩色推荐卡片与胶囊标签",
        "简洁列表 · 原有布局",
    };
    int sel = shelf_music_style_get();
    for (int i = 0; i < SHELF_MUSIC_STYLE_COUNT; i++) {
        lv_obj_t * row = ui_obj(g_root, 20, 174 + i * 96, 440, 82);
        lv_obj_add_flag(row, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_clear_flag(row, LV_OBJ_FLAG_GESTURE_BUBBLE);
        lv_obj_set_style_bg_color(row, lv_color_hex(LIGHT_PRIMARY), 0);
        lv_obj_set_style_bg_opa(row, i == sel ? 20 : 8, 0);
        lv_obj_set_style_radius(row, 20, 0);
        lv_obj_add_event_cb(row, style_cb, LV_EVENT_SHORT_CLICKED,
                            (void *) (intptr_t) i);
        g_style_rows[i] = row;

        lv_obj_t * title = lv_label_create(row);
        lv_label_set_text(title, titles[i]);
        set_font(title, g_font_18 ? g_font_18 : g_font_14);
        lv_obj_set_style_text_color(title, lv_color_hex(LIGHT_INK), 0);
        lv_obj_set_pos(title, 22, 12);

        lv_obj_t * sub = lv_label_create(row);
        lv_label_set_text(sub, subs[i]);
        set_font(sub, g_font_12);
        lv_obj_set_style_text_color(sub, lv_color_hex(LIGHT_MUTED), 0);
        lv_label_set_long_mode(sub, LV_LABEL_LONG_MODE_DOTS);
        lv_obj_set_pos(sub, 22, 46);
        lv_obj_set_size(sub, 350, 18);

        lv_obj_t * mark = lv_label_create(row);
        lv_label_set_text(mark, "已选");
        set_font(mark, g_font_12);
        lv_obj_set_style_text_color(mark, lv_color_hex(LIGHT_PRIMARY), 0);
        lv_obj_set_style_text_opa(mark, i == sel ? LV_OPA_COVER : LV_OPA_TRANSP, 0);
        lv_obj_set_pos(mark, 386, 32);
        g_style_marks[i] = mark;
    }

    lv_obj_t * wpsrow = ui_obj(g_root, 20, 462, 440, 82);
    lv_obj_add_flag(wpsrow, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(wpsrow, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_set_style_bg_color(wpsrow, lv_color_hex(LIGHT_PRIMARY), 0);
    lv_obj_set_style_bg_opa(wpsrow, 8, 0);
    lv_obj_set_style_radius(wpsrow, 20, 0);
    lv_obj_add_event_cb(wpsrow, music_ui_wps_open_cb, LV_EVENT_SHORT_CLICKED, NULL);
    lv_obj_t * wt = lv_label_create(wpsrow);
    lv_label_set_text(wt, "正在播放界面 (WPS)");
    set_font(wt, g_font_18 ? g_font_18 : g_font_14);
    lv_obj_set_style_text_color(wt, lv_color_hex(LIGHT_INK), 0);
    lv_obj_set_pos(wt, 22, 12);
    lv_obj_t * ws = lv_label_create(wpsrow);
    lv_label_set_text(ws, "内置布局 + 卡内 Compas XML 布局");
    set_font(ws, g_font_12);
    lv_obj_set_style_text_color(ws, lv_color_hex(LIGHT_MUTED), 0);
    lv_label_set_long_mode(ws, LV_LABEL_LONG_MODE_DOTS);
    lv_obj_set_pos(ws, 22, 46);
    lv_obj_set_size(ws, 350, 18);
}

static void wps_apply_marks(int sel)
{
    for (int i = 0; i < SHELF_WPS_COUNT; i++) {
        if (g_wps_rows[i])
            lv_obj_set_style_bg_opa(g_wps_rows[i], i == sel ? 20 : 8, 0);
        if (g_wps_marks[i])
            lv_obj_set_style_text_opa(g_wps_marks[i],
                                      i == sel ? LV_OPA_COVER : LV_OPA_TRANSP, 0);
    }
}

static void wps_xml_apply_marks(const char * path)
{
    for (int i = 0; i < 48; i++) {
        if (g_wps_xml_rows[i]) {
            bool on = path && path[0] && strcmp(path, shelf_wps_xml_layout_path(i)) == 0;
            lv_obj_set_style_bg_opa(g_wps_xml_rows[i], on ? 20 : 8, 0);
        }
        if (g_wps_xml_marks[i]) {
            bool on = path && path[0] && strcmp(path, shelf_wps_xml_layout_path(i)) == 0;
            lv_obj_set_style_text_opa(g_wps_xml_marks[i], on ? LV_OPA_COVER : LV_OPA_TRANSP, 0);
        }
    }
}

static void wps_cb(lv_event_t * e)
{
    int idx = (int) (intptr_t) lv_event_get_user_data(e);
    if (idx < 0 || idx >= SHELF_WPS_COUNT) return;
    shelf_wps_set(idx);
    shelf_wps_xml_select("");
    wps_apply_marks(idx);
    wps_xml_apply_marks("");
}

static void wps_xml_select_cb(lv_event_t * e)
{
    int idx = (int) (intptr_t) lv_event_get_user_data(e);
    if (idx < 0 || idx >= 48) return;
    const char * path = shelf_wps_xml_layout_path(idx);
    if (!path || !path[0]) return;
    shelf_wps_xml_select(path);
    wps_apply_marks(-1);
    wps_xml_apply_marks(path);
}

static void build_wps_xml_page(void)
{
    lv_obj_t * sc = build_db_scroll_page("Compas XML 布局");
    for (int i = 0; i < 48; i++) {
        g_wps_xml_rows[i] = NULL;
        g_wps_xml_marks[i] = NULL;
    }
    int count = shelf_wps_xml_count();
    const char * selected = shelf_wps_xml_selected();
    if (count <= 0) {
        lv_obj_t * none = lv_label_create(sc);
        lv_label_set_text(none,
            "未找到 Compas 布局。请把插件放到卡根目录 .plugins/<插件>/player_layouts/ 下。");
        set_font(none, g_font_14);
        lv_label_set_long_mode(none, LV_LABEL_LONG_MODE_WRAP);
        lv_obj_set_style_text_color(none, lv_color_hex(LIGHT_MUTED), 0);
        lv_obj_set_pos(none, 30, 170);
        lv_obj_set_size(none, 420, 120);
        return;
    }
    for (int i = 0; i < count && i < 48; i++) {
        const char * path = shelf_wps_xml_layout_path(i);
        bool on = selected && selected[0] && strcmp(selected, path) == 0;
        lv_obj_t * row = ui_obj(sc, 20, 160 + i * 78, 440, 68);
        lv_obj_add_flag(row, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_clear_flag(row, LV_OBJ_FLAG_GESTURE_BUBBLE);
        lv_obj_set_style_bg_color(row, lv_color_hex(LIGHT_PRIMARY), 0);
        lv_obj_set_style_bg_opa(row, on ? 20 : 8, 0);
        lv_obj_set_style_radius(row, 18, 0);
        lv_obj_add_event_cb(row, wps_xml_select_cb, LV_EVENT_SHORT_CLICKED,
                            (void *) (intptr_t) i);
        g_wps_xml_rows[i] = row;
        lv_obj_t * title = lv_label_create(row);
        lv_label_set_text(title, shelf_wps_xml_layout_title(i));
        set_font(title, g_font_18 ? g_font_18 : g_font_14);
        lv_label_set_long_mode(title, LV_LABEL_LONG_MODE_DOTS);
        lv_obj_set_style_text_color(title, lv_color_hex(LIGHT_INK), 0);
        lv_obj_set_pos(title, 20, 10);
        lv_obj_set_size(title, 330, 24);
        lv_obj_t * sub = lv_label_create(row);
        lv_label_set_text(sub, path);
        set_font(sub, g_font_12);
        lv_label_set_long_mode(sub, LV_LABEL_LONG_MODE_DOTS);
        lv_obj_set_style_text_color(sub, lv_color_hex(LIGHT_MUTED), 0);
        lv_obj_set_pos(sub, 20, 36);
        lv_obj_set_size(sub, 330, 18);
        lv_obj_t * mark = lv_label_create(row);
        lv_label_set_text(mark, "已选");
        set_font(mark, g_font_12);
        lv_obj_set_style_text_color(mark, lv_color_hex(LIGHT_PRIMARY), 0);
        lv_obj_set_style_text_opa(mark, on ? LV_OPA_COVER : LV_OPA_TRANSP, 0);
        lv_obj_set_pos(mark, 380, 26);
        g_wps_xml_marks[i] = mark;
    }
}

static void build_wps_page(void)
{
    build_header("播放界面", "选择正在播放 (WPS) 页面布局");
    lv_obj_t * sc = build_scroll_content();

    for (int i = 0; i < SHELF_WPS_COUNT; i++) {
        g_wps_rows[i] = NULL;
        g_wps_marks[i] = NULL;
    }
    for (int i = 0; i < 48; i++) {
        g_wps_xml_rows[i] = NULL;
        g_wps_xml_marks[i] = NULL;
    }

    lv_obj_t * h1 = lv_label_create(sc);
    lv_label_set_text(h1, "内置布局");
    set_font(h1, g_font_14);
    lv_obj_set_style_text_color(h1, lv_color_hex(LIGHT_MUTED), 0);
    lv_obj_set_pos(h1, 30, 4);

    int sel = shelf_wps_get();
    for (int i = 0; i < SHELF_WPS_COUNT; i++) {
        lv_obj_t * row = ui_obj(sc, 20, 36 + i * 78, 440, 70);
        lv_obj_add_flag(row, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_clear_flag(row, LV_OBJ_FLAG_GESTURE_BUBBLE);
        lv_obj_set_style_bg_color(row, lv_color_hex(LIGHT_PRIMARY), 0);
        lv_obj_set_style_bg_opa(row, i == sel ? 20 : 8, 0);
        lv_obj_set_style_radius(row, 18, 0);
        lv_obj_add_event_cb(row, wps_cb, LV_EVENT_SHORT_CLICKED,
                            (void *) (intptr_t) i);
        g_wps_rows[i] = row;

        lv_obj_t * title = lv_label_create(row);
        lv_label_set_text(title, shelf_wps_title(i));
        set_font(title, g_font_18 ? g_font_18 : g_font_14);
        lv_obj_set_style_text_color(title, lv_color_hex(LIGHT_INK), 0);
        lv_obj_set_pos(title, 22, 8);

        lv_obj_t * sub = lv_label_create(row);
        lv_label_set_text(sub, shelf_wps_subtitle(i));
        set_font(sub, g_font_12);
        lv_obj_set_style_text_color(sub, lv_color_hex(LIGHT_MUTED), 0);
        lv_label_set_long_mode(sub, LV_LABEL_LONG_MODE_DOTS);
        lv_obj_set_pos(sub, 22, 36);
        lv_obj_set_size(sub, 340, 18);

        lv_obj_t * mark = lv_label_create(row);
        lv_label_set_text(mark, "已选");
        set_font(mark, g_font_12);
        lv_obj_set_style_text_color(mark, lv_color_hex(LIGHT_PRIMARY), 0);
        lv_obj_set_style_text_opa(mark, i == sel ? LV_OPA_COVER : LV_OPA_TRANSP, 0);
        lv_obj_set_pos(mark, 386, 24);
        g_wps_marks[i] = mark;
    }

    lv_obj_t * h2 = lv_label_create(sc);
    lv_label_set_text(h2, "卡内 Compas XML 布局");
    set_font(h2, g_font_14);
    lv_obj_set_style_text_color(h2, lv_color_hex(LIGHT_MUTED), 0);
    lv_obj_set_pos(h2, 30, 286);

    int count = shelf_wps_xml_count();
    if (count > 48) count = 48;
    const char * selpath = shelf_wps_xml_selected();
    if (count <= 0) {
        lv_obj_t * none = lv_label_create(sc);
        lv_label_set_text(none, "未找到布局。请把插件放到卡根目录 .plugins/<插件>/player_layouts/ 下。");
        set_font(none, g_font_12);
        lv_label_set_long_mode(none, LV_LABEL_LONG_MODE_WRAP);
        lv_obj_set_style_text_color(none, lv_color_hex(LIGHT_MUTED), 0);
        lv_obj_set_pos(none, 30, 324);
        lv_obj_set_size(none, 420, 80);
    }
    for (int i = 0; i < count; i++) {
        const char * path = shelf_wps_xml_layout_path(i);
        bool on = selpath && selpath[0] && strcmp(selpath, path) == 0;
        lv_obj_t * row = ui_obj(sc, 20, 322 + i * 70, 440, 62);
        lv_obj_add_flag(row, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_clear_flag(row, LV_OBJ_FLAG_GESTURE_BUBBLE);
        lv_obj_set_style_bg_color(row, lv_color_hex(LIGHT_PRIMARY), 0);
        lv_obj_set_style_bg_opa(row, on ? 20 : 8, 0);
        lv_obj_set_style_radius(row, 18, 0);
        lv_obj_add_event_cb(row, wps_xml_select_cb, LV_EVENT_SHORT_CLICKED,
                            (void *) (intptr_t) i);
        g_wps_xml_rows[i] = row;

        lv_obj_t * title = lv_label_create(row);
        lv_label_set_text(title, shelf_wps_xml_layout_title(i));
        set_font(title, g_font_18 ? g_font_18 : g_font_14);
        lv_label_set_long_mode(title, LV_LABEL_LONG_MODE_DOTS);
        lv_obj_set_style_text_color(title, lv_color_hex(LIGHT_INK), 0);
        lv_obj_set_pos(title, 20, 6);
        lv_obj_set_size(title, 330, 22);

        lv_obj_t * sub = lv_label_create(row);
        lv_label_set_text(sub, path);
        set_font(sub, g_font_12);
        lv_label_set_long_mode(sub, LV_LABEL_LONG_MODE_DOTS);
        lv_obj_set_style_text_color(sub, lv_color_hex(LIGHT_MUTED), 0);
        lv_obj_set_pos(sub, 20, 34);
        lv_obj_set_size(sub, 350, 16);

        lv_obj_t * mark = lv_label_create(row);
        lv_label_set_text(mark, "已选");
        set_font(mark, g_font_12);
        lv_obj_set_style_text_color(mark, lv_color_hex(LIGHT_PRIMARY), 0);
        lv_obj_set_style_text_opa(mark, on ? LV_OPA_COVER : LV_OPA_TRANSP, 0);
        lv_obj_set_pos(mark, 386, 22);
        g_wps_xml_marks[i] = mark;
    }
}

static void key_binding_refresh_row(int key, int gesture)
{
    lv_obj_t * label = g_key_action_labels[key][gesture];
    if (!label) return;
    const shelf_keys_config_t * cfg = shelf_keys_config();
    shelf_key_action_t act = gesture == 0 ? cfg->tap[key] :
                            gesture == 1 ? cfg->double_tap[key] : cfg->hold[key];
    lv_label_set_text(label, shelf_key_action_title(act));
}

static void key_binding_cb(lv_event_t * e)
{
    int code = (int) (intptr_t) lv_event_get_user_data(e);
    int key = code / 3;
    int gesture = code % 3;
    if (key < 0 || key >= SHELF_KEY_COUNT || gesture < 0 || gesture > 2) return;
    const shelf_keys_config_t * cfg = shelf_keys_config();
    shelf_key_action_t cur = gesture == 0 ? cfg->tap[key] :
                            gesture == 1 ? cfg->double_tap[key] : cfg->hold[key];
    shelf_key_action_t next = (shelf_key_action_t) (((int) cur + 1) % SHELF_ACT_COUNT);
    shelf_keys_set_binding((shelf_key_t) key, gesture, next);
    shelf_keys_save_config();
    key_binding_refresh_row(key, gesture);
}

static void build_keys_page(void)
{
    build_header("按键设置", "点击切换每个手势对应的动作");

    lv_obj_t * sc = build_scroll_content();
    lv_obj_set_pos(sc, 0, 132);
    lv_obj_set_size(sc, SHELF_W, SHELF_H - 200);

    static const char * const key_titles[SHELF_KEY_COUNT] = {
        "电源键", "播放键", "下一曲键", "音量 +", "音量 -"
    };
    static const char * const gesture_names[3] = {"单击", "双击", "长按"};
    int y = 8;
    for (int key = 0; key < SHELF_KEY_COUNT; key++) {
        lv_obj_t * heading = lv_label_create(sc);
        lv_label_set_text(heading, key_titles[key]);
        set_font(heading, g_font_14);
        lv_obj_set_style_text_color(heading, lv_color_hex(LIGHT_PRIMARY), 0);
        lv_obj_set_pos(heading, 28, y + 6);
        y += 34;

        for (int gesture = 0; gesture < 3; gesture++) {
            int code = key * 3 + gesture;
            lv_obj_t * row = ui_obj(sc, 16, y, 448, 54);
            lv_obj_add_flag(row, LV_OBJ_FLAG_CLICKABLE);
            lv_obj_clear_flag(row, LV_OBJ_FLAG_GESTURE_BUBBLE);
            lv_obj_set_style_bg_color(row, lv_color_hex(0xFAF9FC), 0);
            lv_obj_set_style_bg_opa(row, LV_OPA_COVER, 0);
            lv_obj_set_style_radius(row, 16, 0);
            lv_obj_add_event_cb(row, key_binding_cb, LV_EVENT_SHORT_CLICKED,
                                (void *) (intptr_t) code);
            g_key_rows[key][gesture] = row;

            lv_obj_t * gl = lv_label_create(row);
            lv_label_set_text(gl, gesture_names[gesture]);
            set_font(gl, g_font_14);
            lv_obj_set_style_text_color(gl, lv_color_hex(LIGHT_MUTED), 0);
            lv_obj_set_pos(gl, 18, 16);

            lv_obj_t * act = lv_label_create(row);
            set_font(act, g_font_14);
            lv_obj_set_style_text_color(act, lv_color_hex(LIGHT_INK), 0);
            lv_obj_set_style_text_align(act, LV_TEXT_ALIGN_RIGHT, 0);
            lv_obj_set_pos(act, 190, 16);
            lv_obj_set_size(act, 210, 20);
            g_key_action_labels[key][gesture] = act;
            key_binding_refresh_row(key, gesture);
            y += 60;
        }
        y += 8;
    }
    lv_obj_t * spacer = ui_obj(sc, 0, y, 1, 60);
    lv_obj_clear_flag(spacer, LV_OBJ_FLAG_CLICKABLE);
    for (int key = 0; key < SHELF_KEY_COUNT; key++)
        for (int gesture = 0; gesture < 3; gesture++)
            key_binding_refresh_row(key, gesture);
}

static void wifi_close_modal(void)
{
    if (g_wifi_modal) {
        lv_obj_delete(g_wifi_modal);
        g_wifi_modal = NULL;
    }
    g_wifi_modal_input = NULL;
    g_wifi_pending_ssid[0] = '\0';
    shelf_ime_hide();
}

static void wifi_modal_cancel_cb(lv_event_t * e)
{
    lv_event_stop_bubbling(e);
    wifi_close_modal();
}

static void wifi_modal_card_cb(lv_event_t * e)
{
    lv_event_stop_bubbling(e);
}

static void wifi_modal_connect_cb(lv_event_t * e)
{
    lv_event_stop_bubbling(e);
    const char * pass = g_wifi_modal_input ? lv_textarea_get_text(g_wifi_modal_input) : "";
    char ssid[33];
    snprintf(ssid, sizeof(ssid), "%s", g_wifi_pending_ssid);
    wifi_close_modal();
    if (ssid[0]) shelf_wifi_connect(ssid, pass && pass[0] ? pass : NULL);
}

static void wifi_open_modal(const char * ssid)
{
    wifi_close_modal();
    snprintf(g_wifi_pending_ssid, sizeof(g_wifi_pending_ssid), "%s", ssid ? ssid : "");
    g_wifi_modal = ui_obj(g_root, 0, 0, SHELF_W, SHELF_H);
    lv_obj_add_flag(g_wifi_modal, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_bg_color(g_wifi_modal, lv_color_hex(0x000000), 0);
    lv_obj_set_style_bg_opa(g_wifi_modal, 150, 0);
    lv_obj_add_event_cb(g_wifi_modal, wifi_modal_cancel_cb, LV_EVENT_SHORT_CLICKED, NULL);
    lv_obj_t * card = ui_obj(g_wifi_modal, 32, 190, 416, 190);
    lv_obj_add_flag(card, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(card, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_set_style_bg_color(card, lv_color_hex(0xFAF9FC), 0);
    lv_obj_set_style_bg_opa(card, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(card, 22, 0);
    lv_obj_add_event_cb(card, wifi_modal_card_cb, LV_EVENT_SHORT_CLICKED, NULL);
    lv_obj_t * title = lv_label_create(card);
    char tb[96];
    snprintf(tb, sizeof(tb), "连接 %s", ssid ? ssid : "");
    lv_label_set_text(title, tb);
    set_font(title, g_font_14);
    lv_obj_set_style_text_color(title, lv_color_hex(LIGHT_INK), 0);
    lv_label_set_long_mode(title, LV_LABEL_LONG_MODE_DOTS);
    lv_obj_set_pos(title, 18, 14);
    lv_obj_set_size(title, 380, 22);

    g_wifi_modal_input = lv_textarea_create(card);
    lv_obj_set_pos(g_wifi_modal_input, 16, 48);
    lv_obj_set_size(g_wifi_modal_input, 384, 46);
    lv_textarea_set_one_line(g_wifi_modal_input, true);
    lv_textarea_set_placeholder_text(g_wifi_modal_input, "WiFi 密码（开放网络留空）");
    lv_textarea_set_password_mode(g_wifi_modal_input, false);
    lv_textarea_set_max_length(g_wifi_modal_input, 64);
    set_font(g_wifi_modal_input, g_font_14);
    lv_obj_set_style_text_color(g_wifi_modal_input, lv_color_hex(LIGHT_INK), 0);
    lv_obj_set_style_bg_color(g_wifi_modal_input, lv_color_white(), 0);
    lv_obj_set_style_bg_opa(g_wifi_modal_input, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(g_wifi_modal_input, 1, 0);
    lv_obj_set_style_border_color(g_wifi_modal_input, lv_color_white(), 0);
    lv_obj_set_style_border_opa(g_wifi_modal_input, 24, 0);
    lv_obj_set_style_radius(g_wifi_modal_input, 12, 0);
    lv_obj_set_style_pad_all(g_wifi_modal_input, 8, 0);
    lv_obj_clear_flag(g_wifi_modal_input, LV_OBJ_FLAG_GESTURE_BUBBLE);
    shelf_ime_attach(g_wifi_modal_input);

    lv_obj_t * cancel = ui_obj(card, 160, 120, 112, 44);
    lv_obj_add_flag(cancel, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_bg_color(cancel, lv_color_hex(LIGHT_SELECTED), 0);
    lv_obj_set_style_bg_opa(cancel, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(cancel, 16, 0);
    lv_obj_add_event_cb(cancel, wifi_modal_cancel_cb, LV_EVENT_SHORT_CLICKED, NULL);
    lv_obj_t * cl = lv_label_create(cancel);
    lv_label_set_text(cl, "取消");
    set_font(cl, g_font_14);
    lv_obj_set_style_text_color(cl, lv_color_hex(LIGHT_INK), 0);
    lv_obj_center(cl);
    lv_obj_t * ok = ui_obj(card, 284, 120, 112, 44);
    lv_obj_add_flag(ok, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_bg_color(ok, lv_color_hex(LIGHT_PRIMARY), 0);
    lv_obj_set_style_bg_opa(ok, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(ok, 16, 0);
    lv_obj_add_event_cb(ok, wifi_modal_connect_cb, LV_EVENT_SHORT_CLICKED, NULL);
    lv_obj_t * ol = lv_label_create(ok);
    lv_label_set_text(ol, "连接");
    set_font(ol, g_font_14);
    lv_obj_set_style_text_color(ol, lv_color_white(), 0);
    lv_obj_center(ol);
    shelf_ime_show(g_wifi_modal_input);
}

static void wifi_toggle_cb(lv_event_t * e)
{
    lv_event_stop_bubbling(e);
    shelf_wifi_state_t st;
    shelf_wifi_get_state(&st);
    if (!st.busy) shelf_wifi_set_enabled(!st.enabled);
}

static void wifi_scan_cb(lv_event_t * e)
{
    lv_event_stop_bubbling(e);
    shelf_wifi_scan();
}

static void wifi_disconnect_cb(lv_event_t * e)
{
    lv_event_stop_bubbling(e);
    shelf_wifi_disconnect();
}

static void wifi_forget_cb(lv_event_t * e)
{
    lv_event_stop_bubbling(e);
    shelf_wifi_forget_current();
}

static void wifi_ap_clicked_cb(lv_event_t * e)
{
    lv_event_stop_bubbling(e);
    int idx = (int) (intptr_t) lv_event_get_user_data(e);
    if (idx < 0 || idx >= g_wifi_ui.ap_count) return;
    const shelf_wifi_ap_t * ap = &g_wifi_ui.aps[idx];
    if (g_wifi_ui.associated && strcmp(g_wifi_ui.ssid, ap->ssid) == 0) {
        shelf_wifi_disconnect();
        return;
    }
    if (ap->saved && ap->saved_id >= 0) {
        shelf_wifi_connect_saved(ap->saved_id);
        return;
    }
    if (ap->secured) {
        wifi_open_modal(ap->ssid);
    } else {
        shelf_wifi_connect(ap->ssid, NULL);
    }
}

static const char * wifi_signal_text(int level)
{
    if (level >= 4) return "信号很强";
    if (level == 3) return "信号良好";
    if (level == 2) return "信号一般";
    if (level == 1) return "信号较弱";
    return "信号弱";
}

static uint32_t wifi_calc_sig(const shelf_wifi_state_t * st)
{
    uint32_t h = 2166136261u;
#define WIFI_MIX(v) do { h ^= (uint32_t) (v); h *= 16777619u; } while (0)
    WIFI_MIX(st->enabled); WIFI_MIX(st->associated); WIFI_MIX(st->busy);
    WIFI_MIX(st->scanning); WIFI_MIX(st->ap_count); WIFI_MIX(st->saved_count);
    for (int i = 0; i < st->ap_count; i++) {
        for (const char * p = st->aps[i].ssid; *p; p++) WIFI_MIX((unsigned char) *p);
        WIFI_MIX(st->aps[i].signal); WIFI_MIX(st->aps[i].secured); WIFI_MIX(st->aps[i].saved);
    }
    for (const char * p = st->ssid; *p; p++) WIFI_MIX((unsigned char) *p);
#undef WIFI_MIX
    return h;
}

static void wifi_refresh_ui(bool force)
{
    if (!g_wifi_toggle_lbl) return;
    shelf_wifi_state_t st;
    shelf_wifi_get_state(&st);
    g_wifi_ui = st;
    if (st.busy) lv_label_set_text(g_wifi_toggle_lbl, "处理中…");
    else if (st.enabled) lv_label_set_text(g_wifi_toggle_lbl, "已开启");
    else lv_label_set_text(g_wifi_toggle_lbl, "已关闭");
    lv_obj_set_style_text_color(g_wifi_toggle_lbl,
                                lv_color_hex(st.enabled ? LIGHT_PRIMARY : LIGHT_MUTED), 0);
    if (g_wifi_status_lbl) {
        char buf[160];
        if (st.associated) {
            const char * sig = st.signal >= 3 ? "强" : st.signal >= 1 ? "中" : "弱";
            snprintf(buf, sizeof(buf), "已连接 %s · 信号%s%s%s",
                     st.ssid, sig, st.ip[0] ? " · IP " : "", st.ip);
        } else if (st.enabled) {
            snprintf(buf, sizeof(buf), "已开启，未连接热点");
        } else {
            snprintf(buf, sizeof(buf), "WiFi 已关闭");
        }
        lv_label_set_text(g_wifi_status_lbl, buf);
    }
    if (g_wifi_hint_lbl) {
        const char * msg = st.message[0] ? st.message :
                           st.scanning ? "正在扫描附近 WiFi…" :
                           st.busy ? "请稍候…" : "点击网络名称连接；已保存网络可免密重连";
        lv_label_set_text(g_wifi_hint_lbl, msg);
    }
    uint32_t sig = wifi_calc_sig(&st);
    if (!force && sig == g_wifi_sig) return;
    g_wifi_sig = sig;
    if (!g_wifi_list) return;
    lv_obj_clean(g_wifi_list);
    int y = 0;
    int shown = 0;
    for (int i = 0; i < st.ap_count; i++) {
        const shelf_wifi_ap_t * ap = &st.aps[i];
        bool cur = st.associated && strcmp(st.ssid, ap->ssid) == 0;
        lv_obj_t * row = ui_obj(g_wifi_list, 0, y, 448, 60);
        lv_obj_add_flag(row, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_clear_flag(row, LV_OBJ_FLAG_GESTURE_BUBBLE);
        lv_obj_set_style_bg_color(row, lv_color_hex(LIGHT_PRIMARY), 0);
        lv_obj_set_style_bg_opa(row, cur ? 24 : 8, 0);
        lv_obj_set_style_radius(row, 16, 0);
        lv_obj_add_event_cb(row, wifi_ap_clicked_cb, LV_EVENT_SHORT_CLICKED,
                            (void *) (intptr_t) i);
        lv_obj_t * name = lv_label_create(row);
        lv_label_set_text(name, ap->ssid);
        set_font(name, g_font_14);
        lv_label_set_long_mode(name, LV_LABEL_LONG_MODE_DOTS);
        lv_obj_set_style_text_color(name, lv_color_hex(LIGHT_INK), 0);
        lv_obj_set_pos(name, 16, 8);
        lv_obj_set_size(name, 300, 22);
        char sub[96];
        snprintf(sub, sizeof(sub), "%s · %s%s", wifi_signal_text(ap->signal),
                 ap->secured ? "加密" : "开放", ap->saved ? " · 已保存" : "");
        lv_obj_t * sl = lv_label_create(row);
        lv_label_set_text(sl, sub);
        set_font(sl, g_font_12);
        lv_obj_set_style_text_color(sl, lv_color_hex(LIGHT_MUTED), 0);
        lv_obj_set_pos(sl, 16, 34);
        lv_obj_t * act = lv_label_create(row);
        lv_label_set_text(act, cur ? "断开" : ap->saved ? "连接" : "连接");
        set_font(act, g_font_12);
        lv_obj_set_style_text_color(act, lv_color_hex(cur ? LIGHT_PRIMARY : LIGHT_MUTED), 0);
        lv_obj_set_style_text_align(act, LV_TEXT_ALIGN_RIGHT, 0);
        lv_obj_set_pos(act, 344, 20);
        lv_obj_set_size(act, 88, 20);
        y += 68;
        shown++;
    }
    /* Saved networks not currently in range. */
    for (int s = 0; s < st.saved_count; s++) {
        bool in_scan = false;
        for (int i = 0; i < st.ap_count; i++)
            if (strcmp(st.aps[i].ssid, st.saved[s].ssid) == 0) in_scan = true;
        if (in_scan) continue;
        lv_obj_t * row = ui_obj(g_wifi_list, 0, y, 448, 60);
        lv_obj_set_style_bg_color(row, lv_color_hex(LIGHT_PRIMARY), 0);
        lv_obj_set_style_bg_opa(row, 8, 0);
        lv_obj_set_style_radius(row, 16, 0);
        lv_obj_t * name = lv_label_create(row);
        lv_label_set_text(name, st.saved[s].ssid);
        set_font(name, g_font_14);
        lv_obj_set_style_text_color(name, lv_color_hex(LIGHT_INK), 0);
        lv_obj_set_pos(name, 16, 8);
        lv_obj_t * sl = lv_label_create(row);
        lv_label_set_text(sl, "已保存网络 · 当前不在扫描列表");
        set_font(sl, g_font_12);
        lv_obj_set_style_text_color(sl, lv_color_hex(LIGHT_MUTED), 0);
        lv_obj_set_pos(sl, 16, 34);
        y += 68;
        shown++;
    }
    if (shown == 0) {
        lv_obj_t * empty = lv_label_create(g_wifi_list);
        lv_label_set_text(empty, st.enabled ? (st.scanning ? "正在扫描附近网络…" : "点上方“扫描”查找 WiFi")
                                             : "先开启 WiFi，再扫描附近热点");
        set_font(empty, g_font_12);
        lv_obj_set_style_text_color(empty, lv_color_hex(LIGHT_MUTED), 0);
        lv_obj_set_pos(empty, 0, 60);
        lv_obj_set_size(empty, 448, 24);
        lv_obj_set_style_text_align(empty, LV_TEXT_ALIGN_CENTER, 0);
    }
    lv_obj_t * spacer = ui_obj(g_wifi_list, 0, y + 10, 1, 30);
    lv_obj_clear_flag(spacer, LV_OBJ_FLAG_CLICKABLE);
}

static void build_wifi_page(void)
{
    build_header("无线网络", "WiFi 连接与热点管理");

    lv_obj_t * toggle = ui_obj(g_root, 20, 140, 440, 66);
    lv_obj_add_flag(toggle, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(toggle, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_set_style_bg_color(toggle, lv_color_hex(0xFAF9FC), 0);
    lv_obj_set_style_bg_opa(toggle, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(toggle, 20, 0);
    lv_obj_add_event_cb(toggle, wifi_toggle_cb, LV_EVENT_SHORT_CLICKED, NULL);
    lv_obj_t * t1 = lv_label_create(toggle);
    lv_label_set_text(t1, "WiFi");
    set_font(t1, g_font_18 ? g_font_18 : g_font_14);
    lv_obj_set_style_text_color(t1, lv_color_hex(LIGHT_INK), 0);
    lv_obj_set_pos(t1, 22, 12);
    lv_obj_t * t2 = lv_label_create(toggle);
    lv_label_set_text(t2, "wlan0 · 2.4G/5G");
    set_font(t2, g_font_12);
    lv_obj_set_style_text_color(t2, lv_color_hex(LIGHT_MUTED), 0);
    lv_obj_set_pos(t2, 22, 40);
    g_wifi_toggle_lbl = lv_label_create(toggle);
    lv_label_set_text(g_wifi_toggle_lbl, "已关闭");
    set_font(g_wifi_toggle_lbl, g_font_14);
    lv_obj_set_style_text_align(g_wifi_toggle_lbl, LV_TEXT_ALIGN_RIGHT, 0);
    lv_obj_set_pos(g_wifi_toggle_lbl, 300, 20);
    lv_obj_set_size(g_wifi_toggle_lbl, 120, 22);

    g_wifi_status_lbl = lv_label_create(g_root);
    lv_label_set_text(g_wifi_status_lbl, "WiFi 已关闭");
    set_font(g_wifi_status_lbl, g_font_14);
    lv_label_set_long_mode(g_wifi_status_lbl, LV_LABEL_LONG_MODE_DOTS);
    lv_obj_set_style_text_color(g_wifi_status_lbl, lv_color_hex(LIGHT_INK), 0);
    lv_obj_set_pos(g_wifi_status_lbl, 30, 218);
    lv_obj_set_size(g_wifi_status_lbl, 420, 22);

    lv_obj_t * scan = ui_obj(g_root, 20, 252, 140, 42);
    lv_obj_add_flag(scan, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_bg_color(scan, lv_color_hex(LIGHT_PRIMARY), 0);
    lv_obj_set_style_bg_opa(scan, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(scan, 14, 0);
    lv_obj_add_event_cb(scan, wifi_scan_cb, LV_EVENT_SHORT_CLICKED, NULL);
    lv_obj_t * sl = lv_label_create(scan);
    lv_label_set_text(sl, "扫描附近 WiFi");
    set_font(sl, g_font_12);
    lv_obj_set_style_text_color(sl, lv_color_white(), 0);
    lv_obj_center(sl);

    lv_obj_t * dis = ui_obj(g_root, 174, 252, 120, 42);
    lv_obj_add_flag(dis, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_bg_color(dis, lv_color_hex(LIGHT_SURFACE), 0);
    lv_obj_set_style_bg_opa(dis, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(dis, 14, 0);
    lv_obj_add_event_cb(dis, wifi_disconnect_cb, LV_EVENT_SHORT_CLICKED, NULL);
    lv_obj_t * dl = lv_label_create(dis);
    lv_label_set_text(dl, "断开");
    set_font(dl, g_font_12);
    lv_obj_set_style_text_color(dl, lv_color_hex(LIGHT_INK), 0);
    lv_obj_center(dl);

    lv_obj_t * fg = ui_obj(g_root, 308, 252, 132, 42);
    lv_obj_add_flag(fg, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_bg_color(fg, lv_color_hex(LIGHT_SURFACE), 0);
    lv_obj_set_style_bg_opa(fg, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(fg, 14, 0);
    lv_obj_add_event_cb(fg, wifi_forget_cb, LV_EVENT_SHORT_CLICKED, NULL);
    lv_obj_t * fl = lv_label_create(fg);
    lv_label_set_text(fl, "忘记当前网络");
    set_font(fl, g_font_12);
    lv_obj_set_style_text_color(fl, lv_color_hex(LIGHT_INK), 0);
    lv_obj_center(fl);

    g_wifi_hint_lbl = lv_label_create(g_root);
    lv_label_set_text(g_wifi_hint_lbl, "");
    set_font(g_wifi_hint_lbl, g_font_12);
    lv_label_set_long_mode(g_wifi_hint_lbl, LV_LABEL_LONG_MODE_DOTS);
    lv_obj_set_style_text_color(g_wifi_hint_lbl, lv_color_hex(LIGHT_MUTED), 0);
    lv_obj_set_pos(g_wifi_hint_lbl, 28, 310);
    lv_obj_set_size(g_wifi_hint_lbl, 430, 20);

    g_wifi_list = lv_obj_create(g_root);
    lv_obj_remove_style_all(g_wifi_list);
    lv_obj_set_pos(g_wifi_list, 16, 342);
    lv_obj_set_size(g_wifi_list, 448, SHELF_H - 342 - 46);
    lv_obj_set_style_bg_opa(g_wifi_list, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(g_wifi_list, 0, 0);
    lv_obj_set_style_pad_all(g_wifi_list, 0, 0);
    lv_obj_add_flag(g_wifi_list, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_clear_flag(g_wifi_list, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_set_scroll_dir(g_wifi_list, LV_DIR_VER);
    lv_obj_set_scrollbar_mode(g_wifi_list, LV_SCROLLBAR_MODE_OFF);

    g_wifi_sig = 0;
    wifi_refresh_ui(true);
}

static void bt_toggle_cb(lv_event_t * e)
{
    lv_event_stop_bubbling(e);
    shelf_bt_state_t st;
    shelf_bt_get_state(&st);
    if (!st.busy) shelf_bt_set_enabled(!st.enabled);
}

static void bt_dac_cb(lv_event_t * e)
{
    lv_event_stop_bubbling(e);
    shelf_bt_state_t st;
    shelf_bt_get_state(&st);
    if (st.busy) return;
    if (!st.dac_mode && !st.enabled) return;
    shelf_bt_set_dac_mode(!st.dac_mode);
}

static void bt_transmit_cb(lv_event_t * e)
{
    lv_event_stop_bubbling(e);
    shelf_bt_state_t st;
    shelf_bt_get_state(&st);
    if (st.busy) return;
    bool on = st.transmit_enabled || st.transmit_active;
    shelf_bt_set_transmit(!on);
}

static void bt_dac_prev_cb(lv_event_t * e)
{
    lv_event_stop_bubbling(e);
    shelf_bt_dac_control(-1);
}

static void bt_dac_toggle_cb(lv_event_t * e)
{
    lv_event_stop_bubbling(e);
    shelf_bt_dac_control(0);
}

static void bt_dac_next_cb(lv_event_t * e)
{
    lv_event_stop_bubbling(e);
    shelf_bt_dac_control(1);
}

static void bt_scan_cb(lv_event_t * e)
{
    lv_event_stop_bubbling(e);
    shelf_bt_scan();
}

static void bt_dev_clicked_cb(lv_event_t * e)
{
    lv_event_stop_bubbling(e);
    int idx = (int) (intptr_t) lv_event_get_user_data(e);
    if (idx < 0 || idx >= g_bt_ui.dev_count) return;
    shelf_bt_device_action(g_bt_ui.devs[idx].mac);
}

static void bt_dev_remove_cb(lv_event_t * e)
{
    lv_event_stop_bubbling(e);
    int idx = (int) (intptr_t) lv_event_get_user_data(e);
    if (idx < 0 || idx >= g_bt_ui.dev_count) return;
    shelf_bt_remove_device(g_bt_ui.devs[idx].mac);
}

static uint32_t bt_calc_sig(const shelf_bt_state_t * st)
{
    uint32_t h = 2166136261u;
#define BT_MIX(v) do { h ^= (uint32_t) (v); h *= 16777619u; } while (0)
    BT_MIX(st->enabled); BT_MIX(st->busy); BT_MIX(st->dac_mode);
    BT_MIX(st->scanning); BT_MIX(st->connected); BT_MIX(st->audio_connected);
    BT_MIX(st->dac_receiving); BT_MIX(st->dev_count);
    BT_MIX(st->transmit_enabled); BT_MIX(st->transmit_active);
    for (const char * p = st->conn_mac; *p; p++) BT_MIX((unsigned char) *p);
    for (int i = 0; i < st->dev_count; i++) {
        for (const char * p = st->devs[i].mac; *p; p++) BT_MIX((unsigned char) *p);
        BT_MIX(st->devs[i].paired); BT_MIX(st->devs[i].connected); BT_MIX(st->devs[i].rssi);
    }
#undef BT_MIX
    return h;
}

static void bt_update_art(const char * path)
{
    if (!g_bt_art_img) return;
    if (!path) path = "";
    if (strcmp(path, g_bt_art_shown) == 0) return;
    snprintf(g_bt_art_shown, sizeof(g_bt_art_shown), "%s", path);
    lv_obj_add_flag(g_bt_art_img, LV_OBJ_FLAG_HIDDEN);
    if (g_bt_art_ph) lv_obj_clear_flag(g_bt_art_ph, LV_OBJ_FLAG_HIDDEN);
    if (!path[0]) return;
    if (shelf_cover_is_jpeg_file(path)) {
        if (!shelf_cover_decode_jpeg_file(path, 92, g_bt_art_pixels)) {
            shelf_log("bt: DAC cover decode failed: %s", path);
            return;
        }
        memset(&g_bt_art_dsc, 0, sizeof(g_bt_art_dsc));
        g_bt_art_dsc.header.magic = LV_IMAGE_HEADER_MAGIC;
        g_bt_art_dsc.header.cf = LV_COLOR_FORMAT_RGB565;
        g_bt_art_dsc.header.w = 92;
        g_bt_art_dsc.header.h = 92;
        g_bt_art_dsc.header.stride = 92 * 2;
        g_bt_art_dsc.data_size = 92 * 92 * 2;
        g_bt_art_dsc.data = (const uint8_t *) g_bt_art_pixels;
        lv_image_set_src(g_bt_art_img, &g_bt_art_dsc);
        lv_image_set_inner_align(g_bt_art_img, LV_IMAGE_ALIGN_DEFAULT);
    } else {
        char src[224];
        if (snprintf(src, sizeof(src), "S:%s", path) >= (int) sizeof(src)) return;
        lv_image_set_src(g_bt_art_img, src);
        lv_image_set_inner_align(g_bt_art_img, LV_IMAGE_ALIGN_COVER);
    }
    lv_obj_clear_flag(g_bt_art_img, LV_OBJ_FLAG_HIDDEN);
    lv_obj_move_foreground(g_bt_art_img);
    if (g_bt_art_ph) lv_obj_add_flag(g_bt_art_ph, LV_OBJ_FLAG_HIDDEN);
}

static void bt_layout_now_card(bool show)
{
    if (g_bt_now_card)
        lv_obj_set_flag(g_bt_now_card, LV_OBJ_FLAG_HIDDEN, !show);
    if (g_bt_scan_btn) {
        if (show) lv_obj_set_pos(g_bt_scan_btn, 20, 540);
        else lv_obj_set_pos(g_bt_scan_btn, 20, 408);
    }
    if (g_bt_hint_lbl) {
        if (show) lv_obj_set_pos(g_bt_hint_lbl, 162, 550);
        else lv_obj_set_pos(g_bt_hint_lbl, 162, 418);
    }
    if (g_bt_list) {
        if (show) {
            lv_obj_set_pos(g_bt_list, 16, 588);
            lv_obj_set_size(g_bt_list, 448, SHELF_H - 588 - 46);
        } else {
            lv_obj_set_pos(g_bt_list, 16, 458);
            lv_obj_set_size(g_bt_list, 448, SHELF_H - 458 - 46);
        }
    }
}

static void bt_refresh_ui(bool force)
{
    if (!g_bt_toggle_lbl) return;
    shelf_bt_state_t st;
    shelf_bt_get_state(&st);
    g_bt_ui = st;
    if (st.busy) lv_label_set_text(g_bt_toggle_lbl, "处理中…");
    else lv_label_set_text(g_bt_toggle_lbl, st.enabled ? "已开启" : "已关闭");
    lv_obj_set_style_text_color(g_bt_toggle_lbl,
                                lv_color_hex(st.enabled ? LIGHT_PRIMARY : LIGHT_MUTED), 0);
    if (g_bt_dac_lbl) {
        lv_label_set_text(g_bt_dac_lbl,
                          st.busy ? "处理中…" : st.dac_mode ? "已开启" : "关闭");
        lv_obj_set_style_text_color(g_bt_dac_lbl,
                                    lv_color_hex(st.dac_mode ? 0x237E65 : LIGHT_MUTED), 0);
    }
    bool tx_on = st.transmit_enabled || st.transmit_active;
    if (g_bt_transmit_lbl) {
        lv_label_set_text(g_bt_transmit_lbl,
                          st.dac_mode ? "不可用" :
                          st.busy ? "处理中…" : tx_on ? "已开启" : "关闭");
        lv_obj_set_style_text_color(g_bt_transmit_lbl,
                                    lv_color_hex(st.dac_mode ? LIGHT_MUTED :
                                                 tx_on ? 0x237E65 : LIGHT_MUTED), 0);
    }
    if (g_bt_transmit_sub) {
        char sub[128];
        if (st.dac_mode)
            snprintf(sub, sizeof(sub), "DAC 模式中不可用");
        else if (st.transmit_active)
            snprintf(sub, sizeof(sub), "正在发射到：%s",
                     st.conn_name[0] ? st.conn_name : st.conn_mac);
        else if (st.transmit_enabled && !st.audio_connected)
            snprintf(sub, sizeof(sub), "等待连接耳机 / 音箱后自动输出");
        else
            snprintf(sub, sizeof(sub), "输出本地音乐到已连接蓝牙耳机 / 音箱");
        lv_label_set_text(g_bt_transmit_sub, sub);
    }
    if (g_bt_status_lbl) {
        char buf[192];
        if (st.dac_mode) {
            if (st.dac_receiving) {
                snprintf(buf, sizeof(buf), "蓝牙 DAC 正在接收%s%s",
                         st.conn_name[0] ? "：" : "", st.conn_name[0] ? st.conn_name : st.dac_mac);
            } else {
                snprintf(buf, sizeof(buf), "蓝牙 DAC 已开启 · 在手机上连接 Shelf BT DAC");
            }
        } else if (st.transmit_active) {
            snprintf(buf, sizeof(buf), "蓝牙发射中：正在输出到 %s",
                     st.conn_name[0] ? st.conn_name : st.conn_mac);
        } else if (st.transmit_enabled && !st.audio_connected) {
            snprintf(buf, sizeof(buf), "蓝牙发射待连接：请扫描并连接耳机 / 音箱");
        } else if (st.audio_connected) {
            snprintf(buf, sizeof(buf), "蓝牙音频已连接：%s",
                     st.conn_name[0] ? st.conn_name : st.conn_mac);
        } else if (st.connected) {
            snprintf(buf, sizeof(buf), "已连接设备：%s（未建立音频输出）",
                     st.conn_name[0] ? st.conn_name : st.conn_mac);
        } else if (st.enabled) {
            snprintf(buf, sizeof(buf), "蓝牙已开启，未连接音频设备");
        } else {
            snprintf(buf, sizeof(buf), "蓝牙已关闭");
        }
        lv_label_set_text(g_bt_status_lbl, buf);
    }
    if (g_bt_hint_lbl) {
        const char * msg = st.message[0] ? st.message :
                           st.busy ? "请稍候…" :
                           st.scanning ? "正在扫描附近蓝牙设备…" :
                           st.enabled && !st.dac_mode ? "点“扫描设备”，再点设备进行配对/连接" :
                           st.enabled && st.dac_mode ? "手机配对后音频经本机 DAC 播放" :
                           "开启蓝牙后可扫描、配对耳机/音箱";
        lv_label_set_text(g_bt_hint_lbl, msg);
    }
    bool show_now = st.dac_mode;
    if (show_now != g_bt_now_shown) {
        g_bt_now_shown = show_now;
        bt_layout_now_card(show_now);
    }
    if (show_now) {
        char text[192];
        const char * peer = st.conn_name[0] ? st.conn_name : st.dac_mac;
        if (st.dac_receiving || st.connected || peer[0])
            snprintf(text, sizeof(text), "接收自：%s", peer[0] ? peer : "等待手机连接");
        else
            snprintf(text, sizeof(text), "蓝牙 DAC · 等待手机连接");
        if (g_bt_now_source) lv_label_set_text(g_bt_now_source, text);
        if (g_bt_now_title)
            lv_label_set_text(g_bt_now_title,
                              st.dac_title[0] ? st.dac_title : "等待手机播放音乐");
        if (g_bt_now_sub) {
            if (st.dac_artist[0] || st.dac_album[0]) {
                snprintf(text, sizeof(text), "%s%s%s", st.dac_artist,
                         st.dac_artist[0] && st.dac_album[0] ? " · " : "", st.dac_album);
            } else if (st.dac_phone_control) {
                snprintf(text, sizeof(text), "在手机上播放音乐可显示歌曲信息与封面");
            } else {
                snprintf(text, sizeof(text), "等待手机 AVRCP 媒体信息…");
            }
            lv_label_set_text(g_bt_now_sub, text);
        }
        if (g_bt_now_play_lbl)
            lv_label_set_text(g_bt_now_play_lbl,
                              strcmp(st.dac_status, "playing") == 0 ? "暂停" : "播放");
        bt_update_art(st.dac_art_path);
    } else {
        bt_update_art("");
    }
    uint32_t sig = bt_calc_sig(&st);
    if (!force && sig == g_bt_sig) return;
    g_bt_sig = sig;
    if (!g_bt_list) return;
    lv_obj_clean(g_bt_list);
    int y = 0;
    int shown = 0;
    for (int i = 0; i < st.dev_count; i++) {
        const shelf_bt_dev_t * d = &st.devs[i];
        lv_obj_t * row = ui_obj(g_bt_list, 0, y, 448, 62);
        lv_obj_add_flag(row, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_clear_flag(row, LV_OBJ_FLAG_GESTURE_BUBBLE);
        lv_obj_set_style_bg_color(row, lv_color_hex(LIGHT_PRIMARY), 0);
        lv_obj_set_style_bg_opa(row, d->connected ? 24 : 8, 0);
        lv_obj_set_style_radius(row, 16, 0);
        lv_obj_add_event_cb(row, bt_dev_clicked_cb, LV_EVENT_SHORT_CLICKED,
                            (void *) (intptr_t) i);
        lv_obj_t * name = lv_label_create(row);
        lv_label_set_text(name, d->name[0] ? d->name : d->mac);
        set_font(name, g_font_14);
        lv_label_set_long_mode(name, LV_LABEL_LONG_MODE_DOTS);
        lv_obj_set_style_text_color(name, lv_color_hex(LIGHT_INK), 0);
        lv_obj_set_pos(name, 16, 8);
        lv_obj_set_size(name, 300, 22);
        char sub[96];
        snprintf(sub, sizeof(sub), "%s · %s", d->mac,
                 d->connected ? "已连接" : d->paired ? "已配对" : "未配对");
        lv_obj_t * sl = lv_label_create(row);
        lv_label_set_text(sl, sub);
        set_font(sl, g_font_12);
        lv_obj_set_style_text_color(sl, lv_color_hex(LIGHT_MUTED), 0);
        lv_obj_set_pos(sl, 16, 34);
        lv_obj_t * act = lv_label_create(row);
        lv_label_set_text(act, d->connected ? "断开" : d->paired ? "连接" : "配对");
        set_font(act, g_font_12);
        lv_obj_set_style_text_color(act, lv_color_hex(d->connected ? LIGHT_PRIMARY : LIGHT_MUTED), 0);
        lv_obj_set_style_text_align(act, LV_TEXT_ALIGN_RIGHT, 0);
        lv_obj_set_pos(act, 336, 20);
        lv_obj_set_size(act, 56, 20);
        if (d->paired) {
            lv_obj_t * rm = ui_obj(row, 392, 8, 48, 48);
            lv_obj_add_flag(rm, LV_OBJ_FLAG_CLICKABLE);
            lv_obj_clear_flag(rm, LV_OBJ_FLAG_GESTURE_BUBBLE);
            lv_obj_set_style_bg_color(rm, lv_color_hex(LIGHT_SURFACE), 0);
            lv_obj_set_style_bg_opa(rm, LV_OPA_COVER, 0);
            lv_obj_set_style_bg_opa(rm, 24, LV_PART_MAIN | LV_STATE_PRESSED);
            lv_obj_set_style_radius(rm, 24, 0);
            lv_obj_add_event_cb(rm, bt_dev_remove_cb, LV_EVENT_SHORT_CLICKED,
                                (void *) (intptr_t) i);
            lv_obj_t * rl = shelf_icon_create(rm, "delete", 12, 12, 24);
            lv_obj_set_style_image_recolor(rl, lv_color_hex(LIGHT_ERROR), 0);
            lv_obj_set_style_image_recolor_opa(rl, LV_OPA_COVER, 0);
        }
        y += 70;
        shown++;
    }
    if (shown == 0) {
        lv_obj_t * empty = lv_label_create(g_bt_list);
        const char * msg = st.dac_mode ? "DAC 模式中：请在手机蓝牙列表选择 Shelf BT DAC" :
                           st.enabled ? (st.scanning ? "正在扫描附近蓝牙设备…" : "点上方“扫描设备”查找耳机/音箱")
                                      : "先开启蓝牙";
        lv_label_set_text(empty, msg);
        set_font(empty, g_font_12);
        lv_obj_set_style_text_color(empty, lv_color_hex(LIGHT_MUTED), 0);
        lv_obj_set_style_text_align(empty, LV_TEXT_ALIGN_CENTER, 0);
        lv_obj_set_pos(empty, 0, 70);
        lv_obj_set_size(empty, 448, 60);
    }
    lv_obj_t * spacer = ui_obj(g_bt_list, 0, y + 10, 1, 30);
    lv_obj_clear_flag(spacer, LV_OBJ_FLAG_CLICKABLE);
}

static void bt_codec_open_cb(lv_event_t * e)
{
    lv_event_stop_bubbling(e);
    nav_push(g_page);
    request_page(PAGE_BT_CODEC);
}

static void build_bt_page(void)
{
    build_header("蓝牙", "连接、蓝牙发射与蓝牙 DAC 接收");

    lv_obj_t * toggle = ui_obj(g_root, 20, 134, 440, 52);
    lv_obj_add_flag(toggle, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(toggle, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_set_style_bg_color(toggle, lv_color_hex(0xFAF9FC), 0);
    lv_obj_set_style_bg_opa(toggle, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(toggle, 16, 0);
    lv_obj_add_event_cb(toggle, bt_toggle_cb, LV_EVENT_SHORT_CLICKED, NULL);
    lv_obj_t * t1 = lv_label_create(toggle);
    lv_label_set_text(t1, "蓝牙");
    set_font(t1, g_font_14);
    lv_obj_set_style_text_color(t1, lv_color_hex(LIGHT_INK), 0);
    lv_obj_set_pos(t1, 22, 6);
    lv_obj_t * t2 = lv_label_create(toggle);
    lv_label_set_text(t2, "扫描、配对与管理蓝牙设备");
    set_font(t2, g_font_12);
    lv_obj_set_style_text_color(t2, lv_color_hex(LIGHT_MUTED), 0);
    lv_obj_set_pos(t2, 22, 27);
    g_bt_toggle_lbl = lv_label_create(toggle);
    lv_label_set_text(g_bt_toggle_lbl, "已关闭");
    set_font(g_bt_toggle_lbl, g_font_14);
    lv_obj_set_style_text_align(g_bt_toggle_lbl, LV_TEXT_ALIGN_RIGHT, 0);
    lv_obj_set_pos(g_bt_toggle_lbl, 300, 13);
    lv_obj_set_size(g_bt_toggle_lbl, 120, 22);

    lv_obj_t * dac = ui_obj(g_root, 20, 192, 440, 58);
    lv_obj_add_flag(dac, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(dac, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_set_style_bg_color(dac, lv_color_hex(0xFAF9FC), 0);
    lv_obj_set_style_bg_opa(dac, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(dac, 16, 0);
    lv_obj_add_event_cb(dac, bt_dac_cb, LV_EVENT_SHORT_CLICKED, NULL);
    lv_obj_t * d1 = lv_label_create(dac);
    lv_label_set_text(d1, "蓝牙 DAC（接收模式）");
    set_font(d1, g_font_14);
    lv_obj_set_style_text_color(d1, lv_color_hex(LIGHT_INK), 0);
    lv_obj_set_pos(d1, 22, 6);
    lv_obj_t * d2 = lv_label_create(dac);
    lv_label_set_text(d2, "手机连接本机，经本机 DAC 播放手机音频");
    set_font(d2, g_font_12);
    lv_obj_set_style_text_color(d2, lv_color_hex(LIGHT_MUTED), 0);
    lv_obj_set_pos(d2, 22, 28);
    g_bt_dac_lbl = lv_label_create(dac);
    lv_label_set_text(g_bt_dac_lbl, "关闭");
    set_font(g_bt_dac_lbl, g_font_14);
    lv_obj_set_style_text_align(g_bt_dac_lbl, LV_TEXT_ALIGN_RIGHT, 0);
    lv_obj_set_pos(g_bt_dac_lbl, 300, 16);
    lv_obj_set_size(g_bt_dac_lbl, 120, 22);

    lv_obj_t * tx = ui_obj(g_root, 20, 256, 440, 58);
    lv_obj_add_flag(tx, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(tx, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_set_style_bg_color(tx, lv_color_hex(0xFAF9FC), 0);
    lv_obj_set_style_bg_opa(tx, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(tx, 16, 0);
    lv_obj_add_event_cb(tx, bt_transmit_cb, LV_EVENT_SHORT_CLICKED, NULL);
    lv_obj_t * x1 = lv_label_create(tx);
    lv_label_set_text(x1, "蓝牙发射（耳机 / 音箱）");
    set_font(x1, g_font_14);
    lv_obj_set_style_text_color(x1, lv_color_hex(LIGHT_INK), 0);
    lv_obj_set_pos(x1, 22, 6);
    g_bt_transmit_sub = lv_label_create(tx);
    lv_label_set_text(g_bt_transmit_sub, "输出本地音乐到已连接蓝牙耳机 / 音箱");
    set_font(g_bt_transmit_sub, g_font_12);
    lv_label_set_long_mode(g_bt_transmit_sub, LV_LABEL_LONG_MODE_DOTS);
    lv_obj_set_style_text_color(g_bt_transmit_sub, lv_color_hex(LIGHT_MUTED), 0);
    lv_obj_set_pos(g_bt_transmit_sub, 22, 28);
    lv_obj_set_size(g_bt_transmit_sub, 268, 18);
    g_bt_transmit_lbl = lv_label_create(tx);
    lv_label_set_text(g_bt_transmit_lbl, "关闭");
    set_font(g_bt_transmit_lbl, g_font_14);
    lv_obj_set_style_text_align(g_bt_transmit_lbl, LV_TEXT_ALIGN_RIGHT, 0);
    lv_obj_set_pos(g_bt_transmit_lbl, 300, 16);
    lv_obj_set_size(g_bt_transmit_lbl, 120, 22);

    lv_obj_t * codec = ui_obj(g_root, 20, 320, 440, 58);
    lv_obj_add_flag(codec, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(codec, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_set_style_bg_color(codec, lv_color_hex(0xFAF9FC), 0);
    lv_obj_set_style_bg_opa(codec, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(codec, 16, 0);
    lv_obj_add_event_cb(codec, bt_codec_open_cb, LV_EVENT_SHORT_CLICKED, NULL);
    lv_obj_t * c1 = lv_label_create(codec);
    lv_label_set_text(c1, "蓝牙编码器");
    set_font(c1, g_font_14);
    lv_obj_set_style_text_color(c1, lv_color_hex(LIGHT_INK), 0);
    lv_obj_set_pos(c1, 22, 6);
    lv_obj_t * c2 = lv_label_create(codec);
    lv_label_set_text(c2, "DAC 接收 / 蓝牙发射的编码器偏好");
    set_font(c2, g_font_12);
    lv_obj_set_style_text_color(c2, lv_color_hex(LIGHT_MUTED), 0);
    lv_obj_set_pos(c2, 22, 28);

    g_bt_status_lbl = lv_label_create(g_root);
    lv_label_set_text(g_bt_status_lbl, "蓝牙已关闭");
    set_font(g_bt_status_lbl, g_font_12);
    lv_label_set_long_mode(g_bt_status_lbl, LV_LABEL_LONG_MODE_DOTS);
    lv_obj_set_style_text_color(g_bt_status_lbl, lv_color_hex(LIGHT_INK), 0);
    lv_obj_set_pos(g_bt_status_lbl, 30, 384);
    lv_obj_set_size(g_bt_status_lbl, 420, 20);

    g_bt_now_card = ui_obj(g_root, 16, 408, 448, 124);
    lv_obj_set_style_bg_color(g_bt_now_card, lv_color_hex(0xFAF9FC), 0);
    lv_obj_set_style_bg_opa(g_bt_now_card, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(g_bt_now_card, 20, 0);
    lv_obj_t * cover = ui_obj(g_bt_now_card, 16, 16, 92, 92);
    lv_obj_set_style_bg_color(cover, lv_color_hex(LIGHT_PRIMARY), 0);
    lv_obj_set_style_bg_opa(cover, 8, 0);
    lv_obj_set_style_radius(cover, 14, 0);
    lv_obj_set_style_clip_corner(cover, true, 0);
    g_bt_art_img = lv_image_create(cover);
    lv_obj_set_pos(g_bt_art_img, 0, 0);
    lv_obj_set_size(g_bt_art_img, 92, 92);
    lv_image_set_inner_align(g_bt_art_img, LV_IMAGE_ALIGN_COVER);
    lv_obj_clear_flag(g_bt_art_img, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_flag(g_bt_art_img, LV_OBJ_FLAG_HIDDEN);
    g_bt_art_ph = light_icon(cover, "music_note", 30, 30, 32);
    lv_obj_set_style_opa(g_bt_art_ph, 120, 0);
    lv_obj_center(g_bt_art_ph);

    g_bt_now_source = lv_label_create(g_bt_now_card);
    lv_label_set_text(g_bt_now_source, "接收自：等待手机连接");
    set_font(g_bt_now_source, g_font_12);
    lv_label_set_long_mode(g_bt_now_source, LV_LABEL_LONG_MODE_DOTS);
    lv_obj_set_style_text_color(g_bt_now_source, lv_color_hex(LIGHT_MUTED), 0);
    lv_obj_set_pos(g_bt_now_source, 124, 8);
    lv_obj_set_size(g_bt_now_source, 310, 18);

    g_bt_now_title = lv_label_create(g_bt_now_card);
    lv_label_set_text(g_bt_now_title, "等待手机播放音乐");
    set_font(g_bt_now_title, g_font_18 ? g_font_18 : g_font_14);
    lv_label_set_long_mode(g_bt_now_title, LV_LABEL_LONG_MODE_DOTS);
    lv_obj_set_style_text_color(g_bt_now_title, lv_color_hex(LIGHT_INK), 0);
    lv_obj_set_pos(g_bt_now_title, 124, 28);
    lv_obj_set_size(g_bt_now_title, 310, 24);

    g_bt_now_sub = lv_label_create(g_bt_now_card);
    lv_label_set_text(g_bt_now_sub, "等待手机 AVRCP 媒体信息…");
    set_font(g_bt_now_sub, g_font_12);
    lv_label_set_long_mode(g_bt_now_sub, LV_LABEL_LONG_MODE_DOTS);
    lv_obj_set_style_text_color(g_bt_now_sub, lv_color_hex(LIGHT_MUTED), 0);
    lv_obj_set_pos(g_bt_now_sub, 124, 54);
    lv_obj_set_size(g_bt_now_sub, 310, 18);

    static const char * const btn_texts[3] = { "上一曲", "播放", "下一曲" };
    lv_event_cb_t btn_cbs[3] = { bt_dac_prev_cb, bt_dac_toggle_cb, bt_dac_next_cb };
    for (int i = 0; i < 3; i++) {
        lv_obj_t * btn = ui_obj(g_bt_now_card, 124 + i * 106, 80, 100, 32);
        lv_obj_add_flag(btn, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_clear_flag(btn, LV_OBJ_FLAG_GESTURE_BUBBLE);
        lv_obj_set_style_bg_color(btn, lv_color_hex(LIGHT_SURFACE), 0);
        lv_obj_set_style_bg_opa(btn, LV_OPA_COVER, 0);
        lv_obj_set_style_radius(btn, 12, 0);
        lv_obj_add_event_cb(btn, btn_cbs[i], LV_EVENT_SHORT_CLICKED, NULL);
        lv_obj_t * bl = lv_label_create(btn);
        lv_label_set_text(bl, btn_texts[i]);
        set_font(bl, g_font_12);
        lv_obj_set_style_text_color(bl, lv_color_hex(LIGHT_INK), 0);
        lv_obj_center(bl);
        if (i == 1) g_bt_now_play_lbl = bl;
    }

    g_bt_scan_btn = ui_obj(g_root, 20, 408, 130, 40);
    lv_obj_add_flag(g_bt_scan_btn, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_bg_color(g_bt_scan_btn, lv_color_hex(LIGHT_PRIMARY), 0);
    lv_obj_set_style_bg_opa(g_bt_scan_btn, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(g_bt_scan_btn, 14, 0);
    lv_obj_add_event_cb(g_bt_scan_btn, bt_scan_cb, LV_EVENT_SHORT_CLICKED, NULL);
    lv_obj_t * sl = lv_label_create(g_bt_scan_btn);
    lv_label_set_text(sl, "扫描设备");
    set_font(sl, g_font_12);
    lv_obj_set_style_text_color(sl, lv_color_white(), 0);
    lv_obj_center(sl);

    g_bt_hint_lbl = lv_label_create(g_root);
    lv_label_set_text(g_bt_hint_lbl, "");
    set_font(g_bt_hint_lbl, g_font_12);
    lv_label_set_long_mode(g_bt_hint_lbl, LV_LABEL_LONG_MODE_DOTS);
    lv_obj_set_style_text_color(g_bt_hint_lbl, lv_color_hex(LIGHT_MUTED), 0);
    lv_obj_set_pos(g_bt_hint_lbl, 162, 418);
    lv_obj_set_size(g_bt_hint_lbl, 298, 20);

    g_bt_list = lv_obj_create(g_root);
    lv_obj_remove_style_all(g_bt_list);
    lv_obj_set_pos(g_bt_list, 16, 458);
    lv_obj_set_size(g_bt_list, 448, SHELF_H - 458 - 46);
    lv_obj_set_style_bg_opa(g_bt_list, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(g_bt_list, 0, 0);
    lv_obj_set_style_pad_all(g_bt_list, 0, 0);
    lv_obj_add_flag(g_bt_list, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_clear_flag(g_bt_list, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_set_scroll_dir(g_bt_list, LV_DIR_VER);
    lv_obj_set_scrollbar_mode(g_bt_list, LV_SCROLLBAR_MODE_OFF);

    g_bt_art_shown[0] = '\0';
    g_bt_now_shown = false;
    bt_layout_now_card(false);
    g_bt_sig = 0;
    bt_refresh_ui(true);
}

static void bt_codec_chip_style(lv_obj_t * chip, bool on)
{
    if (!chip) return;
    lv_obj_set_style_bg_color(chip, lv_color_hex(on ? LIGHT_PRIMARY : LIGHT_SURFACE), 0);
    lv_obj_set_style_bg_opa(chip, LV_OPA_COVER, 0);
    lv_obj_t * label = lv_obj_get_child(chip, 0);
    if (label)
        lv_obj_set_style_text_color(label, on ? lv_color_white() : lv_color_hex(LIGHT_INK), 0);
}

static void bt_codec_chip_cb(lv_event_t * e)
{
    lv_event_stop_bubbling(e);
    uintptr_t v = (uintptr_t) lv_event_get_user_data(e);
    bool source = (v & 0x100u) != 0;
    uint32_t bit = (uint32_t) (v & 0xffu);
    uint32_t mask = shelf_bt_codec_mask(source);
    mask ^= bit;
    shelf_bt_codec_set_mask(source, mask);
    lv_obj_t * chip = lv_event_get_target(e);
    bt_codec_chip_style(chip, (shelf_bt_codec_mask(source) & bit) != 0);
}

static lv_obj_t * bt_codec_chip(lv_obj_t * parent, int x, int y,
                                bool source, uint32_t bit, const char * text,
                                bool fixed)
{
    lv_obj_t * chip = ui_obj(parent, x, y, 96, 36);
    lv_obj_set_style_radius(chip, 12, 0);
    if (!fixed) {
        lv_obj_add_flag(chip, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_clear_flag(chip, LV_OBJ_FLAG_GESTURE_BUBBLE);
        lv_obj_add_event_cb(chip, bt_codec_chip_cb, LV_EVENT_SHORT_CLICKED,
                            (void *) (uintptr_t) ((source ? 0x100u : 0u) | bit));
    }
    lv_obj_t * label = lv_label_create(chip);
    lv_label_set_text(label, text);
    set_font(label, g_font_12);
    lv_obj_center(label);
    uint32_t mask = shelf_bt_codec_mask(source);
    bool on = fixed || ((mask & bit) != 0);
    bt_codec_chip_style(chip, on);
    return chip;
}

static void build_bt_codec_page(void)
{
    lv_obj_t * sc = build_db_scroll_page("蓝牙编码器");

    lv_obj_t * s1 = lv_label_create(sc);
    lv_label_set_text(s1, "DAC 接收（手机 → 本机）");
    set_font(s1, g_font_14);
    lv_obj_set_style_text_color(s1, lv_color_hex(LIGHT_INK), 0);
    lv_obj_set_pos(s1, 30, 160);

    lv_obj_t * card1 = ui_obj(sc, 22, 196, 436, 112);
    lv_obj_set_style_bg_color(card1, lv_color_hex(0xFAF9FC), 0);
    lv_obj_set_style_bg_opa(card1, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(card1, 20, 0);
    bt_codec_chip(card1, 16, 16, false, SHELF_BT_CODEC_SBC, "SBC", true);
    bt_codec_chip(card1, 120, 16, false, SHELF_BT_CODEC_AAC, "AAC", false);
    bt_codec_chip(card1, 224, 16, false, SHELF_BT_CODEC_APTX, "aptX", false);
    bt_codec_chip(card1, 328, 16, false, SHELF_BT_CODEC_APTX_HD, "aptX HD", false);
    bt_codec_chip(card1, 16, 60, false, SHELF_BT_CODEC_LDAC, "LDAC", false);

    lv_obj_t * s2 = lv_label_create(sc);
    lv_label_set_text(s2, "蓝牙发射（本机 → 耳机）");
    set_font(s2, g_font_14);
    lv_obj_set_style_text_color(s2, lv_color_hex(LIGHT_INK), 0);
    lv_obj_set_pos(s2, 30, 336);

    lv_obj_t * card2 = ui_obj(sc, 22, 372, 436, 112);
    lv_obj_set_style_bg_color(card2, lv_color_hex(0xFAF9FC), 0);
    lv_obj_set_style_bg_opa(card2, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(card2, 20, 0);
    bt_codec_chip(card2, 16, 16, true, SHELF_BT_CODEC_SBC, "SBC", true);
    bt_codec_chip(card2, 120, 16, true, SHELF_BT_CODEC_SBC_XQ, "SBC-XQ", false);
    bt_codec_chip(card2, 224, 16, true, SHELF_BT_CODEC_AAC, "AAC", false);
    bt_codec_chip(card2, 328, 16, true, SHELF_BT_CODEC_APTX, "aptX", false);
    bt_codec_chip(card2, 16, 60, true, SHELF_BT_CODEC_APTX_HD, "aptX HD", false);
    bt_codec_chip(card2, 120, 60, true, SHELF_BT_CODEC_LDAC, "LDAC", false);

    lv_obj_t * note = lv_label_create(sc);
    lv_label_set_text(note,
        "SBC 始终启用。SBC-XQ 只影响蓝牙发射；当前 BlueALSA 未编译 LHDC，"
        "因此 LHDC 不可用。编码器是偏好列表，由手机/耳机最终选择；"
        "更改后请重新开启蓝牙或重新进入 DAC 模式生效。");
    set_font(note, g_font_12);
    lv_label_set_long_mode(note, LV_LABEL_LONG_MODE_WRAP);
    lv_obj_set_style_text_color(note, lv_color_hex(LIGHT_MUTED), 0);
    lv_obj_set_pos(note, 30, 508);
    lv_obj_set_size(note, 420, 110);
}

static void otg_toggle_cb(lv_event_t * e)
{
    lv_event_stop_bubbling(e);
    shelf_otg_state_t st;
    shelf_otg_get_state(&st);
    shelf_otg_set_enabled(!st.enabled);
}

static void otg_rescan_cb(lv_event_t * e)
{
    lv_event_stop_bubbling(e);
    shelf_otg_rescan();
}

static uint32_t otg_calc_sig(const shelf_otg_state_t * st)
{
    uint32_t h = 2166136261u;
#define OTG_MIX(v) do { h ^= (uint32_t) (v); h *= 16777619u; } while (0)
    OTG_MIX(st->enabled); OTG_MIX(st->count);
    for (int i = 0; i < st->count; i++) {
        for (const char * p = st->drives[i].device; *p; p++) OTG_MIX((unsigned char) *p);
        for (const char * p = st->drives[i].mount; *p; p++) OTG_MIX((unsigned char) *p);
    }
#undef OTG_MIX
    return h;
}

static void otg_refresh_ui(bool force)
{
    if (!g_otg_toggle_lbl) return;
    shelf_otg_state_t st;
    shelf_otg_get_state(&st);
    g_otg_ui = st;
    lv_label_set_text(g_otg_toggle_lbl, st.enabled ? "已开启" : "已关闭");
    lv_obj_set_style_text_color(g_otg_toggle_lbl,
                                lv_color_hex(st.enabled ? LIGHT_PRIMARY : LIGHT_MUTED), 0);
    if (g_otg_status_lbl) {
        char buf[160];
        if (!st.enabled) snprintf(buf, sizeof(buf), "OTG 外接存储已关闭");
        else if (st.count > 0) snprintf(buf, sizeof(buf), "已挂载 %d 个 USB 存储（文件应用 → 存储卡 → USB1…）", st.count);
        else snprintf(buf, sizeof(buf), "等待插入 USB 存储设备（使用 OTG 转接头）");
        lv_label_set_text(g_otg_status_lbl, buf);
    }
    uint32_t sig = otg_calc_sig(&st);
    if (!force && sig == g_otg_sig) return;
    g_otg_sig = sig;
    if (!g_otg_list) return;
    lv_obj_clean(g_otg_list);
    int y = 0;
    for (int i = 0; i < st.count; i++) {
        const shelf_otg_drive_t * d = &st.drives[i];
        lv_obj_t * row = ui_obj(g_otg_list, 0, y, 448, 66);
        lv_obj_set_style_bg_color(row, lv_color_hex(0xFAF9FC), 0);
        lv_obj_set_style_bg_opa(row, LV_OPA_COVER, 0);
        lv_obj_set_style_radius(row, 16, 0);
        lv_obj_t * name = lv_label_create(row);
        char tb[96];
        snprintf(tb, sizeof(tb), "%s（%s）", d->label[0] ? d->label : "USB 存储", d->device);
        lv_label_set_text(name, tb);
        set_font(name, g_font_14);
        lv_obj_set_style_text_color(name, lv_color_hex(LIGHT_INK), 0);
        lv_obj_set_pos(name, 16, 10);
        lv_obj_t * sub = lv_label_create(row);
        snprintf(tb, sizeof(tb), "%s · 挂载于 %s", d->fstype, d->mount);
        lv_label_set_text(sub, tb);
        set_font(sub, g_font_12);
        lv_obj_set_style_text_color(sub, lv_color_hex(LIGHT_MUTED), 0);
        lv_obj_set_pos(sub, 16, 38);
        y += 72;
    }
    if (st.count == 0) {
        lv_obj_t * empty = lv_label_create(g_otg_list);
        lv_label_set_text(empty, st.enabled ? "未检测到 USB 存储\n插入 U 盘/移动硬盘后会自动挂载" : "OTG 外接存储已关闭");
        set_font(empty, g_font_12);
        lv_obj_set_style_text_align(empty, LV_TEXT_ALIGN_CENTER, 0);
        lv_obj_set_style_text_color(empty, lv_color_hex(LIGHT_MUTED), 0);
        lv_obj_set_pos(empty, 0, 60);
        lv_obj_set_size(empty, 448, 60);
    }
    lv_obj_t * spacer = ui_obj(g_otg_list, 0, y + 10, 1, 30);
    lv_obj_clear_flag(spacer, LV_OBJ_FLAG_CLICKABLE);
}

static lv_obj_t * g_airplay_status_lbl;
static lv_obj_t * g_dlna_status_lbl;

static void receiver_status_refresh(void)
{
    if (g_airplay_status_lbl)
        lv_label_set_text(g_airplay_status_lbl,
                          shelf_airplay_is_active() ? "已开启" : "已关闭");
    if (g_dlna_status_lbl)
        lv_label_set_text(g_dlna_status_lbl,
                          shelf_dlna_is_active() ? "已开启" : "已关闭");
}

static void receiver_row_cb(lv_event_t * e)
{
    int which = (int) (intptr_t) lv_event_get_user_data(e);
    bool ok = true;
    const char * msg = NULL;
    if (which == 0) {
        if (shelf_airplay_is_active()) {
            shelf_airplay_stop();
            msg = "AirPlay 已关闭";
        } else {
            ok = shelf_airplay_start("Shelf");
            msg = ok ? "AirPlay 已开启，等待手机/电脑投送" : "AirPlay 开启失败";
        }
    } else {
        if (shelf_dlna_is_active()) {
            shelf_dlna_stop();
            msg = "DLNA 已关闭";
        } else {
            ok = shelf_dlna_start();
            msg = ok ? "DLNA 已开启，等待设备投送" : "DLNA 开启失败";
        }
    }
    receiver_status_refresh();
    if (msg) shelf_ui_toast(msg, ok ? 1800 : 2400);
}

static void build_receivers_page(void)
{
    lv_obj_t * sc = build_db_scroll_page("接收服务");
    g_airplay_status_lbl = NULL;
    g_dlna_status_lbl = NULL;

    const struct {
        const char * title;
        const char * sub;
        bool active;
        int id;
    } rows[2] = {
        { "AirPlay 接收", "iPhone / iPad / Mac 隔空投送到本机播放", shelf_airplay_is_active(), 0 },
        { "DLNA 接收", "手机或电脑通过 DLNA/UPnP 投送到本机播放", shelf_dlna_is_active(), 1 },
    };

    for (int i = 0; i < 2; i++) {
        lv_obj_t * row = ui_obj(sc, 22, 218 + i * 100, 436, 88);
        lv_obj_add_flag(row, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_clear_flag(row, LV_OBJ_FLAG_GESTURE_BUBBLE);
        light_surface(row, rows[i].active ? LIGHT_SELECTED : 0xFAF9FC, 24);
        lv_obj_add_event_cb(row, receiver_row_cb, LV_EVENT_SHORT_CLICKED,
                            (void *) (intptr_t) rows[i].id);

        lv_obj_t * title = lv_label_create(row);
        lv_label_set_text(title, rows[i].title);
        set_font(title, g_font_18 ? g_font_18 : g_font_14);
        lv_obj_set_style_text_color(title, lv_color_hex(LIGHT_INK), 0);
        lv_obj_set_pos(title, 22, 14);

        lv_obj_t * sub = lv_label_create(row);
        lv_label_set_text(sub, rows[i].sub);
        set_font(sub, g_font_12);
        lv_label_set_long_mode(sub, LV_LABEL_LONG_MODE_DOTS);
        lv_obj_set_size(sub, 300, 18);
        lv_obj_set_style_text_color(sub, lv_color_hex(LIGHT_MUTED), 0);
        lv_obj_set_pos(sub, 22, 48);

        lv_obj_t * st = lv_label_create(row);
        lv_label_set_text(st, rows[i].active ? "已开启" : "已关闭");
        set_font(st, g_font_14);
        lv_obj_set_style_text_color(st, lv_color_hex(rows[i].active ? LIGHT_PRIMARY : LIGHT_MUTED), 0);
        lv_obj_set_pos(st, 344, 30);
        if (i == 0) g_airplay_status_lbl = st;
        else g_dlna_status_lbl = st;
    }

    lv_obj_t * desc = lv_label_create(sc);
    lv_label_set_text(desc,
        "开启后，本机会作为接收端出现在同一 Wi-Fi 局域网中。"
        "播放时自动接管音频输出；AirPlay 与 DLNA 互斥。");
    set_font(desc, g_font_14);
    lv_label_set_long_mode(desc, LV_LABEL_LONG_MODE_WRAP);
    lv_obj_set_style_text_color(desc, lv_color_hex(LIGHT_MUTED), 0);
    lv_obj_set_pos(desc, 28, 438);
    lv_obj_set_size(desc, 424, 72);

    lv_obj_t * note = lv_label_create(sc);
    lv_label_set_text(note,
        "提示：需先连接 Wi-Fi；AirPlay 为 AirPlay 1/RAOP 接收。"
        "DLNA 仅接收音频，不做媒体服务器。");
    set_font(note, g_font_12);
    lv_label_set_long_mode(note, LV_LABEL_LONG_MODE_WRAP);
    lv_obj_set_style_text_color(note, lv_color_hex(LIGHT_MUTED), 0);
    lv_obj_set_pos(note, 28, 520);
    lv_obj_set_size(note, 424, 56);
}

static void build_otg_page(void)
{
    build_header("USB OTG", "读取外接存储（U 盘 / 移动硬盘）");

    lv_obj_t * toggle = ui_obj(g_root, 20, 140, 440, 68);
    lv_obj_add_flag(toggle, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(toggle, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_set_style_bg_color(toggle, lv_color_hex(0xFAF9FC), 0);
    lv_obj_set_style_bg_opa(toggle, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(toggle, 20, 0);
    lv_obj_add_event_cb(toggle, otg_toggle_cb, LV_EVENT_SHORT_CLICKED, NULL);
    lv_obj_t * t1 = lv_label_create(toggle);
    lv_label_set_text(t1, "读取外接存储");
    set_font(t1, g_font_18 ? g_font_18 : g_font_14);
    lv_obj_set_style_text_color(t1, lv_color_hex(LIGHT_INK), 0);
    lv_obj_set_pos(t1, 22, 12);
    lv_obj_t * t2 = lv_label_create(toggle);
    lv_label_set_text(t2, "NormalDRP 主机模式 · 挂载为存储卡 USB1…USB4");
    set_font(t2, g_font_12);
    lv_obj_set_style_text_color(t2, lv_color_hex(LIGHT_MUTED), 0);
    lv_obj_set_pos(t2, 22, 40);
    g_otg_toggle_lbl = lv_label_create(toggle);
    lv_label_set_text(g_otg_toggle_lbl, "已开启");
    set_font(g_otg_toggle_lbl, g_font_14);
    lv_obj_set_style_text_align(g_otg_toggle_lbl, LV_TEXT_ALIGN_RIGHT, 0);
    lv_obj_set_pos(g_otg_toggle_lbl, 300, 22);
    lv_obj_set_size(g_otg_toggle_lbl, 120, 22);

    lv_obj_t * rescan = ui_obj(g_root, 20, 222, 132, 42);
    lv_obj_add_flag(rescan, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_bg_color(rescan, lv_color_hex(LIGHT_PRIMARY), 0);
    lv_obj_set_style_bg_opa(rescan, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(rescan, 14, 0);
    lv_obj_add_event_cb(rescan, otg_rescan_cb, LV_EVENT_SHORT_CLICKED, NULL);
    lv_obj_t * rl = lv_label_create(rescan);
    lv_label_set_text(rl, "重新扫描");
    set_font(rl, g_font_12);
    lv_obj_set_style_text_color(rl, lv_color_white(), 0);
    lv_obj_center(rl);

    g_otg_status_lbl = lv_label_create(g_root);
    lv_label_set_text(g_otg_status_lbl, "");
    set_font(g_otg_status_lbl, g_font_12);
    lv_label_set_long_mode(g_otg_status_lbl, LV_LABEL_LONG_MODE_DOTS);
    lv_obj_set_style_text_color(g_otg_status_lbl, lv_color_hex(LIGHT_MUTED), 0);
    lv_obj_set_pos(g_otg_status_lbl, 166, 234);
    lv_obj_set_size(g_otg_status_lbl, 296, 20);

    lv_obj_t * hint = lv_label_create(g_root);
    lv_label_set_text(hint, "支持 FAT32 / exFAT（NTFS 视内核驱动，可能只读）。\n挂载后可在“文件”应用 → 存储卡 中打开 USB1… 目录播放音视频。");
    set_font(hint, g_font_12);
    lv_label_set_long_mode(hint, LV_LABEL_LONG_MODE_WRAP);
    lv_obj_set_style_text_color(hint, lv_color_hex(LIGHT_MUTED), 0);
    lv_obj_set_pos(hint, 28, 278);
    lv_obj_set_size(hint, 424, 44);

    g_otg_list = lv_obj_create(g_root);
    lv_obj_remove_style_all(g_otg_list);
    lv_obj_set_pos(g_otg_list, 16, 336);
    lv_obj_set_size(g_otg_list, 448, SHELF_H - 336 - 46);
    lv_obj_set_style_bg_opa(g_otg_list, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(g_otg_list, 0, 0);
    lv_obj_set_style_pad_all(g_otg_list, 0, 0);
    lv_obj_add_flag(g_otg_list, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_clear_flag(g_otg_list, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_set_scroll_dir(g_otg_list, LV_DIR_VER);
    lv_obj_set_scrollbar_mode(g_otg_list, LV_SCROLLBAR_MODE_OFF);

    g_otg_sig = 0;
    otg_refresh_ui(true);
}


static void lock_refresh_labels(void)
{
    if (!g_lock_toggle_lbl) return;
    bool on = shelf_lockscreen_enabled_get();
    lv_label_set_text(g_lock_toggle_lbl, on ? "已开启" : "已关闭");
    lv_obj_set_style_text_color(g_lock_toggle_lbl,
                                lv_color_hex(on ? 0x237E65 : LIGHT_MUTED), 0);
}

static void lock_toggle_cb(lv_event_t * e)
{
    lv_event_stop_bubbling(e);
    shelf_lockscreen_set_enabled(!shelf_lockscreen_enabled_get());
    lock_refresh_labels();
}

static void lock_now_cb(lv_event_t * e)
{
    lv_event_stop_bubbling(e);
    shelf_ime_hide();
    shelf_lockscreen_lock_now();
}

static void build_lock_page(void)
{
    build_header("锁屏", "锁屏时钟、日期与上滑解锁");

    lv_obj_t * row = ui_obj(g_root, 20, 150, 440, 78);
    lv_obj_add_flag(row, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(row, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_set_style_bg_color(row, lv_color_hex(0xFAF9FC), 0);
    lv_obj_set_style_bg_opa(row, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(row, 18, 0);
    lv_obj_add_event_cb(row, lock_toggle_cb, LV_EVENT_SHORT_CLICKED, NULL);
    lv_obj_t * t = lv_label_create(row);
    lv_label_set_text(t, "熄屏时自动锁定");
    set_font(t, g_font_14);
    lv_obj_set_style_text_color(t, lv_color_hex(LIGHT_INK), 0);
    lv_obj_set_pos(t, 22, 10);
    lv_obj_t * s = lv_label_create(row);
    lv_label_set_text(s, "关闭后仅熄灭屏幕，点亮后直接回到之前界面");
    set_font(s, g_font_12);
    lv_obj_set_style_text_color(s, lv_color_hex(LIGHT_MUTED), 0);
    lv_obj_set_pos(s, 22, 34);
    g_lock_toggle_lbl = lv_label_create(row);
    lv_label_set_text(g_lock_toggle_lbl, "已开启");
    set_font(g_lock_toggle_lbl, g_font_14);
    lv_obj_set_style_text_align(g_lock_toggle_lbl, LV_TEXT_ALIGN_RIGHT, 0);
    lv_obj_set_pos(g_lock_toggle_lbl, 300, 26);
    lv_obj_set_size(g_lock_toggle_lbl, 120, 22);

    lv_obj_t * now = ui_obj(g_root, 20, 242, 440, 78);
    lv_obj_add_flag(now, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(now, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_set_style_bg_color(now, lv_color_hex(LIGHT_PRIMARY), 0);
    lv_obj_set_style_bg_opa(now, 220, 0);
    lv_obj_set_style_radius(now, 18, 0);
    lv_obj_add_event_cb(now, lock_now_cb, LV_EVENT_SHORT_CLICKED, NULL);
    lv_obj_t * nt = lv_label_create(now);
    lv_label_set_text(nt, "立即锁屏");
    set_font(nt, g_font_18 ? g_font_18 : g_font_14);
    lv_obj_set_style_text_color(nt, lv_color_white(), 0);
    lv_obj_set_pos(nt, 22, 14);
    lv_obj_t * ns = lv_label_create(now);
    lv_label_set_text(ns, "显示大号时钟与日期，向上滑动解锁");
    set_font(ns, g_font_12);
    lv_obj_set_style_text_color(ns, lv_color_hex(0xFFFFFF), 0);
    lv_obj_set_pos(ns, 22, 44);

    lv_obj_t * info = ui_obj(g_root, 20, 340, 440, 250);
    lv_obj_set_style_bg_color(info, lv_color_hex(LIGHT_PRIMARY), 0);
    lv_obj_set_style_bg_opa(info, 8, 0);
    lv_obj_set_style_radius(info, 18, 0);
    lv_obj_t * it = lv_label_create(info);
    lv_label_set_text(it, "锁屏说明");
    set_font(it, g_font_14);
    lv_obj_set_style_text_color(it, lv_color_hex(LIGHT_INK), 0);
    lv_obj_set_pos(it, 22, 18);
    lv_obj_t * body = lv_label_create(info);
    lv_label_set_text(body,
        "· 电源键短按：锁定并熄灭屏幕；再按任意键或触摸屏幕点亮，\n"
        "  在锁屏界面向上滑动（或点「上滑解锁」）进入桌面。\n"
        "· 锁屏界面显示当前时间、日期、电量/充电状态与正在播放的歌曲。\n"
        "· 锁屏状态下仍可用机身音量键 / 播放键控制音乐。\n"
        "· 长按电源键约 2 秒仍可直接关机。\n"
        "· 设置保存在卡上 lockscreen.cfg，可随时关闭「熄屏时自动锁定」。");
    set_font(body, g_font_12);
    lv_obj_set_style_text_color(body, lv_color_hex(LIGHT_MUTED), 0);
    lv_obj_set_style_text_line_space(body, 9, 0);
    lv_label_set_long_mode(body, LV_LABEL_LONG_MODE_WRAP);
    lv_obj_set_pos(body, 22, 52);
    lv_obj_set_size(body, 396, 180);

    lock_refresh_labels();
}

static void app_settings_tick(void)
{
    if (g_page == PAGE_WIFI) {
        wifi_refresh_ui(false);
        return;
    }
    if (g_page == PAGE_BT) {
        bt_refresh_ui(false);
        return;
    }
    if (g_page == PAGE_OTG) {
        // Refresh state if the global poll mounted/unmounted a drive.
        otg_refresh_ui(false);
        return;
    }
    if (g_page != PAGE_AUDIO) return;
    uint32_t now = lv_tick_get();
    if (now - g_last_refresh < 500) return;
    g_last_refresh = now;
    audio_output_refresh();
}

void shelf_settings_open_database(void)
{
    g_initial_page = PAGE_DATABASE;
}

static const shelf_app_ops_t g_settings_ops = {
    .id = "settings",
    .create = app_settings_create,
    .tick = app_settings_tick,
    .destroy = app_settings_destroy,
};
SHELF_APP_REGISTER(g_settings_ops);

#ifdef HOST_PREVIEW
void shelf_settings_preview_scroll(int y)
{
    if (!g_set_scroll) return;
    lv_obj_scroll_to_y(g_set_scroll, y, LV_ANIM_OFF);
    shelf_log("settings UI: preview scroll y=%d",
              (int) lv_obj_get_scroll_y(g_set_scroll));
}
#endif
