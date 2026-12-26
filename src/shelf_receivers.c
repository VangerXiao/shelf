#include "shelf_receivers.h"
#include "shelf.h"
#include "shelf_airplay.h"
#include "shelf_dlna.h"

#include <stdio.h>
#include <string.h>

static void receivers_path(char * out, size_t cap)
{
    shelf_path(out, cap, "/data/receivers.cfg");
}

void shelf_receivers_save(void)
{
    char path[512], tmp[520];
    receivers_path(path, sizeof(path));
    snprintf(tmp, sizeof(tmp), "%s.tmp", path);
    FILE * f = fopen(tmp, "w");
    if (!f) return;
    fprintf(f, "airplay=%d\ndlna=%d\n",
            shelf_airplay_is_active() ? 1 : 0,
            shelf_dlna_is_active() ? 1 : 0);
    if (fclose(f) != 0) {
        remove(tmp);
        return;
    }
    if (rename(tmp, path) != 0) remove(tmp);
}

void shelf_receivers_restore(void)
{
    char path[512];
    receivers_path(path, sizeof(path));
    FILE * f = fopen(path, "r");
    if (!f) return;
    int airplay = 0, dlna = 0;
    char line[128];
    while (fgets(line, sizeof(line), f)) {
        int v = 0;
        if (sscanf(line, "airplay=%d", &v) == 1) airplay = v;
        else if (sscanf(line, "dlna=%d", &v) == 1) dlna = v;
    }
    fclose(f);
    if (dlna) {
        shelf_log("receivers: restoring DLNA");
        shelf_dlna_start();
    } else if (airplay) {
        shelf_log("receivers: restoring AirPlay");
        shelf_airplay_start("Shelf");
    }
}
