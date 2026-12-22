#include "shelf_music_style.h"
#include "shelf.h"

#include <errno.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>

static int g_style = -1;

static int parse_style(const char * value)
{
    if (!value) return SHELF_MUSIC_STYLE_APPLE;
    if (strcmp(value, "qq") == 0) return SHELF_MUSIC_STYLE_QQ;
    if (strcmp(value, "classic") == 0) return SHELF_MUSIC_STYLE_CLASSIC;
    if (strcmp(value, "apple") == 0) return SHELF_MUSIC_STYLE_APPLE;
    return SHELF_MUSIC_STYLE_APPLE;
}

int shelf_music_style_get(void)
{
    if (g_style >= 0) return g_style;
    g_style = SHELF_MUSIC_STYLE_APPLE;
    char path[640];
    shelf_path(path, sizeof(path), "/music_ui.cfg");
    FILE * f = fopen(path, "r");
    if (f) {
        char line[128];
        while (fgets(line, sizeof(line), f)) {
            char * nl = strpbrk(line, "\r\n");
            if (nl) *nl = '\0';
            if (strncmp(line, "style=", 6) == 0)
                g_style = parse_style(line + 6);
        }
        fclose(f);
    }
    return g_style;
}

const char * shelf_music_style_key(int style)
{
    if (style == SHELF_MUSIC_STYLE_QQ) return "qq";
    if (style == SHELF_MUSIC_STYLE_CLASSIC) return "classic";
    return "apple";
}

const char * shelf_music_style_title(int style)
{
    if (style == SHELF_MUSIC_STYLE_QQ) return "QQ 音乐风格";
    if (style == SHELF_MUSIC_STYLE_CLASSIC) return "经典列表";
    return "苹果风格 Apple Music";
}

void shelf_music_style_set(int style)
{
    if (style < 0 || style >= SHELF_MUSIC_STYLE_COUNT)
        style = SHELF_MUSIC_STYLE_APPLE;
    g_style = style;
    char path[640], tmp[650];
    shelf_path(path, sizeof(path), "/music_ui.cfg");
    snprintf(tmp, sizeof(tmp), "%s.tmp", path);
    FILE * f = fopen(tmp, "w");
    if (!f) {
        shelf_log("music ui: cannot write %s: %s", path, strerror(errno));
        return;
    }
    fprintf(f, "# shelf music ui\nstyle=%s\n", shelf_music_style_key(style));
    if (fflush(f) != 0) { fclose(f); unlink(tmp); return; }
    int fd = fileno(f);
    if (fd >= 0) fsync(fd);
    fclose(f);
    if (rename(tmp, path) != 0) unlink(tmp);
}
