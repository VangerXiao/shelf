#include "shelf.h"
#include "shelf_clock.h"
#include "shelf_keys.h"
#include "shelf_notes.h"
#include "shelf_wps.h"

#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

static int failures;
static void check(const char * name, bool ok)
{
    if (!ok) {
        fprintf(stderr, "FAIL: %s\n", name);
        failures++;
    } else {
        printf("PASS: %s\n", name);
    }
}

int main(void)
{
    char root[256];
    snprintf(root, sizeof(root), "/tmp/shelf_mod_test_%d", (int) getpid());
    mkdir(root, 0755);
    setenv("SHELF_ROOT", root, 1);

    /* Notes: multi-note save/list/load/delete. */
    shelf_notes_init();
    char f1[SHELF_NOTE_FILE_MAX], f2[SHELF_NOTE_FILE_MAX];
    check("notes save 1", shelf_notes_save(NULL, "First", "body one", f1, sizeof(f1)));
    check("notes save 2", shelf_notes_save(NULL, "Second", "body two", f2, sizeof(f2)));
    shelf_note_info_t list[8];
    int n = shelf_notes_list(list, 8);
    check("notes list count", n == 2);
    char title[SHELF_NOTE_TITLE_MAX], body[SHELF_NOTE_BODY_MAX + 1];
    int64_t upd = 0;
    check("notes load", shelf_notes_load(f2, title, sizeof(title), body, sizeof(body), &upd) &&
          strcmp(title, "Second") == 0 && strcmp(body, "body two") == 0);
    check("notes delete", shelf_notes_delete(f1) && shelf_notes_list(list, 8) == 1);

    /* Legacy note.txt migration. */
    char dir[512], legacy[600];
    shelf_path(dir, sizeof(dir), "/data/notes");
    check("notes delete remaining", shelf_notes_delete(f2) && shelf_notes_list(list, 8) == 0);
    snprintf(legacy, sizeof(legacy), "%s/note.txt", dir);
    FILE * lf = fopen(legacy, "wb");
    check("legacy write", lf != NULL);
    if (lf) {
        fputs("Legacy Title\nlegacy body", lf);
        fclose(lf);
    }
    shelf_notes_init();
    n = shelf_notes_list(list, 8);
    check("legacy migrated", n == 1 && strcmp(list[0].title, "Legacy Title") == 0);

    /* Key bindings: defaults, edit, persist. */
    shelf_keys_load_config();
    const shelf_keys_config_t * cfg = shelf_keys_config();
    check("keys default power tap", cfg->tap[SHELF_KEY_POWER] == SHELF_ACT_SCREEN_TOGGLE);
    check("keys default power hold", cfg->hold[SHELF_KEY_POWER] == SHELF_ACT_POWER_OFF);
    check("keys default play double", cfg->double_tap[SHELF_KEY_PLAY] == SHELF_ACT_PREV);
    shelf_keys_set_binding(SHELF_KEY_NEXT, 2, SHELF_ACT_SEEK_BACK);
    check("keys save", shelf_keys_save_config());
    shelf_keys_load_config();
    check("keys persisted", shelf_keys_config()->hold[SHELF_KEY_NEXT] == SHELF_ACT_SEEK_BACK);

    /* WPS layouts. */
    shelf_wps_load();
    shelf_wps_set(2);
    check("wps saved", shelf_wps_get() == 2 &&
          strcmp(shelf_wps_key(2), "minimal") == 0);
    shelf_wps_set(0);
    check("wps reset", shelf_wps_get() == 0);

    /* Clock alarms. */
    shelf_clock_init();
    check("alarm add", shelf_clock_alarm_add(7, 30) && shelf_clock_alarm_count() == 1);
    const shelf_alarm_t * a = shelf_clock_alarm_get(0);
    check("alarm get", a && a->hour == 7 && a->minute == 30 && a->enabled);
    check("alarm toggle", shelf_clock_alarm_set_enabled(0, false) &&
          !shelf_clock_alarm_get(0)->enabled);
    check("alarm remove", shelf_clock_alarm_remove(0) && shelf_clock_alarm_count() == 0);

    /* Clean up. */
    DIR * d = opendir(dir);
    if (d) {
        struct dirent * ent;
        while ((ent = readdir(d)) != NULL) {
            if (ent->d_name[0] == '.') continue;
            char p[700];
            snprintf(p, sizeof(p), "%s/%s", dir, ent->d_name);
            unlink(p);
        }
        closedir(d);
    }
    char kp[512], wp[512];
    shelf_path(kp, sizeof(kp), "/keys.cfg");
    shelf_path(wp, sizeof(wp), "/wps_ui.cfg");
    unlink(kp);
    unlink(wp);
    return failures ? 1 : 0;
}
