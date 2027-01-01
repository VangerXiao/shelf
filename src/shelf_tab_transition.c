#include "shelf_tab_transition.h"
#include "shelf_light.h"
#include "shelf_ui_config.h"
#include "misc/cache/instance/lv_image_cache.h"

#include <stdlib.h>
#include <string.h>

static void tab_x_exec(void * var, int32_t value)
{
    lv_obj_set_x((lv_obj_t *) var, value);
}

static void tab_y_exec(void * var, int32_t value)
{
    lv_obj_set_y((lv_obj_t *) var, value);
}

static void tab_snapshot_clear(shelf_tab_transition_t * t)
{
    if (!t) return;
    if (t->snap_img) {
        lv_obj_delete(t->snap_img);
        t->snap_img = NULL;
    }
    if (t->snap_dsc) {
        lv_image_cache_drop(t->snap_dsc);
        free(t->snap_dsc);
        t->snap_dsc = NULL;
    }
    if (t->snap_buf) {
        lv_draw_buf_destroy(t->snap_buf);
        t->snap_buf = NULL;
    }
}

static void tab_anim_done(lv_anim_t * a)
{
    shelf_tab_transition_t * t = (shelf_tab_transition_t *) lv_anim_get_user_data(a);
    lv_obj_t * content = (lv_obj_t *) a->var;
    if (content) {
        lv_obj_set_x(content, 0);
        lv_obj_set_y(content, 0);
    }
    tab_snapshot_clear(t);
}

void shelf_tab_transition_cancel(shelf_tab_transition_t * t, lv_obj_t * content)
{
    if (content) {
        lv_anim_delete(content, tab_x_exec);
        lv_anim_delete(content, tab_y_exec);
        lv_obj_set_x(content, 0);
        lv_obj_set_y(content, 0);
    }
    tab_snapshot_clear(t);
}

void shelf_tab_transition_prepare(shelf_tab_transition_t * t, lv_obj_t * content)
{
    if (!t) return;
    shelf_tab_transition_cancel(t, content);
    if (!content) return;
    if (shelf_ui_transition_style() != SHELF_UI_TRANSITION_HORIZONTAL_SMOOTH)
        return;

    lv_obj_set_style_bg_color(content, lv_color_hex(LIGHT_BG), 0);
    lv_obj_set_style_bg_opa(content, LV_OPA_COVER, 0);
    lv_draw_buf_t * buf = lv_snapshot_take(content, LV_COLOR_FORMAT_RGB565);
    lv_obj_set_style_bg_opa(content, LV_OPA_TRANSP, 0);
    if (!buf) return;

    lv_image_dsc_t * dsc = (lv_image_dsc_t *) calloc(1, sizeof(*dsc));
    if (!dsc) {
        lv_draw_buf_destroy(buf);
        return;
    }
    dsc->header = buf->header;
    dsc->header.flags = 0;
    dsc->data_size = buf->data_size;
    dsc->data = buf->data;

    lv_obj_t * parent = lv_obj_get_parent(content);
    if (!parent) {
        lv_draw_buf_destroy(buf);
        free(dsc);
        return;
    }
    lv_obj_t * img = lv_image_create(parent);
    lv_obj_clear_flag(img, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_pos(img, 0, 0);
    lv_obj_set_size(img, buf->header.w, buf->header.h);
    lv_image_set_src(img, dsc);
    /* Keep the old-frame snapshot behind the live content and fixed bars. */
    lv_obj_move_to_index(img, 0);
    t->snap_img = img;
    t->snap_buf = buf;
    t->snap_dsc = dsc;
}

void shelf_tab_transition_enter(shelf_tab_transition_t * t, lv_obj_t * content, int dir)
{
    if (!t || !content) return;
    lv_anim_delete(content, tab_x_exec);
    lv_anim_delete(content, tab_y_exec);
    lv_obj_set_x(content, 0);
    lv_obj_set_y(content, 0);

    int style = shelf_ui_transition_style();
    if (style == SHELF_UI_TRANSITION_HORIZONTAL_SMOOTH && t->snap_img) {
        int d = dir < 0 ? -1 : 1;
        lv_obj_set_x(content, d * SHELF_W);
        lv_obj_set_x(t->snap_img, 0);

        lv_anim_t old;
        lv_anim_init(&old);
        lv_anim_set_var(&old, t->snap_img);
        lv_anim_set_values(&old, 0, -d * SHELF_W);
        lv_anim_set_duration(&old, 340);
        lv_anim_set_path_cb(&old, lv_anim_path_ease_in_out);
        lv_anim_set_exec_cb(&old, tab_x_exec);
        lv_anim_start(&old);

        lv_anim_t a;
        lv_anim_init(&a);
        lv_anim_set_var(&a, content);
        lv_anim_set_values(&a, d * SHELF_W, 0);
        lv_anim_set_duration(&a, 340);
        lv_anim_set_path_cb(&a, lv_anim_path_ease_in_out);
        lv_anim_set_exec_cb(&a, tab_x_exec);
        lv_anim_set_user_data(&a, t);
        lv_anim_set_completed_cb(&a, tab_anim_done);
        lv_anim_start(&a);
    } else if (style == SHELF_UI_TRANSITION_VERTICAL) {
        lv_obj_set_y(content, 64);
        lv_anim_t a;
        lv_anim_init(&a);
        lv_anim_set_var(&a, content);
        lv_anim_set_values(&a, 64, 0);
        lv_anim_set_duration(&a, 280);
        lv_anim_set_path_cb(&a, lv_anim_path_ease_out);
        lv_anim_set_exec_cb(&a, tab_y_exec);
        lv_anim_set_user_data(&a, t);
        lv_anim_set_completed_cb(&a, tab_anim_done);
        lv_anim_start(&a);
    } else {
        lv_obj_set_x(content, 64);
        lv_anim_t a;
        lv_anim_init(&a);
        lv_anim_set_var(&a, content);
        lv_anim_set_values(&a, 64, 0);
        lv_anim_set_duration(&a, 280);
        lv_anim_set_path_cb(&a, lv_anim_path_ease_out);
        lv_anim_set_exec_cb(&a, tab_x_exec);
        lv_anim_set_user_data(&a, t);
        lv_anim_set_completed_cb(&a, tab_anim_done);
        lv_anim_start(&a);
    }
}
