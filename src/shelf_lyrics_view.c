#include "shelf_lyrics_view.h"
#include "shelf_ui_config.h"
#include "shelf.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define LV_LYR_MAX_ITEMS 384
#define LV_LYR_RETURN_MS 3000u

typedef struct {
    lv_obj_t * row;
    lv_obj_t * labels[SHELF_LYRIC_MAX_SUB];
    int sub_count;
    uint64_t time_ms;
} lyr_item_t;

struct shelf_lyrics_view {
    lv_obj_t * list;
    lv_obj_t * empty_lbl;
    lyr_item_t * items;
    int item_count;
    int item_cap;
    int src_consumed; /* How many lines from source shelf_lyrics_t have been appended */
    bool synced;
    char key[800];
    unsigned cfg_rev;

    lv_color_t active_color;
    lv_color_t normal_color;
    lv_text_align_t align;
    bool large_mode;

    int active_idx;
    int prev_active_idx;
    bool user_browsing;
    bool programmatic_scroll;
    bool deleted;

    lv_timer_t * return_timer;
    shelf_lyrics_seek_cb_t on_seek;
    void * on_seek_user;
};

static lv_font_t * f_pick(lv_font_t * preferred, lv_font_t * fb1, lv_font_t * fb2)
{
    if (preferred) return preferred;
    if (fb1) return fb1;
    return fb2 ? fb2 : g_font_14;
}

void shelf_lyrics_view_pick_fonts(int size_level, bool large_mode, bool sub_smaller,
                                  lv_font_t ** out_pri_active,
                                  lv_font_t ** out_pri_inactive,
                                  lv_font_t ** out_sub_active,
                                  lv_font_t ** out_sub_inactive)
{
    if (size_level < 0) size_level = 0;
    if (size_level > 4) size_level = 4;

    lv_font_t * pa, * pi, * sa, * si;
    switch (size_level) {
    case 0: /* 极小 */
        pi = f_pick(g_font_14, g_font_12, g_font_18);
        pa = f_pick(g_font_18, g_font_14, g_font_24);
        si = f_pick(g_font_12, g_font_14, g_font_14);
        sa = f_pick(g_font_14, g_font_12, g_font_18);
        break;
    case 1: /* 小 */
        pi = f_pick(g_font_14, g_font_18, g_font_12);
        pa = f_pick(g_font_24, g_font_18, g_font_14);
        si = f_pick(g_font_12, g_font_14, g_font_14);
        sa = f_pick(g_font_14, g_font_18, g_font_12);
        break;
    case 3: /* 大 */
        pi = f_pick(g_font_24, g_font_18, g_font_14);
        pa = large_mode ? f_pick(g_font_30, g_font_24, g_font_18)
                        : f_pick(g_font_30, g_font_24, g_font_18);
        si = f_pick(g_font_18, g_font_14, g_font_12);
        sa = f_pick(g_font_24, g_font_18, g_font_14);
        break;
    case 4: /* 特大 */
        pi = f_pick(g_font_24, g_font_18, g_font_14);
        pa = large_mode ? f_pick(g_font_40, g_font_30, g_font_24)
                        : f_pick(g_font_30, g_font_24, g_font_18);
        si = f_pick(g_font_18, g_font_14, g_font_12);
        sa = f_pick(g_font_24, g_font_18, g_font_14);
        break;
    case 2: /* 标准 */
    default:
        pi = f_pick(g_font_18, g_font_14, g_font_12);
        pa = large_mode ? f_pick(g_font_30, g_font_24, g_font_18)
                        : f_pick(g_font_24, g_font_18, g_font_14);
        si = f_pick(g_font_14, g_font_12, g_font_18);
        sa = f_pick(g_font_18, g_font_14, g_font_12);
        break;
    }

    if (!sub_smaller) {
        si = pi;
        sa = pa;
    }
    if (out_pri_active) *out_pri_active = pa;
    if (out_pri_inactive) *out_pri_inactive = pi;
    if (out_sub_active) *out_sub_active = sa;
    if (out_sub_inactive) *out_sub_inactive = si;
}

static void apply_item_visual(shelf_lyrics_view_t * v, int idx, int32_t t_1000)
{
    if (!v || idx < 0 || idx >= v->item_count) return;
    lyr_item_t * it = &v->items[idx];
    if (!it->row) return;
    if (t_1000 < 0) t_1000 = 0;
    if (t_1000 > 1000) t_1000 = 1000;

    bool prev_prog = v->programmatic_scroll;
    v->programmatic_scroll = true;

    int32_t pad_v = 6 + (t_1000 * 6) / 1000;
    if (lv_obj_get_style_pad_top(it->row, LV_PART_MAIN) != pad_v) {
        lv_obj_set_style_pad_top(it->row, pad_v, 0);
        lv_obj_set_style_pad_bottom(it->row, pad_v, 0);
    }

    int sz = shelf_ui_lyrics_size();
    bool sub_sm = shelf_ui_lyrics_sub_smaller();
    lv_font_t * f_pa, * f_pi, * f_sa, * f_si;
    shelf_lyrics_view_pick_fonts(sz, v->large_mode, sub_sm, &f_pa, &f_pi, &f_sa, &f_si);

    lv_font_t * f_mid = (sz >= 2 && g_font_24) ? g_font_24 : f_pa;
    lv_font_t * f_pri;
    if (t_1000 >= 650) f_pri = f_pa;
    else if (t_1000 >= 280) f_pri = f_mid;
    else f_pri = f_pi;

    lv_font_t * f_sub = (t_1000 >= 450) ? f_sa : f_si;
    if (!sub_sm) f_sub = f_pri;

    lv_opa_t opa_pri = (lv_opa_t) (118 + ((255 - 118) * t_1000) / 1000);
    lv_opa_t opa_sub = (lv_opa_t) (84 + ((218 - 84) * t_1000) / 1000);
    lv_color_t col = (t_1000 >= 300) ? v->active_color : v->normal_color;
    uint32_t col_u32 = lv_color_to_u32(col);

    for (int s = 0; s < it->sub_count; s++) {
        lv_obj_t * lbl = it->labels[s];
        if (!lbl) continue;
        lv_font_t * want_f = (s == 0) ? f_pri : f_sub;
        lv_opa_t want_opa = (s == 0) ? opa_pri : opa_sub;
        if (lv_obj_get_style_text_font(lbl, LV_PART_MAIN) != want_f)
            lv_obj_set_style_text_font(lbl, want_f, 0);
        if (lv_color_to_u32(lv_obj_get_style_text_color(lbl, LV_PART_MAIN)) != col_u32)
            lv_obj_set_style_text_color(lbl, col, 0);
        if (lv_obj_get_style_text_opa(lbl, LV_PART_MAIN) != want_opa)
            lv_obj_set_style_text_opa(lbl, want_opa, 0);
        if (lv_obj_get_style_text_align(lbl, LV_PART_MAIN) != v->align)
            lv_obj_set_style_text_align(lbl, v->align, 0);
    }

    v->programmatic_scroll = prev_prog;
}

static void scroll_anim_exec(void * var, int32_t val)
{
    shelf_lyrics_view_t * v = (shelf_lyrics_view_t *) var;
    if (!v || v->deleted || !v->list) return;
    v->programmatic_scroll = true;
    lv_obj_scroll_to_y(v->list, val, LV_ANIM_OFF);
    v->programmatic_scroll = false;
}

static void highlight_anim_exec(void * var, int32_t val)
{
    shelf_lyrics_view_t * v = (shelf_lyrics_view_t *) var;
    if (!v || v->deleted || !v->list) return;
    if (v->prev_active_idx >= 0 && v->prev_active_idx != v->active_idx)
        apply_item_visual(v, v->prev_active_idx, 1000 - val);
    if (v->active_idx >= 0)
        apply_item_visual(v, v->active_idx, val);
}

static void scroll_to_active(shelf_lyrics_view_t * v, bool animate, bool slow_return);

static void highlight_anim_done_cb(lv_anim_t * a)
{
    shelf_lyrics_view_t * v = (shelf_lyrics_view_t *) a->var;
    if (!v || v->deleted || !v->list || v->user_browsing || v->active_idx < 0) return;
    /* Re-verify target after font-size wrapping height has settled. */
    scroll_to_active(v, true, false);
}

static int32_t compute_target_scroll_y(shelf_lyrics_view_t * v, int idx)
{
    if (!v || !v->list || idx < 0 || idx >= v->item_count) return 0;
    lyr_item_t * it = &v->items[idx];
    if (!it->row) return 0;
    bool prev_prog = v->programmatic_scroll;
    v->programmatic_scroll = true;
    lv_obj_update_layout(v->list);
    v->programmatic_scroll = prev_prog;
    int32_t vh = lv_obj_get_height(v->list);
    if (vh <= 0) vh = 500;
    int32_t iy = lv_obj_get_y(it->row);
    int32_t ih = lv_obj_get_height(it->row);
    int32_t pad_top = lv_obj_get_style_pad_top(v->list, 0);
    int32_t focus_y = vh * 33 / 100;
    int32_t target = iy + pad_top + ih / 2 - focus_y;
    if (target < 0) target = 0;
    int32_t bottom_avail = lv_obj_get_scroll_bottom(v->list) + lv_obj_get_scroll_y(v->list);
    if (bottom_avail < 0) bottom_avail = 0;
    if (target > bottom_avail) target = bottom_avail;
    return target;
}

static void scroll_to_active(shelf_lyrics_view_t * v, bool animate, bool slow_return)
{
    if (!v || v->deleted || !v->list || v->active_idx < 0 || v->active_idx >= v->item_count)
        return;
    lv_anim_delete(v, scroll_anim_exec);
    int32_t cur = lv_obj_get_scroll_y(v->list);
    int32_t dst = compute_target_scroll_y(v, v->active_idx);
    if (!animate || abs(dst - cur) <= 2) {
        scroll_anim_exec(v, dst);
        return;
    }
    lv_anim_t a;
    lv_anim_init(&a);
    lv_anim_set_var(&a, v);
    lv_anim_set_values(&a, cur, dst);
    lv_anim_set_duration(&a, slow_return ? 760 : 520);
    lv_anim_set_path_cb(&a, slow_return ? lv_anim_path_ease_in_out : lv_anim_path_overshoot);
    lv_anim_set_exec_cb(&a, scroll_anim_exec);
    lv_anim_start(&a);
}

static void cancel_return_timer(shelf_lyrics_view_t * v)
{
    if (v && v->return_timer) {
        lv_timer_delete(v->return_timer);
        v->return_timer = NULL;
    }
}

static void return_timer_cb(lv_timer_t * t)
{
    shelf_lyrics_view_t * v = (shelf_lyrics_view_t *) lv_timer_get_user_data(t);
    if (!v) return;
    v->return_timer = NULL;
    if (v->deleted || !v->list) return;
    v->user_browsing = false;
    scroll_to_active(v, true, true);
}

static void arm_return_timer(shelf_lyrics_view_t * v)
{
    if (!v || v->deleted) return;
    if (v->return_timer) {
        lv_timer_reset(v->return_timer);
        return;
    }
    v->return_timer = lv_timer_create(return_timer_cb, LV_LYR_RETURN_MS, v);
    if (v->return_timer) lv_timer_set_repeat_count(v->return_timer, 1);
}

static void list_scroll_cb(lv_event_t * e)
{
    shelf_lyrics_view_t * v = (shelf_lyrics_view_t *) lv_event_get_user_data(e);
    if (!v || v->deleted || v->programmatic_scroll) return;
    lv_event_code_t code = lv_event_get_code(e);
    if (code == LV_EVENT_SCROLL_BEGIN) {
        /* Only genuine user touch drags enter manual browsing mode; ignore
         * internal LVGL layout readjustments (e.g. from font wrap changes)
         * which previously froze auto-scroll for 3 seconds at a time! */
        if (lv_indev_active() == NULL) return;
        lv_anim_delete(v, scroll_anim_exec);
        v->user_browsing = true;
        arm_return_timer(v);
    } else if (code == LV_EVENT_SCROLL || code == LV_EVENT_SCROLL_END) {
        if (v->user_browsing) arm_return_timer(v);
    }
}

static void item_click_cb(lv_event_t * e)
{
    shelf_lyrics_view_t * v = (shelf_lyrics_view_t *) lv_event_get_user_data(e);
    if (!v || v->deleted || !v->list) return;
    lv_obj_t * row = lv_event_get_current_target(e);
    int idx = -1;
    for (int i = 0; i < v->item_count; i++) {
        if (v->items[i].row == row) { idx = i; break; }
    }
    if (idx < 0) return;

    lv_event_stop_bubbling(e);
    cancel_return_timer(v);
    v->user_browsing = false;

    int prev = v->active_idx;
    if (prev >= 0 && prev != idx) apply_item_visual(v, prev, 0);
    v->prev_active_idx = prev;
    v->active_idx = idx;
    apply_item_visual(v, idx, 1000);
    scroll_to_active(v, true, false);

    if (v->synced && v->on_seek)
        v->on_seek(v->on_seek_user, v->items[idx].time_ms);
}

static void list_delete_cb(lv_event_t * e)
{
    shelf_lyrics_view_t * v = (shelf_lyrics_view_t *) lv_event_get_user_data(e);
    if (!v) return;
    v->deleted = true;
    lv_anim_delete(v, scroll_anim_exec);
    lv_anim_delete(v, highlight_anim_exec);
    cancel_return_timer(v);
    v->list = NULL;
    v->empty_lbl = NULL;
}

static void clear_items(shelf_lyrics_view_t * v)
{
    if (!v) return;
    lv_anim_delete(v, scroll_anim_exec);
    lv_anim_delete(v, highlight_anim_exec);
    cancel_return_timer(v);
    v->user_browsing = false;
    v->active_idx = -1;
    v->prev_active_idx = -1;
    v->src_consumed = 0;
    if (v->list) {
        lv_obj_clean(v->list);
        v->empty_lbl = NULL;
    }
    free(v->items);
    v->items = NULL;
    v->item_count = 0;
    v->item_cap = 0;
}

static void update_list_padding(shelf_lyrics_view_t * v)
{
    if (!v || !v->list) return;
    int32_t h = lv_obj_get_height(v->list);
    if (h <= 0) h = 420;
    lv_obj_set_style_pad_top(v->list, h * 30 / 100, 0);
    lv_obj_set_style_pad_bottom(v->list, h * 54 / 100, 0);
}

static bool append_lyric_line(shelf_lyrics_view_t * v, const shelf_lyric_line_t * ln)
{
    if (!v || !v->list || !ln || v->item_count >= LV_LYR_MAX_ITEMS) return false;
    int sc = ln->sub_count;
    const char * fallback_sub[1];
    const char * const * subs = (const char * const *) ln->sub;
    if (sc <= 0) {
        fallback_sub[0] = ln->text ? ln->text : "";
        subs = fallback_sub;
        sc = 1;
    }
    if (sc > SHELF_LYRIC_MAX_SUB) sc = SHELF_LYRIC_MAX_SUB;

    bool has_text = false;
    for (int s = 0; s < sc; s++) {
        if (subs[s] && subs[s][0]) { has_text = true; break; }
    }
    if (!has_text) return false;

    if (v->empty_lbl) {
        lv_obj_delete(v->empty_lbl);
        v->empty_lbl = NULL;
    }

    if (v->item_count >= v->item_cap) {
        int nc = v->item_cap ? v->item_cap * 2 : 32;
        if (nc > LV_LYR_MAX_ITEMS) nc = LV_LYR_MAX_ITEMS;
        lyr_item_t * bigger = (lyr_item_t *) realloc(v->items, (size_t) nc * sizeof(lyr_item_t));
        if (!bigger) return false;
        memset(bigger + v->item_cap, 0, (size_t) (nc - v->item_cap) * sizeof(lyr_item_t));
        v->items = bigger;
        v->item_cap = nc;
    }

    int idx = v->item_count;
    lyr_item_t * it = &v->items[idx];
    memset(it, 0, sizeof(*it));
    it->time_ms = ln->time_ms;
    it->sub_count = sc;

    lv_obj_t * row = lv_obj_create(v->list);
    lv_obj_remove_style_all(row);
    lv_obj_set_width(row, lv_pct(100));
    lv_obj_set_height(row, LV_SIZE_CONTENT);
    lv_obj_set_style_bg_color(row, lv_color_white(), LV_STATE_PRESSED);
    lv_obj_set_style_bg_opa(row, 28, LV_STATE_PRESSED);
    lv_obj_set_style_radius(row, 14, 0);
    lv_obj_set_style_pad_left(row, 8, 0);
    lv_obj_set_style_pad_right(row, 8, 0);
    lv_obj_set_style_pad_top(row, 6, 0);
    lv_obj_set_style_pad_bottom(row, 6, 0);
    lv_obj_set_style_pad_row(row, 5, 0);
    lv_obj_set_layout(row, LV_LAYOUT_FLEX);
    lv_obj_set_flex_flow(row, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(row, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START);
    lv_obj_clear_flag(row, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_add_flag(row, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLL_CHAIN_VER);
    lv_obj_add_event_cb(row, item_click_cb, LV_EVENT_SHORT_CLICKED, v);
    it->row = row;

    for (int s = 0; s < sc; s++) {
        if (!subs[s] || !subs[s][0]) continue;
        lv_obj_t * lbl = lv_label_create(row);
        lv_label_set_text(lbl, subs[s]);
        lv_label_set_long_mode(lbl, LV_LABEL_LONG_MODE_WRAP);
        lv_obj_set_width(lbl, lv_pct(100));
        lv_obj_set_height(lbl, LV_SIZE_CONTENT);
        lv_obj_set_style_text_line_space(lbl, 4, 0);
        lv_obj_clear_flag(lbl, LV_OBJ_FLAG_CLICKABLE);
        it->labels[s] = lbl;
    }
    v->item_count = idx + 1;
    apply_item_visual(v, idx, 0);
    return true;
}

shelf_lyrics_view_t * shelf_lyrics_view_create(lv_obj_t * parent,
                                               int x, int y, int w, int h,
                                               shelf_lyrics_seek_cb_t on_seek,
                                               void * on_seek_user)
{
    if (!parent) return NULL;
    shelf_lyrics_view_t * v = (shelf_lyrics_view_t *) calloc(1, sizeof(*v));
    if (!v) return NULL;
    v->active_color = lv_color_white();
    v->normal_color = lv_color_hex(0xD8DCE6);
    v->align = LV_TEXT_ALIGN_LEFT;
    v->large_mode = (h >= 460);
    v->active_idx = -1;
    v->prev_active_idx = -1;
    v->cfg_rev = shelf_ui_lyrics_config_rev();
    v->on_seek = on_seek;
    v->on_seek_user = on_seek_user;

    lv_obj_t * list = lv_obj_create(parent);
    lv_obj_remove_style_all(list);
    lv_obj_set_pos(list, x, y);
    lv_obj_set_size(list, w, h);
    lv_obj_set_style_bg_opa(list, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(list, 0, 0);
    lv_obj_set_style_pad_left(list, 12, 0);
    lv_obj_set_style_pad_right(list, 12, 0);
    lv_obj_set_style_pad_row(list, 14, 0);
    lv_obj_set_layout(list, LV_LAYOUT_FLEX);
    lv_obj_set_flex_flow(list, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(list, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START);
    lv_obj_add_flag(list, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_SCROLL_ELASTIC |
                          LV_OBJ_FLAG_SCROLL_MOMENTUM);
    lv_obj_clear_flag(list, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_set_scroll_dir(list, LV_DIR_VER);
    lv_obj_set_scrollbar_mode(list, LV_SCROLLBAR_MODE_OFF);
    lv_obj_add_event_cb(list, list_scroll_cb, LV_EVENT_SCROLL_BEGIN, v);
    lv_obj_add_event_cb(list, list_scroll_cb, LV_EVENT_SCROLL, v);
    lv_obj_add_event_cb(list, list_scroll_cb, LV_EVENT_SCROLL_END, v);
    lv_obj_add_event_cb(list, list_delete_cb, LV_EVENT_DELETE, v);

    v->list = list;
    update_list_padding(v);
    return v;
}

void shelf_lyrics_view_destroy(shelf_lyrics_view_t * v)
{
    if (!v) return;
    lv_anim_delete(v, scroll_anim_exec);
    lv_anim_delete(v, highlight_anim_exec);
    cancel_return_timer(v);
    if (v->list && !v->deleted) {
        lv_obj_remove_event_cb_with_user_data(v->list, list_delete_cb, v);
        lv_obj_delete(v->list);
    }
    free(v->items);
    free(v);
}

lv_obj_t * shelf_lyrics_view_obj(shelf_lyrics_view_t * v)
{
    return v ? v->list : NULL;
}

void shelf_lyrics_view_set_geometry(shelf_lyrics_view_t * v, int x, int y, int w, int h)
{
    if (!v || v->deleted || !v->list) return;
    lv_obj_set_pos(v->list, x, y);
    lv_obj_set_size(v->list, w, h);
    update_list_padding(v);
}

void shelf_lyrics_view_set_style(shelf_lyrics_view_t * v,
                                 lv_color_t active_color,
                                 lv_color_t normal_color,
                                 lv_text_align_t align,
                                 bool large_mode)
{
    if (!v || v->deleted) return;
    unsigned rev = shelf_ui_lyrics_config_rev();
    bool changed = (lv_color_to_u32(v->active_color) != lv_color_to_u32(active_color) ||
                    lv_color_to_u32(v->normal_color) != lv_color_to_u32(normal_color) ||
                    v->align != align || v->large_mode != large_mode ||
                    v->cfg_rev != rev);
    v->active_color = active_color;
    v->normal_color = normal_color;
    v->align = align;
    v->large_mode = large_mode;
    v->cfg_rev = rev;
    if (!changed) return;
    for (int i = 0; i < v->item_count; i++)
        apply_item_visual(v, i, i == v->active_idx ? 1000 : 0);
    if (v->empty_lbl) lv_obj_set_style_text_color(v->empty_lbl, v->normal_color, 0);
}

void shelf_lyrics_view_set_lyrics(shelf_lyrics_view_t * v,
                                  const shelf_lyrics_t * lyrics,
                                  const char * key,
                                  const char * empty_msg)
{
    if (!v || v->deleted || !v->list) return;
    const char * k = key ? key : "";
    unsigned rev = shelf_ui_lyrics_config_rev();

    /* Same stream/track key and same settings rev:
     * If source lyrics grew (live Bluetooth lyric stream!), INCREMENTALLY append
     * only the newly arrived lines WITHOUT clearing or resetting scroll_y! */
    if (strcmp(v->key, k) == 0 && v->cfg_rev == rev) {
        if (lyrics && lyrics->count > v->src_consumed) {
            int n = lyrics->count;
            if (n > LV_LYR_MAX_ITEMS) n = LV_LYR_MAX_ITEMS;
            /* Sync updated timestamps on already-built rows first */
            for (int i = 0; i < v->item_count && i < n; i++)
                v->items[i].time_ms = lyrics->lines[i].time_ms;
            for (int i = v->src_consumed; i < n; i++)
                append_lyric_line(v, &lyrics->lines[i]);
            v->src_consumed = n;
            v->synced = lyrics->synced;
            return;
        }
        if ((lyrics && lyrics->count > 0 && v->item_count > 0 && lyrics->count == v->src_consumed) ||
            ((!lyrics || lyrics->count == 0) && v->item_count == 0 && v->empty_lbl)) {
            /* Keep timestamps in sync for BT live stream */
            if (lyrics && lyrics->count == v->item_count) {
                for (int i = 0; i < v->item_count; i++)
                    v->items[i].time_ms = lyrics->lines[i].time_ms;
            }
            return;
        }
    }

    snprintf(v->key, sizeof(v->key), "%s", k);
    v->cfg_rev = rev;
    clear_items(v);
    v->synced = lyrics ? lyrics->synced : false;

    if (!lyrics || lyrics->count <= 0) {
        lv_obj_t * lbl = lv_label_create(v->list);
        lv_label_set_text(lbl, empty_msg && empty_msg[0] ? empty_msg : "暂无歌词");
        if (g_font_18) lv_obj_set_style_text_font(lbl, g_font_18, 0);
        else if (g_font_14) lv_obj_set_style_text_font(lbl, g_font_14, 0);
        lv_obj_set_style_text_color(lbl, v->normal_color, 0);
        lv_obj_set_style_text_opa(lbl, 165, 0);
        lv_obj_set_width(lbl, lv_pct(100));
        lv_obj_set_style_text_align(lbl, LV_TEXT_ALIGN_CENTER, 0);
        v->empty_lbl = lbl;
        return;
    }

    int n = lyrics->count;
    if (n > LV_LYR_MAX_ITEMS) n = LV_LYR_MAX_ITEMS;
    for (int i = 0; i < n; i++)
        append_lyric_line(v, &lyrics->lines[i]);
    v->src_consumed = n;
    v->active_idx = -1;
    v->prev_active_idx = -1;
    scroll_anim_exec(v, 0);
}

void shelf_lyrics_view_update_pos(shelf_lyrics_view_t * v,
                                  const shelf_lyrics_t * lyrics,
                                  uint64_t pos_ms,
                                  bool animate)
{
    if (!v || v->deleted || !v->list || !lyrics || v->item_count <= 0 || !v->synced) return;

    int lo = 0, hi = v->item_count - 1, found = -1;
    while (lo <= hi) {
        int mid = (lo + hi) / 2;
        if (v->items[mid].time_ms <= pos_ms) {
            found = mid;
            lo = mid + 1;
        } else {
            hi = mid - 1;
        }
    }
    /* Keep found == -1 during song intro (before items[0].time_ms) so the
     * first lyric line is NOT highlighted prematurely. */
    if (found == v->active_idx) return;

    lv_anim_delete(v, highlight_anim_exec);
    if (v->prev_active_idx >= 0 && v->prev_active_idx != found &&
        v->prev_active_idx != v->active_idx) {
        apply_item_visual(v, v->prev_active_idx, 0);
    }
    v->prev_active_idx = v->active_idx;
    v->active_idx = found;

    if (found < 0) {
        if (v->prev_active_idx >= 0) apply_item_visual(v, v->prev_active_idx, 0);
        if (!v->user_browsing) scroll_anim_exec(v, 0);
        return;
    }

    if (animate && !lv_obj_has_flag(v->list, LV_OBJ_FLAG_HIDDEN)) {
        lv_anim_t ha;
        lv_anim_init(&ha);
        lv_anim_set_var(&ha, v);
        lv_anim_set_values(&ha, 0, 1000);
        lv_anim_set_duration(&ha, 340);
        lv_anim_set_path_cb(&ha, lv_anim_path_ease_out);
        lv_anim_set_exec_cb(&ha, highlight_anim_exec);
        lv_anim_set_completed_cb(&ha, highlight_anim_done_cb);
        lv_anim_start(&ha);
    } else {
        if (v->prev_active_idx >= 0 && v->prev_active_idx != v->active_idx)
            apply_item_visual(v, v->prev_active_idx, 0);
        apply_item_visual(v, v->active_idx, 1000);
    }

    if (!v->user_browsing) {
        scroll_to_active(v, animate, false);
    }
}

void shelf_lyrics_view_recenter(shelf_lyrics_view_t * v, bool animate)
{
    if (!v || v->deleted || !v->list) return;
    cancel_return_timer(v);
    v->user_browsing = false;
    update_list_padding(v);
    if (v->active_idx >= 0) {
        apply_item_visual(v, v->active_idx, 1000);
        scroll_to_active(v, animate, false);
    }
}

bool shelf_lyrics_view_is_browsing(const shelf_lyrics_view_t * v)
{
    return v && !v->deleted && v->user_browsing;
}
