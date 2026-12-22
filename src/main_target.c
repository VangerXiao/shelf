/* Shelf on the R1: the device entry point.
 *
 * The TF-card boot hook (S20switch) mounts this system's squashfs root and
 * binds the app directory over /opt/shelf, then the small /linuxrc stub copies
 * this binary into RAM and starts it. Everything below the UI is the stock
 * 4.4.94 kernel and its drivers.
 */
#include "shelf.h"

#include "src/drivers/display/fb/lv_linux_fbdev.h"
#include "src/drivers/evdev/lv_evdev.h"

#include <signal.h>
#include <stdio.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

static uint32_t tick_get_cb(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint32_t) (ts.tv_sec * 1000l + ts.tv_nsec / 1000000l);
}

static void find_touch(char * out, size_t size)
{
    out[0] = '\0';
    for (int i = 0; i < 8; i++) {
        char name_path[96];
        snprintf(name_path, sizeof(name_path), "/sys/class/input/event%d/device/name", i);
        FILE * f = fopen(name_path, "r");
        if (!f) continue;
        char name[64] = "";
        if (fgets(name, sizeof(name), f)) {
            if (strstr(name, "hyn") || strstr(name, "goodix")) {
                snprintf(out, size, "/dev/input/event%d", i);
                fclose(f);
                return;
            }
        }
        fclose(f);
    }
    /* Same fallback the Compas player uses. */
    for (int i = 0; i < 2; i++) {
        char path[32];
        snprintf(path, sizeof(path), "/dev/input/event%d", i);
        if (access(path, R_OK) == 0) {
            snprintf(out, size, "%s", path);
            return;
        }
    }
}

int main(void)
{
    signal(SIGPIPE, SIG_IGN);
    lv_init();
    lv_tick_set_cb(tick_get_cb);

    fprintf(stderr, "\n=== Shelf starting ===\n");
    shelf_log("display: opening /dev/fb0");

    lv_display_t * disp = lv_linux_fbdev_create();
    if (!disp) {
        fprintf(stderr, "shelf: no display\n");
        return 1;
    }
    if (lv_linux_fbdev_set_file(disp, "/dev/fb0") != LV_RESULT_OK) {
        fprintf(stderr, "shelf: cannot open /dev/fb0\n");
        return 1;
    }

    char rot[512];
    shelf_path(rot, sizeof(rot), "/rotate180");
    if (access(rot, F_OK) == 0) {
        shelf_log("display: rotated 180");
        lv_display_set_rotation(disp, LV_DISPLAY_ROTATION_180);
    }

    char touch[64];
    find_touch(touch, sizeof(touch));
    if (touch[0]) {
        shelf_log("touch: %s", touch);
        lv_indev_t * indev = lv_evdev_create(LV_INDEV_TYPE_POINTER, touch);
        if (indev) lv_indev_set_display(indev, disp);
        else shelf_log("touch: evdev create failed");
    } else {
        shelf_log("touch: no input device found");
    }

    shelf_ui_init(disp);

    for (;;) {
        lv_timer_handler();
        usleep(2000);
    }
    return 0;
}
