/*
 * Music library: recursive scan, tag reading, and a persistent cache
 * (.Firmware/shelf/music.db).  The cache is keyed by path + size + mtime so
 * a reboot only reads headers for files that actually changed.
 */
#include "shelf_library.h"
#include "shelf.h"

#include <dirent.h>
#include <errno.h>
#include <limits.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <unistd.h>

#define LIBRARY_DB_VERSION 3
#define LIBRARY_MAX_DEPTH 8
#define LIBRARY_MAX_TRACKS 12000
#define LIBRARY_DB_FIELDS 17

typedef struct {
    char path[SHELF_PATH_LEN];
    uint64_t size;
    int64_t mtime;
} scan_file_t;

typedef struct {
    scan_file_t * items;
    int count;
    int cap;
} file_list_t;

static bool audio_format(const char * name, char out[8])
{
    const char * dot = strrchr(name, '.');
    if (!dot) return false;
    if (strcasecmp(dot, ".flac") == 0) { memcpy(out, "flac", 5); return true; }
    if (strcasecmp(dot, ".mp3") == 0) { memcpy(out, "mp3", 4); return true; }
    if (strcasecmp(dot, ".wav") == 0) { memcpy(out, "wav", 4); return true; }
    if (strcasecmp(dot, ".aif") == 0 || strcasecmp(dot, ".aiff") == 0) {
        memcpy(out, "aiff", 5);
        return true;
    }
    if (strcasecmp(dot, ".aac") == 0) { memcpy(out, "aac", 4); return true; }
    if (strcasecmp(dot, ".m4a") == 0) { memcpy(out, "m4a", 4); return true; }
    if (strcasecmp(dot, ".opus") == 0) { memcpy(out, "opus", 5); return true; }
    if (strcasecmp(dot, ".ogg") == 0 || strcasecmp(dot, ".oga") == 0) {
        memcpy(out, "ogg", 4);
        return true;
    }
    return false;
}

static void title_fallback(const char * path, char * out, size_t cap)
{
    const char * base = strrchr(path, '/');
    base = base ? base + 1 : path;
    size_t n = strnlen(base, cap ? cap - 1 : 0);
    memcpy(out, base, n);
    out[n] = '\0';
    char * dot = strrchr(out, '.');
    if (dot && dot != out) *dot = '\0';
}

static void db_field(char * dst, size_t cap, const char * src)
{
    if (!dst || cap == 0) return;
    if (!src) { dst[0] = '\0'; return; }
    size_t o = 0;
    for (size_t i = 0; src[i] && o + 1 < cap; i++) {
        unsigned char c = (unsigned char) src[i];
        if (c == '\t' || c == '\r' || c == '\n' || c < 0x20) c = ' ';
        dst[o++] = (char) c;
    }
    dst[o] = '\0';
}

static bool file_list_add(file_list_t * list, const char * path, const struct stat * st)
{
    if (list->count >= LIBRARY_MAX_TRACKS) return true;
    if (list->count == list->cap) {
        int ncap = list->cap ? list->cap * 2 : 64;
        scan_file_t * grown = (scan_file_t *) realloc(list->items, (size_t) ncap * sizeof(*grown));
        if (!grown) return false;
        list->items = grown;
        list->cap = ncap;
    }
    scan_file_t * f = &list->items[list->count++];
    memset(f, 0, sizeof(*f));
    if (snprintf(f->path, sizeof(f->path), "%s", path) >= (int) sizeof(f->path)) {
        list->count--;
        return true;
    }
    f->size = (uint64_t) st->st_size;
    f->mtime = (int64_t) st->st_mtime;
    return true;
}

static void scan_root(const char * dir, int depth, file_list_t * list);

static void scan_directory(const char * dir, int depth, file_list_t * list)
{
    DIR * d = opendir(dir);
    if (!d) return;
    struct dirent * ent;
    while ((ent = readdir(d)) != NULL) {
        if (ent->d_name[0] == '.') continue;
        char full[SHELF_PATH_LEN];
        if (snprintf(full, sizeof(full), "%s/%s", dir, ent->d_name) >= (int) sizeof(full))
            continue;
        struct stat st;
        if (lstat(full, &st) != 0) continue;
        if (S_ISDIR(st.st_mode)) {
            if (depth + 1 <= LIBRARY_MAX_DEPTH) scan_directory(full, depth + 1, list);
        } else if (S_ISREG(st.st_mode)) {
            char fmt[8];
            const char * name = strrchr(full, '/');
            name = name ? name + 1 : full;
            if (audio_format(name, fmt)) {
                if (!file_list_add(list, full, &st)) {
                    shelf_log("library: out of memory while collecting files");
                    break;
                }
            }
        }
    }
    closedir(d);
}

static void scan_root(const char * dir, int depth, file_list_t * list)
{
    struct stat st;
    if (stat(dir, &st) != 0 || !S_ISDIR(st.st_mode)) {
        shelf_log("library: cannot read %s: %s", dir, strerror(errno));
        return;
    }
    scan_directory(dir, depth, list);
}

static int scan_file_path_cmp(const void * a, const void * b)
{
    const scan_file_t * x = (const scan_file_t *) a;
    const scan_file_t * y = (const scan_file_t *) b;
    return strcmp(x->path, y->path);
}

static int track_path_cmp(const void * a, const void * b)
{
    const shelf_track_t * x = (const shelf_track_t *) a;
    const shelf_track_t * y = (const shelf_track_t *) b;
    return strcmp(x->path, y->path);
}

static int text_cmp(const char * a, const char * b)
{
    int c = strcasecmp(a ? a : "", b ? b : "");
    if (c) return c;
    return strcmp(a ? a : "", b ? b : "");
}

static int track_display_cmp(const void * a, const void * b)
{
    const shelf_track_t * x = (const shelf_track_t *) a;
    const shelf_track_t * y = (const shelf_track_t *) b;
    const char * xa = x->tags.album_artist[0] ? x->tags.album_artist : x->tags.artist;
    const char * ya = y->tags.album_artist[0] ? y->tags.album_artist : y->tags.artist;
    int c = text_cmp(xa, ya);
    if (c) return c;
    c = text_cmp(x->tags.album, y->tags.album);
    if (c) return c;
    if (x->tags.disc != y->tags.disc) return x->tags.disc < y->tags.disc ? -1 : 1;
    if (x->tags.track != y->tags.track) return x->tags.track < y->tags.track ? -1 : 1;
    c = text_cmp(x->tags.title, y->tags.title);
    if (c) return c;
    return strcmp(x->path, y->path);
}

static void fill_track(shelf_track_t * track, const scan_file_t * file)
{
    memset(track, 0, sizeof(*track));
    snprintf(track->path, sizeof(track->path), "%s", file->path);
    track->size = file->size;
    track->mtime = file->mtime;
    const char * name = strrchr(file->path, '/');
    name = name ? name + 1 : file->path;
    audio_format(name, track->format);
    shelf_tags_read(file->path, &track->tags);
    if (!track->tags.title[0]) title_fallback(file->path, track->tags.title, sizeof(track->tags.title));
}

/* Persistent cache.  17 tab-separated fields:
 * path, size, mtime, format, duration, rate, channels, title, artist, album,
 * album_artist, genre, track, disc, year, replaygain track gain, replaygain
 * album gain (dB as text; empty when the file has no such tag) */
static bool cache_load(const char * path, shelf_track_t ** out, int * out_count)
{
    *out = NULL;
    *out_count = 0;
    FILE * f = fopen(path, "rb");
    if (!f) return false;
    char header[64];
    if (!fgets(header, sizeof(header), f) ||
        strncmp(header, "# shelf music db ", 17) != 0 ||
        atoi(header + 17) != LIBRARY_DB_VERSION) {
        fclose(f);
        return false;
    }

    shelf_track_t * list = NULL;
    int count = 0, cap = 0;
    char line[4096];
    while (fgets(line, sizeof(line), f)) {
        size_t n = strlen(line);
        while (n > 0 && (line[n - 1] == '\n' || line[n - 1] == '\r')) line[--n] = '\0';
        if (!line[0]) continue;
        if (count >= LIBRARY_MAX_TRACKS) break;
        char * field[LIBRARY_DB_FIELDS];
        char * p = line;
        bool bad = false;
        for (int i = 0; i < LIBRARY_DB_FIELDS; i++) {
            field[i] = p;
            if (i < LIBRARY_DB_FIELDS - 1) {
                char * tab = strchr(p, '\t');
                if (!tab) { bad = true; break; }
                *tab = '\0';
                p = tab + 1;
            }
        }
        if (bad || strlen(field[0]) >= SHELF_PATH_LEN) continue;
        shelf_track_t t;
        memset(&t, 0, sizeof(t));
        snprintf(t.path, sizeof(t.path), "%s", field[0]);
        t.size = strtoull(field[1], NULL, 10);
        t.mtime = strtoll(field[2], NULL, 10);
        snprintf(t.format, sizeof(t.format), "%s", field[3]);
        t.tags.duration_ms = strtoull(field[4], NULL, 10);
        t.tags.sample_rate = (uint32_t) strtoul(field[5], NULL, 10);
        t.tags.channels = (uint32_t) strtoul(field[6], NULL, 10);
        snprintf(t.tags.title, sizeof(t.tags.title), "%s", field[7]);
        snprintf(t.tags.artist, sizeof(t.tags.artist), "%s", field[8]);
        snprintf(t.tags.album, sizeof(t.tags.album), "%s", field[9]);
        snprintf(t.tags.album_artist, sizeof(t.tags.album_artist), "%s", field[10]);
        snprintf(t.tags.genre, sizeof(t.tags.genre), "%s", field[11]);
        t.tags.track = atoi(field[12]);
        t.tags.disc = atoi(field[13]);
        t.tags.year = atoi(field[14]);
        if (field[15][0]) {
            t.tags.rg_track_gain = strtof(field[15], NULL);
            t.tags.has_rg_track = 1;
        }
        if (field[16][0]) {
            t.tags.rg_album_gain = strtof(field[16], NULL);
            t.tags.has_rg_album = 1;
        }

        if (count == cap) {
            int ncap = cap ? cap * 2 : 64;
            shelf_track_t * grown = (shelf_track_t *) realloc(list, (size_t) ncap * sizeof(*grown));
            if (!grown) break;
            list = grown;
            cap = ncap;
        }
        list[count++] = t;
    }
    fclose(f);
    *out = list;
    *out_count = count;
    return true;
}

static bool cache_write(const char * path, const shelf_track_t * tracks, int count)
{
    char tmp[SHELF_PATH_LEN + 32];
    if (snprintf(tmp, sizeof(tmp), "%s.tmp", path) >= (int) sizeof(tmp)) return false;
    FILE * f = fopen(tmp, "wb");
    if (!f) return false;
    fprintf(f, "# shelf music db %d\n", LIBRARY_DB_VERSION);
    for (int i = 0; i < count; i++) {
        const shelf_track_t * t = &tracks[i];
        char fp[SHELF_PATH_LEN + 1], ft[256], fa[256], fal[256], faa[256], fg[128];
        db_field(fp, sizeof(fp), t->path);
        db_field(ft, sizeof(ft), t->tags.title);
        db_field(fa, sizeof(fa), t->tags.artist);
        db_field(fal, sizeof(fal), t->tags.album);
        db_field(faa, sizeof(faa), t->tags.album_artist);
        db_field(fg, sizeof(fg), t->tags.genre);
        char rg_track[24] = "", rg_album[24] = "";
        if (t->tags.has_rg_track)
            snprintf(rg_track, sizeof(rg_track), "%.2f", (double) t->tags.rg_track_gain);
        if (t->tags.has_rg_album)
            snprintf(rg_album, sizeof(rg_album), "%.2f", (double) t->tags.rg_album_gain);
        fprintf(f, "%s\t%llu\t%lld\t%s\t%llu\t%u\t%u\t%s\t%s\t%s\t%s\t%s\t%d\t%d\t%d\t%s\t%s\n",
                fp, (unsigned long long) t->size, (long long) t->mtime,
                t->format, (unsigned long long) t->tags.duration_ms,
                t->tags.sample_rate, t->tags.channels,
                ft, fa, fal, faa, fg,
                t->tags.track, t->tags.disc, t->tags.year,
                rg_track, rg_album);
    }
    if (fflush(f) != 0) { fclose(f); unlink(tmp); return false; }
    int fd = fileno(f);
    if (fd >= 0) fsync(fd);
    fclose(f);
    if (rename(tmp, path) != 0) {
        unlink(tmp);
        return false;
    }
    return true;
}

void shelf_library_free(shelf_library_t * library)
{
    if (!library) return;
    free(library->tracks);
    library->tracks = NULL;
    library->count = 0;
}

bool shelf_library_scan(shelf_library_t * library)
{
    if (!library) return false;

    char shelf_music[SHELF_PATH_LEN];
    shelf_path(shelf_music, sizeof(shelf_music), "/music");
    const char * card_music = getenv("SHELF_CARD_MUSIC");
    if (!card_music || !card_music[0]) card_music = "/card/Music";

    file_list_t files;
    memset(&files, 0, sizeof(files));
    scan_root(card_music, 0, &files);
    scan_root(shelf_music, 0, &files);
    if (files.count > 0)
        qsort(files.items, (size_t) files.count, sizeof(files.items[0]), scan_file_path_cmp);

    char db_path[SHELF_PATH_LEN];
    shelf_path(db_path, sizeof(db_path), "/music.db");
    shelf_track_t * cached = NULL;
    int cached_count = 0;
    bool cache_ok = cache_load(db_path, &cached, &cached_count);
    if (cache_ok && cached_count > 0)
        qsort(cached, (size_t) cached_count, sizeof(cached[0]), track_path_cmp);

    shelf_track_t * final = NULL;
    int final_count = 0, final_cap = 0;
    int cache_index = 0, used_cache = 0, new_count = 0, changed_count = 0;
    bool oom = false;

    for (int i = 0; i < files.count; i++) {
        const scan_file_t * file = &files.items[i];
        while (cache_index < cached_count &&
               strcmp(cached[cache_index].path, file->path) < 0)
            cache_index++;
        shelf_track_t t;
        if (cache_index < cached_count && strcmp(cached[cache_index].path, file->path) == 0) {
            shelf_track_t * c = &cached[cache_index++];
            used_cache++;
            if (c->size == file->size && c->mtime == file->mtime) {
                t = *c;
            } else {
                fill_track(&t, file);
                changed_count++;
            }
        } else {
            fill_track(&t, file);
            new_count++;
        }
        if (final_count == final_cap) {
            int ncap = final_cap ? final_cap * 2 : 64;
            shelf_track_t * grown = (shelf_track_t *) realloc(final, (size_t) ncap * sizeof(*grown));
            if (!grown) { oom = true; break; }
            final = grown;
            final_cap = ncap;
        }
        final[final_count++] = t;
    }

    int removed = cached_count - used_cache;
    bool changed = !cache_ok || new_count > 0 || changed_count > 0 || removed > 0;
    if (oom)
        shelf_log("library: out of memory after %d tracks", final_count);

    free(cached);
    free(files.items);

    if (final_count > 0)
        qsort(final, (size_t) final_count, sizeof(final[0]), track_display_cmp);

    if (changed && !oom) {
        if (!cache_write(db_path, final, final_count))
            shelf_log("library: cannot write %s: %s", db_path, strerror(errno));
    }

    shelf_library_free(library);
    library->tracks = final;
    library->count = final_count;
    shelf_log("library: %d tracks (%d new, %d changed, %d removed) from %s and %s",
              final_count, new_count, changed_count, removed, card_music, shelf_music);
    return !oom;
}
