#define _GNU_SOURCE
#include "shelf_light.h"
#include "shelf_app_api.h"
#include "shelf_audio.h"
#include "shelf_gallery.h"
#include "shelf_image.h"
#include "shelf_ime.h"
#include "shelf_otg.h"
#include "shelf_video.h"
#include "shelf_icon.h"

#include <ctype.h>
#include <dirent.h>
#include <errno.h>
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
static char g_modal_mode; /* 'r' rename, 'd' delete, 'n' new folder */
static lv_obj_t * g_modal_input;
static uint32_t g_last_otg_seq;
static uint32_t g_last_otg_tick;
static const char * g_view_paths[160];
static char g_view_bufs[160][800];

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
        snprintf(buf, sizeof(buf), "存储卡%s", rel);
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
        snprintf(msg, sizeof(msg), "正在播放：%s", tracks[found].title);
    } else {
        const char * base = strrchr(path, '/');
        base = base ? base + 1 : path;
        shelf_audio_command("play_path %s", path);
        snprintf(msg, sizeof(msg), "正在播放：%s", base);
    }
    shelf_audio_free_list(tracks, count);
    set_status(msg);
}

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
    if (is_audio_ext(en->name)) {
        open_audio_file(path);
    } else if (shelf_video_is_supported(path)) {
        if (shelf_video_launch(path))
            set_status("视频播放结束");
        else
            set_status("无法启动视频播放器");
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
        set_status("此文件类型暂不支持打开");
    }
}

static void back_clicked_cb(lv_event_t * e);

static void modal_card_cb(lv_event_t * e)
{
    lv_event_stop_bubbling(e);
}

static void modal_cancel_cb(lv_event_t * e)
{
    lv_event_stop_bubbling(e);
    close_modal();
}

static void modal_backdrop_cb(lv_event_t * e)
{
    (void) e;
    close_modal();
}

static void modal_confirm_cb(lv_event_t * e)
{
    lv_event_stop_bubbling(e);
    if (g_modal_mode == 'd') {
        if (unlink(g_modal_path) == 0) {
            set_status("已删除");
        } else if (rmdir(g_modal_path) == 0) {
            set_status("已删除文件夹");
        } else {
            set_status("无法删除（文件夹可能不为空）");
        }
        close_modal();
        refresh_dir();
        return;
    }
    const char * name = g_modal_input ? lv_textarea_get_text(g_modal_input) : "";
    if (!name || !name[0] || strchr(name, '/') || strchr(name, '\\') ||
        strcmp(name, ".") == 0 || strcmp(name, "..") == 0) {
        set_status("名称无效");
        return;
    }
    char target[800];
    if (g_modal_mode == 'n') {
        snprintf(target, sizeof(target), "%s/%s", g_dir, name);
        if (mkdir(target, 0755) == 0) set_status("已新建文件夹");
        else set_status("新建失败");
    } else if (g_modal_mode == 'r') {
        char parent_path[600];
        snprintf(parent_path, sizeof(parent_path), "%s", g_modal_path);
        char * slash = strrchr(parent_path, '/');
        if (slash) {
            *slash = '\0';
            snprintf(target, sizeof(target), "%s/%s", parent_path, name);
            if (rename(g_modal_path, target) == 0) set_status("已重命名");
            else set_status("重命名失败");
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
    lv_obj_add_event_cb(card, modal_card_cb, LV_EVENT_SHORT_CLICKED, NULL);

    lv_obj_t * p = lv_label_create(card);
    lv_label_set_text(p, prompt);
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
    lv_label_set_text(cl, "取消");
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
    lv_label_set_text(ol, "确定");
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
    lv_obj_add_event_cb(card, modal_card_cb, LV_EVENT_SHORT_CLICKED, NULL);
    lv_obj_t * t = lv_label_create(card);
    lv_label_set_text(t, "确认删除？");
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
    lv_label_set_text(cl, "取消");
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
    lv_label_set_text(dl, "删除");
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
        set_status("无法读取目录");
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
        uint32_t icon_col = en->dir ? 0xE0A23C :
                            shelf_video_is_supported(en->name) ? 0xE0663C :
                            is_audio_ext(en->name) ? 0x3478F6 :
                            is_img ? 0xE86A5A : 0x6B7385;
        lv_obj_set_style_bg_color(icon, lv_color_hex(icon_col), 0);
        lv_obj_set_style_bg_opa(icon, 220, 0);
        lv_obj_set_style_radius(icon, 12, 0);
        const char * icon_name = en->dir ? "folder" :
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
        if (en->dir) snprintf(sub, sizeof(sub), "文件夹");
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
        lv_label_set_text(empty, "空文件夹");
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
    lv_label_set_text(g_title, "文件");
    set_font(g_title, g_font_30);
    lv_obj_set_style_text_color(g_title, lv_color_hex(LIGHT_INK), 0);
    lv_obj_set_pos(g_title, 84, 50);

    g_path_label = lv_label_create(parent);
    lv_label_set_text(g_path_label, "存储卡");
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
    lv_label_set_text(al, "新建文件夹");
    set_font(al, g_font_12);
    lv_obj_set_style_text_color(al, lv_color_white(), 0);
    lv_obj_set_pos(al, 50, 15);

    g_status = lv_label_create(parent);
    set_font(g_status, g_font_12);
    lv_obj_set_style_text_color(g_status, lv_color_hex(LIGHT_MUTED), 0);
    lv_obj_set_pos(g_status, 26, 136);
    lv_obj_set_size(g_status, 430, 18);
    lv_label_set_text(g_status, "点击音频/视频可直接播放");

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

    shelf_otg_state_t ost;
    shelf_otg_get_state(&ost);
    g_last_otg_seq = ost.seq;
    g_last_otg_tick = lv_tick_get();
    refresh_dir();
}

static void app_tick(void)
{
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
