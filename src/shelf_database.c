#include "shelf_database.h"
#include "shelf.h"

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

static bool g_loaded;
static bool g_pinyin_sort = false;
static bool g_exact_search;
static bool g_pinyin_search = true;

static void save_database_config(void)
{
    char path[640], tmp[650];
    shelf_path(path, sizeof(path), "/database.cfg");
    snprintf(tmp, sizeof(tmp), "%s.tmp", path);
    FILE * f = fopen(tmp, "w");
    if (!f) {
        shelf_log("database: cannot write %s: %s", path, strerror(errno));
        return;
    }
    fprintf(f, "# shelf database/search\n");
    fprintf(f, "pinyin_sort=%d\n", g_pinyin_sort ? 1 : 0);
    fprintf(f, "exact_search=%d\n", g_exact_search ? 1 : 0);
    fprintf(f, "pinyin_search=%d\n", g_pinyin_search ? 1 : 0);
    if (fflush(f) != 0) { fclose(f); unlink(tmp); return; }
    int fd = fileno(f);
    if (fd >= 0) fsync(fd);
    fclose(f);
    if (rename(tmp, path) != 0) unlink(tmp);
}

void shelf_database_config_load(void)
{
    if (g_loaded) return;
    g_loaded = true;
    char path[640];
    shelf_path(path, sizeof(path), "/database.cfg");
    FILE * f = fopen(path, "r");
    if (!f) return;
    char line[256];
    while (fgets(line, sizeof(line), f)) {
        char * nl = strpbrk(line, "\r\n");
        if (nl) *nl = '\0';
        if (line[0] == '#' || !line[0]) continue;
        char * eq = strchr(line, '=');
        if (!eq) continue;
        *eq = '\0';
        const char * key = line;
        const char * val = eq + 1;
        if (strcmp(key, "pinyin_sort") == 0) g_pinyin_sort = atoi(val) != 0;
        else if (strcmp(key, "exact_search") == 0) g_exact_search = atoi(val) != 0;
        else if (strcmp(key, "pinyin_search") == 0) g_pinyin_search = atoi(val) != 0;
    }
    fclose(f);
}

bool shelf_database_pinyin_sort(void)
{
    shelf_database_config_load();
    return g_pinyin_sort;
}

void shelf_database_set_pinyin_sort(bool on)
{
    shelf_database_config_load();
    if (g_pinyin_sort == on) return;
    g_pinyin_sort = on;
    save_database_config();
}

bool shelf_database_exact_search(void)
{
    shelf_database_config_load();
    return g_exact_search;
}

void shelf_database_set_exact_search(bool on)
{
    shelf_database_config_load();
    if (g_exact_search == on) return;
    g_exact_search = on;
    save_database_config();
}

bool shelf_database_pinyin_search(void)
{
    shelf_database_config_load();
    return g_pinyin_search;
}

void shelf_database_set_pinyin_search(bool on)
{
    shelf_database_config_load();
    if (g_pinyin_search == on) return;
    g_pinyin_search = on;
    save_database_config();
}
