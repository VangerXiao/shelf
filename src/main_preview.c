/* Host preview: renders a few Shelf states to raw RGB565 frames so layout and
 * animations can be checked on a PC without touching a device. */
#include "shelf.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#define W SHELF_W
#define H SHELF_H

static uint16_t frame[W * H];
static uint32_t fake_tick;

static uint32_t tick_cb(void)
{
    return fake_tick;
}

static void flush_noop(lv_display_t * disp, const lv_area_t * area, uint8_t * px_map)
{
    (void) area;
    (void) px_map;
    lv_display_flush_ready(disp);
}

static void advance(int ms)
{
    for (int t = 0; t < ms; t += 16) {
        fake_tick += 16;
        lv_timer_handler();
    }
    lv_refr_now(NULL);
}

static void save(const char * dir, const char * name)
{
    char path[512];
    snprintf(path, sizeof(path), "%s/%s", dir, name);
    FILE * fp = fopen(path, "wb");
    if (!fp) {
        perror(path);
        return;
    }
    fwrite(frame, 1, sizeof(frame), fp);
    fclose(fp);
    fprintf(stderr, "wrote %s\n", path);
}

int main(int argc, char ** argv)
{
    const char * dir = argc > 1 ? argv[1] : "/tmp";
    const char * only = argc > 2 ? argv[2] : "all";

    lv_init();
    lv_tick_set_cb(tick_cb);

    lv_display_t * disp = lv_display_create(W, H);
    lv_display_set_color_format(disp, LV_COLOR_FORMAT_RGB565);
    lv_display_set_buffers(disp, frame, NULL, sizeof(frame), LV_DISPLAY_RENDER_MODE_DIRECT);
    lv_display_set_flush_cb(disp, flush_noop);

    shelf_ui_init(disp);

    if (strcmp(only, "eq") == 0) {
        shelf_preview_show_page(0);
        advance(200);
        shelf_preview_open_app("eq");
        advance(700);
        save(dir, "eq.raw");
        return 0;
    }

    if (strcmp(only, "app") == 0) {
        shelf_preview_show_page(0);
        advance(200);
        shelf_preview_open_app("music");
        advance(700);
        save(dir, "app.raw");
        return 0;
    }

    advance(400);
    save(dir, "home.raw");

    shelf_preview_show_page(1);
    advance(250);
    save(dir, "page2.raw");

    shelf_preview_show_page(0);
    advance(250);
    shelf_preview_open_app("music");
    advance(700);
    save(dir, "app.raw");

    return 0;
}
