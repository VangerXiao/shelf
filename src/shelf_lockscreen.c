#include "shelf_lockscreen.h"
#include "shelf_audio.h"
#include "shelf_wallpaper.h"
#include "shelf.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

static lv_obj_t * g_ls_root;
static lv_obj_t * g_ls_wallpaper;
static lv_obj_t * g_ls_time;
static lv_obj_t * g_ls_date;
static lv_obj_t * g_ls_batt;
static lv_obj_t * g_ls_music;
static lv_obj_t * g_ls_hint;
static bool g_ls_locked;
static bool g_ls_visible;
static bool g_ls_inited;
static bool g_ls_enabled = true;
static shelf_battery_state_t g_ls_bst;
static bool g_ls_have_bst;
static bool g_ls_dragging;
static int g_ls_drag_start_y;

static lv_obj_t * ls_obj(lv_obj_t * parent, int x, int y, int w, int h)
{
    lv_obj_t * o = lv_obj_create(parent);
    lv_obj_remove_style_all(o);
    lv_obj_set_pos(o, x, y);
    lv_obj_set_size(o, w, h);
    lv_obj_clear_flag(o, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
    return o;
}

static void set_font(lv_obj_t * l, lv_font_t * f)
{
    if (f) lv_obj_set_style_text_font(l, f, 0);
}

static void load_cfg(void)
{
    g_ls_enabled = true;
    char path[512];
    shelf_path(path, sizeof(path), "/lockscreen.cfg");
    FILE * f = fopen(path, "r");
    if (!f) return;
    char line[128];
    while (fgets(line, sizeof(line), f)) {
        char * nl = strpbrk(line, "\r\n");
        if (nl) *nl = '\0';
        if (strncmp(line, "lock_on_sleep=", 14) == 0)
            g_ls_enabled = atoi(line + 14) != 0;
    }
    fclose(f);
}

static void save_cfg(void)
{
    char path[512], tmp[540];
    shelf_path(path, sizeof(path), "/lockscreen.cfg");
    snprintf(tmp, sizeof(tmp), "%s.tmp", path);
    FILE * f = fopen(tmp, "w");
    if (!f) return;
    fprintf(f, "# shelf lock screen\nlock_on_sleep=%d\n", g_ls_enabled ? 1 : 0);
    fflush(f);
    fclose(f);
    rename(tmp, path);
}

bool shelf_lockscreen_enabled_get(void)
{
    return g_ls_enabled;
}

void shelf_lockscreen_set_enabled(bool enabled)
{
    g_ls_enabled = enabled;
    save_cfg();
    shelf_log("lockscreen: lock_on_sleep=%d", enabled ? 1 : 0);
}

static void update_labels(void)
{
    time_t now = time(NULL);
    struct tm tm;
    localtime_r(&now, &tm);
    char buf[64];
    if (tm.tm_year + 1900 < 2020) {
        if (g_ls_time) lv_label_set_text(g_ls_time, "--:--");
        if (g_ls_date) lv_label_set_text(g_ls_date, "等待系统时间");
    } else {
        if (g_ls_time) {
            snprintf(buf, sizeof(buf), "%02d:%02d", tm.tm_hour, tm.tm_min);
            lv_label_set_text(g_ls_time, buf);
        }
        if (g_ls_date) {
            static const char * const wd[] = { "日", "一", "二", "三", "四", "五", "六" };
            snprintf(buf, sizeof(buf), "%d年%d月%d日 星期%s",
                     tm.tm_year + 1900, tm.tm_mon + 1, tm.tm_mday, wd[tm.tm_wday % 7]);
            lv_label_set_text(g_ls_date, buf);
        }
    }
    if (g_ls_batt) {
        char text[48] = "";
        uint32_t col = 0xE8ECF5;
        if (g_ls_have_bst && g_ls_bst.present && g_ls_bst.percent >= 0) {
            if (g_ls_bst.full) {
                snprintf(text, sizeof(text), "已充满 %d%%", g_ls_bst.percent);
                col = 0x34C759;
            } else if (g_ls_bst.charging) {
                snprintf(text, sizeof(text), "%d%% · 充电中", g_ls_bst.percent);
                col = 0x34C759;
            } else {
                snprintf(text, sizeof(text), "电量 %d%%", g_ls_bst.percent);
                col = g_ls_bst.percent < 10 ? 0xE5484D : 0xE8ECF5;
            }
        }
        lv_label_set_text(g_ls_batt, text);
        lv_obj_set_style_text_color(g_ls_batt, lv_color_hex(col), 0);
    }
    if (g_ls_music) {
        shelf_audio_state_t st;
        memset(&st, 0, sizeof(st));
        if (shelf_audio_read_state(&st) &&
            (st.state == SHELF_AUDIO_PLAYING || st.state == SHELF_AUDIO_PAUSED) &&
            st.title[0]) {
            char m[256];
            snprintf(m, sizeof(m), "%s · %s",
                     st.state == SHELF_AUDIO_PLAYING ? "正在播放" : "已暂停", st.title);
            lv_label_set_text(g_ls_music, m);
            lv_obj_remove_flag(g_ls_music, LV_OBJ_FLAG_HIDDEN);
        } else {
            lv_obj_add_flag(g_ls_music, LV_OBJ_FLAG_HIDDEN);
        }
    }
}

void shelf_lockscreen_update(const shelf_battery_state_t * bst)
{
    if (bst) {
        g_ls_bst = *bst;
        g_ls_have_bst = true;
    }
    if (g_ls_inited && g_ls_visible) update_labels();
}

static void anim_y_cb(void * var, int32_t v)
{
    lv_obj_set_y((lv_obj_t *) var, v);
}

static void unlock_anim_done(lv_anim_t * a)
{
    (void) a;
    if (g_ls_locked) return;
    g_ls_visible = false;
    if (g_ls_root) {
        lv_obj_add_flag(g_ls_root, LV_OBJ_FLAG_HIDDEN);
        lv_obj_set_y(g_ls_root, 0);
    }
}

static void show_immediate(bool show)
{
    if (!g_ls_root) return;
    if (show) {
        lv_anim_delete(g_ls_root, anim_y_cb);
        g_ls_dragging = false;
        lv_obj_set_y(g_ls_root, 0);
        lv_obj_remove_flag(g_ls_root, LV_OBJ_FLAG_HIDDEN);
        lv_obj_move_foreground(g_ls_root);
        g_ls_visible = true;
        update_labels();
    } else {
        lv_anim_delete(g_ls_root, anim_y_cb);
        g_ls_dragging = false;
        lv_obj_set_y(g_ls_root, 0);
        lv_obj_add_flag(g_ls_root, LV_OBJ_FLAG_HIDDEN);
        g_ls_visible = false;
    }
}

static void begin_unlock(void)
{
    if (!g_ls_inited || !g_ls_visible) return;
    g_ls_locked = false;
    if (!g_ls_root) return;
    lv_anim_delete(g_ls_root, anim_y_cb);
    int y = (int) lv_obj_get_y(g_ls_root);
    lv_anim_t a;
    lv_anim_init(&a);
    lv_anim_set_var(&a, g_ls_root);
    lv_anim_set_values(&a, y, -SHELF_H);
    lv_anim_set_duration(&a, 220);
    lv_anim_set_path_cb(&a, lv_anim_path_ease_in);
    lv_anim_set_exec_cb(&a, anim_y_cb);
    lv_anim_set_completed_cb(&a, unlock_anim_done);
    lv_anim_start(&a);
}

static void lock_snap_back(void)
{
    if (!g_ls_root) return;
    lv_anim_delete(g_ls_root, anim_y_cb);
    lv_anim_t a;
    lv_anim_init(&a);
    lv_anim_set_var(&a, g_ls_root);
    lv_anim_set_values(&a, (int) lv_obj_get_y(g_ls_root), 0);
    lv_anim_set_duration(&a, 180);
    lv_anim_set_path_cb(&a, lv_anim_path_ease_out);
    lv_anim_set_exec_cb(&a, anim_y_cb);
    lv_anim_start(&a);
}

static void unlock_clicked_cb(lv_event_t * e)
{
    lv_event_stop_bubbling(e);
    begin_unlock();
}

static void lock_drag_cb(lv_event_t * e)
{
    lv_event_code_t code = lv_event_get_code(e);
    lv_indev_t * indev = lv_event_get_indev(e);
    if (!indev || !g_ls_root) return;
    lv_point_t p;
    lv_indev_get_point(indev, &p);
    if (code == LV_EVENT_PRESSED) {
        g_ls_dragging = true;
        g_ls_drag_start_y = p.y;
        lv_anim_delete(g_ls_root, anim_y_cb);
    } else if (code == LV_EVENT_PRESSING) {
        if (!g_ls_dragging) return;
        int dy = p.y - g_ls_drag_start_y;
        if (dy > 0) dy = 0;
        if (dy < -SHELF_H) dy = -SHELF_H;
        lv_obj_set_y(g_ls_root, dy);
    } else if (code == LV_EVENT_RELEASED || code == LV_EVENT_PRESS_LOST) {
        if (!g_ls_dragging) return;
        g_ls_dragging = false;
        int y = (int) lv_obj_get_y(g_ls_root);
        if (y <= -160) begin_unlock();
        else lock_snap_back();
    }
}

static void lock_backdrop_cb(lv_event_t * e)
{
    lv_event_stop_bubbling(e);
}

void shelf_lockscreen_refresh_wallpaper(void)
{
    if (!g_ls_root) return;
    if (g_ls_wallpaper) {
        lv_obj_delete(g_ls_wallpaper);
        g_ls_wallpaper = NULL;
    }
    const lv_image_dsc_t * dsc = shelf_wallpaper_get(SHELF_WALLPAPER_LOCK);
    if (!dsc) return;
    g_ls_wallpaper = lv_image_create(g_ls_root);
    lv_obj_clear_flag(g_ls_wallpaper, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_pos(g_ls_wallpaper, 0, 0);
    lv_obj_set_size(g_ls_wallpaper, SHELF_W, SHELF_H);
    lv_image_set_src(g_ls_wallpaper, dsc);
    lv_obj_move_to_index(g_ls_wallpaper, 0);
}

void shelf_lockscreen_init(void)
{
    if (g_ls_inited) return;
    g_ls_inited = true;
    g_ls_locked = false;
    g_ls_visible = false;
    load_cfg();

    g_ls_root = ls_obj(lv_layer_top(), 0, 0, SHELF_W, SHELF_H);
    lv_obj_add_flag(g_ls_root, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(g_ls_root, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_set_style_bg_color(g_ls_root, lv_color_hex(0x11284E), 0);
    lv_obj_set_style_bg_grad_color(g_ls_root, lv_color_hex(0x05070F), 0);
    lv_obj_set_style_bg_grad_dir(g_ls_root, LV_GRAD_DIR_VER, 0);
    lv_obj_set_style_bg_opa(g_ls_root, LV_OPA_COVER, 0);
    lv_obj_add_event_cb(g_ls_root, lock_drag_cb, LV_EVENT_PRESSED, NULL);
    lv_obj_add_event_cb(g_ls_root, lock_drag_cb, LV_EVENT_PRESSING, NULL);
    lv_obj_add_event_cb(g_ls_root, lock_drag_cb, LV_EVENT_RELEASED, NULL);
    lv_obj_add_event_cb(g_ls_root, lock_drag_cb, LV_EVENT_PRESS_LOST, NULL);
    lv_obj_add_event_cb(g_ls_root, lock_backdrop_cb, LV_EVENT_SHORT_CLICKED, NULL);

    lv_obj_t * glow1 = ls_obj(g_ls_root, -170, -160, 460, 460);
    lv_obj_set_style_radius(glow1, 230, 0);
    lv_obj_set_style_bg_color(glow1, lv_color_hex(0x2F6BFF), 0);
    lv_obj_set_style_bg_opa(glow1, 28, 0);
    lv_obj_clear_flag(glow1, LV_OBJ_FLAG_CLICKABLE);

    lv_obj_t * glow2 = ls_obj(g_ls_root, 230, 520, 430, 430);
    lv_obj_set_style_radius(glow2, 215, 0);
    lv_obj_set_style_bg_color(glow2, lv_color_hex(0x7C4DFF), 0);
    lv_obj_set_style_bg_opa(glow2, 22, 0);
    lv_obj_clear_flag(glow2, LV_OBJ_FLAG_CLICKABLE);

    lv_obj_t * tag = lv_label_create(g_ls_root);
    lv_label_set_text(tag, "已锁定 · SHELF");
    set_font(tag, g_font_12);
    lv_obj_set_style_text_color(tag, lv_color_hex(0xDDE7F7), 0);
    lv_obj_set_style_text_opa(tag, 170, 0);
    lv_obj_set_style_text_align(tag, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_pos(tag, 0, 70);
    lv_obj_set_size(tag, SHELF_W, 20);

    g_ls_batt = lv_label_create(g_ls_root);
    lv_label_set_text(g_ls_batt, "");
    set_font(g_ls_batt, g_font_12);
    lv_obj_set_style_text_color(g_ls_batt, lv_color_hex(0xE8ECF5), 0);
    lv_obj_set_style_text_align(g_ls_batt, LV_TEXT_ALIGN_RIGHT, 0);
    lv_obj_set_pos(g_ls_batt, 300, 40);
    lv_obj_set_size(g_ls_batt, 156, 22);

    g_ls_time = lv_label_create(g_ls_root);
    lv_label_set_text(g_ls_time, "--:--");
    set_font(g_ls_time, g_font_72 ? g_font_72 : g_font_40);
    lv_obj_set_style_text_color(g_ls_time, lv_color_white(), 0);
    lv_obj_set_style_text_align(g_ls_time, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_pos(g_ls_time, 0, 170);
    lv_obj_set_size(g_ls_time, SHELF_W, 112);

    g_ls_date = lv_label_create(g_ls_root);
    lv_label_set_text(g_ls_date, "");
    set_font(g_ls_date, g_font_18 ? g_font_18 : g_font_14);
    lv_obj_set_style_text_color(g_ls_date, lv_color_hex(0xC8D5EA), 0);
    lv_obj_set_style_text_align(g_ls_date, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_pos(g_ls_date, 0, 300);
    lv_obj_set_size(g_ls_date, SHELF_W, 28);

    g_ls_music = lv_label_create(g_ls_root);
    lv_label_set_text(g_ls_music, "");
    set_font(g_ls_music, g_font_14);
    lv_obj_set_style_text_color(g_ls_music, lv_color_hex(0xB8C7DE), 0);
    lv_label_set_long_mode(g_ls_music, LV_LABEL_LONG_MODE_DOTS);
    lv_obj_set_style_text_align(g_ls_music, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_pos(g_ls_music, 32, 520);
    lv_obj_set_size(g_ls_music, SHELF_W - 64, 22);
    lv_obj_add_flag(g_ls_music, LV_OBJ_FLAG_HIDDEN);

    g_ls_hint = ls_obj(g_ls_root, 120, 672, 240, 54);
    lv_obj_add_flag(g_ls_hint, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(g_ls_hint, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_set_style_bg_color(g_ls_hint, lv_color_white(), 0);
    lv_obj_set_style_bg_opa(g_ls_hint, 20, 0);
    lv_obj_set_style_border_width(g_ls_hint, 1, 0);
    lv_obj_set_style_border_color(g_ls_hint, lv_color_white(), 0);
    lv_obj_set_style_border_opa(g_ls_hint, 36, 0);
    lv_obj_set_style_radius(g_ls_hint, 27, 0);
    lv_obj_add_event_cb(g_ls_hint, unlock_clicked_cb, LV_EVENT_SHORT_CLICKED, NULL);
    lv_obj_add_event_cb(g_ls_hint, lock_drag_cb, LV_EVENT_PRESSED, NULL);
    lv_obj_add_event_cb(g_ls_hint, lock_drag_cb, LV_EVENT_PRESSING, NULL);
    lv_obj_add_event_cb(g_ls_hint, lock_drag_cb, LV_EVENT_RELEASED, NULL);
    lv_obj_add_event_cb(g_ls_hint, lock_drag_cb, LV_EVENT_PRESS_LOST, NULL);
    lv_obj_t * hl = lv_label_create(g_ls_hint);
    lv_label_set_text(hl, "上滑解锁");
    set_font(hl, g_font_14);
    lv_obj_set_style_text_color(hl, lv_color_white(), 0);
    lv_obj_center(hl);

    lv_obj_t * bar = ls_obj(g_ls_root, (SHELF_W - 140) / 2, 770, 140, 5);
    lv_obj_set_style_bg_color(bar, lv_color_white(), 0);
    lv_obj_set_style_bg_opa(bar, 150, 0);
    lv_obj_set_style_radius(bar, 3, 0);

    shelf_lockscreen_refresh_wallpaper();
    show_immediate(false);
}

void shelf_lockscreen_set_locked(bool locked)
{
    g_ls_locked = locked;
    if (!locked && g_ls_visible) show_immediate(false);
}

bool shelf_lockscreen_is_locked(void)
{
    return g_ls_locked;
}

void shelf_lockscreen_show(bool show)
{
    if (!g_ls_inited) return;
    if (show) show_immediate(true);
    else show_immediate(false);
}

void shelf_lockscreen_lock_now(void)
{
    if (!g_ls_inited) return;
    g_ls_locked = true;
    show_immediate(true);
    shelf_log("lockscreen: locked");
}
