#include "shelf.h"

#include "cjson/cJSON.h"

#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

shelf_app_t g_apps[SHELF_MAX_APPS];
int g_app_count;

static bool id_valid(const char * id)
{
    size_t n = strlen(id);
    if (n == 0 || n > 32) return false;
    for (size_t i = 0; i < n; i++) {
        char c = id[i];
        bool lower = c >= 'a' && c <= 'z';
        bool digit = c >= '0' && c <= '9';
        if (i == 0 && !(lower || digit)) return false;
        if (!(lower || digit || c == '_' || c == '-')) return false;
    }
    return true;
}

static char * read_file(const char * path, size_t * length)
{
    FILE * f = fopen(path, "rb");
    if (!f) return NULL;
    if (fseek(f, 0, SEEK_END) != 0) { fclose(f); return NULL; }
    long size = ftell(f);
    if (size <= 0 || size > 65536) { fclose(f); return NULL; }
    if (fseek(f, 0, SEEK_SET) != 0) { fclose(f); return NULL; }
    char * data = (char *) malloc((size_t) size + 1);
    if (!data) { fclose(f); return NULL; }
    size_t got = fread(data, 1, (size_t) size, f);
    fclose(f);
    if (got != (size_t) size) { free(data); return NULL; }
    data[size] = '\0';
    *length = (size_t) size;
    return data;
}

static bool safe_name(const char * value)
{
    if (!value[0]) return false;
    if (strcmp(value, ".") == 0 || strcmp(value, "..") == 0) return false;
    return strchr(value, '/') == NULL && strchr(value, '\\') == NULL;
}

static int app_cmp(const void * a, const void * b)
{
    const shelf_app_t * x = (const shelf_app_t *) a;
    const shelf_app_t * y = (const shelf_app_t *) b;
    if (x->order != y->order) return x->order < y->order ? -1 : 1;
    return strcmp(x->name, y->name);
}

static bool load_app(const char * apps_dir, const char * id, shelf_app_t * out, bool * has_icon)
{
    char path[640];
    snprintf(path, sizeof(path), "%s/%s/app.json", apps_dir, id);
    size_t length = 0;
    char * text = read_file(path, &length);
    if (!text) return false;

    cJSON * root = cJSON_ParseWithLength(text, length);
    free(text);
    if (!root) return false;

    memset(out, 0, sizeof(*out));
    snprintf(out->id, sizeof(out->id), "%s", id);
    snprintf(out->name, sizeof(out->name), "%s", id);
    out->order = 1000;
    out->color = shelf_color_for_id(id);
    out->icon[0] = '\0';
    *has_icon = false;

    cJSON * item = cJSON_GetObjectItemCaseSensitive(root, "name");
    if (cJSON_IsString(item) && item->valuestring[0])
        snprintf(out->name, sizeof(out->name), "%s", item->valuestring);

    item = cJSON_GetObjectItemCaseSensitive(root, "order");
    if (cJSON_IsNumber(item)) out->order = (int) item->valuedouble;

    item = cJSON_GetObjectItemCaseSensitive(root, "color");
    if (cJSON_IsString(item) && item->valuestring[0] == '#') {
        unsigned long c = strtoul(item->valuestring + 1, NULL, 16);
        if (c <= 0xFFFFFFul) out->color = (uint32_t) c;
    }

    item = cJSON_GetObjectItemCaseSensitive(root, "icon");
    if (cJSON_IsString(item) && safe_name(item->valuestring)) {
        char icon_path[640];
        snprintf(icon_path, sizeof(icon_path), "%s/%s/%s", apps_dir, id, item->valuestring);
        if (access(icon_path, R_OK) == 0) {
            snprintf(out->icon, sizeof(out->icon), "%s", icon_path);
            *has_icon = true;
        }
    }

    cJSON_Delete(root);
    return true;
}

int shelf_apps_scan(void)
{
    char apps_dir[512];
    shelf_path(apps_dir, sizeof(apps_dir), "/apps");

    g_app_count = 0;
    DIR * dir = opendir(apps_dir);
    if (!dir) {
        shelf_log("no apps directory at %s", apps_dir);
        return 0;
    }

    struct dirent * ent;
    while ((ent = readdir(dir)) != NULL && g_app_count < SHELF_MAX_APPS) {
        if (!id_valid(ent->d_name)) continue;
        char dir_path[640];
        snprintf(dir_path, sizeof(dir_path), "%s/%s", apps_dir, ent->d_name);
        struct stat st;
        if (stat(dir_path, &st) != 0 || !S_ISDIR(st.st_mode)) continue;

        bool has_icon = false;
        shelf_app_t app;
        if (!load_app(apps_dir, ent->d_name, &app, &has_icon)) {
            shelf_log("skipping %s (bad app.json)", ent->d_name);
            continue;
        }
        if (!has_icon) shelf_log("%s has no usable icon; using a letter tile", app.id);
        g_apps[g_app_count++] = app;
    }
    closedir(dir);

    qsort(g_apps, (size_t) g_app_count, sizeof(g_apps[0]), app_cmp);
    shelf_log("found %d apps in %s", g_app_count, apps_dir);
    return g_app_count;
}

int shelf_app_find(const char * id)
{
    for (int i = 0; i < g_app_count; i++)
        if (strcmp(g_apps[i].id, id) == 0) return i;
    return -1;
}
