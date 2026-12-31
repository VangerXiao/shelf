#include "shelf_vol_hud.h"
#include "shelf_audioc.h"
#include "shelf_icon.h"
#include "shelf_light.h"

#include <stdio.h>

enum {
    HUD_HIDDEN = 0,
    HUD_WIDE,
    HUD_THIN,
    HUD_RETRACTING,
};

/* Aligned with HiBy R1 right-side physical buttons (user-marked area). */
#define WIDE_W 60
#define WIDE_H 280
#define WIDE_X (SHELF_W - 74)
#define WIDE_Y 186
#define WIDE_R 30

#define INNER_PAD_X 12
#define INNER_PAD_Y 16
#define INNER_W 36
#define INNER_H 204 /* WIDE_H - 76 */
#define INNER_R 18

/* Thin mode matches the exact vertical span of the inner purple track. */
#define THIN_W 14
#define THIN_H INNER_H
#define THIN_X (SHELF_W - 26)
#define THIN_Y (WIDE_Y + INNER_PAD_Y)
#define THIN_R 7

#define HIDDEN_X (SHELF_W + 28)
#define HUD_TIMEOUT_MS 2200

static int g_state = HUD_HIDDEN;
static int g_volume = 50;
static int g_last_sent_vol = -1;
static int g_collapse_t; /* 0 = wide, 1000 = thin */

static lv_obj_t * g_backdrop;
static lv_obj_t * g_pill;
static lv_obj_t * g_track;
static lv_obj_t * g_fill;
static lv_obj_t * g_icon;
static lv_obj_t * g_pct;
static lv_obj_t * g_touch_zone;
static lv_timer_t * g_hide_timer;

static lv_obj_t * h_obj(lv_obj_t * parent, int x, int y, int w, int h)
{
    lv_obj_t * o = lv_obj_create(parent);
    lv_obj_remove_style_all(o);
    lv_obj_set_pos(o, x, y);
    lv_obj_set_size(o, w, h);
    lv_obj_clear_flag(o, LV_OBJ_FLAG_SCROLLABLE);
    return o;
}

static int lerp_i(int a, int b, int t)
{
    return a + (b - a) * t / 1000;
}

/* Apply normalized collapse progress t in [0..1000]:
 * 0 = full wide Material 3 pill with white shell, icon & % label
 * 1000 = ONLY the inner dark purple track narrowed in-place (zero vertical jump) */
static void hud_apply_collapse(int t)
{
    if (!g_pill || !g_track || !g_fill) return;
    if (t < 0) t = 0;
    if (t > 1000) t = 1000;
    g_collapse_t = t;

    int px = lerp_i(WIDE_X, THIN_X, t);
    int py = lerp_i(WIDE_Y, THIN_Y, t);
    int pw = lerp_i(WIDE_W, THIN_W, t);
    int ph = lerp_i(WIDE_H, THIN_H, t);
    int pr = lerp_i(WIDE_R, THIN_R, t);
    lv_obj_set_pos(g_pill, px, py);
    lv_obj_set_size(g_pill, pw, ph);
    lv_obj_set_style_radius(g_pill, pr, 0);

    /* White outer shell and shadow smoothly melt away into pure track. */
    lv_opa_t shell_opa = (lv_opa_t) lerp_i(255, 0, t);
    lv_opa_t shad_opa = (lv_opa_t) lerp_i(48, 0, t);
    lv_obj_set_style_bg_opa(g_pill, shell_opa, 0);
    lv_obj_set_style_shadow_opa(g_pill, shad_opa, 0);

    int tx = lerp_i(INNER_PAD_X, 0, t);
    int ty = lerp_i(INNER_PAD_Y, 0, t);
    int tw = lerp_i(INNER_W, THIN_W, t);
    int th = INNER_H; /* constant height -> zero vertical jump! */
    int tr = lerp_i(INNER_R, THIN_R, t);
    lv_obj_set_pos(g_track, tx, ty);
    lv_obj_set_size(g_track, tw, th);
    lv_obj_set_style_radius(g_track, tr, 0);

    int fh = th * g_volume / 100;
    if (fh < 0) fh = 0;
    if (fh > th) fh = th;
    lv_obj_set_pos(g_fill, 0, th - fh);
    lv_obj_set_size(g_fill, tw, fh);
    lv_obj_set_style_radius(g_fill, tr, 0);

    bool show_meta = t < 420;
    lv_opa_t meta_opa = show_meta ? (lv_opa_t) lerp_i(255, 0, t * 1000 / 420) : 0;
    if (g_icon) {
        if (!show_meta) {
            lv_obj_add_flag(g_icon, LV_OBJ_FLAG_HIDDEN);
        } else {
            lv_obj_remove_flag(g_icon, LV_OBJ_FLAG_HIDDEN);
            lv_obj_set_style_opa(g_icon, meta_opa, 0);
            lv_obj_set_pos(g_icon, (pw - 22) / 2, ph - 52);
            shelf_icon_set(g_icon, "volume_up");
        }
    }
    if (g_pct) {
        if (!show_meta) {
            lv_obj_add_flag(g_pct, LV_OBJ_FLAG_HIDDEN);
        } else {
            lv_obj_remove_flag(g_pct, LV_OBJ_FLAG_HIDDEN);
            lv_obj_set_style_text_opa(g_pct, meta_opa, 0);
            char buf[8];
            snprintf(buf, sizeof(buf), "%d", g_volume);
            lv_label_set_text(g_pct, buf);
            lv_obj_set_pos(g_pct, 0, ph - 28);
            lv_obj_set_width(g_pct, pw);
        }
    }
}

static void hud_stop_timer(void)
{
    if (g_hide_timer) {
        lv_timer_delete(g_hide_timer);
        g_hide_timer = NULL;
    }
}

static void hide_timer_cb(lv_timer_t * t)
{
    (void) t;
    hud_stop_timer();
    shelf_vol_hud_dismiss();
}

static void hud_restart_timer(void)
{
    hud_stop_timer();
    g_hide_timer = lv_timer_create(hide_timer_cb, HUD_TIMEOUT_MS, NULL);
    lv_timer_set_repeat_count(g_hide_timer, 1);
}

static void collapse_exec(void * var, int32_t v)
{
    (void) var;
    hud_apply_collapse(v);
}

static void x_exec(void * var, int32_t v)
{
    lv_obj_set_x((lv_obj_t *) var, v);
}

static void hud_anim_collapse(int target_t, uint32_t ms, lv_anim_path_cb_t path)
{
    if (!g_pill) return;
    lv_anim_delete(g_pill, collapse_exec);
    lv_anim_delete(g_pill, x_exec);
    lv_anim_t a;
    lv_anim_init(&a);
    lv_anim_set_var(&a, g_pill);
    lv_anim_set_values(&a, g_collapse_t, target_t);
    lv_anim_set_time(&a, ms);
    lv_anim_set_path_cb(&a, path);
    lv_anim_set_exec_cb(&a, collapse_exec);
    lv_anim_start(&a);
}

static void retract_done(lv_anim_t * a)
{
    (void) a;
    if (g_state != HUD_RETRACTING) return;
    g_state = HUD_HIDDEN;
    if (g_backdrop) lv_obj_add_flag(g_backdrop, LV_OBJ_FLAG_HIDDEN);
    if (g_pill) lv_obj_add_flag(g_pill, LV_OBJ_FLAG_HIDDEN);
    if (g_touch_zone) lv_obj_add_flag(g_touch_zone, LV_OBJ_FLAG_HIDDEN);
}

static void retract_phase2_start(lv_anim_t * a)
{
    (void) a;
    if (g_state != HUD_RETRACTING || !g_pill) return;
    lv_anim_t out;
    lv_anim_init(&out);
    lv_anim_set_var(&out, g_pill);
    lv_anim_set_values(&out, lv_obj_get_x(g_pill), HIDDEN_X);
    lv_anim_set_time(&out, 220);
    lv_anim_set_path_cb(&out, lv_anim_path_ease_in);
    lv_anim_set_exec_cb(&out, x_exec);
    lv_anim_set_completed_cb(&out, retract_done);
    lv_anim_start(&out);
}

static void hud_raise_layers(void)
{
    if (g_backdrop) lv_obj_move_foreground(g_backdrop);
    if (g_pill) lv_obj_move_foreground(g_pill);
    if (g_touch_zone) lv_obj_move_foreground(g_touch_zone);
}

static void backdrop_cb(lv_event_t * e)
{
    (void) e;
    shelf_vol_hud_dismiss();
}

static void touch_apply_point(const lv_point_t * p)
{
    int top = WIDE_Y + INNER_PAD_Y;
    int bot = top + INNER_H;
    int y = p->y;
    if (y < top) y = top;
    if (y > bot) y = bot;
    int nv = (bot - y) * 100 / (bot - top);
    if (nv < 0) nv = 0;
    if (nv > 100) nv = 100;
    shelf_audioc_state_t st;
    if (shelf_audioc_read_state(&st) && st.max_volume >= 0 && st.max_volume <= 100 &&
        nv > st.max_volume)
        nv = st.max_volume;
    g_volume = nv;
    hud_apply_collapse(g_collapse_t);
    if (nv != g_last_sent_vol) {
        g_last_sent_vol = nv;
        shelf_audioc_command("set_volume %d", nv);
    }
}

static void touch_zone_cb(lv_event_t * e)
{
    lv_event_code_t code = lv_event_get_code(e);
    if (g_state == HUD_HIDDEN) return;
    lv_indev_t * indev = lv_event_get_indev(e);
    if (!indev) return;
    lv_point_t p;
    lv_indev_get_point(indev, &p);

    if (code == LV_EVENT_PRESSED) {
        hud_stop_timer();
        if (g_state != HUD_WIDE) {
            g_state = HUD_WIDE;
            hud_anim_collapse(0, 180, lv_anim_path_ease_out);
        }
        g_last_sent_vol = -1;
        touch_apply_point(&p);
    } else if (code == LV_EVENT_PRESSING) {
        hud_stop_timer();
        touch_apply_point(&p);
    } else if (code == LV_EVENT_RELEASED || code == LV_EVENT_PRESS_LOST) {
        hud_restart_timer();
    }
}

void shelf_vol_hud_init(void)
{
    if (g_pill) return;

    g_backdrop = h_obj(lv_layer_top(), 0, 0, SHELF_W, SHELF_H);
    lv_obj_add_flag(g_backdrop, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_HIDDEN);
    lv_obj_clear_flag(g_backdrop, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_set_style_bg_opa(g_backdrop, LV_OPA_TRANSP, 0);
    lv_obj_add_event_cb(g_backdrop, backdrop_cb, LV_EVENT_PRESSED, NULL);

    g_pill = h_obj(lv_layer_top(), HIDDEN_X, WIDE_Y, WIDE_W, WIDE_H);
    lv_obj_clear_flag(g_pill, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_flag(g_pill, LV_OBJ_FLAG_HIDDEN);
    lv_obj_set_style_bg_color(g_pill, lv_color_hex(0xFAF9FC), 0);
    lv_obj_set_style_bg_opa(g_pill, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(g_pill, WIDE_R, 0);
    lv_obj_set_style_border_width(g_pill, 0, 0);
    lv_obj_set_style_shadow_width(g_pill, 22, 0);
    lv_obj_set_style_shadow_color(g_pill, lv_color_hex(0x2B2142), 0);
    lv_obj_set_style_shadow_opa(g_pill, 48, 0);

    g_track = h_obj(g_pill, INNER_PAD_X, INNER_PAD_Y, INNER_W, INNER_H);
    lv_obj_clear_flag(g_track, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_bg_color(g_track, lv_color_hex(LIGHT_SELECTED), 0);
    lv_obj_set_style_bg_opa(g_track, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(g_track, INNER_R, 0);
    lv_obj_set_style_clip_corner(g_track, true, 0);

    g_fill = h_obj(g_track, 0, INNER_H / 2, INNER_W, INNER_H / 2);
    lv_obj_clear_flag(g_fill, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_bg_color(g_fill, lv_color_hex(LIGHT_PRIMARY), 0);
    lv_obj_set_style_bg_opa(g_fill, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(g_fill, INNER_R, 0);

    g_icon = shelf_icon_create(g_pill, "volume_up", (WIDE_W - 22) / 2, WIDE_H - 52, 22);
    lv_obj_clear_flag(g_icon, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_image_recolor(g_icon, lv_color_hex(LIGHT_PRIMARY), 0);
    lv_obj_set_style_image_recolor_opa(g_icon, LV_OPA_COVER, 0);

    g_pct = lv_label_create(g_pill);
    lv_label_set_text(g_pct, "50");
    if (g_font_12) lv_obj_set_style_text_font(g_pct, g_font_12, 0);
    lv_obj_set_style_text_color(g_pct, lv_color_hex(LIGHT_INK), 0);
    lv_obj_set_style_text_align(g_pct, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_pos(g_pct, 0, WIDE_H - 28);
    lv_obj_set_width(g_pct, WIDE_W);
    lv_obj_clear_flag(g_pct, LV_OBJ_FLAG_CLICKABLE);

    g_touch_zone = h_obj(lv_layer_top(), SHELF_W - 76, WIDE_Y - 12, 76, WIDE_H + 24);
    lv_obj_add_flag(g_touch_zone, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_HIDDEN);
    lv_obj_clear_flag(g_touch_zone, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_set_style_bg_opa(g_touch_zone, LV_OPA_TRANSP, 0);
    lv_obj_add_event_cb(g_touch_zone, touch_zone_cb, LV_EVENT_PRESSED, NULL);
    lv_obj_add_event_cb(g_touch_zone, touch_zone_cb, LV_EVENT_PRESSING, NULL);
    lv_obj_add_event_cb(g_touch_zone, touch_zone_cb, LV_EVENT_RELEASED, NULL);
    lv_obj_add_event_cb(g_touch_zone, touch_zone_cb, LV_EVENT_PRESS_LOST, NULL);
    shelf_vol_hud_refresh_theme();
}

void shelf_vol_hud_refresh_theme(void)
{
    if (!g_pill) return;
    bool dark = shelf_ui_dark_mode();
    lv_obj_set_style_bg_color(g_pill, lv_color_hex(dark ? 0x231F2E : 0xFAF9FC), 0);
    if (g_track) lv_obj_set_style_bg_color(g_track, lv_color_hex(LIGHT_SELECTED), 0);
    if (g_fill) lv_obj_set_style_bg_color(g_fill, lv_color_hex(LIGHT_PRIMARY), 0);
    if (g_icon) lv_obj_set_style_image_recolor(g_icon, lv_color_hex(dark ? LIGHT_ACCENT : LIGHT_PRIMARY), 0);
    if (g_pct) lv_obj_set_style_text_color(g_pct, lv_color_hex(LIGHT_INK), 0);
}

void shelf_vol_hud_on_key(int volume_pct)
{
    if (!g_pill) shelf_vol_hud_init();
    if (volume_pct < 0) volume_pct = 0;
    if (volume_pct > 100) volume_pct = 100;
    g_volume = volume_pct;

    lv_obj_remove_flag(g_backdrop, LV_OBJ_FLAG_HIDDEN);
    lv_obj_remove_flag(g_pill, LV_OBJ_FLAG_HIDDEN);
    lv_obj_remove_flag(g_touch_zone, LV_OBJ_FLAG_HIDDEN);
    hud_raise_layers();

    if (g_state == HUD_HIDDEN || g_state == HUD_RETRACTING) {
        lv_anim_delete(g_pill, collapse_exec);
        lv_anim_delete(g_pill, x_exec);
        g_state = HUD_WIDE;
        hud_apply_collapse(0);
        lv_anim_t a;
        lv_anim_init(&a);
        lv_anim_set_var(&a, g_pill);
        lv_anim_set_values(&a, HIDDEN_X, WIDE_X);
        lv_anim_set_time(&a, 240);
        lv_anim_set_path_cb(&a, lv_anim_path_overshoot);
        lv_anim_set_exec_cb(&a, x_exec);
        lv_anim_start(&a);
    } else if (g_state == HUD_WIDE) {
        /* Smoothly collapse inner track in-place while white shell melts away. */
        g_state = HUD_THIN;
        hud_anim_collapse(1000, 220, lv_anim_path_ease_out);
    } else {
        hud_apply_collapse(g_collapse_t);
    }
    hud_restart_timer();
}

void shelf_vol_hud_dismiss(void)
{
    if (!g_pill || g_state == HUD_HIDDEN || g_state == HUD_RETRACTING) return;
    hud_stop_timer();
    g_state = HUD_RETRACTING;
    lv_anim_delete(g_pill, collapse_exec);
    lv_anim_delete(g_pill, x_exec);
    int cur_x = lv_obj_get_x(g_pill);
    lv_anim_t nudge;
    lv_anim_init(&nudge);
    lv_anim_set_var(&nudge, g_pill);
    lv_anim_set_values(&nudge, cur_x, cur_x - 6);
    lv_anim_set_time(&nudge, 70);
    lv_anim_set_path_cb(&nudge, lv_anim_path_ease_out);
    lv_anim_set_exec_cb(&nudge, x_exec);
    lv_anim_set_completed_cb(&nudge, retract_phase2_start);
    lv_anim_start(&nudge);
}

#ifdef HOST_PREVIEW
void shelf_vol_hud_preview(int state, int volume_pct)
{
    if (!g_pill) shelf_vol_hud_init();
    hud_stop_timer();
    lv_anim_delete(g_pill, collapse_exec);
    lv_anim_delete(g_pill, x_exec);
    if (volume_pct < 0) volume_pct = 0;
    if (volume_pct > 100) volume_pct = 100;
    g_volume = volume_pct;
    if (state <= 0) {
        g_state = HUD_HIDDEN;
        lv_obj_add_flag(g_backdrop, LV_OBJ_FLAG_HIDDEN);
        lv_obj_add_flag(g_pill, LV_OBJ_FLAG_HIDDEN);
        lv_obj_add_flag(g_touch_zone, LV_OBJ_FLAG_HIDDEN);
        return;
    }
    lv_obj_remove_flag(g_backdrop, LV_OBJ_FLAG_HIDDEN);
    lv_obj_remove_flag(g_pill, LV_OBJ_FLAG_HIDDEN);
    lv_obj_remove_flag(g_touch_zone, LV_OBJ_FLAG_HIDDEN);
    hud_raise_layers();
    if (state == 1) {
        g_state = HUD_WIDE;
        hud_apply_collapse(0);
    } else if (state == 3) {
        g_state = HUD_THIN;
        hud_apply_collapse(500);
    } else {
        g_state = HUD_THIN;
        hud_apply_collapse(1000);
    }
}
#endif
