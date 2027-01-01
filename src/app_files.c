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
#include <unistd.h>

#define FILE_MAX_ENTRIES 256
#define FILE_NAME_MAX 192

typedef struct {
    char name[FILE_NAME_MAX];
    bool dir;
    uint64_t size;
} file_entry_t;

static lv_obj_t * g_parent;
static lv_obj_t * g_title;
static lv_obj_t * g_path_label;
static lv_obj_t * g_list;
static lv_obj_t * g_status;
static lv_obj_t * g_modal;
static char g_root[512];
static char g_dir[512];
static file_entry_t g_entries[FILE_MAX_ENTRIES];
static int g_entry_count;
static char g_modal_path[600];
static char g_modal_mode; /* 'r' rename, 'd' delete, 'n' new folder, 'p' package */
static lv_obj_t * g_modal_input;
static uint32_t g_last_otg_seq;
static uint32_t g_last_otg_tick;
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

static const char * ext_of(const char * name)
{
    const char * dot = strrchr(name, '.');
    return dot ? dot : "";
}

static bool is_audio_ext(const char * name)
{
    static const char * exts[] = {
        ".wav", ".flac", ".mp3", ".ogg", ".oga", ".aac", ".m4a", ".opus", ".aif", ".aiff"
    };
    for (size_t i = 0; i < sizeof(exts) / sizeof(exts[0]); i++)
        if (strcasecmp(ext_of(name), exts[i]) == 0) return true;
    return false;
}

static int entry_cmp(const void * a, const void * b)
{
    const file_entry_t * x = (const file_entry_t *) a;
    const file_entry_t * y = (const file_entry_t *) b;
    if (x->dir != y->dir) return x->dir ? -1 : 1;
    return strcasecmp(x->name, y->name);
}

static void format_size(uint64_t size, char * out, size_t cap)
{
    if (size >= 1048576ull) snprintf(out, cap, "%.1f MB", (double) size / 1048576.0);
    else if (size >= 1024ull) snprintf(out, cap, "%.1f KB", (double) size / 1024.0);
    else snprintf(out, cap, "%llu B", (unsigned long long) size);
}

static void set_status(const char * text)
{
    if (g_status) lv_label_set_text(g_status, text ? text : "");
}

static void close_modal(void)
{
    if (g_modal) {
        lv_obj_delete(g_modal);
        g_modal = NULL;
    }
    g_modal_input = NULL;
    g_modal_mode = 0;
    g_modal_path[0] = '\0';
}

static void update_path_labels(void)
{
    if (g_path_label) {
        const char * rel = g_dir;
        size_t rl = strlen(g_root);
        if (strncmp(g_dir, g_root, rl) != 0) rel = "/";
        else if (g_dir[rl] == '\0') rel = "/";
        else rel = g_dir + rl;
        char buf[600];
        snprintf(buf, sizeof(buf), "%s%s", TR("存储卡"), rel);
        lv_label_set_text(g_path_label, buf);
    }
}

static void refresh_dir(void);

static void navigate_to(const char * path)
{
    if (!path || !path[0]) return;
    snprintf(g_dir, sizeof(g_dir), "%s", path);
    refresh_dir();
}

static void go_parent(void)
{
    size_t rl = strlen(g_root);
    if (strcmp(g_dir, g_root) == 0) return;
    char tmp[512];
    snprintf(tmp, sizeof(tmp), "%s", g_dir);
    char * slash = strrchr(tmp, '/');
    if (!slash) return;
    if (slash == tmp) tmp[1] = '\0';
    else *slash = '\0';
    if (strlen(tmp) < rl) snprintf(tmp, sizeof(tmp), "%s", g_root);
    navigate_to(tmp);
}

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
    set_status(msg);
}

static void open_pkg_modal(const char * path);

static void row_clicked_cb(lv_event_t * e)
{
    lv_event_stop_bubbling(e);
    int idx = (int) (intptr_t) lv_event_get_user_data(e);
    if (idx < 0 || idx >= g_entry_count) return;
    const file_entry_t * en = &g_entries[idx];
    char path[800];
    snprintf(path, sizeof(path), "%s/%s", g_dir, en->name);
    if (en->dir) {
        navigate_to(path);
        return;
    }
    if (shelf_pkg_kind_from_name(en->name) != SHELF_PKG_NONE) {
        open_pkg_modal(path);
    } else if (is_audio_ext(en->name)) {
        open_audio_file(path);
    } else if (shelf_video_is_supported(path)) {
        if (shelf_video_launch(path))
            set_status(TR("视频播放结束"));
        else
            set_status(TR("无法启动视频播放器"));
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
    } else {
        set_status(TR("此文件类型暂不支持打开"));
    }
}

static void back_clicked_cb(lv_event_t * e);

static void modal_cancel_cb(lv_event_t * e)
{
    lv_event_stop_bubbling(e);
    if (g_modal_mode == 'p' && g_pkg_busy) return;
    close_modal();
}

static void modal_backdrop_cb(lv_event_t * e)
{
    (void) e;
    if (g_modal_mode == 'p' && g_pkg_busy) return;
    close_modal();
}

static void pkg_card_cb(lv_event_t * e)
{
    lv_event_stop_bubbling(e);
}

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

    close_modal();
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
    lv_obj_set_style_bg_color(g_modal, lv_color_hex(0x000000), 0);
    lv_obj_set_style_bg_opa(g_modal, 150, 0);
    lv_obj_add_event_cb(g_modal, modal_backdrop_cb, LV_EVENT_SHORT_CLICKED, NULL);

    lv_obj_t * card = f_obj(g_modal, 28, card_y, 424, card_h);
    lv_obj_add_flag(card, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(card, LV_OBJ_FLAG_GESTURE_BUBBLE);
    light_surface(card, 0xFAF9FC, 28);
    lv_obj_add_event_cb(card, pkg_card_cb, LV_EVENT_SHORT_CLICKED, NULL);

    /* Icon badge + package name + type pill */
    lv_obj_t * ic = f_obj(card, 22, 22, 52, 52);
    lv_obj_set_style_bg_color(ic, lv_color_hex(is_pack ? 0x9C4F96 : LIGHT_PRIMARY), 0);
    lv_obj_set_style_bg_opa(ic, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(ic, 16, 0);
    lv_obj_t * ic_img = shelf_icon_create(ic, is_pack ? "palette" : "inventory_2", 14, 14, 24);
    if (ic_img) {
        lv_obj_set_style_image_recolor(ic_img, lv_color_white(), 0);
        lv_obj_set_style_image_recolor_opa(ic_img, LV_OPA_COVER, 0);
    }

    lv_obj_t * tl = lv_label_create(card);
    lv_label_set_text(tl, info.name);
    set_font(tl, g_font_24 ? g_font_24 : g_font_18);
    lv_label_set_long_mode(tl, LV_LABEL_LONG_MODE_DOTS);
    lv_obj_set_style_text_color(tl, lv_color_hex(LIGHT_INK), 0);
    lv_obj_set_pos(tl, 88, 22);
    lv_obj_set_size(tl, 314, 30);

    lv_obj_t * sub = lv_label_create(card);
    lv_label_set_text(sub, is_pack ? TR("Shelf 图标包 (.sipk)") : TR("Shelf 应用包 (.spkg)"));
    set_font(sub, g_font_14);
    lv_obj_set_style_text_color(sub, lv_color_hex(LIGHT_ACCENT), 0);
    lv_obj_set_pos(sub, 88, 54);

    /* Metadata info block */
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

    /* Progress bar container (hidden until Install clicked) */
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

    /* Action buttons row */
    g_pkg_btn_row = f_obj(card, 18, cur_y + 4, 388, 50);
    lv_obj_t * cancel = f_obj(g_pkg_btn_row, 0, 0, 186, 48);
    lv_obj_add_flag(cancel, LV_OBJ_FLAG_CLICKABLE);
    light_surface(cancel, LIGHT_SURFACE, 24);
    lv_obj_add_event_cb(cancel, modal_cancel_cb, LV_EVENT_SHORT_CLICKED, NULL);
    lv_obj_t * cl = lv_label_create(cancel);
    lv_label_set_text(cl, TR("取消"));
    set_font(cl, g_font_18 ? g_font_18 : g_font_14);
    lv_obj_set_style_text_color(cl, lv_color_hex(LIGHT_INK), 0);
    lv_obj_center(cl);

    lv_obj_t * inst = f_obj(g_pkg_btn_row, 202, 0, 186, 48);
    lv_obj_add_flag(inst, LV_OBJ_FLAG_CLICKABLE);
    light_surface(inst, LIGHT_PRIMARY, 24);
    lv_obj_add_event_cb(inst, pkg_install_confirm_cb, LV_EVENT_SHORT_CLICKED, NULL);
    lv_obj_t * il = lv_label_create(inst);
    lv_label_set_text(il, TR("安装"));
    set_font(il, g_font_18 ? g_font_18 : g_font_14);
    lv_obj_set_style_text_color(il, lv_color_white(), 0);
    lv_obj_center(il);
}

static void modal_confirm_cb(lv_event_t * e)
{
    (void) e;
    if (g_modal_mode == 'd') {
        if (unlink(g_modal_path) == 0) {
            set_status(TR("已删除"));
        } else if (rmdir(g_modal_path) == 0) {
            set_status(TR("已删除文件夹"));
        } else {
            set_status(TR("无法删除（文件夹可能不为空）"));
        }
        close_modal();
        refresh_dir();
        return;
    }
    const char * name = g_modal_input ? lv_textarea_get_text(g_modal_input) : "";
    if (!name || !name[0] || strchr(name, '/') || strchr(name, '\\') ||
        strcmp(name, ".") == 0 || strcmp(name, "..") == 0) {
        set_status(TR("名称无效"));
        return;
    }
    char target[800];
    if (g_modal_mode == 'n') {
        snprintf(target, sizeof(target), "%s/%s", g_dir, name);
        if (mkdir(target, 0755) == 0) set_status(TR("已新建文件夹"));
        else set_status(TR("新建失败"));
    } else if (g_modal_mode == 'r') {
        char parent_path[600];
        snprintf(parent_path, sizeof(parent_path), "%s", g_modal_path);
        char * slash = strrchr(parent_path, '/');
        if (slash) {
            *slash = '\0';
            snprintf(target, sizeof(target), "%s/%s", parent_path, name);
            if (rename(g_modal_path, target) == 0) set_status(TR("已重命名"));
            else set_status(TR("重命名失败"));
        }
    }
    close_modal();
    refresh_dir();
}

static void open_input_modal(char mode, const char * path, const char * prompt, const char * initial)
{
    close_modal();
    shelf_ime_hide();
    g_modal_mode = mode;
    if (path) snprintf(g_modal_path, sizeof(g_modal_path), "%s", path);
    g_modal = f_obj(g_parent, 0, 0, SHELF_W, SHELF_H);
    lv_obj_add_flag(g_modal, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_bg_color(g_modal, lv_color_hex(0x000000), 0);
    lv_obj_set_style_bg_opa(g_modal, 150, 0);
    lv_obj_add_event_cb(g_modal, modal_backdrop_cb, LV_EVENT_SHORT_CLICKED, NULL);
    lv_obj_t * card = f_obj(g_modal, 32, 170, 416, 180);
    lv_obj_add_flag(card, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(card, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_set_style_bg_color(card, lv_color_hex(LIGHT_SURFACE), 0);
    lv_obj_set_style_bg_opa(card, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(card, 22, 0);
    lv_obj_add_event_cb(card, modal_cancel_cb, LV_EVENT_SHORT_CLICKED, NULL);

    lv_obj_t * p = lv_label_create(card);
    lv_label_set_text(p, TR(prompt));
    set_font(p, g_font_14);
    lv_obj_set_style_text_color(p, lv_color_hex(LIGHT_MUTED), 0);
    lv_obj_set_pos(p, 18, 14);

    g_modal_input = lv_textarea_create(card);
    lv_obj_set_pos(g_modal_input, 16, 46);
    lv_obj_set_size(g_modal_input, 384, 46);
    lv_textarea_set_one_line(g_modal_input, true);
    lv_textarea_set_max_length(g_modal_input, 120);
    set_font(g_modal_input, g_font_18 ? g_font_18 : g_font_14);
    lv_obj_set_style_text_color(g_modal_input, lv_color_hex(LIGHT_INK), 0);
    lv_obj_set_style_bg_color(g_modal_input, lv_color_hex(LIGHT_SURFACE), 0);
    lv_obj_set_style_bg_opa(g_modal_input, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(g_modal_input, 1, 0);
    lv_obj_set_style_border_color(g_modal_input, lv_color_white(), 0);
    lv_obj_set_style_border_opa(g_modal_input, 24, 0);
    lv_obj_set_style_radius(g_modal_input, 12, 0);
    lv_obj_set_style_pad_all(g_modal_input, 8, 0);
    lv_obj_clear_flag(g_modal_input, LV_OBJ_FLAG_GESTURE_BUBBLE);
    shelf_ime_attach(g_modal_input);
    if (initial && initial[0]) lv_textarea_set_text(g_modal_input, initial);

    lv_obj_t * cancel = f_obj(card, 160, 112, 112, 48);
    lv_obj_add_flag(cancel, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_bg_color(cancel, lv_color_hex(LIGHT_SURFACE), 0);
    lv_obj_set_style_bg_opa(cancel, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_opa(cancel, 28, LV_PART_MAIN | LV_STATE_PRESSED);
    lv_obj_set_style_radius(cancel, 16, 0);
    lv_obj_add_event_cb(cancel, modal_cancel_cb, LV_EVENT_SHORT_CLICKED, NULL);
    lv_obj_t * cl = lv_label_create(cancel);
    lv_label_set_text(cl, TR("取消"));
    set_font(cl, g_font_14);
    lv_obj_set_style_text_color(cl, lv_color_hex(LIGHT_INK), 0);
    lv_obj_center(cl);

    lv_obj_t * ok = f_obj(card, 284, 112, 112, 48);
    lv_obj_add_flag(ok, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_bg_color(ok, lv_color_hex(LIGHT_PRIMARY), 0);
    lv_obj_set_style_bg_opa(ok, LV_OPA_COVER, 0);
    lv_obj_set_style_opa(ok, 205, LV_STATE_PRESSED);
    lv_obj_set_style_radius(ok, 16, 0);
    lv_obj_add_event_cb(ok, modal_confirm_cb, LV_EVENT_SHORT_CLICKED, NULL);
    lv_obj_t * ol = lv_label_create(ok);
    lv_label_set_text(ol, TR("确定"));
    set_font(ol, g_font_14);
    lv_obj_set_style_text_color(ol, lv_color_white(), 0);
    lv_obj_center(ol);
    shelf_ime_show(g_modal_input);
}

static void open_delete_modal(const char * path, const char * name)
{
    close_modal();
    shelf_ime_hide();
    g_modal_mode = 'd';
    snprintf(g_modal_path, sizeof(g_modal_path), "%s", path);
    g_modal = f_obj(g_parent, 0, 0, SHELF_W, SHELF_H);
    lv_obj_add_flag(g_modal, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_bg_color(g_modal, lv_color_hex(0x000000), 0);
    lv_obj_set_style_bg_opa(g_modal, 150, 0);
    lv_obj_add_event_cb(g_modal, modal_backdrop_cb, LV_EVENT_SHORT_CLICKED, NULL);
    lv_obj_t * card = f_obj(g_modal, 50, 270, 380, 190);
    lv_obj_add_flag(card, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(card, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_set_style_bg_color(card, lv_color_hex(LIGHT_SURFACE), 0);
    lv_obj_set_style_bg_opa(card, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(card, 24, 0);
    lv_obj_add_event_cb(card, modal_cancel_cb, LV_EVENT_SHORT_CLICKED, NULL);
    lv_obj_t * t = lv_label_create(card);
    lv_label_set_text(t, TR("确认删除？"));
    set_font(t, g_font_18 ? g_font_18 : g_font_14);
    lv_obj_set_style_text_color(t, lv_color_hex(LIGHT_INK), 0);
    lv_obj_set_pos(t, 24, 26);
    lv_obj_t * s = lv_label_create(card);
    lv_label_set_text(s, name ? name : "");
    set_font(s, g_font_12);
    lv_obj_set_style_text_color(s, lv_color_hex(LIGHT_MUTED), 0);
    lv_label_set_long_mode(s, LV_LABEL_LONG_MODE_DOTS);
    lv_obj_set_pos(s, 24, 58);
    lv_obj_set_size(s, 330, 20);
    lv_obj_t * cancel = f_obj(card, 24, 112, 156, 48);
    lv_obj_add_flag(cancel, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_bg_color(cancel, lv_color_hex(LIGHT_SURFACE), 0);
    lv_obj_set_style_bg_opa(cancel, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_opa(cancel, 28, LV_PART_MAIN | LV_STATE_PRESSED);
    lv_obj_set_style_radius(cancel, 18, 0);
    lv_obj_add_event_cb(cancel, modal_cancel_cb, LV_EVENT_SHORT_CLICKED, NULL);
    lv_obj_t * cl = lv_label_create(cancel);
    lv_label_set_text(cl, TR("取消"));
    set_font(cl, g_font_14);
    lv_obj_set_style_text_color(cl, lv_color_hex(LIGHT_INK), 0);
    lv_obj_center(cl);
    lv_obj_t * del = f_obj(card, 200, 112, 156, 48);
    lv_obj_add_flag(del, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_bg_color(del, lv_color_hex(LIGHT_ERROR), 0);
    lv_obj_set_style_bg_opa(del, LV_OPA_COVER, 0);
    lv_obj_set_style_opa(del, 205, LV_STATE_PRESSED);
    lv_obj_set_style_radius(del, 18, 0);
    lv_obj_add_event_cb(del, modal_confirm_cb, LV_EVENT_SHORT_CLICKED, NULL);
    lv_obj_t * dl = lv_label_create(del);
    lv_label_set_text(dl, TR("删除"));
    set_font(dl, g_font_14);
    lv_obj_set_style_text_color(dl, lv_color_white(), 0);
    lv_obj_center(dl);
}

static void rename_btn_cb(lv_event_t * e)
{
    lv_event_stop_bubbling(e);
    int idx = (int) (intptr_t) lv_event_get_user_data(e);
    if (idx < 0 || idx >= g_entry_count) return;
    char path[800];
    snprintf(path, sizeof(path), "%s/%s", g_dir, g_entries[idx].name);
    open_input_modal('r', path, "重命名", g_entries[idx].name);
}

static void delete_btn_cb(lv_event_t * e)
{
    lv_event_stop_bubbling(e);
    int idx = (int) (intptr_t) lv_event_get_user_data(e);
    if (idx < 0 || idx >= g_entry_count) return;
    char path[800];
    snprintf(path, sizeof(path), "%s/%s", g_dir, g_entries[idx].name);
    open_delete_modal(path, g_entries[idx].name);
}

static void new_folder_cb(lv_event_t * e)
{
    (void) e;
    open_input_modal('n', NULL, "新建文件夹", "");
}

static void refresh_dir(void)
{
    if (!g_list) return;
    shelf_ime_hide();
    close_modal();
    lv_obj_clean(g_list);
    g_entry_count = 0;
    DIR * d = opendir(g_dir);
    if (!d) {
        set_status(TR("无法读取目录"));
        update_path_labels();
        return;
    }
    struct dirent * ent;
    while ((ent = readdir(d)) != NULL && g_entry_count < FILE_MAX_ENTRIES) {
        if (ent->d_name[0] == '.' && strcasecmp(ent->d_name, ".Firmware") != 0)
            continue;
        char path[800];
        snprintf(path, sizeof(path), "%s/%s", g_dir, ent->d_name);
        struct stat st;
        if (stat(path, &st) != 0) continue;
        file_entry_t * en = &g_entries[g_entry_count++];
        memset(en, 0, sizeof(*en));
        snprintf(en->name, sizeof(en->name), "%s", ent->d_name);
        en->dir = S_ISDIR(st.st_mode);
        en->size = (uint64_t) st.st_size;
    }
    closedir(d);
    if (g_entry_count > 1)
        qsort(g_entries, (size_t) g_entry_count, sizeof(g_entries[0]), entry_cmp);
    update_path_labels();

    for (int i = 0; i < g_entry_count; i++) {
        file_entry_t * en = &g_entries[i];
        int y = i * 74;
        lv_obj_t * row = f_obj(g_list, 0, y, 448, 66);
        lv_obj_add_flag(row, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_clear_flag(row, LV_OBJ_FLAG_GESTURE_BUBBLE);
        lv_obj_set_style_bg_color(row, lv_color_hex(LIGHT_SURFACE), 0);
        lv_obj_set_style_bg_opa(row, LV_OPA_COVER, 0);
        lv_obj_set_style_radius(row, 18, 0);
        lv_obj_add_event_cb(row, row_clicked_cb, LV_EVENT_SHORT_CLICKED, (void *) (intptr_t) i);

        lv_obj_t * icon = f_obj(row, 12, 13, 40, 40);
        lv_obj_clear_flag(icon, LV_OBJ_FLAG_CLICKABLE);
        bool is_img = !en->dir && shelf_image_ext_supported(en->name);
        shelf_pkg_kind_t pkg_kind = en->dir ? SHELF_PKG_NONE : shelf_pkg_kind_from_name(en->name);
        uint32_t icon_col = en->dir ? 0xE0A23C :
                            pkg_kind == SHELF_PKG_APP ? 0x6750A4 :
                            pkg_kind == SHELF_PKG_ICON_PACK ? 0x9C4F96 :
                            shelf_video_is_supported(en->name) ? 0xE0663C :
                            is_audio_ext(en->name) ? 0x3478F6 :
                            is_img ? 0xE86A5A : 0x6B7385;
        lv_obj_set_style_bg_color(icon, lv_color_hex(icon_col), 0);
        lv_obj_set_style_bg_opa(icon, 220, 0);
        lv_obj_set_style_radius(icon, 12, 0);
        const char * icon_name = en->dir ? "folder" :
                                 pkg_kind == SHELF_PKG_APP ? "inventory_2" :
                                 pkg_kind == SHELF_PKG_ICON_PACK ? "palette" :
                                 shelf_video_is_supported(en->name) ? "video_library" :
                                 is_audio_ext(en->name) ? "music_note" :
                                 is_img ? "photo_library" : "description";
        shelf_icon_create(icon, icon_name, 8, 8, 24);

        lv_obj_t * name = lv_label_create(row);
        lv_label_set_text(name, en->name);
        set_font(name, g_font_18 ? g_font_18 : g_font_14);
        lv_obj_set_style_text_color(name, lv_color_hex(LIGHT_INK), 0);
        lv_label_set_long_mode(name, LV_LABEL_LONG_MODE_DOTS);
        lv_obj_set_pos(name, 64, 10);
        lv_obj_set_size(name, 280, 24);

        char sub[48];
        if (en->dir) snprintf(sub, sizeof(sub), "%s", TR("文件夹"));
        else format_size(en->size, sub, sizeof(sub));
        lv_obj_t * sl = lv_label_create(row);
        lv_label_set_text(sl, sub);
        set_font(sl, g_font_12);
        lv_obj_set_style_text_color(sl, lv_color_hex(LIGHT_MUTED), 0);
        lv_obj_set_pos(sl, 64, 37);

        lv_obj_t * ren = f_obj(row, 352, 9, 48, 48);
        lv_obj_add_flag(ren, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_clear_flag(ren, LV_OBJ_FLAG_GESTURE_BUBBLE);
        lv_obj_set_style_bg_color(ren, lv_color_hex(LIGHT_SURFACE), 0);
        lv_obj_set_style_bg_opa(ren, LV_OPA_COVER, 0);
        lv_obj_set_style_bg_opa(ren, 24, LV_PART_MAIN | LV_STATE_PRESSED);
        lv_obj_set_style_radius(ren, 24, 0);
        lv_obj_add_event_cb(ren, rename_btn_cb, LV_EVENT_SHORT_CLICKED, (void *) (intptr_t) i);
        light_icon(ren, "edit", 12, 12, 24);

        lv_obj_t * del = f_obj(row, 400, 9, 48, 48);
        lv_obj_add_flag(del, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_clear_flag(del, LV_OBJ_FLAG_GESTURE_BUBBLE);
        lv_obj_set_style_bg_color(del, lv_color_hex(LIGHT_SURFACE), 0);
        lv_obj_set_style_bg_opa(del, LV_OPA_COVER, 0);
        lv_obj_set_style_bg_opa(del, 160, LV_PART_MAIN | LV_STATE_PRESSED);
        lv_obj_set_style_radius(del, 24, 0);
        lv_obj_add_event_cb(del, delete_btn_cb, LV_EVENT_SHORT_CLICKED, (void *) (intptr_t) i);
        light_icon(del, "delete", 12, 12, 24);
    }
    if (g_entry_count == 0) {
        lv_obj_t * empty = lv_label_create(g_list);
        lv_label_set_text(empty, TR("空文件夹"));
        set_font(empty, g_font_18 ? g_font_18 : g_font_14);
        lv_obj_set_style_text_color(empty, lv_color_hex(LIGHT_MUTED), 0);
        lv_obj_set_pos(empty, 0, 140);
        lv_obj_set_width(empty, 448);
        lv_obj_set_style_text_align(empty, LV_TEXT_ALIGN_CENTER, 0);
    }
    lv_obj_t * spacer = f_obj(g_list, 0, g_entry_count * 74 + 40, 1, 40);
    lv_obj_clear_flag(spacer, LV_OBJ_FLAG_CLICKABLE);
}

static void back_clicked_cb(lv_event_t * e)
{
    (void) e;
    go_parent();
}

static void app_create(lv_obj_t * parent, const shelf_app_t * app)
{
    (void) app;
    light_page(parent);
    g_parent = parent;
    g_modal = NULL;
    g_modal_input = NULL;
    g_entry_count = 0;
    if (access("/card", F_OK) == 0) {
        snprintf(g_root, sizeof(g_root), "/card");
    } else {
        const char * env = getenv("SHELF_ROOT");
        snprintf(g_root, sizeof(g_root), "%s", (env && env[0]) ? env : "/");
    }
    snprintf(g_dir, sizeof(g_dir), "%s", g_root);

    lv_obj_t * back = f_obj(parent, 16, 40, 48, 48);
    lv_obj_add_flag(back, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(back, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_set_style_bg_color(back, lv_color_hex(LIGHT_SURFACE), 0);
    lv_obj_set_style_bg_opa(back, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_opa(back, 160, LV_PART_MAIN | LV_STATE_PRESSED);
    lv_obj_set_style_radius(back, 24, 0);
    lv_obj_add_event_cb(back, back_clicked_cb, LV_EVENT_SHORT_CLICKED, NULL);
    light_icon(back, "arrow_back", 12, 12, 24);

    g_title = lv_label_create(parent);
    lv_label_set_text(g_title, TR("文件"));
    set_font(g_title, g_font_30);
    lv_obj_set_style_text_color(g_title, lv_color_hex(LIGHT_INK), 0);
    lv_obj_set_pos(g_title, 84, 50);

    g_path_label = lv_label_create(parent);
    lv_label_set_text(g_path_label, TR("存储卡"));
    set_font(g_path_label, g_font_14);
    lv_obj_set_style_text_color(g_path_label, lv_color_hex(LIGHT_MUTED), 0);
    lv_obj_set_pos(g_path_label, 88, 102);
    lv_obj_set_size(g_path_label, 228, 20);
    lv_label_set_long_mode(g_path_label, LV_LABEL_LONG_MODE_DOTS);

    lv_obj_t * add = f_obj(parent, 328, 84, 132, 48);
    lv_obj_add_flag(add, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(add, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_set_style_bg_color(add, lv_color_hex(LIGHT_PRIMARY), 0);
    lv_obj_set_style_bg_opa(add, LV_OPA_COVER, 0);
    lv_obj_set_style_opa(add, 205, LV_STATE_PRESSED);
    lv_obj_set_style_radius(add, 24, 0);
    lv_obj_add_event_cb(add, new_folder_cb, LV_EVENT_SHORT_CLICKED, NULL);
    shelf_icon_create(add, "create_new_folder", 22, 12, 24);
    lv_obj_t * al = lv_label_create(add);
    lv_label_set_text(al, TR("新建文件夹"));
    set_font(al, g_font_12);
    lv_obj_set_style_text_color(al, lv_color_white(), 0);
    lv_obj_set_pos(al, 50, 15);

    g_status = lv_label_create(parent);
    set_font(g_status, g_font_12);
    lv_obj_set_style_text_color(g_status, lv_color_hex(LIGHT_MUTED), 0);
    lv_obj_set_pos(g_status, 26, 136);
    lv_obj_set_size(g_status, 430, 18);
    lv_label_set_text(g_status, TR("点击音频/视频可直接播放"));

    g_list = lv_obj_create(parent);
    lv_obj_remove_style_all(g_list);
    lv_obj_set_pos(g_list, 16, 164);
    lv_obj_set_size(g_list, 448, SHELF_H - 164 - 64);
    lv_obj_set_style_bg_opa(g_list, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(g_list, 0, 0);
    lv_obj_set_style_pad_all(g_list, 0, 0);
    lv_obj_add_flag(g_list, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_clear_flag(g_list, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_set_scroll_dir(g_list, LV_DIR_VER);
    lv_obj_set_scrollbar_mode(g_list, LV_SCROLLBAR_MODE_OFF);
    lv_obj_set_scroll_blit(g_list, true);

    shelf_otg_state_t ost;
    shelf_otg_get_state(&ost);
    g_last_otg_seq = ost.seq;
    g_last_otg_tick = lv_tick_get();
    refresh_dir();
}

static void app_tick(void)
{
    /* Poll background local package installation progress */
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
        close_modal();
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

    if (lv_tick_elaps(g_last_otg_tick) < 800) return;
    g_last_otg_tick = lv_tick_get();
    shelf_otg_state_t ost;
    shelf_otg_get_state(&ost);
    if (ost.seq == g_last_otg_seq) return;
    g_last_otg_seq = ost.seq;
    if (g_modal) return;
    if (strcmp(g_dir, g_root) == 0) {
        refresh_dir();
    } else if (access(g_dir, F_OK) != 0) {
        snprintf(g_dir, sizeof(g_dir), "%s", g_root);
        refresh_dir();
    }
}

static void app_destroy(void)
{
    close_modal();
    shelf_ime_hide();
    g_parent = NULL;
    g_list = NULL;
    g_title = NULL;
    g_path_label = NULL;
    g_status = NULL;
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
#endif
