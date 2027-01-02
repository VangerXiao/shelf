#ifndef SHELF_UI_CONFIG_H
#define SHELF_UI_CONFIG_H

#include <stdbool.h>
#include <stddef.h>

/* Page transition style shared by Settings and Gallery.
 * 0 = horizontal (new page slides in from the right)
 * 1 = vertical (new page slides in from below)
 * 2 = horizontal smooth */
#define SHELF_UI_TRANSITION_HORIZONTAL 0
#define SHELF_UI_TRANSITION_VERTICAL 1
#define SHELF_UI_TRANSITION_HORIZONTAL_SMOOTH 2

/* Music library cover prefetch mode. */
#define SHELF_COVER_PREFETCH_OFF 0
#define SHELF_COVER_PREFETCH_VISIBLE_FIRST 1
#define SHELF_COVER_PREFETCH_LOOKAHEAD_FIRST 2

/* Default album cover placeholder style. */
#define SHELF_COVER_PLACEHOLDER_COLOR_GLYPH 0
#define SHELF_COVER_PLACEHOLDER_GRAY_MINIMAL 1

void shelf_ui_config_load(void);

int shelf_ui_transition_style(void);
void shelf_ui_set_transition_style(int style);

int shelf_ui_cover_lazy_ms(void);
int shelf_ui_cover_lazy_ms_raw(void);
void shelf_ui_set_cover_lazy_ms(int ms);

int shelf_ui_cover_prefetch_mode(void);
int shelf_ui_cover_prefetch_mode_raw(void);
void shelf_ui_set_cover_prefetch_mode(int mode);

int shelf_ui_cover_prefetch_rows(void);
void shelf_ui_set_cover_prefetch_rows(int rows);

int shelf_ui_cover_placeholder(void);
void shelf_ui_set_cover_placeholder(int style);

const char * shelf_ui_icon_pack(void);
void shelf_ui_set_icon_pack(const char * pack_id);

/* Control Center style (Personalize > 控制中心样式). */
#define SHELF_CC_STYLE_MERGED 0
#define SHELF_CC_STYLE_SPLIT  1

#define SHELF_DRAWER_BUILTIN_MAX 16
#define SHELF_DRAWER_TILE_MAX 24

void shelf_ui_drawer_order(int out[8]);
void shelf_ui_set_drawer_order(const int order[8]);
int shelf_ui_cc_style(void);
void shelf_ui_set_cc_style(int style);
int shelf_ui_drawer_active(int out[SHELF_DRAWER_TILE_MAX]);
void shelf_ui_set_drawer_active(const int * ids, int count);

void shelf_ui_dock_apps(char out[4][32]);
void shelf_ui_set_dock_app(int slot, const char * app_id);

bool shelf_ui_perf_overlay(void);
void shelf_ui_set_perf_overlay(bool on);

bool shelf_ui_boot_splash(void);
void shelf_ui_set_boot_splash(bool on);

bool shelf_ui_cover_lazy_enabled(void);
void shelf_ui_set_cover_lazy_enabled(bool on);

bool shelf_ui_cover_prefetch_enabled(void);
void shelf_ui_set_cover_prefetch_enabled(bool on);

bool shelf_ui_bt_dac_show_np(void);
void shelf_ui_set_bt_dac_show_np(bool on);

bool shelf_ui_bt_dac_sync(void);
void shelf_ui_set_bt_dac_sync(bool on);

bool shelf_ui_bt_remember_state(void);
void shelf_ui_set_bt_remember_state(bool on);

bool shelf_ui_bt_show_unnamed(void);
void shelf_ui_set_bt_show_unnamed(bool on);

bool shelf_ui_bt_dac_pref(void);
void shelf_ui_set_bt_dac_pref(bool on);

bool shelf_ui_bt_enabled_pref(void);
void shelf_ui_set_bt_enabled_pref(bool on);

/* Desktop appearance (Personalize > More). */
bool shelf_ui_desktop_opa_enabled(void);
void shelf_ui_set_desktop_opa_enabled(bool on);
int shelf_ui_desktop_blur(void);                 /* 0..100 */
void shelf_ui_set_desktop_blur(int percent);
bool shelf_ui_hide_app_labels(void);
void shelf_ui_set_hide_app_labels(bool on);

/* Lyrics display & multi-language splitting settings (Personalize > 歌词). */
int shelf_ui_lyrics_size(void);                  /* 0..4 (default 2 = 标准) */
void shelf_ui_set_lyrics_size(int level);
bool shelf_ui_lyrics_split_trans(void);          /* 歌词翻译分行 (default true) */
void shelf_ui_set_lyrics_split_trans(bool on);
bool shelf_ui_lyrics_smart_split(void);          /* 智能分行 (default true) */
void shelf_ui_set_lyrics_smart_split(bool on);
bool shelf_ui_lyrics_sys_lang_first(void);       /* 优先将当前系统语言作为主语言 (default true) */
void shelf_ui_set_lyrics_sys_lang_first(bool on);
bool shelf_ui_lyrics_sub_smaller(void);          /* 使副语言文字大小小于主语言文字 (default true) */
void shelf_ui_set_lyrics_sub_smaller(bool on);
bool shelf_ui_lyrics_keep_awake(void);           /* 歌词界面始终亮屏 (default true) */
void shelf_ui_set_lyrics_keep_awake(bool on);
bool shelf_ui_double_tap_wake(void);             /* 双击亮屏 (default true) */
void shelf_ui_set_double_tap_wake(bool on);
unsigned shelf_ui_lyrics_config_rev(void);

/* Data persistence: Bluetooth DAC lyrics cache settings. */
bool shelf_ui_bt_lyrics_cache_enabled(void);     /* 开启歌词缓存 (default true) */
void shelf_ui_set_bt_lyrics_cache_enabled(bool on);
int shelf_ui_bt_lyrics_cache_max(void);          /* 缓存条目数 50..1000 (default 200) */
void shelf_ui_set_bt_lyrics_cache_max(int max_entries);

/* Wi-Fi boot memory & GitHub proxy settings (Settings > WLAN > WLAN 设置). */
#define SHELF_GH_PROXY_GHPROXY_ORG 0
#define SHELF_GH_PROXY_FASTLY_JSD  1
#define SHELF_GH_PROXY_JSDELIVR    2
#define SHELF_GH_PROXY_CUSTOM      3
#define SHELF_GH_PROXY_COUNT       4
/* Legacy aliases */
#define SHELF_GH_PROXY_GHPROXY_COM SHELF_GH_PROXY_GHPROXY_ORG
#define SHELF_GH_PROXY_GHFAST      SHELF_GH_PROXY_FASTLY_JSD
#define SHELF_GH_PROXY_GHPROXY_NET SHELF_GH_PROXY_GHPROXY_ORG

bool shelf_ui_wifi_remember_state(void);
void shelf_ui_set_wifi_remember_state(bool on);
bool shelf_ui_wifi_enabled_pref(void);
void shelf_ui_set_wifi_enabled_pref(bool on);

bool shelf_ui_gh_proxy_enabled(void);
void shelf_ui_set_gh_proxy_enabled(bool on);
int shelf_ui_gh_proxy_mode(void);
void shelf_ui_set_gh_proxy_mode(int mode);
const char * shelf_ui_gh_proxy_custom(void);
void shelf_ui_set_gh_proxy_custom(const char * url);
const char * shelf_ui_gh_proxy_label(int mode);
void shelf_ui_rewrite_github_url(const char * raw_url, char * out, size_t cap);
/* Build ordered deduplicated fallback URL list (primary proxy -> healthy mirrors -> direct). */
int shelf_ui_github_url_candidates(const char * raw_url, char out[][768], int max_out);
/* Same as above, but prioritizes non-CDN live mirrors (gh-proxy/custom/direct) ahead of
 * jsDelivr so mutable @master manifests & app updates never get stuck on 24h CDN cache. */
int shelf_ui_github_fresh_candidates(const char * raw_url, char out[][768], int max_out);

/* Developer option: number of recent app UIs kept resident in RAM (0..4, default 2). */
int shelf_ui_bg_app_limit(void);
void shelf_ui_set_bg_app_limit(int limit);

bool shelf_ui_store_auto_check(void);
void shelf_ui_set_store_auto_check(bool on);

/* System appearance & language (Dark Mode + Sonix multi-language i18n). */
bool shelf_ui_dark_mode(void);
void shelf_ui_set_dark_mode(bool on);
const char * shelf_ui_lang(void);
void shelf_ui_set_lang(const char * code);

/* Input Method (IME) configuration: enabled layouts bitmask & active default.
 * Bit 0 = EN (QWERTY), Bit 1 = ZH (Pinyin), Bit 2 = FR (AZERTY),
 * Bit 3 = DE (QWERTZ), Bit 4 = RU (ЙЦУКЕН). */
#define SHELF_IME_EN    0
#define SHELF_IME_ZH    1
#define SHELF_IME_FR    2
#define SHELF_IME_DE    3
#define SHELF_IME_RU    4
#define SHELF_IME_COUNT 5

unsigned shelf_ui_ime_mask(void);
void shelf_ui_set_ime_mask(unsigned mask);
int shelf_ui_ime_default(void);
void shelf_ui_set_ime_default(int lang);

/* File Manager preferences (Files > Settings). */
int shelf_ui_files_sort(void);             /* 0=name, 1=size, 2=time */
void shelf_ui_set_files_sort(int mode);
bool shelf_ui_files_show_hidden(void);     /* show dot-files/folders (excluding .Firmware) */
void shelf_ui_set_files_show_hidden(bool on);
bool shelf_ui_files_show_system(void);     /* show .Firmware system files (requires show_hidden) */
void shelf_ui_set_files_show_system(bool on);

#endif
