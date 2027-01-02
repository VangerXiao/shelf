#define _GNU_SOURCE
#include "shelf_light.h"
#include "src/core/lv_refr.h"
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
#include "shelf_eq.h"
#include "shelf_eq_ui.h"
#include "shelf_fx_ui.h"
#include "shelf_ime.h"
#include "shelf_lockscreen.h"
#include "shelf_oobe.h"
#include "shelf_keys.h"
#include "shelf_music_style.h"
#include "shelf_timezone.h"
#include "shelf_otg.h"
#include "shelf_wifi.h"
#include "shelf_wps.h"
#include "shelf_wps_xml.h"
#include "shelf_image.h"
#include "shelf_wallpaper.h"
#include "shelf_icon.h"
#include "shelf_lyrics.h"
#include "shelf_lyrics_view.h"
#include "shelf_persist.h"
#include "shelf_services.h"
#include "shelf_power.h"
#include "shelf_crash.h"
#include "shelf_update.h"
#include "shelf_uninstall.h"
#include "shelf_multiboot.h"
#include "shelf_license_data.h"
#include "shelf_about_art.h"
#include "misc/cache/instance/lv_image_cache.h"

#include <dirent.h>
#include <pthread.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/statvfs.h>
#include <sys/utsname.h>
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
    PAGE_KEY_ACTION,
    PAGE_WIFI,
    PAGE_WIFI_SETTINGS,
    PAGE_BT,
    PAGE_BT_DAC,
    PAGE_BT_SETTINGS,
    PAGE_BT_CODEC,
    PAGE_OTG,
    PAGE_MORE_CONN,
    PAGE_LOCK,
    PAGE_WALLPAPER,
    PAGE_PERSONALIZE,
    PAGE_PERSONALIZE_MORE,
    PAGE_CC_STYLE,
    PAGE_REGION,
    PAGE_TIME_MANUAL,
    PAGE_TIMEZONE_LIST,
    PAGE_LANGUAGE,
    PAGE_IME,
    PAGE_SYSTEM_UPDATE_MENU,
    PAGE_SYSTEM_UPDATE,
    PAGE_RESET_ARIAOS,
    PAGE_UNINSTALL,
    PAGE_UNINSTALL_PREPARE,
    PAGE_UNINSTALL_DENIED,
    PAGE_UNINSTALL_PROGRESS,
    PAGE_MULTIBOOT,
    PAGE_MULTIBOOT_DETAIL,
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
    PAGE_DEV_BG_APPS,
    PAGE_DEV_ADB,
    PAGE_STORAGE,
    PAGE_MTP,
    PAGE_USB_DAC_RATE,
    PAGE_UI_TRANSITION,
    PAGE_ICON_PACKS,
    PAGE_ABOUT,
    PAGE_ABOUT_SUPPORT,
    PAGE_LICENSE,
    PAGE_LICENSE_PROJECT,
    PAGE_LICENSE_DOC,
    PAGE_LICENSE_SPONSOR,
    PAGE_LICENSE_LINK,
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
static lv_obj_t * g_hide_labels_track;
static lv_obj_t * g_hide_labels_knob;
static bool g_more_ui_updating;
static lv_obj_t * g_region_rows[40];
static lv_obj_t * g_region_marks[40];
static lv_obj_t * g_time_hero_clock;
static lv_obj_t * g_time_hero_date;
static lv_obj_t * g_ntp_auto_track;
static lv_obj_t * g_ntp_auto_knob;
static lv_obj_t * g_ntp_sync_panel;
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
static lv_obj_t * g_gain_mode_dots[3];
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
static lv_obj_t * g_display_tap_wake_track;
static lv_obj_t * g_display_tap_wake_knob;
static bool g_display_ui_updating;
static lv_obj_t * g_rgain_rows[3];
static lv_obj_t * g_rgain_marks[3];
static lv_obj_t * g_rgain_radios[3];
static lv_obj_t * g_rgain_dots[3];
static lv_obj_t * g_output_rows[3];
static lv_obj_t * g_output_marks[3];
static lv_obj_t * g_output_subs[3];
static lv_obj_t * g_output_title_lbls[3];
static lv_obj_t * g_output_radios[3];
static lv_obj_t * g_output_dots[3];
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
#define MAX_WP_PREV_THUMBS 12
static uint16_t * g_wp_thumb_px[MAX_WP_PREV_THUMBS];
static lv_image_dsc_t g_wp_thumb_dsc[MAX_WP_PREV_THUMBS];
static int g_wp_thumb_count;
static int g_wp_apply_target = 0; /* 0=home, 1=lock */
static lv_obj_t * g_wp_seg_btn[2];
static lv_obj_t * g_wp_seg_lbl[2];
static lv_obj_t * g_wp_prev_card[2];
static lv_obj_t * g_wp_prev_img[2];
static lv_obj_t * g_wp_prev_src[2];
static lv_obj_t * g_wp_preset_box[10];
static lv_obj_t * g_wp_preset_chk[10];
static lv_obj_t * g_wp_preset_lbl[10];
static int g_wp_preset_count_ui;
static lv_obj_t * g_wp_busy_overlay;
static lv_timer_t * g_wp_apply_timer;
static pthread_mutex_t g_wp_async_mu = PTHREAD_MUTEX_INITIALIZER;
static struct {
    bool busy;
    bool done;
    int kind;
    char preset_id[64];
    uint16_t * pixels;
} g_wp_async;
static lv_obj_t * g_key_rows[SHELF_KEY_COUNT][3];
static lv_obj_t * g_key_action_labels[SHELF_KEY_COUNT][3];
static lv_obj_t * g_search_ta;
static lv_obj_t * g_search_results;
static lv_obj_t * g_root_groups;
static lv_obj_t * g_set_scroll;
static const unsigned g_artist_pill_bits[10] = {
    SHELF_ARTIST_SEP_SEMICOLON, SHELF_ARTIST_SEP_SLASH, SHELF_ARTIST_SEP_AMPERSAND,
    SHELF_ARTIST_SEP_COMMA, SHELF_ARTIST_SEP_IDEO_COMMA, SHELF_ARTIST_SEP_FEAT,
    SHELF_ARTIST_SEP_X, SHELF_ARTIST_SEP_PLUS, SHELF_ARTIST_SEP_WITH,
    SHELF_ARTIST_SEP_AND,
};
static const char * const g_artist_pill_labels[10] = {
    "；", "/", "&", "，", "、", "feat.", "x", "+", "with", "and",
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
static lv_obj_t * g_dev_vis_sw_track;
static lv_obj_t * g_dev_vis_sw_knob;
static lv_obj_t * g_dev_perf_sw_track;
static lv_obj_t * g_dev_perf_sw_knob;
static lv_obj_t * g_dev_bg_pills[7];
static lv_obj_t * g_dev_bg_lbls[7];
static lv_obj_t * g_dev_bg_status_lbl;
static lv_obj_t * g_dev_bg_mem_lbl;
static lv_obj_t * g_adb_sw_track;
static lv_obj_t * g_adb_sw_knob;
static lv_obj_t * g_adb_status_lbl;
static uint32_t g_adb_sig;
static lv_obj_t * g_storage_status_lbl;
static lv_obj_t * g_mtp_dac_card;
static lv_obj_t * g_mtp_dac_sw_track;
static lv_obj_t * g_mtp_dac_sw_knob;
static lv_obj_t * g_mtp_rate_row;
static lv_obj_t * g_mtp_rate_val_lbl;
static lv_obj_t * g_mtp_mtp_card;
static lv_obj_t * g_mtp_mtp_sw_track;
static lv_obj_t * g_mtp_mtp_sw_knob;
static lv_obj_t * g_mtp_otg_card;
static lv_obj_t * g_mtp_otg_sw_track;
static lv_obj_t * g_mtp_otg_sw_knob;
static lv_obj_t * g_mtp_adb_note;
static lv_obj_t * g_mtp_status_lbl;
static uint32_t g_mtp_sig;
static bool g_mtp_rate_open;
static lv_obj_t * g_mtp_rate_pills[SHELF_MTP_RATE_COUNT];
static lv_obj_t * g_mtp_rate_lbls[SHELF_MTP_RATE_COUNT];
static lv_obj_t * g_mtp_rate_radios[SHELF_MTP_RATE_COUNT];
static lv_obj_t * g_mtp_rate_dots[SHELF_MTP_RATE_COUNT];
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
static bool g_force_rebuild;
static lv_obj_t * g_display_dark_track;
static lv_obj_t * g_display_dark_knob;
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
static void build_language_page(void);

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
    g_hide_labels_track = NULL;
    g_hide_labels_knob = NULL;
    g_more_ui_updating = false;
    memset(g_region_rows, 0, sizeof(g_region_rows));
    memset(g_region_marks, 0, sizeof(g_region_marks));
    g_time_hero_clock = NULL;
    g_time_hero_date = NULL;
    g_ntp_auto_track = NULL;
    g_ntp_auto_knob = NULL;
    g_ntp_sync_panel = NULL;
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
        g_gain_mode_dots[i] = NULL;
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
    g_display_tap_wake_track = NULL;
    g_display_tap_wake_knob = NULL;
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
    for (int i = 0; i < MAX_WP_PREV_THUMBS; i++) {
        if (g_wp_thumb_px[i]) {
            lv_image_cache_drop(&g_wp_thumb_dsc[i]);
            free(g_wp_thumb_px[i]);
            g_wp_thumb_px[i] = NULL;
        }
        memset(&g_wp_thumb_dsc[i], 0, sizeof(g_wp_thumb_dsc[i]));
    }
    g_wp_thumb_count = 0;
    for (int i = 0; i < 2; i++) {
        g_wp_seg_btn[i] = NULL;
        g_wp_seg_lbl[i] = NULL;
        g_wp_prev_card[i] = NULL;
        g_wp_prev_img[i] = NULL;
        g_wp_prev_src[i] = NULL;
    }
    for (int i = 0; i < 10; i++) {
        g_wp_preset_box[i] = NULL;
        g_wp_preset_chk[i] = NULL;
        g_wp_preset_lbl[i] = NULL;
    }
    g_wp_preset_count_ui = 0;
    g_wp_busy_overlay = NULL;
}

static void build_wps_page(void);
static void build_wps_xml_page(void);
static int g_edit_key_idx = SHELF_KEY_PLAY;
static int g_edit_key_gesture = 0;
static void build_keys_page(void);
static void build_key_action_page(void);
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
static void build_cc_style_page(void);
static void build_region_page(void);
static void build_time_manual_page(void);
static void build_timezone_list_page(void);
static void build_ime_page(void);
static void build_system_update_menu_page(void);
static void build_system_update_page(void);
static void build_uninstall_page(void);
static void build_uninstall_prepare_page(void);
static void build_uninstall_denied_page(void);
static void build_uninstall_progress_page(void);
static void build_multiboot_page(void);
static void build_multiboot_detail_page(void);
static void upd_poll_tick(void);
static void un_poll_tick(void);
static void un_cancel_job(void);
static void mb_poll_tick(void);
static bool mb_update_active(void);
static void un_entry_guard_cb(lv_event_t * e);
static void build_reset_ariaos_page(void);
static void build_wallpaper_page(void);
static lv_obj_t * g_upd_modal;
static lv_obj_t * g_upd_prog_bar;
static lv_obj_t * g_upd_stage_lbl;
static lv_obj_t * g_upd_bytes_lbl;
static lv_obj_t * g_upd_check_spin;
static lv_obj_t * g_upd_check_lbl;
static lv_obj_t * g_upd_check_btn;
static lv_obj_t * g_upd_status_lbl;
static lv_obj_t * g_upd_found_box;
static lv_obj_t * g_upd_badge_box;
static lv_obj_t * g_upd_badge_lbl;
static lv_obj_t * g_upd_ver_lbl;
static lv_obj_t * g_upd_chg_lbl;

typedef struct {
    pthread_mutex_t lock;
    bool lock_init;
    uint32_t gen;
    int job_kind;
    int target;
    bool busy;
    bool done;
    bool ok;
    int install_result;
    int percent;
    char stage[16];
    char error[192];
    shelf_uninstall_info_t info;
} un_state_t;

typedef struct {
    int gen;
    int target;
    volatile bool cancel;
    shelf_uninstall_info_t info;
} un_job_t;

static un_state_t g_un;
static un_job_t * g_un_job;
static int g_un_target = -1;
static shelf_uninstall_info_t g_un_info;
static bool g_un_info_valid;
static int g_un_deny_reason;
static lv_obj_t * g_un_version_lbl;
static lv_obj_t * g_un_version_spin;
static lv_obj_t * g_un_continue_btn;
static lv_obj_t * g_un_continue_lbl;
static lv_obj_t * g_un_progress_lbl;
static lv_obj_t * g_un_progress_target;
static lv_obj_t * g_un_progress_bar;

typedef struct {
    int gen;
    int kind; /* 1 = check, 2 = install */
    int target;
    int active_idx;
    bool installed;
    int channel;
    char version[80];
    shelf_mb_candidate_t cand;
} mb_job_t;

typedef struct {
    pthread_mutex_t lock;
    bool lock_init;
    uint32_t gen;
    int job_kind;
    int job_target;
    int active_idx;
    bool busy;
    bool done;
    bool ok;
    bool up_to_date;
    int result_count;
    shelf_mb_candidate_t results[SHELF_MB_MAX_CANDIDATES];
    bool install_ok;
    char error[192];
    uint64_t dl_received;
    uint64_t dl_total;
    char stage[20];
} mb_state_t;

static mb_state_t g_mb;
static int g_mb_target = -1;
typedef struct {
    bool checked;
    bool up_to_date;
    int count;
    shelf_mb_candidate_t results[SHELF_MB_MAX_CANDIDATES];
} mb_cache_t;
static mb_cache_t g_mb_cache[SHELF_MB_TARGET_COUNT];
static bool g_mb_installing;
static int g_mb_installing_idx = -1;
static int g_mb_installing_target = -1;
static bool g_mb_install_was_installed;
static bool g_mb_cur_installed;
static int g_mb_cur_channel;
static char g_mb_cur_version[80];
static char g_mb_cur_raw[80];
static lv_obj_t * g_mb_row_spin;
static lv_obj_t * g_mb_result_row[SHELF_MB_MAX_CANDIDATES];
static lv_obj_t * g_mb_result_spin[SHELF_MB_MAX_CANDIDATES];
static lv_obj_t * g_mb_result_arc[SHELF_MB_MAX_CANDIDATES];
static lv_obj_t * g_mb_result_note[SHELF_MB_MAX_CANDIDATES];
static lv_obj_t * g_mb_result_main[SHELF_MB_MAX_CANDIDATES];
static void build_lyrics_page(void);
static void build_persist_page(void);
static void build_persist_app_page(void);
static void build_persist_item_page(void);
static int g_persist_app_idx;
static int g_persist_item_idx;
static char g_appsvc_app_id[33];
static lv_obj_t * g_appsvc_banner_track;
static lv_obj_t * g_appsvc_banner_knob;
static lv_obj_t * g_appsvc_toast_track;
static lv_obj_t * g_appsvc_toast_knob;
static lv_obj_t * g_appsvc_confirm_modal;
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
static lv_obj_t * g_lyr_awake_track;
static lv_obj_t * g_lyr_awake_knob;
static lv_obj_t * g_lyr_prev_dim_pri;
static lv_obj_t * g_lyr_prev_dim_sub;
static lv_obj_t * g_lyr_prev_act_pri;
static lv_obj_t * g_lyr_prev_act_sub;
static void build_eq_menu_page(void);
static void build_fx_menu_page(void);
static void build_audio_menu_page(void);
static void build_database_page(void);
static void build_developer_page(void);
static void build_dev_bg_apps_page(void);
static void build_dev_adb_page(void);
static void build_storage_page(void);
static void build_mtp_page(void);
static void build_usb_dac_rate_page(void);
static void build_dev_cover_load_page(void);
static void build_dev_perf_page(void);
static void build_ui_transition_page(void);
static void build_icon_packs_page(void);
static void build_about_page(void);
static void build_about_support_page(void);
static void build_license_page(void);
static void build_license_project_page(void);
static void build_license_doc_page(void);
static void build_license_sponsor_page(void);
static void build_license_link_page(void);
static void cover_ph_refresh(void);
static void cover_ph_cb(lv_event_t * e);
static void build_group_page(int group_index);
static void wifi_refresh_ui(bool force);
static void adb_refresh_ui(bool force);
static void mtp_refresh_ui(bool force);
static void bt_refresh_ui(bool force);

static lv_obj_t * g_wifi_scroll;
static lv_obj_t * g_wifi_lower;
static lv_obj_t * g_wifi_toggle_lbl;
static lv_obj_t * g_wifi_sw_track;
static lv_obj_t * g_wifi_sw_knob;
static lv_obj_t * g_wifi_spinner;
static lv_obj_t * g_wifi_scan_spinner;
static lv_obj_t * g_rgain_adv_panel;
static lv_obj_t * g_rgain_clip_track;
static lv_obj_t * g_rgain_clip_knob;
static lv_obj_t * g_rgain_preamp_slider;
static lv_obj_t * g_rgain_preamp_val;
static lv_obj_t * g_rgain_untag_slider;
static lv_obj_t * g_rgain_untag_val;
static bool g_rgain_clip_on = true;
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
    lv_obj_set_style_bg_color(track, lv_color_hex(LIGHT_SWITCH_OFF), 0);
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
    bool dark = shelf_ui_dark_mode();
    if (track) {
        lv_obj_set_style_bg_color(track,
            lv_color_hex(disabled ? (dark ? 0x2F2B38 : 0xCBC6D4) : (on ? LIGHT_PRIMARY : LIGHT_SWITCH_OFF)), 0);
        lv_obj_set_style_bg_opa(track, LV_OPA_COVER, 0);
    }
    if (knob) {
        lv_obj_set_x(knob, on ? 23 : 3);
        lv_obj_set_style_bg_color(knob, lv_color_hex(disabled ? (dark ? 0x7A7487 : 0xF2F0F5) : 0xFFFFFF), 0);
        lv_obj_set_style_bg_opa(knob, disabled ? 210 : LV_OPA_COVER, 0);
    }
}

static void m3_switch_set(lv_obj_t * track, lv_obj_t * knob, bool on)
{
    m3_switch_set_state(track, knob, on, false);
}

static void m3_radio_create(lv_obj_t * parent, int x, int y,
                            lv_obj_t ** out_ring, lv_obj_t ** out_dot)
{
    lv_obj_t * ring = ui_obj(parent, x, y, 22, 22);
    lv_obj_clear_flag(ring, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_bg_opa(ring, LV_OPA_TRANSP, 0);
    lv_obj_set_style_radius(ring, 11, 0);
    lv_obj_set_style_border_width(ring, 2, 0);
    lv_obj_set_style_border_color(ring, lv_color_hex(0x9A92A8), 0);
    lv_obj_set_style_border_opa(ring, LV_OPA_COVER, 0);

    lv_obj_t * dot = ui_obj(ring, 4, 4, 10, 10);
    lv_obj_clear_flag(dot, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_bg_color(dot, lv_color_hex(LIGHT_PRIMARY), 0);
    lv_obj_set_style_bg_opa(dot, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(dot, 5, 0);
    lv_obj_add_flag(dot, LV_OBJ_FLAG_HIDDEN);

    if (out_ring) *out_ring = ring;
    if (out_dot) *out_dot = dot;
}

static void m3_radio_set(lv_obj_t * ring, lv_obj_t * dot, bool selected)
{
    if (ring) {
        lv_obj_set_style_border_color(ring,
            lv_color_hex(selected ? LIGHT_PRIMARY : 0x9A92A8), 0);
    }
    if (dot) {
        if (selected) lv_obj_remove_flag(dot, LV_OBJ_FLAG_HIDDEN);
        else lv_obj_add_flag(dot, LV_OBJ_FLAG_HIDDEN);
    }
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
    lv_obj_set_style_arc_color(arc, lv_color_hex(LIGHT_SELECTED), LV_PART_MAIN);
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
    lv_obj_set_style_bg_color(g_root, lv_color_hex(LIGHT_BG), 0);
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
    shelf_ui_raise_home_bar();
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
    if (g_page == PAGE_LICENSE_DOC) {
        page_snapshot_clear();
        shelf_ui_raise_home_bar();
        return;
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
    bool force = g_force_rebuild;
    g_force_rebuild = false;
    if (page == g_page && !force) return;

    g_page = page;
    shelf_ui_set_exit_locked(page == PAGE_UNINSTALL_PROGRESS);
    if (page != PAGE_UNINSTALL_PREPARE && page != PAGE_UNINSTALL_PROGRESS)
        un_cancel_job();
    shelf_eq_ui_reset();
    shelf_fx_ui_reset();
    lv_anim_delete(g_root, page_scroll_exec);
    lv_anim_delete(g_root, page_hscroll_exec);
    if (g_page_title) {
        lv_anim_delete(g_page_title, page_title_scroll_exec);
        lv_anim_delete(g_page_title, page_title_hscroll_exec);
    }
    if (!force) page_snapshot_begin();
    lv_obj_clean(g_root);
    light_page(g_root);
    g_display_dark_track = NULL;
    g_display_dark_knob = NULL;
    volume_ui_reset();
    display_ui_reset();
    for (int i = 0; i < 3; i++) {
        g_rgain_rows[i] = NULL;
        g_rgain_marks[i] = NULL;
        g_rgain_radios[i] = NULL;
        g_rgain_dots[i] = NULL;
    }
    for (int i = 0; i < 3; i++) {
        g_output_rows[i] = NULL;
        g_output_marks[i] = NULL;
        g_output_subs[i] = NULL;
        g_output_title_lbls[i] = NULL;
        g_output_radios[i] = NULL;
        g_output_dots[i] = NULL;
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
    g_wifi_scan_spinner = NULL;
    g_rgain_adv_panel = NULL;
    g_rgain_clip_track = NULL;
    g_rgain_clip_knob = NULL;
    g_rgain_preamp_slider = NULL;
    g_rgain_preamp_val = NULL;
    g_rgain_untag_slider = NULL;
    g_rgain_untag_val = NULL;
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
    g_dev_vis_sw_track = NULL;
    g_dev_vis_sw_knob = NULL;
    g_dev_perf_sw_track = NULL;
    g_dev_perf_sw_knob = NULL;
    memset(g_dev_bg_pills, 0, sizeof(g_dev_bg_pills));
    memset(g_dev_bg_lbls, 0, sizeof(g_dev_bg_lbls));
    g_dev_bg_status_lbl = NULL;
    g_dev_bg_mem_lbl = NULL;
    g_adb_sw_track = NULL;
    g_adb_sw_knob = NULL;
    g_adb_status_lbl = NULL;
    g_adb_sig = 0;
    g_storage_status_lbl = NULL;
    g_mtp_dac_card = NULL;
    g_mtp_dac_sw_track = NULL;
    g_mtp_dac_sw_knob = NULL;
    g_mtp_rate_row = NULL;
    g_mtp_rate_val_lbl = NULL;
    g_mtp_mtp_card = NULL;
    g_mtp_mtp_sw_track = NULL;
    g_mtp_mtp_sw_knob = NULL;
    g_mtp_otg_card = NULL;
    g_mtp_otg_sw_track = NULL;
    g_mtp_otg_sw_knob = NULL;
    g_mtp_adb_note = NULL;
    g_mtp_status_lbl = NULL;
    g_mtp_sig = 0;
    g_mtp_rate_open = false;
    memset(g_mtp_rate_pills, 0, sizeof(g_mtp_rate_pills));
    memset(g_mtp_rate_lbls, 0, sizeof(g_mtp_rate_lbls));
    memset(g_mtp_rate_radios, 0, sizeof(g_mtp_rate_radios));
    memset(g_mtp_rate_dots, 0, sizeof(g_mtp_rate_dots));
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
    g_lyr_awake_track = NULL;
    g_lyr_awake_knob = NULL;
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
    g_appsvc_banner_track = NULL;
    g_appsvc_banner_knob = NULL;
    g_appsvc_toast_track = NULL;
    g_appsvc_toast_knob = NULL;
    g_appsvc_confirm_modal = NULL;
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
    g_upd_modal = NULL;
    g_upd_prog_bar = NULL;
    g_upd_stage_lbl = NULL;
    g_upd_bytes_lbl = NULL;
    g_upd_check_spin = NULL;
    g_upd_check_lbl = NULL;
    g_upd_check_btn = NULL;
    g_upd_status_lbl = NULL;
    g_upd_found_box = NULL;
    g_upd_badge_box = NULL;
    g_upd_badge_lbl = NULL;
    g_upd_ver_lbl = NULL;
    g_upd_chg_lbl = NULL;
    g_un_version_lbl = NULL;
    g_un_version_spin = NULL;
    g_un_continue_btn = NULL;
    g_un_continue_lbl = NULL;
    g_un_progress_lbl = NULL;
    g_un_progress_target = NULL;
    g_un_progress_bar = NULL;
    g_mb_row_spin = NULL;
    for (int i = 0; i < SHELF_MB_MAX_CANDIDATES; i++) {
        g_mb_result_row[i] = NULL;
        g_mb_result_spin[i] = NULL;
        g_mb_result_arc[i] = NULL;
        g_mb_result_note[i] = NULL;
        g_mb_result_main[i] = NULL;
    }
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
    else if (g_page == PAGE_KEY_ACTION) build_key_action_page();
    else if (g_page == PAGE_WIFI) build_wifi_page();
    else if (g_page == PAGE_WIFI_SETTINGS) build_wifi_settings_page();
    else if (g_page == PAGE_BT) build_bt_page();
    else if (g_page == PAGE_BT_DAC) build_bt_dac_page();
    else if (g_page == PAGE_BT_SETTINGS) build_bt_settings_page();
    else if (g_page == PAGE_BT_CODEC) build_bt_codec_page();
    else if (g_page == PAGE_OTG) build_otg_page();
    else if (g_page == PAGE_MORE_CONN) build_more_conn_page();
    else if (g_page == PAGE_LOCK) build_lock_page();
    else if (g_page == PAGE_WALLPAPER) build_wallpaper_page();
    else if (g_page == PAGE_PERSONALIZE) build_personalize_page();
    else if (g_page == PAGE_PERSONALIZE_MORE) build_personalize_more_page();
    else if (g_page == PAGE_CC_STYLE) build_cc_style_page();
    else if (g_page == PAGE_REGION) build_region_page();
    else if (g_page == PAGE_TIME_MANUAL) build_time_manual_page();
    else if (g_page == PAGE_TIMEZONE_LIST) build_timezone_list_page();
    else if (g_page == PAGE_LANGUAGE) build_language_page();
    else if (g_page == PAGE_IME) build_ime_page();
    else if (g_page == PAGE_SYSTEM_UPDATE_MENU) build_system_update_menu_page();
    else if (g_page == PAGE_SYSTEM_UPDATE) build_system_update_page();
    else if (g_page == PAGE_RESET_ARIAOS) build_reset_ariaos_page();
    else if (g_page == PAGE_UNINSTALL) build_uninstall_page();
    else if (g_page == PAGE_UNINSTALL_PREPARE) build_uninstall_prepare_page();
    else if (g_page == PAGE_UNINSTALL_DENIED) build_uninstall_denied_page();
    else if (g_page == PAGE_UNINSTALL_PROGRESS) build_uninstall_progress_page();
    else if (g_page == PAGE_MULTIBOOT) build_multiboot_page();
    else if (g_page == PAGE_MULTIBOOT_DETAIL) build_multiboot_detail_page();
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
    else if (g_page == PAGE_DEV_BG_APPS) build_dev_bg_apps_page();
    else if (g_page == PAGE_DEV_ADB) build_dev_adb_page();
    else if (g_page == PAGE_STORAGE) build_storage_page();
    else if (g_page == PAGE_MTP) build_mtp_page();
    else if (g_page == PAGE_USB_DAC_RATE) build_usb_dac_rate_page();
    else if (g_page == PAGE_UI_TRANSITION) build_ui_transition_page();
    else if (g_page == PAGE_ICON_PACKS) build_icon_packs_page();
    else if (g_page == PAGE_ABOUT) build_about_page();
    else if (g_page == PAGE_ABOUT_SUPPORT) build_about_support_page();
    else if (g_page == PAGE_LICENSE) build_license_page();
    else if (g_page == PAGE_LICENSE_PROJECT) build_license_project_page();
    else if (g_page == PAGE_LICENSE_DOC) build_license_doc_page();
    else if (g_page == PAGE_LICENSE_SPONSOR) build_license_sponsor_page();
    else if (g_page == PAGE_LICENSE_LINK) build_license_link_page();
    else if (is_group_page(g_page)) build_group_page(g_page - PAGE_GROUP_AUDIO);
    else build_root_page();
    if (g_restore_scroll_y > 0 && g_cur_scroll) {
        lv_obj_update_layout(g_cur_scroll);
        lv_obj_scroll_to_y(g_cur_scroll, g_restore_scroll_y, LV_ANIM_OFF);
        if (g_page == PAGE_ROOT)
            lv_obj_send_event(g_cur_scroll, LV_EVENT_SCROLL, NULL);
    }
    g_restore_scroll_y = -1;
    if (!force) page_scroll_in();
    shelf_ui_raise_home_bar();
}

static void request_page(int page)
{
    if (!g_root || (page == g_page && !g_force_rebuild)) return;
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
        lv_label_set_text(g_volume_gain_value, TR(g_gain_mode_titles[st.gain_mode]));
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
                                      lv_color_hex(i == st.gain_mode ? LIGHT_SELECTED : LIGHT_CARD), 0);
            lv_obj_set_style_bg_opa(g_gain_mode_rows[i], LV_OPA_COVER, 0);
        }
        if (g_gain_mode_marks[i] && g_gain_mode_dots[i])
            m3_radio_set(g_gain_mode_marks[i], g_gain_mode_dots[i], i == st.gain_mode);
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
    lv_obj_set_style_bg_color(slider, lv_color_white(), LV_PART_KNOB);
    lv_obj_set_style_bg_opa(slider, LV_OPA_COVER, LV_PART_KNOB);
    lv_obj_set_style_radius(slider, 15, LV_PART_KNOB);
    lv_obj_set_style_border_width(slider, 1, LV_PART_KNOB);
    lv_obj_set_style_border_color(slider, lv_color_hex(0xB5ACC8), LV_PART_KNOB);
    lv_obj_set_style_border_opa(slider, 175, LV_PART_KNOB);
    lv_obj_clear_flag(slider, LV_OBJ_FLAG_GESTURE_BUBBLE);
    if (cb) lv_obj_add_event_cb(slider, cb, LV_EVENT_VALUE_CHANGED, NULL);
    return slider;
}

static void volume_slider_content(lv_obj_t * card, const char * title,
                                  lv_obj_t ** slider, lv_obj_t ** value,
                                  lv_event_cb_t cb)
{
    lv_obj_t * label = lv_label_create(card);
    lv_label_set_text(label, TR(title));
    set_font(label, g_font_24 ? g_font_24 : g_font_18);
    lv_obj_set_style_text_color(label, lv_color_hex(LIGHT_INK), 0);
    lv_obj_set_pos(label, 22, 16);

    *value = lv_label_create(card);
    set_font(*value, g_font_18 ? g_font_18 : g_font_14);
    lv_obj_set_style_text_color(*value, lv_color_hex(LIGHT_ACCENT), 0);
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

static lv_obj_t * section_heading_build(lv_obj_t * parent, const char * title,
                                         int margin_top)
{
    lv_obj_t * label = lv_label_create(parent);
    lv_label_set_text(label, TR(title));
    set_font(label, g_font_30 ? g_font_30 : g_font_24);
    lv_obj_set_style_text_color(label, lv_color_hex(LIGHT_INK), 0);
    lv_obj_set_size(label, 436, 36);
    lv_obj_set_style_margin_top(label, margin_top, 0);
    return label;
}

static lv_obj_t * volume_section_build(lv_obj_t * parent, const char * title)
{
    return section_heading_build(parent, title, 6);
}

static lv_obj_t * page_section_build(lv_obj_t * parent, const char * title)
{
    return section_heading_build(parent, title, 24);
}

static void audio_output_refresh(void)
{
    shelf_audioc_state_t st;
    bool ok = shelf_audioc_read_state(&st);
    shelf_bt_state_t bt;
    shelf_bt_get_state(&bt);

    bool has_usb = ok && st.usb_dac;
    bool has_bt = bt.audio_connected && !bt.dac_mode;

    int sel = 0;
    if (ok) {
        if (strcmp(st.output, "usb_dac") == 0 && has_usb) sel = 1;
        else if (strcmp(st.output, "bluetooth") == 0 && has_bt) sel = 2;
    }

    bool vis[3] = { true, has_usb, has_bt };
    for (int i = 0; i < 3; i++) {
        if (g_output_rows[i]) {
            if (vis[i]) lv_obj_remove_flag(g_output_rows[i], LV_OBJ_FLAG_HIDDEN);
            else lv_obj_add_flag(g_output_rows[i], LV_OBJ_FLAG_HIDDEN);
            lv_obj_set_style_bg_color(g_output_rows[i],
                lv_color_hex(i == sel ? LIGHT_SELECTED : LIGHT_CARD), 0);
            lv_obj_set_style_bg_opa(g_output_rows[i], LV_OPA_COVER, 0);
        }
        m3_radio_set(g_output_radios[i], g_output_dots[i], i == sel);
    }

    if (g_output_title_lbls[0])
        lv_label_set_text(g_output_title_lbls[0], TR("3.5 毫米输出"));

    if (g_output_title_lbls[1]) {
        char buf[96];
        if (has_usb && st.usb_dac_name[0])
            snprintf(buf, sizeof(buf), "USB DAC（%s）", st.usb_dac_name);
        else
            snprintf(buf, sizeof(buf), "USB DAC");
        lv_label_set_text(g_output_title_lbls[1], buf);
    }

    if (g_output_title_lbls[2]) {
        char buf[112];
        const char * bn = bt.conn_name[0] ? bt.conn_name : bt.conn_mac;
        if (has_bt && bn && bn[0])
            snprintf(buf, sizeof(buf), "蓝牙耳机（%s）", bn);
        else
            snprintf(buf, sizeof(buf), "蓝牙耳机");
        lv_label_set_text(g_output_title_lbls[2], buf);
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
    (void) y;
    lv_obj_t * row = lv_obj_create(parent);
    lv_obj_remove_style_all(row);
    lv_obj_set_size(row, 436, 72);
    lv_obj_add_flag(row, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(row, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_set_style_bg_color(row, lv_color_hex(LIGHT_CARD), 0);
    lv_obj_set_style_bg_opa(row, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(row, 24, 0);
    lv_obj_add_event_cb(row, output_cb, LV_EVENT_SHORT_CLICKED,
                        (void *) (intptr_t) idx);
    g_output_rows[idx] = row;

    lv_obj_t * title = lv_label_create(row);
    lv_label_set_text(title, idx == 0 ? "3.5 毫米输出" : (idx == 1 ? "USB DAC" : "蓝牙耳机"));
    set_font(title, g_font_18 ? g_font_18 : g_font_14);
    lv_label_set_long_mode(title, LV_LABEL_LONG_MODE_DOTS);
    lv_obj_set_style_text_color(title, lv_color_hex(LIGHT_INK), 0);
    lv_obj_set_pos(title, 22, 24);
    lv_obj_set_size(title, 356, 26);
    g_output_title_lbls[idx] = title;

    m3_radio_create(row, 392, 25, &g_output_radios[idx], &g_output_dots[idx]);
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
    lv_label_set_text(title, TR(title_text));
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
    const char * tr_title = TR(title_text);
    lv_label_set_text(title, tr_title);
    bool long_t = tr_title && strlen(tr_title) > 15;
    set_font(title, long_t ? (g_font_30 ? g_font_30 : g_font_24)
                           : (g_font_48 ? g_font_48 : g_font_30));
    lv_label_set_long_mode(title, LV_LABEL_LONG_MODE_SCROLL_CIRCULAR);
    lv_obj_set_width(title, SHELF_W - 92);
    lv_obj_set_style_text_color(title, lv_color_hex(LIGHT_INK), 0);
    lv_obj_set_pos(title, 72, long_t ? 88 : 78);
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
    {SETTINGS_COLOR_AUDIO, "speaker", "输出设备", "3.5mm / USB DAC / 蓝牙", PAGE_AUDIO, "音量 输出 设备 usb dac 蓝牙 耳机"},
    {SETTINGS_COLOR_MUSIC, "balance", "回放增益", "ReplayGain", PAGE_PLAY, "播放 音量平衡 replaygain"},
    {SETTINGS_COLOR_MUSIC, "groups", "歌手", "已选", PAGE_ARTIST, "艺术家 拆分 分隔符"},
    {SETTINGS_COLOR_MUSIC, "palette", "个性化", "锁屏 / 播放界面 / 控制中心 / 图标包", PAGE_PERSONALIZE, "锁屏 播放界面 歌词 图标包 外观 个性化 控制中心"},
    {SETTINGS_COLOR_MUSIC, "palette", "控制中心样式", "合并式 / 分离式", PAGE_CC_STYLE, "控制中心 样式 合并 分离 下拉 通知"},
    {SETTINGS_COLOR_MUSIC, "description", "歌词", "大小 / 分行 / 亮屏", PAGE_LYRICS, "歌词 翻译 分行 智能分行 字体 大小 主语言 副语言 界面 始终亮屏 常亮 电源键"},
    {SETTINGS_COLOR_MUSIC, "queue_music", "正在播放界面", "WPS 布局", PAGE_WPS, "wps 封面 歌词 播放器 布局"},
    {SETTINGS_COLOR_SYSTEM, "smart_button", "按键设置", "物理按键", PAGE_KEYS, "按键 手势 电源 音量 双击 长按"},
    {SETTINGS_COLOR_SYSTEM, "calendar_month", "日期与时间", "自动校时 / 时间 / 时区", PAGE_REGION, "日期 时间 地区 时区 ntp 自动校时 手动时间 中国台北 台北 香港 日本 美国 utc"},
    {SETTINGS_COLOR_SYSTEM, "my_location", "选择时区", "全球常用时区", PAGE_TIMEZONE_LIST, "时区 地区 北京 上海 香港 台北 东京 纽约 伦敦 utc"},
    {SETTINGS_COLOR_MUSIC, "palette", "壁纸", "桌面 / 锁屏壁纸", PAGE_WALLPAPER, "壁纸 桌面 锁屏 背景 wallpaper"},
    {SETTINGS_COLOR_MUSIC, "palette", "更多", "桌面模糊 / 隐藏应用名称", PAGE_PERSONALIZE_MORE, "更多 桌面 不透明 模糊 隐藏 应用名称 标签"},
    {SETTINGS_COLOR_CONNECT, "wifi", "无线网络", "WiFi", PAGE_WIFI, "wifi 无线 网络 wlan 热点 密码"},
    {SETTINGS_COLOR_CONNECT, "wifi", "WLAN 设置", "记住状态 / GitHub 代理", PAGE_WIFI_SETTINGS, "wlan wifi 设置 记住 开机 github 代理 加速 镜像 gh-proxy"},
    {SETTINGS_COLOR_CONNECT, "bluetooth", "蓝牙", "蓝牙 / DAC", PAGE_BT, "bt 蓝牙 耳机 音箱 dac 配对"},
    {SETTINGS_COLOR_CONNECT, "usb", "USB OTG", "外接存储", PAGE_MTP, "otg usb u盘 移动硬盘 外接 存储"},
    {SETTINGS_COLOR_SYSTEM, "lock", "锁屏", "上滑解锁", PAGE_LOCK, "锁屏 解锁 息屏 电源键 时钟"},
    {SETTINGS_COLOR_DB, "volume_up", "声音与播放", "系统音量 / 输出设备 / 回放增益", PAGE_VOLUME, "声音 播放 音频设置 输出设备 回放增益 音量 增益"},
    {SETTINGS_COLOR_DB, "graphic_eq", "音效与调音", "均衡器 / PEQ / MSEB", PAGE_EQ_MENU, "声音调节 音效 均衡器 equalizer peq 参数均衡 mseb"},
    {SETTINGS_COLOR_DB, "database", "数据库", "排序 / 搜索 / 分词", PAGE_DATABASE, "数据库 排序 搜索 分词 拼音"},
    {SETTINGS_COLOR_SYSTEM, "apps", "应用与服务", "管理应用、权限与缓存", PAGE_PERSIST, "应用 服务 数据 持久化 缓存 卸载 通知 气泡 停止 蓝牙 歌词 存储 清理"},
    {SETTINGS_COLOR_SYSTEM, "code", "开发者选项", "", PAGE_DEVELOPER, "开发者 developer 调试 动画 过渡 懒加载 预加载 帧率 内存"},
    {SETTINGS_COLOR_SYSTEM, "swap_horiz", "界面动画过渡", "", PAGE_UI_TRANSITION, "界面 动画 过渡 纵向 横向 页面"},
    {SETTINGS_COLOR_SYSTEM, "image", "曲库封面加载", "懒加载 / 预加载 / 名称封面可视化", PAGE_DEV_COVER_LOAD, "封面 懒加载 预加载 延迟 默认 名称 可视化"},
    {SETTINGS_COLOR_SYSTEM, "tune", "资源占用调试", "帧率与内存", PAGE_DEV_PERF, "帧率 fps 内存 资源占用 调试"},
    {SETTINGS_COLOR_SYSTEM, "devices", "后台界面保留", "保留最近应用状态", PAGE_DEV_BG_APPS, "后台 保留 进程 缓存 最近应用 内存 压力"},
    {SETTINGS_COLOR_SYSTEM, "usb", "ADB 调试", "USB 调试", PAGE_DEV_ADB, "adb usb 调试 开发者 android 电脑 命令行"},
    {SETTINGS_COLOR_SYSTEM, "usb", "大容量存储", "U 盘模式（开发者）", PAGE_STORAGE, "大容量存储 u盘 电脑 存储卡 卸载 开发者"},
    {SETTINGS_COLOR_MUSIC, "palette", "图标包", "桌面图标风格", PAGE_ICON_PACKS, "图标 icon pack 桌面 风格 导入"},
    {SETTINGS_COLOR_CONNECT, "cast", "更多连接", "AirPlay / DLNA", PAGE_MORE_CONN, "更多连接 airplay dlna 接收 投送 投放 无线 音乐 推送"},
    {SETTINGS_COLOR_CONNECT, "spatial_audio", "AirPlay 接收", "无线投送", PAGE_MORE_CONN, "airplay 隔空投送 投送"},
    {SETTINGS_COLOR_CONNECT, "surround_sound", "DLNA 接收", "无线投送", PAGE_MORE_CONN, "dlna upnp 投送 无线"},
    {SETTINGS_COLOR_SYSTEM, "usb", "USB 行为", "USB 声卡 / MTP / OTG", PAGE_MTP, "usb 行为 dac 声卡 uac 文件传输 mtp otg 电脑 存储卡 采样率 384"},
    {SETTINGS_COLOR_SYSTEM, "brightness_6", "显示和亮度", "亮度 / 深色模式 / 熄屏", PAGE_DISPLAY, "显示 亮度 屏幕 熄屏 常亮 平滑 深色 暗黑 dark mode"},
    {SETTINGS_COLOR_SYSTEM, "translate", "语言", "多语言 / Language", PAGE_LANGUAGE, "语言 language 中文 english 日本語 한국어 français deutsch русский"},
    {SETTINGS_COLOR_SYSTEM, "keyboard", "输入法", "键盘布局 / 中文拼音", PAGE_IME, "输入法 键盘 keyboard ime 拼音 qwerty azerty qwertz йцукен 法语 德语 俄语"},
    {SETTINGS_COLOR_SYSTEM, "system_update", "系统与更新", "系统更新", PAGE_SYSTEM_UPDATE_MENU, "系统 更新 固件 升级 system update ota upt sup 恢复模式"},
    {SETTINGS_COLOR_SYSTEM, "system_update", "系统更新", "在线 / 本地升级", PAGE_SYSTEM_UPDATE, "系统更新 在线 本地 upt sup 固件 升级 恢复模式 recovery"},
    {SETTINGS_COLOR_SYSTEM, "info", "关于", "许可证与开源组件", PAGE_ABOUT, "关于 许可证 license 开源 致谢"},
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
        lv_label_set_text(none, TR("没有匹配的设置项"));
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
    lv_label_set_text(title, TR(item->title));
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
    lv_obj_set_style_bg_color(card, lv_color_hex(LIGHT_CARD), 0);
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
    lv_label_set_text(t, TR(title));
    set_font(t, g_font_18 ? g_font_18 : g_font_14);
    lv_obj_set_style_text_color(t, lv_color_hex(LIGHT_INK), 0);
    lv_obj_set_pos(t, 80, 30);
    lv_obj_set_width(t, 320);
    lv_label_set_long_mode(t, LV_LABEL_LONG_MODE_DOTS);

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
    lv_obj_set_scroll_blit(g_set_scroll, true);
    lv_obj_add_event_cb(g_set_scroll, settings_root_scroll_cb, LV_EVENT_SCROLL, NULL);
    g_cur_scroll = g_set_scroll;

    g_settings_collapse = -1;
    g_settings_title = light_title(g_root, "设置", 77);
    g_page_title = g_settings_title;
    g_search_ta = light_search(g_root, 161, "搜索设置项", 32, search_changed_cb);
    lv_obj_set_style_pad_left(g_search_ta, 24, 0);
    g_settings_search_icon = lv_obj_get_child(g_root, -1);

    g_search_results = ui_obj(g_set_scroll, 22, 252, 436, 70);
    lv_obj_set_style_bg_color(g_search_results, lv_color_hex(LIGHT_CARD), 0);
    lv_obj_set_style_bg_opa(g_search_results, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(g_search_results, 24, 0);
    lv_obj_add_flag(g_search_results, LV_OBJ_FLAG_HIDDEN);

    g_root_groups = ui_obj(g_set_scroll, 0, 252, SHELF_W, 100);
    lv_obj_clear_flag(g_root_groups, LV_OBJ_FLAG_CLICKABLE);

    int y = 0;
    /* Block 1: 连接 */
    lv_obj_t * b1 = build_main_block(g_root_groups, y, 3);
    build_main_row(b1, 0, "WLAN", "", "wifi", SETTINGS_COLOR_DB,
                   PAGE_WIFI, false);
    build_main_row(b1, 84, "蓝牙", "", "bluetooth", SETTINGS_COLOR_DB,
                   PAGE_BT, false);
    build_main_row(b1, 168, "更多连接", "", "cast", SETTINGS_COLOR_DB,
                   PAGE_MORE_CONN, true);
    y += 252 + 16;

    /* Block 2: 音频与曲库 */
    lv_obj_t * b2 = build_main_block(g_root_groups, y, 3);
    build_main_row(b2, 0, "声音与播放", "", "volume_up",
                   SETTINGS_COLOR_DB, PAGE_VOLUME, false);
    build_main_row(b2, 84, "音效与调音", "", "graphic_eq",
                   SETTINGS_COLOR_DB, PAGE_EQ_MENU, false);
    build_main_row(b2, 168, "曲库与数据库", "", "database",
                   SETTINGS_COLOR_DB, PAGE_DATABASE, true);
    y += 252 + 16;

    /* Block 3: 外观与显示 */
    lv_obj_t * b3 = build_main_block(g_root_groups, y, 2);
    build_main_row(b3, 0, "显示和亮度", "", "brightness_6",
                   SETTINGS_COLOR_DB, PAGE_DISPLAY, false);
    build_main_row(b3, 84, "个性化", "", "palette",
                   SETTINGS_COLOR_DB, PAGE_PERSONALIZE, true);
    y += 168 + 16;

    /* Block 4: 系统 */
    lv_obj_t * b4 = build_main_block(g_root_groups, y, 7);
    build_main_row(b4, 0, "按键设置", "", "smart_button",
                   SETTINGS_COLOR_DB, PAGE_KEYS, false);
    build_main_row(b4, 84, "USB 行为", "", "usb",
                   SETTINGS_COLOR_DB, PAGE_MTP, false);
    build_main_row(b4, 168, "日期与时间", "", "calendar_month",
                   SETTINGS_COLOR_DB, PAGE_REGION, false);
    const char * cur_lang = shelf_i18n_lang();
    char lang_row_title[64];
    if (cur_lang && strcmp(cur_lang, "zh-CN") != 0 &&
        strcmp(cur_lang, "zh-TW") != 0 && strcmp(cur_lang, "en") != 0) {
        snprintf(lang_row_title, sizeof(lang_row_title), "%s / Language", TR("语言"));
    } else {
        snprintf(lang_row_title, sizeof(lang_row_title), "%s", TR("语言"));
    }
    build_main_row(b4, 252, lang_row_title, "", "translate",
                   SETTINGS_COLOR_DB, PAGE_LANGUAGE, false);
    build_main_row(b4, 336, "输入法", "", "keyboard",
                   SETTINGS_COLOR_DB, PAGE_IME, false);
    build_main_row(b4, 420, "应用与服务", "", "apps",
                   SETTINGS_COLOR_DB, PAGE_PERSIST, false);
    build_main_row(b4, 504, "开发者选项", "", "code",
                   SETTINGS_COLOR_DB, PAGE_DEVELOPER, true);
    y += 588 + 16;

    /* Block 5: 系统与更新 / 关于 */
    lv_obj_t * b5 = build_main_block(g_root_groups, y, 2);
    build_main_row(b5, 0, "系统与更新", "", "system_update",
                   SETTINGS_COLOR_DB, PAGE_SYSTEM_UPDATE_MENU, false);
    build_main_row(b5, 84, "关于", "", "info",
                   SETTINGS_COLOR_DB, PAGE_ABOUT, true);
    y += 168 + 44;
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
    lv_obj_set_scroll_blit(sc, true);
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
    shelf_fx_ui_build_effect(build_db_scroll_body(sc, 227, id == 0 ? 780 : 430), id);
}

static void build_audio_page(void)
{
    lv_obj_t * sc = build_db_scroll_page("输出设备");
    lv_obj_t * col = lv_obj_create(sc);
    lv_obj_remove_style_all(col);
    lv_obj_set_pos(col, 22, 227);
    lv_obj_set_size(col, 436, LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(col, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(col, 12, 0);
    lv_obj_set_style_pad_bottom(col, 64, 0);
    lv_obj_clear_flag(col, LV_OBJ_FLAG_CLICKABLE);

    build_output_row(col, 0, 0);
    build_output_row(col, 1, 0);
    build_output_row(col, 2, 0);

    lv_obj_t * out_hint = lv_label_create(col);
    lv_label_set_text(out_hint,
        TR("仅显示当前已接入的输出通路，切换设备时保持音频流无缝衔接；外接 USB DAC 与蓝牙音频独立应用软件音量控制。"));
    set_font(out_hint, g_font_14);
    lv_label_set_long_mode(out_hint, LV_LABEL_LONG_MODE_WRAP);
    lv_obj_set_style_text_color(out_hint, lv_color_hex(LIGHT_MUTED), 0);
    lv_obj_set_width(out_hint, 424);
    lv_obj_set_style_pad_left(out_hint, 6, 0);
    lv_obj_set_style_pad_top(out_hint, 4, 0);

    audio_output_refresh();
}

static lv_obj_t * build_volume_nav_card(lv_obj_t * col, const char * icon,
                                        const char * title_text, int target_page,
                                        lv_obj_t ** out_val)
{
    lv_obj_t * card = lv_obj_create(col);
    lv_obj_remove_style_all(card);
    lv_obj_set_size(card, 436, 84);
    light_surface(card, 0xFAF9FC, 24);
    lv_obj_set_style_bg_color(card, lv_color_hex(LIGHT_SELECTED), LV_STATE_PRESSED);
    lv_obj_add_flag(card, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(card, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_add_event_cb(card, row_cb, LV_EVENT_SHORT_CLICKED,
                        (void *) (intptr_t) target_page);

    lv_obj_t * ic = ui_obj(card, 16, 18, 48, 48);
    lv_obj_clear_flag(ic, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_bg_color(ic, lv_color_hex(SETTINGS_COLOR_DB), 0);
    lv_obj_set_style_bg_opa(ic, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(ic, 24, 0);
    shelf_icon_create(ic, icon, 12, 12, 24);

    lv_obj_t * t = lv_label_create(card);
    lv_label_set_text(t, TR(title_text));
    set_font(t, g_font_18 ? g_font_18 : g_font_14);
    lv_obj_set_style_text_color(t, lv_color_hex(LIGHT_INK), 0);
    lv_obj_set_pos(t, 80, 30);

    if (out_val) {
        lv_obj_t * val = lv_label_create(card);
        set_font(val, g_font_14);
        lv_obj_set_style_text_color(val, lv_color_hex(LIGHT_PRIMARY), 0);
        lv_obj_set_style_text_align(val, LV_TEXT_ALIGN_RIGHT, 0);
        lv_obj_set_pos(val, 266, 31);
        lv_obj_set_size(val, 124, 24);
        *out_val = val;
    }

    lv_obj_t * chev = light_icon(card, "chevron_right", 402, 30, 24);
    lv_obj_set_style_opa(chev, 150, 0);
    return card;
}

static void build_volume_page(void)
{
    lv_obj_t * sc = build_db_scroll_page("声音与播放");
    lv_obj_t * col = lv_obj_create(sc);
    lv_obj_remove_style_all(col);
    lv_obj_set_pos(col, 22, 209);
    lv_obj_set_size(col, 436, LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(col, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(col, 12, 0);
    lv_obj_set_style_pad_bottom(col, 64, 0);
    lv_obj_clear_flag(col, LV_OBJ_FLAG_CLICKABLE);

    page_section_build(col, "音量");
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

    page_section_build(col, "限制");
    volume_slider_card(col, "最大音量限制", &g_volume_max_slider,
                       &g_volume_max_value, volume_max_changed_cb);
    lv_slider_set_range(g_volume_max_slider, 0, 100);

    page_section_build(col, "开机");
    lv_obj_t * toggle = lv_obj_create(col);
    lv_obj_remove_style_all(toggle);
    lv_obj_set_size(toggle, 436, 74);
    light_surface(toggle, 0xFAF9FC, 24);
    lv_obj_add_flag(toggle, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(toggle, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_add_event_cb(toggle, volume_boot_toggle_cb, LV_EVENT_SHORT_CLICKED, NULL);
    lv_obj_t * toggle_title = lv_label_create(toggle);
    lv_label_set_text(toggle_title, TR("开机时固定音量"));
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

    page_section_build(col, "按键");
    volume_slider_card(col, "单次按键音量步进", &g_volume_step_slider,
                       &g_volume_step_value, volume_step_changed_cb);
    lv_slider_set_range(g_volume_step_slider, 1, 5);

    page_section_build(col, "增益与输出");
    build_volume_nav_card(col, "tune", "增益模式", PAGE_GAIN_MODE, &g_volume_gain_value);
    build_volume_nav_card(col, "speaker", "输出设备", PAGE_AUDIO, NULL);
    build_volume_nav_card(col, "balance", "回放增益", PAGE_PLAY, NULL);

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
        lv_obj_set_size(row, 436, 68);
        light_surface(row, 0xFAF9FC, 24);
        lv_obj_add_flag(row, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_clear_flag(row, LV_OBJ_FLAG_GESTURE_BUBBLE);
        lv_obj_add_event_cb(row, gain_mode_cb, LV_EVENT_SHORT_CLICKED,
                            (void *) (intptr_t) i);
        g_gain_mode_rows[i] = row;

        lv_obj_t * title = lv_label_create(row);
        lv_label_set_text(title, TR(g_gain_mode_titles[i]));
        set_font(title, g_font_18 ? g_font_18 : g_font_14);
        lv_obj_set_style_text_color(title, lv_color_hex(LIGHT_INK), 0);
        lv_obj_set_pos(title, 22, 22);
        m3_radio_create(row, 392, 23, &g_gain_mode_marks[i], &g_gain_mode_dots[i]);
        m3_radio_set(g_gain_mode_marks[i], g_gain_mode_dots[i], false);
    }

    g_gain_mode_note = NULL;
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
    m3_switch_set(g_display_tap_wake_track, g_display_tap_wake_knob,
                  shelf_ui_double_tap_wake());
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

static void display_tap_wake_toggle_cb(lv_event_t * e)
{
    (void) e;
    if (g_display_ui_updating) return;
    bool on = !shelf_ui_double_tap_wake();
    shelf_ui_set_double_tap_wake(on);
    shelf_power_set_tap_wake(on);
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
    lv_label_set_text(label, TR(title));
    set_font(label, g_font_24 ? g_font_24 : g_font_18);
    lv_obj_set_style_text_color(label, lv_color_hex(LIGHT_INK), 0);
    lv_obj_set_pos(label, 22, 21);
    m3_switch_create(card, 362, 21, track, knob);
    return card;
}

static void display_dark_toggle_cb(lv_event_t * e)
{
    (void) e;
    if (g_display_ui_updating) return;
    bool next = !shelf_ui_dark_mode();
    shelf_ui_set_dark_mode(next);
    shelf_ui_apply_theme();
    g_force_rebuild = true;
    request_page(PAGE_DISPLAY);
}

static void build_display_page(void)
{
    lv_obj_t * sc = build_db_scroll_page("显示和亮度");
    lv_obj_t * col = lv_obj_create(sc);
    lv_obj_remove_style_all(col);
    lv_obj_set_pos(col, 22, 209);
    lv_obj_set_size(col, 436, LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(col, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(col, 12, 0);
    lv_obj_set_style_pad_bottom(col, 64, 0);
    lv_obj_clear_flag(col, LV_OBJ_FLAG_CLICKABLE);

    page_section_build(col, "外观");
    display_toggle_card(col, "深色模式", &g_display_dark_track, &g_display_dark_knob,
                        display_dark_toggle_cb);
    m3_switch_set(g_display_dark_track, g_display_dark_knob, shelf_ui_dark_mode());
    lv_obj_t * dark_note = lv_label_create(col);
    lv_label_set_text(dark_note, TR("全局切换为 Material 3 深色界面主题。"));
    set_font(dark_note, g_font_14);
    lv_label_set_long_mode(dark_note, LV_LABEL_LONG_MODE_WRAP);
    lv_obj_set_style_text_color(dark_note, lv_color_hex(LIGHT_MUTED), 0);
    lv_obj_set_width(dark_note, 424);
    lv_obj_set_style_pad_left(dark_note, 6, 0);

    page_section_build(col, "亮度");
    volume_slider_card(col, "屏幕亮度", &g_display_brightness_slider,
                       &g_display_brightness_value, display_brightness_changed_cb);
    lv_slider_set_range(g_display_brightness_slider, 5, 100);

    page_section_build(col, "熄屏");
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

    page_section_build(col, "平滑屏幕显示");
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
    lv_label_set_text(two_stage_title, TR("二阶熄屏"));
    set_font(two_stage_title, g_font_24 ? g_font_24 : g_font_18);
    lv_obj_set_style_text_color(two_stage_title, lv_color_hex(LIGHT_INK), 0);
    lv_obj_set_pos(two_stage_title, 22, 21);
    m3_switch_create(g_display_two_stage_panel, 362, 21, &g_display_two_stage_track,
                     &g_display_two_stage_knob);
    display_toggle_card(col, "平滑亮屏", &g_display_smooth_on_track,
                        &g_display_smooth_on_knob, display_smooth_on_toggle_cb);

    page_section_build(col, "其他");
    display_toggle_card(col, "双击亮屏", &g_display_tap_wake_track,
                        &g_display_tap_wake_knob, display_tap_wake_toggle_cb);
    lv_obj_t * awake_note = lv_label_create(col);
    lv_label_set_text(awake_note, TR("熄屏后双击屏幕唤醒；关闭后需使用电源键唤醒。"));
    set_font(awake_note, g_font_14);
    lv_label_set_long_mode(awake_note, LV_LABEL_LONG_MODE_WRAP);
    lv_obj_set_style_text_color(awake_note, lv_color_hex(LIGHT_MUTED), 0);
    lv_obj_set_width(awake_note, 424);
    lv_obj_set_style_pad_left(awake_note, 6, 0);

    display_ui_refresh(false);
}

static void lang_item_cb(lv_event_t * e)
{
    int idx = (int) (intptr_t) lv_event_get_user_data(e);
    const shelf_lang_info_t * info = shelf_i18n_lang_info(idx);
    if (!info) return;
    if (strcmp(shelf_i18n_lang(), info->code) == 0) return;
    shelf_i18n_set_lang(info->code);
    shelf_ui_apply_language();
    g_force_rebuild = true;
    request_page(PAGE_LANGUAGE);
}

static void build_language_page(void)
{
    lv_obj_t * sc = build_db_scroll_page("语言");
    lv_obj_t * col = lv_obj_create(sc);
    lv_obj_remove_style_all(col);
    lv_obj_set_pos(col, 22, 227);
    lv_obj_set_size(col, 436, LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(col, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(col, 10, 0);
    lv_obj_set_style_pad_bottom(col, 64, 0);
    lv_obj_clear_flag(col, LV_OBJ_FLAG_CLICKABLE);

    int cur_idx = shelf_i18n_lang_index();
    int n = shelf_i18n_lang_count();
    for (int i = 0; i < n; i++) {
        const shelf_lang_info_t * info = shelf_i18n_lang_info(i);
        if (!info) continue;
        bool sel = (i == cur_idx);
        lv_obj_t * card = lv_obj_create(col);
        lv_obj_remove_style_all(card);
        lv_obj_set_size(card, 436, 68);
        light_surface(card, sel ? LIGHT_SELECTED : LIGHT_CARD, 22);
        lv_obj_set_style_bg_color(card, lv_color_hex(LIGHT_SELECTED), LV_STATE_PRESSED);
        lv_obj_add_flag(card, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_clear_flag(card, LV_OBJ_FLAG_GESTURE_BUBBLE);
        lv_obj_add_event_cb(card, lang_item_cb, LV_EVENT_SHORT_CLICKED, (void *) (intptr_t) i);

        lv_obj_t * native = lv_label_create(card);
        lv_label_set_text(native, info->native_name);
        set_font(native, g_font_24 ? g_font_24 : g_font_18);
        lv_obj_set_style_text_color(native, lv_color_hex(LIGHT_INK), 0);
        lv_obj_set_pos(native, 22, 19);
        lv_obj_set_width(native, 340);
        lv_label_set_long_mode(native, LV_LABEL_LONG_MODE_DOTS);

        lv_obj_t * ring = NULL;
        lv_obj_t * dot = NULL;
        m3_radio_create(card, 390, 23, &ring, &dot);
        m3_radio_set(ring, dot, sel);
    }

    lv_obj_t * hint = lv_label_create(col);
    lv_label_set_text(hint, TR("切换系统界面与各内置应用的显示语言。"));
    set_font(hint, g_font_14);
    lv_label_set_long_mode(hint, LV_LABEL_LONG_MODE_WRAP);
    lv_obj_set_style_text_color(hint, lv_color_hex(LIGHT_MUTED), 0);
    lv_obj_set_width(hint, 424);
    lv_obj_set_style_pad_left(hint, 6, 0);
    lv_obj_set_style_pad_top(hint, 4, 0);
}

/* ==================== Input Method (IME) Settings ==================== */

static void ime_default_cb(lv_event_t * e)
{
    int id = (int) (intptr_t) lv_event_get_user_data(e);
    shelf_ui_set_ime_default(id);
    shelf_ime_reload_config();
    g_force_rebuild = true;
    request_page(PAGE_IME);
}

static void ime_toggle_cb(lv_event_t * e)
{
    lv_event_stop_bubbling(e);
    int id = (int) (intptr_t) lv_event_get_user_data(e);
    unsigned mask = shelf_ui_ime_mask();
    unsigned bit = 1u << id;
    if (mask & bit) {
        if ((mask & ~bit) == 0) return; /* Keep at least one layout enabled */
        mask &= ~bit;
    } else {
        mask |= bit;
    }
    shelf_ui_set_ime_mask(mask);
    shelf_ime_reload_config();
    g_force_rebuild = true;
    request_page(PAGE_IME);
}

static void build_ime_page(void)
{
    lv_obj_t * sc = build_db_scroll_page("输入法");
    lv_obj_t * col = lv_obj_create(sc);
    lv_obj_remove_style_all(col);
    lv_obj_set_pos(col, 22, 227);
    lv_obj_set_size(col, 436, LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(col, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(col, 10, 0);
    lv_obj_set_style_pad_bottom(col, 64, 0);
    lv_obj_clear_flag(col, LV_OBJ_FLAG_CLICKABLE);

    lv_obj_t * sec = lv_label_create(col);
    lv_label_set_text(sec, TR("键盘布局"));
    set_font(sec, g_font_14);
    lv_obj_set_style_text_color(sec, lv_color_hex(LIGHT_MUTED), 0);
    lv_obj_set_style_pad_left(sec, 6, 0);

    unsigned mask = shelf_ui_ime_mask();
    int def_id = shelf_ui_ime_default();
    int n = shelf_ime_count();
    for (int i = 0; i < n; i++) {
        const shelf_ime_info_t * info = shelf_ime_info(i);
        if (!info) continue;
        bool on = (mask & (1u << i)) != 0;
        bool is_def = (i == def_id);

        lv_obj_t * card = lv_obj_create(col);
        lv_obj_remove_style_all(card);
        lv_obj_set_size(card, 436, 78);
        light_surface(card, is_def ? LIGHT_SELECTED : LIGHT_CARD, 22);
        lv_obj_set_style_bg_color(card, lv_color_hex(LIGHT_SELECTED), LV_STATE_PRESSED);
        lv_obj_add_flag(card, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_clear_flag(card, LV_OBJ_FLAG_GESTURE_BUBBLE);
        lv_obj_add_event_cb(card, ime_default_cb, LV_EVENT_SHORT_CLICKED, (void *) (intptr_t) i);

        lv_obj_t * badge = ui_obj(card, 16, 19, 40, 40);
        lv_obj_clear_flag(badge, LV_OBJ_FLAG_CLICKABLE);
        light_surface(badge, on ? LIGHT_PRIMARY : LIGHT_SURFACE, 20);
        lv_obj_t * bl = lv_label_create(badge);
        lv_label_set_text(bl, info->short_label);
        set_font(bl, g_font_14);
        lv_obj_set_style_text_color(bl, on ? lv_color_white() : lv_color_hex(LIGHT_MUTED), 0);
        lv_obj_center(bl);

        lv_obj_t * title = lv_label_create(card);
        lv_label_set_text(title, info->native_name);
        set_font(title, g_font_24 ? g_font_24 : g_font_18);
        lv_obj_set_style_text_color(title, lv_color_hex(LIGHT_INK), 0);
        lv_obj_set_pos(title, 70, 14);

        if (is_def) {
            lv_obj_t * dp = ui_obj(card, 232, 18, 66, 22);
            lv_obj_clear_flag(dp, LV_OBJ_FLAG_CLICKABLE);
            light_surface(dp, LIGHT_PRIMARY, 11);
            lv_obj_t * dl = lv_label_create(dp);
            lv_label_set_text(dl, TR("默认"));
            set_font(dl, g_font_12);
            lv_obj_set_style_text_color(dl, lv_color_white(), 0);
            lv_obj_center(dl);
        }

        lv_obj_t * sub = lv_label_create(card);
        lv_label_set_text(sub, info->layout_name);
        set_font(sub, g_font_14);
        lv_obj_set_style_text_color(sub, lv_color_hex(LIGHT_MUTED), 0);
        lv_obj_set_pos(sub, 70, 48);

        /* Right switch hit zone (independent of card click) */
        lv_obj_t * hit = ui_obj(card, 344, 12, 82, 54);
        lv_obj_add_flag(hit, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_clear_flag(hit, LV_OBJ_FLAG_GESTURE_BUBBLE);
        lv_obj_add_event_cb(hit, ime_toggle_cb, LV_EVENT_SHORT_CLICKED, (void *) (intptr_t) i);

        lv_obj_t * trk = NULL, * kn = NULL;
        m3_switch_create(hit, 18, 11, &trk, &kn);
        m3_switch_set(trk, kn, on);
    }

    lv_obj_t * hint = lv_label_create(col);
    lv_label_set_text(hint, TR("点击项目设为默认输入法，右侧开关控制是否在键盘语言键中启用。"));
    set_font(hint, g_font_14);
    lv_label_set_long_mode(hint, LV_LABEL_LONG_MODE_WRAP);
    lv_obj_set_style_text_color(hint, lv_color_hex(LIGHT_MUTED), 0);
    lv_obj_set_width(hint, 424);
    lv_obj_set_style_pad_left(hint, 6, 0);
    lv_obj_set_style_pad_top(hint, 4, 0);
}

/* ==================== System & Updates ==================== */

enum {
    UPD_JOB_NONE = 0,
    UPD_JOB_CHECK,
    UPD_JOB_ONLINE_SUP,
    UPD_JOB_ONLINE_UPT,
    UPD_JOB_LOCAL_SUP,
};

typedef struct {
    pthread_mutex_t lock;
    bool lock_init;
    int job;
    bool busy;
    bool done;
    bool ok;
    volatile bool cancel;
    uint64_t prog_done;
    uint64_t prog_total;
    char stage[128];
    char error[192];
    char local_path[512];
    shelf_update_manifest_t manifest;
    bool trigger_reboot;
    bool trigger_recovery;
} upd_worker_t;

static upd_worker_t g_upd;

static void upd_lock_ensure(void)
{
    if (!g_upd.lock_init) {
        pthread_mutex_init(&g_upd.lock, NULL);
        g_upd.lock_init = true;
    }
}

static void upd_format_size(uint64_t bytes, char * out, size_t cap)
{
    if (bytes >= 1024ull * 1024ull)
        snprintf(out, cap, "%.1f MB", (double) bytes / (1024.0 * 1024.0));
    else if (bytes >= 1024ull)
        snprintf(out, cap, "%.1f KB", (double) bytes / 1024.0);
    else
        snprintf(out, cap, "%llu B", (unsigned long long) bytes);
}

static void upd_close_modal(void)
{
    if (g_upd_modal && lv_obj_is_valid(g_upd_modal))
        lv_obj_delete(g_upd_modal);
    g_upd_modal = NULL;
    g_upd_prog_bar = NULL;
    g_upd_stage_lbl = NULL;
    g_upd_bytes_lbl = NULL;
}

static void upd_modal_dismiss_cb(lv_event_t * e)
{
    lv_event_stop_bubbling(e);
    upd_close_modal();
}

static void upd_modal_cancel_job_cb(lv_event_t * e)
{
    lv_event_stop_bubbling(e);
    g_upd.cancel = true;
}

static void upd_show_info_modal(const char * title, const char * body)
{
    if (!g_root) return;
    upd_close_modal();

    lv_obj_t * scrim = ui_obj(g_root, 0, 0, SHELF_W, SHELF_H);
    lv_obj_add_flag(scrim, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(scrim, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_set_style_bg_color(scrim, lv_color_black(), 0);
    lv_obj_set_style_bg_opa(scrim, 125, 0);
    lv_obj_add_event_cb(scrim, upd_modal_dismiss_cb, LV_EVENT_SHORT_CLICKED, NULL);
    g_upd_modal = scrim;

    lv_obj_t * dlg = lv_obj_create(scrim);
    lv_obj_remove_style_all(dlg);
    lv_obj_set_size(dlg, 408, LV_SIZE_CONTENT);
    lv_obj_center(dlg);
    light_surface(dlg, LIGHT_CARD, 28);
    lv_obj_set_layout(dlg, LV_LAYOUT_FLEX);
    lv_obj_set_flex_flow(dlg, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_all(dlg, 24, 0);
    lv_obj_set_style_pad_row(dlg, 14, 0);
    lv_obj_add_flag(dlg, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(dlg, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_GESTURE_BUBBLE);

    lv_obj_t * tl = lv_label_create(dlg);
    lv_label_set_text(tl, title);
    set_font(tl, g_font_24 ? g_font_24 : g_font_18);
    lv_obj_set_style_text_color(tl, lv_color_hex(LIGHT_INK), 0);
    lv_obj_set_width(tl, 360);
    lv_label_set_long_mode(tl, LV_LABEL_LONG_MODE_WRAP);

    lv_obj_t * bl = lv_label_create(dlg);
    lv_label_set_text(bl, body);
    set_font(bl, g_font_14);
    lv_obj_set_style_text_color(bl, lv_color_hex(LIGHT_MUTED), 0);
    lv_obj_set_width(bl, 360);
    lv_label_set_long_mode(bl, LV_LABEL_LONG_MODE_WRAP);

    lv_obj_t * ok_btn = lv_obj_create(dlg);
    lv_obj_remove_style_all(ok_btn);
    lv_obj_set_size(ok_btn, 360, 48);
    light_surface(ok_btn, LIGHT_PRIMARY, 24);
    lv_obj_add_flag(ok_btn, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(ok_btn, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_add_event_cb(ok_btn, upd_modal_dismiss_cb, LV_EVENT_SHORT_CLICKED, NULL);
    lv_obj_t * ol = lv_label_create(ok_btn);
    lv_label_set_text(ol, TR("确定"));
    set_font(ol, g_font_18 ? g_font_18 : g_font_14);
    lv_obj_set_style_text_color(ol, lv_color_white(), 0);
    lv_obj_center(ol);
}

static void upd_show_confirm_modal(const char * title, const char * body,
                                   const char * confirm_txt, lv_event_cb_t confirm_cb,
                                   void * ud)
{
    if (!g_root) return;
    upd_close_modal();

    lv_obj_t * scrim = ui_obj(g_root, 0, 0, SHELF_W, SHELF_H);
    lv_obj_add_flag(scrim, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(scrim, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_set_style_bg_color(scrim, lv_color_black(), 0);
    lv_obj_set_style_bg_opa(scrim, 125, 0);
    g_upd_modal = scrim;

    lv_obj_t * dlg = lv_obj_create(scrim);
    lv_obj_remove_style_all(dlg);
    lv_obj_set_size(dlg, 412, LV_SIZE_CONTENT);
    lv_obj_center(dlg);
    light_surface(dlg, LIGHT_CARD, 28);
    lv_obj_set_layout(dlg, LV_LAYOUT_FLEX);
    lv_obj_set_flex_flow(dlg, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_all(dlg, 24, 0);
    lv_obj_set_style_pad_row(dlg, 14, 0);
    lv_obj_add_flag(dlg, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(dlg, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_GESTURE_BUBBLE);

    lv_obj_t * tl = lv_label_create(dlg);
    lv_label_set_text(tl, title);
    set_font(tl, g_font_24 ? g_font_24 : g_font_18);
    lv_obj_set_style_text_color(tl, lv_color_hex(LIGHT_INK), 0);
    lv_obj_set_width(tl, 364);
    lv_label_set_long_mode(tl, LV_LABEL_LONG_MODE_WRAP);

    lv_obj_t * bl = lv_label_create(dlg);
    lv_label_set_text(bl, body);
    set_font(bl, g_font_14);
    lv_obj_set_style_text_color(bl, lv_color_hex(LIGHT_MUTED), 0);
    lv_obj_set_width(bl, 364);
    lv_label_set_long_mode(bl, LV_LABEL_LONG_MODE_WRAP);

    lv_obj_t * row = lv_obj_create(dlg);
    lv_obj_remove_style_all(row);
    lv_obj_set_size(row, 364, 48);
    lv_obj_set_layout(row, LV_LAYOUT_FLEX);
    lv_obj_set_flex_flow(row, LV_FLEX_FLOW_ROW);
    lv_obj_set_style_pad_column(row, 12, 0);
    lv_obj_clear_flag(row, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);

    lv_obj_t * cancel_btn = lv_obj_create(row);
    lv_obj_remove_style_all(cancel_btn);
    lv_obj_set_size(cancel_btn, 160, 48);
    light_surface(cancel_btn, LIGHT_SURFACE, 24);
    lv_obj_add_flag(cancel_btn, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(cancel_btn, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_add_event_cb(cancel_btn, upd_modal_dismiss_cb, LV_EVENT_SHORT_CLICKED, NULL);
    lv_obj_t * cl = lv_label_create(cancel_btn);
    lv_label_set_text(cl, TR("取消"));
    set_font(cl, g_font_18 ? g_font_18 : g_font_14);
    lv_obj_set_style_text_color(cl, lv_color_hex(LIGHT_INK), 0);
    lv_obj_center(cl);

    lv_obj_t * go_btn = lv_obj_create(row);
    lv_obj_remove_style_all(go_btn);
    lv_obj_set_size(go_btn, 192, 48);
    light_surface(go_btn, LIGHT_PRIMARY, 24);
    lv_obj_add_flag(go_btn, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(go_btn, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_add_event_cb(go_btn, confirm_cb, LV_EVENT_SHORT_CLICKED, ud);
    lv_obj_t * gl = lv_label_create(go_btn);
    lv_label_set_text(gl, confirm_txt);
    set_font(gl, g_font_18 ? g_font_18 : g_font_14);
    lv_obj_set_style_text_color(gl, lv_color_white(), 0);
    lv_obj_center(gl);
}

static void upd_show_progress_modal(const char * title, const char * init_stage, bool cancellable)
{
    if (!g_root) return;
    upd_close_modal();

    lv_obj_t * scrim = ui_obj(g_root, 0, 0, SHELF_W, SHELF_H);
    lv_obj_add_flag(scrim, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(scrim, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_set_style_bg_color(scrim, lv_color_black(), 0);
    lv_obj_set_style_bg_opa(scrim, 140, 0);
    g_upd_modal = scrim;

    lv_obj_t * dlg = lv_obj_create(scrim);
    lv_obj_remove_style_all(dlg);
    lv_obj_set_size(dlg, 408, LV_SIZE_CONTENT);
    lv_obj_center(dlg);
    light_surface(dlg, LIGHT_CARD, 28);
    lv_obj_set_layout(dlg, LV_LAYOUT_FLEX);
    lv_obj_set_flex_flow(dlg, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_all(dlg, 24, 0);
    lv_obj_set_style_pad_row(dlg, 14, 0);
    lv_obj_add_flag(dlg, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(dlg, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_GESTURE_BUBBLE);

    lv_obj_t * tl = lv_label_create(dlg);
    lv_label_set_text(tl, title);
    set_font(tl, g_font_24 ? g_font_24 : g_font_18);
    lv_obj_set_style_text_color(tl, lv_color_hex(LIGHT_INK), 0);
    lv_obj_set_width(tl, 360);

    g_upd_stage_lbl = lv_label_create(dlg);
    lv_label_set_text(g_upd_stage_lbl, init_stage);
    set_font(g_upd_stage_lbl, g_font_14);
    lv_obj_set_style_text_color(g_upd_stage_lbl, lv_color_hex(LIGHT_MUTED), 0);
    lv_obj_set_width(g_upd_stage_lbl, 360);
    lv_label_set_long_mode(g_upd_stage_lbl, LV_LABEL_LONG_MODE_WRAP);

    g_upd_prog_bar = lv_bar_create(dlg);
    lv_obj_remove_style_all(g_upd_prog_bar);
    lv_obj_set_size(g_upd_prog_bar, 360, 12);
    lv_bar_set_range(g_upd_prog_bar, 0, 100);
    lv_bar_set_value(g_upd_prog_bar, 0, LV_ANIM_OFF);
    lv_obj_set_style_bg_color(g_upd_prog_bar, lv_color_hex(LIGHT_PRIMARY), LV_PART_MAIN);
    lv_obj_set_style_bg_opa(g_upd_prog_bar, 30, LV_PART_MAIN);
    lv_obj_set_style_radius(g_upd_prog_bar, 6, LV_PART_MAIN);
    lv_obj_set_style_bg_color(g_upd_prog_bar, lv_color_hex(LIGHT_PRIMARY), LV_PART_INDICATOR);
    lv_obj_set_style_bg_opa(g_upd_prog_bar, LV_OPA_COVER, LV_PART_INDICATOR);
    lv_obj_set_style_radius(g_upd_prog_bar, 6, LV_PART_INDICATOR);

    g_upd_bytes_lbl = lv_label_create(dlg);
    lv_label_set_text(g_upd_bytes_lbl, "0%");
    set_font(g_upd_bytes_lbl, g_font_12);
    lv_obj_set_style_text_color(g_upd_bytes_lbl, lv_color_hex(LIGHT_MUTED), 0);

    if (cancellable) {
        lv_obj_t * cbtn = lv_obj_create(dlg);
        lv_obj_remove_style_all(cbtn);
        lv_obj_set_size(cbtn, 360, 44);
        light_surface(cbtn, LIGHT_SURFACE, 22);
        lv_obj_add_flag(cbtn, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_clear_flag(cbtn, LV_OBJ_FLAG_GESTURE_BUBBLE);
        lv_obj_add_event_cb(cbtn, upd_modal_cancel_job_cb, LV_EVENT_SHORT_CLICKED, NULL);
        lv_obj_t * cl = lv_label_create(cbtn);
        lv_label_set_text(cl, TR("取消"));
        set_font(cl, g_font_18 ? g_font_18 : g_font_14);
        lv_obj_set_style_text_color(cl, lv_color_hex(LIGHT_INK), 0);
        lv_obj_center(cl);
    }
}

static void upd_progress_cb(uint64_t done, uint64_t total, const char * stage, void * user)
{
    (void) user;
    pthread_mutex_lock(&g_upd.lock);
    g_upd.prog_done = done;
    g_upd.prog_total = total;
    if (stage && stage[0]) snprintf(g_upd.stage, sizeof(g_upd.stage), "%s", stage);
    pthread_mutex_unlock(&g_upd.lock);
}

static void * upd_worker_main(void * arg)
{
    (void) arg;
    pthread_mutex_lock(&g_upd.lock);
    int job = g_upd.job;
    shelf_update_entry_t tgt_e = g_upd.manifest.target;
    char lpath[512];
    snprintf(lpath, sizeof(lpath), "%s", g_upd.local_path);
    pthread_mutex_unlock(&g_upd.lock);

    bool ok = false;
    char err[192] = "";
    bool trig_reboot = false;
    bool trig_rec = false;

    if (job == UPD_JOB_CHECK) {
        shelf_update_manifest_t mf;
        ok = shelf_update_fetch_manifest(&mf);
        pthread_mutex_lock(&g_upd.lock);
        g_upd.manifest = mf;
        if (!ok) snprintf(err, sizeof(err), "%s", mf.error);
        pthread_mutex_unlock(&g_upd.lock);
    } else if (job == UPD_JOB_ONLINE_SUP) {
        ok = shelf_update_download_and_apply_sup(&tgt_e, upd_progress_cb, NULL,
                                                 &g_upd.cancel, err, sizeof(err));
        if (ok) trig_reboot = true;
    } else if (job == UPD_JOB_ONLINE_UPT) {
        ok = shelf_update_download_upt(&tgt_e, upd_progress_cb, NULL,
                                       &g_upd.cancel, err, sizeof(err));
        if (ok) trig_rec = true;
    } else if (job == UPD_JOB_LOCAL_SUP) {
        ok = shelf_update_apply_sup(lpath, upd_progress_cb, NULL, err, sizeof(err));
        if (ok) trig_reboot = true;
    }

    pthread_mutex_lock(&g_upd.lock);
    g_upd.ok = ok;
    snprintf(g_upd.error, sizeof(g_upd.error), "%s", err);
    g_upd.trigger_reboot = trig_reboot;
    g_upd.trigger_recovery = trig_rec;
    g_upd.busy = false;
    g_upd.done = true;
    pthread_mutex_unlock(&g_upd.lock);
    return NULL;
}

static bool upd_start_job(int job, const char * local_path)
{
    upd_lock_ensure();
    pthread_mutex_lock(&g_upd.lock);
    if (g_upd.busy) {
        pthread_mutex_unlock(&g_upd.lock);
        return false;
    }
    g_upd.job = job;
    g_upd.busy = true;
    g_upd.done = false;
    g_upd.ok = false;
    g_upd.cancel = false;
    g_upd.prog_done = 0;
    g_upd.prog_total = 0;
    g_upd.stage[0] = '\0';
    g_upd.error[0] = '\0';
    g_upd.trigger_reboot = false;
    g_upd.trigger_recovery = false;
    snprintf(g_upd.local_path, sizeof(g_upd.local_path), "%s", local_path ? local_path : "");
    pthread_mutex_unlock(&g_upd.lock);

    pthread_t th;
    pthread_attr_t attr;
    pthread_attr_init(&attr);
    pthread_attr_setdetachstate(&attr, PTHREAD_CREATE_DETACHED);
    if (pthread_create(&th, &attr, upd_worker_main, NULL) != 0) {
        pthread_attr_destroy(&attr);
        pthread_mutex_lock(&g_upd.lock);
        g_upd.busy = false;
        pthread_mutex_unlock(&g_upd.lock);
        return false;
    }
    pthread_attr_destroy(&attr);
    return true;
}

static void upd_refresh_manifest_labels(void)
{
    if (!g_upd.manifest.checked) return;

    if (!g_upd.manifest.ok) {
        if (g_upd_found_box && lv_obj_is_valid(g_upd_found_box))
            lv_obj_add_flag(g_upd_found_box, LV_OBJ_FLAG_HIDDEN);
        if (g_upd_status_lbl && lv_obj_is_valid(g_upd_status_lbl)) {
            lv_obj_remove_flag(g_upd_status_lbl, LV_OBJ_FLAG_HIDDEN);
            lv_label_set_text(g_upd_status_lbl, g_upd.manifest.error[0]
                              ? g_upd.manifest.error : TR("更新失败"));
            lv_obj_set_style_text_color(g_upd_status_lbl, lv_color_hex(0xD32F2F), 0);
        }
        if (g_upd_check_btn && lv_obj_is_valid(g_upd_check_btn))
            light_surface(g_upd_check_btn, LIGHT_PRIMARY, 24);
        if (g_upd_check_lbl && lv_obj_is_valid(g_upd_check_lbl)) {
            lv_label_set_text(g_upd_check_lbl, TR("检查在线更新"));
            lv_obj_set_style_text_color(g_upd_check_lbl, lv_color_white(), 0);
        }
        return;
    }

    if (!g_upd.manifest.has_update) {
        if (g_upd_found_box && lv_obj_is_valid(g_upd_found_box))
            lv_obj_add_flag(g_upd_found_box, LV_OBJ_FLAG_HIDDEN);
        if (g_upd_status_lbl && lv_obj_is_valid(g_upd_status_lbl)) {
            lv_obj_remove_flag(g_upd_status_lbl, LV_OBJ_FLAG_HIDDEN);
            lv_label_set_text(g_upd_status_lbl, TR("当前已是最新版本"));
            lv_obj_set_style_text_color(g_upd_status_lbl, lv_color_hex(LIGHT_PRIMARY), 0);
        }
        if (g_upd_check_btn && lv_obj_is_valid(g_upd_check_btn))
            light_surface(g_upd_check_btn, LIGHT_PRIMARY, 24);
        if (g_upd_check_lbl && lv_obj_is_valid(g_upd_check_lbl)) {
            lv_label_set_text(g_upd_check_lbl, TR("检查在线更新"));
            lv_obj_set_style_text_color(g_upd_check_lbl, lv_color_white(), 0);
        }
        return;
    }

    /* Update available: auto-distinguish Major (UPT) vs Minor (.sup) */
    bool is_major = (g_upd.manifest.kind == SHELF_UPD_KIND_MAJOR_UPT);
    if (g_upd_status_lbl && lv_obj_is_valid(g_upd_status_lbl))
        lv_obj_add_flag(g_upd_status_lbl, LV_OBJ_FLAG_HIDDEN);
    if (g_upd_found_box && lv_obj_is_valid(g_upd_found_box))
        lv_obj_remove_flag(g_upd_found_box, LV_OBJ_FLAG_HIDDEN);
    if (g_upd_badge_box && lv_obj_is_valid(g_upd_badge_box))
        light_surface(g_upd_badge_box, is_major ? 0xC66A15 : LIGHT_PRIMARY, 11);
    if (g_upd_badge_lbl && lv_obj_is_valid(g_upd_badge_lbl))
        lv_label_set_text(g_upd_badge_lbl, is_major ? TR("重大固件更新") : TR("系统更新"));
    if (g_upd_ver_lbl && lv_obj_is_valid(g_upd_ver_lbl)) {
        char sz[32] = "", vline[96];
        if (g_upd.manifest.target.size > 0)
            upd_format_size(g_upd.manifest.target.size, sz, sizeof(sz));
        if (sz[0])
            snprintf(vline, sizeof(vline), "v%s  (%s)", g_upd.manifest.target.version, sz);
        else
            snprintf(vline, sizeof(vline), "v%s", g_upd.manifest.target.version);
        lv_label_set_text(g_upd_ver_lbl, vline);
    }
    if (g_upd_chg_lbl && lv_obj_is_valid(g_upd_chg_lbl)) {
        lv_label_set_text(g_upd_chg_lbl, g_upd.manifest.target.changelog[0]
                          ? g_upd.manifest.target.changelog
                          : (is_major ? TR("重大底层更新，下载至根目录后重启进入恢复模式")
                                      : TR("仅更新系统文件，保留全部数据与设置")));
    }
    if (g_upd_check_btn && lv_obj_is_valid(g_upd_check_btn))
        light_surface(g_upd_check_btn, LIGHT_SURFACE, 24);
    if (g_upd_check_lbl && lv_obj_is_valid(g_upd_check_lbl)) {
        lv_label_set_text(g_upd_check_lbl, TR("重新检查"));
        lv_obj_set_style_text_color(g_upd_check_lbl, lv_color_hex(LIGHT_PRIMARY), 0);
    }
}

static void upd_poll_tick(void)
{
    if (!g_upd.lock_init) return;
    pthread_mutex_lock(&g_upd.lock);
    bool busy = g_upd.busy;
    bool done = g_upd.done;
    int job = g_upd.job;
    bool ok = g_upd.ok;
    uint64_t pd = g_upd.prog_done;
    uint64_t pt = g_upd.prog_total;
    char stage[128], err[192];
    snprintf(stage, sizeof(stage), "%s", g_upd.stage);
    snprintf(err, sizeof(err), "%s", g_upd.error);
    bool trig_reboot = g_upd.trigger_reboot;
    bool trig_rec = g_upd.trigger_recovery;
    if (done) g_upd.done = false;
    pthread_mutex_unlock(&g_upd.lock);

    if (g_upd_check_spin && lv_obj_is_valid(g_upd_check_spin)) {
        if (busy && job == UPD_JOB_CHECK)
            lv_obj_remove_flag(g_upd_check_spin, LV_OBJ_FLAG_HIDDEN);
        else
            lv_obj_add_flag(g_upd_check_spin, LV_OBJ_FLAG_HIDDEN);
    }
    if (g_upd_check_lbl && lv_obj_is_valid(g_upd_check_lbl)) {
        const char * want = (busy && job == UPD_JOB_CHECK)
                            ? TR("正在检查更新…")
                            : ((g_upd.manifest.checked && g_upd.manifest.ok && g_upd.manifest.has_update)
                               ? TR("重新检查") : TR("检查在线更新"));
        if (strcmp(lv_label_get_text(g_upd_check_lbl), want) != 0)
            lv_label_set_text(g_upd_check_lbl, want);
    }

    if (busy && g_upd_modal && lv_obj_is_valid(g_upd_modal)) {
        if (g_upd_stage_lbl && stage[0]) lv_label_set_text(g_upd_stage_lbl, stage);
        if (g_upd_prog_bar && pt > 0) {
            int pct = (int) (pd * 100ull / pt);
            if (pct > 100) pct = 100;
            lv_bar_set_value(g_upd_prog_bar, pct, LV_ANIM_OFF);
            if (g_upd_bytes_lbl) {
                char a[32], b[32], line[96];
                upd_format_size(pd, a, sizeof(a));
                upd_format_size(pt, b, sizeof(b));
                snprintf(line, sizeof(line), "%d%%  (%s / %s)", pct, a, b);
                lv_label_set_text(g_upd_bytes_lbl, line);
            }
        }
    }

    if (!done) return;

    if (job == UPD_JOB_CHECK) {
        upd_refresh_manifest_labels();
        return;
    }

    if (!ok) {
        upd_show_info_modal(TR("更新失败"), err[0] ? err : TR("更新失败"));
        return;
    }

    if (trig_rec) {
        if (g_upd_stage_lbl && lv_obj_is_valid(g_upd_stage_lbl))
            lv_label_set_text(g_upd_stage_lbl, TR("正在进入海贝恢复模式…"));
        if (g_upd_prog_bar && lv_obj_is_valid(g_upd_prog_bar))
            lv_bar_set_value(g_upd_prog_bar, 100, LV_ANIM_OFF);
        char rerr[192] = "";
        if (!shelf_update_enter_recovery(rerr, sizeof(rerr))) {
            upd_show_info_modal(TR("更新失败"), rerr[0] ? rerr : TR("写入恢复模式引导标志失败"));
        } else {
            upd_close_modal();
        }
        return;
    }

    if (trig_reboot) {
        if (g_upd_stage_lbl && lv_obj_is_valid(g_upd_stage_lbl))
            lv_label_set_text(g_upd_stage_lbl, TR("更新完成，正在重启…"));
        if (g_upd_prog_bar && lv_obj_is_valid(g_upd_prog_bar))
            lv_bar_set_value(g_upd_prog_bar, 100, LV_ANIM_OFF);
        shelf_update_reboot();
        upd_close_modal();
    }
}

static void upd_check_btn_cb(lv_event_t * e)
{
    lv_event_stop_bubbling(e);
    upd_start_job(UPD_JOB_CHECK, NULL);
}

static void upd_confirm_online_sup_cb(lv_event_t * e)
{
    lv_event_stop_bubbling(e);
    upd_show_progress_modal(TR("系统更新"), TR("正在下载系统更新包…"), true);
    upd_start_job(UPD_JOB_ONLINE_SUP, NULL);
}

static void upd_confirm_online_upt_cb(lv_event_t * e)
{
    lv_event_stop_bubbling(e);
    upd_show_progress_modal(TR("重大固件更新"), TR("正在下载 UPT 固件包…"), true);
    upd_start_job(UPD_JOB_ONLINE_UPT, NULL);
}

static void upd_online_install_btn_cb(lv_event_t * e)
{
    lv_event_stop_bubbling(e);
    if (!g_upd.manifest.checked || !g_upd.manifest.ok || !g_upd.manifest.has_update) {
        upd_show_info_modal(TR("系统更新"), TR("请先检查在线更新"));
        return;
    }
    bool is_major = (g_upd.manifest.kind == SHELF_UPD_KIND_MAJOR_UPT);
    char sz[32] = "";
    if (g_upd.manifest.target.size > 0)
        upd_format_size(g_upd.manifest.target.size, sz, sizeof(sz));
    char body[768];
    if (is_major) {
        snprintf(body, sizeof(body), "v%s%s%s%s\n%s\n\n%s",
                 g_upd.manifest.target.version,
                 sz[0] ? " (" : "", sz, sz[0] ? ")" : "",
                 g_upd.manifest.target.changelog,
                 TR("此次为重大更新，下载完成后需要重启进入设备恢复界面刷写固件。此过程中请勿关机或拔出内存卡。"));
        upd_show_confirm_modal(TR("重大固件更新"), body,
                               TR("下载并更新"), upd_confirm_online_upt_cb, NULL);
    } else {
        snprintf(body, sizeof(body), "v%s%s%s%s\n%s\n\n%s",
                 g_upd.manifest.target.version,
                 sz[0] ? " (" : "", sz, sz[0] ? ")" : "",
                 g_upd.manifest.target.changelog,
                 TR("此次仅更新系统文件，保留您的数据与设置。更新完成后设备即将自动重启。"));
        upd_show_confirm_modal(TR("确认安装系统更新"), body,
                               TR("下载并更新"), upd_confirm_online_sup_cb, NULL);
    }
}

static void upd_confirm_local_upt_cb(lv_event_t * e)
{
    lv_event_stop_bubbling(e);
    upd_show_progress_modal(TR("本地 UPT 固件更新"), TR("正在进入海贝恢复模式…"), false);
    char rerr[192] = "";
    if (!shelf_update_enter_recovery(rerr, sizeof(rerr))) {
        upd_show_info_modal(TR("更新失败"), rerr[0] ? rerr : TR("写入恢复模式引导标志失败"));
    } else {
        upd_close_modal();
    }
}

static void upd_local_upt_btn_cb(lv_event_t * e)
{
    lv_event_stop_bubbling(e);
    shelf_upt_info_t info;
    char err[192] = "";
    if (!shelf_update_find_local_upt(&info, err, sizeof(err))) {
        upd_show_info_modal(TR("校验失败"), err);
        return;
    }
    char sz[32], body[420];
    upd_format_size(info.size_bytes, sz, sizeof(sz));
    snprintf(body, sizeof(body), "%s (%s)\n\n%s",
             info.filename, sz,
             TR("重启进入设备恢复界面后将自动刷写固件，此过程中请勿关机或拔出内存卡。"));
    upd_show_confirm_modal(TR("确认重启进入恢复模式"), body,
                           TR("立即重启安装"), upd_confirm_local_upt_cb, NULL);
}

static char g_upd_local_sup_path[512];

static void upd_confirm_local_sup_cb(lv_event_t * e)
{
    lv_event_stop_bubbling(e);
    upd_show_progress_modal(TR("本地系统更新包 (.sup)"), TR("正在解压并校验…"), false);
    upd_start_job(UPD_JOB_LOCAL_SUP, g_upd_local_sup_path);
}

static void upd_local_sup_btn_cb(lv_event_t * e)
{
    lv_event_stop_bubbling(e);
    shelf_sup_info_t info;
    char err[192] = "";
    if (!shelf_update_find_local_sup(&info, err, sizeof(err))) {
        upd_show_info_modal(TR("校验失败"), err);
        return;
    }
    snprintf(g_upd_local_sup_path, sizeof(g_upd_local_sup_path), "%s", info.path);
    char sz[32], body[640];
    upd_format_size(info.archive_bytes, sz, sizeof(sz));
    snprintf(body, sizeof(body), "%s · v%s (%s)\n%s\n\n%s",
             info.filename, info.version, sz, info.changelog,
             TR("校验通过后将安装系统文件，完成后设备即将自动重启。"));
    upd_show_confirm_modal(TR("确认安装系统更新"), body,
                           TR("校验并更新"), upd_confirm_local_sup_cb, NULL);
}


static int g_lic_index = -1;
static int g_lic_doc_mode = 0;

static lv_obj_t * lic_column(lv_obj_t * sc)
{
    lv_obj_t * col = lv_obj_create(sc);
    lv_obj_remove_style_all(col);
    lv_obj_set_pos(col, 22, 220);
    lv_obj_set_size(col, 436, LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(col, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(col, 12, 0);
    lv_obj_set_style_pad_bottom(col, 64, 0);
    lv_obj_clear_flag(col, LV_OBJ_FLAG_CLICKABLE);
    return col;
}

static lv_obj_t * lic_paragraph(lv_obj_t * col, const char * text)
{
    lv_obj_t * l = lv_label_create(col);
    lv_label_set_text(l, text);
    set_font(l, g_font_14 ? g_font_14 : g_font_12);
    lv_obj_set_style_text_color(l, lv_color_hex(LIGHT_MUTED), 0);
    lv_obj_set_style_text_line_space(l, 4, 0);
    lv_label_set_long_mode(l, LV_LABEL_LONG_MODE_WRAP);
    lv_obj_set_width(l, 424);
    return l;
}

static lv_obj_t * lic_card(lv_obj_t * col, const char * text, const char * right,
                           lv_event_cb_t cb, void * user_data)
{
    lv_obj_t * card = lv_obj_create(col);
    lv_obj_remove_style_all(card);
    lv_obj_set_size(card, 436, 84);
    light_surface(card, LIGHT_CARD, 24);
    lv_obj_set_style_bg_color(card, lv_color_hex(LIGHT_SELECTED), LV_PART_MAIN | LV_STATE_PRESSED);
    lv_obj_add_flag(card, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(card, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_add_event_cb(card, cb, LV_EVENT_SHORT_CLICKED, user_data);

    lv_obj_t * tl = lv_label_create(card);
    lv_label_set_text(tl, text);
    set_font(tl, g_font_18 ? g_font_18 : g_font_14);
    lv_obj_set_style_text_color(tl, lv_color_hex(LIGHT_INK), 0);
    lv_label_set_long_mode(tl, LV_LABEL_LONG_MODE_DOTS);
    lv_obj_set_pos(tl, 24, 28);
    lv_obj_set_size(tl, right ? 190 : 344, 28);

    if (right && right[0]) {
        lv_obj_t * rl = lv_label_create(card);
        lv_label_set_text(rl, right);
        set_font(rl, strlen(right) > 14 ? (g_font_12 ? g_font_12 : g_font_14)
                                        : (g_font_14 ? g_font_14 : g_font_12));
        lv_obj_set_style_text_color(rl, lv_color_hex(LIGHT_MUTED), 0);
        lv_obj_set_style_text_align(rl, LV_TEXT_ALIGN_RIGHT, 0);
        lv_label_set_long_mode(rl, LV_LABEL_LONG_MODE_DOTS);
        if (strlen(right) > 14) lv_obj_set_pos(rl, 214, 32);
        else lv_obj_set_pos(rl, 226, 31);
        lv_obj_set_size(rl, 166, 22);
    }

    lv_obj_t * chev = shelf_icon_create(card, "chevron_right", 396, 30, 24);
    lv_obj_set_style_image_recolor(chev, lv_color_hex(LIGHT_MUTED), 0);
    lv_obj_set_style_image_recolor_opa(chev, LV_OPA_COVER, 0);
    return card;
}

static void lic_project_cb(lv_event_t * e)
{
    lv_event_stop_bubbling(e);
    g_lic_index = (int) (intptr_t) lv_event_get_user_data(e);
    nav_push(g_page);
    g_nav_reverse = false;
    request_page(PAGE_LICENSE_PROJECT);
}

static void lic_license_cb(lv_event_t * e)
{
    lv_event_stop_bubbling(e);
    g_lic_doc_mode = 0;
    nav_push(g_page);
    g_nav_reverse = false;
    request_page(PAGE_LICENSE_DOC);
}

static void lic_readme_cb(lv_event_t * e)
{
    lv_event_stop_bubbling(e);
    g_lic_doc_mode = 1;
    nav_push(g_page);
    g_nav_reverse = false;
    request_page(PAGE_LICENSE_DOC);
}

static void lic_sponsor_cb(lv_event_t * e)
{
    lv_event_stop_bubbling(e);
    nav_push(g_page);
    g_nav_reverse = false;
    request_page(PAGE_LICENSE_SPONSOR);
}

static void lic_github_cb(lv_event_t * e)
{
    lv_event_stop_bubbling(e);
    nav_push(g_page);
    g_nav_reverse = false;
    request_page(PAGE_LICENSE_LINK);
}

static void lic_open_license_cb(lv_event_t * e)
{
    lv_event_stop_bubbling(e);
    nav_push(g_page);
    g_nav_reverse = false;
    request_page(PAGE_LICENSE);
}

static const shelf_license_entry_t * lic_current(void)
{
    if (g_lic_index < 0 || g_lic_index >= g_shelf_license_entry_count) return NULL;
    return &g_shelf_license_entries[g_lic_index];
}

static const lv_image_dsc_t k_about_aria_dsc = {
    .header = {
        .magic = LV_IMAGE_HEADER_MAGIC,
        .cf = LV_COLOR_FORMAT_ARGB8888,
        .w = ABOUT_ARIA_W,
        .h = ABOUT_ARIA_H,
        .stride = ABOUT_ARIA_W * 4,
    },
    .data_size = sizeof(k_about_aria_bgra),
    .data = k_about_aria_bgra,
};

static const lv_image_dsc_t k_about_os_dsc = {
    .header = {
        .magic = LV_IMAGE_HEADER_MAGIC,
        .cf = LV_COLOR_FORMAT_A8,
        .w = ABOUT_OS_W,
        .h = ABOUT_OS_H,
        .stride = ABOUT_OS_W,
    },
    .data_size = sizeof(k_about_os_a8),
    .data = k_about_os_a8,
};

static const lv_image_dsc_t k_about_r1_dsc = {
    .header = {
        .magic = LV_IMAGE_HEADER_MAGIC,
        .cf = LV_COLOR_FORMAT_A8,
        .w = ABOUT_R1_W,
        .h = ABOUT_R1_H,
        .stride = ABOUT_R1_W,
    },
    .data_size = sizeof(k_about_r1_a8),
    .data = k_about_r1_a8,
};

static const lv_image_dsc_t k_about_ing_dsc = {
    .header = {
        .magic = LV_IMAGE_HEADER_MAGIC,
        .cf = LV_COLOR_FORMAT_A8,
        .w = ABOUT_ING_W,
        .h = ABOUT_ING_H,
        .stride = ABOUT_ING_W,
    },
    .data_size = sizeof(k_about_ing_a8),
    .data = k_about_ing_a8,
};

static const lv_image_dsc_t k_about_cl_dsc = {
    .header = {
        .magic = LV_IMAGE_HEADER_MAGIC,
        .cf = LV_COLOR_FORMAT_A8,
        .w = ABOUT_CL_W,
        .h = ABOUT_CL_H,
        .stride = ABOUT_CL_W,
    },
    .data_size = sizeof(k_about_cl_a8),
    .data = k_about_cl_a8,
};

static lv_obj_t * g_about_bars[3];
static lv_obj_t * g_about_word_wrap;

static void about_anim_y_cb(void * var, int32_t v) { lv_obj_set_y((lv_obj_t *) var, v); }
static void about_anim_h_cb(void * var, int32_t v) { lv_obj_set_height((lv_obj_t *) var, v); }
static void about_anim_opa_cb(void * var, int32_t v) { lv_obj_set_style_opa((lv_obj_t *) var, (lv_opa_t) v, 0); }

static void about_hero_delete_cb(lv_event_t * e)
{
    (void) e;
    g_about_bars[0] = g_about_bars[1] = g_about_bars[2] = NULL;
    g_about_word_wrap = NULL;
}

static void about_play_hero_anim(void)
{
    static const int bar_h[3] = { 22, 38, 26 };
    const int bar_base_y = 48;

    for (int i = 0; i < 3; i++) {
        lv_obj_t * b = g_about_bars[i];
        if (!b) continue;
        lv_anim_delete(b, about_anim_y_cb);
        lv_anim_delete(b, about_anim_h_cb);
        lv_anim_delete(b, about_anim_opa_cb);
        lv_obj_set_y(b, bar_base_y + 8);
        lv_obj_set_height(b, 6);
        lv_obj_set_style_opa(b, 0, 0);

        uint32_t dly = (uint32_t) (i * 55);
        lv_anim_t ay;
        lv_anim_init(&ay);
        lv_anim_set_var(&ay, b);
        lv_anim_set_values(&ay, bar_base_y + 8, bar_base_y - bar_h[i]);
        lv_anim_set_delay(&ay, dly);
        lv_anim_set_duration(&ay, 260);
        lv_anim_set_path_cb(&ay, lv_anim_path_overshoot);
        lv_anim_set_exec_cb(&ay, about_anim_y_cb);
        lv_anim_start(&ay);

        lv_anim_t ah;
        lv_anim_init(&ah);
        lv_anim_set_var(&ah, b);
        lv_anim_set_values(&ah, 6, bar_h[i]);
        lv_anim_set_delay(&ah, dly);
        lv_anim_set_duration(&ah, 260);
        lv_anim_set_path_cb(&ah, lv_anim_path_overshoot);
        lv_anim_set_exec_cb(&ah, about_anim_h_cb);
        lv_anim_start(&ah);

        lv_anim_t ao;
        lv_anim_init(&ao);
        lv_anim_set_var(&ao, b);
        lv_anim_set_values(&ao, 0, LV_OPA_COVER);
        lv_anim_set_delay(&ao, dly);
        lv_anim_set_duration(&ao, 170);
        lv_anim_set_path_cb(&ao, lv_anim_path_ease_out);
        lv_anim_set_exec_cb(&ao, about_anim_opa_cb);
        lv_anim_start(&ao);
    }

    if (g_about_word_wrap) {
        lv_anim_delete(g_about_word_wrap, about_anim_y_cb);
        lv_anim_delete(g_about_word_wrap, about_anim_opa_cb);
        lv_obj_set_y(g_about_word_wrap, 80);
        lv_obj_set_style_opa(g_about_word_wrap, 0, 0);

        lv_anim_t ay;
        lv_anim_init(&ay);
        lv_anim_set_var(&ay, g_about_word_wrap);
        lv_anim_set_values(&ay, 80, 64);
        lv_anim_set_delay(&ay, 35);
        lv_anim_set_duration(&ay, 280);
        lv_anim_set_path_cb(&ay, lv_anim_path_ease_out);
        lv_anim_set_exec_cb(&ay, about_anim_y_cb);
        lv_anim_start(&ay);

        lv_anim_t ao;
        lv_anim_init(&ao);
        lv_anim_set_var(&ao, g_about_word_wrap);
        lv_anim_set_values(&ao, 0, LV_OPA_COVER);
        lv_anim_set_delay(&ao, 35);
        lv_anim_set_duration(&ao, 210);
        lv_anim_set_path_cb(&ao, lv_anim_path_ease_out);
        lv_anim_set_exec_cb(&ao, about_anim_opa_cb);
        lv_anim_start(&ao);
    }
}

static void about_hero_click_cb(lv_event_t * e)
{
    lv_event_stop_bubbling(e);
    about_play_hero_anim();
}

static lv_obj_t * about_add_info_row(lv_obj_t * card, int y, const char * key,
                                     const char * val, const char * val2, bool last)
{
    int rh = val2 ? 96 : 84;
    lv_obj_t * row = ui_obj(card, 0, y, 436, rh);
    lv_obj_clear_flag(row, LV_OBJ_FLAG_CLICKABLE);

    bool long_key = (key && strlen(key) > 16);
    lv_obj_t * kl = lv_label_create(row);
    lv_label_set_text(kl, key);
    set_font(kl, (!long_key && g_font_24) ? g_font_24 : g_font_18);
    lv_obj_set_style_text_color(kl, lv_color_hex(LIGHT_INK), 0);
    lv_label_set_long_mode(kl, LV_LABEL_LONG_MODE_DOTS);
    lv_obj_set_pos(kl, 22, long_key ? (val2 ? 36 : 30) : (val2 ? 32 : 27));
    lv_obj_set_size(kl, 178, long_key ? 26 : 32);

    lv_obj_t * vl = lv_label_create(row);
    lv_label_set_text(vl, val);
    set_font(vl, g_font_18 ? g_font_18 : g_font_14);
    lv_obj_set_style_text_color(vl, lv_color_hex(LIGHT_MUTED), 0);
    lv_obj_set_style_text_align(vl, LV_TEXT_ALIGN_RIGHT, 0);
    lv_label_set_long_mode(vl, LV_LABEL_LONG_MODE_DOTS);
    lv_obj_set_pos(vl, 204, val2 ? 18 : 30);
    lv_obj_set_size(vl, 210, 26);

    if (val2) {
        lv_obj_t * v2 = lv_label_create(row);
        lv_label_set_text(v2, val2);
        set_font(v2, g_font_18 ? g_font_18 : g_font_14);
        lv_obj_set_style_text_color(v2, lv_color_hex(LIGHT_MUTED), 0);
        lv_obj_set_style_text_align(v2, LV_TEXT_ALIGN_RIGHT, 0);
        lv_label_set_long_mode(v2, LV_LABEL_LONG_MODE_DOTS);
        lv_obj_set_pos(v2, 204, 52);
        lv_obj_set_size(v2, 210, 26);
    }

    if (!last) {
        lv_obj_t * div = ui_obj(card, 22, y + rh - 1, 392, 1);
        lv_obj_clear_flag(div, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_set_style_bg_color(div, lv_color_hex(LIGHT_BORDER), 0);
        lv_obj_set_style_bg_opa(div, LV_OPA_COVER, 0);
    }
    return row;
}

static void about_open_support_cb(lv_event_t * e)
{
    lv_event_stop_bubbling(e);
    nav_push(g_page);
    g_nav_reverse = false;
    request_page(PAGE_ABOUT_SUPPORT);
}

static void build_about_page(void)
{
    lv_obj_t * sc = build_db_scroll_page("关于本机");
    bool dark = shelf_ui_dark_mode();
    uint32_t wm_col = dark ? 0xFFFFFFu : 0x6750A4u;
    lv_opa_t wm_opa = dark ? 34 : 30;
    g_about_bars[0] = g_about_bars[1] = g_about_bars[2] = NULL;
    g_about_word_wrap = NULL;

    int y = 216;

    /* 1. Clean, commanding AriaOS Hero (replays animation on enter or tap; no pill clutter) */
    lv_obj_t * hero = ui_obj(sc, 22, y, 436, 128);
    lv_obj_add_flag(hero, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(hero, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_add_event_cb(hero, about_hero_click_cb, LV_EVENT_SHORT_CLICKED, NULL);
    lv_obj_add_event_cb(hero, about_hero_delete_cb, LV_EVENT_DELETE, NULL);

    static const int bar_dx[3] = { -16, 0, 16 };
    static const uint32_t bar_col[3] = { 0x92B4FFu, 0xF6A2BDu, 0x9AE0C6u };
    for (int i = 0; i < 3; i++) {
        lv_obj_t * b = ui_obj(hero, 218 + bar_dx[i] - 3, 48, 7, 6);
        lv_obj_clear_flag(b, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_set_style_bg_color(b, lv_color_hex(bar_col[i]), 0);
        lv_obj_set_style_bg_opa(b, LV_OPA_COVER, 0);
        lv_obj_set_style_radius(b, 4, 0);
        g_about_bars[i] = b;
    }

    int word_w = ABOUT_ARIA_W + ABOUT_OS_W - 6;
    g_about_word_wrap = ui_obj(hero, (436 - word_w) / 2, 64, word_w, ABOUT_ARIA_H);
    lv_obj_clear_flag(g_about_word_wrap, LV_OBJ_FLAG_CLICKABLE);

    lv_obj_t * aria_im = lv_image_create(g_about_word_wrap);
    lv_obj_remove_style_all(aria_im);
    lv_image_set_src(aria_im, &k_about_aria_dsc);
    lv_image_set_inner_align(aria_im, LV_IMAGE_ALIGN_TOP_LEFT);
    lv_obj_set_pos(aria_im, 0, 0);
    lv_obj_set_size(aria_im, ABOUT_ARIA_W, ABOUT_ARIA_H);
    lv_obj_clear_flag(aria_im, LV_OBJ_FLAG_CLICKABLE);

    lv_obj_t * os_im = lv_image_create(g_about_word_wrap);
    lv_obj_remove_style_all(os_im);
    lv_image_set_src(os_im, &k_about_os_dsc);
    lv_image_set_inner_align(os_im, LV_IMAGE_ALIGN_TOP_LEFT);
    lv_obj_set_pos(os_im, ABOUT_ARIA_W - 6, 0);
    lv_obj_set_size(os_im, ABOUT_OS_W, ABOUT_OS_H);
    lv_obj_set_style_image_recolor(os_im, lv_color_hex(LIGHT_INK), 0);
    lv_obj_set_style_image_recolor_opa(os_im, LV_OPA_COVER, 0);
    lv_obj_set_style_opa(os_im, dark ? 230 : 238, 0);
    lv_obj_clear_flag(os_im, LV_OBJ_FLAG_CLICKABLE);

    about_play_hero_anim();
    y += 144;

    /* 2. Asymmetric Bento Hardware Grid (roomy 256px height matching full Settings scale) */
    lv_obj_t * c_dev = ui_obj(sc, 22, y, 212, 256);
    light_surface(c_dev, LIGHT_CARD, 26);
    lv_obj_set_style_clip_corner(c_dev, true, 0);
    lv_obj_clear_flag(c_dev, LV_OBJ_FLAG_CLICKABLE);

    lv_obj_t * r1_wm = lv_image_create(c_dev);
    lv_obj_remove_style_all(r1_wm);
    lv_image_set_src(r1_wm, &k_about_r1_dsc);
    lv_image_set_inner_align(r1_wm, LV_IMAGE_ALIGN_TOP_LEFT);
    lv_obj_set_pos(r1_wm, 212 - ABOUT_R1_W - 12, 256 - ABOUT_R1_H - 12);
    lv_obj_set_size(r1_wm, ABOUT_R1_W, ABOUT_R1_H);
    lv_obj_set_style_image_recolor(r1_wm, lv_color_hex(wm_col), 0);
    lv_obj_set_style_image_recolor_opa(r1_wm, LV_OPA_COVER, 0);
    lv_obj_set_style_opa(r1_wm, (lv_opa_t) (wm_opa + 18), 0);
    lv_obj_clear_flag(r1_wm, LV_OBJ_FLAG_CLICKABLE);

    lv_obj_t * dl1 = lv_label_create(c_dev);
    lv_label_set_text(dl1, TR("设备名称"));
    set_font(dl1, g_font_14);
    lv_obj_set_style_text_color(dl1, lv_color_hex(LIGHT_MUTED), 0);
    lv_obj_set_pos(dl1, 20, 20);

    lv_obj_t * dl2 = lv_label_create(c_dev);
    lv_label_set_text(dl2, "HiBy R1");
    set_font(dl2, g_font_30 ? g_font_30 : g_font_24);
    lv_obj_set_style_text_color(dl2, lv_color_hex(LIGHT_INK), 0);
    lv_obj_set_pos(dl2, 20, 46);

    lv_obj_t * dl3 = lv_label_create(c_dev);
    lv_label_set_text(dl3, "Hi-Res DAP");
    set_font(dl3, g_font_14);
    lv_obj_set_style_text_color(dl3, lv_color_hex(LIGHT_MUTED), 0);
    lv_obj_set_pos(dl3, 20, 86);

    /* Right Top: Processor (Ingenic X1600E + monochrome line-art watermark) */
    lv_obj_t * c_cpu = ui_obj(sc, 246, y, 212, 122);
    light_surface(c_cpu, LIGHT_CARD, 26);
    lv_obj_set_style_clip_corner(c_cpu, true, 0);
    lv_obj_clear_flag(c_cpu, LV_OBJ_FLAG_CLICKABLE);

    lv_obj_t * ing_wm = lv_image_create(c_cpu);
    lv_obj_remove_style_all(ing_wm);
    lv_image_set_src(ing_wm, &k_about_ing_dsc);
    lv_image_set_inner_align(ing_wm, LV_IMAGE_ALIGN_TOP_LEFT);
    lv_obj_set_pos(ing_wm, 212 - ABOUT_ING_W - 6, 122 - ABOUT_ING_H - 4);
    lv_obj_set_size(ing_wm, ABOUT_ING_W, ABOUT_ING_H);
    lv_obj_set_style_image_recolor(ing_wm, lv_color_hex(wm_col), 0);
    lv_obj_set_style_image_recolor_opa(ing_wm, LV_OPA_COVER, 0);
    lv_obj_set_style_opa(ing_wm, wm_opa, 0);
    lv_obj_clear_flag(ing_wm, LV_OBJ_FLAG_CLICKABLE);

    lv_obj_t * cl1 = lv_label_create(c_cpu);
    lv_label_set_text(cl1, TR("处理器"));
    set_font(cl1, g_font_14);
    lv_obj_set_style_text_color(cl1, lv_color_hex(LIGHT_MUTED), 0);
    lv_obj_set_pos(cl1, 18, 18);

    const char * cpu_name = TR("君正 X1600E");
    bool cpu_cjk = (strcmp(cpu_name, "君正 X1600E") == 0);
    lv_obj_t * cl2 = lv_label_create(c_cpu);
    lv_label_set_text(cl2, cpu_name);
    set_font(cl2, (cpu_cjk && g_font_24) ? g_font_24 : g_font_18);
    lv_obj_set_style_text_color(cl2, lv_color_hex(LIGHT_INK), 0);
    lv_label_set_long_mode(cl2, LV_LABEL_LONG_MODE_DOTS);
    lv_obj_set_pos(cl2, 18, cpu_cjk ? 44 : 48);
    lv_obj_set_size(cl2, 184, cpu_cjk ? 32 : 26);

    lv_obj_t * cl3 = lv_label_create(c_cpu);
    lv_label_set_text(cl3, "XBurst  1.0 GHz");
    set_font(cl3, g_font_14);
    lv_obj_set_style_text_color(cl3, lv_color_hex(LIGHT_MUTED), 0);
    lv_obj_set_pos(cl3, 18, 82);

    /* Right Bottom: DAC (Cirrus Logic CS43131 + monochrome cloud-wave watermark) */
    lv_obj_t * c_dac = ui_obj(sc, 246, y + 134, 212, 122);
    light_surface(c_dac, LIGHT_CARD, 26);
    lv_obj_set_style_clip_corner(c_dac, true, 0);
    lv_obj_clear_flag(c_dac, LV_OBJ_FLAG_CLICKABLE);

    lv_obj_t * cl_wm = lv_image_create(c_dac);
    lv_obj_remove_style_all(cl_wm);
    lv_image_set_src(cl_wm, &k_about_cl_dsc);
    lv_image_set_inner_align(cl_wm, LV_IMAGE_ALIGN_TOP_LEFT);
    lv_obj_set_pos(cl_wm, 212 - ABOUT_CL_W - 8, 12);
    lv_obj_set_size(cl_wm, ABOUT_CL_W, ABOUT_CL_H);
    lv_obj_set_style_image_recolor(cl_wm, lv_color_hex(wm_col), 0);
    lv_obj_set_style_image_recolor_opa(cl_wm, LV_OPA_COVER, 0);
    lv_obj_set_style_opa(cl_wm, wm_opa, 0);
    lv_obj_clear_flag(cl_wm, LV_OBJ_FLAG_CLICKABLE);

    lv_obj_t * al1 = lv_label_create(c_dac);
    lv_label_set_text(al1, TR("音频解码"));
    set_font(al1, g_font_14);
    lv_obj_set_style_text_color(al1, lv_color_hex(LIGHT_MUTED), 0);
    lv_obj_set_pos(al1, 18, 18);

    lv_obj_t * al2 = lv_label_create(c_dac);
    lv_label_set_text(al2, "CS43131");
    set_font(al2, g_font_24 ? g_font_24 : g_font_18);
    lv_obj_set_style_text_color(al2, lv_color_hex(LIGHT_INK), 0);
    lv_obj_set_pos(al2, 18, 44);

    lv_obj_t * dac_pill = ui_obj(c_dac, 16, 80, 180, 26);
    lv_obj_clear_flag(dac_pill, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_bg_color(dac_pill, lv_color_hex(LIGHT_SELECTED), 0);
    lv_obj_set_style_bg_opa(dac_pill, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(dac_pill, 13, 0);
    lv_obj_t * dac_pl = lv_label_create(dac_pill);
    lv_label_set_text(dac_pl, "32-bit/384kHz  DSD256");
    set_font(dac_pl, g_font_12);
    lv_obj_set_style_text_color(dac_pl, lv_color_hex(LIGHT_PRIMARY), 0);
    lv_obj_center(dac_pl);

    y += 268;

    /* 3. Dual-Column Hardware Spec Bar (RAM +24 MB ZRAM | Display & Battery) */
    lv_obj_t * c_hw = ui_obj(sc, 22, y, 436, 114);
    light_surface(c_hw, LIGHT_CARD, 26);
    lv_obj_clear_flag(c_hw, LV_OBJ_FLAG_CLICKABLE);

    lv_obj_t * rm1 = lv_label_create(c_hw);
    lv_label_set_text(rm1, TR("运行内存"));
    set_font(rm1, g_font_14);
    lv_obj_set_style_text_color(rm1, lv_color_hex(LIGHT_MUTED), 0);
    lv_obj_set_pos(rm1, 20, 16);

    lv_obj_t * rm2 = lv_label_create(c_hw);
    lv_label_set_text(rm2, "64 MB");
    set_font(rm2, g_font_24 ? g_font_24 : g_font_18);
    lv_obj_set_style_text_color(rm2, lv_color_hex(LIGHT_INK), 0);
    lv_obj_set_pos(rm2, 20, 40);

    lv_obj_t * zpill = ui_obj(c_hw, 20, 74, 128, 24);
    lv_obj_clear_flag(zpill, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_bg_color(zpill, lv_color_hex(LIGHT_SELECTED), 0);
    lv_obj_set_style_bg_opa(zpill, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(zpill, 12, 0);
    lv_obj_t * zpl = lv_label_create(zpill);
    lv_label_set_text(zpl, "+24 MB ZRAM");
    set_font(zpl, g_font_14);
    lv_obj_set_style_text_color(zpl, lv_color_hex(LIGHT_PRIMARY), 0);
    lv_obj_center(zpl);

    lv_obj_t * hw_div = ui_obj(c_hw, 218, 22, 1, 70);
    lv_obj_clear_flag(hw_div, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_bg_color(hw_div, lv_color_hex(LIGHT_BORDER), 0);
    lv_obj_set_style_bg_opa(hw_div, LV_OPA_COVER, 0);

    lv_obj_t * sc1 = lv_label_create(c_hw);
    lv_label_set_text(sc1, TR("屏幕与电池"));
    set_font(sc1, g_font_14);
    lv_obj_set_style_text_color(sc1, lv_color_hex(LIGHT_MUTED), 0);
    lv_obj_set_pos(sc1, 238, 16);

    lv_obj_t * sc2 = lv_label_create(c_hw);
    lv_label_set_text(sc2, "480 × 800");
    set_font(sc2, g_font_24 ? g_font_24 : g_font_18);
    lv_obj_set_style_text_color(sc2, lv_color_hex(LIGHT_INK), 0);
    lv_obj_set_pos(sc2, 238, 40);

    lv_obj_t * sc3 = lv_label_create(c_hw);
    lv_label_set_text(sc3, "3.0\" IPS  1150 mAh");
    set_font(sc3, g_font_14);
    lv_obj_set_style_text_color(sc3, lv_color_hex(LIGHT_MUTED), 0);
    lv_obj_set_pos(sc3, 238, 76);

    y += 126;

    /* 4. Live System & Storage Info Card */
    char stor_avail[64] = "";
    char stor_total[64] = "";
    bool has_stor = false;
    struct statvfs vfs;
    if (statvfs("/card", &vfs) == 0 && vfs.f_blocks > 0) {
        has_stor = true;
    } else if (statvfs(shelf_root(), &vfs) == 0 && vfs.f_blocks > 0) {
        has_stor = true;
    }
    if (has_stor) {
        double tot_gb = (double) vfs.f_blocks * (double) vfs.f_frsize / (1024.0 * 1024.0 * 1024.0);
        double free_gb = (double) vfs.f_bavail * (double) vfs.f_frsize / (1024.0 * 1024.0 * 1024.0);
        snprintf(stor_avail, sizeof(stor_avail), "%s  %.1f GB", TR("可用空间"), free_gb);
        snprintf(stor_total, sizeof(stor_total), "%s  %.1f GB", TR("总容量"), tot_gb);
    } else {
        snprintf(stor_avail, sizeof(stor_avail), "%s", TR("未挂载"));
    }

    char lib_buf[64];
    shelf_audio_state_t ast;
    memset(&ast, 0, sizeof(ast));
    if (shelf_audio_read_state(&ast) && ast.total > 0)
        snprintf(lib_buf, sizeof(lib_buf), TR("%d 首曲目"), ast.total);
    else
        snprintf(lib_buf, sizeof(lib_buf), "0");

    char kern_buf[96] = "Linux 4.4.94+";
    struct utsname un;
    if (uname(&un) == 0) {
        if (strncmp(un.release, "4.4.94", 6) == 0)
            snprintf(kern_buf, sizeof(kern_buf), "%s 4.4.94+", un.sysname);
        else
            snprintf(kern_buf, sizeof(kern_buf), "%s %s", un.sysname, un.release);
    }

    int info_h = (has_stor ? 96 : 84) + 84 * 3;
    lv_obj_t * c_info = ui_obj(sc, 22, y, 436, info_h);
    light_surface(c_info, LIGHT_CARD, 26);
    lv_obj_clear_flag(c_info, LV_OBJ_FLAG_CLICKABLE);

    int ry = 0;
    about_add_info_row(c_info, ry, TR("存储卡空间"), stor_avail, has_stor ? stor_total : NULL, false);
    ry += has_stor ? 96 : 84;
    about_add_info_row(c_info, ry, TR("AriaOS 版本"), "1.0  Shelf Core", NULL, false);
    ry += 84;
    about_add_info_row(c_info, ry, TR("本地曲库"), lib_buf, NULL, false);
    ry += 84;
    about_add_info_row(c_info, ry, TR("内核版本"), kern_buf, NULL, true);

    y += info_h + 12;

    /* 5. Bottom grouped entry card: License + Support AriaOS */
    lv_obj_t * c_bot = ui_obj(sc, 22, y, 436, 168);
    light_surface(c_bot, LIGHT_CARD, 26);
    lv_obj_set_style_clip_corner(c_bot, true, 0);
    lv_obj_clear_flag(c_bot, LV_OBJ_FLAG_CLICKABLE);

    /* Row 1: 许可证 (clean, no subtitle) */
    lv_obj_t * r_lic = ui_obj(c_bot, 0, 0, 436, 84);
    lv_obj_add_flag(r_lic, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(r_lic, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_set_style_bg_color(r_lic, lv_color_hex(LIGHT_INK), LV_PART_MAIN | LV_STATE_PRESSED);
    lv_obj_set_style_bg_opa(r_lic, 14, LV_PART_MAIN | LV_STATE_PRESSED);
    lv_obj_add_event_cb(r_lic, lic_open_license_cb, LV_EVENT_SHORT_CLICKED, NULL);

    lv_obj_t * t = lv_label_create(r_lic);
    lv_label_set_text(t, TR("许可证"));
    set_font(t, g_font_24 ? g_font_24 : g_font_18);
    lv_obj_set_style_text_color(t, lv_color_hex(LIGHT_INK), 0);
    lv_obj_set_pos(t, 22, 27);

    lv_obj_t * chev = shelf_icon_create(r_lic, "chevron_right", 396, 30, 24);
    lv_obj_set_style_image_recolor(chev, lv_color_hex(LIGHT_MUTED), 0);
    lv_obj_set_style_image_recolor_opa(chev, LV_OPA_COVER, 0);

    lv_obj_t * bdiv = ui_obj(c_bot, 22, 83, 392, 1);
    lv_obj_clear_flag(bdiv, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_bg_color(bdiv, lv_color_hex(LIGHT_BORDER), 0);
    lv_obj_set_style_bg_opa(bdiv, LV_OPA_COVER, 0);

    /* Row 2: 支持 AriaOS */
    lv_obj_t * r_sup = ui_obj(c_bot, 0, 84, 436, 84);
    lv_obj_add_flag(r_sup, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(r_sup, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_set_style_bg_color(r_sup, lv_color_hex(LIGHT_INK), LV_PART_MAIN | LV_STATE_PRESSED);
    lv_obj_set_style_bg_opa(r_sup, 14, LV_PART_MAIN | LV_STATE_PRESSED);
    lv_obj_add_event_cb(r_sup, about_open_support_cb, LV_EVENT_SHORT_CLICKED, NULL);

    lv_obj_t * st = lv_label_create(r_sup);
    lv_label_set_text(st, TR("支持 AriaOS"));
    set_font(st, g_font_24 ? g_font_24 : g_font_18);
    lv_obj_set_style_text_color(st, lv_color_hex(LIGHT_INK), 0);
    lv_obj_set_pos(st, 22, 27);

    lv_obj_t * schev = shelf_icon_create(r_sup, "chevron_right", 396, 30, 24);
    lv_obj_set_style_image_recolor(schev, lv_color_hex(LIGHT_MUTED), 0);
    lv_obj_set_style_image_recolor_opa(schev, LV_OPA_COVER, 0);

    ui_obj(sc, 0, y + 168, 1, 64);
}

static void build_about_support_page(void)
{
    lv_obj_t * sc = build_db_scroll_page("支持 AriaOS");
    bool dark = shelf_ui_dark_mode();

    lv_obj_t * col = lv_obj_create(sc);
    lv_obj_remove_style_all(col);
    lv_obj_set_pos(col, 22, 224);
    lv_obj_set_size(col, 436, LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(col, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(col, 14, 0);
    lv_obj_set_style_pad_bottom(col, 64, 0);
    lv_obj_clear_flag(col, LV_OBJ_FLAG_CLICKABLE);

    /* Main heartfelt message card */
    lv_obj_t * msg_card = lv_obj_create(col);
    lv_obj_remove_style_all(msg_card);
    lv_obj_set_width(msg_card, 436);
    lv_obj_set_height(msg_card, LV_SIZE_CONTENT);
    light_surface(msg_card, LIGHT_CARD, 26);
    lv_obj_set_flex_flow(msg_card, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_all(msg_card, 24, 0);
    lv_obj_set_style_pad_row(msg_card, 16, 0);
    lv_obj_clear_flag(msg_card, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);

    lv_obj_t * badge = lv_obj_create(msg_card);
    lv_obj_remove_style_all(badge);
    lv_obj_set_size(badge, 52, 52);
    lv_obj_set_style_bg_color(badge, lv_color_hex(dark ? 0x3F2028 : 0xFDE7E9), 0);
    lv_obj_set_style_bg_opa(badge, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(badge, 26, 0);
    lv_obj_clear_flag(badge, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_t * hic = shelf_icon_create(badge, "favorite_fill", 13, 13, 26);
    lv_obj_set_style_image_recolor(hic, lv_color_hex(dark ? 0xF26C78 : 0xE03E52), 0);
    lv_obj_set_style_image_recolor_opa(hic, LV_OPA_COVER, 0);

    lv_obj_t * body = lv_label_create(msg_card);
    lv_label_set_text(body,
        TR("谢谢您支持AriaOS!我没有可用的海外收款方式和社交媒体，如果您觉得AriaOS是个不错的系统，请在我的Github仓库给我点一个Star，或者将其分享给你认识的人，万分感谢！如果您有什么意见，欢迎提出issue，或者给我发送邮箱z3195253397@163.com。"));
    set_font(body, g_font_18 ? g_font_18 : g_font_14);
    lv_label_set_long_mode(body, LV_LABEL_LONG_MODE_WRAP);
    lv_obj_set_width(body, 388);
    lv_obj_set_style_text_color(body, lv_color_hex(LIGHT_INK), 0);
    lv_obj_set_style_text_line_space(body, 8, 0);

    /* Quick reference info card: GitHub & Email */
    lv_obj_t * ref_card = lv_obj_create(col);
    lv_obj_remove_style_all(ref_card);
    lv_obj_set_size(ref_card, 436, 168);
    light_surface(ref_card, LIGHT_CARD, 26);
    lv_obj_clear_flag(ref_card, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);

    lv_obj_t * g1 = lv_label_create(ref_card);
    lv_label_set_text(g1, "GitHub");
    set_font(g1, g_font_14);
    lv_obj_set_style_text_color(g1, lv_color_hex(LIGHT_MUTED), 0);
    lv_obj_set_pos(g1, 22, 16);

    lv_obj_t * g2 = lv_label_create(ref_card);
    lv_label_set_text(g2, "github.com/VangerXiao/AriaOS");
    set_font(g2, g_font_18 ? g_font_18 : g_font_14);
    lv_obj_set_style_text_color(g2, lv_color_hex(LIGHT_PRIMARY), 0);
    lv_label_set_long_mode(g2, LV_LABEL_LONG_MODE_DOTS);
    lv_obj_set_pos(g2, 22, 42);
    lv_obj_set_width(g2, 392);

    lv_obj_t * rdiv = ui_obj(ref_card, 22, 83, 392, 1);
    lv_obj_clear_flag(rdiv, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_bg_color(rdiv, lv_color_hex(LIGHT_BORDER), 0);
    lv_obj_set_style_bg_opa(rdiv, LV_OPA_COVER, 0);

    lv_obj_t * e1 = lv_label_create(ref_card);
    lv_label_set_text(e1, TR("联系邮箱"));
    set_font(e1, g_font_14);
    lv_obj_set_style_text_color(e1, lv_color_hex(LIGHT_MUTED), 0);
    lv_obj_set_pos(e1, 22, 100);

    lv_obj_t * e2 = lv_label_create(ref_card);
    lv_label_set_text(e2, "z3195253397@163.com");
    set_font(e2, g_font_18 ? g_font_18 : g_font_14);
    lv_obj_set_style_text_color(e2, lv_color_hex(LIGHT_INK), 0);
    lv_label_set_long_mode(e2, LV_LABEL_LONG_MODE_DOTS);
    lv_obj_set_pos(e2, 22, 126);
    lv_obj_set_width(e2, 392);
}

static void build_license_page(void)
{
    lv_obj_t * sc = build_db_scroll_page("许可证");
    lv_obj_t * col = lic_column(sc);
    lic_paragraph(col,
        TR("AriaOS 绝非从零开始，而是站在了巨人的肩膀上。这些开源的系统与组件为 AriaOS 的构建提供了巨大便利。以下是各自组件对应的许可证，AriaOS 本身基于 GPL v3 开源。页面中所涉硬件品牌与商标归各自权利人所有。"));
    for (int i = 0; i < g_shelf_license_entry_count; i++) {
        const shelf_license_entry_t * e = &g_shelf_license_entries[i];
        lic_card(col, e->name, e->license_short, lic_project_cb, (void *) (intptr_t) i);
    }
}

static void build_license_project_page(void)
{
    const shelf_license_entry_t * e = lic_current();
    if (!e) {
        build_license_page();
        return;
    }
    lv_obj_t * sc = build_db_scroll_page(e->name);
    lv_obj_t * col = lic_column(sc);

    char summary[640];
    snprintf(summary, sizeof(summary), TR("Copyright ©%s。基于%s开源。"), e->holder, e->license_short);
    lv_obj_t * sum_lbl = lic_paragraph(col, summary);
    lv_obj_set_width(sum_lbl, 444);

    lic_card(col, e->license_short, NULL, lic_license_cb, NULL);
    if (e->readme_text && e->readme_text[0])
        lic_card(col, "Readme", NULL, lic_readme_cb, NULL);
    if (e->sponsor_url && e->sponsor_url[0]) {
        char sponsor[160];
        snprintf(sponsor, sizeof(sponsor), TR("赞助%s"), e->name);
        lic_card(col, sponsor, NULL, lic_sponsor_cb, NULL);
    }
    if (e->github_url && e->github_url[0])
        lic_card(col, "Github", NULL, lic_github_cb, NULL);
}

static void lic_add_text_blocks(lv_obj_t * col, const char * body)
{
    if (!body || !body[0]) return;
    size_t len = strlen(body);
    size_t pos = 0;
    while (pos < len) {
        size_t take = len - pos;
        if (take > 800) {
            size_t cut = 800;
            while (cut > 200 && body[pos + cut - 1] != '\n') cut--;
            if (cut >= 200) {
                take = cut;
            } else {
                take = 800;
                while (take > 0 && (((unsigned char) body[pos + take]) & 0xC0) == 0x80)
                    take--;
                if (take == 0) take = 800;
            }
        }
        char * chunk = (char *) malloc(take + 1);
        if (!chunk) return;
        memcpy(chunk, body + pos, take);
        chunk[take] = '\0';
        lv_obj_t * l = lv_label_create(col);
        lv_label_set_text(l, chunk);
        free(chunk);
        set_font(l, g_font_14 ? g_font_14 : g_font_12);
        lv_obj_set_style_text_color(l, lv_color_hex(LIGHT_INK), 0);
        lv_obj_set_style_text_line_space(l, 4, 0);
        lv_label_set_long_mode(l, LV_LABEL_LONG_MODE_WRAP);
        lv_obj_set_width(l, 424);
        pos += take;
    }
}

static void build_license_doc_page(void)
{
    const shelf_license_entry_t * e = lic_current();
    if (!e) {
        build_license_page();
        return;
    }
    const char * title = g_lic_doc_mode ? "Readme" : e->license_short;
    const char * body = g_lic_doc_mode ? e->readme_text : e->license_text;
    lv_obj_t * sc = build_db_scroll_page(title);
    lv_obj_t * col = lic_column(sc);
    lv_obj_set_style_pad_row(col, 0, 0);
    lic_add_text_blocks(col, body);
}

static void lic_qr_section(lv_obj_t * col, const char * label, const char * url, int qr_size)
{
    if (!url || !url[0]) return;
    if (label && label[0]) {
        lv_obj_t * lb = lv_label_create(col);
        lv_label_set_text(lb, label);
        set_font(lb, g_font_18 ? g_font_18 : g_font_14);
        lv_obj_set_style_text_color(lb, lv_color_hex(LIGHT_INK), 0);
        lv_obj_set_style_text_align(lb, LV_TEXT_ALIGN_CENTER, 0);
        lv_obj_set_width(lb, 424);
    }

    int box_sz = qr_size + 24;
    lv_obj_t * box = lv_obj_create(col);
    lv_obj_remove_style_all(box);
    lv_obj_set_size(box, box_sz, box_sz);
    lv_obj_set_style_bg_color(box, lv_color_white(), 0);
    lv_obj_set_style_bg_opa(box, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(box, 20, 0);
    lv_obj_clear_flag(box, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(box, LV_OBJ_FLAG_SCROLLABLE);

    lv_obj_t * qr = lv_qrcode_create(box);
    lv_qrcode_set_size(qr, qr_size);
    lv_qrcode_set_dark_color(qr, lv_color_black());
    lv_qrcode_set_light_color(qr, lv_color_white());
    lv_obj_set_pos(qr, 12, 12);
    lv_obj_clear_flag(qr, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(qr, LV_OBJ_FLAG_SCROLLABLE);
    if (lv_qrcode_update(qr, url, (uint32_t) strlen(url)) != LV_RESULT_OK) {
        lv_obj_add_flag(qr, LV_OBJ_FLAG_HIDDEN);
    }

    lv_obj_t * ul = lv_label_create(col);
    lv_label_set_text(ul, url);
    set_font(ul, g_font_12 ? g_font_12 : g_font_14);
    lv_obj_set_style_text_color(ul, lv_color_hex(LIGHT_MUTED), 0);
    lv_obj_set_style_text_align(ul, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_style_text_line_space(ul, 2, 0);
    lv_label_set_long_mode(ul, LV_LABEL_LONG_MODE_WRAP);
    lv_obj_set_width(ul, 424);
}

static void build_license_sponsor_page(void)
{
    const shelf_license_entry_t * e = lic_current();
    if (!e || !e->sponsor_url) {
        build_license_page();
        return;
    }
    char title[160];
    snprintf(title, sizeof(title), TR("赞助%s"), e->name);
    lv_obj_t * sc = build_db_scroll_page(title);
    lv_obj_t * col = lic_column(sc);
    lv_obj_set_style_pad_row(col, 10, 0);
    lv_obj_set_flex_align(col, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_START);
    lic_paragraph(col, TR("请注意，此赞助和AriaOS没有任何关系。收款码来自其原项目Github仓库的公开赞助链接，链接可能随时失效。"));

    bool two = e->sponsor_url2 && e->sponsor_url2[0];
    lic_qr_section(col, two ? e->sponsor_label : NULL, e->sponsor_url, two ? 160 : 200);
    if (two)
        lic_qr_section(col, e->sponsor_label2, e->sponsor_url2, 160);
}

static void build_license_link_page(void)
{
    const shelf_license_entry_t * e = lic_current();
    if (!e || !e->github_url) {
        build_license_page();
        return;
    }
    lv_obj_t * sc = build_db_scroll_page("Github");
    lv_obj_t * col = lic_column(sc);
    lv_obj_set_style_pad_row(col, 10, 0);
    lv_obj_set_flex_align(col, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_START);
    lic_paragraph(col, TR("扫码在手机上打开原项目 GitHub 仓库。"));
    lic_qr_section(col, NULL, e->github_url, 200);
}

static bool g_reset_armed;
static lv_obj_t * g_reset_btn_lbl;

#ifndef HOST_PREVIEW
static void reset_rm_rf(const char * path)
{
    if (!path || !path[0]) return;
    struct stat st;
    if (lstat(path, &st) != 0) return;
    if (S_ISDIR(st.st_mode)) {
        DIR * d = opendir(path);
        if (d) {
            struct dirent * de;
            while ((de = readdir(d)) != NULL) {
                if (strcmp(de->d_name, ".") == 0 || strcmp(de->d_name, "..") == 0) continue;
                char child[640];
                snprintf(child, sizeof(child), "%s/%s", path, de->d_name);
                reset_rm_rf(child);
            }
            closedir(d);
        }
        rmdir(path);
    } else {
        unlink(path);
    }
}

static bool reset_is_preserved_data_entry(const char * name)
{
    static const char * const keep[] = {
        "sonix_dmrd",
        "sonix_libupnp.so.6.4.1",
        "alsa.conf",
        "bt_macaddr.txt",
        "macaddr.txt",
        "swapfile",
        "dbus",
        "dlna_cast",
        "wifi",
    };
    for (size_t i = 0; i < sizeof(keep) / sizeof(keep[0]); i++) {
        if (strcmp(name, keep[i]) == 0) return true;
    }
    return false;
}

static void reset_ariaos_wipe_data(void)
{
    const char * root = shelf_root();
    if (!root || !root[0]) return;

    /* 1. Delete user configs, logs, database, and wallpapers in shelf_root(). */
    DIR * rd = opendir(root);
    if (rd) {
        struct dirent * de;
        while ((de = readdir(rd)) != NULL) {
            const char * n = de->d_name;
            if (strcmp(n, ".") == 0 || strcmp(n, "..") == 0) continue;
            if (strcmp(n, "system_version.cfg") == 0) continue;
            size_t len = strlen(n);
            bool del = false;
            if (len > 4 && strcmp(n + len - 4, ".cfg") == 0) del = true;
            else if (len > 4 && strcmp(n + len - 4, ".sdb") == 0) del = true;
            else if (len > 4 && strcmp(n + len - 4, ".log") == 0) del = true;
            else if (strcmp(n, "wallpaper_home.raw") == 0 ||
                     strcmp(n, "wallpaper_lock.raw") == 0) del = true;
            if (del) {
                char p[512];
                snprintf(p, sizeof(p), "%s/%s", root, n);
                unlink(p);
            }
        }
        closedir(rd);
    }

    /* 2. Delete caches and store downloads, and wipe only user-installed icon packs
     *    (always preserve built-in Material 3 icon packs: m3_tonal & m3_vibrant). */
    static const char * const top_dirs[] = { "cache", "store" };
    for (size_t i = 0; i < sizeof(top_dirs) / sizeof(top_dirs[0]); i++) {
        char p[512];
        snprintf(p, sizeof(p), "%s/%s", root, top_dirs[i]);
        reset_rm_rf(p);
    }
    char packs_dir[512];
    snprintf(packs_dir, sizeof(packs_dir), "%s/icon_packs", root);
    DIR * pd = opendir(packs_dir);
    if (pd) {
        struct dirent * de;
        while ((de = readdir(pd)) != NULL) {
            const char * n = de->d_name;
            if (strcmp(n, ".") == 0 || strcmp(n, "..") == 0) continue;
            if (strcmp(n, "m3_tonal") == 0 || strcmp(n, "m3_vibrant") == 0) continue;
            char p[640];
            snprintf(p, sizeof(p), "%s/%s", packs_dir, n);
            reset_rm_rf(p);
        }
        closedir(pd);
    }

    /* 3. Remove all non-system third-party apps from <root>/apps/. */
    char apps_dir[512];
    snprintf(apps_dir, sizeof(apps_dir), "%s/apps", root);
    DIR * ad = opendir(apps_dir);
    if (ad) {
        struct dirent * de;
        while ((de = readdir(ad)) != NULL) {
            const char * n = de->d_name;
            if (strcmp(n, ".") == 0 || strcmp(n, "..") == 0) continue;
            if (shelf_app_is_system(n)) continue;
            char p[640];
            snprintf(p, sizeof(p), "%s/%s", apps_dir, n);
            reset_rm_rf(p);
        }
        closedir(ad);
    }

    /* 4. Wipe all personal data inside <root>/data/ while keeping runtime assets. */
    char data_dir[512];
    snprintf(data_dir, sizeof(data_dir), "%s/data", root);
    DIR * dd = opendir(data_dir);
    if (dd) {
        struct dirent * de;
        while ((de = readdir(dd)) != NULL) {
            const char * n = de->d_name;
            if (strcmp(n, ".") == 0 || strcmp(n, "..") == 0) continue;
            if (reset_is_preserved_data_entry(n)) continue;
            char p[640];
            snprintf(p, sizeof(p), "%s/%s", data_dir, n);
            reset_rm_rf(p);
        }
        closedir(dd);
    }
}
#endif

static void reset_ariaos_btn_cb(lv_event_t * e)
{
    (void) e;
    if (!g_reset_armed) {
        g_reset_armed = true;
        if (g_reset_btn_lbl) lv_label_set_text(g_reset_btn_lbl, TR("确认重置并重启"));
        shelf_ui_toast(TR("请再次点击以确认重置"), 2400);
        return;
    }
#ifdef HOST_PREVIEW
    g_reset_armed = false;
    if (g_reset_btn_lbl) lv_label_set_text(g_reset_btn_lbl, TR("立即重置并重启"));
    shelf_ui_toast(TR("预览模式下不会重置系统"), 2000);
#else
    shelf_ui_set_exit_locked(true);
    shelf_ui_toast(TR("正在重置 AriaOS…"), 3000);
    lv_refr_now(NULL);
    shelf_crash_mark_clean_exit();
    reset_ariaos_wipe_data();
    shelf_update_reboot();
#endif
}

static void build_reset_ariaos_page(void)
{
    g_reset_armed = false;
    g_reset_btn_lbl = NULL;

    lv_obj_t * sc = build_db_scroll_page("重置 AriaOS");
    lv_obj_t * col = lv_obj_create(sc);
    lv_obj_remove_style_all(col);
    lv_obj_set_pos(col, 22, 227);
    lv_obj_set_size(col, 436, LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(col, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(col, 16, 0);
    lv_obj_set_style_pad_bottom(col, 64, 0);
    lv_obj_clear_flag(col, LV_OBJ_FLAG_CLICKABLE);

    lv_obj_t * card = lv_obj_create(col);
    lv_obj_remove_style_all(card);
    lv_obj_set_size(card, 436, LV_SIZE_CONTENT);
    light_surface(card, LIGHT_CARD, 24);
    lv_obj_set_flex_flow(card, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_all(card, 22, 0);
    lv_obj_set_style_pad_row(card, 12, 0);
    lv_obj_clear_flag(card, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);

    lv_obj_t * p1 = lv_label_create(card);
    lv_label_set_text(p1, TR("重置后将清除所有 AriaOS 个人设置、Wi-Fi 与蓝牙配对记录、备忘录、闹钟、壁纸、曲库缓存以及您安装的第三方应用与图标包，设备将自动重启并重新进入首次开机引导。"));
    set_font(p1, g_font_14);
    lv_label_set_long_mode(p1, LV_LABEL_LONG_MODE_WRAP);
    lv_obj_set_width(p1, 392);
    lv_obj_set_style_text_color(p1, lv_color_hex(LIGHT_INK), 0);
    lv_obj_set_style_text_line_space(p1, 5, 0);

    lv_obj_t * p2 = lv_label_create(card);
    lv_label_set_text(p2, TR("您存储在存储卡根目录中的音乐、照片、视频等媒体文件不会被删除。"));
    set_font(p2, g_font_14);
    lv_label_set_long_mode(p2, LV_LABEL_LONG_MODE_WRAP);
    lv_obj_set_width(p2, 392);
    lv_obj_set_style_text_color(p2, lv_color_hex(LIGHT_MUTED), 0);
    lv_obj_set_style_text_line_space(p2, 4, 0);

    lv_obj_t * btn = lv_obj_create(col);
    lv_obj_remove_style_all(btn);
    lv_obj_set_size(btn, 436, 58);
    light_surface(btn, 0xD32F2F, 29);
    lv_obj_set_style_bg_color(btn, lv_color_hex(0xB71C1C), LV_STATE_PRESSED);
    lv_obj_add_flag(btn, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(btn, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_add_event_cb(btn, reset_ariaos_btn_cb, LV_EVENT_SHORT_CLICKED, NULL);

    g_reset_btn_lbl = lv_label_create(btn);
    lv_label_set_text(g_reset_btn_lbl, TR("立即重置并重启"));
    set_font(g_reset_btn_lbl, g_font_18 ? g_font_18 : g_font_14);
    lv_obj_set_style_text_color(g_reset_btn_lbl, lv_color_white(), 0);
    lv_obj_center(g_reset_btn_lbl);
}

static lv_obj_t * sys_menu_row(lv_obj_t * col, const char * icon,
                               const char * title, const char * right_val,
                               lv_event_cb_t cb, int target_page)
{
    lv_obj_t * card = lv_obj_create(col);
    lv_obj_remove_style_all(card);
    lv_obj_set_size(card, 436, 84);
    light_surface(card, LIGHT_CARD, 24);
    lv_obj_set_style_bg_color(card, lv_color_hex(LIGHT_SELECTED), LV_STATE_PRESSED);
    lv_obj_add_flag(card, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(card, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_add_event_cb(card, cb, LV_EVENT_SHORT_CLICKED,
                        (void *) (intptr_t) target_page);

    lv_obj_t * ib = ui_obj(card, 18, 20, 44, 44);
    lv_obj_clear_flag(ib, LV_OBJ_FLAG_CLICKABLE);
    light_surface(ib, LIGHT_SURFACE, 22);
    lv_obj_t * ic = shelf_icon_create(ib, icon, 10, 10, 24);
    lv_obj_set_style_image_recolor(ic, lv_color_hex(LIGHT_PRIMARY), 0);
    lv_obj_set_style_image_recolor_opa(ic, LV_OPA_COVER, 0);

    lv_obj_t * tl = lv_label_create(card);
    lv_label_set_text(tl, TR(title));
    set_font(tl, g_font_18 ? g_font_18 : g_font_14);
    lv_obj_set_style_text_color(tl, lv_color_hex(LIGHT_INK), 0);
    lv_obj_set_pos(tl, 76, 30);
    lv_obj_set_width(tl, right_val ? 184 : 310);
    lv_label_set_long_mode(tl, LV_LABEL_LONG_MODE_DOTS);

    if (right_val && right_val[0]) {
        lv_obj_t * vl = lv_label_create(card);
        lv_label_set_text(vl, right_val);
        set_font(vl, g_font_14 ? g_font_14 : g_font_12);
        lv_obj_set_style_text_color(vl, lv_color_hex(LIGHT_MUTED), 0);
        lv_obj_set_style_text_align(vl, LV_TEXT_ALIGN_RIGHT, 0);
        lv_obj_set_pos(vl, 262, 33);
        lv_obj_set_size(vl, 128, 22);
    }

    lv_obj_t * ch = shelf_icon_create(card, "chevron_right", 396, 30, 24);
    lv_obj_set_style_image_recolor(ch, lv_color_hex(LIGHT_MUTED), 0);
    lv_obj_set_style_image_recolor_opa(ch, LV_OPA_COVER, 0);
    return card;
}

static void build_system_update_menu_page(void)
{
    lv_obj_t * sc = build_db_scroll_page("系统与更新");
    lv_obj_t * col = lv_obj_create(sc);
    lv_obj_remove_style_all(col);
    lv_obj_set_pos(col, 22, 227);
    lv_obj_set_size(col, 436, LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(col, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(col, 12, 0);
    lv_obj_set_style_pad_bottom(col, 64, 0);
    lv_obj_clear_flag(col, LV_OBJ_FLAG_CLICKABLE);

    char ver[32], build[32], vtag[40];
    shelf_update_current_version(ver, sizeof(ver), build, sizeof(build));
    snprintf(vtag, sizeof(vtag), "v%s", ver);

    sys_menu_row(col, "system_update", "系统更新", vtag, row_cb, PAGE_SYSTEM_UPDATE);
    sys_menu_row(col, "swap_horiz", "多启动", NULL, row_cb, PAGE_MULTIBOOT);
    sys_menu_row(col, "refresh", "重置 AriaOS", NULL, row_cb, PAGE_RESET_ARIAOS);
    sys_menu_row(col, "delete", "卸载 AriaOS", NULL, un_entry_guard_cb, PAGE_UNINSTALL);
}

static void un_lock_ensure(void)
{
    if (!g_un.lock_init) {
        pthread_mutex_init(&g_un.lock, NULL);
        g_un.lock_init = true;
    }
}

static void un_cancel_job(void)
{
    if (!g_un.lock_init) return;
    pthread_mutex_lock(&g_un.lock);
    g_un.gen++;
    if (g_un_job) {
        g_un_job->cancel = true;
        g_un_job = NULL;
    }
    g_un.busy = false;
    g_un.done = false;
    pthread_mutex_unlock(&g_un.lock);
}

static void un_progress_cb(uint64_t done, uint64_t total, const char *stage, void *user)
{
    un_job_t * job = (un_job_t *) user;
    if (!job) return;
    pthread_mutex_lock(&g_un.lock);
    if (g_un.gen == (uint32_t) job->gen) {
        if (stage && strcmp(stage, "verify") == 0) {
            snprintf(g_un.stage, sizeof(g_un.stage), "verify");
        } else {
            snprintf(g_un.stage, sizeof(g_un.stage), "download");
            int pct = total > 0 ? (int) (done * 100ull / total) : (int) done;
            if (pct < 0) pct = 0;
            if (pct > 100) pct = 100;
            g_un.percent = pct;
        }
    }
    pthread_mutex_unlock(&g_un.lock);
    (void) total;
}

static void * un_fetch_worker(void * arg)
{
    un_job_t * job = (un_job_t *) arg;
    shelf_uninstall_info_t info;
    char err[192] = "";
    memset(&info, 0, sizeof(info));
    bool ok = shelf_uninstall_fetch_info(job->target, &info, &job->cancel,
                                         err, sizeof(err));
    pthread_mutex_lock(&g_un.lock);
    if (g_un.gen == (uint32_t) job->gen) {
        g_un.info = info;
        g_un.ok = ok;
        g_un.error[0] = '\0';
        if (!ok) snprintf(g_un.error, sizeof(g_un.error), "%s", err);
        g_un.done = true;
        g_un.busy = false;
    }
    if (g_un_job == job) g_un_job = NULL;
    pthread_mutex_unlock(&g_un.lock);
    free(job);
    return NULL;
}

static void * un_install_worker(void * arg)
{
    un_job_t * job = (un_job_t *) arg;
    char err[192] = "";
    int res = (int) shelf_uninstall_install(&job->info, un_progress_cb, job,
                                            &job->cancel, err, sizeof(err));
    pthread_mutex_lock(&g_un.lock);
    if (g_un.gen == (uint32_t) job->gen) {
        g_un.install_result = res;
        g_un.ok = res == SHELF_UNINSTALL_INSTALL_OK;
        g_un.error[0] = '\0';
        if (!g_un.ok) snprintf(g_un.error, sizeof(g_un.error), "%s", err);
        g_un.done = true;
        g_un.busy = false;
    }
    if (g_un_job == job) g_un_job = NULL;
    pthread_mutex_unlock(&g_un.lock);
    free(job);
    return NULL;
}

static bool un_start_job(int kind)
{
    un_lock_ensure();
    un_job_t * job = (un_job_t *) calloc(1, sizeof(*job));
    if (!job) return false;
    pthread_mutex_lock(&g_un.lock);
    uint32_t gen = ++g_un.gen;
    if (g_un_job) g_un_job->cancel = true;
    job->gen = (int) gen;
    job->target = g_un_target;
    if (kind == 2) job->info = g_un_info;
    job->cancel = false;
    g_un_job = job;
    g_un.job_kind = kind;
    g_un.target = g_un_target;
    g_un.busy = true;
    g_un.done = false;
    g_un.ok = false;
    g_un.install_result = 0;
    g_un.percent = 0;
    snprintf(g_un.stage, sizeof(g_un.stage), "download");
    g_un.error[0] = '\0';
    pthread_mutex_unlock(&g_un.lock);
    pthread_t th;
    pthread_attr_t attr;
    pthread_attr_init(&attr);
    pthread_attr_setdetachstate(&attr, PTHREAD_CREATE_DETACHED);
    int rc = pthread_create(&th, &attr,
                            kind == 1 ? un_fetch_worker : un_install_worker, job);
    pthread_attr_destroy(&attr);
    if (rc != 0) {
        pthread_mutex_lock(&g_un.lock);
        if (g_un_job == job) g_un_job = NULL;
        g_un.busy = false;
        g_un.done = false;
        pthread_mutex_unlock(&g_un.lock);
        free(job);
        return false;
    }
    return true;
}

static void un_back_one_page(void)
{
    int sy = 0;
    int target = nav_pop(&sy);
    g_nav_reverse = true;
    g_restore_scroll_y = sy;
    request_page(target);
}

static void un_toast_download_failed(void)
{
    shelf_ui_toast(TR("下载更新包失败，请检查网络连接。"), 2800);
}

static void un_toast_version_failed(void)
{
    shelf_ui_toast(TR("获取版本信息失败，请检查网络连接。"), 2600);
}

static void un_toast_verify_failed(void)
{
    shelf_ui_toast(TR("校验失败，请重试。"), 2600);
}

static void un_poll_tick(void)
{
    if (!g_un.lock_init) return;
    pthread_mutex_lock(&g_un.lock);
    bool done = g_un.done;
    int kind = g_un.job_kind;
    bool ok = g_un.ok;
    int result = g_un.install_result;
    int pct = g_un.percent;
    char stage[16], err[192];
    shelf_uninstall_info_t info = g_un.info;
    snprintf(stage, sizeof(stage), "%s", g_un.stage);
    snprintf(err, sizeof(err), "%s", g_un.error);
    if (done) g_un.done = false;
    pthread_mutex_unlock(&g_un.lock);

    if (g_page == PAGE_UNINSTALL_PREPARE) {
        if (done && kind == 1) {
            if (ok) {
                g_un_info = info;
                g_un_info_valid = true;
                if (g_un_version_lbl) {
                    lv_label_set_text(g_un_version_lbl, g_un_info.version);
                    lv_obj_remove_flag(g_un_version_lbl, LV_OBJ_FLAG_HIDDEN);
                }
                if (g_un_version_spin) lv_obj_add_flag(g_un_version_spin, LV_OBJ_FLAG_HIDDEN);
                if (g_un_continue_btn) {
                    lv_obj_add_flag(g_un_continue_btn, LV_OBJ_FLAG_CLICKABLE);
                    light_surface(g_un_continue_btn, 0xD32F2F, 30);
                }
                if (g_un_continue_lbl)
                    lv_obj_set_style_text_color(g_un_continue_lbl, lv_color_white(), 0);
            } else {
                g_un_info_valid = false;
                un_toast_version_failed();
                un_back_one_page();
            }
        }
        return;
    }
    if (g_page != PAGE_UNINSTALL_PROGRESS) return;

    if (g_un_progress_lbl) {
        if (strcmp(stage, "verify") == 0) {
            lv_label_set_text(g_un_progress_lbl, TR("正在校验固件..."));
        } else {
            char text[64];
            snprintf(text, sizeof(text), TR("正在下载固件，已完成%d%%"), pct);
            lv_label_set_text(g_un_progress_lbl, text);
        }
    }
    if (g_un_progress_bar) lv_bar_set_value(g_un_progress_bar, pct, LV_ANIM_OFF);
    if (!done || kind != 2) return;

    if (result == SHELF_UNINSTALL_INSTALL_OK) {
        if (g_un_progress_lbl) lv_label_set_text(g_un_progress_lbl, TR("正在进入恢复模式…"));
        if (g_un_progress_bar) lv_bar_set_value(g_un_progress_bar, 100, LV_ANIM_OFF);
        shelf_uninstall_clear_marker();
        char rerr[192] = "";
        if (!shelf_update_enter_recovery(rerr, sizeof(rerr))) {
            shelf_uninstall_clear_marker();
            shelf_ui_toast(TR(rerr[0] ? rerr : "无法进入恢复模式，请重试。"), 2600);
            shelf_ui_set_exit_locked(false);
            request_page(PAGE_UNINSTALL_PREPARE);
        }
        return;
    }
    shelf_uninstall_clear_marker();
    shelf_ui_set_exit_locked(false);
    const char * toast = TR(result == SHELF_UNINSTALL_INSTALL_VERIFY_FAILED
                            ? "校验失败，请重试。"
                            : "下载更新包失败，请检查网络连接。");
    shelf_ui_toast(toast, 2800);
    (void) err;
    request_page(PAGE_UNINSTALL_PREPARE);
}

static void un_target_clicked_cb(lv_event_t * e)
{
    lv_event_stop_bubbling(e);
    int target = (int) (intptr_t) lv_event_get_user_data(e);
    if (target < 0 || target >= SHELF_UNINSTALL_TARGET_COUNT) return;
    g_un_target = target;
    g_un_info_valid = false;
    memset(&g_un_info, 0, sizeof(g_un_info));
    un_cancel_job();
    nav_push(g_page);
    g_nav_reverse = false;
    request_page(PAGE_UNINSTALL_PREPARE);
}

static void un_continue_cb(lv_event_t * e)
{
    lv_event_stop_bubbling(e);
    if (!g_un_info_valid) return;
    if (!shelf_uninstall_battery_ok()) {
        g_un_deny_reason = 0;
        nav_push(PAGE_UNINSTALL_PREPARE);
        g_nav_reverse = false;
        request_page(PAGE_UNINSTALL_DENIED);
        return;
    }
    if (!shelf_uninstall_space_ok()) {
        g_un_deny_reason = 1;
        nav_push(PAGE_UNINSTALL_PREPARE);
        g_nav_reverse = false;
        request_page(PAGE_UNINSTALL_DENIED);
        return;
    }
    if (!shelf_uninstall_mark_started()) {
        shelf_ui_toast(TR("无法写入安装状态，请重试。"), 2400);
        return;
    }
    if (!un_start_job(2)) {
        shelf_uninstall_clear_marker();
        shelf_ui_toast(TR("无法启动安装任务，请重试。"), 2400);
        return;
    }
    shelf_ui_set_exit_locked(true);
    request_page(PAGE_UNINSTALL_PROGRESS);
}

static void build_uninstall_page(void)
{
    lv_obj_t * sc = build_db_scroll_page("卸载 AriaOS");
    lv_obj_t * col = lv_obj_create(sc);
    lv_obj_remove_style_all(col);
    lv_obj_set_pos(col, 22, 227);
    lv_obj_set_size(col, 436, LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(col, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(col, 12, 0);
    lv_obj_set_style_pad_bottom(col, 64, 0);
    lv_obj_clear_flag(col, LV_OBJ_FLAG_CLICKABLE);

    lv_obj_t * desc = lv_label_create(col);
    lv_label_set_text(desc, TR(
        "您可以卸载AriaOS，并重新安装其他的主流系统。卸载AriaOS后，"
        "AriaOS数据会被清除，但是您的歌曲、图片等资源不会消失。"
        "您也可以将其他第三方固件放置到TF卡根目录，并按住音量上键和开机键，"
        "来覆盖安装AriaOS。"));
    set_font(desc, g_font_14);
    lv_label_set_long_mode(desc, LV_LABEL_LONG_MODE_WRAP);
    lv_obj_set_style_text_color(desc, lv_color_hex(LIGHT_MUTED), 0);
    lv_obj_set_width(desc, 420);
    lv_obj_set_style_pad_left(desc, 6, 0);
    lv_obj_set_style_pad_bottom(desc, 8, 0);

    static const char * const opts[4] = {
        "替换为原厂HibyOS",
        "替换为Compas",
        "替换为SonixOS",
        "替换为Rockbox Host",
    };
    for (int i = 0; i < 4; i++) {
        lv_obj_t * row = lv_obj_create(col);
        lv_obj_remove_style_all(row);
        lv_obj_set_size(row, 436, 84);
        light_surface(row, LIGHT_CARD, 24);
        lv_obj_set_style_bg_color(row, lv_color_hex(LIGHT_SELECTED), LV_STATE_PRESSED);
        lv_obj_add_flag(row, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_clear_flag(row, LV_OBJ_FLAG_GESTURE_BUBBLE);
        lv_obj_add_event_cb(row, un_target_clicked_cb, LV_EVENT_SHORT_CLICKED,
                            (void *) (intptr_t) i);
        lv_obj_t * l = lv_label_create(row);
        lv_label_set_text(l, TR(opts[i]));
        set_font(l, g_font_24 ? g_font_24 : g_font_18);
        lv_obj_set_style_text_color(l, lv_color_hex(LIGHT_INK), 0);
        lv_obj_set_pos(l, 24, 27);
    }
}

static void build_uninstall_prepare_page(void)
{
    lv_obj_t * sc = build_db_scroll_page("准备重新安装");
    lv_obj_t * col = lv_obj_create(sc);
    lv_obj_remove_style_all(col);
    lv_obj_set_pos(col, 22, 260);
    lv_obj_set_size(col, 436, LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(col, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(col, 14, 0);
    lv_obj_set_style_pad_bottom(col, 64, 0);
    lv_obj_clear_flag(col, LV_OBJ_FLAG_CLICKABLE);

    lv_obj_t * h = lv_label_create(col);
    lv_label_set_text(h, TR("您即将要安装的是"));
    set_font(h, g_font_24 ? g_font_24 : g_font_18);
    lv_obj_set_style_text_color(h, lv_color_hex(LIGHT_INK), 0);

    lv_obj_t * card = lv_obj_create(col);
    lv_obj_remove_style_all(card);
    lv_obj_set_size(card, 436, 84);
    light_surface(card, LIGHT_CARD, 24);
    lv_obj_clear_flag(card, LV_OBJ_FLAG_SCROLLABLE);

    lv_obj_t * name = lv_label_create(card);
    lv_label_set_text(name, TR(shelf_uninstall_target_name(g_un_target)));
    set_font(name, g_font_24 ? g_font_24 : g_font_18);
    lv_obj_set_style_text_color(name, lv_color_hex(LIGHT_INK), 0);
    lv_obj_set_pos(name, 24, 27);

    g_un_version_lbl = lv_label_create(card);
    set_font(g_un_version_lbl, g_font_14);
    lv_obj_set_style_text_color(g_un_version_lbl, lv_color_hex(LIGHT_PRIMARY), 0);
    lv_obj_set_style_text_align(g_un_version_lbl, LV_TEXT_ALIGN_RIGHT, 0);
    lv_obj_set_pos(g_un_version_lbl, 200, 32);
    lv_obj_set_size(g_un_version_lbl, 212, 22);
    lv_label_set_text(g_un_version_lbl, "");
    lv_obj_add_flag(g_un_version_lbl, LV_OBJ_FLAG_HIDDEN);

    g_un_version_spin = lv_spinner_create(card);
    lv_spinner_set_anim_params(g_un_version_spin, 900, 220);
    lv_obj_set_size(g_un_version_spin, 32, 32);
    lv_obj_set_pos(g_un_version_spin, 376, 26);
    lv_obj_set_style_arc_width(g_un_version_spin, 4, LV_PART_MAIN);
    lv_obj_set_style_arc_width(g_un_version_spin, 4, LV_PART_INDICATOR);
    lv_obj_set_style_arc_color(g_un_version_spin, lv_color_hex(LIGHT_SELECTED), LV_PART_MAIN);
    lv_obj_set_style_arc_color(g_un_version_spin, lv_color_hex(LIGHT_PRIMARY), LV_PART_INDICATOR);

    g_un_continue_btn = lv_obj_create(col);
    lv_obj_remove_style_all(g_un_continue_btn);
    lv_obj_set_size(g_un_continue_btn, 436, 58);
    light_surface(g_un_continue_btn, 0xE2DCE8, 29);
    lv_obj_add_flag(g_un_continue_btn, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(g_un_continue_btn, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_add_event_cb(g_un_continue_btn, un_continue_cb, LV_EVENT_SHORT_CLICKED, NULL);
    g_un_continue_lbl = lv_label_create(g_un_continue_btn);
    lv_label_set_text(g_un_continue_lbl, TR("继续"));
    set_font(g_un_continue_lbl, g_font_24 ? g_font_24 : g_font_18);
    lv_obj_set_style_text_color(g_un_continue_lbl, lv_color_hex(0x9A94A5), 0);
    lv_obj_center(g_un_continue_lbl);

    lv_obj_t * note = lv_label_create(col);
    lv_label_set_text(note, TR(
        "卸载AriaOS后，您的AriaOS数据不会被保存。在卸载前，您可以开启开发者选项中的"
        "USB 大容量存储模式，并备份.Firmware中的数据。"));
    set_font(note, g_font_12);
    lv_label_set_long_mode(note, LV_LABEL_LONG_MODE_WRAP);
    lv_obj_set_style_text_color(note, lv_color_hex(LIGHT_MUTED), 0);
    lv_obj_set_width(note, 424);
    lv_obj_set_style_pad_left(note, 6, 0);

    if (g_un_info_valid && g_un_info.target == g_un_target) {
        lv_label_set_text(g_un_version_lbl, g_un_info.version);
        lv_obj_remove_flag(g_un_version_lbl, LV_OBJ_FLAG_HIDDEN);
        lv_obj_add_flag(g_un_version_spin, LV_OBJ_FLAG_HIDDEN);
        light_surface(g_un_continue_btn, 0xD32F2F, 29);
        lv_obj_set_style_text_color(g_un_continue_lbl, lv_color_white(), 0);
    } else {
        lv_obj_clear_flag(g_un_continue_btn, LV_OBJ_FLAG_CLICKABLE);
        if (!un_start_job(1)) {
            shelf_ui_toast(TR("无法启动版本检查，请重试。"), 2400);
            un_back_one_page();
        }
    }
}

static void build_uninstall_denied_page(void)
{
    lv_obj_t * sc = build_db_scroll_page("安装被拒绝");
    (void) sc;
    lv_obj_t * msg = lv_label_create(g_root);
    lv_label_set_text(msg, TR(g_un_deny_reason == 0
                      ? "请将设备电量充至30%以上。"
                      : "确保您的存储卡剩余100MB以上的剩余空间。"));
    set_font(msg, g_font_24 ? g_font_24 : g_font_18);
    lv_obj_set_style_text_color(msg, lv_color_hex(LIGHT_INK), 0);
    lv_label_set_long_mode(msg, LV_LABEL_LONG_MODE_WRAP);
    lv_obj_set_pos(msg, 38, 345);
    lv_obj_set_size(msg, 404, 140);
}

static lv_obj_t * build_uninstall_locked_page(const char * title_text)
{
    lv_obj_t * sc = lv_obj_create(g_root);
    lv_obj_remove_style_all(sc);
    lv_obj_set_pos(sc, 0, 0);
    lv_obj_set_size(sc, SHELF_W, SHELF_H);
    lv_obj_set_style_bg_opa(sc, LV_OPA_TRANSP, 0);
    lv_obj_clear_flag(sc, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_clear_flag(sc, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_t * title = lv_label_create(sc);
    const char * tr_title = TR(title_text);
    lv_label_set_text(title, tr_title);
    bool long_t = tr_title && strlen(tr_title) > 15;
    set_font(title, long_t ? (g_font_30 ? g_font_30 : g_font_24)
                           : (g_font_48 ? g_font_48 : g_font_30));
    lv_label_set_long_mode(title, LV_LABEL_LONG_MODE_WRAP);
    lv_obj_set_width(title, SHELF_W - 76);
    lv_obj_set_style_text_color(title, lv_color_hex(LIGHT_INK), 0);
    lv_obj_set_pos(title, 38, long_t ? 88 : 78);
    g_page_title = title;
    g_cur_scroll = sc;
    return sc;
}

static void build_uninstall_progress_page(void)
{
    lv_obj_t * sc = build_uninstall_locked_page("感谢使用，再见！");
    lv_obj_t * col = lv_obj_create(sc);
    lv_obj_remove_style_all(col);
    lv_obj_set_pos(col, 22, 250);
    lv_obj_set_size(col, 436, LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(col, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(col, 14, 0);
    lv_obj_set_style_pad_bottom(col, 64, 0);
    lv_obj_clear_flag(col, LV_OBJ_FLAG_CLICKABLE);

    lv_obj_t * h = lv_label_create(col);
    lv_label_set_text(h, TR("系统将在下载对应固件后\n自动重新启动。"));
    set_font(h, g_font_24 ? g_font_24 : g_font_18);
    lv_obj_set_style_text_color(h, lv_color_hex(LIGHT_INK), 0);
    lv_label_set_long_mode(h, LV_LABEL_LONG_MODE_WRAP);
    lv_obj_set_width(h, 420);

    lv_obj_t * card = lv_obj_create(col);
    lv_obj_remove_style_all(card);
    lv_obj_set_size(card, 436, 84);
    light_surface(card, LIGHT_CARD, 24);
    lv_obj_clear_flag(card, LV_OBJ_FLAG_SCROLLABLE);
    g_un_progress_target = lv_label_create(card);
    lv_label_set_text(g_un_progress_target, TR(shelf_uninstall_target_name(g_un_target)));
    set_font(g_un_progress_target, g_font_24 ? g_font_24 : g_font_18);
    lv_obj_set_style_text_color(g_un_progress_target, lv_color_hex(LIGHT_INK), 0);
    lv_obj_set_pos(g_un_progress_target, 24, 27);

    lv_obj_t * pc = lv_obj_create(col);
    lv_obj_remove_style_all(pc);
    lv_obj_set_size(pc, 436, 92);
    light_surface(pc, LIGHT_CARD, 24);
    lv_obj_clear_flag(pc, LV_OBJ_FLAG_SCROLLABLE);
    g_un_progress_lbl = lv_label_create(pc);
    lv_label_set_text(g_un_progress_lbl, TR("正在下载固件，已完成0%"));
    set_font(g_un_progress_lbl, g_font_18 ? g_font_18 : g_font_14);
    lv_obj_set_style_text_color(g_un_progress_lbl, lv_color_hex(LIGHT_INK), 0);
    lv_obj_set_pos(g_un_progress_lbl, 24, 18);
    g_un_progress_bar = lv_bar_create(pc);
    lv_obj_remove_style_all(g_un_progress_bar);
    lv_obj_set_pos(g_un_progress_bar, 24, 58);
    lv_obj_set_size(g_un_progress_bar, 388, 10);
    lv_bar_set_range(g_un_progress_bar, 0, 100);
    lv_bar_set_value(g_un_progress_bar, 0, LV_ANIM_OFF);
    lv_obj_set_style_bg_color(g_un_progress_bar, lv_color_hex(LIGHT_PRIMARY), LV_PART_MAIN);
    lv_obj_set_style_bg_opa(g_un_progress_bar, 30, LV_PART_MAIN);
    lv_obj_set_style_radius(g_un_progress_bar, 5, LV_PART_MAIN);
    lv_obj_set_style_bg_color(g_un_progress_bar, lv_color_hex(LIGHT_PRIMARY), LV_PART_INDICATOR);
    lv_obj_set_style_bg_opa(g_un_progress_bar, LV_OPA_COVER, LV_PART_INDICATOR);
    lv_obj_set_style_radius(g_un_progress_bar, 5, LV_PART_INDICATOR);

    lv_obj_t * note = lv_label_create(col);
    lv_label_set_text(note, TR(
        "我们深知当前固件有较多缺陷。如果有任何想法或问题，欢迎前往Github提出issue。"));
    set_font(note, g_font_12);
    lv_label_set_long_mode(note, LV_LABEL_LONG_MODE_WRAP);
    lv_obj_set_style_text_color(note, lv_color_hex(LIGHT_MUTED), 0);
    lv_obj_set_width(note, 424);
    lv_obj_set_style_pad_left(note, 6, 0);

    un_poll_tick();
}

static void mb_lock_ensure(void)
{
    if (!g_mb.lock_init) {
        pthread_mutex_init(&g_mb.lock, NULL);
        g_mb.lock_init = true;
    }
}

static bool mb_any_active(void)
{
    if (!g_mb.lock_init) return false;
    pthread_mutex_lock(&g_mb.lock);
    bool busy = g_mb.busy;
    pthread_mutex_unlock(&g_mb.lock);
    return busy;
}

static bool mb_update_active(void)
{
    if (!g_mb.lock_init) return g_mb_installing;
    pthread_mutex_lock(&g_mb.lock);
    bool active = (g_mb.job_kind == 2 && (g_mb.busy || g_mb.done));
    pthread_mutex_unlock(&g_mb.lock);
    return active || g_mb_installing;
}

static bool mb_check_running_for(int target)
{
    if (!g_mb.lock_init) return false;
    pthread_mutex_lock(&g_mb.lock);
    bool active = g_mb.busy && g_mb.job_kind == 1 && g_mb.job_target == target;
    pthread_mutex_unlock(&g_mb.lock);
    return active;
}

static void mb_progress_cb(uint64_t received, uint64_t total, const char * stage, void * user)
{
    mb_job_t * job = (mb_job_t *) user;
    if (!job) return;
    mb_lock_ensure();
    pthread_mutex_lock(&g_mb.lock);
    if (g_mb.gen == (uint32_t) job->gen) {
        g_mb.dl_received = received;
        g_mb.dl_total = total;
        if (stage) snprintf(g_mb.stage, sizeof(g_mb.stage), "%s", stage);
    }
    pthread_mutex_unlock(&g_mb.lock);
}

static void * mb_check_worker(void * arg)
{
    mb_job_t * job = (mb_job_t *) arg;
    shelf_mb_candidate_t results[SHELF_MB_MAX_CANDIDATES];
    memset(results, 0, sizeof(results));
    bool up_to_date = false;
    char err[192] = "";
    int n = shelf_mb_check(job->target, job->installed, job->channel, job->version,
                           results, SHELF_MB_MAX_CANDIDATES, &up_to_date, err, sizeof(err));
    pthread_mutex_lock(&g_mb.lock);
    if (g_mb.gen == (uint32_t) job->gen) {
        g_mb.ok = n >= 0;
        g_mb.up_to_date = up_to_date;
        g_mb.result_count = n > 0 ? n : 0;
        memset(g_mb.results, 0, sizeof(g_mb.results));
        if (n > 0) memcpy(g_mb.results, results, sizeof(results));
        g_mb.error[0] = '\0';
        if (n < 0) snprintf(g_mb.error, sizeof(g_mb.error), "%s", err);
        g_mb.done = true;
        g_mb.busy = false;
    }
    pthread_mutex_unlock(&g_mb.lock);
    free(job);
    return NULL;
}

static void * mb_install_worker(void * arg)
{
    mb_job_t * job = (mb_job_t *) arg;
    char err[192] = "";
    bool ok = shelf_mb_install(&job->cand, mb_progress_cb, job, err, sizeof(err));
    pthread_mutex_lock(&g_mb.lock);
    if (g_mb.gen == (uint32_t) job->gen) {
        g_mb.install_ok = ok;
        g_mb.ok = ok;
        g_mb.error[0] = '\0';
        if (!ok) snprintf(g_mb.error, sizeof(g_mb.error), "%s", err);
        g_mb.done = true;
        g_mb.busy = false;
    }
    pthread_mutex_unlock(&g_mb.lock);
    free(job);
    return NULL;
}

static bool mb_start_check_job(int target)
{
    mb_lock_ensure();
    mb_job_t * job = (mb_job_t *) calloc(1, sizeof(*job));
    if (!job) return false;
    pthread_mutex_lock(&g_mb.lock);
    uint32_t gen = ++g_mb.gen;
    job->gen = (int) gen;
    job->kind = 1;
    job->target = target;
    job->installed = g_mb_cur_installed;
    job->channel = g_mb_cur_channel;
    snprintf(job->version, sizeof(job->version), "%s", g_mb_cur_version);
    g_mb.job_kind = 1;
    g_mb.job_target = target;
    g_mb.busy = true;
    g_mb.done = false;
    g_mb.ok = false;
    g_mb.up_to_date = false;
    g_mb.result_count = 0;
    g_mb.error[0] = '\0';
    g_mb.dl_received = 0;
    g_mb.dl_total = 0;
    snprintf(g_mb.stage, sizeof(g_mb.stage), "");
    pthread_mutex_unlock(&g_mb.lock);
    pthread_t th;
    pthread_attr_t attr;
    pthread_attr_init(&attr);
    pthread_attr_setdetachstate(&attr, PTHREAD_CREATE_DETACHED);
    int rc = pthread_create(&th, &attr, mb_check_worker, job);
    pthread_attr_destroy(&attr);
    if (rc != 0) {
        pthread_mutex_lock(&g_mb.lock);
        g_mb.busy = false;
        pthread_mutex_unlock(&g_mb.lock);
        free(job);
        return false;
    }
    return true;
}

static bool mb_start_install_job(int idx)
{
    if (idx < 0 || idx >= g_mb_cache[g_mb_target].count) return false;
    mb_lock_ensure();
    mb_job_t * job = (mb_job_t *) calloc(1, sizeof(*job));
    if (!job) return false;
    pthread_mutex_lock(&g_mb.lock);
    uint32_t gen = ++g_mb.gen;
    job->gen = (int) gen;
    job->kind = 2;
    job->target = g_mb_target;
    job->active_idx = idx;
    job->cand = g_mb_cache[g_mb_target].results[idx];
    g_mb.job_kind = 2;
    g_mb.job_target = g_mb_target;
    g_mb.active_idx = idx;
    g_mb.busy = true;
    g_mb.done = false;
    g_mb.ok = false;
    g_mb.install_ok = false;
    g_mb.error[0] = '\0';
    g_mb.dl_received = 0;
    g_mb.dl_total = 0;
    snprintf(g_mb.stage, sizeof(g_mb.stage), "prepare");
    pthread_mutex_unlock(&g_mb.lock);
    pthread_t th;
    pthread_attr_t attr;
    pthread_attr_init(&attr);
    pthread_attr_setdetachstate(&attr, PTHREAD_CREATE_DETACHED);
    int rc = pthread_create(&th, &attr, mb_install_worker, job);
    pthread_attr_destroy(&attr);
    if (rc != 0) {
        pthread_mutex_lock(&g_mb.lock);
        g_mb.busy = false;
        pthread_mutex_unlock(&g_mb.lock);
        free(job);
        return false;
    }
    return true;
}

static lv_obj_t * mb_arc_create(lv_obj_t * parent, int x, int y, int size)
{
    lv_obj_t * arc = lv_arc_create(parent);
    lv_obj_remove_style_all(arc);
    lv_obj_set_pos(arc, x, y);
    lv_obj_set_size(arc, size, size);
    lv_arc_set_bg_angles(arc, 0, 360);
    lv_arc_set_range(arc, 0, 100);
    lv_arc_set_value(arc, 0);
    lv_obj_set_style_arc_width(arc, 3, LV_PART_MAIN);
    lv_obj_set_style_arc_color(arc, lv_color_hex(LIGHT_SELECTED), LV_PART_MAIN);
    lv_obj_set_style_arc_opa(arc, LV_OPA_COVER, LV_PART_MAIN);
    lv_obj_set_style_arc_width(arc, 3, LV_PART_INDICATOR);
    lv_obj_set_style_arc_color(arc, lv_color_hex(LIGHT_PRIMARY), LV_PART_INDICATOR);
    lv_obj_set_style_arc_opa(arc, LV_OPA_COVER, LV_PART_INDICATOR);
    lv_obj_set_style_arc_rounded(arc, true, LV_PART_INDICATOR);
    lv_obj_clear_flag(arc, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_flag(arc, LV_OBJ_FLAG_HIDDEN);
    return arc;
}

static void mb_update_progress_widgets(void)
{
    if (!g_mb_installing) return;
    int idx = g_mb_installing_idx;
    if (idx < 0 || idx >= SHELF_MB_MAX_CANDIDATES) return;
    if (!g_mb_result_row[idx]) return;
    uint64_t received = 0, total = 0;
    char stage[20] = "";
    if (g_mb.lock_init) {
        pthread_mutex_lock(&g_mb.lock);
        received = g_mb.dl_received;
        total = g_mb.dl_total;
        snprintf(stage, sizeof(stage), "%s", g_mb.stage);
        pthread_mutex_unlock(&g_mb.lock);
    }
    bool verify = strcmp(stage, "verify") == 0;
    bool download = strcmp(stage, "download") == 0 && total > 0;
    lv_obj_t * spin = g_mb_result_spin[idx];
    lv_obj_t * arc = g_mb_result_arc[idx];
    lv_obj_t * note = g_mb_result_note[idx];
    lv_obj_t * main_lbl = g_mb_result_main[idx];
    if (verify || download) {
        m3_spinner_set_visible(spin, false);
        if (arc) {
            lv_obj_remove_flag(arc, LV_OBJ_FLAG_HIDDEN);
            int pct = verify ? 100 : (int) ((received * 100ull) / total);
            if (pct < 0) pct = 0;
            if (pct > 100) pct = 100;
            lv_arc_set_value(arc, pct);
        }
        if (note) {
            char text[80];
            if (verify) snprintf(text, sizeof(text), "%s", TR("正在校验固件..."));
            else snprintf(text, sizeof(text), TR("已下载%.1fMB，共%.0fMB"),
                          (double) received / 1000000.0, (double) total / 1000000.0);
            lv_label_set_text(note, text);
            lv_obj_remove_flag(note, LV_OBJ_FLAG_HIDDEN);
        }
        if (main_lbl) lv_obj_set_pos(main_lbl, 24, 16);
    } else {
        m3_spinner_set_visible(spin, true);
        if (arc) lv_obj_add_flag(arc, LV_OBJ_FLAG_HIDDEN);
        if (note) lv_obj_add_flag(note, LV_OBJ_FLAG_HIDDEN);
        if (main_lbl) lv_obj_set_pos(main_lbl, 24, 27);
    }
}

static void mb_poll_tick(void)
{
    if (!g_mb.lock_init) return;
    bool done = false;
    int kind = 0, target = -1, count = 0;
    bool ok = false, up_to_date = false;
    char err[192] = "";
    shelf_mb_candidate_t results[SHELF_MB_MAX_CANDIDATES];
    memset(results, 0, sizeof(results));
    pthread_mutex_lock(&g_mb.lock);
    done = g_mb.done;
    if (done) {
        kind = g_mb.job_kind;
        target = g_mb.job_target;
        ok = g_mb.ok;
        up_to_date = g_mb.up_to_date;
        count = g_mb.result_count;
        if (count > SHELF_MB_MAX_CANDIDATES) count = SHELF_MB_MAX_CANDIDATES;
        memcpy(results, g_mb.results, sizeof(results));
        snprintf(err, sizeof(err), "%s", g_mb.error);
        g_mb.done = false;
    }
    pthread_mutex_unlock(&g_mb.lock);

    if (g_mb_installing && g_page == PAGE_MULTIBOOT_DETAIL &&
        g_mb_target == g_mb_installing_target) {
        mb_update_progress_widgets();
    }
    if (!done) return;

    if (kind == 1) {
        if (target >= 0 && target < SHELF_MB_TARGET_COUNT) {
            mb_cache_t * cache = &g_mb_cache[target];
            if (ok) {
                cache->checked = true;
                cache->up_to_date = up_to_date;
                cache->count = count;
                memset(cache->results, 0, sizeof(cache->results));
                memcpy(cache->results, results, sizeof(results));
            } else {
                cache->checked = false;
                cache->count = 0;
                cache->up_to_date = false;
                shelf_ui_toast(TR(err[0] ? err : "获取版本信息失败，请检查网络连接。"), 2600);
            }
            if (g_page == PAGE_MULTIBOOT_DETAIL && g_mb_target == target) {
                g_force_rebuild = true;
                request_page(PAGE_MULTIBOOT_DETAIL);
            }
        }
    } else if (kind == 2) {
        bool was_installed = g_mb_install_was_installed;
        g_mb_installing = false;
        g_mb_installing_idx = -1;
        g_mb_installing_target = -1;
        if (target >= 0 && target < SHELF_MB_TARGET_COUNT) {
            if (ok) {
                mb_cache_t * cache = &g_mb_cache[target];
                cache->checked = false;
                cache->count = 0;
                cache->up_to_date = false;
                shelf_ui_toast(TR(was_installed ? "更新完成" : "安装完成"), 1800);
            } else {
                shelf_ui_toast(TR(err[0] ? err : "安装失败，请重试。"), 2800);
            }
            if (g_page == PAGE_MULTIBOOT_DETAIL && g_mb_target == target) {
                g_force_rebuild = true;
                request_page(PAGE_MULTIBOOT_DETAIL);
            }
        }
    }
}

static void un_entry_guard_cb(lv_event_t * e)
{
    lv_event_stop_bubbling(e);
    if (mb_update_active()) {
        shelf_ui_toast(TR("正在更新，暂时无法卸载"), 2400);
        return;
    }
    row_cb(e);
}

static void mb_target_cb(lv_event_t * e)
{
    lv_event_stop_bubbling(e);
    int target = (int) (intptr_t) lv_event_get_user_data(e);
    if (target < 0 || target >= SHELF_MB_TARGET_COUNT) return;
    g_mb_target = target;
    nav_push(PAGE_MULTIBOOT);
    g_nav_reverse = false;
    request_page(PAGE_MULTIBOOT_DETAIL);
}

static void mb_check_cb(lv_event_t * e)
{
    lv_event_stop_bubbling(e);
    int target = g_mb_target;
    if (target < 0 || target >= SHELF_MB_TARGET_COUNT) return;
    if (target == SHELF_MB_HIBY) return;
    if (mb_any_active()) {
        shelf_ui_toast(TR(mb_update_active() ? "正在更新，请稍候" : "正在检查更新，请稍候"), 2200);
        return;
    }
    mb_cache_t * cache = &g_mb_cache[target];
    cache->checked = false;
    cache->up_to_date = false;
    cache->count = 0;
    if (!mb_start_check_job(target)) {
        shelf_ui_toast(TR("无法开始检查更新"), 2200);
        return;
    }
    g_force_rebuild = true;
    request_page(PAGE_MULTIBOOT_DETAIL);
}

static void mb_install_cb(lv_event_t * e)
{
    lv_event_stop_bubbling(e);
    int idx = (int) (intptr_t) lv_event_get_user_data(e);
    int target = g_mb_target;
    if (target < 0 || target >= SHELF_MB_TARGET_COUNT) return;
    if (mb_any_active() || g_mb_installing) {
        shelf_ui_toast(TR("正在更新，请稍候"), 2200);
        return;
    }
    mb_cache_t * cache = &g_mb_cache[target];
    if (!cache->checked || idx < 0 || idx >= cache->count) return;
    g_mb_install_was_installed = g_mb_cur_installed;
    g_mb_installing = true;
    g_mb_installing_idx = idx;
    g_mb_installing_target = target;
    if (!mb_start_install_job(idx)) {
        g_mb_installing = false;
        g_mb_installing_idx = -1;
        g_mb_installing_target = -1;
        shelf_ui_toast(TR("无法开始更新"), 2200);
        return;
    }
    g_force_rebuild = true;
    request_page(PAGE_MULTIBOOT_DETAIL);
}

static void mb_delete_cb(lv_event_t * e)
{
    lv_event_stop_bubbling(e);
    int target = g_mb_target;
    if (target < 0 || target >= SHELF_MB_TARGET_COUNT) return;
    if (mb_update_active() || mb_any_active()) {
        shelf_ui_toast(TR("正在更新，请稍候"), 2200);
        return;
    }
    char err[192] = "";
    if (!shelf_mb_delete(target, err, sizeof(err))) {
        shelf_ui_toast(TR(err[0] ? err : "删除失败"), 2400);
        return;
    }
    mb_cache_t * cache = &g_mb_cache[target];
    cache->checked = false;
    cache->count = 0;
    cache->up_to_date = false;
    shelf_ui_toast(TR("已删除"), 1800);
    g_nav_reverse = true;
    int sy = 0;
    int back = nav_pop(&sy);
    request_page(back);
}

static lv_obj_t * mb_card_create(lv_obj_t * parent, int height)
{
    lv_obj_t * card = lv_obj_create(parent);
    lv_obj_remove_style_all(card);
    lv_obj_set_size(card, 436, height);
    light_surface(card, LIGHT_CARD, 24);
    lv_obj_clear_flag(card, LV_OBJ_FLAG_SCROLLABLE);
    return card;
}

static lv_obj_t * mb_add_result_box(lv_obj_t * col, int idx, const char * text, bool clickable)
{
    lv_obj_t * card = mb_card_create(col, 84);
    if (clickable) {
        lv_obj_set_style_bg_color(card, lv_color_hex(LIGHT_SELECTED), LV_STATE_PRESSED);
        lv_obj_add_flag(card, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_clear_flag(card, LV_OBJ_FLAG_GESTURE_BUBBLE);
        lv_obj_add_event_cb(card, mb_install_cb, LV_EVENT_SHORT_CLICKED, (void *) (intptr_t) idx);
    } else {
        lv_obj_clear_flag(card, LV_OBJ_FLAG_CLICKABLE);
    }
    lv_obj_t * main_lbl = lv_label_create(card);
    lv_label_set_text(main_lbl, text);
    set_font(main_lbl, g_font_24 ? g_font_24 : g_font_18);
    lv_obj_set_style_text_color(main_lbl, lv_color_hex(clickable ? LIGHT_INK : LIGHT_MUTED), 0);
    lv_obj_set_pos(main_lbl, 24, 27);
    lv_obj_t * note = lv_label_create(card);
    lv_label_set_text(note, "");
    set_font(note, g_font_12);
    lv_obj_set_style_text_color(note, lv_color_hex(LIGHT_MUTED), 0);
    lv_obj_set_pos(note, 24, 51);
    lv_obj_add_flag(note, LV_OBJ_FLAG_HIDDEN);
    lv_obj_t * spin = m3_spinner_create(card, 376, 26, 32);
    lv_obj_t * arc = mb_arc_create(card, 376, 26, 32);
    if (idx >= 0 && idx < SHELF_MB_MAX_CANDIDATES) {
        g_mb_result_row[idx] = card;
        g_mb_result_main[idx] = main_lbl;
        g_mb_result_note[idx] = note;
        g_mb_result_spin[idx] = spin;
        g_mb_result_arc[idx] = arc;
    }
    return card;
}

static void mb_add_target_card(lv_obj_t * col, int target)
{
    lv_obj_t * card = mb_card_create(col, 84);
    lv_obj_set_style_bg_color(card, lv_color_hex(LIGHT_SELECTED), LV_STATE_PRESSED);
    lv_obj_add_flag(card, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(card, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_add_event_cb(card, mb_target_cb, LV_EVENT_SHORT_CLICKED, (void *) (intptr_t) target);
    lv_obj_t * l = lv_label_create(card);
    lv_label_set_text(l, shelf_mb_target_name(target));
    set_font(l, g_font_24 ? g_font_24 : g_font_18);
    lv_obj_set_style_text_color(l, lv_color_hex(LIGHT_INK), 0);
    lv_obj_set_pos(l, 24, 27);
}

static void build_multiboot_page(void)
{
    lv_obj_t * sc = build_db_scroll_page("多启动");
    lv_obj_t * col = lv_obj_create(sc);
    lv_obj_remove_style_all(col);
    lv_obj_set_pos(col, 22, 227);
    lv_obj_set_size(col, 436, LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(col, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(col, 12, 0);
    lv_obj_set_style_pad_bottom(col, 64, 0);
    lv_obj_clear_flag(col, LV_OBJ_FLAG_CLICKABLE);

    lv_obj_t * desc = lv_label_create(col);
    lv_label_set_text(desc, TR(
        "AriaOS支持与其它系统并存启动。开机时按下音量减和开机键，"
        "即可进入到多启动菜单，并选择默认启动的操作系统。注意，"
        "这些系统为了兼容多启动框架，可能已经做了一定的修改。"));
    set_font(desc, g_font_14);
    lv_label_set_long_mode(desc, LV_LABEL_LONG_MODE_WRAP);
    lv_obj_set_style_text_color(desc, lv_color_hex(LIGHT_MUTED), 0);
    lv_obj_set_width(desc, 430);
    lv_obj_set_style_pad_left(desc, 6, 0);
    lv_obj_set_style_pad_bottom(desc, 8, 0);

    bool installed[SHELF_MB_TARGET_COUNT];
    int installed_count = 0, avail_count = 0;
    for (int t = 0; t < SHELF_MB_TARGET_COUNT; t++) {
        installed[t] = shelf_mb_is_installed(t);
        if (installed[t]) installed_count++; else avail_count++;
    }
    if (installed_count > 0) {
        lv_obj_t * h = lv_label_create(col);
        lv_label_set_text(h, TR("已安装的系统"));
        set_font(h, g_font_14);
        lv_obj_set_style_text_color(h, lv_color_hex(LIGHT_MUTED), 0);
        lv_obj_set_style_pad_left(h, 6, 0);
        lv_obj_set_style_pad_top(h, 4, 0);
        for (int t = 0; t < SHELF_MB_TARGET_COUNT; t++)
            if (installed[t]) mb_add_target_card(col, t);
    }
    if (avail_count > 0) {
        lv_obj_t * h = lv_label_create(col);
        lv_label_set_text(h, TR("可用"));
        set_font(h, g_font_14);
        lv_obj_set_style_text_color(h, lv_color_hex(LIGHT_MUTED), 0);
        lv_obj_set_style_pad_left(h, 6, 0);
        lv_obj_set_style_pad_top(h, 6, 0);
        for (int t = 0; t < SHELF_MB_TARGET_COUNT; t++)
            if (!installed[t]) mb_add_target_card(col, t);
    }
}

static void build_multiboot_detail_page(void)
{
    int target = g_mb_target;
    if (target < 0 || target >= SHELF_MB_TARGET_COUNT) target = SHELF_MB_COMPAS;
    lv_obj_t * sc = build_db_scroll_page(shelf_mb_detail_title(target));
    lv_obj_t * col = lv_obj_create(sc);
    lv_obj_remove_style_all(col);
    lv_obj_set_pos(col, 22, 227);
    lv_obj_set_size(col, 436, LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(col, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(col, 12, 0);
    lv_obj_set_style_pad_bottom(col, 64, 0);
    lv_obj_clear_flag(col, LV_OBJ_FLAG_CLICKABLE);

    shelf_mb_local_t li;
    memset(&li, 0, sizeof(li));
    bool installed = shelf_mb_local_info(target, &li);
    g_mb_cur_installed = installed;
    g_mb_cur_channel = li.channel;
    snprintf(g_mb_cur_version, sizeof(g_mb_cur_version), "%s", li.version);
    snprintf(g_mb_cur_raw, sizeof(g_mb_cur_raw), "%s", li.raw);

    /* Installed version row (all installed targets, including HibyOS). */
    if (installed) {
        lv_obj_t * row = mb_card_create(col, 84);
        lv_obj_clear_flag(row, LV_OBJ_FLAG_CLICKABLE);
        const char * inst_lbl = TR("已安装版本");
        bool compact = inst_lbl && strlen(inst_lbl) > 20;
        lv_obj_t * l = lv_label_create(row);
        lv_label_set_text(l, inst_lbl);
        set_font(l, compact ? (g_font_18 ? g_font_18 : g_font_14)
                            : (g_font_24 ? g_font_24 : g_font_18));
        lv_obj_set_style_text_color(l, lv_color_hex(LIGHT_INK), 0);
        lv_obj_set_pos(l, 24, compact ? 31 : 27);
        lv_obj_t * v = lv_label_create(row);
        lv_label_set_text(v, li.version[0] ? li.version : TR("未知"));
        set_font(v, compact ? (g_font_14 ? g_font_14 : g_font_12)
                            : (g_font_18 ? g_font_18 : g_font_14));
        lv_obj_set_style_text_color(v, lv_color_hex(LIGHT_MUTED), 0);
        lv_obj_set_style_text_align(v, LV_TEXT_ALIGN_RIGHT, 0);
        lv_obj_set_pos(v, compact ? 180 : 170, compact ? 33 : 32);
        lv_obj_set_size(v, compact ? 232 : 242, 26);
    }

    /* HibyOS cannot be updated or uninstalled here. */
    if (target == SHELF_MB_HIBY) return;

    mb_cache_t * cache = &g_mb_cache[target];
    bool check_running = mb_check_running_for(target);
    bool busy = mb_any_active();

    if (installed) {
        lv_obj_t * row = mb_card_create(col, 84);
        lv_obj_add_flag(row, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_clear_flag(row, LV_OBJ_FLAG_GESTURE_BUBBLE);
        lv_obj_set_style_bg_color(row, lv_color_hex(LIGHT_SELECTED), LV_STATE_PRESSED);
        lv_obj_add_event_cb(row, mb_check_cb, LV_EVENT_SHORT_CLICKED, NULL);
        lv_obj_t * l = lv_label_create(row);
        lv_label_set_text(l, TR("检查更新"));
        set_font(l, g_font_24 ? g_font_24 : g_font_18);
        lv_obj_set_style_text_color(l, lv_color_hex(LIGHT_INK), 0);
        lv_obj_set_pos(l, 24, 27);
        lv_obj_t * spin = m3_spinner_create(row, 376, 26, 32);
        g_mb_row_spin = spin;
        if (check_running) m3_spinner_set_visible(spin, true);
        (void) busy;

        if (cache->checked) {
            if (cache->up_to_date) {
                mb_add_result_box(col, -1, TR("当前版本已是最新。"), false);
            } else {
                for (int i = 0; i < cache->count && i < SHELF_MB_MAX_CANDIDATES; i++) {
                    char text[128];
                    snprintf(text, sizeof(text), TR("%s可用"), cache->results[i].label);
                    mb_add_result_box(col, i, text, true);
                }
            }
        }
    } else {
        lv_obj_t * row = mb_card_create(col, 84);
        lv_obj_add_flag(row, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_clear_flag(row, LV_OBJ_FLAG_GESTURE_BUBBLE);
        lv_obj_set_style_bg_color(row, lv_color_hex(LIGHT_SELECTED), LV_STATE_PRESSED);
        lv_obj_add_event_cb(row, mb_check_cb, LV_EVENT_SHORT_CLICKED, NULL);
        lv_obj_t * l = lv_label_create(row);
        lv_label_set_text(l, TR("安装"));
        set_font(l, g_font_24 ? g_font_24 : g_font_18);
        lv_obj_set_style_text_color(l, lv_color_hex(LIGHT_INK), 0);
        lv_obj_set_pos(l, 24, 27);
        lv_obj_t * spin = m3_spinner_create(row, 376, 26, 32);
        g_mb_row_spin = spin;
        if (check_running) m3_spinner_set_visible(spin, true);

        if (cache->checked) {
            for (int i = 0; i < cache->count && i < SHELF_MB_MAX_CANDIDATES; i++) {
                char text[128];
                snprintf(text, sizeof(text), TR("%s可用"), cache->results[i].label);
                mb_add_result_box(col, i, text, true);
            }
        }
    }

    const char * del_label = shelf_mb_delete_label(target);
    if (installed && del_label) {
        lv_obj_t * row = mb_card_create(col, 84);
        lv_obj_add_flag(row, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_clear_flag(row, LV_OBJ_FLAG_GESTURE_BUBBLE);
        lv_obj_set_style_bg_color(row, lv_color_hex(LIGHT_SELECTED), LV_STATE_PRESSED);
        lv_obj_add_event_cb(row, mb_delete_cb, LV_EVENT_SHORT_CLICKED, NULL);
        lv_obj_t * l = lv_label_create(row);
        lv_label_set_text(l, TR(del_label));
        set_font(l, g_font_24 ? g_font_24 : g_font_18);
        lv_obj_set_style_text_color(l, lv_color_hex(0xD32F2F), 0);
        lv_obj_set_pos(l, 24, 27);
    }

    if (g_mb_installing && g_mb_installing_target == target)
        mb_update_progress_widgets();
}

static lv_obj_t * build_update_action_card(lv_obj_t * col, const char * title,
                                           const char * desc, const char * btn_txt,
                                           lv_event_cb_t cb, lv_obj_t ** out_sub)
{
    lv_obj_t * card = lv_obj_create(col);
    lv_obj_remove_style_all(card);
    lv_obj_set_size(card, 436, LV_SIZE_CONTENT);
    light_surface(card, LIGHT_CARD, 24);
    lv_obj_set_layout(card, LV_LAYOUT_FLEX);
    lv_obj_set_flex_flow(card, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_left(card, 20, 0);
    lv_obj_set_style_pad_right(card, 20, 0);
    lv_obj_set_style_pad_top(card, 18, 0);
    lv_obj_set_style_pad_bottom(card, 18, 0);
    lv_obj_set_style_pad_row(card, 8, 0);
    lv_obj_clear_flag(card, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);

    lv_obj_t * tl = lv_label_create(card);
    lv_label_set_text(tl, TR(title));
    set_font(tl, g_font_24 ? g_font_24 : g_font_18);
    lv_obj_set_style_text_color(tl, lv_color_hex(LIGHT_INK), 0);
    lv_obj_set_width(tl, 396);
    lv_label_set_long_mode(tl, LV_LABEL_LONG_MODE_WRAP);

    lv_obj_t * dl = lv_label_create(card);
    lv_label_set_text(dl, TR(desc));
    set_font(dl, g_font_14);
    lv_obj_set_style_text_color(dl, lv_color_hex(LIGHT_MUTED), 0);
    lv_obj_set_width(dl, 396);
    lv_label_set_long_mode(dl, LV_LABEL_LONG_MODE_WRAP);
    if (out_sub) *out_sub = dl;

    lv_obj_t * btn = lv_obj_create(card);
    lv_obj_remove_style_all(btn);
    lv_obj_set_size(btn, 396, 46);
    light_surface(btn, LIGHT_SURFACE, 23);
    lv_obj_set_style_bg_color(btn, lv_color_hex(LIGHT_SELECTED), LV_STATE_PRESSED);
    lv_obj_add_flag(btn, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(btn, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_add_event_cb(btn, cb, LV_EVENT_SHORT_CLICKED, NULL);
    lv_obj_set_style_margin_top(btn, 4, 0);

    lv_obj_t * bl = lv_label_create(btn);
    lv_label_set_text(bl, TR(btn_txt));
    set_font(bl, g_font_18 ? g_font_18 : g_font_14);
    lv_obj_set_style_text_color(bl, lv_color_hex(LIGHT_PRIMARY), 0);
    lv_obj_center(bl);

    return card;
}

static void build_system_update_page(void)
{
    lv_obj_t * sc = build_db_scroll_page("系统更新");
    lv_obj_t * col = lv_obj_create(sc);
    lv_obj_remove_style_all(col);
    lv_obj_set_pos(col, 22, 220);
    lv_obj_set_size(col, 436, LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(col, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(col, 12, 0);
    lv_obj_set_style_pad_bottom(col, 72, 0);
    lv_obj_clear_flag(col, LV_OBJ_FLAG_CLICKABLE);

    char ver[32], build[32], meta[96];
    shelf_update_current_version(ver, sizeof(ver), build, sizeof(build));
    snprintf(meta, sizeof(meta), "Build %s · HiBy R1", build);

    /* Top hero version + online check card */
    lv_obj_t * hero = lv_obj_create(col);
    lv_obj_remove_style_all(hero);
    lv_obj_set_size(hero, 436, LV_SIZE_CONTENT);
    light_surface(hero, LIGHT_CARD, 26);
    lv_obj_set_layout(hero, LV_LAYOUT_FLEX);
    lv_obj_set_flex_flow(hero, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_all(hero, 22, 0);
    lv_obj_set_style_pad_row(hero, 8, 0);
    lv_obj_clear_flag(hero, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);

    lv_obj_t * hrow = lv_obj_create(hero);
    lv_obj_remove_style_all(hrow);
    lv_obj_set_size(hrow, 392, 48);
    lv_obj_clear_flag(hrow, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);

    lv_obj_t * hico = ui_obj(hrow, 0, 2, 44, 44);
    lv_obj_clear_flag(hico, LV_OBJ_FLAG_CLICKABLE);
    light_surface(hico, LIGHT_PRIMARY, 22);
    lv_obj_t * hi = shelf_icon_create(hico, "system_update", 10, 10, 24);
    lv_obj_set_style_image_recolor(hi, lv_color_white(), 0);
    lv_obj_set_style_image_recolor_opa(hi, LV_OPA_COVER, 0);

    char htitle[64];
    snprintf(htitle, sizeof(htitle), "AriaOS v%s", ver);
    lv_obj_t * ht = lv_label_create(hrow);
    lv_label_set_text(ht, htitle);
    set_font(ht, g_font_24 ? g_font_24 : g_font_18);
    lv_obj_set_style_text_color(ht, lv_color_hex(LIGHT_INK), 0);
    lv_obj_set_pos(ht, 58, 0);

    lv_obj_t * hm = lv_label_create(hrow);
    lv_label_set_text(hm, meta);
    set_font(hm, g_font_14);
    lv_obj_set_style_text_color(hm, lv_color_hex(LIGHT_MUTED), 0);
    lv_obj_set_pos(hm, 58, 28);

    g_upd_status_lbl = lv_label_create(hero);
    lv_label_set_text(g_upd_status_lbl, "");
    set_font(g_upd_status_lbl, g_font_14);
    lv_obj_set_style_text_color(g_upd_status_lbl, lv_color_hex(LIGHT_PRIMARY), 0);
    lv_obj_set_width(g_upd_status_lbl, 392);
    lv_label_set_long_mode(g_upd_status_lbl, LV_LABEL_LONG_MODE_WRAP);
    lv_obj_add_flag(g_upd_status_lbl, LV_OBJ_FLAG_HIDDEN);

    /* Auto-detected online update panel (hidden until a newer Major/Minor update is found) */
    g_upd_found_box = lv_obj_create(hero);
    lv_obj_remove_style_all(g_upd_found_box);
    lv_obj_set_size(g_upd_found_box, 392, LV_SIZE_CONTENT);
    light_surface(g_upd_found_box, LIGHT_SURFACE, 18);
    lv_obj_set_layout(g_upd_found_box, LV_LAYOUT_FLEX);
    lv_obj_set_flex_flow(g_upd_found_box, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_all(g_upd_found_box, 14, 0);
    lv_obj_set_style_pad_row(g_upd_found_box, 8, 0);
    lv_obj_clear_flag(g_upd_found_box, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_flag(g_upd_found_box, LV_OBJ_FLAG_HIDDEN);

    lv_obj_t * ftop = lv_obj_create(g_upd_found_box);
    lv_obj_remove_style_all(ftop);
    lv_obj_set_size(ftop, 364, LV_SIZE_CONTENT);
    lv_obj_set_layout(ftop, LV_LAYOUT_FLEX);
    lv_obj_set_flex_flow(ftop, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(ftop, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(ftop, 10, 0);
    lv_obj_clear_flag(ftop, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);

    g_upd_badge_box = lv_obj_create(ftop);
    lv_obj_remove_style_all(g_upd_badge_box);
    lv_obj_set_size(g_upd_badge_box, LV_SIZE_CONTENT, 24);
    light_surface(g_upd_badge_box, LIGHT_PRIMARY, 12);
    lv_obj_set_style_pad_left(g_upd_badge_box, 10, 0);
    lv_obj_set_style_pad_right(g_upd_badge_box, 10, 0);
    lv_obj_set_style_pad_top(g_upd_badge_box, 4, 0);
    lv_obj_clear_flag(g_upd_badge_box, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
    g_upd_badge_lbl = lv_label_create(g_upd_badge_box);
    lv_label_set_text(g_upd_badge_lbl, TR("系统更新"));
    set_font(g_upd_badge_lbl, g_font_12);
    lv_obj_set_style_text_color(g_upd_badge_lbl, lv_color_white(), 0);

    g_upd_ver_lbl = lv_label_create(ftop);
    lv_label_set_text(g_upd_ver_lbl, "");
    set_font(g_upd_ver_lbl, g_font_18 ? g_font_18 : g_font_14);
    lv_obj_set_style_text_color(g_upd_ver_lbl, lv_color_hex(LIGHT_INK), 0);

    g_upd_chg_lbl = lv_label_create(g_upd_found_box);
    lv_label_set_text(g_upd_chg_lbl, "");
    set_font(g_upd_chg_lbl, g_font_14);
    lv_obj_set_style_text_color(g_upd_chg_lbl, lv_color_hex(LIGHT_MUTED), 0);
    lv_obj_set_width(g_upd_chg_lbl, 364);
    lv_label_set_long_mode(g_upd_chg_lbl, LV_LABEL_LONG_MODE_WRAP);

    lv_obj_t * dl_btn = lv_obj_create(g_upd_found_box);
    lv_obj_remove_style_all(dl_btn);
    lv_obj_set_size(dl_btn, 364, 46);
    light_surface(dl_btn, LIGHT_PRIMARY, 23);
    lv_obj_add_flag(dl_btn, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(dl_btn, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_add_event_cb(dl_btn, upd_online_install_btn_cb, LV_EVENT_SHORT_CLICKED, NULL);
    lv_obj_t * dll = lv_label_create(dl_btn);
    lv_label_set_text(dll, TR("下载并更新"));
    set_font(dll, g_font_18 ? g_font_18 : g_font_14);
    lv_obj_set_style_text_color(dll, lv_color_white(), 0);
    lv_obj_center(dll);

    g_upd_check_btn = lv_obj_create(hero);
    lv_obj_remove_style_all(g_upd_check_btn);
    lv_obj_set_size(g_upd_check_btn, 392, 48);
    light_surface(g_upd_check_btn, LIGHT_PRIMARY, 24);
    lv_obj_add_flag(g_upd_check_btn, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(g_upd_check_btn, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_add_event_cb(g_upd_check_btn, upd_check_btn_cb, LV_EVENT_SHORT_CLICKED, NULL);

    g_upd_check_lbl = lv_label_create(g_upd_check_btn);
    lv_label_set_text(g_upd_check_lbl, TR("检查在线更新"));
    set_font(g_upd_check_lbl, g_font_18 ? g_font_18 : g_font_14);
    lv_obj_set_style_text_color(g_upd_check_lbl, lv_color_white(), 0);
    lv_obj_center(g_upd_check_lbl);

    g_upd_check_spin = lv_spinner_create(g_upd_check_btn);
    lv_spinner_set_anim_params(g_upd_check_spin, 900, 220);
    lv_obj_set_size(g_upd_check_spin, 24, 24);
    lv_obj_set_pos(g_upd_check_spin, 352, 12);
    lv_obj_set_style_arc_width(g_upd_check_spin, 3, LV_PART_MAIN);
    lv_obj_set_style_arc_width(g_upd_check_spin, 3, LV_PART_INDICATOR);
    lv_obj_set_style_arc_color(g_upd_check_spin, lv_color_white(), LV_PART_MAIN);
    lv_obj_set_style_arc_opa(g_upd_check_spin, 60, LV_PART_MAIN);
    lv_obj_set_style_arc_color(g_upd_check_spin, lv_color_white(), LV_PART_INDICATOR);
    lv_obj_add_flag(g_upd_check_spin, LV_OBJ_FLAG_HIDDEN);

    /* Local Updates from TF Card Root (UPT + .sup) */
    lv_obj_t * s2 = lv_label_create(col);
    lv_label_set_text(s2, TR("本地升级（TF 卡根目录）"));
    set_font(s2, g_font_14);
    lv_obj_set_style_text_color(s2, lv_color_hex(LIGHT_MUTED), 0);
    lv_obj_set_style_pad_left(s2, 6, 0);
    lv_obj_set_style_pad_top(s2, 4, 0);

    build_update_action_card(col, "本地 UPT 固件更新",
                             "自动校验 TF 卡根目录 r1.upt 并重启进入海贝恢复模式",
                             "校验并重启", upd_local_upt_btn_cb, NULL);

    build_update_action_card(col, "本地系统更新包 (.sup)",
                             "自动校验 TF 卡根目录更新包，通过后重启安装",
                             "读取并校验", upd_local_sup_btn_cb, NULL);

    upd_refresh_manifest_labels();
}

static void rgain_apply_marks(int sel)
{
    for (int i = 0; i < 3; i++) {
        if (g_rgain_rows[i]) {
            lv_obj_set_style_bg_color(g_rgain_rows[i],
                                      lv_color_hex(i == sel ? LIGHT_SELECTED : LIGHT_CARD), 0);
            lv_obj_set_style_bg_opa(g_rgain_rows[i], LV_OPA_COVER, 0);
        }
        if (g_rgain_marks[i])
            lv_obj_set_style_text_opa(g_rgain_marks[i], i == sel ? LV_OPA_COVER : LV_OPA_TRANSP, 0);
        m3_radio_set(g_rgain_radios[i], g_rgain_dots[i], i == sel);
    }
}

static void rgain_cb(lv_event_t * e)
{
    int idx = (int) (intptr_t) lv_event_get_user_data(e);
    if (idx < 0 || idx > 2) return;
    shelf_audio_command("rgain %s", g_rgain_keys[idx]);
    rgain_apply_marks(idx);
    if (g_rgain_adv_panel)
        m3_expand_animate(g_rgain_adv_panel, idx != 0, 342, true);
}

static void rgain_clip_toggle_cb(lv_event_t * e)
{
    (void) e;
    g_rgain_clip_on = !g_rgain_clip_on;
    m3_switch_set(g_rgain_clip_track, g_rgain_clip_knob, g_rgain_clip_on);
    shelf_audio_command("set_rgain_clip %d", g_rgain_clip_on ? 1 : 0);
}

static void rgain_preamp_cb(lv_event_t * e)
{
    lv_event_code_t code = lv_event_get_code(e);
    if (code != LV_EVENT_VALUE_CHANGED && code != LV_EVENT_RELEASED) return;
    if (!g_rgain_preamp_slider) return;
    int half_db = (int) lv_slider_get_value(g_rgain_preamp_slider);
    float db = (float) half_db * 0.5f;
    if (g_rgain_preamp_val) {
        char buf[24];
        snprintf(buf, sizeof(buf), "%+.1f dB", (double) db);
        lv_label_set_text(g_rgain_preamp_val, buf);
    }
    if (code == LV_EVENT_RELEASED)
        shelf_audio_command("set_rgain_preamp %.1f", (double) db);
}

static void rgain_untag_cb(lv_event_t * e)
{
    lv_event_code_t code = lv_event_get_code(e);
    if (code != LV_EVENT_VALUE_CHANGED && code != LV_EVENT_RELEASED) return;
    if (!g_rgain_untag_slider) return;
    int half_db = (int) lv_slider_get_value(g_rgain_untag_slider);
    float db = (float) half_db * 0.5f;
    if (g_rgain_untag_val) {
        char buf[24];
        snprintf(buf, sizeof(buf), "%+.1f dB", (double) db);
        lv_label_set_text(g_rgain_untag_val, buf);
    }
    if (code == LV_EVENT_RELEASED)
        shelf_audio_command("set_rgain_untagged %.1f", (double) db);
}

static void build_eq_mode_row(lv_obj_t * card, int y, const char * title,
                              const char * icon, int page, bool active, bool last)
{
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
    lv_obj_set_style_bg_color(ic, lv_color_hex(SETTINGS_COLOR_DB), 0);
    lv_obj_set_style_bg_opa(ic, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(ic, 24, 0);
    shelf_icon_create(ic, icon, 12, 12, 24);

    lv_obj_t * t = lv_label_create(row);
    lv_label_set_text(t, TR(title));
    set_font(t, g_font_18 ? g_font_18 : g_font_14);
    lv_obj_set_style_text_color(t, lv_color_hex(LIGHT_INK), 0);
    lv_obj_set_pos(t, 80, 30);

    if (active) {
        lv_obj_t * badge = ui_obj(row, 336, 29, 64, 26);
        lv_obj_clear_flag(badge, LV_OBJ_FLAG_CLICKABLE);
        light_surface(badge, LIGHT_SELECTED, 13);
        lv_obj_t * bl = lv_label_create(badge);
        lv_label_set_text(bl, TR("生效中"));
        set_font(bl, g_font_12);
        lv_obj_set_style_text_color(bl, lv_color_hex(LIGHT_PRIMARY), 0);
        lv_obj_center(bl);
    }

    lv_obj_t * chevron = light_icon(row, "chevron_right", 412, 30, 24);
    lv_obj_set_style_opa(chevron, 150, 0);
    if (!last) {
        lv_obj_t * line = ui_obj(row, 80, 83, 352, 1);
        lv_obj_clear_flag(line, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_set_style_bg_color(line, lv_color_hex(LIGHT_MUTED), 0);
        lv_obj_set_style_bg_opa(line, 26, 0);
    }
}

static void build_eq_menu_page(void)
{
    lv_obj_t * sc = build_db_scroll_page("音效与调音");
    shelf_audioc_state_t st;
    memset(&st, 0, sizeof(st));
    bool has_st = shelf_audioc_read_state(&st);
    bool eq_on = has_st && st.eq_enabled && st.tone_mode == SHELF_TONE_GRAPHIC;
    bool peq_on = has_st && st.peq_enabled && st.tone_mode == SHELF_TONE_PEQ;
    bool mseb_on = has_st && st.mseb_enabled && st.tone_mode == SHELF_TONE_MSEB;

    lv_obj_t * s1 = lv_label_create(sc);
    lv_label_set_text(s1, TR("均衡与音色"));
    set_font(s1, g_font_30 ? g_font_30 : g_font_24);
    lv_obj_set_style_text_color(s1, lv_color_hex(LIGHT_INK), 0);
    lv_obj_set_pos(s1, 28, 212);

    lv_obj_t * b1 = build_main_block(sc, 260, 3);
    build_eq_mode_row(b1, 0, "均衡器", "graphic_eq", PAGE_EQ, eq_on, false);
    build_eq_mode_row(b1, 84, "参数均衡 (PEQ)", "tune", PAGE_PEQ, peq_on, false);
    build_eq_mode_row(b1, 168, "MSEB", "waves", PAGE_MSEB, mseb_on, true);

    lv_obj_t * tone_note = lv_label_create(sc);
    lv_label_set_text(tone_note, TR("均衡器、参数均衡与 MSEB 同一时间仅生效一项。"));
    set_font(tone_note, g_font_12);
    lv_obj_set_style_text_color(tone_note, lv_color_hex(LIGHT_MUTED), 0);
    lv_obj_set_pos(tone_note, 28, 522);

    lv_obj_t * s2 = lv_label_create(sc);
    lv_label_set_text(s2, TR("声场与听感增强"));
    set_font(s2, g_font_30 ? g_font_30 : g_font_24);
    lv_obj_set_style_text_color(s2, lv_color_hex(LIGHT_INK), 0);
    lv_obj_set_pos(s2, 28, 576);

    lv_obj_t * b2 = build_main_block(sc, 624, 6);
    static const char * const titles[6] = {
        "交叉馈送", "立体声宽度", "哈斯环绕", "感知型低音增强",
        "声学抗疲劳", "淡入淡出",
    };
    static const int pages[6] = {
        PAGE_FX_CF, PAGE_FX_WIDTH, PAGE_FX_HAAS,
        PAGE_FX_BASS, PAGE_FX_ANTI, PAGE_FX_FADE,
    };
    static const char * const fx_icons[6] = {
        "swap_horiz", "surround_sound", "spatial_audio",
        "speaker", "self_improvement", "gradient",
    };
    for (int i = 0; i < 6; i++)
        build_main_row(b2, i * 84, titles[i], "", fx_icons[i],
                       SETTINGS_COLOR_DB, pages[i], i == 5);

    lv_obj_t * pad = ui_obj(sc, 0, 624 + 6 * 84, 1, 56);
    lv_obj_clear_flag(pad, LV_OBJ_FLAG_CLICKABLE);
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
    lv_obj_t * sc = build_db_scroll_page("声音与播放");
    lv_obj_t * b = build_main_block(sc, 227, 2);
    build_main_row(b, 0, "音频输出", "", "speaker",
                   SETTINGS_COLOR_DB, PAGE_AUDIO, false);
    build_main_row(b, 84, "回放增益", "", "balance",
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
                                  lv_color_hex(on ? LIGHT_PRIMARY : LIGHT_SWITCH_OFF), 0);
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
    lv_label_set_text(label, TR(title));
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
    lv_label_set_text(title, TR("选择的分词"));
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
    lv_label_set_text(title, TR("数据库"));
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
    lv_label_set_text(h, TR("排序"));
    set_font(h, g_font_30);
    lv_obj_set_style_text_color(h, lv_color_hex(LIGHT_INK), 0);
    lv_obj_set_pos(h, 28, 218);
    db_card_build(g_db_scroll, 266, "启用汉语拼音排序", DB_SW_PINYIN_SORT);
    db_note_build(g_db_scroll, 353, 92,
        TR("对汉语首字母进行排序并混合到已有排序里。此选项会同时影响所有使用汉字的歌名（包括日语和韩语）。如果关闭，将按照 UTF 字符顺序默认排序。该选项可以与其他排序叠加作用。"));

    h = lv_label_create(g_db_scroll);
    lv_label_set_text(h, TR("搜索"));
    set_font(h, g_font_30);
    lv_obj_set_style_text_color(h, lv_color_hex(LIGHT_INK), 0);
    lv_obj_set_pos(h, 28, 460);
    db_card_build(g_db_scroll, 506, "精准搜索", DB_SW_EXACT_SEARCH);
    db_note_build(g_db_scroll, 593, 62,
        TR("仅作用于英语的歌曲名。开启精准搜索后，除非单个词语与之完全匹配，否则不会显示结果。"));
    bool is_zh = (strncmp(shelf_i18n_lang(), "zh", 2) == 0);
    if (is_zh)
        db_card_build(g_db_scroll, 663, "启用汉语首字母搜索", DB_SW_PINYIN_SEARCH);

    int sep_y = is_zh ? 758 : 668;
    h = lv_label_create(g_db_scroll);
    lv_label_set_text(h, TR("分词"));
    set_font(h, g_font_30);
    lv_obj_set_style_text_color(h, lv_color_hex(LIGHT_INK), 0);
    lv_obj_set_pos(h, 28, sep_y);
    db_card_build(g_db_scroll, sep_y + 46, "启用歌手拆分", DB_SW_ARTIST_SPLIT);
    g_db_sep_box = db_sep_build(g_db_scroll, sep_y + 133);
    /* Extra bottom padding so the home indicator never covers the separator card. */
    lv_obj_t * bottom_pad = ui_obj(g_db_scroll, 0,
                                   sep_y + 133 + DB_SEP_HEIGHT, 1, 64);
    lv_obj_clear_flag(bottom_pad, LV_OBJ_FLAG_CLICKABLE);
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
    lv_label_set_text(t, TR(title));
    set_font(t, g_font_18 ? g_font_18 : g_font_14);
    lv_obj_set_style_text_color(t, lv_color_hex(LIGHT_INK), 0);
    lv_obj_set_pos(t, 80, 30);
    lv_obj_t * mark = lv_label_create(row);
    lv_label_set_text(mark, TR("使用中"));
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
    bool vis_on = shelf_ui_cover_placeholder() == SHELF_COVER_PLACEHOLDER_COLOR_GLYPH;
    m3_switch_set(g_dev_vis_sw_track, g_dev_vis_sw_knob, vis_on);
}

static void dev_vis_toggle_cb(lv_event_t * e)
{
    lv_event_stop_bubbling(e);
    int next = shelf_ui_cover_placeholder() == SHELF_COVER_PLACEHOLDER_COLOR_GLYPH
        ? SHELF_COVER_PLACEHOLDER_GRAY_MINIMAL
        : SHELF_COVER_PLACEHOLDER_COLOR_GLYPH;
    shelf_ui_set_cover_placeholder(next);
    dev_cover_refresh(false);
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
    const char * raw = st.message[0] ? st.message : (st.active ? "已开启" : "未开启");
    bool failed = strstr(raw, "失败") != NULL;
    lv_label_set_text(g_adb_status_lbl, TR(raw));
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

static void storage_enter_cb(lv_event_t * e)
{
    lv_event_stop_bubbling(e);
    shelf_ui_enter_mass_storage();
}

static void usb_dac_rate_text(unsigned int rate, char * out, size_t cap)
{
    if (rate % 1000u == 0)
        snprintf(out, cap, "%u kHz", rate / 1000u);
    else
        snprintf(out, cap, "%.1f kHz", (double) rate / 1000.0);
}

static bool usb_adb_locked(void)
{
    shelf_adb_state_t adb;
    shelf_adb_get_state(&adb);
    return adb.enabled || adb.active;
}

static void usb_dac_rate_refresh(void)
{
    unsigned int rate = shelf_mtp_get_rate();
    for (int i = 0; i < SHELF_MTP_RATE_COUNT; i++) {
        bool sel = (shelf_mtp_rates[i] == rate);
        if (g_mtp_rate_pills[i]) {
            lv_obj_set_style_bg_color(g_mtp_rate_pills[i],
                lv_color_hex(sel ? LIGHT_SELECTED : LIGHT_CARD), 0);
        }
        m3_radio_set(g_mtp_rate_radios[i], g_mtp_rate_dots[i], sel);
    }
}

static void mtp_refresh_ui(bool force)
{
    if (!g_mtp_dac_sw_track || !g_mtp_mtp_sw_track) return;
    shelf_mtp_state_t st;
    shelf_mtp_get_state(&st);
    shelf_otg_state_t otg;
    shelf_otg_get_state(&otg);
    bool locked = usb_adb_locked();
    uint32_t sig = (st.seq * 131u) ^ (otg.enabled ? 0x10000u : 0u) ^
                   (locked ? 0x20000u : 0u) ^ shelf_mtp_get_rate();
    if (!force && sig == g_mtp_sig) return;
    g_mtp_sig = sig;

    bool dac_on = !locked && st.dac;
    bool mtp_on = !locked && st.mtp;
    bool otg_on = !locked && otg.enabled;

    m3_switch_set_state(g_mtp_dac_sw_track, g_mtp_dac_sw_knob, dac_on, locked);
    m3_switch_set_state(g_mtp_mtp_sw_track, g_mtp_mtp_sw_knob, mtp_on, locked);
    m3_switch_set_state(g_mtp_otg_sw_track, g_mtp_otg_sw_knob, otg_on, locked);

    lv_opa_t card_opa = locked ? 150 : LV_OPA_COVER;
    if (g_mtp_dac_card) lv_obj_set_style_opa(g_mtp_dac_card, card_opa, 0);
    if (g_mtp_mtp_card) lv_obj_set_style_opa(g_mtp_mtp_card, card_opa, 0);
    if (g_mtp_otg_card) lv_obj_set_style_opa(g_mtp_otg_card, card_opa, 0);

    if (g_mtp_rate_row) {
        bool show_rate = dac_on;
        bool anim = !force && (show_rate != g_mtp_rate_open);
        g_mtp_rate_open = show_rate;
        m3_expand_animate(g_mtp_rate_row, show_rate, 68, anim);
    }
    if (g_mtp_rate_val_lbl) {
        char rbuf[24];
        usb_dac_rate_text(shelf_mtp_get_rate(), rbuf, sizeof(rbuf));
        lv_label_set_text(g_mtp_rate_val_lbl, rbuf);
    }
    if (g_mtp_adb_note) {
        if (locked) lv_obj_remove_flag(g_mtp_adb_note, LV_OBJ_FLAG_HIDDEN);
        else lv_obj_add_flag(g_mtp_adb_note, LV_OBJ_FLAG_HIDDEN);
    }
}

static void mtp_dac_toggle_cb(lv_event_t * e)
{
    lv_event_stop_bubbling(e);
    if (usb_adb_locked()) {
        shelf_ui_toast("请先在开发者选项中关闭 ADB 调试", 1800);
        return;
    }
    shelf_mtp_state_t st;
    shelf_mtp_get_state(&st);
    shelf_mtp_set_dac(!st.dac);
    mtp_refresh_ui(true);
}

static void mtp_mtp_toggle_cb(lv_event_t * e)
{
    lv_event_stop_bubbling(e);
    if (usb_adb_locked()) {
        shelf_ui_toast("请先在开发者选项中关闭 ADB 调试", 1800);
        return;
    }
    shelf_mtp_state_t st;
    shelf_mtp_get_state(&st);
    shelf_mtp_set_mtp(!st.mtp);
    mtp_refresh_ui(true);
}

static void mtp_otg_toggle_cb(lv_event_t * e)
{
    lv_event_stop_bubbling(e);
    if (usb_adb_locked()) {
        shelf_ui_toast("请先在开发者选项中关闭 ADB 调试", 1800);
        return;
    }
    shelf_otg_state_t otg;
    shelf_otg_get_state(&otg);
    shelf_otg_set_enabled(!otg.enabled);
    mtp_refresh_ui(true);
}

static void mtp_rate_open_cb(lv_event_t * e)
{
    lv_event_stop_bubbling(e);
    if (usb_adb_locked()) return;
    shelf_mtp_state_t st;
    shelf_mtp_get_state(&st);
    if (!st.dac) return;
    nav_push(g_page);
    g_nav_reverse = false;
    request_page(PAGE_USB_DAC_RATE);
}

static void mtp_rate_cb(lv_event_t * e)
{
    lv_event_stop_bubbling(e);
    int idx = (int) (intptr_t) lv_event_get_user_data(e);
    if (idx < 0 || idx >= SHELF_MTP_RATE_COUNT) return;
    shelf_mtp_set_rate(shelf_mtp_rates[idx]);
    usb_dac_rate_refresh();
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
                lv_color_hex(sel ? LIGHT_SELECTED : LIGHT_CARD), 0);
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
    shelf_ui_toast(TR("已应用图标包"), 1400);
}

static void ip_import_cb(lv_event_t * e)
{
    lv_event_stop_bubbling(e);
    const char * src_root = "/card/IconPacks";
    DIR * d = opendir(src_root);
    if (!d) {
        shelf_ui_toast(TR("未在 /card/IconPacks 找到图标包"), 1800);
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

    char msg[96];
    if (imported > 0) snprintf(msg, sizeof(msg), TR("已导入 %d 套图标包"), imported);
    else snprintf(msg, sizeof(msg), "%s", TR("未发现可导入的新图标包"));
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
        lv_label_set_text(nm, TR(g_icon_packs[i].name));
        set_font(nm, g_font_18 ? g_font_18 : g_font_14);
        lv_obj_set_style_text_color(nm, lv_color_hex(LIGHT_INK), 0);
        lv_obj_set_pos(nm, 20, 14);

        lv_obj_t * ds = lv_label_create(card);
        lv_label_set_text(ds, TR(g_icon_packs[i].desc));
        set_font(ds, g_font_12);
        lv_obj_set_style_text_color(ds, lv_color_hex(LIGHT_MUTED), 0);
        lv_label_set_long_mode(ds, LV_LABEL_LONG_MODE_DOTS);
        lv_obj_set_pos(ds, 20, 42);
        lv_obj_set_size(ds, 340, 18);

        lv_obj_t * mk = lv_label_create(card);
        lv_label_set_text(mk, TR("已选"));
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
        lv_label_set_text(empty, TR("未检测到内置图标包"));
        set_font(empty, g_font_14);
        lv_obj_set_style_text_color(empty, lv_color_hex(LIGHT_MUTED), 0);
        lv_obj_set_pos(empty, 28, y);
        y += 40;
    }

    lv_obj_t * hint = lv_label_create(sc);
    lv_label_set_text(hint, TR("也可以在文件管理里通过自行安装 .sipk 文件来实现图标的安装。"));
    set_font(hint, g_font_12);
    lv_label_set_long_mode(hint, LV_LABEL_LONG_MODE_WRAP);
    lv_obj_set_style_text_color(hint, lv_color_hex(LIGHT_MUTED), 0);
    lv_obj_set_pos(hint, 28, y + 12);
    lv_obj_set_size(hint, 424, 48);
    ui_obj(sc, 0, y + 66, 1, 48);

    ip_refresh_marks();
}

static lv_obj_t * g_dev_splash_sw_track;
static lv_obj_t * g_dev_splash_sw_knob;

static void dev_splash_toggle_cb(lv_event_t * e)
{
    lv_event_stop_bubbling(e);
    bool nv = !shelf_ui_boot_splash();
    shelf_ui_set_boot_splash(nv);
    m3_switch_set(g_dev_splash_sw_track, g_dev_splash_sw_knob, nv);
}

static void dev_oobe_replay_cb(lv_event_t * e)
{
    lv_event_stop_bubbling(e);
    shelf_oobe_launch();
}

static void build_developer_page(void)
{
    lv_obj_t * sc = build_db_scroll_page("开发者选项");
    int bg_lim = shelf_ui_bg_app_limit();
    char bg_sub[32];
    if (bg_lim <= 0) snprintf(bg_sub, sizeof(bg_sub), "已关闭");
    else snprintf(bg_sub, sizeof(bg_sub), "最多保留 %d 个应用", bg_lim);
    lv_obj_t * b = build_main_block(sc, 227, 8);
    build_main_row(b, 0, "界面动画过渡", "页面切换动效", "swap_horiz",
                   SETTINGS_COLOR_DB, PAGE_UI_TRANSITION, false);
    build_main_row(b, 84, "曲库封面加载", "懒加载", "image",
                   SETTINGS_COLOR_DB, PAGE_DEV_COVER_LOAD, false);
    build_main_row(b, 168, "资源占用调试", "帧率与内存占用", "tune",
                   SETTINGS_COLOR_DB, PAGE_DEV_PERF, false);
    build_main_row(b, 252, "后台界面保留", bg_sub, "devices",
                   SETTINGS_COLOR_DB, PAGE_DEV_BG_APPS, false);
    build_main_row(b, 336, "ADB 调试", "USB 调试", "usb",
                   SETTINGS_COLOR_DB, PAGE_DEV_ADB, false);
    build_main_row(b, 420, "大容量存储", "U 盘模式 / 卸载存储卡", "usb",
                   SETTINGS_COLOR_DB, PAGE_STORAGE, false);

    /* Boot Splash switch row */
    lv_obj_t * sp_row = ui_obj(b, 0, 504, 436, 84);
    lv_obj_add_flag(sp_row, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(sp_row, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_set_style_bg_color(sp_row, lv_color_hex(LIGHT_INK), LV_PART_MAIN | LV_STATE_PRESSED);
    lv_obj_set_style_bg_opa(sp_row, 14, LV_PART_MAIN | LV_STATE_PRESSED);
    lv_obj_add_event_cb(sp_row, dev_splash_toggle_cb, LV_EVENT_SHORT_CLICKED, NULL);
    lv_obj_t * spic = ui_obj(sp_row, 18, 18, 48, 48);
    lv_obj_clear_flag(spic, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_bg_color(spic, lv_color_hex(SETTINGS_COLOR_DB), 0);
    lv_obj_set_style_bg_opa(spic, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(spic, 24, 0);
    shelf_icon_create(spic, "power_settings_new", 12, 12, 24);
    lv_obj_t * spt = lv_label_create(sp_row);
    lv_label_set_text(spt, TR("开机启动画面"));
    set_font(spt, g_font_18 ? g_font_18 : g_font_14);
    lv_obj_set_style_text_color(spt, lv_color_hex(LIGHT_INK), 0);
    lv_obj_set_pos(spt, 80, 18);
    lv_obj_set_width(spt, 266);
    lv_label_set_long_mode(spt, LV_LABEL_LONG_MODE_DOTS);
    lv_obj_t * sps = lv_label_create(sp_row);
    lv_label_set_text(sps, TR("展示 AriaOS 过渡动画并预热组件"));
    set_font(sps, g_font_12);
    lv_obj_set_style_text_color(sps, lv_color_hex(LIGHT_MUTED), 0);
    lv_obj_set_pos(sps, 80, 48);
    lv_obj_set_width(sps, 266);
    lv_label_set_long_mode(sps, LV_LABEL_LONG_MODE_DOTS);
    m3_switch_create(sp_row, 362, 26, &g_dev_splash_sw_track, &g_dev_splash_sw_knob);
    m3_switch_set(g_dev_splash_sw_track, g_dev_splash_sw_knob, shelf_ui_boot_splash());

    lv_obj_t * sp_div = ui_obj(b, 80, 587, 336, 1);
    lv_obj_clear_flag(sp_div, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_bg_color(sp_div, lv_color_hex(LIGHT_BORDER), 0);
    lv_obj_set_style_bg_opa(sp_div, LV_OPA_COVER, 0);

    lv_obj_t * oobe_row = ui_obj(b, 0, 588, 436, 84);
    lv_obj_add_flag(oobe_row, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(oobe_row, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_set_style_bg_color(oobe_row, lv_color_hex(LIGHT_INK), LV_PART_MAIN | LV_STATE_PRESSED);
    lv_obj_set_style_bg_opa(oobe_row, 14, LV_PART_MAIN | LV_STATE_PRESSED);
    lv_obj_add_event_cb(oobe_row, dev_oobe_replay_cb, LV_EVENT_SHORT_CLICKED, NULL);
    lv_obj_t * oic = ui_obj(oobe_row, 18, 18, 48, 48);
    lv_obj_clear_flag(oic, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_bg_color(oic, lv_color_hex(SETTINGS_COLOR_DB), 0);
    lv_obj_set_style_bg_opa(oic, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(oic, 24, 0);
    shelf_icon_create(oic, "explore", 12, 12, 24);
    lv_obj_t * ot = lv_label_create(oobe_row);
    lv_label_set_text(ot, TR("重新体验首次启动向导"));
    set_font(ot, g_font_18 ? g_font_18 : g_font_14);
    lv_obj_set_style_text_color(ot, lv_color_hex(LIGHT_INK), 0);
    lv_obj_set_pos(ot, 80, 30);
    lv_obj_set_width(ot, 320);
    lv_label_set_long_mode(ot, LV_LABEL_LONG_MODE_DOTS);
    lv_obj_t * och = light_icon(oobe_row, "chevron_right", 412, 30, 24);
    lv_obj_set_style_opa(och, 150, 0);
    ui_obj(sc, 0, 227 + 8 * 84, 1, 64);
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
    lv_label_set_text(lt, TR("开启懒加载"));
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
    lv_label_set_text(lnote, TR("懒加载允许等待滚动稳定后再加载封面内容。关闭懒加载会导致快速滑动时的性能降低。"));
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
    lv_label_set_text(pt, TR("开启预加载"));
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
        lv_label_set_text(rt, TR(pmode_titles[i]));
        set_font(rt, g_font_18 ? g_font_18 : g_font_14);
        lv_obj_set_style_text_color(rt, lv_color_hex(LIGHT_INK), 0);
        lv_obj_set_pos(rt, 20, 10);
        lv_obj_t * rs = lv_label_create(row);
        lv_label_set_text(rs, TR(pmode_subs[i]));
        set_font(rs, g_font_12);
        lv_obj_set_style_text_color(rs, lv_color_hex(LIGHT_MUTED), 0);
        lv_obj_set_pos(rs, 20, 38);
        lv_obj_t * mark = lv_label_create(row);
        lv_label_set_text(mark, TR("已选"));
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
    lv_label_set_text(rlbl, TR("预加载行数"));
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
        lv_label_set_text(pl, TR(pcnt_labels[i]));
        set_font(pl, g_font_14);
        lv_obj_center(pl);
        g_dev_pcnt_pills[i] = pill;
        g_dev_pcnt_lbls[i] = pl;
    }

    /* Outside-card note for prefetch */
    lv_obj_t * pnote = lv_label_create(col);
    lv_label_set_text(pnote, TR("预加载将预先加载滚动时即将显示的封面图片。"));
    set_font(pnote, g_font_14);
    lv_label_set_long_mode(pnote, LV_LABEL_LONG_MODE_WRAP);
    lv_obj_set_style_text_color(pnote, lv_color_hex(LIGHT_MUTED), 0);
    lv_obj_set_width(pnote, 424);
    lv_obj_set_style_pad_left(pnote, 6, 0);
    lv_obj_set_style_pad_bottom(pnote, 8, 0);

    /* Section 3: 名称封面可视化 (moved from Personalize -> Default Album Cover) */
    lv_obj_t * vsw = lv_obj_create(col);
    lv_obj_remove_style_all(vsw);
    lv_obj_set_size(vsw, 436, 74);
    light_surface(vsw, 0xFAF9FC, 24);
    lv_obj_add_flag(vsw, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(vsw, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_add_event_cb(vsw, dev_vis_toggle_cb, LV_EVENT_SHORT_CLICKED, NULL);
    lv_obj_t * vt = lv_label_create(vsw);
    lv_label_set_text(vt, TR("名称封面可视化"));
    set_font(vt, g_font_24 ? g_font_24 : g_font_18);
    lv_obj_set_style_text_color(vt, lv_color_hex(LIGHT_INK), 0);
    lv_obj_set_pos(vt, 22, 21);
    m3_switch_create(vsw, 362, 21, &g_dev_vis_sw_track, &g_dev_vis_sw_knob);

    lv_obj_t * vnote = lv_label_create(col);
    lv_label_set_text(vnote, TR("开启后，未加载或缺少封面的曲目与专辑将以彩色渐变与首字可视化呈现；关闭后统一显示简约灰白占位封面。"));
    set_font(vnote, g_font_14);
    lv_label_set_long_mode(vnote, LV_LABEL_LONG_MODE_WRAP);
    lv_obj_set_style_text_color(vnote, lv_color_hex(LIGHT_MUTED), 0);
    lv_obj_set_width(vnote, 424);
    lv_obj_set_style_pad_left(vnote, 6, 0);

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
    lv_label_set_text(lbl, TR("显示帧率与内存占用"));
    set_font(lbl, g_font_24 ? g_font_24 : g_font_18);
    lv_obj_set_style_text_color(lbl, lv_color_hex(LIGHT_INK), 0);
    lv_obj_set_pos(lbl, 22, 22);
    m3_switch_create(card, 362, 22, &g_dev_perf_sw_track, &g_dev_perf_sw_knob);
    m3_switch_set(g_dev_perf_sw_track, g_dev_perf_sw_knob, shelf_ui_perf_overlay());

    lv_obj_t * note = lv_label_create(sc);
    lv_label_set_text(note, TR("开启后将在屏幕右上角以半透明浮窗实时显示当前帧率（FPS）、内存占用与后台应用进程信息。"));
    set_font(note, g_font_14);
    lv_label_set_long_mode(note, LV_LABEL_LONG_MODE_WRAP);
    lv_obj_set_style_text_color(note, lv_color_hex(LIGHT_MUTED), 0);
    lv_obj_set_pos(note, 28, 320);
    lv_obj_set_size(note, 424, 68);
}

static const int g_dev_bg_vals[7] = {0, 1, 2, 3, 4, 6, 8};

static void dev_bg_apps_refresh(void)
{
    int lim = shelf_ui_bg_app_limit();
    for (int i = 0; i < 7; i++) {
        bool sel = (g_dev_bg_vals[i] == lim);
        if (g_dev_bg_pills[i]) {
            lv_obj_set_style_bg_color(g_dev_bg_pills[i],
                lv_color_hex(sel ? LIGHT_PRIMARY : LIGHT_SURFACE), 0);
        }
        if (g_dev_bg_lbls[i]) {
            lv_obj_set_style_text_color(g_dev_bg_lbls[i],
                sel ? lv_color_white() : lv_color_hex(LIGHT_INK), 0);
        }
    }
    if (g_dev_bg_status_lbl) {
        char buf[64];
        snprintf(buf, sizeof(buf), TR("已缓存 %d 个后台应用"), shelf_ui_bg_app_count());
        lv_label_set_text(g_dev_bg_status_lbl, buf);
    }
    if (g_dev_bg_mem_lbl) {
        int rss_mb = 0, swp_mb = 0;
        FILE * f = fopen("/proc/self/statm", "r");
        if (f) {
            unsigned long sz = 0, res = 0;
            if (fscanf(f, "%lu %lu", &sz, &res) == 2) {
                long ps = sysconf(_SC_PAGESIZE);
                if (ps > 0) rss_mb = (int) (res * (unsigned long) ps / 1048576ul);
            }
            fclose(f);
        }
        FILE * mf = fopen("/proc/meminfo", "r");
        if (mf) {
            unsigned long st = 0;
            char line[128];
            while (fgets(line, sizeof(line), mf)) {
                if (sscanf(line, "SwapTotal: %lu kB", &st) == 1) break;
            }
            fclose(mf);
            swp_mb = (int) ((st + 512ul) / 1024ul);
        }
        char mbuf[64];
        if (swp_mb > 0)
            snprintf(mbuf, sizeof(mbuf), "RAM %dM · SWAP %dM", rss_mb, swp_mb);
        else
            snprintf(mbuf, sizeof(mbuf), TR("内存 %d MB"), rss_mb);
        lv_label_set_text(g_dev_bg_mem_lbl, mbuf);
    }
}

static void dev_bg_apps_pick_cb(lv_event_t * e)
{
    lv_event_stop_bubbling(e);
    int v = (int) (intptr_t) lv_event_get_user_data(e);
    shelf_ui_set_bg_app_limit(v);
    shelf_ui_evict_bg_apps(v > 1 ? v - 1 : 0);
    dev_bg_apps_refresh();
}

static void dev_bg_apps_clear_cb(lv_event_t * e)
{
    lv_event_stop_bubbling(e);
    shelf_ui_evict_bg_apps(0);
    dev_bg_apps_refresh();
    shelf_ui_toast(TR("已清理全部后台界面缓存"), 1400);
}

static void build_dev_bg_apps_page(void)
{
    lv_obj_t * sc = build_db_scroll_page("后台界面保留");

    lv_obj_t * card = ui_obj(sc, 22, 227, 436, 194);
    light_surface(card, 0xFAF9FC, 24);
    lv_obj_t * title = lv_label_create(card);
    lv_label_set_text(title, TR("保留最近使用应用的界面数量"));
    set_font(title, g_font_18 ? g_font_18 : g_font_14);
    lv_obj_set_style_text_color(title, lv_color_hex(LIGHT_INK), 0);
    lv_obj_set_pos(title, 22, 20);

    static const char * const labels[7] = {"关闭", "1 个", "2 个", "3 个", "4 个", "6 个", "8 个"};
    for (int i = 0; i < 7; i++) {
        int row = i / 4;
        int col = i % 4;
        lv_obj_t * p = ui_obj(card, 18 + col * 102, 66 + row * 58, 94, 48);
        light_surface(p, LIGHT_SURFACE, 20);
        lv_obj_add_flag(p, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_clear_flag(p, LV_OBJ_FLAG_GESTURE_BUBBLE);
        lv_obj_add_event_cb(p, dev_bg_apps_pick_cb, LV_EVENT_SHORT_CLICKED,
                            (void *) (intptr_t) g_dev_bg_vals[i]);
        lv_obj_t * lb = lv_label_create(p);
        lv_label_set_text(lb, TR(labels[i]));
        set_font(lb, g_font_14);
        lv_obj_center(lb);
        g_dev_bg_pills[i] = p;
        g_dev_bg_lbls[i] = lb;
    }

    lv_obj_t * st = ui_obj(sc, 22, 436, 436, 68);
    light_surface(st, 0xFAF9FC, 24);
    g_dev_bg_status_lbl = lv_label_create(st);
    set_font(g_dev_bg_status_lbl, g_font_14);
    lv_obj_set_style_text_color(g_dev_bg_status_lbl, lv_color_hex(LIGHT_INK), 0);
    lv_obj_set_pos(g_dev_bg_status_lbl, 22, 24);
    g_dev_bg_mem_lbl = lv_label_create(st);
    set_font(g_dev_bg_mem_lbl, g_font_12);
    lv_obj_set_style_text_color(g_dev_bg_mem_lbl, lv_color_hex(LIGHT_MUTED), 0);
    lv_obj_set_style_text_opa(g_dev_bg_mem_lbl, 210, 0);
    lv_obj_set_style_text_align(g_dev_bg_mem_lbl, LV_TEXT_ALIGN_RIGHT, 0);
    lv_obj_set_pos(g_dev_bg_mem_lbl, 224, 25);
    lv_obj_set_width(g_dev_bg_mem_lbl, 192);

    lv_obj_t * clr = ui_obj(sc, 22, 518, 436, 62);
    light_surface(clr, LIGHT_SURFACE, 24);
    lv_obj_set_style_bg_color(clr, lv_color_hex(LIGHT_SELECTED), LV_STATE_PRESSED);
    lv_obj_add_flag(clr, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(clr, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_add_event_cb(clr, dev_bg_apps_clear_cb, LV_EVENT_SHORT_CLICKED, NULL);
    lv_obj_t * cl = lv_label_create(clr);
    lv_label_set_text(cl, TR("立即释放后台缓存界面"));
    set_font(cl, g_font_18 ? g_font_18 : g_font_14);
    lv_obj_set_style_text_color(cl, lv_color_hex(LIGHT_ACCENT), 0);
    lv_obj_center(cl);

    lv_obj_t * note = lv_label_create(sc);
    lv_label_set_text(note, TR("返回桌面时将挂起并保留最近应用的页面与滚动位置，再次进入可秒开；系统已自动启用 24 MB LZ4 ZRAM 压缩交换空间以支持更多后台留存，并在内存紧张或启动重型应用时自动清退最旧缓存。"));
    set_font(note, g_font_14);
    lv_label_set_long_mode(note, LV_LABEL_LONG_MODE_WRAP);
    lv_obj_set_style_text_color(note, lv_color_hex(LIGHT_MUTED), 0);
    lv_obj_set_pos(note, 28, 596);
    lv_obj_set_size(note, 424, 150);

    dev_bg_apps_refresh();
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
    lv_label_set_text(lbl, TR("开启 ADB"));
    set_font(lbl, g_font_24 ? g_font_24 : g_font_18);
    lv_obj_set_style_text_color(lbl, lv_color_hex(LIGHT_INK), 0);
    lv_obj_set_pos(lbl, 22, 22);
    m3_switch_create(card, 362, 22, &g_adb_sw_track, &g_adb_sw_knob);

    lv_obj_t * st = ui_obj(sc, 22, 320, 436, 64);
    light_surface(st, 0xFAF9FC, 24);
    lv_obj_t * stl = lv_label_create(st);
    lv_label_set_text(stl, TR("当前状态"));
    set_font(stl, g_font_18 ? g_font_18 : g_font_14);
    lv_obj_set_style_text_color(stl, lv_color_hex(LIGHT_INK), 0);
    lv_obj_set_pos(stl, 22, 21);
    g_adb_status_lbl = lv_label_create(st);
    lv_label_set_text(g_adb_status_lbl, TR("未开启"));
    set_font(g_adb_status_lbl, g_font_14);
    lv_label_set_long_mode(g_adb_status_lbl, LV_LABEL_LONG_MODE_DOTS);
    lv_obj_set_style_text_align(g_adb_status_lbl, LV_TEXT_ALIGN_RIGHT, 0);
    lv_obj_set_style_text_color(g_adb_status_lbl, lv_color_hex(LIGHT_MUTED), 0);
    lv_obj_set_pos(g_adb_status_lbl, 140, 21);
    lv_obj_set_size(g_adb_status_lbl, 274, 24);

    lv_obj_t * hint = lv_label_create(sc);
    lv_label_set_text(hint, TR("开启后可通过 USB 连接电脑使用 adb 调试。ADB 开启期间会占用 USB 端口，USB OTG 外接存储暂不可用。"));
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
    lv_obj_t * sc = build_db_scroll_page("USB 行为");

    lv_obj_t * col = lv_obj_create(sc);
    lv_obj_remove_style_all(col);
    lv_obj_set_pos(col, 22, 227);
    lv_obj_set_size(col, 436, LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(col, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(col, 12, 0);
    lv_obj_set_style_pad_bottom(col, 64, 0);
    lv_obj_clear_flag(col, LV_OBJ_FLAG_CLICKABLE);

    /* ADB lock banner (visible only when ADB debugging is active in Developer Options) */
    g_mtp_adb_note = lv_obj_create(col);
    lv_obj_remove_style_all(g_mtp_adb_note);
    lv_obj_set_size(g_mtp_adb_note, 436, LV_SIZE_CONTENT);
    light_surface(g_mtp_adb_note, 0xFBE9EB, 20);
    lv_obj_set_style_pad_hor(g_mtp_adb_note, 18, 0);
    lv_obj_set_style_pad_ver(g_mtp_adb_note, 14, 0);
    lv_obj_t * adb_lbl = lv_label_create(g_mtp_adb_note);
    lv_label_set_text(adb_lbl, TR("已在开发者选项中开启 ADB 调试，以下 USB 功能暂不可开启。"));
    set_font(adb_lbl, g_font_14);
    lv_label_set_long_mode(adb_lbl, LV_LABEL_LONG_MODE_WRAP);
    lv_obj_set_width(adb_lbl, 400);
    lv_obj_set_style_text_color(adb_lbl, lv_color_hex(LIGHT_ERROR), 0);
    lv_obj_add_flag(g_mtp_adb_note, LV_OBJ_FLAG_HIDDEN);

    /* 1. USB 声卡 */
    g_mtp_dac_card = lv_obj_create(col);
    lv_obj_remove_style_all(g_mtp_dac_card);
    lv_obj_set_size(g_mtp_dac_card, 436, 74);
    light_surface(g_mtp_dac_card, 0xFAF9FC, 24);
    lv_obj_add_flag(g_mtp_dac_card, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(g_mtp_dac_card, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_add_event_cb(g_mtp_dac_card, mtp_dac_toggle_cb, LV_EVENT_SHORT_CLICKED, NULL);
    lv_obj_t * lbl = lv_label_create(g_mtp_dac_card);
    lv_label_set_text(lbl, TR("USB 声卡"));
    set_font(lbl, g_font_24 ? g_font_24 : g_font_18);
    lv_obj_set_style_text_color(lbl, lv_color_hex(LIGHT_INK), 0);
    lv_obj_set_pos(lbl, 22, 21);
    m3_switch_create(g_mtp_dac_card, 362, 21, &g_mtp_dac_sw_track, &g_mtp_dac_sw_knob);

    /* Expandable sub-row: USB 声卡采样率 (shown ONLY when USB 声卡 is enabled!) */
    g_mtp_rate_row = lv_obj_create(col);
    lv_obj_remove_style_all(g_mtp_rate_row);
    lv_obj_set_size(g_mtp_rate_row, 436, 68);
    light_surface(g_mtp_rate_row, 0xFAF9FC, 24);
    lv_obj_set_style_bg_color(g_mtp_rate_row, lv_color_hex(LIGHT_SELECTED), LV_STATE_PRESSED);
    lv_obj_set_style_clip_corner(g_mtp_rate_row, true, 0);
    lv_obj_clear_flag(g_mtp_rate_row, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_flag(g_mtp_rate_row, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(g_mtp_rate_row, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_add_event_cb(g_mtp_rate_row, mtp_rate_open_cb, LV_EVENT_SHORT_CLICKED, NULL);
    lv_obj_t * rl = lv_label_create(g_mtp_rate_row);
    lv_label_set_text(rl, TR("USB 声卡采样率"));
    set_font(rl, g_font_18 ? g_font_18 : g_font_14);
    lv_obj_set_style_text_color(rl, lv_color_hex(LIGHT_INK), 0);
    lv_obj_set_pos(rl, 22, 22);
    g_mtp_rate_val_lbl = lv_label_create(g_mtp_rate_row);
    set_font(g_mtp_rate_val_lbl, g_font_14);
    lv_obj_set_style_text_color(g_mtp_rate_val_lbl, lv_color_hex(LIGHT_PRIMARY), 0);
    lv_obj_set_style_text_align(g_mtp_rate_val_lbl, LV_TEXT_ALIGN_RIGHT, 0);
    lv_obj_set_pos(g_mtp_rate_val_lbl, 270, 23);
    lv_obj_set_size(g_mtp_rate_val_lbl, 120, 22);
    lv_obj_t * rch = light_icon(g_mtp_rate_row, "chevron_right", 400, 22, 24);
    lv_obj_set_style_opa(rch, 150, 0);

    /* 2. MTP 文件传输 */
    g_mtp_mtp_card = lv_obj_create(col);
    lv_obj_remove_style_all(g_mtp_mtp_card);
    lv_obj_set_size(g_mtp_mtp_card, 436, 74);
    light_surface(g_mtp_mtp_card, 0xFAF9FC, 24);
    lv_obj_add_flag(g_mtp_mtp_card, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(g_mtp_mtp_card, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_add_event_cb(g_mtp_mtp_card, mtp_mtp_toggle_cb, LV_EVENT_SHORT_CLICKED, NULL);
    lv_obj_t * lbl2 = lv_label_create(g_mtp_mtp_card);
    lv_label_set_text(lbl2, TR("MTP 文件传输"));
    set_font(lbl2, g_font_24 ? g_font_24 : g_font_18);
    lv_obj_set_style_text_color(lbl2, lv_color_hex(LIGHT_INK), 0);
    lv_obj_set_pos(lbl2, 22, 21);
    m3_switch_create(g_mtp_mtp_card, 362, 21, &g_mtp_mtp_sw_track, &g_mtp_mtp_sw_knob);

    /* Outside-card note below USB 声卡 & MTP 文件传输 */
    lv_obj_t * note = lv_label_create(col);
    lv_label_set_text(note, TR("切换 USB 声卡时，MTP 文件传输会暂时中断。"));
    set_font(note, g_font_14);
    lv_label_set_long_mode(note, LV_LABEL_LONG_MODE_WRAP);
    lv_obj_set_style_text_color(note, lv_color_hex(LIGHT_MUTED), 0);
    lv_obj_set_width(note, 424);
    lv_obj_set_style_pad_left(note, 6, 0);
    lv_obj_set_style_pad_bottom(note, 8, 0);

    /* 3. USB OTG 存储开关 */
    g_mtp_otg_card = lv_obj_create(col);
    lv_obj_remove_style_all(g_mtp_otg_card);
    lv_obj_set_size(g_mtp_otg_card, 436, 74);
    light_surface(g_mtp_otg_card, 0xFAF9FC, 24);
    lv_obj_add_flag(g_mtp_otg_card, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(g_mtp_otg_card, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_add_event_cb(g_mtp_otg_card, mtp_otg_toggle_cb, LV_EVENT_SHORT_CLICKED, NULL);
    lv_obj_t * lbl3 = lv_label_create(g_mtp_otg_card);
    lv_label_set_text(lbl3, TR("USB OTG 存储"));
    set_font(lbl3, g_font_24 ? g_font_24 : g_font_18);
    lv_obj_set_style_text_color(lbl3, lv_color_hex(LIGHT_INK), 0);
    lv_obj_set_pos(lbl3, 22, 21);
    m3_switch_create(g_mtp_otg_card, 362, 21, &g_mtp_otg_sw_track, &g_mtp_otg_sw_knob);

    lv_obj_t * onote = lv_label_create(col);
    lv_label_set_text(onote, TR("开启后支持接入 FAT32 / exFAT 外接 U 盘与移动硬盘，挂载后可在「文件」中浏览。"));
    set_font(onote, g_font_14);
    lv_label_set_long_mode(onote, LV_LABEL_LONG_MODE_WRAP);
    lv_obj_set_style_text_color(onote, lv_color_hex(LIGHT_MUTED), 0);
    lv_obj_set_width(onote, 424);
    lv_obj_set_style_pad_left(onote, 6, 0);

    g_mtp_sig = 0;
    mtp_refresh_ui(true);
}

static void build_usb_dac_rate_page(void)
{
    lv_obj_t * sc = build_db_scroll_page("USB 声卡采样率");

    lv_obj_t * col = lv_obj_create(sc);
    lv_obj_remove_style_all(col);
    lv_obj_set_pos(col, 22, 227);
    lv_obj_set_size(col, 436, LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(col, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(col, 10, 0);
    lv_obj_set_style_pad_bottom(col, 64, 0);
    lv_obj_clear_flag(col, LV_OBJ_FLAG_CLICKABLE);

    for (int i = 0; i < SHELF_MTP_RATE_COUNT; i++) {
        lv_obj_t * row = lv_obj_create(col);
        lv_obj_remove_style_all(row);
        lv_obj_set_size(row, 436, 68);
        light_surface(row, 0xFAF9FC, 24);
        lv_obj_add_flag(row, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_clear_flag(row, LV_OBJ_FLAG_GESTURE_BUBBLE);
        lv_obj_add_event_cb(row, mtp_rate_cb, LV_EVENT_SHORT_CLICKED,
                            (void *) (intptr_t) i);

        char rbuf[24];
        usb_dac_rate_text(shelf_mtp_rates[i], rbuf, sizeof(rbuf));
        lv_obj_t * tl = lv_label_create(row);
        lv_label_set_text(tl, rbuf);
        set_font(tl, g_font_18 ? g_font_18 : g_font_14);
        lv_obj_set_style_text_color(tl, lv_color_hex(LIGHT_INK), 0);
        lv_obj_set_pos(tl, 24, 22);

        m3_radio_create(row, 392, 23, &g_mtp_rate_radios[i], &g_mtp_rate_dots[i]);
        g_mtp_rate_pills[i] = row;
    }

    lv_obj_t * note = lv_label_create(col);
    lv_label_set_text(note, TR("更改采样率将在下次重新启用 USB 声卡时生效。"));
    set_font(note, g_font_14);
    lv_label_set_long_mode(note, LV_LABEL_LONG_MODE_WRAP);
    lv_obj_set_style_text_color(note, lv_color_hex(LIGHT_MUTED), 0);
    lv_obj_set_width(note, 424);
    lv_obj_set_style_pad_left(note, 6, 0);
    lv_obj_set_style_pad_top(note, 6, 0);

    usb_dac_rate_refresh();
}

static void build_storage_page(void)
{
    lv_obj_t * sc = build_db_scroll_page("大容量存储");

    lv_obj_t * card = ui_obj(sc, 22, 227, 436, 77);
    light_surface(card, 0xFAF9FC, 24);
    lv_obj_set_style_bg_color(card, lv_color_hex(LIGHT_SELECTED),
                              LV_PART_MAIN | LV_STATE_PRESSED);
    lv_obj_add_flag(card, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(card, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_add_event_cb(card, storage_enter_cb, LV_EVENT_SHORT_CLICKED, NULL);
    lv_obj_t * lbl = lv_label_create(card);
    lv_label_set_text(lbl, TR("开启大容量存储"));
    set_font(lbl, g_font_24 ? g_font_24 : g_font_18);
    lv_obj_set_style_text_color(lbl, lv_color_hex(LIGHT_INK), 0);
    lv_obj_set_pos(lbl, 22, 22);
    lv_obj_t * ch = light_icon(card, "chevron_right", 396, 26, 24);
    lv_obj_set_style_opa(ch, 160, 0);

    lv_obj_t * hint = lv_label_create(sc);
    lv_label_set_text(hint, TR("开启大容量存储后，根系统会直接卸载存储卡，并将其挂载到电脑上。此阶段操作系统会出现未知问题。"));
    set_font(hint, g_font_14);
    lv_label_set_long_mode(hint, LV_LABEL_LONG_MODE_WRAP);
    lv_obj_set_style_text_color(hint, lv_color_hex(LIGHT_MUTED), 0);
    lv_obj_set_pos(hint, 28, 322);
    lv_obj_set_size(hint, 424, 72);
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

static const lv_image_dsc_t * wp_make_thumb_at(int idx, const lv_image_dsc_t * src, int tw, int th)
{
    if (!src || !src->data || idx < 0 || idx >= MAX_WP_PREV_THUMBS) return NULL;
    int sw = (int) src->header.w;
    int sh = (int) src->header.h;
    if (sw <= 0 || sh <= 0 || tw <= 0 || th <= 0) return NULL;
    uint16_t * dst = (uint16_t *) malloc((size_t) tw * (size_t) th * sizeof(*dst));
    if (!dst) return NULL;
    const uint16_t * sp = (const uint16_t *) src->data;
    int cw, ch;
    if ((int64_t) sw * th > (int64_t) sh * tw) {
        ch = sh;
        cw = (int) ((int64_t) sh * tw / th);
    } else {
        cw = sw;
        ch = (int) ((int64_t) sw * th / tw);
    }
    int ox = (sw - cw) / 2, oy = (sh - ch) / 2;
    for (int y = 0; y < th; y++) {
        int sy = oy + (int) ((int64_t) y * ch / th);
        if (sy < 0) sy = 0; else if (sy >= sh) sy = sh - 1;
        for (int x = 0; x < tw; x++) {
            int sx = ox + (int) ((int64_t) x * cw / tw);
            if (sx < 0) sx = 0; else if (sx >= sw) sx = sw - 1;
            dst[(size_t) y * tw + x] = sp[(size_t) sy * sw + sx];
        }
    }
    if (g_wp_thumb_px[idx]) {
        lv_image_cache_drop(&g_wp_thumb_dsc[idx]);
        free(g_wp_thumb_px[idx]);
        g_wp_thumb_px[idx] = NULL;
    }
    g_wp_thumb_px[idx] = dst;
    memset(&g_wp_thumb_dsc[idx], 0, sizeof(g_wp_thumb_dsc[idx]));
    g_wp_thumb_dsc[idx].header.magic = LV_IMAGE_HEADER_MAGIC;
    g_wp_thumb_dsc[idx].header.cf = LV_COLOR_FORMAT_RGB565;
    g_wp_thumb_dsc[idx].header.w = (uint32_t) tw;
    g_wp_thumb_dsc[idx].header.h = (uint32_t) th;
    g_wp_thumb_dsc[idx].header.stride = (uint32_t) tw * 2;
    g_wp_thumb_dsc[idx].data_size = (uint32_t) tw * (uint32_t) th * 2;
    g_wp_thumb_dsc[idx].data = (const uint8_t *) dst;
    if (idx + 1 > g_wp_thumb_count) g_wp_thumb_count = idx + 1;
    return &g_wp_thumb_dsc[idx];
}

static const lv_image_dsc_t * wp_make_thumb_from_dsc(const lv_image_dsc_t * src, int tw, int th)
{
    if (g_wp_thumb_count >= MAX_WP_PREV_THUMBS) return NULL;
    return wp_make_thumb_at(g_wp_thumb_count, src, tw, th);
}

static const lv_image_dsc_t * wp_make_thumb_from_file_at(int idx, const char * path, int tw, int th)
{
    if (!path || !path[0] || idx < 0 || idx >= MAX_WP_PREV_THUMBS) return NULL;
    uint16_t * px = NULL;
    int pw = 0, ph = 0;
    if (!shelf_image_decode_fit(path, tw * 2, th * 2, &px, &pw, &ph) || !px) return NULL;
    lv_image_dsc_t tmp;
    memset(&tmp, 0, sizeof(tmp));
    tmp.header.w = (uint32_t) pw;
    tmp.header.h = (uint32_t) ph;
    tmp.data = (const uint8_t *) px;
    const lv_image_dsc_t * out = wp_make_thumb_at(idx, &tmp, tw, th);
    free(px);
    return out;
}

static void wp_source_display(int kind, char * out, size_t cap)
{
    const char * src = shelf_wallpaper_source(kind);
    if (src && strncmp(src, "preset:", 7) == 0) {
        const char * pid = src + 7;
        for (int i = 0; i < shelf_wallpaper_preset_count(); i++) {
            const shelf_wallpaper_preset_t * p = shelf_wallpaper_preset_at(i);
            if (p && strcmp(p->id, pid) == 0) {
                snprintf(out, cap, "%s", TR(p->name));
                return;
            }
        }
    }
    snprintf(out, cap, "%s", TR("来自图库"));
}

static void wp_refresh_selection_ui(void)
{
    if (g_page != PAGE_WALLPAPER) return;
    uint32_t on_prim = shelf_ui_dark_mode() ? 0x21005D : 0xFFFFFF;
    for (int i = 0; i < 2; i++) {
        bool act = (g_wp_apply_target == i);
        if (g_wp_seg_btn[i]) {
            lv_obj_set_style_bg_color(g_wp_seg_btn[i], lv_color_hex(act ? LIGHT_PRIMARY : LIGHT_SURFACE), 0);
            lv_obj_set_style_bg_opa(g_wp_seg_btn[i], act ? LV_OPA_COVER : LV_OPA_TRANSP, 0);
        }
        if (g_wp_seg_lbl[i]) {
            lv_obj_set_style_text_color(g_wp_seg_lbl[i], lv_color_hex(act ? on_prim : LIGHT_INK), 0);
        }
    }
    /* Highlight the preview card matching the active target (slot 0 = Home/tgt 0, slot 1 = Lock/tgt 1) */
    for (int slot = 0; slot < 2; slot++) {
        if (!g_wp_prev_card[slot]) continue;
        bool active_card = (slot == g_wp_apply_target);
        lv_obj_set_style_border_width(g_wp_prev_card[slot], active_card ? 2 : 0, 0);
        lv_obj_set_style_border_color(g_wp_prev_card[slot], lv_color_hex(LIGHT_PRIMARY), 0);
    }

    int cur_kind = (g_wp_apply_target == 0) ? SHELF_WALLPAPER_HOME : SHELF_WALLPAPER_LOCK;
    const char * cur_src = shelf_wallpaper_source(cur_kind);
    for (int i = 0; i < g_wp_preset_count_ui && i < 10; i++) {
        const shelf_wallpaper_preset_t * p = shelf_wallpaper_preset_at(i);
        if (!p) continue;
        char tag[64];
        snprintf(tag, sizeof(tag), "preset:%s", p->id);
        bool selected = (cur_src && strcmp(cur_src, tag) == 0);
        if (g_wp_preset_box[i]) {
            lv_obj_set_style_border_width(g_wp_preset_box[i], selected ? 3 : 0, 0);
            lv_obj_set_style_border_color(g_wp_preset_box[i], lv_color_hex(LIGHT_PRIMARY), 0);
        }
        if (g_wp_preset_chk[i]) {
            if (selected) lv_obj_clear_flag(g_wp_preset_chk[i], LV_OBJ_FLAG_HIDDEN);
            else lv_obj_add_flag(g_wp_preset_chk[i], LV_OBJ_FLAG_HIDDEN);
        }
        if (g_wp_preset_lbl[i]) {
            lv_obj_set_style_text_color(g_wp_preset_lbl[i],
                                        lv_color_hex(selected ? LIGHT_PRIMARY : LIGHT_INK), 0);
        }
    }
}

static void wp_hide_busy_overlay(void)
{
    if (g_wp_busy_overlay) {
        lv_obj_delete(g_wp_busy_overlay);
        g_wp_busy_overlay = NULL;
    }
}

static void wp_show_busy_overlay(void)
{
    if (!g_root || g_page != PAGE_WALLPAPER) return;
    wp_hide_busy_overlay();
    lv_obj_t * ov = ui_obj(g_root, 0, 0, 480, 800);
    lv_obj_add_flag(ov, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(ov, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_set_style_bg_color(ov, lv_color_black(), 0);
    lv_obj_set_style_bg_opa(ov, LV_OPA_40, 0);
    g_wp_busy_overlay = ov;

    lv_obj_t * card = ui_obj(ov, 116, 326, 248, 148);
    light_surface(card, LIGHT_SURFACE, 26);

    lv_obj_t * sp = lv_spinner_create(card);
    lv_spinner_set_anim_params(sp, 900, 220);
    lv_obj_set_size(sp, 44, 44);
    lv_obj_align(sp, LV_ALIGN_TOP_MID, 0, 28);
    lv_obj_set_style_arc_width(sp, 4, LV_PART_MAIN);
    lv_obj_set_style_arc_width(sp, 4, LV_PART_INDICATOR);
    lv_obj_set_style_arc_color(sp, lv_color_hex(LIGHT_SELECTED), LV_PART_MAIN);
    lv_obj_set_style_arc_color(sp, lv_color_hex(LIGHT_PRIMARY), LV_PART_INDICATOR);

    lv_obj_t * lb = lv_label_create(card);
    lv_label_set_text(lb, TR("正在应用壁纸…"));
    set_font(lb, g_font_14);
    lv_obj_set_style_text_color(lb, lv_color_hex(LIGHT_INK), 0);
    lv_obj_align(lb, LV_ALIGN_BOTTOM_MID, 0, -26);
}

static void * wp_apply_thread(void * arg)
{
    (void) arg;
    int kind;
    char pid[64];
    pthread_mutex_lock(&g_wp_async_mu);
    kind = g_wp_async.kind;
    snprintf(pid, sizeof(pid), "%s", g_wp_async.preset_id);
    pthread_mutex_unlock(&g_wp_async_mu);

    uint16_t * px = shelf_wallpaper_prepare_preset(kind, pid);

    pthread_mutex_lock(&g_wp_async_mu);
    g_wp_async.pixels = px;
    g_wp_async.done = true;
    pthread_mutex_unlock(&g_wp_async_mu);
    return NULL;
}

static void wp_apply_poll_cb(lv_timer_t * t)
{
    (void) t;
    pthread_mutex_lock(&g_wp_async_mu);
    if (!g_wp_async.done) {
        pthread_mutex_unlock(&g_wp_async_mu);
        return;
    }
    int kind = g_wp_async.kind;
    char pid[64];
    snprintf(pid, sizeof(pid), "%s", g_wp_async.preset_id);
    uint16_t * px = g_wp_async.pixels;
    g_wp_async.pixels = NULL;
    g_wp_async.done = false;
    g_wp_async.busy = false;
    pthread_mutex_unlock(&g_wp_async_mu);

    if (g_wp_apply_timer) {
        lv_timer_delete(g_wp_apply_timer);
        g_wp_apply_timer = NULL;
    }

    if (px) {
        shelf_wallpaper_commit_preset(kind, pid, px);
        if (kind == SHELF_WALLPAPER_HOME) shelf_ui_refresh_wallpaper();
        else shelf_lockscreen_refresh_wallpaper();

        if (g_page == PAGE_WALLPAPER && g_root) {
            int slot = (kind == SHELF_WALLPAPER_HOME) ? 0 : 1;
            const lv_image_dsc_t * cur = shelf_wallpaper_get(kind);
            if (g_wp_prev_img[slot]) lv_image_set_src(g_wp_prev_img[slot], NULL);
            const lv_image_dsc_t * th = wp_make_thumb_at(slot, cur, 168, 212);
            if (g_wp_prev_img[slot] && th) {
                lv_image_set_src(g_wp_prev_img[slot], th);
                lv_obj_invalidate(g_wp_prev_img[slot]);
            }
            if (g_wp_prev_src[slot]) {
                char sbuf[64];
                wp_source_display(kind, sbuf, sizeof(sbuf));
                lv_label_set_text(g_wp_prev_src[slot], sbuf);
            }
            wp_refresh_selection_ui();
        }
        wp_hide_busy_overlay();
        shelf_ui_toast(TR(kind == SHELF_WALLPAPER_HOME ? "已设为桌面壁纸" : "已设为锁屏壁纸"), 1500);
    } else {
        wp_hide_busy_overlay();
        shelf_ui_toast(TR(kind == SHELF_WALLPAPER_HOME ? "设置桌面壁纸失败" : "设置锁屏壁纸失败"), 1600);
    }
}

static void wp_target_pick_cb(lv_event_t * e)
{
    lv_event_stop_bubbling(e);
    if (g_wp_async.busy) return;
    int tgt = (int) (intptr_t) lv_event_get_user_data(e);
    if (tgt < 0 || tgt > 1 || tgt == g_wp_apply_target) return;
    g_wp_apply_target = tgt;
    wp_refresh_selection_ui();
}

static void wp_preset_pick_cb(lv_event_t * e)
{
    lv_event_stop_bubbling(e);
    if (g_wp_async.busy) return;
    int idx = (int) (intptr_t) lv_event_get_user_data(e);
    const shelf_wallpaper_preset_t * p = shelf_wallpaper_preset_at(idx);
    if (!p) return;
    int kind = (g_wp_apply_target == 0) ? SHELF_WALLPAPER_HOME : SHELF_WALLPAPER_LOCK;
    const char * cur_src = shelf_wallpaper_source(kind);
    char tag[64];
    snprintf(tag, sizeof(tag), "preset:%s", p->id);
    if (cur_src && strcmp(cur_src, tag) == 0) return;

    pthread_mutex_lock(&g_wp_async_mu);
    g_wp_async.busy = true;
    g_wp_async.done = false;
    g_wp_async.kind = kind;
    snprintf(g_wp_async.preset_id, sizeof(g_wp_async.preset_id), "%s", p->id);
    g_wp_async.pixels = NULL;
    pthread_mutex_unlock(&g_wp_async_mu);

    wp_show_busy_overlay();
    pthread_t th;
    if (pthread_create(&th, NULL, wp_apply_thread, NULL) == 0) {
        pthread_detach(th);
        if (!g_wp_apply_timer) {
            g_wp_apply_timer = lv_timer_create(wp_apply_poll_cb, 30, NULL);
        }
    } else {
        pthread_mutex_lock(&g_wp_async_mu);
        g_wp_async.busy = false;
        pthread_mutex_unlock(&g_wp_async_mu);
        wp_hide_busy_overlay();
        bool ok = shelf_wallpaper_apply_preset(kind, p->id);
        if (ok) {
            if (kind == SHELF_WALLPAPER_HOME) shelf_ui_refresh_wallpaper();
            else shelf_lockscreen_refresh_wallpaper();
            int slot = (kind == SHELF_WALLPAPER_HOME) ? 0 : 1;
            if (g_wp_prev_img[slot]) lv_image_set_src(g_wp_prev_img[slot], NULL);
            const lv_image_dsc_t * thumb = wp_make_thumb_at(slot, shelf_wallpaper_get(kind), 168, 212);
            if (g_wp_prev_img[slot] && thumb) {
                lv_image_set_src(g_wp_prev_img[slot], thumb);
                lv_obj_invalidate(g_wp_prev_img[slot]);
            }
            if (g_wp_prev_src[slot]) {
                char sbuf[64];
                wp_source_display(kind, sbuf, sizeof(sbuf));
                lv_label_set_text(g_wp_prev_src[slot], sbuf);
            }
            wp_refresh_selection_ui();
        }
        shelf_ui_toast(ok ? TR(kind == SHELF_WALLPAPER_HOME ? "已设为桌面壁纸" : "已设为锁屏壁纸")
                          : TR(kind == SHELF_WALLPAPER_HOME ? "设置桌面壁纸失败" : "设置锁屏壁纸失败"), 1600);
    }
}

static void build_wallpaper_page(void)
{
    if (g_wp_apply_target < 0 || g_wp_apply_target > 1) g_wp_apply_target = 0;
    lv_obj_t * sc = build_db_scroll_page("壁纸");

    /* Section 1: Side-by-side live Home (slot 0) & Lock (slot 1) previews */
    lv_obj_t * sec1 = lv_label_create(sc);
    lv_label_set_text(sec1, TR("当前壁纸"));
    set_font(sec1, g_font_14);
    lv_obj_set_style_text_color(sec1, lv_color_hex(LIGHT_MUTED), 0);
    lv_obj_set_pos(sec1, 28, 212);

    const int kinds[2] = { SHELF_WALLPAPER_HOME, SHELF_WALLPAPER_LOCK };
    const char * ktitles[2] = { "桌面壁纸", "锁屏壁纸" };
    for (int i = 0; i < 2; i++) {
        int cx = 22 + i * 226;
        lv_obj_t * card = ui_obj(sc, cx, 240, 210, 286);
        light_surface(card, LIGHT_SURFACE, 24);
        lv_obj_add_flag(card, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_clear_flag(card, LV_OBJ_FLAG_GESTURE_BUBBLE);
        /* Tapping Home card selects target 0 (home); tapping Lock card selects target 1 (lock) */
        lv_obj_add_event_cb(card, wp_target_pick_cb, LV_EVENT_SHORT_CLICKED,
                            (void *) (intptr_t) i);
        g_wp_prev_card[i] = card;

        lv_obj_t * prev = ui_obj(card, 21, 16, 168, 212);
        lv_obj_clear_flag(prev, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_set_style_bg_color(prev, lv_color_hex(0x161420), 0);
        lv_obj_set_style_bg_opa(prev, LV_OPA_COVER, 0);
        lv_obj_set_style_radius(prev, 18, 0);
        lv_obj_set_style_clip_corner(prev, true, 0);
        const lv_image_dsc_t * cur_dsc = shelf_wallpaper_get(kinds[i]);
        const lv_image_dsc_t * th = wp_make_thumb_at(i, cur_dsc, 168, 212);
        lv_obj_t * im = lv_image_create(prev);
        if (th) lv_image_set_src(im, th);
        lv_obj_set_pos(im, 0, 0);
        lv_obj_set_size(im, 168, 212);
        lv_obj_clear_flag(im, LV_OBJ_FLAG_CLICKABLE);
        g_wp_prev_img[i] = im;

        /* Subtle mini overlay (clock on Lock, dock dots on Home) */
        if (kinds[i] == SHELF_WALLPAPER_LOCK) {
            lv_obj_t * cl = lv_label_create(prev);
            lv_label_set_text(cl, "09:41");
            set_font(cl, g_font_24 ? g_font_24 : g_font_18);
            lv_obj_set_style_text_color(cl, lv_color_white(), 0);
            lv_obj_align(cl, LV_ALIGN_TOP_MID, 0, 28);
        } else {
            lv_obj_t * dock = ui_obj(prev, 24, 178, 120, 22);
            lv_obj_clear_flag(dock, LV_OBJ_FLAG_CLICKABLE);
            lv_obj_set_style_bg_color(dock, lv_color_white(), 0);
            lv_obj_set_style_bg_opa(dock, 52, 0);
            lv_obj_set_style_radius(dock, 11, 0);
            for (int d = 0; d < 4; d++) {
                lv_obj_t * dot = ui_obj(dock, 12 + d * 26, 5, 12, 12);
                lv_obj_clear_flag(dot, LV_OBJ_FLAG_CLICKABLE);
                lv_obj_set_style_bg_color(dot, lv_color_white(), 0);
                lv_obj_set_style_bg_opa(dot, 210, 0);
                lv_obj_set_style_radius(dot, 4, 0);
            }
        }

        lv_obj_t * tl = lv_label_create(card);
        lv_label_set_text(tl, TR(ktitles[i]));
        set_font(tl, g_font_14);
        lv_obj_set_style_text_color(tl, lv_color_hex(LIGHT_INK), 0);
        lv_obj_set_pos(tl, 20, 236);

        char sbuf[64];
        wp_source_display(kinds[i], sbuf, sizeof(sbuf));
        lv_obj_t * sl = lv_label_create(card);
        lv_label_set_text(sl, sbuf);
        set_font(sl, g_font_12);
        lv_label_set_long_mode(sl, LV_LABEL_LONG_MODE_DOTS);
        lv_obj_set_width(sl, 170);
        lv_obj_set_style_text_color(sl, lv_color_hex(LIGHT_PRIMARY), 0);
        lv_obj_set_pos(sl, 20, 258);
        g_wp_prev_src[i] = sl;
    }

    /* Section 2: 2-option Apply Target Capsule (桌面壁纸 / 锁屏壁纸) — instant O(1) toggle */
    lv_obj_t * tbar = ui_obj(sc, 22, 544, 436, 48);
    light_surface(tbar, LIGHT_SURFACE, 24);
    static const char * const tlabels[2] = { "桌面壁纸", "锁屏壁纸" };
    for (int i = 0; i < 2; i++) {
        lv_obj_t * seg = ui_obj(tbar, 6 + i * 214, 5, 210, 38);
        lv_obj_add_flag(seg, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_clear_flag(seg, LV_OBJ_FLAG_GESTURE_BUBBLE);
        lv_obj_set_style_radius(seg, 19, 0);
        lv_obj_add_event_cb(seg, wp_target_pick_cb, LV_EVENT_SHORT_CLICKED, (void *) (intptr_t) i);
        g_wp_seg_btn[i] = seg;
        lv_obj_t * lb = lv_label_create(seg);
        lv_label_set_text(lb, TR(tlabels[i]));
        set_font(lb, g_font_14);
        lv_obj_center(lb);
        g_wp_seg_lbl[i] = lb;
    }

    /* Section 3: Built-in Preset Wallpaper Grid (3 columns; decoded once into slots 2..N+1) */
    lv_obj_t * sec2 = lv_label_create(sc);
    lv_label_set_text(sec2, TR("系统预设壁纸"));
    set_font(sec2, g_font_14);
    lv_obj_set_style_text_color(sec2, lv_color_hex(LIGHT_MUTED), 0);
    lv_obj_set_pos(sec2, 28, 610);

    int n = shelf_wallpaper_preset_count();
    if (n > 10) n = 10;
    g_wp_preset_count_ui = n;
    int grid_y = 638;
    uint32_t on_prim = shelf_ui_dark_mode() ? 0x21005D : 0xFFFFFF;
    for (int i = 0; i < n; i++) {
        const shelf_wallpaper_preset_t * p = shelf_wallpaper_preset_at(i);
        if (!p) continue;
        int col = i % 3;
        int row = i / 3;
        int px = 22 + col * 150;
        int py = grid_y + row * 224;

        lv_obj_t * item = ui_obj(sc, px, py, 136, 212);
        lv_obj_add_flag(item, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_clear_flag(item, LV_OBJ_FLAG_GESTURE_BUBBLE);
        lv_obj_add_event_cb(item, wp_preset_pick_cb, LV_EVENT_SHORT_CLICKED, (void *) (intptr_t) i);

        lv_obj_t * box = ui_obj(item, 0, 0, 136, 178);
        lv_obj_clear_flag(box, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_set_style_bg_color(box, lv_color_hex(LIGHT_SURFACE), 0);
        lv_obj_set_style_bg_opa(box, LV_OPA_COVER, 0);
        lv_obj_set_style_radius(box, 18, 0);
        lv_obj_set_style_clip_corner(box, true, 0);
        g_wp_preset_box[i] = box;

        char fpath[640];
        if (shelf_wallpaper_preset_path(p->id, fpath, sizeof(fpath))) {
            const lv_image_dsc_t * th = wp_make_thumb_from_file_at(2 + i, fpath, 136, 178);
            if (th) {
                lv_obj_t * im = lv_image_create(box);
                lv_image_set_src(im, th);
                lv_obj_set_pos(im, 0, 0);
                lv_obj_set_size(im, 136, 178);
                lv_obj_clear_flag(im, LV_OBJ_FLAG_CLICKABLE);
            }
        }

        lv_obj_t * chk = ui_obj(box, 102, 10, 24, 24);
        lv_obj_clear_flag(chk, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_set_style_bg_color(chk, lv_color_hex(LIGHT_PRIMARY), 0);
        lv_obj_set_style_bg_opa(chk, LV_OPA_COVER, 0);
        lv_obj_set_style_radius(chk, 12, 0);
        lv_obj_t * ck = lv_label_create(chk);
        lv_label_set_text(ck, LV_SYMBOL_OK);
        set_font(ck, g_font_12);
        lv_obj_set_style_text_color(ck, lv_color_hex(on_prim), 0);
        lv_obj_center(ck);
        g_wp_preset_chk[i] = chk;

        lv_obj_t * nm = lv_label_create(item);
        lv_label_set_text(nm, TR(p->name));
        set_font(nm, g_font_12);
        lv_label_set_long_mode(nm, LV_LABEL_LONG_MODE_DOTS);
        lv_obj_set_style_text_align(nm, LV_TEXT_ALIGN_CENTER, 0);
        lv_obj_set_pos(nm, 0, 184);
        lv_obj_set_width(nm, 136);
        g_wp_preset_lbl[i] = nm;
    }

    wp_refresh_selection_ui();
    if (g_wp_async.busy) wp_show_busy_overlay();

    int rows = (n + 2) / 3;
    int note_y = grid_y + rows * 224 + 8;
    lv_obj_t * tip = lv_label_create(sc);
    lv_label_set_text(tip, TR("如需将自己的照片设为壁纸，请在「图库」中全屏打开图片，点击右上角更多菜单进行设置。"));
    set_font(tip, g_font_12);
    lv_label_set_long_mode(tip, LV_LABEL_LONG_MODE_WRAP);
    lv_obj_set_style_text_color(tip, lv_color_hex(LIGHT_MUTED), 0);
    lv_obj_set_pos(tip, 28, note_y);
    lv_obj_set_width(tip, 424);
    ui_obj(sc, 0, note_y + 64, 1, 48);
}

static void build_personalize_page(void)
{
    lv_obj_t * sc = build_db_scroll_page("个性化");
    static const char * const clock_names[SHELF_LS_CLOCK_STYLE_COUNT] = {
        "中央经典", "中央轻盈", "中央双行", "左下极简"
    };

    /* Top Full-Width Hero Card (x=22, y=220, w=436, h=188): Live Wallpaper Entry */
    lv_obj_t * c_wp = ui_obj(sc, 22, 220, 436, 188);
    light_surface(c_wp, 0xFAF9FC, 26);
    lv_obj_add_flag(c_wp, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(c_wp, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_add_event_cb(c_wp, personalize_open_cb, LV_EVENT_SHORT_CLICKED,
                        (void *) (intptr_t) PAGE_WALLPAPER);
    for (int k = 0; k < 2; k++) {
        int kind = (k == 0) ? SHELF_WALLPAPER_LOCK : SHELF_WALLPAPER_HOME;
        lv_obj_t * mini = ui_obj(c_wp, 18 + k * 102, 16, 92, 156);
        lv_obj_clear_flag(mini, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_set_style_bg_color(mini, lv_color_hex(0x181524), 0);
        lv_obj_set_style_bg_opa(mini, LV_OPA_COVER, 0);
        lv_obj_set_style_radius(mini, 16, 0);
        lv_obj_set_style_clip_corner(mini, true, 0);
        const lv_image_dsc_t * th = wp_make_thumb_from_dsc(shelf_wallpaper_get(kind), 92, 156);
        if (th) {
            lv_obj_t * im = lv_image_create(mini);
            lv_image_set_src(im, th);
            lv_obj_set_pos(im, 0, 0);
            lv_obj_set_size(im, 92, 156);
            lv_obj_clear_flag(im, LV_OBJ_FLAG_CLICKABLE);
        }
    }
    lv_obj_t * wpt = lv_label_create(c_wp);
    lv_label_set_text(wpt, TR("壁纸"));
    set_font(wpt, g_font_24 ? g_font_24 : g_font_18);
    lv_obj_set_style_text_color(wpt, lv_color_hex(LIGHT_INK), 0);
    lv_obj_set_pos(wpt, 234, 52);
    char wps_buf[64];
    wp_source_display(SHELF_WALLPAPER_HOME, wps_buf, sizeof(wps_buf));
    lv_obj_t * wps = lv_label_create(c_wp);
    lv_label_set_text(wps, wps_buf);
    set_font(wps, g_font_14 ? g_font_14 : g_font_12);
    lv_label_set_long_mode(wps, LV_LABEL_LONG_MODE_DOTS);
    lv_obj_set_width(wps, 150);
    lv_obj_set_style_text_color(wps, lv_color_hex(LIGHT_PRIMARY), 0);
    lv_obj_set_pos(wps, 234, 92);
    lv_obj_t * wp_ch = shelf_icon_create(c_wp, "chevron_right", 396, 82, 24);
    lv_obj_set_style_image_recolor(wp_ch, lv_color_hex(LIGHT_MUTED), 0);
    lv_obj_set_style_image_recolor_opa(wp_ch, LV_OPA_COVER, 0);

    const int y0 = 424;

    /* Left Column (x=22, w=210): Lockscreen (tall) + Control Center Style */
    lv_obj_t * c_lock = ui_obj(sc, 22, y0, 210, 272);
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
        lv_label_set_text_fmt(mpt, "♪ %s", TR("正在播放"));
        set_font(mpt, g_font_12);
        lv_obj_set_style_text_color(mpt, lv_color_white(), 0);
        lv_obj_center(mpt);
    }

    lv_obj_t * ltitle = lv_label_create(c_lock);
    lv_label_set_text(ltitle, TR("锁屏"));
    set_font(ltitle, g_font_24 ? g_font_24 : g_font_18);
    lv_obj_set_style_text_color(ltitle, lv_color_hex(LIGHT_INK), 0);
    lv_obj_set_pos(ltitle, 18, 206);
    lv_obj_t * lsub = lv_label_create(c_lock);
    lv_label_set_text(lsub, shelf_lockscreen_master_get() ? TR(clock_names[cstyle % 4]) : TR("已关闭"));
    set_font(lsub, g_font_12);
    lv_obj_set_style_text_color(lsub, lv_color_hex(LIGHT_PRIMARY), 0);
    lv_obj_set_pos(lsub, 18, 240);

    /* Right Top (x=248, w=210, h=222): Icon Pack live rectangular preview card */
    lv_obj_t * c_ip = ui_obj(sc, 248, y0, 210, 222);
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
    lv_label_set_text(ipt, TR("图标包"));
    set_font(ipt, g_font_24 ? g_font_24 : g_font_18);
    lv_obj_set_style_text_color(ipt, lv_color_hex(LIGHT_INK), 0);
    lv_obj_set_pos(ipt, 18, 156);
    lv_obj_t * ips = lv_label_create(c_ip);
    lv_label_set_text(ips, cur_pack[0] ? cur_pack : "默认");
    set_font(ips, g_font_12);
    lv_obj_set_style_text_color(ips, lv_color_hex(LIGHT_PRIMARY), 0);
    lv_obj_set_pos(ips, 18, 190);

    /* Right Bottom (x=248, y=y0+238, w=210, h=244): Now Playing (WPS) live preview card */
    lv_obj_t * c_wps = ui_obj(sc, 248, y0 + 238, 210, 244);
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
    lv_label_set_text(wt, TR("正在播放界面"));
    set_font(wt, g_font_18 ? g_font_18 : g_font_14);
    lv_label_set_long_mode(wt, LV_LABEL_LONG_MODE_DOTS);
    lv_obj_set_size(wt, 174, 26);
    lv_obj_set_style_text_color(wt, lv_color_hex(LIGHT_INK), 0);
    lv_obj_set_pos(wt, 18, 180);
    lv_obj_t * ws = lv_label_create(c_wps);
    lv_label_set_text(ws, (xtitle && xtitle[0]) ? xtitle : ((xsel && xsel[0]) ? TR("Compas 主题") : TR("AriaOS 默认")));
    set_font(ws, g_font_12);
    lv_label_set_long_mode(ws, LV_LABEL_LONG_MODE_DOTS);
    lv_obj_set_width(ws, 174);
    lv_obj_set_style_text_color(ws, lv_color_hex(LIGHT_PRIMARY), 0);
    lv_obj_set_pos(ws, 18, 212);

    /* Left Bottom (x=22, y=y0+288, w=210, h=194): Control Center Style live card */
    lv_obj_t * c_cc = ui_obj(sc, 22, y0 + 288, 210, 194);
    light_surface(c_cc, 0xFAF9FC, 26);
    lv_obj_add_flag(c_cc, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(c_cc, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_add_event_cb(c_cc, personalize_open_cb, LV_EVENT_SHORT_CLICKED,
                        (void *) (intptr_t) PAGE_CC_STYLE);

    lv_obj_t * cc_prev = ui_obj(c_cc, 16, 16, 178, 96);
    lv_obj_clear_flag(cc_prev, LV_OBJ_FLAG_CLICKABLE);
    light_surface(cc_prev, LIGHT_SURFACE, 20);
    lv_obj_t * ct1 = ui_obj(cc_prev, 14, 14, 70, 26);
    lv_obj_clear_flag(ct1, LV_OBJ_FLAG_CLICKABLE);
    light_surface(ct1, LIGHT_PRIMARY, 12);
    lv_obj_t * ct2 = ui_obj(cc_prev, 94, 14, 70, 26);
    lv_obj_clear_flag(ct2, LV_OBJ_FLAG_CLICKABLE);
    light_surface(ct2, LIGHT_SELECTED, 12);
    lv_obj_t * cbr = ui_obj(cc_prev, 14, 52, 150, 16);
    lv_obj_clear_flag(cbr, LV_OBJ_FLAG_CLICKABLE);
    light_surface(cbr, 0xE6E0F0, 8);
    lv_obj_t * cbrf = ui_obj(cbr, 0, 0, 96, 16);
    lv_obj_clear_flag(cbrf, LV_OBJ_FLAG_CLICKABLE);
    light_surface(cbrf, LIGHT_PRIMARY, 8);
    lv_obj_t * cdot = ui_obj(cc_prev, 68, 76, 42, 6);
    lv_obj_clear_flag(cdot, LV_OBJ_FLAG_CLICKABLE);
    light_surface(cdot, 0xCFC7DD, 3);

    lv_obj_t * cc_t = lv_label_create(c_cc);
    lv_label_set_text(cc_t, TR("控制中心样式"));
    set_font(cc_t, g_font_18 ? g_font_18 : g_font_14);
    lv_obj_set_style_text_color(cc_t, lv_color_hex(LIGHT_INK), 0);
    lv_obj_set_pos(cc_t, 18, 126);
    lv_obj_t * cc_s = lv_label_create(c_cc);
    lv_label_set_text(cc_s, TR(shelf_ui_cc_style() == SHELF_CC_STYLE_SPLIT ? "分离式" : "合并式"));
    set_font(cc_s, g_font_12);
    lv_obj_set_style_text_color(cc_s, lv_color_hex(LIGHT_PRIMARY), 0);
    lv_obj_set_pos(cc_s, 18, 158);

    /* Full-width bottom waterfall card (x=22, y=y0+498, w=436, h=154): Lyrics settings */
    lv_obj_t * c_lyr = ui_obj(sc, 22, y0 + 498, 436, 154);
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

    const char * lp_l1_orig = "This time we have may only be temporary";
    const char * lp_l2_orig = "But on the contrary are these feelings that I harbour for you";
    const char * lp_l2_trans = "但我心中对你怀有的情感却截然相反";
    const char * lp_lang = shelf_i18n_lang();
    if (lp_lang && strcmp(lp_lang, "zh-TW") == 0) {
        lp_l2_trans = "但我心中對你懷有的情感卻截然相反";
    } else if (lp_lang && strncmp(lp_lang, "en", 2) == 0) {
        lp_l1_orig = "我们共度的时光或许只是短暂的";
        lp_l2_orig = "但我心中对你怀有的情感却截然相反";
        lp_l2_trans = "But on the contrary are these feelings that I harbour for you";
    } else if (lp_lang && strncmp(lp_lang, "ja", 2) == 0) {
        lp_l2_trans = "けれど君へ抱くこの想いはそれとは正反対だ";
    } else if (lp_lang && strncmp(lp_lang, "ko", 2) == 0) {
        lp_l2_trans = "하지만 너를 향한 내 마음은 그와 정반대야";
    } else if (lp_lang && strncmp(lp_lang, "fr", 2) == 0) {
        lp_l2_trans = "Mais au contraire, ces sentiments que j'éprouve pour toi";
    } else if (lp_lang && strncmp(lp_lang, "de", 2) == 0) {
        lp_l2_trans = "Doch im Gegenteil dazu sind diese Gefühle für dich";
    } else if (lp_lang && strncmp(lp_lang, "ru", 2) == 0) {
        lp_l2_trans = "Но напротив — чувства, что я храню к тебе";
    }

    lv_obj_t * lp_dim = lv_label_create(lyr_prev);
    lv_label_set_text(lp_dim, lp_l1_orig);
    set_font(lp_dim, g_font_12);
    lv_label_set_long_mode(lp_dim, LV_LABEL_LONG_MODE_DOTS);
    lv_obj_set_width(lp_dim, 194);
    lv_obj_set_style_text_color(lp_dim, lv_color_white(), 0);
    lv_obj_set_style_text_opa(lp_dim, 115, 0);
    lv_obj_set_pos(lp_dim, 14, 16);

    lv_obj_t * lp_act = lv_label_create(lyr_prev);
    lv_label_set_text(lp_act, shelf_ui_lyrics_sys_lang_first()
                      ? lp_l2_trans : lp_l2_orig);
    set_font(lp_act, g_font_18 ? g_font_18 : g_font_14);
    lv_label_set_long_mode(lp_act, LV_LABEL_LONG_MODE_DOTS);
    lv_obj_set_size(lp_act, 194, 24);
    lv_obj_set_style_text_color(lp_act, lv_color_white(), 0);
    lv_obj_set_pos(lp_act, 14, 46);

    if (shelf_ui_lyrics_split_trans()) {
        lv_obj_t * lp_sub = lv_label_create(lyr_prev);
        lv_label_set_text(lp_sub, shelf_ui_lyrics_sys_lang_first()
                          ? lp_l2_orig : lp_l2_trans);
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
    lv_label_set_text(lyr_t, TR("歌词"));
    set_font(lyr_t, g_font_24 ? g_font_24 : g_font_18);
    lv_obj_set_style_text_color(lyr_t, lv_color_hex(LIGHT_INK), 0);
    lv_obj_set_pos(lyr_t, 254, 42);

    char lyr_sum[64];
    snprintf(lyr_sum, sizeof(lyr_sum), "%s · %s",
             TR(lyr_sz_names[lsz]),
             TR(shelf_ui_lyrics_split_trans()
                 ? (shelf_ui_lyrics_smart_split() ? "智能分行" : "翻译分行")
                 : "合并显示"));
    lv_obj_t * lyr_s = lv_label_create(c_lyr);
    lv_label_set_text(lyr_s, lyr_sum);
    set_font(lyr_s, g_font_14 ? g_font_14 : g_font_12);
    lv_obj_set_style_text_color(lyr_s, lv_color_hex(LIGHT_PRIMARY), 0);
    lv_obj_set_pos(lyr_s, 254, 82);

    lv_obj_t * lyr_ch = shelf_icon_create(c_lyr, "chevron_right", 396, 65, 24);
    lv_obj_set_style_image_recolor(lyr_ch, lv_color_hex(LIGHT_MUTED), 0);
    lv_obj_set_style_image_recolor_opa(lyr_ch, LV_OPA_COVER, 0);

    /* Full-width "More" entry: desktop blur + hide app names (no leading icon). */
    lv_obj_t * c_more = ui_obj(sc, 22, y0 + 668, 436, 108);
    light_surface(c_more, 0xFAF9FC, 26);
    lv_obj_add_flag(c_more, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(c_more, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_add_event_cb(c_more, personalize_open_cb, LV_EVENT_SHORT_CLICKED,
                        (void *) (intptr_t) PAGE_PERSONALIZE_MORE);
    lv_obj_t * m_t = lv_label_create(c_more);
    lv_label_set_text(m_t, TR("更多"));
    set_font(m_t, g_font_24 ? g_font_24 : g_font_18);
    lv_obj_set_style_text_color(m_t, lv_color_hex(LIGHT_INK), 0);
    lv_obj_set_pos(m_t, 24, 24);
    lv_obj_t * m_s = lv_label_create(c_more);
    lv_label_set_text(m_s, TR("桌面模糊 / 隐藏应用名称"));
    set_font(m_s, g_font_14 ? g_font_14 : g_font_12);
    lv_obj_set_style_text_color(m_s, lv_color_hex(LIGHT_PRIMARY), 0);
    lv_obj_set_pos(m_s, 24, 62);
    lv_obj_t * m_ch = shelf_icon_create(c_more, "chevron_right", 396, 42, 24);
    lv_obj_set_style_image_recolor(m_ch, lv_color_hex(LIGHT_MUTED), 0);
    lv_obj_set_style_image_recolor_opa(m_ch, LV_OPA_COVER, 0);

    ui_obj(sc, 0, y0 + 800, 1, 48);
}

static void cc_style_pick_cb(lv_event_t * e)
{
    lv_event_stop_bubbling(e);
    int style = (int) (intptr_t) lv_event_get_user_data(e);
    if (shelf_ui_cc_style() == style) return;
    shelf_ui_set_cc_style(style);
    g_force_rebuild = true;
    request_page(PAGE_CC_STYLE);
}

static void build_cc_style_card(lv_obj_t * parent, int x, int y, int style,
                                const char * title, const char * desc, bool selected)
{
    lv_obj_t * card = ui_obj(parent, x, y, 210, 344);
    light_surface(card, selected ? 0xF1EAFA : 0xFAF9FC, 26);
    lv_obj_set_style_border_width(card, selected ? 2 : 1, 0);
    lv_obj_set_style_border_color(card, lv_color_hex(selected ? LIGHT_PRIMARY : LIGHT_BORDER), 0);
    lv_obj_set_style_border_opa(card, LV_OPA_COVER, 0);
    lv_obj_add_flag(card, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(card, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_add_event_cb(card, cc_style_pick_cb, LV_EVENT_SHORT_CLICKED,
                        (void *) (intptr_t) style);

    /* Miniature phone frame illustration */
    lv_obj_t * phone = ui_obj(card, 27, 18, 156, 206);
    light_surface(phone, 0xEAE4F3, 20);
    lv_obj_set_style_border_width(phone, 2, 0);
    lv_obj_set_style_border_color(phone, lv_color_hex(0xD3C9E2), 0);
    lv_obj_set_style_border_opa(phone, LV_OPA_COVER, 0);
    lv_obj_clear_flag(phone, LV_OBJ_FLAG_CLICKABLE);

    if (style == SHELF_CC_STYLE_MERGED) {
        /* 2x2 quick tiles + brightness + notification card */
        for (int r = 0; r < 2; r++) {
            for (int c = 0; c < 2; c++) {
                lv_obj_t * tl = ui_obj(phone, 12 + c * 68, 16 + r * 30, 62, 22);
                light_surface(tl, (r == 0 && c == 0) ? LIGHT_PRIMARY : 0xD6CEE4, 11);
                lv_obj_clear_flag(tl, LV_OBJ_FLAG_CLICKABLE);
            }
        }
        lv_obj_t * br = ui_obj(phone, 12, 82, 132, 16);
        light_surface(br, 0xD6CEE4, 8);
        lv_obj_t * brf = ui_obj(br, 0, 0, 86, 16);
        light_surface(brf, LIGHT_PRIMARY, 8);
        lv_obj_clear_flag(br, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_clear_flag(brf, LV_OBJ_FLAG_CLICKABLE);

        lv_obj_t * nf = ui_obj(phone, 12, 110, 132, 80);
        light_surface(nf, 0xFFFFFF, 14);
        lv_obj_clear_flag(nf, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_t * n1 = ui_obj(nf, 12, 16, 56, 8);
        light_surface(n1, 0xD6CEE4, 4);
        lv_obj_t * n2 = ui_obj(nf, 12, 34, 100, 8);
        light_surface(n2, 0xE7E1F0, 4);
        lv_obj_t * n3 = ui_obj(nf, 12, 50, 84, 8);
        light_surface(n3, 0xE7E1F0, 4);
    } else {
        /* Split top pull bar: Left Notifications | Right Control Center */
        lv_obj_t * lp = ui_obj(phone, 12, 12, 60, 4);
        light_surface(lp, 0xB8AEC9, 2);
        lv_obj_t * rp = ui_obj(phone, 84, 12, 60, 4);
        light_surface(rp, LIGHT_PRIMARY, 2);

        for (int r = 0; r < 4; r++) {
            for (int c = 0; c < 2; c++) {
                lv_obj_t * tl = ui_obj(phone, 12 + c * 68, 26 + r * 30, 62, 22);
                bool hi = (r == 0 && c == 0) || (r == 1 && c == 1);
                light_surface(tl, hi ? LIGHT_PRIMARY : 0xD6CEE4, 11);
                lv_obj_clear_flag(tl, LV_OBJ_FLAG_CLICKABLE);
            }
        }
        lv_obj_t * br = ui_obj(phone, 12, 168, 132, 18);
        light_surface(br, 0xD6CEE4, 9);
        lv_obj_t * brf = ui_obj(br, 0, 0, 92, 18);
        light_surface(brf, LIGHT_PRIMARY, 9);
        lv_obj_clear_flag(br, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_clear_flag(brf, LV_OBJ_FLAG_CLICKABLE);
    }

    lv_obj_t * tl = lv_label_create(card);
    lv_label_set_text(tl, title);
    set_font(tl, g_font_24 ? g_font_24 : g_font_18);
    lv_obj_set_style_text_color(tl, lv_color_hex(selected ? LIGHT_PRIMARY : LIGHT_INK), 0);
    lv_obj_set_pos(tl, 18, 240);

    if (selected) {
        lv_obj_t * tag = ui_obj(card, 146, 244, 48, 22);
        light_surface(tag, LIGHT_PRIMARY, 11);
        lv_obj_clear_flag(tag, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_t * tagl = lv_label_create(tag);
        lv_label_set_text(tagl, TR("当前"));
        set_font(tagl, g_font_12);
        lv_obj_set_style_text_color(tagl, lv_color_white(), 0);
        lv_obj_center(tagl);
    }

    lv_obj_t * dl = lv_label_create(card);
    lv_label_set_text(dl, TR(desc));
    set_font(dl, g_font_12);
    lv_label_set_long_mode(dl, LV_LABEL_LONG_MODE_WRAP);
    lv_obj_set_width(dl, 174);
    lv_obj_set_style_text_color(dl, lv_color_hex(LIGHT_MUTED), 0);
    lv_obj_set_pos(dl, 18, 276);
}

static void build_cc_style_page(void)
{
    lv_obj_t * sc = build_db_scroll_page("控制中心样式");
    int cur = shelf_ui_cc_style();
    build_cc_style_card(sc, 22, 224, SHELF_CC_STYLE_MERGED, "合并式",
                        "控制块与通知同页显示，继续下拉展开全屏控制中心",
                        cur == SHELF_CC_STYLE_MERGED);
    build_cc_style_card(sc, 248, 224, SHELF_CC_STYLE_SPLIT, "分离式",
                        "屏幕左侧下拉进入通知，右侧下拉直达全屏控制中心",
                        cur == SHELF_CC_STYLE_SPLIT);
    ui_obj(sc, 0, 592, 1, 48);
}

static void more_refresh_ui(bool animate)
{
    if (!g_desktop_opa_track) return;
    g_more_ui_updating = true;
    bool opa = shelf_ui_desktop_opa_enabled();
    int blur = shelf_ui_desktop_blur();
    bool hide_lbls = shelf_ui_hide_app_labels();
    m3_switch_set(g_desktop_opa_track, g_desktop_opa_knob, opa);
    m3_switch_set(g_hide_labels_track, g_hide_labels_knob, hide_lbls);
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
    int v = (int) lv_slider_get_value(g_desktop_blur_slider);
    if (v < 0) v = 0;
    if (v > 100) v = 100;
    if (g_desktop_blur_value) {
        char buf[16];
        snprintf(buf, sizeof(buf), "%d%%", v);
        lv_label_set_text(g_desktop_blur_value, buf);
    }
    if (code == LV_EVENT_RELEASED) {
        shelf_ui_set_desktop_blur(v);
        shelf_ui_refresh_wallpaper();
    }
}

static void more_hide_labels_toggle_cb(lv_event_t * e)
{
    (void) e;
    if (g_more_ui_updating) return;
    shelf_ui_set_hide_app_labels(!shelf_ui_hide_app_labels());
    more_refresh_ui(true);
    shelf_ui_refresh_app_labels();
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
    lv_label_set_text(t_title, TR("桌面添加不透明效果"));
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
    lv_label_set_text(note, TR("开启后对桌面背景做高斯模糊，让桌面图标和小组件更清晰。"));
    set_font(note, g_font_12);
    lv_label_set_long_mode(note, LV_LABEL_LONG_MODE_WRAP);
    lv_obj_set_width(note, 424);
    lv_obj_set_style_pad_left(note, 6, 0);
    lv_obj_set_style_text_color(note, lv_color_hex(LIGHT_MUTED), 0);

    volume_section_build(col, "图标");
    lv_obj_t * lbl_card = lv_obj_create(col);
    lv_obj_remove_style_all(lbl_card);
    lv_obj_set_size(lbl_card, 436, 74);
    light_surface(lbl_card, 0xFAF9FC, 24);
    lv_obj_add_flag(lbl_card, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(lbl_card, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_add_event_cb(lbl_card, more_hide_labels_toggle_cb, LV_EVENT_SHORT_CLICKED, NULL);
    lv_obj_t * i_title = lv_label_create(lbl_card);
    lv_label_set_text(i_title, TR("隐藏应用名称"));
    set_font(i_title, g_font_24 ? g_font_24 : g_font_18);
    lv_obj_set_style_text_color(i_title, lv_color_hex(LIGHT_INK), 0);
    lv_obj_set_pos(i_title, 22, 21);
    m3_switch_create(lbl_card, 362, 21, &g_hide_labels_track, &g_hide_labels_knob);

    lv_obj_t * inote = lv_label_create(col);
    lv_label_set_text(inote, TR("开启后隐藏桌面图标下方的应用名称，呈现更简洁的桌面视觉。"));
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
    if (count > 40) count = 40;
    for (int i = 0; i < count; i++) {
        if (g_region_rows[i]) {
            lv_obj_set_style_bg_color(g_region_rows[i],
                lv_color_hex(i == cur ? LIGHT_SELECTED : LIGHT_CARD), 0);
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
        char off[48], msg[160];
        shelf_region_format_offset(r, off, sizeof(off));
        snprintf(msg, sizeof(msg), TR("已切换到 %s · %s"), TR(r->label), off);
        shelf_ui_toast(msg, 1800);
    } else {
        shelf_ui_toast(TR("切换时区失败"), 1800);
    }
}

static bool shelf_lang_uses_cjk_date(void)
{
    const char * lc = shelf_i18n_lang();
    return lc && (strncmp(lc, "zh", 2) == 0 || strcmp(lc, "ja") == 0);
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
        char off[48] = "UTC+8";
        if (r) shelf_region_format_offset(r, off, sizeof(off));
        if (tm.tm_year + 1900 < 2020) {
            snprintf(dbuf, sizeof(dbuf), "%s  %s", TR("等待校准时间"), off);
        } else if (shelf_lang_uses_cjk_date()) {
            snprintf(dbuf, sizeof(dbuf), "%04d年%d月%d日 %s  %s",
                     tm.tm_year + 1900, tm.tm_mon + 1, tm.tm_mday,
                     TR(wdays[tm.tm_wday % 7]), off);
        } else {
            snprintf(dbuf, sizeof(dbuf), "%04d-%02d-%02d %s  %s",
                     tm.tm_year + 1900, tm.tm_mon + 1, tm.tm_mday,
                     TR(wdays[tm.tm_wday % 7]), off);
        }
        lv_label_set_text(g_time_hero_date, dbuf);
    }

    shelf_ntp_state_t ns;
    shelf_time_get_ntp_state(&ns);
    m3_switch_set(g_ntp_auto_track, g_ntp_auto_knob, ns.auto_enabled);
    if (g_ntp_sync_panel)
        m3_expand_animate(g_ntp_sync_panel, ns.auto_enabled, 82, animate);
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
        shelf_ui_toast(ns.synced_ok ? TR("网络校时成功") : TR("网络校时失败，请检查 WLAN"), 1800);
    }
    g_ntp_was_syncing = ns.syncing;

    if (g_time_manual_sub) {
        char mbuf[96];
        if (tm.tm_year + 1900 < 2020)
            snprintf(mbuf, sizeof(mbuf), "%s", TR("点击手动设定系统日期与时间"));
        else
            snprintf(mbuf, sizeof(mbuf), "%s %04d-%02d-%02d %02d:%02d",
                     TR("当前"),
                     tm.tm_year + 1900, tm.tm_mon + 1, tm.tm_mday, tm.tm_hour, tm.tm_min);
        lv_label_set_text(g_time_manual_sub, mbuf);
    }
    if (g_time_zone_sub && r) {
        char off[48], zbuf[160];
        shelf_region_format_offset(r, off, sizeof(off));
        snprintf(zbuf, sizeof(zbuf), "%s  %s", TR(r->label), off);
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
    light_surface(hero, LIGHT_SURFACE, 28);
    lv_obj_set_style_border_width(hero, 1, 0);
    lv_obj_set_style_border_color(hero, lv_color_hex(LIGHT_BORDER), 0);

    g_time_hero_clock = lv_label_create(hero);
    set_font(g_time_hero_clock, g_font_40 ? g_font_40 : (g_font_30 ? g_font_30 : g_font_24));
    lv_obj_set_style_text_color(g_time_hero_clock, lv_color_hex(LIGHT_INK), 0);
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
    page_section_build(col, "网络自动校时");

    lv_obj_t * auto_row = lv_obj_create(col);
    lv_obj_remove_style_all(auto_row);
    lv_obj_set_size(auto_row, 436, 74);
    light_surface(auto_row, 0xFAF9FC, 24);
    lv_obj_add_flag(auto_row, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(auto_row, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_add_event_cb(auto_row, ntp_auto_toggle_cb, LV_EVENT_SHORT_CLICKED, NULL);
    lv_obj_t * at_lbl = lv_label_create(auto_row);
    lv_label_set_text(at_lbl, TR("自动网络校时"));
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
    lv_label_set_text(st_lbl, TR("立即网络校时"));
    set_font(st_lbl, g_font_24 ? g_font_24 : g_font_18);
    lv_obj_set_style_text_color(st_lbl, lv_color_hex(LIGHT_INK), 0);
    lv_obj_set_pos(st_lbl, 22, 25);

    g_ntp_btn_pill = ui_obj(g_ntp_sync_panel, 344, 24, 72, 34);
    lv_obj_clear_flag(g_ntp_btn_pill, LV_OBJ_FLAG_CLICKABLE);
    light_surface(g_ntp_btn_pill, LIGHT_SELECTED, 17);
    lv_obj_t * bp_l = lv_label_create(g_ntp_btn_pill);
    lv_label_set_text(bp_l, TR("校准"));
    set_font(bp_l, g_font_14 ? g_font_14 : g_font_12);
    lv_obj_set_style_text_color(bp_l, lv_color_hex(LIGHT_PRIMARY), 0);
    lv_obj_center(bp_l);

    g_ntp_spinner = lv_spinner_create(g_ntp_sync_panel);
    lv_spinner_set_anim_params(g_ntp_spinner, 900, 220);
    lv_obj_set_pos(g_ntp_spinner, 368, 25);
    lv_obj_set_size(g_ntp_spinner, 32, 32);
    lv_obj_set_style_arc_width(g_ntp_spinner, 4, LV_PART_MAIN);
    lv_obj_set_style_arc_width(g_ntp_spinner, 4, LV_PART_INDICATOR);
    lv_obj_set_style_arc_color(g_ntp_spinner, lv_color_hex(LIGHT_SELECTED), LV_PART_MAIN);
    lv_obj_set_style_arc_color(g_ntp_spinner, lv_color_hex(LIGHT_PRIMARY), LV_PART_INDICATOR);
    lv_obj_add_flag(g_ntp_spinner, LV_OBJ_FLAG_HIDDEN);

    lv_obj_t * ntp_note = lv_label_create(col);
    lv_label_set_text(ntp_note, TR("连接 WLAN 后自动通过 NTP 服务器校准时间，并同步写入设备硬件时钟。"));
    set_font(ntp_note, g_font_12);
    lv_label_set_long_mode(ntp_note, LV_LABEL_LONG_MODE_WRAP);
    lv_obj_set_width(ntp_note, 424);
    lv_obj_set_style_pad_left(ntp_note, 6, 0);
    lv_obj_set_style_text_color(ntp_note, lv_color_hex(LIGHT_MUTED), 0);

    /* Manual Date/Time & Timezone Sub-pages */
    page_section_build(col, "时间与时区");

    lv_obj_t * man_row = lv_obj_create(col);
    lv_obj_remove_style_all(man_row);
    lv_obj_set_size(man_row, 436, 76);
    light_surface(man_row, 0xFAF9FC, 24);
    lv_obj_add_flag(man_row, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(man_row, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_add_event_cb(man_row, open_time_manual_cb, LV_EVENT_SHORT_CLICKED, NULL);
    lv_obj_t * m_t = lv_label_create(man_row);
    lv_label_set_text(m_t, TR("手动设置日期与时间"));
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
    lv_label_set_text(z_t, TR("选择时区"));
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
        if (shelf_lang_uses_cjk_date()) {
            snprintf(pbuf, sizeof(pbuf), "%04d年%02d月%02d日  %02d:%02d",
                     g_tman_vals[0], g_tman_vals[1], g_tman_vals[2],
                     g_tman_vals[3], g_tman_vals[4]);
        } else {
            snprintf(pbuf, sizeof(pbuf), "%04d-%02d-%02d  %02d:%02d",
                     g_tman_vals[0], g_tman_vals[1], g_tman_vals[2],
                     g_tman_vals[3], g_tman_vals[4]);
        }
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
        shelf_ui_toast(TR("系统时间已保存"), 1600);
        g_nav_reverse = true;
        int prev_scroll = -1;
        int prev_page = nav_pop(&prev_scroll);
        g_restore_scroll_y = prev_scroll;
        request_page(prev_page >= 0 ? prev_page : PAGE_REGION);
    } else {
        shelf_ui_toast(TR("设置时间失败"), 1600);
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
    light_surface(prev, LIGHT_SURFACE, 24);
    g_tman_preview_lbl = lv_label_create(prev);
    set_font(g_tman_preview_lbl, g_font_24 ? g_font_24 : g_font_18);
    lv_obj_set_style_text_color(g_tman_preview_lbl, lv_color_hex(LIGHT_INK), 0);
    lv_obj_center(g_tman_preview_lbl);

    static const char * const names[5] = { "年份", "月份", "日期", "小时", "分钟" };
    for (int i = 0; i < 5; i++) {
        lv_obj_t * row = lv_obj_create(col);
        lv_obj_remove_style_all(row);
        lv_obj_set_size(row, 436, 66);
        light_surface(row, 0xFAF9FC, 22);

        lv_obj_t * nl = lv_label_create(row);
        lv_label_set_text(nl, TR(names[i]));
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
    lv_label_set_text(sl, TR("保存并应用"));
    set_font(sl, g_font_18 ? g_font_18 : g_font_14);
    lv_obj_set_style_text_color(sl, lv_color_white(), 0);
    lv_obj_center(sl);

    lv_obj_t * note = lv_label_create(col);
    lv_label_set_text(note, TR("提示：长按 + / − 可快速调整数值；保存手动时间将自动关闭网络自动校时。"));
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
    if (count > 40) count = 40;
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
        lv_label_set_text(title, TR(r->label));
        set_font(title, g_font_18 ? g_font_18 : g_font_14);
        lv_obj_set_style_text_color(title, lv_color_hex(LIGHT_INK), 0);
        lv_label_set_long_mode(title, LV_LABEL_LONG_MODE_DOTS);
        lv_obj_set_pos(title, 20, 12);
        lv_obj_set_width(title, 356);
        char off[48], sub[128];
        shelf_region_format_offset(r, off, sizeof(off));
        snprintf(sub, sizeof(sub), "%s  %s", off, r->zone);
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
    bool keep_awake = shelf_ui_lyrics_keep_awake();

    if (g_lyr_size_val_lbl) lv_label_set_text(g_lyr_size_val_lbl, TR(sz_names[sz]));
    if (g_lyr_size_slider && lv_slider_get_value(g_lyr_size_slider) != sz)
        lv_slider_set_value(g_lyr_size_slider, sz, LV_ANIM_OFF);

    m3_switch_set(g_lyr_split_track, g_lyr_split_knob, split_on);
    m3_switch_set(g_lyr_smart_track, g_lyr_smart_knob, smart_on);
    m3_switch_set(g_lyr_syslang_track, g_lyr_syslang_knob, sys_first);
    m3_switch_set(g_lyr_subsmall_track, g_lyr_subsmall_knob, sub_small);
    m3_switch_set(g_lyr_awake_track, g_lyr_awake_knob, keep_awake);

    if (g_lyr_sub_box)
        m3_expand_animate(g_lyr_sub_box, split_on, 376, animate);

    /* Live preview: A Centimetre Apart bilingual sample tailored to current system language */
    if (g_lyr_prev_act_pri) {
        const char * lang = shelf_i18n_lang();
        const char * sample_lrc =
            "[00:10.00]This time we have may only be temporary "
            "[00:10.00]我们共度的时光或许只是短暂的\n"
            "[00:15.00]But on the contrary are these feelings that I harbour for you "
            "但我心中对你怀有的情感却截然相反\n";
        if (lang && strcmp(lang, "zh-TW") == 0) {
            sample_lrc =
                "[00:10.00]This time we have may only be temporary "
                "[00:10.00]我們共度的時光或許只是短暫的\n"
                "[00:15.00]But on the contrary are these feelings that I harbour for you "
                "但我心中對你懷有的情感卻截然相反\n";
        } else if (lang && strncmp(lang, "en", 2) == 0) {
            /* English UI: Chinese translation as original, English as translation */
            sample_lrc =
                "[00:10.00]我们共度的时光或许只是短暂的 "
                "[00:10.00]This time we have may only be temporary\n"
                "[00:15.00]但我心中对你怀有的情感却截然相反 "
                "But on the contrary are these feelings that I harbour for you\n";
        } else if (lang && strncmp(lang, "ja", 2) == 0) {
            sample_lrc =
                "[00:10.00]This time we have may only be temporary "
                "[00:10.00]僕らが過ごすこの時は儚いものかもしれない\n"
                "[00:15.00]But on the contrary are these feelings that I harbour for you "
                "けれど君へ抱くこの想いはそれとは正反対だ\n";
        } else if (lang && strncmp(lang, "ko", 2) == 0) {
            sample_lrc =
                "[00:10.00]This time we have may only be temporary "
                "[00:10.00]우리가 함께하는 이 시간은 잠시뿐일지도 몰라\n"
                "[00:15.00]But on the contrary are these feelings that I harbour for you "
                "하지만 너를 향한 내 마음은 그와 정반대야\n";
        } else if (lang && strncmp(lang, "fr", 2) == 0) {
            sample_lrc =
                "[00:10.00]This time we have may only be temporary "
                "[00:10.00]Le temps que nous avons n'est peut-être qu'éphémère\n"
                "[00:15.00]But on the contrary are these feelings that I harbour for you "
                "[00:15.00]Mais au contraire, ces sentiments que j'éprouve pour toi\n";
        } else if (lang && strncmp(lang, "de", 2) == 0) {
            sample_lrc =
                "[00:10.00]This time we have may only be temporary "
                "[00:10.00]Die Zeit, die wir haben, mag nur vergänglich sein\n"
                "[00:15.00]But on the contrary are these feelings that I harbour for you "
                "[00:15.00]Doch im Gegenteil dazu sind diese Gefühle für dich\n";
        } else if (lang && strncmp(lang, "ru", 2) == 0) {
            sample_lrc =
                "[00:10.00]This time we have may only be temporary "
                "[00:10.00]Время, что у нас есть, может быть лишь мимолётным\n"
                "[00:15.00]But on the contrary are these feelings that I harbour for you "
                "Но напротив — чувства, что я храню к тебе\n";
        }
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

static void lyr_awake_toggle_cb(lv_event_t * e)
{
    lv_event_stop_bubbling(e);
    shelf_ui_set_lyrics_keep_awake(!shelf_ui_lyrics_keep_awake());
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

    /* Live Dark Gaussian-Style Lyrics Preview Card (auto-height so wrapped lyrics never clip) */
    lv_obj_t * pcard = lv_obj_create(col);
    lv_obj_remove_style_all(pcard);
    lv_obj_set_size(pcard, 436, LV_SIZE_CONTENT);
    lv_obj_set_style_min_height(pcard, 196, 0);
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
    lv_label_set_text(pbadge, TR("实时预览"));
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
    lv_label_set_text(sz_lbl, TR("歌词大小"));
    set_font(sz_lbl, g_font_24 ? g_font_24 : g_font_18);
    lv_obj_set_style_text_color(sz_lbl, lv_color_hex(LIGHT_INK), 0);
    lv_obj_set_pos(sz_lbl, 22, 16);

    g_lyr_size_val_lbl = lv_label_create(sz_card);
    lv_label_set_text(g_lyr_size_val_lbl, TR("标准"));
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
    lv_obj_set_style_bg_color(g_lyr_size_slider, lv_color_white(), LV_PART_KNOB);
    lv_obj_set_style_bg_opa(g_lyr_size_slider, LV_OPA_COVER, LV_PART_KNOB);
    lv_obj_set_style_radius(g_lyr_size_slider, 15, LV_PART_KNOB);
    lv_obj_set_style_border_width(g_lyr_size_slider, 1, LV_PART_KNOB);
    lv_obj_set_style_border_color(g_lyr_size_slider, lv_color_hex(0xB5ACC8), LV_PART_KNOB);
    lv_obj_set_style_border_opa(g_lyr_size_slider, 175, LV_PART_KNOB);
    lv_obj_clear_flag(g_lyr_size_slider, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_add_event_cb(g_lyr_size_slider, lyr_size_slider_cb, LV_EVENT_VALUE_CHANGED, NULL);

    /* Card 2: Keep screen awake while the lyrics interface is displayed */
    lv_obj_t * aw_card = lv_obj_create(col);
    lv_obj_remove_style_all(aw_card);
    lv_obj_set_size(aw_card, 436, 74);
    light_surface(aw_card, 0xFAF9FC, 24);
    lv_obj_add_flag(aw_card, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(aw_card, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_add_event_cb(aw_card, lyr_awake_toggle_cb, LV_EVENT_SHORT_CLICKED, NULL);
    lv_obj_t * aw_lbl = lv_label_create(aw_card);
    lv_label_set_text(aw_lbl, TR("歌词界面始终亮屏"));
    set_font(aw_lbl, g_font_24 ? g_font_24 : g_font_18);
    lv_label_set_long_mode(aw_lbl, LV_LABEL_LONG_MODE_SCROLL_CIRCULAR);
    lv_obj_set_width(aw_lbl, 326);
    lv_obj_set_style_text_color(aw_lbl, lv_color_hex(LIGHT_INK), 0);
    lv_obj_set_pos(aw_lbl, 22, 21);
    m3_switch_create(aw_card, 362, 21, &g_lyr_awake_track, &g_lyr_awake_knob);

    lv_obj_t * aw_note = lv_label_create(col);
    lv_label_set_text(aw_note, TR("在歌词界面中保持屏幕常亮；手动按压电源键仍可正常熄屏。"));
    set_font(aw_note, g_font_14);
    lv_label_set_long_mode(aw_note, LV_LABEL_LONG_MODE_WRAP);
    lv_obj_set_style_text_color(aw_note, lv_color_hex(LIGHT_MUTED), 0);
    lv_obj_set_style_text_opa(aw_note, 195, 0);
    lv_obj_set_width(aw_note, 424);
    lv_obj_set_style_pad_left(aw_note, 6, 0);
    lv_obj_set_style_pad_bottom(aw_note, 4, 0);

    /* Card 3: Translation Line Split Master Toggle */
    lv_obj_t * sp_card = lv_obj_create(col);
    lv_obj_remove_style_all(sp_card);
    lv_obj_set_size(sp_card, 436, 74);
    light_surface(sp_card, 0xFAF9FC, 24);
    lv_obj_add_flag(sp_card, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(sp_card, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_add_event_cb(sp_card, lyr_split_toggle_cb, LV_EVENT_SHORT_CLICKED, NULL);
    lv_obj_t * sp_lbl = lv_label_create(sp_card);
    lv_label_set_text(sp_lbl, TR("歌词翻译分行"));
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
    lv_label_set_text(sm_lbl, TR("智能分行"));
    set_font(sm_lbl, g_font_24 ? g_font_24 : g_font_18);
    lv_obj_set_style_text_color(sm_lbl, lv_color_hex(LIGHT_INK), 0);
    lv_obj_set_pos(sm_lbl, 22, 21);
    m3_switch_create(sm_card, 362, 21, &g_lyr_smart_track, &g_lyr_smart_knob);

    lv_obj_t * sm_note = lv_label_create(g_lyr_sub_box);
    lv_label_set_text(sm_note, TR("对相同时间戳包含多种语言的歌词，使用内置算法智能分行。此选项建议开启。"));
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
    lv_label_set_text(sl_lbl, TR("优先将当前系统语言作为主语言"));
    set_font(sl_lbl, g_font_24 ? g_font_24 : g_font_18);
    lv_label_set_long_mode(sl_lbl, LV_LABEL_LONG_MODE_SCROLL_CIRCULAR);
    lv_obj_set_width(sl_lbl, 326);
    lv_obj_set_style_text_color(sl_lbl, lv_color_hex(LIGHT_INK), 0);
    lv_obj_set_pos(sl_lbl, 22, 21);
    m3_switch_create(sl_card, 362, 21, &g_lyr_syslang_track, &g_lyr_syslang_knob);

    lv_obj_t * sl_note = lv_label_create(g_lyr_sub_box);
    lv_label_set_text(sl_note, TR("关闭后，将按照歌词内不同语言实际先后顺序显示。"));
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
    lv_label_set_text(ss_lbl, TR("使副语言文字大小小于主语言文字"));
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
    lv_obj_t * col = lv_obj_create(sc);
    lv_obj_remove_style_all(col);
    lv_obj_set_pos(col, 22, 220);
    lv_obj_set_size(col, 436, LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(col, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(col, 12, 0);
    lv_obj_set_style_pad_bottom(col, 64, 0);
    lv_obj_clear_flag(col, LV_OBJ_FLAG_CLICKABLE);

    int sel = 0;
    float preamp = 0.0f, untagged = 0.0f;
    g_rgain_clip_on = true;
    shelf_audio_state_t st;
    if (shelf_audio_read_state(&st)) {
        for (int i = 0; i < 3; i++)
            if (strcmp(st.rgain, g_rgain_keys[i]) == 0) sel = i;
        preamp = st.rgain_preamp;
        untagged = st.rgain_untagged;
        g_rgain_clip_on = st.rgain_clip;
    }

    volume_section_build(col, "增益模式");

    for (int i = 0; i < 3; i++) {
        lv_obj_t * row = lv_obj_create(col);
        lv_obj_remove_style_all(row);
        lv_obj_set_size(row, 436, 68);
        lv_obj_add_flag(row, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_clear_flag(row, LV_OBJ_FLAG_GESTURE_BUBBLE);
        lv_obj_set_style_bg_color(row, lv_color_hex(i == sel ? LIGHT_SELECTED : LIGHT_CARD), 0);
        lv_obj_set_style_bg_opa(row, LV_OPA_COVER, 0);
        lv_obj_set_style_radius(row, 24, 0);
        lv_obj_add_event_cb(row, rgain_cb, LV_EVENT_SHORT_CLICKED,
                            (void *) (intptr_t) i);
        g_rgain_rows[i] = row;

        lv_obj_t * title = lv_label_create(row);
        lv_label_set_text(title, TR(g_rgain_titles[i]));
        set_font(title, g_font_18 ? g_font_18 : g_font_14);
        lv_obj_set_style_text_color(title, lv_color_hex(LIGHT_INK), 0);
        lv_obj_set_pos(title, 22, 22);

        m3_radio_create(row, 392, 23, &g_rgain_radios[i], &g_rgain_dots[i]);
        m3_radio_set(g_rgain_radios[i], g_rgain_dots[i], i == sel);
    }

    /* Expandable DSP level panel (Preamp, Untagged compensation, Peak clipping guard) */
    g_rgain_adv_panel = lv_obj_create(col);
    lv_obj_remove_style_all(g_rgain_adv_panel);
    lv_obj_set_size(g_rgain_adv_panel, 436, 342);
    lv_obj_set_flex_flow(g_rgain_adv_panel, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(g_rgain_adv_panel, 12, 0);
    lv_obj_set_style_clip_corner(g_rgain_adv_panel, true, 0);
    lv_obj_clear_flag(g_rgain_adv_panel, LV_OBJ_FLAG_SCROLLABLE);

    lv_obj_t * clip_row = lv_obj_create(g_rgain_adv_panel);
    lv_obj_remove_style_all(clip_row);
    lv_obj_set_size(clip_row, 436, 74);
    light_surface(clip_row, 0xFAF9FC, 24);
    lv_obj_add_flag(clip_row, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(clip_row, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_add_event_cb(clip_row, rgain_clip_toggle_cb, LV_EVENT_SHORT_CLICKED, NULL);
    lv_obj_t * cl_t = lv_label_create(clip_row);
    lv_label_set_text(cl_t, TR("防止削波"));
    set_font(cl_t, g_font_18 ? g_font_18 : g_font_14);
    lv_obj_set_style_text_color(cl_t, lv_color_hex(LIGHT_INK), 0);
    lv_obj_set_pos(cl_t, 22, 24);
    m3_switch_create(clip_row, 362, 21, &g_rgain_clip_track, &g_rgain_clip_knob);
    m3_switch_set(g_rgain_clip_track, g_rgain_clip_knob, g_rgain_clip_on);

    lv_obj_t * pre_card = lv_obj_create(g_rgain_adv_panel);
    lv_obj_remove_style_all(pre_card);
    lv_obj_set_size(pre_card, 436, 118);
    light_surface(pre_card, 0xFAF9FC, 24);
    volume_slider_content(pre_card, "前置增益 (Preamp)",
                          &g_rgain_preamp_slider, &g_rgain_preamp_val,
                          rgain_preamp_cb);
    lv_slider_set_range(g_rgain_preamp_slider, -24, 24);
    lv_slider_set_value(g_rgain_preamp_slider, (int32_t) (preamp * 2.0f), LV_ANIM_OFF);
    lv_obj_add_event_cb(g_rgain_preamp_slider, rgain_preamp_cb, LV_EVENT_RELEASED, NULL);
    {
        char vb[24];
        snprintf(vb, sizeof(vb), "%+.1f dB", (double) preamp);
        lv_label_set_text(g_rgain_preamp_val, vb);
    }

    lv_obj_t * unt_card = lv_obj_create(g_rgain_adv_panel);
    lv_obj_remove_style_all(unt_card);
    lv_obj_set_size(unt_card, 436, 118);
    light_surface(unt_card, 0xFAF9FC, 24);
    volume_slider_content(unt_card, "无标签曲目补偿",
                          &g_rgain_untag_slider, &g_rgain_untag_val,
                          rgain_untag_cb);
    lv_slider_set_range(g_rgain_untag_slider, -24, 12);
    lv_slider_set_value(g_rgain_untag_slider, (int32_t) (untagged * 2.0f), LV_ANIM_OFF);
    lv_obj_add_event_cb(g_rgain_untag_slider, rgain_untag_cb, LV_EVENT_RELEASED, NULL);
    {
        char vb[24];
        snprintf(vb, sizeof(vb), "%+.1f dB", (double) untagged);
        lv_label_set_text(g_rgain_untag_val, vb);
    }

    m3_expand_animate(g_rgain_adv_panel, sel != 0, 342, false);

    lv_obj_t * desc = lv_label_create(col);
    lv_label_set_text(desc, TR("依据 ReplayGain 与 Opus R128 响度元数据，在 PCM 数字链路前端执行高精度浮点电平匹配，抚平不同曲目与专辑间的响度落差，同时保留原始硬件音量级。"));
    set_font(desc, g_font_12);
    lv_label_set_long_mode(desc, LV_LABEL_LONG_MODE_WRAP);
    lv_obj_set_width(desc, 424);
    lv_obj_set_style_pad_left(desc, 6, 0);
    lv_obj_set_style_text_color(desc, lv_color_hex(LIGHT_MUTED), 0);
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
        g_rgain_radios[i] = NULL;
        g_rgain_dots[i] = NULL;
    }
    for (int i = 0; i < 3; i++) {
        g_output_rows[i] = NULL;
        g_output_marks[i] = NULL;
        g_output_subs[i] = NULL;
        g_output_title_lbls[i] = NULL;
        g_output_radios[i] = NULL;
        g_output_dots[i] = NULL;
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
    un_cancel_job();
    shelf_ui_set_exit_locked(false);
    if (g_root) lv_obj_clean(g_root);
    wps_previews_free();
    g_root = NULL;
    volume_ui_reset();
    display_ui_reset();
    for (int i = 0; i < 3; i++) {
        g_rgain_rows[i] = NULL;
        g_rgain_marks[i] = NULL;
        g_rgain_radios[i] = NULL;
        g_rgain_dots[i] = NULL;
    }
    for (int i = 0; i < 3; i++) {
        g_output_rows[i] = NULL;
        g_output_marks[i] = NULL;
        g_output_subs[i] = NULL;
        g_output_title_lbls[i] = NULL;
        g_output_radios[i] = NULL;
        g_output_dots[i] = NULL;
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
    lv_label_set_text(sep_title, TR("分隔符"));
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
    lv_label_set_text(hint, TR("按分隔符拆分多位歌手标签（如 A & B、A feat. B）；例外名单见卡根 artist_exceptions.txt（默认 AC/DC）"));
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
                                      lv_color_hex(i == sel ? LIGHT_SELECTED : LIGHT_CARD), 0);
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
                lv_color_hex(i == sel ? LIGHT_SELECTED : LIGHT_CARD), 0);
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
        lv_obj_set_style_bg_color(row, lv_color_hex(i == sel ? LIGHT_SELECTED : LIGHT_CARD), 0);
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
        lv_label_set_text(mark, TR("已选"));
        set_font(mark, g_font_12);
        lv_obj_set_style_text_color(mark, lv_color_hex(LIGHT_PRIMARY), 0);
        lv_obj_set_style_text_opa(mark, i == sel ? LV_OPA_COVER : LV_OPA_TRANSP, 0);
        lv_obj_set_pos(mark, 382, 32);
        g_style_marks[i] = mark;
    }

    lv_obj_t * desc = lv_label_create(sc);
    lv_label_set_text(desc, TR("修改后重新进入音乐应用生效"));
    set_font(desc, g_font_14);
    lv_obj_set_style_text_color(desc, lv_color_hex(LIGHT_MUTED), 0);
    lv_obj_set_pos(desc, 28, 514);

    lv_obj_t * wpsrow = ui_obj(sc, 22, 554, 436, 82);
    lv_obj_add_flag(wpsrow, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(wpsrow, LV_OBJ_FLAG_GESTURE_BUBBLE);
    light_surface(wpsrow, 0xFAF9FC, 24);
    lv_obj_add_event_cb(wpsrow, music_ui_wps_open_cb, LV_EVENT_SHORT_CLICKED, NULL);
    lv_obj_t * wt = lv_label_create(wpsrow);
    lv_label_set_text(wt, TR("正在播放界面 (WPS)"));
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
        lv_obj_set_style_bg_color(row, lv_color_hex(LIGHT_CARD), 0);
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
        lv_label_set_text(pm, TR("已选"));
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
                                  lv_color_hex(builtin_on ? LIGHT_SELECTED : LIGHT_CARD), 0);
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
                                      lv_color_hex(on ? LIGHT_SELECTED : LIGHT_CARD), 0);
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
    lv_label_set_text(sec_builtin, TR("内置主题"));
    set_font(sec_builtin, g_font_24 ? g_font_24 : g_font_18);
    lv_obj_set_style_text_color(sec_builtin, lv_color_hex(LIGHT_INK), 0);
    lv_obj_set_pos(sec_builtin, 28, 214);

    const int y_builtin = 256;
    {
        bool on = !xml_active;
        lv_obj_t * card = ui_obj(sc, 22, y_builtin, card_w, card_h);
        lv_obj_add_flag(card, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_clear_flag(card, LV_OBJ_FLAG_GESTURE_BUBBLE);
        lv_obj_set_style_bg_color(card, lv_color_hex(on ? LIGHT_SELECTED : LIGHT_CARD), 0);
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
        lv_label_set_text(bl, TR("使用中"));
        set_font(bl, g_font_12);
        lv_obj_set_style_text_color(bl, lv_color_white(), 0);
        lv_obj_center(bl);
        if (!on) lv_obj_add_flag(badge, LV_OBJ_FLAG_HIDDEN);
        g_wps_builtin_badge = badge;

        lv_obj_t * nm = lv_label_create(card);
        lv_label_set_text(nm, TR("AriaOS 默认"));
        set_font(nm, g_font_18 ? g_font_18 : g_font_14);
        lv_obj_set_style_text_color(nm, lv_color_hex(LIGHT_INK), 0);
        lv_obj_set_style_text_align(nm, LV_TEXT_ALIGN_CENTER, 0);
        lv_obj_set_pos(nm, 10, 334);
        lv_obj_set_size(nm, card_w - 20, 28);
    }

    /* Section 2: Compás Themes ("Compás 主题") */
    const int y_compas_hdr = y_builtin + card_h + 26;
    lv_obj_t * sec_compas = lv_label_create(sc);
    lv_label_set_text(sec_compas, TR("Compás 主题"));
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
        lv_obj_set_style_bg_color(card, lv_color_hex(on ? LIGHT_SELECTED : LIGHT_CARD), 0);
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
            lv_label_set_text(np, TR("无预览图"));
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
        lv_label_set_text(bl, TR("使用中"));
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
        lv_label_set_text(el, TR("暂未检测到 Compás 主题"));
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
        TR("系统可通过内置的 Compás 主题解释器兼容 Compás 的 XML 主题。Compás 的主题一般存放在根目录的 Themes 文件夹，系统可自动读取。实际显示效果可能与官方效果存在差异。"));
    set_font(note, g_font_14);
    lv_label_set_long_mode(note, LV_LABEL_LONG_MODE_WRAP);
    lv_obj_set_style_text_color(note, lv_color_hex(LIGHT_MUTED), 0);
    lv_obj_set_style_text_opa(note, 195, 0);
    lv_obj_set_pos(note, 28, y_note);
    lv_obj_set_width(note, 424);

    ui_obj(sc, 0, y_note + 104, 1, 48);
}

/* ---------------- Apps & Services ("应用与服务") ---------------- */

static int find_persist_app_by_id(const char * app_id)
{
    if (!app_id || !app_id[0]) return -1;
    int n = shelf_persist_app_count();
    for (int i = 0; i < n; i++) {
        const shelf_persist_app_t * a = shelf_persist_app_get(i);
        if (a && a->app_id && strcmp(a->app_id, app_id) == 0) return i;
    }
    return -1;
}

static void appsvc_open_app_cb(lv_event_t * e)
{
    lv_event_stop_bubbling(e);
    int app_idx = (int) (intptr_t) lv_event_get_user_data(e);
    if (app_idx < 0 || app_idx >= g_app_count) return;
    snprintf(g_appsvc_app_id, sizeof(g_appsvc_app_id), "%s", g_apps[app_idx].id);
    g_persist_app_idx = find_persist_app_by_id(g_appsvc_app_id);
    nav_push(PAGE_PERSIST);
    request_page(PAGE_PERSIST_APP);
}

static void persist_open_item_cb(lv_event_t * e)
{
    lv_event_stop_bubbling(e);
    g_persist_item_idx = (int) (intptr_t) lv_event_get_user_data(e);
    g_persist_app_idx = find_persist_app_by_id(g_appsvc_app_id);
    nav_push(PAGE_PERSIST_APP);
    request_page(PAGE_PERSIST_ITEM);
}

static void appsvc_banner_toggle_cb(lv_event_t * e)
{
    lv_event_stop_bubbling(e);
    if (!g_appsvc_app_id[0]) return;
    bool next = !shelf_app_perm_banner(g_appsvc_app_id);
    shelf_app_set_perm_banner(g_appsvc_app_id, next);
    m3_switch_set(g_appsvc_banner_track, g_appsvc_banner_knob, next);
}

static void appsvc_toast_toggle_cb(lv_event_t * e)
{
    lv_event_stop_bubbling(e);
    if (!g_appsvc_app_id[0]) return;
    bool next = !shelf_app_perm_toast(g_appsvc_app_id);
    shelf_app_set_perm_toast(g_appsvc_app_id, next);
    m3_switch_set(g_appsvc_toast_track, g_appsvc_toast_knob, next);
}

static void appsvc_force_stop_cb(lv_event_t * e)
{
    lv_event_stop_bubbling(e);
    if (!g_appsvc_app_id[0]) return;
    if (shelf_ui_force_stop_app(g_appsvc_app_id)) {
        shelf_ui_toast(TR("已强行停止"), 1400);
        g_force_rebuild = true;
        request_page(PAGE_PERSIST_APP);
    }
}

static void appsvc_clear_ext_cb(lv_event_t * e)
{
    lv_event_stop_bubbling(e);
    if (!g_appsvc_app_id[0]) return;
    shelf_ext_widget_remove_app(g_appsvc_app_id);
    shelf_ext_tile_remove_app(g_appsvc_app_id);
    shelf_ui_refresh_widgets();
    shelf_ui_toast(TR("已清除扩展组件"), 1500);
    g_force_rebuild = true;
    request_page(PAGE_PERSIST_APP);
}

static void appsvc_uninst_cancel_cb(lv_event_t * e)
{
    lv_event_stop_bubbling(e);
    if (g_appsvc_confirm_modal) {
        lv_obj_delete(g_appsvc_confirm_modal);
        g_appsvc_confirm_modal = NULL;
    }
}

static void appsvc_uninst_confirm_cb(lv_event_t * e)
{
    lv_event_stop_bubbling(e);
    if (g_appsvc_confirm_modal) {
        lv_obj_delete(g_appsvc_confirm_modal);
        g_appsvc_confirm_modal = NULL;
    }
    if (!g_appsvc_app_id[0] || shelf_app_is_system(g_appsvc_app_id)) return;
    char id[33];
    snprintf(id, sizeof(id), "%s", g_appsvc_app_id);
    if (shelf_app_uninstall(id)) {
        g_appsvc_app_id[0] = '\0';
        shelf_ui_toast(TR("应用已卸载"), 1600);
        g_nav_reverse = true;
        request_page(PAGE_PERSIST);
    }
}

static void appsvc_uninstall_click_cb(lv_event_t * e)
{
    lv_event_stop_bubbling(e);
    if (!g_appsvc_app_id[0] || shelf_app_is_system(g_appsvc_app_id) || !g_root) return;
    if (g_appsvc_confirm_modal) {
        lv_obj_delete(g_appsvc_confirm_modal);
        g_appsvc_confirm_modal = NULL;
    }
    int aidx = shelf_app_find(g_appsvc_app_id);
    const char * dname = (aidx >= 0)
        ? shelf_i18n_app_name(g_apps[aidx].id, g_apps[aidx].name)
        : g_appsvc_app_id;

    g_appsvc_confirm_modal = ui_obj(g_root, 0, 0, SHELF_W, SHELF_H);
    lv_obj_add_flag(g_appsvc_confirm_modal, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_bg_color(g_appsvc_confirm_modal, lv_color_hex(0x000000), 0);
    lv_obj_set_style_bg_opa(g_appsvc_confirm_modal, 145, 0);
    lv_obj_add_event_cb(g_appsvc_confirm_modal, appsvc_uninst_cancel_cb,
                        LV_EVENT_SHORT_CLICKED, NULL);

    lv_obj_t * card = ui_obj(g_appsvc_confirm_modal, 40, 270, 400, 224);
    lv_obj_add_flag(card, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(card, LV_OBJ_FLAG_GESTURE_BUBBLE);
    light_surface(card, 0xFAF9FC, 28);

    lv_obj_t * tl = lv_label_create(card);
    char tbuf[112];
    snprintf(tbuf, sizeof(tbuf), "%s %s?", TR("卸载应用"), dname);
    lv_label_set_text(tl, tbuf);
    set_font(tl, g_font_24 ? g_font_24 : g_font_18);
    lv_label_set_long_mode(tl, LV_LABEL_LONG_MODE_DOTS);
    lv_obj_set_width(tl, 348);
    lv_obj_set_style_text_color(tl, lv_color_hex(LIGHT_INK), 0);
    lv_obj_set_pos(tl, 26, 26);

    lv_obj_t * sl = lv_label_create(card);
    lv_label_set_text(sl, TR("将移除该应用本体及其注册的小组件、控制块与通知权限。"));
    set_font(sl, g_font_14);
    lv_label_set_long_mode(sl, LV_LABEL_LONG_MODE_WRAP);
    lv_obj_set_width(sl, 348);
    lv_obj_set_style_text_color(sl, lv_color_hex(LIGHT_MUTED), 0);
    lv_obj_set_pos(sl, 26, 68);

    lv_obj_t * cbtn = ui_obj(card, 24, 150, 168, 50);
    lv_obj_add_flag(cbtn, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(cbtn, LV_OBJ_FLAG_GESTURE_BUBBLE);
    light_surface(cbtn, LIGHT_SURFACE, 25);
    lv_obj_add_event_cb(cbtn, appsvc_uninst_cancel_cb, LV_EVENT_SHORT_CLICKED, NULL);
    lv_obj_t * cl = lv_label_create(cbtn);
    lv_label_set_text(cl, TR("取消"));
    set_font(cl, g_font_14);
    lv_obj_set_style_text_color(cl, lv_color_hex(LIGHT_INK), 0);
    lv_obj_center(cl);

    lv_obj_t * obtn = ui_obj(card, 208, 150, 168, 50);
    lv_obj_add_flag(obtn, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(obtn, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_set_style_bg_color(obtn, lv_color_hex(0xD93848), 0);
    lv_obj_set_style_bg_opa(obtn, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(obtn, 25, 0);
    lv_obj_add_event_cb(obtn, appsvc_uninst_confirm_cb, LV_EVENT_SHORT_CLICKED, NULL);
    lv_obj_t * ol = lv_label_create(obtn);
    lv_label_set_text(ol, TR("确认卸载"));
    set_font(ol, g_font_14);
    lv_obj_set_style_text_color(ol, lv_color_white(), 0);
    lv_obj_center(ol);
}

static void appsvc_bind_app_icon(lv_obj_t * wrap, const shelf_app_t * app, int sz)
{
    const char * cur_pack = shelf_ui_icon_pack();
    char rel[160], full[640], src[656];
    snprintf(rel, sizeof(rel), "/icon_packs/%s/%s.png",
             cur_pack[0] ? cur_pack : "m3_tonal", app->id);
    shelf_path(full, sizeof(full), rel);
    if (access(full, R_OK) != 0 && app->icon[0] && access(app->icon, R_OK) == 0) {
        snprintf(full, sizeof(full), "%s", app->icon);
    }
    if (access(full, R_OK) != 0) {
        snprintf(rel, sizeof(rel), "/icon_packs/m3_tonal/%s.png", app->id);
        shelf_path(full, sizeof(full), rel);
    }
    if (access(full, R_OK) == 0) {
        snprintf(src, sizeof(src), "S:%s", full);
        lv_obj_t * im = lv_image_create(wrap);
        lv_image_set_src(im, src);
        lv_obj_set_pos(im, 0, 0);
        lv_obj_set_size(im, sz, sz);
        lv_image_set_inner_align(im, LV_IMAGE_ALIGN_COVER);
        lv_obj_clear_flag(im, LV_OBJ_FLAG_CLICKABLE);
    } else {
        lv_obj_t * fb = shelf_icon_create(wrap, "inventory_2", (sz - 24) / 2, (sz - 24) / 2, 24);
        lv_obj_set_style_image_recolor(fb, lv_color_hex(LIGHT_PRIMARY), 0);
        lv_obj_set_style_image_recolor_opa(fb, LV_OPA_COVER, 0);
    }
}

static void appsvc_build_app_row(lv_obj_t * blk, int row_y, int app_idx, bool is_last)
{
    const shelf_app_t * app = &g_apps[app_idx];
    lv_obj_t * row = ui_obj(blk, 0, row_y, 436, 84);
    lv_obj_add_flag(row, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(row, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_set_style_bg_color(row, lv_color_hex(LIGHT_PRIMARY), LV_PART_MAIN | LV_STATE_PRESSED);
    lv_obj_set_style_bg_opa(row, 18, LV_PART_MAIN | LV_STATE_PRESSED);
    lv_obj_add_event_cb(row, appsvc_open_app_cb, LV_EVENT_SHORT_CLICKED,
                        (void *) (intptr_t) app_idx);

    lv_obj_t * ic_wrap = ui_obj(row, 18, 18, 48, 48);
    lv_obj_clear_flag(ic_wrap, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_radius(ic_wrap, 24, 0);
    lv_obj_set_style_clip_corner(ic_wrap, true, 0);
    lv_obj_set_style_bg_color(ic_wrap, lv_color_hex(LIGHT_SURFACE), 0);
    lv_obj_set_style_bg_opa(ic_wrap, LV_OPA_COVER, 0);
    appsvc_bind_app_icon(ic_wrap, app, 48);

    lv_obj_t * t = lv_label_create(row);
    lv_label_set_text(t, shelf_i18n_app_name(app->id, app->name));
    set_font(t, g_font_24 ? g_font_24 : g_font_18);
    lv_label_set_long_mode(t, LV_LABEL_LONG_MODE_DOTS);
    lv_obj_set_width(t, 296);
    lv_obj_set_style_text_color(t, lv_color_hex(LIGHT_INK), 0);
    lv_obj_set_pos(t, 82, 16);

    lv_obj_t * s_row = lv_obj_create(row);
    lv_obj_remove_style_all(s_row);
    lv_obj_set_pos(s_row, 82, 50);
    lv_obj_set_size(s_row, 300, 22);
    lv_obj_set_flex_flow(s_row, LV_FLEX_FLOW_ROW);
    lv_obj_set_style_pad_column(s_row, 12, 0);
    lv_obj_clear_flag(s_row, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);

    bool running = shelf_ui_is_app_cached(app->id);
    if (running) {
        lv_obj_t * rl = lv_label_create(s_row);
        lv_label_set_text(rl, TR("运行中"));
        set_font(rl, g_font_14 ? g_font_14 : g_font_12);
        lv_obj_set_style_text_color(rl, lv_color_hex(LIGHT_PRIMARY), 0);
    }

    const char * kind_txt = shelf_app_is_system(app->id) ? TR("系统应用") :
        (app->type == SHELF_APP_TYPE_MINIAPP ? TR("轻应用") : TR("原生应用"));
    lv_obj_t * kl = lv_label_create(s_row);
    lv_label_set_text(kl, kind_txt);
    set_font(kl, g_font_14 ? g_font_14 : g_font_12);
    lv_obj_set_style_text_color(kl, lv_color_hex(LIGHT_MUTED), 0);
    lv_obj_set_style_text_opa(kl, running ? 165 : 210, 0);

    int pidx = find_persist_app_by_id(app->id);
    if (pidx >= 0) {
        const shelf_persist_app_t * pa = shelf_persist_app_get(pidx);
        if (pa && pa->item_count > 0) {
            char cbuf[48];
            snprintf(cbuf, sizeof(cbuf), TR("%d 项缓存"), pa->item_count);
            lv_obj_t * cl = lv_label_create(s_row);
            lv_label_set_text(cl, cbuf);
            set_font(cl, g_font_14 ? g_font_14 : g_font_12);
            lv_obj_set_style_text_color(cl, lv_color_hex(LIGHT_MUTED), 0);
            lv_obj_set_style_text_opa(cl, 160, 0);
        }
    }

    lv_obj_t * ch = shelf_icon_create(row, "chevron_right", 394, 30, 24);
    lv_obj_set_style_image_recolor(ch, lv_color_hex(LIGHT_MUTED), 0);
    lv_obj_set_style_image_recolor_opa(ch, LV_OPA_COVER, 0);

    if (!is_last) {
        lv_obj_t * sep = ui_obj(row, 82, 83, 336, 1);
        lv_obj_set_style_bg_color(sep, lv_color_hex(LIGHT_BORDER), 0);
        lv_obj_set_style_bg_opa(sep, LV_OPA_COVER, 0);
    }
}

static void persist_item_refresh(bool animate)
{
    const shelf_persist_app_t * app = shelf_persist_app_get(g_persist_app_idx);
    if (!app || g_persist_item_idx < 0 || g_persist_item_idx >= app->item_count) return;
    const shelf_persist_item_t * it = &app->items[g_persist_item_idx];

    bool on = it->get_enabled ? it->get_enabled() : true;
    if (g_persist_sw_track && g_persist_sw_knob)
        m3_switch_set(g_persist_sw_track, g_persist_sw_knob, on);
    if (g_persist_limit_panel)
        m3_expand_animate(g_persist_limit_panel, on, 118, animate);

    if (it->get_limit && g_persist_limit_val) {
        int val = it->get_limit();
        char vbuf[48];
        snprintf(vbuf, sizeof(vbuf), "%d %s", val, TR(it->limit_unit ? it->limit_unit : "条"));
        lv_label_set_text(g_persist_limit_val, vbuf);
        if (g_persist_limit_slider && lv_slider_get_value(g_persist_limit_slider) != val)
            lv_slider_set_value(g_persist_limit_slider, val, LV_ANIM_OFF);
    }

    if (it->get_stats && g_persist_stats_lbl) {
        int cnt = 0;
        uint64_t bytes = 0;
        it->get_stats(&cnt, &bytes);
        char sbuf[96];
        if (cnt <= 0 && bytes == 0) {
            snprintf(sbuf, sizeof(sbuf), "%s", TR("当前暂无缓存"));
        } else if (bytes >= 1024ull * 1024ull) {
            snprintf(sbuf, sizeof(sbuf), "%s %d %s  %.1f MB",
                     TR("已缓存"), cnt, TR(it->limit_unit ? it->limit_unit : "条"),
                     (double) bytes / (1024.0 * 1024.0));
        } else {
            snprintf(sbuf, sizeof(sbuf), "%s %d %s  %.1f KB",
                     TR("已缓存"), cnt, TR(it->limit_unit ? it->limit_unit : "条"),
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
    shelf_ui_toast(TR("缓存已清空"), 1400);
}

static void build_persist_page(void)
{
    lv_obj_t * sc = build_db_scroll_page("应用与服务");
    int third_idx[SHELF_MAX_APPS], third_n = 0;
    int sys_idx[SHELF_MAX_APPS], sys_n = 0;
    for (int i = 0; i < g_app_count; i++) {
        if (shelf_app_is_system(g_apps[i].id)) sys_idx[sys_n++] = i;
        else third_idx[third_n++] = i;
    }

    int y = 216;
    if (third_n > 0) {
        build_root_section_label(sc, y, TR("第三方应用"));
        y += 28;
        lv_obj_t * b3 = build_main_block(sc, y, third_n);
        for (int i = 0; i < third_n; i++)
            appsvc_build_app_row(b3, i * 84, third_idx[i], i + 1 == third_n);
        y += third_n * 84 + 22;
    }
    if (sys_n > 0) {
        build_root_section_label(sc, y, TR("系统应用"));
        y += 28;
        lv_obj_t * bs = build_main_block(sc, y, sys_n);
        for (int i = 0; i < sys_n; i++)
            appsvc_build_app_row(bs, i * 84, sys_idx[i], i + 1 == sys_n);
        y += sys_n * 84 + 24;
    }
    ui_obj(sc, 0, y, 1, 56);
}

static void build_persist_app_page(void)
{
    int aidx = shelf_app_find(g_appsvc_app_id);
    if (aidx < 0) {
        if (g_app_count > 0) {
            aidx = 0;
            snprintf(g_appsvc_app_id, sizeof(g_appsvc_app_id), "%s", g_apps[0].id);
        } else {
            build_persist_page();
            return;
        }
    }
    const shelf_app_t * app = &g_apps[aidx];
    bool is_sys = shelf_app_is_system(app->id);
    bool running = shelf_ui_is_app_cached(app->id);
    const char * dname = shelf_i18n_app_name(app->id, app->name);

    lv_obj_t * sc = build_db_scroll_page(dname);
    lv_obj_t * col = lv_obj_create(sc);
    lv_obj_remove_style_all(col);
    lv_obj_set_pos(col, 22, 220);
    lv_obj_set_size(col, 436, LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(col, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(col, 14, 0);
    lv_obj_set_style_pad_bottom(col, 72, 0);
    lv_obj_clear_flag(col, LV_OBJ_FLAG_CLICKABLE);

    /* 1. App header card */
    lv_obj_t * hdr = lv_obj_create(col);
    lv_obj_remove_style_all(hdr);
    lv_obj_set_size(hdr, 436, 92);
    light_surface(hdr, 0xFAF9FC, 24);
    lv_obj_clear_flag(hdr, LV_OBJ_FLAG_SCROLLABLE);

    lv_obj_t * ic_wrap = ui_obj(hdr, 18, 18, 56, 56);
    lv_obj_clear_flag(ic_wrap, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_radius(ic_wrap, 28, 0);
    lv_obj_set_style_clip_corner(ic_wrap, true, 0);
    lv_obj_set_style_bg_color(ic_wrap, lv_color_hex(LIGHT_SURFACE), 0);
    lv_obj_set_style_bg_opa(ic_wrap, LV_OPA_COVER, 0);
    appsvc_bind_app_icon(ic_wrap, app, 56);

    lv_obj_t * nm = lv_label_create(hdr);
    lv_label_set_text(nm, dname);
    set_font(nm, g_font_24 ? g_font_24 : g_font_18);
    lv_label_set_long_mode(nm, LV_LABEL_LONG_MODE_DOTS);
    lv_obj_set_width(nm, 228);
    lv_obj_set_style_text_color(nm, lv_color_hex(LIGHT_INK), 0);
    lv_obj_set_pos(nm, 88, 18);

    char kbuf[96];
    const char * kind_txt = is_sys ? TR("系统应用") :
        (app->type == SHELF_APP_TYPE_MINIAPP ? TR("轻应用") : TR("原生应用"));
    if (app->version[0]) snprintf(kbuf, sizeof(kbuf), "%s  v%s", kind_txt, app->version);
    else snprintf(kbuf, sizeof(kbuf), "%s", kind_txt);
    lv_obj_t * kl = lv_label_create(hdr);
    lv_label_set_text(kl, kbuf);
    set_font(kl, g_font_14 ? g_font_14 : g_font_12);
    lv_obj_set_style_text_color(kl, lv_color_hex(LIGHT_MUTED), 0);
    lv_obj_set_pos(kl, 88, 52);

    lv_obj_t * pill = ui_obj(hdr, 326, 30, 92, 32);
    lv_obj_clear_flag(pill, LV_OBJ_FLAG_CLICKABLE);
    light_surface(pill, running ? LIGHT_SELECTED : LIGHT_SURFACE, 16);
    lv_obj_t * pl = lv_label_create(pill);
    lv_label_set_text(pl, running ? TR("运行中") : TR("未运行"));
    set_font(pl, g_font_14 ? g_font_14 : g_font_12);
    lv_obj_set_style_text_color(pl, lv_color_hex(running ? LIGHT_PRIMARY : LIGHT_MUTED), 0);
    lv_obj_center(pl);

    /* 2. Action buttons row (Force Stop + optional Uninstall for third-party apps) */
    lv_obj_t * act = lv_obj_create(col);
    lv_obj_remove_style_all(act);
    lv_obj_set_size(act, 436, 52);
    lv_obj_clear_flag(act, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);

    int stop_w = is_sys ? 436 : 212;
    lv_obj_t * b_stop = ui_obj(act, 0, 0, stop_w, 52);
    light_surface(b_stop, running ? LIGHT_SELECTED : 0xFAF9FC, 24);
    if (running) {
        lv_obj_add_flag(b_stop, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_clear_flag(b_stop, LV_OBJ_FLAG_GESTURE_BUBBLE);
        lv_obj_set_style_opa(b_stop, 200, LV_STATE_PRESSED);
        lv_obj_add_event_cb(b_stop, appsvc_force_stop_cb, LV_EVENT_SHORT_CLICKED, NULL);
    }
    lv_obj_t * sl = lv_label_create(b_stop);
    lv_label_set_text(sl, TR("强行停止"));
    set_font(sl, g_font_18 ? g_font_18 : g_font_14);
    lv_obj_set_style_text_color(sl, lv_color_hex(running ? LIGHT_PRIMARY : LIGHT_MUTED), 0);
    if (!running) lv_obj_set_style_text_opa(sl, 140, 0);
    lv_obj_center(sl);

    if (!is_sys) {
        lv_obj_t * b_un = ui_obj(act, 224, 0, 212, 52);
        lv_obj_add_flag(b_un, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_clear_flag(b_un, LV_OBJ_FLAG_GESTURE_BUBBLE);
        lv_obj_set_style_bg_color(b_un, lv_color_hex(shelf_ui_dark_mode() ? 0x3A2130 : 0xFBE9EB), 0);
        lv_obj_set_style_bg_opa(b_un, LV_OPA_COVER, 0);
        lv_obj_set_style_radius(b_un, 24, 0);
        lv_obj_set_style_opa(b_un, 200, LV_STATE_PRESSED);
        lv_obj_add_event_cb(b_un, appsvc_uninstall_click_cb, LV_EVENT_SHORT_CLICKED, NULL);
        lv_obj_t * ul = lv_label_create(b_un);
        lv_label_set_text(ul, TR("卸载应用"));
        set_font(ul, g_font_18 ? g_font_18 : g_font_14);
        lv_obj_set_style_text_color(ul, lv_color_hex(shelf_ui_dark_mode() ? 0xFF8A94 : 0xC62828), 0);
        lv_obj_center(ul);
    }

    /* 3. Notification & Toast permissions */
    lv_obj_t * perm_hdr = lv_label_create(col);
    lv_label_set_text(perm_hdr, TR("通知与提示"));
    set_font(perm_hdr, g_font_14);
    lv_obj_set_style_text_color(perm_hdr, lv_color_hex(LIGHT_MUTED), 0);
    lv_obj_set_style_pad_left(perm_hdr, 6, 0);
    lv_obj_set_style_pad_top(perm_hdr, 4, 0);

    lv_obj_t * pblk = lv_obj_create(col);
    lv_obj_remove_style_all(pblk);
    lv_obj_set_size(pblk, 436, 152);
    light_surface(pblk, 0xFAF9FC, 24);
    lv_obj_clear_flag(pblk, LV_OBJ_FLAG_SCROLLABLE);

    lv_obj_t * r_ban = ui_obj(pblk, 0, 0, 436, 76);
    lv_obj_add_flag(r_ban, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(r_ban, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_set_style_bg_color(r_ban, lv_color_hex(LIGHT_PRIMARY), LV_PART_MAIN | LV_STATE_PRESSED);
    lv_obj_set_style_bg_opa(r_ban, 16, LV_PART_MAIN | LV_STATE_PRESSED);
    lv_obj_add_event_cb(r_ban, appsvc_banner_toggle_cb, LV_EVENT_SHORT_CLICKED, NULL);
    lv_obj_t * bt = lv_label_create(r_ban);
    lv_label_set_text(bt, TR("横幅通知"));
    set_font(bt, g_font_24 ? g_font_24 : g_font_18);
    lv_obj_set_style_text_color(bt, lv_color_hex(LIGHT_INK), 0);
    lv_obj_set_pos(bt, 22, 22);
    m3_switch_create(r_ban, 362, 22, &g_appsvc_banner_track, &g_appsvc_banner_knob);
    m3_switch_set(g_appsvc_banner_track, g_appsvc_banner_knob, shelf_app_perm_banner(app->id));

    lv_obj_t * psep = ui_obj(pblk, 22, 75, 392, 1);
    lv_obj_set_style_bg_color(psep, lv_color_hex(LIGHT_BORDER), 0);
    lv_obj_set_style_bg_opa(psep, LV_OPA_COVER, 0);

    lv_obj_t * r_tst = ui_obj(pblk, 0, 76, 436, 76);
    lv_obj_add_flag(r_tst, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(r_tst, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_set_style_bg_color(r_tst, lv_color_hex(LIGHT_PRIMARY), LV_PART_MAIN | LV_STATE_PRESSED);
    lv_obj_set_style_bg_opa(r_tst, 16, LV_PART_MAIN | LV_STATE_PRESSED);
    lv_obj_add_event_cb(r_tst, appsvc_toast_toggle_cb, LV_EVENT_SHORT_CLICKED, NULL);
    lv_obj_t * tt = lv_label_create(r_tst);
    lv_label_set_text(tt, TR("气泡提示"));
    set_font(tt, g_font_24 ? g_font_24 : g_font_18);
    lv_obj_set_style_text_color(tt, lv_color_hex(LIGHT_INK), 0);
    lv_obj_set_pos(tt, 22, 22);
    m3_switch_create(r_tst, 362, 22, &g_appsvc_toast_track, &g_appsvc_toast_knob);
    m3_switch_set(g_appsvc_toast_track, g_appsvc_toast_knob, shelf_app_perm_toast(app->id));

    /* 4. Registered third-party Desktop Widgets & Control Center Tiles */
    int w_cnt = shelf_ext_widget_count_for_app(app->id);
    int t_cnt = shelf_ext_tile_count_for_app(app->id);
    if (w_cnt > 0 || t_cnt > 0) {
        lv_obj_t * ehdr = lv_label_create(col);
        lv_label_set_text(ehdr, TR("系统扩展"));
        set_font(ehdr, g_font_14);
        lv_obj_set_style_text_color(ehdr, lv_color_hex(LIGHT_MUTED), 0);
        lv_obj_set_style_pad_left(ehdr, 6, 0);
        lv_obj_set_style_pad_top(ehdr, 4, 0);

        lv_obj_t * ecard = lv_obj_create(col);
        lv_obj_remove_style_all(ecard);
        lv_obj_set_size(ecard, 436, 78);
        light_surface(ecard, 0xFAF9FC, 24);
        lv_obj_clear_flag(ecard, LV_OBJ_FLAG_SCROLLABLE);

        lv_obj_t * et = lv_label_create(ecard);
        lv_label_set_text(et, TR("小组件与控制块"));
        set_font(et, g_font_18 ? g_font_18 : g_font_14);
        lv_obj_set_style_text_color(et, lv_color_hex(LIGHT_INK), 0);
        lv_obj_set_pos(et, 22, 14);

        char ebuf[96];
        snprintf(ebuf, sizeof(ebuf), "%s %d   %s %d",
                 TR("桌面小组件"), w_cnt, TR("控制中心块"), t_cnt);
        lv_obj_t * es = lv_label_create(ecard);
        lv_label_set_text(es, ebuf);
        set_font(es, g_font_14 ? g_font_14 : g_font_12);
        lv_obj_set_style_text_color(es, lv_color_hex(LIGHT_MUTED), 0);
        lv_obj_set_pos(es, 22, 44);

        lv_obj_t * eclr = ui_obj(ecard, 310, 20, 106, 38);
        light_surface(eclr, LIGHT_SURFACE, 19);
        lv_obj_add_flag(eclr, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_clear_flag(eclr, LV_OBJ_FLAG_GESTURE_BUBBLE);
        lv_obj_set_style_bg_color(eclr, lv_color_hex(LIGHT_SELECTED), LV_PART_MAIN | LV_STATE_PRESSED);
        lv_obj_add_event_cb(eclr, appsvc_clear_ext_cb, LV_EVENT_SHORT_CLICKED, NULL);
        lv_obj_t * ecl = lv_label_create(eclr);
        lv_label_set_text(ecl, TR("清除扩展"));
        set_font(ecl, g_font_14);
        lv_obj_set_style_text_color(ecl, lv_color_hex(LIGHT_PRIMARY), 0);
        lv_obj_center(ecl);
    }

    /* 5. Persistence & Offline Cache items for this app */
    int pidx = find_persist_app_by_id(app->id);
    g_persist_app_idx = pidx;
    const shelf_persist_app_t * pa = (pidx >= 0) ? shelf_persist_app_get(pidx) : NULL;
    if (pa && pa->item_count > 0) {
        lv_obj_t * chdr = lv_label_create(col);
        lv_label_set_text(chdr, TR("存储与缓存"));
        set_font(chdr, g_font_14);
        lv_obj_set_style_text_color(chdr, lv_color_hex(LIGHT_MUTED), 0);
        lv_obj_set_style_pad_left(chdr, 6, 0);
        lv_obj_set_style_pad_top(chdr, 4, 0);

        lv_obj_t * blk = lv_obj_create(col);
        lv_obj_remove_style_all(blk);
        lv_obj_set_size(blk, 436, pa->item_count * 84);
        light_surface(blk, 0xFAF9FC, 24);
        lv_obj_clear_flag(blk, LV_OBJ_FLAG_SCROLLABLE);

        for (int i = 0; i < pa->item_count; i++) {
            const shelf_persist_item_t * it = &pa->items[i];
            int ry = i * 84;
            lv_obj_t * row = ui_obj(blk, 0, ry, 436, 84);
            lv_obj_add_flag(row, LV_OBJ_FLAG_CLICKABLE);
            lv_obj_clear_flag(row, LV_OBJ_FLAG_GESTURE_BUBBLE);
            lv_obj_set_style_bg_color(row, lv_color_hex(LIGHT_PRIMARY), LV_PART_MAIN | LV_STATE_PRESSED);
            lv_obj_set_style_bg_opa(row, 18, LV_PART_MAIN | LV_STATE_PRESSED);
            lv_obj_add_event_cb(row, persist_open_item_cb, LV_EVENT_SHORT_CLICKED,
                                (void *) (intptr_t) i);

            lv_obj_t * t = lv_label_create(row);
            lv_label_set_text(t, TR(it->title ? it->title : it->id));
            set_font(t, g_font_24 ? g_font_24 : g_font_18);
            lv_obj_set_style_text_color(t, lv_color_hex(LIGHT_INK), 0);
            lv_obj_set_pos(t, 22, 16);

            bool on = it->get_enabled ? it->get_enabled() : true;
            int lim = it->get_limit ? it->get_limit() : 0;
            lv_obj_t * s_row = lv_obj_create(row);
            lv_obj_remove_style_all(s_row);
            lv_obj_set_pos(s_row, 22, 50);
            lv_obj_set_size(s_row, 356, 22);
            lv_obj_set_flex_flow(s_row, LV_FLEX_FLOW_ROW);
            lv_obj_set_style_pad_column(s_row, 12, 0);
            lv_obj_clear_flag(s_row, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);

            lv_obj_t * s_st = lv_label_create(s_row);
            lv_label_set_text(s_st, on ? TR("已开启") : TR("已关闭"));
            set_font(s_st, g_font_14 ? g_font_14 : g_font_12);
            lv_obj_set_style_text_color(s_st, lv_color_hex(on ? LIGHT_PRIMARY : LIGHT_MUTED), 0);

            if (on && lim > 0) {
                char lbuf[64];
                snprintf(lbuf, sizeof(lbuf), "%s %d %s",
                         TR("上限"), lim, TR(it->limit_unit ? it->limit_unit : "条"));
                lv_obj_t * s_lim = lv_label_create(s_row);
                lv_label_set_text(s_lim, lbuf);
                set_font(s_lim, g_font_14 ? g_font_14 : g_font_12);
                lv_obj_set_style_text_color(s_lim, lv_color_hex(LIGHT_MUTED), 0);
                lv_obj_set_style_text_opa(s_lim, 165, 0);
            } else if (it->get_stats) {
                int cnt = 0;
                uint64_t bytes = 0;
                it->get_stats(&cnt, &bytes);
                if (cnt > 0 || bytes > 0) {
                    char sbuf[64];
                    if (bytes >= 1024ull * 1024ull)
                        snprintf(sbuf, sizeof(sbuf), "%.1f MB", (double) bytes / (1024.0 * 1024.0));
                    else
                        snprintf(sbuf, sizeof(sbuf), "%.1f KB", (double) bytes / 1024.0);
                    lv_obj_t * s_sz = lv_label_create(s_row);
                    lv_label_set_text(s_sz, sbuf);
                    set_font(s_sz, g_font_14 ? g_font_14 : g_font_12);
                    lv_obj_set_style_text_color(s_sz, lv_color_hex(LIGHT_MUTED), 0);
                    lv_obj_set_style_text_opa(s_sz, 165, 0);
                }
            }

            lv_obj_t * ch = shelf_icon_create(row, "chevron_right", 394, 30, 24);
            lv_obj_set_style_image_recolor(ch, lv_color_hex(LIGHT_MUTED), 0);
            lv_obj_set_style_image_recolor_opa(ch, LV_OPA_COVER, 0);

            if (i + 1 < pa->item_count) {
                lv_obj_t * sep = ui_obj(row, 22, 83, 396, 1);
                lv_obj_set_style_bg_color(sep, lv_color_hex(LIGHT_BORDER), 0);
                lv_obj_set_style_bg_opa(sep, LV_OPA_COVER, 0);
            }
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

    /* Master toggle card (only when item supports toggling) */
    if (it->set_enabled) {
        lv_obj_t * swc = lv_obj_create(col);
        lv_obj_remove_style_all(swc);
        lv_obj_set_size(swc, 436, 74);
        light_surface(swc, 0xFAF9FC, 24);
        lv_obj_add_flag(swc, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_clear_flag(swc, LV_OBJ_FLAG_GESTURE_BUBBLE);
        lv_obj_add_event_cb(swc, persist_toggle_cb, LV_EVENT_SHORT_CLICKED, NULL);
        lv_obj_t * swt = lv_label_create(swc);
        lv_label_set_text(swt, TR(it->toggle_title ? it->toggle_title : "开启缓存"));
        set_font(swt, g_font_24 ? g_font_24 : g_font_18);
        lv_obj_set_style_text_color(swt, lv_color_hex(LIGHT_INK), 0);
        lv_obj_set_pos(swt, 22, 21);
        m3_switch_create(swc, 362, 21, &g_persist_sw_track, &g_persist_sw_knob);
    }

    /* Expandable limit slider card */
    if (it->get_limit && it->set_limit && it->limit_max > it->limit_min) {
        g_persist_limit_panel = lv_obj_create(col);
        lv_obj_remove_style_all(g_persist_limit_panel);
        lv_obj_set_size(g_persist_limit_panel, 436, 118);
        light_surface(g_persist_limit_panel, 0xFAF9FC, 24);
        lv_obj_set_style_clip_corner(g_persist_limit_panel, true, 0);
        lv_obj_clear_flag(g_persist_limit_panel, LV_OBJ_FLAG_SCROLLABLE);

        lv_obj_t * ll = lv_label_create(g_persist_limit_panel);
        lv_label_set_text(ll, TR(it->limit_title ? it->limit_title : "缓存条目数"));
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
        lv_obj_set_style_bg_color(g_persist_limit_slider, lv_color_white(), LV_PART_KNOB);
        lv_obj_set_style_bg_opa(g_persist_limit_slider, LV_OPA_COVER, LV_PART_KNOB);
        lv_obj_set_style_radius(g_persist_limit_slider, 15, LV_PART_KNOB);
        lv_obj_set_style_border_width(g_persist_limit_slider, 1, LV_PART_KNOB);
        lv_obj_set_style_border_color(g_persist_limit_slider, lv_color_hex(0xB5ACC8), LV_PART_KNOB);
        lv_obj_set_style_border_opa(g_persist_limit_slider, 175, LV_PART_KNOB);
        lv_obj_clear_flag(g_persist_limit_slider, LV_OBJ_FLAG_GESTURE_BUBBLE);
        lv_obj_add_event_cb(g_persist_limit_slider, persist_slider_cb, LV_EVENT_VALUE_CHANGED, NULL);
    }

    /* Translucent note below controls */
    if (it->note && it->note[0]) {
        lv_obj_t * nt = lv_label_create(col);
        lv_label_set_text(nt, TR(it->note));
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
        lv_label_set_text(stt, TR("缓存占用"));
        set_font(stt, g_font_18 ? g_font_18 : g_font_14);
        lv_obj_set_style_text_color(stt, lv_color_hex(LIGHT_INK), 0);
        lv_obj_set_pos(stt, 22, 14);

        g_persist_stats_lbl = lv_label_create(stc);
        lv_label_set_text(g_persist_stats_lbl, TR("当前暂无缓存"));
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
            lv_label_set_text(cl, TR("清空缓存"));
            set_font(cl, g_font_14);
            lv_obj_set_style_text_color(cl, lv_color_hex(LIGHT_PRIMARY), 0);
            lv_obj_center(cl);
        }
    }

    persist_item_refresh(false);
}

static const char * const g_key_titles_tbl[SHELF_KEY_COUNT] = {
    "电源键", "播放键", "下一曲键", "音量 +", "音量 -"
};
static const char * const g_key_gesture_tbl[3] = {"单击", "双击", "长按"};

static const shelf_key_action_t g_custom_key_actions[] = {
    SHELF_ACT_NONE,
    SHELF_ACT_PLAY_PAUSE,
    SHELF_ACT_NEXT,
    SHELF_ACT_PREV,
    SHELF_ACT_VOL_UP,
    SHELF_ACT_VOL_DOWN,
    SHELF_ACT_SEEK_FWD,
    SHELF_ACT_SEEK_BACK,
    SHELF_ACT_SCREEN_TOGGLE,
};
#define CUSTOM_KEY_ACT_COUNT ((int) (sizeof(g_custom_key_actions) / sizeof(g_custom_key_actions[0])))

static void key_binding_refresh_row(int key, int gesture)
{
    lv_obj_t * label = g_key_action_labels[key][gesture];
    if (!label) return;
    const shelf_keys_config_t * cfg = shelf_keys_config();
    shelf_key_action_t act = gesture == 0 ? cfg->tap[key] :
                            gesture == 1 ? cfg->double_tap[key] : cfg->hold[key];
    lv_label_set_text(label, TR(shelf_key_action_title(act)));
}

static void key_binding_cb(lv_event_t * e)
{
    lv_event_stop_bubbling(e);
    int code = (int) (intptr_t) lv_event_get_user_data(e);
    int key = code / 3;
    int gesture = code % 3;
    if (key <= SHELF_KEY_POWER || key >= SHELF_KEY_COUNT || gesture < 0 || gesture > 2) return;
    g_edit_key_idx = key;
    g_edit_key_gesture = gesture;
    nav_push(PAGE_KEYS);
    g_nav_reverse = false;
    request_page(PAGE_KEY_ACTION);
}

static void key_action_pick_cb(lv_event_t * e)
{
    lv_event_stop_bubbling(e);
    shelf_key_action_t act = (shelf_key_action_t) (intptr_t) lv_event_get_user_data(e);
    if (g_edit_key_idx <= SHELF_KEY_POWER || g_edit_key_idx >= SHELF_KEY_COUNT) return;
    shelf_keys_set_binding((shelf_key_t) g_edit_key_idx, g_edit_key_gesture, act);
    shelf_keys_save_config();
    g_force_rebuild = true;
    request_page(PAGE_KEY_ACTION);
}

static void build_key_action_page(void)
{
    int key = g_edit_key_idx;
    int gesture = g_edit_key_gesture;
    if (key <= SHELF_KEY_POWER || key >= SHELF_KEY_COUNT) key = SHELF_KEY_PLAY;
    if (gesture < 0 || gesture > 2) gesture = 0;

    char ptitle[96];
    snprintf(ptitle, sizeof(ptitle), "%s · %s",
             TR(g_key_titles_tbl[key]), TR(g_key_gesture_tbl[gesture]));
    lv_obj_t * sc = build_db_scroll_page(ptitle);

    const shelf_keys_config_t * cfg = shelf_keys_config();
    shelf_key_action_t cur = gesture == 0 ? cfg->tap[key] :
                             gesture == 1 ? cfg->double_tap[key] : cfg->hold[key];

    lv_obj_t * col = lv_obj_create(sc);
    lv_obj_remove_style_all(col);
    lv_obj_set_pos(col, 22, 227);
    lv_obj_set_size(col, 436, LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(col, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(col, 10, 0);
    lv_obj_set_style_pad_bottom(col, 64, 0);
    lv_obj_clear_flag(col, LV_OBJ_FLAG_CLICKABLE);

    for (int i = 0; i < CUSTOM_KEY_ACT_COUNT; i++) {
        shelf_key_action_t act = g_custom_key_actions[i];
        bool sel = (act == cur);
        lv_obj_t * card = lv_obj_create(col);
        lv_obj_remove_style_all(card);
        lv_obj_set_size(card, 436, 66);
        light_surface(card, sel ? LIGHT_SELECTED : LIGHT_CARD, 22);
        lv_obj_set_style_bg_color(card, lv_color_hex(LIGHT_SELECTED), LV_STATE_PRESSED);
        lv_obj_add_flag(card, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_clear_flag(card, LV_OBJ_FLAG_GESTURE_BUBBLE);
        lv_obj_add_event_cb(card, key_action_pick_cb, LV_EVENT_SHORT_CLICKED,
                            (void *) (intptr_t) act);

        lv_obj_t * tl = lv_label_create(card);
        lv_label_set_text(tl, TR(shelf_key_action_title(act)));
        set_font(tl, g_font_24 ? g_font_24 : g_font_18);
        lv_obj_set_style_text_color(tl, lv_color_hex(LIGHT_INK), 0);
        lv_obj_set_pos(tl, 22, 18);
        lv_obj_set_width(tl, 340);
        lv_label_set_long_mode(tl, LV_LABEL_LONG_MODE_DOTS);

        lv_obj_t * ring = NULL;
        lv_obj_t * dot = NULL;
        m3_radio_create(card, 390, 22, &ring, &dot);
        m3_radio_set(ring, dot, sel);
    }
}

static void build_keys_page(void)
{
    lv_obj_t * sc = build_db_scroll_page("按键设置");

    int y = 218;
    /* Power key is system-reserved and not customizable; start from PLAY. */
    for (int key = SHELF_KEY_PLAY; key < SHELF_KEY_COUNT; key++) {
        lv_obj_t * heading = lv_label_create(sc);
        lv_label_set_text(heading, TR(g_key_titles_tbl[key]));
        set_font(heading, g_font_24 ? g_font_24 : g_font_18);
        lv_obj_set_style_text_color(heading, lv_color_hex(LIGHT_INK), 0);
        lv_obj_set_pos(heading, 28, y);
        y += 40;

        lv_obj_t * blk = ui_obj(sc, 22, y, 436, 3 * 64);
        lv_obj_clear_flag(blk, LV_OBJ_FLAG_CLICKABLE);
        light_surface(blk, LIGHT_CARD, 24);

        for (int gesture = 0; gesture < 3; gesture++) {
            int code = key * 3 + gesture;
            lv_obj_t * row = ui_obj(blk, 0, gesture * 64, 436, 64);
            lv_obj_add_flag(row, LV_OBJ_FLAG_CLICKABLE);
            lv_obj_clear_flag(row, LV_OBJ_FLAG_GESTURE_BUBBLE);
            lv_obj_set_style_bg_color(row, lv_color_hex(LIGHT_SELECTED),
                                      LV_PART_MAIN | LV_STATE_PRESSED);
            lv_obj_set_style_bg_opa(row, 120, LV_PART_MAIN | LV_STATE_PRESSED);
            lv_obj_add_event_cb(row, key_binding_cb, LV_EVENT_SHORT_CLICKED,
                                (void *) (intptr_t) code);
            g_key_rows[key][gesture] = row;

            if (gesture > 0) {
                lv_obj_t * div = ui_obj(row, 22, 0, 392, 1);
                lv_obj_clear_flag(div, LV_OBJ_FLAG_CLICKABLE);
                lv_obj_set_style_bg_color(div, lv_color_hex(LIGHT_BORDER), 0);
                lv_obj_set_style_bg_opa(div, LV_OPA_COVER, 0);
            }

            lv_obj_t * gl = lv_label_create(row);
            lv_label_set_text(gl, TR(g_key_gesture_tbl[gesture]));
            set_font(gl, g_font_18 ? g_font_18 : g_font_14);
            lv_obj_set_style_text_color(gl, lv_color_hex(LIGHT_INK), 0);
            lv_obj_set_pos(gl, 22, 20);

            lv_obj_t * act = lv_label_create(row);
            set_font(act, g_font_14);
            lv_obj_set_style_text_color(act, lv_color_hex(LIGHT_ACCENT), 0);
            lv_obj_set_style_text_align(act, LV_TEXT_ALIGN_RIGHT, 0);
            lv_obj_set_pos(act, 180, 22);
            lv_obj_set_size(act, 212, 22);
            g_key_action_labels[key][gesture] = act;
            key_binding_refresh_row(key, gesture);

            lv_obj_t * chev = light_icon(row, "chevron_right", 398, 20, 24);
            lv_obj_set_style_opa(chev, 150, 0);
        }
        y += 3 * 64 + 18;
    }

    lv_obj_t * note = lv_label_create(sc);
    lv_label_set_text(note, TR("电源键为系统保留按键，不支持自定义。锁屏与休屏状态下可直接操作按键而无需亮屏。"));
    set_font(note, g_font_14);
    lv_label_set_long_mode(note, LV_LABEL_LONG_MODE_WRAP);
    lv_obj_set_style_text_color(note, lv_color_hex(LIGHT_MUTED), 0);
    lv_obj_set_pos(note, 28, y);
    lv_obj_set_width(note, 424);
    y += 72;

    lv_obj_t * spacer = ui_obj(sc, 0, y, 1, 36);
    lv_obj_clear_flag(spacer, LV_OBJ_FLAG_CLICKABLE);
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
    lv_obj_set_style_bg_color(card, lv_color_hex(LIGHT_CARD), 0);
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
    lv_textarea_set_placeholder_text(g_wifi_modal_input, TR("输入密码"));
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
    lv_label_set_text(cl, TR("取消"));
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
    lv_label_set_text(ol, TR("连接"));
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

    lv_obj_t * card = ui_obj(g_wifi_modal, 28, 178, 424, 384);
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
    lv_obj_set_size(title, 272, 30);

    lv_obj_t * badge = lv_label_create(card);
    lv_label_set_text(badge, cur ? TR("已连接") : TR("已保存"));
    set_font(badge, g_font_14);
    lv_obj_set_style_text_align(badge, LV_TEXT_ALIGN_RIGHT, 0);
    lv_obj_set_style_text_color(badge, lv_color_hex(cur ? LIGHT_ACCENT : LIGHT_MUTED), 0);
    lv_obj_set_pos(badge, 300, 26);
    lv_obj_set_size(badge, 100, 22);

    /* Standalone Security & IP Info Block above Auto-Reconnect */
    lv_obj_t * ibox = ui_obj(card, 16, 68, 392, 108);
    light_surface(ibox, LIGHT_SURFACE, 20);
    lv_obj_clear_flag(ibox, LV_OBJ_FLAG_CLICKABLE);

    lv_obj_t * sec_k = lv_label_create(ibox);
    lv_label_set_text(sec_k, TR("安全类型"));
    set_font(sec_k, g_font_14);
    lv_obj_set_style_text_color(sec_k, lv_color_hex(LIGHT_MUTED), 0);
    lv_obj_set_pos(sec_k, 20, 17);
    lv_obj_t * sec_v = lv_label_create(ibox);
    lv_label_set_text(sec_v, ap->secured ? "WPA/WPA2" : TR("开放网络"));
    set_font(sec_v, g_font_14);
    lv_obj_set_style_text_align(sec_v, LV_TEXT_ALIGN_RIGHT, 0);
    lv_obj_set_style_text_color(sec_v, lv_color_hex(LIGHT_INK), 0);
    lv_obj_set_pos(sec_v, 160, 17);
    lv_obj_set_size(sec_v, 212, 22);

    lv_obj_t * idiv = ui_obj(ibox, 20, 54, 352, 1);
    lv_obj_set_style_bg_color(idiv, lv_color_hex(LIGHT_BORDER), 0);
    lv_obj_set_style_bg_opa(idiv, LV_OPA_COVER, 0);

    lv_obj_t * ip_k = lv_label_create(ibox);
    lv_label_set_text(ip_k, TR("IP 地址"));
    set_font(ip_k, g_font_14);
    lv_obj_set_style_text_color(ip_k, lv_color_hex(LIGHT_MUTED), 0);
    lv_obj_set_pos(ip_k, 20, 71);
    lv_obj_t * ip_v = lv_label_create(ibox);
    lv_label_set_text(ip_v, (cur && g_wifi_ui.ip[0]) ? g_wifi_ui.ip : "--");
    set_font(ip_v, g_font_14);
    lv_obj_set_style_text_align(ip_v, LV_TEXT_ALIGN_RIGHT, 0);
    lv_obj_set_style_text_color(ip_v, lv_color_hex(LIGHT_INK), 0);
    lv_obj_set_pos(ip_v, 160, 71);
    lv_obj_set_size(ip_v, 212, 22);

    /* Auto-reconnect switch row */
    lv_obj_t * arow = ui_obj(card, 16, 188, 392, 64);
    light_surface(arow, LIGHT_SURFACE, 20);
    lv_obj_add_flag(arow, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(arow, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_add_event_cb(arow, wifi_detail_auto_cb, LV_EVENT_SHORT_CLICKED, NULL);
    lv_obj_t * al = lv_label_create(arow);
    lv_label_set_text(al, TR("自动回连"));
    set_font(al, g_font_18 ? g_font_18 : g_font_14);
    lv_obj_set_style_text_color(al, lv_color_hex(LIGHT_INK), 0);
    lv_obj_set_pos(al, 20, 20);
    m3_switch_create(arow, 322, 16, &g_wifi_auto_track, &g_wifi_auto_knob);
    m3_switch_set(g_wifi_auto_track, g_wifi_auto_knob, g_wifi_auto_reconnect);

    /* Action buttons: Connect/Disconnect + Forget */
    lv_obj_t * act = ui_obj(card, 16, 266, 190, 48);
    light_surface(act, LIGHT_PRIMARY, 24);
    lv_obj_add_flag(act, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(act, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_add_event_cb(act, wifi_detail_action_cb, LV_EVENT_SHORT_CLICKED, NULL);
    lv_obj_t * actl = lv_label_create(act);
    lv_label_set_text(actl, cur ? TR("断开连接") : TR("连接"));
    set_font(actl, g_font_18 ? g_font_18 : g_font_14);
    lv_obj_set_style_text_color(actl, lv_color_white(), 0);
    lv_obj_center(actl);

    lv_obj_t * fgt = ui_obj(card, 218, 266, 190, 48);
    light_surface(fgt, 0xF5E4E8, 24);
    lv_obj_add_flag(fgt, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(fgt, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_add_event_cb(fgt, wifi_detail_forget_cb, LV_EVENT_SHORT_CLICKED, NULL);
    lv_obj_t * fgtl = lv_label_create(fgt);
    lv_label_set_text(fgtl, TR("忘记网络"));
    set_font(fgtl, g_font_18 ? g_font_18 : g_font_14);
    lv_obj_set_style_text_color(fgtl, lv_color_hex(LIGHT_ERROR), 0);
    lv_obj_center(fgtl);

    lv_obj_t * cls = ui_obj(card, 16, 326, 392, 42);
    lv_obj_add_flag(cls, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(cls, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_add_event_cb(cls, wifi_modal_cancel_cb, LV_EVENT_SHORT_CLICKED, NULL);
    lv_obj_t * clsl = lv_label_create(cls);
    lv_label_set_text(clsl, TR("取消"));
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
    m3_spinner_set_visible(g_wifi_scan_spinner, st.enabled && st.scanning);

    if (g_wifi_status_lbl) {
        char buf[160];
        if (st.associated) {
            snprintf(buf, sizeof(buf), "%s %s", TR("已连接"), st.ssid);
        } else if (st.scanning) {
            snprintf(buf, sizeof(buf), "%s", TR("正在搜索附近无线网络…"));
        } else if (st.enabled) {
            snprintf(buf, sizeof(buf), "%s", TR("已开启 WLAN"));
        } else {
            snprintf(buf, sizeof(buf), "%s", TR("WLAN 已关闭"));
        }
        lv_label_set_text(g_wifi_status_lbl, buf);
    }
    if (g_wifi_hint_lbl) {
        lv_label_set_text(g_wifi_hint_lbl, TR("刷新搜索"));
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
                lv_label_set_text(sh, TR("已保存网络"));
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
                        lv_label_set_text(act, TR("已连接"));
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
                lv_label_set_text(sh, TR("可用网络"));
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
                lv_label_set_text(empty, st.scanning ? TR("正在扫描附近网络…") : TR("点击“刷新搜索”查找附近无线网络"));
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
            lv_color_hex(sel ? LIGHT_PRIMARY : LIGHT_CARD), 0);
        lv_obj_set_style_bg_opa(g_gh_proxy_dots[i], sel ? LV_OPA_COVER : LV_OPA_TRANSP, 0);
        lv_obj_set_style_border_color(g_gh_proxy_dots[i],
            lv_color_hex(sel ? LIGHT_PRIMARY : LIGHT_MUTED), 0);
    }
    bool show_custom = (mode == SHELF_GH_PROXY_CUSTOM);
    if (g_gh_proxy_custom_card)
        lv_obj_set_flag(g_gh_proxy_custom_card, LV_OBJ_FLAG_HIDDEN, !show_custom);
    int target_h = 38 + SHELF_GH_PROXY_COUNT * 60 + 12 + (show_custom ? 116 : 0);
    if (g_gh_proxy_lower)
        m3_expand_animate(g_gh_proxy_lower, on, target_h, animate);
    if (g_gh_proxy_spacer)
        lv_obj_set_y(g_gh_proxy_spacer, on ? (412 + target_h + 12) : 420);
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
        "gh-proxy.org",
        "fastly.jsdelivr.net",
        "cdn.jsdelivr.net",
        "自定义代理前缀"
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
    lv_label_set_text(t1, TR("开机时记住 WLAN 状态"));
    set_font(t1, g_font_24 ? g_font_24 : g_font_18);
    lv_obj_set_style_text_color(t1, lv_color_hex(LIGHT_INK), 0);
    lv_obj_set_pos(t1, 22, 22);
    m3_switch_create(c1, 362, 22, &g_wifi_remember_track, &g_wifi_remember_knob);
    m3_switch_set(g_wifi_remember_track, g_wifi_remember_knob, shelf_ui_wifi_remember_state());

    /* GitHub proxy option is only shown in Simplified Chinese (zh-CN). */
    if (strcmp(shelf_i18n_lang(), "zh-CN") != 0) return;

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

    /* Collapsible proxy selection block (clean node names only, no ad copy) */
    g_gh_proxy_lower = ui_obj(sc, 0, 412, SHELF_W, 420);
    lv_obj_clear_flag(g_gh_proxy_lower, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(g_gh_proxy_lower, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_style_clip_corner(g_gh_proxy_lower, true, 0);

    lv_obj_t * sh = lv_label_create(g_gh_proxy_lower);
    lv_label_set_text(sh, "选择代理方式");
    set_font(sh, g_font_14);
    lv_obj_set_style_text_color(sh, lv_color_hex(LIGHT_ACCENT), 0);
    lv_obj_set_pos(sh, 28, 4);

    lv_obj_t * blk = ui_obj(g_gh_proxy_lower, 22, 34, 436, SHELF_GH_PROXY_COUNT * 60);
    lv_obj_clear_flag(blk, LV_OBJ_FLAG_CLICKABLE);
    light_surface(blk, 0xFAF9FC, 24);
    for (int i = 0; i < SHELF_GH_PROXY_COUNT; i++) {
        lv_obj_t * row = ui_obj(blk, 0, i * 60, 436, 60);
        lv_obj_add_flag(row, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_clear_flag(row, LV_OBJ_FLAG_GESTURE_BUBBLE);
        lv_obj_add_event_cb(row, gh_proxy_mode_cb, LV_EVENT_SHORT_CLICKED,
                            (void *) (intptr_t) i);
        if (i > 0) {
            lv_obj_t * div = ui_obj(row, 22, 0, 392, 1);
            lv_obj_set_style_bg_color(div, lv_color_hex(LIGHT_BORDER), 0);
            lv_obj_set_style_bg_opa(div, LV_OPA_COVER, 0);
        }
        lv_obj_t * tl = lv_label_create(row);
        lv_label_set_text(tl, k_titles[i]);
        set_font(tl, g_font_18 ? g_font_18 : g_font_14);
        lv_obj_set_style_text_color(tl, lv_color_hex(LIGHT_INK), 0);
        lv_obj_set_pos(tl, 22, 19);

        lv_obj_t * dot = ui_obj(row, 388, 19, 22, 22);
        lv_obj_clear_flag(dot, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_set_style_radius(dot, 11, 0);
        lv_obj_set_style_border_width(dot, 3, 0);
        g_gh_proxy_dots[i] = dot;
    }

    g_gh_proxy_custom_card = ui_obj(g_gh_proxy_lower, 22, 34 + SHELF_GH_PROXY_COUNT * 60 + 12, 436, 98);
    lv_obj_clear_flag(g_gh_proxy_custom_card, LV_OBJ_FLAG_CLICKABLE);
    light_surface(g_gh_proxy_custom_card, 0xFAF9FC, 24);
    lv_obj_t * cl = lv_label_create(g_gh_proxy_custom_card);
    lv_label_set_text(cl, "自定义代理前缀（以 / 结尾）");
    set_font(cl, g_font_14);
    lv_obj_set_style_text_color(cl, lv_color_hex(LIGHT_MUTED), 0);
    lv_obj_set_pos(cl, 20, 12);

    g_gh_proxy_custom_ta = lv_textarea_create(g_gh_proxy_custom_card);
    lv_textarea_set_one_line(g_gh_proxy_custom_ta, true);
    lv_textarea_set_placeholder_text(g_gh_proxy_custom_ta, "https://gh-proxy.org/");
    lv_textarea_set_text(g_gh_proxy_custom_ta, shelf_ui_gh_proxy_custom());
    set_font(g_gh_proxy_custom_ta, g_font_14);
    lv_obj_set_pos(g_gh_proxy_custom_ta, 18, 40);
    lv_obj_set_size(g_gh_proxy_custom_ta, 314, 44);
    light_input(g_gh_proxy_custom_ta, 14);
    lv_obj_set_style_pad_hor(g_gh_proxy_custom_ta, 12, 0);
    lv_obj_set_style_pad_ver(g_gh_proxy_custom_ta, 10, 0);

    lv_obj_t * sv = ui_obj(g_gh_proxy_custom_card, 342, 40, 78, 44);
    lv_obj_add_flag(sv, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(sv, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_set_style_bg_color(sv, lv_color_hex(LIGHT_PRIMARY), 0);
    lv_obj_set_style_bg_opa(sv, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(sv, 22, 0);
    lv_obj_add_event_cb(sv, gh_proxy_custom_save_cb, LV_EVENT_SHORT_CLICKED, NULL);
    lv_obj_t * svl = lv_label_create(sv);
    lv_label_set_text(svl, TR("保存"));
    set_font(svl, g_font_14);
    lv_obj_set_style_text_color(svl, lv_color_white(), 0);
    lv_obj_center(svl);

    g_gh_proxy_spacer = ui_obj(sc, 0, 420, 1, 48);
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
    lv_label_set_text(t1, TR("启用 WLAN"));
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
    lv_label_set_text(g_wifi_status_lbl, TR("WLAN 已关闭"));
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
    lv_label_set_text(g_wifi_hint_lbl, TR("刷新搜索"));
    set_font(g_wifi_hint_lbl, g_font_24 ? g_font_24 : g_font_18);
    lv_obj_set_style_text_color(g_wifi_hint_lbl, lv_color_hex(LIGHT_INK), 0);
    lv_obj_set_pos(g_wifi_hint_lbl, 22, 20);
    g_wifi_scan_spinner = m3_spinner_create(scan, 386, 22, 28);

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
        lv_label_set_text(g_bt_hint_lbl, st.scanning ? TR("正在搜索…") : TR("刷新搜索"));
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
                lv_label_set_text(sh, TR("已配对设备"));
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
                        lv_label_set_text(act, TR("已连接"));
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
                lv_label_set_text(sh, TR("可用设备"));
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
                const char * msg = st.scanning ? TR("正在搜索附近蓝牙设备…") : TR("点击“刷新搜索”查找附近设备");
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
    lv_label_set_text(t1, TR("启用蓝牙"));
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
    lv_label_set_text(g_bt_status_lbl, TR("当前可被附近的设备发现。"));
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
    lv_label_set_text(d1, TR("蓝牙DAC"));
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
    lv_label_set_text(g_bt_hint_lbl, TR("刷新搜索"));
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
    lv_label_set_text(t1, TR("启用蓝牙DAC"));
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
    lv_label_set_text(t2, TR("解码器"));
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
    lv_label_set_text(t3, TR("在正在播放界面显示播放信息"));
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
    lv_label_set_text(t4, TR("蓝牙音频同步"));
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
    lv_label_set_text(t1, TR("开机记住蓝牙状态"));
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
    lv_label_set_text(t2, TR("编码器"));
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
    lv_label_set_text(t3, TR("显示无名称的蓝牙设备"));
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
        ? TR("实际协议取决于耳机端的支持情况。SBC 始终启用，更改后请重新连接蓝牙设备生效。")
        : TR("实际协议主要取决于手机端的发射情况。如果未在手机端开启“高音质”，可能无法握手较高的音质解码。"));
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
        else if (st.count > 0) snprintf(buf, sizeof(buf), TR("已挂载 %d 个外部 USB 存储设备（可在「文件」中访问）"), st.count);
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
                lv_obj_set_style_bg_color(row, lv_color_hex(LIGHT_CARD), 0);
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
            lv_color_hex(ap_on ? LIGHT_SELECTED : LIGHT_SURFACE), 0);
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
            lv_color_hex(dl_on ? LIGHT_SELECTED : LIGHT_SURFACE), 0);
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

    /* Section: 无线投送 (Unified AirPlay & DLNA, clean single-line cards) */
    lv_obj_t * sec1 = lv_label_create(sc);
    lv_label_set_text(sec1, TR("无线投送"));
    set_font(sec1, g_font_14);
    lv_obj_set_style_text_color(sec1, lv_color_hex(LIGHT_MUTED), 0);
    lv_obj_set_pos(sec1, 30, 220);

    const struct {
        const char * title;
        const char * icon;
        int id;
    } rows[2] = {
        { "AirPlay 接收", "spatial_audio", 0 },
        { "DLNA 接收", "surround_sound", 1 },
    };

    for (int i = 0; i < 2; i++) {
        lv_obj_t * row = ui_obj(sc, 22, 248 + i * 94, 436, 82);
        lv_obj_add_flag(row, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_clear_flag(row, LV_OBJ_FLAG_GESTURE_BUBBLE);
        light_surface(row, 0xFAF9FC, 24);
        lv_obj_add_event_cb(row, receiver_row_cb, LV_EVENT_SHORT_CLICKED,
                            (void *) (intptr_t) rows[i].id);

        lv_obj_t * ibg = ui_obj(row, 18, 19, 44, 44);
        lv_obj_clear_flag(ibg, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_set_style_bg_color(ibg, lv_color_hex(LIGHT_SURFACE), 0);
        lv_obj_set_style_bg_opa(ibg, LV_OPA_COVER, 0);
        lv_obj_set_style_radius(ibg, 22, 0);
        lv_obj_t * ic = light_icon(ibg, rows[i].icon, 10, 10, 24);

        lv_obj_t * title = lv_label_create(row);
        lv_label_set_text(title, TR(rows[i].title));
        set_font(title, g_font_24 ? g_font_24 : g_font_18);
        lv_obj_set_style_text_color(title, lv_color_hex(LIGHT_INK), 0);
        lv_obj_set_pos(title, 76, 26);

        lv_obj_t * track = NULL;
        lv_obj_t * knob = NULL;
        m3_switch_create(row, 362, 25, &track, &knob);
        lv_obj_add_flag(track, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_add_flag(knob, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_add_event_cb(track, receiver_row_cb, LV_EVENT_SHORT_CLICKED,
                            (void *) (intptr_t) rows[i].id);
        lv_obj_add_event_cb(knob, receiver_row_cb, LV_EVENT_SHORT_CLICKED,
                            (void *) (intptr_t) rows[i].id);
        if (i == 0) {
            g_airplay_sw_track = track;
            g_airplay_sw_knob = knob;
            g_airplay_sub_lbl = NULL;
            g_airplay_icon_bg = ibg;
            g_airplay_icon = ic;
        } else {
            g_dlna_sw_track = track;
            g_dlna_sw_knob = knob;
            g_dlna_sub_lbl = NULL;
            g_dlna_icon_bg = ibg;
            g_dlna_icon = ic;
        }
    }

    lv_obj_t * desc = lv_label_create(sc);
    lv_label_set_text(desc,
        TR("AirPlay、DLNA 与蓝牙 DAC 可同时开启；任意音频源开始播放时自动接管输出，且不会覆盖本地播放队列。"));
    set_font(desc, g_font_12);
    lv_label_set_long_mode(desc, LV_LABEL_LONG_MODE_WRAP);
    lv_obj_set_style_text_color(desc, lv_color_hex(LIGHT_MUTED), 0);
    lv_obj_set_style_text_opa(desc, 200, 0);
    lv_obj_set_pos(desc, 30, 446);
    lv_obj_set_size(desc, 420, 48);

    ui_obj(sc, 0, 512, 1, 48);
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
    lv_label_set_text(t1, TR("读取外接存储"));
    set_font(t1, g_font_24 ? g_font_24 : g_font_18);
    lv_obj_set_style_text_color(t1, lv_color_hex(LIGHT_INK), 0);
    lv_obj_set_pos(t1, 22, 22);
    m3_switch_create(toggle, 362, 22, &g_otg_sw_track, &g_otg_sw_knob);

    g_otg_lower = ui_obj(g_otg_scroll, 0, 318, SHELF_W, 280);
    lv_obj_clear_flag(g_otg_lower, LV_OBJ_FLAG_CLICKABLE);

    lv_obj_t * hint = lv_label_create(g_otg_lower);
    lv_label_set_text(hint, TR("NormalDRP 主机模式，支持 FAT32 / exFAT；挂载后可在「文件」的外部存储中直接访问。"));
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
    lv_label_set_text(rl, TR("重新扫描"));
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
    lv_label_set_text(t1, TR("开启锁屏"));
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
    lv_label_set_text(t2, TR("熄屏时自动锁定"));
    set_font(t2, g_font_24 ? g_font_24 : g_font_18);
    lv_obj_set_style_text_color(t2, lv_color_hex(LIGHT_INK), 0);
    lv_obj_set_pos(t2, 22, 22);
    m3_switch_create(c2, 362, 22, &g_lock_sw_track, &g_lock_sw_knob);

    /* Section: 时钟样式 (horizontal swipeable preview strip) */
    lv_obj_t * sec_c = lv_label_create(g_lock_lower);
    lv_label_set_text(sec_c, TR("时钟样式"));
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
        lv_label_set_text(cn, TR(c_names[i]));
        set_font(cn, g_font_14);
        lv_obj_set_style_text_color(cn, lv_color_hex(LIGHT_INK), 0);
        lv_obj_set_style_text_align(cn, LV_TEXT_ALIGN_CENTER, 0);
        lv_obj_set_pos(cn, 0, 112);
        lv_obj_set_width(cn, 196);
    }

    /* Section: 音乐卡片样式 */
    lv_obj_t * sec_m = lv_label_create(g_lock_lower);
    lv_label_set_text(sec_m, TR("音乐卡片样式"));
    set_font(sec_m, g_font_24 ? g_font_24 : g_font_18);
    lv_obj_set_style_text_color(sec_m, lv_color_hex(LIGHT_INK), 0);
    lv_obj_set_pos(sec_m, 28, 304);

    lv_obj_t * c3 = ui_obj(g_lock_lower, 22, 344, 436, 72);
    lv_obj_add_flag(c3, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(c3, LV_OBJ_FLAG_GESTURE_BUBBLE);
    light_surface(c3, 0xFAF9FC, 24);
    lv_obj_add_event_cb(c3, lock_music_toggle_cb, LV_EVENT_SHORT_CLICKED, NULL);
    lv_obj_t * t3 = lv_label_create(c3);
    lv_label_set_text(t3, TR("开启音乐卡片"));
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
            if (wide) lv_label_set_text_fmt(t, "%s  %s", TR("夜曲"), TR("周杰伦"));
            else lv_label_set_text(t, TR("夜曲"));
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
            lv_label_set_text_fmt(t, "%s   ⏮ ⏸ ⏭", TR("夜曲"));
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
            lv_label_set_text_fmt(t, "%s\n⏮  ⏸  ⏭", TR("夜曲"));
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
            lv_label_set_text_fmt(t, "%s\n⏮  ⏸  ⏭", TR("夜曲"));
            set_font(t, g_font_12);
            lv_obj_set_style_text_color(t, lv_color_white(), 0);
            lv_obj_set_style_text_align(t, LV_TEXT_ALIGN_CENTER, 0);
            lv_obj_center(t);
        }

        lv_obj_t * mn = lv_label_create(card);
        lv_label_set_text(mn, TR(m_names[i]));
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
    lv_label_set_text(nt, TR("立即锁屏预览"));
    set_font(nt, g_font_18 ? g_font_18 : g_font_14);
    lv_obj_set_style_text_color(nt, lv_color_white(), 0);
    lv_obj_center(nt);
    ui_obj(sc, 0, 990, 1, 48);

    lock_refresh_ui(false);
}

static void app_settings_tick(void)
{
    mb_poll_tick();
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
    if (g_page == PAGE_DEV_ADB || g_page == PAGE_MTP) {
        uint32_t now = lv_tick_get();
        if (now - g_last_refresh >= 250) {
            g_last_refresh = now;
            if (g_page == PAGE_DEV_ADB) adb_refresh_ui(false);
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
    if (g_page == PAGE_SYSTEM_UPDATE) {
        upd_poll_tick();
        return;
    }
    if (g_page == PAGE_UNINSTALL_PREPARE || g_page == PAGE_UNINSTALL_PROGRESS) {
        un_poll_tick();
        return;
    }
    if (g_page != PAGE_AUDIO) return;
    uint32_t now = lv_tick_get();
    if (now - g_last_refresh < 500) return;
    g_last_refresh = now;
    audio_output_refresh();
}

static int settings_page_from_key(const char * name)
{
    if (!name || !name[0]) return PAGE_ROOT;
    if (strcmp(name, "personalize") == 0) return PAGE_PERSONALIZE;
    if (strcmp(name, "wallpaper") == 0) return PAGE_WALLPAPER;
    if (strcmp(name, "personalize-more") == 0) return PAGE_PERSONALIZE_MORE;
    if (strcmp(name, "cc-style") == 0) return PAGE_CC_STYLE;
    if (strcmp(name, "lyrics") == 0) return PAGE_LYRICS;
    if (strcmp(name, "dev-cover") == 0) return PAGE_DEV_COVER_LOAD;
    if (strcmp(name, "dev-trans") == 0) return PAGE_UI_TRANSITION;
    if (strcmp(name, "dev-perf") == 0) return PAGE_DEV_PERF;
    if (strcmp(name, "dev-bg-apps") == 0) return PAGE_DEV_BG_APPS;
    if (strcmp(name, "dev-adb") == 0) return PAGE_DEV_ADB;
    if (strcmp(name, "storage") == 0) return PAGE_STORAGE;
    if (strcmp(name, "mtp") == 0 || strcmp(name, "usb") == 0) return PAGE_MTP;
    if (strcmp(name, "usb-dac-rate") == 0) return PAGE_USB_DAC_RATE;
    if (strcmp(name, "eq") == 0) return PAGE_EQ;
    if (strcmp(name, "peq") == 0) return PAGE_PEQ;
    if (strcmp(name, "mseb") == 0) return PAGE_MSEB;
    if (strcmp(name, "fx-cf") == 0) return PAGE_FX_CF;
    if (strcmp(name, "fx-bass") == 0) return PAGE_FX_BASS;
    if (strcmp(name, "fx-haas") == 0) return PAGE_FX_HAAS;
    if (strcmp(name, "fx-fade") == 0) return PAGE_FX_FADE;
    if (strcmp(name, "fx-width") == 0) return PAGE_FX_WIDTH;
    if (strcmp(name, "fx-anti") == 0) return PAGE_FX_ANTI;
    if (strcmp(name, "bt") == 0) return PAGE_BT;
    if (strcmp(name, "bt-dac") == 0) return PAGE_BT_DAC;
    if (strcmp(name, "bt-settings") == 0) return PAGE_BT_SETTINGS;
    if (strcmp(name, "bt-codec") == 0) { g_bt_codec_is_source = false; return PAGE_BT_CODEC; }
    if (strcmp(name, "lock") == 0) return PAGE_LOCK;
    if (strcmp(name, "wps") == 0) return PAGE_WPS;
    if (strcmp(name, "persist") == 0) return PAGE_PERSIST;
    if (strcmp(name, "persist-app") == 0) { g_persist_app_idx = 0; return PAGE_PERSIST_APP; }
    if (strcmp(name, "persist-item") == 0) { g_persist_app_idx = 0; g_persist_item_idx = 0; return PAGE_PERSIST_ITEM; }
    if (strcmp(name, "wifi") == 0) return PAGE_WIFI;
    if (strcmp(name, "wifi-settings") == 0) return PAGE_WIFI_SETTINGS;
    if (strcmp(name, "more-conn") == 0 || strcmp(name, "receivers") == 0) return PAGE_MORE_CONN;
    if (strcmp(name, "sound") == 0 || strcmp(name, "volume") == 0) return PAGE_VOLUME;
    if (strcmp(name, "audio") == 0 || strcmp(name, "output") == 0) return PAGE_AUDIO;
    if (strcmp(name, "gain") == 0) return PAGE_GAIN_MODE;
    if (strcmp(name, "display") == 0) return PAGE_DISPLAY;
    if (strcmp(name, "eq-menu") == 0) return PAGE_EQ_MENU;
    if (strcmp(name, "region") == 0 || strcmp(name, "time") == 0) return PAGE_REGION;
    if (strcmp(name, "time-manual") == 0) return PAGE_TIME_MANUAL;
    if (strcmp(name, "timezones") == 0) return PAGE_TIMEZONE_LIST;
    if (strcmp(name, "language") == 0 || strcmp(name, "lang") == 0) return PAGE_LANGUAGE;
    if (strcmp(name, "ime") == 0 || strcmp(name, "keyboard") == 0) return PAGE_IME;
    if (strcmp(name, "system") == 0 || strcmp(name, "system-menu") == 0) return PAGE_SYSTEM_UPDATE_MENU;
    if (strcmp(name, "system-update") == 0 || strcmp(name, "update") == 0) return PAGE_SYSTEM_UPDATE;
    if (strcmp(name, "reset") == 0 || strcmp(name, "reset-ariaos") == 0) return PAGE_RESET_ARIAOS;
    if (strcmp(name, "uninstall") == 0) return PAGE_UNINSTALL;
    if (strcmp(name, "multiboot") == 0) return PAGE_MULTIBOOT;
    if (strncmp(name, "multiboot-detail", 16) == 0) {
        g_mb_target = SHELF_MB_COMPAS;
        if (strstr(name, "hiby")) g_mb_target = SHELF_MB_HIBY;
        else if (strstr(name, "sonix")) g_mb_target = SHELF_MB_SONIX;
        else if (strstr(name, "rockbox")) g_mb_target = SHELF_MB_ROCKBOX;
        else if (strstr(name, "gabagool")) g_mb_target = SHELF_MB_GABAGOOL;
        return PAGE_MULTIBOOT_DETAIL;
    }
    if (strncmp(name, "uninstall-prepare", 17) == 0) {
        g_un_target = SHELF_UNINSTALL_HIBY;
        if (strstr(name, "compas")) g_un_target = SHELF_UNINSTALL_COMPAS;
        else if (strstr(name, "sonix")) g_un_target = SHELF_UNINSTALL_SONIX;
        else if (strstr(name, "rockbox")) g_un_target = SHELF_UNINSTALL_ROCKBOX;
        g_un_info_valid = false;
        return PAGE_UNINSTALL_PREPARE;
    }
    if (strncmp(name, "uninstall-denied", 16) == 0) {
        g_un_target = SHELF_UNINSTALL_HIBY;
        g_un_deny_reason = 0;
        if (strstr(name, "space")) g_un_deny_reason = 1;
        return PAGE_UNINSTALL_DENIED;
    }
    if (strcmp(name, "uninstall-progress") == 0) {
        g_un_target = SHELF_UNINSTALL_COMPAS;
        return PAGE_UNINSTALL_PROGRESS;
    }
    if (strcmp(name, "keys") == 0) return PAGE_KEYS;
    if (strcmp(name, "key-action") == 0) return PAGE_KEY_ACTION;
    if (strcmp(name, "play") == 0 || strcmp(name, "rgain") == 0) return PAGE_PLAY;
    if (strcmp(name, "database") == 0) return PAGE_DATABASE;
    if (strcmp(name, "about") == 0) return PAGE_ABOUT;
    if (strcmp(name, "license") == 0) return PAGE_LICENSE;
    if (strncmp(name, "license-", 8) == 0) {
        g_lic_index = 0;
        for (int i = 0; i < g_shelf_license_entry_count; i++) {
            if (strstr(name, g_shelf_license_entries[i].id)) { g_lic_index = i; break; }
        }
        if (strstr(name, "sponsor")) return PAGE_LICENSE_SPONSOR;
        if (strstr(name, "github")) return PAGE_LICENSE_LINK;
        if (strstr(name, "readme")) { g_lic_doc_mode = 1; return PAGE_LICENSE_DOC; }
        if (strstr(name, "text")) { g_lic_doc_mode = 0; return PAGE_LICENSE_DOC; }
        return PAGE_LICENSE_PROJECT;
    }
    return PAGE_ROOT;
}

void shelf_settings_open_database(void)
{
    g_initial_page = PAGE_DATABASE;
}

void shelf_settings_open_page(const char * page_key)
{
    int target = settings_page_from_key(page_key);
    if (g_root && lv_obj_is_valid(g_root)) {
        if (target != g_page) {
            nav_push(g_page);
            g_nav_reverse = false;
            request_page(target);
        }
    } else {
        g_initial_page = target;
    }
}

static void app_settings_on_pause(void)
{
    shelf_ime_hide();
    page_snapshot_clear();
}

static void app_settings_on_resume(void)
{
    if (g_initial_page >= 0 && g_root && lv_obj_is_valid(g_root)) {
        int target = g_initial_page;
        g_initial_page = -1;
        if (target != g_page) {
            nav_push(g_page);
            g_nav_reverse = false;
            request_page(target);
        }
    } else if (g_page == PAGE_DEV_BG_APPS) {
        dev_bg_apps_refresh();
    } else if (g_page == PAGE_PERSIST) {
        g_page = -1;
        request_page(PAGE_PERSIST);
    }
    shelf_ui_raise_home_bar();
}

static const shelf_app_ops_t g_settings_ops = {
    .id = "settings",
    .create = app_settings_create,
    .tick = app_settings_tick,
    .destroy = app_settings_destroy,
    .on_pause = app_settings_on_pause,
    .on_resume = app_settings_on_resume,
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
    int target = settings_page_from_key(name);
    g_nav_reverse = false;
    if (g_page == target) g_page = -1;
    request_page(target);
}

void shelf_settings_preview_multiboot_progress(int target, const char * label,
                                               uint64_t received, uint64_t total,
                                               const char * stage)
{
    if (target < 0 || target >= SHELF_MB_TARGET_COUNT) return;
    g_mb_target = target;
    mb_cache_t * cache = &g_mb_cache[target];
    memset(cache, 0, sizeof(*cache));
    cache->checked = true;
    cache->count = 1;
    snprintf(cache->results[0].label, sizeof(cache->results[0].label), "%s", label ? label : "");
    mb_lock_ensure();
    pthread_mutex_lock(&g_mb.lock);
    g_mb.gen++;
    g_mb.job_kind = 2;
    g_mb.job_target = target;
    g_mb.active_idx = 0;
    g_mb.busy = false;
    g_mb.done = false;
    g_mb.dl_received = received;
    g_mb.dl_total = total;
    snprintf(g_mb.stage, sizeof(g_mb.stage), "%s", stage ? stage : "");
    pthread_mutex_unlock(&g_mb.lock);
    g_mb_installing = true;
    g_mb_installing_idx = 0;
    g_mb_installing_target = target;
    g_force_rebuild = true;
    request_page(PAGE_MULTIBOOT_DETAIL);
}

void shelf_settings_preview_wifi_detail(void)
{
    memset(&g_wifi_ui, 0, sizeof(g_wifi_ui));
    g_wifi_ui.enabled = true;
    g_wifi_ui.associated = true;
    snprintf(g_wifi_ui.ssid, sizeof(g_wifi_ui.ssid), "HiBy_Studio_5G");
    snprintf(g_wifi_ui.ip, sizeof(g_wifi_ui.ip), "192.168.1.42");
    g_wifi_ui.ap_count = 1;
    snprintf(g_wifi_ui.aps[0].ssid, sizeof(g_wifi_ui.aps[0].ssid), "HiBy_Studio_5G");
    g_wifi_ui.aps[0].secured = true;
    g_wifi_ui.aps[0].saved = true;
    g_wifi_ui.aps[0].signal = 4;
    wifi_open_detail_modal(0);
}
#endif
