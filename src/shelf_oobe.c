#define _GNU_SOURCE
#include "shelf_oobe.h"
#include "shelf.h"
#include "shelf_audio.h"
#include "shelf_boot_splash_art.h"
#include "shelf_i18n.h"
#include "shelf_icon.h"
#include "shelf_ime.h"
#include "shelf_notify_ui.h"
#include "shelf_timezone.h"
#include "shelf_ui_config.h"
#include "shelf_wifi.h"

#include <dirent.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

/* Step 0 = Seamless Splash -> Welcome Curtain; Steps 1..5 = Guided Setup */
#define OOBE_STEP_WELCOME 0
#define OOBE_STEP_LANG    1
#define OOBE_STEP_WIFI    2
#define OOBE_STEP_TZ      3
#define OOBE_STEP_THEME   4
#define OOBE_STEP_SCAN    5
#define OOBE_TOTAL_STEPS  6
#define OOBE_DOT_STEPS    5
#define OOBE_MAX_PACKS    12

typedef struct {
    char id[48];
    char name[64];
} oobe_pack_t;

static lv_obj_t * g_root;
static lv_obj_t * g_dots_wrap;
static lv_obj_t * g_dot[OOBE_DOT_STEPS];
static lv_obj_t * g_body;
static lv_obj_t * g_nav_bar;
static lv_obj_t * g_btn_back;
static lv_obj_t * g_btn_back_lbl;
static lv_obj_t * g_btn_next;
static lv_obj_t * g_btn_next_lbl;
static lv_obj_t * g_pwd_overlay;
static lv_obj_t * g_pwd_ta;
static char g_pwd_ssid[33];

/* Step 0 Welcome (Boot Splash seamless morph) widgets */
static lv_obj_t * g_w_bars[3];
static lv_obj_t * g_w_logo;
static lv_image_dsc_t g_w_logo_dsc;
static lv_obj_t * g_w_greet;
static lv_obj_t * g_w_halo;
static lv_obj_t * g_w_go_btn;
static lv_timer_t * g_w_anim_timer;
static int g_w_stage;
static int g_w_greet_idx;
static uint32_t g_w_greet_tick;

/* Step 2 Wi-Fi live widgets */
static lv_obj_t * g_wifi_list;
static lv_obj_t * g_wifi_status;
static lv_obj_t * g_wifi_sw_track;
static lv_obj_t * g_wifi_sw_knob;
static uint32_t g_wifi_seq;

/* Step 3 Timezone live widgets */
static lv_obj_t * g_tz_clock_lbl;
static lv_obj_t * g_tz_ntp_track;
static lv_obj_t * g_tz_ntp_knob;

/* Step 5 Library ready / scan gate widgets */
static lv_obj_t * g_scan_badge;
static lv_obj_t * g_scan_icon;
static lv_obj_t * g_scan_check;
static lv_obj_t * g_scan_title;
static lv_obj_t * g_scan_sub;
static lv_obj_t * g_scan_card;
static lv_obj_t * g_scan_bar;
static lv_obj_t * g_scan_count;
static int g_scan_pulse;
static uint32_t g_step5_enter_tick;
static bool g_step5_can_finish;
static bool g_step5_celebrated;

static int g_step;
static bool g_closing;
static lv_timer_t * g_timer;
static oobe_pack_t g_packs[OOBE_MAX_PACKS];
static int g_pack_count;

typedef struct {
    uint32_t bg;
    uint32_t surface;
    uint32_t card;
    uint32_t ink;
    uint32_t muted;
    uint32_t primary;
    uint32_t on_primary;
    uint32_t pill;
    uint32_t border;
    uint32_t success_bg;
    uint32_t success_fg;
    uint32_t disabled_bg;
    uint32_t disabled_fg;
} oobe_pal_t;

static oobe_pal_t oobe_palette(void)
{
    if (shelf_ui_dark_mode()) {
        return (oobe_pal_t) {
            .bg = 0x121017,
            .surface = 0x1E1B26,
            .card = 0x262230,
            .ink = 0xEAE6F2,
            .muted = 0xA8A1B8,
            .primary = 0xD0BCFF,
            .on_primary = 0x21005D,
            .pill = 0x32284B,
            .border = 0x453F54,
            .success_bg = 0x1B3B2E,
            .success_fg = 0x7EE6B5,
            .disabled_bg = 0x2A2733,
            .disabled_fg = 0x7A748A,
        };
    }
    return (oobe_pal_t) {
        .bg = 0xF8F5FC,
        .surface = 0xEFEAF6,
        .card = 0xFFFFFF,
        .ink = 0x1C1B1F,
        .muted = 0x625D6E,
        .primary = 0x6750A4,
        .on_primary = 0xFFFFFF,
        .pill = 0xE8DEF8,
        .border = 0xD4CCE0,
        .success_bg = 0xD9F4E6,
        .success_fg = 0x1A7F4B,
        .disabled_bg = 0xE5DFEC,
        .disabled_fg = 0x918B9C,
    };
}

static void anim_y_cb(void * var, int32_t v) { lv_obj_set_y((lv_obj_t *) var, v); }
static void anim_h_cb(void * var, int32_t v) { lv_obj_set_height((lv_obj_t *) var, v); }
static void anim_w_cb(void * var, int32_t v) { lv_obj_set_width((lv_obj_t *) var, v); }
static void anim_tx_cb(void * var, int32_t v) { lv_obj_set_style_translate_x((lv_obj_t *) var, v, 0); }
static void anim_ty_cb(void * var, int32_t v) { lv_obj_set_style_translate_y((lv_obj_t *) var, v, 0); }
static void anim_opa_cb(void * var, int32_t v) { lv_obj_set_style_opa((lv_obj_t *) var, (lv_opa_t) v, 0); }

static void oobe_marker_path(char * out, size_t cap)
{
    shelf_path(out, cap, "/data/oobe_done");
}

bool shelf_oobe_needed(void)
{
    char p[640];
    oobe_marker_path(p, sizeof(p));
    return access(p, F_OK) != 0;
}

void shelf_oobe_mark_done(void)
{
    char dir[640], p[640], tmp[656];
    shelf_path(dir, sizeof(dir), "/data");
    mkdir(dir, 0755);
    oobe_marker_path(p, sizeof(p));
    snprintf(tmp, sizeof(tmp), "%s.tmp", p);
    FILE * f = fopen(tmp, "w");
    if (!f) return;
    fprintf(f, "1\n");
    fflush(f);
    int fd = fileno(f);
    if (fd >= 0) (void) fsync(fd);
    fclose(f);
    if (rename(tmp, p) != 0) unlink(tmp);
}

void shelf_oobe_reset(void)
{
    char p[640];
    oobe_marker_path(p, sizeof(p));
    unlink(p);
}

bool shelf_oobe_is_active(void)
{
    return g_root != NULL;
}

static lv_obj_t * oobe_obj(lv_obj_t * parent, int x, int y, int w, int h)
{
    lv_obj_t * o = lv_obj_create(parent);
    lv_obj_remove_style_all(o);
    lv_obj_set_pos(o, x, y);
    lv_obj_set_size(o, w, h);
    lv_obj_clear_flag(o, LV_OBJ_FLAG_SCROLLABLE);
    return o;
}

static void oobe_set_switch(lv_obj_t * track, lv_obj_t * knob, bool on)
{
    if (!track || !knob) return;
    oobe_pal_t pal = oobe_palette();
    lv_obj_set_style_bg_color(track, lv_color_hex(on ? pal.primary : pal.disabled_bg), 0);
    lv_obj_set_style_border_width(track, on ? 0 : 1, 0);
    lv_obj_set_style_border_color(track, lv_color_hex(pal.border), 0);
    lv_obj_set_style_bg_color(knob, lv_color_hex(on ? pal.on_primary : pal.muted), 0);
    lv_obj_set_size(knob, on ? 22 : 18, on ? 22 : 18);
    lv_obj_set_style_radius(knob, on ? 11 : 9, 0);
    lv_obj_set_pos(knob, on ? 25 : 5, on ? 4 : 6);
}

static void oobe_make_switch(lv_obj_t * parent, int x, int y,
                             lv_obj_t ** out_track, lv_obj_t ** out_knob, bool on)
{
    lv_obj_t * t = oobe_obj(parent, x, y, 52, 30);
    lv_obj_set_style_radius(t, 15, 0);
    lv_obj_set_style_bg_opa(t, LV_OPA_COVER, 0);
    lv_obj_clear_flag(t, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_t * k = oobe_obj(t, 5, 6, 18, 18);
    lv_obj_set_style_bg_opa(k, LV_OPA_COVER, 0);
    lv_obj_clear_flag(k, LV_OBJ_FLAG_CLICKABLE);
    oobe_set_switch(t, k, on);
    if (out_track) *out_track = t;
    if (out_knob) *out_knob = k;
}

static void oobe_read_pack_name(const char * dir, const char * id, char * out, size_t cap)
{
    snprintf(out, cap, "%s", id);
    char pj[760];
    snprintf(pj, sizeof(pj), "%s/pack.json", dir);
    FILE * f = fopen(pj, "r");
    if (!f) return;
    char buf[512];
    size_t nr = fread(buf, 1, sizeof(buf) - 1, f);
    buf[nr] = '\0';
    fclose(f);
    char * nm = strstr(buf, "\"name\"");
    if (!nm) return;
    char * q1 = strchr(nm + 6, '"');
    if (!q1) return;
    char * q2 = strchr(q1 + 1, '"');
    if (q2 && q2 > q1 + 1) {
        size_t len = (size_t) (q2 - q1 - 1);
        if (len >= cap) len = cap - 1;
        memcpy(out, q1 + 1, len);
        out[len] = '\0';
    }
}

static void oobe_scan_icon_packs(void)
{
    g_pack_count = 0;
    char dir[640];
    shelf_path(dir, sizeof(dir), "/icon_packs");
    DIR * d = opendir(dir);
    if (!d) {
        snprintf(g_packs[0].id, sizeof(g_packs[0].id), "m3_tonal");
        snprintf(g_packs[0].name, sizeof(g_packs[0].name), "Material 3 柔和");
        g_pack_count = 1;
        return;
    }
    struct dirent * ent;
    while ((ent = readdir(d)) != NULL && g_pack_count < OOBE_MAX_PACKS) {
        if (ent->d_name[0] == '.') continue;
        char full[720];
        if (snprintf(full, sizeof(full), "%s/%s", dir, ent->d_name) >= (int) sizeof(full))
            continue;
        struct stat st;
        if (stat(full, &st) != 0 || !S_ISDIR(st.st_mode)) continue;
        oobe_pack_t * pk = &g_packs[g_pack_count++];
        snprintf(pk->id, sizeof(pk->id), "%s", ent->d_name);
        oobe_read_pack_name(full, pk->id, pk->name, sizeof(pk->name));
    }
    closedir(d);

    for (int i = 1; i < g_pack_count; i++) {
        if (strcmp(g_packs[i].id, "m3_tonal") == 0) {
            oobe_pack_t tmp = g_packs[i];
            memmove(&g_packs[1], &g_packs[0], (size_t) i * sizeof(oobe_pack_t));
            g_packs[0] = tmp;
            break;
        }
    }
    if (g_pack_count == 0) {
        snprintf(g_packs[0].id, sizeof(g_packs[0].id), "m3_tonal");
        snprintf(g_packs[0].name, sizeof(g_packs[0].name), "Material 3 柔和");
        g_pack_count = 1;
    }
}

static void oobe_render_step(int step, int dir);
static void oobe_rebuild_shell(void);

static void oobe_stop_welcome_timer(void)
{
    if (g_w_anim_timer) {
        lv_timer_delete(g_w_anim_timer);
        g_w_anim_timer = NULL;
    }
}

static void oobe_finish_destroy_cb(lv_anim_t * a)
{
    (void) a;
    oobe_stop_welcome_timer();
    if (g_timer) {
        lv_timer_delete(g_timer);
        g_timer = NULL;
    }
    if (g_root) {
        lv_obj_delete(g_root);
        g_root = NULL;
    }
    g_dots_wrap = g_body = g_nav_bar = NULL;
    g_btn_back = g_btn_back_lbl = g_btn_next = g_btn_next_lbl = NULL;
    g_pwd_overlay = g_pwd_ta = NULL;
    g_w_bars[0] = g_w_bars[1] = g_w_bars[2] = NULL;
    g_w_logo = g_w_greet = g_w_halo = g_w_go_btn = NULL;
    g_wifi_list = g_wifi_status = g_wifi_sw_track = g_wifi_sw_knob = NULL;
    g_tz_clock_lbl = g_tz_ntp_track = g_tz_ntp_knob = NULL;
    g_scan_badge = g_scan_icon = g_scan_check = g_scan_title = g_scan_sub = NULL;
    g_scan_card = g_scan_bar = g_scan_count = NULL;
    g_closing = false;

    shelf_notify_ui_set_chrome_visible(true);
    shelf_log("oobe: setup completed");
}

static void oobe_close_finish(void)
{
    if (g_closing) return;
    g_closing = true;
    shelf_oobe_mark_done();
    shelf_ime_hide();
    oobe_stop_welcome_timer();

    /* Refresh desktop behind OOBE before fading out so reveal is 100% seamless. */
    shelf_ui_apply_theme();
    shelf_ui_apply_language();
    shelf_ui_refresh_icons();
    shelf_ui_refresh_app_labels();
    shelf_ui_refresh_wallpaper();

    if (g_root) {
        lv_anim_t a;
        lv_anim_init(&a);
        lv_anim_set_var(&a, g_root);
        lv_anim_set_values(&a, LV_OPA_COVER, 0);
        lv_anim_set_duration(&a, 240);
        lv_anim_set_path_cb(&a, lv_anim_path_ease_out);
        lv_anim_set_exec_cb(&a, anim_opa_cb);
        lv_anim_set_completed_cb(&a, oobe_finish_destroy_cb);
        lv_anim_start(&a);
    } else {
        oobe_finish_destroy_cb(NULL);
    }
}

static void oobe_pwd_close(void)
{
    shelf_ime_hide();
    if (g_pwd_overlay) {
        lv_obj_delete(g_pwd_overlay);
        g_pwd_overlay = NULL;
        g_pwd_ta = NULL;
    }
}

static void oobe_pwd_cancel_cb(lv_event_t * e)
{
    lv_event_stop_bubbling(e);
    oobe_pwd_close();
}

static void oobe_pwd_connect_cb(lv_event_t * e)
{
    lv_event_stop_bubbling(e);
    if (!g_pwd_ta || !g_pwd_ssid[0]) return;
    const char * pwd = lv_textarea_get_text(g_pwd_ta);
    shelf_wifi_connect(g_pwd_ssid, pwd ? pwd : "");
    oobe_pwd_close();
}

static void oobe_open_pwd_dialog(const char * ssid)
{
    if (!g_root || !ssid || !ssid[0]) return;
    oobe_pwd_close();
    snprintf(g_pwd_ssid, sizeof(g_pwd_ssid), "%s", ssid);
    oobe_pal_t pal = oobe_palette();

    g_pwd_overlay = oobe_obj(g_root, 0, 0, SHELF_W, SHELF_H);
    lv_obj_add_flag(g_pwd_overlay, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_bg_color(g_pwd_overlay, lv_color_black(), 0);
    lv_obj_set_style_bg_opa(g_pwd_overlay, 150, 0);
    lv_obj_add_event_cb(g_pwd_overlay, oobe_pwd_cancel_cb, LV_EVENT_SHORT_CLICKED, NULL);

    lv_obj_t * dlg = oobe_obj(g_pwd_overlay, 24, 124, SHELF_W - 48, 256);
    lv_obj_add_flag(dlg, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(dlg, LV_OBJ_FLAG_EVENT_BUBBLE);
    lv_obj_set_style_bg_color(dlg, lv_color_hex(pal.card), 0);
    lv_obj_set_style_bg_opa(dlg, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(dlg, 28, 0);

    lv_obj_t * tl = lv_label_create(dlg);
    lv_label_set_text(tl, ssid);
    lv_obj_set_style_text_font(tl, g_font_24 ? g_font_24 : g_font_18, 0);
    lv_obj_set_style_text_color(tl, lv_color_hex(pal.ink), 0);
    lv_label_set_long_mode(tl, LV_LABEL_LONG_MODE_DOTS);
    lv_obj_set_pos(tl, 24, 24);
    lv_obj_set_width(tl, SHELF_W - 96);

    lv_obj_t * sub = lv_label_create(dlg);
    lv_label_set_text(sub, TR("输入 Wi-Fi 密码"));
    lv_obj_set_style_text_font(sub, g_font_14, 0);
    lv_obj_set_style_text_color(sub, lv_color_hex(pal.muted), 0);
    lv_obj_set_pos(sub, 24, 58);

    g_pwd_ta = lv_textarea_create(dlg);
    lv_textarea_set_one_line(g_pwd_ta, true);
    lv_textarea_set_password_mode(g_pwd_ta, false);
    lv_textarea_set_placeholder_text(g_pwd_ta, TR("密码"));
    lv_obj_set_pos(g_pwd_ta, 24, 92);
    lv_obj_set_size(g_pwd_ta, SHELF_W - 96, 54);
    lv_obj_set_style_bg_color(g_pwd_ta, lv_color_hex(pal.surface), 0);
    lv_obj_set_style_bg_opa(g_pwd_ta, LV_OPA_COVER, 0);
    lv_obj_set_style_text_color(g_pwd_ta, lv_color_hex(pal.ink), 0);
    lv_obj_set_style_text_font(g_pwd_ta, g_font_18 ? g_font_18 : g_font_14, 0);
    lv_obj_set_style_radius(g_pwd_ta, 16, 0);
    lv_obj_set_style_border_width(g_pwd_ta, 1, 0);
    lv_obj_set_style_border_color(g_pwd_ta, lv_color_hex(pal.primary), 0);
    lv_obj_set_style_pad_hor(g_pwd_ta, 14, 0);
    lv_obj_set_style_pad_ver(g_pwd_ta, 12, 0);
    shelf_ime_attach(g_pwd_ta);

    lv_obj_t * cancel = oobe_obj(dlg, 24, 178, 180, 48);
    lv_obj_add_flag(cancel, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_bg_color(cancel, lv_color_hex(pal.surface), 0);
    lv_obj_set_style_bg_opa(cancel, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(cancel, 24, 0);
    lv_obj_add_event_cb(cancel, oobe_pwd_cancel_cb, LV_EVENT_SHORT_CLICKED, NULL);
    lv_obj_t * cl = lv_label_create(cancel);
    lv_label_set_text(cl, TR("取消"));
    lv_obj_set_style_text_font(cl, g_font_18 ? g_font_18 : g_font_14, 0);
    lv_obj_set_style_text_color(cl, lv_color_hex(pal.ink), 0);
    lv_obj_center(cl);

    lv_obj_t * ok = oobe_obj(dlg, SHELF_W - 48 - 204, 178, 180, 48);
    lv_obj_add_flag(ok, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_bg_color(ok, lv_color_hex(pal.primary), 0);
    lv_obj_set_style_bg_opa(ok, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(ok, 24, 0);
    lv_obj_add_event_cb(ok, oobe_pwd_connect_cb, LV_EVENT_SHORT_CLICKED, NULL);
    lv_obj_t * ol = lv_label_create(ok);
    lv_label_set_text(ol, TR("连接"));
    lv_obj_set_style_text_font(ol, g_font_18 ? g_font_18 : g_font_14, 0);
    lv_obj_set_style_text_color(ol, lv_color_hex(pal.on_primary), 0);
    lv_obj_center(ol);

    lv_anim_t a;
    lv_anim_init(&a);
    lv_anim_set_var(&a, dlg);
    lv_anim_set_values(&a, 24, 0);
    lv_anim_set_duration(&a, 200);
    lv_anim_set_path_cb(&a, lv_anim_path_ease_out);
    lv_anim_set_exec_cb(&a, anim_ty_cb);
    lv_anim_start(&a);

    shelf_ime_show(g_pwd_ta);
}

/* ---------------- Step 0: Seamless Boot Splash -> Welcome Morph ---------------- */

static const char * const k_greetings[] = {
    "Hello",
    "你好",
    "こんにちは",
    "안녕하세요",
    "Bonjour",
    "Hallo",
    "Привет",
};
#define GREET_COUNT ((int) (sizeof(k_greetings) / sizeof(k_greetings[0])))

static void w_bar_breath_cb(void * var, int32_t h)
{
    lv_obj_t * bar = (lv_obj_t *) var;
    if (!bar) return;
    lv_obj_set_height(bar, h);
    lv_obj_set_y(bar, 354 - h);
}

static void w_greet_swap_done_cb(lv_anim_t * a)
{
    (void) a;
    if (!g_w_greet || g_step != OOBE_STEP_WELCOME) return;
    g_w_greet_idx = (g_w_greet_idx + 1) % GREET_COUNT;
    lv_label_set_text(g_w_greet, k_greetings[g_w_greet_idx]);

    lv_anim_t ao;
    lv_anim_init(&ao);
    lv_anim_set_var(&ao, g_w_greet);
    lv_anim_set_values(&ao, 0, LV_OPA_COVER);
    lv_anim_set_duration(&ao, 360);
    lv_anim_set_path_cb(&ao, lv_anim_path_ease_out);
    lv_anim_set_exec_cb(&ao, anim_opa_cb);
    lv_anim_start(&ao);

    lv_anim_t ay;
    lv_anim_init(&ay);
    lv_anim_set_var(&ay, g_w_greet);
    lv_anim_set_values(&ay, 14, 0);
    lv_anim_set_duration(&ay, 380);
    lv_anim_set_path_cb(&ay, lv_anim_path_ease_out);
    lv_anim_set_exec_cb(&ay, anim_ty_cb);
    lv_anim_start(&ay);
}

static void w_go_click_cb(lv_event_t * e)
{
    lv_event_stop_bubbling(e);
    oobe_stop_welcome_timer();
    oobe_render_step(OOBE_STEP_LANG, 1);
}

static void w_anim_timer_cb(lv_timer_t * t)
{
    if (!g_root || g_step != OOBE_STEP_WELCOME) {
        oobe_stop_welcome_timer();
        return;
    }
    g_w_stage++;
    if (g_w_stage == 1) {
        /* t = 320ms: gentle crest breath (identical to standard AriaOS Boot Splash) */
        if (g_w_bars[1]) {
            lv_anim_t ab;
            lv_anim_init(&ab);
            lv_anim_set_var(&ab, g_w_bars[1]);
            lv_anim_set_values(&ab, 34, 40);
            lv_anim_set_duration(&ab, 200);
            lv_anim_set_playback_duration(&ab, 200);
            lv_anim_set_path_cb(&ab, lv_anim_path_ease_in_out);
            lv_anim_set_exec_cb(&ab, w_bar_breath_cb);
            lv_anim_start(&ab);
        }
        lv_timer_set_period(t, 440);
    } else {
        /* t = 760ms: seamlessly glide emblem upward & reveal greetings + circular arrow */
        oobe_stop_welcome_timer();
        static const int bar_h[3] = { 20, 34, 24 };
        const int lift = 156;
        for (int i = 0; i < 3; i++) {
            if (!g_w_bars[i]) continue;
            lv_anim_t ay;
            lv_anim_init(&ay);
            lv_anim_set_var(&ay, g_w_bars[i]);
            lv_anim_set_values(&ay, 354 - bar_h[i], 354 - bar_h[i] - lift);
            lv_anim_set_duration(&ay, 520);
            lv_anim_set_path_cb(&ay, lv_anim_path_ease_out);
            lv_anim_set_exec_cb(&ay, anim_y_cb);
            lv_anim_start(&ay);
        }
        if (g_w_logo) {
            lv_anim_t aly;
            lv_anim_init(&aly);
            lv_anim_set_var(&aly, g_w_logo);
            lv_anim_set_values(&aly, 374, 374 - lift);
            lv_anim_set_duration(&aly, 520);
            lv_anim_set_path_cb(&aly, lv_anim_path_ease_out);
            lv_anim_set_exec_cb(&aly, anim_y_cb);
            lv_anim_start(&aly);
        }

        if (g_w_greet) {
            lv_anim_t go;
            lv_anim_init(&go);
            lv_anim_set_var(&go, g_w_greet);
            lv_anim_set_values(&go, 0, LV_OPA_COVER);
            lv_anim_set_delay(&go, 220);
            lv_anim_set_duration(&go, 420);
            lv_anim_set_path_cb(&go, lv_anim_path_ease_out);
            lv_anim_set_exec_cb(&go, anim_opa_cb);
            lv_anim_start(&go);

            lv_anim_t gy;
            lv_anim_init(&gy);
            lv_anim_set_var(&gy, g_w_greet);
            lv_anim_set_values(&gy, 22, 0);
            lv_anim_set_delay(&gy, 220);
            lv_anim_set_duration(&gy, 440);
            lv_anim_set_path_cb(&gy, lv_anim_path_ease_out);
            lv_anim_set_exec_cb(&gy, anim_ty_cb);
            lv_anim_start(&gy);
        }

        if (g_w_halo) {
            lv_anim_t ho;
            lv_anim_init(&ho);
            lv_anim_set_var(&ho, g_w_halo);
            lv_anim_set_values(&ho, 0, 44);
            lv_anim_set_delay(&ho, 360);
            lv_anim_set_duration(&ho, 420);
            lv_anim_set_path_cb(&ho, lv_anim_path_ease_out);
            lv_anim_set_exec_cb(&ho, anim_opa_cb);
            lv_anim_start(&ho);
        }
        if (g_w_go_btn) {
            lv_anim_t bo;
            lv_anim_init(&bo);
            lv_anim_set_var(&bo, g_w_go_btn);
            lv_anim_set_values(&bo, 0, LV_OPA_COVER);
            lv_anim_set_delay(&bo, 320);
            lv_anim_set_duration(&bo, 340);
            lv_anim_set_path_cb(&bo, lv_anim_path_ease_out);
            lv_anim_set_exec_cb(&bo, anim_opa_cb);
            lv_anim_start(&bo);

            lv_anim_t by;
            lv_anim_init(&by);
            lv_anim_set_var(&by, g_w_go_btn);
            lv_anim_set_values(&by, 32, 0);
            lv_anim_set_delay(&by, 320);
            lv_anim_set_duration(&by, 440);
            lv_anim_set_path_cb(&by, lv_anim_path_overshoot);
            lv_anim_set_exec_cb(&by, anim_ty_cb);
            lv_anim_start(&by);
        }
        g_w_greet_tick = lv_tick_get();
    }
}

static void oobe_build_step0_welcome(lv_obj_t * parent)
{
    oobe_stop_welcome_timer();
    g_w_stage = 0;
    g_w_greet_idx = 0;
    g_w_greet_tick = lv_tick_get() + 1200u;

    /* Pure black canvas matches U-Boot HIBY & standard AriaOS Boot Splash 1:1. */
    lv_obj_t * canvas = oobe_obj(parent, 0, 0, SHELF_W, SHELF_H);
    lv_obj_set_style_bg_color(canvas, lv_color_black(), 0);
    lv_obj_set_style_bg_opa(canvas, LV_OPA_COVER, 0);

    static const int bar_dx[3] = { -15, 0, 15 };
    static const int bar_h[3]  = { 20, 34, 24 };
    static const uint32_t bar_col[3] = { 0x92B4FFu, 0xF6A2BDu, 0x9AE0C6u };
    const int bar_base_y = 354;

    for (int i = 0; i < 3; i++) {
        lv_obj_t * b = oobe_obj(canvas, 240 + bar_dx[i] - 3, bar_base_y + 10, 7, 6);
        lv_obj_set_style_bg_color(b, lv_color_hex(bar_col[i]), 0);
        lv_obj_set_style_bg_opa(b, LV_OPA_COVER, 0);
        lv_obj_set_style_radius(b, 4, 0);
        lv_obj_set_style_opa(b, 0, 0);
        g_w_bars[i] = b;

        uint32_t dly = (uint32_t) (i * 55);
        lv_anim_t ay;
        lv_anim_init(&ay);
        lv_anim_set_var(&ay, b);
        lv_anim_set_values(&ay, bar_base_y + 10, bar_base_y - bar_h[i]);
        lv_anim_set_delay(&ay, dly);
        lv_anim_set_duration(&ay, 250);
        lv_anim_set_path_cb(&ay, lv_anim_path_overshoot);
        lv_anim_set_exec_cb(&ay, anim_y_cb);
        lv_anim_start(&ay);

        lv_anim_t ah;
        lv_anim_init(&ah);
        lv_anim_set_var(&ah, b);
        lv_anim_set_values(&ah, 6, bar_h[i]);
        lv_anim_set_delay(&ah, dly);
        lv_anim_set_duration(&ah, 250);
        lv_anim_set_path_cb(&ah, lv_anim_path_overshoot);
        lv_anim_set_exec_cb(&ah, anim_h_cb);
        lv_anim_start(&ah);

        lv_anim_t ao;
        lv_anim_init(&ao);
        lv_anim_set_var(&ao, b);
        lv_anim_set_values(&ao, 0, LV_OPA_COVER);
        lv_anim_set_delay(&ao, dly);
        lv_anim_set_duration(&ao, 160);
        lv_anim_set_path_cb(&ao, lv_anim_path_ease_out);
        lv_anim_set_exec_cb(&ao, anim_opa_cb);
        lv_anim_start(&ao);
    }

    memset(&g_w_logo_dsc, 0, sizeof(g_w_logo_dsc));
    g_w_logo_dsc.header.magic = LV_IMAGE_HEADER_MAGIC;
    g_w_logo_dsc.header.cf = LV_COLOR_FORMAT_RGB565;
    g_w_logo_dsc.header.w = ARIA_LOGO_W;
    g_w_logo_dsc.header.h = ARIA_LOGO_H;
    g_w_logo_dsc.header.stride = ARIA_LOGO_W * 2;
    g_w_logo_dsc.data_size = ARIA_LOGO_W * ARIA_LOGO_H * 2;
    g_w_logo_dsc.data = (const uint8_t *) k_aria_logo_rgb565;

    g_w_logo = lv_image_create(canvas);
    lv_obj_remove_style_all(g_w_logo);
    lv_image_set_src(g_w_logo, &g_w_logo_dsc);
    lv_image_set_inner_align(g_w_logo, LV_IMAGE_ALIGN_TOP_LEFT);
    lv_obj_set_size(g_w_logo, ARIA_LOGO_W, ARIA_LOGO_H);
    lv_obj_set_pos(g_w_logo, (SHELF_W - ARIA_LOGO_W) / 2, 392);
    lv_obj_set_style_opa(g_w_logo, 0, 0);
    lv_obj_clear_flag(g_w_logo, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);

    lv_anim_t aly;
    lv_anim_init(&aly);
    lv_anim_set_var(&aly, g_w_logo);
    lv_anim_set_values(&aly, 392, 374);
    lv_anim_set_delay(&aly, 30);
    lv_anim_set_duration(&aly, 280);
    lv_anim_set_path_cb(&aly, lv_anim_path_ease_out);
    lv_anim_set_exec_cb(&aly, anim_y_cb);
    lv_anim_start(&aly);

    lv_anim_t alo;
    lv_anim_init(&alo);
    lv_anim_set_var(&alo, g_w_logo);
    lv_anim_set_values(&alo, 0, LV_OPA_COVER);
    lv_anim_set_delay(&alo, 30);
    lv_anim_set_duration(&alo, 210);
    lv_anim_set_path_cb(&alo, lv_anim_path_ease_out);
    lv_anim_set_exec_cb(&alo, anim_opa_cb);
    lv_anim_start(&alo);

    /* Center cycling multi-language greeting (starts hidden, revealed on morph) */
    g_w_greet = lv_label_create(canvas);
    lv_label_set_text(g_w_greet, k_greetings[0]);
    lv_obj_set_style_text_font(g_w_greet, g_font_48 ? g_font_48 : (g_font_30 ? g_font_30 : g_font_24), 0);
    lv_obj_set_style_text_color(g_w_greet, lv_color_hex(0xF2EFFA), 0);
    lv_obj_set_style_text_align(g_w_greet, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_pos(g_w_greet, 24, 412);
    lv_obj_set_width(g_w_greet, SHELF_W - 48);
    lv_obj_set_style_opa(g_w_greet, 0, 0);

    /* Subtle circular halo behind the language-neutral next arrow button */
    g_w_halo = oobe_obj(canvas, (SHELF_W - 96) / 2, 608, 96, 96);
    lv_obj_set_style_bg_color(g_w_halo, lv_color_hex(0xD0BCFF), 0);
    lv_obj_set_style_bg_opa(g_w_halo, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(g_w_halo, 48, 0);
    lv_obj_set_style_opa(g_w_halo, 0, 0);
    lv_obj_clear_flag(g_w_halo, LV_OBJ_FLAG_CLICKABLE);

    /* Pure circular arrow button (no text -> completely language-neutral!) */
    g_w_go_btn = oobe_obj(canvas, (SHELF_W - 72) / 2, 620, 72, 72);
    lv_obj_add_flag(g_w_go_btn, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_bg_color(g_w_go_btn, lv_color_hex(0xD0BCFF), 0);
    lv_obj_set_style_bg_color(g_w_go_btn, lv_color_hex(0xE8DEF8), LV_PART_MAIN | LV_STATE_PRESSED);
    lv_obj_set_style_bg_opa(g_w_go_btn, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(g_w_go_btn, 36, 0);
    lv_obj_set_style_opa(g_w_go_btn, 0, 0);
    lv_obj_add_event_cb(g_w_go_btn, w_go_click_cb, LV_EVENT_SHORT_CLICKED, NULL);

    lv_obj_t * arr = shelf_icon_create(g_w_go_btn, "arrow_forward", 0, 0, 32);
    if (arr) {
        lv_obj_center(arr);
        lv_obj_set_style_image_recolor(arr, lv_color_hex(0x21005D), 0);
        lv_obj_set_style_image_recolor_opa(arr, LV_OPA_COVER, 0);
        lv_obj_clear_flag(arr, LV_OBJ_FLAG_CLICKABLE);
    }

    g_w_anim_timer = lv_timer_create(w_anim_timer_cb, 320, NULL);
}

/* ---------------- Step 1: Language ---------------- */

static void oobe_lang_cb(lv_event_t * e)
{
    int idx = (int) (intptr_t) lv_event_get_user_data(e);
    const shelf_lang_info_t * info = shelf_i18n_lang_info(idx);
    if (!info) return;
    shelf_i18n_set_lang(info->code);
    shelf_ui_apply_language();
    oobe_rebuild_shell();
}

static void oobe_build_step1_lang(lv_obj_t * parent)
{
    oobe_pal_t pal = oobe_palette();

    lv_obj_t * badge = oobe_obj(parent, 28, 12, 60, 60);
    lv_obj_set_style_bg_color(badge, lv_color_hex(pal.pill), 0);
    lv_obj_set_style_bg_opa(badge, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(badge, 30, 0);
    lv_obj_t * ic = shelf_icon_create(badge, "translate", 0, 0, 30);
    if (ic) {
        lv_obj_center(ic);
        lv_obj_set_style_image_recolor(ic, lv_color_hex(pal.primary), 0);
        lv_obj_set_style_image_recolor_opa(ic, LV_OPA_COVER, 0);
    }

    lv_obj_t * title = lv_label_create(parent);
    lv_label_set_text(title, TR("选择语言"));
    lv_obj_set_style_text_font(title, g_font_30 ? g_font_30 : g_font_24, 0);
    lv_obj_set_style_text_color(title, lv_color_hex(pal.ink), 0);
    lv_obj_set_pos(title, 28, 86);

    lv_obj_t * sub = lv_label_create(parent);
    lv_label_set_text(sub, TR("选择您的系统语言"));
    lv_obj_set_style_text_font(sub, g_font_14, 0);
    lv_obj_set_style_text_color(sub, lv_color_hex(pal.muted), 0);
    lv_obj_set_pos(sub, 28, 128);

    lv_obj_t * sc = oobe_obj(parent, 24, 164, SHELF_W - 48, 444);
    lv_obj_add_flag(sc, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_scroll_dir(sc, LV_DIR_VER);
    lv_obj_set_scrollbar_mode(sc, LV_SCROLLBAR_MODE_OFF);
    lv_obj_set_flex_flow(sc, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(sc, 8, 0);
    lv_obj_set_style_pad_bottom(sc, 16, 0);

    int cur = shelf_i18n_lang_index();
    int cnt = shelf_i18n_lang_count();
    for (int i = 0; i < cnt; i++) {
        const shelf_lang_info_t * info = shelf_i18n_lang_info(i);
        if (!info) continue;
        bool sel = (i == cur);
        lv_obj_t * row = lv_obj_create(sc);
        lv_obj_remove_style_all(row);
        lv_obj_set_size(row, SHELF_W - 48, 60);
        lv_obj_add_flag(row, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_clear_flag(row, LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_set_style_bg_color(row, lv_color_hex(sel ? pal.pill : pal.surface), 0);
        lv_obj_set_style_bg_opa(row, LV_OPA_COVER, 0);
        lv_obj_set_style_radius(row, 18, 0);
        lv_obj_add_event_cb(row, oobe_lang_cb, LV_EVENT_SHORT_CLICKED, (void *) (intptr_t) i);

        lv_obj_t * lbl = lv_label_create(row);
        lv_label_set_text(lbl, info->native_name);
        lv_obj_set_style_text_font(lbl, g_font_18 ? g_font_18 : g_font_14, 0);
        lv_obj_set_style_text_color(lbl, lv_color_hex(pal.ink), 0);
        lv_obj_align(lbl, LV_ALIGN_LEFT_MID, 22, 0);

        lv_obj_t * ring = oobe_obj(row, SHELF_W - 48 - 44, 19, 22, 22);
        lv_obj_set_style_radius(ring, 11, 0);
        lv_obj_set_style_border_width(ring, 2, 0);
        lv_obj_set_style_border_color(ring, lv_color_hex(sel ? pal.primary : pal.border), 0);
        lv_obj_set_style_bg_opa(ring, LV_OPA_TRANSP, 0);
        if (sel) {
            lv_obj_t * dot = oobe_obj(ring, 0, 0, 12, 12);
            lv_obj_center(dot);
            lv_obj_set_style_radius(dot, 6, 0);
            lv_obj_set_style_bg_color(dot, lv_color_hex(pal.primary), 0);
            lv_obj_set_style_bg_opa(dot, LV_OPA_COVER, 0);
        }
    }
}

/* ---------------- Step 2: Wi-Fi ---------------- */

static void oobe_wifi_toggle_cb(lv_event_t * e)
{
    lv_event_stop_bubbling(e);
    shelf_wifi_state_t st;
    shelf_wifi_get_state(&st);
    shelf_wifi_set_enabled(!st.enabled);
    if (!st.enabled) shelf_wifi_scan();
}

static void oobe_wifi_refresh_cb(lv_event_t * e)
{
    lv_event_stop_bubbling(e);
    shelf_wifi_state_t st;
    shelf_wifi_get_state(&st);
    if (!st.enabled) shelf_wifi_set_enabled(true);
    shelf_wifi_scan();
}

static void oobe_wifi_ap_cb(lv_event_t * e)
{
    int idx = (int) (intptr_t) lv_event_get_user_data(e);
    shelf_wifi_state_t st;
    shelf_wifi_get_state(&st);
    if (idx < 0 || idx >= st.ap_count) return;
    const shelf_wifi_ap_t * ap = &st.aps[idx];
    if (st.associated && strcmp(st.ssid, ap->ssid) == 0) return;
    if (ap->saved && ap->saved_id >= 0) {
        shelf_wifi_connect_saved(ap->saved_id);
    } else if (!ap->secured) {
        shelf_wifi_connect(ap->ssid, "");
    } else {
        oobe_open_pwd_dialog(ap->ssid);
    }
}

static void oobe_wifi_populate(void)
{
    if (!g_wifi_list) return;
    shelf_wifi_state_t st;
    shelf_wifi_get_state(&st);
    oobe_pal_t pal = oobe_palette();

    oobe_set_switch(g_wifi_sw_track, g_wifi_sw_knob, st.enabled);
    if (g_wifi_status) {
        char msg[96];
        if (!st.enabled) snprintf(msg, sizeof(msg), "%s", TR("开启 WLAN 以连接网络"));
        else if (st.associated && st.ssid[0]) snprintf(msg, sizeof(msg), "%s  %s", TR("已连接"), st.ssid);
        else if (st.connecting) snprintf(msg, sizeof(msg), "%s", TR("正在连接…"));
        else if (st.scanning) snprintf(msg, sizeof(msg), "%s", TR("正在搜索附近网络…"));
        else snprintf(msg, sizeof(msg), "%s", TR("选择要连接的网络"));
        lv_label_set_text(g_wifi_status, msg);
    }
    if (g_btn_next_lbl && g_step == OOBE_STEP_WIFI) {
        lv_label_set_text(g_btn_next_lbl, st.associated ? TR("下一步") : TR("跳过"));
    }

    lv_obj_clean(g_wifi_list);
    if (!st.enabled) {
        lv_obj_t * hint = lv_label_create(g_wifi_list);
        lv_label_set_text(hint, TR("您也可以跳过此步，稍后在设置中连接 WLAN"));
        lv_obj_set_style_text_font(hint, g_font_14, 0);
        lv_obj_set_style_text_color(hint, lv_color_hex(pal.muted), 0);
        lv_label_set_long_mode(hint, LV_LABEL_LONG_MODE_WRAP);
        lv_obj_set_width(hint, SHELF_W - 64);
        lv_obj_set_style_pad_top(hint, 24, 0);
        return;
    }
    if (st.ap_count == 0) {
        lv_obj_t * hint = lv_label_create(g_wifi_list);
        lv_label_set_text(hint, st.scanning ? TR("正在搜索附近网络…") : TR("暂未发现可用网络"));
        lv_obj_set_style_text_font(hint, g_font_14, 0);
        lv_obj_set_style_text_color(hint, lv_color_hex(pal.muted), 0);
        lv_obj_set_style_pad_top(hint, 24, 0);
        return;
    }

    for (int i = 0; i < st.ap_count; i++) {
        const shelf_wifi_ap_t * ap = &st.aps[i];
        bool conn = st.associated && strcmp(st.ssid, ap->ssid) == 0;
        lv_obj_t * row = lv_obj_create(g_wifi_list);
        lv_obj_remove_style_all(row);
        lv_obj_set_size(row, SHELF_W - 48, 60);
        lv_obj_add_flag(row, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_clear_flag(row, LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_set_style_bg_color(row, lv_color_hex(conn ? pal.pill : pal.surface), 0);
        lv_obj_set_style_bg_opa(row, LV_OPA_COVER, 0);
        lv_obj_set_style_radius(row, 18, 0);
        lv_obj_add_event_cb(row, oobe_wifi_ap_cb, LV_EVENT_SHORT_CLICKED, (void *) (intptr_t) i);

        lv_obj_t * wic = shelf_icon_create(row, "wifi", 18, 19, 22);
        lv_obj_set_style_image_recolor(wic, lv_color_hex(conn ? pal.primary : pal.ink), 0);
        lv_obj_set_style_image_recolor_opa(wic, LV_OPA_COVER, 0);

        lv_obj_t * lbl = lv_label_create(row);
        lv_label_set_text(lbl, ap->ssid);
        lv_obj_set_style_text_font(lbl, g_font_18 ? g_font_18 : g_font_14, 0);
        lv_obj_set_style_text_color(lbl, lv_color_hex(pal.ink), 0);
        lv_label_set_long_mode(lbl, LV_LABEL_LONG_MODE_DOTS);
        lv_obj_set_pos(lbl, 52, 18);
        lv_obj_set_width(lbl, conn ? 260 : 320);

        if (conn) {
            lv_obj_t * tag = lv_label_create(row);
            lv_label_set_text(tag, TR("已连接"));
            lv_obj_set_style_text_font(tag, g_font_14, 0);
            lv_obj_set_style_text_color(tag, lv_color_hex(pal.primary), 0);
            lv_obj_align(tag, LV_ALIGN_RIGHT_MID, -18, 0);
        } else if (ap->secured) {
            lv_obj_t * lic = shelf_icon_create(row, "lock", SHELF_W - 48 - 38, 21, 18);
            lv_obj_set_style_image_recolor(lic, lv_color_hex(pal.muted), 0);
            lv_obj_set_style_image_recolor_opa(lic, LV_OPA_COVER, 0);
        }
    }
}

static void oobe_build_step2_wifi(lv_obj_t * parent)
{
    oobe_pal_t pal = oobe_palette();

    lv_obj_t * badge = oobe_obj(parent, 28, 12, 60, 60);
    lv_obj_set_style_bg_color(badge, lv_color_hex(pal.pill), 0);
    lv_obj_set_style_bg_opa(badge, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(badge, 30, 0);
    lv_obj_t * ic = shelf_icon_create(badge, "wifi", 0, 0, 30);
    lv_obj_center(ic);
    lv_obj_set_style_image_recolor(ic, lv_color_hex(pal.primary), 0);
    lv_obj_set_style_image_recolor_opa(ic, LV_OPA_COVER, 0);

    lv_obj_t * title = lv_label_create(parent);
    lv_label_set_text(title, TR("连接 WLAN"));
    lv_obj_set_style_text_font(title, g_font_30 ? g_font_30 : g_font_24, 0);
    lv_obj_set_style_text_color(title, lv_color_hex(pal.ink), 0);
    lv_obj_set_pos(title, 28, 86);

    g_wifi_status = lv_label_create(parent);
    lv_label_set_text(g_wifi_status, TR("选择要连接的网络"));
    lv_obj_set_style_text_font(g_wifi_status, g_font_14, 0);
    lv_obj_set_style_text_color(g_wifi_status, lv_color_hex(pal.muted), 0);
    lv_obj_set_pos(g_wifi_status, 28, 128);

    lv_obj_t * top = oobe_obj(parent, 24, 162, SHELF_W - 48, 64);
    lv_obj_set_style_bg_color(top, lv_color_hex(pal.surface), 0);
    lv_obj_set_style_bg_opa(top, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(top, 20, 0);
    lv_obj_add_flag(top, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(top, oobe_wifi_toggle_cb, LV_EVENT_SHORT_CLICKED, NULL);

    lv_obj_t * wlbl = lv_label_create(top);
    lv_label_set_text(wlbl, TR("开启 WLAN"));
    lv_obj_set_style_text_font(wlbl, g_font_18 ? g_font_18 : g_font_14, 0);
    lv_obj_set_style_text_color(wlbl, lv_color_hex(pal.ink), 0);
    lv_obj_align(wlbl, LV_ALIGN_LEFT_MID, 20, 0);

    lv_obj_t * rbtn = oobe_obj(top, SHELF_W - 48 - 120, 12, 40, 40);
    lv_obj_add_flag(rbtn, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(rbtn, LV_OBJ_FLAG_EVENT_BUBBLE);
    lv_obj_set_style_radius(rbtn, 20, 0);
    lv_obj_set_style_bg_color(rbtn, lv_color_hex(pal.pill), 0);
    lv_obj_set_style_bg_opa(rbtn, 180, 0);
    lv_obj_add_event_cb(rbtn, oobe_wifi_refresh_cb, LV_EVENT_SHORT_CLICKED, NULL);
    lv_obj_t * ric = shelf_icon_create(rbtn, "refresh", 0, 0, 20);
    lv_obj_center(ric);
    lv_obj_set_style_image_recolor(ric, lv_color_hex(pal.primary), 0);
    lv_obj_set_style_image_recolor_opa(ric, LV_OPA_COVER, 0);

    shelf_wifi_state_t st;
    shelf_wifi_get_state(&st);
    oobe_make_switch(top, SHELF_W - 48 - 68, 17, &g_wifi_sw_track, &g_wifi_sw_knob, st.enabled);

    g_wifi_list = oobe_obj(parent, 24, 238, SHELF_W - 48, 370);
    lv_obj_add_flag(g_wifi_list, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_scroll_dir(g_wifi_list, LV_DIR_VER);
    lv_obj_set_scrollbar_mode(g_wifi_list, LV_SCROLLBAR_MODE_OFF);
    lv_obj_set_flex_flow(g_wifi_list, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(g_wifi_list, 8, 0);
    lv_obj_set_style_pad_bottom(g_wifi_list, 16, 0);

    if (st.enabled) shelf_wifi_scan();
    g_wifi_seq = st.seq;
    oobe_wifi_populate();
}

/* ---------------- Step 3: Timezone ---------------- */

static void oobe_tz_refresh_clock(void)
{
    if (!g_tz_clock_lbl) return;
    time_t now = time(NULL);
    struct tm lt;
    localtime_r(&now, &lt);
    char buf[32];
    snprintf(buf, sizeof(buf), "%02d:%02d", lt.tm_hour, lt.tm_min);
    lv_label_set_text(g_tz_clock_lbl, buf);
}

static void oobe_ntp_toggle_cb(lv_event_t * e)
{
    lv_event_stop_bubbling(e);
    bool on = !shelf_time_auto_ntp_get();
    shelf_time_auto_ntp_set(on);
    oobe_set_switch(g_tz_ntp_track, g_tz_ntp_knob, on);
    if (on) {
        shelf_wifi_state_t wst;
        shelf_wifi_get_state(&wst);
        if (wst.associated) shelf_time_sync_now();
    }
}

static void oobe_tz_select_cb(lv_event_t * e)
{
    int idx = (int) (intptr_t) lv_event_get_user_data(e);
    if (shelf_region_set(idx)) {
        oobe_render_step(OOBE_STEP_TZ, 0);
    }
}

static void oobe_build_step3_tz(lv_obj_t * parent)
{
    oobe_pal_t pal = oobe_palette();

    lv_obj_t * badge = oobe_obj(parent, 28, 12, 60, 60);
    lv_obj_set_style_bg_color(badge, lv_color_hex(pal.pill), 0);
    lv_obj_set_style_bg_opa(badge, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(badge, 30, 0);
    lv_obj_t * ic = shelf_icon_create(badge, "alarm_add", 0, 0, 30);
    lv_obj_center(ic);
    lv_obj_set_style_image_recolor(ic, lv_color_hex(pal.primary), 0);
    lv_obj_set_style_image_recolor_opa(ic, LV_OPA_COVER, 0);

    g_tz_clock_lbl = lv_label_create(parent);
    lv_obj_set_style_text_font(g_tz_clock_lbl, g_font_40 ? g_font_40 : (g_font_30 ? g_font_30 : g_font_24), 0);
    lv_obj_set_style_text_color(g_tz_clock_lbl, lv_color_hex(pal.primary), 0);
    lv_obj_align(g_tz_clock_lbl, LV_ALIGN_TOP_RIGHT, -28, 18);
    oobe_tz_refresh_clock();

    lv_obj_t * title = lv_label_create(parent);
    lv_label_set_text(title, TR("设置时区"));
    lv_obj_set_style_text_font(title, g_font_30 ? g_font_30 : g_font_24, 0);
    lv_obj_set_style_text_color(title, lv_color_hex(pal.ink), 0);
    lv_obj_set_pos(title, 28, 86);

    lv_obj_t * sub = lv_label_create(parent);
    lv_label_set_text(sub, TR("选择所在时区以显示准确时间"));
    lv_obj_set_style_text_font(sub, g_font_14, 0);
    lv_obj_set_style_text_color(sub, lv_color_hex(pal.muted), 0);
    lv_obj_set_pos(sub, 28, 128);

    lv_obj_t * ntp = oobe_obj(parent, 24, 162, SHELF_W - 48, 64);
    lv_obj_set_style_bg_color(ntp, lv_color_hex(pal.surface), 0);
    lv_obj_set_style_bg_opa(ntp, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(ntp, 20, 0);
    lv_obj_add_flag(ntp, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(ntp, oobe_ntp_toggle_cb, LV_EVENT_SHORT_CLICKED, NULL);

    lv_obj_t * nlbl = lv_label_create(ntp);
    lv_label_set_text(nlbl, TR("网络自动校时"));
    lv_obj_set_style_text_font(nlbl, g_font_18 ? g_font_18 : g_font_14, 0);
    lv_obj_set_style_text_color(nlbl, lv_color_hex(pal.ink), 0);
    lv_obj_align(nlbl, LV_ALIGN_LEFT_MID, 20, 0);

    bool auto_ntp = shelf_time_auto_ntp_get();
    oobe_make_switch(ntp, SHELF_W - 48 - 68, 17, &g_tz_ntp_track, &g_tz_ntp_knob, auto_ntp);
    if (auto_ntp) {
        shelf_wifi_state_t wst;
        shelf_wifi_get_state(&wst);
        if (wst.associated) shelf_time_sync_now();
    }

    lv_obj_t * sc = oobe_obj(parent, 24, 238, SHELF_W - 48, 370);
    lv_obj_add_flag(sc, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_scroll_dir(sc, LV_DIR_VER);
    lv_obj_set_scrollbar_mode(sc, LV_SCROLLBAR_MODE_OFF);
    lv_obj_set_flex_flow(sc, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(sc, 8, 0);
    lv_obj_set_style_pad_bottom(sc, 16, 0);

    int cur = shelf_region_current();
    int cnt = shelf_region_count();
    for (int i = 0; i < cnt; i++) {
        const shelf_region_t * r = shelf_region_at(i);
        if (!r) continue;
        bool sel = (i == cur);
        lv_obj_t * row = lv_obj_create(sc);
        lv_obj_remove_style_all(row);
        lv_obj_set_size(row, SHELF_W - 48, 60);
        lv_obj_add_flag(row, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_clear_flag(row, LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_set_style_bg_color(row, lv_color_hex(sel ? pal.pill : pal.surface), 0);
        lv_obj_set_style_bg_opa(row, LV_OPA_COVER, 0);
        lv_obj_set_style_radius(row, 18, 0);
        lv_obj_add_event_cb(row, oobe_tz_select_cb, LV_EVENT_SHORT_CLICKED, (void *) (intptr_t) i);

        lv_obj_t * lbl = lv_label_create(row);
        lv_label_set_text(lbl, TR(r->label));
        lv_obj_set_style_text_font(lbl, g_font_18 ? g_font_18 : g_font_14, 0);
        lv_obj_set_style_text_color(lbl, lv_color_hex(pal.ink), 0);
        lv_label_set_long_mode(lbl, LV_LABEL_LONG_MODE_DOTS);
        lv_obj_set_pos(lbl, 20, 18);
        lv_obj_set_width(lbl, 270);

        char off_buf[48];
        shelf_region_format_offset(r, off_buf, sizeof(off_buf));
        lv_obj_t * off = lv_label_create(row);
        lv_label_set_text(off, off_buf);
        lv_obj_set_style_text_font(off, g_font_14, 0);
        lv_obj_set_style_text_color(off, lv_color_hex(sel ? pal.primary : pal.muted), 0);
        lv_obj_align(off, LV_ALIGN_RIGHT_MID, -20, 0);
    }
}

/* ---------------- Step 4: Appearance & Icons ---------------- */

static void oobe_theme_cb(lv_event_t * e)
{
    bool dark = ((int) (intptr_t) lv_event_get_user_data(e)) != 0;
    if (shelf_ui_dark_mode() == dark) return;
    shelf_ui_set_dark_mode(dark);
    shelf_ui_apply_theme();
    oobe_rebuild_shell();
}

static void oobe_pack_cb(lv_event_t * e)
{
    int idx = (int) (intptr_t) lv_event_get_user_data(e);
    if (idx < 0 || idx >= g_pack_count) return;
    shelf_ui_set_icon_pack(g_packs[idx].id);
    shelf_ui_refresh_icons();
    oobe_render_step(OOBE_STEP_THEME, 0);
}

static void oobe_build_theme_card(lv_obj_t * parent, int x, int y, bool dark_opt, bool selected)
{
    oobe_pal_t pal = oobe_palette();
    lv_obj_t * card = oobe_obj(parent, x, y, 208, 152);
    lv_obj_add_flag(card, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_bg_color(card, lv_color_hex(selected ? pal.pill : pal.surface), 0);
    lv_obj_set_style_bg_opa(card, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(card, 22, 0);
    lv_obj_set_style_border_width(card, selected ? 2 : 0, 0);
    lv_obj_set_style_border_color(card, lv_color_hex(pal.primary), 0);
    lv_obj_add_event_cb(card, oobe_theme_cb, LV_EVENT_SHORT_CLICKED,
                        (void *) (intptr_t) (dark_opt ? 1 : 0));

    lv_obj_t * mock = oobe_obj(card, 16, 16, 176, 88);
    lv_obj_clear_flag(mock, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_bg_color(mock, lv_color_hex(dark_opt ? 0x16141C : 0xFAF7FD), 0);
    lv_obj_set_style_bg_opa(mock, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(mock, 14, 0);

    lv_obj_t * bar1 = oobe_obj(mock, 14, 16, 88, 12);
    lv_obj_set_style_bg_color(bar1, lv_color_hex(dark_opt ? 0xD0BCFF : 0x6750A4), 0);
    lv_obj_set_style_bg_opa(bar1, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(bar1, 6, 0);

    lv_obj_t * bar2 = oobe_obj(mock, 14, 38, 148, 34);
    lv_obj_set_style_bg_color(bar2, lv_color_hex(dark_opt ? 0x262230 : 0xECE5F6), 0);
    lv_obj_set_style_bg_opa(bar2, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(bar2, 10, 0);

    lv_obj_t * lbl = lv_label_create(card);
    lv_label_set_text(lbl, dark_opt ? TR("深色模式") : TR("浅色模式"));
    lv_obj_set_style_text_font(lbl, g_font_18 ? g_font_18 : g_font_14, 0);
    lv_obj_set_style_text_color(lbl, lv_color_hex(pal.ink), 0);
    lv_obj_align(lbl, LV_ALIGN_BOTTOM_MID, 0, -14);
}

static void oobe_build_step4_theme(lv_obj_t * parent)
{
    oobe_pal_t pal = oobe_palette();

    lv_obj_t * badge = oobe_obj(parent, 28, 12, 60, 60);
    lv_obj_set_style_bg_color(badge, lv_color_hex(pal.pill), 0);
    lv_obj_set_style_bg_opa(badge, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(badge, 30, 0);
    lv_obj_t * ic = shelf_icon_create(badge, "palette", 0, 0, 30);
    lv_obj_center(ic);
    lv_obj_set_style_image_recolor(ic, lv_color_hex(pal.primary), 0);
    lv_obj_set_style_image_recolor_opa(ic, LV_OPA_COVER, 0);

    lv_obj_t * title = lv_label_create(parent);
    lv_label_set_text(title, TR("个性化主题"));
    lv_obj_set_style_text_font(title, g_font_30 ? g_font_30 : g_font_24, 0);
    lv_obj_set_style_text_color(title, lv_color_hex(pal.ink), 0);
    lv_obj_set_pos(title, 28, 86);

    lv_obj_t * sub = lv_label_create(parent);
    lv_label_set_text(sub, TR("选择外观模式与桌面图标包"));
    lv_obj_set_style_text_font(sub, g_font_14, 0);
    lv_obj_set_style_text_color(sub, lv_color_hex(pal.muted), 0);
    lv_obj_set_pos(sub, 28, 128);

    bool dark = shelf_ui_dark_mode();
    /* Dark Mode on the left (default highlighted), Light Mode on the right */
    oobe_build_theme_card(parent, 24, 164, true, dark);
    oobe_build_theme_card(parent, 248, 164, false, !dark);

    lv_obj_t * ptitle = lv_label_create(parent);
    lv_label_set_text(ptitle, TR("图标包"));
    lv_obj_set_style_text_font(ptitle, g_font_18 ? g_font_18 : g_font_14, 0);
    lv_obj_set_style_text_color(ptitle, lv_color_hex(pal.ink), 0);
    lv_obj_set_pos(ptitle, 28, 334);

    oobe_scan_icon_packs();
    lv_obj_t * sc = oobe_obj(parent, 24, 368, SHELF_W - 48, 240);
    lv_obj_add_flag(sc, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_scroll_dir(sc, LV_DIR_VER);
    lv_obj_set_scrollbar_mode(sc, LV_SCROLLBAR_MODE_OFF);
    lv_obj_set_flex_flow(sc, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(sc, 10, 0);
    lv_obj_set_style_pad_bottom(sc, 16, 0);

    const char * cur_pack = shelf_ui_icon_pack();
    static const char * const sample_apps[4] = { "music", "photos", "settings", "files" };
    for (int i = 0; i < g_pack_count; i++) {
        bool sel = (cur_pack && strcmp(cur_pack, g_packs[i].id) == 0);
        lv_obj_t * row = lv_obj_create(sc);
        lv_obj_remove_style_all(row);
        lv_obj_set_size(row, SHELF_W - 48, 72);
        lv_obj_add_flag(row, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_clear_flag(row, LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_set_style_bg_color(row, lv_color_hex(sel ? pal.pill : pal.surface), 0);
        lv_obj_set_style_bg_opa(row, LV_OPA_COVER, 0);
        lv_obj_set_style_radius(row, 20, 0);
        lv_obj_add_event_cb(row, oobe_pack_cb, LV_EVENT_SHORT_CLICKED, (void *) (intptr_t) i);

        lv_obj_t * lbl = lv_label_create(row);
        lv_label_set_text(lbl, TR(g_packs[i].name));
        lv_obj_set_style_text_font(lbl, g_font_18 ? g_font_18 : g_font_14, 0);
        lv_obj_set_style_text_color(lbl, lv_color_hex(pal.ink), 0);
        lv_label_set_long_mode(lbl, LV_LABEL_LONG_MODE_DOTS);
        lv_obj_set_width(lbl, 212);
        lv_obj_align(lbl, LV_ALIGN_LEFT_MID, 20, 0);

        for (int k = 0; k < 4; k++) {
            char ipath[640], isrc[672], rel[160];
            snprintf(rel, sizeof(rel), "/icon_packs/%s/%s.png", g_packs[i].id, sample_apps[k]);
            shelf_path(ipath, sizeof(ipath), rel);
            if (access(ipath, R_OK) != 0) {
                snprintf(rel, sizeof(rel), "/icon_packs/m3_tonal/%s.png", sample_apps[k]);
                shelf_path(ipath, sizeof(ipath), rel);
            }
            if (access(ipath, R_OK) == 0) {
                snprintf(isrc, sizeof(isrc), "S:%s", ipath);
                lv_obj_t * img = lv_image_create(row);
                lv_image_set_src(img, isrc);
                lv_image_set_inner_align(img, LV_IMAGE_ALIGN_COVER);
                lv_obj_set_size(img, 36, 36);
                lv_obj_set_pos(img, SHELF_W - 48 - 178 + k * 42, 18);
                lv_obj_set_style_radius(img, 10, 0);
                lv_obj_set_style_clip_corner(img, true, 0);
                lv_obj_clear_flag(img, LV_OBJ_FLAG_CLICKABLE);
            }
        }
    }
}

/* ---------------- Step 5: Library Ready / Scan Gate ---------------- */

static void oobe_update_step5_scan(void)
{
    if (g_step != OOBE_STEP_SCAN || !g_scan_title) return;
    oobe_pal_t pal = oobe_palette();

    shelf_audio_state_t st;
    bool have = shelf_audio_read_state(&st);
    uint32_t elapsed = lv_tick_get() - g_step5_enter_tick;
    bool daemon_timeout = (!have && elapsed >= 10000u);

    if ((have && !st.scanning) || daemon_timeout) {
        g_step5_can_finish = true;
        if (g_scan_badge) lv_obj_set_style_bg_color(g_scan_badge, lv_color_hex(pal.success_bg), 0);
        if (g_scan_icon) lv_obj_add_flag(g_scan_icon, LV_OBJ_FLAG_HIDDEN);
        if (g_scan_check) {
            lv_obj_clear_flag(g_scan_check, LV_OBJ_FLAG_HIDDEN);
            lv_obj_set_style_text_color(g_scan_check, lv_color_hex(pal.success_fg), 0);
        }
        if (!g_step5_celebrated && g_scan_badge) {
            g_step5_celebrated = true;
            lv_anim_t a;
            lv_anim_init(&a);
            lv_anim_set_var(&a, g_scan_badge);
            lv_anim_set_values(&a, 14, 0);
            lv_anim_set_duration(&a, 340);
            lv_anim_set_path_cb(&a, lv_anim_path_overshoot);
            lv_anim_set_exec_cb(&a, anim_ty_cb);
            lv_anim_start(&a);
        }
        if (have && st.total > 0) {
            lv_label_set_text(g_scan_title, TR("您的曲库已扫描完成"));
            char buf[128];
            snprintf(buf, sizeof(buf), TR("已索引 %d 首本地音乐，现在即可开始聆听"), st.total);
            lv_label_set_text(g_scan_sub, buf);
        } else if (daemon_timeout) {
            lv_label_set_text(g_scan_title, TR("准备进入桌面"));
            lv_label_set_text(g_scan_sub, TR("后台音乐服务正在启动，稍后将自动完成曲库索引"));
        } else {
            lv_label_set_text(g_scan_title, TR("曲库准备就绪"));
            lv_label_set_text(g_scan_sub, TR("暂未发现本地音乐，可随时通过 USB 拷入或使用在线应用"));
        }
        if (g_scan_bar) lv_bar_set_value(g_scan_bar, 1000, LV_ANIM_OFF);
        if (g_scan_count) {
            char buf[64];
            if (have && st.total > 0) snprintf(buf, sizeof(buf), "%d / %d (100%%)", st.total, st.total);
            else if (daemon_timeout) buf[0] = '\0';
            else snprintf(buf, sizeof(buf), "100%%");
            lv_label_set_text(g_scan_count, buf);
        }
    } else {
        g_step5_can_finish = false;
        if (g_scan_badge) lv_obj_set_style_bg_color(g_scan_badge, lv_color_hex(pal.pill), 0);
        if (g_scan_icon) {
            lv_obj_clear_flag(g_scan_icon, LV_OBJ_FLAG_HIDDEN);
            lv_obj_set_style_image_recolor(g_scan_icon, lv_color_hex(pal.primary), 0);
        }
        if (g_scan_check) lv_obj_add_flag(g_scan_check, LV_OBJ_FLAG_HIDDEN);
        lv_label_set_text(g_scan_title, TR("正在扫描曲库…"));
        lv_label_set_text(g_scan_sub, TR("请等待曲库索引完成后进入桌面"));
        if (have && st.scan_total > 0) {
            int pct = (int) ((int64_t) st.scan_done * 1000 / st.scan_total);
            if (pct < 0) pct = 0;
            if (pct > 1000) pct = 1000;
            if (g_scan_bar) lv_bar_set_value(g_scan_bar, pct, LV_ANIM_OFF);
            if (g_scan_count) {
                char buf[64];
                snprintf(buf, sizeof(buf), "%d / %d (%d%%)", st.scan_done, st.scan_total, pct / 10);
                lv_label_set_text(g_scan_count, buf);
            }
        } else {
            g_scan_pulse = (g_scan_pulse + 35) % 1000;
            if (g_scan_bar) lv_bar_set_value(g_scan_bar, 120 + (g_scan_pulse * 7 / 10), LV_ANIM_OFF);
            if (g_scan_count) lv_label_set_text(g_scan_count, TR("正在读取音频标签…"));
        }
    }

    if (g_btn_next && g_btn_next_lbl) {
        lv_obj_set_style_bg_color(g_btn_next,
                                  lv_color_hex(g_step5_can_finish ? pal.primary : pal.disabled_bg), 0);
        lv_obj_set_style_text_color(g_btn_next_lbl,
                                    lv_color_hex(g_step5_can_finish ? pal.on_primary : pal.disabled_fg), 0);
        lv_label_set_text(g_btn_next_lbl,
                          g_step5_can_finish ? TR("进入 AriaOS") : TR("扫描中…"));
    }
}

static void oobe_build_step5_scan(lv_obj_t * parent)
{
    oobe_pal_t pal = oobe_palette();
    g_step5_enter_tick = lv_tick_get();
    g_step5_can_finish = false;
    g_step5_celebrated = false;
    g_scan_pulse = 0;

    g_scan_badge = oobe_obj(parent, (SHELF_W - 112) / 2, 106, 112, 112);
    lv_obj_set_style_bg_color(g_scan_badge, lv_color_hex(pal.pill), 0);
    lv_obj_set_style_bg_opa(g_scan_badge, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(g_scan_badge, 56, 0);

    g_scan_icon = shelf_icon_create(g_scan_badge, "library_music", 0, 0, 48);
    lv_obj_center(g_scan_icon);
    lv_obj_set_style_image_recolor(g_scan_icon, lv_color_hex(pal.primary), 0);
    lv_obj_set_style_image_recolor_opa(g_scan_icon, LV_OPA_COVER, 0);

    g_scan_check = lv_label_create(g_scan_badge);
    lv_label_set_text(g_scan_check, LV_SYMBOL_OK);
    lv_obj_set_style_text_font(g_scan_check, g_font_40 ? g_font_40 : (g_font_30 ? g_font_30 : g_font_24), 0);
    lv_obj_set_style_text_color(g_scan_check, lv_color_hex(pal.success_fg), 0);
    lv_obj_center(g_scan_check);
    lv_obj_add_flag(g_scan_check, LV_OBJ_FLAG_HIDDEN);

    g_scan_title = lv_label_create(parent);
    lv_label_set_text(g_scan_title, TR("正在扫描曲库…"));
    lv_obj_set_style_text_font(g_scan_title, g_font_24 ? g_font_24 : g_font_18, 0);
    lv_obj_set_style_text_color(g_scan_title, lv_color_hex(pal.ink), 0);
    lv_obj_set_style_text_align(g_scan_title, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_pos(g_scan_title, 28, 246);
    lv_obj_set_width(g_scan_title, SHELF_W - 56);

    g_scan_sub = lv_label_create(parent);
    lv_label_set_text(g_scan_sub, TR("请等待曲库索引完成后进入桌面"));
    lv_obj_set_style_text_font(g_scan_sub, g_font_14, 0);
    lv_obj_set_style_text_color(g_scan_sub, lv_color_hex(pal.muted), 0);
    lv_obj_set_style_text_align(g_scan_sub, LV_TEXT_ALIGN_CENTER, 0);
    lv_label_set_long_mode(g_scan_sub, LV_LABEL_LONG_MODE_WRAP);
    lv_obj_set_pos(g_scan_sub, 36, 290);
    lv_obj_set_width(g_scan_sub, SHELF_W - 72);

    g_scan_card = oobe_obj(parent, 32, 368, SHELF_W - 64, 96);
    lv_obj_set_style_bg_color(g_scan_card, lv_color_hex(pal.surface), 0);
    lv_obj_set_style_bg_opa(g_scan_card, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(g_scan_card, 22, 0);

    g_scan_bar = lv_bar_create(g_scan_card);
    lv_bar_set_range(g_scan_bar, 0, 1000);
    lv_bar_set_value(g_scan_bar, 0, LV_ANIM_OFF);
    lv_obj_set_pos(g_scan_bar, 24, 30);
    lv_obj_set_size(g_scan_bar, SHELF_W - 112, 10);
    lv_obj_set_style_radius(g_scan_bar, 5, LV_PART_MAIN);
    lv_obj_set_style_bg_color(g_scan_bar, lv_color_hex(pal.disabled_bg), LV_PART_MAIN);
    lv_obj_set_style_bg_opa(g_scan_bar, LV_OPA_COVER, LV_PART_MAIN);
    lv_obj_set_style_radius(g_scan_bar, 5, LV_PART_INDICATOR);
    lv_obj_set_style_bg_color(g_scan_bar, lv_color_hex(pal.primary), LV_PART_INDICATOR);
    lv_obj_set_style_bg_opa(g_scan_bar, LV_OPA_COVER, LV_PART_INDICATOR);

    g_scan_count = lv_label_create(g_scan_card);
    lv_label_set_text(g_scan_count, "");
    lv_obj_set_style_text_font(g_scan_count, g_font_14, 0);
    lv_obj_set_style_text_color(g_scan_count, lv_color_hex(pal.muted), 0);
    lv_obj_set_style_text_align(g_scan_count, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_pos(g_scan_count, 16, 54);
    lv_obj_set_width(g_scan_count, SHELF_W - 96);

    oobe_update_step5_scan();
}

/* ---------------- Shell, Morphing Dots & Slide Navigation ---------------- */

static void oobe_update_dots(bool animate)
{
    if (!g_dots_wrap) return;
    bool show_chrome = (g_step > OOBE_STEP_WELCOME);
    lv_obj_set_flag(g_dots_wrap, LV_OBJ_FLAG_HIDDEN, !show_chrome);
    if (!show_chrome) return;

    oobe_pal_t pal = oobe_palette();
    int active_idx = g_step - 1;
    for (int i = 0; i < OOBE_DOT_STEPS; i++) {
        if (!g_dot[i]) continue;
        bool act = (i == active_idx);
        bool passed = (i < active_idx);
        int target_w = act ? 32 : 8;
        lv_obj_set_style_bg_color(g_dot[i],
                                  lv_color_hex((act || passed) ? pal.primary : pal.disabled_bg), 0);
        lv_obj_set_style_bg_opa(g_dot[i], act ? LV_OPA_COVER : (passed ? 150 : LV_OPA_COVER), 0);
        if (animate) {
            lv_anim_t a;
            lv_anim_init(&a);
            lv_anim_set_var(&a, g_dot[i]);
            lv_anim_set_values(&a, lv_obj_get_width(g_dot[i]), target_w);
            lv_anim_set_duration(&a, 220);
            lv_anim_set_path_cb(&a, lv_anim_path_ease_out);
            lv_anim_set_exec_cb(&a, anim_w_cb);
            lv_anim_start(&a);
        } else {
            lv_obj_set_width(g_dot[i], target_w);
        }
    }
}

static void oobe_back_cb(lv_event_t * e)
{
    lv_event_stop_bubbling(e);
    if (g_step > OOBE_STEP_LANG) oobe_render_step(g_step - 1, -1);
}

static void oobe_next_cb(lv_event_t * e)
{
    lv_event_stop_bubbling(e);
    if (g_step < OOBE_STEP_SCAN) {
        oobe_render_step(g_step + 1, 1);
        return;
    }
    if (!g_step5_can_finish) return;
    oobe_close_finish();
}

static void oobe_timer_cb(lv_timer_t * t)
{
    (void) t;
    if (!g_root || g_closing) return;
    if (g_step == OOBE_STEP_WELCOME) {
        if (g_w_stage >= 2 && g_w_greet &&
            (int32_t) (lv_tick_get() - g_w_greet_tick) >= 2200) {
            g_w_greet_tick = lv_tick_get() + 400u;
            lv_anim_t ao;
            lv_anim_init(&ao);
            lv_anim_set_var(&ao, g_w_greet);
            lv_anim_set_values(&ao, LV_OPA_COVER, 0);
            lv_anim_set_duration(&ao, 240);
            lv_anim_set_path_cb(&ao, lv_anim_path_ease_in);
            lv_anim_set_exec_cb(&ao, anim_opa_cb);
            lv_anim_set_completed_cb(&ao, w_greet_swap_done_cb);
            lv_anim_start(&ao);
        }
    } else if (g_step == OOBE_STEP_WIFI) {
        shelf_wifi_state_t st;
        shelf_wifi_get_state(&st);
        if (st.seq != g_wifi_seq) {
            g_wifi_seq = st.seq;
            oobe_wifi_populate();
        }
    } else if (g_step == OOBE_STEP_TZ) {
        oobe_tz_refresh_clock();
    } else if (g_step == OOBE_STEP_SCAN) {
        oobe_update_step5_scan();
    }
}

static void oobe_render_step(int step, int dir)
{
    if (!g_body || !g_root) return;
    if (step < 0) step = 0;
    if (step >= OOBE_TOTAL_STEPS) step = OOBE_TOTAL_STEPS - 1;
    g_step = step;

    oobe_stop_welcome_timer();
    oobe_pwd_close();
    lv_anim_delete(g_body, anim_tx_cb);
    lv_anim_delete(g_body, anim_opa_cb);
    lv_obj_clean(g_body);

    g_w_bars[0] = g_w_bars[1] = g_w_bars[2] = NULL;
    g_w_logo = g_w_greet = g_w_halo = g_w_go_btn = NULL;
    g_wifi_list = g_wifi_status = g_wifi_sw_track = g_wifi_sw_knob = NULL;
    g_tz_clock_lbl = g_tz_ntp_track = g_tz_ntp_knob = NULL;
    g_scan_badge = g_scan_icon = g_scan_check = g_scan_title = g_scan_sub = NULL;
    g_scan_card = g_scan_bar = g_scan_count = NULL;

    oobe_pal_t pal = oobe_palette();
    bool is_welcome = (g_step == OOBE_STEP_WELCOME);
    lv_obj_set_style_bg_color(g_root, lv_color_hex(is_welcome ? 0x000000 : pal.bg), 0);

    if (is_welcome) {
        lv_obj_set_pos(g_body, 0, 0);
        lv_obj_set_size(g_body, SHELF_W, SHELF_H);
    } else {
        lv_obj_set_pos(g_body, 0, 64);
        lv_obj_set_size(g_body, SHELF_W, 632);
    }

    oobe_update_dots(dir != 0);

    if (g_nav_bar) lv_obj_set_flag(g_nav_bar, LV_OBJ_FLAG_HIDDEN, is_welcome);
    if (g_btn_back) lv_obj_set_flag(g_btn_back, LV_OBJ_FLAG_HIDDEN, g_step <= OOBE_STEP_LANG);
    if (g_btn_next && g_btn_next_lbl) {
        lv_obj_set_style_bg_color(g_btn_next, lv_color_hex(pal.primary), 0);
        lv_obj_set_style_text_color(g_btn_next_lbl, lv_color_hex(pal.on_primary), 0);
        lv_label_set_text(g_btn_next_lbl,
                          g_step < OOBE_STEP_SCAN ? TR("下一步") : TR("进入 AriaOS"));
    }

    switch (g_step) {
    case OOBE_STEP_WELCOME: oobe_build_step0_welcome(g_body); break;
    case OOBE_STEP_LANG:    oobe_build_step1_lang(g_body); break;
    case OOBE_STEP_WIFI:    oobe_build_step2_wifi(g_body); break;
    case OOBE_STEP_TZ:      oobe_build_step3_tz(g_body); break;
    case OOBE_STEP_THEME:   oobe_build_step4_theme(g_body); break;
    case OOBE_STEP_SCAN:    oobe_build_step5_scan(g_body); break;
    default: break;
    }

    /* Smooth horizontal slide-in + fade transition for steps 1..5 */
    if (!is_welcome && dir != 0) {
        lv_obj_set_style_translate_x(g_body, dir > 0 ? 52 : -52, 0);
        lv_obj_set_style_opa(g_body, 0, 0);

        lv_anim_t ax;
        lv_anim_init(&ax);
        lv_anim_set_var(&ax, g_body);
        lv_anim_set_values(&ax, dir > 0 ? 52 : -52, 0);
        lv_anim_set_duration(&ax, 240);
        lv_anim_set_path_cb(&ax, lv_anim_path_ease_out);
        lv_anim_set_exec_cb(&ax, anim_tx_cb);
        lv_anim_start(&ax);

        lv_anim_t ao;
        lv_anim_init(&ao);
        lv_anim_set_var(&ao, g_body);
        lv_anim_set_values(&ao, 0, LV_OPA_COVER);
        lv_anim_set_duration(&ao, 200);
        lv_anim_set_path_cb(&ao, lv_anim_path_ease_out);
        lv_anim_set_exec_cb(&ao, anim_opa_cb);
        lv_anim_start(&ao);
    } else {
        lv_obj_set_style_translate_x(g_body, 0, 0);
        lv_obj_set_style_opa(g_body, LV_OPA_COVER, 0);
    }
}

static void oobe_rebuild_shell(void)
{
    int keep_step = g_step;
    oobe_stop_welcome_timer();
    if (g_root) {
        lv_obj_delete(g_root);
        g_root = NULL;
    }
    oobe_pal_t pal = oobe_palette();

    g_root = oobe_obj(lv_layer_top(), 0, 0, SHELF_W, SHELF_H);
    lv_obj_add_flag(g_root, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(g_root, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_set_style_bg_color(g_root, lv_color_hex(keep_step == OOBE_STEP_WELCOME ? 0x000000 : pal.bg), 0);
    lv_obj_set_style_bg_opa(g_root, LV_OPA_COVER, 0);

    /* Top morphing pill progress indicator (centered flex row, hidden on Welcome) */
    g_dots_wrap = oobe_obj(g_root, 0, 28, SHELF_W, 20);
    lv_obj_set_flex_flow(g_dots_wrap, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(g_dots_wrap, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(g_dots_wrap, 8, 0);
    for (int i = 0; i < OOBE_DOT_STEPS; i++) {
        g_dot[i] = lv_obj_create(g_dots_wrap);
        lv_obj_remove_style_all(g_dot[i]);
        lv_obj_set_size(g_dot[i], 8, 8);
        lv_obj_set_style_radius(g_dot[i], 4, 0);
        lv_obj_set_style_bg_opa(g_dot[i], LV_OPA_COVER, 0);
        lv_obj_clear_flag(g_dot[i], LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
    }

    g_body = oobe_obj(g_root, 0, 64, SHELF_W, 632);

    /* Bottom navigation bar (hidden on Welcome) */
    g_nav_bar = oobe_obj(g_root, 0, 704, SHELF_W, 84);

    g_btn_back = oobe_obj(g_nav_bar, 24, 8, 136, 54);
    lv_obj_add_flag(g_btn_back, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_bg_color(g_btn_back, lv_color_hex(pal.surface), 0);
    lv_obj_set_style_bg_opa(g_btn_back, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(g_btn_back, 27, 0);
    lv_obj_add_event_cb(g_btn_back, oobe_back_cb, LV_EVENT_SHORT_CLICKED, NULL);
    g_btn_back_lbl = lv_label_create(g_btn_back);
    lv_label_set_text(g_btn_back_lbl, TR("上一步"));
    lv_obj_set_style_text_font(g_btn_back_lbl, g_font_18 ? g_font_18 : g_font_14, 0);
    lv_obj_set_style_text_color(g_btn_back_lbl, lv_color_hex(pal.ink), 0);
    lv_obj_center(g_btn_back_lbl);

    g_btn_next = oobe_obj(g_nav_bar, SHELF_W - 24 - 196, 8, 196, 54);
    lv_obj_add_flag(g_btn_next, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_bg_color(g_btn_next, lv_color_hex(pal.primary), 0);
    lv_obj_set_style_bg_opa(g_btn_next, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(g_btn_next, 27, 0);
    lv_obj_add_event_cb(g_btn_next, oobe_next_cb, LV_EVENT_SHORT_CLICKED, NULL);
    g_btn_next_lbl = lv_label_create(g_btn_next);
    lv_label_set_text(g_btn_next_lbl, TR("下一步"));
    lv_obj_set_style_text_font(g_btn_next_lbl, g_font_18 ? g_font_18 : g_font_14, 0);
    lv_obj_set_style_text_color(g_btn_next_lbl, lv_color_hex(pal.on_primary), 0);
    lv_obj_center(g_btn_next_lbl);

    oobe_render_step(keep_step, 0);
}

void shelf_oobe_launch(void)
{
    shelf_notify_ui_set_chrome_visible(false);
    g_closing = false;
    g_step = OOBE_STEP_WELCOME;
    oobe_rebuild_shell();
    if (!g_timer) g_timer = lv_timer_create(oobe_timer_cb, 250, NULL);
    shelf_log("oobe: launched (OOBE 2.0)");
}

#ifdef HOST_PREVIEW
void shelf_oobe_preview_step(int step)
{
    if (!g_root) shelf_oobe_launch();
    oobe_render_step(step, 0);
}
#endif
