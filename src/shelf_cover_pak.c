#define _GNU_SOURCE
#include "shelf_cover_pak.h"

#include "shelf.h"
#include "shelf_audio.h"
#include "shelf_cover.h"
#include "shelf_embedded.h"
#include "shelf_image.h"
#include "shelf_oobe.h"
#include "shelf_sdb.h"

#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <sys/statvfs.h>
#include <time.h>
#include <unistd.h>

/* ---------------- On-disk L1 dual-mipmap index format (v2) ---------------- */

#define PAK_IDX_MAGIC         0x4B504353u /* "SCPK" */
#define PAK_IDX_VERSION       2u
#define PAK_DEFAULT_MAX_SLOTS 4096u       /* 4096 * ~63.8 KiB = ~255 MiB hard cap */
#define PAK_MIN_FREE_BYTES    (128ull * 1024ull * 1024ull)
#define PAK_HASH_SIZE         8192u       /* power of 2, load factor <= 0.5 */
#define PAK_HASH_MASK         (PAK_HASH_SIZE - 1u)
#define PAK_FLUSH_BATCH       16u

#define PAK_FLAG_VALID        (1u << 0)
#define PAK_FLAG_NOCOVER      (1u << 1)

typedef struct {
    uint32_t magic;
    uint32_t version;
    uint32_t small_side;
    uint32_t large_side;
    uint32_t small_bytes;
    uint32_t large_bytes;
    uint32_t capacity;
    uint32_t used_slots;     /* high-water mark of slots allocated in .pak files */
    uint32_t live_entries;
    uint32_t clock;
    int32_t  free_head;
    uint32_t reserved[5];
} pak_idx_header_t;

typedef struct {
    uint64_t cover_key;
    uint32_t last_used;
    uint32_t flags;
    int32_t  next_free;
    uint32_t reserved;
} pak_slot_t;

/* ---------------- L2 Hot RAM LRU pool ---------------- */

#define L2_MAX_SLOTS    16
#define L2_BUDGET_BYTES (1536u * 1024u) /* 1.5 MiB hard RAM ceiling */

typedef struct {
    uint64_t cover_key;
    int      side;
    int      w;
    int      h;
    uint32_t bytes;
    uint32_t last_used;
    uint16_t * px;
    bool     valid;
} l2_entry_t;

/* ---------------- Path -> cover_key lookup table ---------------- */

typedef struct {
    uint64_t path_hash;
    uint64_t cover_key;
} path_key_pair_t;

/* ---------------- Module state ---------------- */

static pthread_rwlock_t g_pak_rw = PTHREAD_RWLOCK_INITIALIZER;
static bool g_pak_inited;
static int g_pak76_fd = -1;
static int g_pak164_fd = -1;
static char g_pak76_path[640];
static char g_pak164_path[640];
static char g_idx_path[640];
static pak_idx_header_t g_hdr;
static pak_slot_t * g_slots;
static uint32_t g_slots_alloc;
static int32_t * g_htable;          /* hash bucket -> slot index, -1 empty */
static _Atomic uint32_t g_pak_clock;
static uint32_t g_dirty_writes;
static uint64_t g_last_flush_ms;
static uint32_t g_disk_check_counter;
static bool g_disk_full_cap;

static pthread_mutex_t g_l2_mu = PTHREAD_MUTEX_INITIALIZER;
static l2_entry_t g_l2[L2_MAX_SLOTS];
static uint32_t g_l2_clock;
static uint32_t g_l2_bytes;

static pthread_rwlock_t g_pk_rw = PTHREAD_RWLOCK_INITIALIZER;
static path_key_pair_t * g_pk_table;
static int g_pk_count;
static uint32_t g_pk_rev;

/* Interaction & preemption atomics */
static _Atomic uint64_t g_last_interact_ms;
static _Atomic int g_ondemand_active;
static _Atomic uint32_t g_baker_done;
static _Atomic uint32_t g_baker_total;
static _Atomic bool g_baker_running;
static _Atomic bool g_shutdown_req;

/* Background baker + next-track HD prefetch thread */
static pthread_mutex_t g_bg_mu = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t g_bg_cv = PTHREAD_COND_INITIALIZER;
static bool g_bg_started;
static uint32_t g_want_db_rev;
static bool g_baker_kick;

static bool g_pref_pending;
static uint64_t g_pref_key;
static int g_pref_side;
static char g_pref_path[SHELF_AUDIO_PATH_LEN];

static uint64_t mono_ms(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint64_t) ts.tv_sec * 1000ull + (uint64_t) (ts.tv_nsec / 1000000l);
}

/* ---------------- Fast RGB565 square-crop + bilinear/box scaler ---------------- */

uint16_t * shelf_cover_scale_square_rgb565(const uint16_t * src, int sw, int sh, int dst_side)
{
    if (!src || sw <= 0 || sh <= 0 || dst_side <= 0 || dst_side > 640) return NULL;
    size_t npx = (size_t) dst_side * (size_t) dst_side;
    uint16_t * dst = (uint16_t *) malloc(npx * sizeof(uint16_t));
    if (!dst) return NULL;

    if (sw == dst_side && sh == dst_side) {
        memcpy(dst, src, npx * sizeof(uint16_t));
        return dst;
    }

    int sq = sw < sh ? sw : sh;
    int ox = (sw - sq) / 2;
    int oy = (sh - sq) / 2;

    if (sq > dst_side) {
        /* Box-filter downsample for crisp anti-aliased thumbnails (e.g. 164->76, 360->164). */
        for (int y = 0; y < dst_side; y++) {
            int sy0 = oy + (y * sq) / dst_side;
            int sy1 = oy + ((y + 1) * sq) / dst_side;
            if (sy1 <= sy0) sy1 = sy0 + 1;
            if (sy1 > oy + sq) sy1 = oy + sq;
            uint16_t * drow = dst + (size_t) y * (size_t) dst_side;
            for (int x = 0; x < dst_side; x++) {
                int sx0 = ox + (x * sq) / dst_side;
                int sx1 = ox + ((x + 1) * sq) / dst_side;
                if (sx1 <= sx0) sx1 = sx0 + 1;
                if (sx1 > ox + sq) sx1 = ox + sq;
                uint32_t r = 0, g = 0, b = 0, cnt = 0;
                for (int sy = sy0; sy < sy1; sy++) {
                    const uint16_t * srow = src + (size_t) sy * (size_t) sw;
                    for (int sx = sx0; sx < sx1; sx++) {
                        uint16_t p = srow[sx];
                        r += (p >> 11) & 31u;
                        g += (p >> 5) & 63u;
                        b += p & 31u;
                        cnt++;
                    }
                }
                if (cnt == 0) cnt = 1;
                drow[x] = (uint16_t) (((r / cnt) << 11) | ((g / cnt) << 5) | (b / cnt));
            }
        }
    } else {
        /* Fixed-point bilinear upscale when source is smaller than target. */
        for (int y = 0; y < dst_side; y++) {
            int fy = (dst_side > 1) ? ((y * (sq - 1) * 256) / (dst_side - 1)) : 0;
            int y0 = oy + (fy >> 8);
            int y1 = (y0 + 1 < oy + sq) ? (y0 + 1) : y0;
            int wy = fy & 255;
            int wy0 = 256 - wy;
            const uint16_t * r0 = src + (size_t) y0 * (size_t) sw;
            const uint16_t * r1 = src + (size_t) y1 * (size_t) sw;
            uint16_t * drow = dst + (size_t) y * (size_t) dst_side;
            for (int x = 0; x < dst_side; x++) {
                int fx = (dst_side > 1) ? ((x * (sq - 1) * 256) / (dst_side - 1)) : 0;
                int x0 = ox + (fx >> 8);
                int x1 = (x0 + 1 < ox + sq) ? (x0 + 1) : x0;
                int wx = fx & 255;
                int wx0 = 256 - wx;
                uint16_t p00 = r0[x0], p10 = r0[x1], p01 = r1[x0], p11 = r1[x1];
                uint32_t w00 = (uint32_t) (wx0 * wy0);
                uint32_t w10 = (uint32_t) (wx  * wy0);
                uint32_t w01 = (uint32_t) (wx0 * wy);
                uint32_t w11 = (uint32_t) (wx  * wy);
                uint32_t rr = ((((p00 >> 11) & 31u) * w00 + ((p10 >> 11) & 31u) * w10 +
                                ((p01 >> 11) & 31u) * w01 + ((p11 >> 11) & 31u) * w11) + 32768u) >> 16;
                uint32_t gg = ((((p00 >> 5)  & 63u) * w00 + ((p10 >> 5)  & 63u) * w10 +
                                ((p01 >> 5)  & 63u) * w01 + ((p11 >> 5)  & 63u) * w11) + 32768u) >> 16;
                uint32_t bb = (((p00 & 31u) * w00 + (p10 & 31u) * w10 +
                                (p01 & 31u) * w01 + (p11 & 31u) * w11) + 32768u) >> 16;
                if (rr > 31u) rr = 31u;
                if (gg > 63u) gg = 63u;
                if (bb > 31u) bb = 31u;
                drow[x] = (uint16_t) ((rr << 11) | (gg << 5) | bb);
            }
        }
    }
    return dst;
}

/* ---------------- Hash table helpers (caller holds g_pak_rw) ---------------- */

static uint32_t key_bucket(uint64_t key)
{
    key ^= key >> 33;
    key *= 0xff51afd7ed558ccdull;
    key ^= key >> 33;
    return (uint32_t) key & PAK_HASH_MASK;
}

static void htable_rebuild_locked(void)
{
    if (!g_htable) return;
    for (uint32_t i = 0; i < PAK_HASH_SIZE; i++) g_htable[i] = -1;
    if (!g_slots) return;
    for (uint32_t i = 0; i < g_hdr.used_slots && i < g_slots_alloc; i++) {
        if (!(g_slots[i].flags & PAK_FLAG_VALID) || g_slots[i].cover_key == 0) continue;
        uint32_t b = key_bucket(g_slots[i].cover_key);
        for (uint32_t p = 0; p < PAK_HASH_SIZE; p++) {
            uint32_t idx = (b + p) & PAK_HASH_MASK;
            if (g_htable[idx] < 0) {
                g_htable[idx] = (int32_t) i;
                break;
            }
        }
    }
}

static int32_t htable_find_locked(uint64_t key)
{
    if (!g_htable || !g_slots || key == 0) return -1;
    uint32_t b = key_bucket(key);
    for (uint32_t p = 0; p < PAK_HASH_SIZE; p++) {
        int32_t slot = g_htable[(b + p) & PAK_HASH_MASK];
        if (slot < 0) return -1;
        if ((uint32_t) slot < g_slots_alloc &&
            (g_slots[slot].flags & PAK_FLAG_VALID) &&
            g_slots[slot].cover_key == key)
            return slot;
    }
    return -1;
}

static void htable_insert_locked(uint64_t key, int32_t slot)
{
    if (!g_htable || key == 0 || slot < 0) return;
    uint32_t b = key_bucket(key);
    for (uint32_t p = 0; p < PAK_HASH_SIZE; p++) {
        uint32_t idx = (b + p) & PAK_HASH_MASK;
        if (g_htable[idx] < 0 || g_htable[idx] == slot) {
            g_htable[idx] = slot;
            return;
        }
    }
}

static bool slots_ensure_locked(uint32_t need)
{
    if (need <= g_slots_alloc) return true;
    uint32_t ncap = g_slots_alloc ? g_slots_alloc * 2u : 1024u;
    while (ncap < need) ncap *= 2u;
    if (ncap > PAK_DEFAULT_MAX_SLOTS) ncap = PAK_DEFAULT_MAX_SLOTS;
    if (need > ncap) return false;
    pak_slot_t * grown = (pak_slot_t *) realloc(g_slots, (size_t) ncap * sizeof(pak_slot_t));
    if (!grown) return false;
    memset(grown + g_slots_alloc, 0, (size_t) (ncap - g_slots_alloc) * sizeof(pak_slot_t));
    g_slots = grown;
    g_slots_alloc = ncap;
    return true;
}

static bool disk_has_headroom(void)
{
    struct statvfs sv;
    char dir[640];
    shelf_path(dir, sizeof(dir), "/cache");
    if (statvfs(dir, &sv) != 0) return true;
    uint64_t avail = (uint64_t) sv.f_bavail * (uint64_t) sv.f_frsize;
    return avail >= PAK_MIN_FREE_BYTES;
}

static bool pak_flush_index_locked(void)
{
    if (!g_idx_path[0] || !g_slots) return false;
    char tmp[660];
    snprintf(tmp, sizeof(tmp), "%s.tmp", g_idx_path);
    int fd = open(tmp, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0644);
    if (fd < 0) return false;

    g_hdr.clock = atomic_load_explicit(&g_pak_clock, memory_order_relaxed);
    bool ok = true;
    if (write(fd, &g_hdr, sizeof(g_hdr)) != (ssize_t) sizeof(g_hdr)) ok = false;
    if (ok && g_hdr.used_slots > 0) {
        size_t bytes = (size_t) g_hdr.used_slots * sizeof(pak_slot_t);
        const uint8_t * p = (const uint8_t *) g_slots;
        size_t off = 0;
        while (off < bytes) {
            ssize_t w = write(fd, p + off, bytes - off);
            if (w <= 0) {
                if (w < 0 && errno == EINTR) continue;
                ok = false;
                break;
            }
            off += (size_t) w;
        }
    }
    if (ok) (void) fsync(fd);
    close(fd);
    if (!ok || rename(tmp, g_idx_path) != 0) {
        unlink(tmp);
        return false;
    }
    g_dirty_writes = 0;
    g_last_flush_ms = mono_ms();
    return true;
}

static bool pwrite_all(int fd, const void * buf, size_t len, off_t off)
{
    if (fd < 0 || !buf || len == 0) return false;
    const uint8_t * p = (const uint8_t *) buf;
    size_t left = len;
    while (left > 0) {
        ssize_t w = pwrite(fd, p, left, off);
        if (w <= 0) {
            if (w < 0 && errno == EINTR) continue;
            return false;
        }
        p += w;
        off += w;
        left -= (size_t) w;
    }
    return true;
}

static bool pread_all(int fd, void * buf, size_t len, off_t off)
{
    if (fd < 0 || !buf || len == 0) return false;
    uint8_t * p = (uint8_t *) buf;
    size_t left = len;
    while (left > 0) {
        ssize_t r = pread(fd, p, left, off);
        if (r <= 0) {
            if (r < 0 && errno == EINTR) continue;
            return false;
        }
        p += r;
        off += r;
        left -= (size_t) r;
    }
    return true;
}

static int32_t pak_alloc_slot_locked(bool need_disk_space)
{
    if (g_hdr.free_head >= 0 && (uint32_t) g_hdr.free_head < g_hdr.used_slots) {
        int32_t s = g_hdr.free_head;
        g_hdr.free_head = g_slots[s].next_free;
        g_slots[s].next_free = -1;
        return s;
    }

    if (need_disk_space && !g_disk_full_cap && (g_disk_check_counter++ % 64u) == 0u) {
        if (!disk_has_headroom()) {
            g_disk_full_cap = true;
            shelf_log("cover_pak: low TF free space (<128MiB), capping L1 at %u slots",
                      g_hdr.used_slots);
        }
    }

    uint32_t cap = g_hdr.capacity ? g_hdr.capacity : PAK_DEFAULT_MAX_SLOTS;
    if (g_hdr.used_slots < cap && (!need_disk_space || !g_disk_full_cap)) {
        if (slots_ensure_locked(g_hdr.used_slots + 1u)) {
            int32_t s = (int32_t) g_hdr.used_slots++;
            memset(&g_slots[s], 0, sizeof(g_slots[s]));
            g_slots[s].next_free = -1;
            return s;
        }
    }

    /* Zero-fragmentation in-place LRU eviction. */
    if (g_hdr.used_slots == 0) return -1;
    int32_t victim = -1;
    uint32_t oldest = UINT32_MAX;
    for (uint32_t i = 0; i < g_hdr.used_slots; i++) {
        if (!(g_slots[i].flags & PAK_FLAG_VALID)) continue;
        if (victim < 0 || g_slots[i].last_used < oldest) {
            oldest = g_slots[i].last_used;
            victim = (int32_t) i;
        }
    }
    if (victim >= 0) {
        g_slots[victim].flags = 0;
        g_slots[victim].cover_key = 0;
        if (g_hdr.live_entries > 0) g_hdr.live_entries--;
        htable_rebuild_locked();
    }
    return victim;
}

static void pak_store_locked(uint64_t key, const uint16_t * px76, const uint16_t * px164,
                             bool nocover)
{
    if (!g_pak_inited || key == 0) return;
    int32_t slot = htable_find_locked(key);
    bool is_new = (slot < 0);
    if (is_new) {
        slot = pak_alloc_slot_locked(!nocover);
        if (slot < 0) return;
    }

    if (!nocover) {
        off_t off76 = (off_t) ((uint64_t) (uint32_t) slot * (uint64_t) SHELF_PAK_SMALL_BYTES);
        off_t off164 = (off_t) ((uint64_t) (uint32_t) slot * (uint64_t) SHELF_PAK_LARGE_BYTES);
        if (!px76 || !px164 ||
            !pwrite_all(g_pak76_fd, px76, SHELF_PAK_SMALL_BYTES, off76) ||
            !pwrite_all(g_pak164_fd, px164, SHELF_PAK_LARGE_BYTES, off164)) {
            if (is_new) {
                g_slots[slot].flags = 0;
                g_slots[slot].cover_key = 0;
                g_slots[slot].next_free = g_hdr.free_head;
                g_hdr.free_head = slot;
            }
            return;
        }
    }

    g_slots[slot].cover_key = key;
    g_slots[slot].last_used = atomic_fetch_add_explicit(&g_pak_clock, 1u, memory_order_relaxed) + 1u;
    g_slots[slot].flags = PAK_FLAG_VALID | (nocover ? PAK_FLAG_NOCOVER : 0u);
    g_slots[slot].next_free = -1;
    if (is_new) {
        g_hdr.live_entries++;
        htable_insert_locked(key, slot);
    }

    g_dirty_writes++;
    uint64_t now = mono_ms();
    if (g_dirty_writes >= PAK_FLUSH_BATCH || (now - g_last_flush_ms) >= 1500ull) {
        (void) pak_flush_index_locked();
    }
}

/* ---------------- L2 Hot RAM LRU helpers ---------------- */

static void l2_insert(uint64_t key, int side, const uint16_t * px, int w, int h)
{
    if (key == 0 || !px || w <= 0 || h <= 0) return;
    uint32_t bytes = (uint32_t) ((size_t) w * (size_t) h * sizeof(uint16_t));
    if (bytes > L2_BUDGET_BYTES / 2u) return;

    uint16_t * copy = (uint16_t *) malloc(bytes);
    if (!copy) return;
    memcpy(copy, px, bytes);

    pthread_mutex_lock(&g_l2_mu);
    for (int i = 0; i < L2_MAX_SLOTS; i++) {
        if (g_l2[i].valid && g_l2[i].cover_key == key && g_l2[i].side == side) {
            g_l2_bytes -= g_l2[i].bytes;
            free(g_l2[i].px);
            g_l2[i].px = copy;
            g_l2[i].w = w;
            g_l2[i].h = h;
            g_l2[i].bytes = bytes;
            g_l2[i].last_used = ++g_l2_clock;
            g_l2_bytes += bytes;
            pthread_mutex_unlock(&g_l2_mu);
            return;
        }
    }

    while (g_l2_bytes + bytes > L2_BUDGET_BYTES) {
        int victim = -1;
        for (int i = 0; i < L2_MAX_SLOTS; i++) {
            if (!g_l2[i].valid) continue;
            if (victim < 0 || g_l2[i].last_used < g_l2[victim].last_used) victim = i;
        }
        if (victim < 0) break;
        g_l2_bytes -= g_l2[victim].bytes;
        free(g_l2[victim].px);
        memset(&g_l2[victim], 0, sizeof(g_l2[victim]));
    }

    int slot = -1;
    for (int i = 0; i < L2_MAX_SLOTS; i++) {
        if (!g_l2[i].valid) { slot = i; break; }
    }
    if (slot < 0) {
        for (int i = 0; i < L2_MAX_SLOTS; i++) {
            if (slot < 0 || g_l2[i].last_used < g_l2[slot].last_used) slot = i;
        }
        g_l2_bytes -= g_l2[slot].bytes;
        free(g_l2[slot].px);
        memset(&g_l2[slot], 0, sizeof(g_l2[slot]));
    }

    g_l2[slot].cover_key = key;
    g_l2[slot].side = side;
    g_l2[slot].w = w;
    g_l2[slot].h = h;
    g_l2[slot].bytes = bytes;
    g_l2[slot].last_used = ++g_l2_clock;
    g_l2[slot].px = copy;
    g_l2[slot].valid = true;
    g_l2_bytes += bytes;
    pthread_mutex_unlock(&g_l2_mu);
}

bool shelf_cover_pak_lookup_l2(uint64_t cover_key, int side,
                               uint16_t ** out_px, int * out_w, int * out_h)
{
    if (out_px) *out_px = NULL;
    if (out_w) *out_w = 0;
    if (out_h) *out_h = 0;
    if (cover_key == 0 || side <= 0 || !out_px) return false;

    pthread_mutex_lock(&g_l2_mu);
    int best = -1;
    for (int i = 0; i < L2_MAX_SLOTS; i++) {
        if (!g_l2[i].valid || g_l2[i].cover_key != cover_key || !g_l2[i].px) continue;
        if (g_l2[i].side == side) { best = i; break; }
        if (g_l2[i].side >= side && (best < 0 || g_l2[i].side < g_l2[best].side))
            best = i;
    }
    if (best < 0) {
        pthread_mutex_unlock(&g_l2_mu);
        return false;
    }
    g_l2[best].last_used = ++g_l2_clock;
    int bw = g_l2[best].w;
    int bh = g_l2[best].h;
    uint16_t * px = NULL;
    if (bw == side && bh == side) {
        px = (uint16_t *) malloc(g_l2[best].bytes);
        if (px) memcpy(px, g_l2[best].px, g_l2[best].bytes);
    } else {
        px = shelf_cover_scale_square_rgb565(g_l2[best].px, bw, bh, side);
    }
    pthread_mutex_unlock(&g_l2_mu);

    if (!px) return false;
    *out_px = px;
    if (out_w) *out_w = side;
    if (out_h) *out_h = side;
    return true;
}

void shelf_cover_pak_trim_ram(void)
{
    pthread_mutex_lock(&g_l2_mu);
    for (int i = 0; i < L2_MAX_SLOTS; i++) {
        free(g_l2[i].px);
        memset(&g_l2[i], 0, sizeof(g_l2[i]));
    }
    g_l2_bytes = 0;
    pthread_mutex_unlock(&g_l2_mu);
}

/* ---------------- Path -> cover_key sorted index ---------------- */

static int pk_cmp(const void * a, const void * b)
{
    const path_key_pair_t * pa = (const path_key_pair_t *) a;
    const path_key_pair_t * pb = (const path_key_pair_t *) b;
    if (pa->path_hash < pb->path_hash) return -1;
    if (pa->path_hash > pb->path_hash) return 1;
    return 0;
}

static void pk_rebuild_from_sdb(const shelf_sdb_t * db)
{
    if (!db) return;
    int n = shelf_sdb_track_count(db);
    uint32_t rev = shelf_sdb_rev(db);
    if (n <= 0) return;

    path_key_pair_t * tbl = (path_key_pair_t *) malloc((size_t) n * sizeof(*tbl));
    if (!tbl) return;
    int cnt = 0;
    char pbuf[SHELF_AUDIO_PATH_LEN];
    for (int i = 0; i < n; i++) {
        if (!shelf_sdb_get_path(db, i, pbuf, sizeof(pbuf))) continue;
        tbl[cnt].path_hash = shelf_sdb_hash64(pbuf, strlen(pbuf));
        tbl[cnt].cover_key = shelf_sdb_cover_key(db, i);
        cnt++;
    }
    if (cnt > 1) qsort(tbl, (size_t) cnt, sizeof(*tbl), pk_cmp);

    pthread_rwlock_wrlock(&g_pk_rw);
    free(g_pk_table);
    g_pk_table = tbl;
    g_pk_count = cnt;
    g_pk_rev = rev;
    pthread_rwlock_unlock(&g_pk_rw);
}

uint64_t shelf_cover_pak_key_for_path(const char * track_path)
{
    if (!track_path || !track_path[0]) return 0;
    uint64_t ph = shelf_sdb_hash64(track_path, strlen(track_path));

    pthread_rwlock_rdlock(&g_pk_rw);
    int lo = 0, hi = g_pk_count - 1;
    while (lo <= hi) {
        int mid = lo + (hi - lo) / 2;
        uint64_t mh = g_pk_table[mid].path_hash;
        if (mh == ph) {
            uint64_t ck = g_pk_table[mid].cover_key;
            pthread_rwlock_unlock(&g_pk_rw);
            return ck;
        }
        if (mh < ph) lo = mid + 1;
        else hi = mid - 1;
    }
    pthread_rwlock_unlock(&g_pk_rw);
    return ph;
}

/* ---------------- Unified source cover decoder (JPEG + PNG + sidecar) ---------------- */

static bool find_any_sidecar_cover(const char * track_path, char * out, size_t cap)
{
    if (!track_path || !track_path[0] || !out || cap == 0) return false;
    const char * dot = strrchr(track_path, '.');
    const char * slash = strrchr(track_path, '/');
    if (dot && (!slash || dot > slash)) {
        size_t blen = (size_t) (dot - track_path);
        static const char * const exts[] = { ".jpg", ".jpeg", ".png", ".JPG", ".JPEG", ".PNG" };
        for (size_t i = 0; i < sizeof(exts) / sizeof(exts[0]); i++) {
            if (blen + strlen(exts[i]) + 1u >= cap) continue;
            memcpy(out, track_path, blen);
            strcpy(out + blen, exts[i]);
            if (access(out, R_OK) == 0) return true;
        }
    }
    return shelf_cover_find_file(track_path, out, cap);
}

static bool decode_source_square_rgb565(const char * track_path, int side, uint16_t ** out_px)
{
    if (out_px) *out_px = NULL;
    if (!track_path || !track_path[0] || side <= 0 || !out_px) return false;

    uint16_t * px = NULL;
    int pw = 0, ph = 0;
    bool ok = false;

    shelf_embedded_t emb;
    if (shelf_embedded_read(track_path, SHELF_EMBED_COVER, &emb)) {
        if (emb.cover && emb.cover_size >= 4) {
            bool is_jpg = (emb.cover[0] == 0xFF && emb.cover[1] == 0xD8 && emb.cover[2] == 0xFF);
            if (is_jpg) {
                px = (uint16_t *) malloc((size_t) side * (size_t) side * sizeof(uint16_t));
                if (px && shelf_cover_decode_jpeg_mem(emb.cover, emb.cover_size, side, px)) {
                    pw = side;
                    ph = side;
                    ok = true;
                } else {
                    free(px);
                    px = NULL;
                }
            }
            if (!ok) {
                bool is_png = (emb.cover[0] == 0x89 && emb.cover[1] == 'P' &&
                               emb.cover[2] == 'N' && emb.cover[3] == 'G');
                char tmp[96];
                snprintf(tmp, sizeof(tmp), "/tmp/shelf-pak-%lu.%s",
                         (unsigned long) pthread_self(), is_png ? "png" : "jpg");
                FILE * f = fopen(tmp, "wb");
                if (f) {
                    bool wok = (fwrite(emb.cover, 1, emb.cover_size, f) == emb.cover_size);
                    fclose(f);
                    if (wok) ok = shelf_image_decode_fit(tmp, side, side, &px, &pw, &ph);
                    unlink(tmp);
                }
            }
        }
        shelf_embedded_free(&emb);
    }

    if (!ok) {
        char sidecar[820];
        if (find_any_sidecar_cover(track_path, sidecar, sizeof(sidecar))) {
            if (shelf_cover_is_jpeg_file(sidecar)) {
                px = (uint16_t *) malloc((size_t) side * (size_t) side * sizeof(uint16_t));
                if (px && shelf_cover_decode_jpeg_file(sidecar, side, px)) {
                    pw = side;
                    ph = side;
                    ok = true;
                } else {
                    free(px);
                    px = NULL;
                }
            }
            if (!ok) {
                ok = shelf_image_decode_fit(sidecar, side, side, &px, &pw, &ph);
            }
        }
    }

    if (!ok || !px || pw <= 0 || ph <= 0) {
        free(px);
        return false;
    }

    if (pw != side || ph != side) {
        uint16_t * sq = shelf_cover_scale_square_rgb565(px, pw, ph, side);
        free(px);
        if (!sq) return false;
        px = sq;
    }

    *out_px = px;
    return true;
}

/* ---------------- Public L1/L2 lookup & store API ---------------- */

shelf_pak_status_t shelf_cover_pak_lookup_exact(uint64_t cover_key, int side, uint16_t ** out_px)
{
    if (out_px) *out_px = NULL;
    if (cover_key == 0) return SHELF_PAK_MISS;
    bool want_small = (side == SHELF_PAK_SMALL_SIDE);
    bool want_large = (side == SHELF_PAK_LARGE_SIDE);
    if (!want_small && !want_large) return SHELF_PAK_MISS;

    pthread_rwlock_rdlock(&g_pak_rw);
    if (!g_pak_inited) {
        pthread_rwlock_unlock(&g_pak_rw);
        return SHELF_PAK_MISS;
    }
    int32_t slot = htable_find_locked(cover_key);
    if (slot < 0) {
        pthread_rwlock_unlock(&g_pak_rw);
        return SHELF_PAK_MISS;
    }
    if (g_slots[slot].flags & PAK_FLAG_NOCOVER) {
        g_slots[slot].last_used = atomic_fetch_add_explicit(&g_pak_clock, 1u, memory_order_relaxed) + 1u;
        pthread_rwlock_unlock(&g_pak_rw);
        return SHELF_PAK_NOCOVER;
    }
    if (!out_px) {
        pthread_rwlock_unlock(&g_pak_rw);
        return SHELF_PAK_HIT;
    }

    size_t sz = want_small ? SHELF_PAK_SMALL_BYTES : SHELF_PAK_LARGE_BYTES;
    int fd = want_small ? g_pak76_fd : g_pak164_fd;
    uint16_t * buf = (uint16_t *) malloc(sz);
    if (!buf) {
        pthread_rwlock_unlock(&g_pak_rw);
        return SHELF_PAK_MISS;
    }
    off_t off = (off_t) ((uint64_t) (uint32_t) slot * (uint64_t) sz);
    bool ok = pread_all(fd, buf, sz, off);
    if (ok) g_slots[slot].last_used = atomic_fetch_add_explicit(&g_pak_clock, 1u, memory_order_relaxed) + 1u;
    pthread_rwlock_unlock(&g_pak_rw);

    if (!ok) {
        free(buf);
        return SHELF_PAK_MISS;
    }
    *out_px = buf;
    return SHELF_PAK_HIT;
}

shelf_pak_status_t shelf_cover_pak_lookup_164(uint64_t cover_key, uint16_t ** out_px)
{
    return shelf_cover_pak_lookup_exact(cover_key, SHELF_PAK_LARGE_SIDE, out_px);
}

shelf_pak_status_t shelf_cover_pak_get_cached_only(uint64_t cover_key, int side,
                                                   uint16_t ** out_px,
                                                   int * out_w, int * out_h)
{
    if (out_px) *out_px = NULL;
    if (out_w) *out_w = 0;
    if (out_h) *out_h = 0;
    if (cover_key == 0 || side <= 0 || !out_px) return SHELF_PAK_MISS;

    /* 1. Zero-CPU exact 1:1 L1 fast paths (76x76 Song List, 164x164 Album/Artist Cards)! */
    if (side == SHELF_PAK_SMALL_SIDE || side == SHELF_PAK_LARGE_SIDE) {
        uint16_t * px = NULL;
        shelf_pak_status_t st = shelf_cover_pak_lookup_exact(cover_key, side, &px);
        if (st == SHELF_PAK_HIT && px) {
            *out_px = px;
            if (out_w) *out_w = side;
            if (out_h) *out_h = side;
            return SHELF_PAK_HIT;
        }
        if (st == SHELF_PAK_NOCOVER) return SHELF_PAK_NOCOVER;
        return SHELF_PAK_MISS;
    }

    /* 2. Try L2 Hot RAM LRU first for HD / custom sizes. */
    if (shelf_cover_pak_lookup_l2(cover_key, side, out_px, out_w, out_h))
        return SHELF_PAK_HIT;

    /* 3. Scale from the smallest sufficient L1 mipmap if <= 164. */
    if (side < SHELF_PAK_SMALL_SIDE) {
        uint16_t * px76 = NULL;
        shelf_pak_status_t st = shelf_cover_pak_lookup_exact(cover_key, SHELF_PAK_SMALL_SIDE, &px76);
        if (st != SHELF_PAK_HIT) return st;
        uint16_t * scaled = shelf_cover_scale_square_rgb565(px76, SHELF_PAK_SMALL_SIDE,
                                                            SHELF_PAK_SMALL_SIDE, side);
        free(px76);
        if (!scaled) return SHELF_PAK_MISS;
        *out_px = scaled;
        if (out_w) *out_w = side;
        if (out_h) *out_h = side;
        return SHELF_PAK_HIT;
    }
    if (side < SHELF_PAK_LARGE_SIDE) {
        uint16_t * px164 = NULL;
        shelf_pak_status_t st = shelf_cover_pak_lookup_exact(cover_key, SHELF_PAK_LARGE_SIDE, &px164);
        if (st != SHELF_PAK_HIT) return st;
        uint16_t * scaled = shelf_cover_scale_square_rgb565(px164, SHELF_PAK_LARGE_SIDE,
                                                            SHELF_PAK_LARGE_SIDE, side);
        free(px164);
        if (!scaled) return SHELF_PAK_MISS;
        *out_px = scaled;
        if (out_w) *out_w = side;
        if (out_h) *out_h = side;
        return SHELF_PAK_HIT;
    }

    return SHELF_PAK_MISS;
}

void shelf_cover_pak_put(uint64_t cover_key, const uint16_t * px, int w, int h, bool also_l2)
{
    if (cover_key == 0 || !px || w <= 0 || h <= 0) return;

    if (also_l2 && w == h && w > SHELF_PAK_LARGE_SIDE)
        l2_insert(cover_key, w, px, w, h);

    if (shelf_cover_pak_lookup_exact(cover_key, SHELF_PAK_LARGE_SIDE, NULL) == SHELF_PAK_HIT)
        return;

    uint16_t * tmp164 = NULL;
    const uint16_t * src164 = px;
    if (w != SHELF_PAK_LARGE_SIDE || h != SHELF_PAK_LARGE_SIDE) {
        tmp164 = shelf_cover_scale_square_rgb565(px, w, h, SHELF_PAK_LARGE_SIDE);
        if (!tmp164) return;
        src164 = tmp164;
    }
    uint16_t * px76 = shelf_cover_scale_square_rgb565(src164, SHELF_PAK_LARGE_SIDE,
                                                      SHELF_PAK_LARGE_SIDE, SHELF_PAK_SMALL_SIDE);
    if (px76) {
        pthread_rwlock_wrlock(&g_pak_rw);
        pak_store_locked(cover_key, px76, src164, false);
        pthread_rwlock_unlock(&g_pak_rw);
        free(px76);
    }
    free(tmp164);
}

void shelf_cover_pak_put_nocover(uint64_t cover_key)
{
    if (cover_key == 0) return;
    pthread_rwlock_wrlock(&g_pak_rw);
    pak_store_locked(cover_key, NULL, NULL, true);
    pthread_rwlock_unlock(&g_pak_rw);
}

bool shelf_cover_pak_get(uint64_t cover_key, const char * track_path, int side,
                         uint16_t ** out_px, int * out_w, int * out_h)
{
    if (out_px) *out_px = NULL;
    if (out_w) *out_w = 0;
    if (out_h) *out_h = 0;
    if (side <= 0 || !out_px) return false;

    if (cover_key == 0 && track_path && track_path[0])
        cover_key = shelf_cover_pak_key_for_path(track_path);

    /* 1. Fast cache check (L1 exact 76/164 or L2 RAM). */
    shelf_pak_status_t cst = shelf_cover_pak_get_cached_only(cover_key, side, out_px, out_w, out_h);
    if (cst == SHELF_PAK_HIT) return true;
    if (cst == SHELF_PAK_NOCOVER) return false;

    if (side > SHELF_PAK_LARGE_SIDE && cover_key != 0) {
        if (shelf_cover_pak_lookup_exact(cover_key, SHELF_PAK_LARGE_SIDE, NULL) == SHELF_PAK_NOCOVER)
            return false;
    }

    if (!track_path || !track_path[0]) return false;

    /* 2. Decode source at max(side, 164) so both 164x164 and 76x76 mipmaps bake crisply. */
    int dec_side = (side < SHELF_PAK_LARGE_SIDE) ? SHELF_PAK_LARGE_SIDE : side;
    uint16_t * dec = NULL;
    shelf_cover_pak_ondemand_begin();
    bool ok = decode_source_square_rgb565(track_path, dec_side, &dec);
    shelf_cover_pak_ondemand_end();

    if (!ok || !dec) {
        if (cover_key != 0) shelf_cover_pak_put_nocover(cover_key);
        return false;
    }

    if (cover_key != 0)
        shelf_cover_pak_put(cover_key, dec, dec_side, dec_side, dec_side > SHELF_PAK_LARGE_SIDE);

    if (dec_side != side) {
        uint16_t * scaled = shelf_cover_scale_square_rgb565(dec, dec_side, dec_side, side);
        free(dec);
        if (!scaled) return false;
        dec = scaled;
    }

    *out_px = dec;
    if (out_w) *out_w = side;
    if (out_h) *out_h = side;
    return true;
}

bool shelf_cover_pak_get_by_path(const char * track_path, int side,
                                 uint16_t ** out_px, int * out_w, int * out_h)
{
    if (!track_path || !track_path[0]) return false;
    uint64_t key = shelf_cover_pak_key_for_path(track_path);
    return shelf_cover_pak_get(key, track_path, side, out_px, out_w, out_h);
}

/* ---------------- Preemptive Touch-Yielding Baker + HD Prefetcher ---------------- */

void shelf_cover_pak_notify_interaction(void)
{
    atomic_store_explicit(&g_last_interact_ms, mono_ms(), memory_order_relaxed);
}

void shelf_cover_pak_ondemand_begin(void)
{
    atomic_fetch_add_explicit(&g_ondemand_active, 1, memory_order_relaxed);
}

void shelf_cover_pak_ondemand_end(void)
{
    int prev = atomic_fetch_sub_explicit(&g_ondemand_active, 1, memory_order_relaxed);
    if (prev <= 0) atomic_store_explicit(&g_ondemand_active, 0, memory_order_relaxed);
}

void shelf_cover_pak_prefetch_hd(uint64_t cover_key, const char * track_path, int side)
{
    if (!track_path || !track_path[0] || side <= SHELF_PAK_LARGE_SIDE) return;
    if (cover_key == 0) cover_key = shelf_cover_pak_key_for_path(track_path);

    pthread_mutex_lock(&g_l2_mu);
    for (int i = 0; i < L2_MAX_SLOTS; i++) {
        if (g_l2[i].valid && g_l2[i].cover_key == cover_key && g_l2[i].side >= side) {
            pthread_mutex_unlock(&g_l2_mu);
            return;
        }
    }
    pthread_mutex_unlock(&g_l2_mu);

    if (shelf_cover_pak_lookup_exact(cover_key, SHELF_PAK_LARGE_SIDE, NULL) == SHELF_PAK_NOCOVER)
        return;

    pthread_mutex_lock(&g_bg_mu);
    g_pref_key = cover_key;
    g_pref_side = side;
    snprintf(g_pref_path, sizeof(g_pref_path), "%s", track_path);
    g_pref_pending = true;
    pthread_cond_signal(&g_bg_cv);
    pthread_mutex_unlock(&g_bg_mu);
}

void shelf_cover_pak_sync_db(uint32_t db_rev)
{
    pthread_mutex_lock(&g_bg_mu);
    if (db_rev > 0) g_want_db_rev = db_rev;
    g_baker_kick = true;
    pthread_cond_signal(&g_bg_cv);
    pthread_mutex_unlock(&g_bg_mu);
}

static void baker_yield_if_busy(void)
{
    while (!atomic_load_explicit(&g_shutdown_req, memory_order_relaxed)) {
        if (atomic_load_explicit(&g_ondemand_active, memory_order_relaxed) > 0) {
            usleep(60000);
            continue;
        }
        uint64_t last = atomic_load_explicit(&g_last_interact_ms, memory_order_relaxed);
        uint64_t now = mono_ms();
        if (last > 0 && now >= last && (now - last) < 600ull) {
            usleep(120000);
            continue;
        }
        break;
    }
}

typedef struct {
    uint64_t cover_key;
    int      rep_track;
} baker_job_t;

static void baker_run_pass(void)
{
    if (shelf_oobe_is_active()) return;
    shelf_audio_state_t ast;
    if (shelf_audio_read_state(&ast) && ast.scanning) return;

    char sdb_path[SHELF_PATH_LEN];
    shelf_sdb_default_path(sdb_path, sizeof(sdb_path));
    shelf_sdb_t db;
    if (!shelf_sdb_open(&db, sdb_path)) return;

    uint32_t rev = shelf_sdb_rev(&db);
    if (rev != g_pk_rev || g_pk_count == 0)
        pk_rebuild_from_sdb(&db);

    int acnt = shelf_sdb_album_count(&db);
    int tcnt = shelf_sdb_track_count(&db);
    int cap = acnt + 256;
    if (cap < 256) cap = 256;
    baker_job_t * jobs = (baker_job_t *) malloc((size_t) cap * sizeof(*jobs));
    if (!jobs) {
        shelf_sdb_close(&db);
        return;
    }
    int jcnt = 0;

    for (int i = 0; i < acnt; i++) {
        const shelf_sdb_album_t * al = shelf_sdb_album_at(&db, i);
        if (!al || al->cover_key == 0) continue;
        if (shelf_cover_pak_lookup_exact(al->cover_key, SHELF_PAK_LARGE_SIDE, NULL) != SHELF_PAK_MISS)
            continue;
        if (jcnt >= cap) {
            cap *= 2;
            baker_job_t * g = (baker_job_t *) realloc(jobs, (size_t) cap * sizeof(*g));
            if (!g) break;
            jobs = g;
        }
        jobs[jcnt].cover_key = al->cover_key;
        jobs[jcnt].rep_track = (int) al->rep_track;
        jcnt++;
    }

    for (int i = 0; i < tcnt; i++) {
        uint64_t ck = shelf_sdb_cover_key(&db, i);
        if (ck == 0) continue;
        if (shelf_cover_pak_lookup_exact(ck, SHELF_PAK_LARGE_SIDE, NULL) != SHELF_PAK_MISS)
            continue;
        if (jcnt >= cap) {
            cap *= 2;
            baker_job_t * g = (baker_job_t *) realloc(jobs, (size_t) cap * sizeof(*g));
            if (!g) break;
            jobs = g;
        }
        jobs[jcnt].cover_key = ck;
        jobs[jcnt].rep_track = i;
        jcnt++;
    }

    if (jcnt == 0) {
        free(jobs);
        shelf_sdb_close(&db);
        return;
    }

    atomic_store_explicit(&g_baker_total, (uint32_t) jcnt, memory_order_relaxed);
    atomic_store_explicit(&g_baker_done, 0u, memory_order_relaxed);
    atomic_store_explicit(&g_baker_running, true, memory_order_relaxed);
    shelf_log("cover_pak: v2 dual-mipmap baker starting (%d uncached covers, db_rev=%u)", jcnt, rev);

    uint32_t baked_ok = 0, baked_none = 0;
    char tpath[SHELF_AUDIO_PATH_LEN];

    for (int i = 0; i < jcnt; i++) {
        if (atomic_load_explicit(&g_shutdown_req, memory_order_relaxed)) break;

        /* Service any urgent next-track HD prefetch first! */
        bool has_pref = false;
        uint64_t pk = 0;
        int pside = 0;
        char ppath[SHELF_AUDIO_PATH_LEN];
        pthread_mutex_lock(&g_bg_mu);
        if (g_pref_pending) {
            has_pref = true;
            g_pref_pending = false;
            pk = g_pref_key;
            pside = g_pref_side;
            snprintf(ppath, sizeof(ppath), "%s", g_pref_path);
        }
        pthread_mutex_unlock(&g_bg_mu);
        if (has_pref && pk != 0 && ppath[0]) {
            uint16_t * hpx = NULL;
            if (decode_source_square_rgb565(ppath, pside, &hpx) && hpx) {
                shelf_cover_pak_put(pk, hpx, pside, pside, true);
                free(hpx);
            } else {
                shelf_cover_pak_put_nocover(pk);
            }
        }

        if (shelf_oobe_is_active()) {
            usleep(250000);
            i--;
            continue;
        }
        if (g_disk_full_cap && g_hdr.used_slots >= g_hdr.capacity) break;

        baker_yield_if_busy();
        if (atomic_load_explicit(&g_shutdown_req, memory_order_relaxed)) break;

        if (shelf_cover_pak_lookup_exact(jobs[i].cover_key, SHELF_PAK_LARGE_SIDE, NULL) != SHELF_PAK_MISS) {
            atomic_store_explicit(&g_baker_done, (uint32_t) (i + 1), memory_order_relaxed);
            continue;
        }

        if (!shelf_sdb_get_path(&db, jobs[i].rep_track, tpath, sizeof(tpath))) {
            atomic_store_explicit(&g_baker_done, (uint32_t) (i + 1), memory_order_relaxed);
            continue;
        }

        uint16_t * px164 = NULL;
        if (decode_source_square_rgb565(tpath, SHELF_PAK_LARGE_SIDE, &px164) && px164) {
            uint16_t * px76 = shelf_cover_scale_square_rgb565(
                px164, SHELF_PAK_LARGE_SIDE, SHELF_PAK_LARGE_SIDE, SHELF_PAK_SMALL_SIDE);
            if (px76) {
                pthread_rwlock_wrlock(&g_pak_rw);
                pak_store_locked(jobs[i].cover_key, px76, px164, false);
                pthread_rwlock_unlock(&g_pak_rw);
                free(px76);
                baked_ok++;
            }
            free(px164);
        } else {
            shelf_cover_pak_put_nocover(jobs[i].cover_key);
            baked_none++;
        }
        atomic_store_explicit(&g_baker_done, (uint32_t) (i + 1), memory_order_relaxed);
        usleep(8000);
    }

    pthread_rwlock_wrlock(&g_pak_rw);
    if (g_dirty_writes > 0) (void) pak_flush_index_locked();
    pthread_rwlock_unlock(&g_pak_rw);

    atomic_store_explicit(&g_baker_running, false, memory_order_relaxed);
    shelf_log("cover_pak: v2 baker pass done (baked=%u nocover=%u live=%u/%u)",
              baked_ok, baked_none, g_hdr.live_entries, g_hdr.used_slots);
    free(jobs);
    shelf_sdb_close(&db);
}

static void * pak_bg_thread(void * arg)
{
    (void) arg;
#ifndef HOST_PREVIEW
    (void) nice(10);
    for (int k = 0; k < 25 && !atomic_load_explicit(&g_shutdown_req, memory_order_relaxed); k++)
        usleep(100000);
#endif

    while (!atomic_load_explicit(&g_shutdown_req, memory_order_relaxed)) {
        bool do_pref = false;
        bool do_bake = false;
        uint64_t pk = 0;
        int pside = 0;
        char ppath[SHELF_AUDIO_PATH_LEN];

        pthread_mutex_lock(&g_bg_mu);
        while (!atomic_load_explicit(&g_shutdown_req, memory_order_relaxed) &&
               !g_pref_pending && !g_baker_kick) {
            struct timespec ts;
            clock_gettime(CLOCK_REALTIME, &ts);
            ts.tv_sec += 3;
            pthread_cond_timedwait(&g_bg_cv, &g_bg_mu, &ts);
            if (!g_pref_pending && !g_baker_kick && !shelf_oobe_is_active()) {
                shelf_audio_state_t ast;
                if (shelf_audio_read_state(&ast) && !ast.scanning &&
                    ast.db_rev > 0 && ast.db_rev != g_pk_rev) {
                    g_baker_kick = true;
                }
            }
        }
        if (g_pref_pending) {
            do_pref = true;
            g_pref_pending = false;
            pk = g_pref_key;
            pside = g_pref_side;
            snprintf(ppath, sizeof(ppath), "%s", g_pref_path);
        } else if (g_baker_kick) {
            do_bake = true;
            g_baker_kick = false;
        }
        pthread_mutex_unlock(&g_bg_mu);

        if (atomic_load_explicit(&g_shutdown_req, memory_order_relaxed)) break;

        if (do_pref && pk != 0 && ppath[0]) {
            uint16_t * hpx = NULL;
            if (decode_source_square_rgb565(ppath, pside, &hpx) && hpx) {
                shelf_cover_pak_put(pk, hpx, pside, pside, true);
                free(hpx);
            } else {
                shelf_cover_pak_put_nocover(pk);
            }
        } else if (do_bake) {
            baker_run_pass();
        }
    }
    return NULL;
}

/* ---------------- Init / Shutdown / Clear / Stats ---------------- */

void shelf_cover_pak_init(void)
{
    pthread_rwlock_wrlock(&g_pak_rw);
    if (g_pak_inited) {
        pthread_rwlock_unlock(&g_pak_rw);
        return;
    }

    char cdir[640], old1[640], old2[640];
    shelf_path(cdir, sizeof(cdir), "/cache");
    mkdir(cdir, 0755);

    /* Reclaim legacy v1 single-128 cache if migrating to v2 dual-mipmap. */
    shelf_path(old1, sizeof(old1), "/cache/covers_128.pak");
    shelf_path(old2, sizeof(old2), "/cache/covers_128.idx");
    unlink(old1);
    unlink(old2);

    shelf_path(g_pak76_path, sizeof(g_pak76_path), "/cache/covers_76.pak");
    shelf_path(g_pak164_path, sizeof(g_pak164_path), "/cache/covers_164.pak");
    shelf_path(g_idx_path, sizeof(g_idx_path), "/cache/covers_v2.idx");

    g_htable = (int32_t *) malloc(PAK_HASH_SIZE * sizeof(int32_t));
    if (!g_htable) {
        pthread_rwlock_unlock(&g_pak_rw);
        return;
    }
    for (uint32_t i = 0; i < PAK_HASH_SIZE; i++) g_htable[i] = -1;

    g_pak76_fd = open(g_pak76_path, O_RDWR | O_CREAT | O_CLOEXEC, 0644);
    g_pak164_fd = open(g_pak164_path, O_RDWR | O_CREAT | O_CLOEXEC, 0644);

    memset(&g_hdr, 0, sizeof(g_hdr));
    g_hdr.magic = PAK_IDX_MAGIC;
    g_hdr.version = PAK_IDX_VERSION;
    g_hdr.small_side = SHELF_PAK_SMALL_SIDE;
    g_hdr.large_side = SHELF_PAK_LARGE_SIDE;
    g_hdr.small_bytes = SHELF_PAK_SMALL_BYTES;
    g_hdr.large_bytes = SHELF_PAK_LARGE_BYTES;
    g_hdr.capacity = PAK_DEFAULT_MAX_SLOTS;
    g_hdr.free_head = -1;

    int ifd = open(g_idx_path, O_RDONLY | O_CLOEXEC);
    if (ifd >= 0) {
        pak_idx_header_t h;
        struct stat st76, st164;
        bool pak_ok = (g_pak76_fd >= 0 && g_pak164_fd >= 0 &&
                       fstat(g_pak76_fd, &st76) == 0 &&
                       fstat(g_pak164_fd, &st164) == 0);
        if (pak_ok && read(ifd, &h, sizeof(h)) == (ssize_t) sizeof(h) &&
            h.magic == PAK_IDX_MAGIC && h.version == PAK_IDX_VERSION &&
            h.small_side == SHELF_PAK_SMALL_SIDE && h.large_side == SHELF_PAK_LARGE_SIDE &&
            h.small_bytes == SHELF_PAK_SMALL_BYTES && h.large_bytes == SHELF_PAK_LARGE_BYTES &&
            h.used_slots <= PAK_DEFAULT_MAX_SLOTS) {
            if (h.used_slots == 0 || slots_ensure_locked(h.used_slots)) {
                size_t want = (size_t) h.used_slots * sizeof(pak_slot_t);
                size_t got = 0;
                uint8_t * p = (uint8_t *) g_slots;
                while (got < want) {
                    ssize_t r = read(ifd, p + got, want - got);
                    if (r <= 0) break;
                    got += (size_t) r;
                }
                if (got == want) {
                    g_hdr = h;
                    uint64_t sz76 = (uint64_t) st76.st_size;
                    uint64_t sz164 = (uint64_t) st164.st_size;
                    uint32_t live = 0;
                    for (uint32_t i = 0; i < g_hdr.used_slots; i++) {
                        if (!(g_slots[i].flags & PAK_FLAG_VALID)) continue;
                        if (!(g_slots[i].flags & PAK_FLAG_NOCOVER)) {
                            uint64_t e76 = ((uint64_t) i + 1ull) * (uint64_t) SHELF_PAK_SMALL_BYTES;
                            uint64_t e164 = ((uint64_t) i + 1ull) * (uint64_t) SHELF_PAK_LARGE_BYTES;
                            if (e76 > sz76 || e164 > sz164) {
                                g_slots[i].flags = 0;
                                g_slots[i].cover_key = 0;
                                continue;
                            }
                        }
                        live++;
                    }
                    g_hdr.live_entries = live;
                    htable_rebuild_locked();
                }
            }
        }
        close(ifd);
    }

    g_last_flush_ms = mono_ms();
    atomic_store_explicit(&g_pak_clock, g_hdr.clock, memory_order_relaxed);
    g_pak_inited = (g_pak76_fd >= 0 && g_pak164_fd >= 0);
    shelf_log("cover_pak: v2 dual-mipmap initialized (76+164, live=%u used=%u/%u)",
              g_hdr.live_entries, g_hdr.used_slots, g_hdr.capacity);
    pthread_rwlock_unlock(&g_pak_rw);

    char sdb_path[SHELF_PATH_LEN];
    shelf_sdb_default_path(sdb_path, sizeof(sdb_path));
    shelf_sdb_t db;
    if (shelf_sdb_open(&db, sdb_path)) {
        pk_rebuild_from_sdb(&db);
        shelf_sdb_close(&db);
    }

    pthread_mutex_lock(&g_bg_mu);
    if (!g_bg_started) {
        atomic_store_explicit(&g_shutdown_req, false, memory_order_relaxed);
        g_baker_kick = true;
        pthread_attr_t attr;
        pthread_attr_init(&attr);
        pthread_attr_setdetachstate(&attr, PTHREAD_CREATE_DETACHED);
        pthread_attr_setstacksize(&attr, 256 * 1024);
        pthread_t tid;
        if (pthread_create(&tid, &attr, pak_bg_thread, NULL) == 0)
            g_bg_started = true;
        pthread_attr_destroy(&attr);
    }
    pthread_mutex_unlock(&g_bg_mu);
}

void shelf_cover_pak_shutdown(void)
{
    atomic_store_explicit(&g_shutdown_req, true, memory_order_relaxed);
    pthread_mutex_lock(&g_bg_mu);
    pthread_cond_broadcast(&g_bg_cv);
    pthread_mutex_unlock(&g_bg_mu);

    pthread_rwlock_wrlock(&g_pak_rw);
    if (g_pak_inited && g_dirty_writes > 0)
        (void) pak_flush_index_locked();
    pthread_rwlock_unlock(&g_pak_rw);
}

void shelf_cover_pak_clear_disk(void)
{
    shelf_cover_pak_trim_ram();
    pthread_rwlock_wrlock(&g_pak_rw);
    if (g_pak76_fd >= 0) {
        if (ftruncate(g_pak76_fd, 0) != 0) {}
    }
    if (g_pak164_fd >= 0) {
        if (ftruncate(g_pak164_fd, 0) != 0) {}
    }
    g_hdr.used_slots = 0;
    g_hdr.live_entries = 0;
    g_hdr.clock = 0;
    atomic_store_explicit(&g_pak_clock, 0u, memory_order_relaxed);
    g_hdr.free_head = -1;
    g_disk_full_cap = false;
    if (g_slots && g_slots_alloc > 0)
        memset(g_slots, 0, (size_t) g_slots_alloc * sizeof(pak_slot_t));
    if (g_htable) {
        for (uint32_t i = 0; i < PAK_HASH_SIZE; i++) g_htable[i] = -1;
    }
    (void) pak_flush_index_locked();
    pthread_rwlock_unlock(&g_pak_rw);
    shelf_log("cover_pak: cleared L1 v2 dual-mipmap disk cache");
}

void shelf_cover_pak_get_stats(shelf_pak_stats_t * out)
{
    if (!out) return;
    memset(out, 0, sizeof(*out));

    pthread_rwlock_rdlock(&g_pak_rw);
    out->capacity = g_hdr.capacity;
    out->total_entries = g_hdr.live_entries;
    uint32_t hits = 0, nocov = 0;
    for (uint32_t i = 0; i < g_hdr.used_slots && i < g_slots_alloc; i++) {
        if (!(g_slots[i].flags & PAK_FLAG_VALID)) continue;
        if (g_slots[i].flags & PAK_FLAG_NOCOVER) nocov++;
        else hits++;
    }
    out->hit_entries = hits;
    out->nocover_entries = nocov;
    struct stat st76, st164;
    uint64_t bytes = 0;
    if (g_pak76_fd >= 0 && fstat(g_pak76_fd, &st76) == 0 && st76.st_size > 0)
        bytes += (uint64_t) st76.st_size;
    if (g_pak164_fd >= 0 && fstat(g_pak164_fd, &st164) == 0 && st164.st_size > 0)
        bytes += (uint64_t) st164.st_size;
    out->pak_bytes = bytes;
    pthread_rwlock_unlock(&g_pak_rw);

    pthread_mutex_lock(&g_l2_mu);
    uint32_t l2n = 0;
    for (int i = 0; i < L2_MAX_SLOTS; i++)
        if (g_l2[i].valid) l2n++;
    out->l2_entries = l2n;
    out->l2_bytes = g_l2_bytes;
    pthread_mutex_unlock(&g_l2_mu);

    out->baker_done = atomic_load_explicit(&g_baker_done, memory_order_relaxed);
    out->baker_total = atomic_load_explicit(&g_baker_total, memory_order_relaxed);
    out->baker_running = atomic_load_explicit(&g_baker_running, memory_order_relaxed);
}
