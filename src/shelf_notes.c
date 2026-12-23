#include "shelf_notes.h"
#include "shelf.h"
#include "shelf_storage.h"

#include <dirent.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#define NOTE_MAGIC "# shelf note v1"
#define LEGACY_NAME "note.txt"

static bool notes_dir(char * out, size_t size)
{
    return shelf_storage_app_dir("notes", out, size);
}

static bool safe_note_file(const char * file)
{
    if (!file || !file[0]) return false;
    if (strstr(file, "/") || strstr(file, "\\") || strstr(file, "..")) return false;
    size_t n = strlen(file);
    return n > 5 && strcmp(file + n - 5, ".note") == 0;
}

static void sanitize_line(char * dst, size_t cap, const char * src)
{
    if (!dst || cap == 0) return;
    if (!src) { dst[0] = '\0'; return; }
    size_t o = 0;
    for (const char * p = src; *p && o + 1 < cap; p++) {
        unsigned char c = (unsigned char) *p;
        if (c == '\n' || c == '\r' || c == '\t') c = ' ';
        dst[o++] = (char) c;
    }
    dst[o] = '\0';
}

static void make_preview(const char * body, char * out, size_t cap)
{
    if (!out || cap == 0) return;
    if (!body) { out[0] = '\0'; return; }
    size_t o = 0;
    bool last_space = true;
    for (const unsigned char * p = (const unsigned char *) body; *p && o + 1 < cap; p++) {
        unsigned char c = *p;
        if (c == '\n' || c == '\r' || c == '\t') c = ' ';
        if (c == ' ') {
            if (last_space) continue;
            last_space = true;
        } else {
            last_space = false;
        }
        out[o++] = (char) c;
    }
    while (o > 0 && out[o - 1] == ' ') o--;
    out[o] = '\0';
}

static void make_title_from_body(const char * body, char * out, size_t cap)
{
    if (!out || cap == 0) return;
    out[0] = '\0';
    if (!body) return;
    const char * p = body;
    while (*p == '\n' || *p == '\r' || *p == ' ' || *p == '\t') p++;
    size_t o = 0;
    while (*p && *p != '\n' && *p != '\r' && o + 1 < cap) out[o++] = *p++;
    while (o > 0 && (out[o - 1] == ' ' || out[o - 1] == '\t')) o--;
    out[o] = '\0';
    if (!out[0]) snprintf(out, cap, "旧笔记");
}

static bool note_path(const char * file, char * out, size_t size)
{
    if (!safe_note_file(file)) return false;
    char dir[640];
    if (!notes_dir(dir, sizeof(dir))) return false;
    return snprintf(out, size, "%s/%s", dir, file) < (int) size;
}

bool shelf_notes_exists(const char * file)
{
    char path[768];
    return note_path(file, path, sizeof(path)) && access(path, F_OK) == 0;
}

bool shelf_notes_save(const char * file, const char * title, const char * body,
                      char * out_file, size_t out_file_size)
{
    char dir[640];
    if (!notes_dir(dir, sizeof(dir))) return false;
    char name[SHELF_NOTE_FILE_MAX];
    if (file && file[0]) {
        if (!safe_note_file(file)) return false;
        snprintf(name, sizeof(name), "%s", file);
    } else {
        static unsigned seq;
        int64_t now = (int64_t) time(NULL);
        for (int tries = 0; tries < 100; tries++) {
            snprintf(name, sizeof(name), "n_%lld_%u.note", (long long) now, seq++);
            char test[768];
            snprintf(test, sizeof(test), "%s/%s", dir, name);
            if (access(test, F_OK) != 0) break;
        }
    }
    char path[768], tmp[800];
    snprintf(path, sizeof(path), "%s/%s", dir, name);
    snprintf(tmp, sizeof(tmp), "%s.tmp", path);
    char clean_title[SHELF_NOTE_TITLE_MAX];
    sanitize_line(clean_title, sizeof(clean_title), title);
    FILE * f = fopen(tmp, "wb");
    if (!f) return false;
    int64_t now = (int64_t) time(NULL);
    fprintf(f, "%s\ntitle=%s\nupdated=%lld\n", NOTE_MAGIC, clean_title, (long long) now);
    const char * b = body ? body : "";
    size_t blen = strlen(b);
    if (blen > SHELF_NOTE_BODY_MAX) blen = SHELF_NOTE_BODY_MAX;
    bool ok = fwrite(b, 1, blen, f) == blen;
    if (ok) ok = fflush(f) == 0;
    if (ok) {
        int fd = fileno(f);
        if (fd >= 0) fsync(fd);
    }
    fclose(f);
    if (!ok || rename(tmp, path) != 0) {
        unlink(tmp);
        return false;
    }
    if (out_file && out_file_size) snprintf(out_file, out_file_size, "%s", name);
    return true;
}

bool shelf_notes_load(const char * file, char * title, size_t title_size,
                      char * body, size_t body_size, int64_t * updated)
{
    char path[768];
    if (!note_path(file, path, sizeof(path))) return false;
    FILE * f = fopen(path, "rb");
    if (!f) return false;
    char line[512];
    if (!fgets(line, sizeof(line), f)) { fclose(f); return false; }
    char * nl = strpbrk(line, "\r\n");
    if (nl) *nl = '\0';
    if (strcmp(line, NOTE_MAGIC) != 0) { fclose(f); return false; }
    char tbuf[SHELF_NOTE_TITLE_MAX] = "";
    int64_t upd = 0;
    for (int i = 0; i < 2; i++) {
        if (!fgets(line, sizeof(line), f)) break;
        nl = strpbrk(line, "\r\n");
        if (nl) *nl = '\0';
        if (strncmp(line, "title=", 6) == 0)
            snprintf(tbuf, sizeof(tbuf), "%.*s", (int) sizeof(tbuf) - 1, line + 6);
        else if (strncmp(line, "updated=", 8) == 0) upd = strtoll(line + 8, NULL, 10);
    }
    if (title && title_size) snprintf(title, title_size, "%s", tbuf);
    if (updated) *updated = upd;
    size_t got = 0;
    if (body && body_size > 1) {
        got = fread(body, 1, body_size - 1, f);
        body[got] = '\0';
    }
    fclose(f);
    return true;
}

static int note_info_cmp(const void * a, const void * b)
{
    const shelf_note_info_t * x = (const shelf_note_info_t *) a;
    const shelf_note_info_t * y = (const shelf_note_info_t *) b;
    if (x->updated != y->updated) return x->updated > y->updated ? -1 : 1;
    return strcmp(x->file, y->file);
}

static bool read_info(const char * dir, const char * name, shelf_note_info_t * info)
{
    char path[800];
    snprintf(path, sizeof(path), "%s/%s", dir, name);
    FILE * f = fopen(path, "rb");
    if (!f) return false;
    char line[512];
    if (!fgets(line, sizeof(line), f)) { fclose(f); return false; }
    char * nl = strpbrk(line, "\r\n");
    if (nl) *nl = '\0';
    if (strcmp(line, NOTE_MAGIC) != 0) { fclose(f); return false; }
    memset(info, 0, sizeof(*info));
    snprintf(info->file, sizeof(info->file), "%s", name);
    for (int i = 0; i < 2; i++) {
        if (!fgets(line, sizeof(line), f)) break;
        nl = strpbrk(line, "\r\n");
        if (nl) *nl = '\0';
        if (strncmp(line, "title=", 6) == 0)
            snprintf(info->title, sizeof(info->title), "%.*s",
                     (int) sizeof(info->title) - 1, line + 6);
        else if (strncmp(line, "updated=", 8) == 0)
            info->updated = strtoll(line + 8, NULL, 10);
    }
    char body[SHELF_NOTE_BODY_MAX + 1];
    size_t got = fread(body, 1, SHELF_NOTE_BODY_MAX, f);
    body[got] = '\0';
    fclose(f);
    make_preview(body, info->preview, sizeof(info->preview));
    if (!info->title[0]) make_title_from_body(body, info->title, sizeof(info->title));
    return true;
}

int shelf_notes_list(shelf_note_info_t * out, int max)
{
    if (!out || max <= 0) return 0;
    char dir[640];
    if (!notes_dir(dir, sizeof(dir))) return 0;
    DIR * d = opendir(dir);
    if (!d) return 0;
    int count = 0;
    struct dirent * ent;
    while ((ent = readdir(d)) != NULL && count < max) {
        size_t n = strlen(ent->d_name);
        if (n <= 5 || strcmp(ent->d_name + n - 5, ".note") != 0) continue;
        if (!read_info(dir, ent->d_name, &out[count])) continue;
        count++;
    }
    closedir(d);
    if (count > 1) qsort(out, (size_t) count, sizeof(out[0]), note_info_cmp);
    return count;
}

bool shelf_notes_delete(const char * file)
{
    char path[768];
    if (!note_path(file, path, sizeof(path))) return false;
    return unlink(path) == 0;
}

static void migrate_legacy(void)
{
    char dir[640];
    if (!notes_dir(dir, sizeof(dir))) return;
    char legacy[768];
    snprintf(legacy, sizeof(legacy), "%s/%s", dir, LEGACY_NAME);
    FILE * f = fopen(legacy, "rb");
    if (!f) return;
    fseek(f, 0, SEEK_END);
    long size = ftell(f);
    if (size < 0 || size > SHELF_NOTE_BODY_MAX) { fclose(f); return; }
    fseek(f, 0, SEEK_SET);
    char * body = (char *) malloc((size_t) size + 1);
    if (!body) { fclose(f); return; }
    size_t got = fread(body, 1, (size_t) size, f);
    fclose(f);
    body[got] = '\0';
    char title[SHELF_NOTE_TITLE_MAX];
    make_title_from_body(body, title, sizeof(title));
    char out[SHELF_NOTE_FILE_MAX];
    if (shelf_notes_save(NULL, title, body, out, sizeof(out))) {
        char done[800];
        snprintf(done, sizeof(done), "%s/migrated_%s", dir, LEGACY_NAME);
        rename(legacy, done);
        shelf_log("notes: migrated legacy note.txt -> %s", out);
    }
    free(body);
}

void shelf_notes_init(void)
{
    char dir[640];
    if (!notes_dir(dir, sizeof(dir))) return;
    /* Only migrate when there are no per-note files yet. */
    DIR * d = opendir(dir);
    bool have_note_file = false;
    if (d) {
        struct dirent * ent;
        while ((ent = readdir(d)) != NULL) {
            size_t n = strlen(ent->d_name);
            if (n > 5 && strcmp(ent->d_name + n - 5, ".note") == 0) {
                have_note_file = true;
                break;
            }
        }
        closedir(d);
    }
    if (!have_note_file) migrate_legacy();
}
