#ifndef SHELF_LIBRARY_H
#define SHELF_LIBRARY_H

#include "shelf_tags.h"

#include <stdbool.h>

#define SHELF_PATH_LEN 768

typedef struct {
    char path[SHELF_PATH_LEN];
    char format[8];
    uint64_t size;
    int64_t mtime;
    shelf_tags_t tags;
    uint64_t start_ms;  /* CUE virtual track range inside path */
    uint64_t end_ms;
    bool cue;
} shelf_track_t;

typedef struct {
    shelf_track_t * tracks;
    int count;
} shelf_library_t;

typedef void (*shelf_scan_progress_cb_t)(int done, int total, bool major, void * user);

/* Fast boot loader: reads tracks directly from existing music.sdb via mmap.
 * Returns true if music.sdb existed and loaded cleanly. */
bool shelf_library_load_fast(shelf_library_t * library, uint32_t * out_rev);

/* Tiered incremental scan with directory-fingerprint pruning:
 *  - When !force_deep and music.sdb directory fingerprints match 100%, skips
 *    tagging and DB rewriting completely (*out_changed = false).
 *  - Otherwise diffs (path, size, mtime), classifies delta >= 100 (or first
 *    scan) as major, reports live progress via cb, and writes music.sdb atomically. */
bool shelf_library_scan_ex(shelf_library_t * library,
                           bool force_deep,
                           uint32_t prev_rev,
                           shelf_scan_progress_cb_t cb,
                           void * user,
                           bool * out_changed,
                           bool * out_major,
                           uint32_t * out_rev);

/* Convenience wrapper calling shelf_library_scan_ex with defaults. */
bool shelf_library_scan(shelf_library_t * library);

void shelf_library_free(shelf_library_t * library);

#endif
