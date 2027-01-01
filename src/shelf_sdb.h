#ifndef SHELF_SDB_H
#define SHELF_SDB_H

#include "shelf_audio.h"
#include "shelf_library.h"

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/*
 * Shelf Binary Music Database (music.sdb)
 *
 * Compact, zero-copy mmap-able binary index designed for 58 MiB RAM MIPS DAPs:
 *  - Deduplicated UTF-8 string pool (dir prefixes, artists, albums, genres)
 *  - Fixed 72-byte track records (50,000 tracks ~ 3.6 MiB shared via kernel page cache)
 *  - Directory fingerprint table for O(1) subtree pruning on incremental boot scan
 *  - Pre-aggregated Album & Artist tables + 64-bit cover_key for Stage B .pak cache
 *  - Atomic .tmp + fsync + rename commits with monotonic db_rev
 */

#define SHELF_SDB_MAGIC      0x42445353u /* "SSDB" */
#define SHELF_SDB_VERSION    1u
#define SHELF_SDB_MAX_TRACKS 100000

#define SHELF_SDB_FLAG_CUE            (1u << 0)
#define SHELF_SDB_FLAG_RG_TRACK       (1u << 1)
#define SHELF_SDB_FLAG_RG_ALBUM       (1u << 2)
#define SHELF_SDB_FLAG_RG_TRACK_PEAK  (1u << 3)
#define SHELF_SDB_FLAG_RG_ALBUM_PEAK  (1u << 4)

typedef struct {
    uint32_t magic;
    uint32_t version;
    uint32_t db_rev;
    uint32_t flags;
    uint32_t track_count;
    uint32_t dir_count;
    uint32_t album_count;
    uint32_t artist_count;
    uint32_t tracks_off;
    uint32_t dirs_off;
    uint32_t albums_off;
    uint32_t artists_off;
    uint32_t strpool_off;
    uint32_t strpool_size;
    uint32_t file_size;
    uint32_t reserved;
} shelf_sdb_header_t;

typedef struct {
    uint64_t path_hash;
    int64_t  mtime;
    uint32_t path_off;
    uint32_t entry_count;
} shelf_sdb_dir_t;

typedef struct {
    uint32_t dir_off;
    uint32_t file_off;
    uint32_t title_off;
    uint32_t artist_off;
    uint32_t album_off;
    uint32_t album_artist_off;
    uint32_t genre_off;
    uint32_t duration_ms;
    uint64_t size;
    int64_t  mtime;
    uint64_t cover_key;
    uint32_t sample_rate;
    uint32_t cue_start_ms;
    uint32_t cue_end_ms;
    uint16_t track_no;
    uint16_t disc_no;
    uint16_t year;
    int16_t  rg_track_cb;      /* ReplayGain track gain in centi-dB (gain * 100) */
    int16_t  rg_album_cb;      /* ReplayGain album gain in centi-dB */
    uint16_t rg_track_peak_q15;/* linear peak * 32768 (0..65535 -> 0..2.0) */
    uint16_t rg_album_peak_q15;
    uint8_t  format_id;
    uint8_t  channels;
    uint8_t  flags;
    uint8_t  pad;
} shelf_sdb_track_t;

typedef struct {
    uint32_t name_off;
    uint32_t artist_off;
    uint64_t cover_key;
    uint32_t rep_track;
    uint16_t track_count;
    uint16_t year;
} shelf_sdb_album_t;

typedef struct {
    uint32_t name_off;
    uint32_t rep_track;
    uint16_t track_count;
    uint16_t album_count;
    uint32_t pad;
} shelf_sdb_artist_t;

/* Input descriptor for writing directory fingerprints into music.sdb. */
typedef struct {
    char path[SHELF_PATH_LEN];
    int64_t mtime;
    uint32_t entry_count;
} shelf_sdb_dir_input_t;

typedef struct {
    int fd;
    void * map;
    size_t map_size;
    const shelf_sdb_header_t * hdr;
    const shelf_sdb_track_t * tracks;
    const shelf_sdb_dir_t * dirs;
    const shelf_sdb_album_t * albums;
    const shelf_sdb_artist_t * artists;
    const char * strpool;
    uint32_t strpool_size;
} shelf_sdb_t;

/* Path helper: <shelf_root>/music.sdb */
void shelf_sdb_default_path(char * out, size_t cap);

/* Format id <-> string helpers */
uint8_t shelf_sdb_format_id(const char * fmt);
const char * shelf_sdb_format_name(uint8_t fmt_id);

/* Stable 64-bit FNV-1a hash helper (used for cover_key and dir_hash) */
uint64_t shelf_sdb_hash64(const void * data, size_t len);
uint64_t shelf_sdb_compute_cover_key(const char * album_artist, const char * album,
                                     const char * fallback_path);

/* Zero-copy mmap open/close */
bool shelf_sdb_open(shelf_sdb_t * db, const char * path);
void shelf_sdb_close(shelf_sdb_t * db);

int shelf_sdb_track_count(const shelf_sdb_t * db);
uint32_t shelf_sdb_rev(const shelf_sdb_t * db);
const char * shelf_sdb_str(const shelf_sdb_t * db, uint32_t off);
bool shelf_sdb_get_path(const shelf_sdb_t * db, int idx, char * out, size_t cap);
bool shelf_sdb_get_audio_track(const shelf_sdb_t * db, int idx, shelf_audio_track_t * out);
bool shelf_sdb_get_full_track(const shelf_sdb_t * db, int idx, shelf_track_t * out);
uint64_t shelf_sdb_cover_key(const shelf_sdb_t * db, int idx);

int shelf_sdb_dir_count(const shelf_sdb_t * db);
const shelf_sdb_dir_t * shelf_sdb_dir_at(const shelf_sdb_t * db, int idx);
int shelf_sdb_album_count(const shelf_sdb_t * db);
const shelf_sdb_album_t * shelf_sdb_album_at(const shelf_sdb_t * db, int idx);
int shelf_sdb_artist_count(const shelf_sdb_t * db);
const shelf_sdb_artist_t * shelf_sdb_artist_at(const shelf_sdb_t * db, int idx);

/* Atomic builder: writes music.sdb.tmp + fsync + rename */
bool shelf_sdb_write(const char * path, uint32_t db_rev,
                     const shelf_track_t * tracks, int track_count,
                     const shelf_sdb_dir_input_t * dirs, int dir_count);

#endif
