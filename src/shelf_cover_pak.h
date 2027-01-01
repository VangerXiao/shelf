#ifndef SHELF_COVER_PAK_H
#define SHELF_COVER_PAK_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/*
 * Stage B.5 Dual-Mipmap 1:1 Cover Cache & Touch-Yielding Background Baker
 *
 *  L1 Disk Cache (<root>/cache/covers_76.pak + covers_164.pak + covers_v2.idx):
 *    - Exact 1:1 uncompressed RGB565 mipmaps sharing a single O(1) slot index:
 *        * 76x76   (11,552 B/slot) -> Song List rows (0 resize, 0 LVGL scaling,
 *                                     ~18 MiB for 1,648 albums fits in page cache!)
 *        * 164x164 (53,792 B/slot) -> Album/Artist cards & instant WPS preview
 *                                     (0 resize, 0 LVGL scaling, sharper than 128!)
 *    - Zero-fragmentation monotonic growth + in-place LRU slot reuse via free-list.
 *    - Negative caching (NOCOVER) so tracks without art never reopen audio files.
 *    - Automatically respects TF card free space (>= 128 MiB safety margin).
 *
 *  L2 Hot RAM LRU Pool (<= 1.5 MiB byte-budgeted, up to 16 entries):
 *    - Caches HD covers (240x240 / 360x360) for WPS hero, Album Detail,
 *      Desktop Widgets, and background Next-Track HD Prefetch.
 *
 *  Touch-Yielding Background Baker:
 *    - Runs at nice(10), pauses immediately on any touch/key input (600 ms
 *      cooldown) or while an on-demand UI cover decode is active.
 */

#define SHELF_PAK_SMALL_SIDE  76
#define SHELF_PAK_SMALL_BYTES (SHELF_PAK_SMALL_SIDE * SHELF_PAK_SMALL_SIDE * 2u) /* 11552 B */

#define SHELF_PAK_LARGE_SIDE  164
#define SHELF_PAK_LARGE_BYTES (SHELF_PAK_LARGE_SIDE * SHELF_PAK_LARGE_SIDE * 2u) /* 53792 B */

typedef enum {
    SHELF_PAK_MISS    = 0,
    SHELF_PAK_HIT     = 1,
    SHELF_PAK_NOCOVER = 2,
} shelf_pak_status_t;

typedef struct {
    uint32_t capacity;
    uint32_t total_entries;
    uint32_t hit_entries;
    uint32_t nocover_entries;
    uint64_t pak_bytes;
    uint32_t l2_entries;
    uint32_t l2_bytes;
    uint32_t baker_done;
    uint32_t baker_total;
    bool     baker_running;
} shelf_pak_stats_t;

void shelf_cover_pak_init(void);
void shelf_cover_pak_shutdown(void);

/* Call from global LVGL input hook whenever touch/key activity occurs. */
void shelf_cover_pak_notify_interaction(void);

/* Wrap high-priority UI worker decodes so the background baker yields. */
void shelf_cover_pak_ondemand_begin(void);
void shelf_cover_pak_ondemand_end(void);

/* Notify cache/baker that music.sdb is ready or updated to db_rev. */
void shelf_cover_pak_sync_db(uint32_t db_rev);

/* Fast O(log N) track_path -> cover_key lookup via sorted music.sdb index. */
uint64_t shelf_cover_pak_key_for_path(const char * track_path);

/* Exact 0-CPU-resize L1 lookups (side must be 76 or 164; out_px may be NULL for probe). */
shelf_pak_status_t shelf_cover_pak_lookup_exact(uint64_t cover_key, int side, uint16_t ** out_px);
shelf_pak_status_t shelf_cover_pak_lookup_164(uint64_t cover_key, uint16_t ** out_px);

/* Non-decoding lookup in L2 Hot RAM LRU. */
bool shelf_cover_pak_lookup_l2(uint64_t cover_key, int side,
                               uint16_t ** out_px, int * out_w, int * out_h);

/* Cache-only lookup (0-CPU exact L1 for 76/164, L2 for >164); NEVER opens audio files. */
shelf_pak_status_t shelf_cover_pak_get_cached_only(uint64_t cover_key, int side,
                                                   uint16_t ** out_px,
                                                   int * out_w, int * out_h);

/* Full lookup (L2 -> L1 -> source decode + backfill both 76 & 164 mipmaps). */
bool shelf_cover_pak_get(uint64_t cover_key, const char * track_path, int side,
                         uint16_t ** out_px, int * out_w, int * out_h);

/* Convenience path-based getter (resolves cover_key from music.sdb table). */
bool shelf_cover_pak_get_by_path(const char * track_path, int side,
                                 uint16_t ** out_px, int * out_w, int * out_h);

/* Non-blocking background prefetch of next track's HD cover into L2 RAM LRU. */
void shelf_cover_pak_prefetch_hd(uint64_t cover_key, const char * track_path, int side);

/* Direct insert helpers (e.g. after WPS HD decode). */
void shelf_cover_pak_put(uint64_t cover_key, const uint16_t * px, int w, int h, bool also_l2);
void shelf_cover_pak_put_nocover(uint64_t cover_key);

/* Memory & disk maintenance. */
void shelf_cover_pak_trim_ram(void);
void shelf_cover_pak_clear_disk(void);
void shelf_cover_pak_get_stats(shelf_pak_stats_t * out);

/* Fast RGB565 square-crop + bilinear/box resampler. */
uint16_t * shelf_cover_scale_square_rgb565(const uint16_t * src, int sw, int sh, int dst_side);

#endif
