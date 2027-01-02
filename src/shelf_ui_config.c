#include "shelf_ui_config.h"
#include "shelf.h"

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

static bool g_loaded;
static int g_transition_style = SHELF_UI_TRANSITION_HORIZONTAL_SMOOTH;
static int g_cover_lazy_ms = 100;
static int g_cover_prefetch_mode = SHELF_COVER_PREFETCH_VISIBLE_FIRST;
static int g_cover_prefetch_rows = 4;
static int g_cover_placeholder = SHELF_COVER_PLACEHOLDER_COLOR_GLYPH;
static char g_icon_pack[64] = "m3_tonal";
static int g_drawer_order[8] = { 0, 1, 2, 3, 4, 5, 6, 7 };
static int g_cc_style = SHELF_CC_STYLE_MERGED;
static int g_drawer_active[SHELF_DRAWER_TILE_MAX] = {
    0, 1, 2, 14, 3, 4, 5, 6, 8, 9, 10, 11
};
static int g_drawer_active_count = 12;
static char g_dock_apps[4][32] = { "music", "settings", "files", "clock" };
static bool g_perf_overlay = false;
static bool g_cover_lazy_enabled = true;
static bool g_cover_prefetch_enabled = true;
static bool g_bt_dac_show_np = true;
static bool g_bt_dac_sync = true;
static bool g_bt_remember_state = true;
static bool g_bt_show_unnamed = false;
static bool g_bt_dac_pref = false;
static bool g_bt_enabled_pref = false;
static bool g_desktop_opa = false;
static int g_desktop_blur = 45;
static bool g_hide_app_labels = false;
static int g_lyrics_size = 2;
static bool g_lyrics_split_trans = true;
static bool g_lyrics_smart_split = true;
static bool g_lyrics_sys_lang_first = true;
static bool g_lyrics_sub_smaller = true;
static bool g_lyrics_keep_awake = true;
static bool g_double_tap_wake = true;
static unsigned g_lyrics_rev = 1;
static bool g_bt_lyrics_cache_enabled = true;
static int g_bt_lyrics_cache_max = 200;
static bool g_wifi_remember_state = true;
static bool g_wifi_enabled_pref = false;
static bool g_gh_proxy_enabled = false;
static int g_gh_proxy_mode = SHELF_GH_PROXY_JSDELIVR;
static char g_gh_proxy_custom[192] = "";
static int g_bg_app_limit = 2;
static bool g_store_auto_check = true;
static bool g_dark_mode = false;
static char g_lang[16] = "zh-CN";
static unsigned g_ime_mask = (1u << SHELF_IME_EN) | (1u << SHELF_IME_ZH);
static int g_ime_default = SHELF_IME_EN;
static bool g_boot_splash = true;
static int g_files_sort = 0;
static bool g_files_show_hidden = false;
static bool g_files_show_system = false;

static bool is_valid_order(const int order[8])
{
    int seen = 0;
    for (int i = 0; i < 8; i++) {
        if (order[i] < 0 || order[i] >= 8) return false;
        if (seen & (1 << order[i])) return false;
        seen |= (1 << order[i]);
    }
    return seen == 0xFF;
}

static bool is_safe_pack_id(const char * id)
{
    if (!id || !id[0] || strlen(id) >= sizeof(g_icon_pack)) return false;
    if (strcmp(id, ".") == 0 || strcmp(id, "..") == 0) return false;
    return strchr(id, '/') == NULL && strchr(id, '\\') == NULL;
}

static void save_config(void)
{
    char path[640], tmp[650];
    shelf_path(path, sizeof(path), "/ui.cfg");
    snprintf(tmp, sizeof(tmp), "%s.tmp", path);
    FILE * f = fopen(tmp, "w");
    if (!f) {
        shelf_log("ui: cannot write %s: %s", path, strerror(errno));
        return;
    }
    fprintf(f, "# shelf ui\n");
    fprintf(f, "page_transition=%d\n", g_transition_style);
    fprintf(f, "cover_lazy_ms=%d\n", g_cover_lazy_ms);
    fprintf(f, "cover_prefetch_mode=%d\n", g_cover_prefetch_mode);
    fprintf(f, "cover_prefetch_rows=%d\n", g_cover_prefetch_rows);
    fprintf(f, "cover_placeholder=%d\n", g_cover_placeholder);
    fprintf(f, "icon_pack=%s\n", g_icon_pack);
    fprintf(f, "drawer_order=%d,%d,%d,%d,%d,%d,%d,%d\n",
            g_drawer_order[0], g_drawer_order[1], g_drawer_order[2], g_drawer_order[3],
            g_drawer_order[4], g_drawer_order[5], g_drawer_order[6], g_drawer_order[7]);
    fprintf(f, "cc_style=%d\n", g_cc_style);
    fprintf(f, "drawer_active=");
    for (int i = 0; i < g_drawer_active_count; i++)
        fprintf(f, "%s%d", i ? "," : "", g_drawer_active[i]);
    fprintf(f, "\n");
    fprintf(f, "dock_apps=%s,%s,%s,%s\n",
            g_dock_apps[0], g_dock_apps[1], g_dock_apps[2], g_dock_apps[3]);
    fprintf(f, "perf_overlay=%d\n", g_perf_overlay ? 1 : 0);
    fprintf(f, "cover_lazy_enabled=%d\n", g_cover_lazy_enabled ? 1 : 0);
    fprintf(f, "cover_prefetch_enabled=%d\n", g_cover_prefetch_enabled ? 1 : 0);
    fprintf(f, "bt_dac_show_np=%d\n", g_bt_dac_show_np ? 1 : 0);
    fprintf(f, "bt_dac_sync=%d\n", g_bt_dac_sync ? 1 : 0);
    fprintf(f, "bt_remember_state=%d\n", g_bt_remember_state ? 1 : 0);
    fprintf(f, "bt_show_unnamed=%d\n", g_bt_show_unnamed ? 1 : 0);
    fprintf(f, "bt_dac_pref=%d\n", g_bt_dac_pref ? 1 : 0);
    fprintf(f, "bt_enabled_pref=%d\n", g_bt_enabled_pref ? 1 : 0);
    fprintf(f, "desktop_opa=%d\n", g_desktop_opa ? 1 : 0);
    fprintf(f, "desktop_blur=%d\n", g_desktop_blur);
    fprintf(f, "hide_app_labels=%d\n", g_hide_app_labels ? 1 : 0);
    fprintf(f, "lyrics_size=%d\n", g_lyrics_size);
    fprintf(f, "lyrics_split_trans=%d\n", g_lyrics_split_trans ? 1 : 0);
    fprintf(f, "lyrics_smart_split=%d\n", g_lyrics_smart_split ? 1 : 0);
    fprintf(f, "lyrics_sys_lang_first=%d\n", g_lyrics_sys_lang_first ? 1 : 0);
    fprintf(f, "lyrics_sub_smaller=%d\n", g_lyrics_sub_smaller ? 1 : 0);
    fprintf(f, "lyrics_keep_awake=%d\n", g_lyrics_keep_awake ? 1 : 0);
    fprintf(f, "double_tap_wake=%d\n", g_double_tap_wake ? 1 : 0);
    fprintf(f, "bt_lyrics_cache_enabled=%d\n", g_bt_lyrics_cache_enabled ? 1 : 0);
    fprintf(f, "bt_lyrics_cache_max=%d\n", g_bt_lyrics_cache_max);
    fprintf(f, "wifi_remember_state=%d\n", g_wifi_remember_state ? 1 : 0);
    fprintf(f, "wifi_enabled_pref=%d\n", g_wifi_enabled_pref ? 1 : 0);
    fprintf(f, "gh_proxy_enabled=%d\n", g_gh_proxy_enabled ? 1 : 0);
    fprintf(f, "gh_proxy_mode=%d\n", g_gh_proxy_mode);
    fprintf(f, "gh_proxy_custom=%s\n", g_gh_proxy_custom);
    fprintf(f, "bg_app_limit=%d\n", g_bg_app_limit);
    fprintf(f, "store_auto_check=%d\n", g_store_auto_check ? 1 : 0);
    fprintf(f, "dark_mode=%d\n", g_dark_mode ? 1 : 0);
    fprintf(f, "lang=%s\n", g_lang);
    fprintf(f, "ime_mask=%u\n", g_ime_mask);
    fprintf(f, "ime_default=%d\n", g_ime_default);
    fprintf(f, "boot_splash=%d\n", g_boot_splash ? 1 : 0);
    fprintf(f, "files_sort=%d\n", g_files_sort);
    fprintf(f, "files_show_hidden=%d\n", g_files_show_hidden ? 1 : 0);
    fprintf(f, "files_show_system=%d\n", g_files_show_system ? 1 : 0);
    if (fflush(f) != 0) {
        fclose(f);
        unlink(tmp);
        return;
    }
    int fd = fileno(f);
    if (fd >= 0) fsync(fd);
    fclose(f);
    if (rename(tmp, path) != 0) unlink(tmp);
}

void shelf_ui_config_load(void)
{
    if (g_loaded) return;
    g_loaded = true;
    char path[640];
    shelf_path(path, sizeof(path), "/ui.cfg");
    FILE * f = fopen(path, "r");
    if (!f) return;
    char line[256];
    while (fgets(line, sizeof(line), f)) {
        char * nl = strpbrk(line, "\r\n");
        if (nl) *nl = '\0';
        if (strncmp(line, "page_transition=", 16) == 0) {
            int v = atoi(line + 16);
            if (v == SHELF_UI_TRANSITION_VERTICAL)
                g_transition_style = SHELF_UI_TRANSITION_VERTICAL;
            else if (v == SHELF_UI_TRANSITION_HORIZONTAL_SMOOTH)
                g_transition_style = SHELF_UI_TRANSITION_HORIZONTAL_SMOOTH;
            else
                g_transition_style = SHELF_UI_TRANSITION_HORIZONTAL;
        } else if (strncmp(line, "cover_lazy_ms=", 14) == 0) {
            int v = atoi(line + 14);
            if (v < 0) v = 0;
            if (v > 500) v = 500;
            g_cover_lazy_ms = v;
        } else if (strncmp(line, "cover_prefetch_mode=", 20) == 0) {
            int v = atoi(line + 20);
            if (v < SHELF_COVER_PREFETCH_OFF || v > SHELF_COVER_PREFETCH_LOOKAHEAD_FIRST)
                v = SHELF_COVER_PREFETCH_VISIBLE_FIRST;
            g_cover_prefetch_mode = v;
        } else if (strncmp(line, "cover_prefetch_rows=", 20) == 0) {
            int v = atoi(line + 20);
            if (v < 0) v = 0;
            if (v > 16) v = 16;
            g_cover_prefetch_rows = v;
        } else if (strncmp(line, "cover_placeholder=", 18) == 0) {
            int v = atoi(line + 18);
            g_cover_placeholder = (v == SHELF_COVER_PLACEHOLDER_GRAY_MINIMAL)
                ? SHELF_COVER_PLACEHOLDER_GRAY_MINIMAL
                : SHELF_COVER_PLACEHOLDER_COLOR_GLYPH;
        } else if (strncmp(line, "icon_pack=", 10) == 0) {
            if (is_safe_pack_id(line + 10))
                snprintf(g_icon_pack, sizeof(g_icon_pack), "%s", line + 10);
        } else if (strncmp(line, "drawer_order=", 13) == 0) {
            int ord[8];
            if (sscanf(line + 13, "%d,%d,%d,%d,%d,%d,%d,%d",
                       &ord[0], &ord[1], &ord[2], &ord[3],
                       &ord[4], &ord[5], &ord[6], &ord[7]) == 8 &&
                is_valid_order(ord)) {
                memcpy(g_drawer_order, ord, sizeof(ord));
            }
        } else if (strncmp(line, "cc_style=", 9) == 0) {
            int v = atoi(line + 9);
            g_cc_style = (v == SHELF_CC_STYLE_SPLIT) ? SHELF_CC_STYLE_SPLIT : SHELF_CC_STYLE_MERGED;
        } else if (strncmp(line, "drawer_active=", 14) == 0) {
            int tmp_ids[SHELF_DRAWER_TILE_MAX];
            int cnt = 0;
            uint32_t seen = 0;
            char buf[128];
            snprintf(buf, sizeof(buf), "%s", line + 14);
            char * save = NULL;
            for (char * tok = strtok_r(buf, ",", &save);
                 tok && cnt < SHELF_DRAWER_TILE_MAX;
                 tok = strtok_r(NULL, ",", &save)) {
                int id = atoi(tok);
                if (id < 0 || id >= SHELF_DRAWER_TILE_MAX) continue;
                if (seen & (1u << id)) continue;
                seen |= (1u << id);
                tmp_ids[cnt++] = id;
            }
            if (cnt >= 4) {
                memcpy(g_drawer_active, tmp_ids, (size_t) cnt * sizeof(int));
                g_drawer_active_count = cnt;
            }
        } else if (strncmp(line, "dock_apps=", 10) == 0) {
            char tmp[128];
            snprintf(tmp, sizeof(tmp), "%s", line + 10);
            char * save = NULL;
            char * tok = strtok_r(tmp, ",", &save);
            for (int i = 0; i < 4 && tok; i++, tok = strtok_r(NULL, ",", &save)) {
                if (tok[0] && strlen(tok) < sizeof(g_dock_apps[0]))
                    snprintf(g_dock_apps[i], sizeof(g_dock_apps[i]), "%s", tok);
            }
        } else if (strncmp(line, "perf_overlay=", 13) == 0) {
            g_perf_overlay = atoi(line + 13) != 0;
        } else if (strncmp(line, "boot_splash=", 12) == 0) {
            g_boot_splash = atoi(line + 12) != 0;
        } else if (strncmp(line, "files_sort=", 11) == 0) {
            int v = atoi(line + 11);
            if (v >= 0 && v <= 2) g_files_sort = v;
        } else if (strncmp(line, "files_show_hidden=", 18) == 0) {
            g_files_show_hidden = atoi(line + 18) != 0;
        } else if (strncmp(line, "files_show_system=", 18) == 0) {
            g_files_show_system = atoi(line + 18) != 0;
        } else if (strncmp(line, "cover_lazy_enabled=", 19) == 0) {
            g_cover_lazy_enabled = atoi(line + 19) != 0;
        } else if (strncmp(line, "cover_prefetch_enabled=", 23) == 0) {
            g_cover_prefetch_enabled = atoi(line + 23) != 0;
        } else if (strncmp(line, "bt_dac_show_np=", 15) == 0) {
            g_bt_dac_show_np = atoi(line + 15) != 0;
        } else if (strncmp(line, "bt_dac_sync=", 12) == 0) {
            g_bt_dac_sync = atoi(line + 12) != 0;
        } else if (strncmp(line, "bt_remember_state=", 18) == 0) {
            g_bt_remember_state = atoi(line + 18) != 0;
        } else if (strncmp(line, "bt_show_unnamed=", 16) == 0) {
            g_bt_show_unnamed = atoi(line + 16) != 0;
        } else if (strncmp(line, "bt_dac_pref=", 12) == 0) {
            g_bt_dac_pref = atoi(line + 12) != 0;
        } else if (strncmp(line, "bt_enabled_pref=", 16) == 0) {
            g_bt_enabled_pref = atoi(line + 16) != 0;
        } else if (strncmp(line, "desktop_opa=", 12) == 0) {
            g_desktop_opa = atoi(line + 12) != 0;
        } else if (strncmp(line, "desktop_blur=", 13) == 0) {
            int v = atoi(line + 13);
            if (v < 0) v = 0;
            if (v > 100) v = 100;
            g_desktop_blur = v;
        } else if (strncmp(line, "hide_app_labels=", 16) == 0) {
            g_hide_app_labels = atoi(line + 16) != 0;
        } else if (strncmp(line, "lyrics_size=", 12) == 0) {
            int v = atoi(line + 12);
            if (v < 0) v = 0;
            if (v > 4) v = 4;
            g_lyrics_size = v;
        } else if (strncmp(line, "lyrics_split_trans=", 19) == 0) {
            g_lyrics_split_trans = atoi(line + 19) != 0;
        } else if (strncmp(line, "lyrics_smart_split=", 19) == 0) {
            g_lyrics_smart_split = atoi(line + 19) != 0;
        } else if (strncmp(line, "lyrics_sys_lang_first=", 22) == 0) {
            g_lyrics_sys_lang_first = atoi(line + 22) != 0;
        } else if (strncmp(line, "lyrics_sub_smaller=", 19) == 0) {
            g_lyrics_sub_smaller = atoi(line + 19) != 0;
        } else if (strncmp(line, "lyrics_keep_awake=", 18) == 0) {
            g_lyrics_keep_awake = atoi(line + 18) != 0;
        } else if (strncmp(line, "double_tap_wake=", 16) == 0) {
            g_double_tap_wake = atoi(line + 16) != 0;
        } else if (strncmp(line, "bt_lyrics_cache_enabled=", 24) == 0) {
            g_bt_lyrics_cache_enabled = atoi(line + 24) != 0;
        } else if (strncmp(line, "bt_lyrics_cache_max=", 20) == 0) {
            int v = atoi(line + 20);
            if (v < 50) v = 50;
            if (v > 1000) v = 1000;
            g_bt_lyrics_cache_max = ((v + 25) / 50) * 50;
            if (g_bt_lyrics_cache_max < 50) g_bt_lyrics_cache_max = 50;
        } else if (strncmp(line, "bg_app_limit=", 13) == 0) {
            int v = atoi(line + 13);
            if (v < 0) v = 0;
            if (v > 8) v = 8;
            g_bg_app_limit = v;
            if (g_bt_lyrics_cache_max > 1000) g_bt_lyrics_cache_max = 1000;
        } else if (strncmp(line, "store_auto_check=", 17) == 0) {
            g_store_auto_check = atoi(line + 17) != 0;
        } else if (strncmp(line, "dark_mode=", 10) == 0) {
            g_dark_mode = atoi(line + 10) != 0;
        } else if (strncmp(line, "lang=", 5) == 0) {
            if (line[5] && strlen(line + 5) < sizeof(g_lang))
                snprintf(g_lang, sizeof(g_lang), "%s", line + 5);
        } else if (strncmp(line, "ime_mask=", 9) == 0) {
            unsigned m = (unsigned) strtoul(line + 9, NULL, 10) & ((1u << SHELF_IME_COUNT) - 1u);
            if (m != 0) g_ime_mask = m;
        } else if (strncmp(line, "ime_default=", 12) == 0) {
            int v = atoi(line + 12);
            if (v >= 0 && v < SHELF_IME_COUNT) g_ime_default = v;
        } else if (strncmp(line, "wifi_remember_state=", 20) == 0) {
            g_wifi_remember_state = atoi(line + 20) != 0;
        } else if (strncmp(line, "wifi_enabled_pref=", 18) == 0) {
            g_wifi_enabled_pref = atoi(line + 18) != 0;
        } else if (strncmp(line, "gh_proxy_enabled=", 17) == 0) {
            g_gh_proxy_enabled = atoi(line + 17) != 0;
        } else if (strncmp(line, "gh_proxy_mode=", 14) == 0) {
            int v = atoi(line + 14);
            if (v >= 0 && v < SHELF_GH_PROXY_COUNT) g_gh_proxy_mode = v;
        } else if (strncmp(line, "gh_proxy_custom=", 16) == 0) {
            snprintf(g_gh_proxy_custom, sizeof(g_gh_proxy_custom), "%s", line + 16);
        }
    }
    fclose(f);
}

int shelf_ui_transition_style(void)
{
    shelf_ui_config_load();
    return g_transition_style;
}

void shelf_ui_set_transition_style(int style)
{
    shelf_ui_config_load();
    if (style != SHELF_UI_TRANSITION_VERTICAL &&
        style != SHELF_UI_TRANSITION_HORIZONTAL_SMOOTH)
        style = SHELF_UI_TRANSITION_HORIZONTAL;
    if (style == g_transition_style) return;
    g_transition_style = style;
    save_config();
}

int shelf_ui_cover_lazy_ms(void)
{
    shelf_ui_config_load();
    return g_cover_lazy_enabled ? g_cover_lazy_ms : 0;
}

int shelf_ui_cover_lazy_ms_raw(void)
{
    shelf_ui_config_load();
    return g_cover_lazy_ms;
}

void shelf_ui_set_cover_lazy_ms(int ms)
{
    shelf_ui_config_load();
    if (ms < 0) ms = 0;
    if (ms > 500) ms = 500;
    if (ms == g_cover_lazy_ms) return;
    g_cover_lazy_ms = ms;
    save_config();
}

int shelf_ui_cover_prefetch_mode(void)
{
    shelf_ui_config_load();
    return g_cover_prefetch_enabled ? g_cover_prefetch_mode : SHELF_COVER_PREFETCH_OFF;
}

int shelf_ui_cover_prefetch_mode_raw(void)
{
    shelf_ui_config_load();
    return g_cover_prefetch_mode;
}

void shelf_ui_set_cover_prefetch_mode(int mode)
{
    shelf_ui_config_load();
    if (mode < SHELF_COVER_PREFETCH_OFF || mode > SHELF_COVER_PREFETCH_LOOKAHEAD_FIRST)
        mode = SHELF_COVER_PREFETCH_VISIBLE_FIRST;
    if (mode == g_cover_prefetch_mode) return;
    g_cover_prefetch_mode = mode;
    save_config();
}

int shelf_ui_cover_prefetch_rows(void)
{
    shelf_ui_config_load();
    return g_cover_prefetch_rows;
}

void shelf_ui_set_cover_prefetch_rows(int rows)
{
    shelf_ui_config_load();
    if (rows < 0) rows = 0;
    if (rows > 16) rows = 16;
    if (rows == g_cover_prefetch_rows) return;
    g_cover_prefetch_rows = rows;
    save_config();
}

int shelf_ui_cover_placeholder(void)
{
    shelf_ui_config_load();
    return g_cover_placeholder;
}

void shelf_ui_set_cover_placeholder(int style)
{
    shelf_ui_config_load();
    style = (style == SHELF_COVER_PLACEHOLDER_GRAY_MINIMAL)
        ? SHELF_COVER_PLACEHOLDER_GRAY_MINIMAL
        : SHELF_COVER_PLACEHOLDER_COLOR_GLYPH;
    if (style == g_cover_placeholder) return;
    g_cover_placeholder = style;
    save_config();
}

const char * shelf_ui_icon_pack(void)
{
    shelf_ui_config_load();
    return g_icon_pack;
}

void shelf_ui_set_icon_pack(const char * pack_id)
{
    shelf_ui_config_load();
    if (!is_safe_pack_id(pack_id)) return;
    if (strcmp(g_icon_pack, pack_id) == 0) return;
    snprintf(g_icon_pack, sizeof(g_icon_pack), "%s", pack_id);
    save_config();
}

void shelf_ui_drawer_order(int out[8])
{
    shelf_ui_config_load();
    if (out) memcpy(out, g_drawer_order, sizeof(g_drawer_order));
}

void shelf_ui_set_drawer_order(const int order[8])
{
    shelf_ui_config_load();
    if (!order || !is_valid_order(order)) return;
    if (memcmp(g_drawer_order, order, sizeof(g_drawer_order)) == 0) return;
    memcpy(g_drawer_order, order, sizeof(g_drawer_order));
    save_config();
}

int shelf_ui_cc_style(void)
{
    shelf_ui_config_load();
    return g_cc_style;
}

void shelf_ui_set_cc_style(int style)
{
    shelf_ui_config_load();
    int v = (style == SHELF_CC_STYLE_SPLIT) ? SHELF_CC_STYLE_SPLIT : SHELF_CC_STYLE_MERGED;
    if (v == g_cc_style) return;
    g_cc_style = v;
    save_config();
}

int shelf_ui_drawer_active(int out[SHELF_DRAWER_TILE_MAX])
{
    shelf_ui_config_load();
    if (out) memcpy(out, g_drawer_active, (size_t) g_drawer_active_count * sizeof(int));
    return g_drawer_active_count;
}

void shelf_ui_set_drawer_active(const int * ids, int count)
{
    shelf_ui_config_load();
    if (!ids || count < 4) return;
    if (count > SHELF_DRAWER_TILE_MAX) count = SHELF_DRAWER_TILE_MAX;
    int clean[SHELF_DRAWER_TILE_MAX];
    int n = 0;
    uint32_t seen = 0;
    for (int i = 0; i < count; i++) {
        int id = ids[i];
        if (id < 0 || id >= SHELF_DRAWER_TILE_MAX) continue;
        if (seen & (1u << id)) continue;
        seen |= (1u << id);
        clean[n++] = id;
    }
    if (n < 4) return;
    if (n == g_drawer_active_count &&
        memcmp(g_drawer_active, clean, (size_t) n * sizeof(int)) == 0)
        return;
    memcpy(g_drawer_active, clean, (size_t) n * sizeof(int));
    g_drawer_active_count = n;
    save_config();
}

void shelf_ui_dock_apps(char out[4][32])
{
    shelf_ui_config_load();
    if (out) memcpy(out, g_dock_apps, sizeof(g_dock_apps));
}

void shelf_ui_set_dock_app(int slot, const char * app_id)
{
    shelf_ui_config_load();
    if (slot < 0 || slot >= 4 || !app_id || !app_id[0]) return;
    if (strlen(app_id) >= sizeof(g_dock_apps[0])) return;
    if (strcmp(g_dock_apps[slot], app_id) == 0) return;
    snprintf(g_dock_apps[slot], sizeof(g_dock_apps[slot]), "%s", app_id);
    save_config();
}

bool shelf_ui_perf_overlay(void) { shelf_ui_config_load(); return g_perf_overlay; }
void shelf_ui_set_perf_overlay(bool on)
{
    shelf_ui_config_load();
    if (g_perf_overlay == on) return;
    g_perf_overlay = on;
    save_config();
}

bool shelf_ui_cover_lazy_enabled(void) { shelf_ui_config_load(); return g_cover_lazy_enabled; }
void shelf_ui_set_cover_lazy_enabled(bool on)
{
    shelf_ui_config_load();
    if (g_cover_lazy_enabled == on) return;
    g_cover_lazy_enabled = on;
    save_config();
}

bool shelf_ui_cover_prefetch_enabled(void) { shelf_ui_config_load(); return g_cover_prefetch_enabled; }
void shelf_ui_set_cover_prefetch_enabled(bool on)
{
    shelf_ui_config_load();
    if (g_cover_prefetch_enabled == on) return;
    g_cover_prefetch_enabled = on;
    save_config();
}

bool shelf_ui_bt_dac_show_np(void) { shelf_ui_config_load(); return g_bt_dac_show_np; }
void shelf_ui_set_bt_dac_show_np(bool on)
{
    shelf_ui_config_load();
    if (g_bt_dac_show_np == on) return;
    g_bt_dac_show_np = on;
    save_config();
}

bool shelf_ui_bt_dac_sync(void) { shelf_ui_config_load(); return g_bt_dac_sync; }
void shelf_ui_set_bt_dac_sync(bool on)
{
    shelf_ui_config_load();
    if (g_bt_dac_sync == on) return;
    g_bt_dac_sync = on;
    save_config();
}

bool shelf_ui_bt_remember_state(void) { shelf_ui_config_load(); return g_bt_remember_state; }
void shelf_ui_set_bt_remember_state(bool on)
{
    shelf_ui_config_load();
    if (g_bt_remember_state == on) return;
    g_bt_remember_state = on;
    save_config();
}

bool shelf_ui_bt_show_unnamed(void) { shelf_ui_config_load(); return g_bt_show_unnamed; }
void shelf_ui_set_bt_show_unnamed(bool on)
{
    shelf_ui_config_load();
    if (g_bt_show_unnamed == on) return;
    g_bt_show_unnamed = on;
    save_config();
}

bool shelf_ui_bt_dac_pref(void) { shelf_ui_config_load(); return g_bt_dac_pref; }
void shelf_ui_set_bt_dac_pref(bool on)
{
    shelf_ui_config_load();
    if (g_bt_dac_pref == on) return;
    g_bt_dac_pref = on;
    save_config();
}

bool shelf_ui_bt_enabled_pref(void) { shelf_ui_config_load(); return g_bt_enabled_pref; }
void shelf_ui_set_bt_enabled_pref(bool on)
{
    shelf_ui_config_load();
    if (g_bt_enabled_pref == on) return;
    g_bt_enabled_pref = on;
    save_config();
}

int shelf_ui_lyrics_size(void) { shelf_ui_config_load(); return g_lyrics_size; }
void shelf_ui_set_lyrics_size(int level)
{
    shelf_ui_config_load();
    if (level < 0) level = 0;
    if (level > 4) level = 4;
    if (g_lyrics_size == level) return;
    g_lyrics_size = level;
    g_lyrics_rev++;
    save_config();
}

bool shelf_ui_lyrics_split_trans(void) { shelf_ui_config_load(); return g_lyrics_split_trans; }
void shelf_ui_set_lyrics_split_trans(bool on)
{
    shelf_ui_config_load();
    if (g_lyrics_split_trans == on) return;
    g_lyrics_split_trans = on;
    g_lyrics_rev++;
    save_config();
}

bool shelf_ui_lyrics_smart_split(void) { shelf_ui_config_load(); return g_lyrics_smart_split; }
void shelf_ui_set_lyrics_smart_split(bool on)
{
    shelf_ui_config_load();
    if (g_lyrics_smart_split == on) return;
    g_lyrics_smart_split = on;
    g_lyrics_rev++;
    save_config();
}

bool shelf_ui_lyrics_sys_lang_first(void) { shelf_ui_config_load(); return g_lyrics_sys_lang_first; }
void shelf_ui_set_lyrics_sys_lang_first(bool on)
{
    shelf_ui_config_load();
    if (g_lyrics_sys_lang_first == on) return;
    g_lyrics_sys_lang_first = on;
    g_lyrics_rev++;
    save_config();
}

bool shelf_ui_lyrics_sub_smaller(void) { shelf_ui_config_load(); return g_lyrics_sub_smaller; }
void shelf_ui_set_lyrics_sub_smaller(bool on)
{
    shelf_ui_config_load();
    if (g_lyrics_sub_smaller == on) return;
    g_lyrics_sub_smaller = on;
    g_lyrics_rev++;
    save_config();
}

bool shelf_ui_lyrics_keep_awake(void)
{
    shelf_ui_config_load();
    return g_lyrics_keep_awake;
}

void shelf_ui_set_lyrics_keep_awake(bool on)
{
    shelf_ui_config_load();
    if (g_lyrics_keep_awake == on) return;
    g_lyrics_keep_awake = on;
    save_config();
}

bool shelf_ui_double_tap_wake(void)
{
    shelf_ui_config_load();
    return g_double_tap_wake;
}

void shelf_ui_set_double_tap_wake(bool on)
{
    shelf_ui_config_load();
    if (g_double_tap_wake == on) return;
    g_double_tap_wake = on;
    save_config();
}

unsigned shelf_ui_lyrics_config_rev(void)
{
    shelf_ui_config_load();
    return g_lyrics_rev;
}

bool shelf_ui_bt_lyrics_cache_enabled(void)
{
    shelf_ui_config_load();
    return g_bt_lyrics_cache_enabled;
}

void shelf_ui_set_bt_lyrics_cache_enabled(bool on)
{
    shelf_ui_config_load();
    if (g_bt_lyrics_cache_enabled == on) return;
    g_bt_lyrics_cache_enabled = on;
    save_config();
}

int shelf_ui_bt_lyrics_cache_max(void)
{
    shelf_ui_config_load();
    return g_bt_lyrics_cache_max;
}

void shelf_ui_set_bt_lyrics_cache_max(int max_entries)
{
    shelf_ui_config_load();
    if (max_entries < 50) max_entries = 50;
    if (max_entries > 1000) max_entries = 1000;
    max_entries = ((max_entries + 25) / 50) * 50;
    if (max_entries < 50) max_entries = 50;
    if (max_entries > 1000) max_entries = 1000;
    if (g_bt_lyrics_cache_max == max_entries) return;
    g_bt_lyrics_cache_max = max_entries;
    save_config();
}

bool shelf_ui_desktop_opa_enabled(void)
{
    shelf_ui_config_load();
    return g_desktop_opa;
}

void shelf_ui_set_desktop_opa_enabled(bool on)
{
    shelf_ui_config_load();
    if (g_desktop_opa == on) return;
    g_desktop_opa = on;
    save_config();
}

int shelf_ui_desktop_blur(void)
{
    shelf_ui_config_load();
    return g_desktop_blur;
}

void shelf_ui_set_desktop_blur(int percent)
{
    shelf_ui_config_load();
    if (percent < 0) percent = 0;
    if (percent > 100) percent = 100;
    if (g_desktop_blur == percent) return;
    g_desktop_blur = percent;
    save_config();
}

bool shelf_ui_hide_app_labels(void)
{
    shelf_ui_config_load();
    return g_hide_app_labels;
}

void shelf_ui_set_hide_app_labels(bool on)
{
    shelf_ui_config_load();
    if (g_hide_app_labels == on) return;
    g_hide_app_labels = on;
    save_config();
}

bool shelf_ui_wifi_remember_state(void)
{
    shelf_ui_config_load();
    return g_wifi_remember_state;
}

void shelf_ui_set_wifi_remember_state(bool on)
{
    shelf_ui_config_load();
    if (g_wifi_remember_state == on) return;
    g_wifi_remember_state = on;
    save_config();
}

bool shelf_ui_wifi_enabled_pref(void)
{
    shelf_ui_config_load();
    return g_wifi_enabled_pref;
}

void shelf_ui_set_wifi_enabled_pref(bool on)
{
    shelf_ui_config_load();
    if (g_wifi_enabled_pref == on) return;
    g_wifi_enabled_pref = on;
    save_config();
}

bool shelf_ui_gh_proxy_enabled(void)
{
    shelf_ui_config_load();
    return g_gh_proxy_enabled;
}

void shelf_ui_set_gh_proxy_enabled(bool on)
{
    shelf_ui_config_load();
    if (g_gh_proxy_enabled == on) return;
    g_gh_proxy_enabled = on;
    save_config();
}

int shelf_ui_gh_proxy_mode(void)
{
    shelf_ui_config_load();
    return g_gh_proxy_mode;
}

void shelf_ui_set_gh_proxy_mode(int mode)
{
    shelf_ui_config_load();
    if (mode < 0 || mode >= SHELF_GH_PROXY_COUNT) mode = SHELF_GH_PROXY_GHPROXY_COM;
    if (g_gh_proxy_mode == mode) return;
    g_gh_proxy_mode = mode;
    save_config();
}

const char * shelf_ui_gh_proxy_custom(void)
{
    shelf_ui_config_load();
    return g_gh_proxy_custom;
}

void shelf_ui_set_gh_proxy_custom(const char * url)
{
    shelf_ui_config_load();
    char clean[192] = "";
    if (url) {
        while (*url == ' ' || *url == '\t') url++;
        snprintf(clean, sizeof(clean), "%s", url);
        size_t n = strlen(clean);
        while (n > 0 && (clean[n - 1] == ' ' || clean[n - 1] == '\t' ||
                         clean[n - 1] == '\r' || clean[n - 1] == '\n'))
            clean[--n] = '\0';
    }
    if (strcmp(g_gh_proxy_custom, clean) == 0) return;
    snprintf(g_gh_proxy_custom, sizeof(g_gh_proxy_custom), "%s", clean);
    save_config();
}

const char * shelf_ui_gh_proxy_label(int mode)
{
    switch (mode) {
    case SHELF_GH_PROXY_GHPROXY_ORG: return "gh-proxy.org";
    case SHELF_GH_PROXY_FASTLY_JSD:  return "fastly.jsdelivr.net";
    case SHELF_GH_PROXY_JSDELIVR:    return "cdn.jsdelivr.net";
    case SHELF_GH_PROXY_CUSTOM:      return "自定义代理";
    default:                         return "gh-proxy.org";
    }
}

static void rewrite_github_for_mode(const char * raw_url, int mode, char * out, size_t cap)
{
    if (!out || cap == 0) return;
    out[0] = '\0';
    if (!raw_url || !raw_url[0]) return;

    bool is_raw = strncmp(raw_url, "https://raw.githubusercontent.com/", 34) == 0;
    bool is_gh = is_raw || strncmp(raw_url, "https://github.com/", 19) == 0;
    if (!is_gh) {
        snprintf(out, cap, "%s", raw_url);
        return;
    }

    if ((mode == SHELF_GH_PROXY_JSDELIVR || mode == SHELF_GH_PROXY_FASTLY_JSD) && is_raw) {
        const char * host = (mode == SHELF_GH_PROXY_FASTLY_JSD) ? "fastly.jsdelivr.net" : "cdn.jsdelivr.net";
        const char * p = raw_url + 34;
        const char * s1 = strchr(p, '/');
        const char * s2 = s1 ? strchr(s1 + 1, '/') : NULL;
        const char * s3 = s2 ? strchr(s2 + 1, '/') : NULL;
        if (s1 && s2 && s3) {
            snprintf(out, cap, "https://%s/gh/%.*s@%.*s%s",
                     host, (int) (s2 - p), p, (int) (s3 - (s2 + 1)), s2 + 1, s3);
            return;
        }
    }

    const char * prefix = "https://gh-proxy.org/";
    if (mode == SHELF_GH_PROXY_CUSTOM && g_gh_proxy_custom[0])
        prefix = g_gh_proxy_custom;

    size_t plen = strlen(prefix);
    if (plen > 0 && prefix[plen - 1] == '/')
        snprintf(out, cap, "%s%s", prefix, raw_url);
    else
        snprintf(out, cap, "%s/%s", prefix, raw_url);
}

void shelf_ui_rewrite_github_url(const char * raw_url, char * out, size_t cap)
{
    if (!out || cap == 0) return;
    out[0] = '\0';
    if (!raw_url || !raw_url[0]) return;
    shelf_ui_config_load();

    bool is_gh = (strncmp(raw_url, "https://github.com/", 19) == 0 ||
                  strncmp(raw_url, "https://raw.githubusercontent.com/", 34) == 0);
    if (!g_gh_proxy_enabled || !is_gh) {
        snprintf(out, cap, "%s", raw_url);
        return;
    }
    rewrite_github_for_mode(raw_url, g_gh_proxy_mode, out, cap);
}

static void add_candidate_uniq(char out[][768], int * count, int max_out, const char * url)
{
    if (!url || !url[0] || *count >= max_out) return;
    for (int i = 0; i < *count; i++) {
        if (strcmp(out[i], url) == 0) return;
    }
    snprintf(out[*count], 768, "%s", url);
    (*count)++;
}

int shelf_ui_github_url_candidates(const char * raw_url, char out[][768], int max_out)
{
    if (!raw_url || !raw_url[0] || !out || max_out <= 0) return 0;
    shelf_ui_config_load();
    int n = 0;
    bool is_gh = (strncmp(raw_url, "https://github.com/", 19) == 0 ||
                  strncmp(raw_url, "https://raw.githubusercontent.com/", 34) == 0);
    if (!is_gh) {
        add_candidate_uniq(out, &n, max_out, raw_url);
        return n;
    }

    char tmp[768];
    if (g_gh_proxy_enabled) {
        rewrite_github_for_mode(raw_url, g_gh_proxy_mode, tmp, sizeof(tmp));
        add_candidate_uniq(out, &n, max_out, tmp);
    } else {
        add_candidate_uniq(out, &n, max_out, raw_url);
    }

    /* Ordered healthy mainland-China mirrors fallback */
    static const int k_fallbacks[] = {
        SHELF_GH_PROXY_GHPROXY_ORG,  /* gh-proxy.org */
        SHELF_GH_PROXY_FASTLY_JSD,   /* fastly.jsdelivr.net */
        SHELF_GH_PROXY_JSDELIVR,     /* cdn.jsdelivr.net */
    };
    for (size_t i = 0; i < sizeof(k_fallbacks) / sizeof(k_fallbacks[0]); i++) {
        rewrite_github_for_mode(raw_url, k_fallbacks[i], tmp, sizeof(tmp));
        add_candidate_uniq(out, &n, max_out, tmp);
    }
    add_candidate_uniq(out, &n, max_out, raw_url);
    return n;
}

int shelf_ui_github_fresh_candidates(const char * raw_url, char out[][768], int max_out)
{
    if (!raw_url || !raw_url[0] || !out || max_out <= 0) return 0;
    shelf_ui_config_load();
    int n = 0;
    bool is_gh = (strncmp(raw_url, "https://github.com/", 19) == 0 ||
                  strncmp(raw_url, "https://raw.githubusercontent.com/", 34) == 0);
    if (!is_gh) {
        add_candidate_uniq(out, &n, max_out, raw_url);
        return n;
    }

    char tmp[768];
    if (g_gh_proxy_enabled) {
        /* Custom proxy or live gh-proxy first; avoid jsDelivr's long @master CDN cache. */
        if (g_gh_proxy_mode == SHELF_GH_PROXY_CUSTOM && g_gh_proxy_custom[0]) {
            rewrite_github_for_mode(raw_url, SHELF_GH_PROXY_CUSTOM, tmp, sizeof(tmp));
            add_candidate_uniq(out, &n, max_out, tmp);
        }
        rewrite_github_for_mode(raw_url, SHELF_GH_PROXY_GHPROXY_ORG, tmp, sizeof(tmp));
        add_candidate_uniq(out, &n, max_out, tmp);
        /* Direct raw.githubusercontent.com before CDN mirrors in case user has direct access */
        add_candidate_uniq(out, &n, max_out, raw_url);
        /* jsDelivr mirrors only as last-resort fallback */
        rewrite_github_for_mode(raw_url, SHELF_GH_PROXY_FASTLY_JSD, tmp, sizeof(tmp));
        add_candidate_uniq(out, &n, max_out, tmp);
        rewrite_github_for_mode(raw_url, SHELF_GH_PROXY_JSDELIVR, tmp, sizeof(tmp));
        add_candidate_uniq(out, &n, max_out, tmp);
    } else {
        add_candidate_uniq(out, &n, max_out, raw_url);
        rewrite_github_for_mode(raw_url, SHELF_GH_PROXY_GHPROXY_ORG, tmp, sizeof(tmp));
        add_candidate_uniq(out, &n, max_out, tmp);
        rewrite_github_for_mode(raw_url, SHELF_GH_PROXY_FASTLY_JSD, tmp, sizeof(tmp));
        add_candidate_uniq(out, &n, max_out, tmp);
        rewrite_github_for_mode(raw_url, SHELF_GH_PROXY_JSDELIVR, tmp, sizeof(tmp));
        add_candidate_uniq(out, &n, max_out, tmp);
    }
    return n;
}

int shelf_ui_bg_app_limit(void)
{
    shelf_ui_config_load();
    return g_bg_app_limit;
}

void shelf_ui_set_bg_app_limit(int limit)
{
    shelf_ui_config_load();
    if (limit < 0) limit = 0;
    if (limit > 8) limit = 8;
    if (g_bg_app_limit == limit) return;
    g_bg_app_limit = limit;
    save_config();
}

bool shelf_ui_store_auto_check(void)
{
    shelf_ui_config_load();
    return g_store_auto_check;
}

void shelf_ui_set_store_auto_check(bool on)
{
    shelf_ui_config_load();
    if (g_store_auto_check == on) return;
    g_store_auto_check = on;
    save_config();
}

bool shelf_ui_dark_mode(void)
{
    shelf_ui_config_load();
    return g_dark_mode;
}

void shelf_ui_set_dark_mode(bool on)
{
    shelf_ui_config_load();
    if (g_dark_mode == on) return;
    g_dark_mode = on;
    save_config();
}

const char * shelf_ui_lang(void)
{
    shelf_ui_config_load();
    return g_lang;
}

void shelf_ui_set_lang(const char * code)
{
    shelf_ui_config_load();
    if (!code || !code[0] || strlen(code) >= sizeof(g_lang)) return;
    if (strcmp(g_lang, code) == 0) return;
    snprintf(g_lang, sizeof(g_lang), "%s", code);
    save_config();
}

unsigned shelf_ui_ime_mask(void)
{
    shelf_ui_config_load();
    if ((g_ime_mask & ((1u << SHELF_IME_COUNT) - 1u)) == 0)
        g_ime_mask = (1u << SHELF_IME_EN) | (1u << SHELF_IME_ZH);
    return g_ime_mask;
}

void shelf_ui_set_ime_mask(unsigned mask)
{
    shelf_ui_config_load();
    mask &= ((1u << SHELF_IME_COUNT) - 1u);
    if (mask == 0) return; /* At least one input method must stay enabled */
    bool changed = (g_ime_mask != mask);
    g_ime_mask = mask;
    if ((g_ime_mask & (1u << g_ime_default)) == 0) {
        for (int i = 0; i < SHELF_IME_COUNT; i++) {
            if (g_ime_mask & (1u << i)) { g_ime_default = i; changed = true; break; }
        }
    }
    if (changed) save_config();
}

int shelf_ui_ime_default(void)
{
    shelf_ui_config_load();
    unsigned m = shelf_ui_ime_mask();
    if (g_ime_default < 0 || g_ime_default >= SHELF_IME_COUNT || !(m & (1u << g_ime_default))) {
        for (int i = 0; i < SHELF_IME_COUNT; i++) {
            if (m & (1u << i)) { g_ime_default = i; break; }
        }
    }
    return g_ime_default;
}

void shelf_ui_set_ime_default(int lang)
{
    shelf_ui_config_load();
    if (lang < 0 || lang >= SHELF_IME_COUNT) return;
    bool changed = false;
    if (!(g_ime_mask & (1u << lang))) {
        g_ime_mask |= (1u << lang);
        changed = true;
    }
    if (g_ime_default != lang) {
        g_ime_default = lang;
        changed = true;
    }
    if (changed) save_config();
}

bool shelf_ui_boot_splash(void)
{
    shelf_ui_config_load();
    return g_boot_splash;
}

void shelf_ui_set_boot_splash(bool on)
{
    shelf_ui_config_load();
    if (g_boot_splash == on) return;
    g_boot_splash = on;
    save_config();
}

int shelf_ui_files_sort(void)
{
    shelf_ui_config_load();
    return g_files_sort;
}

void shelf_ui_set_files_sort(int mode)
{
    shelf_ui_config_load();
    if (mode < 0 || mode > 2) mode = 0;
    if (g_files_sort == mode) return;
    g_files_sort = mode;
    save_config();
}

bool shelf_ui_files_show_hidden(void)
{
    shelf_ui_config_load();
    return g_files_show_hidden;
}

void shelf_ui_set_files_show_hidden(bool on)
{
    shelf_ui_config_load();
    bool changed = (g_files_show_hidden != on);
    g_files_show_hidden = on;
    if (!on && g_files_show_system) {
        g_files_show_system = false;
        changed = true;
    }
    if (changed) save_config();
}

bool shelf_ui_files_show_system(void)
{
    shelf_ui_config_load();
    return g_files_show_hidden && g_files_show_system;
}

void shelf_ui_set_files_show_system(bool on)
{
    shelf_ui_config_load();
    bool v = on && g_files_show_hidden;
    if (g_files_show_system == v) return;
    g_files_show_system = v;
    save_config();
}
