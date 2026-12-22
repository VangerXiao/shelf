#include "shelf_app_api.h"
#include "shelf_notify.h"
#include "shelf_storage.h"

#include <stdio.h>
#include <string.h>
#include <unistd.h>

#define NOTE_MAX 4096

static lv_obj_t * g_textarea;
static lv_obj_t * g_keyboard;
static lv_obj_t * g_status;
static bool g_dirty;
static bool g_loading;
static uint32_t g_last_edit_tick;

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

static void set_status(const char * text)
{
    if (g_status) lv_label_set_text(g_status, text);
}

static bool save_note(void)
{
    if (!g_textarea) return false;
    char path[512], tmp[540];
    if (!shelf_storage_app_file("notes", "note.txt", path, sizeof(path))) {
        set_status("存储不可用");
        return false;
    }
    snprintf(tmp, sizeof(tmp), "%s.tmp", path);
    const char * text = lv_textarea_get_text(g_textarea);
    size_t len = strlen(text);
    FILE * f = fopen(tmp, "wb");
    if (!f) {
        set_status("保存失败");
        return false;
    }
    bool ok = fwrite(text, 1, len, f) == len;
    if (ok) ok = fflush(f) == 0;
    fclose(f);
    if (!ok || rename(tmp, path) != 0) {
        unlink(tmp);
        set_status("保存失败");
        return false;
    }
    g_dirty = false;
    set_status("已保存");
    return true;
}

static void load_note(void)
{
    if (!g_textarea) return;
    char path[512];
    char buf[NOTE_MAX + 1];
    size_t got = 0;
    g_loading = true;
    if (shelf_storage_app_file("notes", "note.txt", path, sizeof(path))) {
        FILE * f = fopen(path, "rb");
        if (f) {
            got = fread(buf, 1, NOTE_MAX, f);
            fclose(f);
        }
    }
    buf[got] = '\0';
    lv_textarea_set_text(g_textarea, buf);
    if (got) lv_textarea_set_cursor_pos(g_textarea, LV_TEXTAREA_CURSOR_LAST);
    g_loading = false;
    g_dirty = false;
    set_status(got ? "已保存" : "新笔记");
}

static void textarea_changed_cb(lv_event_t * e)
{
    (void) e;
    if (g_loading) return;
    g_dirty = true;
    g_last_edit_tick = lv_tick_get();
    set_status("未保存");
}

static void save_clicked_cb(lv_event_t * e)
{
    (void) e;
    if (save_note())
        shelf_notify_post("notes", "saved", "笔记已保存",
                          "本地笔记已保存到存储卡", 0);
}

static void build_view(lv_obj_t * parent, const shelf_app_t * app)
{
    if (app->icon[0]) {
        char src[640];
        snprintf(src, sizeof(src), "S:%s", app->icon);
        lv_obj_t * icon = lv_image_create(parent);
        lv_image_set_src(icon, src);
        lv_obj_set_pos(icon, 20, 44);
        lv_obj_clear_flag(icon, LV_OBJ_FLAG_CLICKABLE);
    }

    lv_obj_t * title = lv_label_create(parent);
    lv_label_set_text(title, app->name);
    set_font(title, g_font_30);
    lv_obj_set_style_text_color(title, lv_color_white(), 0);
    lv_obj_set_pos(title, 116, 50);

    lv_obj_t * subtitle = lv_label_create(parent);
    lv_label_set_text(subtitle, "本地笔记");
    set_font(subtitle, g_font_14);
    lv_obj_set_style_text_color(subtitle, lv_color_hex(0xB8C0CF), 0);
    lv_obj_set_pos(subtitle, 120, 102);

    g_status = lv_label_create(parent);
    lv_label_set_text(g_status, "");
    set_font(g_status, g_font_12);
    lv_obj_set_style_text_color(g_status, lv_color_hex(0x9AA6B8), 0);
    lv_obj_set_pos(g_status, 300, 104);

    lv_obj_t * save = ui_obj(parent, 376, 56, 84, 40);
    lv_obj_add_flag(save, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(save, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_set_style_bg_color(save, lv_color_hex(0x4F3D86), 0);
    lv_obj_set_style_bg_opa(save, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(save, 14, 0);
    lv_obj_set_style_bg_opa(save, 120, LV_STATE_PRESSED);
    lv_obj_add_event_cb(save, save_clicked_cb, LV_EVENT_SHORT_CLICKED, NULL);
    lv_obj_t * sl = lv_label_create(save);
    lv_label_set_text(sl, "保存");
    set_font(sl, g_font_14);
    lv_obj_set_style_text_color(sl, lv_color_white(), 0);
    lv_obj_center(sl);

    g_textarea = lv_textarea_create(parent);
    lv_obj_set_pos(g_textarea, 20, 138);
    lv_obj_set_size(g_textarea, 440, 190);
    lv_textarea_set_one_line(g_textarea, false);
    lv_textarea_set_placeholder_text(g_textarea, "写点什么…");
    lv_textarea_set_max_length(g_textarea, NOTE_MAX);
    set_font(g_textarea, g_font_18);
    lv_obj_set_style_text_color(g_textarea, lv_color_white(), 0);
    lv_obj_set_style_bg_color(g_textarea, lv_color_white(), 0);
    lv_obj_set_style_bg_opa(g_textarea, 10, 0);
    lv_obj_set_style_text_color(g_textarea, lv_color_hex(0x7F8A9D),
                                LV_PART_TEXTAREA_PLACEHOLDER);
    lv_obj_set_style_border_width(g_textarea, 1, 0);
    lv_obj_set_style_border_color(g_textarea, lv_color_white(), 0);
    lv_obj_set_style_border_opa(g_textarea, 30, 0);
    lv_obj_set_style_radius(g_textarea, 18, 0);
    lv_obj_set_style_pad_all(g_textarea, 14, 0);
    lv_obj_clear_flag(g_textarea, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_add_event_cb(g_textarea, textarea_changed_cb, LV_EVENT_VALUE_CHANGED, NULL);

    g_keyboard = lv_keyboard_create(parent);
    /* lv_keyboard's constructor aligns itself bottom-middle and the default
     * theme gives its control keys a light background. Clear both so the
     * notepad uses the shelf's dark style and our explicit position. */
    lv_obj_remove_style_all(g_keyboard);
    lv_obj_set_align(g_keyboard, LV_ALIGN_TOP_LEFT);
    lv_obj_set_pos(g_keyboard, 20, 342);
    lv_obj_set_size(g_keyboard, 440, 386);
    lv_obj_clear_flag(g_keyboard, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_set_style_bg_opa(g_keyboard, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(g_keyboard, 0, 0);
    lv_obj_set_style_pad_all(g_keyboard, 0, 0);
    lv_obj_set_style_pad_row(g_keyboard, 6, 0);
    lv_obj_set_style_pad_column(g_keyboard, 4, 0);
    lv_obj_set_style_text_font(g_keyboard, &lv_font_montserrat_14, LV_PART_ITEMS);
    lv_obj_set_style_bg_color(g_keyboard, lv_color_white(), LV_PART_ITEMS);
    lv_obj_set_style_bg_opa(g_keyboard, 22, LV_PART_ITEMS);
    lv_obj_set_style_text_color(g_keyboard, lv_color_white(), LV_PART_ITEMS);
    lv_obj_set_style_radius(g_keyboard, 10, LV_PART_ITEMS);
    lv_obj_set_style_border_width(g_keyboard, 0, LV_PART_ITEMS);
    lv_obj_set_style_bg_opa(g_keyboard, 80, LV_PART_ITEMS | LV_STATE_PRESSED);
    lv_keyboard_set_textarea(g_keyboard, g_textarea);
    lv_keyboard_set_mode(g_keyboard, LV_KEYBOARD_MODE_TEXT_LOWER);
    lv_keyboard_set_popovers(g_keyboard, false);

    load_note();
    lv_obj_add_state(g_textarea, LV_STATE_FOCUSED);
}

static void app_create(lv_obj_t * parent, const shelf_app_t * app)
{
    g_textarea = NULL;
    g_keyboard = NULL;
    g_status = NULL;
    g_dirty = false;
    g_loading = false;
    g_last_edit_tick = 0;
    build_view(parent, app);
}

static void app_tick(void)
{
    if (g_dirty && g_textarea && lv_tick_elaps(g_last_edit_tick) >= 1500)
        (void) save_note();
}

static void app_destroy(void)
{
    if (g_dirty)
        (void) save_note();
    g_textarea = NULL;
    g_keyboard = NULL;
    g_status = NULL;
}

static const shelf_app_ops_t g_notes_ops = {
    .id = "notes",
    .create = app_create,
    .tick = app_tick,
    .destroy = app_destroy,
};
SHELF_APP_REGISTER(g_notes_ops);
