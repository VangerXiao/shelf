#define _GNU_SOURCE
#include "shelf_light.h"
#include "src/core/lv_refr.h"
#include "shelf_app_api.h"
#include "shelf_audio.h"
#include "shelf_gallery.h"
#include "shelf_image.h"
#include "shelf_ime.h"
#include "shelf_otg.h"
#include "shelf_pkg.h"
#include "shelf_services.h"
#include "shelf_tab_transition.h"
#include "shelf_ui_config.h"
#include "shelf_video.h"
#include "shelf_icon.h"

#include <ctype.h>
#include <dirent.h>
#include <errno.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <sys/statvfs.h>
#include <time.h>
#include <unistd.h>

#define FILE_MAX_ENTRIES 384
#define FILE_NAME_MAX    192

#define NAV_Y_SHOWN  676
#define NAV_Y_HIDDEN 810

enum {
    FILES_TAB_BROWSE = 0,
    FILES_TAB_SETTINGS = 1,
};

typedef struct {
    char name[FILE_NAME_MAX];
    bool dir;
    uint64_t size;
    time_t mtime;
} file_entry_t;

static lv_obj_t * g_parent;
static lv_obj_t * g_page_host;   /* transitions target */
static lv_obj_t * g_home_view;
static lv_obj_t * g_home_list;
static lv_obj_t * g_settings_view;
static lv_obj_t * g_settings_list;
static lv_obj_t * g_browse_view;
static lv_obj_t * g_list;
static lv_obj_t * g_float_back;
static lv_obj_t * g_float_add;

/* Bottom 2-Bar Navigation */
static lv_obj_t * g_nav_bar;
static lv_obj_t * g_nav_pills[2];
static lv_obj_t * g_nav_icons[2];
static lv_obj_t * g_nav_labels[2];
static int g_cur_tab = FILES_TAB_BROWSE;

/* Settings dynamic reveal controls */
static lv_obj_t * g_sort_radios[3];
static lv_obj_t * g_hid_track;
static lv_obj_t * g_hid_knob;
static lv_obj_t * g_sys_wrap;
static lv_obj_t * g_sys_track;
static lv_obj_t * g_sys_knob;
static lv_obj_t * g_settings_card;
static lv_obj_t * g_assoc_section;
static int g_assoc_base_y;

static shelf_tab_transition_t g_trans;

/* Active modal / sheet */
static lv_obj_t * g_modal;
static lv_obj_t * g_modal_card;
static bool g_modal_closing;
static char g_modal_mode; /* 'a' action sheet, 'i' details, 'r' rename, 'd' delete, 'n' new folder, 'p' pkg */
static char g_modal_path[768];
static char g_modal_name[FILE_NAME_MAX];
static int g_modal_idx = -1;
static lv_obj_t * g_modal_input;

static bool g_in_browse;
static char g_internal_root[512];
static char g_vol_root[512];
static char g_vol_name[96];
static bool g_vol_is_external;
static char g_dir[512];

static file_entry_t g_entries[FILE_MAX_ENTRIES];
static int g_entry_count;
static int g_dir_count;
static int g_file_count;

static uint32_t g_last_otg_seq;
static uint32_t g_last_otg_tick;
static uint32_t g_last_assoc_rev;
static shelf_otg_state_t g_otg_cache;

static const char * g_view_paths[160];
static char g_view_bufs[160][800];

/* Local .spkg / .sipk package installer state */
static pthread_mutex_t g_pkg_lock = PTHREAD_MUTEX_INITIALIZER;
static shelf_pkg_info_t g_pkg_info;
static char g_pkg_path[800];
static bool g_pkg_apply_after = true;
static bool g_pkg_busy;
static bool g_pkg_done;
static bool g_pkg_ok;
static uint64_t g_pkg_done_bytes;
static uint64_t g_pkg_total_bytes;
static char g_pkg_err[128];
static lv_obj_t * g_pkg_prog_wrap;
static lv_obj_t * g_pkg_prog_fill;
static lv_obj_t * g_pkg_prog_lbl;
static lv_obj_t * g_pkg_btn_row;
static lv_obj_t * g_pkg_apply_track;
static lv_obj_t * g_pkg_apply_knob;

/* ---------------- Visual & Format Helpers ---------------- */

static lv_obj_t * f_obj(lv_obj_t * parent, int x, int y, int w, int h)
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

static void anim_y_cb(void * var, int32_t v)
{
    if (var) lv_obj_set_y((lv_obj_t *) var, v);
}

static void anim_opa_cb(void * var, int32_t v)
{
    if (var) lv_obj_set_style_bg_opa((lv_obj_t *) var, (lv_opa_t) v, 0);
}

static uint32_t blend_rgb(uint32_t fg, uint32_t bg, int alpha_pct)
{
    int fr = (int) ((fg >> 16) & 0xFFu);
    int fg_ = (int) ((fg >> 8) & 0xFFu);
    int fb = (int) (fg & 0xFFu);
    int br = (int) ((bg >> 16) & 0xFFu);
    int bg_ = (int) ((bg >> 8) & 0xFFu);
    int bb = (int) (bg & 0xFFu);
    int r = (fr * alpha_pct + br * (100 - alpha_pct)) / 100;
    int g = (fg_ * alpha_pct + bg_ * (100 - alpha_pct)) / 100;
    int b = (fb * alpha_pct + bb * (100 - alpha_pct)) / 100;
    return ((uint32_t) (r & 0xFF) << 16) | ((uint32_t) (g & 0xFF) << 8) | (uint32_t) (b & 0xFF);
}

static uint32_t soft_badge_bg(uint32_t accent)
{
    return blend_rgb(accent, shelf_theme_is_dark() ? 0x1D1B22u : 0xFFFFFFu,
                     shelf_theme_is_dark() ? 24 : 16);
}

static uint32_t soft_badge_fg(uint32_t accent)
{
    if (!shelf_theme_is_dark()) return accent;
    return blend_rgb(0xFFFFFFu, accent, 32);
}

static void style_card(lv_obj_t * obj, int radius)
{
    /* Pure flat M3 tonal surface matching Settings & Gallery (no 3D drop shadow
     * or hard outline border). */
    light_surface(obj, LIGHT_SURFACE, radius);
    lv_obj_set_style_bg_color(obj, lv_color_hex(LIGHT_SELECTED), LV_STATE_PRESSED);
}

static const char * ext_of(const char * name)
{
    const char * dot = strrchr(name, '.');
    return dot ? dot : "";
}

static bool is_audio_ext(const char * name)
{
    static const char * const exts[] = {
        ".wav", ".flac", ".mp3", ".ogg", ".oga", ".aac", ".m4a", ".opus", ".aif", ".aiff", ".dsf", ".dff"
    };
    for (size_t i = 0; i < sizeof(exts) / sizeof(exts[0]); i++)
        if (strcasecmp(ext_of(name), exts[i]) == 0) return true;
    return false;
}

static void format_size(uint64_t size, char * out, size_t cap)
{
    if (size >= 1073741824ull)
        snprintf(out, cap, "%.2f GB", (double) size / 1073741824.0);
    else if (size >= 1048576ull)
        snprintf(out, cap, "%.1f MB", (double) size / 1048576.0);
    else if (size >= 1024ull)
        snprintf(out, cap, "%.1f KB", (double) size / 1024.0);
    else
        snprintf(out, cap, "%llu B", (unsigned long long) size);
}

static void format_gb(uint64_t bytes, char * out, size_t cap)
{
    if (bytes >= 1073741824ull)
        snprintf(out, cap, "%.1f GB", (double) bytes / 1073741824.0);
    else if (bytes >= 1048576ull)
        snprintf(out, cap, "%.0f MB", (double) bytes / 1048576.0);
    else
        snprintf(out, cap, "%.0f KB", (double) bytes / 1024.0);
}

static bool read_volume_space(const char * path, uint64_t * out_total, uint64_t * out_free)
{
    if (out_total) *out_total = 0;
    if (out_free) *out_free = 0;
    if (!path || !path[0]) return false;
    struct statvfs vfs;
    if (statvfs(path, &vfs) != 0 || vfs.f_blocks == 0) return false;
    uint64_t frsize = vfs.f_frsize ? (uint64_t) vfs.f_frsize : (uint64_t) vfs.f_bsize;
    if (out_total) *out_total = (uint64_t) vfs.f_blocks * frsize;
    if (out_free) *out_free = (uint64_t) vfs.f_bavail * frsize;
    return true;
}

static bool place_png_icon(lv_obj_t * parent, const char * path, int w, int h)
{
    if (!parent || !path || !path[0] || access(path, R_OK) != 0) return false;
    FILE * f = fopen(path, "rb");
    if (!f) return false;
    uint8_t hdr[24];
    size_t got = fread(hdr, 1, sizeof(hdr), f);
    fclose(f);
    if (got != 24 || hdr[0] != 0x89 || hdr[1] != 'P' || hdr[2] != 'N' || hdr[3] != 'G')
        return false;
    uint32_t pw = ((uint32_t) hdr[16] << 24) | ((uint32_t) hdr[17] << 16) |
                  ((uint32_t) hdr[18] << 8)  | (uint32_t) hdr[19];
    uint32_t ph = ((uint32_t) hdr[20] << 24) | ((uint32_t) hdr[21] << 16) |
                  ((uint32_t) hdr[22] << 8)  | (uint32_t) hdr[23];
    if (pw == 0 || ph == 0 || pw > 512 || ph > 512) return false;

    char src[660];
    snprintf(src, sizeof(src), "S:%s", path);
    lv_obj_t * img = lv_image_create(parent);
    lv_image_set_src(img, src);
    lv_obj_set_size(img, w, h);
    lv_image_set_inner_align(img, LV_IMAGE_ALIGN_CENTER);
    uint32_t dim = pw > ph ? pw : ph;
    uint32_t tdim = (uint32_t) (w < h ? w : h);
    uint32_t sc = (tdim * 256u) / dim;
    if (sc < 32u) sc = 32u;
    if (sc > 512u) sc = 512u;
    lv_image_set_scale(img, sc);
    lv_obj_center(img);
    lv_obj_clear_flag(img, LV_OBJ_FLAG_CLICKABLE);
    return true;
}

static void place_tinted_icon(lv_obj_t * parent, const char * icon_name, uint32_t fg_hex, int size)
{
    lv_obj_t * ic = shelf_icon_create(parent, icon_name, 0, 0, size);
    if (!ic) return;
    lv_obj_center(ic);
    lv_obj_set_style_image_recolor(ic, lv_color_hex(fg_hex), 0);
    lv_obj_set_style_image_recolor_opa(ic, LV_OPA_COVER, 0);
}

static int entry_cmp(const void * a, const void * b)
{
    const file_entry_t * x = (const file_entry_t *) a;
    const file_entry_t * y = (const file_entry_t *) b;
    if (x->dir != y->dir) return x->dir ? -1 : 1;
    int sort_mode = shelf_ui_files_sort();
    if (sort_mode == 1 && !x->dir && x->size != y->size)
        return x->size > y->size ? -1 : 1;
    if (sort_mode == 2 && x->mtime != y->mtime)
        return x->mtime > y->mtime ? -1 : 1;
    return strcasecmp(x->name, y->name);
}

static void format_ext_upper(const char * name, char * out, size_t cap)
{
    if (!out || cap == 0) return;
    out[0] = '\0';
    const char * dot = strrchr(name, '.');
    if (!dot || !dot[1]) return;
    size_t j = 0;
    for (const char * p = dot + 1; *p && j + 1 < cap && j < 8; p++)
        out[j++] = (char) toupper((unsigned char) *p);
    out[j] = '\0';
}

/* ---------------- Forward Declarations ---------------- */

static void refresh_home(void);
static void refresh_settings(void);
static void refresh_dir(void);
static void open_pkg_modal(const char * path);

/* ---------------- Nav Bar Animation (Music-style slide hide/show) ---------------- */

static void nav_bar_set_visible(bool show, bool animate)
{
    if (!g_nav_bar) return;
    int target = show ? NAV_Y_SHOWN : NAV_Y_HIDDEN;
    lv_anim_delete(g_nav_bar, anim_y_cb);
    if (!animate) {
        lv_obj_set_y(g_nav_bar, target);
        return;
    }
    lv_anim_t a;
    lv_anim_init(&a);
    lv_anim_set_var(&a, g_nav_bar);
    lv_anim_set_values(&a, lv_obj_get_y(g_nav_bar), target);
    lv_anim_set_duration(&a, show ? 260 : 220);
    lv_anim_set_path_cb(&a, show ? lv_anim_path_ease_out : lv_anim_path_ease_in);
    lv_anim_set_exec_cb(&a, anim_y_cb);
    lv_anim_start(&a);
}

static void nav_bar_update_active(void)
{
    for (int i = 0; i < 2; i++) {
        bool act = (i == g_cur_tab);
        if (g_nav_pills[i]) {
            lv_obj_set_style_bg_color(g_nav_pills[i], lv_color_hex(LIGHT_SELECTED), 0);
            lv_obj_set_style_bg_opa(g_nav_pills[i], act ? LV_OPA_COVER : LV_OPA_TRANSP, 0);
        }
        if (g_nav_icons[i]) {
            lv_obj_set_style_image_recolor(g_nav_icons[i], lv_color_hex(LIGHT_INK), 0);
            lv_obj_set_style_image_recolor_opa(g_nav_icons[i], LV_OPA_COVER, 0);
        }
        if (g_nav_labels[i]) {
            lv_obj_set_style_text_color(g_nav_labels[i], lv_color_hex(LIGHT_INK), 0);
        }
    }
}

/* ---------------- Modal & Music-Style Bottom Sheet Lifecycle ---------------- */

static void close_modal_immediate(void)
{
    g_modal_closing = false;
    if (g_modal_card) {
        lv_anim_delete(g_modal_card, anim_y_cb);
        g_modal_card = NULL;
    }
    if (g_modal) {
        lv_anim_delete(g_modal, anim_opa_cb);
        lv_obj_delete(g_modal);
        g_modal = NULL;
    }
    g_modal_input = NULL;
    g_modal_mode = 0;
    g_modal_idx = -1;
    g_modal_path[0] = '\0';
    g_modal_name[0] = '\0';
}

static void modal_close_done_cb(lv_anim_t * a)
{
    (void) a;
    close_modal_immediate();
}

static void close_modal_anim(void)
{
    if (!g_modal) return;
    if (g_modal_closing) return;
    if ((g_modal_mode == 'a' || g_modal_mode == 'i') && g_modal_card) {
        g_modal_closing = true;
        lv_anim_delete(g_modal_card, anim_y_cb);
        lv_anim_delete(g_modal, anim_opa_cb);

        lv_anim_t ay;
        lv_anim_init(&ay);
        lv_anim_set_var(&ay, g_modal_card);
        lv_anim_set_values(&ay, lv_obj_get_y(g_modal_card), SHELF_H + 12);
        lv_anim_set_duration(&ay, 180);
        lv_anim_set_path_cb(&ay, lv_anim_path_ease_in);
        lv_anim_set_exec_cb(&ay, anim_y_cb);
        lv_anim_set_completed_cb(&ay, modal_close_done_cb);
        lv_anim_start(&ay);

        lv_anim_t ao;
        lv_anim_init(&ao);
        lv_anim_set_var(&ao, g_modal);
        lv_anim_set_values(&ao, lv_obj_get_style_bg_opa(g_modal, 0), 0);
        lv_anim_set_duration(&ao, 160);
        lv_anim_set_path_cb(&ao, lv_anim_path_ease_in);
        lv_anim_set_exec_cb(&ao, anim_opa_cb);
        lv_anim_start(&ao);
        return;
    }
    close_modal_immediate();
}

static void modal_cancel_cb(lv_event_t * e)
{
    lv_event_stop_bubbling(e);
    if (g_modal_mode == 'p' && g_pkg_busy) return;
    close_modal_anim();
}

static void modal_backdrop_cb(lv_event_t * e)
{
    (void) e;
    if (g_modal_mode == 'p' && g_pkg_busy) return;
    close_modal_anim();
}

static void modal_card_swallow_cb(lv_event_t * e)
{
    lv_event_stop_bubbling(e);
}

/* ---------------- File Opening Logic ---------------- */

static void open_audio_file(const char * path)
{
    shelf_audio_track_t * tracks = NULL;
    int count = 0;
    shelf_audio_read_list(&tracks, &count);
    int found = -1;
    for (int i = 0; i < count; i++) {
        if (strcmp(tracks[i].path, path) == 0) { found = i; break; }
    }
    char msg[256];
    if (found >= 0) {
        shelf_audio_command("play %d", found);
        snprintf(msg, sizeof(msg), "%s %s", TR("正在播放："), tracks[found].title);
    } else {
        const char * base = strrchr(path, '/');
        base = base ? base + 1 : path;
        shelf_audio_command("play_path %s", path);
        snprintf(msg, sizeof(msg), "%s %s", TR("正在播放："), base);
    }
    shelf_audio_free_list(tracks, count);
    shelf_ui_toast(msg, 1800);
}

static bool entry_can_open(const file_entry_t * en, char * out_handler, size_t hcap)
{
    if (out_handler && hcap > 0) out_handler[0] = '\0';
    if (!en) return false;
    if (en->dir) return true;
    if (shelf_pkg_kind_from_name(en->name) != SHELF_PKG_NONE) return true;
    if (is_audio_ext(en->name)) return true;
    if (shelf_video_is_supported(en->name)) return true;
    if (shelf_image_ext_supported(en->name)) return true;
    const shelf_file_assoc_t * assoc = shelf_file_assoc_find(en->name);
    if (assoc) {
        if (out_handler && hcap > 0) {
            int idx = shelf_app_find(assoc->app_id);
            const char * nm = idx >= 0 ? shelf_i18n_app_name(g_apps[idx].id, g_apps[idx].name)
                                       : assoc->label;
            snprintf(out_handler, hcap, "%s", nm);
        }
        return true;
    }
    return false;
}

static void navigate_dir_animated(const char * next_dir, int dir_sign)
{
    if (!next_dir || !next_dir[0] || !g_page_host) return;
    shelf_tab_transition_prepare(&g_trans, g_page_host);
    snprintf(g_dir, sizeof(g_dir), "%s", next_dir);
    refresh_dir();
    shelf_tab_transition_enter(&g_trans, g_page_host, dir_sign);
    if (g_float_back) lv_obj_move_foreground(g_float_back);
    if (g_float_add) lv_obj_move_foreground(g_float_add);
    shelf_ui_raise_home_bar();
}

static void open_entry_at(int idx)
{
    if (idx < 0 || idx >= g_entry_count) return;
    const file_entry_t * en = &g_entries[idx];
    char path[800];
    snprintf(path, sizeof(path), "%s/%s", g_dir, en->name);
    if (en->dir) {
        navigate_dir_animated(path, 1);
        return;
    }
    if (shelf_pkg_kind_from_name(en->name) != SHELF_PKG_NONE) {
        open_pkg_modal(path);
    } else if (is_audio_ext(en->name)) {
        open_audio_file(path);
    } else if (shelf_video_is_supported(path)) {
        if (!shelf_video_launch(path))
            shelf_ui_toast(TR("无法启动视频播放器"), 1800);
    } else if (shelf_image_ext_supported(en->name)) {
        int npaths = 0, cur = 0;
        for (int i = 0; i < g_entry_count && npaths < 160; i++) {
            if (g_entries[i].dir || !shelf_image_ext_supported(g_entries[i].name)) continue;
            int n = snprintf(g_view_bufs[npaths], sizeof(g_view_bufs[npaths]), "%s/%s",
                             g_dir, g_entries[i].name);
            if (n <= 0 || n >= (int) sizeof(g_view_bufs[npaths])) continue;
            g_view_paths[npaths] = g_view_bufs[npaths];
            if (i == idx) cur = npaths;
            npaths++;
        }
        if (npaths > 0) {
            shelf_gallery_open_viewer(g_view_paths, npaths, cur);
        } else {
            const char * one[1] = { path };
            shelf_gallery_open_viewer(one, 1, 0);
        }
    } else if (shelf_file_assoc_open_file(path)) {
        /* Handled and launched by the registered third-party app. */
    } else {
        shelf_ui_toast(TR("此文件类型暂不支持打开"), 1800);
    }
}

/* ---------------- Local Package Installer Modal (.spkg / .sipk) ---------------- */

static void pkg_apply_toggle_cb(lv_event_t * e)
{
    lv_event_stop_bubbling(e);
    if (g_pkg_busy) return;
    g_pkg_apply_after = !g_pkg_apply_after;
    if (g_pkg_apply_track) {
        lv_obj_set_style_bg_color(g_pkg_apply_track,
            lv_color_hex(g_pkg_apply_after ? LIGHT_PRIMARY : LIGHT_SWITCH_OFF), 0);
    }
    if (g_pkg_apply_knob) {
        lv_obj_set_x(g_pkg_apply_knob, g_pkg_apply_after ? 23 : 3);
    }
}

static void pkg_progress_cb(uint64_t done, uint64_t total, void * user)
{
    (void) user;
    pthread_mutex_lock(&g_pkg_lock);
    g_pkg_done_bytes = done;
    g_pkg_total_bytes = total > 0 ? total : 1;
    pthread_mutex_unlock(&g_pkg_lock);
}

static void * pkg_install_thread(void * arg)
{
    (void) arg;
    char err[128] = "";
    bool ok = shelf_pkg_install(g_pkg_path, &g_pkg_info, pkg_progress_cb, NULL,
                                err, sizeof(err));
    pthread_mutex_lock(&g_pkg_lock);
    g_pkg_ok = ok;
    snprintf(g_pkg_err, sizeof(g_pkg_err), "%s", err);
    g_pkg_busy = false;
    g_pkg_done = true;
    pthread_mutex_unlock(&g_pkg_lock);
    return NULL;
}

static void pkg_install_confirm_cb(lv_event_t * e)
{
    lv_event_stop_bubbling(e);
    if (g_pkg_busy) return;
    pthread_mutex_lock(&g_pkg_lock);
    g_pkg_busy = true;
    g_pkg_done = false;
    g_pkg_ok = false;
    g_pkg_done_bytes = 0;
    g_pkg_total_bytes = g_pkg_info.total_bytes > 0 ? g_pkg_info.total_bytes : g_pkg_info.archive_bytes;
    g_pkg_err[0] = '\0';
    pthread_mutex_unlock(&g_pkg_lock);

    if (g_pkg_btn_row) lv_obj_add_flag(g_pkg_btn_row, LV_OBJ_FLAG_HIDDEN);
    if (g_pkg_prog_wrap) lv_obj_remove_flag(g_pkg_prog_wrap, LV_OBJ_FLAG_HIDDEN);

    pthread_t th;
    pthread_attr_t attr;
    pthread_attr_init(&attr);
    pthread_attr_setdetachstate(&attr, PTHREAD_CREATE_DETACHED);
    pthread_attr_setstacksize(&attr, 256u * 1024u);
    if (pthread_create(&th, &attr, pkg_install_thread, NULL) != 0) {
        pthread_mutex_lock(&g_pkg_lock);
        g_pkg_busy = false;
        g_pkg_done = true;
        g_pkg_ok = false;
        snprintf(g_pkg_err, sizeof(g_pkg_err), "%s", TR("解压安装失败"));
        pthread_mutex_unlock(&g_pkg_lock);
    }
    pthread_attr_destroy(&attr);
}

static void open_pkg_modal(const char * path)
{
    if (!path || !g_parent) return;
    shelf_pkg_info_t info;
    char err[128] = "";
    if (!shelf_pkg_inspect(path, &info, err, sizeof(err))) {
        shelf_ui_toast(err[0] ? err : TR("无法读取安装包"), 2000);
        return;
    }

    close_modal_immediate();
    shelf_ime_hide();
    g_modal_mode = 'p';
    g_pkg_info = info;
    snprintf(g_pkg_path, sizeof(g_pkg_path), "%s", path);
    g_pkg_apply_after = true;
    g_pkg_busy = false;
    g_pkg_done = false;
    g_pkg_prog_wrap = NULL;
    g_pkg_prog_fill = NULL;
    g_pkg_prog_lbl = NULL;
    g_pkg_btn_row = NULL;
    g_pkg_apply_track = NULL;
    g_pkg_apply_knob = NULL;

    bool is_pack = (info.kind == SHELF_PKG_ICON_PACK);
    int card_h = is_pack ? 386 : 320;
    int card_y = (SHELF_H - card_h) / 2;

    g_modal = f_obj(g_parent, 0, 0, SHELF_W, SHELF_H);
    lv_obj_add_flag(g_modal, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_bg_color(g_modal, lv_color_black(), 0);
    lv_obj_set_style_bg_opa(g_modal, 130, 0);
    lv_obj_add_event_cb(g_modal, modal_backdrop_cb, LV_EVENT_SHORT_CLICKED, NULL);

    lv_obj_t * card = f_obj(g_modal, 28, card_y, 424, card_h);
    lv_obj_add_flag(card, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(card, LV_OBJ_FLAG_GESTURE_BUBBLE);
    light_surface(card, LIGHT_CARD, 28);
    if (shelf_theme_is_dark()) {
        lv_obj_set_style_border_width(card, 1, 0);
        lv_obj_set_style_border_color(card, lv_color_hex(LIGHT_BORDER), 0);
        lv_obj_set_style_border_opa(card, LV_OPA_COVER, 0);
    }
    lv_obj_add_event_cb(card, modal_card_swallow_cb, LV_EVENT_SHORT_CLICKED, NULL);

    lv_obj_t * ic = f_obj(card, 22, 22, 52, 52);
    lv_obj_set_style_bg_color(ic, lv_color_hex(is_pack ? 0x9C4F96 : LIGHT_PRIMARY), 0);
    lv_obj_set_style_bg_opa(ic, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(ic, 16, 0);
    place_tinted_icon(ic, is_pack ? "palette" : "inventory_2", 0xFFFFFFu, 24);

    lv_obj_t * tl = lv_label_create(card);
    lv_label_set_text(tl, info.name);
    set_font(tl, g_font_24 ? g_font_24 : g_font_18);
    lv_label_set_long_mode(tl, LV_LABEL_LONG_MODE_DOTS);
    lv_obj_set_style_text_color(tl, lv_color_hex(LIGHT_INK), 0);
    lv_obj_set_pos(tl, 88, 22);
    lv_obj_set_size(tl, 314, 30);

    lv_obj_t * sub = lv_label_create(card);
    lv_label_set_text(sub, is_pack ? TR("AriaOS 图标包 (.sipk)") : TR("AriaOS 应用包 (.spkg)"));
    set_font(sub, g_font_14);
    lv_obj_set_style_text_color(sub, lv_color_hex(LIGHT_ACCENT), 0);
    lv_obj_set_pos(sub, 88, 54);

    lv_obj_t * ibox = f_obj(card, 18, 92, 388, 134);
    light_surface(ibox, LIGHT_SURFACE, 20);

    char sz_str[48];
    format_size(info.total_bytes > 0 ? info.total_bytes : info.archive_bytes, sz_str, sizeof(sz_str));
    char ver_str[48];
    snprintf(ver_str, sizeof(ver_str), "v%s", info.version);
    const char * keys[3] = { "ID", TR("版本"), TR("解压大小") };
    const char * vals[3] = { info.id, ver_str, sz_str };
    for (int i = 0; i < 3; i++) {
        int ry = 12 + i * 42;
        lv_obj_t * kl = lv_label_create(ibox);
        lv_label_set_text(kl, keys[i]);
        set_font(kl, g_font_14);
        lv_obj_set_style_text_color(kl, lv_color_hex(LIGHT_MUTED), 0);
        lv_obj_set_pos(kl, 18, ry);

        lv_obj_t * vl = lv_label_create(ibox);
        lv_label_set_text(vl, vals[i]);
        set_font(vl, g_font_14);
        lv_label_set_long_mode(vl, LV_LABEL_LONG_MODE_DOTS);
        lv_obj_set_style_text_align(vl, LV_TEXT_ALIGN_RIGHT, 0);
        lv_obj_set_style_text_color(vl, lv_color_hex(LIGHT_INK), 0);
        lv_obj_set_pos(vl, 140, ry);
        lv_obj_set_size(vl, 230, 22);

        if (i < 2) {
            lv_obj_t * sep = f_obj(ibox, 18, ry + 30, 352, 1);
            lv_obj_set_style_bg_color(sep, lv_color_hex(LIGHT_BORDER), 0);
            lv_obj_set_style_bg_opa(sep, LV_OPA_COVER, 0);
        }
    }

    int cur_y = 238;
    if (is_pack) {
        lv_obj_t * arow = f_obj(card, 18, cur_y, 388, 56);
        light_surface(arow, LIGHT_SURFACE, 18);
        lv_obj_add_flag(arow, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_clear_flag(arow, LV_OBJ_FLAG_GESTURE_BUBBLE);
        lv_obj_add_event_cb(arow, pkg_apply_toggle_cb, LV_EVENT_SHORT_CLICKED, NULL);
        lv_obj_t * al = lv_label_create(arow);
        lv_label_set_text(al, TR("安装后立即应用"));
        set_font(al, g_font_14);
        lv_obj_set_style_text_color(al, lv_color_hex(LIGHT_INK), 0);
        lv_obj_set_pos(al, 18, 18);

        g_pkg_apply_track = f_obj(arow, 320, 12, 52, 32);
        lv_obj_set_style_bg_color(g_pkg_apply_track, lv_color_hex(LIGHT_PRIMARY), 0);
        lv_obj_set_style_bg_opa(g_pkg_apply_track, LV_OPA_COVER, 0);
        lv_obj_set_style_radius(g_pkg_apply_track, 16, 0);
        g_pkg_apply_knob = f_obj(g_pkg_apply_track, 23, 3, 26, 26);
        lv_obj_set_style_bg_color(g_pkg_apply_knob, lv_color_white(), 0);
        lv_obj_set_style_bg_opa(g_pkg_apply_knob, LV_OPA_COVER, 0);
        lv_obj_set_style_radius(g_pkg_apply_knob, 13, 0);
        cur_y += 68;
    }

    g_pkg_prog_wrap = f_obj(card, 18, cur_y, 388, 54);
    lv_obj_t * track = f_obj(g_pkg_prog_wrap, 0, 8, 388, 10);
    lv_obj_set_style_bg_color(track, lv_color_hex(LIGHT_SELECTED), 0);
    lv_obj_set_style_bg_opa(track, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(track, 5, 0);
    g_pkg_prog_fill = f_obj(track, 0, 0, 16, 10);
    lv_obj_set_style_bg_color(g_pkg_prog_fill, lv_color_hex(LIGHT_PRIMARY), 0);
    lv_obj_set_style_bg_opa(g_pkg_prog_fill, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(g_pkg_prog_fill, 5, 0);
    g_pkg_prog_lbl = lv_label_create(g_pkg_prog_wrap);
    lv_label_set_text(g_pkg_prog_lbl, TR("正在安装…"));
    set_font(g_pkg_prog_lbl, g_font_14);
    lv_obj_set_style_text_color(g_pkg_prog_lbl, lv_color_hex(LIGHT_ACCENT), 0);
    lv_obj_set_pos(g_pkg_prog_lbl, 0, 26);
    lv_obj_add_flag(g_pkg_prog_wrap, LV_OBJ_FLAG_HIDDEN);

    g_pkg_btn_row = f_obj(card, 18, cur_y + 4, 388, 50);
    lv_obj_t * cancel = f_obj(g_pkg_btn_row, 0, 0, 186, 48);
    lv_obj_add_flag(cancel, LV_OBJ_FLAG_CLICKABLE);
    light_surface(cancel, LIGHT_SURFACE, 24);
    lv_obj_set_style_bg_color(cancel, lv_color_hex(LIGHT_SELECTED), LV_STATE_PRESSED);
    lv_obj_add_event_cb(cancel, modal_cancel_cb, LV_EVENT_SHORT_CLICKED, NULL);
    lv_obj_t * cl = lv_label_create(cancel);
    lv_label_set_text(cl, TR("取消"));
    set_font(cl, g_font_18 ? g_font_18 : g_font_14);
    lv_obj_set_style_text_color(cl, lv_color_hex(LIGHT_INK), 0);
    lv_obj_center(cl);

    lv_obj_t * inst = f_obj(g_pkg_btn_row, 202, 0, 186, 48);
    lv_obj_add_flag(inst, LV_OBJ_FLAG_CLICKABLE);
    light_surface(inst, LIGHT_PRIMARY, 24);
    lv_obj_set_style_opa(inst, 210, LV_STATE_PRESSED);
    lv_obj_add_event_cb(inst, pkg_install_confirm_cb, LV_EVENT_SHORT_CLICKED, NULL);
    lv_obj_t * il = lv_label_create(inst);
    lv_label_set_text(il, TR("安装"));
    set_font(il, g_font_18 ? g_font_18 : g_font_14);
    lv_obj_set_style_text_color(il, lv_color_white(), 0);
    lv_obj_center(il);
    shelf_ui_raise_home_bar();
}

/* ---------------- Rename / New Folder / Delete Modals ---------------- */

static void modal_confirm_cb(lv_event_t * e)
{
    lv_event_stop_bubbling(e);
    if (g_modal_mode == 'd') {
        if (unlink(g_modal_path) == 0) {
            shelf_ui_toast(TR("已删除"), 1600);
        } else if (rmdir(g_modal_path) == 0) {
            shelf_ui_toast(TR("已删除文件夹"), 1600);
        } else {
            shelf_ui_toast(TR("无法删除（文件夹可能不为空）"), 2000);
        }
        close_modal_immediate();
        refresh_dir();
        return;
    }
    const char * name = g_modal_input ? lv_textarea_get_text(g_modal_input) : "";
    if (!name || !name[0] || strchr(name, '/') || strchr(name, '\\') ||
        strcmp(name, ".") == 0 || strcmp(name, "..") == 0) {
        shelf_ui_toast(TR("名称无效"), 1600);
        return;
    }
    char target[800];
    if (g_modal_mode == 'n') {
        snprintf(target, sizeof(target), "%s/%s", g_dir, name);
        if (mkdir(target, 0755) == 0) shelf_ui_toast(TR("已新建文件夹"), 1600);
        else shelf_ui_toast(TR("新建失败"), 1800);
    } else if (g_modal_mode == 'r') {
        char parent_path[768];
        snprintf(parent_path, sizeof(parent_path), "%s", g_modal_path);
        char * slash = strrchr(parent_path, '/');
        if (slash) {
            *slash = '\0';
            snprintf(target, sizeof(target), "%s/%s", parent_path, name);
            if (rename(g_modal_path, target) == 0) shelf_ui_toast(TR("已重命名"), 1600);
            else shelf_ui_toast(TR("重命名失败"), 1800);
        }
    }
    close_modal_immediate();
    refresh_dir();
}

static void open_input_modal(char mode, const char * path, const char * prompt, const char * initial)
{
    close_modal_immediate();
    shelf_ime_hide();
    g_modal_mode = mode;
    if (path) snprintf(g_modal_path, sizeof(g_modal_path), "%s", path);

    g_modal = f_obj(g_parent, 0, 0, SHELF_W, SHELF_H);
    lv_obj_add_flag(g_modal, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_bg_color(g_modal, lv_color_black(), 0);
    lv_obj_set_style_bg_opa(g_modal, 125, 0);
    lv_obj_add_event_cb(g_modal, modal_backdrop_cb, LV_EVENT_SHORT_CLICKED, NULL);

    lv_obj_t * card = f_obj(g_modal, 28, 152, 424, 206);
    lv_obj_add_flag(card, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(card, LV_OBJ_FLAG_GESTURE_BUBBLE);
    light_surface(card, LIGHT_CARD, 28);
    lv_obj_set_style_shadow_width(card, 28, 0);
    lv_obj_set_style_shadow_color(card, lv_color_black(), 0);
    lv_obj_set_style_shadow_opa(card, 48, 0);
    lv_obj_add_event_cb(card, modal_card_swallow_cb, LV_EVENT_SHORT_CLICKED, NULL);

    lv_obj_t * p = lv_label_create(card);
    lv_label_set_text(p, TR(prompt));
    set_font(p, g_font_18 ? g_font_18 : g_font_14);
    lv_obj_set_style_text_color(p, lv_color_hex(LIGHT_INK), 0);
    lv_obj_set_pos(p, 22, 20);

    g_modal_input = lv_textarea_create(card);
    lv_obj_set_pos(g_modal_input, 20, 62);
    lv_obj_set_size(g_modal_input, 384, 52);
    lv_textarea_set_one_line(g_modal_input, true);
    lv_textarea_set_max_length(g_modal_input, 120);
    light_input(g_modal_input, 16);
    set_font(g_modal_input, g_font_18 ? g_font_18 : g_font_14);
    lv_obj_set_style_pad_hor(g_modal_input, 14, 0);
    lv_obj_set_style_pad_ver(g_modal_input, 13, 0);
    if (initial && initial[0]) lv_textarea_set_text(g_modal_input, initial);

    lv_obj_t * cancel = f_obj(card, 20, 136, 184, 48);
    lv_obj_add_flag(cancel, LV_OBJ_FLAG_CLICKABLE);
    light_surface(cancel, LIGHT_SURFACE, 24);
    lv_obj_set_style_bg_color(cancel, lv_color_hex(LIGHT_SELECTED), LV_STATE_PRESSED);
    lv_obj_add_event_cb(cancel, modal_cancel_cb, LV_EVENT_SHORT_CLICKED, NULL);
    lv_obj_t * cl = lv_label_create(cancel);
    lv_label_set_text(cl, TR("取消"));
    set_font(cl, g_font_14);
    lv_obj_set_style_text_color(cl, lv_color_hex(LIGHT_INK), 0);
    lv_obj_center(cl);

    lv_obj_t * ok = f_obj(card, 220, 136, 184, 48);
    lv_obj_add_flag(ok, LV_OBJ_FLAG_CLICKABLE);
    light_surface(ok, LIGHT_PRIMARY, 24);
    lv_obj_set_style_opa(ok, 210, LV_STATE_PRESSED);
    lv_obj_add_event_cb(ok, modal_confirm_cb, LV_EVENT_SHORT_CLICKED, NULL);
    lv_obj_t * ol = lv_label_create(ok);
    lv_label_set_text(ol, TR("确定"));
    set_font(ol, g_font_14);
    lv_obj_set_style_text_color(ol, lv_color_white(), 0);
    lv_obj_center(ol);

    shelf_ime_show(g_modal_input);
    shelf_ui_raise_home_bar();
}

static void open_delete_modal(const char * path, const char * name)
{
    close_modal_immediate();
    shelf_ime_hide();
    g_modal_mode = 'd';
    snprintf(g_modal_path, sizeof(g_modal_path), "%s", path);

    g_modal = f_obj(g_parent, 0, 0, SHELF_W, SHELF_H);
    lv_obj_add_flag(g_modal, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_bg_color(g_modal, lv_color_black(), 0);
    lv_obj_set_style_bg_opa(g_modal, 125, 0);
    lv_obj_add_event_cb(g_modal, modal_backdrop_cb, LV_EVENT_SHORT_CLICKED, NULL);

    lv_obj_t * card = f_obj(g_modal, 36, 278, 408, 200);
    lv_obj_add_flag(card, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(card, LV_OBJ_FLAG_GESTURE_BUBBLE);
    light_surface(card, LIGHT_CARD, 28);
    lv_obj_set_style_shadow_width(card, 28, 0);
    lv_obj_set_style_shadow_color(card, lv_color_black(), 0);
    lv_obj_set_style_shadow_opa(card, 48, 0);
    lv_obj_add_event_cb(card, modal_card_swallow_cb, LV_EVENT_SHORT_CLICKED, NULL);

    lv_obj_t * t = lv_label_create(card);
    lv_label_set_text(t, TR("确认删除？"));
    set_font(t, g_font_24 ? g_font_24 : g_font_18);
    lv_obj_set_style_text_color(t, lv_color_hex(LIGHT_INK), 0);
    lv_obj_set_pos(t, 24, 24);

    lv_obj_t * s = lv_label_create(card);
    lv_label_set_text(s, name ? name : "");
    set_font(s, g_font_14);
    lv_obj_set_style_text_color(s, lv_color_hex(LIGHT_MUTED), 0);
    lv_label_set_long_mode(s, LV_LABEL_LONG_MODE_DOTS);
    lv_obj_set_pos(s, 24, 66);
    lv_obj_set_size(s, 360, 24);

    lv_obj_t * cancel = f_obj(card, 24, 124, 172, 48);
    lv_obj_add_flag(cancel, LV_OBJ_FLAG_CLICKABLE);
    light_surface(cancel, LIGHT_SURFACE, 24);
    lv_obj_set_style_bg_color(cancel, lv_color_hex(LIGHT_SELECTED), LV_STATE_PRESSED);
    lv_obj_add_event_cb(cancel, modal_cancel_cb, LV_EVENT_SHORT_CLICKED, NULL);
    lv_obj_t * cl = lv_label_create(cancel);
    lv_label_set_text(cl, TR("取消"));
    set_font(cl, g_font_14);
    lv_obj_set_style_text_color(cl, lv_color_hex(LIGHT_INK), 0);
    lv_obj_center(cl);

    lv_obj_t * del = f_obj(card, 212, 124, 172, 48);
    lv_obj_add_flag(del, LV_OBJ_FLAG_CLICKABLE);
    light_surface(del, LIGHT_ERROR, 24);
    lv_obj_set_style_opa(del, 210, LV_STATE_PRESSED);
    lv_obj_add_event_cb(del, modal_confirm_cb, LV_EVENT_SHORT_CLICKED, NULL);
    lv_obj_t * dl = lv_label_create(del);
    lv_label_set_text(dl, TR("删除"));
    set_font(dl, g_font_14);
    lv_obj_set_style_text_color(dl, lv_color_white(), 0);
    lv_obj_center(dl);
    shelf_ui_raise_home_bar();
}

/* ---------------- Music-Style Bottom Cards (Action Sheet & Details) ---------------- */

static lv_obj_t * create_music_style_sheet(char mode, int card_h)
{
    close_modal_immediate();
    shelf_ime_hide();
    g_modal_mode = mode;

    g_modal = f_obj(g_parent, 0, 0, SHELF_W, SHELF_H);
    lv_obj_set_style_bg_color(g_modal, lv_color_black(), 0);
    lv_obj_set_style_bg_opa(g_modal, 0, 0);
    lv_obj_add_flag(g_modal, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(g_modal, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_add_event_cb(g_modal, modal_backdrop_cb, LV_EVENT_SHORT_CLICKED, NULL);

    int target_y = SHELF_H - card_h - 28;
    g_modal_card = f_obj(g_modal, 12, SHELF_H, 456, card_h);
    light_surface(g_modal_card, LIGHT_CARD, 28);
    lv_obj_set_style_shadow_width(g_modal_card, 28, 0);
    lv_obj_set_style_shadow_color(g_modal_card, lv_color_black(), 0);
    lv_obj_set_style_shadow_opa(g_modal_card, 48, 0);
    lv_obj_set_style_shadow_ofs_y(g_modal_card, -2, 0);
    lv_obj_add_flag(g_modal_card, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(g_modal_card, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_add_event_cb(g_modal_card, modal_card_swallow_cb, LV_EVENT_SHORT_CLICKED, NULL);

    lv_obj_t * handle = f_obj(g_modal_card, 210, 12, 36, 4);
    light_surface(handle, LIGHT_BORDER, 2);

    lv_anim_t ay;
    lv_anim_init(&ay);
    lv_anim_set_var(&ay, g_modal_card);
    lv_anim_set_values(&ay, SHELF_H, target_y);
    lv_anim_set_duration(&ay, 220);
    lv_anim_set_path_cb(&ay, lv_anim_path_ease_out);
    lv_anim_set_exec_cb(&ay, anim_y_cb);
    lv_anim_start(&ay);

    lv_anim_t ao;
    lv_anim_init(&ao);
    lv_anim_set_var(&ao, g_modal);
    lv_anim_set_values(&ao, 0, 115);
    lv_anim_set_duration(&ao, 180);
    lv_anim_set_path_cb(&ao, lv_anim_path_ease_out);
    lv_anim_set_exec_cb(&ao, anim_opa_cb);
    lv_anim_start(&ao);

    return g_modal_card;
}

static void open_details_sheet(int idx)
{
    if (idx < 0 || idx >= g_entry_count) return;
    const file_entry_t * en = &g_entries[idx];
    char full[768];
    snprintf(full, sizeof(full), "%s/%s", g_dir, en->name);
    char sz[48], mtime_str[48] = "--", handler_str[64] = "";
    if (en->dir) snprintf(sz, sizeof(sz), "%s", TR("文件夹"));
    else format_size(en->size, sz, sizeof(sz));
    struct tm tm_buf;
    if (en->mtime > 0 && localtime_r(&en->mtime, &tm_buf))
        snprintf(mtime_str, sizeof(mtime_str), "%04d-%02d-%02d %02d:%02d",
                 tm_buf.tm_year + 1900, tm_buf.tm_mon + 1, tm_buf.tm_mday,
                 tm_buf.tm_hour, tm_buf.tm_min);
    const shelf_file_assoc_t * assoc = en->dir ? NULL : shelf_file_assoc_find(en->name);
    if (assoc) {
        int aidx = shelf_app_find(assoc->app_id);
        snprintf(handler_str, sizeof(handler_str), "%s",
                 aidx >= 0 ? shelf_i18n_app_name(g_apps[aidx].id, g_apps[aidx].name) : assoc->label);
    }

    int rows = assoc ? 4 : 3;
    int card_h = 114 + rows * 48 + 20;
    lv_obj_t * card = create_music_style_sheet('i', card_h);

    lv_obj_t * tl = lv_label_create(card);
    lv_label_set_text(tl, TR("文件详情"));
    set_font(tl, g_font_24 ? g_font_24 : g_font_18);
    lv_obj_set_style_text_color(tl, lv_color_hex(LIGHT_INK), 0);
    lv_obj_set_pos(tl, 24, 26);

    lv_obj_t * nm = lv_label_create(card);
    lv_label_set_text(nm, en->name);
    set_font(nm, g_font_14);
    lv_label_set_long_mode(nm, LV_LABEL_LONG_MODE_DOTS);
    lv_obj_set_style_text_color(nm, lv_color_hex(LIGHT_MUTED), 0);
    lv_obj_set_pos(nm, 24, 60);
    lv_obj_set_size(nm, 408, 22);

    lv_obj_t * div = f_obj(card, 20, 92, 416, 1);
    light_surface(div, LIGHT_BORDER, 0);

    const char * keys[4] = { TR("位置"), TR("大小"), TR("修改时间"), TR("关联应用") };
    const char * vals[4] = { full, sz, mtime_str, handler_str };
    for (int i = 0; i < rows; i++) {
        int ry = 108 + i * 48;
        lv_obj_t * kl = lv_label_create(card);
        lv_label_set_text(kl, keys[i]);
        set_font(kl, g_font_14);
        lv_obj_set_style_text_color(kl, lv_color_hex(LIGHT_MUTED), 0);
        lv_obj_set_pos(kl, 24, ry);

        lv_obj_t * vl = lv_label_create(card);
        lv_label_set_text(vl, vals[i]);
        set_font(vl, g_font_14);
        lv_label_set_long_mode(vl, LV_LABEL_LONG_MODE_DOTS);
        lv_obj_set_style_text_align(vl, LV_TEXT_ALIGN_RIGHT, 0);
        lv_obj_set_style_text_color(vl, lv_color_hex(i == 3 ? LIGHT_PRIMARY : LIGHT_INK), 0);
        lv_obj_set_pos(vl, 128, ry);
        lv_obj_set_size(vl, 304, 22);
    }
    shelf_ui_raise_home_bar();
}

static void action_open_cb(lv_event_t * e)
{
    lv_event_stop_bubbling(e);
    int idx = g_modal_idx;
    close_modal_immediate();
    open_entry_at(idx);
}

static void action_rename_cb(lv_event_t * e)
{
    lv_event_stop_bubbling(e);
    char path[768], name[FILE_NAME_MAX];
    snprintf(path, sizeof(path), "%s", g_modal_path);
    snprintf(name, sizeof(name), "%s", g_modal_name);
    open_input_modal('r', path, "重命名", name);
}

static void action_details_cb(lv_event_t * e)
{
    lv_event_stop_bubbling(e);
    int idx = g_modal_idx;
    open_details_sheet(idx);
}

static void action_delete_cb(lv_event_t * e)
{
    lv_event_stop_bubbling(e);
    char path[768], name[FILE_NAME_MAX];
    snprintf(path, sizeof(path), "%s", g_modal_path);
    snprintf(name, sizeof(name), "%s", g_modal_name);
    open_delete_modal(path, name);
}

static void add_music_sheet_row(lv_obj_t * card, int y, const char * icon_name,
                                const char * text, uint32_t ic_col, uint32_t txt_col,
                                lv_event_cb_t cb)
{
    lv_obj_t * row = f_obj(card, 14, y, 428, 56);
    lv_obj_set_style_bg_color(row, lv_color_hex(LIGHT_SELECTED), LV_STATE_PRESSED);
    lv_obj_set_style_bg_opa(row, LV_OPA_TRANSP, 0);
    lv_obj_set_style_bg_opa(row, LV_OPA_COVER, LV_STATE_PRESSED);
    lv_obj_set_style_radius(row, 16, 0);
    lv_obj_add_flag(row, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(row, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_add_event_cb(row, cb, LV_EVENT_SHORT_CLICKED, NULL);

    lv_obj_t * ic = shelf_icon_create(row, icon_name, 14, 16, 24);
    if (ic) {
        lv_obj_set_style_image_recolor(ic, lv_color_hex(ic_col), 0);
        lv_obj_set_style_image_recolor_opa(ic, LV_OPA_COVER, 0);
    }

    lv_obj_t * lbl = lv_label_create(row);
    lv_label_set_text(lbl, text);
    set_font(lbl, g_font_18 ? g_font_18 : g_font_14);
    lv_label_set_long_mode(lbl, LV_LABEL_LONG_MODE_DOTS);
    lv_obj_set_style_text_color(lbl, lv_color_hex(txt_col), 0);
    lv_obj_set_pos(lbl, 54, 16);
    lv_obj_set_size(lbl, 360, 26);
}

static void open_action_sheet(int idx)
{
    if (idx < 0 || idx >= g_entry_count || !g_parent) return;
    const file_entry_t * en = &g_entries[idx];

    char handler_name[64] = "";
    bool can_open = entry_can_open(en, handler_name, sizeof(handler_name));
    int rows = can_open ? 4 : 3;
    int card_h = 104 + rows * 58 + 20;

    lv_obj_t * card = create_music_style_sheet('a', card_h);
    g_modal_idx = idx;
    snprintf(g_modal_path, sizeof(g_modal_path), "%s/%s", g_dir, en->name);
    snprintf(g_modal_name, sizeof(g_modal_name), "%s", en->name);

    lv_obj_t * tl = lv_label_create(card);
    lv_label_set_text(tl, en->name);
    set_font(tl, g_font_24 ? g_font_24 : g_font_18);
    lv_label_set_long_mode(tl, LV_LABEL_LONG_MODE_DOTS);
    lv_obj_set_style_text_color(tl, lv_color_hex(LIGHT_INK), 0);
    lv_obj_set_pos(tl, 24, 26);
    lv_obj_set_size(tl, 408, 30);

    char sub[96];
    if (en->dir) {
        snprintf(sub, sizeof(sub), "%s", TR("文件夹"));
    } else if (handler_name[0]) {
        char sz[32];
        format_size(en->size, sz, sizeof(sz));
        snprintf(sub, sizeof(sub), "%s   %s", sz, handler_name);
    } else {
        format_size(en->size, sub, sizeof(sub));
    }
    lv_obj_t * sl = lv_label_create(card);
    lv_label_set_text(sl, sub);
    set_font(sl, g_font_14);
    lv_label_set_long_mode(sl, LV_LABEL_LONG_MODE_DOTS);
    lv_obj_set_style_text_color(sl, lv_color_hex(LIGHT_MUTED), 0);
    lv_obj_set_pos(sl, 24, 60);
    lv_obj_set_size(sl, 408, 22);

    lv_obj_t * div = f_obj(card, 20, 92, 416, 1);
    light_surface(div, LIGHT_BORDER, 0);

    int ry = 102;
    if (can_open) {
        char open_txt[96];
        if (handler_name[0])
            snprintf(open_txt, sizeof(open_txt), TR("使用 %s 打开"), handler_name);
        else
            snprintf(open_txt, sizeof(open_txt), "%s", TR("打开"));
        add_music_sheet_row(card, ry, en->dir ? "folder" : "play_arrow_fill",
                            open_txt, LIGHT_PRIMARY, LIGHT_INK, action_open_cb);
        ry += 58;
    }
    add_music_sheet_row(card, ry, "edit", TR("重命名"), LIGHT_PRIMARY, LIGHT_INK, action_rename_cb);
    ry += 58;
    add_music_sheet_row(card, ry, "description", TR("文件详情"), LIGHT_PRIMARY, LIGHT_INK, action_details_cb);
    ry += 58;
    add_music_sheet_row(card, ry, "delete", TR("删除"), LIGHT_ERROR, LIGHT_ERROR, action_delete_cb);
    shelf_ui_raise_home_bar();
}

/* ---------------- View Switching & Navigation ---------------- */

static void show_top_tab(int tab, bool animate)
{
    close_modal_immediate();
    shelf_ime_hide();
    int old_tab = g_cur_tab;
    bool was_browse = g_in_browse;

    if (animate && g_page_host)
        shelf_tab_transition_prepare(&g_trans, g_page_host);

    g_cur_tab = tab;
    g_in_browse = false;

    if (g_browse_view) lv_obj_add_flag(g_browse_view, LV_OBJ_FLAG_HIDDEN);
    if (g_float_back) lv_obj_add_flag(g_float_back, LV_OBJ_FLAG_HIDDEN);
    if (g_float_add) lv_obj_add_flag(g_float_add, LV_OBJ_FLAG_HIDDEN);

    if (tab == FILES_TAB_BROWSE) {
        if (g_settings_view) lv_obj_add_flag(g_settings_view, LV_OBJ_FLAG_HIDDEN);
        if (g_home_view) lv_obj_remove_flag(g_home_view, LV_OBJ_FLAG_HIDDEN);
        refresh_home();
    } else {
        if (g_home_view) lv_obj_add_flag(g_home_view, LV_OBJ_FLAG_HIDDEN);
        if (g_settings_view) lv_obj_remove_flag(g_settings_view, LV_OBJ_FLAG_HIDDEN);
        refresh_settings();
    }

    nav_bar_update_active();
    if (was_browse)
        nav_bar_set_visible(true, animate);

    if (animate && g_page_host) {
        int dir = was_browse ? -1 : (tab > old_tab ? 1 : -1);
        shelf_tab_transition_enter(&g_trans, g_page_host, dir);
    }
    if (g_nav_bar) lv_obj_move_foreground(g_nav_bar);
    shelf_ui_raise_home_bar();
}

static void open_volume(const char * vol_root, const char * vol_name, bool is_ext, bool animate)
{
    if (!vol_root || !vol_root[0]) return;
    close_modal_immediate();
    shelf_ime_hide();

    if (animate && g_page_host)
        shelf_tab_transition_prepare(&g_trans, g_page_host);

    snprintf(g_vol_root, sizeof(g_vol_root), "%s", vol_root);
    snprintf(g_vol_name, sizeof(g_vol_name), "%s", (vol_name && vol_name[0]) ? vol_name : TR("存储卡"));
    g_vol_is_external = is_ext;
    snprintf(g_dir, sizeof(g_dir), "%s", vol_root);
    g_in_browse = true;

    if (g_home_view) lv_obj_add_flag(g_home_view, LV_OBJ_FLAG_HIDDEN);
    if (g_settings_view) lv_obj_add_flag(g_settings_view, LV_OBJ_FLAG_HIDDEN);
    if (g_browse_view) lv_obj_remove_flag(g_browse_view, LV_OBJ_FLAG_HIDDEN);
    refresh_dir();

    nav_bar_set_visible(false, animate);
    if (animate && g_page_host)
        shelf_tab_transition_enter(&g_trans, g_page_host, 1);

    if (g_float_back) {
        lv_obj_remove_flag(g_float_back, LV_OBJ_FLAG_HIDDEN);
        lv_obj_move_foreground(g_float_back);
    }
    if (g_float_add) {
        lv_obj_remove_flag(g_float_add, LV_OBJ_FLAG_HIDDEN);
        lv_obj_move_foreground(g_float_add);
    }
    shelf_ui_raise_home_bar();
}

/* ---------------- Event Callbacks ---------------- */

static void nav_tab_cb(lv_event_t * e)
{
    lv_event_stop_bubbling(e);
    int tab = (int) (intptr_t) lv_event_get_user_data(e);
    if (!g_in_browse && tab == g_cur_tab) return;
    show_top_tab(tab, true);
}

static void open_internal_cb(lv_event_t * e)
{
    lv_event_stop_bubbling(e);
    open_volume(g_internal_root, TR("存储卡"), false, true);
}

static void open_otg_drive_cb(lv_event_t * e)
{
    lv_event_stop_bubbling(e);
    int idx = (int) (intptr_t) lv_event_get_user_data(e);
    if (idx < 0 || idx >= g_otg_cache.count) return;
    const shelf_otg_drive_t * d = &g_otg_cache.drives[idx];
    const char * title = d->label[0] ? d->label : TR("USB 存储设备");
    open_volume(d->mount, title, true, true);
}

static void back_clicked_cb(lv_event_t * e)
{
    lv_event_stop_bubbling(e);
    if (!g_in_browse) return;
    size_t rl = strlen(g_vol_root);
    if (strcmp(g_dir, g_vol_root) == 0 || strlen(g_dir) <= rl) {
        show_top_tab(FILES_TAB_BROWSE, true);
        return;
    }
    char tmp[512];
    snprintf(tmp, sizeof(tmp), "%s", g_dir);
    char * slash = strrchr(tmp, '/');
    if (!slash || slash == tmp) {
        show_top_tab(FILES_TAB_BROWSE, true);
        return;
    }
    *slash = '\0';
    if (strlen(tmp) < rl) snprintf(tmp, sizeof(tmp), "%s", g_vol_root);
    navigate_dir_animated(tmp, -1);
}

static void new_folder_cb(lv_event_t * e)
{
    lv_event_stop_bubbling(e);
    open_input_modal('n', NULL, "新建文件夹", "");
}

static bool g_row_long_fired;

static void row_press_cb(lv_event_t * e)
{
    (void) e;
    g_row_long_fired = false;
}

static void row_long_cb(lv_event_t * e)
{
    lv_event_stop_bubbling(e);
    g_row_long_fired = true;
    int idx = (int) (intptr_t) lv_event_get_user_data(e);
    open_action_sheet(idx);
}

static void row_clicked_cb(lv_event_t * e)
{
    lv_event_stop_bubbling(e);
    if (g_row_long_fired) {
        g_row_long_fired = false;
        return;
    }
    int idx = (int) (intptr_t) lv_event_get_user_data(e);
    open_entry_at(idx);
}

/* ---------------- Settings Controls & Animated Sub-Option Reveal ---------------- */

static lv_obj_t * g_sys_note;
static int g_sys_note_base_y;

static void sys_reveal_anim_cb(void * var, int32_t h)
{
    (void) var;
    if (g_sys_wrap) lv_obj_set_height(g_sys_wrap, h);
    if (g_settings_card) lv_obj_set_height(g_settings_card, 74 + h);
    if (g_sys_note) lv_obj_set_y(g_sys_note, g_sys_note_base_y + h);
    if (g_assoc_section) lv_obj_set_y(g_assoc_section, g_assoc_base_y + h);
}

static void update_switch_visual(lv_obj_t * track, lv_obj_t * knob, bool on)
{
    if (track)
        lv_obj_set_style_bg_color(track, lv_color_hex(on ? LIGHT_PRIMARY : LIGHT_SWITCH_OFF), 0);
    if (knob)
        lv_obj_set_x(knob, on ? 23 : 3);
}

static void sort_row_cb(lv_event_t * e)
{
    lv_event_stop_bubbling(e);
    int mode = (int) (intptr_t) lv_event_get_user_data(e);
    shelf_ui_set_files_sort(mode);
    for (int i = 0; i < 3; i++) {
        if (!g_sort_radios[i]) continue;
        bool sel = (i == mode);
        lv_obj_set_style_border_color(g_sort_radios[i],
            lv_color_hex(sel ? LIGHT_PRIMARY : LIGHT_MUTED), 0);
        lv_obj_t * dot = lv_obj_get_child(g_sort_radios[i], 0);
        if (dot) {
            if (sel) lv_obj_remove_flag(dot, LV_OBJ_FLAG_HIDDEN);
            else lv_obj_add_flag(dot, LV_OBJ_FLAG_HIDDEN);
        }
    }
}

static void hidden_toggle_cb(lv_event_t * e)
{
    lv_event_stop_bubbling(e);
    bool next = !shelf_ui_files_show_hidden();
    shelf_ui_set_files_show_hidden(next);
    update_switch_visual(g_hid_track, g_hid_knob, next);
    update_switch_visual(g_sys_track, g_sys_knob, shelf_ui_files_show_system());

    if (g_sys_wrap) {
        int cur_h = lv_obj_get_height(g_sys_wrap);
        int target_h = next ? 75 : 0;
        lv_anim_delete(g_sys_wrap, sys_reveal_anim_cb);
        lv_anim_t a;
        lv_anim_init(&a);
        lv_anim_set_var(&a, g_sys_wrap);
        lv_anim_set_values(&a, cur_h, target_h);
        lv_anim_set_duration(&a, 240);
        lv_anim_set_path_cb(&a, next ? lv_anim_path_ease_out : lv_anim_path_ease_in);
        lv_anim_set_exec_cb(&a, sys_reveal_anim_cb);
        lv_anim_start(&a);
    }
}

static void system_toggle_cb(lv_event_t * e)
{
    lv_event_stop_bubbling(e);
    if (!shelf_ui_files_show_hidden()) return;
    bool next = !shelf_ui_files_show_system();
    shelf_ui_set_files_show_system(next);
    update_switch_visual(g_sys_track, g_sys_knob, next);
}

/* ---------------- Browse Home Rendering (Gallery-Settings Typography) ---------------- */

static int add_section_header(lv_obj_t * parent, int y, const char * text)
{
    lv_obj_t * lbl = lv_label_create(parent);
    lv_label_set_text(lbl, TR(text));
    set_font(lbl, g_font_30 ? g_font_30 : g_font_24);
    lv_obj_set_style_text_color(lbl, lv_color_hex(LIGHT_INK), 0);
    lv_obj_set_pos(lbl, 28, y);
    return y + 47;
}

static int add_minimal_storage_card(lv_obj_t * parent, int y,
                                    const char * title, const char * badge_tag,
                                    const char * icon_name, uint32_t accent,
                                    const char * mount_path,
                                    lv_event_cb_t cb, void * user_data)
{
    lv_obj_t * card = f_obj(parent, 22, y, 436, 84);
    lv_obj_add_flag(card, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(card, LV_OBJ_FLAG_GESTURE_BUBBLE);
    style_card(card, 24);
    lv_obj_add_event_cb(card, cb, LV_EVENT_SHORT_CLICKED, user_data);

    lv_obj_t * ic = f_obj(card, 18, 18, 48, 48);
    lv_obj_set_style_bg_color(ic, lv_color_hex(soft_badge_bg(accent)), 0);
    lv_obj_set_style_bg_opa(ic, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(ic, 16, 0);
    place_tinted_icon(ic, icon_name, soft_badge_fg(accent), 24);

    lv_obj_t * tl = lv_label_create(card);
    lv_label_set_text(tl, title);
    set_font(tl, g_font_24 ? g_font_24 : g_font_18);
    lv_label_set_long_mode(tl, LV_LABEL_LONG_MODE_DOTS);
    lv_obj_set_style_text_color(tl, lv_color_hex(LIGHT_INK), 0);
    lv_obj_set_pos(tl, 80, 14);
    lv_obj_set_size(tl, badge_tag && badge_tag[0] ? 232 : 306, 30);

    if (badge_tag && badge_tag[0]) {
        lv_obj_t * pill = f_obj(card, 318, 18, 68, 22);
        lv_obj_set_style_bg_color(pill, lv_color_hex(soft_badge_bg(accent)), 0);
        lv_obj_set_style_bg_opa(pill, LV_OPA_COVER, 0);
        lv_obj_set_style_radius(pill, 11, 0);
        lv_obj_t * pl = lv_label_create(pill);
        char up[16];
        size_t j = 0;
        for (const char * p = badge_tag; *p && j + 1 < sizeof(up); p++)
            up[j++] = (char) toupper((unsigned char) *p);
        up[j] = '\0';
        lv_label_set_text(pl, up);
        set_font(pl, g_font_12);
        lv_obj_set_style_text_color(pl, lv_color_hex(soft_badge_fg(accent)), 0);
        lv_obj_center(pl);
    }

    uint64_t total = 0, avail = 0;
    char sub[80];
    if (read_volume_space(mount_path, &total, &avail)) {
        char f_s[24], t_s[24];
        format_gb(avail, f_s, sizeof(f_s));
        format_gb(total, t_s, sizeof(t_s));
        snprintf(sub, sizeof(sub), "%s %s   %s %s", TR("可用"), f_s, TR("共"), t_s);
    } else {
        snprintf(sub, sizeof(sub), "%s", TR("点击浏览"));
    }
    lv_obj_t * sl = lv_label_create(card);
    lv_label_set_text(sl, sub);
    set_font(sl, g_font_14);
    lv_label_set_long_mode(sl, LV_LABEL_LONG_MODE_DOTS);
    lv_obj_set_style_text_color(sl, lv_color_hex(LIGHT_MUTED), 0);
    lv_obj_set_pos(sl, 80, 48);
    lv_obj_set_size(sl, 306, 20);

    light_icon(card, "chevron_right", 396, 30, 24);
    return y + 98;
}

static void refresh_home(void)
{
    if (!g_home_list) return;
    lv_obj_clean(g_home_list);
    shelf_otg_get_state(&g_otg_cache);

    /* Main title + generous breathing space matching Gallery Settings (y=77 -> y=233). */
    light_title(g_home_list, "文件", 77);

    int y = 233;
    y = add_section_header(g_home_list, y, "内部存储");
    y = add_minimal_storage_card(g_home_list, y, TR("存储卡"), NULL,
                                 "database", LIGHT_PRIMARY, g_internal_root,
                                 open_internal_cb, NULL);

    /* External Storage: only rendered when at least one USB OTG drive is mounted. */
    if (g_otg_cache.count > 0) {
        y += 28;
        y = add_section_header(g_home_list, y, "外部存储");
        for (int i = 0; i < g_otg_cache.count; i++) {
            const shelf_otg_drive_t * d = &g_otg_cache.drives[i];
            const char * label = d->label[0] ? d->label : TR("USB 存储设备");
            y = add_minimal_storage_card(g_home_list, y, label, d->fstype,
                                         "usb", 0x0F766Eu, d->mount,
                                         open_otg_drive_cb, (void *) (intptr_t) i);
        }
    }

    lv_obj_t * spacer = f_obj(g_home_list, 0, y + 120, 1, 48);
    lv_obj_clear_flag(spacer, LV_OBJ_FLAG_CLICKABLE);
}

/* ---------------- Files Settings Tab Rendering (Aligned with Gallery Settings) ---------------- */

static void create_switch(lv_obj_t * parent, int x, int y, bool on,
                          lv_obj_t ** out_track, lv_obj_t ** out_knob)
{
    lv_obj_t * tr = f_obj(parent, x, y, 52, 32);
    lv_obj_clear_flag(tr, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_bg_color(tr, lv_color_hex(on ? LIGHT_PRIMARY : LIGHT_SWITCH_OFF), 0);
    lv_obj_set_style_bg_opa(tr, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(tr, 16, 0);

    lv_obj_t * kn = f_obj(tr, on ? 23 : 3, 3, 26, 26);
    lv_obj_clear_flag(kn, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_bg_color(kn, lv_color_white(), 0);
    lv_obj_set_style_bg_opa(kn, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(kn, 13, 0);

    if (out_track) *out_track = tr;
    if (out_knob) *out_knob = kn;
}

static void refresh_settings(void)
{
    if (!g_settings_list) return;
    lv_obj_clean(g_settings_list);
    memset(g_sort_radios, 0, sizeof(g_sort_radios));
    g_hid_track = g_hid_knob = NULL;
    g_sys_wrap = g_sys_track = g_sys_knob = NULL;
    g_settings_card = NULL;
    g_sys_note = NULL;
    g_assoc_section = NULL;

    light_title(g_settings_list, "设置", 77);

    /* 1. Sort Order */
    int y = 200;
    y = add_section_header(g_settings_list, y, "排序方式");
    lv_obj_t * sort_card = f_obj(g_settings_list, 22, y, 436, 204);
    style_card(sort_card, 24);
    lv_obj_set_style_clip_corner(sort_card, true, 0);

    static const char * const k_sort_lbls[3] = { "按名称", "按大小", "按修改时间" };
    int cur_sort = shelf_ui_files_sort();
    for (int i = 0; i < 3; i++) {
        lv_obj_t * row = f_obj(sort_card, 0, i * 68, 436, 68);
        lv_obj_add_flag(row, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_clear_flag(row, LV_OBJ_FLAG_GESTURE_BUBBLE);
        lv_obj_set_style_bg_color(row, lv_color_hex(LIGHT_SELECTED), LV_STATE_PRESSED);
        lv_obj_set_style_bg_opa(row, LV_OPA_TRANSP, 0);
        lv_obj_set_style_bg_opa(row, LV_OPA_COVER, LV_STATE_PRESSED);
        lv_obj_add_event_cb(row, sort_row_cb, LV_EVENT_SHORT_CLICKED, (void *) (intptr_t) i);

        lv_obj_t * lb = lv_label_create(row);
        lv_label_set_text(lb, TR(k_sort_lbls[i]));
        set_font(lb, g_font_24 ? g_font_24 : g_font_18);
        lv_obj_set_style_text_color(lb, lv_color_hex(LIGHT_INK), 0);
        lv_obj_set_pos(lb, 24, 19);

        bool sel = (i == cur_sort);
        lv_obj_t * radio = f_obj(row, 388, 22, 24, 24);
        lv_obj_clear_flag(radio, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_set_style_radius(radio, 12, 0);
        lv_obj_set_style_border_width(radio, 2, 0);
        lv_obj_set_style_border_color(radio, lv_color_hex(sel ? LIGHT_PRIMARY : LIGHT_MUTED), 0);
        lv_obj_set_style_border_opa(radio, LV_OPA_COVER, 0);

        lv_obj_t * dot = f_obj(radio, 5, 5, 10, 10);
        lv_obj_clear_flag(dot, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_set_style_bg_color(dot, lv_color_hex(LIGHT_PRIMARY), 0);
        lv_obj_set_style_bg_opa(dot, LV_OPA_COVER, 0);
        lv_obj_set_style_radius(dot, 5, 0);
        if (!sel) lv_obj_add_flag(dot, LV_OBJ_FLAG_HIDDEN);
        g_sort_radios[i] = radio;

        if (i < 2) {
            lv_obj_t * sep = f_obj(sort_card, 24, (i + 1) * 68 - 1, 388, 1);
            lv_obj_set_style_bg_color(sep, lv_color_hex(LIGHT_BORDER), 0);
            lv_obj_set_style_bg_opa(sep, LV_OPA_COVER, 0);
        }
    }
    y += 236;

    /* 2. Display Toggles (Show Hidden -> animated reveal Show System Files) */
    y = add_section_header(g_settings_list, y, "显示");
    bool show_hid = shelf_ui_files_show_hidden();
    bool show_sys = shelf_ui_files_show_system();
    int sys_h = show_hid ? 75 : 0;

    g_settings_card = f_obj(g_settings_list, 22, y, 436, 74 + sys_h);
    style_card(g_settings_card, 24);
    lv_obj_set_style_clip_corner(g_settings_card, true, 0);

    /* Row 1: Show Hidden Folders */
    lv_obj_t * hid_row = f_obj(g_settings_card, 0, 0, 436, 74);
    lv_obj_add_flag(hid_row, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(hid_row, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_set_style_bg_color(hid_row, lv_color_hex(LIGHT_SELECTED), LV_STATE_PRESSED);
    lv_obj_set_style_bg_opa(hid_row, LV_OPA_TRANSP, 0);
    lv_obj_set_style_bg_opa(hid_row, LV_OPA_COVER, LV_STATE_PRESSED);
    lv_obj_add_event_cb(hid_row, hidden_toggle_cb, LV_EVENT_SHORT_CLICKED, NULL);

    lv_obj_t * hl = lv_label_create(hid_row);
    lv_label_set_text(hl, TR("显示隐藏文件夹"));
    set_font(hl, g_font_24 ? g_font_24 : g_font_18);
    lv_label_set_long_mode(hl, LV_LABEL_LONG_MODE_DOTS);
    lv_obj_set_style_text_color(hl, lv_color_hex(LIGHT_INK), 0);
    lv_obj_set_pos(hl, 24, 20);
    lv_obj_set_size(hl, 320, 34);

    create_switch(hid_row, 360, 21, show_hid, &g_hid_track, &g_hid_knob);

    /* Animated sub-option container: Show System Files (.Firmware) */
    g_sys_wrap = f_obj(g_settings_card, 0, 74, 436, sys_h);
    lv_obj_set_style_clip_corner(g_sys_wrap, true, 0);

    lv_obj_t * div = f_obj(g_sys_wrap, 24, 0, 388, 1);
    lv_obj_set_style_bg_color(div, lv_color_hex(LIGHT_BORDER), 0);
    lv_obj_set_style_bg_opa(div, LV_OPA_COVER, 0);

    lv_obj_t * sys_row = f_obj(g_sys_wrap, 0, 1, 436, 74);
    lv_obj_add_flag(sys_row, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(sys_row, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_set_style_bg_color(sys_row, lv_color_hex(LIGHT_SELECTED), LV_STATE_PRESSED);
    lv_obj_set_style_bg_opa(sys_row, LV_OPA_TRANSP, 0);
    lv_obj_set_style_bg_opa(sys_row, LV_OPA_COVER, LV_STATE_PRESSED);
    lv_obj_add_event_cb(sys_row, system_toggle_cb, LV_EVENT_SHORT_CLICKED, NULL);

    lv_obj_t * sl = lv_label_create(sys_row);
    lv_label_set_text(sl, TR("显示系统文件"));
    set_font(sl, g_font_24 ? g_font_24 : g_font_18);
    lv_label_set_long_mode(sl, LV_LABEL_LONG_MODE_DOTS);
    lv_obj_set_style_text_color(sl, lv_color_hex(LIGHT_INK), 0);
    lv_obj_set_pos(sl, 24, 20);
    lv_obj_set_size(sl, 320, 34);

    create_switch(sys_row, 360, 21, show_sys, &g_sys_track, &g_sys_knob);

    g_sys_note_base_y = y + 74 + 12;
    g_sys_note = lv_label_create(g_settings_list);
    lv_label_set_text(g_sys_note, TR("开启隐藏文件夹后，可进一步选择是否显示 .Firmware 系统目录。"));
    set_font(g_sys_note, g_font_14);
    lv_label_set_long_mode(g_sys_note, LV_LABEL_LONG_MODE_WRAP);
    lv_obj_set_style_text_color(g_sys_note, lv_color_hex(LIGHT_MUTED), 0);
    lv_obj_set_pos(g_sys_note, 34, g_sys_note_base_y + sys_h);
    lv_obj_set_size(g_sys_note, 412, 46);

    g_assoc_base_y = g_sys_note_base_y + 70;

    /* 3. Registered Third-Party File Handlers (only when installed) */
    int acnt = shelf_file_assoc_count();
    if (acnt > 0) {
        int shown = acnt > 8 ? 8 : acnt;
        int rows = (shown + 1) / 2;
        int card_h = 16 + rows * 52;
        g_assoc_section = f_obj(g_settings_list, 0, g_assoc_base_y + sys_h, SHELF_W, 56 + card_h + 120);
        add_section_header(g_assoc_section, 0, "已关联扩展格式");
        lv_obj_t * box = f_obj(g_assoc_section, 22, 47, 436, card_h);
        style_card(box, 24);
        for (int i = 0; i < shown; i++) {
            const shelf_file_assoc_t * a = shelf_file_assoc_get(i);
            if (!a) continue;
            int col = i % 2;
            int row = i / 2;
            int px = 14 + col * 206;
            int py = 12 + row * 50;

            lv_obj_t * item = f_obj(box, px, py, 196, 42);
            lv_obj_set_style_bg_color(item, lv_color_hex(LIGHT_FIELD), 0);
            lv_obj_set_style_bg_opa(item, LV_OPA_COVER, 0);
            lv_obj_set_style_radius(item, 14, 0);

            lv_obj_t * ic = f_obj(item, 6, 5, 32, 32);
            lv_obj_set_style_radius(ic, 9, 0);
            lv_obj_set_style_clip_corner(ic, true, 0);
            if (a->icon_is_file && place_png_icon(ic, a->icon, 30, 30)) {
                /* Custom app/format PNG rendered */
            } else {
                lv_obj_set_style_bg_color(ic, lv_color_hex(soft_badge_bg(a->accent_color)), 0);
                lv_obj_set_style_bg_opa(ic, LV_OPA_COVER, 0);
                place_tinted_icon(ic, a->icon[0] ? a->icon : "description",
                                  soft_badge_fg(a->accent_color), 18);
            }

            char ext_up[20];
            ext_up[0] = '.';
            size_t j = 1;
            for (const char * p = a->ext; *p && j + 1 < sizeof(ext_up); p++)
                ext_up[j++] = (char) toupper((unsigned char) *p);
            ext_up[j] = '\0';

            int aidx = shelf_app_find(a->app_id);
            const char * app_nm = aidx >= 0 ? shelf_i18n_app_name(g_apps[aidx].id, g_apps[aidx].name)
                                            : a->label;
            char txt[80];
            snprintf(txt, sizeof(txt), "%s  %s", ext_up, app_nm);
            lv_obj_t * lb = lv_label_create(item);
            lv_label_set_text(lb, txt);
            set_font(lb, g_font_12);
            lv_label_set_long_mode(lb, LV_LABEL_LONG_MODE_DOTS);
            lv_obj_set_style_text_color(lb, lv_color_hex(LIGHT_INK), 0);
            lv_obj_set_pos(lb, 44, 13);
            lv_obj_set_size(lb, 144, 18);
        }
    } else {
        lv_obj_t * sp = f_obj(g_settings_list, 0, g_assoc_base_y + 140, 1, 48);
        lv_obj_clear_flag(sp, LV_OBJ_FLAG_CLICKABLE);
    }
}

/* ---------------- Directory Browser Rendering ---------------- */

static bool is_active_otg_mount(const char * full_path)
{
    if (!full_path || !full_path[0]) return false;
    for (int i = 0; i < g_otg_cache.count; i++) {
        if (strcmp(full_path, g_otg_cache.drives[i].mount) == 0) return true;
    }
    return false;
}

static void refresh_dir(void)
{
    if (!g_list) return;
    shelf_ime_hide();
    close_modal_immediate();
    lv_obj_clean(g_list);
    lv_obj_scroll_to_y(g_list, 0, LV_ANIM_OFF);

    g_entry_count = 0;
    g_dir_count = 0;
    g_file_count = 0;

    bool show_hidden = shelf_ui_files_show_hidden();
    bool show_system = shelf_ui_files_show_system();

    DIR * d = opendir(g_dir);
    if (!d) {
        shelf_ui_toast(TR("无法读取目录"), 1600);
        return;
    }
    struct dirent * ent;
    while ((ent = readdir(d)) != NULL && g_entry_count < FILE_MAX_ENTRIES) {
        if (strcmp(ent->d_name, ".") == 0 || strcmp(ent->d_name, "..") == 0)
            continue;
        bool is_fw = (strcasecmp(ent->d_name, ".Firmware") == 0);
        if (is_fw) {
            if (!show_system) continue;
        } else if (ent->d_name[0] == '.') {
            if (!show_hidden) continue;
        }
        char path[800];
        snprintf(path, sizeof(path), "%s/%s", g_dir, ent->d_name);
        if (!g_vol_is_external && is_active_otg_mount(path))
            continue;
        struct stat st;
        if (stat(path, &st) != 0) continue;
        file_entry_t * en = &g_entries[g_entry_count++];
        memset(en, 0, sizeof(*en));
        snprintf(en->name, sizeof(en->name), "%s", ent->d_name);
        en->dir = S_ISDIR(st.st_mode);
        en->size = (uint64_t) st.st_size;
        en->mtime = st.st_mtime;
        if (en->dir) g_dir_count++;
        else g_file_count++;
    }
    closedir(d);

    if (g_entry_count > 1)
        qsort(g_entries, (size_t) g_entry_count, sizeof(g_entries[0]), entry_cmp);

    /* Clean Settings-style page title beside the floating back/add buttons
     * (no redundant path/count small text below). */
    const char * folder_title = g_vol_name;
    if (strcmp(g_dir, g_vol_root) != 0) {
        const char * base = strrchr(g_dir, '/');
        if (base && base[1]) folder_title = base + 1;
    }
    bool long_t = strlen(folder_title) > 12;
    lv_obj_t * tl = lv_label_create(g_list);
    lv_label_set_text(tl, folder_title);
    set_font(tl, long_t ? (g_font_30 ? g_font_30 : g_font_24)
                        : (g_font_48 ? g_font_48 : g_font_30));
    lv_label_set_long_mode(tl, LV_LABEL_LONG_MODE_DOTS);
    lv_obj_set_style_text_color(tl, lv_color_hex(LIGHT_INK), 0);
    lv_obj_set_pos(tl, 72, long_t ? 88 : 78);
    lv_obj_set_size(tl, 336, 56);

    int list_y0 = 166;
    for (int i = 0; i < g_entry_count; i++) {
        file_entry_t * en = &g_entries[i];
        int y = list_y0 + i * 82;

        lv_obj_t * row = f_obj(g_list, 22, y, 436, 74);
        lv_obj_add_flag(row, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_clear_flag(row, LV_OBJ_FLAG_GESTURE_BUBBLE);
        style_card(row, 22);
        lv_obj_add_event_cb(row, row_press_cb, LV_EVENT_PRESSED, NULL);
        lv_obj_add_event_cb(row, row_long_cb, LV_EVENT_LONG_PRESSED, (void *) (intptr_t) i);
        lv_obj_add_event_cb(row, row_clicked_cb, LV_EVENT_SHORT_CLICKED, (void *) (intptr_t) i);

        /* Icon tile (44x44) */
        lv_obj_t * ic = f_obj(row, 14, 14, 44, 44);
        lv_obj_clear_flag(ic, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_set_style_radius(ic, 14, 0);
        lv_obj_set_style_clip_corner(ic, true, 0);

        bool is_img = !en->dir && shelf_image_ext_supported(en->name);
        bool is_vid = !en->dir && shelf_video_is_supported(en->name);
        bool is_aud = !en->dir && is_audio_ext(en->name);
        shelf_pkg_kind_t pkg_kind = en->dir ? SHELF_PKG_NONE : shelf_pkg_kind_from_name(en->name);
        const shelf_file_assoc_t * assoc = NULL;
        if (!en->dir && pkg_kind == SHELF_PKG_NONE && !is_aud && !is_vid && !is_img)
            assoc = shelf_file_assoc_find(en->name);

        if (en->dir) {
            lv_obj_set_style_bg_color(ic, lv_color_hex(soft_badge_bg(0xD97706u)), 0);
            lv_obj_set_style_bg_opa(ic, LV_OPA_COVER, 0);
            place_tinted_icon(ic, "folder", soft_badge_fg(0xD97706u), 24);
        } else if (pkg_kind == SHELF_PKG_APP) {
            lv_obj_set_style_bg_color(ic, lv_color_hex(soft_badge_bg(LIGHT_PRIMARY)), 0);
            lv_obj_set_style_bg_opa(ic, LV_OPA_COVER, 0);
            place_tinted_icon(ic, "inventory_2", soft_badge_fg(LIGHT_PRIMARY), 22);
        } else if (pkg_kind == SHELF_PKG_ICON_PACK) {
            lv_obj_set_style_bg_color(ic, lv_color_hex(soft_badge_bg(0x9C4F96u)), 0);
            lv_obj_set_style_bg_opa(ic, LV_OPA_COVER, 0);
            place_tinted_icon(ic, "palette", soft_badge_fg(0x9C4F96u), 22);
        } else if (is_aud) {
            lv_obj_set_style_bg_color(ic, lv_color_hex(soft_badge_bg(0x2563EBu)), 0);
            lv_obj_set_style_bg_opa(ic, LV_OPA_COVER, 0);
            place_tinted_icon(ic, "music_note", soft_badge_fg(0x2563EBu), 22);
        } else if (is_vid) {
            lv_obj_set_style_bg_color(ic, lv_color_hex(soft_badge_bg(0xEA580Cu)), 0);
            lv_obj_set_style_bg_opa(ic, LV_OPA_COVER, 0);
            place_tinted_icon(ic, "video_library", soft_badge_fg(0xEA580Cu), 22);
        } else if (is_img) {
            lv_obj_set_style_bg_color(ic, lv_color_hex(soft_badge_bg(0xE11D48u)), 0);
            lv_obj_set_style_bg_opa(ic, LV_OPA_COVER, 0);
            place_tinted_icon(ic, "photo_library", soft_badge_fg(0xE11D48u), 22);
        } else if (assoc) {
            if (assoc->icon_is_file && place_png_icon(ic, assoc->icon, 42, 42)) {
                /* Custom PNG icon provided by registered handler */
            } else {
                lv_obj_set_style_bg_color(ic, lv_color_hex(soft_badge_bg(assoc->accent_color)), 0);
                lv_obj_set_style_bg_opa(ic, LV_OPA_COVER, 0);
                place_tinted_icon(ic, assoc->icon[0] ? assoc->icon : "description",
                                  soft_badge_fg(assoc->accent_color), 22);
            }
        } else {
            lv_obj_set_style_bg_color(ic, lv_color_hex(LIGHT_FIELD), 0);
            lv_obj_set_style_bg_opa(ic, LV_OPA_COVER, 0);
            place_tinted_icon(ic, "description", LIGHT_MUTED, 22);
        }

        /* Filename (wide breathing room — long-press opens Music-style card) */
        lv_obj_t * name = lv_label_create(row);
        lv_label_set_text(name, en->name);
        set_font(name, g_font_18 ? g_font_18 : g_font_14);
        lv_obj_set_style_text_color(name, lv_color_hex(LIGHT_INK), 0);
        lv_label_set_long_mode(name, LV_LABEL_LONG_MODE_DOTS);
        lv_obj_set_pos(name, 70, 12);
        lv_obj_set_size(name, en->dir ? 330 : 356, 25);

        /* Metadata subtitle */
        char sub[96];
        uint32_t sub_col = LIGHT_MUTED;
        if (en->dir) {
            snprintf(sub, sizeof(sub), "%s", TR("文件夹"));
        } else {
            char sz[32], ext_up[16];
            format_size(en->size, sz, sizeof(sz));
            format_ext_upper(en->name, ext_up, sizeof(ext_up));
            if (assoc) {
                int aidx = shelf_app_find(assoc->app_id);
                const char * app_nm = aidx >= 0 ? shelf_i18n_app_name(g_apps[aidx].id, g_apps[aidx].name)
                                                : assoc->label;
                snprintf(sub, sizeof(sub), "%s   %s", sz, app_nm);
                sub_col = soft_badge_fg(assoc->accent_color);
            } else if (pkg_kind == SHELF_PKG_APP) {
                snprintf(sub, sizeof(sub), "%s   %s", sz, TR("应用包"));
                sub_col = LIGHT_ACCENT;
            } else if (pkg_kind == SHELF_PKG_ICON_PACK) {
                snprintf(sub, sizeof(sub), "%s   %s", sz, TR("图标包"));
                sub_col = LIGHT_ACCENT;
            } else if (ext_up[0]) {
                snprintf(sub, sizeof(sub), "%s   %s", sz, ext_up);
            } else {
                snprintf(sub, sizeof(sub), "%s", sz);
            }
        }
        lv_obj_t * sl = lv_label_create(row);
        lv_label_set_text(sl, sub);
        set_font(sl, g_font_12);
        lv_label_set_long_mode(sl, LV_LABEL_LONG_MODE_DOTS);
        lv_obj_set_style_text_color(sl, lv_color_hex(sub_col), 0);
        lv_obj_set_pos(sl, 70, 42);
        lv_obj_set_size(sl, en->dir ? 330 : 356, 18);

        if (en->dir)
            light_icon(row, "chevron_right", 396, 25, 24);
    }

    if (g_entry_count == 0) {
        lv_obj_t * eic = f_obj(g_list, 206, 270, 68, 68);
        lv_obj_set_style_bg_color(eic, lv_color_hex(LIGHT_SURFACE), 0);
        lv_obj_set_style_bg_opa(eic, LV_OPA_COVER, 0);
        lv_obj_set_style_radius(eic, 24, 0);
        place_tinted_icon(eic, "folder", LIGHT_MUTED, 32);

        lv_obj_t * empty = lv_label_create(g_list);
        lv_label_set_text(empty, TR("空文件夹"));
        set_font(empty, g_font_18 ? g_font_18 : g_font_14);
        lv_obj_set_style_text_color(empty, lv_color_hex(LIGHT_MUTED), 0);
        lv_obj_set_pos(empty, 0, 354);
        lv_obj_set_width(empty, SHELF_W);
        lv_obj_set_style_text_align(empty, LV_TEXT_ALIGN_CENTER, 0);
    }

    lv_obj_t * spacer = f_obj(g_list, 0, list_y0 + g_entry_count * 82 + 40, 1, 56);
    lv_obj_clear_flag(spacer, LV_OBJ_FLAG_CLICKABLE);
}

/* ---------------- App Lifecycle ---------------- */

static lv_obj_t * make_floating_circle_btn(lv_obj_t * parent, int x, int y,
                                           const char * icon_name, lv_event_cb_t cb)
{
    lv_obj_t * btn = f_obj(parent, x, y, 48, 48);
    lv_obj_add_flag(btn, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(btn, LV_OBJ_FLAG_GESTURE_BUBBLE);
    light_surface(btn, LIGHT_SURFACE, 24);
    lv_obj_set_style_bg_color(btn, lv_color_hex(LIGHT_SELECTED), LV_STATE_PRESSED);
    lv_obj_add_event_cb(btn, cb, LV_EVENT_SHORT_CLICKED, NULL);
    light_icon(btn, icon_name, 12, 12, 24);
    return btn;
}

static void app_create(lv_obj_t * parent, const shelf_app_t * app)
{
    (void) app;
    light_page(parent);
    g_parent = parent;
    g_modal = NULL;
    g_modal_card = NULL;
    g_modal_closing = false;
    g_modal_input = NULL;
    g_entry_count = 0;
    g_cur_tab = FILES_TAB_BROWSE;
    g_in_browse = false;
    memset(&g_trans, 0, sizeof(g_trans));

    if (access("/card", F_OK) == 0) {
        snprintf(g_internal_root, sizeof(g_internal_root), "/card");
    } else {
        const char * env = getenv("SHELF_ROOT");
        snprintf(g_internal_root, sizeof(g_internal_root), "%s", (env && env[0]) ? env : "/");
    }

    g_page_host = f_obj(parent, 0, 0, SHELF_W, SHELF_H);
    light_page(g_page_host);

    /* ---- 1. Browse Home View ---- */
    g_home_view = f_obj(g_page_host, 0, 0, SHELF_W, SHELF_H);

    g_home_list = lv_obj_create(g_home_view);
    lv_obj_remove_style_all(g_home_list);
    lv_obj_set_pos(g_home_list, 0, 0);
    lv_obj_set_size(g_home_list, SHELF_W, SHELF_H);
    lv_obj_set_style_bg_opa(g_home_list, LV_OPA_TRANSP, 0);
    lv_obj_add_flag(g_home_list, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_clear_flag(g_home_list, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_set_scroll_dir(g_home_list, LV_DIR_VER);
    lv_obj_set_scrollbar_mode(g_home_list, LV_SCROLLBAR_MODE_OFF);
    lv_obj_set_scroll_blit(g_home_list, true);

    /* ---- 2. Settings View ---- */
    g_settings_view = f_obj(g_page_host, 0, 0, SHELF_W, SHELF_H);
    lv_obj_add_flag(g_settings_view, LV_OBJ_FLAG_HIDDEN);

    g_settings_list = lv_obj_create(g_settings_view);
    lv_obj_remove_style_all(g_settings_list);
    lv_obj_set_pos(g_settings_list, 0, 0);
    lv_obj_set_size(g_settings_list, SHELF_W, SHELF_H);
    lv_obj_set_style_bg_opa(g_settings_list, LV_OPA_TRANSP, 0);
    lv_obj_add_flag(g_settings_list, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_clear_flag(g_settings_list, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_set_scroll_dir(g_settings_list, LV_DIR_VER);
    lv_obj_set_scrollbar_mode(g_settings_list, LV_SCROLLBAR_MODE_OFF);
    lv_obj_set_scroll_blit(g_settings_list, true);

    /* ---- 3. Full-Page Directory Browser View ---- */
    g_browse_view = f_obj(g_page_host, 0, 0, SHELF_W, SHELF_H);
    lv_obj_add_flag(g_browse_view, LV_OBJ_FLAG_HIDDEN);

    g_list = lv_obj_create(g_browse_view);
    lv_obj_remove_style_all(g_list);
    lv_obj_set_pos(g_list, 0, 0);
    lv_obj_set_size(g_list, SHELF_W, SHELF_H);
    lv_obj_set_style_bg_opa(g_list, LV_OPA_TRANSP, 0);
    lv_obj_add_flag(g_list, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_clear_flag(g_list, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_set_scroll_dir(g_list, LV_DIR_VER);
    lv_obj_set_scrollbar_mode(g_list, LV_SCROLLBAR_MODE_OFF);
    lv_obj_set_scroll_blit(g_list, true);

    /* Flat Wi-Fi Settings style top-left Back & top-right New Folder buttons */
    g_float_back = make_floating_circle_btn(parent, 8, 84, "arrow_back", back_clicked_cb);
    g_float_add = make_floating_circle_btn(parent, 418, 84, "create_new_folder", new_folder_cb);
    lv_obj_add_flag(g_float_back, LV_OBJ_FLAG_HIDDEN);
    lv_obj_add_flag(g_float_add, LV_OBJ_FLAG_HIDDEN);

    /* ---- 4. Flat M3 2-Bar Bottom Navigation Pill (matching Music) ---- */
    g_nav_bar = f_obj(parent, 116, NAV_Y_SHOWN, 248, 80);
    lv_obj_add_flag(g_nav_bar, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(g_nav_bar, LV_OBJ_FLAG_GESTURE_BUBBLE);
    light_surface(g_nav_bar, LIGHT_SURFACE, 40);

    static const char * const k_nav_lbls[2] = { "浏览", "设置" };
    static const char * const k_nav_ics[2]  = { "folder", "settings" };
    for (int i = 0; i < 2; i++) {
        int tx = 8 + i * 116;
        lv_obj_t * tab = f_obj(g_nav_bar, tx, 0, 116, 80);
        lv_obj_add_flag(tab, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_clear_flag(tab, LV_OBJ_FLAG_GESTURE_BUBBLE);
        lv_obj_add_event_cb(tab, nav_tab_cb, LV_EVENT_SHORT_CLICKED, (void *) (intptr_t) i);

        lv_obj_t * pill = f_obj(tab, 26, 12, 64, 32);
        lv_obj_set_style_radius(pill, 16, 0);
        g_nav_pills[i] = pill;

        lv_obj_t * ic = shelf_icon_create(pill, k_nav_ics[i], 20, 4, 24);
        g_nav_icons[i] = ic;

        lv_obj_t * lb = lv_label_create(tab);
        lv_label_set_text(lb, TR(k_nav_lbls[i]));
        set_font(lb, g_font_12 ? g_font_12 : g_font_14);
        lv_obj_set_style_text_align(lb, LV_TEXT_ALIGN_CENTER, 0);
        lv_obj_set_pos(lb, 0, 48);
        lv_obj_set_size(lb, 116, 18);
        g_nav_labels[i] = lb;
    }

    shelf_otg_get_state(&g_otg_cache);
    g_last_otg_seq = g_otg_cache.seq;
    g_last_otg_tick = lv_tick_get();
    g_last_assoc_rev = shelf_file_assoc_global_rev();

    show_top_tab(FILES_TAB_BROWSE, false);
}

static void app_tick(void)
{
    /* 1. Poll background local package installation progress */
    bool busy = false, done = false, ok = false;
    uint64_t done_b = 0, total_b = 1;
    char err[128] = "";
    pthread_mutex_lock(&g_pkg_lock);
    busy = g_pkg_busy;
    done = g_pkg_done;
    ok = g_pkg_ok;
    done_b = g_pkg_done_bytes;
    total_b = g_pkg_total_bytes > 0 ? g_pkg_total_bytes : 1;
    snprintf(err, sizeof(err), "%s", g_pkg_err);
    if (done) g_pkg_done = false;
    pthread_mutex_unlock(&g_pkg_lock);

    if (busy && g_modal && g_modal_mode == 'p') {
        uint64_t num = done_b > total_b ? total_b : done_b;
        int w = (int) ((num * 388ull) / total_b);
        if (w < 16) w = 16;
        if (w > 388) w = 388;
        if (g_pkg_prog_fill) lv_obj_set_width(g_pkg_prog_fill, w);
        if (g_pkg_prog_lbl) {
            int pct = (int) ((num * 100ull) / total_b);
            char pbuf[64];
            if (total_b >= 1024ull * 1024ull) {
                snprintf(pbuf, sizeof(pbuf), "%.1f / %.1f MB (%d%%)",
                         (double) num / (1024.0 * 1024.0),
                         (double) total_b / (1024.0 * 1024.0), pct);
            } else {
                snprintf(pbuf, sizeof(pbuf), "%llu / %llu KB (%d%%)",
                         (unsigned long long) ((num + 512ull) / 1024ull),
                         (unsigned long long) ((total_b + 512ull) / 1024ull), pct);
            }
            lv_label_set_text(g_pkg_prog_lbl, pbuf);
        }
    }
    if (done) {
        close_modal_immediate();
        if (ok) {
            if (g_pkg_info.kind == SHELF_PKG_APP) {
                shelf_ui_reload_apps();
                char msg[128];
                snprintf(msg, sizeof(msg), TR("已安装 %s，桌面图标已更新"), g_pkg_info.name);
                shelf_ui_toast(msg, 2000);
            } else {
                if (g_pkg_apply_after) {
                    shelf_ui_set_icon_pack(g_pkg_info.id);
                    shelf_ui_refresh_icons();
                    char msg[128];
                    snprintf(msg, sizeof(msg), TR("已应用图标主题「%s」"), g_pkg_info.name);
                    shelf_ui_toast(msg, 2000);
                } else {
                    char msg[128];
                    snprintf(msg, sizeof(msg), TR("图标包「%s」已安装"), g_pkg_info.name);
                    shelf_ui_toast(msg, 2000);
                }
            }
        } else {
            shelf_ui_toast(err[0] ? err : TR("解压安装失败"), 2200);
        }
    }

    /* 2. Auto-refresh whenever third-party file associations change */
    uint32_t arev = shelf_file_assoc_global_rev();
    if (arev != g_last_assoc_rev && !g_modal) {
        g_last_assoc_rev = arev;
        if (g_in_browse) refresh_dir();
        else if (g_cur_tab == FILES_TAB_SETTINGS) refresh_settings();
    }

    /* 3. Poll USB OTG hotplug */
    if (lv_tick_elaps(g_last_otg_tick) < 800) return;
    g_last_otg_tick = lv_tick_get();
    shelf_otg_state_t ost;
    shelf_otg_get_state(&ost);
    if (ost.seq == g_last_otg_seq) return;
    g_last_otg_seq = ost.seq;
    g_otg_cache = ost;
    if (g_modal) return;
    if (!g_in_browse && g_cur_tab == FILES_TAB_BROWSE) {
        refresh_home();
    } else if (g_in_browse && g_vol_is_external && access(g_dir, F_OK) != 0) {
        shelf_ui_toast(TR("外部存储已断开"), 1800);
        show_top_tab(FILES_TAB_BROWSE, true);
    }
}

static void app_destroy(void)
{
    shelf_tab_transition_cancel(&g_trans, g_page_host);
    if (g_nav_bar) lv_anim_delete(g_nav_bar, anim_y_cb);
    if (g_sys_wrap) lv_anim_delete(g_sys_wrap, sys_reveal_anim_cb);
    close_modal_immediate();
    shelf_ime_hide();
    g_parent = NULL;
    g_page_host = NULL;
    g_home_view = NULL;
    g_home_list = NULL;
    g_settings_view = NULL;
    g_settings_list = NULL;
    g_browse_view = NULL;
    g_list = NULL;
    g_float_back = NULL;
    g_float_add = NULL;
    g_nav_bar = NULL;
    memset(g_nav_pills, 0, sizeof(g_nav_pills));
    memset(g_nav_icons, 0, sizeof(g_nav_icons));
    memset(g_nav_labels, 0, sizeof(g_nav_labels));
    memset(g_sort_radios, 0, sizeof(g_sort_radios));
    g_hid_track = g_hid_knob = NULL;
    g_sys_wrap = g_sys_track = g_sys_knob = NULL;
    g_settings_card = NULL;
    g_sys_note = NULL;
    g_assoc_section = NULL;
}

static const shelf_app_ops_t g_files_ops = {
    .id = "files",
    .create = app_create,
    .tick = app_tick,
    .destroy = app_destroy,
};
SHELF_APP_REGISTER(g_files_ops);

#ifdef HOST_PREVIEW
void shelf_files_preview_open_pkg(const char * path)
{
    open_pkg_modal(path);
}

void shelf_files_preview_browse(const char * dir)
{
    if (dir && dir[0]) open_volume(dir, TR("存储卡"), false, false);
    else open_volume(g_internal_root, TR("存储卡"), false, false);
}

void shelf_files_preview_tab(int tab)
{
    show_top_tab(tab, false);
}

void shelf_files_preview_action_sheet(int idx)
{
    open_action_sheet(idx);
}
#endif
