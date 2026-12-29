#include "shelf_pymo.h"
#include "shelf.h"
#include "shelf_audio.h"
#include "shelf_keys.h"

#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <unistd.h>

#ifdef HOST_PREVIEW
#include <lvgl.h>
#endif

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

bool shelf_pymo_is_game_dir(const char * dir)
{
    if (!dir || !dir[0]) return false;
    char path[900];
    if (snprintf(path, sizeof(path), "%s/gameconfig.txt", dir) >= (int) sizeof(path))
        return false;
    return access(path, R_OK) == 0;
}

bool shelf_pymo_launch(const char * gamedir)
{
    if (!gamedir || !gamedir[0]) return false;
#ifdef HOST_PREVIEW
    shelf_log("pymo: preview launch skipped for %s", gamedir);
    (void) copy_executable;
    (void) release_blocker_timer_cb;
    return false;
#else
    char src[768] = "";
    const char * run = NULL;
    shelf_path(src, sizeof(src), "/apps/pymo/shelf-pymo");
    if (access(src, R_OK) != 0)
        shelf_path(src, sizeof(src), "/shelf-pymo");
    if (access(src, R_OK) == 0) {
        run = "/tmp/shelf-pymo";
        if (!copy_executable(src, run)) {
            shelf_log("pymo: cannot copy %s: %s", src, strerror(errno));
            return false;
        }
    } else if (access("/usr/bin/shelf-pymo", X_OK) == 0) {
        run = "/usr/bin/shelf-pymo";
    } else {
        shelf_log("pymo: %s not installed", src);
        return false;
    }

    char font[768];
    char font_dir[768];
    const char * root = getenv("SHELF_ROOT");
    if (!root || !root[0]) root = "/opt/shelf";
    snprintf(font_dir, sizeof(font_dir), "%s/assets/fonts", root);
    snprintf(font, sizeof(font), "%s/assets/fonts/ui.ttf", root);

    shelf_audio_command("stop");
    usleep(150000);
    shelf_log("pymo: launching %s with %s", gamedir, run);
    pid_t pid = fork();
    if (pid < 0) {
        shelf_log("pymo: fork failed: %s", strerror(errno));
        return false;
    }
    if (pid == 0) {
        if (access(font, R_OK) == 0) setenv("SHELF_EMU_FONT", font, 1);
        if (access(font_dir, R_OK) == 0) setenv("SHELF_FONT_DIR", font_dir, 1);
        const char * base = strrchr(gamedir, '/');
        base = base ? base + 1 : gamedir;
        char game[160];
        snprintf(game, sizeof(game), "%s", base);
        size_t gl = strlen(game);
        if (gl > 5 && strcasecmp(game + gl - 5, ".pymo") == 0)
            game[gl - 5] = '\0';
        char save_base[768], save_dir[1024];
        snprintf(save_base, sizeof(save_base), "%s/data/pymo", root);
        snprintf(save_dir, sizeof(save_dir), "%s/%s", save_base, game);
        mkdir(save_base, 0777);
        mkdir(save_dir, 0777);
        setenv("SHELF_EMU_SAVE_DIR", save_dir, 1);
        execl(run, "shelf-pymo", gamedir, (char *) NULL);
        _exit(127);
    }
    int status = 0;
    while (waitpid(pid, &status, 0) < 0 && errno == EINTR) { }
    if (strcmp(run, "/tmp/shelf-pymo") == 0) unlink(run);
    shelf_keys_flush();
    shelf_log("pymo: emulator exited status=0x%x", status);

    lv_obj_t * blocker = lv_obj_create(lv_layer_top());
    lv_obj_remove_style_all(blocker);
    lv_obj_set_pos(blocker, 0, 0);
    lv_obj_set_size(blocker, SHELF_W, SHELF_H);
    lv_obj_add_flag(blocker, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(blocker, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_style_bg_opa(blocker, LV_OPA_TRANSP, 0);
    lv_timer_create(release_blocker_timer_cb, 600, blocker);
    lv_obj_invalidate(lv_screen_active());
    return WIFEXITED(status) && WEXITSTATUS(status) == 0;
#endif
}
