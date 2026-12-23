#include "shelf_wps.h"
#include "shelf.h"

#include <stdio.h>
#include <string.h>

static const char * const g_keys[SHELF_WPS_COUNT] = {"classic", "compas", "minimal"};
static const char * const g_titles[SHELF_WPS_COUNT] = {
    "经典封面", "Compas 滑动", "极简大字"
};
static const char * const g_subs[SHELF_WPS_COUNT] = {
    "大封面与歌词上下切换，点按封面进入歌词",
    "跟手拖动封面与歌词，回弹与封面缩小到右上角",
    "极简排版，突出歌词与进度",
};
static int g_selected = 0;
static bool g_loaded;

void shelf_wps_load(void)
{
    if (g_loaded) return;
    g_loaded = true;
    g_selected = 0;
    char path[512];
    shelf_path(path, sizeof(path), "/wps_ui.cfg");
    FILE * f = fopen(path, "r");
    if (!f) return;
    char line[128];
    while (fgets(line, sizeof(line), f)) {
        char * nl = strpbrk(line, "\r\n");
        if (nl) *nl = '\0';
        if (strncmp(line, "layout=", 7) != 0) continue;
        const char * v = line + 7;
        for (int i = 0; i < SHELF_WPS_COUNT; i++)
            if (strcmp(v, g_keys[i]) == 0) g_selected = i;
    }
    fclose(f);
}

const char * shelf_wps_key(int index)
{
    if (index < 0 || index >= SHELF_WPS_COUNT) index = 0;
    return g_keys[index];
}

const char * shelf_wps_title(int index)
{
    if (index < 0 || index >= SHELF_WPS_COUNT) index = 0;
    return g_titles[index];
}

const char * shelf_wps_subtitle(int index)
{
    if (index < 0 || index >= SHELF_WPS_COUNT) index = 0;
    return g_subs[index];
}

int shelf_wps_get(void)
{
    shelf_wps_load();
    return g_selected;
}

void shelf_wps_set(int index)
{
    if (index < 0 || index >= SHELF_WPS_COUNT) return;
    shelf_wps_load();
    g_selected = index;
    char path[512], tmp[540];
    shelf_path(path, sizeof(path), "/wps_ui.cfg");
    snprintf(tmp, sizeof(tmp), "%s.tmp", path);
    FILE * f = fopen(tmp, "w");
    if (!f) return;
    fprintf(f, "layout=%s\n", g_keys[index]);
    fclose(f);
    rename(tmp, path);
}
