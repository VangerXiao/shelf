#define _GNU_SOURCE
#include "shelf_light.h"
#include "shelf_app_api.h"
#include "shelf_audio.h"
#include "shelf_audioc.h"
#include "shelf_adb.h"
#include "shelf_airplay.h"
#include "shelf_dlna.h"
#include "shelf_mass_storage.h"
#include "shelf_mtp.h"
#include "shelf_receivers.h"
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
#include "shelf_timezone.h"
#include "shelf_otg.h"
#include "shelf_wifi.h"
#include "shelf_wps.h"
#include "shelf_wps_xml.h"
#include "shelf_image.h"
#include "shelf_icon.h"
#include "shelf_lyrics.h"
#include "shelf_lyrics_view.h"
#include "shelf_persist.h"
#include "shelf_power.h"
#include "misc/cache/instance/lv_image_cache.h"

#include <dirent.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
#include "cjson/cJSON.h"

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
    PAGE_VOLUME,
    PAGE_GAIN_MODE,
    PAGE_DISPLAY,
    PAGE_PLAY,
    PAGE_ARTIST,
    PAGE_MUSIC_UI,
    PAGE_WPS,
    PAGE_WPS_XML,
    PAGE_KEYS,
    PAGE_WIFI,
    PAGE_WIFI_SETTINGS,
    PAGE_BT,
    PAGE_BT_DAC,
    PAGE_BT_SETTINGS,
    PAGE_BT_CODEC,
    PAGE_OTG,
    PAGE_MORE_CONN,
    PAGE_LOCK,
    PAGE_PERSONALIZE,
    PAGE_PERSONALIZE_MORE,
    PAGE_REGION,
    PAGE_TIME_MANUAL,
    PAGE_TIMEZONE_LIST,
    PAGE_LYRICS,
    PAGE_EQ_MENU,
    PAGE_FX_MENU,
    PAGE_AUDIO_MENU,
    PAGE_DATABASE,
    PAGE_PERSIST,
    PAGE_PERSIST_APP,
    PAGE_PERSIST_ITEM,
    PAGE_DEVELOPER,
    PAGE_DEV_COVER_LOAD,
    PAGE_DEV_PERF,
    PAGE_DEV_ADB,
    PAGE_STORAGE,
    PAGE_MTP,
    PAGE_UI_TRANSITION,
    PAGE_ICON_PACKS,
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
static const char * const g_gain_mode_titles[] = {"超低", "标准", "高"};
static const char * const g_gain_mode_subs[] = {
    "启用更低的增益效果",
    "默认增益",
    "启用高增益",
};

static lv_obj_t * g_root;
static lv_obj_t * g_volume_slider;
static lv_obj_t * g_volume_slider_zone;
static lv_obj_t * g_volume_value;
static lv_obj_t * g_volume_max_slider;
static lv_obj_t * g_desktop_opa_track;
static lv_obj_t * g_desktop_opa_knob;
static lv_obj_t * g_desktop_blur_panel;
static lv_obj_t * g_desktop_blur_slider;
static lv_obj_t * g_desktop_blur_value;
static lv_obj_t * g_desktop_icons_track;
static lv_obj_t * g_desktop_icons_knob;
static bool g_more_ui_updating;
static lv_obj_t * g_region_rows[32];
static lv_obj_t * g_region_marks[32];
static lv_obj_t * g_time_hero_clock;
static lv_obj_t * g_time_hero_date;
static lv_obj_t * g_ntp_auto_track;
static lv_obj_t * g_ntp_auto_knob;
static lv_obj_t * g_ntp_sync_panel;
static lv_obj_t * g_ntp_status_lbl;
static lv_obj_t * g_ntp_spinner;
static lv_obj_t * g_ntp_btn_pill;
static lv_obj_t * g_time_manual_sub;
static lv_obj_t * g_time_zone_sub;
static lv_obj_t * g_tman_preview_lbl;
static lv_obj_t * g_tman_val_lbls[5];
static int g_tman_vals[5]; /* year, mon, mday, hour, min */
static bool g_ntp_was_syncing;
static lv_obj_t * g_volume_max_value;
static lv_obj_t * g_volume_boot_track;
static lv_obj_t * g_volume_boot_knob;
static lv_obj_t * g_volume_boot_panel;
static lv_obj_t * g_volume_boot_slider;
static lv_obj_t * g_volume_boot_value;
static lv_obj_t * g_volume_step_slider;
static lv_obj_t * g_volume_step_value;
static lv_obj_t * g_volume_gain_value;
static lv_obj_t * g_gain_mode_rows[3];
static lv_obj_t * g_gain_mode_marks[3];
static lv_obj_t * g_gain_mode_note;
static bool g_volume_ui_updating;
static uint32_t g_volume_ui_sig;
static lv_obj_t * g_display_brightness_slider;
static lv_obj_t * g_display_brightness_value;
static lv_obj_t * g_display_keep_track;
static lv_obj_t * g_display_keep_knob;
static lv_obj_t * g_display_timeout_panel;
static lv_obj_t * g_display_timeout_slider;
static lv_obj_t * g_display_timeout_value;
static lv_obj_t * g_display_smooth_off_track;
static lv_obj_t * g_display_smooth_off_knob;
static lv_obj_t * g_display_two_stage_panel;
static lv_obj_t * g_display_two_stage_track;
static lv_obj_t * g_display_two_stage_knob;
static lv_obj_t * g_display_smooth_on_track;
static lv_obj_t * g_display_smooth_on_knob;
static bool g_display_ui_updating;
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
static lv_obj_t * g_wps_builtin_card;
static lv_obj_t * g_wps_builtin_badge;
static lv_obj_t * g_wps_xml_rows[48];
static lv_obj_t * g_wps_xml_marks[48];
static uint16_t * g_wps_prev_px[48];
static lv_image_dsc_t g_wps_prev_dsc[48];
static uint16_t * g_wps_pers_px;
static lv_image_dsc_t g_wps_pers_dsc;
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
static int g_nav_scroll_y[16];
static int g_nav_sp;
static int g_restore_scroll_y = -1;
static lv_obj_t * g_cur_scroll;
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
static const int g_lazy_ms_vals[8] = { 5, 10, 20, 30, 50, 100, 200, 500 };
static lv_obj_t * g_dev_lazy_pills[8];
static lv_obj_t * g_dev_lazy_lbls[8];
static lv_obj_t * g_dev_lazy_sw_track;
static lv_obj_t * g_dev_lazy_sw_knob;
static lv_obj_t * g_dev_lazy_panel;
static lv_obj_t * g_dev_prefetch_sw_track;
static lv_obj_t * g_dev_prefetch_sw_knob;
static lv_obj_t * g_dev_prefetch_panel;
static lv_obj_t * g_dev_prefetch_rows[2];
static lv_obj_t * g_dev_prefetch_marks[2];
static const int g_prefetch_cnt_vals[3] = { 4, 8, 12 };
static lv_obj_t * g_dev_pcnt_pills[3];
static lv_obj_t * g_dev_pcnt_lbls[3];
static lv_obj_t * g_dev_perf_sw_track;
static lv_obj_t * g_dev_perf_sw_knob;
static lv_obj_t * g_adb_sw_track;
static lv_obj_t * g_adb_sw_knob;
static lv_obj_t * g_adb_status_lbl;
static uint32_t g_adb_sig;
static lv_obj_t * g_storage_sw_track;
static lv_obj_t * g_storage_sw_knob;
static lv_obj_t * g_storage_status_lbl;
static uint32_t g_storage_sig;
static lv_obj_t * g_mtp_dac_sw_track;
static lv_obj_t * g_mtp_dac_sw_knob;
static lv_obj_t * g_mtp_mtp_sw_track;
static lv_obj_t * g_mtp_mtp_sw_knob;
static lv_obj_t * g_mtp_status_lbl;
static uint32_t g_mtp_sig;
static lv_obj_t * g_mtp_rate_pills[SHELF_MTP_RATE_COUNT];
static lv_obj_t * g_mtp_rate_lbls[SHELF_MTP_RATE_COUNT];
static lv_obj_t * g_cover_ph_rows[2];
static lv_obj_t * g_cover_ph_marks[2];
static lv_obj_t * g_bt_dac_show_np_track;
static lv_obj_t * g_bt_dac_show_np_knob;
static lv_obj_t * g_bt_dac_sync_track;
static lv_obj_t * g_bt_dac_sync_knob;
static lv_obj_t * g_bt_dac_lower;
static bool g_bt_dac_lower_open;
static lv_obj_t * g_bt_codec_tracks[6];
static lv_obj_t * g_bt_codec_knobs[6];
static lv_obj_t * g_bt_remember_track;
static lv_obj_t * g_bt_remember_knob;
static lv_obj_t * g_bt_unnamed_track;
static lv_obj_t * g_bt_unnamed_knob;
static lv_obj_t * g_wifi_remember_track;
static lv_obj_t * g_wifi_remember_knob;
static lv_obj_t * g_gh_proxy_track;
static lv_obj_t * g_gh_proxy_knob;
static lv_obj_t * g_gh_proxy_lower;
static lv_obj_t * g_gh_proxy_dots[SHELF_GH_PROXY_COUNT];
static lv_obj_t * g_gh_proxy_custom_card;
static lv_obj_t * g_gh_proxy_custom_ta;
static lv_obj_t * g_gh_proxy_spacer;
static lv_obj_t * g_wifi_settings_scroll;
static bool g_bt_codec_is_source;
static bool g_wifi_lower_open;
static bool g_bt_lower_open;
static bool g_otg_lower_open;
static lv_obj_t * g_lock_master_track;
static lv_obj_t * g_lock_master_knob;
static lv_obj_t * g_lock_lower;
static bool g_lock_lower_open;
static lv_obj_t * g_lock_music_track;
static lv_obj_t * g_lock_music_knob;
static lv_obj_t * g_lock_music_panel;
static bool g_lock_music_open;
static lv_obj_t * g_lock_clock_cards[SHELF_LS_CLOCK_STYLE_COUNT];
static lv_obj_t * g_lock_music_cards[SHELF_LS_MUSIC_STYLE_COUNT];
static bool g_wifi_auto_reconnect = true;
static lv_obj_t * g_wifi_auto_track;
static lv_obj_t * g_wifi_auto_knob;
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
static void build_volume_page(void);
static void build_gain_mode_page(void);
static void build_display_page(void);

static void volume_ui_reset(void)
{
    g_volume_slider = NULL;
    g_volume_slider_zone = NULL;
    g_volume_value = NULL;
    g_volume_max_slider = NULL;
    g_desktop_opa_track = NULL;
    g_desktop_opa_knob = NULL;
    g_desktop_blur_panel = NULL;
    g_desktop_blur_slider = NULL;
    g_desktop_blur_value = NULL;
    g_desktop_icons_track = NULL;
    g_desktop_icons_knob = NULL;
    g_more_ui_updating = false;
    memset(g_region_rows, 0, sizeof(g_region_rows));
    memset(g_region_marks, 0, sizeof(g_region_marks));
    g_time_hero_clock = NULL;
    g_time_hero_date = NULL;
    g_ntp_auto_track = NULL;
    g_ntp_auto_knob = NULL;
    g_ntp_sync_panel = NULL;
    g_ntp_status_lbl = NULL;
    g_ntp_spinner = NULL;
    g_ntp_btn_pill = NULL;
    g_time_manual_sub = NULL;
    g_time_zone_sub = NULL;
    g_tman_preview_lbl = NULL;
    memset(g_tman_val_lbls, 0, sizeof(g_tman_val_lbls));
    g_volume_max_value = NULL;
    g_volume_boot_track = NULL;
    g_volume_boot_knob = NULL;
    g_volume_boot_panel = NULL;
    g_volume_boot_slider = NULL;
    g_volume_boot_value = NULL;
    g_volume_step_slider = NULL;
    g_volume_step_value = NULL;
    g_volume_gain_value = NULL;
    for (int i = 0; i < 3; i++) {
        g_gain_mode_rows[i] = NULL;
        g_gain_mode_marks[i] = NULL;
    }
    g_gain_mode_note = NULL;
    g_volume_ui_updating = false;
    g_volume_ui_sig = 0;
}
static void display_ui_reset(void)
{
    g_display_brightness_slider = NULL;
    g_display_brightness_value = NULL;
    g_display_keep_track = NULL;
    g_display_keep_knob = NULL;
    g_display_timeout_panel = NULL;
    g_display_timeout_slider = NULL;
    g_display_timeout_value = NULL;
    g_display_smooth_off_track = NULL;
    g_display_smooth_off_knob = NULL;
    g_display_two_stage_panel = NULL;
    g_display_two_stage_track = NULL;
    g_display_two_stage_knob = NULL;
    g_display_smooth_on_track = NULL;
    g_display_smooth_on_knob = NULL;
    g_display_ui_updating = false;
}

static void build_play_page(void);
static void build_artist_page(void);
static void build_music_ui_page(void);
static void wps_previews_free(void)
{
    g_wps_builtin_card = NULL;
    g_wps_builtin_badge = NULL;
    for (int i = 0; i < 48; i++) {
        if (g_wps_prev_px[i]) {
            lv_image_cache_drop(&g_wps_prev_dsc[i]);
            free(g_wps_prev_px[i]);
            g_wps_prev_px[i] = NULL;
            memset(&g_wps_prev_dsc[i], 0, sizeof(g_wps_prev_dsc[i]));
        }
        g_wps_xml_rows[i] = NULL;
        g_wps_xml_marks[i] = NULL;
    }
    if (g_wps_pers_px) {
        lv_image_cache_drop(&g_wps_pers_dsc);
        free(g_wps_pers_px);
        g_wps_pers_px = NULL;
        memset(&g_wps_pers_dsc, 0, sizeof(g_wps_pers_dsc));
    }
}

static void build_wps_page(void);
static void build_wps_xml_page(void);
static void build_keys_page(void);
static void build_wifi_page(void);
static void build_bt_page(void);
static void build_wifi_settings_page(void);
static void build_bt_dac_page(void);
static void build_bt_settings_page(void);
static void build_bt_codec_page(void);
static void build_otg_page(void);
static void build_more_conn_page(void);
static void build_lock_page(void);
static void build_personalize_page(void);
static void build_personalize_more_page(void);
static void build_region_page(void);
static void build_time_manual_page(void);
static void build_timezone_list_page(void);
static void build_lyrics_page(void);
static void build_persist_page(void);
static void build_persist_app_page(void);
static void build_persist_item_page(void);
static int g_persist_app_idx;
static int g_persist_item_idx;
static lv_obj_t * g_persist_sw_track;
static lv_obj_t * g_persist_sw_knob;
static lv_obj_t * g_persist_limit_panel;
static lv_obj_t * g_persist_limit_slider;
static lv_obj_t * g_mc_net_icon;
static lv_obj_t * g_mc_net_title;
static lv_obj_t * g_mc_net_sub;
static lv_obj_t * g_airplay_sw_track;
static lv_obj_t * g_airplay_sw_knob;
static lv_obj_t * g_airplay_sub_lbl;
static lv_obj_t * g_airplay_icon_bg;
static lv_obj_t * g_airplay_icon;
static lv_obj_t * g_dlna_sw_track;
static lv_obj_t * g_dlna_sw_knob;
static lv_obj_t * g_dlna_sub_lbl;
static lv_obj_t * g_dlna_icon_bg;
static lv_obj_t * g_dlna_icon;
static lv_obj_t * g_mc_otg_sub_lbl;
static lv_obj_t * g_persist_limit_val;
static lv_obj_t * g_persist_stats_lbl;
static lv_obj_t * g_lyr_size_slider;
static lv_obj_t * g_lyr_size_val_lbl;
static lv_obj_t * g_lyr_split_track;
static lv_obj_t * g_lyr_split_knob;
static lv_obj_t * g_lyr_sub_box;
static lv_obj_t * g_lyr_smart_track;
static lv_obj_t * g_lyr_smart_knob;
static lv_obj_t * g_lyr_syslang_track;
static lv_obj_t * g_lyr_syslang_knob;
static lv_obj_t * g_lyr_subsmall_track;
static lv_obj_t * g_lyr_subsmall_knob;
static lv_obj_t * g_lyr_prev_dim_pri;
static lv_obj_t * g_lyr_prev_dim_sub;
static lv_obj_t * g_lyr_prev_act_pri;
static lv_obj_t * g_lyr_prev_act_sub;
static void build_eq_menu_page(void);
static void build_fx_menu_page(void);
static void build_audio_menu_page(void);
static void build_database_page(void);
static void build_developer_page(void);
static void build_dev_adb_page(void);
static void build_storage_page(void);
static void build_mtp_page(void);
static void build_dev_cover_load_page(void);
static void build_dev_perf_page(void);
static void build_ui_transition_page(void);
static void build_icon_packs_page(void);
static void cover_ph_refresh(void);
static void cover_ph_cb(lv_event_t * e);
static void build_group_page(int group_index);
static void wifi_refresh_ui(bool force);
static void adb_refresh_ui(bool force);
static void storage_refresh_ui(bool force);
static void mtp_refresh_ui(bool force);
static void bt_refresh_ui(bool force);

static lv_obj_t * g_wifi_scroll;
static lv_obj_t * g_wifi_lower;
static lv_obj_t * g_wifi_toggle_lbl;
static lv_obj_t * g_wifi_sw_track;
static lv_obj_t * g_wifi_sw_knob;
static lv_obj_t * g_wifi_spinner;
static bool g_wifi_pending;
static bool g_wifi_pending_target;
static uint32_t g_wifi_pending_ms;
static lv_obj_t * g_wifi_status_lbl;
static lv_obj_t * g_wifi_hint_lbl;
static lv_obj_t * g_wifi_list;
static lv_obj_t * g_wifi_modal;
static lv_obj_t * g_wifi_modal_input;
static char g_wifi_pending_ssid[33];
static uint32_t g_wifi_sig;
static shelf_wifi_state_t g_wifi_ui;

static lv_obj_t * g_bt_scroll;
static lv_obj_t * g_bt_lower;
static lv_obj_t * g_bt_toggle_lbl;
static lv_obj_t * g_bt_sw_track;
static lv_obj_t * g_bt_sw_knob;
static lv_obj_t * g_bt_spinner;
static lv_obj_t * g_bt_scan_spinner;
static lv_obj_t * g_bt_dac_spinner;
static lv_obj_t * g_bt_codec_spinner;
static bool g_bt_pending;
static bool g_bt_pending_target;
static uint32_t g_bt_pending_ms;
static bool g_bt_dac_pending;
static bool g_bt_dac_pending_target;
static uint32_t g_bt_dac_pending_ms;
static lv_obj_t * g_bt_dac_lbl;
static lv_obj_t * g_bt_dac_track;
static lv_obj_t * g_bt_dac_knob;
static lv_obj_t * g_bt_transmit_lbl;
static lv_obj_t * g_bt_tx_track;
static lv_obj_t * g_bt_tx_knob;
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

static lv_obj_t * g_otg_scroll;
static lv_obj_t * g_otg_lower;
static lv_obj_t * g_otg_toggle_lbl;
static lv_obj_t * g_otg_sw_track;
static lv_obj_t * g_otg_sw_knob;
static lv_obj_t * g_otg_status_lbl;
static lv_obj_t * g_otg_list;
static uint32_t g_otg_sig;
static shelf_otg_state_t g_otg_ui;

static lv_obj_t * g_lock_toggle_lbl;
static lv_obj_t * g_lock_sw_track;
static lv_obj_t * g_lock_sw_knob;

static lv_obj_t * g_artist_sw_track[2];
static lv_obj_t * g_artist_sw_knob[2];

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

static void m3_switch_create(lv_obj_t * parent, int x, int y,
                             lv_obj_t ** out_track, lv_obj_t ** out_knob)
{
    lv_obj_t * track = ui_obj(parent, x, y, 52, 32);
    lv_obj_clear_flag(track, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_radius(track, 16, 0);
    lv_obj_set_style_bg_color(track, lv_color_hex(0xDAD4E2), 0);
    lv_obj_set_style_bg_opa(track, LV_OPA_COVER, 0);
    lv_obj_t * knob = ui_obj(track, 3, 3, 26, 26);
    lv_obj_clear_flag(knob, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_radius(knob, 13, 0);
    lv_obj_set_style_bg_color(knob, lv_color_white(), 0);
    lv_obj_set_style_bg_opa(knob, LV_OPA_COVER, 0);
    lv_obj_set_style_shadow_width(knob, 6, 0);
    lv_obj_set_style_shadow_color(knob, lv_color_hex(LIGHT_INK), 0);
    lv_obj_set_style_shadow_opa(knob, 30, 0);
    if (out_track) *out_track = track;
    if (out_knob) *out_knob = knob;
}

static void m3_switch_set_state(lv_obj_t * track, lv_obj_t * knob, bool on, bool disabled)
{
    if (track) {
        lv_obj_set_style_bg_color(track,
            lv_color_hex(disabled ? 0xCBC6D4 : (on ? LIGHT_PRIMARY : 0xDAD4E2)), 0);
        lv_obj_set_style_bg_opa(track, LV_OPA_COVER, 0);
    }
    if (knob) {
        lv_obj_set_x(knob, on ? 23 : 3);
        lv_obj_set_style_bg_color(knob, lv_color_hex(disabled ? 0xF2F0F5 : 0xFFFFFF), 0);
        lv_obj_set_style_bg_opa(knob, disabled ? 210 : LV_OPA_COVER, 0);
    }
}

static void m3_switch_set(lv_obj_t * track, lv_obj_t * knob, bool on)
{
    m3_switch_set_state(track, knob, on, false);
}

static void m3_spinner_anim_exec(void * var, int32_t v)
{
    lv_arc_set_rotation((lv_obj_t *) var, v);
}

static lv_obj_t * m3_spinner_create(lv_obj_t * parent, int x, int y, int size)
{
    lv_obj_t * arc = lv_arc_create(parent);
    lv_obj_remove_style_all(arc);
    lv_obj_set_pos(arc, x, y);
    lv_obj_set_size(arc, size, size);
    lv_arc_set_bg_angles(arc, 0, 360);
    lv_arc_set_angles(arc, 0, 100);
    lv_obj_set_style_arc_width(arc, 3, LV_PART_MAIN);
    lv_obj_set_style_arc_color(arc, lv_color_hex(0xE6E0F0), LV_PART_MAIN);
    lv_obj_set_style_arc_opa(arc, LV_OPA_COVER, LV_PART_MAIN);
    lv_obj_set_style_arc_width(arc, 3, LV_PART_INDICATOR);
    lv_obj_set_style_arc_color(arc, lv_color_hex(LIGHT_PRIMARY), LV_PART_INDICATOR);
    lv_obj_set_style_arc_opa(arc, LV_OPA_COVER, LV_PART_INDICATOR);
    lv_obj_set_style_arc_rounded(arc, true, LV_PART_INDICATOR);
    lv_obj_clear_flag(arc, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_flag(arc, LV_OBJ_FLAG_HIDDEN);
    return arc;
}

static void m3_spinner_set_visible(lv_obj_t * arc, bool visible)
{
    if (!arc) return;
    if (visible) {
        if (lv_obj_has_flag(arc, LV_OBJ_FLAG_HIDDEN)) {
            lv_obj_remove_flag(arc, LV_OBJ_FLAG_HIDDEN);
            lv_anim_delete(arc, m3_spinner_anim_exec);
            lv_anim_t a;
            lv_anim_init(&a);
            lv_anim_set_var(&a, arc);
            lv_anim_set_values(&a, 0, 360);
            lv_anim_set_time(&a, 900);
            lv_anim_set_repeat_count(&a, LV_ANIM_REPEAT_INFINITE);
            lv_anim_set_exec_cb(&a, m3_spinner_anim_exec);
            lv_anim_start(&a);
        }
    } else {
        lv_anim_delete(arc, m3_spinner_anim_exec);
        lv_obj_add_flag(arc, LV_OBJ_FLAG_HIDDEN);
    }
}

static void m3_expand_h_exec(void * var, int32_t v)
{
    lv_obj_t * obj = (lv_obj_t *) var;
    lv_obj_set_height(obj, v);
}

static void m3_expand_done_hide(lv_anim_t * a)
{
    lv_obj_t * obj = (lv_obj_t *) a->var;
    if (obj && lv_obj_get_height(obj) <= 1)
        lv_obj_add_flag(obj, LV_OBJ_FLAG_HIDDEN);
}

static void m3_expand_animate(lv_obj_t * box, bool open, int target_h, bool animate)
{
    if (!box) return;
    lv_anim_delete(box, m3_expand_h_exec);
    if (open) {
        lv_obj_remove_flag(box, LV_OBJ_FLAG_HIDDEN);
        if (!animate) {
            lv_obj_set_height(box, target_h);
            return;
        }
        int cur = (int) lv_obj_get_height(box);
        if (cur == target_h) return;
        lv_anim_t a;
        lv_anim_init(&a);
        lv_anim_set_var(&a, box);
        lv_anim_set_values(&a, cur, target_h);
        lv_anim_set_duration(&a, 220);
        lv_anim_set_path_cb(&a, lv_anim_path_ease_out);
        lv_anim_set_exec_cb(&a, m3_expand_h_exec);
        lv_anim_start(&a);
    } else {
        if (!animate) {
            lv_obj_set_height(box, 0);
            lv_obj_add_flag(box, LV_OBJ_FLAG_HIDDEN);
            return;
        }
        int cur = (int) lv_obj_get_height(box);
        if (cur <= 0) {
            lv_obj_add_flag(box, LV_OBJ_FLAG_HIDDEN);
            return;
        }
        lv_anim_t a;
        lv_anim_init(&a);
        lv_anim_set_var(&a, box);
        lv_anim_set_values(&a, cur, 0);
        lv_anim_set_duration(&a, 200);
        lv_anim_set_path_cb(&a, lv_anim_path_ease_in_out);
        lv_anim_set_exec_cb(&a, m3_expand_h_exec);
        lv_anim_set_completed_cb(&a, m3_expand_done_hide);
        lv_anim_start(&a);
    }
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
    volume_ui_reset();
    display_ui_reset();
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
    wps_previews_free();
    for (int k = 0; k < SHELF_KEY_COUNT; k++)
        for (int j = 0; j < 3; j++) {
            g_key_rows[k][j] = NULL;
            g_key_action_labels[k][j] = NULL;
        }
    g_search_ta = NULL;
    g_search_results = NULL;
    g_root_groups = NULL;
    g_wifi_scroll = NULL;
    g_wifi_lower = NULL;
    g_wifi_toggle_lbl = NULL;
    g_wifi_sw_track = NULL;
    g_wifi_sw_knob = NULL;
    g_wifi_spinner = NULL;
    g_wifi_status_lbl = NULL;
    g_wifi_hint_lbl = NULL;
    g_wifi_list = NULL;
    g_wifi_modal = NULL;
    g_wifi_modal_input = NULL;
    g_bt_scroll = NULL;
    g_bt_lower = NULL;
    g_bt_toggle_lbl = NULL;
    g_bt_sw_track = NULL;
    g_bt_sw_knob = NULL;
    g_bt_spinner = NULL;
    g_bt_scan_spinner = NULL;
    g_bt_dac_spinner = NULL;
    g_bt_codec_spinner = NULL;
    g_bt_dac_lbl = NULL;
    g_bt_dac_track = NULL;
    g_bt_dac_knob = NULL;
    g_bt_transmit_lbl = NULL;
    g_bt_tx_track = NULL;
    g_bt_tx_knob = NULL;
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
    g_otg_scroll = NULL;
    g_otg_lower = NULL;
    g_otg_toggle_lbl = NULL;
    g_otg_sw_track = NULL;
    g_otg_sw_knob = NULL;
    g_otg_status_lbl = NULL;
    g_otg_list = NULL;
    g_lock_toggle_lbl = NULL;
    g_lock_sw_track = NULL;
    g_lock_sw_knob = NULL;
    g_artist_sw_track[0] = g_artist_sw_track[1] = NULL;
    g_artist_sw_knob[0] = g_artist_sw_knob[1] = NULL;
    g_dev_lazy_sw_track = NULL;
    g_dev_lazy_sw_knob = NULL;
    g_dev_lazy_panel = NULL;
    g_dev_prefetch_sw_track = NULL;
    g_dev_prefetch_sw_knob = NULL;
    g_dev_prefetch_panel = NULL;
    g_dev_perf_sw_track = NULL;
    g_dev_perf_sw_knob = NULL;
    g_adb_sw_track = NULL;
    g_adb_sw_knob = NULL;
    g_adb_status_lbl = NULL;
    g_adb_sig = 0;
    g_storage_sw_track = NULL;
    g_storage_sw_knob = NULL;
    g_storage_status_lbl = NULL;
    g_storage_sig = 0;
    g_mtp_dac_sw_track = NULL;
    g_mtp_dac_sw_knob = NULL;
    g_mtp_mtp_sw_track = NULL;
    g_mtp_mtp_sw_knob = NULL;
    g_mtp_status_lbl = NULL;
    g_mtp_sig = 0;
    memset(g_mtp_rate_pills, 0, sizeof(g_mtp_rate_pills));
    memset(g_mtp_rate_lbls, 0, sizeof(g_mtp_rate_lbls));
    g_bt_dac_show_np_track = NULL;
    g_bt_dac_show_np_knob = NULL;
    g_bt_dac_sync_track = NULL;
    g_bt_dac_sync_knob = NULL;
    g_bt_dac_lower = NULL;
    memset(g_bt_codec_tracks, 0, sizeof(g_bt_codec_tracks));
    memset(g_bt_codec_knobs, 0, sizeof(g_bt_codec_knobs));
    g_bt_remember_track = NULL;
    g_bt_remember_knob = NULL;
    g_bt_unnamed_track = NULL;
    g_bt_unnamed_knob = NULL;
    g_wifi_remember_track = NULL;
    g_wifi_remember_knob = NULL;
    g_gh_proxy_track = NULL;
    g_gh_proxy_knob = NULL;
    g_gh_proxy_lower = NULL;
    memset(g_gh_proxy_dots, 0, sizeof(g_gh_proxy_dots));
    g_gh_proxy_custom_card = NULL;
    g_gh_proxy_custom_ta = NULL;
    g_gh_proxy_spacer = NULL;
    g_wifi_settings_scroll = NULL;
    g_lock_master_track = NULL;
    g_lock_master_knob = NULL;
    g_lock_lower = NULL;
    g_lock_music_track = NULL;
    g_lock_music_knob = NULL;
    g_lock_music_panel = NULL;
    g_lyr_size_slider = NULL;
    g_lyr_size_val_lbl = NULL;
    g_lyr_split_track = NULL;
    g_lyr_split_knob = NULL;
    g_lyr_sub_box = NULL;
    g_lyr_smart_track = NULL;
    g_lyr_smart_knob = NULL;
    g_lyr_syslang_track = NULL;
    g_lyr_syslang_knob = NULL;
    g_lyr_subsmall_track = NULL;
    g_lyr_subsmall_knob = NULL;
    g_lyr_prev_dim_pri = NULL;
    g_lyr_prev_dim_sub = NULL;
    g_lyr_prev_act_pri = NULL;
    g_lyr_prev_act_sub = NULL;
    g_persist_sw_track = NULL;
    g_persist_sw_knob = NULL;
    g_persist_limit_panel = NULL;
    g_persist_limit_slider = NULL;
    g_persist_limit_val = NULL;
    g_persist_stats_lbl = NULL;
    memset(g_lock_clock_cards, 0, sizeof(g_lock_clock_cards));
    memset(g_lock_music_cards, 0, sizeof(g_lock_music_cards));
    g_wifi_auto_track = NULL;
    g_wifi_auto_knob = NULL;
    g_mc_net_icon = NULL;
    g_mc_net_title = NULL;
    g_mc_net_sub = NULL;
    g_airplay_sw_track = NULL;
    g_airplay_sw_knob = NULL;
    g_airplay_sub_lbl = NULL;
    g_airplay_icon_bg = NULL;
    g_airplay_icon = NULL;
    g_dlna_sw_track = NULL;
    g_dlna_sw_knob = NULL;
    g_dlna_sub_lbl = NULL;
    g_dlna_icon_bg = NULL;
    g_dlna_icon = NULL;
    g_mc_otg_sub_lbl = NULL;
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
    g_cur_scroll = NULL;
    g_last_refresh = lv_tick_get();

    if (g_page == PAGE_EQ) build_eq_page();
    else if (g_page == PAGE_PEQ) build_peq_page();
    else if (g_page == PAGE_MSEB) build_mseb_page();
    else if (g_page >= PAGE_FX_FADE && g_page <= PAGE_FX_ANTI)
        build_fx_effect_page(g_page - PAGE_FX_FADE);
    else if (g_page == PAGE_AUDIO) build_audio_page();
    else if (g_page == PAGE_VOLUME) build_volume_page();
    else if (g_page == PAGE_GAIN_MODE) build_gain_mode_page();
    else if (g_page == PAGE_DISPLAY) build_display_page();
    else if (g_page == PAGE_PLAY) build_play_page();
    else if (g_page == PAGE_ARTIST) build_artist_page();
    else if (g_page == PAGE_MUSIC_UI) build_music_ui_page();
    else if (g_page == PAGE_WPS) build_wps_page();
    else if (g_page == PAGE_WPS_XML) build_wps_xml_page();
    else if (g_page == PAGE_KEYS) build_keys_page();
    else if (g_page == PAGE_WIFI) build_wifi_page();
    else if (g_page == PAGE_WIFI_SETTINGS) build_wifi_settings_page();
    else if (g_page == PAGE_BT) build_bt_page();
    else if (g_page == PAGE_BT_DAC) build_bt_dac_page();
    else if (g_page == PAGE_BT_SETTINGS) build_bt_settings_page();
    else if (g_page == PAGE_BT_CODEC) build_bt_codec_page();
    else if (g_page == PAGE_OTG) build_otg_page();
    else if (g_page == PAGE_MORE_CONN) build_more_conn_page();
    else if (g_page == PAGE_LOCK) build_lock_page();
    else if (g_page == PAGE_PERSONALIZE) build_personalize_page();
    else if (g_page == PAGE_PERSONALIZE_MORE) build_personalize_more_page();
    else if (g_page == PAGE_REGION) build_region_page();
    else if (g_page == PAGE_TIME_MANUAL) build_time_manual_page();
    else if (g_page == PAGE_TIMEZONE_LIST) build_timezone_list_page();
    else if (g_page == PAGE_LYRICS) build_lyrics_page();
    else if (g_page == PAGE_EQ_MENU) build_eq_menu_page();
    else if (g_page == PAGE_FX_MENU) build_fx_menu_page();
    else if (g_page == PAGE_AUDIO_MENU) build_audio_menu_page();
    else if (g_page == PAGE_DATABASE) build_database_page();
    else if (g_page == PAGE_PERSIST) build_persist_page();
    else if (g_page == PAGE_PERSIST_APP) build_persist_app_page();
    else if (g_page == PAGE_PERSIST_ITEM) build_persist_item_page();
    else if (g_page == PAGE_DEVELOPER) build_developer_page();
    else if (g_page == PAGE_DEV_COVER_LOAD) build_dev_cover_load_page();
    else if (g_page == PAGE_DEV_PERF) build_dev_perf_page();
    else if (g_page == PAGE_DEV_ADB) build_dev_adb_page();
    else if (g_page == PAGE_STORAGE) build_storage_page();
    else if (g_page == PAGE_MTP) build_mtp_page();
    else if (g_page == PAGE_UI_TRANSITION) build_ui_transition_page();
    else if (g_page == PAGE_ICON_PACKS) build_icon_packs_page();
    else if (is_group_page(g_page)) build_group_page(g_page - PAGE_GROUP_AUDIO);
    else build_root_page();
    if (g_restore_scroll_y > 0 && g_cur_scroll) {
        lv_obj_update_layout(g_cur_scroll);
        lv_obj_scroll_to_y(g_cur_scroll, g_restore_scroll_y, LV_ANIM_OFF);
        if (g_page == PAGE_ROOT)
            lv_obj_send_event(g_cur_scroll, LV_EVENT_SCROLL, NULL);
    }
    g_restore_scroll_y = -1;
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
    g_nav_reverse = false;
    if (g_nav_sp < (int) (sizeof(g_nav_stack) / sizeof(g_nav_stack[0]))) {
        g_nav_stack[g_nav_sp] = page;
        g_nav_scroll_y[g_nav_sp] = g_cur_scroll ? (int) lv_obj_get_scroll_y(g_cur_scroll) : 0;
        g_nav_sp++;
    }
}

static int nav_pop(int * out_scroll_y)
{
    if (g_nav_sp > 0) {
        g_nav_sp--;
        if (out_scroll_y) *out_scroll_y = g_nav_scroll_y[g_nav_sp];
        return g_nav_stack[g_nav_sp];
    }
    if (out_scroll_y) *out_scroll_y = 0;
    return PAGE_ROOT;
}

static void back_cb(lv_event_t * e)
{
    (void) e;
    g_nav_reverse = true;
    int sy = 0;
    int target = nav_pop(&sy);
    g_restore_scroll_y = sy;
    shelf_log("settings: back %d -> %d (scroll_y=%d)", g_page, target, sy);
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

static void volume_state_read(shelf_audioc_state_t * st)
{
    memset(st, 0, sizeof(*st));
    st->volume = 60;
    st->max_volume = 100;
    st->boot_volume = 60;
    st->gain_mode = SHELF_GAIN_STANDARD;
    st->volume_step = 5;
    if (!shelf_audioc_read_state(st)) st->volume = 60;
    if (st->max_volume < 0) st->max_volume = 0;
    if (st->max_volume > 100) st->max_volume = 100;
    if (st->volume < 0) st->volume = 0;
    if (st->volume > st->max_volume) st->volume = st->max_volume;
    if (st->boot_volume < 0) st->boot_volume = 0;
    if (st->boot_volume > st->max_volume) st->boot_volume = st->max_volume;
    if (st->gain_mode < SHELF_GAIN_ULTRA_LOW || st->gain_mode > SHELF_GAIN_HIGH)
        st->gain_mode = SHELF_GAIN_STANDARD;
    if (st->volume_step < 1) st->volume_step = 1;
    if (st->volume_step > 5) st->volume_step = 5;
}

static uint32_t volume_state_signature(const shelf_audioc_state_t * st)
{
    uint32_t h = 2166136261u;
    h = (h ^ (uint32_t) st->volume) * 16777619u;
    h = (h ^ (uint32_t) st->max_volume) * 16777619u;
    h = (h ^ (uint32_t) st->boot_fixed) * 16777619u;
    h = (h ^ (uint32_t) st->boot_volume) * 16777619u;
    h = (h ^ (uint32_t) st->gain_mode) * 16777619u;
    h = (h ^ (uint32_t) st->volume_step) * 16777619u;
    return h;
}

static void volume_slider_set_limit(lv_obj_t * slider, int max, int value)
{
    if (!slider) return;
    int range_max = max > 0 ? max : 1;
    lv_slider_set_range(slider, 0, range_max);
    if (value > max) value = max;
    if (value < 0) value = 0;
    lv_slider_set_value(slider, value, LV_ANIM_OFF);
    if (max > 0) lv_obj_remove_state(slider, LV_STATE_DISABLED);
    else lv_obj_add_state(slider, LV_STATE_DISABLED);

    /* System volume keeps the 0..max range, but the track is shortened to
     * max% of the 392px full width and the remaining part is drawn as a
     * darker locked zone.  The knob therefore stops at the real maximum
     * instead of reaching the visual right edge at 100%. */
    if (slider == g_volume_slider) {
        int width = max > 0 ? (392 * max + 50) / 100 : 2;
        if (width < 2) width = 2;
        if (width > 392) width = 392;
        lv_obj_set_width(slider, width);
        if (g_volume_slider_zone) {
            if (width >= 392) {
                lv_obj_add_flag(g_volume_slider_zone, LV_OBJ_FLAG_HIDDEN);
            } else {
                lv_obj_remove_flag(g_volume_slider_zone, LV_OBJ_FLAG_HIDDEN);
                lv_obj_set_pos(g_volume_slider_zone, 22 + width, 64);
                lv_obj_set_size(g_volume_slider_zone, 392 - width, 30);
            }
        }
    }
}

static void volume_ui_refresh(bool animate)
{
    shelf_audioc_state_t st;
    volume_state_read(&st);
    uint32_t sig = volume_state_signature(&st);
    if (!animate && sig == g_volume_ui_sig) return;
    g_volume_ui_sig = sig;
    g_volume_ui_updating = true;

    char text[16];
    if (g_volume_slider) volume_slider_set_limit(g_volume_slider, st.max_volume, st.volume);
    if (g_volume_value) {
        snprintf(text, sizeof(text), "%d%%", st.volume);
        lv_label_set_text(g_volume_value, text);
    }
    if (g_volume_max_slider) lv_slider_set_value(g_volume_max_slider, st.max_volume, LV_ANIM_OFF);
    if (g_volume_max_value) {
        snprintf(text, sizeof(text), "%d%%", st.max_volume);
        lv_label_set_text(g_volume_max_value, text);
    }
    m3_switch_set(g_volume_boot_track, g_volume_boot_knob, st.boot_fixed);
    if (g_volume_boot_panel) m3_expand_animate(g_volume_boot_panel, st.boot_fixed, 118, animate);
    if (g_volume_boot_slider) volume_slider_set_limit(g_volume_boot_slider, st.max_volume, st.boot_volume);
    if (g_volume_boot_value) {
        snprintf(text, sizeof(text), "%d%%", st.boot_volume);
        lv_label_set_text(g_volume_boot_value, text);
    }
    if (g_volume_step_slider) lv_slider_set_value(g_volume_step_slider, st.volume_step, LV_ANIM_OFF);
    if (g_volume_step_value) {
        snprintf(text, sizeof(text), "%d%%", st.volume_step);
        lv_label_set_text(g_volume_step_value, text);
    }
    if (g_volume_gain_value)
        lv_label_set_text(g_volume_gain_value, g_gain_mode_titles[st.gain_mode]);
    g_volume_ui_updating = false;
}

static void volume_changed_cb(lv_event_t * e)
{
    (void) e;
    if (g_volume_ui_updating || !g_volume_slider) return;
    shelf_audioc_command("set_volume %d", (int) lv_slider_get_value(g_volume_slider));
    volume_ui_refresh(true);
}

static void volume_max_changed_cb(lv_event_t * e)
{
    (void) e;
    if (g_volume_ui_updating || !g_volume_max_slider) return;
    shelf_audioc_command("set_max_volume %d", (int) lv_slider_get_value(g_volume_max_slider));
    volume_ui_refresh(true);
}

static void volume_boot_toggle_cb(lv_event_t * e)
{
    (void) e;
    if (g_volume_ui_updating) return;
    shelf_audioc_state_t st;
    volume_state_read(&st);
    shelf_audioc_command("set_boot_fixed %d", st.boot_fixed ? 0 : 1);
    volume_ui_refresh(true);
}

static void volume_boot_changed_cb(lv_event_t * e)
{
    (void) e;
    if (g_volume_ui_updating || !g_volume_boot_slider) return;
    shelf_audioc_command("set_boot_volume %d", (int) lv_slider_get_value(g_volume_boot_slider));
    volume_ui_refresh(true);
}

static void volume_step_changed_cb(lv_event_t * e)
{
    (void) e;
    if (g_volume_ui_updating || !g_volume_step_slider) return;
    shelf_audioc_command("set_volume_step %d", (int) lv_slider_get_value(g_volume_step_slider));
    volume_ui_refresh(true);
}

static void gain_mode_refresh(bool animate)
{
    shelf_audioc_state_t st;
    volume_state_read(&st);
    for (int i = 0; i < 3; i++) {
        if (g_gain_mode_rows[i]) {
            lv_obj_set_style_bg_color(g_gain_mode_rows[i],
                                      lv_color_hex(i == st.gain_mode ? LIGHT_SELECTED : 0xFAF9FC), 0);
            lv_obj_set_style_bg_opa(g_gain_mode_rows[i], LV_OPA_COVER, 0);
        }
        if (g_gain_mode_marks[i])
            lv_obj_set_style_text_opa(g_gain_mode_marks[i],
                                      i == st.gain_mode ? LV_OPA_COVER : LV_OPA_TRANSP, 0);
    }
    if (g_gain_mode_note)
        m3_expand_animate(g_gain_mode_note, st.gain_mode == SHELF_GAIN_ULTRA_LOW, 76, animate);
}

static void gain_mode_cb(lv_event_t * e)
{
    int mode = (int) (intptr_t) lv_event_get_user_data(e);
    if (mode < SHELF_GAIN_ULTRA_LOW || mode > SHELF_GAIN_HIGH) return;
    shelf_audioc_command("set_gain_mode %d", mode);
    gain_mode_refresh(true);
}

static lv_obj_t * volume_slider_create(lv_obj_t * parent, int x, int y, int width,
                                       lv_event_cb_t cb)
{
    lv_obj_t * slider = lv_slider_create(parent);
    lv_obj_remove_style_all(slider);
    lv_obj_set_pos(slider, x, y);
    lv_obj_set_size(slider, width, 30);
    lv_obj_set_style_bg_color(slider, lv_color_hex(LIGHT_PRIMARY), LV_PART_MAIN);
    lv_obj_set_style_bg_opa(slider, 24, LV_PART_MAIN);
    lv_obj_set_style_radius(slider, 15, LV_PART_MAIN);
    lv_obj_set_style_bg_color(slider, lv_color_hex(LIGHT_PRIMARY), LV_PART_INDICATOR);
    lv_obj_set_style_bg_opa(slider, LV_OPA_COVER, LV_PART_INDICATOR);
    lv_obj_set_style_radius(slider, 15, LV_PART_INDICATOR);
    lv_obj_set_style_bg_color(slider, lv_color_hex(LIGHT_PRIMARY), LV_PART_KNOB);
    lv_obj_set_style_bg_opa(slider, LV_OPA_COVER, LV_PART_KNOB);
    lv_obj_set_style_radius(slider, 15, LV_PART_KNOB);
    lv_obj_clear_flag(slider, LV_OBJ_FLAG_GESTURE_BUBBLE);
    if (cb) lv_obj_add_event_cb(slider, cb, LV_EVENT_VALUE_CHANGED, NULL);
    return slider;
}

static void volume_slider_content(lv_obj_t * card, const char * title,
                                  lv_obj_t ** slider, lv_obj_t ** value,
                                  lv_event_cb_t cb)
{
    lv_obj_t * label = lv_label_create(card);
    lv_label_set_text(label, title);
    set_font(label, g_font_24 ? g_font_24 : g_font_18);
    lv_obj_set_style_text_color(label, lv_color_hex(LIGHT_INK), 0);
    lv_obj_set_pos(label, 22, 16);

    *value = lv_label_create(card);
    set_font(*value, g_font_18 ? g_font_18 : g_font_14);
    lv_obj_set_style_text_color(*value, lv_color_hex(LIGHT_PRIMARY), 0);
    lv_obj_set_style_text_align(*value, LV_TEXT_ALIGN_RIGHT, 0);
    lv_obj_set_pos(*value, 294, 20);
    lv_obj_set_width(*value, 120);

    *slider = volume_slider_create(card, 22, 64, 392, cb);
}

static lv_obj_t * volume_slider_card(lv_obj_t * parent, const char * title,
                                     lv_obj_t ** slider, lv_obj_t ** value,
                                     lv_event_cb_t cb)
{
    lv_obj_t * card = lv_obj_create(parent);
    lv_obj_remove_style_all(card);
    lv_obj_set_size(card, 436, 112);
    light_surface(card, 0xFAF9FC, 24);
    lv_obj_clear_flag(card, LV_OBJ_FLAG_SCROLLABLE);
    volume_slider_content(card, title, slider, value, cb);
    return card;
}

static lv_obj_t * volume_section_build(lv_obj_t * parent, const char * title)
{
    lv_obj_t * label = lv_label_create(parent);
    lv_label_set_text(label, title);
    set_font(label, g_font_30 ? g_font_30 : g_font_24);
    lv_obj_set_style_text_color(label, lv_color_hex(LIGHT_INK), 0);
    lv_obj_set_size(label, 436, 36);
    lv_obj_set_style_margin_top(label, 6, 0);
    return label;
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
        if (g_output_rows[i]) {
            lv_obj_set_style_bg_color(g_output_rows[i],
                                      lv_color_hex(ok && i == sel ? LIGHT_SELECTED : 0xFAF9FC), 0);
            lv_obj_set_style_bg_opa(g_output_rows[i], LV_OPA_COVER, 0);
        }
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

static void build_output_row(lv_obj_t * parent, int idx, int y)
{
    lv_obj_t * row = ui_obj(parent, 22, y, 436, 78);
    lv_obj_add_flag(row, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(row, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_set_style_bg_color(row, lv_color_hex(0xFAF9FC), 0);
    lv_obj_set_style_bg_opa(row, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(row, 24, 0);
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
    lv_obj_set_size(sub, 336, 18);
    g_output_subs[idx] = sub;

    lv_obj_t * mark = lv_label_create(row);
    lv_label_set_text(mark, "已选");
    set_font(mark, g_font_12);
    lv_obj_set_style_text_color(mark, lv_color_hex(LIGHT_PRIMARY), 0);
    lv_obj_set_pos(mark, 382, 30);
    g_output_marks[idx] = mark;
}

static void build_header(const char * title_text, const char * subtitle_text)
{
    lv_obj_t * b = ui_obj(g_root, 8, 84, 48, 48);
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
    lv_obj_set_pos(title, 72, 78);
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
    bool long_t = title_text && strlen(title_text) > 18;
    set_font(title, long_t ? (g_font_40 ? g_font_40 : g_font_30)
                           : (g_font_48 ? g_font_48 : g_font_30));
    lv_label_set_long_mode(title, LV_LABEL_LONG_MODE_SCROLL_CIRCULAR);
    lv_obj_set_width(title, SHELF_W - 92);
    lv_obj_set_style_text_color(title, lv_color_hex(LIGHT_INK), 0);
    lv_obj_set_pos(title, 72, long_t ? 84 : 78);
    g_page_title = title;

    lv_obj_t * back = ui_obj(g_root, 8, 84, 48, 48);
    lv_obj_add_flag(back, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(back, LV_OBJ_FLAG_GESTURE_BUBBLE);
    light_surface(back, LIGHT_SURFACE, 24);
    lv_obj_add_event_cb(back, back_cb, LV_EVENT_SHORT_CLICKED, NULL);
    light_icon(back, "arrow_back", 12, 12, 24);
    g_cur_scroll = sc;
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
    {SETTINGS_COLOR_AUDIO, "graphic_eq", "均衡器", "", PAGE_EQ, "均衡器 equalizer audio"},
    {SETTINGS_COLOR_AUDIO, "tune", "参数均衡", "10 段 PEQ", PAGE_PEQ, "peq equalizer 十段"},
    {SETTINGS_COLOR_AUDIO, "waves", "MSEB", "10 项音色", PAGE_MSEB, "音色 低音 人声"},
    {SETTINGS_COLOR_AUDIO, "surround_sound", "声音增强功能", "交叉馈送 / 声场", PAGE_FX_MENU, "音质增强 交叉馈送 哈斯 低音 抗疲劳 淡入淡出"},
    {SETTINGS_COLOR_AUDIO, "speaker", "音频输出", "内置音频", PAGE_AUDIO, "音量 输出 usb dac 扬声器"},
    {SETTINGS_COLOR_MUSIC, "balance", "回放增益", "ReplayGain", PAGE_PLAY, "播放 音量平衡 replaygain"},
    {SETTINGS_COLOR_MUSIC, "groups", "歌手", "已选", PAGE_ARTIST, "艺术家 拆分 分隔符"},
    {SETTINGS_COLOR_MUSIC, "palette", "个性化", "锁屏 / 播放界面 / 歌词 / 图标包", PAGE_PERSONALIZE, "锁屏 播放界面 歌词 图标包 封面 外观 个性化"},
    {SETTINGS_COLOR_MUSIC, "description", "歌词", "大小 / 翻译分行", PAGE_LYRICS, "歌词 翻译 分行 智能分行 字体 大小 主语言 副语言"},
    {SETTINGS_COLOR_MUSIC, "queue_music", "正在播放界面", "WPS 布局", PAGE_WPS, "wps 封面 歌词 播放器 布局"},
    {SETTINGS_COLOR_SYSTEM, "keyboard", "按键设置", "物理按键", PAGE_KEYS, "按键 手势 电源 音量 双击 长按"},
    {SETTINGS_COLOR_SYSTEM, "calendar_month", "日期与时间", "自动校时 / 时间 / 时区", PAGE_REGION, "日期 时间 地区 时区 ntp 自动校时 手动时间 中国台北 台北 香港 日本 美国 utc"},
    {SETTINGS_COLOR_SYSTEM, "my_location", "选择时区", "全球 24 个常用时区", PAGE_TIMEZONE_LIST, "时区 地区 北京 上海 香港 台北 东京 纽约 伦敦 utc"},
    {SETTINGS_COLOR_MUSIC, "palette", "更多", "桌面效果 / 图标显示", PAGE_PERSONALIZE_MORE, "更多 桌面 不透明 模糊 桌面图标 显示图标"},
    {SETTINGS_COLOR_CONNECT, "wifi", "无线网络", "WiFi", PAGE_WIFI, "wifi 无线 网络 wlan 热点 密码"},
    {SETTINGS_COLOR_CONNECT, "wifi", "WLAN 设置", "记住状态 / GitHub 代理", PAGE_WIFI_SETTINGS, "wlan wifi 设置 记住 开机 github 代理 加速 镜像 gh-proxy"},
    {SETTINGS_COLOR_CONNECT, "bluetooth", "蓝牙", "蓝牙 / DAC", PAGE_BT, "bt 蓝牙 耳机 音箱 dac 配对"},
    {SETTINGS_COLOR_CONNECT, "usb", "USB OTG", "外接存储", PAGE_OTG, "otg usb u盘 移动硬盘 外接 存储"},
    {SETTINGS_COLOR_SYSTEM, "lock", "锁屏", "上滑解锁", PAGE_LOCK, "锁屏 解锁 息屏 电源键 时钟"},
    {SETTINGS_COLOR_DB, "speaker", "声音", "音频输出 / 回放增益", PAGE_AUDIO_MENU, "声音 音频设置 音频输出 回放增益 音量"},
    {SETTINGS_COLOR_DB, "graphic_eq", "声音调节", "均衡器 / PEQ / MSEB", PAGE_EQ_MENU, "声音调节 均衡器 equalizer peq 参数均衡 mseb"},
    {SETTINGS_COLOR_DB, "database", "数据库", "排序 / 搜索 / 分词", PAGE_DATABASE, "数据库 排序 搜索 分词 拼音"},
    {SETTINGS_COLOR_SYSTEM, "folder", "数据持久化", "应用缓存与存储", PAGE_PERSIST, "数据 持久化 缓存 蓝牙 歌词 存储 清理"},
    {SETTINGS_COLOR_SYSTEM, "settings", "开发者选项", "", PAGE_DEVELOPER, "开发者 developer 调试 动画 过渡 懒加载 预加载 帧率 内存"},
    {SETTINGS_COLOR_SYSTEM, "swap_horiz", "界面动画过渡", "", PAGE_UI_TRANSITION, "界面 动画 过渡 纵向 横向 页面"},
    {SETTINGS_COLOR_SYSTEM, "image", "曲库封面加载", "懒加载 / 预加载", PAGE_DEV_COVER_LOAD, "封面 懒加载 预加载 延迟"},
    {SETTINGS_COLOR_SYSTEM, "tune", "资源占用调试", "帧率与内存", PAGE_DEV_PERF, "帧率 fps 内存 资源占用 调试"},
    {SETTINGS_COLOR_SYSTEM, "usb", "ADB 调试", "USB 调试", PAGE_DEV_ADB, "adb usb 调试 开发者 android 电脑 命令行"},
    {SETTINGS_COLOR_SYSTEM, "usb", "大容量存储", "U 盘模式（开发者）", PAGE_STORAGE, "大容量存储 u盘 电脑 存储卡 卸载 开发者"},
    {SETTINGS_COLOR_MUSIC, "palette", "图标包", "桌面图标风格", PAGE_ICON_PACKS, "图标 icon pack 桌面 风格 导入"},
    {SETTINGS_COLOR_CONNECT, "devices", "更多连接", "AirPlay / DLNA / USB OTG", PAGE_MORE_CONN, "更多连接 airplay dlna otg usb 接收 投送 投放 无线 音乐 推送"},
    {SETTINGS_COLOR_CONNECT, "spatial_audio", "AirPlay 接收", "隔空投送", PAGE_MORE_CONN, "airplay 隔空投送 苹果 iphone ipad mac 投送"},
    {SETTINGS_COLOR_CONNECT, "surround_sound", "DLNA 接收", "UPnP 无线投送", PAGE_MORE_CONN, "dlna upnp 网易云 qq音乐 投送 无线"},
    {SETTINGS_COLOR_CONNECT, "usb", "USB 声卡 / 文件传输", "PC 音频 / MTP 存储", PAGE_MTP, "usb dac 声卡 uac 文件传输 mtp 电脑 存储卡 音频 音乐 传文件 数据线 采样率 384 仅声卡"},
    {SETTINGS_COLOR_SYSTEM, "brightness_6", "显示和亮度", "亮度 / 熄屏 / 平滑显示", PAGE_DISPLAY, "显示 亮度 屏幕 熄屏 常亮 平滑"},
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
static const int g_group_connect[] = {10, 11, 12, 22};
static const int g_group_system[] = {9, 13, 29};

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
    {"系统", "按键、锁屏与显示", "settings", SETTINGS_COLOR_SYSTEM, g_group_system, 3},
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
    g_cur_scroll = g_set_scroll;

    g_settings_collapse = -1;
    g_settings_title = light_title(g_root, "设置", 77);
    g_page_title = g_settings_title;
    g_search_ta = light_search(g_root, 161, "搜索设置项", 32, search_changed_cb);
    lv_obj_set_style_pad_left(g_search_ta, 24, 0);
    g_settings_search_icon = lv_obj_get_child(g_root, -1);

    g_search_results = ui_obj(g_set_scroll, 22, 252, 436, 70);
    lv_obj_set_style_bg_color(g_search_results, lv_color_hex(0xFAF9FC), 0);
    lv_obj_set_style_bg_opa(g_search_results, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(g_search_results, 24, 0);
    lv_obj_add_flag(g_search_results, LV_OBJ_FLAG_HIDDEN);

    g_root_groups = ui_obj(g_set_scroll, 0, 252, SHELF_W, 100);
    lv_obj_clear_flag(g_root_groups, LV_OBJ_FLAG_CLICKABLE);

    int y = 0;
    lv_obj_t * b1 = build_main_block(g_root_groups, y, 4);
    build_main_row(b1, 0, "WLAN", "无线网络", "wifi", SETTINGS_COLOR_DB,
                   PAGE_WIFI, false);
    build_main_row(b1, 84, "蓝牙", "蓝牙 / DAC", "bluetooth", SETTINGS_COLOR_DB,
                   PAGE_BT, false);
    build_main_row(b1, 168, "USB 声卡 / 文件传输", "PC 音频 / MTP 存储", "usb", SETTINGS_COLOR_DB,
                   PAGE_MTP, false);
    build_main_row(b1, 252, "更多连接", "AirPlay / DLNA / USB OTG", "devices", SETTINGS_COLOR_DB,
                   PAGE_MORE_CONN, true);
    y += 336 + 16;

    lv_obj_t * b2 = build_main_block(g_root_groups, y, 3);
    build_main_row(b2, 0, "声音", "音频输出 / 回放增益", "speaker",
                   SETTINGS_COLOR_DB, PAGE_AUDIO_MENU, false);
    build_main_row(b2, 84, "声音调节", "均衡器 / PEQ / MSEB", "graphic_eq",
                   SETTINGS_COLOR_DB, PAGE_EQ_MENU, false);
    build_main_row(b2, 168, "声音增强功能", "交叉馈送 / 声场", "surround_sound",
                   SETTINGS_COLOR_DB, PAGE_FX_MENU, true);
    y += 252 + 16;

    lv_obj_t * b3 = build_main_block(g_root_groups, y, 2);
    build_main_row(b3, 0, "个性化", "锁屏 / 正在播放 / 图标包", "palette",
                   SETTINGS_COLOR_DB, PAGE_PERSONALIZE, false);
    build_main_row(b3, 84, "数据库", "排序 / 搜索 / 分词", "database",
                   SETTINGS_COLOR_DB, PAGE_DATABASE, true);
    y += 168 + 16;

    lv_obj_t * b4 = build_main_block(g_root_groups, y, 5);
    build_main_row(b4, 0, "按键设置", "物理按键", "keyboard",
                   SETTINGS_COLOR_DB, PAGE_KEYS, false);
    build_main_row(b4, 84, "显示和亮度", "亮度 / 熄屏 / 平滑显示", "brightness_6",
                   SETTINGS_COLOR_DB, PAGE_DISPLAY, false);
    build_main_row(b4, 168, "数据持久化", "应用缓存与存储", "folder",
                   SETTINGS_COLOR_DB, PAGE_PERSIST, false);
    build_main_row(b4, 252, "日期与时间", "自动校时 / 时区", "calendar_month",
                   SETTINGS_COLOR_DB, PAGE_REGION, false);
    build_main_row(b4, 336, "开发者选项", "", "settings",
                   SETTINGS_COLOR_DB, PAGE_DEVELOPER, true);
    y += 420 + 24;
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
    lv_obj_set_pos(sc, 0, 156);
    lv_obj_set_size(sc, SHELF_W, SHELF_H - 156);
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
    lv_obj_t * sc = build_db_scroll_page("音频输出");
    lv_obj_t * b = build_main_block(sc, 227, 1);
    build_main_row(b, 0, "系统音量", "", "speaker",
                   SETTINGS_COLOR_DB, PAGE_VOLUME, true);

    lv_obj_t * out_title = lv_label_create(sc);
    lv_label_set_text(out_title, "输出设备");
    set_font(out_title, g_font_24 ? g_font_24 : g_font_18);
    lv_obj_set_style_text_color(out_title, lv_color_hex(LIGHT_INK), 0);
    lv_obj_set_pos(out_title, 28, 335);

    build_output_row(sc, 0, 377);
    build_output_row(sc, 1, 467);
    build_output_row(sc, 2, 557);

    lv_obj_t * out_hint = lv_label_create(sc);
    lv_label_set_text(out_hint, "USB DAC 与蓝牙使用软件音量 · 切换输出不中断当前播放");
    set_font(out_hint, g_font_14);
    lv_label_set_long_mode(out_hint, LV_LABEL_LONG_MODE_WRAP);
    lv_obj_set_style_text_color(out_hint, lv_color_hex(LIGHT_MUTED), 0);
    lv_obj_set_pos(out_hint, 28, 651);
    lv_obj_set_size(out_hint, 424, 48);
    ui_obj(sc, 0, 709, 1, 36);

    audio_output_refresh();
}

static void build_volume_page(void)
{
    lv_obj_t * sc = build_db_scroll_page("系统音量");
    lv_obj_t * col = lv_obj_create(sc);
    lv_obj_remove_style_all(col);
    lv_obj_set_pos(col, 22, 227);
    lv_obj_set_size(col, 436, LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(col, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(col, 12, 0);
    lv_obj_set_style_pad_bottom(col, 64, 0);
    lv_obj_clear_flag(col, LV_OBJ_FLAG_CLICKABLE);

    volume_section_build(col, "音量");
    lv_obj_t * volume_card = volume_slider_card(col, "系统音量", &g_volume_slider,
                                                &g_volume_value, volume_changed_cb);
    g_volume_slider_zone = lv_obj_create(volume_card);
    lv_obj_remove_style_all(g_volume_slider_zone);
    lv_obj_set_pos(g_volume_slider_zone, 414, 64);
    lv_obj_set_size(g_volume_slider_zone, 0, 30);
    lv_obj_set_style_bg_color(g_volume_slider_zone, lv_color_hex(LIGHT_PRIMARY), 0);
    lv_obj_set_style_bg_opa(g_volume_slider_zone, 90, 0);
    lv_obj_set_style_radius(g_volume_slider_zone, 15, 0);
    lv_obj_clear_flag(g_volume_slider_zone, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(g_volume_slider_zone, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_flag(g_volume_slider_zone, LV_OBJ_FLAG_HIDDEN);
    lv_obj_move_to_index(g_volume_slider, -1);

    volume_section_build(col, "限制");
    volume_slider_card(col, "最大音量限制", &g_volume_max_slider,
                       &g_volume_max_value, volume_max_changed_cb);
    lv_slider_set_range(g_volume_max_slider, 0, 100);

    volume_section_build(col, "开机");
    lv_obj_t * toggle = lv_obj_create(col);
    lv_obj_remove_style_all(toggle);
    lv_obj_set_size(toggle, 436, 74);
    light_surface(toggle, 0xFAF9FC, 24);
    lv_obj_add_flag(toggle, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(toggle, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_add_event_cb(toggle, volume_boot_toggle_cb, LV_EVENT_SHORT_CLICKED, NULL);
    lv_obj_t * toggle_title = lv_label_create(toggle);
    lv_label_set_text(toggle_title, "开机时固定音量");
    set_font(toggle_title, g_font_24 ? g_font_24 : g_font_18);
    lv_obj_set_style_text_color(toggle_title, lv_color_hex(LIGHT_INK), 0);
    lv_obj_set_pos(toggle_title, 22, 21);
    m3_switch_create(toggle, 362, 21, &g_volume_boot_track, &g_volume_boot_knob);

    g_volume_boot_panel = lv_obj_create(col);
    lv_obj_remove_style_all(g_volume_boot_panel);
    lv_obj_set_size(g_volume_boot_panel, 436, 118);
    light_surface(g_volume_boot_panel, 0xFAF9FC, 24);
    lv_obj_set_style_clip_corner(g_volume_boot_panel, true, 0);
    lv_obj_clear_flag(g_volume_boot_panel, LV_OBJ_FLAG_SCROLLABLE);
    volume_slider_content(g_volume_boot_panel, "开机音量", &g_volume_boot_slider,
                          &g_volume_boot_value, volume_boot_changed_cb);

    volume_section_build(col, "增益");
    lv_obj_t * gain = lv_obj_create(col);
    lv_obj_remove_style_all(gain);
    lv_obj_set_size(gain, 436, 84);
    light_surface(gain, 0xFAF9FC, 24);
    lv_obj_add_flag(gain, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(gain, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_add_event_cb(gain, row_cb, LV_EVENT_SHORT_CLICKED,
                        (void *) (intptr_t) PAGE_GAIN_MODE);
    lv_obj_t * gain_icon = ui_obj(gain, 16, 18, 48, 48);
    lv_obj_clear_flag(gain_icon, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_bg_color(gain_icon, lv_color_hex(SETTINGS_COLOR_DB), 0);
    lv_obj_set_style_bg_opa(gain_icon, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(gain_icon, 24, 0);
    shelf_icon_create(gain_icon, "tune", 12, 12, 24);
    lv_obj_t * gain_title = lv_label_create(gain);
    lv_label_set_text(gain_title, "增益模式");
    set_font(gain_title, g_font_18 ? g_font_18 : g_font_14);
    lv_obj_set_style_text_color(gain_title, lv_color_hex(LIGHT_INK), 0);
    lv_obj_set_pos(gain_title, 80, 30);
    g_volume_gain_value = lv_label_create(gain);
    set_font(g_volume_gain_value, g_font_14);
    lv_obj_set_style_text_color(g_volume_gain_value, lv_color_hex(LIGHT_PRIMARY), 0);
    lv_obj_set_style_text_align(g_volume_gain_value, LV_TEXT_ALIGN_RIGHT, 0);
    lv_obj_set_pos(g_volume_gain_value, 286, 30);
    lv_obj_set_size(g_volume_gain_value, 104, 24);
    lv_obj_t * gain_chevron = light_icon(gain, "chevron_right", 412, 30, 24);
    lv_obj_set_style_opa(gain_chevron, 150, 0);

    volume_section_build(col, "按键");
    volume_slider_card(col, "单次按键音量步进", &g_volume_step_slider,
                       &g_volume_step_value, volume_step_changed_cb);
    lv_slider_set_range(g_volume_step_slider, 1, 5);

    volume_ui_refresh(false);
}

static void build_gain_mode_page(void)
{
    lv_obj_t * sc = build_db_scroll_page("增益模式");
    lv_obj_t * col = lv_obj_create(sc);
    lv_obj_remove_style_all(col);
    lv_obj_set_pos(col, 22, 227);
    lv_obj_set_size(col, 436, LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(col, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(col, 12, 0);
    lv_obj_set_style_pad_bottom(col, 64, 0);
    lv_obj_clear_flag(col, LV_OBJ_FLAG_CLICKABLE);

    volume_section_build(col, "增益模式");
    for (int i = 0; i < 3; i++) {
        lv_obj_t * row = lv_obj_create(col);
        lv_obj_remove_style_all(row);
        lv_obj_set_size(row, 436, 82);
        light_surface(row, 0xFAF9FC, 24);
        lv_obj_add_flag(row, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_clear_flag(row, LV_OBJ_FLAG_GESTURE_BUBBLE);
        lv_obj_add_event_cb(row, gain_mode_cb, LV_EVENT_SHORT_CLICKED,
                            (void *) (intptr_t) i);
        g_gain_mode_rows[i] = row;

        lv_obj_t * title = lv_label_create(row);
        lv_label_set_text(title, g_gain_mode_titles[i]);
        set_font(title, g_font_18 ? g_font_18 : g_font_14);
        lv_obj_set_style_text_color(title, lv_color_hex(LIGHT_INK), 0);
        lv_obj_set_pos(title, 22, 12);
        lv_obj_t * sub = lv_label_create(row);
        lv_label_set_text(sub, g_gain_mode_subs[i]);
        set_font(sub, g_font_12);
        lv_obj_set_style_text_color(sub, lv_color_hex(LIGHT_MUTED), 0);
        lv_obj_set_pos(sub, 22, 46);
        lv_obj_t * mark = lv_label_create(row);
        lv_label_set_text(mark, "已选");
        set_font(mark, g_font_12);
        lv_obj_set_style_text_color(mark, lv_color_hex(LIGHT_PRIMARY), 0);
        lv_obj_set_pos(mark, 382, 32);
        g_gain_mode_marks[i] = mark;
    }

    g_gain_mode_note = lv_obj_create(col);
    lv_obj_remove_style_all(g_gain_mode_note);
    lv_obj_set_size(g_gain_mode_note, 436, 76);
    lv_obj_set_style_clip_corner(g_gain_mode_note, true, 0);
    lv_obj_clear_flag(g_gain_mode_note, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_t * note = lv_label_create(g_gain_mode_note);
    lv_label_set_text(note, "在使用高灵敏度耳机时可以启用，防止音量过高");
    set_font(note, g_font_14);
    lv_label_set_long_mode(note, LV_LABEL_LONG_MODE_WRAP);
    lv_obj_set_style_text_color(note, lv_color_hex(LIGHT_MUTED), 0);
    lv_obj_set_pos(note, 6, 0);
    lv_obj_set_size(note, 424, 76);

    gain_mode_refresh(false);
}

static void display_ui_refresh(bool animate)
{
    g_display_ui_updating = true;
    char text[24];
    int brightness = shelf_power_brightness_get();
    if (g_display_brightness_slider)
        lv_slider_set_value(g_display_brightness_slider, brightness, LV_ANIM_OFF);
    if (g_display_brightness_value) {
        snprintf(text, sizeof(text), "%d%%", brightness);
        lv_label_set_text(g_display_brightness_value, text);
    }

    bool keep_on = shelf_power_keep_on_get();
    m3_switch_set(g_display_keep_track, g_display_keep_knob, keep_on);
    if (g_display_timeout_panel)
        m3_expand_animate(g_display_timeout_panel, !keep_on, 118, animate);
    if (g_display_timeout_slider)
        lv_slider_set_value(g_display_timeout_slider, shelf_power_timeout_get(), LV_ANIM_OFF);
    if (g_display_timeout_value) {
        snprintf(text, sizeof(text), "%d 秒", shelf_power_timeout_get());
        lv_label_set_text(g_display_timeout_value, text);
    }

    bool smooth_off = shelf_power_smooth_off_get();
    m3_switch_set(g_display_smooth_off_track, g_display_smooth_off_knob, smooth_off);
    if (g_display_two_stage_panel)
        m3_expand_animate(g_display_two_stage_panel, smooth_off, 74, animate);
    m3_switch_set(g_display_two_stage_track, g_display_two_stage_knob,
                  shelf_power_two_stage_get());
    m3_switch_set(g_display_smooth_on_track, g_display_smooth_on_knob,
                  shelf_power_smooth_on_get());
    g_display_ui_updating = false;
}

static void display_brightness_changed_cb(lv_event_t * e)
{
    (void) e;
    if (g_display_ui_updating || !g_display_brightness_slider) return;
    shelf_power_brightness_set((int) lv_slider_get_value(g_display_brightness_slider));
    display_ui_refresh(false);
}

static void display_keep_toggle_cb(lv_event_t * e)
{
    (void) e;
    if (g_display_ui_updating) return;
    shelf_power_keep_on_set(!shelf_power_keep_on_get());
    display_ui_refresh(true);
}

static void display_timeout_changed_cb(lv_event_t * e)
{
    (void) e;
    if (g_display_ui_updating || !g_display_timeout_slider) return;
    shelf_power_timeout_set((int) lv_slider_get_value(g_display_timeout_slider));
    display_ui_refresh(false);
}

static void display_smooth_off_toggle_cb(lv_event_t * e)
{
    (void) e;
    if (g_display_ui_updating) return;
    shelf_power_smooth_off_set(!shelf_power_smooth_off_get());
    display_ui_refresh(true);
}

static void display_two_stage_toggle_cb(lv_event_t * e)
{
    (void) e;
    if (g_display_ui_updating) return;
    shelf_power_two_stage_set(!shelf_power_two_stage_get());
    display_ui_refresh(true);
}

static void display_smooth_on_toggle_cb(lv_event_t * e)
{
    (void) e;
    if (g_display_ui_updating) return;
    shelf_power_smooth_on_set(!shelf_power_smooth_on_get());
    display_ui_refresh(true);
}

static lv_obj_t * display_toggle_card(lv_obj_t * parent, const char * title,
                                      lv_obj_t ** track, lv_obj_t ** knob,
                                      lv_event_cb_t cb)
{
    lv_obj_t * card = lv_obj_create(parent);
    lv_obj_remove_style_all(card);
    lv_obj_set_size(card, 436, 74);
    light_surface(card, 0xFAF9FC, 24);
    lv_obj_add_flag(card, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(card, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_add_event_cb(card, cb, LV_EVENT_SHORT_CLICKED, NULL);
    lv_obj_t * label = lv_label_create(card);
    lv_label_set_text(label, title);
    set_font(label, g_font_24 ? g_font_24 : g_font_18);
    lv_obj_set_style_text_color(label, lv_color_hex(LIGHT_INK), 0);
    lv_obj_set_pos(label, 22, 21);
    m3_switch_create(card, 362, 21, track, knob);
    return card;
}

static void build_display_page(void)
{
    lv_obj_t * sc = build_db_scroll_page("显示和亮度");
    lv_obj_t * col = lv_obj_create(sc);
    lv_obj_remove_style_all(col);
    lv_obj_set_pos(col, 22, 227);
    lv_obj_set_size(col, 436, LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(col, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(col, 12, 0);
    lv_obj_set_style_pad_bottom(col, 64, 0);
    lv_obj_clear_flag(col, LV_OBJ_FLAG_CLICKABLE);

    volume_section_build(col, "亮度");
    volume_slider_card(col, "屏幕亮度", &g_display_brightness_slider,
                       &g_display_brightness_value, display_brightness_changed_cb);
    lv_slider_set_range(g_display_brightness_slider, 5, 100);

    volume_section_build(col, "熄屏");
    display_toggle_card(col, "屏幕常亮", &g_display_keep_track, &g_display_keep_knob,
                        display_keep_toggle_cb);
    g_display_timeout_panel = lv_obj_create(col);
    lv_obj_remove_style_all(g_display_timeout_panel);
    lv_obj_set_size(g_display_timeout_panel, 436, 118);
    light_surface(g_display_timeout_panel, 0xFAF9FC, 24);
    lv_obj_set_style_clip_corner(g_display_timeout_panel, true, 0);
    lv_obj_clear_flag(g_display_timeout_panel, LV_OBJ_FLAG_SCROLLABLE);
    volume_slider_content(g_display_timeout_panel, "熄屏时间", &g_display_timeout_slider,
                          &g_display_timeout_value, display_timeout_changed_cb);
    lv_slider_set_range(g_display_timeout_slider, 5, 120);

    volume_section_build(col, "平滑屏幕显示");
    display_toggle_card(col, "平滑熄屏", &g_display_smooth_off_track,
                        &g_display_smooth_off_knob, display_smooth_off_toggle_cb);
    g_display_two_stage_panel = lv_obj_create(col);
    lv_obj_remove_style_all(g_display_two_stage_panel);
    lv_obj_set_size(g_display_two_stage_panel, 436, 74);
    light_surface(g_display_two_stage_panel, 0xFAF9FC, 24);
    lv_obj_set_style_clip_corner(g_display_two_stage_panel, true, 0);
    lv_obj_clear_flag(g_display_two_stage_panel, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_flag(g_display_two_stage_panel, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(g_display_two_stage_panel, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_add_event_cb(g_display_two_stage_panel, display_two_stage_toggle_cb,
                        LV_EVENT_SHORT_CLICKED, NULL);
    lv_obj_t * two_stage_title = lv_label_create(g_display_two_stage_panel);
    lv_label_set_text(two_stage_title, "二阶熄屏");
    set_font(two_stage_title, g_font_24 ? g_font_24 : g_font_18);
    lv_obj_set_style_text_color(two_stage_title, lv_color_hex(LIGHT_INK), 0);
    lv_obj_set_pos(two_stage_title, 22, 21);
    m3_switch_create(g_display_two_stage_panel, 362, 21, &g_display_two_stage_track,
                     &g_display_two_stage_knob);
    display_toggle_card(col, "平滑亮屏", &g_display_smooth_on_track,
                        &g_display_smooth_on_knob, display_smooth_on_toggle_cb);

    display_ui_refresh(false);
}

static void rgain_apply_marks(int sel)
{
    for (int i = 0; i < 3; i++) {
        if (g_rgain_rows[i]) {
            lv_obj_set_style_bg_color(g_rgain_rows[i],
                                      lv_color_hex(i == sel ? LIGHT_SELECTED : 0xFAF9FC), 0);
            lv_obj_set_style_bg_opa(g_rgain_rows[i], LV_OPA_COVER, 0);
        }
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
    lv_obj_t * sc = build_db_scroll_page("声音调节");
    lv_obj_t * b = build_main_block(sc, 227, 3);
    build_main_row(b, 0, "均衡器", "十段均衡器", "graphic_eq",
                   SETTINGS_COLOR_DB, PAGE_EQ, false);
    build_main_row(b, 84, "PEQ", "十段参数均衡", "tune",
                   SETTINGS_COLOR_DB, PAGE_PEQ, false);
    build_main_row(b, 168, "MSEB", "10 项音色调节", "waves",
                   SETTINGS_COLOR_DB, PAGE_MSEB, true);
}

static void build_fx_menu_page(void)
{
    lv_obj_t * sc = build_db_scroll_page("声音增强功能");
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
    lv_obj_t * sc = build_db_scroll_page("声音");
    lv_obj_t * b = build_main_block(sc, 227, 2);
    build_main_row(b, 0, "音频输出", "音量与输出路由", "speaker",
                   SETTINGS_COLOR_DB, PAGE_AUDIO, false);
    build_main_row(b, 84, "回放增益", "ReplayGain 音量平衡", "balance",
                   SETTINGS_COLOR_DB, PAGE_PLAY, true);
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
    lv_obj_set_pos(label, 22, 22);
    lv_obj_set_size(label, 320, 36);
    db_switch_build(card, 362, 22, id);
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
    g_cur_scroll = g_db_scroll;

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

static void dev_cover_refresh(bool animate)
{
    bool lazy_on = shelf_ui_cover_lazy_enabled();
    m3_switch_set(g_dev_lazy_sw_track, g_dev_lazy_sw_knob, lazy_on);
    m3_expand_animate(g_dev_lazy_panel, lazy_on, 114, animate);

    int lazy = shelf_ui_cover_lazy_ms_raw();
    for (int i = 0; i < 8; i++) {
        bool act = g_lazy_ms_vals[i] == lazy;
        if (g_dev_lazy_pills[i])
            lv_obj_set_style_bg_color(g_dev_lazy_pills[i],
                lv_color_hex(act ? LIGHT_PRIMARY : LIGHT_SURFACE), 0);
        if (g_dev_lazy_lbls[i])
            lv_obj_set_style_text_color(g_dev_lazy_lbls[i],
                lv_color_hex(act ? 0xFFFFFF : LIGHT_INK), 0);
    }

    bool pf_on = shelf_ui_cover_prefetch_enabled();
    m3_switch_set(g_dev_prefetch_sw_track, g_dev_prefetch_sw_knob, pf_on);
    m3_expand_animate(g_dev_prefetch_panel, pf_on, 246, animate);

    int mode = shelf_ui_cover_prefetch_mode_raw();
    if (mode != SHELF_COVER_PREFETCH_LOOKAHEAD_FIRST)
        mode = SHELF_COVER_PREFETCH_VISIBLE_FIRST;
    for (int i = 0; i < 2; i++) {
        int want = (i == 0) ? SHELF_COVER_PREFETCH_VISIBLE_FIRST
                            : SHELF_COVER_PREFETCH_LOOKAHEAD_FIRST;
        bool act = (mode == want);
        if (g_dev_prefetch_rows[i])
            lv_obj_set_style_bg_opa(g_dev_prefetch_rows[i], act ? 80 : 0, 0);
        if (g_dev_prefetch_marks[i]) {
            if (act) lv_obj_remove_flag(g_dev_prefetch_marks[i], LV_OBJ_FLAG_HIDDEN);
            else lv_obj_add_flag(g_dev_prefetch_marks[i], LV_OBJ_FLAG_HIDDEN);
        }
    }
    int cnt = shelf_ui_cover_prefetch_rows();
    for (int i = 0; i < 3; i++) {
        bool act = g_prefetch_cnt_vals[i] == cnt;
        if (g_dev_pcnt_pills[i])
            lv_obj_set_style_bg_color(g_dev_pcnt_pills[i],
                lv_color_hex(act ? LIGHT_PRIMARY : LIGHT_SURFACE), 0);
        if (g_dev_pcnt_lbls[i])
            lv_obj_set_style_text_color(g_dev_pcnt_lbls[i],
                lv_color_hex(act ? 0xFFFFFF : LIGHT_INK), 0);
    }
}

static void dev_lazy_toggle_cb(lv_event_t * e)
{
    lv_event_stop_bubbling(e);
    shelf_ui_set_cover_lazy_enabled(!shelf_ui_cover_lazy_enabled());
    dev_cover_refresh(true);
}

static void dev_lazy_cb(lv_event_t * e)
{
    lv_event_stop_bubbling(e);
    int idx = (int) (intptr_t) lv_event_get_user_data(e);
    if (idx < 0 || idx >= 8) return;
    shelf_ui_set_cover_lazy_ms(g_lazy_ms_vals[idx]);
    dev_cover_refresh(false);
}

static void dev_prefetch_toggle_cb(lv_event_t * e)
{
    lv_event_stop_bubbling(e);
    shelf_ui_set_cover_prefetch_enabled(!shelf_ui_cover_prefetch_enabled());
    dev_cover_refresh(true);
}

static void dev_prefetch_mode_cb(lv_event_t * e)
{
    lv_event_stop_bubbling(e);
    int mode = (int) (intptr_t) lv_event_get_user_data(e);
    shelf_ui_set_cover_prefetch_mode(mode);
    dev_cover_refresh(false);
}

static void dev_prefetch_cnt_cb(lv_event_t * e)
{
    lv_event_stop_bubbling(e);
    int idx = (int) (intptr_t) lv_event_get_user_data(e);
    if (idx < 0 || idx >= 3) return;
    shelf_ui_set_cover_prefetch_rows(g_prefetch_cnt_vals[idx]);
    dev_cover_refresh(false);
}

static void dev_perf_toggle_cb(lv_event_t * e)
{
    lv_event_stop_bubbling(e);
    bool next = !shelf_ui_perf_overlay();
    shelf_ui_set_perf_overlay(next);
    m3_switch_set(g_dev_perf_sw_track, g_dev_perf_sw_knob, next);
}

static void adb_refresh_ui(bool force)
{
    if (!g_adb_sw_track || !g_adb_status_lbl) return;
    shelf_adb_state_t st;
    shelf_adb_get_state(&st);
    if (!force && st.seq == g_adb_sig) return;
    g_adb_sig = st.seq;
    m3_switch_set(g_adb_sw_track, g_adb_sw_knob, st.enabled);
    const char * text = st.message[0] ? st.message : (st.active ? "已开启" : "未开启");
    lv_label_set_text(g_adb_status_lbl, text);
    bool failed = strstr(text, "失败") != NULL;
    uint32_t color = failed ? 0xB3261E : (st.active ? LIGHT_PRIMARY : LIGHT_MUTED);
    lv_obj_set_style_text_color(g_adb_status_lbl, lv_color_hex(color), 0);
}

static void adb_toggle_cb(lv_event_t * e)
{
    lv_event_stop_bubbling(e);
    shelf_adb_state_t st;
    shelf_adb_get_state(&st);
    shelf_adb_set_enabled(!st.enabled);
    adb_refresh_ui(true);
}

static void storage_refresh_ui(bool force)
{
    if (!g_storage_sw_track || !g_storage_status_lbl) return;
    shelf_mass_storage_state_t st;
    shelf_mass_storage_get_state(&st);
    if (!force && st.seq == g_storage_sig) return;
    g_storage_sig = st.seq;
    m3_switch_set(g_storage_sw_track, g_storage_sw_knob, st.enabled);
    const char * text = st.message[0] ? st.message : (st.exported ? "已开启" : "未开启");
    lv_label_set_text(g_storage_status_lbl, text);
    bool failed = strstr(text, "失败") != NULL;
    uint32_t color = failed ? 0xB3261E : (st.exported ? LIGHT_PRIMARY : LIGHT_MUTED);
    lv_obj_set_style_text_color(g_storage_status_lbl, lv_color_hex(color), 0);
}

static void storage_toggle_cb(lv_event_t * e)
{
    lv_event_stop_bubbling(e);
    shelf_mass_storage_state_t st;
    shelf_mass_storage_get_state(&st);
    shelf_mass_storage_set_enabled(!st.enabled);
    storage_refresh_ui(true);
}

static void mtp_refresh_ui(bool force)
{
    if (!g_mtp_dac_sw_track || !g_mtp_mtp_sw_track || !g_mtp_status_lbl) return;
    shelf_mtp_state_t st;
    shelf_mtp_get_state(&st);
    if (!force && st.seq == g_mtp_sig) return;
    g_mtp_sig = st.seq;
    m3_switch_set(g_mtp_dac_sw_track, g_mtp_dac_sw_knob, st.dac);
    m3_switch_set(g_mtp_mtp_sw_track, g_mtp_mtp_sw_knob, st.mtp);
    const char * text = st.message[0] ? st.message : (st.active ? "已开启" : "未开启");
    lv_label_set_text(g_mtp_status_lbl, text);
    bool failed = strstr(text, "失败") != NULL;
    uint32_t color = failed ? 0xB3261E : (st.active ? LIGHT_PRIMARY : LIGHT_MUTED);
    lv_obj_set_style_text_color(g_mtp_status_lbl, lv_color_hex(color), 0);
    unsigned int rate = shelf_mtp_get_rate();
    for (int i = 0; i < SHELF_MTP_RATE_COUNT; i++) {
        bool sel = shelf_mtp_rates[i] == rate;
        if (g_mtp_rate_pills[i])
            lv_obj_set_style_bg_color(g_mtp_rate_pills[i],
                lv_color_hex(sel ? LIGHT_PRIMARY : LIGHT_SURFACE), 0);
        if (g_mtp_rate_lbls[i])
            lv_obj_set_style_text_color(g_mtp_rate_lbls[i],
                lv_color_hex(sel ? 0xFFFFFF : LIGHT_INK), 0);
    }
}

static void mtp_dac_toggle_cb(lv_event_t * e)
{
    lv_event_stop_bubbling(e);
    shelf_mtp_state_t st;
    shelf_mtp_get_state(&st);
    shelf_mtp_set_dac(!st.dac);
    mtp_refresh_ui(true);
}

static void mtp_mtp_toggle_cb(lv_event_t * e)
{
    lv_event_stop_bubbling(e);
    shelf_mtp_state_t st;
    shelf_mtp_get_state(&st);
    shelf_mtp_set_mtp(!st.mtp);
    mtp_refresh_ui(true);
}

static void mtp_rate_cb(lv_event_t * e)
{
    lv_event_stop_bubbling(e);
    int idx = (int) (intptr_t) lv_event_get_user_data(e);
    if (idx < 0 || idx >= SHELF_MTP_RATE_COUNT) return;
    shelf_mtp_set_rate(shelf_mtp_rates[idx]);
    mtp_refresh_ui(true);
}

#define MAX_ICON_PACKS 16
typedef struct {
    char id[64];
    char name[64];
    char desc[128];
} icon_pack_entry_t;

static icon_pack_entry_t g_icon_packs[MAX_ICON_PACKS];
static int g_icon_pack_count;
static lv_obj_t * g_icon_pack_rows[MAX_ICON_PACKS];
static lv_obj_t * g_icon_pack_marks[MAX_ICON_PACKS];

static bool ip_copy_file(const char * src, const char * dst)
{
    FILE * in = fopen(src, "rb");
    if (!in) return false;
    FILE * out = fopen(dst, "wb");
    if (!out) { fclose(in); return false; }
    char buf[4096];
    size_t n;
    bool ok = true;
    while ((n = fread(buf, 1, sizeof(buf), in)) > 0) {
        if (fwrite(buf, 1, n, out) != n) { ok = false; break; }
    }
    fclose(in);
    fclose(out);
    return ok;
}

static void ip_read_meta(const char * dir, icon_pack_entry_t * e)
{
    snprintf(e->name, sizeof(e->name), "%s", e->id);
    snprintf(e->desc, sizeof(e->desc), "自定义图标包");
    char path[768];
    snprintf(path, sizeof(path), "%s/pack.json", dir);
    FILE * f = fopen(path, "r");
    if (!f) return;
    char buf[2048];
    size_t n = fread(buf, 1, sizeof(buf) - 1, f);
    fclose(f);
    buf[n] = '\0';
    cJSON * root = cJSON_Parse(buf);
    if (!root) return;
    cJSON * jname = cJSON_GetObjectItemCaseSensitive(root, "name");
    cJSON * jdesc = cJSON_GetObjectItemCaseSensitive(root, "desc");
    if (cJSON_IsString(jname) && jname->valuestring[0])
        snprintf(e->name, sizeof(e->name), "%s", jname->valuestring);
    if (cJSON_IsString(jdesc) && jdesc->valuestring[0])
        snprintf(e->desc, sizeof(e->desc), "%s", jdesc->valuestring);
    cJSON_Delete(root);
}

static void ip_scan_packs(void)
{
    g_icon_pack_count = 0;
    char root_dir[640];
    shelf_path(root_dir, sizeof(root_dir), "/icon_packs");
    DIR * d = opendir(root_dir);
    if (!d) return;
    struct dirent * ent;
    while ((ent = readdir(d)) != NULL && g_icon_pack_count < MAX_ICON_PACKS) {
        if (ent->d_name[0] == '.') continue;
        char pdir[768];
        if (snprintf(pdir, sizeof(pdir), "%s/%s", root_dir, ent->d_name) >= (int) sizeof(pdir))
            continue;
        struct stat st;
        if (stat(pdir, &st) != 0 || !S_ISDIR(st.st_mode)) continue;
        icon_pack_entry_t * e = &g_icon_packs[g_icon_pack_count++];
        memset(e, 0, sizeof(*e));
        snprintf(e->id, sizeof(e->id), "%s", ent->d_name);
        ip_read_meta(pdir, e);
    }
    closedir(d);
}

static void ip_refresh_marks(void)
{
    const char * cur = shelf_ui_icon_pack();
    for (int i = 0; i < g_icon_pack_count; i++) {
        bool sel = cur && strcmp(cur, g_icon_packs[i].id) == 0;
        if (g_icon_pack_rows[i])
            lv_obj_set_style_bg_color(g_icon_pack_rows[i],
                lv_color_hex(sel ? LIGHT_SELECTED : 0xFAF9FC), 0);
        if (g_icon_pack_marks[i])
            lv_obj_set_style_text_opa(g_icon_pack_marks[i],
                sel ? LV_OPA_COVER : LV_OPA_TRANSP, 0);
    }
}

static void ip_select_cb(lv_event_t * e)
{
    lv_event_stop_bubbling(e);
    int idx = (int) (intptr_t) lv_event_get_user_data(e);
    if (idx < 0 || idx >= g_icon_pack_count) return;
    shelf_ui_set_icon_pack(g_icon_packs[idx].id);
    shelf_ui_refresh_icons();
    ip_refresh_marks();
    shelf_ui_toast("已应用图标包", 1400);
}

static void ip_import_cb(lv_event_t * e)
{
    lv_event_stop_bubbling(e);
    const char * src_root = "/card/IconPacks";
    DIR * d = opendir(src_root);
    if (!d) {
        shelf_ui_toast("未在 /card/IconPacks 找到图标包", 1800);
        return;
    }
    char dst_root[640];
    shelf_path(dst_root, sizeof(dst_root), "/icon_packs");
    mkdir(dst_root, 0755);

    int imported = 0;
    struct dirent * ent;
    while ((ent = readdir(d)) != NULL) {
        if (ent->d_name[0] == '.') continue;
        char sdir[768], ddir[768];
        if (snprintf(sdir, sizeof(sdir), "%s/%s", src_root, ent->d_name) >= (int) sizeof(sdir)) continue;
        if (snprintf(ddir, sizeof(ddir), "%s/%s", dst_root, ent->d_name) >= (int) sizeof(ddir)) continue;
        struct stat st;
        if (stat(sdir, &st) != 0 || !S_ISDIR(st.st_mode)) continue;
        DIR * pd = opendir(sdir);
        if (!pd) continue;
        int copied = 0;
        mkdir(ddir, 0755);
        struct dirent * fe;
        while ((fe = readdir(pd)) != NULL) {
            if (fe->d_name[0] == '.') continue;
            const char * dot = strrchr(fe->d_name, '.');
            bool keep = (dot && strcasecmp(dot, ".png") == 0) ||
                        strcasecmp(fe->d_name, "pack.json") == 0;
            if (!keep) continue;
            char sf[960], df[960];
            if (snprintf(sf, sizeof(sf), "%s/%s", sdir, fe->d_name) >= (int) sizeof(sf)) continue;
            if (snprintf(df, sizeof(df), "%s/%s", ddir, fe->d_name) >= (int) sizeof(df)) continue;
            if (ip_copy_file(sf, df)) copied++;
        }
        closedir(pd);
        if (copied > 0) imported++;
    }
    closedir(d);

    char msg[64];
    if (imported > 0) snprintf(msg, sizeof(msg), "已导入 %d 套图标包", imported);
    else snprintf(msg, sizeof(msg), "未发现可导入的新图标包");
    shelf_ui_toast(msg, 1800);
    if (g_root && g_page == PAGE_ICON_PACKS) {
        lv_obj_clean(g_root);
        g_cur_scroll = NULL;
        build_icon_packs_page();
    }
}

static void build_icon_packs_page(void)
{
    lv_obj_t * sc = build_db_scroll_page("图标包");
    memset(g_icon_pack_rows, 0, sizeof(g_icon_pack_rows));
    memset(g_icon_pack_marks, 0, sizeof(g_icon_pack_marks));
    ip_scan_packs();

    static const char * const preview_ids[4] = { "music", "photos", "settings", "files" };
    int y = 227;
    for (int i = 0; i < g_icon_pack_count; i++) {
        lv_obj_t * card = ui_obj(sc, 22, y, 436, 128);
        lv_obj_add_flag(card, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_clear_flag(card, LV_OBJ_FLAG_GESTURE_BUBBLE);
        light_surface(card, 0xFAF9FC, 24);
        lv_obj_add_event_cb(card, ip_select_cb, LV_EVENT_SHORT_CLICKED,
                            (void *) (intptr_t) i);
        g_icon_pack_rows[i] = card;

        lv_obj_t * nm = lv_label_create(card);
        lv_label_set_text(nm, g_icon_packs[i].name);
        set_font(nm, g_font_18 ? g_font_18 : g_font_14);
        lv_obj_set_style_text_color(nm, lv_color_hex(LIGHT_INK), 0);
        lv_obj_set_pos(nm, 20, 14);

        lv_obj_t * ds = lv_label_create(card);
        lv_label_set_text(ds, g_icon_packs[i].desc);
        set_font(ds, g_font_12);
        lv_obj_set_style_text_color(ds, lv_color_hex(LIGHT_MUTED), 0);
        lv_label_set_long_mode(ds, LV_LABEL_LONG_MODE_DOTS);
        lv_obj_set_pos(ds, 20, 42);
        lv_obj_set_size(ds, 340, 18);

        lv_obj_t * mk = lv_label_create(card);
        lv_label_set_text(mk, "已选");
        set_font(mk, g_font_12);
        lv_obj_set_style_text_color(mk, lv_color_hex(LIGHT_PRIMARY), 0);
        lv_obj_set_pos(mk, 380, 18);
        g_icon_pack_marks[i] = mk;

        for (int k = 0; k < 4; k++) {
            char rel[160], full[640], src[656];
            snprintf(rel, sizeof(rel), "/icon_packs/%s/%s.png",
                     g_icon_packs[i].id, preview_ids[k]);
            shelf_path(full, sizeof(full), rel);
            if (access(full, R_OK) != 0) continue;
            snprintf(src, sizeof(src), "S:%s", full);
            lv_obj_t * im = lv_image_create(card);
            lv_image_set_src(im, src);
            lv_obj_set_pos(im, 20 + k * 48, 72);
            lv_obj_set_size(im, 38, 38);
            lv_image_set_inner_align(im, LV_IMAGE_ALIGN_COVER);
            lv_obj_set_style_radius(im, 10, 0);
            lv_obj_set_style_clip_corner(im, true, 0);
            lv_obj_clear_flag(im, LV_OBJ_FLAG_CLICKABLE);
        }
        y += 142;
    }

    if (g_icon_pack_count == 0) {
        lv_obj_t * empty = lv_label_create(sc);
        lv_label_set_text(empty, "未检测到内置图标包");
        set_font(empty, g_font_14);
        lv_obj_set_style_text_color(empty, lv_color_hex(LIGHT_MUTED), 0);
        lv_obj_set_pos(empty, 28, y);
        y += 40;
    }

    lv_obj_t * imp = ui_obj(sc, 22, y + 8, 436, 56);
    lv_obj_add_flag(imp, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(imp, LV_OBJ_FLAG_GESTURE_BUBBLE);
    light_surface(imp, LIGHT_PRIMARY, 28);
    lv_obj_add_event_cb(imp, ip_import_cb, LV_EVENT_SHORT_CLICKED, NULL);
    lv_obj_t * il = lv_label_create(imp);
    lv_label_set_text(il, "从存储卡导入图标包");
    set_font(il, g_font_18 ? g_font_18 : g_font_14);
    lv_obj_set_style_text_color(il, lv_color_white(), 0);
    lv_obj_center(il);

    lv_obj_t * hint = lv_label_create(sc);
    lv_label_set_text(hint, "将包含 <应用ID>.png（如 music.png、photos.png）及可选 pack.json 的文件夹放入存储卡 /IconPacks/ 即可导入。");
    set_font(hint, g_font_12);
    lv_label_set_long_mode(hint, LV_LABEL_LONG_MODE_WRAP);
    lv_obj_set_style_text_color(hint, lv_color_hex(LIGHT_MUTED), 0);
    lv_obj_set_pos(hint, 28, y + 78);
    lv_obj_set_size(hint, 424, 48);
    ui_obj(sc, 0, y + 132, 1, 48);

    ip_refresh_marks();
}

static void build_developer_page(void)
{
    lv_obj_t * sc = build_db_scroll_page("开发者选项");
    lv_obj_t * b = build_main_block(sc, 227, 5);
    build_main_row(b, 0, "界面动画过渡", "页面切换动效", "swap_horiz",
                   SETTINGS_COLOR_DB, PAGE_UI_TRANSITION, false);
    build_main_row(b, 84, "曲库封面加载", "懒加载", "image",
                   SETTINGS_COLOR_DB, PAGE_DEV_COVER_LOAD, false);
    build_main_row(b, 168, "资源占用调试", "帧率与内存占用", "tune",
                   SETTINGS_COLOR_DB, PAGE_DEV_PERF, false);
    build_main_row(b, 252, "ADB 调试", "USB 调试", "usb",
                   SETTINGS_COLOR_DB, PAGE_DEV_ADB, false);
    build_main_row(b, 336, "大容量存储", "U 盘模式 / 卸载存储卡", "usb",
                   SETTINGS_COLOR_DB, PAGE_STORAGE, true);
}

static void build_dev_cover_load_page(void)
{
    lv_obj_t * sc = build_db_scroll_page("曲库封面加载");
    memset(g_dev_lazy_pills, 0, sizeof(g_dev_lazy_pills));
    memset(g_dev_lazy_lbls, 0, sizeof(g_dev_lazy_lbls));
    memset(g_dev_prefetch_rows, 0, sizeof(g_dev_prefetch_rows));
    memset(g_dev_prefetch_marks, 0, sizeof(g_dev_prefetch_marks));
    memset(g_dev_pcnt_pills, 0, sizeof(g_dev_pcnt_pills));
    memset(g_dev_pcnt_lbls, 0, sizeof(g_dev_pcnt_lbls));

    /* Flex-column flow container so animated expand/collapse smoothly pushes siblings. */
    lv_obj_t * col = lv_obj_create(sc);
    lv_obj_remove_style_all(col);
    lv_obj_set_pos(col, 22, 227);
    lv_obj_set_size(col, 436, LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(col, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(col, 12, 0);
    lv_obj_set_style_pad_bottom(col, 64, 0);
    lv_obj_clear_flag(col, LV_OBJ_FLAG_CLICKABLE);

    /* Section 1: Lazy-load toggle */
    lv_obj_t * lsw = lv_obj_create(col);
    lv_obj_remove_style_all(lsw);
    lv_obj_set_size(lsw, 436, 74);
    light_surface(lsw, 0xFAF9FC, 24);
    lv_obj_add_flag(lsw, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(lsw, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_add_event_cb(lsw, dev_lazy_toggle_cb, LV_EVENT_SHORT_CLICKED, NULL);
    lv_obj_t * lt = lv_label_create(lsw);
    lv_label_set_text(lt, "开启懒加载");
    set_font(lt, g_font_24 ? g_font_24 : g_font_18);
    lv_obj_set_style_text_color(lt, lv_color_hex(LIGHT_INK), 0);
    lv_obj_set_pos(lt, 22, 21);
    m3_switch_create(lsw, 362, 21, &g_dev_lazy_sw_track, &g_dev_lazy_sw_knob);

    /* Expandable lazy-load delay 8-pill card (5, 10, 20, 30, 50, 100, 200, 500ms) */
    g_dev_lazy_panel = lv_obj_create(col);
    lv_obj_remove_style_all(g_dev_lazy_panel);
    lv_obj_set_size(g_dev_lazy_panel, 436, 114);
    light_surface(g_dev_lazy_panel, 0xFAF9FC, 24);
    lv_obj_set_style_clip_corner(g_dev_lazy_panel, true, 0);
    lv_obj_clear_flag(g_dev_lazy_panel, LV_OBJ_FLAG_SCROLLABLE);

    static const char * const lazy_labels[8] = {
        "5ms", "10ms", "20ms", "30ms", "50ms", "100ms", "200ms", "500ms"
    };
    for (int i = 0; i < 8; i++) {
        int r = i / 4;
        int c = i % 4;
        lv_obj_t * pill = ui_obj(g_dev_lazy_panel, 16 + c * 102, 14 + r * 46, 94, 38);
        light_surface(pill, LIGHT_SURFACE, 19);
        lv_obj_add_flag(pill, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_clear_flag(pill, LV_OBJ_FLAG_GESTURE_BUBBLE);
        lv_obj_add_event_cb(pill, dev_lazy_cb, LV_EVENT_SHORT_CLICKED,
                            (void *) (intptr_t) i);
        lv_obj_t * pl = lv_label_create(pill);
        lv_label_set_text(pl, lazy_labels[i]);
        set_font(pl, g_font_14);
        lv_obj_center(pl);
        g_dev_lazy_pills[i] = pill;
        g_dev_lazy_lbls[i] = pl;
    }

    /* Outside-card note for lazy-load */
    lv_obj_t * lnote = lv_label_create(col);
    lv_label_set_text(lnote, "懒加载允许等待滚动稳定后再加载封面内容。关闭懒加载会导致快速滑动时的性能降低。");
    set_font(lnote, g_font_14);
    lv_label_set_long_mode(lnote, LV_LABEL_LONG_MODE_WRAP);
    lv_obj_set_style_text_color(lnote, lv_color_hex(LIGHT_MUTED), 0);
    lv_obj_set_width(lnote, 424);
    lv_obj_set_style_pad_left(lnote, 6, 0);
    lv_obj_set_style_pad_bottom(lnote, 8, 0);

    /* Section 2: Prefetch toggle */
    lv_obj_t * psw = lv_obj_create(col);
    lv_obj_remove_style_all(psw);
    lv_obj_set_size(psw, 436, 74);
    light_surface(psw, 0xFAF9FC, 24);
    lv_obj_add_flag(psw, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(psw, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_add_event_cb(psw, dev_prefetch_toggle_cb, LV_EVENT_SHORT_CLICKED, NULL);
    lv_obj_t * pt = lv_label_create(psw);
    lv_label_set_text(pt, "开启预加载");
    set_font(pt, g_font_24 ? g_font_24 : g_font_18);
    lv_obj_set_style_text_color(pt, lv_color_hex(LIGHT_INK), 0);
    lv_obj_set_pos(pt, 22, 21);
    m3_switch_create(psw, 362, 21, &g_dev_prefetch_sw_track, &g_dev_prefetch_sw_knob);

    /* Expandable prefetch options panel */
    g_dev_prefetch_panel = lv_obj_create(col);
    lv_obj_remove_style_all(g_dev_prefetch_panel);
    lv_obj_set_size(g_dev_prefetch_panel, 436, 246);
    light_surface(g_dev_prefetch_panel, 0xFAF9FC, 24);
    lv_obj_set_style_clip_corner(g_dev_prefetch_panel, true, 0);
    lv_obj_clear_flag(g_dev_prefetch_panel, LV_OBJ_FLAG_SCROLLABLE);

    static const char * const pmode_titles[2] = {
        "当前优先 + 预加载（推荐）",
        "下方优先预加载",
    };
    static const char * const pmode_subs[2] = {
        "先出当前屏，空闲时按滚动方向预取",
        "按滚动方向先预取屏外若干行，再补当前屏",
    };
    static const int pmode_vals[2] = {
        SHELF_COVER_PREFETCH_VISIBLE_FIRST,
        SHELF_COVER_PREFETCH_LOOKAHEAD_FIRST,
    };
    for (int i = 0; i < 2; i++) {
        lv_obj_t * row = ui_obj(g_dev_prefetch_panel, 0, 8 + i * 66, 436, 66);
        lv_obj_add_flag(row, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_clear_flag(row, LV_OBJ_FLAG_GESTURE_BUBBLE);
        lv_obj_set_style_bg_color(row, lv_color_hex(LIGHT_SELECTED), 0);
        lv_obj_set_style_bg_opa(row, 0, 0);
        lv_obj_add_event_cb(row, dev_prefetch_mode_cb, LV_EVENT_SHORT_CLICKED,
                            (void *) (intptr_t) pmode_vals[i]);
        lv_obj_t * rt = lv_label_create(row);
        lv_label_set_text(rt, pmode_titles[i]);
        set_font(rt, g_font_18 ? g_font_18 : g_font_14);
        lv_obj_set_style_text_color(rt, lv_color_hex(LIGHT_INK), 0);
        lv_obj_set_pos(rt, 20, 10);
        lv_obj_t * rs = lv_label_create(row);
        lv_label_set_text(rs, pmode_subs[i]);
        set_font(rs, g_font_12);
        lv_obj_set_style_text_color(rs, lv_color_hex(LIGHT_MUTED), 0);
        lv_obj_set_pos(rs, 20, 38);
        lv_obj_t * mark = lv_label_create(row);
        lv_label_set_text(mark, "已选");
        set_font(mark, g_font_12);
        lv_obj_set_style_text_color(mark, lv_color_hex(LIGHT_PRIMARY), 0);
        lv_obj_set_style_text_align(mark, LV_TEXT_ALIGN_RIGHT, 0);
        lv_obj_set_pos(mark, 356, 22);
        lv_obj_set_size(mark, 60, 20);
        lv_obj_add_flag(mark, LV_OBJ_FLAG_HIDDEN);
        g_dev_prefetch_rows[i] = row;
        g_dev_prefetch_marks[i] = mark;
        lv_obj_t * line = ui_obj(row, 20, 65, 396, 1);
        lv_obj_clear_flag(line, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_set_style_bg_color(line, lv_color_hex(LIGHT_MUTED), 0);
        lv_obj_set_style_bg_opa(line, 26, 0);
    }

    lv_obj_t * rlbl = lv_label_create(g_dev_prefetch_panel);
    lv_label_set_text(rlbl, "预加载行数");
    set_font(rlbl, g_font_18 ? g_font_18 : g_font_14);
    lv_obj_set_style_text_color(rlbl, lv_color_hex(LIGHT_INK), 0);
    lv_obj_set_pos(rlbl, 20, 152);
    static const char * const pcnt_labels[3] = { "4 行", "8 行", "12 行" };
    for (int i = 0; i < 3; i++) {
        lv_obj_t * pill = ui_obj(g_dev_prefetch_panel, 18 + i * 136, 190, 124, 40);
        light_surface(pill, LIGHT_SURFACE, 20);
        lv_obj_add_flag(pill, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_clear_flag(pill, LV_OBJ_FLAG_GESTURE_BUBBLE);
        lv_obj_add_event_cb(pill, dev_prefetch_cnt_cb, LV_EVENT_SHORT_CLICKED,
                            (void *) (intptr_t) i);
        lv_obj_t * pl = lv_label_create(pill);
        lv_label_set_text(pl, pcnt_labels[i]);
        set_font(pl, g_font_14);
        lv_obj_center(pl);
        g_dev_pcnt_pills[i] = pill;
        g_dev_pcnt_lbls[i] = pl;
    }

    /* Outside-card note for prefetch */
    lv_obj_t * pnote = lv_label_create(col);
    lv_label_set_text(pnote, "预加载将预先加载滚动时即将显示的封面图片。");
    set_font(pnote, g_font_14);
    lv_label_set_long_mode(pnote, LV_LABEL_LONG_MODE_WRAP);
    lv_obj_set_style_text_color(pnote, lv_color_hex(LIGHT_MUTED), 0);
    lv_obj_set_width(pnote, 424);
    lv_obj_set_style_pad_left(pnote, 6, 0);

    dev_cover_refresh(false);
}

static void build_dev_perf_page(void)
{
    lv_obj_t * sc = build_db_scroll_page("资源占用调试");
    lv_obj_t * card = ui_obj(sc, 22, 227, 436, 77);
    light_surface(card, 0xFAF9FC, 24);
    lv_obj_add_flag(card, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(card, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_add_event_cb(card, dev_perf_toggle_cb, LV_EVENT_SHORT_CLICKED, NULL);
    lv_obj_t * lbl = lv_label_create(card);
    lv_label_set_text(lbl, "显示帧率与内存占用");
    set_font(lbl, g_font_24 ? g_font_24 : g_font_18);
    lv_obj_set_style_text_color(lbl, lv_color_hex(LIGHT_INK), 0);
    lv_obj_set_pos(lbl, 22, 22);
    m3_switch_create(card, 362, 22, &g_dev_perf_sw_track, &g_dev_perf_sw_knob);
    m3_switch_set(g_dev_perf_sw_track, g_dev_perf_sw_knob, shelf_ui_perf_overlay());

    lv_obj_t * note = lv_label_create(sc);
    lv_label_set_text(note, "开启后将在屏幕顶部状态栏实时显示当前界面帧率（FPS）与可用内存占用情况。");
    set_font(note, g_font_14);
    lv_label_set_long_mode(note, LV_LABEL_LONG_MODE_WRAP);
    lv_obj_set_style_text_color(note, lv_color_hex(LIGHT_MUTED), 0);
    lv_obj_set_pos(note, 28, 320);
    lv_obj_set_size(note, 424, 56);
}

static void build_dev_adb_page(void)
{
    lv_obj_t * sc = build_db_scroll_page("ADB 调试");

    lv_obj_t * card = ui_obj(sc, 22, 227, 436, 77);
    light_surface(card, 0xFAF9FC, 24);
    lv_obj_add_flag(card, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(card, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_add_event_cb(card, adb_toggle_cb, LV_EVENT_SHORT_CLICKED, NULL);
    lv_obj_t * lbl = lv_label_create(card);
    lv_label_set_text(lbl, "开启 ADB");
    set_font(lbl, g_font_24 ? g_font_24 : g_font_18);
    lv_obj_set_style_text_color(lbl, lv_color_hex(LIGHT_INK), 0);
    lv_obj_set_pos(lbl, 22, 22);
    m3_switch_create(card, 362, 22, &g_adb_sw_track, &g_adb_sw_knob);

    lv_obj_t * st = ui_obj(sc, 22, 320, 436, 64);
    light_surface(st, 0xFAF9FC, 24);
    lv_obj_t * stl = lv_label_create(st);
    lv_label_set_text(stl, "当前状态");
    set_font(stl, g_font_18 ? g_font_18 : g_font_14);
    lv_obj_set_style_text_color(stl, lv_color_hex(LIGHT_INK), 0);
    lv_obj_set_pos(stl, 22, 21);
    g_adb_status_lbl = lv_label_create(st);
    lv_label_set_text(g_adb_status_lbl, "未开启");
    set_font(g_adb_status_lbl, g_font_14);
    lv_label_set_long_mode(g_adb_status_lbl, LV_LABEL_LONG_MODE_DOTS);
    lv_obj_set_style_text_align(g_adb_status_lbl, LV_TEXT_ALIGN_RIGHT, 0);
    lv_obj_set_style_text_color(g_adb_status_lbl, lv_color_hex(LIGHT_MUTED), 0);
    lv_obj_set_pos(g_adb_status_lbl, 140, 21);
    lv_obj_set_size(g_adb_status_lbl, 274, 24);

    lv_obj_t * hint = lv_label_create(sc);
    lv_label_set_text(hint, "开启后可通过 USB 连接电脑使用 adb 调试。ADB 开启期间会占用 USB 端口，USB OTG 外接存储暂不可用。");
    set_font(hint, g_font_14);
    lv_label_set_long_mode(hint, LV_LABEL_LONG_MODE_WRAP);
    lv_obj_set_style_text_color(hint, lv_color_hex(LIGHT_MUTED), 0);
    lv_obj_set_pos(hint, 28, 404);
    lv_obj_set_size(hint, 424, 72);

    g_adb_sig = 0;
    adb_refresh_ui(true);
}

static void build_mtp_page(void)
{
    lv_obj_t * sc = build_db_scroll_page("USB 声卡 / 文件传输");

    lv_obj_t * card = ui_obj(sc, 22, 227, 436, 77);
    light_surface(card, 0xFAF9FC, 24);
    lv_obj_add_flag(card, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(card, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_add_event_cb(card, mtp_dac_toggle_cb, LV_EVENT_SHORT_CLICKED, NULL);
    lv_obj_t * lbl = lv_label_create(card);
    lv_label_set_text(lbl, "USB 声卡");
    set_font(lbl, g_font_24 ? g_font_24 : g_font_18);
    lv_obj_set_style_text_color(lbl, lv_color_hex(LIGHT_INK), 0);
    lv_obj_set_pos(lbl, 22, 18);
    lv_obj_t * sub = lv_label_create(card);
    lv_label_set_text(sub, "电脑音频从 R1 输出，本地播放停止");
    set_font(sub, g_font_12);
    lv_obj_set_style_text_color(sub, lv_color_hex(LIGHT_MUTED), 0);
    lv_obj_set_pos(sub, 22, 48);
    m3_switch_create(card, 362, 22, &g_mtp_dac_sw_track, &g_mtp_dac_sw_knob);

    lv_obj_t * card2 = ui_obj(sc, 22, 312, 436, 77);
    light_surface(card2, 0xFAF9FC, 24);
    lv_obj_add_flag(card2, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(card2, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_add_event_cb(card2, mtp_mtp_toggle_cb, LV_EVENT_SHORT_CLICKED, NULL);
    lv_obj_t * lbl2 = lv_label_create(card2);
    lv_label_set_text(lbl2, "MTP 文件传输");
    set_font(lbl2, g_font_24 ? g_font_24 : g_font_18);
    lv_obj_set_style_text_color(lbl2, lv_color_hex(LIGHT_INK), 0);
    lv_obj_set_pos(lbl2, 22, 18);
    lv_obj_t * sub2 = lv_label_create(card2);
    lv_label_set_text(sub2, "电脑访问存储卡，不影响本地播放");
    set_font(sub2, g_font_12);
    lv_obj_set_style_text_color(sub2, lv_color_hex(LIGHT_MUTED), 0);
    lv_obj_set_pos(sub2, 22, 48);
    m3_switch_create(card2, 362, 22, &g_mtp_mtp_sw_track, &g_mtp_mtp_sw_knob);

    lv_obj_t * st = ui_obj(sc, 22, 400, 436, 64);
    light_surface(st, 0xFAF9FC, 24);
    lv_obj_t * stl = lv_label_create(st);
    lv_label_set_text(stl, "当前状态");
    set_font(stl, g_font_18 ? g_font_18 : g_font_14);
    lv_obj_set_style_text_color(stl, lv_color_hex(LIGHT_INK), 0);
    lv_obj_set_pos(stl, 22, 21);
    g_mtp_status_lbl = lv_label_create(st);
    lv_label_set_text(g_mtp_status_lbl, "未开启");
    set_font(g_mtp_status_lbl, g_font_14);
    lv_label_set_long_mode(g_mtp_status_lbl, LV_LABEL_LONG_MODE_DOTS);
    lv_obj_set_style_text_align(g_mtp_status_lbl, LV_TEXT_ALIGN_RIGHT, 0);
    lv_obj_set_style_text_color(g_mtp_status_lbl, lv_color_hex(LIGHT_MUTED), 0);
    lv_obj_set_pos(g_mtp_status_lbl, 140, 21);
    lv_obj_set_size(g_mtp_status_lbl, 274, 24);

    lv_obj_t * rc = ui_obj(sc, 22, 476, 436, 140);
    light_surface(rc, 0xFAF9FC, 24);
    lv_obj_t * rl = lv_label_create(rc);
    lv_label_set_text(rl, "USB 声卡采样率");
    set_font(rl, g_font_18 ? g_font_18 : g_font_14);
    lv_obj_set_style_text_color(rl, lv_color_hex(LIGHT_INK), 0);
    lv_obj_set_pos(rl, 22, 14);
    lv_obj_t * rn = lv_label_create(rc);
    lv_label_set_text(rn, "重新开启生效");
    set_font(rn, g_font_12);
    lv_obj_set_style_text_color(rn, lv_color_hex(LIGHT_MUTED), 0);
    lv_obj_set_style_text_align(rn, LV_TEXT_ALIGN_RIGHT, 0);
    lv_obj_set_pos(rn, 220, 16);
    lv_obj_set_size(rn, 194, 20);
    static const char * const rate_labels[SHELF_MTP_RATE_COUNT] = {
        "44.1k", "48k", "88.2k", "96k", "176.4k", "192k", "352.8k", "384k"
    };
    for (int i = 0; i < SHELF_MTP_RATE_COUNT; i++) {
        int r = i / 4;
        int c = i % 4;
        lv_obj_t * pill = ui_obj(rc, 16 + c * 102, 48 + r * 46, 94, 36);
        light_surface(pill, LIGHT_SURFACE, 18);
        lv_obj_add_flag(pill, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_clear_flag(pill, LV_OBJ_FLAG_GESTURE_BUBBLE);
        lv_obj_add_event_cb(pill, mtp_rate_cb, LV_EVENT_SHORT_CLICKED,
                            (void *) (intptr_t) i);
        lv_obj_t * pl = lv_label_create(pill);
        lv_label_set_text(pl, rate_labels[i]);
        set_font(pl, g_font_14);
        lv_obj_center(pl);
        g_mtp_rate_pills[i] = pill;
        g_mtp_rate_lbls[i] = pl;
    }

    lv_obj_t * hint = lv_label_create(sc);
    lv_label_set_text(hint, "两个开关可单独或同时开启。USB 声卡：电脑音频从 R1 输出，本地播放停止；MTP 文件传输：电脑访问存储卡，不影响本地播放。USB 声卡模式下，R1 的播放/上一曲/下一曲键会控制电脑媒体。切换模式时 USB 会重新枚举。采样率按音源选择，重新开启生效。USB OTG 外接存储、ADB 和大容量存储暂不可用。");
    set_font(hint, g_font_14);
    lv_label_set_long_mode(hint, LV_LABEL_LONG_WRAP);
    lv_obj_set_style_text_color(hint, lv_color_hex(LIGHT_MUTED), 0);
    lv_obj_set_pos(hint, 28, 636);
    lv_obj_set_size(hint, 424, 150);

    g_mtp_sig = 0;
    mtp_refresh_ui(true);
}

static void build_storage_page(void)
{
    lv_obj_t * sc = build_db_scroll_page("大容量存储");

    lv_obj_t * card = ui_obj(sc, 22, 227, 436, 77);
    light_surface(card, 0xFAF9FC, 24);
    lv_obj_add_flag(card, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(card, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_add_event_cb(card, storage_toggle_cb, LV_EVENT_SHORT_CLICKED, NULL);
    lv_obj_t * lbl = lv_label_create(card);
    lv_label_set_text(lbl, "开启大容量存储");
    set_font(lbl, g_font_24 ? g_font_24 : g_font_18);
    lv_obj_set_style_text_color(lbl, lv_color_hex(LIGHT_INK), 0);
    lv_obj_set_pos(lbl, 22, 22);
    m3_switch_create(card, 362, 22, &g_storage_sw_track, &g_storage_sw_knob);

    lv_obj_t * st = ui_obj(sc, 22, 320, 436, 64);
    light_surface(st, 0xFAF9FC, 24);
    lv_obj_t * stl = lv_label_create(st);
    lv_label_set_text(stl, "当前状态");
    set_font(stl, g_font_18 ? g_font_18 : g_font_14);
    lv_obj_set_style_text_color(stl, lv_color_hex(LIGHT_INK), 0);
    lv_obj_set_pos(stl, 22, 21);
    g_storage_status_lbl = lv_label_create(st);
    lv_label_set_text(g_storage_status_lbl, "未开启");
    set_font(g_storage_status_lbl, g_font_14);
    lv_label_set_long_mode(g_storage_status_lbl, LV_LABEL_LONG_MODE_DOTS);
    lv_obj_set_style_text_align(g_storage_status_lbl, LV_TEXT_ALIGN_RIGHT, 0);
    lv_obj_set_style_text_color(g_storage_status_lbl, lv_color_hex(LIGHT_MUTED), 0);
    lv_obj_set_pos(g_storage_status_lbl, 140, 21);
    lv_obj_set_size(g_storage_status_lbl, 274, 24);

    lv_obj_t * hint = lv_label_create(sc);
    lv_label_set_text(hint, "U 盘模式：开启后 R1 会作为 U 盘连接电脑，期间无法播放本机音乐，OTG 外接存储、ADB 和 USB 文件传输暂不可用。请先在电脑上安全弹出，再关闭此开关。");
    set_font(hint, g_font_14);
    lv_label_set_long_mode(hint, LV_LABEL_LONG_MODE_WRAP);
    lv_obj_set_style_text_color(hint, lv_color_hex(LIGHT_MUTED), 0);
    lv_obj_set_pos(hint, 28, 404);
    lv_obj_set_size(hint, 424, 88);

    g_storage_sig = 0;
    storage_refresh_ui(true);
}

static void personalize_open_cb(lv_event_t * e)
{
    lv_event_stop_bubbling(e);
    int page = (int) (intptr_t) lv_event_get_user_data(e);
    nav_push(g_page);
    request_page(page);
}

static void personalize_ph_toggle_cb(lv_event_t * e)
{
    lv_event_stop_bubbling(e);
    int next = shelf_ui_cover_placeholder() == SHELF_COVER_PLACEHOLDER_GRAY_MINIMAL
        ? SHELF_COVER_PLACEHOLDER_COLOR_GLYPH
        : SHELF_COVER_PLACEHOLDER_GRAY_MINIMAL;
    shelf_ui_set_cover_placeholder(next);
    /* Rebuild page in place to refresh live cover preview */
    g_page = -1;
    g_nav_reverse = false;
    request_page(PAGE_PERSONALIZE);
}

static void build_personalize_page(void)
{
    lv_obj_t * sc = build_db_scroll_page("个性化");
    static const char * const clock_names[SHELF_LS_CLOCK_STYLE_COUNT] = {
        "中央经典", "中央轻盈", "中央双行", "左下极简"
    };

    /* Left Column (x=22, w=210): Lockscreen (tall) + Default Album Cover (compact) */
    lv_obj_t * c_lock = ui_obj(sc, 22, 220, 210, 272);
    light_surface(c_lock, 0xFAF9FC, 26);
    lv_obj_add_flag(c_lock, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(c_lock, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_add_event_cb(c_lock, personalize_open_cb, LV_EVENT_SHORT_CLICKED,
                        (void *) (intptr_t) PAGE_LOCK);

    /* Miniature Lockscreen Live Preview */
    lv_obj_t * lprev = ui_obj(c_lock, 16, 16, 178, 178);
    lv_obj_clear_flag(lprev, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_bg_color(lprev, lv_color_hex(0x1C284A), 0);
    lv_obj_set_style_bg_grad_color(lprev, lv_color_hex(0x0D1020), 0);
    lv_obj_set_style_bg_grad_dir(lprev, LV_GRAD_DIR_VER, 0);
    lv_obj_set_style_bg_opa(lprev, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(lprev, 20, 0);
    int cstyle = shelf_lockscreen_clock_style_get();
    lv_obj_t * lt = lv_label_create(lprev);
    lv_label_set_text(lt, cstyle == SHELF_LS_CLOCK_CENTER_STACKED ? "09\n41" : "09:41");
    set_font(lt, cstyle == SHELF_LS_CLOCK_CENTER_LIGHT ? g_font_24 : (g_font_30 ? g_font_30 : g_font_24));
    lv_obj_set_style_text_color(lt, lv_color_white(), 0);
    lv_obj_set_style_text_align(lt, cstyle == SHELF_LS_CLOCK_BOTTOM_LEFT ? LV_TEXT_ALIGN_LEFT : LV_TEXT_ALIGN_CENTER, 0);
    if (cstyle == SHELF_LS_CLOCK_BOTTOM_LEFT) {
        lv_obj_set_pos(lt, 14, 118);
        lv_obj_set_width(lt, 150);
    } else {
        lv_obj_set_pos(lt, 0, cstyle == SHELF_LS_CLOCK_CENTER_STACKED ? 26 : 36);
        lv_obj_set_width(lt, 178);
    }
    if (shelf_lockscreen_music_enabled_get()) {
        lv_obj_t * mp = ui_obj(lprev, 16, cstyle == SHELF_LS_CLOCK_BOTTOM_LEFT ? 54 : 114, 146, 38);
        lv_obj_clear_flag(mp, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_set_style_bg_color(mp, lv_color_white(), 0);
        lv_obj_set_style_bg_opa(mp, 42, 0);
        lv_obj_set_style_radius(mp, 12, 0);
        lv_obj_t * mpt = lv_label_create(mp);
        lv_label_set_text(mpt, "♪ 正在播放");
        set_font(mpt, g_font_12);
        lv_obj_set_style_text_color(mpt, lv_color_white(), 0);
        lv_obj_center(mpt);
    }

    lv_obj_t * ltitle = lv_label_create(c_lock);
    lv_label_set_text(ltitle, "锁屏");
    set_font(ltitle, g_font_24 ? g_font_24 : g_font_18);
    lv_obj_set_style_text_color(ltitle, lv_color_hex(LIGHT_INK), 0);
    lv_obj_set_pos(ltitle, 18, 206);
    lv_obj_t * lsub = lv_label_create(c_lock);
    lv_label_set_text(lsub, shelf_lockscreen_master_get() ? clock_names[cstyle % 4] : "已关闭");
    set_font(lsub, g_font_12);
    lv_obj_set_style_text_color(lsub, lv_color_hex(LIGHT_PRIMARY), 0);
    lv_obj_set_pos(lsub, 18, 240);

    /* Right Top (x=248, w=210, h=222): Icon Pack live rectangular preview card */
    lv_obj_t * c_ip = ui_obj(sc, 248, 220, 210, 222);
    light_surface(c_ip, 0xFAF9FC, 26);
    lv_obj_add_flag(c_ip, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(c_ip, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_add_event_cb(c_ip, personalize_open_cb, LV_EVENT_SHORT_CLICKED,
                        (void *) (intptr_t) PAGE_ICON_PACKS);

    lv_obj_t * ip_grid = ui_obj(c_ip, 16, 16, 178, 128);
    lv_obj_clear_flag(ip_grid, LV_OBJ_FLAG_CLICKABLE);
    light_surface(ip_grid, LIGHT_SURFACE, 20);
    static const char * const prev_apps[4] = { "music", "photos", "settings", "files" };
    const char * cur_pack = shelf_ui_icon_pack();
    for (int k = 0; k < 4; k++) {
        char rel[160], full[640], src[656];
        snprintf(rel, sizeof(rel), "/icon_packs/%s/%s.png", cur_pack, prev_apps[k]);
        shelf_path(full, sizeof(full), rel);
        if (access(full, R_OK) != 0) continue;
        snprintf(src, sizeof(src), "S:%s", full);
        lv_obj_t * im = lv_image_create(ip_grid);
        lv_image_set_src(im, src);
        lv_obj_set_pos(im, 28 + (k % 2) * 70, 12 + (k / 2) * 56);
        lv_obj_set_size(im, 48, 48);
        lv_image_set_inner_align(im, LV_IMAGE_ALIGN_COVER);
        lv_obj_set_style_radius(im, 12, 0);
        lv_obj_set_style_clip_corner(im, true, 0);
        lv_obj_clear_flag(im, LV_OBJ_FLAG_CLICKABLE);
    }
    lv_obj_t * ipt = lv_label_create(c_ip);
    lv_label_set_text(ipt, "图标包");
    set_font(ipt, g_font_24 ? g_font_24 : g_font_18);
    lv_obj_set_style_text_color(ipt, lv_color_hex(LIGHT_INK), 0);
    lv_obj_set_pos(ipt, 18, 156);
    lv_obj_t * ips = lv_label_create(c_ip);
    lv_label_set_text(ips, cur_pack[0] ? cur_pack : "默认");
    set_font(ips, g_font_12);
    lv_obj_set_style_text_color(ips, lv_color_hex(LIGHT_PRIMARY), 0);
    lv_obj_set_pos(ips, 18, 190);

    /* Right Bottom (x=248, y=458, w=210, h=244): Now Playing (WPS) live preview card */
    lv_obj_t * c_wps = ui_obj(sc, 248, 458, 210, 244);
    light_surface(c_wps, 0xFAF9FC, 26);
    lv_obj_add_flag(c_wps, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(c_wps, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_add_event_cb(c_wps, personalize_open_cb, LV_EVENT_SHORT_CLICKED,
                        (void *) (intptr_t) PAGE_WPS);

    lv_obj_t * wprev = ui_obj(c_wps, 16, 16, 178, 150);
    lv_obj_clear_flag(wprev, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_bg_color(wprev, lv_color_hex(0x211936), 0);
    lv_obj_set_style_bg_grad_color(wprev, lv_color_hex(0x0E0B18), 0);
    lv_obj_set_style_bg_grad_dir(wprev, LV_GRAD_DIR_VER, 0);
    lv_obj_set_style_bg_opa(wprev, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(wprev, 20, 0);
    lv_obj_set_style_clip_corner(wprev, true, 0);

    const char * xsel = shelf_wps_xml_selected();
    const char * xprev = shelf_wps_xml_find_preview(xsel);
    const char * xtitle = shelf_wps_xml_find_title(xsel);
    bool pers_prev_loaded = false;
    if (xprev && xprev[0]) {
        uint16_t * px = NULL;
        int pw = 0, ph = 0;
        if (shelf_image_decode_fit(xprev, 178, 150, &px, &pw, &ph) && px) {
            g_wps_pers_px = px;
            memset(&g_wps_pers_dsc, 0, sizeof(g_wps_pers_dsc));
            g_wps_pers_dsc.header.magic = LV_IMAGE_HEADER_MAGIC;
            g_wps_pers_dsc.header.cf = LV_COLOR_FORMAT_RGB565;
            g_wps_pers_dsc.header.w = (uint32_t) pw;
            g_wps_pers_dsc.header.h = (uint32_t) ph;
            g_wps_pers_dsc.header.stride = (uint32_t) pw * 2;
            g_wps_pers_dsc.data_size = (uint32_t) pw * (uint32_t) ph * 2;
            g_wps_pers_dsc.data = (const uint8_t *) px;
            lv_obj_t * im = lv_image_create(wprev);
            lv_image_set_src(im, &g_wps_pers_dsc);
            lv_obj_set_pos(im, 0, 0);
            lv_obj_set_size(im, 178, 150);
            lv_image_set_inner_align(im, LV_IMAGE_ALIGN_COVER);
            lv_obj_clear_flag(im, LV_OBJ_FLAG_CLICKABLE);
            pers_prev_loaded = true;
        }
    }
    if (!pers_prev_loaded) {
        lv_obj_t * wart = ui_obj(wprev, 55, 16, 68, 68);
        lv_obj_clear_flag(wart, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_set_style_bg_color(wart, lv_color_hex(0x7C5CC4), 0);
        lv_obj_set_style_bg_opa(wart, LV_OPA_COVER, 0);
        lv_obj_set_style_radius(wart, 14, 0);
        shelf_icon_create(wart, "music_note", 20, 20, 28);
        lv_obj_t * wbar = ui_obj(wprev, 28, 102, 122, 4);
        lv_obj_clear_flag(wbar, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_set_style_bg_color(wbar, lv_color_white(), 0);
        lv_obj_set_style_bg_opa(wbar, 90, 0);
        lv_obj_set_style_radius(wbar, 2, 0);
        lv_obj_t * wplay = ui_obj(wprev, 75, 114, 28, 28);
        lv_obj_clear_flag(wplay, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_set_style_bg_color(wplay, lv_color_white(), 0);
        lv_obj_set_style_bg_opa(wplay, LV_OPA_COVER, 0);
        lv_obj_set_style_radius(wplay, 14, 0);
        lv_obj_t * wpic = shelf_icon_create(wplay, "play_arrow_fill", 6, 6, 16);
        lv_obj_set_style_image_recolor(wpic, lv_color_hex(0x211936), 0);
        lv_obj_set_style_image_recolor_opa(wpic, LV_OPA_COVER, 0);
    }

    lv_obj_t * wt = lv_label_create(c_wps);
    lv_label_set_text(wt, "正在播放界面");
    set_font(wt, g_font_24 ? g_font_24 : g_font_18);
    lv_obj_set_style_text_color(wt, lv_color_hex(LIGHT_INK), 0);
    lv_obj_set_pos(wt, 18, 178);
    lv_obj_t * ws = lv_label_create(c_wps);
    lv_label_set_text(ws, (xtitle && xtitle[0]) ? xtitle : ((xsel && xsel[0]) ? "Compas 主题" : "Shelf 默认"));
    set_font(ws, g_font_12);
    lv_label_set_long_mode(ws, LV_LABEL_LONG_MODE_DOTS);
    lv_obj_set_width(ws, 174);
    lv_obj_set_style_text_color(ws, lv_color_hex(LIGHT_PRIMARY), 0);
    lv_obj_set_pos(ws, 18, 212);

    /* Left Bottom (x=22, y=508, w=210, h=194): Default Album Cover live toggle preview */
    bool gray_ph = shelf_ui_cover_placeholder() == SHELF_COVER_PLACEHOLDER_GRAY_MINIMAL;
    lv_obj_t * c_ph = ui_obj(sc, 22, 508, 210, 194);
    light_surface(c_ph, 0xFAF9FC, 26);
    lv_obj_add_flag(c_ph, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(c_ph, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_add_event_cb(c_ph, personalize_ph_toggle_cb, LV_EVENT_SHORT_CLICKED, NULL);

    lv_obj_t * pbox = ui_obj(c_ph, 59, 18, 92, 92);
    lv_obj_clear_flag(pbox, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_bg_color(pbox, lv_color_hex(gray_ph ? 0xE6E4EC : 0x7A5BC7), 0);
    lv_obj_set_style_bg_opa(pbox, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(pbox, 20, 0);
    if (gray_ph) {
        lv_obj_t * pic = shelf_icon_create(pbox, "music_note", 28, 28, 36);
        lv_obj_set_style_image_recolor(pic, lv_color_hex(0x9A95A8), 0);
        lv_obj_set_style_image_recolor_opa(pic, LV_OPA_COVER, 0);
    } else {
        lv_obj_t * pg = lv_label_create(pbox);
        lv_label_set_text(pg, "音");
        set_font(pg, g_font_40 ? g_font_40 : g_font_30);
        lv_obj_set_style_text_color(pg, lv_color_white(), 0);
        lv_obj_center(pg);
    }
    lv_obj_t * pht = lv_label_create(c_ph);
    lv_label_set_text(pht, "默认专辑封面");
    set_font(pht, g_font_18 ? g_font_18 : g_font_14);
    lv_obj_set_style_text_color(pht, lv_color_hex(LIGHT_INK), 0);
    lv_obj_set_pos(pht, 18, 126);
    lv_obj_t * phs = lv_label_create(c_ph);
    lv_label_set_text(phs, gray_ph ? "灰白简约 · 点击切换" : "彩色首字 · 点击切换");
    set_font(phs, g_font_12);
    lv_obj_set_style_text_color(phs, lv_color_hex(LIGHT_PRIMARY), 0);
    lv_obj_set_pos(phs, 18, 158);

    /* Full-width bottom waterfall card (x=22, y=718, w=436, h=154): Lyrics settings */
    lv_obj_t * c_lyr = ui_obj(sc, 22, 718, 436, 154);
    light_surface(c_lyr, 0xFAF9FC, 26);
    lv_obj_add_flag(c_lyr, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(c_lyr, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_add_event_cb(c_lyr, personalize_open_cb, LV_EVENT_SHORT_CLICKED,
                        (void *) (intptr_t) PAGE_LYRICS);

    lv_obj_t * lyr_prev = ui_obj(c_lyr, 16, 16, 222, 122);
    lv_obj_clear_flag(lyr_prev, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_bg_color(lyr_prev, lv_color_hex(0x2B2145), 0);
    lv_obj_set_style_bg_grad_color(lyr_prev, lv_color_hex(0x130F22), 0);
    lv_obj_set_style_bg_grad_dir(lyr_prev, LV_GRAD_DIR_VER, 0);
    lv_obj_set_style_bg_opa(lyr_prev, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(lyr_prev, 20, 0);
    lv_obj_set_style_clip_corner(lyr_prev, true, 0);

    lv_obj_t * lp_dim = lv_label_create(lyr_prev);
    lv_label_set_text(lp_dim, "I'm on a sugar crash");
    set_font(lp_dim, g_font_12);
    lv_label_set_long_mode(lp_dim, LV_LABEL_LONG_MODE_DOTS);
    lv_obj_set_width(lp_dim, 194);
    lv_obj_set_style_text_color(lp_dim, lv_color_white(), 0);
    lv_obj_set_style_text_opa(lp_dim, 115, 0);
    lv_obj_set_pos(lp_dim, 14, 16);

    lv_obj_t * lp_act = lv_label_create(lyr_prev);
    lv_label_set_text(lp_act, shelf_ui_lyrics_sys_lang_first()
                      ? "你与我，再次走向明天" : "君と僕もさ、また明日へ");
    set_font(lp_act, g_font_18 ? g_font_18 : g_font_14);
    lv_label_set_long_mode(lp_act, LV_LABEL_LONG_MODE_DOTS);
    lv_obj_set_size(lp_act, 194, 24);
    lv_obj_set_style_text_color(lp_act, lv_color_white(), 0);
    lv_obj_set_pos(lp_act, 14, 46);

    if (shelf_ui_lyrics_split_trans()) {
        lv_obj_t * lp_sub = lv_label_create(lyr_prev);
        lv_label_set_text(lp_sub, shelf_ui_lyrics_sys_lang_first()
                          ? "君と僕もさ、また明日へ" : "你与我，再次走向明天");
        set_font(lp_sub, g_font_14 ? g_font_14 : g_font_12);
        lv_label_set_long_mode(lp_sub, LV_LABEL_LONG_MODE_DOTS);
        lv_obj_set_size(lp_sub, 194, 20);
        lv_obj_set_style_text_color(lp_sub, lv_color_white(), 0);
        lv_obj_set_style_text_opa(lp_sub, 185, 0);
        lv_obj_set_pos(lp_sub, 14, 78);
    }

    static const char * const lyr_sz_names[5] = { "极小", "小", "标准", "大", "特大" };
    int lsz = shelf_ui_lyrics_size();
    if (lsz < 0) lsz = 0; else if (lsz > 4) lsz = 4;
    lv_obj_t * lyr_t = lv_label_create(c_lyr);
    lv_label_set_text(lyr_t, "歌词");
    set_font(lyr_t, g_font_24 ? g_font_24 : g_font_18);
    lv_obj_set_style_text_color(lyr_t, lv_color_hex(LIGHT_INK), 0);
    lv_obj_set_pos(lyr_t, 254, 42);

    char lyr_sum[64];
    snprintf(lyr_sum, sizeof(lyr_sum), "%s · %s",
             lyr_sz_names[lsz],
             shelf_ui_lyrics_split_trans()
                 ? (shelf_ui_lyrics_smart_split() ? "智能分行" : "翻译分行")
                 : "合并显示");
    lv_obj_t * lyr_s = lv_label_create(c_lyr);
    lv_label_set_text(lyr_s, lyr_sum);
    set_font(lyr_s, g_font_14 ? g_font_14 : g_font_12);
    lv_obj_set_style_text_color(lyr_s, lv_color_hex(LIGHT_PRIMARY), 0);
    lv_obj_set_pos(lyr_s, 254, 82);

    lv_obj_t * lyr_ch = shelf_icon_create(c_lyr, "chevron_right", 396, 65, 24);
    lv_obj_set_style_image_recolor(lyr_ch, lv_color_hex(LIGHT_MUTED), 0);
    lv_obj_set_style_image_recolor_opa(lyr_ch, LV_OPA_COVER, 0);

    /* Full-width "More" entry: desktop opacity/blur + desktop icons. */
    lv_obj_t * c_more = ui_obj(sc, 22, 888, 436, 112);
    light_surface(c_more, 0xFAF9FC, 26);
    lv_obj_add_flag(c_more, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(c_more, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_add_event_cb(c_more, personalize_open_cb, LV_EVENT_SHORT_CLICKED,
                        (void *) (intptr_t) PAGE_PERSONALIZE_MORE);
    lv_obj_t * m_ic = ui_obj(c_more, 16, 28, 56, 56);
    lv_obj_clear_flag(m_ic, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_bg_color(m_ic, lv_color_hex(SETTINGS_COLOR_DB), 0);
    lv_obj_set_style_bg_opa(m_ic, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(m_ic, 18, 0);
    lv_obj_t * m_ic_img = shelf_icon_create(m_ic, "palette", 14, 14, 28);
    lv_obj_set_style_image_recolor(m_ic_img, lv_color_hex(LIGHT_PRIMARY), 0);
    lv_obj_set_style_image_recolor_opa(m_ic_img, LV_OPA_COVER, 0);
    lv_obj_t * m_t = lv_label_create(c_more);
    lv_label_set_text(m_t, "更多");
    set_font(m_t, g_font_24 ? g_font_24 : g_font_18);
    lv_obj_set_style_text_color(m_t, lv_color_hex(LIGHT_INK), 0);
    lv_obj_set_pos(m_t, 88, 28);
    lv_obj_t * m_s = lv_label_create(c_more);
    lv_label_set_text(m_s, "桌面效果 / 图标显示");
    set_font(m_s, g_font_14 ? g_font_14 : g_font_12);
    lv_obj_set_style_text_color(m_s, lv_color_hex(LIGHT_PRIMARY), 0);
    lv_obj_set_pos(m_s, 88, 64);
    lv_obj_t * m_ch = shelf_icon_create(c_more, "chevron_right", 396, 44, 24);
    lv_obj_set_style_image_recolor(m_ch, lv_color_hex(LIGHT_MUTED), 0);
    lv_obj_set_style_image_recolor_opa(m_ch, LV_OPA_COVER, 0);

    ui_obj(sc, 0, 1016, 1, 48);
}

static void more_refresh_ui(bool animate)
{
    if (!g_desktop_opa_track) return;
    g_more_ui_updating = true;
    bool opa = shelf_ui_desktop_opa_enabled();
    int blur = shelf_ui_desktop_blur();
    bool icons = shelf_ui_desktop_icons_enabled();
    m3_switch_set(g_desktop_opa_track, g_desktop_opa_knob, opa);
    m3_switch_set(g_desktop_icons_track, g_desktop_icons_knob, icons);
    if (g_desktop_blur_panel) m3_expand_animate(g_desktop_blur_panel, opa, 118, animate);
    if (g_desktop_blur_slider) lv_slider_set_value(g_desktop_blur_slider, blur, LV_ANIM_OFF);
    if (g_desktop_blur_value) {
        char buf[16];
        snprintf(buf, sizeof(buf), "%d%%", blur);
        lv_label_set_text(g_desktop_blur_value, buf);
    }
    g_more_ui_updating = false;
}

static void more_opa_toggle_cb(lv_event_t * e)
{
    (void) e;
    if (g_more_ui_updating) return;
    shelf_ui_set_desktop_opa_enabled(!shelf_ui_desktop_opa_enabled());
    more_refresh_ui(true);
    shelf_ui_refresh_wallpaper();
}

static void more_blur_cb(lv_event_t * e)
{
    if (g_more_ui_updating || !g_desktop_blur_slider) return;
    lv_event_code_t code = lv_event_get_code(e);
    if (code == LV_EVENT_VALUE_CHANGED) {
        shelf_ui_set_desktop_blur((int) lv_slider_get_value(g_desktop_blur_slider));
        more_refresh_ui(false);
    } else if (code == LV_EVENT_RELEASED) {
        shelf_ui_refresh_wallpaper();
    }
}

static void more_icons_toggle_cb(lv_event_t * e)
{
    (void) e;
    if (g_more_ui_updating) return;
    shelf_ui_set_desktop_icons_enabled(!shelf_ui_desktop_icons_enabled());
    more_refresh_ui(true);
    shelf_ui_refresh_desktop_icons();
}

static void build_personalize_more_page(void)
{
    lv_obj_t * sc = build_db_scroll_page("更多");
    lv_obj_t * col = lv_obj_create(sc);
    lv_obj_remove_style_all(col);
    lv_obj_set_pos(col, 22, 227);
    lv_obj_set_size(col, 436, LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(col, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(col, 12, 0);
    lv_obj_set_style_pad_bottom(col, 64, 0);
    lv_obj_clear_flag(col, LV_OBJ_FLAG_CLICKABLE);

    volume_section_build(col, "桌面");
    lv_obj_t * toggle = lv_obj_create(col);
    lv_obj_remove_style_all(toggle);
    lv_obj_set_size(toggle, 436, 74);
    light_surface(toggle, 0xFAF9FC, 24);
    lv_obj_add_flag(toggle, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(toggle, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_add_event_cb(toggle, more_opa_toggle_cb, LV_EVENT_SHORT_CLICKED, NULL);
    lv_obj_t * t_title = lv_label_create(toggle);
    lv_label_set_text(t_title, "桌面添加不透明效果");
    set_font(t_title, g_font_24 ? g_font_24 : g_font_18);
    lv_obj_set_style_text_color(t_title, lv_color_hex(LIGHT_INK), 0);
    lv_obj_set_pos(t_title, 22, 21);
    m3_switch_create(toggle, 362, 21, &g_desktop_opa_track, &g_desktop_opa_knob);

    g_desktop_blur_panel = lv_obj_create(col);
    lv_obj_remove_style_all(g_desktop_blur_panel);
    lv_obj_set_size(g_desktop_blur_panel, 436, 118);
    light_surface(g_desktop_blur_panel, 0xFAF9FC, 24);
    lv_obj_set_style_clip_corner(g_desktop_blur_panel, true, 0);
    lv_obj_clear_flag(g_desktop_blur_panel, LV_OBJ_FLAG_SCROLLABLE);
    volume_slider_content(g_desktop_blur_panel, "背景模糊程度",
                          &g_desktop_blur_slider, &g_desktop_blur_value,
                          more_blur_cb);
    lv_slider_set_range(g_desktop_blur_slider, 0, 100);
    lv_obj_add_event_cb(g_desktop_blur_slider, more_blur_cb, LV_EVENT_RELEASED, NULL);

    lv_obj_t * note = lv_label_create(col);
    lv_label_set_text(note, "开启后对桌面背景做高斯模糊，让桌面图标和小组件更清晰。");
    set_font(note, g_font_12);
    lv_label_set_long_mode(note, LV_LABEL_LONG_MODE_WRAP);
    lv_obj_set_width(note, 424);
    lv_obj_set_style_pad_left(note, 6, 0);
    lv_obj_set_style_text_color(note, lv_color_hex(LIGHT_MUTED), 0);

    volume_section_build(col, "图标");
    lv_obj_t * icons = lv_obj_create(col);
    lv_obj_remove_style_all(icons);
    lv_obj_set_size(icons, 436, 74);
    light_surface(icons, 0xFAF9FC, 24);
    lv_obj_add_flag(icons, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(icons, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_add_event_cb(icons, more_icons_toggle_cb, LV_EVENT_SHORT_CLICKED, NULL);
    lv_obj_t * i_title = lv_label_create(icons);
    lv_label_set_text(i_title, "显示桌面图标");
    set_font(i_title, g_font_24 ? g_font_24 : g_font_18);
    lv_obj_set_style_text_color(i_title, lv_color_hex(LIGHT_INK), 0);
    lv_obj_set_pos(i_title, 22, 21);
    m3_switch_create(icons, 362, 21, &g_desktop_icons_track, &g_desktop_icons_knob);

    lv_obj_t * inote = lv_label_create(col);
    lv_label_set_text(inote, "隐藏桌面应用图标；底部 Dock 仍保留，方便继续打开应用。");
    set_font(inote, g_font_12);
    lv_label_set_long_mode(inote, LV_LABEL_LONG_MODE_WRAP);
    lv_obj_set_width(inote, 424);
    lv_obj_set_style_pad_left(inote, 6, 0);
    lv_obj_set_style_text_color(inote, lv_color_hex(LIGHT_MUTED), 0);

    more_refresh_ui(false);
}

static void region_refresh(void)
{
    int cur = shelf_region_current();
    int count = shelf_region_count();
    if (count > 32) count = 32;
    for (int i = 0; i < count; i++) {
        if (g_region_rows[i]) {
            lv_obj_set_style_bg_color(g_region_rows[i],
                lv_color_hex(i == cur ? LIGHT_SELECTED : 0xFAF9FC), 0);
        }
        if (g_region_marks[i]) {
            if (i == cur) lv_obj_remove_flag(g_region_marks[i], LV_OBJ_FLAG_HIDDEN);
            else lv_obj_add_flag(g_region_marks[i], LV_OBJ_FLAG_HIDDEN);
        }
    }
}

static void region_row_cb(lv_event_t * e)
{
    int idx = (int) (intptr_t) lv_event_get_user_data(e);
    const shelf_region_t * r = shelf_region_at(idx);
    if (!r) return;
    if (shelf_region_set(idx)) {
        region_refresh();
        char msg[128];
        snprintf(msg, sizeof(msg), "已切换到 %s · %s", r->label, r->offset);
        shelf_ui_toast(msg, 1800);
    } else {
        shelf_ui_toast("切换时区失败", 1800);
    }
}

static void time_page_refresh(bool animate)
{
    static const char * const wdays[7] = {
        "周日", "周一", "周二", "周三", "周四", "周五", "周六"
    };
    time_t now = time(NULL);
    struct tm tm;
    localtime_r(&now, &tm);
    const shelf_region_t * r = shelf_region_at(shelf_region_current());

    if (g_time_hero_clock) {
        char cbuf[32];
        if (tm.tm_year + 1900 < 2020)
            snprintf(cbuf, sizeof(cbuf), "--:--:--");
        else
            snprintf(cbuf, sizeof(cbuf), "%02d:%02d:%02d", tm.tm_hour, tm.tm_min, tm.tm_sec);
        lv_label_set_text(g_time_hero_clock, cbuf);
    }
    if (g_time_hero_date) {
        char dbuf[128];
        if (tm.tm_year + 1900 < 2020) {
            snprintf(dbuf, sizeof(dbuf), "等待校准时间 · %s", r ? r->offset : "UTC+8");
        } else {
            snprintf(dbuf, sizeof(dbuf), "%04d年%d月%d日 %s · %s",
                     tm.tm_year + 1900, tm.tm_mon + 1, tm.tm_mday,
                     wdays[tm.tm_wday % 7], r ? r->offset : "UTC+8");
        }
        lv_label_set_text(g_time_hero_date, dbuf);
    }

    shelf_ntp_state_t ns;
    shelf_time_get_ntp_state(&ns);
    m3_switch_set(g_ntp_auto_track, g_ntp_auto_knob, ns.auto_enabled);
    if (g_ntp_sync_panel)
        m3_expand_animate(g_ntp_sync_panel, ns.auto_enabled, 82, animate);
    if (g_ntp_status_lbl)
        lv_label_set_text(g_ntp_status_lbl, ns.status_msg[0] ? ns.status_msg : "尚未进行网络校时");
    if (g_ntp_spinner && g_ntp_btn_pill) {
        if (ns.syncing) {
            lv_obj_remove_flag(g_ntp_spinner, LV_OBJ_FLAG_HIDDEN);
            lv_obj_add_flag(g_ntp_btn_pill, LV_OBJ_FLAG_HIDDEN);
        } else {
            lv_obj_add_flag(g_ntp_spinner, LV_OBJ_FLAG_HIDDEN);
            lv_obj_remove_flag(g_ntp_btn_pill, LV_OBJ_FLAG_HIDDEN);
        }
    }
    if (g_ntp_was_syncing && !ns.syncing) {
        shelf_ui_toast(ns.synced_ok ? "网络校时成功" : "网络校时失败，请检查 WLAN", 1800);
    }
    g_ntp_was_syncing = ns.syncing;

    if (g_time_manual_sub) {
        char mbuf[64];
        if (tm.tm_year + 1900 < 2020)
            snprintf(mbuf, sizeof(mbuf), "点击手动设定系统日期与时间");
        else
            snprintf(mbuf, sizeof(mbuf), "当前 %04d-%02d-%02d %02d:%02d",
                     tm.tm_year + 1900, tm.tm_mon + 1, tm.tm_mday, tm.tm_hour, tm.tm_min);
        lv_label_set_text(g_time_manual_sub, mbuf);
    }
    if (g_time_zone_sub && r) {
        char zbuf[128];
        snprintf(zbuf, sizeof(zbuf), "%s · %s", r->label, r->offset);
        lv_label_set_text(g_time_zone_sub, zbuf);
    }
}

static void ntp_auto_toggle_cb(lv_event_t * e)
{
    (void) e;
    bool next = !shelf_time_auto_ntp_get();
    shelf_time_auto_ntp_set(next);
    time_page_refresh(true);
}

static void ntp_sync_now_cb(lv_event_t * e)
{
    (void) e;
    shelf_time_sync_now();
    time_page_refresh(false);
}

static void open_time_manual_cb(lv_event_t * e)
{
    lv_event_stop_bubbling(e);
    nav_push(g_page);
    g_nav_reverse = false;
    request_page(PAGE_TIME_MANUAL);
}

static void open_timezone_list_cb(lv_event_t * e)
{
    lv_event_stop_bubbling(e);
    nav_push(g_page);
    g_nav_reverse = false;
    request_page(PAGE_TIMEZONE_LIST);
}

static void build_region_page(void)
{
    lv_obj_t * sc = build_db_scroll_page("日期与时间");
    lv_obj_t * col = lv_obj_create(sc);
    lv_obj_remove_style_all(col);
    lv_obj_set_pos(col, 22, 220);
    lv_obj_set_size(col, 436, LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(col, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(col, 12, 0);
    lv_obj_set_style_pad_bottom(col, 64, 0);
    lv_obj_clear_flag(col, LV_OBJ_FLAG_CLICKABLE);

    /* Live Digital Clock Hero Card */
    lv_obj_t * hero = lv_obj_create(col);
    lv_obj_remove_style_all(hero);
    lv_obj_set_size(hero, 436, 114);
    light_surface(hero, 0xEFEBF8, 28);
    lv_obj_set_style_border_width(hero, 1, 0);
    lv_obj_set_style_border_color(hero, lv_color_hex(0xDFD6F0), 0);

    g_time_hero_clock = lv_label_create(hero);
    set_font(g_time_hero_clock, g_font_40 ? g_font_40 : (g_font_30 ? g_font_30 : g_font_24));
    lv_obj_set_style_text_color(g_time_hero_clock, lv_color_hex(0x2B1E4E), 0);
    lv_obj_set_style_text_align(g_time_hero_clock, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_pos(g_time_hero_clock, 0, 18);
    lv_obj_set_width(g_time_hero_clock, 436);

    g_time_hero_date = lv_label_create(hero);
    set_font(g_time_hero_date, g_font_14 ? g_font_14 : g_font_12);
    lv_obj_set_style_text_color(g_time_hero_date, lv_color_hex(LIGHT_MUTED), 0);
    lv_obj_set_style_text_align(g_time_hero_date, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_pos(g_time_hero_date, 0, 76);
    lv_obj_set_width(g_time_hero_date, 436);

    /* Network Auto Time Sync (NTP) */
    volume_section_build(col, "网络自动校时");

    lv_obj_t * auto_row = lv_obj_create(col);
    lv_obj_remove_style_all(auto_row);
    lv_obj_set_size(auto_row, 436, 74);
    light_surface(auto_row, 0xFAF9FC, 24);
    lv_obj_add_flag(auto_row, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(auto_row, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_add_event_cb(auto_row, ntp_auto_toggle_cb, LV_EVENT_SHORT_CLICKED, NULL);
    lv_obj_t * at_lbl = lv_label_create(auto_row);
    lv_label_set_text(at_lbl, "自动网络校时");
    set_font(at_lbl, g_font_24 ? g_font_24 : g_font_18);
    lv_obj_set_style_text_color(at_lbl, lv_color_hex(LIGHT_INK), 0);
    lv_obj_set_pos(at_lbl, 22, 21);
    m3_switch_create(auto_row, 362, 21, &g_ntp_auto_track, &g_ntp_auto_knob);

    g_ntp_sync_panel = lv_obj_create(col);
    lv_obj_remove_style_all(g_ntp_sync_panel);
    lv_obj_set_size(g_ntp_sync_panel, 436, 82);
    light_surface(g_ntp_sync_panel, 0xFAF9FC, 24);
    lv_obj_set_style_clip_corner(g_ntp_sync_panel, true, 0);
    lv_obj_add_flag(g_ntp_sync_panel, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(g_ntp_sync_panel, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_clear_flag(g_ntp_sync_panel, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_event_cb(g_ntp_sync_panel, ntp_sync_now_cb, LV_EVENT_SHORT_CLICKED, NULL);

    lv_obj_t * st_lbl = lv_label_create(g_ntp_sync_panel);
    lv_label_set_text(st_lbl, "立即网络校时");
    set_font(st_lbl, g_font_18 ? g_font_18 : g_font_14);
    lv_obj_set_style_text_color(st_lbl, lv_color_hex(LIGHT_INK), 0);
    lv_obj_set_pos(st_lbl, 22, 16);

    g_ntp_status_lbl = lv_label_create(g_ntp_sync_panel);
    set_font(g_ntp_status_lbl, g_font_12);
    lv_obj_set_style_text_color(g_ntp_status_lbl, lv_color_hex(LIGHT_MUTED), 0);
    lv_label_set_long_mode(g_ntp_status_lbl, LV_LABEL_LONG_MODE_DOTS);
    lv_obj_set_pos(g_ntp_status_lbl, 22, 46);
    lv_obj_set_width(g_ntp_status_lbl, 310);

    g_ntp_btn_pill = ui_obj(g_ntp_sync_panel, 344, 24, 72, 34);
    lv_obj_clear_flag(g_ntp_btn_pill, LV_OBJ_FLAG_CLICKABLE);
    light_surface(g_ntp_btn_pill, LIGHT_SELECTED, 17);
    lv_obj_t * bp_l = lv_label_create(g_ntp_btn_pill);
    lv_label_set_text(bp_l, "校准");
    set_font(bp_l, g_font_14 ? g_font_14 : g_font_12);
    lv_obj_set_style_text_color(bp_l, lv_color_hex(LIGHT_PRIMARY), 0);
    lv_obj_center(bp_l);

    g_ntp_spinner = lv_spinner_create(g_ntp_sync_panel);
    lv_spinner_set_anim_params(g_ntp_spinner, 900, 220);
    lv_obj_set_pos(g_ntp_spinner, 368, 25);
    lv_obj_set_size(g_ntp_spinner, 32, 32);
    lv_obj_set_style_arc_width(g_ntp_spinner, 4, LV_PART_MAIN);
    lv_obj_set_style_arc_width(g_ntp_spinner, 4, LV_PART_INDICATOR);
    lv_obj_set_style_arc_color(g_ntp_spinner, lv_color_hex(0xE2DAEE), LV_PART_MAIN);
    lv_obj_set_style_arc_color(g_ntp_spinner, lv_color_hex(LIGHT_PRIMARY), LV_PART_INDICATOR);
    lv_obj_add_flag(g_ntp_spinner, LV_OBJ_FLAG_HIDDEN);

    lv_obj_t * ntp_note = lv_label_create(col);
    lv_label_set_text(ntp_note, "连接 WLAN 后自动通过 NTP 服务器校准时间，并同步写入设备硬件时钟。");
    set_font(ntp_note, g_font_12);
    lv_label_set_long_mode(ntp_note, LV_LABEL_LONG_MODE_WRAP);
    lv_obj_set_width(ntp_note, 424);
    lv_obj_set_style_pad_left(ntp_note, 6, 0);
    lv_obj_set_style_text_color(ntp_note, lv_color_hex(LIGHT_MUTED), 0);

    /* Manual Date/Time & Timezone Sub-pages */
    volume_section_build(col, "时间与时区");

    lv_obj_t * man_row = lv_obj_create(col);
    lv_obj_remove_style_all(man_row);
    lv_obj_set_size(man_row, 436, 76);
    light_surface(man_row, 0xFAF9FC, 24);
    lv_obj_add_flag(man_row, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(man_row, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_add_event_cb(man_row, open_time_manual_cb, LV_EVENT_SHORT_CLICKED, NULL);
    lv_obj_t * m_t = lv_label_create(man_row);
    lv_label_set_text(m_t, "手动设置日期与时间");
    set_font(m_t, g_font_18 ? g_font_18 : g_font_14);
    lv_obj_set_style_text_color(m_t, lv_color_hex(LIGHT_INK), 0);
    lv_obj_set_pos(m_t, 22, 14);
    g_time_manual_sub = lv_label_create(man_row);
    set_font(g_time_manual_sub, g_font_12);
    lv_obj_set_style_text_color(g_time_manual_sub, lv_color_hex(LIGHT_MUTED), 0);
    lv_obj_set_pos(g_time_manual_sub, 22, 44);
    lv_obj_set_width(g_time_manual_sub, 352);
    lv_obj_t * m_ch = shelf_icon_create(man_row, "chevron_right", 394, 26, 24);
    lv_obj_set_style_image_recolor(m_ch, lv_color_hex(LIGHT_MUTED), 0);
    lv_obj_set_style_image_recolor_opa(m_ch, LV_OPA_COVER, 0);

    lv_obj_t * tz_row = lv_obj_create(col);
    lv_obj_remove_style_all(tz_row);
    lv_obj_set_size(tz_row, 436, 76);
    light_surface(tz_row, 0xFAF9FC, 24);
    lv_obj_add_flag(tz_row, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(tz_row, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_add_event_cb(tz_row, open_timezone_list_cb, LV_EVENT_SHORT_CLICKED, NULL);
    lv_obj_t * z_t = lv_label_create(tz_row);
    lv_label_set_text(z_t, "选择时区");
    set_font(z_t, g_font_18 ? g_font_18 : g_font_14);
    lv_obj_set_style_text_color(z_t, lv_color_hex(LIGHT_INK), 0);
    lv_obj_set_pos(z_t, 22, 14);
    g_time_zone_sub = lv_label_create(tz_row);
    set_font(g_time_zone_sub, g_font_12);
    lv_obj_set_style_text_color(g_time_zone_sub, lv_color_hex(LIGHT_MUTED), 0);
    lv_label_set_long_mode(g_time_zone_sub, LV_LABEL_LONG_MODE_DOTS);
    lv_obj_set_pos(g_time_zone_sub, 22, 44);
    lv_obj_set_width(g_time_zone_sub, 352);
    lv_obj_t * z_ch = shelf_icon_create(tz_row, "chevron_right", 394, 26, 24);
    lv_obj_set_style_image_recolor(z_ch, lv_color_hex(LIGHT_MUTED), 0);
    lv_obj_set_style_image_recolor_opa(z_ch, LV_OPA_COVER, 0);

    g_ntp_was_syncing = false;
    time_page_refresh(false);
}

static int days_in_month_calc(int y, int m)
{
    static const int md[12] = {31,28,31,30,31,30,31,31,30,31,30,31};
    if (m < 1 || m > 12) return 31;
    int d = md[m - 1];
    if (m == 2 && ((y % 4 == 0 && y % 100 != 0) || (y % 400 == 0))) d = 29;
    return d;
}

static void tman_refresh_labels(void)
{
    int maxd = days_in_month_calc(g_tman_vals[0], g_tman_vals[1]);
    if (g_tman_vals[2] > maxd) g_tman_vals[2] = maxd;
    if (g_tman_vals[2] < 1) g_tman_vals[2] = 1;

    if (g_tman_preview_lbl) {
        char pbuf[64];
        snprintf(pbuf, sizeof(pbuf), "%04d年%02d月%02d日  %02d:%02d",
                 g_tman_vals[0], g_tman_vals[1], g_tman_vals[2],
                 g_tman_vals[3], g_tman_vals[4]);
        lv_label_set_text(g_tman_preview_lbl, pbuf);
    }
    static const char * const fmts[5] = { "%04d", "%02d", "%02d", "%02d", "%02d" };
    for (int i = 0; i < 5; i++) {
        if (!g_tman_val_lbls[i]) continue;
        char vb[16];
        snprintf(vb, sizeof(vb), fmts[i], g_tman_vals[i]);
        lv_label_set_text(g_tman_val_lbls[i], vb);
    }
}

static void tman_step_cb(lv_event_t * e)
{
    lv_event_code_t code = lv_event_get_code(e);
    if (code != LV_EVENT_SHORT_CLICKED && code != LV_EVENT_LONG_PRESSED_REPEAT) return;
    int packed = (int) (intptr_t) lv_event_get_user_data(e);
    int field = packed >> 2;
    int delta = (packed & 1) ? 1 : -1;
    if (field < 0 || field >= 5) return;

    if (field == 0) {
        g_tman_vals[0] += delta;
        if (g_tman_vals[0] < 2020) g_tman_vals[0] = 2020;
        if (g_tman_vals[0] > 2099) g_tman_vals[0] = 2099;
    } else if (field == 1) {
        g_tman_vals[1] = ((g_tman_vals[1] - 1 + delta + 12) % 12) + 1;
    } else if (field == 2) {
        int maxd = days_in_month_calc(g_tman_vals[0], g_tman_vals[1]);
        g_tman_vals[2] = ((g_tman_vals[2] - 1 + delta + maxd) % maxd) + 1;
    } else if (field == 3) {
        g_tman_vals[3] = (g_tman_vals[3] + delta + 24) % 24;
    } else {
        g_tman_vals[4] = (g_tman_vals[4] + delta + 60) % 60;
    }
    tman_refresh_labels();
}

static void tman_save_cb(lv_event_t * e)
{
    lv_event_stop_bubbling(e);
    if (shelf_time_set_manual(g_tman_vals[0], g_tman_vals[1], g_tman_vals[2],
                              g_tman_vals[3], g_tman_vals[4])) {
        if (shelf_time_auto_ntp_get()) shelf_time_auto_ntp_set(false);
        shelf_ui_toast("系统时间已保存", 1600);
        g_nav_reverse = true;
        request_page(nav_pop(PAGE_REGION));
    } else {
        shelf_ui_toast("设置时间失败", 1600);
    }
}

static void build_time_manual_page(void)
{
    lv_obj_t * sc = build_db_scroll_page("设置日期与时间");
    lv_obj_t * col = lv_obj_create(sc);
    lv_obj_remove_style_all(col);
    lv_obj_set_pos(col, 22, 220);
    lv_obj_set_size(col, 436, LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(col, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(col, 10, 0);
    lv_obj_set_style_pad_bottom(col, 64, 0);
    lv_obj_clear_flag(col, LV_OBJ_FLAG_CLICKABLE);

    time_t now = time(NULL);
    struct tm tm;
    localtime_r(&now, &tm);
    int y = tm.tm_year + 1900;
    if (y < 2020 || y > 2099) {
        g_tman_vals[0] = 2026; g_tman_vals[1] = 1; g_tman_vals[2] = 1;
        g_tman_vals[3] = 12; g_tman_vals[4] = 0;
    } else {
        g_tman_vals[0] = y;
        g_tman_vals[1] = tm.tm_mon + 1;
        g_tman_vals[2] = tm.tm_mday;
        g_tman_vals[3] = tm.tm_hour;
        g_tman_vals[4] = tm.tm_min;
    }

    lv_obj_t * prev = lv_obj_create(col);
    lv_obj_remove_style_all(prev);
    lv_obj_set_size(prev, 436, 76);
    light_surface(prev, 0xEFEBF8, 24);
    g_tman_preview_lbl = lv_label_create(prev);
    set_font(g_tman_preview_lbl, g_font_24 ? g_font_24 : g_font_18);
    lv_obj_set_style_text_color(g_tman_preview_lbl, lv_color_hex(0x2B1E4E), 0);
    lv_obj_center(g_tman_preview_lbl);

    static const char * const names[5] = { "年份", "月份", "日期", "小时", "分钟" };
    for (int i = 0; i < 5; i++) {
        lv_obj_t * row = lv_obj_create(col);
        lv_obj_remove_style_all(row);
        lv_obj_set_size(row, 436, 66);
        light_surface(row, 0xFAF9FC, 22);

        lv_obj_t * nl = lv_label_create(row);
        lv_label_set_text(nl, names[i]);
        set_font(nl, g_font_18 ? g_font_18 : g_font_14);
        lv_obj_set_style_text_color(nl, lv_color_hex(LIGHT_INK), 0);
        lv_obj_set_pos(nl, 22, 20);

        lv_obj_t * minus = ui_obj(row, 210, 11, 52, 44);
        light_surface(minus, LIGHT_SELECTED, 16);
        lv_obj_add_flag(minus, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_clear_flag(minus, LV_OBJ_FLAG_GESTURE_BUBBLE);
        lv_obj_set_ext_click_area(minus, 8);
        lv_obj_add_event_cb(minus, tman_step_cb, LV_EVENT_SHORT_CLICKED,
                            (void *) (intptr_t) ((i << 2) | 0));
        lv_obj_add_event_cb(minus, tman_step_cb, LV_EVENT_LONG_PRESSED_REPEAT,
                            (void *) (intptr_t) ((i << 2) | 0));
        lv_obj_t * ml = lv_label_create(minus);
        lv_label_set_text(ml, "−");
        set_font(ml, g_font_24 ? g_font_24 : g_font_18);
        lv_obj_set_style_text_color(ml, lv_color_hex(LIGHT_PRIMARY), 0);
        lv_obj_center(ml);

        g_tman_val_lbls[i] = lv_label_create(row);
        set_font(g_tman_val_lbls[i], g_font_24 ? g_font_24 : g_font_18);
        lv_obj_set_style_text_color(g_tman_val_lbls[i], lv_color_hex(LIGHT_INK), 0);
        lv_obj_set_style_text_align(g_tman_val_lbls[i], LV_TEXT_ALIGN_CENTER, 0);
        lv_obj_set_pos(g_tman_val_lbls[i], 268, 18);
        lv_obj_set_width(g_tman_val_lbls[i], 96);

        lv_obj_t * plus = ui_obj(row, 368, 11, 52, 44);
        light_surface(plus, LIGHT_SELECTED, 16);
        lv_obj_add_flag(plus, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_clear_flag(plus, LV_OBJ_FLAG_GESTURE_BUBBLE);
        lv_obj_set_ext_click_area(plus, 8);
        lv_obj_add_event_cb(plus, tman_step_cb, LV_EVENT_SHORT_CLICKED,
                            (void *) (intptr_t) ((i << 2) | 1));
        lv_obj_add_event_cb(plus, tman_step_cb, LV_EVENT_LONG_PRESSED_REPEAT,
                            (void *) (intptr_t) ((i << 2) | 1));
        lv_obj_t * pl = lv_label_create(plus);
        lv_label_set_text(pl, "+");
        set_font(pl, g_font_24 ? g_font_24 : g_font_18);
        lv_obj_set_style_text_color(pl, lv_color_hex(LIGHT_PRIMARY), 0);
        lv_obj_center(pl);
    }

    lv_obj_t * save_btn = lv_obj_create(col);
    lv_obj_remove_style_all(save_btn);
    lv_obj_set_size(save_btn, 436, 56);
    light_surface(save_btn, LIGHT_PRIMARY, 28);
    lv_obj_set_style_margin_top(save_btn, 8, 0);
    lv_obj_add_flag(save_btn, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(save_btn, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_add_event_cb(save_btn, tman_save_cb, LV_EVENT_SHORT_CLICKED, NULL);
    lv_obj_t * sl = lv_label_create(save_btn);
    lv_label_set_text(sl, "保存并应用");
    set_font(sl, g_font_18 ? g_font_18 : g_font_14);
    lv_obj_set_style_text_color(sl, lv_color_white(), 0);
    lv_obj_center(sl);

    lv_obj_t * note = lv_label_create(col);
    lv_label_set_text(note, "提示：长按 + / − 可快速调整数值；保存手动时间将自动关闭网络自动校时。");
    set_font(note, g_font_12);
    lv_label_set_long_mode(note, LV_LABEL_LONG_MODE_WRAP);
    lv_obj_set_width(note, 424);
    lv_obj_set_style_pad_left(note, 6, 0);
    lv_obj_set_style_text_color(note, lv_color_hex(LIGHT_MUTED), 0);

    tman_refresh_labels();
}

static void build_timezone_list_page(void)
{
    lv_obj_t * sc = build_db_scroll_page("选择时区");
    lv_obj_t * col = lv_obj_create(sc);
    lv_obj_remove_style_all(col);
    lv_obj_set_pos(col, 22, 220);
    lv_obj_set_size(col, 436, LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(col, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(col, 10, 0);
    lv_obj_set_style_pad_bottom(col, 64, 0);
    lv_obj_clear_flag(col, LV_OBJ_FLAG_CLICKABLE);

    int count = shelf_region_count();
    if (count > 32) count = 32;
    const char * last_group = "";
    for (int i = 0; i < count; i++) {
        const shelf_region_t * r = shelf_region_at(i);
        if (!r) continue;
        if (r->group && strcmp(r->group, last_group) != 0) {
            last_group = r->group;
            volume_section_build(col, r->group);
        }
        lv_obj_t * row = lv_obj_create(col);
        lv_obj_remove_style_all(row);
        lv_obj_set_size(row, 436, 72);
        light_surface(row, 0xFAF9FC, 22);
        lv_obj_add_flag(row, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_clear_flag(row, LV_OBJ_FLAG_GESTURE_BUBBLE);
        lv_obj_add_event_cb(row, region_row_cb, LV_EVENT_SHORT_CLICKED,
                            (void *) (intptr_t) i);
        lv_obj_t * title = lv_label_create(row);
        lv_label_set_text(title, r->label);
        set_font(title, g_font_18 ? g_font_18 : g_font_14);
        lv_obj_set_style_text_color(title, lv_color_hex(LIGHT_INK), 0);
        lv_label_set_long_mode(title, LV_LABEL_LONG_MODE_DOTS);
        lv_obj_set_pos(title, 20, 12);
        lv_obj_set_width(title, 356);
        char sub[96];
        snprintf(sub, sizeof(sub), "%s · %s", r->offset, r->zone);
        lv_obj_t * sub_l = lv_label_create(row);
        lv_label_set_text(sub_l, sub);
        set_font(sub_l, g_font_12);
        lv_label_set_long_mode(sub_l, LV_LABEL_LONG_MODE_DOTS);
        lv_obj_set_width(sub_l, 356);
        lv_obj_set_style_text_color(sub_l, lv_color_hex(LIGHT_MUTED), 0);
        lv_obj_set_pos(sub_l, 20, 42);

        /* Pure-LVGL purple circular check badge (no missing asset risk). */
        lv_obj_t * mark = ui_obj(row, 392, 24, 24, 24);
        light_surface(mark, LIGHT_PRIMARY, 12);
        lv_obj_clear_flag(mark, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_t * dot = ui_obj(mark, 7, 7, 10, 10);
        light_surface(dot, 0xFFFFFF, 5);
        lv_obj_clear_flag(dot, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_add_flag(mark, LV_OBJ_FLAG_HIDDEN);
        g_region_rows[i] = row;
        g_region_marks[i] = mark;
    }
    region_refresh();
}

static void lyrics_settings_refresh(bool animate)
{
    static const char * const sz_names[5] = { "极小", "小", "标准", "大", "特大" };
    int sz = shelf_ui_lyrics_size();
    if (sz < 0) sz = 0; else if (sz > 4) sz = 4;
    bool split_on = shelf_ui_lyrics_split_trans();
    bool smart_on = shelf_ui_lyrics_smart_split();
    bool sys_first = shelf_ui_lyrics_sys_lang_first();
    bool sub_small = shelf_ui_lyrics_sub_smaller();

    if (g_lyr_size_val_lbl) lv_label_set_text(g_lyr_size_val_lbl, sz_names[sz]);
    if (g_lyr_size_slider && lv_slider_get_value(g_lyr_size_slider) != sz)
        lv_slider_set_value(g_lyr_size_slider, sz, LV_ANIM_OFF);

    m3_switch_set(g_lyr_split_track, g_lyr_split_knob, split_on);
    m3_switch_set(g_lyr_smart_track, g_lyr_smart_knob, smart_on);
    m3_switch_set(g_lyr_syslang_track, g_lyr_syslang_knob, sys_first);
    m3_switch_set(g_lyr_subsmall_track, g_lyr_subsmall_knob, sub_small);

    if (g_lyr_sub_box)
        m3_expand_animate(g_lyr_sub_box, split_on, 376, animate);

    /* Live preview: parse realistic bilingual sample using exact current options */
    if (g_lyr_prev_act_pri) {
        static const char * sample_lrc =
            "[00:10.00]I'm on a sugar crash [00:10.00]我血糖低了\n"
            "[00:15.00]君と僕もさ、また明日へ 你与我啊，再次走向明天\n";
        shelf_lyrics_opts_t opts = {
            .split_trans = split_on,
            .smart_split = smart_on,
            .sys_lang_first = sys_first,
        };
        shelf_lyrics_t tmp;
        memset(&tmp, 0, sizeof(tmp));
        shelf_lyrics_parse_string_opts(sample_lrc, &opts, &tmp);

        lv_font_t * f_pa = NULL, * f_pi = NULL, * f_sa = NULL, * f_si = NULL;
        shelf_lyrics_view_pick_fonts(sz, true, sub_small, &f_pa, &f_pi, &f_sa, &f_si);

        if (tmp.count >= 1 && g_lyr_prev_dim_pri && g_lyr_prev_dim_sub) {
            const shelf_lyric_line_t * l0 = &tmp.lines[0];
            lv_label_set_text(g_lyr_prev_dim_pri, l0->sub[0] ? l0->sub[0] : "");
            if (f_pi) set_font(g_lyr_prev_dim_pri, f_pi);
            if (l0->sub_count >= 2 && l0->sub[1]) {
                lv_label_set_text(g_lyr_prev_dim_sub, l0->sub[1]);
                if (f_si) set_font(g_lyr_prev_dim_sub, f_si);
                lv_obj_remove_flag(g_lyr_prev_dim_sub, LV_OBJ_FLAG_HIDDEN);
            } else {
                lv_obj_add_flag(g_lyr_prev_dim_sub, LV_OBJ_FLAG_HIDDEN);
            }
        }
        if (tmp.count >= 2 && g_lyr_prev_act_pri && g_lyr_prev_act_sub) {
            const shelf_lyric_line_t * l1 = &tmp.lines[1];
            lv_label_set_text(g_lyr_prev_act_pri, l1->sub[0] ? l1->sub[0] : "");
            if (f_pa) set_font(g_lyr_prev_act_pri, f_pa);
            if (l1->sub_count >= 2 && l1->sub[1]) {
                lv_label_set_text(g_lyr_prev_act_sub, l1->sub[1]);
                if (f_sa) set_font(g_lyr_prev_act_sub, f_sa);
                lv_obj_remove_flag(g_lyr_prev_act_sub, LV_OBJ_FLAG_HIDDEN);
            } else {
                lv_obj_add_flag(g_lyr_prev_act_sub, LV_OBJ_FLAG_HIDDEN);
            }
        }
        shelf_lyrics_free(&tmp);
    }
}

static void lyr_size_slider_cb(lv_event_t * e)
{
    lv_obj_t * sl = lv_event_get_target(e);
    int v = (int) lv_slider_get_value(sl);
    shelf_ui_set_lyrics_size(v);
    lyrics_settings_refresh(false);
}

static void lyr_split_toggle_cb(lv_event_t * e)
{
    lv_event_stop_bubbling(e);
    shelf_ui_set_lyrics_split_trans(!shelf_ui_lyrics_split_trans());
    lyrics_settings_refresh(true);
}

static void lyr_smart_toggle_cb(lv_event_t * e)
{
    lv_event_stop_bubbling(e);
    shelf_ui_set_lyrics_smart_split(!shelf_ui_lyrics_smart_split());
    lyrics_settings_refresh(true);
}

static void lyr_syslang_toggle_cb(lv_event_t * e)
{
    lv_event_stop_bubbling(e);
    shelf_ui_set_lyrics_sys_lang_first(!shelf_ui_lyrics_sys_lang_first());
    lyrics_settings_refresh(true);
}

static void lyr_subsmall_toggle_cb(lv_event_t * e)
{
    lv_event_stop_bubbling(e);
    shelf_ui_set_lyrics_sub_smaller(!shelf_ui_lyrics_sub_smaller());
    lyrics_settings_refresh(true);
}

static void build_lyrics_page(void)
{
    lv_obj_t * sc = build_db_scroll_page("歌词");

    lv_obj_t * col = lv_obj_create(sc);
    lv_obj_remove_style_all(col);
    lv_obj_set_pos(col, 22, 220);
    lv_obj_set_size(col, 436, LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(col, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(col, 12, 0);
    lv_obj_set_style_pad_bottom(col, 64, 0);
    lv_obj_clear_flag(col, LV_OBJ_FLAG_CLICKABLE);

    /* Live Dark Gaussian-Style Lyrics Preview Card */
    lv_obj_t * pcard = lv_obj_create(col);
    lv_obj_remove_style_all(pcard);
    lv_obj_set_size(pcard, 436, 196);
    lv_obj_set_style_bg_color(pcard, lv_color_hex(0x2D2247), 0);
    lv_obj_set_style_bg_grad_color(pcard, lv_color_hex(0x130E22), 0);
    lv_obj_set_style_bg_grad_dir(pcard, LV_GRAD_DIR_VER, 0);
    lv_obj_set_style_bg_opa(pcard, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(pcard, 26, 0);
    lv_obj_set_style_clip_corner(pcard, true, 0);
    lv_obj_set_layout(pcard, LV_LAYOUT_FLEX);
    lv_obj_set_flex_flow(pcard, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_left(pcard, 20, 0);
    lv_obj_set_style_pad_right(pcard, 20, 0);
    lv_obj_set_style_pad_top(pcard, 14, 0);
    lv_obj_set_style_pad_bottom(pcard, 14, 0);
    lv_obj_set_style_pad_row(pcard, 4, 0);
    lv_obj_clear_flag(pcard, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);

    lv_obj_t * pbadge = lv_label_create(pcard);
    lv_label_set_text(pbadge, "实时预览");
    set_font(pbadge, g_font_12);
    lv_obj_set_style_text_color(pbadge, lv_color_white(), 0);
    lv_obj_set_style_text_opa(pbadge, 120, 0);

    g_lyr_prev_dim_pri = lv_label_create(pcard);
    lv_label_set_long_mode(g_lyr_prev_dim_pri, LV_LABEL_LONG_MODE_DOTS);
    lv_obj_set_width(g_lyr_prev_dim_pri, 396);
    lv_obj_set_style_text_color(g_lyr_prev_dim_pri, lv_color_hex(0xE0E4EE), 0);
    lv_obj_set_style_text_opa(g_lyr_prev_dim_pri, 115, 0);

    g_lyr_prev_dim_sub = lv_label_create(pcard);
    lv_label_set_long_mode(g_lyr_prev_dim_sub, LV_LABEL_LONG_MODE_DOTS);
    lv_obj_set_width(g_lyr_prev_dim_sub, 396);
    lv_obj_set_style_text_color(g_lyr_prev_dim_sub, lv_color_hex(0xE0E4EE), 0);
    lv_obj_set_style_text_opa(g_lyr_prev_dim_sub, 95, 0);
    lv_obj_set_style_pad_bottom(g_lyr_prev_dim_sub, 6, 0);

    g_lyr_prev_act_pri = lv_label_create(pcard);
    lv_label_set_long_mode(g_lyr_prev_act_pri, LV_LABEL_LONG_MODE_WRAP);
    lv_obj_set_width(g_lyr_prev_act_pri, 396);
    lv_obj_set_style_text_color(g_lyr_prev_act_pri, lv_color_white(), 0);

    g_lyr_prev_act_sub = lv_label_create(pcard);
    lv_label_set_long_mode(g_lyr_prev_act_sub, LV_LABEL_LONG_MODE_WRAP);
    lv_obj_set_width(g_lyr_prev_act_sub, 396);
    lv_obj_set_style_text_color(g_lyr_prev_act_sub, lv_color_white(), 0);
    lv_obj_set_style_text_opa(g_lyr_prev_act_sub, 195, 0);

    /* Card 1: Lyrics Size Slider */
    lv_obj_t * sz_card = lv_obj_create(col);
    lv_obj_remove_style_all(sz_card);
    lv_obj_set_size(sz_card, 436, 116);
    light_surface(sz_card, 0xFAF9FC, 24);
    lv_obj_clear_flag(sz_card, LV_OBJ_FLAG_SCROLLABLE);

    lv_obj_t * sz_lbl = lv_label_create(sz_card);
    lv_label_set_text(sz_lbl, "歌词大小");
    set_font(sz_lbl, g_font_24 ? g_font_24 : g_font_18);
    lv_obj_set_style_text_color(sz_lbl, lv_color_hex(LIGHT_INK), 0);
    lv_obj_set_pos(sz_lbl, 22, 16);

    g_lyr_size_val_lbl = lv_label_create(sz_card);
    lv_label_set_text(g_lyr_size_val_lbl, "标准");
    set_font(g_lyr_size_val_lbl, g_font_18 ? g_font_18 : g_font_14);
    lv_obj_set_style_text_color(g_lyr_size_val_lbl, lv_color_hex(LIGHT_PRIMARY), 0);
    lv_obj_set_style_text_align(g_lyr_size_val_lbl, LV_TEXT_ALIGN_RIGHT, 0);
    lv_obj_set_pos(g_lyr_size_val_lbl, 314, 20);
    lv_obj_set_width(g_lyr_size_val_lbl, 100);

    g_lyr_size_slider = lv_slider_create(sz_card);
    lv_obj_remove_style_all(g_lyr_size_slider);
    lv_obj_set_pos(g_lyr_size_slider, 22, 64);
    lv_obj_set_size(g_lyr_size_slider, 392, 30);
    lv_slider_set_range(g_lyr_size_slider, 0, 4);
    lv_slider_set_value(g_lyr_size_slider, shelf_ui_lyrics_size(), LV_ANIM_OFF);
    lv_obj_set_style_bg_color(g_lyr_size_slider, lv_color_hex(LIGHT_PRIMARY), LV_PART_MAIN);
    lv_obj_set_style_bg_opa(g_lyr_size_slider, 24, LV_PART_MAIN);
    lv_obj_set_style_radius(g_lyr_size_slider, 15, LV_PART_MAIN);
    lv_obj_set_style_bg_color(g_lyr_size_slider, lv_color_hex(LIGHT_PRIMARY), LV_PART_INDICATOR);
    lv_obj_set_style_bg_opa(g_lyr_size_slider, LV_OPA_COVER, LV_PART_INDICATOR);
    lv_obj_set_style_radius(g_lyr_size_slider, 15, LV_PART_INDICATOR);
    lv_obj_set_style_bg_color(g_lyr_size_slider, lv_color_hex(LIGHT_PRIMARY), LV_PART_KNOB);
    lv_obj_set_style_bg_opa(g_lyr_size_slider, LV_OPA_COVER, LV_PART_KNOB);
    lv_obj_set_style_radius(g_lyr_size_slider, 15, LV_PART_KNOB);
    lv_obj_clear_flag(g_lyr_size_slider, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_add_event_cb(g_lyr_size_slider, lyr_size_slider_cb, LV_EVENT_VALUE_CHANGED, NULL);

    /* Card 2: Translation Line Split Master Toggle */
    lv_obj_t * sp_card = lv_obj_create(col);
    lv_obj_remove_style_all(sp_card);
    lv_obj_set_size(sp_card, 436, 74);
    light_surface(sp_card, 0xFAF9FC, 24);
    lv_obj_add_flag(sp_card, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(sp_card, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_add_event_cb(sp_card, lyr_split_toggle_cb, LV_EVENT_SHORT_CLICKED, NULL);
    lv_obj_t * sp_lbl = lv_label_create(sp_card);
    lv_label_set_text(sp_lbl, "歌词翻译分行");
    set_font(sp_lbl, g_font_24 ? g_font_24 : g_font_18);
    lv_obj_set_style_text_color(sp_lbl, lv_color_hex(LIGHT_INK), 0);
    lv_obj_set_pos(sp_lbl, 22, 21);
    m3_switch_create(sp_card, 362, 21, &g_lyr_split_track, &g_lyr_split_knob);

    /* Expandable Sub-options (collapsed when 歌词翻译分行 is OFF) */
    g_lyr_sub_box = lv_obj_create(col);
    lv_obj_remove_style_all(g_lyr_sub_box);
    lv_obj_set_size(g_lyr_sub_box, 436, 376);
    lv_obj_set_flex_flow(g_lyr_sub_box, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(g_lyr_sub_box, 10, 0);
    lv_obj_set_style_clip_corner(g_lyr_sub_box, true, 0);
    lv_obj_clear_flag(g_lyr_sub_box, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);

    /* Sub 1: Smart Split */
    lv_obj_t * sm_card = lv_obj_create(g_lyr_sub_box);
    lv_obj_remove_style_all(sm_card);
    lv_obj_set_size(sm_card, 436, 74);
    light_surface(sm_card, 0xFAF9FC, 24);
    lv_obj_add_flag(sm_card, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(sm_card, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_add_event_cb(sm_card, lyr_smart_toggle_cb, LV_EVENT_SHORT_CLICKED, NULL);
    lv_obj_t * sm_lbl = lv_label_create(sm_card);
    lv_label_set_text(sm_lbl, "智能分行");
    set_font(sm_lbl, g_font_24 ? g_font_24 : g_font_18);
    lv_obj_set_style_text_color(sm_lbl, lv_color_hex(LIGHT_INK), 0);
    lv_obj_set_pos(sm_lbl, 22, 21);
    m3_switch_create(sm_card, 362, 21, &g_lyr_smart_track, &g_lyr_smart_knob);

    lv_obj_t * sm_note = lv_label_create(g_lyr_sub_box);
    lv_label_set_text(sm_note, "对相同时间戳包含多种语言的歌词，使用内置算法智能分行。此选项建议开启。");
    set_font(sm_note, g_font_14);
    lv_label_set_long_mode(sm_note, LV_LABEL_LONG_MODE_WRAP);
    lv_obj_set_style_text_color(sm_note, lv_color_hex(LIGHT_MUTED), 0);
    lv_obj_set_style_text_opa(sm_note, 195, 0);
    lv_obj_set_width(sm_note, 424);
    lv_obj_set_style_pad_left(sm_note, 6, 0);
    lv_obj_set_style_pad_bottom(sm_note, 4, 0);

    /* Sub 2: System Language First */
    lv_obj_t * sl_card = lv_obj_create(g_lyr_sub_box);
    lv_obj_remove_style_all(sl_card);
    lv_obj_set_size(sl_card, 436, 74);
    light_surface(sl_card, 0xFAF9FC, 24);
    lv_obj_add_flag(sl_card, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(sl_card, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_add_event_cb(sl_card, lyr_syslang_toggle_cb, LV_EVENT_SHORT_CLICKED, NULL);
    lv_obj_t * sl_lbl = lv_label_create(sl_card);
    lv_label_set_text(sl_lbl, "优先将当前系统语言作为主语言");
    set_font(sl_lbl, g_font_24 ? g_font_24 : g_font_18);
    lv_label_set_long_mode(sl_lbl, LV_LABEL_LONG_MODE_SCROLL_CIRCULAR);
    lv_obj_set_width(sl_lbl, 326);
    lv_obj_set_style_text_color(sl_lbl, lv_color_hex(LIGHT_INK), 0);
    lv_obj_set_pos(sl_lbl, 22, 21);
    m3_switch_create(sl_card, 362, 21, &g_lyr_syslang_track, &g_lyr_syslang_knob);

    lv_obj_t * sl_note = lv_label_create(g_lyr_sub_box);
    lv_label_set_text(sl_note, "关闭后，将按照歌词内不同语言实际先后顺序显示。");
    set_font(sl_note, g_font_14);
    lv_label_set_long_mode(sl_note, LV_LABEL_LONG_MODE_WRAP);
    lv_obj_set_style_text_color(sl_note, lv_color_hex(LIGHT_MUTED), 0);
    lv_obj_set_style_text_opa(sl_note, 195, 0);
    lv_obj_set_width(sl_note, 424);
    lv_obj_set_style_pad_left(sl_note, 6, 0);
    lv_obj_set_style_pad_bottom(sl_note, 4, 0);

    /* Sub 3: Secondary Language Smaller */
    lv_obj_t * ss_card = lv_obj_create(g_lyr_sub_box);
    lv_obj_remove_style_all(ss_card);
    lv_obj_set_size(ss_card, 436, 74);
    light_surface(ss_card, 0xFAF9FC, 24);
    lv_obj_add_flag(ss_card, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(ss_card, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_add_event_cb(ss_card, lyr_subsmall_toggle_cb, LV_EVENT_SHORT_CLICKED, NULL);
    lv_obj_t * ss_lbl = lv_label_create(ss_card);
    lv_label_set_text(ss_lbl, "使副语言文字大小小于主语言文字");
    set_font(ss_lbl, g_font_24 ? g_font_24 : g_font_18);
    lv_label_set_long_mode(ss_lbl, LV_LABEL_LONG_MODE_SCROLL_CIRCULAR);
    lv_obj_set_width(ss_lbl, 326);
    lv_obj_set_style_text_color(ss_lbl, lv_color_hex(LIGHT_INK), 0);
    lv_obj_set_pos(ss_lbl, 22, 21);
    m3_switch_create(ss_card, 362, 21, &g_lyr_subsmall_track, &g_lyr_subsmall_knob);

    lyrics_settings_refresh(false);
}

static void build_ui_transition_page(void)
{
    lv_obj_t * sc = build_db_scroll_page("界面动画过渡");
    memset(g_transition_rows, 0, sizeof(g_transition_rows));
    memset(g_transition_marks, 0, sizeof(g_transition_marks));
    lv_obj_t * b = build_main_block(sc, 227, 3);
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
    lv_obj_t * sc = build_db_scroll_page("回放增益");

    lv_obj_t * sec = lv_label_create(sc);
    lv_label_set_text(sec, "ReplayGain 音量平衡");
    set_font(sec, g_font_24 ? g_font_24 : g_font_18);
    lv_obj_set_style_text_color(sec, lv_color_hex(LIGHT_INK), 0);
    lv_obj_set_pos(sec, 28, 218);

    int sel = 0;
    shelf_audio_state_t st;
    if (shelf_audio_read_state(&st)) {
        for (int i = 0; i < 3; i++)
            if (strcmp(st.rgain, g_rgain_keys[i]) == 0) sel = i;
    }

    for (int i = 0; i < 3; i++) {
        lv_obj_t * row = ui_obj(sc, 22, 266 + i * 94, 436, 82);
        lv_obj_add_flag(row, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_clear_flag(row, LV_OBJ_FLAG_GESTURE_BUBBLE);
        lv_obj_set_style_bg_color(row, lv_color_hex(i == sel ? LIGHT_SELECTED : 0xFAF9FC), 0);
        lv_obj_set_style_bg_opa(row, LV_OPA_COVER, 0);
        lv_obj_set_style_radius(row, 24, 0);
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
        lv_obj_set_size(sub, 344, 18);

        lv_obj_t * mark = lv_label_create(row);
        lv_label_set_text(mark, "已选");
        set_font(mark, g_font_12);
        lv_obj_set_style_text_color(mark, lv_color_hex(LIGHT_PRIMARY), 0);
        lv_obj_set_style_text_opa(mark, i == sel ? LV_OPA_COVER : LV_OPA_TRANSP, 0);
        lv_obj_set_pos(mark, 382, 32);
        g_rgain_marks[i] = mark;
    }

    lv_obj_t * desc = lv_label_create(sc);
    lv_label_set_text(desc, "按文件标签自动调整播放音量，保持曲目与专辑间响度一致。");
    set_font(desc, g_font_14);
    lv_label_set_long_mode(desc, LV_LABEL_LONG_MODE_WRAP);
    lv_obj_set_style_text_color(desc, lv_color_hex(LIGHT_MUTED), 0);
    lv_obj_set_pos(desc, 28, 558);
    lv_obj_set_size(desc, 424, 48);
}

static void app_settings_create(lv_obj_t * parent, const shelf_app_t * app)
{
    (void) app;
    g_page = PAGE_ROOT;
    g_pending_page = -1;
    g_nav_sp = 0;
    g_restore_scroll_y = -1;
    g_cur_scroll = NULL;
    g_nav_reverse = false;
    g_db_sep_box = NULL;
    g_db_scroll = NULL;
    g_db_sep_open = false;
    volume_ui_reset();
    display_ui_reset();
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
    if (g_root) lv_obj_clean(g_root);
    wps_previews_free();
    g_root = NULL;
    volume_ui_reset();
    display_ui_reset();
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
    g_cur_scroll = NULL;
    g_wifi_scroll = NULL;
    g_wifi_lower = NULL;
    g_bt_scroll = NULL;
    g_bt_lower = NULL;
    g_otg_scroll = NULL;
    g_otg_lower = NULL;
}

static void artist_refresh(void)
{
    bool on[2] = {
        shelf_artist_split_artists(),
        shelf_artist_split_album_artists(),
    };
    for (int i = 0; i < 2; i++) {
        m3_switch_set(g_artist_sw_track[i], g_artist_sw_knob[i], on[i]);
    }
    unsigned seps = shelf_artist_separators();
    for (int i = 0; i < 10; i++) {
        if (!g_artist_pills[i]) continue;
        bool sel = (seps & g_artist_pill_bits[i]) != 0;
        lv_obj_set_style_bg_color(g_artist_pills[i], lv_color_hex(sel ? LIGHT_PRIMARY : LIGHT_SELECTED), 0);
        lv_obj_t * lbl = lv_obj_get_child(g_artist_pills[i], 0);
        if (lbl) lv_obj_set_style_text_color(lbl, lv_color_hex(sel ? 0xFFFFFF : LIGHT_INK), 0);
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
    lv_obj_t * sc = build_db_scroll_page("歌手");

    static const char * const titles[2] = {"拆分歌手", "拆分专辑艺术家"};
    static const char * const subs[2] = {
        "歌手页按拆分后的姓名归类",
        "艺术家页同样拆分专辑艺术家标签",
    };
    for (int i = 0; i < 2; i++) {
        lv_obj_t * row = ui_obj(sc, 22, 227 + i * 89, 436, 77);
        lv_obj_add_flag(row, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_clear_flag(row, LV_OBJ_FLAG_GESTURE_BUBBLE);
        light_surface(row, 0xFAF9FC, 24);
        lv_obj_add_event_cb(row, artist_toggle_cb, LV_EVENT_SHORT_CLICKED,
                            (void *) (intptr_t) i);
        g_artist_rows[i] = row;

        lv_obj_t * title = lv_label_create(row);
        lv_label_set_text(title, titles[i]);
        set_font(title, g_font_18 ? g_font_18 : g_font_14);
        lv_obj_set_style_text_color(title, lv_color_hex(LIGHT_INK), 0);
        lv_obj_set_pos(title, 22, 13);

        lv_obj_t * sub = lv_label_create(row);
        lv_label_set_text(sub, subs[i]);
        set_font(sub, g_font_12);
        lv_obj_set_style_text_color(sub, lv_color_hex(LIGHT_MUTED), 0);
        lv_label_set_long_mode(sub, LV_LABEL_LONG_MODE_DOTS);
        lv_obj_set_pos(sub, 22, 45);
        lv_obj_set_size(sub, 320, 18);

        m3_switch_create(row, 362, 22, &g_artist_sw_track[i], &g_artist_sw_knob[i]);
    }

    lv_obj_t * sep_title = lv_label_create(sc);
    lv_label_set_text(sep_title, "分隔符");
    set_font(sep_title, g_font_24 ? g_font_24 : g_font_18);
    lv_obj_set_style_text_color(sep_title, lv_color_hex(LIGHT_INK), 0);
    lv_obj_set_pos(sep_title, 28, 416);

    lv_obj_t * sep_box = ui_obj(sc, 22, 458, 436, 112);
    light_surface(sep_box, 0xFAF9FC, 24);
    for (int i = 0; i < 10; i++) {
        int col = i % 5;
        int row = i / 5;
        lv_obj_t * pill = ui_obj(sep_box, 12 + col * 82, 16 + row * 44, 76, 36);
        lv_obj_add_flag(pill, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_clear_flag(pill, LV_OBJ_FLAG_GESTURE_BUBBLE);
        lv_obj_set_style_bg_color(pill, lv_color_hex(LIGHT_SELECTED), 0);
        lv_obj_set_style_bg_opa(pill, LV_OPA_COVER, 0);
        lv_obj_set_style_radius(pill, 18, 0);
        lv_obj_add_event_cb(pill, artist_pill_cb, LV_EVENT_SHORT_CLICKED,
                            (void *) (uintptr_t) g_artist_pill_bits[i]);
        g_artist_pills[i] = pill;
        lv_obj_t * lbl = lv_label_create(pill);
        lv_label_set_text(lbl, g_artist_pill_labels[i]);
        set_font(lbl, g_font_14);
        lv_obj_set_style_text_color(lbl, lv_color_hex(LIGHT_INK), 0);
        lv_obj_center(lbl);
    }

    lv_obj_t * hint = lv_label_create(sc);
    lv_label_set_text(hint, "按分隔符拆分多位歌手标签（如 A & B、A feat. B）；例外名单见卡根 artist_exceptions.txt（默认 AC/DC）");
    set_font(hint, g_font_14);
    lv_label_set_long_mode(hint, LV_LABEL_LONG_MODE_WRAP);
    lv_obj_set_style_text_color(hint, lv_color_hex(LIGHT_MUTED), 0);
    lv_obj_set_pos(hint, 28, 586);
    lv_obj_set_size(hint, 424, 68);
    ui_obj(sc, 0, 666, 1, 32);

    artist_refresh();
}

static void style_apply_marks(int sel)
{
    for (int i = 0; i < 3; i++) {
        if (g_style_rows[i]) {
            lv_obj_set_style_bg_color(g_style_rows[i],
                                      lv_color_hex(i == sel ? LIGHT_SELECTED : 0xFAF9FC), 0);
            lv_obj_set_style_bg_opa(g_style_rows[i], LV_OPA_COVER, 0);
        }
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

static void cover_ph_refresh(void)
{
    int sel = shelf_ui_cover_placeholder();
    for (int i = 0; i < 2; i++) {
        if (g_cover_ph_rows[i]) {
            lv_obj_set_style_bg_color(g_cover_ph_rows[i],
                lv_color_hex(i == sel ? LIGHT_SELECTED : 0xFAF9FC), 0);
            lv_obj_set_style_bg_opa(g_cover_ph_rows[i], LV_OPA_COVER, 0);
        }
        if (g_cover_ph_marks[i]) {
            lv_obj_set_style_text_opa(g_cover_ph_marks[i],
                i == sel ? LV_OPA_COVER : LV_OPA_TRANSP, 0);
        }
    }
}

static void cover_ph_cb(lv_event_t * e)
{
    lv_event_stop_bubbling(e);
    int idx = (int) (intptr_t) lv_event_get_user_data(e);
    shelf_ui_set_cover_placeholder(idx);
    cover_ph_refresh();
}

static void build_music_ui_page(void)
{
    lv_obj_t * sc = build_db_scroll_page("音乐界面");
    memset(g_cover_ph_rows, 0, sizeof(g_cover_ph_rows));
    memset(g_cover_ph_marks, 0, sizeof(g_cover_ph_marks));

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
        lv_obj_t * row = ui_obj(sc, 22, 227 + i * 94, 436, 82);
        lv_obj_add_flag(row, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_clear_flag(row, LV_OBJ_FLAG_GESTURE_BUBBLE);
        lv_obj_set_style_bg_color(row, lv_color_hex(i == sel ? LIGHT_SELECTED : 0xFAF9FC), 0);
        lv_obj_set_style_bg_opa(row, LV_OPA_COVER, 0);
        lv_obj_set_style_radius(row, 24, 0);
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
        lv_obj_set_size(sub, 344, 18);

        lv_obj_t * mark = lv_label_create(row);
        lv_label_set_text(mark, "已选");
        set_font(mark, g_font_12);
        lv_obj_set_style_text_color(mark, lv_color_hex(LIGHT_PRIMARY), 0);
        lv_obj_set_style_text_opa(mark, i == sel ? LV_OPA_COVER : LV_OPA_TRANSP, 0);
        lv_obj_set_pos(mark, 382, 32);
        g_style_marks[i] = mark;
    }

    lv_obj_t * desc = lv_label_create(sc);
    lv_label_set_text(desc, "修改后重新进入音乐应用生效");
    set_font(desc, g_font_14);
    lv_obj_set_style_text_color(desc, lv_color_hex(LIGHT_MUTED), 0);
    lv_obj_set_pos(desc, 28, 514);

    lv_obj_t * wpsrow = ui_obj(sc, 22, 554, 436, 82);
    lv_obj_add_flag(wpsrow, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(wpsrow, LV_OBJ_FLAG_GESTURE_BUBBLE);
    light_surface(wpsrow, 0xFAF9FC, 24);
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
    lv_obj_set_size(ws, 344, 18);
    lv_obj_t * chev = light_icon(wpsrow, "chevron_right", 398, 29, 24);
    lv_obj_set_style_opa(chev, 150, 0);

    lv_obj_t * ph_sec = lv_label_create(sc);
    lv_label_set_text(ph_sec, "默认专辑封面");
    set_font(ph_sec, g_font_24 ? g_font_24 : g_font_18);
    lv_obj_set_style_text_color(ph_sec, lv_color_hex(LIGHT_INK), 0);
    lv_obj_set_pos(ph_sec, 28, 660);

    static const char * const ph_titles[2] = { "彩色首字", "灰白简约" };
    static const char * const ph_subs[2] = {
        "无封面时显示彩色渐变块与首字",
        "无封面时显示柔和灰白底与音符图标",
    };
    for (int i = 0; i < 2; i++) {
        lv_obj_t * row = ui_obj(sc, 22, 702 + i * 94, 436, 82);
        lv_obj_add_flag(row, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_clear_flag(row, LV_OBJ_FLAG_GESTURE_BUBBLE);
        lv_obj_set_style_bg_color(row, lv_color_hex(0xFAF9FC), 0);
        lv_obj_set_style_bg_opa(row, LV_OPA_COVER, 0);
        lv_obj_set_style_radius(row, 24, 0);
        lv_obj_add_event_cb(row, cover_ph_cb, LV_EVENT_SHORT_CLICKED,
                            (void *) (intptr_t) i);
        g_cover_ph_rows[i] = row;

        lv_obj_t * pt = lv_label_create(row);
        lv_label_set_text(pt, ph_titles[i]);
        set_font(pt, g_font_18 ? g_font_18 : g_font_14);
        lv_obj_set_style_text_color(pt, lv_color_hex(LIGHT_INK), 0);
        lv_obj_set_pos(pt, 22, 12);

        lv_obj_t * ps = lv_label_create(row);
        lv_label_set_text(ps, ph_subs[i]);
        set_font(ps, g_font_12);
        lv_obj_set_style_text_color(ps, lv_color_hex(LIGHT_MUTED), 0);
        lv_obj_set_pos(ps, 22, 46);

        lv_obj_t * pm = lv_label_create(row);
        lv_label_set_text(pm, "已选");
        set_font(pm, g_font_12);
        lv_obj_set_style_text_color(pm, lv_color_hex(LIGHT_PRIMARY), 0);
        lv_obj_set_pos(pm, 382, 32);
        g_cover_ph_marks[i] = pm;
    }
    cover_ph_refresh();
    ui_obj(sc, 0, 896, 1, 56);
}

static void wps_xml_apply_marks(const char * path)
{
    bool builtin_on = !path || !path[0];
    if (g_wps_builtin_card) {
        lv_obj_set_style_bg_color(g_wps_builtin_card,
                                  lv_color_hex(builtin_on ? LIGHT_SELECTED : 0xFAF9FC), 0);
        lv_obj_set_style_bg_opa(g_wps_builtin_card, LV_OPA_COVER, 0);
        lv_obj_set_style_border_width(g_wps_builtin_card, builtin_on ? 3 : 1, 0);
        lv_obj_set_style_border_color(g_wps_builtin_card,
                                      lv_color_hex(builtin_on ? LIGHT_PRIMARY : 0xECE7F4), 0);
    }
    if (g_wps_builtin_badge) {
        if (builtin_on) lv_obj_remove_flag(g_wps_builtin_badge, LV_OBJ_FLAG_HIDDEN);
        else lv_obj_add_flag(g_wps_builtin_badge, LV_OBJ_FLAG_HIDDEN);
    }
    for (int i = 0; i < 48; i++) {
        bool on = path && path[0] && strcmp(path, shelf_wps_xml_layout_path(i)) == 0;
        if (g_wps_xml_rows[i]) {
            lv_obj_set_style_bg_color(g_wps_xml_rows[i],
                                      lv_color_hex(on ? LIGHT_SELECTED : 0xFAF9FC), 0);
            lv_obj_set_style_bg_opa(g_wps_xml_rows[i], LV_OPA_COVER, 0);
            lv_obj_set_style_border_width(g_wps_xml_rows[i], on ? 3 : 1, 0);
            lv_obj_set_style_border_color(g_wps_xml_rows[i],
                                          lv_color_hex(on ? LIGHT_PRIMARY : 0xECE7F4), 0);
        }
        if (g_wps_xml_marks[i]) {
            if (on) lv_obj_remove_flag(g_wps_xml_marks[i], LV_OBJ_FLAG_HIDDEN);
            else lv_obj_add_flag(g_wps_xml_marks[i], LV_OBJ_FLAG_HIDDEN);
        }
    }
}

static void wps_builtin_select_cb(lv_event_t * e)
{
    (void) e;
    shelf_wps_xml_select("");
    wps_xml_apply_marks("");
}

static void wps_xml_select_cb(lv_event_t * e)
{
    int idx = (int) (intptr_t) lv_event_get_user_data(e);
    if (idx < 0 || idx >= 48) return;
    const char * path = shelf_wps_xml_layout_path(idx);
    if (!path || !path[0]) return;
    shelf_wps_xml_select(path);
    wps_xml_apply_marks(path);
}

static void build_wps_xml_page(void)
{
    build_wps_page();
}

static void build_wps_page(void)
{
    lv_obj_t * sc = build_db_scroll_page("正在播放界面");
    wps_previews_free();

    int count = shelf_wps_xml_count();
    if (count > 48) count = 48;
    const char * selpath = shelf_wps_xml_selected();
    bool xml_active = selpath && selpath[0];

    const int card_w = 210;
    const int card_h = 376;
    const int prev_w = 186;
    const int prev_h = 310;
    const int row_pitch = 394;

    /* Section 1: Built-in Theme ("内置主题") */
    lv_obj_t * sec_builtin = lv_label_create(sc);
    lv_label_set_text(sec_builtin, "内置主题");
    set_font(sec_builtin, g_font_24 ? g_font_24 : g_font_18);
    lv_obj_set_style_text_color(sec_builtin, lv_color_hex(LIGHT_INK), 0);
    lv_obj_set_pos(sec_builtin, 28, 214);

    const int y_builtin = 256;
    {
        bool on = !xml_active;
        lv_obj_t * card = ui_obj(sc, 22, y_builtin, card_w, card_h);
        lv_obj_add_flag(card, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_clear_flag(card, LV_OBJ_FLAG_GESTURE_BUBBLE);
        lv_obj_set_style_bg_color(card, lv_color_hex(on ? LIGHT_SELECTED : 0xFAF9FC), 0);
        lv_obj_set_style_bg_opa(card, LV_OPA_COVER, 0);
        lv_obj_set_style_radius(card, 24, 0);
        lv_obj_set_style_border_width(card, on ? 3 : 1, 0);
        lv_obj_set_style_border_color(card, lv_color_hex(on ? LIGHT_PRIMARY : 0xECE7F4), 0);
        lv_obj_set_style_border_opa(card, LV_OPA_COVER, 0);
        lv_obj_add_event_cb(card, wps_builtin_select_cb, LV_EVENT_SHORT_CLICKED, NULL);
        g_wps_builtin_card = card;

        lv_obj_t * frame = ui_obj(card, 12, 12, prev_w, prev_h);
        lv_obj_clear_flag(frame, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_set_style_bg_color(frame, lv_color_hex(0x3B4A4A), 0);
        lv_obj_set_style_bg_grad_color(frame, lv_color_hex(0x2B2233), 0);
        lv_obj_set_style_bg_grad_dir(frame, LV_GRAD_DIR_VER, 0);
        lv_obj_set_style_bg_opa(frame, LV_OPA_COVER, 0);
        lv_obj_set_style_radius(frame, 18, 0);
        lv_obj_set_style_clip_corner(frame, true, 0);

        lv_obj_t * art = ui_obj(frame, 25, 28, 136, 136);
        lv_obj_clear_flag(art, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_set_style_bg_color(art, lv_color_hex(0x63A8E8), 0);
        lv_obj_set_style_bg_grad_color(art, lv_color_hex(0x52B768), 0);
        lv_obj_set_style_bg_grad_dir(art, LV_GRAD_DIR_VER, 0);
        lv_obj_set_style_bg_opa(art, LV_OPA_COVER, 0);
        lv_obj_set_style_radius(art, 14, 0);
        lv_obj_t * aic = shelf_icon_create(art, "music_note", 46, 46, 44);
        lv_obj_set_style_image_recolor(aic, lv_color_white(), 0);
        lv_obj_set_style_image_recolor_opa(aic, 230, 0);

        lv_obj_t * mt = lv_label_create(frame);
        lv_label_set_text(mt, "MusicName");
        set_font(mt, g_font_18 ? g_font_18 : g_font_14);
        lv_obj_set_style_text_color(mt, lv_color_white(), 0);
        lv_obj_set_pos(mt, 16, 174);

        lv_obj_t * mb = ui_obj(frame, 16, 198, 42, 14);
        lv_obj_clear_flag(mb, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_set_style_radius(mb, 4, 0);
        lv_obj_set_style_border_width(mb, 1, 0);
        lv_obj_set_style_border_color(mb, lv_color_hex(0xF0C65A), 0);
        lv_obj_set_style_bg_color(mb, lv_color_hex(0xF0C65A), 0);
        lv_obj_set_style_bg_opa(mb, 30, 0);

        lv_obj_t * ml1 = ui_obj(frame, 16, 222, 132, 6);
        lv_obj_clear_flag(ml1, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_set_style_bg_color(ml1, lv_color_white(), 0);
        lv_obj_set_style_bg_opa(ml1, 210, 0);
        lv_obj_set_style_radius(ml1, 3, 0);

        lv_obj_t * ml2 = ui_obj(frame, 16, 236, 104, 5);
        lv_obj_clear_flag(ml2, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_set_style_bg_color(ml2, lv_color_white(), 0);
        lv_obj_set_style_bg_opa(ml2, 130, 0);
        lv_obj_set_style_radius(ml2, 3, 0);

        lv_obj_t * mbar = ui_obj(frame, 16, 260, 154, 3);
        lv_obj_clear_flag(mbar, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_set_style_bg_color(mbar, lv_color_white(), 0);
        lv_obj_set_style_bg_opa(mbar, 95, 0);
        lv_obj_set_style_radius(mbar, 2, 0);

        lv_obj_t * mplay = ui_obj(frame, 79, 272, 28, 28);
        lv_obj_clear_flag(mplay, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_set_style_bg_color(mplay, lv_color_white(), 0);
        lv_obj_set_style_bg_opa(mplay, 230, 0);
        lv_obj_set_style_radius(mplay, 14, 0);
        lv_obj_t * mpic = shelf_icon_create(mplay, "play_arrow_fill", 6, 6, 16);
        lv_obj_set_style_image_recolor(mpic, lv_color_hex(0x211936), 0);
        lv_obj_set_style_image_recolor_opa(mpic, LV_OPA_COVER, 0);

        lv_obj_t * badge = ui_obj(card, card_w - 78, 18, 60, 26);
        lv_obj_clear_flag(badge, LV_OBJ_FLAG_CLICKABLE);
        light_surface(badge, LIGHT_PRIMARY, 13);
        lv_obj_t * bl = lv_label_create(badge);
        lv_label_set_text(bl, "使用中");
        set_font(bl, g_font_12);
        lv_obj_set_style_text_color(bl, lv_color_white(), 0);
        lv_obj_center(bl);
        if (!on) lv_obj_add_flag(badge, LV_OBJ_FLAG_HIDDEN);
        g_wps_builtin_badge = badge;

        lv_obj_t * nm = lv_label_create(card);
        lv_label_set_text(nm, "Shelf 默认");
        set_font(nm, g_font_18 ? g_font_18 : g_font_14);
        lv_obj_set_style_text_color(nm, lv_color_hex(LIGHT_INK), 0);
        lv_obj_set_style_text_align(nm, LV_TEXT_ALIGN_CENTER, 0);
        lv_obj_set_pos(nm, 10, 334);
        lv_obj_set_size(nm, card_w - 20, 28);
    }

    /* Section 2: Compás Themes ("Compás 主题") */
    const int y_compas_hdr = y_builtin + card_h + 26;
    lv_obj_t * sec_compas = lv_label_create(sc);
    lv_label_set_text(sec_compas, "Compás 主题");
    set_font(sec_compas, g_font_24 ? g_font_24 : g_font_18);
    lv_obj_set_style_text_color(sec_compas, lv_color_hex(LIGHT_INK), 0);
    lv_obj_set_pos(sec_compas, 28, y_compas_hdr);

    lv_obj_t * ccnt = lv_label_create(sc);
    char cbuf[32];
    snprintf(cbuf, sizeof(cbuf), "%d 套", count);
    lv_label_set_text(ccnt, cbuf);
    set_font(ccnt, g_font_14);
    lv_obj_set_style_text_color(ccnt, lv_color_hex(LIGHT_MUTED), 0);
    lv_obj_set_style_text_align(ccnt, LV_TEXT_ALIGN_RIGHT, 0);
    lv_obj_set_pos(ccnt, 352, y_compas_hdr + 6);
    lv_obj_set_width(ccnt, 100);

    const int y_compas = y_compas_hdr + 42;
    for (int i = 0; i < count; i++) {
        const char * path = shelf_wps_xml_layout_path(i);
        const char * title_s = shelf_wps_xml_layout_title(i);
        const char * prev_path = shelf_wps_xml_layout_preview(i);
        bool on = xml_active && strcmp(selpath, path) == 0;

        int col = i % 2;
        int row = i / 2;
        int cx = col == 0 ? 22 : 248;
        int cy = y_compas + row * row_pitch;

        lv_obj_t * card = ui_obj(sc, cx, cy, card_w, card_h);
        lv_obj_add_flag(card, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_clear_flag(card, LV_OBJ_FLAG_GESTURE_BUBBLE);
        lv_obj_set_style_bg_color(card, lv_color_hex(on ? LIGHT_SELECTED : 0xFAF9FC), 0);
        lv_obj_set_style_bg_opa(card, LV_OPA_COVER, 0);
        lv_obj_set_style_radius(card, 24, 0);
        lv_obj_set_style_border_width(card, on ? 3 : 1, 0);
        lv_obj_set_style_border_color(card, lv_color_hex(on ? LIGHT_PRIMARY : 0xECE7F4), 0);
        lv_obj_set_style_border_opa(card, LV_OPA_COVER, 0);
        lv_obj_add_event_cb(card, wps_xml_select_cb, LV_EVENT_SHORT_CLICKED,
                            (void *) (intptr_t) i);
        g_wps_xml_rows[i] = card;

        /* Portrait preview window */
        lv_obj_t * frame = ui_obj(card, 12, 12, prev_w, prev_h);
        lv_obj_clear_flag(frame, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_set_style_bg_color(frame, lv_color_hex(0x211936), 0);
        lv_obj_set_style_bg_grad_color(frame, lv_color_hex(0x0E0B18), 0);
        lv_obj_set_style_bg_grad_dir(frame, LV_GRAD_DIR_VER, 0);
        lv_obj_set_style_bg_opa(frame, LV_OPA_COVER, 0);
        lv_obj_set_style_radius(frame, 18, 0);
        lv_obj_set_style_clip_corner(frame, true, 0);

        bool loaded = false;
        if (prev_path && prev_path[0]) {
            uint16_t * px = NULL;
            int pw = 0, ph = 0;
            if (shelf_image_decode_fit(prev_path, prev_w, prev_h, &px, &pw, &ph) && px) {
                g_wps_prev_px[i] = px;
                memset(&g_wps_prev_dsc[i], 0, sizeof(g_wps_prev_dsc[i]));
                g_wps_prev_dsc[i].header.magic = LV_IMAGE_HEADER_MAGIC;
                g_wps_prev_dsc[i].header.cf = LV_COLOR_FORMAT_RGB565;
                g_wps_prev_dsc[i].header.w = (uint32_t) pw;
                g_wps_prev_dsc[i].header.h = (uint32_t) ph;
                g_wps_prev_dsc[i].header.stride = (uint32_t) pw * 2;
                g_wps_prev_dsc[i].data_size = (uint32_t) pw * (uint32_t) ph * 2;
                g_wps_prev_dsc[i].data = (const uint8_t *) px;

                lv_obj_t * im = lv_image_create(frame);
                lv_image_set_src(im, &g_wps_prev_dsc[i]);
                lv_obj_set_pos(im, 0, 0);
                lv_obj_set_size(im, prev_w, prev_h);
                lv_image_set_inner_align(im, LV_IMAGE_ALIGN_COVER);
                lv_obj_clear_flag(im, LV_OBJ_FLAG_CLICKABLE);
                loaded = true;
            }
        }
        if (!loaded) {
            lv_obj_t * art = ui_obj(frame, (prev_w - 104) / 2, 42, 104, 104);
            lv_obj_clear_flag(art, LV_OBJ_FLAG_CLICKABLE);
            lv_obj_set_style_bg_color(art, lv_color_hex(0x3A2E5C), 0);
            lv_obj_set_style_bg_opa(art, LV_OPA_COVER, 0);
            lv_obj_set_style_radius(art, 18, 0);
            lv_obj_t * ic = shelf_icon_create(art, "music_note", 32, 32, 40);
            lv_obj_set_style_image_recolor(ic, lv_color_hex(0xCFC3EC), 0);
            lv_obj_set_style_image_recolor_opa(ic, LV_OPA_COVER, 0);

            lv_obj_t * l1 = ui_obj(frame, 36, 170, 114, 10);
            lv_obj_clear_flag(l1, LV_OBJ_FLAG_CLICKABLE);
            lv_obj_set_style_bg_color(l1, lv_color_white(), 0);
            lv_obj_set_style_bg_opa(l1, 150, 0);
            lv_obj_set_style_radius(l1, 5, 0);

            lv_obj_t * l2 = ui_obj(frame, 58, 190, 70, 7);
            lv_obj_clear_flag(l2, LV_OBJ_FLAG_CLICKABLE);
            lv_obj_set_style_bg_color(l2, lv_color_white(), 0);
            lv_obj_set_style_bg_opa(l2, 80, 0);
            lv_obj_set_style_radius(l2, 4, 0);

            lv_obj_t * bar = ui_obj(frame, 24, 218, 138, 4);
            lv_obj_clear_flag(bar, LV_OBJ_FLAG_CLICKABLE);
            lv_obj_set_style_bg_color(bar, lv_color_white(), 0);
            lv_obj_set_style_bg_opa(bar, 75, 0);
            lv_obj_set_style_radius(bar, 2, 0);

            lv_obj_t * play = ui_obj(frame, (prev_w - 38) / 2, 236, 38, 38);
            lv_obj_clear_flag(play, LV_OBJ_FLAG_CLICKABLE);
            lv_obj_set_style_bg_color(play, lv_color_white(), 0);
            lv_obj_set_style_bg_opa(play, 225, 0);
            lv_obj_set_style_radius(play, 19, 0);
            lv_obj_t * pic = shelf_icon_create(play, "play_arrow_fill", 9, 9, 20);
            lv_obj_set_style_image_recolor(pic, lv_color_hex(0x211936), 0);
            lv_obj_set_style_image_recolor_opa(pic, LV_OPA_COVER, 0);

            lv_obj_t * np = lv_label_create(frame);
            lv_label_set_text(np, "无预览图");
            set_font(np, g_font_12);
            lv_obj_set_style_text_color(np, lv_color_hex(0xB8B0CC), 0);
            lv_obj_set_style_text_align(np, LV_TEXT_ALIGN_CENTER, 0);
            lv_obj_set_pos(np, 0, 284);
            lv_obj_set_width(np, prev_w);
        }

        lv_obj_t * badge = ui_obj(card, card_w - 78, 18, 60, 26);
        lv_obj_clear_flag(badge, LV_OBJ_FLAG_CLICKABLE);
        light_surface(badge, LIGHT_PRIMARY, 13);
        lv_obj_t * bl = lv_label_create(badge);
        lv_label_set_text(bl, "使用中");
        set_font(bl, g_font_12);
        lv_obj_set_style_text_color(bl, lv_color_white(), 0);
        lv_obj_center(bl);
        if (!on) lv_obj_add_flag(badge, LV_OBJ_FLAG_HIDDEN);
        g_wps_xml_marks[i] = badge;

        lv_obj_t * nm = lv_label_create(card);
        lv_label_set_text(nm, title_s && title_s[0] ? title_s : "Compás");
        set_font(nm, g_font_18 ? g_font_18 : g_font_14);
        lv_label_set_long_mode(nm, LV_LABEL_LONG_MODE_DOTS);
        lv_obj_set_style_text_color(nm, lv_color_hex(LIGHT_INK), 0);
        lv_obj_set_style_text_align(nm, LV_TEXT_ALIGN_CENTER, 0);
        lv_obj_set_pos(nm, 10, 334);
        lv_obj_set_size(nm, card_w - 20, 28);
    }

    int y_note = y_compas;
    if (count == 0) {
        lv_obj_t * empty_c = ui_obj(sc, 22, y_compas, 436, 74);
        light_surface(empty_c, 0xFAF9FC, 24);
        lv_obj_t * el = lv_label_create(empty_c);
        lv_label_set_text(el, "暂未检测到 Compás 主题");
        set_font(el, g_font_18 ? g_font_18 : g_font_14);
        lv_obj_set_style_text_color(el, lv_color_hex(LIGHT_MUTED), 0);
        lv_obj_center(el);
        y_note = y_compas + 92;
    } else {
        int compas_rows = (count + 1) / 2;
        y_note = y_compas + compas_rows * row_pitch + 4;
    }

    lv_obj_t * note = lv_label_create(sc);
    lv_label_set_text(note,
        "系统可通过内置的 Compás 主题解释器兼容 Compás 的 XML 主题。"
        "Compás 的主题一般存放在根目录的 Themes 文件夹，系统可自动读取。"
        "实际显示效果可能与官方效果存在差异。");
    set_font(note, g_font_14);
    lv_label_set_long_mode(note, LV_LABEL_LONG_MODE_WRAP);
    lv_obj_set_style_text_color(note, lv_color_hex(LIGHT_MUTED), 0);
    lv_obj_set_style_text_opa(note, 195, 0);
    lv_obj_set_pos(note, 28, y_note);
    lv_obj_set_width(note, 424);

    ui_obj(sc, 0, y_note + 104, 1, 48);
}

/* ---------------- Data Persistence ("数据持久化") ---------------- */

static void persist_open_app_cb(lv_event_t * e)
{
    lv_event_stop_bubbling(e);
    g_persist_app_idx = (int) (intptr_t) lv_event_get_user_data(e);
    nav_push(PAGE_PERSIST);
    request_page(PAGE_PERSIST_APP);
}

static void persist_open_item_cb(lv_event_t * e)
{
    lv_event_stop_bubbling(e);
    g_persist_item_idx = (int) (intptr_t) lv_event_get_user_data(e);
    nav_push(PAGE_PERSIST_APP);
    request_page(PAGE_PERSIST_ITEM);
}

static void persist_item_refresh(bool animate)
{
    const shelf_persist_app_t * app = shelf_persist_app_get(g_persist_app_idx);
    if (!app || g_persist_item_idx < 0 || g_persist_item_idx >= app->item_count) return;
    const shelf_persist_item_t * it = &app->items[g_persist_item_idx];

    bool on = it->get_enabled ? it->get_enabled() : true;
    m3_switch_set(g_persist_sw_track, g_persist_sw_knob, on);
    if (g_persist_limit_panel)
        m3_expand_animate(g_persist_limit_panel, on, 118, animate);

    if (it->get_limit && g_persist_limit_val) {
        int val = it->get_limit();
        char vbuf[32];
        snprintf(vbuf, sizeof(vbuf), "%d %s", val, it->limit_unit ? it->limit_unit : "条");
        lv_label_set_text(g_persist_limit_val, vbuf);
        if (g_persist_limit_slider && lv_slider_get_value(g_persist_limit_slider) != val)
            lv_slider_set_value(g_persist_limit_slider, val, LV_ANIM_OFF);
    }

    if (it->get_stats && g_persist_stats_lbl) {
        int cnt = 0;
        uint64_t bytes = 0;
        it->get_stats(&cnt, &bytes);
        char sbuf[64];
        if (cnt <= 0) {
            snprintf(sbuf, sizeof(sbuf), "当前暂无缓存");
        } else if (bytes >= 1024ull * 1024ull) {
            snprintf(sbuf, sizeof(sbuf), "已缓存 %d %s · %.1f MB",
                     cnt, it->limit_unit ? it->limit_unit : "条",
                     (double) bytes / (1024.0 * 1024.0));
        } else {
            snprintf(sbuf, sizeof(sbuf), "已缓存 %d %s · %.1f KB",
                     cnt, it->limit_unit ? it->limit_unit : "条",
                     (double) bytes / 1024.0);
        }
        lv_label_set_text(g_persist_stats_lbl, sbuf);
    }
}

static void persist_toggle_cb(lv_event_t * e)
{
    lv_event_stop_bubbling(e);
    const shelf_persist_app_t * app = shelf_persist_app_get(g_persist_app_idx);
    if (!app || g_persist_item_idx < 0 || g_persist_item_idx >= app->item_count) return;
    const shelf_persist_item_t * it = &app->items[g_persist_item_idx];
    if (it->get_enabled && it->set_enabled)
        it->set_enabled(!it->get_enabled());
    persist_item_refresh(true);
}

static void persist_slider_cb(lv_event_t * e)
{
    const shelf_persist_app_t * app = shelf_persist_app_get(g_persist_app_idx);
    if (!app || g_persist_item_idx < 0 || g_persist_item_idx >= app->item_count) return;
    const shelf_persist_item_t * it = &app->items[g_persist_item_idx];
    lv_obj_t * sl = lv_event_get_target(e);
    int v = (int) lv_slider_get_value(sl);
    int step = it->limit_step > 0 ? it->limit_step : 1;
    v = ((v + step / 2) / step) * step;
    if (v < it->limit_min) v = it->limit_min;
    if (v > it->limit_max) v = it->limit_max;
    if (it->set_limit) it->set_limit(v);
    persist_item_refresh(false);
}

static void persist_clear_cb(lv_event_t * e)
{
    lv_event_stop_bubbling(e);
    const shelf_persist_app_t * app = shelf_persist_app_get(g_persist_app_idx);
    if (!app || g_persist_item_idx < 0 || g_persist_item_idx >= app->item_count) return;
    const shelf_persist_item_t * it = &app->items[g_persist_item_idx];
    if (it->clear_cache) it->clear_cache();
    persist_item_refresh(false);
}

static void build_persist_page(void)
{
    lv_obj_t * sc = build_db_scroll_page("数据持久化");
    int n = shelf_persist_app_count();
    if (n <= 0) {
        lv_obj_t * empty_c = ui_obj(sc, 22, 227, 436, 84);
        light_surface(empty_c, 0xFAF9FC, 24);
        lv_obj_t * el = lv_label_create(empty_c);
        lv_label_set_text(el, "暂无已注册的应用缓存项");
        set_font(el, g_font_18 ? g_font_18 : g_font_14);
        lv_obj_set_style_text_color(el, lv_color_hex(LIGHT_MUTED), 0);
        lv_obj_center(el);
        return;
    }

    const char * cur_pack = shelf_ui_icon_pack();
    lv_obj_t * blk = build_main_block(sc, 227, n);
    for (int i = 0; i < n; i++) {
        const shelf_persist_app_t * app = shelf_persist_app_get(i);
        if (!app) continue;
        int y = i * 84;
        lv_obj_t * row = ui_obj(blk, 0, y, 436, 84);
        lv_obj_add_flag(row, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_clear_flag(row, LV_OBJ_FLAG_GESTURE_BUBBLE);
        lv_obj_set_style_bg_color(row, lv_color_hex(LIGHT_PRIMARY), LV_PART_MAIN | LV_STATE_PRESSED);
        lv_obj_set_style_bg_opa(row, 18, LV_PART_MAIN | LV_STATE_PRESSED);
        lv_obj_add_event_cb(row, persist_open_app_cb, LV_EVENT_SHORT_CLICKED,
                            (void *) (intptr_t) i);

        /* Current icon pack app icon cropped cleanly into a 48x48 circle */
        lv_obj_t * ic_wrap = ui_obj(row, 18, 18, 48, 48);
        lv_obj_clear_flag(ic_wrap, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_set_style_radius(ic_wrap, 24, 0);
        lv_obj_set_style_clip_corner(ic_wrap, true, 0);
        lv_obj_set_style_bg_color(ic_wrap, lv_color_hex(LIGHT_SURFACE), 0);
        lv_obj_set_style_bg_opa(ic_wrap, LV_OPA_COVER, 0);

        char rel[160], full[640], src[656];
        snprintf(rel, sizeof(rel), "/icon_packs/%s/%s.png",
                 cur_pack[0] ? cur_pack : "m3_tonal", app->app_id);
        shelf_path(full, sizeof(full), rel);
        if (access(full, R_OK) == 0) {
            snprintf(src, sizeof(src), "S:%s", full);
            lv_obj_t * im = lv_image_create(ic_wrap);
            lv_image_set_src(im, src);
            lv_obj_set_pos(im, 0, 0);
            lv_obj_set_size(im, 48, 48);
            lv_image_set_inner_align(im, LV_IMAGE_ALIGN_COVER);
            lv_obj_clear_flag(im, LV_OBJ_FLAG_CLICKABLE);
        } else {
            lv_obj_t * fb = shelf_icon_create(ic_wrap,
                app->icon_fallback ? app->icon_fallback : "folder", 12, 12, 24);
            lv_obj_set_style_image_recolor(fb, lv_color_hex(LIGHT_PRIMARY), 0);
            lv_obj_set_style_image_recolor_opa(fb, LV_OPA_COVER, 0);
        }

        lv_obj_t * t = lv_label_create(row);
        lv_label_set_text(t, app->app_name ? app->app_name : app->app_id);
        set_font(t, g_font_24 ? g_font_24 : g_font_18);
        lv_obj_set_style_text_color(t, lv_color_hex(LIGHT_INK), 0);
        lv_obj_set_pos(t, 82, 16);

        char sub[64];
        snprintf(sub, sizeof(sub), "%d 项缓存与持久化配置", app->item_count);
        lv_obj_t * s = lv_label_create(row);
        lv_label_set_text(s, sub);
        set_font(s, g_font_14 ? g_font_14 : g_font_12);
        lv_obj_set_style_text_color(s, lv_color_hex(LIGHT_MUTED), 0);
        lv_obj_set_pos(s, 82, 50);

        lv_obj_t * ch = shelf_icon_create(row, "chevron_right", 394, 30, 24);
        lv_obj_set_style_image_recolor(ch, lv_color_hex(LIGHT_MUTED), 0);
        lv_obj_set_style_image_recolor_opa(ch, LV_OPA_COVER, 0);

        if (i + 1 < n) {
            lv_obj_t * sep = ui_obj(row, 82, 83, 336, 1);
            lv_obj_set_style_bg_color(sep, lv_color_hex(0xECE7F4), 0);
            lv_obj_set_style_bg_opa(sep, LV_OPA_COVER, 0);
        }
    }

    lv_obj_t * foot = lv_label_create(sc);
    lv_label_set_text(foot, "已安装的应用可在此统一注册并管理离线缓存、数据上限与清理。");
    set_font(foot, g_font_14);
    lv_label_set_long_mode(foot, LV_LABEL_LONG_MODE_WRAP);
    lv_obj_set_style_text_color(foot, lv_color_hex(LIGHT_MUTED), 0);
    lv_obj_set_style_text_opa(foot, 195, 0);
    lv_obj_set_pos(foot, 28, 227 + n * 84 + 14);
    lv_obj_set_width(foot, 424);
}

static void build_persist_app_page(void)
{
    const shelf_persist_app_t * app = shelf_persist_app_get(g_persist_app_idx);
    if (!app) {
        build_persist_page();
        return;
    }
    lv_obj_t * sc = build_db_scroll_page(app->app_name ? app->app_name : app->app_id);
    if (app->item_count <= 0) return;

    lv_obj_t * blk = build_main_block(sc, 227, app->item_count);
    for (int i = 0; i < app->item_count; i++) {
        const shelf_persist_item_t * it = &app->items[i];
        int y = i * 84;
        lv_obj_t * row = ui_obj(blk, 0, y, 436, 84);
        lv_obj_add_flag(row, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_clear_flag(row, LV_OBJ_FLAG_GESTURE_BUBBLE);
        lv_obj_set_style_bg_color(row, lv_color_hex(LIGHT_PRIMARY), LV_PART_MAIN | LV_STATE_PRESSED);
        lv_obj_set_style_bg_opa(row, 18, LV_PART_MAIN | LV_STATE_PRESSED);
        lv_obj_add_event_cb(row, persist_open_item_cb, LV_EVENT_SHORT_CLICKED,
                            (void *) (intptr_t) i);

        lv_obj_t * t = lv_label_create(row);
        lv_label_set_text(t, it->title ? it->title : it->id);
        set_font(t, g_font_24 ? g_font_24 : g_font_18);
        lv_obj_set_style_text_color(t, lv_color_hex(LIGHT_INK), 0);
        lv_obj_set_pos(t, 22, 16);

        bool on = it->get_enabled ? it->get_enabled() : true;
        int lim = it->get_limit ? it->get_limit() : 0;
        char sub[64];
        if (!on) snprintf(sub, sizeof(sub), "已关闭");
        else if (lim > 0) snprintf(sub, sizeof(sub), "已开启 · 上限 %d %s",
                                   lim, it->limit_unit ? it->limit_unit : "条");
        else snprintf(sub, sizeof(sub), "已开启");
        lv_obj_t * s = lv_label_create(row);
        lv_label_set_text(s, sub);
        set_font(s, g_font_14 ? g_font_14 : g_font_12);
        lv_obj_set_style_text_color(s, lv_color_hex(on ? LIGHT_PRIMARY : LIGHT_MUTED), 0);
        lv_obj_set_pos(s, 22, 50);

        lv_obj_t * ch = shelf_icon_create(row, "chevron_right", 394, 30, 24);
        lv_obj_set_style_image_recolor(ch, lv_color_hex(LIGHT_MUTED), 0);
        lv_obj_set_style_image_recolor_opa(ch, LV_OPA_COVER, 0);

        if (i + 1 < app->item_count) {
            lv_obj_t * sep = ui_obj(row, 22, 83, 396, 1);
            lv_obj_set_style_bg_color(sep, lv_color_hex(0xECE7F4), 0);
            lv_obj_set_style_bg_opa(sep, LV_OPA_COVER, 0);
        }
    }
}

static void build_persist_item_page(void)
{
    const shelf_persist_app_t * app = shelf_persist_app_get(g_persist_app_idx);
    if (!app || g_persist_item_idx < 0 || g_persist_item_idx >= app->item_count) {
        build_persist_page();
        return;
    }
    const shelf_persist_item_t * it = &app->items[g_persist_item_idx];
    lv_obj_t * sc = build_db_scroll_page(it->title ? it->title : it->id);

    lv_obj_t * col = lv_obj_create(sc);
    lv_obj_remove_style_all(col);
    lv_obj_set_pos(col, 22, 227);
    lv_obj_set_size(col, 436, LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(col, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(col, 12, 0);
    lv_obj_set_style_pad_bottom(col, 64, 0);
    lv_obj_clear_flag(col, LV_OBJ_FLAG_CLICKABLE);

    /* Master toggle card */
    lv_obj_t * swc = lv_obj_create(col);
    lv_obj_remove_style_all(swc);
    lv_obj_set_size(swc, 436, 74);
    light_surface(swc, 0xFAF9FC, 24);
    lv_obj_add_flag(swc, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(swc, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_add_event_cb(swc, persist_toggle_cb, LV_EVENT_SHORT_CLICKED, NULL);
    lv_obj_t * swt = lv_label_create(swc);
    lv_label_set_text(swt, it->toggle_title ? it->toggle_title : "开启缓存");
    set_font(swt, g_font_24 ? g_font_24 : g_font_18);
    lv_obj_set_style_text_color(swt, lv_color_hex(LIGHT_INK), 0);
    lv_obj_set_pos(swt, 22, 21);
    m3_switch_create(swc, 362, 21, &g_persist_sw_track, &g_persist_sw_knob);

    /* Expandable limit slider card */
    if (it->get_limit && it->set_limit && it->limit_max > it->limit_min) {
        g_persist_limit_panel = lv_obj_create(col);
        lv_obj_remove_style_all(g_persist_limit_panel);
        lv_obj_set_size(g_persist_limit_panel, 436, 118);
        light_surface(g_persist_limit_panel, 0xFAF9FC, 24);
        lv_obj_set_style_clip_corner(g_persist_limit_panel, true, 0);
        lv_obj_clear_flag(g_persist_limit_panel, LV_OBJ_FLAG_SCROLLABLE);

        lv_obj_t * ll = lv_label_create(g_persist_limit_panel);
        lv_label_set_text(ll, it->limit_title ? it->limit_title : "缓存条目数");
        set_font(ll, g_font_24 ? g_font_24 : g_font_18);
        lv_obj_set_style_text_color(ll, lv_color_hex(LIGHT_INK), 0);
        lv_obj_set_pos(ll, 22, 16);

        g_persist_limit_val = lv_label_create(g_persist_limit_panel);
        set_font(g_persist_limit_val, g_font_18 ? g_font_18 : g_font_14);
        lv_obj_set_style_text_color(g_persist_limit_val, lv_color_hex(LIGHT_PRIMARY), 0);
        lv_obj_set_style_text_align(g_persist_limit_val, LV_TEXT_ALIGN_RIGHT, 0);
        lv_obj_set_pos(g_persist_limit_val, 294, 20);
        lv_obj_set_width(g_persist_limit_val, 120);

        g_persist_limit_slider = lv_slider_create(g_persist_limit_panel);
        lv_obj_remove_style_all(g_persist_limit_slider);
        lv_obj_set_pos(g_persist_limit_slider, 22, 64);
        lv_obj_set_size(g_persist_limit_slider, 392, 30);
        lv_slider_set_range(g_persist_limit_slider, it->limit_min, it->limit_max);
        lv_slider_set_value(g_persist_limit_slider, it->get_limit(), LV_ANIM_OFF);
        lv_obj_set_style_bg_color(g_persist_limit_slider, lv_color_hex(LIGHT_PRIMARY), LV_PART_MAIN);
        lv_obj_set_style_bg_opa(g_persist_limit_slider, 24, LV_PART_MAIN);
        lv_obj_set_style_radius(g_persist_limit_slider, 15, LV_PART_MAIN);
        lv_obj_set_style_bg_color(g_persist_limit_slider, lv_color_hex(LIGHT_PRIMARY), LV_PART_INDICATOR);
        lv_obj_set_style_bg_opa(g_persist_limit_slider, LV_OPA_COVER, LV_PART_INDICATOR);
        lv_obj_set_style_radius(g_persist_limit_slider, 15, LV_PART_INDICATOR);
        lv_obj_set_style_bg_color(g_persist_limit_slider, lv_color_hex(LIGHT_PRIMARY), LV_PART_KNOB);
        lv_obj_set_style_bg_opa(g_persist_limit_slider, LV_OPA_COVER, LV_PART_KNOB);
        lv_obj_set_style_radius(g_persist_limit_slider, 15, LV_PART_KNOB);
        lv_obj_clear_flag(g_persist_limit_slider, LV_OBJ_FLAG_GESTURE_BUBBLE);
        lv_obj_add_event_cb(g_persist_limit_slider, persist_slider_cb, LV_EVENT_VALUE_CHANGED, NULL);
    }

    /* Translucent note below controls */
    if (it->note && it->note[0]) {
        lv_obj_t * nt = lv_label_create(col);
        lv_label_set_text(nt, it->note);
        set_font(nt, g_font_14);
        lv_label_set_long_mode(nt, LV_LABEL_LONG_MODE_WRAP);
        lv_obj_set_style_text_color(nt, lv_color_hex(LIGHT_MUTED), 0);
        lv_obj_set_style_text_opa(nt, 195, 0);
        lv_obj_set_width(nt, 424);
        lv_obj_set_style_pad_left(nt, 6, 0);
        lv_obj_set_style_pad_bottom(nt, 6, 0);
    }

    /* Stats & Clear cache card */
    if (it->get_stats || it->clear_cache) {
        lv_obj_t * stc = lv_obj_create(col);
        lv_obj_remove_style_all(stc);
        lv_obj_set_size(stc, 436, 78);
        light_surface(stc, 0xFAF9FC, 24);
        lv_obj_clear_flag(stc, LV_OBJ_FLAG_SCROLLABLE);

        lv_obj_t * stt = lv_label_create(stc);
        lv_label_set_text(stt, "缓存占用");
        set_font(stt, g_font_18 ? g_font_18 : g_font_14);
        lv_obj_set_style_text_color(stt, lv_color_hex(LIGHT_INK), 0);
        lv_obj_set_pos(stt, 22, 14);

        g_persist_stats_lbl = lv_label_create(stc);
        lv_label_set_text(g_persist_stats_lbl, "当前暂无缓存");
        set_font(g_persist_stats_lbl, g_font_14 ? g_font_14 : g_font_12);
        lv_obj_set_style_text_color(g_persist_stats_lbl, lv_color_hex(LIGHT_MUTED), 0);
        lv_obj_set_pos(g_persist_stats_lbl, 22, 44);

        if (it->clear_cache) {
            lv_obj_t * clr = ui_obj(stc, 310, 20, 106, 38);
            light_surface(clr, LIGHT_SURFACE, 19);
            lv_obj_add_flag(clr, LV_OBJ_FLAG_CLICKABLE);
            lv_obj_clear_flag(clr, LV_OBJ_FLAG_GESTURE_BUBBLE);
            lv_obj_set_style_bg_color(clr, lv_color_hex(LIGHT_SELECTED), LV_PART_MAIN | LV_STATE_PRESSED);
            lv_obj_add_event_cb(clr, persist_clear_cb, LV_EVENT_SHORT_CLICKED, NULL);
            lv_obj_t * cl = lv_label_create(clr);
            lv_label_set_text(cl, "清空缓存");
            set_font(cl, g_font_14);
            lv_obj_set_style_text_color(cl, lv_color_hex(LIGHT_PRIMARY), 0);
            lv_obj_center(cl);
        }
    }

    persist_item_refresh(false);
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
    lv_obj_t * sc = build_db_scroll_page("按键设置");

    static const char * const key_titles[SHELF_KEY_COUNT] = {
        "电源键", "播放键", "下一曲键", "音量 +", "音量 -"
    };
    static const char * const gesture_names[3] = {"单击", "双击", "长按"};
    int y = 218;
    for (int key = 0; key < SHELF_KEY_COUNT; key++) {
        lv_obj_t * heading = lv_label_create(sc);
        lv_label_set_text(heading, key_titles[key]);
        set_font(heading, g_font_24 ? g_font_24 : g_font_18);
        lv_obj_set_style_text_color(heading, lv_color_hex(LIGHT_INK), 0);
        lv_obj_set_pos(heading, 28, y);
        y += 42;

        for (int gesture = 0; gesture < 3; gesture++) {
            int code = key * 3 + gesture;
            lv_obj_t * row = ui_obj(sc, 22, y, 436, 58);
            lv_obj_add_flag(row, LV_OBJ_FLAG_CLICKABLE);
            lv_obj_clear_flag(row, LV_OBJ_FLAG_GESTURE_BUBBLE);
            lv_obj_set_style_bg_color(row, lv_color_hex(0xFAF9FC), 0);
            lv_obj_set_style_bg_opa(row, LV_OPA_COVER, 0);
            lv_obj_set_style_radius(row, 20, 0);
            lv_obj_add_event_cb(row, key_binding_cb, LV_EVENT_SHORT_CLICKED,
                                (void *) (intptr_t) code);
            g_key_rows[key][gesture] = row;

            lv_obj_t * gl = lv_label_create(row);
            lv_label_set_text(gl, gesture_names[gesture]);
            set_font(gl, g_font_18 ? g_font_18 : g_font_14);
            lv_obj_set_style_text_color(gl, lv_color_hex(LIGHT_INK), 0);
            lv_obj_set_pos(gl, 20, 17);

            lv_obj_t * act = lv_label_create(row);
            set_font(act, g_font_14);
            lv_obj_set_style_text_color(act, lv_color_hex(LIGHT_PRIMARY), 0);
            lv_obj_set_style_text_align(act, LV_TEXT_ALIGN_RIGHT, 0);
            lv_obj_set_pos(act, 190, 19);
            lv_obj_set_size(act, 224, 22);
            g_key_action_labels[key][gesture] = act;
            key_binding_refresh_row(key, gesture);
            y += 66;
        }
        y += 12;
    }
    lv_obj_t * spacer = ui_obj(sc, 0, y, 1, 48);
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
    lv_obj_set_style_radius(card, 24, 0);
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
    lv_obj_set_size(g_wifi_modal_input, 384, 48);
    lv_textarea_set_one_line(g_wifi_modal_input, true);
    lv_textarea_set_placeholder_text(g_wifi_modal_input, "WiFi 密码（开放网络留空）");
    lv_textarea_set_password_mode(g_wifi_modal_input, false);
    lv_textarea_set_max_length(g_wifi_modal_input, 64);
    set_font(g_wifi_modal_input, g_font_14);
    light_input(g_wifi_modal_input, 14);
    lv_obj_set_style_pad_hor(g_wifi_modal_input, 14, 0);
    lv_obj_set_style_pad_ver(g_wifi_modal_input, 12, 0);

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
    if (st.busy || g_wifi_pending) return;
    g_wifi_pending = true;
    g_wifi_pending_target = !st.enabled;
    g_wifi_pending_ms = lv_tick_get();
    shelf_wifi_set_enabled(g_wifi_pending_target);
    wifi_refresh_ui(false);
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

static int g_wifi_detail_ap_idx = -1;

static void wifi_detail_auto_cb(lv_event_t * e)
{
    lv_event_stop_bubbling(e);
    g_wifi_auto_reconnect = !g_wifi_auto_reconnect;
    m3_switch_set(g_wifi_auto_track, g_wifi_auto_knob, g_wifi_auto_reconnect);
}

static void wifi_detail_action_cb(lv_event_t * e)
{
    lv_event_stop_bubbling(e);
    int idx = g_wifi_detail_ap_idx;
    wifi_close_modal();
    if (idx < 0 || idx >= g_wifi_ui.ap_count) return;
    const shelf_wifi_ap_t * ap = &g_wifi_ui.aps[idx];
    bool cur = g_wifi_ui.associated && strcmp(g_wifi_ui.ssid, ap->ssid) == 0;
    if (cur) {
        shelf_wifi_disconnect();
    } else if (ap->saved && ap->saved_id >= 0) {
        shelf_wifi_connect_saved(ap->saved_id);
    } else if (ap->secured) {
        wifi_open_modal(ap->ssid);
    } else {
        shelf_wifi_connect(ap->ssid, NULL);
    }
}

static void wifi_detail_forget_cb(lv_event_t * e)
{
    lv_event_stop_bubbling(e);
    wifi_close_modal();
    shelf_wifi_forget_current();
}

static void wifi_open_detail_modal(int ap_idx)
{
    if (ap_idx < 0 || ap_idx >= g_wifi_ui.ap_count) return;
    wifi_close_modal();
    g_wifi_detail_ap_idx = ap_idx;
    const shelf_wifi_ap_t * ap = &g_wifi_ui.aps[ap_idx];
    bool cur = g_wifi_ui.associated && strcmp(g_wifi_ui.ssid, ap->ssid) == 0;

    g_wifi_modal = ui_obj(g_root, 0, 0, SHELF_W, SHELF_H);
    lv_obj_add_flag(g_wifi_modal, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_bg_color(g_wifi_modal, lv_color_hex(0x000000), 0);
    lv_obj_set_style_bg_opa(g_wifi_modal, 150, 0);
    lv_obj_add_event_cb(g_wifi_modal, wifi_modal_cancel_cb, LV_EVENT_SHORT_CLICKED, NULL);

    lv_obj_t * card = ui_obj(g_wifi_modal, 28, 220, 424, 284);
    lv_obj_add_flag(card, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(card, LV_OBJ_FLAG_GESTURE_BUBBLE);
    light_surface(card, 0xFAF9FC, 28);
    lv_obj_add_event_cb(card, wifi_modal_card_cb, LV_EVENT_SHORT_CLICKED, NULL);

    lv_obj_t * title = lv_label_create(card);
    lv_label_set_text(title, ap->ssid);
    set_font(title, g_font_24 ? g_font_24 : g_font_18);
    lv_label_set_long_mode(title, LV_LABEL_LONG_MODE_DOTS);
    lv_obj_set_style_text_color(title, lv_color_hex(LIGHT_INK), 0);
    lv_obj_set_pos(title, 24, 22);
    lv_obj_set_size(title, 376, 30);

    char info[128];
    if (cur && g_wifi_ui.ip[0])
        snprintf(info, sizeof(info), "已连接 · %s · IP %s",
                 ap->secured ? "WPA/WPA2" : "开放网络", g_wifi_ui.ip);
    else
        snprintf(info, sizeof(info), "%s · %s%s",
                 cur ? "已连接" : "已保存",
                 ap->secured ? "加密网络" : "开放网络",
                 ap->signal >= 3 ? " · 信号强" : " · 信号一般");
    lv_obj_t * sub = lv_label_create(card);
    lv_label_set_text(sub, info);
    set_font(sub, g_font_14);
    lv_label_set_long_mode(sub, LV_LABEL_LONG_MODE_DOTS);
    lv_obj_set_style_text_color(sub, lv_color_hex(cur ? LIGHT_PRIMARY : LIGHT_MUTED), 0);
    lv_obj_set_pos(sub, 24, 58);
    lv_obj_set_size(sub, 376, 22);

    /* Auto-reconnect switch row */
    lv_obj_t * arow = ui_obj(card, 16, 98, 392, 64);
    light_surface(arow, LIGHT_SURFACE, 20);
    lv_obj_add_flag(arow, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(arow, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_add_event_cb(arow, wifi_detail_auto_cb, LV_EVENT_SHORT_CLICKED, NULL);
    lv_obj_t * al = lv_label_create(arow);
    lv_label_set_text(al, "自动回连");
    set_font(al, g_font_18 ? g_font_18 : g_font_14);
    lv_obj_set_style_text_color(al, lv_color_hex(LIGHT_INK), 0);
    lv_obj_set_pos(al, 20, 20);
    m3_switch_create(arow, 322, 16, &g_wifi_auto_track, &g_wifi_auto_knob);
    m3_switch_set(g_wifi_auto_track, g_wifi_auto_knob, g_wifi_auto_reconnect);

    /* Action buttons: Connect/Disconnect + Forget */
    lv_obj_t * act = ui_obj(card, 16, 178, 190, 48);
    light_surface(act, LIGHT_PRIMARY, 24);
    lv_obj_add_flag(act, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(act, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_add_event_cb(act, wifi_detail_action_cb, LV_EVENT_SHORT_CLICKED, NULL);
    lv_obj_t * actl = lv_label_create(act);
    lv_label_set_text(actl, cur ? "断开连接" : "连接");
    set_font(actl, g_font_18 ? g_font_18 : g_font_14);
    lv_obj_set_style_text_color(actl, lv_color_white(), 0);
    lv_obj_center(actl);

    lv_obj_t * fgt = ui_obj(card, 218, 178, 190, 48);
    light_surface(fgt, 0xF5E4E8, 24);
    lv_obj_add_flag(fgt, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(fgt, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_add_event_cb(fgt, wifi_detail_forget_cb, LV_EVENT_SHORT_CLICKED, NULL);
    lv_obj_t * fgtl = lv_label_create(fgt);
    lv_label_set_text(fgtl, "忘记网络");
    set_font(fgtl, g_font_18 ? g_font_18 : g_font_14);
    lv_obj_set_style_text_color(fgtl, lv_color_hex(LIGHT_ERROR), 0);
    lv_obj_center(fgtl);

    lv_obj_t * cls = ui_obj(card, 16, 234, 392, 36);
    lv_obj_add_flag(cls, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(cls, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_add_event_cb(cls, wifi_modal_cancel_cb, LV_EVENT_SHORT_CLICKED, NULL);
    lv_obj_t * clsl = lv_label_create(cls);
    lv_label_set_text(clsl, "取消");
    set_font(clsl, g_font_14);
    lv_obj_set_style_text_color(clsl, lv_color_hex(LIGHT_MUTED), 0);
    lv_obj_center(clsl);
}

static void wifi_ap_clicked_cb(lv_event_t * e)
{
    lv_event_stop_bubbling(e);
    int idx = (int) (intptr_t) lv_event_get_user_data(e);
    if (idx < 0 || idx >= g_wifi_ui.ap_count) return;
    const shelf_wifi_ap_t * ap = &g_wifi_ui.aps[idx];
    bool cur = g_wifi_ui.associated && strcmp(g_wifi_ui.ssid, ap->ssid) == 0;
    if (cur || ap->saved) {
        wifi_open_detail_modal(idx);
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
    if (!g_wifi_sw_track && !g_wifi_toggle_lbl) return;
    shelf_wifi_state_t st;
    shelf_wifi_get_state(&st);
    g_wifi_ui = st;
    uint32_t now = lv_tick_get();
    if (g_wifi_pending && !st.busy &&
        (st.enabled == g_wifi_pending_target || now - g_wifi_pending_ms > 3500))
        g_wifi_pending = false;
    bool busy = g_wifi_pending || (st.busy && !st.scanning);
    bool show_on = g_wifi_pending ? g_wifi_pending_target : st.enabled;
    m3_switch_set_state(g_wifi_sw_track, g_wifi_sw_knob, show_on, busy);
    m3_spinner_set_visible(g_wifi_spinner, busy);

    if (g_wifi_status_lbl) {
        char buf[160];
        if (st.associated) {
            if (st.ip[0])
                snprintf(buf, sizeof(buf), "已连接 %s · IP %s", st.ssid, st.ip);
            else
                snprintf(buf, sizeof(buf), "已连接 %s · 正在获取 IP…", st.ssid);
        } else if (st.scanning) {
            snprintf(buf, sizeof(buf), "正在搜索附近无线网络…");
        } else if (st.enabled) {
            snprintf(buf, sizeof(buf), "已开启 WLAN，点击网络进行连接或查看详情。");
        } else {
            snprintf(buf, sizeof(buf), "WLAN 已关闭");
        }
        lv_label_set_text(g_wifi_status_lbl, buf);
    }
    if (g_wifi_hint_lbl) {
        lv_label_set_text(g_wifi_hint_lbl, st.scanning ? "正在搜索…" : "刷新搜索");
    }

    uint32_t sig = wifi_calc_sig(&st);
    int list_h = 120;
    if (force || sig != g_wifi_sig) {
        g_wifi_sig = sig;
        if (g_wifi_list) {
            lv_obj_clean(g_wifi_list);
            int y = 0;
            int shown = 0;

            /* Section 1: Connected / Saved networks */
            bool has_saved = false;
            for (int i = 0; i < st.ap_count; i++) {
                bool cur = st.associated && strcmp(st.ssid, st.aps[i].ssid) == 0;
                if (cur || st.aps[i].saved) { has_saved = true; break; }
            }
            if (!has_saved && st.saved_count > 0) has_saved = true;

            if (has_saved) {
                lv_obj_t * sh = lv_label_create(g_wifi_list);
                lv_label_set_text(sh, "已保存网络");
                set_font(sh, g_font_14);
                lv_obj_set_style_text_color(sh, lv_color_hex(LIGHT_MUTED), 0);
                lv_obj_set_pos(sh, 8, y);
                y += 28;

                for (int i = 0; i < st.ap_count; i++) {
                    const shelf_wifi_ap_t * ap = &st.aps[i];
                    bool cur = st.associated && strcmp(st.ssid, ap->ssid) == 0;
                    if (!cur && !ap->saved) continue;
                    lv_obj_t * row = ui_obj(g_wifi_list, 0, y, 436, 72);
                    lv_obj_add_flag(row, LV_OBJ_FLAG_CLICKABLE);
                    lv_obj_clear_flag(row, LV_OBJ_FLAG_GESTURE_BUBBLE);
                    light_surface(row, 0xFAF9FC, 24);
                    lv_obj_add_event_cb(row, wifi_ap_clicked_cb, LV_EVENT_SHORT_CLICKED,
                                        (void *) (intptr_t) i);
                    lv_obj_t * ic = light_icon(row, cur ? "wifi_fill" : "wifi", 22, 24, 24);
                    if (cur) {
                        lv_obj_set_style_image_recolor(ic, lv_color_hex(LIGHT_PRIMARY), 0);
                        lv_obj_set_style_image_recolor_opa(ic, LV_OPA_COVER, 0);
                    }
                    lv_obj_t * name = lv_label_create(row);
                    lv_label_set_text(name, ap->ssid);
                    set_font(name, g_font_18 ? g_font_18 : g_font_14);
                    lv_label_set_long_mode(name, LV_LABEL_LONG_MODE_DOTS);
                    lv_obj_set_style_text_color(name, lv_color_hex(LIGHT_INK), 0);
                    lv_obj_set_pos(name, 60, 24);
                    lv_obj_set_size(name, 260, 26);

                    if (cur) {
                        lv_obj_t * act = lv_label_create(row);
                        lv_label_set_text(act, "已连接");
                        set_font(act, g_font_14);
                        lv_obj_set_style_text_color(act, lv_color_hex(LIGHT_PRIMARY), 0);
                        lv_obj_set_style_text_align(act, LV_TEXT_ALIGN_RIGHT, 0);
                        lv_obj_set_pos(act, 336, 26);
                        lv_obj_set_size(act, 78, 22);
                    }
                    y += 84;
                    shown++;
                }
                for (int s = 0; s < st.saved_count; s++) {
                    bool in_scan = false;
                    for (int i = 0; i < st.ap_count; i++)
                        if (strcmp(st.aps[i].ssid, st.saved[s].ssid) == 0) in_scan = true;
                    if (in_scan) continue;
                    lv_obj_t * row = ui_obj(g_wifi_list, 0, y, 436, 72);
                    light_surface(row, 0xFAF9FC, 24);
                    lv_obj_t * ic = light_icon(row, "wifi", 22, 24, 24);
                    lv_obj_set_style_opa(ic, 120, 0);
                    lv_obj_t * name = lv_label_create(row);
                    lv_label_set_text(name, st.saved[s].ssid);
                    set_font(name, g_font_18 ? g_font_18 : g_font_14);
                    lv_obj_set_style_text_color(name, lv_color_hex(LIGHT_MUTED), 0);
                    lv_obj_set_pos(name, 60, 24);
                    y += 84;
                    shown++;
                }
                y += 8;
            }

            /* Section 2: Available networks */
            bool has_avail = false;
            for (int i = 0; i < st.ap_count; i++) {
                bool cur = st.associated && strcmp(st.ssid, st.aps[i].ssid) == 0;
                if (!cur && !st.aps[i].saved) { has_avail = true; break; }
            }
            if (has_avail) {
                lv_obj_t * sh = lv_label_create(g_wifi_list);
                lv_label_set_text(sh, "可用网络");
                set_font(sh, g_font_14);
                lv_obj_set_style_text_color(sh, lv_color_hex(LIGHT_MUTED), 0);
                lv_obj_set_pos(sh, 8, y);
                y += 28;

                for (int i = 0; i < st.ap_count; i++) {
                    const shelf_wifi_ap_t * ap = &st.aps[i];
                    bool cur = st.associated && strcmp(st.ssid, ap->ssid) == 0;
                    if (cur || ap->saved) continue;
                    lv_obj_t * row = ui_obj(g_wifi_list, 0, y, 436, 72);
                    lv_obj_add_flag(row, LV_OBJ_FLAG_CLICKABLE);
                    lv_obj_clear_flag(row, LV_OBJ_FLAG_GESTURE_BUBBLE);
                    light_surface(row, 0xFAF9FC, 24);
                    lv_obj_add_event_cb(row, wifi_ap_clicked_cb, LV_EVENT_SHORT_CLICKED,
                                        (void *) (intptr_t) i);
                    light_icon(row, "wifi", 22, 24, 24);
                    lv_obj_t * name = lv_label_create(row);
                    lv_label_set_text(name, ap->ssid);
                    set_font(name, g_font_18 ? g_font_18 : g_font_14);
                    lv_label_set_long_mode(name, LV_LABEL_LONG_MODE_DOTS);
                    lv_obj_set_style_text_color(name, lv_color_hex(LIGHT_INK), 0);
                    lv_obj_set_pos(name, 60, 24);
                    lv_obj_set_size(name, 286, 26);
                    if (ap->secured) {
                        lv_obj_t * lk = light_icon(row, "lock", 392, 26, 20);
                        lv_obj_set_style_opa(lk, 120, 0);
                    }
                    y += 84;
                    shown++;
                }
            }

            if (shown == 0) {
                lv_obj_t * empty = lv_label_create(g_wifi_list);
                lv_label_set_text(empty, st.scanning ? "正在扫描附近网络…" : "点击“刷新搜索”查找附近无线网络");
                set_font(empty, g_font_14);
                lv_obj_set_style_text_color(empty, lv_color_hex(LIGHT_MUTED), 0);
                lv_obj_set_pos(empty, 0, 28);
                lv_obj_set_size(empty, 436, 28);
                lv_obj_set_style_text_align(empty, LV_TEXT_ALIGN_CENTER, 0);
                y = 84;
            }
            list_h = y + 36;
            lv_obj_set_height(g_wifi_list, list_h);
        }
    } else if (g_wifi_list) {
        list_h = (int) lv_obj_get_height(g_wifi_list);
    }

    int target_lower_h = 122 + list_h;
    bool want_open = st.enabled && !(g_wifi_pending && !g_wifi_pending_target);
    if (g_wifi_lower) {
        if (force) {
            g_wifi_lower_open = want_open;
            m3_expand_animate(g_wifi_lower, want_open, target_lower_h, false);
        } else if (want_open != g_wifi_lower_open) {
            g_wifi_lower_open = want_open;
            m3_expand_animate(g_wifi_lower, want_open, target_lower_h, true);
        } else if (want_open) {
            lv_obj_set_height(g_wifi_lower, target_lower_h);
        }
    }
    if (g_wifi_scroll) lv_obj_update_layout(g_wifi_scroll);
}

static void wifi_settings_open_cb(lv_event_t * e)
{
    lv_event_stop_bubbling(e);
    nav_push(g_page);
    request_page(PAGE_WIFI_SETTINGS);
}

static void wifi_remember_cb(lv_event_t * e)
{
    lv_event_stop_bubbling(e);
    bool next = !shelf_ui_wifi_remember_state();
    shelf_ui_set_wifi_remember_state(next);
    m3_switch_set(g_wifi_remember_track, g_wifi_remember_knob, next);
}

static void gh_proxy_refresh_layout(bool animate)
{
    bool on = shelf_ui_gh_proxy_enabled();
    int mode = shelf_ui_gh_proxy_mode();
    for (int i = 0; i < SHELF_GH_PROXY_COUNT; i++) {
        if (!g_gh_proxy_dots[i]) continue;
        bool sel = (i == mode);
        lv_obj_set_style_bg_color(g_gh_proxy_dots[i],
            lv_color_hex(sel ? 0x6750A4 : 0xFFFFFF), 0);
        lv_obj_set_style_bg_opa(g_gh_proxy_dots[i], sel ? LV_OPA_COVER : LV_OPA_TRANSP, 0);
        lv_obj_set_style_border_color(g_gh_proxy_dots[i],
            lv_color_hex(sel ? 0x6750A4 : 0xB8B0C8), 0);
    }
    bool show_custom = (mode == SHELF_GH_PROXY_CUSTOM);
    if (g_gh_proxy_custom_card)
        lv_obj_set_flag(g_gh_proxy_custom_card, LV_OBJ_FLAG_HIDDEN, !show_custom);
    int target_h = 38 + SHELF_GH_PROXY_COUNT * 72 + 12 + (show_custom ? 116 : 0);
    if (g_gh_proxy_lower)
        m3_expand_animate(g_gh_proxy_lower, on, target_h, animate);
    if (g_gh_proxy_spacer)
        lv_obj_set_y(g_gh_proxy_spacer, on ? (456 + target_h + 12) : 464);
    if (g_wifi_settings_scroll) lv_obj_update_layout(g_wifi_settings_scroll);
}

static void gh_proxy_toggle_cb(lv_event_t * e)
{
    lv_event_stop_bubbling(e);
    bool next = !shelf_ui_gh_proxy_enabled();
    shelf_ui_set_gh_proxy_enabled(next);
    m3_switch_set(g_gh_proxy_track, g_gh_proxy_knob, next);
    if (!next) shelf_ime_hide();
    gh_proxy_refresh_layout(true);
}

static void gh_proxy_mode_cb(lv_event_t * e)
{
    lv_event_stop_bubbling(e);
    int mode = (int) (intptr_t) lv_event_get_user_data(e);
    shelf_ui_set_gh_proxy_mode(mode);
    if (mode != SHELF_GH_PROXY_CUSTOM) shelf_ime_hide();
    gh_proxy_refresh_layout(true);
}

static void gh_proxy_custom_save_cb(lv_event_t * e)
{
    lv_event_stop_bubbling(e);
    shelf_ime_hide();
    if (!g_gh_proxy_custom_ta) return;
    const char * txt = lv_textarea_get_text(g_gh_proxy_custom_ta);
    shelf_ui_set_gh_proxy_custom(txt ? txt : "");
    shelf_ui_toast(txt && txt[0] ? "已保存自定义 GitHub 代理" : "已清空自定义地址", 1600);
}

static void build_wifi_settings_page(void)
{
    static const char * const k_titles[SHELF_GH_PROXY_COUNT] = {
        "gh-proxy.com",
        "ghfast.top",
        "ghproxy.net",
        "jsDelivr CDN",
        "自定义代理前缀"
    };
    static const char * const k_subs[SHELF_GH_PROXY_COUNT] = {
        "通用 GitHub 与 Raw 文件加速（推荐）",
        "备用公益镜像加速节点",
        "Cloudflare 边缘代理加速",
        "公开仓库静态文件 CDN 加速",
        "手动输入自建或第三方代理地址"
    };

    lv_obj_t * sc = build_db_scroll_page("WLAN 设置");
    g_wifi_settings_scroll = sc;

    /* Card 1: 开机时记住 WLAN 状态 */
    lv_obj_t * c1 = ui_obj(sc, 22, 227, 436, 76);
    lv_obj_add_flag(c1, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(c1, LV_OBJ_FLAG_GESTURE_BUBBLE);
    light_surface(c1, 0xFAF9FC, 24);
    lv_obj_add_event_cb(c1, wifi_remember_cb, LV_EVENT_SHORT_CLICKED, NULL);
    lv_obj_t * t1 = lv_label_create(c1);
    lv_label_set_text(t1, "开机时记住 WLAN 状态");
    set_font(t1, g_font_24 ? g_font_24 : g_font_18);
    lv_obj_set_style_text_color(t1, lv_color_hex(LIGHT_INK), 0);
    lv_obj_set_pos(t1, 22, 22);
    m3_switch_create(c1, 362, 22, &g_wifi_remember_track, &g_wifi_remember_knob);
    m3_switch_set(g_wifi_remember_track, g_wifi_remember_knob, shelf_ui_wifi_remember_state());

    /* Card 2: 启用 GitHub 代理 */
    lv_obj_t * c2 = ui_obj(sc, 22, 319, 436, 76);
    lv_obj_add_flag(c2, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(c2, LV_OBJ_FLAG_GESTURE_BUBBLE);
    light_surface(c2, 0xFAF9FC, 24);
    lv_obj_add_event_cb(c2, gh_proxy_toggle_cb, LV_EVENT_SHORT_CLICKED, NULL);
    lv_obj_t * t2 = lv_label_create(c2);
    lv_label_set_text(t2, "启用 GitHub 代理");
    set_font(t2, g_font_24 ? g_font_24 : g_font_18);
    lv_obj_set_style_text_color(t2, lv_color_hex(LIGHT_INK), 0);
    lv_obj_set_pos(t2, 22, 22);
    m3_switch_create(c2, 362, 22, &g_gh_proxy_track, &g_gh_proxy_knob);
    m3_switch_set(g_gh_proxy_track, g_gh_proxy_knob, shelf_ui_gh_proxy_enabled());

    lv_obj_t * note = lv_label_create(sc);
    lv_label_set_text(note, "为中国大陆等网络环境提供 GitHub 加速代理，供应用市场下载与更新使用。关闭时不生效。");
    set_font(note, g_font_14);
    lv_label_set_long_mode(note, LV_LABEL_LONG_MODE_WRAP);
    lv_obj_set_style_text_color(note, lv_color_hex(LIGHT_MUTED), 0);
    lv_obj_set_pos(note, 28, 405);
    lv_obj_set_width(note, 424);

    /* Collapsible proxy selection block */
    g_gh_proxy_lower = ui_obj(sc, 0, 456, SHELF_W, 520);
    lv_obj_clear_flag(g_gh_proxy_lower, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(g_gh_proxy_lower, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_style_clip_corner(g_gh_proxy_lower, true, 0);

    lv_obj_t * sh = lv_label_create(g_gh_proxy_lower);
    lv_label_set_text(sh, "选择代理方式");
    set_font(sh, g_font_14);
    lv_obj_set_style_text_color(sh, lv_color_hex(0x6750A4), 0);
    lv_obj_set_pos(sh, 28, 4);

    lv_obj_t * blk = ui_obj(g_gh_proxy_lower, 22, 34, 436, SHELF_GH_PROXY_COUNT * 72);
    lv_obj_clear_flag(blk, LV_OBJ_FLAG_CLICKABLE);
    light_surface(blk, 0xFAF9FC, 24);
    for (int i = 0; i < SHELF_GH_PROXY_COUNT; i++) {
        lv_obj_t * row = ui_obj(blk, 0, i * 72, 436, 72);
        lv_obj_add_flag(row, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_clear_flag(row, LV_OBJ_FLAG_GESTURE_BUBBLE);
        lv_obj_add_event_cb(row, gh_proxy_mode_cb, LV_EVENT_SHORT_CLICKED,
                            (void *) (intptr_t) i);
        if (i > 0) {
            lv_obj_t * div = ui_obj(row, 22, 0, 392, 1);
            lv_obj_set_style_bg_color(div, lv_color_hex(0xEAE4F2), 0);
            lv_obj_set_style_bg_opa(div, LV_OPA_COVER, 0);
        }
        lv_obj_t * tl = lv_label_create(row);
        lv_label_set_text(tl, k_titles[i]);
        set_font(tl, g_font_18 ? g_font_18 : g_font_14);
        lv_obj_set_style_text_color(tl, lv_color_hex(LIGHT_INK), 0);
        lv_obj_set_pos(tl, 22, 13);

        lv_obj_t * sl = lv_label_create(row);
        lv_label_set_text(sl, k_subs[i]);
        set_font(sl, g_font_14);
        lv_obj_set_style_text_color(sl, lv_color_hex(LIGHT_MUTED), 0);
        lv_obj_set_pos(sl, 22, 41);

        lv_obj_t * dot = ui_obj(row, 386, 24, 24, 24);
        lv_obj_clear_flag(dot, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_set_style_radius(dot, 12, 0);
        lv_obj_set_style_border_width(dot, 3, 0);
        g_gh_proxy_dots[i] = dot;
    }

    g_gh_proxy_custom_card = ui_obj(g_gh_proxy_lower, 22, 34 + SHELF_GH_PROXY_COUNT * 72 + 12, 436, 98);
    lv_obj_clear_flag(g_gh_proxy_custom_card, LV_OBJ_FLAG_CLICKABLE);
    light_surface(g_gh_proxy_custom_card, 0xFAF9FC, 24);
    lv_obj_t * cl = lv_label_create(g_gh_proxy_custom_card);
    lv_label_set_text(cl, "自定义代理前缀（以 / 结尾）");
    set_font(cl, g_font_14);
    lv_obj_set_style_text_color(cl, lv_color_hex(LIGHT_MUTED), 0);
    lv_obj_set_pos(cl, 20, 12);

    g_gh_proxy_custom_ta = lv_textarea_create(g_gh_proxy_custom_card);
    lv_textarea_set_one_line(g_gh_proxy_custom_ta, true);
    lv_textarea_set_placeholder_text(g_gh_proxy_custom_ta, "https://gh-proxy.com/");
    lv_textarea_set_text(g_gh_proxy_custom_ta, shelf_ui_gh_proxy_custom());
    set_font(g_gh_proxy_custom_ta, g_font_14);
    lv_obj_set_pos(g_gh_proxy_custom_ta, 18, 40);
    lv_obj_set_size(g_gh_proxy_custom_ta, 314, 44);
    lv_obj_set_style_bg_color(g_gh_proxy_custom_ta, lv_color_hex(0xEFEBF7), 0);
    lv_obj_set_style_bg_opa(g_gh_proxy_custom_ta, LV_OPA_COVER, 0);
    lv_obj_set_style_text_color(g_gh_proxy_custom_ta, lv_color_hex(LIGHT_INK), 0);
    lv_obj_set_style_radius(g_gh_proxy_custom_ta, 16, 0);
    lv_obj_set_style_border_width(g_gh_proxy_custom_ta, 0, 0);
    lv_obj_set_style_pad_hor(g_gh_proxy_custom_ta, 12, 0);
    lv_obj_set_style_pad_ver(g_gh_proxy_custom_ta, 10, 0);
    shelf_ime_attach(g_gh_proxy_custom_ta);

    lv_obj_t * sv = ui_obj(g_gh_proxy_custom_card, 342, 40, 78, 44);
    lv_obj_add_flag(sv, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(sv, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_set_style_bg_color(sv, lv_color_hex(0x6750A4), 0);
    lv_obj_set_style_bg_opa(sv, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(sv, 22, 0);
    lv_obj_add_event_cb(sv, gh_proxy_custom_save_cb, LV_EVENT_SHORT_CLICKED, NULL);
    lv_obj_t * svl = lv_label_create(sv);
    lv_label_set_text(svl, "保存");
    set_font(svl, g_font_14);
    lv_obj_set_style_text_color(svl, lv_color_white(), 0);
    lv_obj_center(svl);

    g_gh_proxy_spacer = ui_obj(sc, 0, 464, 1, 48);
    lv_obj_clear_flag(g_gh_proxy_spacer, LV_OBJ_FLAG_CLICKABLE);
    gh_proxy_refresh_layout(false);
}

static void build_wifi_page(void)
{
    g_wifi_scroll = build_db_scroll_page("无线网络");

    /* Top-right gear button in light-purple circle matching Bluetooth page */
    lv_obj_t * gear = ui_obj(g_root, 424, 84, 48, 48);
    lv_obj_add_flag(gear, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(gear, LV_OBJ_FLAG_GESTURE_BUBBLE);
    light_surface(gear, LIGHT_SURFACE, 24);
    lv_obj_add_event_cb(gear, wifi_settings_open_cb, LV_EVENT_SHORT_CLICKED, NULL);
    light_icon(gear, "settings", 12, 12, 24);

    lv_obj_t * toggle = ui_obj(g_wifi_scroll, 22, 227, 436, 77);
    lv_obj_add_flag(toggle, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(toggle, LV_OBJ_FLAG_GESTURE_BUBBLE);
    light_surface(toggle, 0xFAF9FC, 24);
    lv_obj_add_event_cb(toggle, wifi_toggle_cb, LV_EVENT_SHORT_CLICKED, NULL);
    lv_obj_t * t1 = lv_label_create(toggle);
    lv_label_set_text(t1, "启用 WLAN");
    set_font(t1, g_font_24 ? g_font_24 : g_font_18);
    lv_obj_set_style_text_color(t1, lv_color_hex(LIGHT_INK), 0);
    lv_obj_set_pos(t1, 22, 22);
    g_wifi_spinner = m3_spinner_create(toggle, 322, 24, 28);
    m3_switch_create(toggle, 362, 22, &g_wifi_sw_track, &g_wifi_sw_knob);

    g_wifi_lower = ui_obj(g_wifi_scroll, 0, 314, SHELF_W, 300);
    lv_obj_clear_flag(g_wifi_lower, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(g_wifi_lower, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_style_clip_corner(g_wifi_lower, true, 0);

    g_wifi_status_lbl = lv_label_create(g_wifi_lower);
    lv_label_set_text(g_wifi_status_lbl, "WLAN 已关闭");
    set_font(g_wifi_status_lbl, g_font_14);
    lv_label_set_long_mode(g_wifi_status_lbl, LV_LABEL_LONG_MODE_DOTS);
    lv_obj_set_style_text_color(g_wifi_status_lbl, lv_color_hex(LIGHT_MUTED), 0);
    lv_obj_set_pos(g_wifi_status_lbl, 28, 0);
    lv_obj_set_size(g_wifi_status_lbl, 424, 24);

    lv_obj_t * scan = ui_obj(g_wifi_lower, 22, 36, 436, 72);
    lv_obj_add_flag(scan, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(scan, LV_OBJ_FLAG_GESTURE_BUBBLE);
    light_surface(scan, 0xFAF9FC, 24);
    lv_obj_add_event_cb(scan, wifi_scan_cb, LV_EVENT_SHORT_CLICKED, NULL);
    g_wifi_hint_lbl = lv_label_create(scan);
    lv_label_set_text(g_wifi_hint_lbl, "刷新搜索");
    set_font(g_wifi_hint_lbl, g_font_24 ? g_font_24 : g_font_18);
    lv_obj_set_style_text_color(g_wifi_hint_lbl, lv_color_hex(LIGHT_INK), 0);
    lv_obj_set_pos(g_wifi_hint_lbl, 22, 20);

    g_wifi_list = ui_obj(g_wifi_lower, 22, 122, 436, 120);
    lv_obj_clear_flag(g_wifi_list, LV_OBJ_FLAG_CLICKABLE);

    g_wifi_sig = 0;
    wifi_refresh_ui(true);
}

static void bt_toggle_cb(lv_event_t * e)
{
    lv_event_stop_bubbling(e);
    shelf_bt_state_t st;
    shelf_bt_get_state(&st);
    if (st.busy || g_bt_pending) return;
    g_bt_pending = true;
    g_bt_pending_target = !st.enabled;
    g_bt_pending_ms = lv_tick_get();
    shelf_bt_set_enabled(g_bt_pending_target);
    bt_refresh_ui(false);
}

static void bt_dac_cb(lv_event_t * e)
{
    lv_event_stop_bubbling(e);
    shelf_bt_state_t st;
    shelf_bt_get_state(&st);
    if (st.busy || g_bt_dac_pending) return;
    if (!st.dac_mode && !st.enabled) return;
    g_bt_dac_pending = true;
    g_bt_dac_pending_target = !st.dac_mode;
    g_bt_dac_pending_ms = lv_tick_get();
    shelf_bt_set_dac_mode(g_bt_dac_pending_target);
    bt_refresh_ui(false);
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
    int base_y = show ? 447 : 307;
    if (g_bt_now_card)
        lv_obj_set_flag(g_bt_now_card, LV_OBJ_FLAG_HIDDEN, !show);
    if (g_bt_scan_btn) lv_obj_set_pos(g_bt_scan_btn, 22, base_y);
    if (g_bt_hint_lbl) lv_obj_set_pos(g_bt_hint_lbl, 166, base_y + 12);
    if (g_bt_list) {
        lv_obj_set_pos(g_bt_list, 22, base_y + 56);
        if (g_bt_lower)
            lv_obj_set_height(g_bt_lower, base_y + 56 + (int) lv_obj_get_height(g_bt_list));
    }
    if (g_bt_scroll) lv_obj_update_layout(g_bt_scroll);
}

static const char * bt_device_icon(const char * name)
{
    if (!name || !name[0]) return "bluetooth";
    static const char * const tws_kw[] = {
        "freeclip", "airpod", "buds", "pods", "tws", "wf-", "earfun",
        "moondrop", "freebuds", "enco", "flipbuds", "linkbuds", "qcy",
        "earbud", "livebuds", "space travel", "豆", "耳机豆", "真无线",
    };
    for (size_t i = 0; i < sizeof(tws_kw) / sizeof(tws_kw[0]); i++)
        if (strcasestr(name, tws_kw[i])) return "earbuds";

    static const char * const overear_kw[] = {
        "wh-", "xm3", "xm4", "xm5", "headphone", "studio", "solo",
        "momentum", "quietcomfort", "qc35", "qc45", "bose", "hd6",
        "ath-", "meze", "hifiman", "sennheiser", "edifier w8", "头戴", "大耳",
    };
    for (size_t i = 0; i < sizeof(overear_kw) / sizeof(overear_kw[0]); i++)
        if (strcasestr(name, overear_kw[i])) return "headphones";

    static const char * const speaker_kw[] = {
        "speaker", "jbl", "marshall", "soundlink", "homepod", "echo",
        "soundcore", "flip", "charge", "b&o", "beosound", "音箱", "音响",
    };
    for (size_t i = 0; i < sizeof(speaker_kw) / sizeof(speaker_kw[0]); i++)
        if (strcasestr(name, speaker_kw[i])) return "speaker";

    static const char * const phone_kw[] = {
        "iphone", "oppo", "vivo", "xiaomi", "redmi", "huawei", "honor",
        "pixel", "galaxy", "samsung", "oneplus", "realme", "ipad",
        "meizu", "iqoo", "nubia", "phone", "手机",
    };
    for (size_t i = 0; i < sizeof(phone_kw) / sizeof(phone_kw[0]); i++)
        if (strcasestr(name, phone_kw[i])) return "devices";

    return "bluetooth";
}

static void bt_dac_open_cb(lv_event_t * e)
{
    lv_event_stop_bubbling(e);
    nav_push(g_page);
    request_page(PAGE_BT_DAC);
}

static void bt_settings_open_cb(lv_event_t * e)
{
    lv_event_stop_bubbling(e);
    nav_push(g_page);
    request_page(PAGE_BT_SETTINGS);
}

static void bt_dac_show_np_cb(lv_event_t * e)
{
    lv_event_stop_bubbling(e);
    bool next = !shelf_ui_bt_dac_show_np();
    shelf_ui_set_bt_dac_show_np(next);
    m3_switch_set(g_bt_dac_show_np_track, g_bt_dac_show_np_knob, next);
}

static void bt_dac_sync_cb(lv_event_t * e)
{
    lv_event_stop_bubbling(e);
    bool next = !shelf_ui_bt_dac_sync();
    shelf_ui_set_bt_dac_sync(next);
    m3_switch_set(g_bt_dac_sync_track, g_bt_dac_sync_knob, next);
}

static void bt_remember_cb(lv_event_t * e)
{
    lv_event_stop_bubbling(e);
    bool next = !shelf_ui_bt_remember_state();
    shelf_ui_set_bt_remember_state(next);
    m3_switch_set(g_bt_remember_track, g_bt_remember_knob, next);
}

static void bt_show_unnamed_cb(lv_event_t * e)
{
    lv_event_stop_bubbling(e);
    bool next = !shelf_ui_bt_show_unnamed();
    shelf_ui_set_bt_show_unnamed(next);
    m3_switch_set(g_bt_unnamed_track, g_bt_unnamed_knob, next);
}

static void bt_refresh_ui(bool force)
{
    if (!g_bt_sw_track && !g_bt_dac_track && !g_bt_codec_spinner) return;
    shelf_bt_state_t st;
    shelf_bt_get_state(&st);
    g_bt_ui = st;
    uint32_t now = lv_tick_get();
    if (g_bt_pending && !st.busy &&
        (st.enabled == g_bt_pending_target || now - g_bt_pending_ms > 5000))
        g_bt_pending = false;
    if (g_bt_dac_pending && !st.busy &&
        (st.dac_mode == g_bt_dac_pending_target || now - g_bt_dac_pending_ms > 8000))
        g_bt_dac_pending = false;

    bool pwr_busy = g_bt_pending || (st.busy && !st.scanning && !g_bt_dac_pending && !st.enabled);
    bool show_on = g_bt_pending ? g_bt_pending_target : st.enabled;
    m3_switch_set_state(g_bt_sw_track, g_bt_sw_knob, show_on, pwr_busy);
    m3_spinner_set_visible(g_bt_spinner, pwr_busy);
    m3_spinner_set_visible(g_bt_scan_spinner, st.scanning);

    bool dac_busy = g_bt_dac_pending || (st.busy && !st.scanning && g_page == PAGE_BT_DAC);
    bool dac_show_on = g_bt_dac_pending ? g_bt_dac_pending_target : st.dac_mode;
    m3_switch_set_state(g_bt_dac_track, g_bt_dac_knob, dac_show_on, dac_busy);
    m3_spinner_set_visible(g_bt_dac_spinner, dac_busy);
    if (g_bt_dac_lower) {
        bool want_dac_open = st.dac_mode && !(g_bt_dac_pending && !g_bt_dac_pending_target);
        if (force) {
            g_bt_dac_lower_open = want_dac_open;
            m3_expand_animate(g_bt_dac_lower, want_dac_open, 280, false);
        } else if (want_dac_open != g_bt_dac_lower_open) {
            g_bt_dac_lower_open = want_dac_open;
            m3_expand_animate(g_bt_dac_lower, want_dac_open, 280, true);
        }
    }
    m3_spinner_set_visible(g_bt_codec_spinner, st.busy && !st.scanning);

    if (g_bt_hint_lbl) {
        lv_label_set_text(g_bt_hint_lbl, st.scanning ? "正在搜索…" : "刷新搜索");
    }

    uint32_t sig = bt_calc_sig(&st) ^ (shelf_ui_bt_show_unnamed() ? 0x55AA55AAu : 0u);
    int list_h = 120;
    if (force || sig != g_bt_sig) {
        g_bt_sig = sig;
        if (g_bt_list) {
            lv_obj_clean(g_bt_list);
            int y = 0;
            int shown = 0;
            bool show_unnamed = shelf_ui_bt_show_unnamed();

            /* Section 1: 已配对设备 */
            bool has_paired = false;
            for (int i = 0; i < st.dev_count; i++) {
                if (!show_unnamed && !st.devs[i].name[0]) continue;
                if (st.devs[i].paired || st.devs[i].connected) { has_paired = true; break; }
            }
            if (has_paired) {
                lv_obj_t * sh = lv_label_create(g_bt_list);
                lv_label_set_text(sh, "已配对设备");
                set_font(sh, g_font_14);
                lv_obj_set_style_text_color(sh, lv_color_hex(LIGHT_MUTED), 0);
                lv_obj_set_pos(sh, 8, y);
                y += 28;

                for (int i = 0; i < st.dev_count; i++) {
                    const shelf_bt_dev_t * d = &st.devs[i];
                    if (!d->paired && !d->connected) continue;
                    if (!show_unnamed && !d->name[0]) continue;
                    lv_obj_t * row = ui_obj(g_bt_list, 0, y, 436, 72);
                    lv_obj_add_flag(row, LV_OBJ_FLAG_CLICKABLE);
                    lv_obj_clear_flag(row, LV_OBJ_FLAG_GESTURE_BUBBLE);
                    light_surface(row, 0xFAF9FC, 24);
                    lv_obj_add_event_cb(row, bt_dev_clicked_cb, LV_EVENT_SHORT_CLICKED,
                                        (void *) (intptr_t) i);

                    const char * ic_name = bt_device_icon(d->name);
                    lv_obj_t * ic = light_icon(row, ic_name, 22, 24, 24);
                    if (d->connected) {
                        lv_obj_set_style_image_recolor(ic, lv_color_hex(LIGHT_PRIMARY), 0);
                        lv_obj_set_style_image_recolor_opa(ic, LV_OPA_COVER, 0);
                    }

                    lv_obj_t * name = lv_label_create(row);
                    lv_label_set_text(name, d->name[0] ? d->name : d->mac);
                    set_font(name, g_font_18 ? g_font_18 : g_font_14);
                    lv_label_set_long_mode(name, LV_LABEL_LONG_MODE_DOTS);
                    lv_obj_set_style_text_color(name, lv_color_hex(LIGHT_INK), 0);
                    lv_obj_set_pos(name, 60, 24);
                    lv_obj_set_size(name, d->connected ? 260 : 350, 26);

                    if (d->connected) {
                        lv_obj_t * act = lv_label_create(row);
                        lv_label_set_text(act, "已连接");
                        set_font(act, g_font_14);
                        lv_obj_set_style_text_color(act, lv_color_hex(LIGHT_PRIMARY), 0);
                        lv_obj_set_style_text_align(act, LV_TEXT_ALIGN_RIGHT, 0);
                        lv_obj_set_pos(act, 336, 26);
                        lv_obj_set_size(act, 78, 22);
                    }
                    y += 84;
                    shown++;
                }
                y += 8;
            }

            /* Section 2: 可用设备 */
            bool has_avail = false;
            for (int i = 0; i < st.dev_count; i++) {
                if (!show_unnamed && !st.devs[i].name[0]) continue;
                if (!st.devs[i].paired && !st.devs[i].connected) { has_avail = true; break; }
            }
            if (has_avail) {
                lv_obj_t * sh = lv_label_create(g_bt_list);
                lv_label_set_text(sh, "可用设备");
                set_font(sh, g_font_14);
                lv_obj_set_style_text_color(sh, lv_color_hex(LIGHT_MUTED), 0);
                lv_obj_set_pos(sh, 8, y);
                y += 28;

                for (int i = 0; i < st.dev_count; i++) {
                    const shelf_bt_dev_t * d = &st.devs[i];
                    if (d->paired || d->connected) continue;
                    if (!show_unnamed && !d->name[0]) continue;
                    lv_obj_t * row = ui_obj(g_bt_list, 0, y, 436, 72);
                    lv_obj_add_flag(row, LV_OBJ_FLAG_CLICKABLE);
                    lv_obj_clear_flag(row, LV_OBJ_FLAG_GESTURE_BUBBLE);
                    light_surface(row, 0xFAF9FC, 24);
                    lv_obj_add_event_cb(row, bt_dev_clicked_cb, LV_EVENT_SHORT_CLICKED,
                                        (void *) (intptr_t) i);

                    const char * ic_name = bt_device_icon(d->name);
                    light_icon(row, ic_name, 22, 24, 24);

                    lv_obj_t * name = lv_label_create(row);
                    lv_label_set_text(name, d->name[0] ? d->name : d->mac);
                    set_font(name, g_font_18 ? g_font_18 : g_font_14);
                    lv_label_set_long_mode(name, LV_LABEL_LONG_MODE_DOTS);
                    lv_obj_set_style_text_color(name, lv_color_hex(LIGHT_INK), 0);
                    lv_obj_set_pos(name, 60, 24);
                    lv_obj_set_size(name, 350, 26);

                    y += 84;
                    shown++;
                }
            }

            if (shown == 0) {
                lv_obj_t * empty = lv_label_create(g_bt_list);
                const char * msg = st.scanning ? "正在搜索附近蓝牙设备…" : "点击“刷新搜索”查找附近设备";
                lv_label_set_text(empty, msg);
                set_font(empty, g_font_14);
                lv_obj_set_style_text_color(empty, lv_color_hex(LIGHT_MUTED), 0);
                lv_obj_set_style_text_align(empty, LV_TEXT_ALIGN_CENTER, 0);
                lv_obj_set_pos(empty, 0, 28);
                lv_obj_set_size(empty, 436, 36);
                y = 84;
            }
            list_h = y + 36;
            lv_obj_set_height(g_bt_list, list_h);
        }
    } else if (g_bt_list) {
        list_h = (int) lv_obj_get_height(g_bt_list);
    }

    int target_lower_h = 208 + list_h;
    bool want_open = st.enabled && !(g_bt_pending && !g_bt_pending_target);
    if (g_bt_lower) {
        if (force) {
            g_bt_lower_open = want_open;
            m3_expand_animate(g_bt_lower, want_open, target_lower_h, false);
        } else if (want_open != g_bt_lower_open) {
            g_bt_lower_open = want_open;
            m3_expand_animate(g_bt_lower, want_open, target_lower_h, true);
        } else if (want_open) {
            lv_obj_set_height(g_bt_lower, target_lower_h);
        }
    }
    if (g_bt_scroll) lv_obj_update_layout(g_bt_scroll);
}

static void bt_codec_open_cb(lv_event_t * e)
{
    lv_event_stop_bubbling(e);
    g_bt_codec_is_source = (intptr_t) lv_event_get_user_data(e) != 0;
    nav_push(g_page);
    request_page(PAGE_BT_CODEC);
}

static void build_bt_page(void)
{
    g_bt_scroll = build_db_scroll_page("蓝牙");

    /* Top-right gear button in light-purple circle matching the back button */
    lv_obj_t * gear = ui_obj(g_root, 424, 84, 48, 48);
    lv_obj_add_flag(gear, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(gear, LV_OBJ_FLAG_GESTURE_BUBBLE);
    light_surface(gear, LIGHT_SURFACE, 24);
    lv_obj_add_event_cb(gear, bt_settings_open_cb, LV_EVENT_SHORT_CLICKED, NULL);
    light_icon(gear, "settings", 12, 12, 24);

    lv_obj_t * toggle = ui_obj(g_bt_scroll, 22, 227, 436, 77);
    lv_obj_add_flag(toggle, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(toggle, LV_OBJ_FLAG_GESTURE_BUBBLE);
    light_surface(toggle, 0xFAF9FC, 24);
    lv_obj_add_event_cb(toggle, bt_toggle_cb, LV_EVENT_SHORT_CLICKED, NULL);
    lv_obj_t * t1 = lv_label_create(toggle);
    lv_label_set_text(t1, "启用蓝牙");
    set_font(t1, g_font_24 ? g_font_24 : g_font_18);
    lv_obj_set_style_text_color(t1, lv_color_hex(LIGHT_INK), 0);
    lv_obj_set_pos(t1, 22, 22);
    g_bt_spinner = m3_spinner_create(toggle, 322, 24, 28);
    m3_switch_create(toggle, 362, 22, &g_bt_sw_track, &g_bt_sw_knob);

    g_bt_lower = ui_obj(g_bt_scroll, 0, 314, SHELF_W, 480);
    lv_obj_clear_flag(g_bt_lower, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(g_bt_lower, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_style_clip_corner(g_bt_lower, true, 0);

    g_bt_status_lbl = lv_label_create(g_bt_lower);
    lv_label_set_text(g_bt_status_lbl, "当前可被附近的设备发现。");
    set_font(g_bt_status_lbl, g_font_14);
    lv_obj_set_style_text_color(g_bt_status_lbl, lv_color_hex(LIGHT_MUTED), 0);
    lv_obj_set_pos(g_bt_status_lbl, 28, 0);

    /* Card 1: 蓝牙DAC > */
    lv_obj_t * dac = ui_obj(g_bt_lower, 22, 36, 436, 72);
    lv_obj_add_flag(dac, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(dac, LV_OBJ_FLAG_GESTURE_BUBBLE);
    light_surface(dac, 0xFAF9FC, 24);
    lv_obj_add_event_cb(dac, bt_dac_open_cb, LV_EVENT_SHORT_CLICKED, NULL);
    lv_obj_t * d1 = lv_label_create(dac);
    lv_label_set_text(d1, "蓝牙DAC");
    set_font(d1, g_font_24 ? g_font_24 : g_font_18);
    lv_obj_set_style_text_color(d1, lv_color_hex(LIGHT_INK), 0);
    lv_obj_set_pos(d1, 22, 20);
    lv_obj_t * dchev = light_icon(dac, "chevron_right", 396, 24, 24);
    lv_obj_set_style_opa(dchev, 160, 0);

    /* Card 2: 刷新搜索 */
    g_bt_scan_btn = ui_obj(g_bt_lower, 22, 120, 436, 72);
    lv_obj_add_flag(g_bt_scan_btn, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(g_bt_scan_btn, LV_OBJ_FLAG_GESTURE_BUBBLE);
    light_surface(g_bt_scan_btn, 0xFAF9FC, 24);
    lv_obj_add_event_cb(g_bt_scan_btn, bt_scan_cb, LV_EVENT_SHORT_CLICKED, NULL);
    g_bt_hint_lbl = lv_label_create(g_bt_scan_btn);
    lv_label_set_text(g_bt_hint_lbl, "刷新搜索");
    set_font(g_bt_hint_lbl, g_font_24 ? g_font_24 : g_font_18);
    lv_obj_set_style_text_color(g_bt_hint_lbl, lv_color_hex(LIGHT_INK), 0);
    lv_obj_set_pos(g_bt_hint_lbl, 22, 20);
    g_bt_scan_spinner = m3_spinner_create(g_bt_scan_btn, 386, 22, 28);

    g_bt_list = ui_obj(g_bt_lower, 22, 208, 436, 120);
    lv_obj_clear_flag(g_bt_list, LV_OBJ_FLAG_CLICKABLE);

    g_bt_sig = 0;
    bt_refresh_ui(true);
}

static void build_bt_dac_page(void)
{
    lv_obj_t * sc = build_db_scroll_page("蓝牙DAC");
    shelf_bt_state_t st;
    shelf_bt_get_state(&st);

    /* Card 1: 启用蓝牙DAC */
    lv_obj_t * c1 = ui_obj(sc, 22, 227, 436, 76);
    lv_obj_add_flag(c1, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(c1, LV_OBJ_FLAG_GESTURE_BUBBLE);
    light_surface(c1, 0xFAF9FC, 24);
    lv_obj_add_event_cb(c1, bt_dac_cb, LV_EVENT_SHORT_CLICKED, NULL);
    lv_obj_t * t1 = lv_label_create(c1);
    lv_label_set_text(t1, "启用蓝牙DAC");
    set_font(t1, g_font_24 ? g_font_24 : g_font_18);
    lv_obj_set_style_text_color(t1, lv_color_hex(LIGHT_INK), 0);
    lv_obj_set_pos(t1, 22, 22);
    g_bt_dac_spinner = m3_spinner_create(c1, 322, 24, 28);
    m3_switch_create(c1, 362, 22, &g_bt_dac_track, &g_bt_dac_knob);
    m3_switch_set(g_bt_dac_track, g_bt_dac_knob, st.dac_mode);

    /* Expandable lower container (collapsed when BT DAC is OFF) */
    g_bt_dac_lower = ui_obj(sc, 0, 319, SHELF_W, 280);
    lv_obj_clear_flag(g_bt_dac_lower, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(g_bt_dac_lower, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_style_clip_corner(g_bt_dac_lower, true, 0);

    /* Card 2: 解码器 > */
    lv_obj_t * c2 = ui_obj(g_bt_dac_lower, 22, 0, 436, 76);
    lv_obj_add_flag(c2, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(c2, LV_OBJ_FLAG_GESTURE_BUBBLE);
    light_surface(c2, 0xFAF9FC, 24);
    lv_obj_add_event_cb(c2, bt_codec_open_cb, LV_EVENT_SHORT_CLICKED, (void *) (intptr_t) 0);
    lv_obj_t * t2 = lv_label_create(c2);
    lv_label_set_text(t2, "解码器");
    set_font(t2, g_font_24 ? g_font_24 : g_font_18);
    lv_obj_set_style_text_color(t2, lv_color_hex(LIGHT_INK), 0);
    lv_obj_set_pos(t2, 22, 22);
    lv_obj_t * ch2 = light_icon(c2, "chevron_right", 396, 26, 24);
    lv_obj_set_style_opa(ch2, 160, 0);

    /* Card 3: 在正在播放界面显示播放信息 (same g_font_24 with smooth circular scroll) */
    lv_obj_t * c3 = ui_obj(g_bt_dac_lower, 22, 92, 436, 76);
    lv_obj_add_flag(c3, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(c3, LV_OBJ_FLAG_GESTURE_BUBBLE);
    light_surface(c3, 0xFAF9FC, 24);
    lv_obj_add_event_cb(c3, bt_dac_show_np_cb, LV_EVENT_SHORT_CLICKED, NULL);
    lv_obj_t * t3 = lv_label_create(c3);
    lv_label_set_text(t3, "在正在播放界面显示播放信息");
    set_font(t3, g_font_24 ? g_font_24 : g_font_18);
    lv_label_set_long_mode(t3, LV_LABEL_LONG_MODE_SCROLL_CIRCULAR);
    lv_obj_set_style_text_color(t3, lv_color_hex(LIGHT_INK), 0);
    lv_obj_set_pos(t3, 22, 22);
    lv_obj_set_size(t3, 326, 32);
    m3_switch_create(c3, 362, 22, &g_bt_dac_show_np_track, &g_bt_dac_show_np_knob);
    m3_switch_set(g_bt_dac_show_np_track, g_bt_dac_show_np_knob, shelf_ui_bt_dac_show_np());

    /* Card 4: 蓝牙音频同步 */
    lv_obj_t * c4 = ui_obj(g_bt_dac_lower, 22, 184, 436, 76);
    lv_obj_add_flag(c4, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(c4, LV_OBJ_FLAG_GESTURE_BUBBLE);
    light_surface(c4, 0xFAF9FC, 24);
    lv_obj_add_event_cb(c4, bt_dac_sync_cb, LV_EVENT_SHORT_CLICKED, NULL);
    lv_obj_t * t4 = lv_label_create(c4);
    lv_label_set_text(t4, "蓝牙音频同步");
    set_font(t4, g_font_24 ? g_font_24 : g_font_18);
    lv_obj_set_style_text_color(t4, lv_color_hex(LIGHT_INK), 0);
    lv_obj_set_pos(t4, 22, 22);
    m3_switch_create(c4, 362, 22, &g_bt_dac_sync_track, &g_bt_dac_sync_knob);
    m3_switch_set(g_bt_dac_sync_track, g_bt_dac_sync_knob, shelf_ui_bt_dac_sync());

    bt_refresh_ui(true);
}

static void build_bt_settings_page(void)
{
    lv_obj_t * sc = build_db_scroll_page("蓝牙设置");

    /* Card 1: 开机记住蓝牙状态 */
    lv_obj_t * c1 = ui_obj(sc, 22, 227, 436, 76);
    lv_obj_add_flag(c1, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(c1, LV_OBJ_FLAG_GESTURE_BUBBLE);
    light_surface(c1, 0xFAF9FC, 24);
    lv_obj_add_event_cb(c1, bt_remember_cb, LV_EVENT_SHORT_CLICKED, NULL);
    lv_obj_t * t1 = lv_label_create(c1);
    lv_label_set_text(t1, "开机记住蓝牙状态");
    set_font(t1, g_font_24 ? g_font_24 : g_font_18);
    lv_obj_set_style_text_color(t1, lv_color_hex(LIGHT_INK), 0);
    lv_obj_set_pos(t1, 22, 22);
    m3_switch_create(c1, 362, 22, &g_bt_remember_track, &g_bt_remember_knob);
    m3_switch_set(g_bt_remember_track, g_bt_remember_knob, shelf_ui_bt_remember_state());

    /* Card 2: 编码器 > */
    lv_obj_t * c2 = ui_obj(sc, 22, 319, 436, 76);
    lv_obj_add_flag(c2, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(c2, LV_OBJ_FLAG_GESTURE_BUBBLE);
    light_surface(c2, 0xFAF9FC, 24);
    lv_obj_add_event_cb(c2, bt_codec_open_cb, LV_EVENT_SHORT_CLICKED, (void *) (intptr_t) 1);
    lv_obj_t * t2 = lv_label_create(c2);
    lv_label_set_text(t2, "编码器");
    set_font(t2, g_font_24 ? g_font_24 : g_font_18);
    lv_obj_set_style_text_color(t2, lv_color_hex(LIGHT_INK), 0);
    lv_obj_set_pos(t2, 22, 22);
    lv_obj_t * ch2 = light_icon(c2, "chevron_right", 396, 26, 24);
    lv_obj_set_style_opa(ch2, 160, 0);

    /* Card 3: 显示无名称的蓝牙设备 (same g_font_24 with smooth circular scroll) */
    lv_obj_t * c3 = ui_obj(sc, 22, 411, 436, 76);
    lv_obj_add_flag(c3, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(c3, LV_OBJ_FLAG_GESTURE_BUBBLE);
    light_surface(c3, 0xFAF9FC, 24);
    lv_obj_add_event_cb(c3, bt_show_unnamed_cb, LV_EVENT_SHORT_CLICKED, NULL);
    lv_obj_t * t3 = lv_label_create(c3);
    lv_label_set_text(t3, "显示无名称的蓝牙设备");
    set_font(t3, g_font_24 ? g_font_24 : g_font_18);
    lv_label_set_long_mode(t3, LV_LABEL_LONG_MODE_SCROLL_CIRCULAR);
    lv_obj_set_style_text_color(t3, lv_color_hex(LIGHT_INK), 0);
    lv_obj_set_pos(t3, 22, 22);
    lv_obj_set_size(t3, 326, 32);
    m3_switch_create(c3, 362, 22, &g_bt_unnamed_track, &g_bt_unnamed_knob);
    m3_switch_set(g_bt_unnamed_track, g_bt_unnamed_knob, shelf_ui_bt_show_unnamed());
}

static void bt_codec_card_cb(lv_event_t * e)
{
    lv_event_stop_bubbling(e);
    uintptr_t v = (uintptr_t) lv_event_get_user_data(e);
    int idx = (int) ((v >> 16) & 0xFFu);
    bool source = (v & 0x100u) != 0;
    uint32_t bit = (uint32_t) (v & 0xffu);
    if (!bit || idx < 0 || idx >= 6) return;
    uint32_t mask = shelf_bt_codec_mask(source);
    mask ^= bit;
    shelf_bt_codec_set_mask(source, mask);
    bool now_on = (shelf_bt_codec_mask(source) & bit) != 0;
    m3_switch_set_state(g_bt_codec_tracks[idx], g_bt_codec_knobs[idx], now_on, false);
}

static void build_bt_codec_page(void)
{
    bool src = g_bt_codec_is_source;
    lv_obj_t * sc = build_db_scroll_page(src ? "编码器" : "解码器");
    g_bt_codec_spinner = m3_spinner_create(g_root, 434, 94, 28);

    lv_obj_t * note = lv_label_create(sc);
    lv_label_set_text(note, src
        ? "实际协议取决于耳机端的支持情况。SBC 始终启用，更改后请重新连接蓝牙设备生效。"
        : "实际协议主要取决于手机端的发射情况。如果未在手机端开启“高音质”，可能无法握手较高的音质解码。");
    set_font(note, g_font_14);
    lv_label_set_long_mode(note, LV_LABEL_LONG_MODE_WRAP);
    lv_obj_set_style_text_color(note, lv_color_hex(LIGHT_MUTED), 0);
    lv_obj_set_pos(note, 28, 212);
    lv_obj_set_size(note, 424, 52);

    typedef struct { const char * name; uint32_t bit; bool fixed; bool unsupported; } codec_row_t;
    static const codec_row_t rows[6] = {
        { "LDAC",    SHELF_BT_CODEC_LDAC,    false, false },
        { "LHDC",    0,                      false, true  },
        { "aptx-HD", SHELF_BT_CODEC_APTX_HD, false, false },
        { "aptx",    SHELF_BT_CODEC_APTX,    false, false },
        { "AAC",     SHELF_BT_CODEC_AAC,     false, false },
        { "SBC",     SHELF_BT_CODEC_SBC,     true,  false },
    };
    uint32_t mask = shelf_bt_codec_mask(src);
    int y = 278;
    for (int i = 0; i < 6; i++) {
        bool on = !rows[i].unsupported && (rows[i].fixed || (mask & rows[i].bit) != 0);
        bool disabled = rows[i].fixed || rows[i].unsupported;
        lv_obj_t * card = ui_obj(sc, 22, y, 436, 72);
        light_surface(card, 0xFAF9FC, 24);
        if (!disabled) {
            lv_obj_add_flag(card, LV_OBJ_FLAG_CLICKABLE);
            lv_obj_clear_flag(card, LV_OBJ_FLAG_GESTURE_BUBBLE);
            lv_obj_add_event_cb(card, bt_codec_card_cb, LV_EVENT_SHORT_CLICKED,
                                (void *) (uintptr_t) (((uintptr_t) i << 16) | (src ? 0x100u : 0u) | rows[i].bit));
        }
        lv_obj_t * lbl = lv_label_create(card);
        lv_label_set_text(lbl, rows[i].name);
        set_font(lbl, g_font_24 ? g_font_24 : g_font_18);
        lv_obj_set_style_text_color(lbl, lv_color_hex(rows[i].unsupported ? LIGHT_MUTED : LIGHT_INK), 0);
        lv_obj_set_pos(lbl, 24, 20);

        /* M3 switch capsule: SBC = ON+gray disabled, LHDC = OFF+gray disabled */
        m3_switch_create(card, 362, 20, &g_bt_codec_tracks[i], &g_bt_codec_knobs[i]);
        m3_switch_set_state(g_bt_codec_tracks[i], g_bt_codec_knobs[i], on, disabled);
        y += 86;
    }
    ui_obj(sc, 0, y + 12, 1, 40);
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
    if (!g_otg_sw_track && !g_otg_toggle_lbl) return;
    shelf_otg_state_t st;
    shelf_otg_get_state(&st);
    g_otg_ui = st;
    m3_switch_set(g_otg_sw_track, g_otg_sw_knob, st.enabled);
    if (g_otg_toggle_lbl) {
        lv_label_set_text(g_otg_toggle_lbl, st.enabled ? "已开启" : "已关闭");
        lv_obj_set_style_text_color(g_otg_toggle_lbl,
                                    lv_color_hex(st.enabled ? LIGHT_PRIMARY : LIGHT_MUTED), 0);
    }
    if (g_otg_status_lbl) {
        char buf[160];
        if (shelf_otg_usb_claimed()) snprintf(buf, sizeof(buf), "%s", st.message[0] ? st.message : "USB 端口被占用");
        else if (!st.enabled) snprintf(buf, sizeof(buf), "OTG 外接存储已关闭");
        else if (st.count > 0) snprintf(buf, sizeof(buf), "已挂载 %d 个 USB 存储（文件应用 → 存储卡 → USB1…）", st.count);
        else snprintf(buf, sizeof(buf), "等待插入 USB 存储设备（使用 OTG 转接头）");
        lv_label_set_text(g_otg_status_lbl, buf);
    }
    uint32_t sig = otg_calc_sig(&st);
    int list_h = 136;
    if (force || sig != g_otg_sig) {
        g_otg_sig = sig;
        if (g_otg_list) {
            lv_obj_clean(g_otg_list);
            int y = 0;
            for (int i = 0; i < st.count; i++) {
                const shelf_otg_drive_t * d = &st.drives[i];
                lv_obj_t * row = ui_obj(g_otg_list, 0, y, 436, 70);
                lv_obj_set_style_bg_color(row, lv_color_hex(0xFAF9FC), 0);
                lv_obj_set_style_bg_opa(row, LV_OPA_COVER, 0);
                lv_obj_set_style_radius(row, 22, 0);
                lv_obj_t * name = lv_label_create(row);
                char tb[96];
                snprintf(tb, sizeof(tb), "%s（%s）", d->label[0] ? d->label : "USB 存储", d->device);
                lv_label_set_text(name, tb);
                set_font(name, g_font_18 ? g_font_18 : g_font_14);
                lv_obj_set_style_text_color(name, lv_color_hex(LIGHT_INK), 0);
                lv_obj_set_pos(name, 20, 11);
                lv_obj_t * sub = lv_label_create(row);
                snprintf(tb, sizeof(tb), "%s · 挂载于 %s", d->fstype, d->mount);
                lv_label_set_text(sub, tb);
                set_font(sub, g_font_12);
                lv_obj_set_style_text_color(sub, lv_color_hex(LIGHT_MUTED), 0);
                lv_obj_set_pos(sub, 20, 40);
                y += 78;
            }
            if (st.count == 0) {
                lv_obj_t * empty = lv_label_create(g_otg_list);
                lv_label_set_text(empty, st.enabled ? "未检测到 USB 存储\n插入 U 盘/移动硬盘后会自动挂载" : "OTG 外接存储已关闭");
                set_font(empty, g_font_14);
                lv_obj_set_style_text_align(empty, LV_TEXT_ALIGN_CENTER, 0);
                lv_obj_set_style_text_color(empty, lv_color_hex(LIGHT_MUTED), 0);
                lv_obj_set_pos(empty, 0, 32);
                lv_obj_set_size(empty, 436, 60);
                y = 100;
            }
            list_h = y + 36;
            lv_obj_set_height(g_otg_list, list_h);
        }
    } else if (g_otg_list) {
        list_h = (int) lv_obj_get_height(g_otg_list);
    }
    int target_h = 124 + list_h;
    if (g_otg_lower) {
        if (force) {
            g_otg_lower_open = st.enabled;
            m3_expand_animate(g_otg_lower, st.enabled, target_h, false);
        } else if (st.enabled != g_otg_lower_open) {
            g_otg_lower_open = st.enabled;
            m3_expand_animate(g_otg_lower, st.enabled, target_h, true);
        } else if (st.enabled) {
            lv_obj_set_height(g_otg_lower, target_h);
        }
    }
    if (g_otg_scroll) lv_obj_update_layout(g_otg_scroll);
}

static void more_conn_refresh(void)
{
    shelf_wifi_state_t w;
    memset(&w, 0, sizeof(w));
    shelf_wifi_get_state(&w);
    bool net_ready = shelf_dlna_network_ready();
    shelf_airplay_state_t ap;
    shelf_dlna_state_t dl;
    shelf_airplay_get_state(&ap);
    shelf_dlna_get_state(&dl);
    bool ap_on = ap.active;
    bool ap_ready = ap.ready;
    bool ap_stream = ap.streaming;
    bool dl_on = dl.active;
    bool dl_ready = dl.ready;
    bool dl_play = dl.playing;

    if (g_mc_net_title && g_mc_net_sub) {
        char tbuf[96], sbuf[128];
        if (w.associated && w.ip[0]) {
            snprintf(tbuf, sizeof(tbuf), "已连接 %s", w.ssid[0] ? w.ssid : "WLAN");
            snprintf(sbuf, sizeof(sbuf), "IP %s · 无线投送就绪", w.ip);
        } else if (net_ready) {
            snprintf(tbuf, sizeof(tbuf), "局域网已就绪");
            snprintf(sbuf, sizeof(sbuf), "无线投送服务可用");
        } else if (w.associated) {
            snprintf(tbuf, sizeof(tbuf), "已连接 %s", w.ssid[0] ? w.ssid : "WLAN");
            snprintf(sbuf, sizeof(sbuf), "正在获取 IPv4 地址…");
        } else if (w.enabled) {
            snprintf(tbuf, sizeof(tbuf), "未连接无线网络");
            snprintf(sbuf, sizeof(sbuf), "点击前往 WLAN 连接以使用无线投送");
        } else {
            snprintf(tbuf, sizeof(tbuf), "WLAN 已关闭");
            snprintf(sbuf, sizeof(sbuf), "点击前往 WLAN 开启并连接网络");
        }
        lv_label_set_text(g_mc_net_title, tbuf);
        lv_label_set_text(g_mc_net_sub, sbuf);
        lv_obj_set_style_text_color(g_mc_net_sub,
            lv_color_hex(net_ready ? LIGHT_PRIMARY : LIGHT_MUTED), 0);
        if (g_mc_net_icon) {
            lv_obj_set_style_image_recolor(g_mc_net_icon,
                lv_color_hex(net_ready ? LIGHT_PRIMARY : LIGHT_MUTED), 0);
            lv_obj_set_style_image_recolor_opa(g_mc_net_icon, LV_OPA_COVER, 0);
        }
    }

    m3_switch_set(g_airplay_sw_track, g_airplay_sw_knob, ap_on);
    m3_switch_set(g_dlna_sw_track, g_dlna_sw_knob, dl_on);

    if (g_airplay_sub_lbl) {
        char sbuf[160];
        const char * s = "iPhone / iPad / Mac 隔空投送";
        uint32_t col = LIGHT_MUTED;
        if (ap_stream) {
            if (ap.title[0]) {
                snprintf(sbuf, sizeof(sbuf), "正在播放 · %s", ap.title);
                s = sbuf;
            } else {
                s = "正在接收音频 · 设备名 Shelf";
            }
            col = LIGHT_PRIMARY;
        } else if (ap_on && (ap_ready || net_ready)) {
            s = "运行中 · 等待隔空投送 (Shelf)";
            col = LIGHT_PRIMARY;
        } else if (ap_on) {
            s = "已开启 · 等待 Wi-Fi 获取 IP";
            col = 0x9A6700;
        }
        lv_label_set_text(g_airplay_sub_lbl, s);
        lv_obj_set_style_text_color(g_airplay_sub_lbl, lv_color_hex(col), 0);
    }
    if (g_airplay_icon_bg) {
        lv_obj_set_style_bg_color(g_airplay_icon_bg,
            lv_color_hex(ap_on ? 0xEAE2F8 : 0xF1ECF9), 0);
    }
    if (g_airplay_icon) {
        lv_obj_set_style_image_recolor(g_airplay_icon,
            lv_color_hex(ap_on ? LIGHT_PRIMARY : LIGHT_INK), 0);
        lv_obj_set_style_image_recolor_opa(g_airplay_icon, LV_OPA_COVER, 0);
    }

    if (g_dlna_sub_lbl) {
        char sbuf[160];
        const char * s = "网易云 / QQ 音乐 / UPnP 投送";
        uint32_t col = LIGHT_MUTED;
        if (dl_play) {
            if (dl.buffering) {
                snprintf(sbuf, sizeof(sbuf), "正在缓冲 · %s",
                         dl.title[0] ? dl.title : "DLNA 音频");
                s = sbuf;
            } else if (dl.title[0]) {
                snprintf(sbuf, sizeof(sbuf), "正在播放 · %s", dl.title);
                s = sbuf;
            } else {
                s = "正在播放投送音频";
            }
            col = LIGHT_PRIMARY;
        } else if (dl_on && (dl_ready || net_ready)) {
            s = "运行中 · 等待投送 (HiBy R1)";
            col = LIGHT_PRIMARY;
        } else if (dl_on) {
            s = "已开启 · 等待 Wi-Fi 获取 IP";
            col = 0x9A6700;
        }
        lv_label_set_text(g_dlna_sub_lbl, s);
        lv_obj_set_style_text_color(g_dlna_sub_lbl, lv_color_hex(col), 0);
    }
    if (g_dlna_icon_bg) {
        lv_obj_set_style_bg_color(g_dlna_icon_bg,
            lv_color_hex(dl_on ? 0xEAE2F8 : 0xF1ECF9), 0);
    }
    if (g_dlna_icon) {
        lv_obj_set_style_image_recolor(g_dlna_icon,
            lv_color_hex(dl_on ? LIGHT_PRIMARY : LIGHT_INK), 0);
        lv_obj_set_style_image_recolor_opa(g_dlna_icon, LV_OPA_COVER, 0);
    }

    if (g_mc_otg_sub_lbl) {
        shelf_otg_state_t ost;
        memset(&ost, 0, sizeof(ost));
        shelf_otg_get_state(&ost);
        char obuf[64];
        if (ost.count > 0)
            snprintf(obuf, sizeof(obuf), "已挂载 %d 个外接存储设备", ost.count);
        else if (ost.enabled)
            snprintf(obuf, sizeof(obuf), "已开启 · 等待接入 U 盘 / 移动硬盘");
        else
            snprintf(obuf, sizeof(obuf), "外接 U 盘 / 移动硬盘");
        lv_label_set_text(g_mc_otg_sub_lbl, obuf);
        lv_obj_set_style_text_color(g_mc_otg_sub_lbl,
            lv_color_hex(ost.count > 0 ? LIGHT_PRIMARY : LIGHT_MUTED), 0);
    }
}

static void more_conn_wifi_cb(lv_event_t * e)
{
    lv_event_stop_bubbling(e);
    nav_push(PAGE_MORE_CONN);
    request_page(PAGE_WIFI);
}

static void more_conn_otg_cb(lv_event_t * e)
{
    lv_event_stop_bubbling(e);
    nav_push(PAGE_MORE_CONN);
    request_page(PAGE_OTG);
}

static void receiver_row_cb(lv_event_t * e)
{
    lv_event_stop_bubbling(e);
    int which = (int) (intptr_t) lv_event_get_user_data(e);
    shelf_log("more_conn: toggle id=%d airplay=%d dlna=%d", which,
              shelf_airplay_is_active() ? 1 : 0, shelf_dlna_is_active() ? 1 : 0);
    bool ok = true;
    const char * msg = NULL;
    if (which == 0) {
        if (shelf_airplay_is_active()) {
            shelf_airplay_stop();
            msg = "AirPlay 已关闭";
        } else {
            ok = shelf_airplay_start("Shelf");
            msg = ok ? (shelf_dlna_network_ready()
                            ? "AirPlay 已开启，等待隔空投送"
                            : "AirPlay 已开启，等待 Wi-Fi 获取 IP")
                     : "AirPlay 开启失败";
        }
    } else {
        if (shelf_dlna_is_active()) {
            shelf_dlna_stop();
            msg = "DLNA 已关闭";
        } else {
            ok = shelf_dlna_start();
            msg = ok ? (shelf_dlna_network_ready()
                            ? "DLNA 已开启，等待设备投送"
                            : "DLNA 已开启，等待 Wi-Fi 获取 IP")
                     : "DLNA 开启失败";
        }
    }
    more_conn_refresh();
    shelf_receivers_save();
    if (msg) shelf_ui_toast(msg, ok ? 1800 : 2400);
}

static void build_more_conn_page(void)
{
    lv_obj_t * sc = build_db_scroll_page("更多连接");

    /* Top Card: Live LAN / Wi-Fi IP status banner */
    lv_obj_t * net_card = ui_obj(sc, 22, 227, 436, 80);
    lv_obj_add_flag(net_card, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(net_card, LV_OBJ_FLAG_GESTURE_BUBBLE);
    light_surface(net_card, 0xFAF9FC, 24);
    lv_obj_add_event_cb(net_card, more_conn_wifi_cb, LV_EVENT_SHORT_CLICKED, NULL);

    lv_obj_t * nbg = ui_obj(net_card, 18, 18, 44, 44);
    lv_obj_clear_flag(nbg, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_bg_color(nbg, lv_color_hex(0xF1ECF9), 0);
    lv_obj_set_style_bg_opa(nbg, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(nbg, 22, 0);
    g_mc_net_icon = light_icon(nbg, "wifi_fill", 10, 10, 24);

    g_mc_net_title = lv_label_create(net_card);
    lv_label_set_text(g_mc_net_title, "局域网状态");
    set_font(g_mc_net_title, g_font_18 ? g_font_18 : g_font_14);
    lv_label_set_long_mode(g_mc_net_title, LV_LABEL_LONG_MODE_DOTS);
    lv_obj_set_style_text_color(g_mc_net_title, lv_color_hex(LIGHT_INK), 0);
    lv_obj_set_pos(g_mc_net_title, 76, 16);
    lv_obj_set_size(g_mc_net_title, 312, 24);

    g_mc_net_sub = lv_label_create(net_card);
    lv_label_set_text(g_mc_net_sub, "正在检查网络连接…");
    set_font(g_mc_net_sub, g_font_14);
    lv_label_set_long_mode(g_mc_net_sub, LV_LABEL_LONG_MODE_DOTS);
    lv_obj_set_style_text_color(g_mc_net_sub, lv_color_hex(LIGHT_MUTED), 0);
    lv_obj_set_pos(g_mc_net_sub, 76, 44);
    lv_obj_set_size(g_mc_net_sub, 312, 20);

    lv_obj_t * nchev = light_icon(net_card, "chevron_right", 398, 28, 24);
    lv_obj_set_style_opa(nchev, 130, 0);

    /* Section 1: 无线投送 (Unified AirPlay & DLNA) */
    lv_obj_t * sec1 = lv_label_create(sc);
    lv_label_set_text(sec1, "无线投送");
    set_font(sec1, g_font_14);
    lv_obj_set_style_text_color(sec1, lv_color_hex(LIGHT_MUTED), 0);
    lv_obj_set_pos(sec1, 30, 325);

    const struct {
        const char * title;
        const char * sub;
        const char * icon;
        int id;
    } rows[2] = {
        { "AirPlay 接收", "iPhone / iPad / Mac 隔空投送", "spatial_audio", 0 },
        { "DLNA 接收", "网易云 / QQ 音乐 / UPnP 投送", "surround_sound", 1 },
    };

    for (int i = 0; i < 2; i++) {
        lv_obj_t * row = ui_obj(sc, 22, 353 + i * 104, 436, 92);
        lv_obj_add_flag(row, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_clear_flag(row, LV_OBJ_FLAG_GESTURE_BUBBLE);
        light_surface(row, 0xFAF9FC, 24);
        lv_obj_add_event_cb(row, receiver_row_cb, LV_EVENT_SHORT_CLICKED,
                            (void *) (intptr_t) rows[i].id);

        lv_obj_t * ibg = ui_obj(row, 18, 24, 44, 44);
        lv_obj_clear_flag(ibg, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_set_style_bg_color(ibg, lv_color_hex(0xF1ECF9), 0);
        lv_obj_set_style_bg_opa(ibg, LV_OPA_COVER, 0);
        lv_obj_set_style_radius(ibg, 22, 0);
        lv_obj_t * ic = light_icon(ibg, rows[i].icon, 10, 10, 24);

        lv_obj_t * title = lv_label_create(row);
        lv_label_set_text(title, rows[i].title);
        set_font(title, g_font_24 ? g_font_24 : g_font_18);
        lv_obj_set_style_text_color(title, lv_color_hex(LIGHT_INK), 0);
        lv_obj_set_pos(title, 76, 18);

        lv_obj_t * sub = lv_label_create(row);
        lv_label_set_text(sub, rows[i].sub);
        set_font(sub, g_font_14);
        lv_label_set_long_mode(sub, LV_LABEL_LONG_MODE_DOTS);
        lv_obj_set_size(sub, 274, 20);
        lv_obj_set_style_text_color(sub, lv_color_hex(LIGHT_MUTED), 0);
        lv_obj_set_pos(sub, 76, 52);

        lv_obj_t * track = NULL;
        lv_obj_t * knob = NULL;
        m3_switch_create(row, 362, 30, &track, &knob);
        lv_obj_add_flag(track, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_add_flag(knob, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_add_event_cb(track, receiver_row_cb, LV_EVENT_SHORT_CLICKED,
                            (void *) (intptr_t) rows[i].id);
        lv_obj_add_event_cb(knob, receiver_row_cb, LV_EVENT_SHORT_CLICKED,
                            (void *) (intptr_t) rows[i].id);
        if (i == 0) {
            g_airplay_sw_track = track;
            g_airplay_sw_knob = knob;
            g_airplay_sub_lbl = sub;
            g_airplay_icon_bg = ibg;
            g_airplay_icon = ic;
        } else {
            g_dlna_sw_track = track;
            g_dlna_sw_knob = knob;
            g_dlna_sub_lbl = sub;
            g_dlna_icon_bg = ibg;
            g_dlna_icon = ic;
        }
    }

    lv_obj_t * desc = lv_label_create(sc);
    lv_label_set_text(desc,
        "AirPlay、DLNA 与蓝牙 DAC 可同时开启；任意音频源开始播放时"
        "自动接管输出，且不会覆盖本地播放队列。");
    set_font(desc, g_font_12);
    lv_label_set_long_mode(desc, LV_LABEL_LONG_MODE_WRAP);
    lv_obj_set_style_text_color(desc, lv_color_hex(LIGHT_MUTED), 0);
    lv_obj_set_style_text_opa(desc, 200, 0);
    lv_obj_set_pos(desc, 30, 561);
    lv_obj_set_size(desc, 420, 48);

    /* Section 2: 有线连接 (USB OTG) */
    lv_obj_t * sec2 = lv_label_create(sc);
    lv_label_set_text(sec2, "有线连接");
    set_font(sec2, g_font_14);
    lv_obj_set_style_text_color(sec2, lv_color_hex(LIGHT_MUTED), 0);
    lv_obj_set_pos(sec2, 30, 624);

    lv_obj_t * otg_card = ui_obj(sc, 22, 652, 436, 86);
    lv_obj_add_flag(otg_card, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(otg_card, LV_OBJ_FLAG_GESTURE_BUBBLE);
    light_surface(otg_card, 0xFAF9FC, 24);
    lv_obj_add_event_cb(otg_card, more_conn_otg_cb, LV_EVENT_SHORT_CLICKED, NULL);

    lv_obj_t * obg = ui_obj(otg_card, 18, 21, 44, 44);
    lv_obj_clear_flag(obg, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_bg_color(obg, lv_color_hex(0xF1ECF9), 0);
    lv_obj_set_style_bg_opa(obg, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(obg, 22, 0);
    light_icon(obg, "usb", 10, 10, 24);

    lv_obj_t * ot = lv_label_create(otg_card);
    lv_label_set_text(ot, "USB OTG");
    set_font(ot, g_font_24 ? g_font_24 : g_font_18);
    lv_obj_set_style_text_color(ot, lv_color_hex(LIGHT_INK), 0);
    lv_obj_set_pos(ot, 76, 16);

    g_mc_otg_sub_lbl = lv_label_create(otg_card);
    lv_label_set_text(g_mc_otg_sub_lbl, "外接 U 盘 / 移动硬盘");
    set_font(g_mc_otg_sub_lbl, g_font_14);
    lv_label_set_long_mode(g_mc_otg_sub_lbl, LV_LABEL_LONG_MODE_DOTS);
    lv_obj_set_style_text_color(g_mc_otg_sub_lbl, lv_color_hex(LIGHT_MUTED), 0);
    lv_obj_set_pos(g_mc_otg_sub_lbl, 76, 49);
    lv_obj_set_size(g_mc_otg_sub_lbl, 310, 20);

    lv_obj_t * ochev = light_icon(otg_card, "chevron_right", 398, 31, 24);
    lv_obj_set_style_opa(ochev, 130, 0);

    ui_obj(sc, 0, 756, 1, 48);
    more_conn_refresh();
}

static void build_otg_page(void)
{
    g_otg_scroll = build_db_scroll_page("USB OTG");

    lv_obj_t * toggle = ui_obj(g_otg_scroll, 22, 227, 436, 77);
    lv_obj_add_flag(toggle, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(toggle, LV_OBJ_FLAG_GESTURE_BUBBLE);
    light_surface(toggle, 0xFAF9FC, 24);
    lv_obj_add_event_cb(toggle, otg_toggle_cb, LV_EVENT_SHORT_CLICKED, NULL);
    lv_obj_t * t1 = lv_label_create(toggle);
    lv_label_set_text(t1, "读取外接存储");
    set_font(t1, g_font_24 ? g_font_24 : g_font_18);
    lv_obj_set_style_text_color(t1, lv_color_hex(LIGHT_INK), 0);
    lv_obj_set_pos(t1, 22, 22);
    m3_switch_create(toggle, 362, 22, &g_otg_sw_track, &g_otg_sw_knob);

    g_otg_lower = ui_obj(g_otg_scroll, 0, 318, SHELF_W, 280);
    lv_obj_clear_flag(g_otg_lower, LV_OBJ_FLAG_CLICKABLE);

    lv_obj_t * hint = lv_label_create(g_otg_lower);
    lv_label_set_text(hint, "NormalDRP 主机模式，支持 FAT32 / exFAT；挂载后可在「文件 → 存储卡」打开 USB1… 目录。");
    set_font(hint, g_font_14);
    lv_label_set_long_mode(hint, LV_LABEL_LONG_MODE_WRAP);
    lv_obj_set_style_text_color(hint, lv_color_hex(LIGHT_MUTED), 0);
    lv_obj_set_pos(hint, 28, 0);
    lv_obj_set_size(hint, 424, 52);

    lv_obj_t * rescan = ui_obj(g_otg_lower, 22, 64, 132, 44);
    lv_obj_add_flag(rescan, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_bg_color(rescan, lv_color_hex(LIGHT_PRIMARY), 0);
    lv_obj_set_style_bg_opa(rescan, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(rescan, 22, 0);
    lv_obj_add_event_cb(rescan, otg_rescan_cb, LV_EVENT_SHORT_CLICKED, NULL);
    lv_obj_t * rl = lv_label_create(rescan);
    lv_label_set_text(rl, "重新扫描");
    set_font(rl, g_font_14);
    lv_obj_set_style_text_color(rl, lv_color_white(), 0);
    lv_obj_center(rl);

    g_otg_status_lbl = lv_label_create(g_otg_lower);
    lv_label_set_text(g_otg_status_lbl, "");
    set_font(g_otg_status_lbl, g_font_12);
    lv_label_set_long_mode(g_otg_status_lbl, LV_LABEL_LONG_MODE_DOTS);
    lv_obj_set_style_text_color(g_otg_status_lbl, lv_color_hex(LIGHT_MUTED), 0);
    lv_obj_set_pos(g_otg_status_lbl, 168, 76);
    lv_obj_set_size(g_otg_status_lbl, 290, 22);

    g_otg_list = ui_obj(g_otg_lower, 22, 124, 436, 120);
    lv_obj_clear_flag(g_otg_list, LV_OBJ_FLAG_CLICKABLE);

    g_otg_sig = 0;
    otg_refresh_ui(true);
}


static void lock_refresh_ui(bool animate)
{
    bool master = shelf_lockscreen_master_get();
    bool auto_sleep = shelf_lockscreen_enabled_get();
    bool m_on = shelf_lockscreen_music_enabled_get();
    int cs = shelf_lockscreen_clock_style_get();
    int ms = shelf_lockscreen_music_style_get();

    m3_switch_set(g_lock_master_track, g_lock_master_knob, master);
    m3_switch_set(g_lock_sw_track, g_lock_sw_knob, auto_sleep);
    m3_switch_set(g_lock_music_track, g_lock_music_knob, m_on);

    if (g_lock_lower) {
        int h = m_on ? 580 : 416;
        if (!animate) {
            g_lock_lower_open = master;
            m3_expand_animate(g_lock_lower, master, h, false);
        } else if (master != g_lock_lower_open) {
            g_lock_lower_open = master;
            m3_expand_animate(g_lock_lower, master, h, true);
        } else if (master) {
            lv_obj_set_height(g_lock_lower, h);
        }
    }
    if (g_lock_music_panel) {
        if (!animate) {
            g_lock_music_open = m_on;
            m3_expand_animate(g_lock_music_panel, m_on, 162, false);
        } else if (m_on != g_lock_music_open) {
            g_lock_music_open = m_on;
            m3_expand_animate(g_lock_music_panel, m_on, 162, true);
        }
    }
    for (int i = 0; i < SHELF_LS_CLOCK_STYLE_COUNT; i++) {
        if (!g_lock_clock_cards[i]) continue;
        bool act = (i == cs);
        lv_obj_set_style_border_width(g_lock_clock_cards[i], act ? 3 : 0, 0);
        lv_obj_set_style_border_color(g_lock_clock_cards[i], lv_color_hex(LIGHT_PRIMARY), 0);
    }
    for (int i = 0; i < SHELF_LS_MUSIC_STYLE_COUNT; i++) {
        if (!g_lock_music_cards[i]) continue;
        bool act = (i == ms);
        lv_obj_set_style_border_width(g_lock_music_cards[i], act ? 3 : 0, 0);
        lv_obj_set_style_border_color(g_lock_music_cards[i], lv_color_hex(LIGHT_PRIMARY), 0);
    }
}

static void lock_master_cb(lv_event_t * e)
{
    lv_event_stop_bubbling(e);
    shelf_lockscreen_master_set(!shelf_lockscreen_master_get());
    lock_refresh_ui(true);
}

static void lock_toggle_cb(lv_event_t * e)
{
    lv_event_stop_bubbling(e);
    shelf_lockscreen_set_enabled(!shelf_lockscreen_enabled_get());
    lock_refresh_ui(false);
}

static void lock_music_toggle_cb(lv_event_t * e)
{
    lv_event_stop_bubbling(e);
    shelf_lockscreen_music_enabled_set(!shelf_lockscreen_music_enabled_get());
    lock_refresh_ui(true);
}

static void lock_clock_style_cb(lv_event_t * e)
{
    lv_event_stop_bubbling(e);
    int style = (int) (intptr_t) lv_event_get_user_data(e);
    shelf_lockscreen_clock_style_set(style);
    lock_refresh_ui(false);
}

static void lock_music_style_cb(lv_event_t * e)
{
    lv_event_stop_bubbling(e);
    int style = (int) (intptr_t) lv_event_get_user_data(e);
    shelf_lockscreen_music_style_set(style);
    lock_refresh_ui(false);
}

static void lock_now_cb(lv_event_t * e)
{
    lv_event_stop_bubbling(e);
    shelf_ime_hide();
    shelf_lockscreen_lock_now();
}

static void build_lock_page(void)
{
    lv_obj_t * sc = build_db_scroll_page("锁屏");
    memset(g_lock_clock_cards, 0, sizeof(g_lock_clock_cards));
    memset(g_lock_music_cards, 0, sizeof(g_lock_music_cards));

    /* Card 1: 开启锁屏 */
    lv_obj_t * c1 = ui_obj(sc, 22, 220, 436, 76);
    lv_obj_add_flag(c1, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(c1, LV_OBJ_FLAG_GESTURE_BUBBLE);
    light_surface(c1, 0xFAF9FC, 24);
    lv_obj_add_event_cb(c1, lock_master_cb, LV_EVENT_SHORT_CLICKED, NULL);
    lv_obj_t * t1 = lv_label_create(c1);
    lv_label_set_text(t1, "开启锁屏");
    set_font(t1, g_font_24 ? g_font_24 : g_font_18);
    lv_obj_set_style_text_color(t1, lv_color_hex(LIGHT_INK), 0);
    lv_obj_set_pos(t1, 22, 22);
    m3_switch_create(c1, 362, 22, &g_lock_master_track, &g_lock_master_knob);

    /* Expandable lower container */
    g_lock_lower = ui_obj(sc, 0, 312, SHELF_W, 580);
    lv_obj_clear_flag(g_lock_lower, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(g_lock_lower, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_style_clip_corner(g_lock_lower, true, 0);

    /* Card 2: 熄屏时自动锁定 */
    lv_obj_t * c2 = ui_obj(g_lock_lower, 22, 0, 436, 76);
    lv_obj_add_flag(c2, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(c2, LV_OBJ_FLAG_GESTURE_BUBBLE);
    light_surface(c2, 0xFAF9FC, 24);
    lv_obj_add_event_cb(c2, lock_toggle_cb, LV_EVENT_SHORT_CLICKED, NULL);
    lv_obj_t * t2 = lv_label_create(c2);
    lv_label_set_text(t2, "熄屏时自动锁定");
    set_font(t2, g_font_24 ? g_font_24 : g_font_18);
    lv_obj_set_style_text_color(t2, lv_color_hex(LIGHT_INK), 0);
    lv_obj_set_pos(t2, 22, 22);
    m3_switch_create(c2, 362, 22, &g_lock_sw_track, &g_lock_sw_knob);

    /* Section: 时钟样式 (horizontal swipeable preview strip) */
    lv_obj_t * sec_c = lv_label_create(g_lock_lower);
    lv_label_set_text(sec_c, "时钟样式");
    set_font(sec_c, g_font_24 ? g_font_24 : g_font_18);
    lv_obj_set_style_text_color(sec_c, lv_color_hex(LIGHT_INK), 0);
    lv_obj_set_pos(sec_c, 28, 96);

    lv_obj_t * hclock = lv_obj_create(g_lock_lower);
    lv_obj_remove_style_all(hclock);
    lv_obj_set_pos(hclock, 0, 136);
    lv_obj_set_size(hclock, SHELF_W, 152);
    lv_obj_add_flag(hclock, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_clear_flag(hclock, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_set_scroll_dir(hclock, LV_DIR_HOR);
    lv_obj_set_scrollbar_mode(hclock, LV_SCROLLBAR_MODE_OFF);
    lv_obj_set_flex_flow(hclock, LV_FLEX_FLOW_ROW);
    lv_obj_set_style_pad_left(hclock, 22, 0);
    lv_obj_set_style_pad_right(hclock, 22, 0);
    lv_obj_set_style_pad_column(hclock, 14, 0);

    static const char * const c_names[SHELF_LS_CLOCK_STYLE_COUNT] = {
        "中央经典", "中央轻盈", "中央双行", "左下极简"
    };
    for (int i = 0; i < SHELF_LS_CLOCK_STYLE_COUNT; i++) {
        lv_obj_t * card = lv_obj_create(hclock);
        lv_obj_remove_style_all(card);
        lv_obj_set_size(card, 196, 142);
        light_surface(card, 0xFAF9FC, 24);
        lv_obj_add_flag(card, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_clear_flag(card, LV_OBJ_FLAG_GESTURE_BUBBLE);
        lv_obj_add_event_cb(card, lock_clock_style_cb, LV_EVENT_SHORT_CLICKED,
                            (void *) (intptr_t) i);
        g_lock_clock_cards[i] = card;

        lv_obj_t * mini = ui_obj(card, 10, 10, 176, 94);
        lv_obj_clear_flag(mini, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_set_style_bg_color(mini, lv_color_hex(0x1C284A), 0);
        lv_obj_set_style_bg_grad_color(mini, lv_color_hex(0x0D1020), 0);
        lv_obj_set_style_bg_grad_dir(mini, LV_GRAD_DIR_VER, 0);
        lv_obj_set_style_bg_opa(mini, LV_OPA_COVER, 0);
        lv_obj_set_style_radius(mini, 16, 0);

        lv_obj_t * ct = lv_label_create(mini);
        lv_label_set_text(ct, i == SHELF_LS_CLOCK_CENTER_STACKED ? "09\n41" : "09:41");
        set_font(ct, i == SHELF_LS_CLOCK_CENTER_LIGHT ? g_font_24 : (g_font_30 ? g_font_30 : g_font_24));
        lv_obj_set_style_text_color(ct, lv_color_white(), 0);
        lv_obj_set_style_text_align(ct, i == SHELF_LS_CLOCK_BOTTOM_LEFT ? LV_TEXT_ALIGN_LEFT : LV_TEXT_ALIGN_CENTER, 0);
        if (i == SHELF_LS_CLOCK_BOTTOM_LEFT) {
            lv_obj_set_pos(ct, 12, 48);
            lv_obj_set_width(ct, 152);
        } else {
            lv_obj_set_pos(ct, 0, i == SHELF_LS_CLOCK_CENTER_STACKED ? 10 : 28);
            lv_obj_set_width(ct, 176);
        }

        lv_obj_t * cn = lv_label_create(card);
        lv_label_set_text(cn, c_names[i]);
        set_font(cn, g_font_14);
        lv_obj_set_style_text_color(cn, lv_color_hex(LIGHT_INK), 0);
        lv_obj_set_style_text_align(cn, LV_TEXT_ALIGN_CENTER, 0);
        lv_obj_set_pos(cn, 0, 112);
        lv_obj_set_width(cn, 196);
    }

    /* Section: 音乐卡片样式 */
    lv_obj_t * sec_m = lv_label_create(g_lock_lower);
    lv_label_set_text(sec_m, "音乐卡片样式");
    set_font(sec_m, g_font_24 ? g_font_24 : g_font_18);
    lv_obj_set_style_text_color(sec_m, lv_color_hex(LIGHT_INK), 0);
    lv_obj_set_pos(sec_m, 28, 304);

    lv_obj_t * c3 = ui_obj(g_lock_lower, 22, 344, 436, 72);
    lv_obj_add_flag(c3, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(c3, LV_OBJ_FLAG_GESTURE_BUBBLE);
    light_surface(c3, 0xFAF9FC, 24);
    lv_obj_add_event_cb(c3, lock_music_toggle_cb, LV_EVENT_SHORT_CLICKED, NULL);
    lv_obj_t * t3 = lv_label_create(c3);
    lv_label_set_text(t3, "开启音乐卡片");
    set_font(t3, g_font_24 ? g_font_24 : g_font_18);
    lv_obj_set_style_text_color(t3, lv_color_hex(LIGHT_INK), 0);
    lv_obj_set_pos(t3, 22, 20);
    m3_switch_create(c3, 362, 20, &g_lock_music_track, &g_lock_music_knob);

    /* Expandable music card preview carousel */
    g_lock_music_panel = ui_obj(g_lock_lower, 0, 428, SHELF_W, 162);
    lv_obj_clear_flag(g_lock_music_panel, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(g_lock_music_panel, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_style_clip_corner(g_lock_music_panel, true, 0);

    lv_obj_t * hmusic = lv_obj_create(g_lock_music_panel);
    lv_obj_remove_style_all(hmusic);
    lv_obj_set_pos(hmusic, 0, 0);
    lv_obj_set_size(hmusic, SHELF_W, 152);
    lv_obj_add_flag(hmusic, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_clear_flag(hmusic, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_set_scroll_dir(hmusic, LV_DIR_HOR);
    lv_obj_set_scrollbar_mode(hmusic, LV_SCROLLBAR_MODE_OFF);
    lv_obj_set_flex_flow(hmusic, LV_FLEX_FLOW_ROW);
    lv_obj_set_style_pad_left(hmusic, 22, 0);
    lv_obj_set_style_pad_right(hmusic, 22, 0);
    lv_obj_set_style_pad_column(hmusic, 14, 0);

    static const char * const m_names[SHELF_LS_MUSIC_STYLE_COUNT] = {
        "封面卡片", "宽版封面", "透明悬浮", "毛玻璃·封面", "毛玻璃·纯净"
    };
    for (int i = 0; i < SHELF_LS_MUSIC_STYLE_COUNT; i++) {
        lv_obj_t * card = lv_obj_create(hmusic);
        lv_obj_remove_style_all(card);
        lv_obj_set_size(card, 212, 142);
        light_surface(card, 0xFAF9FC, 24);
        lv_obj_add_flag(card, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_clear_flag(card, LV_OBJ_FLAG_GESTURE_BUBBLE);
        lv_obj_add_event_cb(card, lock_music_style_cb, LV_EVENT_SHORT_CLICKED,
                            (void *) (intptr_t) i);
        g_lock_music_cards[i] = card;

        /* Mini lockscreen dark backdrop */
        lv_obj_t * bg = ui_obj(card, 10, 10, 192, 94);
        lv_obj_clear_flag(bg, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_set_style_bg_color(bg, lv_color_hex(0x1C284A), 0);
        lv_obj_set_style_bg_opa(bg, LV_OPA_COVER, 0);
        lv_obj_set_style_radius(bg, 16, 0);

        /* Mini representation of each of the 5 music card styles */
        if (i == SHELF_LS_MUSIC_COVER || i == SHELF_LS_MUSIC_COVER_WIDE) {
            bool wide = (i == SHELF_LS_MUSIC_COVER_WIDE);
            lv_obj_t * mc = ui_obj(bg, wide ? 8 : 18, wide ? 12 : 18, wide ? 176 : 156, wide ? 70 : 58);
            lv_obj_clear_flag(mc, LV_OBJ_FLAG_CLICKABLE);
            lv_obj_set_style_bg_color(mc, lv_color_hex(0x46326E), 0);
            lv_obj_set_style_bg_grad_color(mc, lv_color_hex(0x161126), 0);
            lv_obj_set_style_bg_grad_dir(mc, LV_GRAD_DIR_VER, 0);
            lv_obj_set_style_bg_opa(mc, LV_OPA_COVER, 0);
            lv_obj_set_style_radius(mc, 12, 0);
            lv_obj_t * t = lv_label_create(mc);
            lv_label_set_text(t, wide ? "夜曲 · 周杰伦" : "夜曲");
            set_font(t, g_font_12);
            lv_obj_set_style_text_color(t, lv_color_white(), 0);
            lv_obj_set_pos(t, 10, 10);
            lv_obj_t * pp = ui_obj(mc, (wide ? 176 : 156) - 34, 10, 24, 18);
            lv_obj_clear_flag(pp, LV_OBJ_FLAG_CLICKABLE);
            lv_obj_set_style_bg_color(pp, lv_color_hex(0xF6DCE6), 0);
            lv_obj_set_style_bg_opa(pp, LV_OPA_COVER, 0);
            lv_obj_set_style_radius(pp, 9, 0);
        } else if (i == SHELF_LS_MUSIC_GLASS_BAR) {
            lv_obj_t * mc = ui_obj(bg, 12, 28, 168, 38);
            lv_obj_clear_flag(mc, LV_OBJ_FLAG_CLICKABLE);
            lv_obj_set_style_bg_color(mc, lv_color_white(), 0);
            lv_obj_set_style_bg_opa(mc, 36, 0);
            lv_obj_set_style_border_width(mc, 1, 0);
            lv_obj_set_style_border_color(mc, lv_color_white(), 0);
            lv_obj_set_style_border_opa(mc, 70, 0);
            lv_obj_set_style_radius(mc, 19, 0);
            lv_obj_t * t = lv_label_create(mc);
            lv_label_set_text(t, "夜曲   ⏮ ⏸ ⏭");
            set_font(t, g_font_12);
            lv_obj_set_style_text_color(t, lv_color_white(), 0);
            lv_obj_center(t);
        } else if (i == SHELF_LS_MUSIC_BLUR_COVER) {
            lv_obj_t * mc = ui_obj(bg, 12, 16, 168, 62);
            lv_obj_clear_flag(mc, LV_OBJ_FLAG_CLICKABLE);
            lv_obj_set_style_bg_color(mc, lv_color_hex(0x28213D), 0);
            lv_obj_set_style_bg_opa(mc, 210, 0);
            lv_obj_set_style_radius(mc, 14, 0);
            lv_obj_t * th = ui_obj(mc, 10, 11, 40, 40);
            lv_obj_clear_flag(th, LV_OBJ_FLAG_CLICKABLE);
            lv_obj_set_style_bg_color(th, lv_color_hex(0x7C5CC4), 0);
            lv_obj_set_style_bg_opa(th, LV_OPA_COVER, 0);
            lv_obj_set_style_radius(th, 8, 0);
            lv_obj_t * t = lv_label_create(mc);
            lv_label_set_text(t, "夜曲\n⏮  ⏸  ⏭");
            set_font(t, g_font_12);
            lv_obj_set_style_text_color(t, lv_color_white(), 0);
            lv_obj_set_pos(t, 58, 12);
        } else {
            lv_obj_t * mc = ui_obj(bg, 12, 16, 168, 62);
            lv_obj_clear_flag(mc, LV_OBJ_FLAG_CLICKABLE);
            lv_obj_set_style_bg_color(mc, lv_color_hex(0x28213D), 0);
            lv_obj_set_style_bg_opa(mc, 215, 0);
            lv_obj_set_style_radius(mc, 14, 0);
            lv_obj_t * t = lv_label_create(mc);
            lv_label_set_text(t, "夜曲\n⏮  ⏸  ⏭");
            set_font(t, g_font_12);
            lv_obj_set_style_text_color(t, lv_color_white(), 0);
            lv_obj_set_style_text_align(t, LV_TEXT_ALIGN_CENTER, 0);
            lv_obj_center(t);
        }

        lv_obj_t * mn = lv_label_create(card);
        lv_label_set_text(mn, m_names[i]);
        set_font(mn, g_font_14);
        lv_obj_set_style_text_color(mn, lv_color_hex(LIGHT_INK), 0);
        lv_obj_set_style_text_align(mn, LV_TEXT_ALIGN_CENTER, 0);
        lv_obj_set_pos(mn, 0, 112);
        lv_obj_set_width(mn, 212);
    }

    /* Quick preview / lock now button at bottom */
    lv_obj_t * now = ui_obj(sc, 22, 916, 436, 56);
    lv_obj_add_flag(now, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(now, LV_OBJ_FLAG_GESTURE_BUBBLE);
    light_surface(now, LIGHT_PRIMARY, 28);
    lv_obj_add_event_cb(now, lock_now_cb, LV_EVENT_SHORT_CLICKED, NULL);
    lv_obj_t * nt = lv_label_create(now);
    lv_label_set_text(nt, "立即锁屏预览");
    set_font(nt, g_font_18 ? g_font_18 : g_font_14);
    lv_obj_set_style_text_color(nt, lv_color_white(), 0);
    lv_obj_center(nt);
    ui_obj(sc, 0, 990, 1, 48);

    lock_refresh_ui(false);
}

static void app_settings_tick(void)
{
    if (g_page == PAGE_WIFI) {
        wifi_refresh_ui(false);
        return;
    }
    if (g_page == PAGE_BT || g_page == PAGE_BT_DAC || g_page == PAGE_BT_CODEC) {
        bt_refresh_ui(false);
        return;
    }
    if (g_page == PAGE_OTG) {
        // Refresh state if the global poll mounted/unmounted a drive.
        otg_refresh_ui(false);
        return;
    }
    if (g_page == PAGE_MORE_CONN) {
        uint32_t now = lv_tick_get();
        if (now - g_last_refresh >= 500) {
            g_last_refresh = now;
            more_conn_refresh();
        }
        return;
    }
    if (g_page == PAGE_DEV_ADB || g_page == PAGE_STORAGE || g_page == PAGE_MTP) {
        uint32_t now = lv_tick_get();
        if (now - g_last_refresh >= 250) {
            g_last_refresh = now;
            if (g_page == PAGE_DEV_ADB) adb_refresh_ui(false);
            else if (g_page == PAGE_STORAGE) storage_refresh_ui(false);
            else mtp_refresh_ui(false);
        }
        return;
    }
    if (g_page == PAGE_REGION) {
        uint32_t now = lv_tick_get();
        if (now - g_last_refresh >= 500) {
            g_last_refresh = now;
            time_page_refresh(false);
        }
        return;
    }
    if (g_page == PAGE_VOLUME) {
        uint32_t now = lv_tick_get();
        if (now - g_last_refresh >= 250) {
            g_last_refresh = now;
            volume_ui_refresh(false);
        }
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
    lv_obj_t * sc = g_cur_scroll ? g_cur_scroll : g_set_scroll;
    if (!sc) return;
    lv_obj_scroll_to_y(sc, y, LV_ANIM_OFF);
    shelf_log("settings UI: preview scroll y=%d",
              (int) lv_obj_get_scroll_y(sc));
}

void shelf_settings_preview_page(const char * name)
{
    if (!name) return;
    int target = PAGE_ROOT;
    if (strcmp(name, "personalize") == 0) target = PAGE_PERSONALIZE;
    else if (strcmp(name, "lyrics") == 0) target = PAGE_LYRICS;
    else if (strcmp(name, "dev-cover") == 0) target = PAGE_DEV_COVER_LOAD;
    else if (strcmp(name, "dev-perf") == 0) target = PAGE_DEV_PERF;
    else if (strcmp(name, "dev-adb") == 0) target = PAGE_DEV_ADB;
    else if (strcmp(name, "storage") == 0) target = PAGE_STORAGE;
    else if (strcmp(name, "mtp") == 0) target = PAGE_MTP;
    else if (strcmp(name, "fx-cf") == 0) target = PAGE_FX_CF;
    else if (strcmp(name, "bt") == 0) target = PAGE_BT;
    else if (strcmp(name, "bt-dac") == 0) target = PAGE_BT_DAC;
    else if (strcmp(name, "bt-settings") == 0) target = PAGE_BT_SETTINGS;
    else if (strcmp(name, "bt-codec") == 0) { g_bt_codec_is_source = false; target = PAGE_BT_CODEC; }
    else if (strcmp(name, "lock") == 0) target = PAGE_LOCK;
    else if (strcmp(name, "wps") == 0) target = PAGE_WPS;
    else if (strcmp(name, "persist") == 0) target = PAGE_PERSIST;
    else if (strcmp(name, "persist-app") == 0) { g_persist_app_idx = 0; target = PAGE_PERSIST_APP; }
    else if (strcmp(name, "persist-item") == 0) { g_persist_app_idx = 0; g_persist_item_idx = 0; target = PAGE_PERSIST_ITEM; }
    else if (strcmp(name, "wifi") == 0) target = PAGE_WIFI;
    else if (strcmp(name, "wifi-settings") == 0) target = PAGE_WIFI_SETTINGS;
    else if (strcmp(name, "more-conn") == 0 || strcmp(name, "receivers") == 0) target = PAGE_MORE_CONN;
    else if (strcmp(name, "sound") == 0) target = PAGE_AUDIO_MENU;
    else if (strcmp(name, "volume") == 0) target = PAGE_VOLUME;
    else if (strcmp(name, "gain") == 0) target = PAGE_GAIN_MODE;
    else if (strcmp(name, "display") == 0) target = PAGE_DISPLAY;
    else if (strcmp(name, "eq-menu") == 0) target = PAGE_EQ_MENU;
    else if (strcmp(name, "region") == 0 || strcmp(name, "time") == 0) target = PAGE_REGION;
    else if (strcmp(name, "time-manual") == 0) target = PAGE_TIME_MANUAL;
    else if (strcmp(name, "timezones") == 0) target = PAGE_TIMEZONE_LIST;
    else if (strcmp(name, "personalize-more") == 0) target = PAGE_PERSONALIZE_MORE;
    g_nav_reverse = false;
    if (g_page == target) g_page = -1;
    request_page(target);
}
#endif
