#define _GNU_SOURCE
#include "shelf_sdb.h"
#include "shelf.h"

#include <ctype.h>
#include <errno.h>
#include <fcntl.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <unistd.h>

void shelf_sdb_default_path(char * out, size_t cap)
{
    shelf_path(out, cap, "/music.sdb");
}

uint64_t shelf_sdb_hash64(const void * data, size_t len)
{
    const uint8_t * p = (const uint8_t *) data;
    uint64_t h = 14695981039346656037ull;
    for (size_t i = 0; i < len; i++) {
        h ^= (uint64_t) p[i];
        h *= 1099511628211ull;
    }
    return h ? h : 1ull;
}

static uint64_t hash64_ci_str(uint64_t h, const char * s)
{
    if (!s) return h;
    for (const unsigned char * p = (const unsigned char *) s; *p; p++) {
        unsigned char c = *p;
        if (c >= 'A' && c <= 'Z') c = (unsigned char) (c - 'A' + 'a');
        h ^= (uint64_t) c;
        h *= 1099511628211ull;
    }
    return h;
}

uint64_t shelf_sdb_compute_cover_key(const char * album_artist, const char * album,
                                     const char * fallback_path)
{
    uint64_t h = 14695981039346656037ull;
    if (album && album[0]) {
        h = hash64_ci_str(h, album_artist ? album_artist : "");
        h ^= (uint64_t) '|';
        h *= 1099511628211ull;
        h = hash64_ci_str(h, album);
    } else if (fallback_path && fallback_path[0]) {
        h = shelf_sdb_hash64(fallback_path, strlen(fallback_path));
    }
    return h ? h : 1ull;
}

uint8_t shelf_sdb_format_id(const char * fmt)
{
    if (!fmt || !fmt[0]) return 0;
    if (strcasecmp(fmt, "flac") == 0) return 1;
    if (strcasecmp(fmt, "mp3") == 0) return 2;
    if (strcasecmp(fmt, "wav") == 0 || strcasecmp(fmt, "wave") == 0) return 3;
    if (strcasecmp(fmt, "aiff") == 0 || strcasecmp(fmt, "aif") == 0) return 4;
    if (strcasecmp(fmt, "aac") == 0) return 5;
    if (strcasecmp(fmt, "m4a") == 0 || strcasecmp(fmt, "alac") == 0) return 6;
    if (strcasecmp(fmt, "opus") == 0) return 7;
    if (strcasecmp(fmt, "ogg") == 0 || strcasecmp(fmt, "oga") == 0) return 8;
    return 0;
}

const char * shelf_sdb_format_name(uint8_t fmt_id)
{
    switch (fmt_id) {
    case 1: return "flac";
    case 2: return "mp3";
    case 3: return "wav";
    case 4: return "aiff";
    case 5: return "aac";
    case 6: return "m4a";
    case 7: return "opus";
    case 8: return "ogg";
    default: return "";
    }
}

/* ----------------------------------------------------------- mmap reader */

bool shelf_sdb_open(shelf_sdb_t * db, const char * path)
{
    if (!db || !path || !path[0]) return false;
    memset(db, 0, sizeof(*db));
    db->fd = -1;

    int fd = open(path, O_RDONLY | O_CLOEXEC);
    if (fd < 0) return false;
    struct stat st;
    if (fstat(fd, &st) != 0 || st.st_size < (off_t) sizeof(shelf_sdb_header_t)) {
        close(fd);
        return false;
    }
    size_t sz = (size_t) st.st_size;
    if (sz > 64u * 1024u * 1024u) {
        close(fd);
        return false;
    }
    void * map = mmap(NULL, sz, PROT_READ, MAP_SHARED, fd, 0);
    if (map == MAP_FAILED) {
        close(fd);
        return false;
    }

    const shelf_sdb_header_t * hdr = (const shelf_sdb_header_t *) map;
    if (hdr->magic != SHELF_SDB_MAGIC || hdr->version != SHELF_SDB_VERSION ||
        hdr->file_size != (uint32_t) sz ||
        hdr->track_count > SHELF_SDB_MAX_TRACKS) {
        munmap(map, sz);
        close(fd);
        return false;
    }

    /* Validate all section bounds strictly against file_size. */
    uint64_t t_end = (uint64_t) hdr->tracks_off + (uint64_t) hdr->track_count * sizeof(shelf_sdb_track_t);
    uint64_t d_end = (uint64_t) hdr->dirs_off + (uint64_t) hdr->dir_count * sizeof(shelf_sdb_dir_t);
    uint64_t al_end = (uint64_t) hdr->albums_off + (uint64_t) hdr->album_count * sizeof(shelf_sdb_album_t);
    uint64_t ar_end = (uint64_t) hdr->artists_off + (uint64_t) hdr->artist_count * sizeof(shelf_sdb_artist_t);
    uint64_t sp_end = (uint64_t) hdr->strpool_off + (uint64_t) hdr->strpool_size;
    if (t_end > sz || d_end > sz || al_end > sz || ar_end > sz || sp_end > sz ||
        hdr->strpool_size == 0) {
        munmap(map, sz);
        close(fd);
        return false;
    }
    const char * sp = (const char *) map + hdr->strpool_off;
    if (sp[0] != '\0' || sp[hdr->strpool_size - 1] != '\0') {
        munmap(map, sz);
        close(fd);
        return false;
    }

    db->fd = fd;
    db->map = map;
    db->map_size = sz;
    db->hdr = hdr;
    db->tracks = (const shelf_sdb_track_t *) ((const uint8_t *) map + hdr->tracks_off);
    db->dirs = (const shelf_sdb_dir_t *) ((const uint8_t *) map + hdr->dirs_off);
    db->albums = (const shelf_sdb_album_t *) ((const uint8_t *) map + hdr->albums_off);
    db->artists = (const shelf_sdb_artist_t *) ((const uint8_t *) map + hdr->artists_off);
    db->strpool = sp;
    db->strpool_size = hdr->strpool_size;
    return true;
}

void shelf_sdb_close(shelf_sdb_t * db)
{
    if (!db) return;
    if (db->map && db->map != MAP_FAILED) munmap(db->map, db->map_size);
    if (db->fd >= 0) close(db->fd);
    memset(db, 0, sizeof(*db));
    db->fd = -1;
}

int shelf_sdb_track_count(const shelf_sdb_t * db)
{
    return (db && db->hdr) ? (int) db->hdr->track_count : 0;
}

uint32_t shelf_sdb_rev(const shelf_sdb_t * db)
{
    return (db && db->hdr) ? db->hdr->db_rev : 0;
}

const char * shelf_sdb_str(const shelf_sdb_t * db, uint32_t off)
{
    if (!db || !db->strpool || off >= db->strpool_size) return "";
    return db->strpool + off;
}

bool shelf_sdb_get_path(const shelf_sdb_t * db, int idx, char * out, size_t cap)
{
    if (!db || !db->hdr || !out || cap == 0 ||
        idx < 0 || idx >= (int) db->hdr->track_count)
        return false;
    const shelf_sdb_track_t * t = &db->tracks[idx];
    const char * dir = shelf_sdb_str(db, t->dir_off);
    const char * file = shelf_sdb_str(db, t->file_off);
    if (dir[0]) {
        int n = snprintf(out, cap, "%s/%s", dir, file);
        return n > 0 && (size_t) n < cap;
    }
    int n = snprintf(out, cap, "%s", file);
    return n > 0 && (size_t) n < cap;
}

bool shelf_sdb_get_audio_track(const shelf_sdb_t * db, int idx, shelf_audio_track_t * out)
{
    if (!db || !db->hdr || !out ||
        idx < 0 || idx >= (int) db->hdr->track_count)
        return false;
    const shelf_sdb_track_t * t = &db->tracks[idx];
    memset(out, 0, sizeof(*out));
    if (!shelf_sdb_get_path(db, idx, out->path, sizeof(out->path))) return false;
    snprintf(out->title, sizeof(out->title), "%s", shelf_sdb_str(db, t->title_off));
    snprintf(out->artist, sizeof(out->artist), "%s", shelf_sdb_str(db, t->artist_off));
    snprintf(out->album, sizeof(out->album), "%s", shelf_sdb_str(db, t->album_off));
    snprintf(out->album_artist, sizeof(out->album_artist), "%s",
             shelf_sdb_str(db, t->album_artist_off));
    out->duration_ms = (uint64_t) t->duration_ms;
    out->file_size = t->size;
    out->cover_key = t->cover_key;
    snprintf(out->format, sizeof(out->format), "%s", shelf_sdb_format_name(t->format_id));
    out->sample_rate = t->sample_rate;
    out->track = (int) t->track_no;
    out->disc = (int) t->disc_no;
    out->year = (int) t->year;
    return true;
}

bool shelf_sdb_get_full_track(const shelf_sdb_t * db, int idx, shelf_track_t * out)
{
    if (!db || !db->hdr || !out ||
        idx < 0 || idx >= (int) db->hdr->track_count)
        return false;
    const shelf_sdb_track_t * t = &db->tracks[idx];
    memset(out, 0, sizeof(*out));
    if (!shelf_sdb_get_path(db, idx, out->path, sizeof(out->path))) return false;
    snprintf(out->format, sizeof(out->format), "%s", shelf_sdb_format_name(t->format_id));
    out->size = t->size;
    out->mtime = t->mtime;
    snprintf(out->tags.title, sizeof(out->tags.title), "%s", shelf_sdb_str(db, t->title_off));
    snprintf(out->tags.artist, sizeof(out->tags.artist), "%s", shelf_sdb_str(db, t->artist_off));
    snprintf(out->tags.album, sizeof(out->tags.album), "%s", shelf_sdb_str(db, t->album_off));
    snprintf(out->tags.album_artist, sizeof(out->tags.album_artist), "%s",
             shelf_sdb_str(db, t->album_artist_off));
    snprintf(out->tags.genre, sizeof(out->tags.genre), "%s", shelf_sdb_str(db, t->genre_off));
    out->tags.track = (int) t->track_no;
    out->tags.disc = (int) t->disc_no;
    out->tags.year = (int) t->year;
    out->tags.duration_ms = (uint64_t) t->duration_ms;
    out->tags.sample_rate = t->sample_rate;
    out->tags.channels = t->channels;
    out->start_ms = (uint64_t) t->cue_start_ms;
    out->end_ms = (uint64_t) t->cue_end_ms;
    out->cue = (t->flags & SHELF_SDB_FLAG_CUE) != 0;
    if (t->flags & SHELF_SDB_FLAG_RG_TRACK) {
        out->tags.has_rg_track = 1;
        out->tags.rg_track_gain = (float) t->rg_track_cb / 100.0f;
    }
    if (t->flags & SHELF_SDB_FLAG_RG_ALBUM) {
        out->tags.has_rg_album = 1;
        out->tags.rg_album_gain = (float) t->rg_album_cb / 100.0f;
    }
    if (t->flags & SHELF_SDB_FLAG_RG_TRACK_PEAK) {
        out->tags.has_rg_track_peak = 1;
        out->tags.rg_track_peak = (float) t->rg_track_peak_q15 / 32768.0f;
    }
    if (t->flags & SHELF_SDB_FLAG_RG_ALBUM_PEAK) {
        out->tags.has_rg_album_peak = 1;
        out->tags.rg_album_peak = (float) t->rg_album_peak_q15 / 32768.0f;
    }
    return true;
}

uint64_t shelf_sdb_cover_key(const shelf_sdb_t * db, int idx)
{
    if (!db || !db->hdr || idx < 0 || idx >= (int) db->hdr->track_count) return 0;
    return db->tracks[idx].cover_key;
}

int shelf_sdb_dir_count(const shelf_sdb_t * db)
{
    return (db && db->hdr) ? (int) db->hdr->dir_count : 0;
}

const shelf_sdb_dir_t * shelf_sdb_dir_at(const shelf_sdb_t * db, int idx)
{
    if (!db || !db->hdr || idx < 0 || idx >= (int) db->hdr->dir_count) return NULL;
    return &db->dirs[idx];
}

int shelf_sdb_album_count(const shelf_sdb_t * db)
{
    return (db && db->hdr) ? (int) db->hdr->album_count : 0;
}

const shelf_sdb_album_t * shelf_sdb_album_at(const shelf_sdb_t * db, int idx)
{
    if (!db || !db->hdr || idx < 0 || idx >= (int) db->hdr->album_count) return NULL;
    return &db->albums[idx];
}

int shelf_sdb_artist_count(const shelf_sdb_t * db)
{
    return (db && db->hdr) ? (int) db->hdr->artist_count : 0;
}

const shelf_sdb_artist_t * shelf_sdb_artist_at(const shelf_sdb_t * db, int idx)
{
    if (!db || !db->hdr || idx < 0 || idx >= (int) db->hdr->artist_count) return NULL;
    return &db->artists[idx];
}

/* ----------------------------------------------------------- string pool */

typedef struct {
    char * data;
    uint32_t size;
    uint32_t cap;
    uint32_t * buckets; /* 0 = empty, otherwise offset (always >= 1) */
    uint32_t bucket_cap;
    uint32_t entry_count;
} strpool_t;

static bool strpool_init(strpool_t * p)
{
    memset(p, 0, sizeof(*p));
    p->cap = 65536;
    p->data = (char *) malloc(p->cap);
    p->bucket_cap = 4096;
    p->buckets = (uint32_t *) calloc(p->bucket_cap, sizeof(uint32_t));
    if (!p->data || !p->buckets) {
        free(p->data);
        free(p->buckets);
        memset(p, 0, sizeof(*p));
        return false;
    }
    p->data[0] = '\0'; /* offset 0 is always "" */
    p->size = 1;
    return true;
}

static void strpool_free(strpool_t * p)
{
    if (!p) return;
    free(p->data);
    free(p->buckets);
    memset(p, 0, sizeof(*p));
}

static bool strpool_rehash(strpool_t * p, uint32_t new_cap)
{
    uint32_t * nb = (uint32_t *) calloc(new_cap, sizeof(uint32_t));
    if (!nb) return false;
    uint32_t mask = new_cap - 1u;
    for (uint32_t i = 0; i < p->bucket_cap; i++) {
        uint32_t off = p->buckets[i];
        if (!off) continue;
        const char * s = p->data + off;
        uint32_t idx = (uint32_t) shelf_sdb_hash64(s, strlen(s)) & mask;
        while (nb[idx]) idx = (idx + 1u) & mask;
        nb[idx] = off;
    }
    free(p->buckets);
    p->buckets = nb;
    p->bucket_cap = new_cap;
    return true;
}

static uint32_t strpool_intern(strpool_t * p, const char * s, size_t len)
{
    if (!s || len == 0) return 0;
    if (p->entry_count * 10u >= p->bucket_cap * 7u) {
        if (!strpool_rehash(p, p->bucket_cap * 2u)) return 0;
    }
    uint32_t mask = p->bucket_cap - 1u;
    uint32_t idx = (uint32_t) shelf_sdb_hash64(s, len) & mask;
    while (p->buckets[idx]) {
        uint32_t off = p->buckets[idx];
        const char * existing = p->data + off;
        if (strncmp(existing, s, len) == 0 && existing[len] == '\0')
            return off;
        idx = (idx + 1u) & mask;
    }
    if (p->size + (uint32_t) len + 1u > p->cap) {
        uint32_t ncap = p->cap;
        while (ncap < p->size + (uint32_t) len + 1u) ncap *= 2u;
        char * nd = (char *) realloc(p->data, ncap);
        if (!nd) return 0;
        p->data = nd;
        p->cap = ncap;
    }
    uint32_t off = p->size;
    memcpy(p->data + off, s, len);
    p->data[off + len] = '\0';
    p->size += (uint32_t) len + 1u;
    p->buckets[idx] = off;
    p->entry_count++;
    return off;
}

static uint32_t strpool_intern_cstr(strpool_t * p, const char * s)
{
    if (!s || !s[0]) return 0;
    return strpool_intern(p, s, strlen(s));
}

/* ----------------------------------------------------------- atomic writer */

static uint32_t align8(uint32_t v)
{
    return (v + 7u) & ~7u;
}

static int16_t clamp_rg_cb(float db)
{
    long v = lroundf(db * 100.0f);
    if (v < -30000) v = -30000;
    if (v > 30000) v = 30000;
    return (int16_t) v;
}

static uint16_t clamp_peak_q15(float pk)
{
    if (pk < 0.0f) pk = 0.0f;
    long v = lroundf(pk * 32768.0f);
    if (v < 0) v = 0;
    if (v > 65535) v = 65535;
    return (uint16_t) v;
}

typedef struct {
    uint64_t key;
    uint32_t idx;
} key_slot_t;

static int sdb_album_find_or_add(shelf_sdb_album_t ** arr, int * count, int * cap,
                                 key_slot_t ** ht, uint32_t * ht_cap,
                                 uint64_t key, uint32_t name_off, uint32_t artist_off,
                                 uint32_t rep_track, uint16_t year)
{
    if ((uint32_t) (*count + 1) * 10u >= (*ht_cap) * 7u) {
        uint32_t ncap = *ht_cap ? (*ht_cap * 2u) : 1024u;
        key_slot_t * nht = (key_slot_t *) calloc(ncap, sizeof(key_slot_t));
        if (!nht) return -1;
        uint32_t mask = ncap - 1u;
        for (uint32_t i = 0; i < *ht_cap; i++) {
            if (!(*ht)[i].key) continue;
            uint32_t slot = (uint32_t) (*ht)[i].key & mask;
            while (nht[slot].key) slot = (slot + 1u) & mask;
            nht[slot] = (*ht)[i];
        }
        free(*ht);
        *ht = nht;
        *ht_cap = ncap;
    }
    uint32_t mask = *ht_cap - 1u;
    uint32_t slot = (uint32_t) key & mask;
    while ((*ht)[slot].key) {
        if ((*ht)[slot].key == key) {
            int idx = (int) (*ht)[slot].idx;
            if ((*arr)[idx].track_count < 65535u) (*arr)[idx].track_count++;
            if ((*arr)[idx].year == 0 && year > 0) (*arr)[idx].year = year;
            return idx;
        }
        slot = (slot + 1u) & mask;
    }
    if (*count == *cap) {
        int ncap = *cap ? (*cap * 2) : 256;
        shelf_sdb_album_t * g = (shelf_sdb_album_t *) realloc(*arr, (size_t) ncap * sizeof(*g));
        if (!g) return -1;
        *arr = g;
        *cap = ncap;
    }
    int idx = (*count)++;
    (*arr)[idx].name_off = name_off;
    (*arr)[idx].artist_off = artist_off;
    (*arr)[idx].cover_key = key;
    (*arr)[idx].rep_track = rep_track;
    (*arr)[idx].track_count = 1;
    (*arr)[idx].year = year;
    (*ht)[slot].key = key;
    (*ht)[slot].idx = (uint32_t) idx;
    return idx;
}

static int sdb_artist_find_or_add(shelf_sdb_artist_t ** arr, int * count, int * cap,
                                  key_slot_t ** ht, uint32_t * ht_cap,
                                  uint64_t key, uint32_t name_off, uint32_t rep_track,
                                  bool new_album)
{
    if ((uint32_t) (*count + 1) * 10u >= (*ht_cap) * 7u) {
        uint32_t ncap = *ht_cap ? (*ht_cap * 2u) : 1024u;
        key_slot_t * nht = (key_slot_t *) calloc(ncap, sizeof(key_slot_t));
        if (!nht) return -1;
        uint32_t mask = ncap - 1u;
        for (uint32_t i = 0; i < *ht_cap; i++) {
            if (!(*ht)[i].key) continue;
            uint32_t slot = (uint32_t) (*ht)[i].key & mask;
            while (nht[slot].key) slot = (slot + 1u) & mask;
            nht[slot] = (*ht)[i];
        }
        free(*ht);
        *ht = nht;
        *ht_cap = ncap;
    }
    uint32_t mask = *ht_cap - 1u;
    uint32_t slot = (uint32_t) key & mask;
    while ((*ht)[slot].key) {
        if ((*ht)[slot].key == key) {
            int idx = (int) (*ht)[slot].idx;
            if ((*arr)[idx].track_count < 65535u) (*arr)[idx].track_count++;
            if (new_album && (*arr)[idx].album_count < 65535u) (*arr)[idx].album_count++;
            return idx;
        }
        slot = (slot + 1u) & mask;
    }
    if (*count == *cap) {
        int ncap = *cap ? (*cap * 2) : 256;
        shelf_sdb_artist_t * g = (shelf_sdb_artist_t *) realloc(*arr, (size_t) ncap * sizeof(*g));
        if (!g) return -1;
        *arr = g;
        *cap = ncap;
    }
    int idx = (*count)++;
    (*arr)[idx].name_off = name_off;
    (*arr)[idx].rep_track = rep_track;
    (*arr)[idx].track_count = 1;
    (*arr)[idx].album_count = 1;
    (*arr)[idx].pad = 0;
    (*ht)[slot].key = key;
    (*ht)[slot].idx = (uint32_t) idx;
    return idx;
}

static bool write_all(FILE * f, const void * buf, size_t n)
{
    if (n == 0) return true;
    return fwrite(buf, 1, n, f) == n;
}

static bool write_pad(FILE * f, size_t n)
{
    static const uint8_t zeros[8] = {0};
    return n == 0 || fwrite(zeros, 1, n, f) == n;
}

bool shelf_sdb_write(const char * path, uint32_t db_rev,
                     const shelf_track_t * tracks, int track_count,
                     const shelf_sdb_dir_input_t * dirs, int dir_count)
{
    if (!path || !path[0] || track_count < 0 || dir_count < 0) return false;
    if (track_count > SHELF_SDB_MAX_TRACKS) track_count = SHELF_SDB_MAX_TRACKS;

    strpool_t sp;
    if (!strpool_init(&sp)) return false;

    shelf_sdb_track_t * out_tracks = track_count > 0
        ? (shelf_sdb_track_t *) calloc((size_t) track_count, sizeof(*out_tracks))
        : NULL;
    shelf_sdb_dir_t * out_dirs = dir_count > 0
        ? (shelf_sdb_dir_t *) calloc((size_t) dir_count, sizeof(*out_dirs))
        : NULL;
    if ((track_count > 0 && !out_tracks) || (dir_count > 0 && !out_dirs)) {
        free(out_tracks);
        free(out_dirs);
        strpool_free(&sp);
        return false;
    }

    shelf_sdb_album_t * out_albums = NULL;
    int album_count = 0, album_cap = 0;
    key_slot_t * album_ht = NULL;
    uint32_t album_ht_cap = 0;

    shelf_sdb_artist_t * out_artists = NULL;
    int artist_count = 0, artist_cap = 0;
    key_slot_t * artist_ht = NULL;
    uint32_t artist_ht_cap = 0;

    for (int i = 0; i < dir_count; i++) {
        out_dirs[i].path_hash = shelf_sdb_hash64(dirs[i].path, strlen(dirs[i].path));
        out_dirs[i].mtime = dirs[i].mtime;
        out_dirs[i].path_off = strpool_intern_cstr(&sp, dirs[i].path);
        out_dirs[i].entry_count = dirs[i].entry_count;
    }

    for (int i = 0; i < track_count; i++) {
        const shelf_track_t * src = &tracks[i];
        shelf_sdb_track_t * dst = &out_tracks[i];
        const char * slash = strrchr(src->path, '/');
        if (slash && slash > src->path) {
            dst->dir_off = strpool_intern(&sp, src->path, (size_t) (slash - src->path));
            dst->file_off = strpool_intern_cstr(&sp, slash + 1);
        } else {
            dst->dir_off = 0;
            dst->file_off = strpool_intern_cstr(&sp, src->path);
        }
        dst->title_off = strpool_intern_cstr(&sp, src->tags.title);
        dst->artist_off = strpool_intern_cstr(&sp, src->tags.artist);
        dst->album_off = strpool_intern_cstr(&sp, src->tags.album);
        dst->album_artist_off = strpool_intern_cstr(&sp, src->tags.album_artist);
        dst->genre_off = strpool_intern_cstr(&sp, src->tags.genre);
        dst->duration_ms = src->tags.duration_ms > 0xFFFFFFFFull
            ? 0xFFFFFFFFu : (uint32_t) src->tags.duration_ms;
        dst->size = src->size;
        dst->mtime = src->mtime;
        const char * aa = src->tags.album_artist[0] ? src->tags.album_artist : src->tags.artist;
        dst->cover_key = shelf_sdb_compute_cover_key(aa, src->tags.album, src->path);
        dst->sample_rate = src->tags.sample_rate;
        dst->cue_start_ms = src->start_ms > 0xFFFFFFFFull ? 0xFFFFFFFFu : (uint32_t) src->start_ms;
        dst->cue_end_ms = src->end_ms > 0xFFFFFFFFull ? 0xFFFFFFFFu : (uint32_t) src->end_ms;
        dst->track_no = src->tags.track > 0 && src->tags.track < 65535
            ? (uint16_t) src->tags.track : 0;
        dst->disc_no = src->tags.disc > 0 && src->tags.disc < 65535
            ? (uint16_t) src->tags.disc : 0;
        dst->year = src->tags.year > 0 && src->tags.year < 65535
            ? (uint16_t) src->tags.year : 0;
        dst->format_id = shelf_sdb_format_id(src->format);
        dst->channels = src->tags.channels > 255 ? 255 : (uint8_t) src->tags.channels;
        uint8_t fl = 0;
        if (src->cue) fl |= SHELF_SDB_FLAG_CUE;
        if (src->tags.has_rg_track) {
            fl |= SHELF_SDB_FLAG_RG_TRACK;
            dst->rg_track_cb = clamp_rg_cb(src->tags.rg_track_gain);
        }
        if (src->tags.has_rg_album) {
            fl |= SHELF_SDB_FLAG_RG_ALBUM;
            dst->rg_album_cb = clamp_rg_cb(src->tags.rg_album_gain);
        }
        if (src->tags.has_rg_track_peak) {
            fl |= SHELF_SDB_FLAG_RG_TRACK_PEAK;
            dst->rg_track_peak_q15 = clamp_peak_q15(src->tags.rg_track_peak);
        }
        if (src->tags.has_rg_album_peak) {
            fl |= SHELF_SDB_FLAG_RG_ALBUM_PEAK;
            dst->rg_album_peak_q15 = clamp_peak_q15(src->tags.rg_album_peak);
        }
        dst->flags = fl;

        /* Pre-aggregate Album & Artist tables in O(1) amortized time. */
        int prev_albums = album_count;
        if (src->tags.album[0]) {
            sdb_album_find_or_add(&out_albums, &album_count, &album_cap,
                                  &album_ht, &album_ht_cap,
                                  dst->cover_key, dst->album_off,
                                  dst->album_artist_off ? dst->album_artist_off : dst->artist_off,
                                  (uint32_t) i, dst->year);
        }
        bool added_album = (album_count > prev_albums);
        if (aa && aa[0]) {
            uint64_t akey = hash64_ci_str(14695981039346656037ull, aa);
            if (!akey) akey = 1ull;
            uint32_t aoff = dst->album_artist_off ? dst->album_artist_off : dst->artist_off;
            sdb_artist_find_or_add(&out_artists, &artist_count, &artist_cap,
                                   &artist_ht, &artist_ht_cap,
                                   akey, aoff, (uint32_t) i, added_album);
        }
    }

    uint32_t tracks_off = align8((uint32_t) sizeof(shelf_sdb_header_t));
    uint32_t tracks_bytes = (uint32_t) track_count * (uint32_t) sizeof(shelf_sdb_track_t);
    uint32_t dirs_off = align8(tracks_off + tracks_bytes);
    uint32_t dirs_bytes = (uint32_t) dir_count * (uint32_t) sizeof(shelf_sdb_dir_t);
    uint32_t albums_off = align8(dirs_off + dirs_bytes);
    uint32_t albums_bytes = (uint32_t) album_count * (uint32_t) sizeof(shelf_sdb_album_t);
    uint32_t artists_off = align8(albums_off + albums_bytes);
    uint32_t artists_bytes = (uint32_t) artist_count * (uint32_t) sizeof(shelf_sdb_artist_t);
    uint32_t strpool_off = align8(artists_off + artists_bytes);
    uint32_t file_size = strpool_off + sp.size;

    shelf_sdb_header_t hdr;
    memset(&hdr, 0, sizeof(hdr));
    hdr.magic = SHELF_SDB_MAGIC;
    hdr.version = SHELF_SDB_VERSION;
    hdr.db_rev = db_rev ? db_rev : 1u;
    hdr.track_count = (uint32_t) track_count;
    hdr.dir_count = (uint32_t) dir_count;
    hdr.album_count = (uint32_t) album_count;
    hdr.artist_count = (uint32_t) artist_count;
    hdr.tracks_off = tracks_off;
    hdr.dirs_off = dirs_off;
    hdr.albums_off = albums_off;
    hdr.artists_off = artists_off;
    hdr.strpool_off = strpool_off;
    hdr.strpool_size = sp.size;
    hdr.file_size = file_size;

    char tmp[SHELF_PATH_LEN + 32];
    bool ok = false;
    if (snprintf(tmp, sizeof(tmp), "%s.tmp", path) < (int) sizeof(tmp)) {
        FILE * f = fopen(tmp, "wb");
        if (f) {
            ok = write_all(f, &hdr, sizeof(hdr)) &&
                 write_pad(f, tracks_off - (uint32_t) sizeof(hdr)) &&
                 write_all(f, out_tracks, tracks_bytes) &&
                 write_pad(f, dirs_off - (tracks_off + tracks_bytes)) &&
                 write_all(f, out_dirs, dirs_bytes) &&
                 write_pad(f, albums_off - (dirs_off + dirs_bytes)) &&
                 write_all(f, out_albums, albums_bytes) &&
                 write_pad(f, artists_off - (albums_off + albums_bytes)) &&
                 write_all(f, out_artists, artists_bytes) &&
                 write_pad(f, strpool_off - (artists_off + artists_bytes)) &&
                 write_all(f, sp.data, sp.size) &&
                 fflush(f) == 0;
            if (ok) {
                int fd = fileno(f);
                if (fd >= 0) (void) fsync(fd);
            }
            if (fclose(f) != 0) ok = false;
            if (ok && rename(tmp, path) != 0) ok = false;
            if (!ok) unlink(tmp);
        }
    }

    if (ok) {
        shelf_log("sdb: wrote %s (rev=%u tracks=%d albums=%d artists=%d dirs=%d size=%u KB)",
                  path, hdr.db_rev, track_count, album_count, artist_count, dir_count,
                  (file_size + 1023u) / 1024u);
    } else {
        shelf_log("sdb: failed to write %s: %s", path, strerror(errno));
    }

    free(out_tracks);
    free(out_dirs);
    free(out_albums);
    free(album_ht);
    free(out_artists);
    free(artist_ht);
    strpool_free(&sp);
    return ok;
}
