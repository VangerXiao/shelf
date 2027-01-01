#include "shelf_light.h"
#include "shelf_app_api.h"
#include "shelf_clock.h"
#include "shelf_icon.h"

#include <stdio.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

static lv_obj_t * g_parent;
static lv_obj_t * g_tab_btns[3];
static lv_obj_t * g_content;
static lv_obj_t * g_time_label;
static lv_obj_t * g_date_label;
static lv_obj_t * g_rtc_note;
static lv_obj_t * g_sw_time;
static lv_obj_t * g_sw_btn_label;
static lv_obj_t * g_sw_laps;
static lv_obj_t * g_modal;
static lv_timer_t * g_timer;
static int g_tab;

static bool g_sw_running;
static uint64_t g_sw_started;
static uint64_t g_sw_accum;
static uint64_t g_sw_lap_start;
static uint64_t g_sw_laps_ms[20];
static int g_sw_lap_count;

static uint64_t mono_ms(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint64_t) ts.tv_sec * 1000ull + (uint64_t) ts.tv_nsec / 1000000ull;
}

static lv_obj_t * c_obj(lv_obj_t * parent, int x, int y, int w, int h)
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

static void update_tab_styles(void)
{
    for (int i = 0; i < 3; i++) {
        lv_obj_t * b = g_tab_btns[i];
        if (!b) continue;
        bool sel = i == g_tab;
        lv_obj_set_style_bg_color(b, lv_color_hex(sel ? LIGHT_SELECTED : LIGHT_SURFACE), 0);
        lv_obj_set_style_bg_opa(b, LV_OPA_COVER, 0);
        lv_obj_t * l = lv_obj_get_child(b, 0);
        if (l) lv_obj_set_style_text_color(l, lv_color_hex(LIGHT_INK), 0);
    }
}

static void format_elapsed(uint64_t ms, char * out, size_t cap)
{
    unsigned long long cs = (unsigned long long) (ms / 10ull) % 100ull;
    unsigned long long sec = (unsigned long long) (ms / 1000ull) % 60ull;
    unsigned long long min = (unsigned long long) (ms / 60000ull) % 60ull;
    unsigned long long hour = (unsigned long long) (ms / 3600000ull);
    if (hour > 0)
        snprintf(out, cap, "%02llu:%02llu:%02llu.%02llu", hour, min, sec, cs);
    else
        snprintf(out, cap, "%02llu:%02llu.%02llu", min, sec, cs);
}

static uint64_t sw_elapsed(void)
{
    return g_sw_accum + (g_sw_running ? mono_ms() - g_sw_started : 0);
}

static void sw_refresh_ui(void)
{
    if (!g_sw_time) return;
    char buf[32];
    format_elapsed(sw_elapsed(), buf, sizeof(buf));
    lv_label_set_text(g_sw_time, buf);
    if (g_sw_btn_label) lv_label_set_text(g_sw_btn_label, g_sw_running ? TR("暂停") : TR("开始"));
    if (g_sw_laps) {
        const shelf_app_t * app = NULL;
        (void) app;
        for (int i = 0; i < g_sw_lap_count && i < 12; i++) {
            lv_obj_t * lbl = lv_obj_get_child(g_sw_laps, i);
            if (!lbl) continue;
            char t[32];
            format_elapsed(g_sw_laps_ms[i], t, sizeof(t));
            char line[64];
            snprintf(line, sizeof(line), "%s %d    %s", TR("计次"), g_sw_lap_count - i, t);
            lv_label_set_text(lbl, line);
        }
    }
}

static void sw_toggle_cb(lv_event_t * e)
{
    (void) e;
    if (g_sw_running) {
        g_sw_accum = sw_elapsed();
        g_sw_running = false;
    } else {
        g_sw_started = mono_ms();
        g_sw_running = true;
    }
    sw_refresh_ui();
}

static void sw_lap_cb(lv_event_t * e)
{
    (void) e;
    if (!g_sw_running) return;
    uint64_t total = sw_elapsed();
    uint64_t lap = total - g_sw_lap_start;
    g_sw_lap_start = total;
    if (g_sw_lap_count < 20) g_sw_laps_ms[g_sw_lap_count++] = lap;
    /* Rebuild lap label list newest first in simple form. */
    if (g_sw_laps) {
        lv_obj_clean(g_sw_laps);
        lv_obj_t * dummy = NULL;
        (void) dummy;
        for (int i = g_sw_lap_count - 1, row = 0; i >= 0 && row < 12; i--, row++) {
            lv_obj_t * lbl = lv_label_create(g_sw_laps);
            char t[32], line[64];
            format_elapsed(g_sw_laps_ms[i], t, sizeof(t));
            snprintf(line, sizeof(line), "%s %d    %s", TR("计次"), i + 1, t);
            lv_label_set_text(lbl, line);
            set_font(lbl, g_font_14);
            lv_obj_set_style_text_color(lbl, lv_color_hex(LIGHT_INK), 0);
            lv_obj_set_pos(lbl, 0, row * 32);
            lv_obj_set_size(lbl, 400, 28);
        }
    }
    sw_refresh_ui();
}

static void sw_reset_cb(lv_event_t * e)
{
    (void) e;
    g_sw_running = false;
    g_sw_accum = 0;
    g_sw_lap_start = 0;
    g_sw_lap_count = 0;
    if (g_sw_laps) lv_obj_clean(g_sw_laps);
    sw_refresh_ui();
}

static void show_tab(int tab);

static void tab_cb(lv_event_t * e)
{
    int idx = (int) (intptr_t) lv_event_get_user_data(e);
    if (idx == g_tab) return;
    show_tab(idx);
}

static void alarm_row_toggle_cb(lv_event_t * e)
{
    int idx = (int) (intptr_t) lv_event_get_user_data(e);
    const shelf_alarm_t * a = shelf_clock_alarm_get(idx);
    if (!a) return;
    shelf_clock_alarm_set_enabled(idx, !a->enabled);
    show_tab(1);
}

static void alarm_row_del_cb(lv_event_t * e)
{
    int idx = (int) (intptr_t) lv_event_get_user_data(e);
    shelf_clock_alarm_remove(idx);
    show_tab(1);
}

static void alarm_close_modal(void)
{
    if (g_modal) {
        lv_obj_delete(g_modal);
        g_modal = NULL;
    }
}

static void alarm_modal_cancel_cb(lv_event_t * e)
{
    lv_event_stop_bubbling(e);
    alarm_close_modal();
}

static void alarm_modal_card_cb(lv_event_t * e)
{
    lv_event_stop_bubbling(e);
}

static void alarm_add_confirm_cb(lv_event_t * e)
{
    lv_event_stop_bubbling(e);
    lv_obj_t * modal = (lv_obj_t *) lv_event_get_user_data(e);
    lv_obj_t * r1 = lv_obj_get_child(modal, 3);
    lv_obj_t * r2 = lv_obj_get_child(modal, 4);
    int hour = r1 ? (int) lv_roller_get_selected(r1) : 0;
    int minute = r2 ? (int) lv_roller_get_selected(r2) : 0;
    shelf_clock_alarm_add(hour, minute);
    alarm_close_modal();
    show_tab(1);
}

static void alarm_add_btn_cb(lv_event_t * e)
{
    (void) e;
    alarm_close_modal();
    g_modal = c_obj(g_parent, 0, 0, SHELF_W, SHELF_H);
    lv_obj_add_flag(g_modal, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_bg_color(g_modal, lv_color_hex(0x000000), 0);
    lv_obj_set_style_bg_opa(g_modal, 150, 0);
    lv_obj_add_event_cb(g_modal, alarm_modal_cancel_cb, LV_EVENT_SHORT_CLICKED, NULL);
    lv_obj_t * card = c_obj(g_modal, 70, 190, 340, 350);
    lv_obj_add_flag(card, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(card, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_set_style_bg_color(card, lv_color_hex(LIGHT_SURFACE), 0);
    lv_obj_set_style_bg_opa(card, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(card, 24, 0);
    lv_obj_add_event_cb(card, alarm_modal_card_cb, LV_EVENT_SHORT_CLICKED, NULL);
    lv_obj_t * title = lv_label_create(g_modal);
    lv_label_set_text(title, TR("添加闹钟"));
    set_font(title, g_font_18 ? g_font_18 : g_font_14);
    lv_obj_set_style_text_color(title, lv_color_hex(LIGHT_INK), 0);
    lv_obj_set_pos(title, 96, 204);
    lv_obj_t * dummy = lv_label_create(g_modal);
    lv_label_set_text(dummy, "");
    lv_obj_add_flag(dummy, LV_OBJ_FLAG_HIDDEN);
    /* Children 3 and 4 are the rollers; keep indices stable. */
    /* Note: modal children: 0 card, 1 title, 2 dummy, 3 hour, 4 minute. */
    lv_obj_t * r1 = lv_roller_create(g_modal);
    lv_obj_set_pos(r1, 104, 254);
    lv_obj_set_size(r1, 90, 120);
    lv_roller_set_options(r1, "00\n01\n02\n03\n04\n05\n06\n07\n08\n09\n10\n11\n"
                              "12\n13\n14\n15\n16\n17\n18\n19\n20\n21\n22\n23",
                          LV_ROLLER_MODE_NORMAL);
    lv_roller_set_visible_row_count(r1, 3);
    lv_obj_clear_flag(r1, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_add_event_cb(r1, alarm_modal_card_cb, LV_EVENT_SHORT_CLICKED, NULL);
    lv_obj_t * r2 = lv_roller_create(g_modal);
    lv_obj_set_pos(r2, 226, 254);
    lv_obj_set_size(r2, 90, 120);
    lv_roller_set_options(r2, "00\n01\n02\n03\n04\n05\n06\n07\n08\n09\n10\n11\n12\n13\n14\n"
                              "15\n16\n17\n18\n19\n20\n21\n22\n23\n24\n25\n26\n27\n28\n29\n"
                              "30\n31\n32\n33\n34\n35\n36\n37\n38\n39\n40\n41\n42\n43\n44\n"
                              "45\n46\n47\n48\n49\n50\n51\n52\n53\n54\n55\n56\n57\n58\n59",
                          LV_ROLLER_MODE_NORMAL);
    lv_roller_set_visible_row_count(r2, 3);
    lv_obj_clear_flag(r2, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_add_event_cb(r2, alarm_modal_card_cb, LV_EVENT_SHORT_CLICKED, NULL);
    lv_obj_t * ok = c_obj(g_modal, 190, 456, 110, 48);
    lv_obj_add_flag(ok, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_bg_color(ok, lv_color_hex(LIGHT_PRIMARY), 0);
    lv_obj_set_style_bg_opa(ok, LV_OPA_COVER, 0);
    lv_obj_set_style_opa(ok, 205, LV_STATE_PRESSED);
    lv_obj_set_style_radius(ok, 16, 0);
    lv_obj_add_event_cb(ok, alarm_add_confirm_cb, LV_EVENT_SHORT_CLICKED, g_modal);
    lv_obj_t * ol = lv_label_create(ok);
    lv_label_set_text(ol, TR("添加"));
    set_font(ol, g_font_14);
    lv_obj_set_style_text_color(ol, lv_color_white(), 0);
    lv_obj_center(ol);
    lv_obj_t * cancel = c_obj(g_modal, 70, 456, 110, 48);
    lv_obj_add_flag(cancel, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_bg_color(cancel, lv_color_hex(LIGHT_SURFACE), 0);
    lv_obj_set_style_bg_opa(cancel, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_opa(cancel, 28, LV_PART_MAIN | LV_STATE_PRESSED);
    lv_obj_set_style_radius(cancel, 16, 0);
    lv_obj_add_event_cb(cancel, alarm_modal_cancel_cb, LV_EVENT_SHORT_CLICKED, NULL);
    lv_obj_t * cl = lv_label_create(cancel);
    lv_label_set_text(cl, TR("取消"));
    set_font(cl, g_font_14);
    lv_obj_set_style_text_color(cl, lv_color_hex(LIGHT_INK), 0);
    lv_obj_center(cl);
}

static void build_clock_tab(void)
{
    g_time_label = lv_label_create(g_content);
    lv_label_set_text(g_time_label, "--:--:--");
    set_font(g_time_label, g_font_40 ? g_font_40 : g_font_30);
    lv_obj_set_style_text_color(g_time_label, lv_color_hex(LIGHT_INK), 0);
    lv_obj_set_style_text_align(g_time_label, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_pos(g_time_label, 0, 210);
    lv_obj_set_width(g_time_label, SHELF_W);

    g_date_label = lv_label_create(g_content);
    lv_label_set_text(g_date_label, "");
    set_font(g_date_label, g_font_18 ? g_font_18 : g_font_14);
    lv_obj_set_style_text_color(g_date_label, lv_color_hex(LIGHT_MUTED), 0);
    lv_obj_set_style_text_align(g_date_label, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_pos(g_date_label, 0, 300);
    lv_obj_set_width(g_date_label, SHELF_W);

    g_rtc_note = lv_label_create(g_content);
    lv_label_set_text(g_rtc_note, "");
    set_font(g_rtc_note, g_font_12);
    lv_obj_set_style_text_color(g_rtc_note, lv_color_hex(LIGHT_MUTED), 0);
    lv_obj_set_style_text_align(g_rtc_note, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_pos(g_rtc_note, 0, 356);
    lv_obj_set_width(g_rtc_note, SHELF_W);
}

static void build_alarm_tab(void)
{
    g_time_label = NULL;
    g_date_label = NULL;
    g_rtc_note = NULL;
    lv_obj_t * add = c_obj(g_content, 280, 0, 172, 48);
    lv_obj_add_flag(add, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(add, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_set_style_bg_color(add, lv_color_hex(LIGHT_PRIMARY), 0);
    lv_obj_set_style_bg_opa(add, LV_OPA_COVER, 0);
    lv_obj_set_style_opa(add, 205, LV_STATE_PRESSED);
    lv_obj_set_style_radius(add, 24, 0);
    lv_obj_add_event_cb(add, alarm_add_btn_cb, LV_EVENT_SHORT_CLICKED, NULL);
    shelf_icon_create(add, "alarm_add", 44, 12, 24);
    lv_obj_t * al = lv_label_create(add);
    lv_label_set_text(al, TR("添加闹钟"));
    set_font(al, g_font_14);
    lv_obj_set_style_text_color(al, lv_color_white(), 0);
    lv_obj_set_pos(al, 72, 15);

    int count = shelf_clock_alarm_count();
    if (count == 0) {
        lv_obj_t * empty = lv_label_create(g_content);
        lv_label_set_text(empty, TR("还没有闹钟\n点右上角添加"));
        set_font(empty, g_font_18 ? g_font_18 : g_font_14);
        lv_obj_set_style_text_color(empty, lv_color_hex(LIGHT_MUTED), 0);
        lv_obj_set_style_text_align(empty, LV_TEXT_ALIGN_CENTER, 0);
        lv_obj_set_pos(empty, 0, 180);
        lv_obj_set_width(empty, SHELF_W);
        return;
    }
    for (int i = 0; i < count; i++) {
        const shelf_alarm_t * a = shelf_clock_alarm_get(i);
        if (!a) continue;
        lv_obj_t * row = c_obj(g_content, 0, 62 + i * 88, 448, 78);
        lv_obj_set_style_bg_color(row, lv_color_hex(LIGHT_SURFACE), 0);
        lv_obj_set_style_bg_opa(row, LV_OPA_COVER, 0);
        lv_obj_set_style_radius(row, 20, 0);
        char buf[16];
        snprintf(buf, sizeof(buf), "%02d:%02d", a->hour, a->minute);
        lv_obj_t * tl = lv_label_create(row);
        lv_label_set_text(tl, buf);
        set_font(tl, g_font_30);
        lv_obj_set_style_text_color(tl, lv_color_hex(LIGHT_INK), 0);
        lv_obj_set_pos(tl, 18, 18);

        lv_obj_t * tg = c_obj(row, 270, 15, 92, 48);
        lv_obj_add_flag(tg, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_clear_flag(tg, LV_OBJ_FLAG_GESTURE_BUBBLE);
        lv_obj_set_style_bg_color(tg, lv_color_hex(a->enabled ? LIGHT_SELECTED : LIGHT_FIELD), 0);
        lv_obj_set_style_bg_opa(tg, LV_OPA_COVER, 0);
        lv_obj_set_style_opa(tg, 205, LV_STATE_PRESSED);
        lv_obj_set_style_radius(tg, 16, 0);
        lv_obj_add_event_cb(tg, alarm_row_toggle_cb, LV_EVENT_SHORT_CLICKED, (void *) (intptr_t) i);
        lv_obj_t * tgl = lv_label_create(tg);
        lv_label_set_text(tgl, a->enabled ? TR("已开") : TR("关闭"));
        set_font(tgl, g_font_12);
        lv_obj_set_style_text_color(tgl, lv_color_hex(LIGHT_INK), 0);
        lv_obj_center(tgl);

        lv_obj_t * del = c_obj(row, 384, 15, 48, 48);
        lv_obj_add_flag(del, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_clear_flag(del, LV_OBJ_FLAG_GESTURE_BUBBLE);
        lv_obj_set_style_bg_color(del, lv_color_hex(LIGHT_SURFACE), 0);
        lv_obj_set_style_bg_opa(del, LV_OPA_COVER, 0);
        lv_obj_set_style_bg_opa(del, 160, LV_PART_MAIN | LV_STATE_PRESSED);
        lv_obj_set_style_radius(del, 24, 0);
        lv_obj_add_event_cb(del, alarm_row_del_cb, LV_EVENT_SHORT_CLICKED, (void *) (intptr_t) i);
        lv_obj_t * dl = light_icon(del, "close", 12, 12, 24);
        lv_obj_set_style_opa(dl, 220, 0);
    }
}

static void build_stopwatch_tab(void)
{
    g_time_label = NULL;
    g_date_label = NULL;
    g_rtc_note = NULL;
    g_sw_time = lv_label_create(g_content);
    lv_label_set_text(g_sw_time, "00:00.00");
    set_font(g_sw_time, g_font_40 ? g_font_40 : g_font_30);
    lv_obj_set_style_text_color(g_sw_time, lv_color_hex(LIGHT_INK), 0);
    lv_obj_set_style_text_align(g_sw_time, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_pos(g_sw_time, 0, 34);
    lv_obj_set_width(g_sw_time, SHELF_W);

    lv_obj_t * start = c_obj(g_content, 40, 128, 120, 52);
    lv_obj_add_flag(start, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(start, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_set_style_bg_color(start, lv_color_hex(LIGHT_PRIMARY), 0);
    lv_obj_set_style_bg_opa(start, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(start, 20, 0);
    lv_obj_add_event_cb(start, sw_toggle_cb, LV_EVENT_SHORT_CLICKED, NULL);
    g_sw_btn_label = lv_label_create(start);
    lv_label_set_text(g_sw_btn_label, TR("开始"));
    set_font(g_sw_btn_label, g_font_14);
    lv_obj_set_style_text_color(g_sw_btn_label, lv_color_white(), 0);
    lv_obj_center(g_sw_btn_label);

    lv_obj_t * lap = c_obj(g_content, 180, 128, 120, 52);
    lv_obj_add_flag(lap, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(lap, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_set_style_bg_color(lap, lv_color_hex(LIGHT_SURFACE), 0);
    lv_obj_set_style_bg_opa(lap, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(lap, 20, 0);
    lv_obj_add_event_cb(lap, sw_lap_cb, LV_EVENT_SHORT_CLICKED, NULL);
    lv_obj_t * ll = lv_label_create(lap);
    lv_label_set_text(ll, TR("计次"));
    set_font(ll, g_font_14);
    lv_obj_set_style_text_color(ll, lv_color_hex(LIGHT_INK), 0);
    lv_obj_center(ll);

    lv_obj_t * reset = c_obj(g_content, 320, 128, 120, 52);
    lv_obj_add_flag(reset, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(reset, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_set_style_bg_color(reset, lv_color_hex(LIGHT_SURFACE), 0);
    lv_obj_set_style_bg_opa(reset, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(reset, 20, 0);
    lv_obj_add_event_cb(reset, sw_reset_cb, LV_EVENT_SHORT_CLICKED, NULL);
    lv_obj_t * rl = lv_label_create(reset);
    lv_label_set_text(rl, TR("清零"));
    set_font(rl, g_font_14);
    lv_obj_set_style_text_color(rl, lv_color_hex(LIGHT_INK), 0);
    lv_obj_center(rl);

    g_sw_laps = lv_obj_create(g_content);
    lv_obj_remove_style_all(g_sw_laps);
    lv_obj_set_pos(g_sw_laps, 24, 202);
    lv_obj_set_size(g_sw_laps, 400, 400);
    lv_obj_set_style_bg_opa(g_sw_laps, LV_OPA_TRANSP, 0);
    lv_obj_add_flag(g_sw_laps, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_scroll_dir(g_sw_laps, LV_DIR_VER);
    lv_obj_set_scrollbar_mode(g_sw_laps, LV_SCROLLBAR_MODE_OFF);
    if (g_sw_lap_count > 0) sw_lap_cb(NULL);
}

static void show_tab(int tab)
{
    alarm_close_modal();
    g_tab = tab;
    if (!g_content) return;
    lv_obj_clean(g_content);
    g_time_label = NULL;
    g_date_label = NULL;
    g_rtc_note = NULL;
    g_sw_time = NULL;
    g_sw_btn_label = NULL;
    g_sw_laps = NULL;
    update_tab_styles();
    if (tab == 0) build_clock_tab();
    else if (tab == 1) build_alarm_tab();
    else build_stopwatch_tab();
    if (tab == 0) {
        /* immediate refresh in timer */
    } else if (tab == 2) {
        sw_refresh_ui();
    }
}

static void timer_cb(lv_timer_t * timer)
{
    (void) timer;
    if (g_tab == 0 && g_time_label) {
        time_t now = time(NULL);
        struct tm tm;
        localtime_r(&now, &tm);
        char tbuf[32], dbuf[64];
        if (tm.tm_year + 1900 < 2020) {
            snprintf(tbuf, sizeof(tbuf), "--:--:--");
            snprintf(dbuf, sizeof(dbuf), "");
            if (g_rtc_note) lv_label_set_text(g_rtc_note, TR("RTC 时间不可用，请等待系统校时"));
        } else {
            snprintf(tbuf, sizeof(tbuf), "%02d:%02d:%02d", tm.tm_hour, tm.tm_min, tm.tm_sec);
            static const char * const wdays[7] = {"周日", "周一", "周二", "周三", "周四", "周五", "周六"};
            const char * lc = shelf_i18n_lang();
            if (lc && (strncmp(lc, "zh", 2) == 0 || strcmp(lc, "ja") == 0))
                snprintf(dbuf, sizeof(dbuf), "%04d年%02d月%02d日  %s",
                         tm.tm_year + 1900, tm.tm_mon + 1, tm.tm_mday, TR(wdays[tm.tm_wday % 7]));
            else
                snprintf(dbuf, sizeof(dbuf), "%04d-%02d-%02d  %s",
                         tm.tm_year + 1900, tm.tm_mon + 1, tm.tm_mday, TR(wdays[tm.tm_wday % 7]));
            if (g_rtc_note) lv_label_set_text(g_rtc_note, "");
        }
        lv_label_set_text(g_time_label, tbuf);
        if (g_date_label) lv_label_set_text(g_date_label, dbuf);
    }
    if (g_tab == 2 && g_sw_time) sw_refresh_ui();
}

static void app_create(lv_obj_t * parent, const shelf_app_t * app)
{
    (void) app;
    g_parent = parent;
    g_modal = NULL;
    g_tab = 0;
    g_time_label = NULL;
    g_date_label = NULL;
    g_rtc_note = NULL;
    g_sw_time = NULL;
    g_sw_btn_label = NULL;
    g_sw_laps = NULL;
    shelf_clock_init();

    light_page(parent);
    light_title(parent, "时钟", 52);

    static const char * const names[3] = {"时钟", "闹钟", "秒表"};
    for (int i = 0; i < 3; i++) {
        lv_obj_t * b = c_obj(parent, 16 + i * 152, 130, 144, 42);
        lv_obj_add_flag(b, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_clear_flag(b, LV_OBJ_FLAG_GESTURE_BUBBLE);
        lv_obj_set_style_radius(b, 18, 0);
        lv_obj_add_event_cb(b, tab_cb, LV_EVENT_SHORT_CLICKED, (void *) (intptr_t) i);
        lv_obj_t * l = lv_label_create(b);
        lv_label_set_text(l, TR(names[i]));
        set_font(l, g_font_14);
        lv_obj_set_style_text_color(l, lv_color_hex(LIGHT_INK), 0);
        lv_obj_center(l);
        g_tab_btns[i] = b;
    }

    g_content = c_obj(parent, 20, 190, 448, SHELF_H - 190);
    show_tab(0);
    g_timer = lv_timer_create(timer_cb, 50, NULL);
}

static void app_tick(void)
{
    /* timer handles updates */
}

static void app_destroy(void)
{
    alarm_close_modal();
    if (g_timer) {
        lv_timer_delete(g_timer);
        g_timer = NULL;
    }
    g_parent = NULL;
    g_content = NULL;
    g_time_label = NULL;
    g_date_label = NULL;
    g_rtc_note = NULL;
    g_sw_time = NULL;
    g_sw_btn_label = NULL;
    g_sw_laps = NULL;
    for (int i = 0; i < 3; i++) g_tab_btns[i] = NULL;
}

static const shelf_app_ops_t g_clock_ops = {
    .id = "clock",
    .create = app_create,
    .tick = app_tick,
    .destroy = app_destroy,
};
SHELF_APP_REGISTER(g_clock_ops);
