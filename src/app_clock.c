#include "shelf_light.h"
#include "shelf_app_api.h"
#include "shelf_clock.h"
#include "shelf_icon.h"
#include "shelf_notify.h"
#include "shelf_tab_transition.h"
#include "shelf_timezone.h"

#include <stdio.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#define CLOCK_TAB_COUNT 4
#define SW_MAX_LAPS 32

static lv_obj_t * g_parent;
static lv_obj_t * g_content;
static lv_obj_t * g_nav_bar;
static lv_obj_t * g_nav_pills[CLOCK_TAB_COUNT];
static lv_obj_t * g_nav_icons[CLOCK_TAB_COUNT];
static lv_obj_t * g_nav_labels[CLOCK_TAB_COUNT];

/* Clock tab widgets */
static lv_obj_t * g_hm_label;
static lv_obj_t * g_sec_label;
static lv_obj_t * g_date_label;
static lv_obj_t * g_rtc_label;

/* Stopwatch tab widgets */
static lv_obj_t * g_sw_time;
static lv_obj_t * g_sw_start_btn;
static lv_obj_t * g_sw_start_lbl;
static lv_obj_t * g_sw_lap_lbl;
static lv_obj_t * g_sw_laps;

/* Timer tab widgets */
static lv_obj_t * g_tmr_time;
static lv_obj_t * g_tmr_bar_fill;
static lv_obj_t * g_tmr_start_btn;
static lv_obj_t * g_tmr_start_lbl;
static lv_obj_t * g_tmr_preset_btns[6];
static lv_obj_t * g_tmr_preset_lbls[6];

/* Animated flat bottom sheet */
static lv_obj_t * g_sheet_bg;
static lv_obj_t * g_sheet_card;
static lv_obj_t * g_sheet_r1;
static lv_obj_t * g_sheet_r2;
static bool g_sheet_closing;
static int g_sheet_del_idx;

static lv_timer_t * g_timer;
static shelf_tab_transition_t g_trans;
static int g_tab;

/* Persistent stopwatch state across tab/app visits */
static bool g_sw_running;
static uint64_t g_sw_started;
static uint64_t g_sw_accum;
static uint64_t g_sw_lap_start;
static uint64_t g_sw_laps_ms[SW_MAX_LAPS];
static uint64_t g_sw_laps_total[SW_MAX_LAPS];
static int g_sw_lap_count;

/* Persistent countdown timer state across tab/app visits */
static const int g_tmr_presets_sec[5] = { 60, 180, 300, 600, 900 };
static bool g_tmr_inited;
static bool g_tmr_running;
static uint64_t g_tmr_total_ms;
static uint64_t g_tmr_remain_ms;
static uint64_t g_tmr_end_mono;
static int g_tmr_preset_idx = 2; /* default 5 min */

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

static void style_flat_roller(lv_obj_t * r)
{
    lv_obj_set_style_bg_color(r, lv_color_hex(LIGHT_SURFACE), LV_PART_MAIN);
    lv_obj_set_style_bg_opa(r, LV_OPA_COVER, LV_PART_MAIN);
    lv_obj_set_style_radius(r, 20, LV_PART_MAIN);
    lv_obj_set_style_border_width(r, 0, LV_PART_MAIN);
    lv_obj_set_style_text_color(r, lv_color_hex(LIGHT_MUTED), LV_PART_MAIN);
    if (g_font_24) lv_obj_set_style_text_font(r, g_font_24, LV_PART_MAIN);
    lv_obj_set_style_text_line_space(r, 10, LV_PART_MAIN);

    /* Use the same font size on LV_PART_SELECTED as LV_PART_MAIN to avoid
     * dual-font FreeType re-layout on every scroll pixel on X1600E. */
    lv_obj_set_style_bg_color(r, lv_color_hex(LIGHT_SELECTED), LV_PART_SELECTED);
    lv_obj_set_style_bg_opa(r, LV_OPA_COVER, LV_PART_SELECTED);
    lv_obj_set_style_radius(r, 14, LV_PART_SELECTED);
    lv_obj_set_style_text_color(r, lv_color_hex(LIGHT_INK), LV_PART_SELECTED);
    if (g_font_24) lv_obj_set_style_text_font(r, g_font_24, LV_PART_SELECTED);
}

/* ==================== Animated Flat Bottom Sheet ==================== */

static void sheet_y_exec(void * var, int32_t v)
{
    lv_obj_set_y((lv_obj_t *) var, v);
}

static void sheet_destroy_now(void)
{
    if (g_sheet_bg) {
        if (g_sheet_card) lv_anim_delete(g_sheet_card, NULL);
        lv_obj_delete(g_sheet_bg);
    }
    g_sheet_bg = NULL;
    g_sheet_card = NULL;
    g_sheet_r1 = NULL;
    g_sheet_r2 = NULL;
    g_sheet_closing = false;
}

static void sheet_close_done_cb(lv_anim_t * a)
{
    (void) a;
    sheet_destroy_now();
}

static void sheet_close_animated(void)
{
    if (!g_sheet_bg || g_sheet_closing) return;
    g_sheet_closing = true;
    if (g_sheet_card) lv_anim_delete(g_sheet_card, NULL);

    if (g_sheet_card) {
        lv_anim_t ac;
        lv_anim_init(&ac);
        lv_anim_set_var(&ac, g_sheet_card);
        lv_anim_set_values(&ac, lv_obj_get_y(g_sheet_card), SHELF_H + 16);
        lv_anim_set_duration(&ac, 150);
        lv_anim_set_path_cb(&ac, lv_anim_path_ease_in);
        lv_anim_set_exec_cb(&ac, sheet_y_exec);
        lv_anim_set_completed_cb(&ac, sheet_close_done_cb);
        lv_anim_start(&ac);
    } else {
        sheet_destroy_now();
    }
}

static void sheet_backdrop_cb(lv_event_t * e)
{
    lv_event_stop_bubbling(e);
    sheet_close_animated();
}

static void sheet_card_eat_cb(lv_event_t * e)
{
    lv_event_stop_bubbling(e);
}

static lv_obj_t * sheet_open_base(int card_h)
{
    sheet_destroy_now();
    if (!g_parent) return NULL;
    g_sheet_bg = c_obj(g_parent, 0, 0, SHELF_W, SHELF_H);
    lv_obj_add_flag(g_sheet_bg, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(g_sheet_bg, LV_OBJ_FLAG_GESTURE_BUBBLE);
    /* Static scrim avoids per-frame full-screen 480x800 alpha blending during card slide. */
    lv_obj_set_style_bg_color(g_sheet_bg, lv_color_black(), 0);
    lv_obj_set_style_bg_opa(g_sheet_bg, 112, 0);
    lv_obj_add_event_cb(g_sheet_bg, sheet_backdrop_cb, LV_EVENT_SHORT_CLICKED, NULL);

    int target_y = SHELF_H - card_h - 14;
    g_sheet_card = c_obj(g_sheet_bg, 14, SHELF_H + 16, SHELF_W - 28, card_h);
    light_surface(g_sheet_card, LIGHT_CARD, 28);
    lv_obj_add_flag(g_sheet_card, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(g_sheet_card, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_add_event_cb(g_sheet_card, sheet_card_eat_cb, LV_EVENT_SHORT_CLICKED, NULL);

    lv_obj_t * pill = c_obj(g_sheet_card, (SHELF_W - 28 - 40) / 2, 12, 40, 4);
    lv_obj_set_style_bg_color(pill, lv_color_hex(LIGHT_MUTED), 0);
    lv_obj_set_style_bg_opa(pill, 72, 0);
    lv_obj_set_style_radius(pill, 2, 0);

    lv_anim_t ac;
    lv_anim_init(&ac);
    lv_anim_set_var(&ac, g_sheet_card);
    lv_anim_set_values(&ac, SHELF_H + 16, target_y);
    lv_anim_set_duration(&ac, 180);
    lv_anim_set_path_cb(&ac, lv_anim_path_ease_out);
    lv_anim_set_exec_cb(&ac, sheet_y_exec);
    lv_anim_start(&ac);

    return g_sheet_card;
}

static void show_tab(int tab, bool animate);

/* ==================== Clock Tab ==================== */

static void refresh_clock_tab(void)
{
    if (!g_hm_label) return;
    time_t now = time(NULL);
    struct tm tm;
    localtime_r(&now, &tm);
    char hm[16], sec[16], dbuf[64];
    if (tm.tm_year + 1900 < 2020) {
        snprintf(hm, sizeof(hm), "--:--");
        snprintf(sec, sizeof(sec), ":--");
        dbuf[0] = '\0';
        if (g_rtc_label) {
            lv_label_set_text(g_rtc_label, TR("RTC 时间不可用，请等待系统校时"));
            lv_obj_set_style_text_color(g_rtc_label, lv_color_hex(LIGHT_ERROR), 0);
        }
    } else {
        snprintf(hm, sizeof(hm), "%02d:%02d", tm.tm_hour, tm.tm_min);
        snprintf(sec, sizeof(sec), ":%02d", tm.tm_sec);
        static const char * const wdays[7] = {"周日", "周一", "周二", "周三", "周四", "周五", "周六"};
        const char * lc = shelf_i18n_lang();
        if (lc && (strncmp(lc, "zh", 2) == 0 || strcmp(lc, "ja") == 0)) {
            snprintf(dbuf, sizeof(dbuf), "%04d年%02d月%02d日  %s",
                     tm.tm_year + 1900, tm.tm_mon + 1, tm.tm_mday, TR(wdays[tm.tm_wday % 7]));
        } else {
            snprintf(dbuf, sizeof(dbuf), "%04d-%02d-%02d  %s",
                     tm.tm_year + 1900, tm.tm_mon + 1, tm.tm_mday, TR(wdays[tm.tm_wday % 7]));
        }
        if (g_rtc_label) {
            lv_label_set_text(g_rtc_label, TR("系统时间正常"));
            lv_obj_set_style_text_color(g_rtc_label, lv_color_hex(LIGHT_PRIMARY), 0);
        }
    }
    lv_label_set_text(g_hm_label, hm);
    if (g_sec_label) lv_label_set_text(g_sec_label, sec);
    if (g_date_label) lv_label_set_text(g_date_label, dbuf);
}

static void build_clock_tab(void)
{
    light_title(g_content, "时钟", 77);

    /* Flat M3 Hero Time Card */
    lv_obj_t * hero = c_obj(g_content, 22, 188, 436, 206);
    light_surface(hero, LIGHT_SURFACE, 28);

    lv_obj_t * time_row = lv_obj_create(hero);
    lv_obj_remove_style_all(time_row);
    lv_obj_set_size(time_row, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(time_row, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(time_row, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_END, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(time_row, 6, 0);
    lv_obj_clear_flag(time_row, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
    lv_obj_align(time_row, LV_ALIGN_TOP_MID, 0, 38);

    g_hm_label = lv_label_create(time_row);
    lv_label_set_text(g_hm_label, "--:--");
    set_font(g_hm_label, g_font_72 ? g_font_72 : (g_font_48 ? g_font_48 : g_font_40));
    lv_obj_set_style_text_color(g_hm_label, lv_color_hex(LIGHT_INK), 0);

    g_sec_label = lv_label_create(time_row);
    lv_label_set_text(g_sec_label, ":--");
    set_font(g_sec_label, g_font_30 ? g_font_30 : g_font_24);
    lv_obj_set_style_text_color(g_sec_label, lv_color_hex(LIGHT_PRIMARY), 0);
    lv_obj_set_style_pad_bottom(g_sec_label, 10, 0);

    g_date_label = lv_label_create(hero);
    lv_label_set_text(g_date_label, "");
    set_font(g_date_label, g_font_18 ? g_font_18 : g_font_14);
    lv_obj_set_style_text_color(g_date_label, lv_color_hex(LIGHT_MUTED), 0);
    lv_obj_set_style_text_align(g_date_label, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_pos(g_date_label, 16, 140);
    lv_obj_set_width(g_date_label, 404);

    /* Timezone Info Card */
    lv_obj_t * tz_card = c_obj(g_content, 22, 412, 436, 86);
    light_surface(tz_card, LIGHT_SURFACE, 24);

    lv_obj_t * tz_title = lv_label_create(tz_card);
    lv_label_set_text(tz_title, TR("当前时区"));
    set_font(tz_title, g_font_18 ? g_font_18 : g_font_14);
    lv_obj_set_style_text_color(tz_title, lv_color_hex(LIGHT_INK), 0);
    lv_obj_set_pos(tz_title, 22, 16);

    const shelf_region_t * r = shelf_region_at(shelf_region_current());
    lv_obj_t * tz_sub = lv_label_create(tz_card);
    lv_label_set_text(tz_sub, (r && r->label) ? TR(r->label) : "UTC");
    set_font(tz_sub, g_font_14);
    lv_obj_set_style_text_color(tz_sub, lv_color_hex(LIGHT_MUTED), 0);
    lv_obj_set_pos(tz_sub, 22, 48);
    lv_obj_set_size(tz_sub, 270, 22);
    lv_label_set_long_mode(tz_sub, LV_LABEL_LONG_MODE_DOTS);

    char off[32] = "UTC";
    if (r) shelf_region_format_offset(r, off, sizeof(off));
    lv_obj_t * tz_off = lv_label_create(tz_card);
    lv_label_set_text(tz_off, off);
    set_font(tz_off, g_font_14);
    lv_obj_set_style_text_color(tz_off, lv_color_hex(LIGHT_PRIMARY), 0);
    lv_obj_set_style_text_align(tz_off, LV_TEXT_ALIGN_RIGHT, 0);
    lv_obj_set_pos(tz_off, 296, 33);
    lv_obj_set_size(tz_off, 118, 22);

    /* RTC Status Card */
    lv_obj_t * rtc_card = c_obj(g_content, 22, 512, 436, 62);
    light_surface(rtc_card, LIGHT_CARD, 22);

    g_rtc_label = lv_label_create(rtc_card);
    lv_label_set_text(g_rtc_label, TR("系统时间正常"));
    set_font(g_rtc_label, g_font_14);
    lv_obj_set_style_text_color(g_rtc_label, lv_color_hex(LIGHT_PRIMARY), 0);
    lv_obj_set_pos(g_rtc_label, 22, 21);
    lv_obj_set_width(g_rtc_label, 392);
    lv_label_set_long_mode(g_rtc_label, LV_LABEL_LONG_MODE_DOTS);

    refresh_clock_tab();
}

/* ==================== Alarm Tab ==================== */

static void alarm_toggle_cb(lv_event_t * e)
{
    lv_event_stop_bubbling(e);
    int idx = (int) (intptr_t) lv_event_get_user_data(e);
    const shelf_alarm_t * a = shelf_clock_alarm_get(idx);
    if (!a) return;
    shelf_clock_alarm_set_enabled(idx, !a->enabled);
    show_tab(1, false);
}

static void alarm_delete_confirm_cb(lv_event_t * e)
{
    lv_event_stop_bubbling(e);
    if (g_sheet_del_idx >= 0) {
        shelf_clock_alarm_remove(g_sheet_del_idx);
        g_sheet_del_idx = -1;
    }
    sheet_close_animated();
    show_tab(1, false);
}

static void alarm_row_sheet_cb(lv_event_t * e)
{
    int idx = (int) (intptr_t) lv_event_get_user_data(e);
    const shelf_alarm_t * a = shelf_clock_alarm_get(idx);
    if (!a) return;
    g_sheet_del_idx = idx;

    lv_obj_t * card = sheet_open_base(226);
    if (!card) return;

    char hdr[32];
    snprintf(hdr, sizeof(hdr), "%02d:%02d", a->hour, a->minute);
    lv_obj_t * tl = lv_label_create(card);
    lv_label_set_text(tl, hdr);
    set_font(tl, g_font_30 ? g_font_30 : g_font_24);
    lv_obj_set_style_text_color(tl, lv_color_hex(LIGHT_INK), 0);
    lv_obj_set_pos(tl, 24, 30);

    lv_obj_t * del = c_obj(card, 18, 86, 416, 56);
    light_surface(del, LIGHT_SURFACE, 20);
    lv_obj_set_style_bg_color(del, lv_color_hex(LIGHT_SELECTED), LV_STATE_PRESSED);
    lv_obj_add_flag(del, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(del, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_add_event_cb(del, alarm_delete_confirm_cb, LV_EVENT_SHORT_CLICKED, NULL);
    lv_obj_t * di = shelf_icon_create(del, "delete", 18, 16, 24);
    lv_obj_set_style_image_recolor(di, lv_color_hex(LIGHT_ERROR), 0);
    lv_obj_set_style_image_recolor_opa(di, LV_OPA_COVER, 0);
    lv_obj_t * dl = lv_label_create(del);
    lv_label_set_text(dl, TR("删除闹钟"));
    set_font(dl, g_font_18 ? g_font_18 : g_font_14);
    lv_obj_set_style_text_color(dl, lv_color_hex(LIGHT_ERROR), 0);
    lv_obj_set_pos(dl, 56, 17);

    lv_obj_t * cancel = c_obj(card, 18, 154, 416, 52);
    light_surface(cancel, LIGHT_FIELD, 20);
    lv_obj_set_style_bg_color(cancel, lv_color_hex(LIGHT_SELECTED), LV_STATE_PRESSED);
    lv_obj_add_flag(cancel, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(cancel, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_add_event_cb(cancel, sheet_backdrop_cb, LV_EVENT_SHORT_CLICKED, NULL);
    lv_obj_t * cl = lv_label_create(cancel);
    lv_label_set_text(cl, TR("取消"));
    set_font(cl, g_font_18 ? g_font_18 : g_font_14);
    lv_obj_set_style_text_color(cl, lv_color_hex(LIGHT_INK), 0);
    lv_obj_center(cl);
}

static void alarm_add_confirm_cb(lv_event_t * e)
{
    lv_event_stop_bubbling(e);
    int hour = g_sheet_r1 ? (int) lv_roller_get_selected(g_sheet_r1) : 7;
    int minute = g_sheet_r2 ? (int) lv_roller_get_selected(g_sheet_r2) : 0;
    if (shelf_clock_alarm_add(hour, minute)) {
        char msg[64];
        snprintf(msg, sizeof(msg), TR("已添加闹钟 %02d:%02d"), hour, minute);
        shelf_ui_toast(msg, 1800);
    } else {
        shelf_ui_toast(TR("闹钟数量已达上限"), 1800);
    }
    sheet_close_animated();
    show_tab(1, false);
}

static void alarm_add_btn_cb(lv_event_t * e)
{
    (void) e;
    lv_obj_t * card = sheet_open_base(368);
    if (!card) return;

    lv_obj_t * title = lv_label_create(card);
    lv_label_set_text(title, TR("添加闹钟"));
    set_font(title, g_font_24 ? g_font_24 : g_font_18);
    lv_obj_set_style_text_color(title, lv_color_hex(LIGHT_INK), 0);
    lv_obj_set_pos(title, 24, 30);

    time_t now = time(NULL);
    struct tm tm;
    localtime_r(&now, &tm);
    int def_h = (tm.tm_year + 1900 >= 2020) ? tm.tm_hour : 7;
    int def_m = (tm.tm_year + 1900 >= 2020) ? tm.tm_min : 30;

    lv_obj_t * r1 = lv_roller_create(card);
    lv_obj_set_pos(r1, 78, 84);
    lv_obj_set_size(r1, 120, 168);
    lv_roller_set_options(r1,
        "00\n01\n02\n03\n04\n05\n06\n07\n08\n09\n10\n11\n"
        "12\n13\n14\n15\n16\n17\n18\n19\n20\n21\n22\n23",
        LV_ROLLER_MODE_NORMAL);
    lv_roller_set_visible_row_count(r1, 3);
    lv_roller_set_selected(r1, (uint32_t) def_h, LV_ANIM_OFF);
    style_flat_roller(r1);
    lv_obj_clear_flag(r1, LV_OBJ_FLAG_GESTURE_BUBBLE);
    g_sheet_r1 = r1;

    lv_obj_t * colon = lv_label_create(card);
    lv_label_set_text(colon, ":");
    set_font(colon, g_font_30 ? g_font_30 : g_font_24);
    lv_obj_set_style_text_color(colon, lv_color_hex(LIGHT_INK), 0);
    lv_obj_set_pos(colon, 218, 148);

    lv_obj_t * r2 = lv_roller_create(card);
    lv_obj_set_pos(r2, 254, 84);
    lv_obj_set_size(r2, 120, 168);
    lv_roller_set_options(r2,
        "00\n01\n02\n03\n04\n05\n06\n07\n08\n09\n10\n11\n12\n13\n14\n"
        "15\n16\n17\n18\n19\n20\n21\n22\n23\n24\n25\n26\n27\n28\n29\n"
        "30\n31\n32\n33\n34\n35\n36\n37\n38\n39\n40\n41\n42\n43\n44\n"
        "45\n46\n47\n48\n49\n50\n51\n52\n53\n54\n55\n56\n57\n58\n59",
        LV_ROLLER_MODE_NORMAL);
    lv_roller_set_visible_row_count(r2, 3);
    lv_roller_set_selected(r2, (uint32_t) def_m, LV_ANIM_OFF);
    style_flat_roller(r2);
    lv_obj_clear_flag(r2, LV_OBJ_FLAG_GESTURE_BUBBLE);
    g_sheet_r2 = r2;

    lv_obj_t * cancel = c_obj(card, 20, 286, 198, 56);
    light_surface(cancel, LIGHT_SURFACE, 28);
    lv_obj_set_style_bg_color(cancel, lv_color_hex(LIGHT_SELECTED), LV_STATE_PRESSED);
    lv_obj_add_flag(cancel, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(cancel, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_add_event_cb(cancel, sheet_backdrop_cb, LV_EVENT_SHORT_CLICKED, NULL);
    lv_obj_t * cl = lv_label_create(cancel);
    lv_label_set_text(cl, TR("取消"));
    set_font(cl, g_font_18 ? g_font_18 : g_font_14);
    lv_obj_set_style_text_color(cl, lv_color_hex(LIGHT_INK), 0);
    lv_obj_center(cl);

    lv_obj_t * ok = c_obj(card, 234, 286, 198, 56);
    light_surface(ok, LIGHT_PRIMARY, 28);
    lv_obj_set_style_opa(ok, 210, LV_STATE_PRESSED);
    lv_obj_add_flag(ok, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(ok, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_add_event_cb(ok, alarm_add_confirm_cb, LV_EVENT_SHORT_CLICKED, NULL);
    lv_obj_t * ol = lv_label_create(ok);
    lv_label_set_text(ol, TR("确定"));
    set_font(ol, g_font_18 ? g_font_18 : g_font_14);
    lv_obj_set_style_text_color(ol, lv_color_white(), 0);
    lv_obj_center(ol);
}

static void build_alarm_tab(void)
{
    light_title(g_content, "闹钟", 77);

    /* Flat circular + button matching Files / Wi-Fi header action style */
    lv_obj_t * add = c_obj(g_content, 410, 82, 48, 48);
    light_surface(add, LIGHT_SURFACE, 24);
    lv_obj_set_style_bg_color(add, lv_color_hex(LIGHT_SELECTED), LV_STATE_PRESSED);
    lv_obj_add_flag(add, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(add, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_add_event_cb(add, alarm_add_btn_cb, LV_EVENT_SHORT_CLICKED, NULL);
    lv_obj_t * ai = shelf_icon_create(add, "alarm_add", 12, 12, 24);
    lv_obj_set_style_image_recolor(ai, lv_color_hex(LIGHT_PRIMARY), 0);
    lv_obj_set_style_image_recolor_opa(ai, LV_OPA_COVER, 0);

    int count = shelf_clock_alarm_count();
    if (count == 0) {
        lv_obj_t * badge = c_obj(g_content, 204, 290, 72, 72);
        light_surface(badge, LIGHT_SURFACE, 36);
        lv_obj_t * bi = shelf_icon_create(badge, "notifications", 20, 20, 32);
        lv_obj_set_style_image_recolor(bi, lv_color_hex(LIGHT_PRIMARY), 0);
        lv_obj_set_style_image_recolor_opa(bi, LV_OPA_COVER, 0);

        lv_obj_t * empty = lv_label_create(g_content);
        lv_label_set_text(empty, TR("还没有闹钟"));
        set_font(empty, g_font_24 ? g_font_24 : g_font_18);
        lv_obj_set_style_text_color(empty, lv_color_hex(LIGHT_INK), 0);
        lv_obj_set_style_text_align(empty, LV_TEXT_ALIGN_CENTER, 0);
        lv_obj_set_pos(empty, 24, 382);
        lv_obj_set_width(empty, 432);

        lv_obj_t * sub = lv_label_create(g_content);
        lv_label_set_text(sub, TR("点击右上角 + 添加一个闹钟"));
        set_font(sub, g_font_14);
        lv_obj_set_style_text_color(sub, lv_color_hex(LIGHT_MUTED), 0);
        lv_obj_set_style_text_align(sub, LV_TEXT_ALIGN_CENTER, 0);
        lv_obj_set_pos(sub, 24, 422);
        lv_obj_set_width(sub, 432);
        return;
    }

    lv_obj_t * list = lv_obj_create(g_content);
    lv_obj_remove_style_all(list);
    lv_obj_set_pos(list, 0, 176);
    lv_obj_set_size(list, SHELF_W, 488);
    lv_obj_set_style_bg_opa(list, LV_OPA_TRANSP, 0);
    lv_obj_add_flag(list, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_scroll_dir(list, LV_DIR_VER);
    lv_obj_set_scrollbar_mode(list, LV_SCROLLBAR_MODE_OFF);

    lv_obj_t * col = lv_obj_create(list);
    lv_obj_remove_style_all(col);
    lv_obj_set_pos(col, 22, 0);
    lv_obj_set_size(col, 436, LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(col, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(col, 12, 0);
    lv_obj_set_style_pad_bottom(col, 24, 0);
    lv_obj_clear_flag(col, LV_OBJ_FLAG_CLICKABLE);

    for (int i = 0; i < count; i++) {
        const shelf_alarm_t * a = shelf_clock_alarm_get(i);
        if (!a) continue;

        lv_obj_t * row = lv_obj_create(col);
        lv_obj_remove_style_all(row);
        lv_obj_set_size(row, 436, 88);
        light_surface(row, LIGHT_SURFACE, 24);
        lv_obj_set_style_bg_color(row, lv_color_hex(LIGHT_SELECTED), LV_STATE_PRESSED);
        lv_obj_add_flag(row, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_clear_flag(row, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_GESTURE_BUBBLE);
        lv_obj_add_event_cb(row, alarm_row_sheet_cb, LV_EVENT_SHORT_CLICKED, (void *) (intptr_t) i);
        lv_obj_add_event_cb(row, alarm_row_sheet_cb, LV_EVENT_LONG_PRESSED, (void *) (intptr_t) i);

        char buf[16];
        snprintf(buf, sizeof(buf), "%02d:%02d", a->hour, a->minute);
        lv_obj_t * tl = lv_label_create(row);
        lv_label_set_text(tl, buf);
        set_font(tl, g_font_30 ? g_font_30 : g_font_24);
        lv_obj_set_style_text_color(tl, lv_color_hex(a->enabled ? LIGHT_INK : LIGHT_MUTED), 0);
        lv_obj_set_pos(tl, 24, 14);

        lv_obj_t * sl = lv_label_create(row);
        lv_label_set_text(sl, TR("每天"));
        set_font(sl, g_font_14);
        lv_obj_set_style_text_color(sl, lv_color_hex(LIGHT_MUTED), 0);
        lv_obj_set_pos(sl, 24, 54);

        /* Flat M3 capsule toggle switch */
        lv_obj_t * sw = c_obj(row, 358, 28, 54, 32);
        light_surface(sw, a->enabled ? LIGHT_PRIMARY : LIGHT_SWITCH_OFF, 16);
        lv_obj_add_flag(sw, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_clear_flag(sw, LV_OBJ_FLAG_GESTURE_BUBBLE);
        lv_obj_add_event_cb(sw, alarm_toggle_cb, LV_EVENT_SHORT_CLICKED, (void *) (intptr_t) i);

        lv_obj_t * knob = c_obj(sw, a->enabled ? 26 : 4, 4, 24, 24);
        lv_obj_clear_flag(knob, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_set_style_bg_color(knob, lv_color_white(), 0);
        lv_obj_set_style_bg_opa(knob, LV_OPA_COVER, 0);
        lv_obj_set_style_radius(knob, 12, 0);
    }
}

/* ==================== Stopwatch Tab ==================== */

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

static void sw_rebuild_laps(void)
{
    if (!g_sw_laps) return;
    lv_obj_clean(g_sw_laps);

    lv_obj_t * col = lv_obj_create(g_sw_laps);
    lv_obj_remove_style_all(col);
    lv_obj_set_pos(col, 22, 0);
    lv_obj_set_size(col, 436, LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(col, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(col, 8, 0);
    lv_obj_set_style_pad_bottom(col, 20, 0);
    lv_obj_clear_flag(col, LV_OBJ_FLAG_CLICKABLE);

    for (int i = g_sw_lap_count - 1; i >= 0; i--) {
        lv_obj_t * row = lv_obj_create(col);
        lv_obj_remove_style_all(row);
        lv_obj_set_size(row, 436, 54);
        light_surface(row, LIGHT_CARD, 18);
        lv_obj_clear_flag(row, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);

        char idx_s[16], split_s[32], total_s[32];
        snprintf(idx_s, sizeof(idx_s), "#%02d", i + 1);
        format_elapsed(g_sw_laps_ms[i], split_s, sizeof(split_s));
        format_elapsed(g_sw_laps_total[i], total_s, sizeof(total_s));

        lv_obj_t * il = lv_label_create(row);
        lv_label_set_text(il, idx_s);
        set_font(il, g_font_18 ? g_font_18 : g_font_14);
        lv_obj_set_style_text_color(il, lv_color_hex(LIGHT_PRIMARY), 0);
        lv_obj_set_pos(il, 20, 16);

        char sp_line[40];
        snprintf(sp_line, sizeof(sp_line), "+%s", split_s);
        lv_obj_t * spl = lv_label_create(row);
        lv_label_set_text(spl, sp_line);
        set_font(spl, g_font_14);
        lv_obj_set_style_text_color(spl, lv_color_hex(LIGHT_MUTED), 0);
        lv_obj_set_style_text_align(spl, LV_TEXT_ALIGN_CENTER, 0);
        lv_obj_set_pos(spl, 108, 19);
        lv_obj_set_size(spl, 150, 20);

        lv_obj_t * tl = lv_label_create(row);
        lv_label_set_text(tl, total_s);
        set_font(tl, g_font_18 ? g_font_18 : g_font_14);
        lv_obj_set_style_text_color(tl, lv_color_hex(LIGHT_INK), 0);
        lv_obj_set_style_text_align(tl, LV_TEXT_ALIGN_RIGHT, 0);
        lv_obj_set_pos(tl, 266, 16);
        lv_obj_set_size(tl, 150, 24);
    }
}

static void sw_refresh_ui(void)
{
    if (!g_sw_time) return;
    uint64_t ms = sw_elapsed();
    char buf[32];
    format_elapsed(ms, buf, sizeof(buf));
    set_font(g_sw_time, (ms >= 3600000ull) ?
             (g_font_40 ? g_font_40 : g_font_30) :
             (g_font_48 ? g_font_48 : (g_font_40 ? g_font_40 : g_font_30)));
    lv_label_set_text(g_sw_time, buf);

    if (g_sw_start_btn && g_sw_start_lbl) {
        light_surface(g_sw_start_btn, g_sw_running ? LIGHT_SELECTED : LIGHT_PRIMARY, 28);
        lv_label_set_text(g_sw_start_lbl, g_sw_running ? TR("暂停") :
                          (g_sw_accum > 0 ? TR("继续") : TR("开始")));
        lv_obj_set_style_text_color(g_sw_start_lbl,
            g_sw_running ? lv_color_hex(LIGHT_PRIMARY) : lv_color_white(), 0);
    }
    if (g_sw_lap_lbl) {
        lv_obj_set_style_text_color(g_sw_lap_lbl,
            lv_color_hex(g_sw_running ? LIGHT_INK : LIGHT_MUTED), 0);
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
    if (g_sw_lap_count < SW_MAX_LAPS) {
        g_sw_laps_ms[g_sw_lap_count] = lap;
        g_sw_laps_total[g_sw_lap_count] = total;
        g_sw_lap_count++;
    }
    sw_rebuild_laps();
    sw_refresh_ui();
}

static void sw_reset_cb(lv_event_t * e)
{
    (void) e;
    g_sw_running = false;
    g_sw_accum = 0;
    g_sw_lap_start = 0;
    g_sw_lap_count = 0;
    sw_rebuild_laps();
    sw_refresh_ui();
}

static void build_stopwatch_tab(void)
{
    light_title(g_content, "秒表", 77);

    lv_obj_t * hero = c_obj(g_content, 22, 176, 436, 142);
    light_surface(hero, LIGHT_SURFACE, 28);

    g_sw_time = lv_label_create(hero);
    lv_label_set_text(g_sw_time, "00:00.00");
    set_font(g_sw_time, g_font_48 ? g_font_48 : (g_font_40 ? g_font_40 : g_font_30));
    lv_obj_set_style_text_color(g_sw_time, lv_color_hex(LIGHT_INK), 0);
    lv_obj_set_style_text_align(g_sw_time, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_width(g_sw_time, 412);
    lv_obj_center(g_sw_time);

    g_sw_start_btn = c_obj(g_content, 22, 336, 164, 56);
    light_surface(g_sw_start_btn, LIGHT_PRIMARY, 28);
    lv_obj_set_style_opa(g_sw_start_btn, 210, LV_STATE_PRESSED);
    lv_obj_add_flag(g_sw_start_btn, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(g_sw_start_btn, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_add_event_cb(g_sw_start_btn, sw_toggle_cb, LV_EVENT_SHORT_CLICKED, NULL);
    g_sw_start_lbl = lv_label_create(g_sw_start_btn);
    set_font(g_sw_start_lbl, g_font_18 ? g_font_18 : g_font_14);
    lv_obj_center(g_sw_start_lbl);

    lv_obj_t * lap = c_obj(g_content, 198, 336, 124, 56);
    light_surface(lap, LIGHT_SURFACE, 28);
    lv_obj_set_style_bg_color(lap, lv_color_hex(LIGHT_SELECTED), LV_STATE_PRESSED);
    lv_obj_add_flag(lap, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(lap, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_add_event_cb(lap, sw_lap_cb, LV_EVENT_SHORT_CLICKED, NULL);
    g_sw_lap_lbl = lv_label_create(lap);
    lv_label_set_text(g_sw_lap_lbl, TR("计次"));
    set_font(g_sw_lap_lbl, g_font_18 ? g_font_18 : g_font_14);
    lv_obj_center(g_sw_lap_lbl);

    lv_obj_t * reset = c_obj(g_content, 334, 336, 124, 56);
    light_surface(reset, LIGHT_SURFACE, 28);
    lv_obj_set_style_bg_color(reset, lv_color_hex(LIGHT_SELECTED), LV_STATE_PRESSED);
    lv_obj_add_flag(reset, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(reset, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_add_event_cb(reset, sw_reset_cb, LV_EVENT_SHORT_CLICKED, NULL);
    lv_obj_t * rl = lv_label_create(reset);
    lv_label_set_text(rl, TR("重置"));
    set_font(rl, g_font_18 ? g_font_18 : g_font_14);
    lv_obj_set_style_text_color(rl, lv_color_hex(LIGHT_INK), 0);
    lv_obj_center(rl);

    g_sw_laps = lv_obj_create(g_content);
    lv_obj_remove_style_all(g_sw_laps);
    lv_obj_set_pos(g_sw_laps, 0, 410);
    lv_obj_set_size(g_sw_laps, SHELF_W, 254);
    lv_obj_set_style_bg_opa(g_sw_laps, LV_OPA_TRANSP, 0);
    lv_obj_add_flag(g_sw_laps, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_scroll_dir(g_sw_laps, LV_DIR_VER);
    lv_obj_set_scrollbar_mode(g_sw_laps, LV_SCROLLBAR_MODE_OFF);

    sw_rebuild_laps();
    sw_refresh_ui();
}

/* ==================== Timer Tab ==================== */

static void tmr_ensure_init(void)
{
    if (g_tmr_inited) return;
    g_tmr_inited = true;
    g_tmr_total_ms = (uint64_t) g_tmr_presets_sec[g_tmr_preset_idx] * 1000ull;
    g_tmr_remain_ms = g_tmr_total_ms;
    g_tmr_running = false;
}

static uint64_t tmr_current_remain_ms(void)
{
    tmr_ensure_init();
    if (!g_tmr_running) return g_tmr_remain_ms;
    uint64_t now = mono_ms();
    if (now >= g_tmr_end_mono) return 0;
    return g_tmr_end_mono - now;
}

static void tmr_check_completion(void)
{
    if (!g_tmr_running) return;
    if (mono_ms() >= g_tmr_end_mono) {
        g_tmr_running = false;
        g_tmr_remain_ms = 0;
        shelf_notify_post("clock", "timer_done", TR("计时结束"), TR("倒计时已完成"), 1);
        shelf_ui_toast(TR("计时结束"), 3500);
    }
}

static void tmr_refresh_ui(void)
{
    tmr_ensure_init();
    tmr_check_completion();
    if (!g_tmr_time) return;

    uint64_t rem_ms = tmr_current_remain_ms();
    uint64_t rem_sec = (rem_ms + 999ull) / 1000ull;
    if (rem_ms == 0) rem_sec = 0;
    unsigned long long h = (unsigned long long) (rem_sec / 3600ull);
    unsigned long long m = (unsigned long long) ((rem_sec % 3600ull) / 60ull);
    unsigned long long s = (unsigned long long) (rem_sec % 60ull);

    char buf[32];
    if (h > 0) snprintf(buf, sizeof(buf), "%02llu:%02llu:%02llu", h, m, s);
    else snprintf(buf, sizeof(buf), "%02llu:%02llu", m, s);

    set_font(g_tmr_time, h > 0 ? (g_font_40 ? g_font_40 : g_font_30)
                               : (g_font_48 ? g_font_48 : (g_font_40 ? g_font_40 : g_font_30)));
    lv_label_set_text(g_tmr_time, buf);
    lv_obj_set_style_text_color(g_tmr_time,
        lv_color_hex(g_tmr_running ? LIGHT_PRIMARY : LIGHT_INK), 0);

    if (g_tmr_bar_fill) {
        int fw = 0;
        if (g_tmr_total_ms > 0) {
            fw = (int) ((rem_ms * 380ull) / g_tmr_total_ms);
            if (fw < 0) fw = 0;
            if (fw > 380) fw = 380;
        }
        lv_obj_set_width(g_tmr_bar_fill, fw);
    }

    if (g_tmr_start_btn && g_tmr_start_lbl) {
        light_surface(g_tmr_start_btn, g_tmr_running ? LIGHT_SELECTED : LIGHT_PRIMARY, 28);
        const char * lbl = g_tmr_running ? TR("暂停") :
                           (rem_ms > 0 && rem_ms < g_tmr_total_ms ? TR("继续") : TR("开始"));
        lv_label_set_text(g_tmr_start_lbl, lbl);
        lv_obj_set_style_text_color(g_tmr_start_lbl,
            g_tmr_running ? lv_color_hex(LIGHT_PRIMARY) : lv_color_white(), 0);
    }

    for (int i = 0; i < 6; i++) {
        if (!g_tmr_preset_btns[i] || !g_tmr_preset_lbls[i]) continue;
        bool sel = (i == g_tmr_preset_idx);
        light_surface(g_tmr_preset_btns[i], sel ? LIGHT_SELECTED : LIGHT_SURFACE, 20);
        lv_obj_set_style_text_color(g_tmr_preset_lbls[i],
            lv_color_hex(sel ? LIGHT_PRIMARY : LIGHT_INK), 0);
    }
}

static void tmr_custom_confirm_cb(lv_event_t * e)
{
    lv_event_stop_bubbling(e);
    int mins = g_sheet_r1 ? (int) lv_roller_get_selected(g_sheet_r1) : 5;
    int secs = g_sheet_r2 ? (int) lv_roller_get_selected(g_sheet_r2) : 0;
    int total = mins * 60 + secs;
    if (total <= 0) total = 60;
    g_tmr_running = false;
    g_tmr_total_ms = (uint64_t) total * 1000ull;
    g_tmr_remain_ms = g_tmr_total_ms;
    g_tmr_preset_idx = 5;
    sheet_close_animated();
    tmr_refresh_ui();
}

static void tmr_open_custom_sheet(void)
{
    lv_obj_t * card = sheet_open_base(368);
    if (!card) return;

    lv_obj_t * title = lv_label_create(card);
    lv_label_set_text(title, TR("自定义时长"));
    set_font(title, g_font_24 ? g_font_24 : g_font_18);
    lv_obj_set_style_text_color(title, lv_color_hex(LIGHT_INK), 0);
    lv_obj_set_pos(title, 24, 30);

    static char mins_opts[320];
    if (!mins_opts[0]) {
        char * p = mins_opts;
        for (int i = 0; i < 100; i++) {
            p += snprintf(p, (size_t) (mins_opts + sizeof(mins_opts) - p),
                          "%02d%s", i, i == 99 ? "" : "\n");
        }
    }

    int cur_s = (int) (g_tmr_total_ms / 1000ull);
    int def_m = cur_s / 60;
    int def_s = cur_s % 60;
    if (def_m > 99) def_m = 99;

    lv_obj_t * r1 = lv_roller_create(card);
    lv_obj_set_pos(r1, 62, 84);
    lv_obj_set_size(r1, 120, 176);
    lv_roller_set_options(r1, mins_opts, LV_ROLLER_MODE_NORMAL);
    lv_roller_set_visible_row_count(r1, 3);
    lv_roller_set_selected(r1, (uint32_t) def_m, LV_ANIM_OFF);
    style_flat_roller(r1);
    lv_obj_clear_flag(r1, LV_OBJ_FLAG_GESTURE_BUBBLE);
    g_sheet_r1 = r1;

    lv_obj_t * ml = lv_label_create(card);
    lv_label_set_text(ml, TR("分"));
    set_font(ml, g_font_18 ? g_font_18 : g_font_14);
    lv_obj_set_style_text_color(ml, lv_color_hex(LIGHT_MUTED), 0);
    lv_obj_set_pos(ml, 192, 160);

    lv_obj_t * r2 = lv_roller_create(card);
    lv_obj_set_pos(r2, 238, 84);
    lv_obj_set_size(r2, 120, 168);
    lv_roller_set_options(r2,
        "00\n01\n02\n03\n04\n05\n06\n07\n08\n09\n10\n11\n12\n13\n14\n"
        "15\n16\n17\n18\n19\n20\n21\n22\n23\n24\n25\n26\n27\n28\n29\n"
        "30\n31\n32\n33\n34\n35\n36\n37\n38\n39\n40\n41\n42\n43\n44\n"
        "45\n46\n47\n48\n49\n50\n51\n52\n53\n54\n55\n56\n57\n58\n59",
        LV_ROLLER_MODE_NORMAL);
    lv_roller_set_visible_row_count(r2, 3);
    lv_roller_set_selected(r2, (uint32_t) def_s, LV_ANIM_OFF);
    style_flat_roller(r2);
    lv_obj_clear_flag(r2, LV_OBJ_FLAG_GESTURE_BUBBLE);
    g_sheet_r2 = r2;

    lv_obj_t * sl = lv_label_create(card);
    lv_label_set_text(sl, TR("秒"));
    set_font(sl, g_font_18 ? g_font_18 : g_font_14);
    lv_obj_set_style_text_color(sl, lv_color_hex(LIGHT_MUTED), 0);
    lv_obj_set_pos(sl, 368, 160);

    lv_obj_t * cancel = c_obj(card, 20, 286, 198, 56);
    light_surface(cancel, LIGHT_SURFACE, 28);
    lv_obj_set_style_bg_color(cancel, lv_color_hex(LIGHT_SELECTED), LV_STATE_PRESSED);
    lv_obj_add_flag(cancel, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(cancel, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_add_event_cb(cancel, sheet_backdrop_cb, LV_EVENT_SHORT_CLICKED, NULL);
    lv_obj_t * cl = lv_label_create(cancel);
    lv_label_set_text(cl, TR("取消"));
    set_font(cl, g_font_18 ? g_font_18 : g_font_14);
    lv_obj_set_style_text_color(cl, lv_color_hex(LIGHT_INK), 0);
    lv_obj_center(cl);

    lv_obj_t * ok = c_obj(card, 234, 286, 198, 56);
    light_surface(ok, LIGHT_PRIMARY, 28);
    lv_obj_set_style_opa(ok, 210, LV_STATE_PRESSED);
    lv_obj_add_flag(ok, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(ok, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_add_event_cb(ok, tmr_custom_confirm_cb, LV_EVENT_SHORT_CLICKED, NULL);
    lv_obj_t * ol = lv_label_create(ok);
    lv_label_set_text(ol, TR("确定"));
    set_font(ol, g_font_18 ? g_font_18 : g_font_14);
    lv_obj_set_style_text_color(ol, lv_color_white(), 0);
    lv_obj_center(ol);
}

static void tmr_preset_cb(lv_event_t * e)
{
    int idx = (int) (intptr_t) lv_event_get_user_data(e);
    if (idx == 5) {
        tmr_open_custom_sheet();
        return;
    }
    if (idx < 0 || idx >= 5) return;
    g_tmr_running = false;
    g_tmr_preset_idx = idx;
    g_tmr_total_ms = (uint64_t) g_tmr_presets_sec[idx] * 1000ull;
    g_tmr_remain_ms = g_tmr_total_ms;
    tmr_refresh_ui();
}

static void tmr_toggle_cb(lv_event_t * e)
{
    (void) e;
    tmr_ensure_init();
    if (g_tmr_running) {
        g_tmr_remain_ms = tmr_current_remain_ms();
        g_tmr_running = false;
    } else {
        if (g_tmr_remain_ms == 0) g_tmr_remain_ms = g_tmr_total_ms;
        if (g_tmr_remain_ms == 0) return;
        g_tmr_end_mono = mono_ms() + g_tmr_remain_ms;
        g_tmr_running = true;
    }
    tmr_refresh_ui();
}

static void tmr_reset_cb(lv_event_t * e)
{
    (void) e;
    tmr_ensure_init();
    g_tmr_running = false;
    g_tmr_remain_ms = g_tmr_total_ms;
    tmr_refresh_ui();
}

static void build_timer_tab(void)
{
    tmr_ensure_init();
    light_title(g_content, "计时器", 77);

    lv_obj_t * hero = c_obj(g_content, 22, 176, 436, 162);
    light_surface(hero, LIGHT_SURFACE, 28);

    g_tmr_time = lv_label_create(hero);
    lv_label_set_text(g_tmr_time, "05:00");
    set_font(g_tmr_time, g_font_48 ? g_font_48 : (g_font_40 ? g_font_40 : g_font_30));
    lv_obj_set_style_text_color(g_tmr_time, lv_color_hex(LIGHT_INK), 0);
    lv_obj_set_style_text_align(g_tmr_time, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_pos(g_tmr_time, 12, 36);
    lv_obj_set_width(g_tmr_time, 412);

    lv_obj_t * track = c_obj(hero, 28, 124, 380, 8);
    light_surface(track, LIGHT_FIELD, 4);
    g_tmr_bar_fill = c_obj(track, 0, 0, 380, 8);
    light_surface(g_tmr_bar_fill, LIGHT_PRIMARY, 4);

    lv_obj_t * ph = lv_label_create(g_content);
    lv_label_set_text(ph, TR("快捷预设"));
    set_font(ph, g_font_14);
    lv_obj_set_style_text_color(ph, lv_color_hex(LIGHT_MUTED), 0);
    lv_obj_set_pos(ph, 28, 356);

    for (int i = 0; i < 6; i++) {
        int col_i = i % 3;
        int row_i = i / 3;
        lv_obj_t * chip = c_obj(g_content, 22 + col_i * 149, 386 + row_i * 58, 138, 48);
        light_surface(chip, LIGHT_SURFACE, 20);
        lv_obj_set_style_bg_color(chip, lv_color_hex(LIGHT_SELECTED), LV_STATE_PRESSED);
        lv_obj_add_flag(chip, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_clear_flag(chip, LV_OBJ_FLAG_GESTURE_BUBBLE);
        lv_obj_add_event_cb(chip, tmr_preset_cb, LV_EVENT_SHORT_CLICKED, (void *) (intptr_t) i);

        char txt[32];
        if (i < 5) snprintf(txt, sizeof(txt), TR("%d 分钟"), g_tmr_presets_sec[i] / 60);
        else snprintf(txt, sizeof(txt), "%s", TR("自定义"));

        lv_obj_t * lbl = lv_label_create(chip);
        lv_label_set_text(lbl, txt);
        set_font(lbl, g_font_14);
        lv_obj_center(lbl);
        g_tmr_preset_btns[i] = chip;
        g_tmr_preset_lbls[i] = lbl;
    }

    g_tmr_start_btn = c_obj(g_content, 22, 522, 266, 56);
    light_surface(g_tmr_start_btn, LIGHT_PRIMARY, 28);
    lv_obj_set_style_opa(g_tmr_start_btn, 210, LV_STATE_PRESSED);
    lv_obj_add_flag(g_tmr_start_btn, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(g_tmr_start_btn, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_add_event_cb(g_tmr_start_btn, tmr_toggle_cb, LV_EVENT_SHORT_CLICKED, NULL);
    g_tmr_start_lbl = lv_label_create(g_tmr_start_btn);
    set_font(g_tmr_start_lbl, g_font_18 ? g_font_18 : g_font_14);
    lv_obj_center(g_tmr_start_lbl);

    lv_obj_t * reset = c_obj(g_content, 300, 522, 158, 56);
    light_surface(reset, LIGHT_SURFACE, 28);
    lv_obj_set_style_bg_color(reset, lv_color_hex(LIGHT_SELECTED), LV_STATE_PRESSED);
    lv_obj_add_flag(reset, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(reset, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_add_event_cb(reset, tmr_reset_cb, LV_EVENT_SHORT_CLICKED, NULL);
    lv_obj_t * rl = lv_label_create(reset);
    lv_label_set_text(rl, TR("重置"));
    set_font(rl, g_font_18 ? g_font_18 : g_font_14);
    lv_obj_set_style_text_color(rl, lv_color_hex(LIGHT_INK), 0);
    lv_obj_center(rl);

    tmr_refresh_ui();
}

/* ==================== Navigation Bar & Lifecycle ==================== */

static void update_nav_styles(void)
{
    for (int i = 0; i < CLOCK_TAB_COUNT; i++) {
        bool sel = (i == g_tab);
        if (g_nav_pills[i]) {
            lv_obj_set_style_bg_color(g_nav_pills[i], lv_color_hex(LIGHT_SELECTED), 0);
            lv_obj_set_style_bg_opa(g_nav_pills[i], sel ? LV_OPA_COVER : LV_OPA_TRANSP, 0);
        }
        if (g_nav_icons[i]) {
            lv_obj_set_style_image_recolor(g_nav_icons[i],
                lv_color_hex(sel ? LIGHT_PRIMARY : LIGHT_MUTED), 0);
            lv_obj_set_style_image_recolor_opa(g_nav_icons[i], LV_OPA_COVER, 0);
        }
        if (g_nav_labels[i]) {
            lv_obj_set_style_text_color(g_nav_labels[i],
                lv_color_hex(sel ? LIGHT_INK : LIGHT_MUTED), 0);
        }
    }
}

static void clear_tab_ptrs(void)
{
    g_hm_label = NULL;
    g_sec_label = NULL;
    g_date_label = NULL;
    g_rtc_label = NULL;
    g_sw_time = NULL;
    g_sw_start_btn = NULL;
    g_sw_start_lbl = NULL;
    g_sw_lap_lbl = NULL;
    g_sw_laps = NULL;
    g_tmr_time = NULL;
    g_tmr_bar_fill = NULL;
    g_tmr_start_btn = NULL;
    g_tmr_start_lbl = NULL;
    for (int i = 0; i < 6; i++) {
        g_tmr_preset_btns[i] = NULL;
        g_tmr_preset_lbls[i] = NULL;
    }
}

static void show_tab(int tab, bool animate)
{
    if (tab < 0 || tab >= CLOCK_TAB_COUNT || !g_content) return;
    int prev = g_tab;
    sheet_destroy_now();
    if (animate && prev != tab) {
        shelf_tab_transition_prepare(&g_trans, g_content);
    } else {
        shelf_tab_transition_cancel(&g_trans, g_content);
    }

    g_tab = tab;
    lv_obj_clean(g_content);
    clear_tab_ptrs();
    update_nav_styles();

    if (tab == 0) build_clock_tab();
    else if (tab == 1) build_alarm_tab();
    else if (tab == 2) build_stopwatch_tab();
    else build_timer_tab();

    if (animate && prev != tab) {
        shelf_tab_transition_enter(&g_trans, g_content, tab > prev ? 1 : -1);
    }
    if (g_nav_bar) lv_obj_move_foreground(g_nav_bar);
}

static void tab_cb(lv_event_t * e)
{
    int idx = (int) (intptr_t) lv_event_get_user_data(e);
    if (idx == g_tab) return;
    show_tab(idx, true);
}

static void build_bottom_bar(lv_obj_t * parent)
{
    static const char * const names[CLOCK_TAB_COUNT] = { "时钟", "闹钟", "秒表", "计时器" };
    static const char * const icons[CLOCK_TAB_COUNT] = { "explore", "notifications", "play_arrow", "refresh" };

    g_nav_bar = c_obj(parent, 8, 676, 464, 80);
    light_surface(g_nav_bar, LIGHT_SURFACE, 40);

    for (int i = 0; i < CLOCK_TAB_COUNT; i++) {
        lv_obj_t * item = c_obj(g_nav_bar, 8 + i * 112, 0, 112, 80);
        lv_obj_add_flag(item, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_clear_flag(item, LV_OBJ_FLAG_GESTURE_BUBBLE);
        lv_obj_add_event_cb(item, tab_cb, LV_EVENT_SHORT_CLICKED, (void *) (intptr_t) i);

        lv_obj_t * pill = c_obj(item, 24, 12, 64, 32);
        lv_obj_clear_flag(pill, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_set_style_radius(pill, 16, 0);
        g_nav_pills[i] = pill;

        lv_obj_t * ic = shelf_icon_create(pill, icons[i], 20, 4, 24);
        lv_obj_clear_flag(ic, LV_OBJ_FLAG_CLICKABLE);
        g_nav_icons[i] = ic;

        lv_obj_t * lb = lv_label_create(item);
        lv_label_set_text(lb, TR(names[i]));
        set_font(lb, g_font_12);
        lv_obj_set_style_text_align(lb, LV_TEXT_ALIGN_CENTER, 0);
        lv_obj_set_pos(lb, 4, 50);
        lv_obj_set_width(lb, 104);
        lv_label_set_long_mode(lb, LV_LABEL_LONG_MODE_DOTS);
        g_nav_labels[i] = lb;
    }
    update_nav_styles();
}

static void timer_cb(lv_timer_t * timer)
{
    (void) timer;
    tmr_check_completion();
    if (g_sheet_bg) return;
    if (g_tab == 0) refresh_clock_tab();
    else if (g_tab == 2 && g_sw_running) sw_refresh_ui();
    else if (g_tab == 3 && g_tmr_time) tmr_refresh_ui();
}

static void app_create(lv_obj_t * parent, const shelf_app_t * app)
{
    (void) app;
    g_parent = parent;
    g_sheet_bg = NULL;
    g_sheet_card = NULL;
    g_sheet_r1 = NULL;
    g_sheet_r2 = NULL;
    g_sheet_closing = false;
    g_sheet_del_idx = -1;
    memset(&g_trans, 0, sizeof(g_trans));
    clear_tab_ptrs();
    shelf_clock_init();
    tmr_ensure_init();

    light_page(parent);

    g_content = c_obj(parent, 0, 0, SHELF_W, SHELF_H);
    lv_obj_set_style_bg_opa(g_content, LV_OPA_TRANSP, 0);
    build_bottom_bar(parent);

    show_tab(g_tab, false);
    g_timer = lv_timer_create(timer_cb, 50, NULL);
}

static void app_tick(void)
{
    tmr_check_completion();
}

static void app_destroy(void)
{
    sheet_destroy_now();
    shelf_tab_transition_cancel(&g_trans, g_content);
    if (g_timer) {
        lv_timer_delete(g_timer);
        g_timer = NULL;
    }
    g_parent = NULL;
    g_content = NULL;
    g_nav_bar = NULL;
    for (int i = 0; i < CLOCK_TAB_COUNT; i++) {
        g_nav_pills[i] = NULL;
        g_nav_icons[i] = NULL;
        g_nav_labels[i] = NULL;
    }
    clear_tab_ptrs();
}

static const shelf_app_ops_t g_clock_ops = {
    .id = "clock",
    .create = app_create,
    .tick = app_tick,
    .destroy = app_destroy,
};
SHELF_APP_REGISTER(g_clock_ops);
