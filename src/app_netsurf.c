#define _GNU_SOURCE
#include "shelf_app_api.h"
#include "shelf_i18n.h"
#include "shelf_keys.h"
#include "shelf_light.h"
#include "shelf_crash.h"

#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/swap.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <unistd.h>

static bool ns_swapfile_is_active(void)
{
    FILE * f = fopen("/proc/swaps", "r");
    if (!f) return false;
    char line[256];
    bool found = false;
    while (fgets(line, sizeof(line), f)) {
        if (strstr(line, "swapfile") || strstr(line, "/dev/loop")) {
            found = true;
            break;
        }
    }
    fclose(f);
    return found;
}

static bool ns_ensure_swap(char * out_path, size_t out_sz)
{
    if (out_path && out_sz > 0) out_path[0] = '\0';
    if (ns_swapfile_is_active()) return false;
    char dir[512], path[560];
    shelf_path(dir, sizeof(dir), "/data");
    mkdir(dir, 0755);
    shelf_path(path, sizeof(path), "/data/swapfile");

    struct stat st;
    const off_t target_sz = 64LL * 1024LL * 1024LL;
    bool need_create = (stat(path, &st) != 0 || st.st_size < target_sz);
    if (need_create) {
        shelf_log("swap: creating 64MB %s", path);
        int fd = open(path, O_WRONLY | O_CREAT | O_TRUNC, 0600);
        if (fd < 0) return false;
        static unsigned char zeros[65536];
        bool ok = true;
        for (int i = 0; i < 1024; i++) {
            if (write(fd, zeros, sizeof(zeros)) != (ssize_t) sizeof(zeros)) { ok = false; break; }
        }
        fsync(fd);
        close(fd);
        if (!ok) { unlink(path); return false; }
    }

    char cmd[2048];
    if (need_create) {
        snprintf(cmd, sizeof(cmd),
                 "mkswap '%s' >/dev/null 2>&1; swapon '%s' >/dev/null 2>&1 || "
                 "(L=$(losetup -f 2>/dev/null) && [ -n \"$L\" ] && losetup \"$L\" '%s' && swapon \"$L\" >/dev/null 2>&1)",
                 path, path, path);
    } else {
        snprintf(cmd, sizeof(cmd),
                 "swapon '%s' >/dev/null 2>&1 || "
                 "(mkswap '%s' >/dev/null 2>&1 && swapon '%s' >/dev/null 2>&1) || "
                 "(L=$(losetup -f 2>/dev/null) && [ -n \"$L\" ] && losetup \"$L\" '%s' && swapon \"$L\" >/dev/null 2>&1)",
                 path, path, path, path);
    }
    int rc = system(cmd);
    bool active = ns_swapfile_is_active();
    shelf_log("swap: enable rc=%d active=%d (%s)", rc, (int) active, path);
    if (active && out_path && out_sz > 0) snprintf(out_path, out_sz, "%s", path);
    return active;
}

static void ns_release_swap(const char * path)
{
    if (!path || !path[0]) return;
    char cmd[768];
    snprintf(cmd, sizeof(cmd), "swapoff '%s' >/dev/null 2>&1", path);
    int rc = system(cmd);
    shelf_log("swap: disable rc=%d (%s)", rc, path);
}

static bool copy_exec(const char * src, const char * dst)
{
    int in = open(src, O_RDONLY);
    if (in < 0) return false;
    int out = open(dst, O_WRONLY | O_CREAT | O_TRUNC, 0755);
    if (out < 0) { close(in); return false; }
    char buf[65536];
    bool ok = true;
    for (;;) {
        ssize_t n = read(in, buf, sizeof(buf));
        if (n < 0) {
            if (errno == EINTR) continue;
            ok = false;
            break;
        }
        if (n == 0) break;
        const char * p = buf;
        ssize_t left = n;
        while (left > 0) {
            ssize_t w = write(out, p, (size_t) left);
            if (w < 0) {
                if (errno == EINTR) continue;
                ok = false;
                break;
            }
            p += w;
            left -= w;
        }
        if (!ok) break;
    }
    close(in);
    if (fchmod(out, 0755) != 0) ok = false;
    if (close(out) != 0) ok = false;
    return ok;
}

static void release_blocker_cb(lv_timer_t * t)
{
    lv_obj_t * blocker = (lv_obj_t *) lv_timer_get_user_data(t);
    if (blocker) lv_obj_delete(blocker);
    lv_timer_delete(t);
}

static void launch_netsurf_async(void * ud)
{
    (void) ud;
#ifdef HOST_PREVIEW
    shelf_log("netsurf: preview mode (external launch skipped)");
    (void) copy_exec;
    (void) release_blocker_cb;
    return;
#else
    char src[768] = "";
    const char * run = NULL;
    shelf_path(src, sizeof(src), "/apps/netsurf/shelf-netsurf");
    if (access(src, R_OK) != 0)
        shelf_path(src, sizeof(src), "/shelf-netsurf");
    if (access(src, R_OK) == 0) {
        /* Reclaim any previous browser tmpfs binaries */
        unlink("/tmp/shelf-netsurf");
        unlink("/tmp/shelf-web");
        if (access(src, X_OK) == 0) {
            run = src;
        } else {
            run = "/tmp/shelf-netsurf";
            if (!copy_exec(src, run)) {
                shelf_log("netsurf: cannot copy %s: %s", src, strerror(errno));
                shelf_ui_toast(TR("无法启动 NetSurf"), 2200);
                shelf_ui_app_gesture(LV_DIR_TOP);
                return;
            }
        }
    } else if (access("/usr/bin/shelf-netsurf", X_OK) == 0) {
        run = "/usr/bin/shelf-netsurf";
    } else {
        shelf_log("netsurf: %s not installed", src);
        shelf_ui_toast(TR("未找到 NetSurf 程序，请在 AriaStore 重新安装"), 2200);
        shelf_ui_app_gesture(LV_DIR_TOP);
        return;
    }

    char swap_mounted[560] = "";
    bool mounted_swap = ns_ensure_swap(swap_mounted, sizeof(swap_mounted));

    /* Intentionally keep shelf-audiod running so background music continues! */
    shelf_log("netsurf: launching %s", run);
    pid_t pid = fork();
    if (pid < 0) {
        shelf_log("netsurf: fork failed: %s", strerror(errno));
        if (strcmp(run, "/tmp/shelf-netsurf") == 0) unlink(run);
        if (mounted_swap) ns_release_swap(swap_mounted);
        shelf_ui_app_gesture(LV_DIR_TOP);
        return;
    }
    if (pid == 0) {
        const char * root = shelf_root();
        setenv("SHELF_ROOT", root, 1);
        execl(run, "shelf-netsurf", (char *) NULL);
        _exit(127);
    }

    shelf_watchdog_set_paused(true);
    int status = 0;
    while (waitpid(pid, &status, 0) < 0 && errno == EINTR) { }
    shelf_watchdog_set_paused(false);
    if (strcmp(run, "/tmp/shelf-netsurf") == 0) unlink(run);
    if (mounted_swap) ns_release_swap(swap_mounted);
    shelf_keys_flush();
    shelf_log("netsurf: exited status=0x%x", status);

    lv_obj_t * blocker = lv_obj_create(lv_layer_top());
    lv_obj_remove_style_all(blocker);
    lv_obj_set_pos(blocker, 0, 0);
    lv_obj_set_size(blocker, SHELF_W, SHELF_H);
    lv_obj_add_flag(blocker, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(blocker, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_style_bg_opa(blocker, LV_OPA_TRANSP, 0);
    lv_timer_create(release_blocker_cb, 400, blocker);
    lv_obj_invalidate(lv_screen_active());
    shelf_ui_app_gesture(LV_DIR_TOP);
#endif
}

static void app_netsurf_create(lv_obj_t * parent, const shelf_app_t * app)
{
    (void) app;
    lv_obj_set_style_bg_color(parent, lv_color_hex(0xE6E9EE), 0);
    lv_obj_set_style_bg_opa(parent, LV_OPA_COVER, 0);

    lv_obj_t * lbl = lv_label_create(parent);
    lv_label_set_text(lbl, TR("正在启动 NetSurf 3.11…"));
    if (g_font_18) lv_obj_set_style_text_font(lbl, g_font_18, 0);
    lv_obj_set_style_text_color(lbl, lv_color_hex(0x1F5B99), 0);
    lv_obj_center(lbl);

    lv_async_call(launch_netsurf_async, NULL);
}

static void app_netsurf_destroy(void)
{
}

static const shelf_app_ops_t g_netsurf_ops = {
    .id = "netsurf",
    .create = app_netsurf_create,
    .tick = NULL,
    .destroy = app_netsurf_destroy,
};
SHELF_APP_REGISTER(g_netsurf_ops);
