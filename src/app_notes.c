#define _GNU_SOURCE
#include "shelf_app_api.h"
#include "shelf_ime.h"
#include "shelf_notes.h"
#include "shelf_icon.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <time.h>
#include <unistd.h>

#define NOTES_INITIAL_MAX 96
#define NOTE_LIST_Y 184
#define NOTE_ROW_H 88
#define NOTE_ROW_GAP 8

static lv_obj_t * g_parent;
static lv_obj_t * g_page_list;
static lv_obj_t * g_page_edit;
static lv_obj_t * g_search;
static lv_obj_t * g_list;
static lv_obj_t * g_empty;
static lv_obj_t * g_title;
static lv_obj_t * g_body;
static lv_obj_t * g_status;
static lv_obj_t * g_modal;
static char g_pending_delete[SHELF_NOTE_FILE_MAX];
static char g_cur_file[SHELF_NOTE_FILE_MAX];
static bool g_dirty;
static bool g_loading;
static uint32_t g_last_edit_tick;
static shelf_note_info_t g_items[NOTES_INITIAL_MAX];
static int g_item_count;

static void rebuild_list(void);

static lv_obj_t * note_obj(lv_obj_t * parent, int x, int y, int w, int h)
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

static int utf8_chars(const char * s)
{
    if (!s) return 0;
    int n = 0;
    for (const unsigned char * p = (const unsigned char *) s; *p; p++)
        if ((*p & 0xC0) != 0x80) n++;
    return n;
}

static void update_status(const char * state)
{
    if (!g_status) return;
    int chars = g_body ? utf8_chars(lv_textarea_get_text(g_body)) : 0;
    char buf[64];
    snprintf(buf, sizeof(buf), "%d 字 · %s", chars, state ? state : "");
    lv_label_set_text(g_status, buf);
}

static bool save_current(void)
{
    if (!g_title || !g_body) return false;
    if (!g_cur_file[0] && !g_dirty) return true;
    const char * title = lv_textarea_get_text(g_title);
    const char * body = lv_textarea_get_text(g_body);
    if (!g_cur_file[0] && (!title || !title[0]) && (!body || !body[0])) {
        g_dirty = false;
        return true;
    }
    char out[SHELF_NOTE_FILE_MAX];
    if (!shelf_notes_save(g_cur_file, title, body, out, sizeof(out))) {
        update_status("保存失败");
        return false;
    }
    snprintf(g_cur_file, sizeof(g_cur_file), "%s", out);
    g_dirty = false;
    update_status("已保存");
    return true;
}

static void edit_changed_cb(lv_event_t * e)
{
    (void) e;
    if (g_loading) return;
    g_dirty = true;
    g_last_edit_tick = lv_tick_get();
    update_status("未保存");
}

static void close_modal(void)
{
    if (g_modal) {
        lv_obj_delete(g_modal);
        g_modal = NULL;
    }
    g_pending_delete[0] = '\0';
}

static void modal_delete_confirm_cb(lv_event_t * e)
{
    lv_event_stop_bubbling(e);
    if (g_pending_delete[0]) {
        shelf_notes_delete(g_pending_delete);
        close_modal();
        rebuild_list();
    }
}

static void modal_cancel_cb(lv_event_t * e)
{
    lv_event_stop_bubbling(e);
    close_modal();
}

static void modal_card_cb(lv_event_t * e)
{
    lv_event_stop_bubbling(e);
}

static void modal_backdrop_cb(lv_event_t * e)
{
    (void) e;
    close_modal();
}

static void delete_btn_cb(lv_event_t * e)
{
    lv_event_stop_bubbling(e);
    const char * file = (const char *) lv_event_get_user_data(e);
    if (!file) return;
    snprintf(g_pending_delete, sizeof(g_pending_delete), "%s", file);
    if (g_modal) close_modal();
    g_modal = note_obj(g_parent, 0, 0, SHELF_W, SHELF_H);
    lv_obj_add_flag(g_modal, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_bg_color(g_modal, lv_color_hex(0x000000), 0);
    lv_obj_set_style_bg_opa(g_modal, 150, 0);
    lv_obj_add_event_cb(g_modal, modal_backdrop_cb, LV_EVENT_SHORT_CLICKED, NULL);
    lv_obj_t * card = note_obj(g_modal, 50, 270, 380, 190);
    lv_obj_add_flag(card, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(card, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_set_style_bg_color(card, lv_color_hex(0x1C2436), 0);
    lv_obj_set_style_bg_opa(card, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(card, 24, 0);
    lv_obj_set_style_border_width(card, 1, 0);
    lv_obj_set_style_border_color(card, lv_color_white(), 0);
    lv_obj_set_style_border_opa(card, 24, 0);
    lv_obj_add_event_cb(card, modal_card_cb, LV_EVENT_SHORT_CLICKED, NULL);
    lv_obj_t * t = lv_label_create(card);
    lv_label_set_text(t, "删除这篇笔记？");
    set_font(t, g_font_18 ? g_font_18 : g_font_14);
    lv_obj_set_style_text_color(t, lv_color_white(), 0);
    lv_obj_set_pos(t, 24, 26);
    lv_obj_t * s = lv_label_create(card);
    lv_label_set_text(s, "删除后无法恢复");
    set_font(s, g_font_12);
    lv_obj_set_style_text_color(s, lv_color_hex(0x9AA6B8), 0);
    lv_obj_set_pos(s, 24, 58);
    lv_obj_t * cancel = note_obj(card, 24, 112, 156, 48);
    lv_obj_add_flag(cancel, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_bg_color(cancel, lv_color_white(), 0);
    lv_obj_set_style_bg_opa(cancel, 14, 0);
    lv_obj_set_style_radius(cancel, 18, 0);
    lv_obj_add_event_cb(cancel, modal_cancel_cb, LV_EVENT_SHORT_CLICKED, NULL);
    lv_obj_t * cl = lv_label_create(cancel);
    lv_label_set_text(cl, "取消");
    set_font(cl, g_font_14);
    lv_obj_set_style_text_color(cl, lv_color_white(), 0);
    lv_obj_center(cl);
    lv_obj_t * del = note_obj(card, 200, 112, 156, 48);
    lv_obj_add_flag(del, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_bg_color(del, lv_color_hex(0xE5484D), 0);
    lv_obj_set_style_bg_opa(del, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(del, 18, 0);
    lv_obj_add_event_cb(del, modal_delete_confirm_cb, LV_EVENT_SHORT_CLICKED, NULL);
    lv_obj_t * dl = lv_label_create(del);
    lv_label_set_text(dl, "删除");
    set_font(dl, g_font_14);
    lv_obj_set_style_text_color(dl, lv_color_white(), 0);
    lv_obj_center(dl);
}

static void show_list_page(void);
static void show_edit_page(const char * file);

static void row_clicked_cb(lv_event_t * e)
{
    lv_event_stop_bubbling(e);
    const char * file = (const char *) lv_event_get_user_data(e);
    if (file) show_edit_page(file);
}

static void new_note_cb(lv_event_t * e)
{
    (void) e;
    show_edit_page(NULL);
}

static void back_to_list_cb(lv_event_t * e)
{
    (void) e;
    shelf_ime_hide();
    save_current();
    show_list_page();
}

static void rebuild_list(void)
{
    if (!g_list) return;
    lv_obj_clean(g_list);
    g_item_count = shelf_notes_list(g_items, NOTES_INITIAL_MAX);
    const char * q = g_search ? lv_textarea_get_text(g_search) : "";
    int shown = 0;
    for (int i = 0; i < g_item_count; i++) {
        shelf_note_info_t * n = &g_items[i];
        if (q && q[0] && strcasestr(n->title, q) == NULL &&
            strcasestr(n->preview, q) == NULL)
            continue;
        int y = shown * (NOTE_ROW_H + NOTE_ROW_GAP);
        lv_obj_t * row = note_obj(g_list, 0, y, 448, NOTE_ROW_H);
        lv_obj_add_flag(row, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_clear_flag(row, LV_OBJ_FLAG_GESTURE_BUBBLE);
        lv_obj_set_style_bg_color(row, lv_color_white(), 0);
        lv_obj_set_style_bg_opa(row, 10, 0);
        lv_obj_set_style_radius(row, 20, 0);
        lv_obj_add_event_cb(row, row_clicked_cb, LV_EVENT_SHORT_CLICKED, n->file);

        lv_obj_t * title = lv_label_create(row);
        lv_label_set_text(title, n->title[0] ? n->title : "未命名笔记");
        set_font(title, g_font_18 ? g_font_18 : g_font_14);
        lv_obj_set_style_text_color(title, lv_color_white(), 0);
        lv_label_set_long_mode(title, LV_LABEL_LONG_MODE_DOTS);
        lv_obj_set_pos(title, 18, 12);
        lv_obj_set_size(title, 330, 24);

        char tbuf[32] = "";
        time_t t = (time_t) n->updated;
        struct tm tm;
        if (localtime_r(&t, &tm))
            strftime(tbuf, sizeof(tbuf), "%m-%d %H:%M", &tm);
        lv_obj_t * time_l = lv_label_create(row);
        lv_label_set_text(time_l, tbuf);
        set_font(time_l, g_font_12);
        lv_obj_set_style_text_color(time_l, lv_color_hex(0x8F9BB0), 0);
        lv_obj_set_style_text_align(time_l, LV_TEXT_ALIGN_RIGHT, 0);
        lv_obj_set_pos(time_l, 340, 15);
        lv_obj_set_size(time_l, 92, 18);

        lv_obj_t * prev = lv_label_create(row);
        lv_label_set_text(prev, n->preview[0] ? n->preview : "（空白笔记）");
        set_font(prev, g_font_12);
        lv_obj_set_style_text_color(prev, lv_color_hex(0xAAB4C5), 0);
        lv_label_set_long_mode(prev, LV_LABEL_LONG_MODE_DOTS);
        lv_obj_set_pos(prev, 18, 42);
        lv_obj_set_size(prev, 370, 34);

        lv_obj_t * del = note_obj(row, 392, 20, 48, 48);
        lv_obj_add_flag(del, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_clear_flag(del, LV_OBJ_FLAG_GESTURE_BUBBLE);
        lv_obj_set_style_bg_color(del, lv_color_white(), 0);
        lv_obj_set_style_bg_opa(del, 10, 0);
        lv_obj_set_style_bg_opa(del, 24, LV_PART_MAIN | LV_STATE_PRESSED);
        lv_obj_set_style_radius(del, 24, 0);
        lv_obj_add_event_cb(del, delete_btn_cb, LV_EVENT_SHORT_CLICKED, n->file);
        lv_obj_t * dl = shelf_icon_create(del, "close", 12, 12, 24);
        lv_obj_set_style_opa(dl, 220, 0);
        shown++;
    }
    lv_obj_t * spacer = note_obj(g_list, 0, shown * (NOTE_ROW_H + NOTE_ROW_GAP), 1, 40);
    lv_obj_clear_flag(spacer, LV_OBJ_FLAG_CLICKABLE);
    if (g_empty) {
        if (shown == 0) {
            lv_label_set_text(g_empty, q && q[0] ? "没有找到匹配的笔记" : "还没有笔记\n点右上角“新建”开始记录");
            lv_obj_remove_flag(g_empty, LV_OBJ_FLAG_HIDDEN);
        } else {
            lv_obj_add_flag(g_empty, LV_OBJ_FLAG_HIDDEN);
        }
    }
    if (g_empty) {
        /* Keep the empty label above rows when visible (it is created first,
         * rows are created after it, so move it to foreground when needed). */
        if (!lv_obj_has_flag(g_empty, LV_OBJ_FLAG_HIDDEN))
            lv_obj_move_foreground(g_empty);
    }
}

static void search_changed_cb(lv_event_t * e)
{
    (void) e;
    rebuild_list();
}

static void search_focus_cb(lv_event_t * e)
{
    (void) e;
    shelf_ime_show(g_search);
}

static void show_list_page(void)
{
    shelf_ime_hide();
    if (g_page_list) lv_obj_delete(g_page_list);
    if (g_page_edit) lv_obj_delete(g_page_edit);
    g_page_list = NULL;
    g_page_edit = NULL;
    g_search = NULL;
    g_list = NULL;
    g_empty = NULL;
    g_title = NULL;
    g_body = NULL;
    g_status = NULL;
    g_loading = false;
    g_dirty = false;

    lv_obj_t * page = note_obj(g_parent, 0, 0, SHELF_W, SHELF_H);
    lv_obj_clear_flag(page, LV_OBJ_FLAG_CLICKABLE);
    g_page_list = page;

    lv_obj_t * title = lv_label_create(page);
    lv_label_set_text(title, "记事");
    set_font(title, g_font_30);
    lv_obj_set_style_text_color(title, lv_color_white(), 0);
    lv_obj_set_pos(title, 26, 48);
    lv_obj_t * sub = lv_label_create(page);
    lv_label_set_text(sub, "多篇笔记 · 搜索与自动保存");
    set_font(sub, g_font_14);
    lv_obj_set_style_text_color(sub, lv_color_hex(0xB8C0CF), 0);
    lv_obj_set_pos(sub, 28, 98);

    g_search = lv_textarea_create(page);
    lv_obj_set_pos(g_search, 20, 130);
    lv_obj_set_size(g_search, 300, 48);
    lv_textarea_set_one_line(g_search, true);
    lv_textarea_set_placeholder_text(g_search, "搜索笔记…");
    lv_textarea_set_max_length(g_search, 64);
    set_font(g_search, g_font_14);
    lv_obj_set_style_text_color(g_search, lv_color_white(), 0);
    lv_obj_set_style_bg_color(g_search, lv_color_white(), 0);
    lv_obj_set_style_bg_opa(g_search, 12, 0);
    lv_obj_set_style_border_width(g_search, 1, 0);
    lv_obj_set_style_border_color(g_search, lv_color_white(), 0);
    lv_obj_set_style_border_opa(g_search, 24, 0);
    lv_obj_set_style_radius(g_search, 16, 0);
    lv_obj_set_style_pad_all(g_search, 8, 0);
    lv_obj_set_style_pad_top(g_search, 12, 0);
    lv_obj_set_style_pad_bottom(g_search, 12, 0);
    lv_obj_clear_flag(g_search, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_add_event_cb(g_search, search_changed_cb, LV_EVENT_VALUE_CHANGED, NULL);
    lv_obj_add_event_cb(g_search, search_focus_cb, LV_EVENT_CLICKED, NULL);
    lv_obj_add_event_cb(g_search, search_focus_cb, LV_EVENT_FOCUSED, NULL);
    shelf_ime_attach(g_search);

    lv_obj_t * add = note_obj(page, 332, 130, 128, 48);
    lv_obj_add_flag(add, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(add, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_set_style_bg_color(add, lv_color_hex(0x5B6CC9), 0);
    lv_obj_set_style_bg_opa(add, LV_OPA_COVER, 0);
    lv_obj_set_style_opa(add, 205, LV_STATE_PRESSED);
    lv_obj_set_style_radius(add, 24, 0);
    lv_obj_add_event_cb(add, new_note_cb, LV_EVENT_SHORT_CLICKED, NULL);
    shelf_icon_create(add, "note_add", 36, 12, 24);
    lv_obj_t * al = lv_label_create(add);
    lv_label_set_text(al, "新建");
    set_font(al, g_font_14);
    lv_obj_set_style_text_color(al, lv_color_white(), 0);
    lv_obj_set_pos(al, 64, 15);

    g_list = lv_obj_create(page);
    lv_obj_remove_style_all(g_list);
    lv_obj_set_pos(g_list, 16, NOTE_LIST_Y);
    lv_obj_set_size(g_list, 448, SHELF_H - NOTE_LIST_Y - 44);
    lv_obj_set_style_bg_opa(g_list, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(g_list, 0, 0);
    lv_obj_set_style_pad_all(g_list, 0, 0);
    lv_obj_add_flag(g_list, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_clear_flag(g_list, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_set_scroll_dir(g_list, LV_DIR_VER);
    lv_obj_set_scrollbar_mode(g_list, LV_SCROLLBAR_MODE_OFF);

    g_empty = lv_label_create(page);
    set_font(g_empty, g_font_18 ? g_font_18 : g_font_14);
    lv_obj_set_style_text_color(g_empty, lv_color_hex(0xB9C2D2), 0);
    lv_obj_set_style_text_align(g_empty, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_pos(g_empty, 16, NOTE_LIST_Y + 160);
    lv_obj_set_size(g_empty, 448, 100);
    lv_label_set_text(g_empty, "");
    lv_obj_add_flag(g_empty, LV_OBJ_FLAG_HIDDEN);

    rebuild_list();
}

static void show_edit_page(const char * file)
{
    shelf_ime_hide();
    if (g_page_list) lv_obj_delete(g_page_list);
    if (g_page_edit) lv_obj_delete(g_page_edit);
    g_page_list = NULL;
    g_page_edit = NULL;
    g_search = NULL;
    g_list = NULL;
    g_empty = NULL;
    g_title = NULL;
    g_body = NULL;
    g_status = NULL;
    g_cur_file[0] = '\0';
    g_dirty = false;

    char title_text[SHELF_NOTE_TITLE_MAX] = "";
    char body_text[SHELF_NOTE_BODY_MAX + 1];
    body_text[0] = '\0';
    int64_t updated = 0;
    g_loading = true;
    if (file && file[0]) {
        if (shelf_notes_load(file, title_text, sizeof(title_text),
                             body_text, sizeof(body_text), &updated)) {
            snprintf(g_cur_file, sizeof(g_cur_file), "%s", file);
        }
    }

    lv_obj_t * page = note_obj(g_parent, 0, 0, SHELF_W, SHELF_H);
    lv_obj_clear_flag(page, LV_OBJ_FLAG_CLICKABLE);
    g_page_edit = page;

    lv_obj_t * back = note_obj(page, 16, 40, 48, 48);
    lv_obj_add_flag(back, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(back, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_set_style_bg_color(back, lv_color_white(), 0);
    lv_obj_set_style_bg_opa(back, 10, 0);
    lv_obj_set_style_bg_opa(back, 24, LV_PART_MAIN | LV_STATE_PRESSED);
    lv_obj_set_style_radius(back, 24, 0);
    lv_obj_add_event_cb(back, back_to_list_cb, LV_EVENT_SHORT_CLICKED, NULL);
    shelf_icon_create(back, "arrow_back", 12, 12, 24);

    lv_obj_t * heading = lv_label_create(page);
    lv_label_set_text(heading, file ? "编辑笔记" : "新建笔记");
    set_font(heading, g_font_18 ? g_font_18 : g_font_14);
    lv_obj_set_style_text_color(heading, lv_color_white(), 0);
    lv_obj_set_pos(heading, 84, 53);

    g_status = lv_label_create(page);
    set_font(g_status, g_font_12);
    lv_obj_set_style_text_color(g_status, lv_color_hex(0x9AA6B8), 0);
    lv_obj_set_style_text_align(g_status, LV_TEXT_ALIGN_RIGHT, 0);
    lv_obj_set_pos(g_status, 260, 56);
    lv_obj_set_size(g_status, 200, 18);
    lv_label_set_text(g_status, "");

    g_title = lv_textarea_create(page);
    lv_obj_set_pos(g_title, 20, 118);
    lv_obj_set_size(g_title, 440, 54);
    lv_textarea_set_one_line(g_title, true);
    lv_textarea_set_placeholder_text(g_title, "标题");
    lv_textarea_set_max_length(g_title, SHELF_NOTE_TITLE_MAX - 1);
    set_font(g_title, g_font_18 ? g_font_18 : g_font_14);
    lv_obj_set_style_text_color(g_title, lv_color_white(), 0);
    lv_obj_set_style_bg_color(g_title, lv_color_white(), 0);
    lv_obj_set_style_bg_opa(g_title, 12, 0);
    lv_obj_set_style_border_width(g_title, 1, 0);
    lv_obj_set_style_border_color(g_title, lv_color_white(), 0);
    lv_obj_set_style_border_opa(g_title, 22, 0);
    lv_obj_set_style_radius(g_title, 16, 0);
    lv_obj_set_style_pad_all(g_title, 10, 0);
    lv_obj_clear_flag(g_title, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_add_event_cb(g_title, edit_changed_cb, LV_EVENT_VALUE_CHANGED, NULL);
    shelf_ime_attach(g_title);

    g_body = lv_textarea_create(page);
    lv_obj_set_pos(g_body, 20, 184);
    lv_obj_set_size(g_body, 440, 530);
    lv_textarea_set_one_line(g_body, false);
    lv_textarea_set_placeholder_text(g_body, "写点什么…");
    lv_textarea_set_max_length(g_body, SHELF_NOTE_BODY_MAX - 1);
    set_font(g_body, g_font_18 ? g_font_18 : g_font_14);
    lv_obj_set_style_text_color(g_body, lv_color_white(), 0);
    lv_obj_set_style_bg_color(g_body, lv_color_white(), 0);
    lv_obj_set_style_bg_opa(g_body, 10, 0);
    lv_obj_set_style_text_color(g_body, lv_color_hex(0x7F8A9D),
                                LV_PART_TEXTAREA_PLACEHOLDER);
    lv_obj_set_style_border_width(g_body, 1, 0);
    lv_obj_set_style_border_color(g_body, lv_color_white(), 0);
    lv_obj_set_style_border_opa(g_body, 22, 0);
    lv_obj_set_style_radius(g_body, 16, 0);
    lv_obj_set_style_pad_all(g_body, 12, 0);
    lv_obj_clear_flag(g_body, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_add_event_cb(g_body, edit_changed_cb, LV_EVENT_VALUE_CHANGED, NULL);
    shelf_ime_attach(g_body);

    lv_textarea_set_text(g_title, title_text);
    lv_textarea_set_text(g_body, body_text);
    g_loading = false;
    g_dirty = false;
    update_status(file ? "已保存" : "新笔记");
}

static void app_create(lv_obj_t * parent, const shelf_app_t * app)
{
    (void) app;
    g_parent = parent;
    g_page_list = NULL;
    g_page_edit = NULL;
    g_search = NULL;
    g_list = NULL;
    g_empty = NULL;
    g_title = NULL;
    g_body = NULL;
    g_status = NULL;
    g_modal = NULL;
    g_cur_file[0] = '\0';
    g_pending_delete[0] = '\0';
    g_dirty = false;
    g_loading = false;
    shelf_notes_init();
    show_list_page();
}

static void app_tick(void)
{
    if (g_modal) return;
    if (g_dirty && g_title && g_body && lv_tick_elaps(g_last_edit_tick) >= 1200)
        save_current();
}

static void app_destroy(void)
{
    close_modal();
    shelf_ime_hide();
    if (g_title && g_body && g_dirty) save_current();
    g_parent = NULL;
    g_page_list = NULL;
    g_page_edit = NULL;
    g_search = NULL;
    g_list = NULL;
    g_empty = NULL;
    g_title = NULL;
    g_body = NULL;
    g_status = NULL;
    g_dirty = false;
}

static const shelf_app_ops_t g_notes_ops = {
    .id = "notes",
    .create = app_create,
    .tick = app_tick,
    .destroy = app_destroy,
};
SHELF_APP_REGISTER(g_notes_ops);
