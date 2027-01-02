#include "shelf_video.h"
#include "shelf.h"
#include "shelf_crash.h"
#include "shelf_audio.h"
#include "shelf_keys.h"

#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <unistd.h>

static void release_blocker_timer_cb(lv_timer_t * t)
{
    lv_obj_t * blocker = (lv_obj_t *) lv_timer_get_user_data(t);
    if (blocker) lv_obj_delete(blocker);
    lv_timer_delete(t);
}

static bool copy_executable(const char * src, const char * dst)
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

bool shelf_video_is_supported(const char * path)
{
    if (!path) return false;
    const char * dot = strrchr(path, '.');
    return dot && (strcasecmp(dot, ".mpg") == 0 || strcasecmp(dot, ".mpeg") == 0);
}

int shelf_video_thumb_start(const char * path, const char * out,
                            int width, int height)
{
#ifdef HOST_PREVIEW
    (void) path;
    (void) out;
    (void) width;
    (void) height;
    return -1;
#else
    if (!path || !out || width <= 0 || height <= 0) return -1;
    char src[768];
    shelf_path(src, sizeof(src), "/shelf-video");
    const char * run = "/tmp/shelf-video";
    if (access(src, R_OK) != 0) {
        shelf_log("video: %s not installed", src);
        return -1;
    }
    if (copy_executable(src, run)) {
        char w[16], h[16];
        snprintf(w, sizeof(w), "%d", width);
        snprintf(h, sizeof(h), "%d", height);
        pid_t pid = fork();
        if (pid == 0) {
            execl(run, "shelf-video", "--thumb", path, out, w, h, (char *) NULL);
            _exit(127);
        }
        if (pid >= 0) return (int) pid;
        shelf_log("video: thumb fork failed: %s", strerror(errno));
        return -1;
    }
    shelf_log("video: cannot copy %s: %s", src, strerror(errno));
    return -1;
#endif
}

bool shelf_video_launch(const char * path)
{
    if (!path || !path[0]) return false;
#ifdef HOST_PREVIEW
    shelf_log("video: preview launch skipped for %s", path);
    (void) copy_executable;
    (void) release_blocker_timer_cb;
    return false;
#else
    char src[768];
    shelf_path(src, sizeof(src), "/shelf-video");
    const char * run = "/tmp/shelf-video";
    if (access(src, R_OK) != 0) {
        shelf_log("video: %s not installed", src);
        return false;
    }
    if (!copy_executable(src, run)) {
        shelf_log("video: cannot copy %s: %s", src, strerror(errno));
        return false;
    }
    shelf_audio_command("stop");
    usleep(150000);
    shelf_log("video: launching %s", path);
    pid_t pid = fork();
    if (pid < 0) {
        shelf_log("video: fork failed: %s", strerror(errno));
        return false;
    }
    if (pid == 0) {
        execl(run, "shelf-video", path, (char *) NULL);
        _exit(127);
    }
    shelf_watchdog_set_paused(true);
    int status = 0;
    while (waitpid(pid, &status, 0) < 0 && errno == EINTR) { }
    shelf_watchdog_set_paused(false);
    /* The tmpfs copy is only needed while the player runs; reclaim the RAM. */
    unlink(run);
    shelf_keys_flush();
    shelf_log("video: player exited status=0x%x", status);
    /* Swallow any touch events queued while the player owned the panel so the
     * exit tap cannot click through to the app underneath. */
    lv_obj_t * blocker = lv_obj_create(lv_layer_top());
    lv_obj_remove_style_all(blocker);
    lv_obj_set_pos(blocker, 0, 0);
    lv_obj_set_size(blocker, SHELF_W, SHELF_H);
    lv_obj_add_flag(blocker, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(blocker, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_style_bg_opa(blocker, LV_OPA_TRANSP, 0);
    lv_timer_create(release_blocker_timer_cb, 600, blocker);
    /* Ask LVGL to repaint the entire screen over whatever the player left. */
    lv_obj_invalidate(lv_screen_active());
    return WIFEXITED(status) && WEXITSTATUS(status) == 0;
#endif
}
