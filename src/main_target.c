/* Shelf on the R1: the device entry point.
 *
 * The TF-card boot hook (S20switch) mounts this system's squashfs root and
 * binds the app directory over /opt/shelf, then the small /linuxrc stub copies
 * this binary into RAM and starts it. Everything below the UI is the stock
 * 4.4.94 kernel and its drivers.
 */
#include "shelf.h"
#include "shelf_crash.h"

#include "src/drivers/display/fb/lv_linux_fbdev.h"
#include "src/drivers/evdev/lv_evdev.h"
#include "src/core/lv_refr.h"

#include <errno.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/swap.h>
#include <time.h>
#include <unistd.h>

static bool write_sysfs_str(const char * path, const char * val)
{
    FILE * f = fopen(path, "w");
    if (!f) return false;
    bool ok = (fputs(val, f) != EOF);
    if (fclose(f) != 0) ok = false;
    return ok;
}

static bool zram0_swap_active(void)
{
    FILE * f = fopen("/proc/swaps", "r");
    if (!f) return false;
    char line[256];
    bool found = false;
    while (fgets(line, sizeof(line), f)) {
        if (strncmp(line, "/dev/zram0", 10) == 0) {
            found = true;
            break;
        }
    }
    fclose(f);
    return found;
}

/* Activate the kernel's 24 MiB LZ4 ZRAM compressed swap device at priority 100
 * (same 24 MiB budget as Sonix/Compas S31compas_zram, higher priority than any
 * SD-card swapfile so Linux uses zero-wear RAM compression first). */
static void shelf_boot_enable_zram(void)
{
    if (zram0_swap_active()) {
        (void) write_sysfs_str("/proc/sys/vm/swappiness", "100\n");
        shelf_log("zram: /dev/zram0 already active");
        return;
    }
    if (access("/dev/zram0", F_OK) != 0 || access("/sys/block/zram0/disksize", W_OK) != 0) {
        shelf_log("zram: /dev/zram0 unavailable");
        return;
    }
    unsigned long cur_sz = 0;
    FILE * f = fopen("/sys/block/zram0/disksize", "r");
    if (f) {
        (void) fscanf(f, "%lu", &cur_sz);
        fclose(f);
    }
    if (cur_sz == 0) {
        (void) write_sysfs_str("/sys/block/zram0/comp_algorithm", "lz4\n");
        if (!write_sysfs_str("/sys/block/zram0/disksize", "25165824\n")) {
            shelf_log("zram: failed to set disksize=24MiB");
            return;
        }
    }
    if (system("mkswap /dev/zram0 >/dev/null 2>&1") != 0) {
        shelf_log("zram: mkswap failed");
        (void) write_sysfs_str("/sys/block/zram0/reset", "1\n");
        return;
    }
    int flags = SWAP_FLAG_PREFER | ((100 << SWAP_FLAG_PRIO_SHIFT) & SWAP_FLAG_PRIO_MASK);
    if (swapon("/dev/zram0", flags) != 0 && swapon("/dev/zram0", 0) != 0) {
        shelf_log("zram: swapon failed (%s)", strerror(errno));
        if (!zram0_swap_active()) (void) write_sysfs_str("/sys/block/zram0/reset", "1\n");
        return;
    }
    (void) write_sysfs_str("/proc/sys/vm/swappiness", "100\n");
    shelf_log("zram: enabled 24MiB LZ4 swap on /dev/zram0 (prio=100, swappiness=100)");
}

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

static uint32_t g_sb_gate_ok;
static uint32_t g_sb_gate_veto;
static uint32_t g_sb_log_tick;

static bool shelf_scroll_blit_gate(lv_display_t * disp, lv_obj_t * obj, const void * on_screen_px)
{
    (void) obj;
    bool ok = disp && on_screen_px && !shelf_ui_is_closing() &&
              lv_linux_fbdev_last_present_succeeded(disp) &&
              lv_linux_fbdev_get_active_page(disp) == on_screen_px;
    if (ok) g_sb_gate_ok++;
    else g_sb_gate_veto++;
    uint32_t now = lv_tick_get();
    if (now - g_sb_log_tick >= 1500u && (g_sb_gate_ok + g_sb_gate_veto) > 0) {
        shelf_log("scroll_blit: hits=%u veto=%u", g_sb_gate_ok, g_sb_gate_veto);
        g_sb_gate_ok = 0;
        g_sb_gate_veto = 0;
        g_sb_log_tick = now;
    }
    return ok;
}

int main(void)
{
    signal(SIGPIPE, SIG_IGN);
    shelf_crash_install("shelf");
    shelf_crash_boot_check();
    lv_init();
    lv_tick_set_cb(tick_get_cb);

    fprintf(stderr, "\n=== Shelf starting ===\n");
    shelf_boot_enable_zram();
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
    lv_scroll_blit_set_gate(shelf_scroll_blit_gate);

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
    shelf_watchdog_start(6000);

    for (;;) {
        shelf_watchdog_kick("lv_timer");
        lv_timer_handler();
        shelf_watchdog_kick("idle");
        usleep(2000);
    }
    return 0;
}
