#include "shelf_storage.h"

#include "shelf.h"

#include <errno.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>

static bool component_ok(const char * name)
{
    if (!name || !name[0]) return false;
    if (strcmp(name, ".") == 0 || strcmp(name, "..") == 0) return false;
    return strchr(name, '/') == NULL && strchr(name, '\\') == NULL;
}

bool shelf_storage_mkdir_p(const char * path)
{
    if (!path || path[0] != '/') return false;
    char tmp[768];
    int n = snprintf(tmp, sizeof(tmp), "%s", path);
    if (n < 0 || (size_t) n >= sizeof(tmp)) return false;

    for (char * p = tmp + 1; *p; p++) {
        if (*p != '/') continue;
        *p = '\0';
        if (mkdir(tmp, 0755) != 0 && errno != EEXIST) return false;
        *p = '/';
    }
    if (mkdir(tmp, 0755) != 0 && errno != EEXIST) return false;
    return true;
}

static bool data_subdir(const char * sub, char * out, size_t size)
{
    char data[640];
    shelf_path(data, sizeof(data), "/data");
    if (!shelf_storage_mkdir_p(data)) return false;
    int n = snprintf(out, size, "%s/%s", data, sub);
    if (n < 0 || (size_t) n >= size) return false;
    return shelf_storage_mkdir_p(out);
}

bool shelf_storage_app_dir(const char * app_id, char * out, size_t size)
{
    if (!component_ok(app_id) || !out || size == 0) return false;
    return data_subdir(app_id, out, size);
}

bool shelf_storage_app_file(const char * app_id, const char * name,
                            char * out, size_t size)
{
    if (!component_ok(name) || !out || size == 0) return false;
    char dir[640];
    if (!shelf_storage_app_dir(app_id, dir, sizeof(dir))) return false;
    int n = snprintf(out, size, "%s/%s", dir, name);
    return n >= 0 && (size_t) n < size;
}

bool shelf_storage_notify_dir(char * out, size_t size)
{
    if (!out || size == 0) return false;
    return data_subdir("notify", out, size);
}
