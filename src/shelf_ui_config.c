#include "shelf_ui_config.h"
#include "shelf.h"

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

static bool g_loaded;
static int g_transition_style = SHELF_UI_TRANSITION_HORIZONTAL_SMOOTH;

static void save_config(void)
{
    char path[640], tmp[650];
    shelf_path(path, sizeof(path), "/ui.cfg");
    snprintf(tmp, sizeof(tmp), "%s.tmp", path);
    FILE * f = fopen(tmp, "w");
    if (!f) {
        shelf_log("ui: cannot write %s: %s", path, strerror(errno));
        return;
    }
    fprintf(f, "# shelf ui\n");
    fprintf(f, "page_transition=%d\n", g_transition_style);
    if (fflush(f) != 0) {
        fclose(f);
        unlink(tmp);
        return;
    }
    int fd = fileno(f);
    if (fd >= 0) fsync(fd);
    fclose(f);
    if (rename(tmp, path) != 0) unlink(tmp);
}

void shelf_ui_config_load(void)
{
    if (g_loaded) return;
    g_loaded = true;
    char path[640];
    shelf_path(path, sizeof(path), "/ui.cfg");
    FILE * f = fopen(path, "r");
    if (!f) return;
    char line[128];
    while (fgets(line, sizeof(line), f)) {
        char * nl = strpbrk(line, "\r\n");
        if (nl) *nl = '\0';
        if (strncmp(line, "page_transition=", 16) == 0) {
            int v = atoi(line + 16);
            if (v == SHELF_UI_TRANSITION_VERTICAL)
                g_transition_style = SHELF_UI_TRANSITION_VERTICAL;
            else if (v == SHELF_UI_TRANSITION_HORIZONTAL_SMOOTH)
                g_transition_style = SHELF_UI_TRANSITION_HORIZONTAL_SMOOTH;
            else
                g_transition_style = SHELF_UI_TRANSITION_HORIZONTAL;
        }
    }
    fclose(f);
}

int shelf_ui_transition_style(void)
{
    shelf_ui_config_load();
    return g_transition_style;
}

void shelf_ui_set_transition_style(int style)
{
    shelf_ui_config_load();
    if (style != SHELF_UI_TRANSITION_VERTICAL &&
        style != SHELF_UI_TRANSITION_HORIZONTAL_SMOOTH)
        style = SHELF_UI_TRANSITION_HORIZONTAL;
    if (style == g_transition_style) return;
    g_transition_style = style;
    save_config();
}
