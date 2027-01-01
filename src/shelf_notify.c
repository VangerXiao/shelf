#include "shelf_notify.h"

#include "shelf_services.h"
#include "shelf_storage.h"
#include "cjson/cJSON.h"

#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/time.h>
#include <unistd.h>

static unsigned g_post_seq;

static bool valid_app_id(const char * id)
{
    if (!id || !id[0] || strlen(id) > 32) return false;
    for (size_t i = 0; id[i]; i++) {
        char c = id[i];
        bool lower = c >= 'a' && c <= 'z';
        bool digit = c >= '0' && c <= '9';
        if (i == 0 && !(lower || digit)) return false;
        if (!(lower || digit || c == '_' || c == '-')) return false;
    }
    return true;
}

static bool valid_key(const char * key)
{
    if (!key || !key[0] || strlen(key) > 60) return false;
    for (size_t i = 0; key[i]; i++) {
        char c = key[i];
        if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
              (c >= '0' && c <= '9') || c == '_' || c == '-' || c == '.'))
            return false;
    }
    return true;
}

static uint64_t now_ms(void)
{
    struct timeval tv;
    gettimeofday(&tv, NULL);
    return (uint64_t) tv.tv_sec * 1000ull + (uint64_t) tv.tv_usec / 1000ull;
}

static void utf8_copy(char * dst, size_t cap, const char * src)
{
    if (!cap) return;
    if (!dst) return;
    if (!src) {
        dst[0] = '\0';
        return;
    }
    size_t n = 0;
    size_t slen = strlen(src);
    size_t pos = 0;
    while (pos < slen && n + 1 < cap) {
        unsigned char c = (unsigned char) src[pos];
        size_t len = 1;
        if ((c & 0xe0) == 0xc0) len = 2;
        else if ((c & 0xf0) == 0xe0) len = 3;
        else if ((c & 0xf8) == 0xf0) len = 4;
        if (n + len >= cap || pos + len > slen) break;
        bool ok = true;
        for (size_t k = 1; k < len; k++) {
            if (((unsigned char) src[pos + k] & 0xc0) != 0x80) {
                ok = false;
                break;
            }
        }
        if (!ok) {
            pos++;
            continue;
        }
        memcpy(dst + n, src + pos, len);
        n += len;
        pos += len;
    }
    dst[n] = '\0';
}

static bool notification_path(const char * file, char * out, size_t size)
{
    if (!file || !file[0] || file[0] == '.' || strchr(file, '/') || strchr(file, '\\'))
        return false;
    if (strlen(file) < 6 || strcmp(file + strlen(file) - 5, ".json") != 0)
        return false;
    char dir[512];
    if (!shelf_storage_notify_dir(dir, sizeof(dir))) return false;
    int n = snprintf(out, size, "%s/%s", dir, file);
    return n >= 0 && (size_t) n < size;
}

static bool write_notification_file(const char * path, cJSON * root)
{
    char tmp[600];
    int n = snprintf(tmp, sizeof(tmp), "%s.tmp-%ld-%u", path, (long) getpid(), g_post_seq++);
    if (n < 0 || (size_t) n >= sizeof(tmp)) return false;

    char * text = cJSON_PrintUnformatted(root);
    if (!text) return false;
    FILE * f = fopen(tmp, "wb");
    if (!f) {
        free(text);
        return false;
    }
    size_t len = strlen(text);
    bool ok = fwrite(text, 1, len, f) == len;
    if (ok) ok = fflush(f) == 0;
    fclose(f);
    free(text);
    if (!ok) {
        unlink(tmp);
        return false;
    }
    if (rename(tmp, path) != 0) {
        unlink(tmp);
        return false;
    }
    return true;
}

bool shelf_notify_post(const char * app_id, const char * key,
                       const char * title, const char * body, int priority)
{
    if (!valid_app_id(app_id)) return false;
    if (!shelf_app_perm_banner(app_id)) return false;
    if (key && key[0] && !valid_key(key)) return false;
    if (priority < 0) priority = 0;
    if (priority > 2) priority = 2;

    char dir[512];
    if (!shelf_storage_notify_dir(dir, sizeof(dir))) return false;

    char file[128];
    uint64_t ts = now_ms();
    if (key && key[0]) {
        int n = snprintf(file, sizeof(file), "%s__%s.json", app_id, key);
        if (n < 0 || (size_t) n >= sizeof(file)) return false;
    } else {
        int n = snprintf(file, sizeof(file), "%s__%llu-%ld-%u.json",
                         app_id, (unsigned long long) ts, (long) getpid(), g_post_seq++);
        if (n < 0 || (size_t) n >= sizeof(file)) return false;
    }

    char path[640];
    if (!notification_path(file, path, sizeof(path))) return false;

    char title_buf[128];
    char body_buf[512];
    utf8_copy(title_buf, sizeof(title_buf), title);
    utf8_copy(body_buf, sizeof(body_buf), body);

    cJSON * root = cJSON_CreateObject();
    if (!root) return false;
    cJSON_AddStringToObject(root, "app_id", app_id);
    if (key && key[0]) cJSON_AddStringToObject(root, "key", key);
    cJSON_AddStringToObject(root, "title", title_buf);
    cJSON_AddStringToObject(root, "body", body_buf);
    cJSON_AddNumberToObject(root, "priority", priority);
    cJSON_AddNumberToObject(root, "timestamp", (double) ts);
    bool ok = write_notification_file(path, root);
    cJSON_Delete(root);
    return ok;
}

bool shelf_notify_cancel(const char * app_id, const char * key)
{
    if (!valid_app_id(app_id) || !valid_key(key)) return false;
    char file[160];
    int n = snprintf(file, sizeof(file), "%s__%s.json", app_id, key);
    if (n < 0 || (size_t) n >= sizeof(file)) return false;
    char path[640];
    if (!notification_path(file, path, sizeof(path))) return false;
    return unlink(path) == 0;
}

bool shelf_notify_cancel_all(const char * app_id)
{
    if (!valid_app_id(app_id)) return false;
    char dir[512];
    if (!shelf_storage_notify_dir(dir, sizeof(dir))) return false;
    DIR * d = opendir(dir);
    if (!d) return false;
    char prefix[40];
    snprintf(prefix, sizeof(prefix), "%s__", app_id);
    size_t plen = strlen(prefix);
    struct dirent * ent;
    bool any = false;
    while ((ent = readdir(d)) != NULL) {
        if (strncmp(ent->d_name, prefix, plen) != 0) continue;
        if (strlen(ent->d_name) < 6 || strcmp(ent->d_name + strlen(ent->d_name) - 5, ".json") != 0)
            continue;
        char path[640];
        if (notification_path(ent->d_name, path, sizeof(path)) && unlink(path) == 0)
            any = true;
    }
    closedir(d);
    return any;
}

static char * read_small_file(const char * path, size_t * len)
{
    FILE * f = fopen(path, "rb");
    if (!f) return NULL;
    char * buf = (char *) malloc(8192);
    if (!buf) {
        fclose(f);
        return NULL;
    }
    size_t n = fread(buf, 1, 8191, f);
    fclose(f);
    buf[n] = '\0';
    *len = n;
    return buf;
}

static int notif_cmp(const void * a, const void * b)
{
    const shelf_notification_t * x = (const shelf_notification_t *) a;
    const shelf_notification_t * y = (const shelf_notification_t *) b;
    if (x->timestamp != y->timestamp)
        return x->timestamp > y->timestamp ? -1 : 1;
    return strcmp(y->file, x->file);
}

int shelf_notify_list(shelf_notification_t * out, int max)
{
    if (!out || max <= 0) return 0;
    char dir[512];
    if (!shelf_storage_notify_dir(dir, sizeof(dir))) return 0;
    DIR * d = opendir(dir);
    if (!d) return 0;

    int count = 0;
    struct dirent * ent;
    while ((ent = readdir(d)) != NULL && count < max) {
        if (strlen(ent->d_name) < 6 ||
            strcmp(ent->d_name + strlen(ent->d_name) - 5, ".json") != 0)
            continue;
        char path[640];
        if (!notification_path(ent->d_name, path, sizeof(path))) continue;
        size_t len = 0;
        char * text = read_small_file(path, &len);
        if (!text) continue;
        cJSON * root = cJSON_ParseWithLength(text, len);
        free(text);
        if (!root) continue;
        cJSON * app = cJSON_GetObjectItemCaseSensitive(root, "app_id");
        if (!cJSON_IsString(app) || !valid_app_id(app->valuestring)) {
            cJSON_Delete(root);
            continue;
        }
        shelf_notification_t * n = &out[count];
        memset(n, 0, sizeof(*n));
        snprintf(n->file, sizeof(n->file), "%s", ent->d_name);
        snprintf(n->app_id, sizeof(n->app_id), "%s", app->valuestring);
        cJSON * title = cJSON_GetObjectItemCaseSensitive(root, "title");
        cJSON * body = cJSON_GetObjectItemCaseSensitive(root, "body");
        cJSON * priority = cJSON_GetObjectItemCaseSensitive(root, "priority");
        cJSON * timestamp = cJSON_GetObjectItemCaseSensitive(root, "timestamp");
        if (cJSON_IsString(title)) utf8_copy(n->title, sizeof(n->title), title->valuestring);
        if (cJSON_IsString(body)) utf8_copy(n->body, sizeof(n->body), body->valuestring);
        if (cJSON_IsNumber(priority)) {
            n->priority = (int) priority->valuedouble;
            if (n->priority < 0) n->priority = 0;
            if (n->priority > 2) n->priority = 2;
        }
        if (cJSON_IsNumber(timestamp) && timestamp->valuedouble > 0)
            n->timestamp = (uint64_t) timestamp->valuedouble;
        cJSON_Delete(root);
        count++;
    }
    closedir(d);
    qsort(out, (size_t) count, sizeof(out[0]), notif_cmp);
    return count;
}

bool shelf_notify_dismiss(const char * file)
{
    char path[640];
    if (!notification_path(file, path, sizeof(path))) return false;
    return unlink(path) == 0;
}

void shelf_notify_clear_all(void)
{
    char dir[512];
    if (!shelf_storage_notify_dir(dir, sizeof(dir))) return;
    DIR * d = opendir(dir);
    if (!d) return;
    struct dirent * ent;
    while ((ent = readdir(d)) != NULL) {
        if (strlen(ent->d_name) < 6 ||
            strcmp(ent->d_name + strlen(ent->d_name) - 5, ".json") != 0)
            continue;
        char path[640];
        if (notification_path(ent->d_name, path, sizeof(path)))
            unlink(path);
    }
    closedir(d);
}
