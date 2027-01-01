#define _GNU_SOURCE
#include "shelf_light.h"
#include "shelf_app_api.h"
#include "shelf_ime.h"
#include "shelf_video.h"
#include "shelf_image.h"
#include "shelf_icon.h"
#include "shelf_persist.h"
#include "shelf_ui_config.h"
#include "shelf.h"

#include "misc/cache/instance/lv_image_cache.h"

#include <dirent.h>
#include <errno.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

#define VIDEO_MAX_ITEMS 128
#define VIDEO_NAME_MAX 192
#define VIDEO_PATH_MAX 768
#define VIDEO_PREVIEW_W 436
#define VIDEO_PREVIEW_H 245
#define VIDEO_THUMB_W 320
#define VIDEO_THUMB_H 180
#define VIDEO_CARD_W 436
#define VIDEO_CARD_H 300
#define VIDEO_LIST_TOP 170
#define VIDEO_PROGRESS_Y 150
#define VIDEO_PROGRESS_H 78
#define VIDEO_VIEW_HOME 0
#define VIDEO_VIEW_SETTINGS 1
#define VIDEO_BAR_X 120
#define VIDEO_BAR_Y 676
#define VIDEO_BAR_W 240
#define VIDEO_BAR_H 80

#define VIDEO_V565_MAGIC 0x35363556u /* "V565" */

typedef struct {
    uint32_t magic;
    uint16_t w;
    uint16_t h;
    uint16_t src_w;
    uint16_t src_h;
    uint32_t duration_ms;
    uint32_t reserved[2];
} video_v565_hdr_t;

typedef struct {
    char name[VIDEO_NAME_MAX];
    char path[VIDEO_PATH_MAX];
    dev_t dev;
    ino_t ino;
    uint64_t size;
    int64_t mtime;
    uint16_t src_w;
    uint16_t src_h;
    uint32_t duration_ms;
    char thumb_name[64];
    char thumb_path[VIDEO_PATH_MAX];
    bool thumb_ready;
    bool thumb_failed;
    bool thumb_started;
    bool thumb_ok;
    uint16_t * pixels;
    int tw;
    int th;
    lv_image_dsc_t dsc;
    lv_obj_t * img;
    lv_obj_t * ph;
    lv_obj_t * dur_badge;
    lv_obj_t * dur_label;
    lv_obj_t * sub_label;
} video_item_t;

typedef struct {
    char path[VIDEO_PATH_MAX];
    char thumb[64];
    int64_t mtime;
    uint16_t src_w;
    uint16_t src_h;
    uint32_t duration_ms;
} video_thumb_rec_t;

static video_item_t g_items[VIDEO_MAX_ITEMS];
static int g_count;
static int g_next_thumb;
static int g_view = VIDEO_VIEW_HOME;
static char g_thumb_dir[700];
static char g_thumb_db[700];
static video_thumb_rec_t * g_db;
static int g_db_count;
static int g_thumb_pid;
static int g_thumb_current = -1;

static lv_obj_t * g_parent;
static lv_obj_t * g_content;
static lv_obj_t * g_page_snap_img;
static lv_draw_buf_t * g_page_snap_buf;
static lv_image_dsc_t * g_page_snap_dsc;
static bool g_video_page_reverse;
static lv_obj_t * g_list;
static lv_obj_t * g_video_rows;
static lv_obj_t * g_progress_card;
static lv_obj_t * g_progress_label;
static lv_obj_t * g_empty;
static lv_obj_t * g_bar;
static lv_obj_t * g_bar_pills[2];
static lv_obj_t * g_regen_card;
static lv_timer_t * g_timer;

static void video_render(void);
static bool video_page_snapshot_begin(void);
static void video_page_enter(void);

static lv_obj_t * v_obj(lv_obj_t * parent, int x, int y, int w, int h)
{
    lv_obj_t * o = lv_obj_create(parent);
    lv_obj_remove_style_all(o);
    lv_obj_set_pos(o, x, y);
    lv_obj_set_size(o, w, h);
    lv_obj_clear_flag(o, LV_OBJ_FLAG_SCROLLABLE);
    return o;
}

static void set_font(lv_obj_t * l, lv_font_t * f)
{
    if (f) lv_obj_set_style_text_font(l, f, 0);
}

static void format_size(uint64_t size, char * out, size_t cap)
{
    if (size >= 1024ull * 1024ull)
        snprintf(out, cap, "%.1f MB", (double) size / (1024.0 * 1024.0));
    else if (size >= 1024ull)
        snprintf(out, cap, "%.1f KB", (double) size / 1024.0);
    else
        snprintf(out, cap, "%llu B", (unsigned long long) size);
}

static int item_cmp(const void * a, const void * b)
{
    const video_item_t * x = (const video_item_t *) a;
    const video_item_t * y = (const video_item_t *) b;
    return strcasecmp(x->name, y->name);
}

static dev_t g_seen_dirs_dev[8];
static ino_t g_seen_dirs_ino[8];
static int g_seen_dir_count;

static bool video_seen_file(const video_item_t * it)
{
    for (int i = 0; i < g_count; i++) {
        if (g_items[i].dev == it->dev && g_items[i].ino == it->ino)
            return true;
    }
    return false;
}

static void scan_dir(const char * dir)
{
    struct stat dst;
    if (stat(dir, &dst) != 0 || !S_ISDIR(dst.st_mode)) return;
    /* /card/Videos, /card/videos and /card/.Firmware/shelf/videos may resolve
     * to the same directory (case-insensitive card or bind mount). Scan each
     * underlying directory once. */
    for (int i = 0; i < g_seen_dir_count; i++) {
        if (g_seen_dirs_dev[i] == dst.st_dev && g_seen_dirs_ino[i] == dst.st_ino)
            return;
    }
    if (g_seen_dir_count < (int) (sizeof(g_seen_dirs_dev) / sizeof(g_seen_dirs_dev[0]))) {
        g_seen_dirs_dev[g_seen_dir_count] = dst.st_dev;
        g_seen_dirs_ino[g_seen_dir_count] = dst.st_ino;
        g_seen_dir_count++;
    }
    DIR * d = opendir(dir);
    if (!d) return;
    struct dirent * ent;
    while ((ent = readdir(d)) != NULL && g_count < VIDEO_MAX_ITEMS) {
        if (ent->d_name[0] == '.') continue;
        if (!shelf_video_is_supported(ent->d_name)) continue;
        char full[VIDEO_PATH_MAX];
        int n = snprintf(full, sizeof(full), "%s/%s", dir, ent->d_name);
        if (n <= 0 || n >= (int) sizeof(full)) continue;
        struct stat st;
        if (stat(full, &st) != 0 || !S_ISREG(st.st_mode)) continue;
        video_item_t * it = &g_items[g_count];
        memset(it, 0, sizeof(*it));
        snprintf(it->name, sizeof(it->name), "%s", ent->d_name);
        snprintf(it->path, sizeof(it->path), "%s", full);
        it->dev = st.st_dev;
        it->ino = st.st_ino;
        if (video_seen_file(it)) continue;
        it->size = (uint64_t) st.st_size;
        it->mtime = (int64_t) st.st_mtime;
        g_count++;
    }
    closedir(d);
}

static void video_scan(void)
{
    g_count = 0;
    g_seen_dir_count = 0;
    scan_dir("/card/Videos");
    scan_dir("/card/videos");
    scan_dir("/card/.Firmware/shelf/videos");
    const char * env;
    if (g_count == 0 && (env = getenv("SHELF_ROOT")) && env[0]) {
        char host_dir[600];
        snprintf(host_dir, sizeof(host_dir), "%s/Videos", env);
        scan_dir(host_dir);
    }
    if (g_count > 1)
        qsort(g_items, (size_t) g_count, sizeof(g_items[0]), item_cmp);
    shelf_log("video: scanned %d unique videos", g_count);
}

static void format_duration(uint32_t ms, char * out, size_t cap)
{
    uint32_t sec = (ms + 500u) / 1000u;
    uint32_t h = sec / 3600u;
    uint32_t m = (sec % 3600u) / 60u;
    uint32_t s = sec % 60u;
    if (h > 0)
        snprintf(out, cap, "%u:%02u:%02u", h, m, s);
    else
        snprintf(out, cap, "%02u:%02u", m, s);
}

static void format_video_sub(const video_item_t * it, char * out, size_t cap)
{
    char sz[32];
    format_size(it->size, sz, sizeof(sz));
    if (it->src_w > 0 && it->src_h > 0)
        snprintf(out, cap, "%s   %ux%u", sz, (unsigned) it->src_w, (unsigned) it->src_h);
    else
        snprintf(out, cap, "%s", sz);
}

static void ensure_thumb_dirs(void)
{
    char p[700];
    shelf_path(p, sizeof(p), "/cache");
    mkdir(p, 0755);
    shelf_path(g_thumb_dir, sizeof(g_thumb_dir), "/cache/video_thumbs");
    mkdir(g_thumb_dir, 0755);
    shelf_path(g_thumb_db, sizeof(g_thumb_db), "/cache/video_thumbs.db");
}

static uint32_t hash_path(const char * s)
{
    uint32_t h = 2166136261u;
    while (s && *s) {
        h ^= (uint8_t) *s++;
        h *= 16777619u;
    }
    return h;
}

static void make_thumb_name(const char * path, int64_t mtime, char * out, size_t cap)
{
    uint32_t h = hash_path(path);
    uint32_t mt = (uint32_t) (mtime & 0xffffffff);
    snprintf(out, cap, "%08x_%08x.v565", h, mt);
}

static void thumb_db_free(void)
{
    free(g_db);
    g_db = NULL;
    g_db_count = 0;
}

static void thumb_db_load(void)
{
    thumb_db_free();
    FILE * f = fopen(g_thumb_db, "r");
    if (!f) return;
    char line[1400];
    while (fgets(line, sizeof(line), f)) {
        char * nl = strpbrk(line, "\r\n");
        if (nl) *nl = '\0';
        if (!line[0] || line[0] == '#') continue;
        char * end = NULL;
        long long mtime = strtoll(line, &end, 10);
        if (!end || *end != '\t') continue;
        char * thumb = end + 1;
        char * tab = strchr(thumb, '\t');
        if (!tab) continue;
        *tab = '\0';
        char * rest = tab + 1;
        /* v2 format: mtime \t thumb \t src_w \t src_h \t duration_ms \t path
         * v1 format: mtime \t thumb \t path */
        unsigned sw = 0, sh = 0, dur = 0;
        char * path = rest;
        if (rest[0] != '/') {
            char * t1 = strchr(rest, '\t');
            char * t2 = t1 ? strchr(t1 + 1, '\t') : NULL;
            char * t3 = t2 ? strchr(t2 + 1, '\t') : NULL;
            if (t1 && t2 && t3) {
                sw = (unsigned) strtoul(rest, NULL, 10);
                sh = (unsigned) strtoul(t1 + 1, NULL, 10);
                dur = (unsigned) strtoul(t2 + 1, NULL, 10);
                path = t3 + 1;
            }
        }
        video_thumb_rec_t * grown = (video_thumb_rec_t *) realloc(
            g_db, (size_t) (g_db_count + 1) * sizeof(*grown));
        if (!grown) break;
        g_db = grown;
        video_thumb_rec_t * r = &g_db[g_db_count++];
        memset(r, 0, sizeof(*r));
        r->mtime = (int64_t) mtime;
        r->src_w = (uint16_t) sw;
        r->src_h = (uint16_t) sh;
        r->duration_ms = (uint32_t) dur;
        snprintf(r->thumb, sizeof(r->thumb), "%s", thumb);
        snprintf(r->path, sizeof(r->path), "%s", path);
    }
    fclose(f);
}

static void thumb_db_write(void)
{
    char tmp[720];
    snprintf(tmp, sizeof(tmp), "%s.tmp", g_thumb_db);
    FILE * f = fopen(tmp, "w");
    if (!f) {
        shelf_log("video: cannot write %s: %s", g_thumb_db, strerror(errno));
        return;
    }
    fprintf(f, "# shelf video previews v2\n");
    for (int i = 0; i < g_db_count; i++)
        fprintf(f, "%lld\t%s\t%u\t%u\t%u\t%s\n", (long long) g_db[i].mtime,
                g_db[i].thumb, (unsigned) g_db[i].src_w,
                (unsigned) g_db[i].src_h, (unsigned) g_db[i].duration_ms,
                g_db[i].path);
    if (fflush(f) != 0) {
        fclose(f);
        unlink(tmp);
        return;
    }
    int fd = fileno(f);
    if (fd >= 0) fsync(fd);
    fclose(f);
    if (rename(tmp, g_thumb_db) != 0) unlink(tmp);
}

static const video_thumb_rec_t * thumb_db_find(const char * path)
{
    for (int i = 0; i < g_db_count; i++)
        if (strcmp(g_db[i].path, path) == 0) return &g_db[i];
    return NULL;
}

static bool thumb_file_exists(const char * name)
{
    if (!name || !name[0]) return false;
    char full[VIDEO_PATH_MAX];
    if (snprintf(full, sizeof(full), "%s/%s", g_thumb_dir, name) >= (int) sizeof(full))
        return false;
    return access(full, F_OK) == 0;
}

static void thumb_db_update_meta(const video_item_t * it)
{
    if (!it || !g_db) return;
    for (int i = 0; i < g_db_count; i++) {
        if (strcmp(g_db[i].path, it->path) == 0) {
            if (g_db[i].src_w == it->src_w && g_db[i].src_h == it->src_h &&
                g_db[i].duration_ms == it->duration_ms)
                return;
            g_db[i].src_w = it->src_w;
            g_db[i].src_h = it->src_h;
            g_db[i].duration_ms = it->duration_ms;
            thumb_db_write();
            return;
        }
    }
}

static void thumb_prepare(void)
{
    video_thumb_rec_t * next = g_count > 0 ?
        (video_thumb_rec_t *) calloc((size_t) g_count, sizeof(*next)) : NULL;
    int next_count = 0;
    for (int i = 0; i < g_count; i++) {
        video_item_t * it = &g_items[i];
        const video_thumb_rec_t * old = thumb_db_find(it->path);
        char name[64] = "";
        if (old && old->mtime == it->mtime) {
            snprintf(name, sizeof(name), "%s", old->thumb);
            it->src_w = old->src_w;
            it->src_h = old->src_h;
            it->duration_ms = old->duration_ms;
        } else {
            make_thumb_name(it->path, it->mtime, name, sizeof(name));
        }
        it->thumb_started = false;
        it->thumb_failed = false;
        it->thumb_ok = false;
        it->thumb_ready = false;
        snprintf(it->thumb_name, sizeof(it->thumb_name), "%s", name);
        if (snprintf(it->thumb_path, sizeof(it->thumb_path), "%s/%s",
                     g_thumb_dir, name) >= (int) sizeof(it->thumb_path))
            it->thumb_path[0] = '\0';
        it->thumb_ready = thumb_file_exists(name);
        if (next) {
            video_thumb_rec_t * r = &next[next_count++];
            memset(r, 0, sizeof(*r));
            snprintf(r->path, sizeof(r->path), "%s", it->path);
            snprintf(r->thumb, sizeof(r->thumb), "%s", name);
            r->mtime = it->mtime;
            r->src_w = it->src_w;
            r->src_h = it->src_h;
            r->duration_ms = it->duration_ms;
        }
    }
    free(g_db);
    g_db = next;
    g_db_count = next_count;
    thumb_db_write();
}

static void video_free_thumbs(void)
{
    for (int i = 0; i < g_count; i++) {
        video_item_t * it = &g_items[i];
        if (it->img) lv_image_set_src(it->img, NULL);
        if (it->pixels) {
            lv_image_cache_drop(&it->dsc);
            free(it->pixels);
            it->pixels = NULL;
        }
        it->img = NULL;
        it->ph = NULL;
        it->dur_badge = NULL;
        it->dur_label = NULL;
        it->sub_label = NULL;
        it->thumb_ok = false;
        it->tw = 0;
        it->th = 0;
        memset(&it->dsc, 0, sizeof(it->dsc));
    }
}

static void video_unbind_ui(void)
{
    for (int i = 0; i < g_count; i++) {
        video_item_t * it = &g_items[i];
        if (it->img) {
            lv_image_set_src(it->img, NULL);
            it->img = NULL;
        }
        it->ph = NULL;
        it->dur_badge = NULL;
        it->dur_label = NULL;
        it->sub_label = NULL;
    }
}

static void video_refresh_meta_ui(video_item_t * it)
{
    if (!it) return;
    if (it->dur_badge && it->dur_label) {
        if (it->duration_ms > 0) {
            char dur[24];
            format_duration(it->duration_ms, dur, sizeof(dur));
            lv_label_set_text(it->dur_label, dur);
            lv_obj_remove_flag(it->dur_badge, LV_OBJ_FLAG_HIDDEN);
            lv_obj_move_foreground(it->dur_badge);
        } else {
            lv_obj_add_flag(it->dur_badge, LV_OBJ_FLAG_HIDDEN);
        }
    }
    if (it->sub_label) {
        char sub[64];
        format_video_sub(it, sub, sizeof(sub));
        lv_label_set_text(it->sub_label, sub);
    }
}

static void video_bind_item(video_item_t * it, lv_obj_t * parent)
{
    it->img = lv_image_create(parent);
    lv_obj_clear_flag(it->img, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_pos(it->img, 0, 0);
    lv_obj_set_size(it->img, VIDEO_PREVIEW_W, VIDEO_PREVIEW_H);
    lv_image_set_inner_align(it->img, LV_IMAGE_ALIGN_STRETCH);
    lv_obj_add_flag(it->img, LV_OBJ_FLAG_HIDDEN);
    it->ph = shelf_icon_create(parent, "video_library", 0, 0, 48);
    lv_obj_clear_flag(it->ph, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_opa(it->ph, 150, 0);
    lv_obj_center(it->ph);

    it->dur_badge = lv_obj_create(parent);
    lv_obj_remove_style_all(it->dur_badge);
    lv_obj_clear_flag(it->dur_badge, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_style_bg_color(it->dur_badge, lv_color_hex(0x000000), 0);
    lv_obj_set_style_bg_opa(it->dur_badge, 175, 0);
    lv_obj_set_style_radius(it->dur_badge, 8, 0);
    lv_obj_set_style_pad_hor(it->dur_badge, 8, 0);
    lv_obj_set_style_pad_ver(it->dur_badge, 3, 0);
    lv_obj_set_size(it->dur_badge, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
    lv_obj_align(it->dur_badge, LV_ALIGN_BOTTOM_RIGHT, -10, -10);
    it->dur_label = lv_label_create(it->dur_badge);
    lv_obj_clear_flag(it->dur_label, LV_OBJ_FLAG_CLICKABLE);
    set_font(it->dur_label, g_font_12);
    lv_obj_set_style_text_color(it->dur_label, lv_color_white(), 0);
    lv_label_set_text(it->dur_label, "");
    lv_obj_add_flag(it->dur_badge, LV_OBJ_FLAG_HIDDEN);

    if (it->thumb_ok && it->pixels) {
        lv_image_set_src(it->img, &it->dsc);
        lv_obj_remove_flag(it->img, LV_OBJ_FLAG_HIDDEN);
        if (it->ph) lv_obj_add_flag(it->ph, LV_OBJ_FLAG_HIDDEN);
    }
    video_refresh_meta_ui(it);
}

static bool video_read_v565(const char * path, uint16_t ** out_px,
                            int * out_w, int * out_h,
                            uint16_t * out_sw, uint16_t * out_sh,
                            uint32_t * out_dur)
{
    FILE * f = fopen(path, "rb");
    if (!f) return false;
    video_v565_hdr_t hdr;
    if (fread(&hdr, sizeof(hdr), 1, f) != 1 ||
        hdr.magic != VIDEO_V565_MAGIC ||
        hdr.w == 0 || hdr.h == 0 ||
        hdr.w > 640 || hdr.h > 480) {
        fclose(f);
        return false;
    }
    size_t count = (size_t) hdr.w * (size_t) hdr.h;
    uint16_t * px = (uint16_t *) malloc(count * sizeof(uint16_t));
    if (!px) {
        fclose(f);
        return false;
    }
    bool ok = fread(px, sizeof(uint16_t), count, f) == count;
    fclose(f);
    if (!ok) {
        free(px);
        return false;
    }
    *out_px = px;
    *out_w = (int) hdr.w;
    *out_h = (int) hdr.h;
    if (out_sw) *out_sw = hdr.src_w;
    if (out_sh) *out_sh = hdr.src_h;
    if (out_dur) *out_dur = hdr.duration_ms;
    return true;
}

static bool video_load_thumb(video_item_t * it)
{
    if (!it || !it->img || it->thumb_ok) return it && it->thumb_ok;
    if (!it->thumb_ready || !it->thumb_path[0]) return false;
    uint16_t * px = NULL;
    int w = 0, h = 0;
    uint16_t sw = 0, sh = 0;
    uint32_t dur = 0;
    bool ok = video_read_v565(it->thumb_path, &px, &w, &h, &sw, &sh, &dur);
    if (!ok) {
        /* Fallback for legacy .bmp thumbnails if any remain. */
        ok = shelf_image_decode_fit(it->thumb_path, VIDEO_THUMB_W,
                                    VIDEO_THUMB_H, &px, &w, &h) && px != NULL;
    }
    if (!ok || !px) {
        it->thumb_failed = true;
        if (it->ph) {
            shelf_icon_set(it->ph, "broken_image");
            lv_obj_set_style_image_recolor(it->ph, lv_color_hex(0xB07777), 0);
            lv_obj_set_style_image_recolor_opa(it->ph, LV_OPA_COVER, 0);
        }
        return false;
    }
    if (sw > 0 && sh > 0) {
        it->src_w = sw;
        it->src_h = sh;
    }
    if (dur > 0) it->duration_ms = dur;
    thumb_db_update_meta(it);

    it->pixels = px;
    it->tw = w;
    it->th = h;
    it->thumb_ok = true;
    memset(&it->dsc, 0, sizeof(it->dsc));
    it->dsc.header.magic = LV_IMAGE_HEADER_MAGIC;
    it->dsc.header.cf = LV_COLOR_FORMAT_RGB565;
    it->dsc.header.w = (uint32_t) w;
    it->dsc.header.h = (uint32_t) h;
    it->dsc.header.stride = (uint32_t) w * 2;
    it->dsc.data_size = (uint32_t) w * (uint32_t) h * 2;
    it->dsc.data = (const uint8_t *) px;
    lv_image_set_src(it->img, &it->dsc);
    lv_obj_set_pos(it->img, 0, 0);
    lv_obj_set_size(it->img, VIDEO_PREVIEW_W, VIDEO_PREVIEW_H);
    lv_obj_remove_flag(it->img, LV_OBJ_FLAG_HIDDEN);
    if (it->ph) lv_obj_add_flag(it->ph, LV_OBJ_FLAG_HIDDEN);
    video_refresh_meta_ui(it);
    return true;
}

static void video_load_step(void)
{
    while (g_next_thumb < g_count) {
        video_item_t * it = &g_items[g_next_thumb++];
        if (!it->img || !it->thumb_ready || it->thumb_ok ||
            it->thumb_failed)
            continue;
        video_load_thumb(it);
        return;
    }
}

static void video_stop_worker(void)
{
    if (g_thumb_pid <= 0) return;
    kill((pid_t) g_thumb_pid, SIGTERM);
    int status = 0;
    waitpid((pid_t) g_thumb_pid, &status, 0);
    if (g_thumb_current >= 0 && g_thumb_current < g_count)
        g_items[g_thumb_current].thumb_started = false;
    g_thumb_pid = 0;
    g_thumb_current = -1;
}

static int video_pending_count(void)
{
    int n = 0;
    for (int i = 0; i < g_count; i++)
        if (!g_items[i].thumb_ready && !g_items[i].thumb_failed) n++;
    return n;
}

static void video_update_status(void)
{
    if (!g_progress_card) return;
    bool active = g_count > 0 &&
                  (g_thumb_pid > 0 || video_pending_count() > 0);
    if (!active) {
        lv_obj_add_flag(g_progress_card, LV_OBJ_FLAG_HIDDEN);
        if (g_video_rows && lv_obj_get_y(g_video_rows) != VIDEO_LIST_TOP) {
            lv_obj_set_y(g_video_rows, VIDEO_LIST_TOP);
            if (g_list) lv_obj_update_layout(g_list);
        }
        return;
    }
    int ready = 0, failed = 0;
    for (int i = 0; i < g_count; i++) {
        if (g_items[i].thumb_ready) ready++;
        if (g_items[i].thumb_failed) failed++;
    }
    int done = ready + failed;
    if (done > g_count) done = g_count;
    if (g_progress_label) {
        char text[160];
        snprintf(text, sizeof(text),
                 TR("正在整理视频封面，请稍后，已完成 %d/%d"), done, g_count);
        lv_label_set_text(g_progress_label, text);
    }
    lv_obj_remove_flag(g_progress_card, LV_OBJ_FLAG_HIDDEN);
    int target_y = VIDEO_PROGRESS_Y + VIDEO_PROGRESS_H + 12;
    if (g_video_rows && lv_obj_get_y(g_video_rows) != target_y) {
        lv_obj_set_y(g_video_rows, target_y);
        if (g_list) lv_obj_update_layout(g_list);
    }
}

static void video_thumb_poll(void)
{
    if (g_thumb_pid > 0) {
        int status = 0;
        pid_t r = waitpid((pid_t) g_thumb_pid, &status, WNOHANG);
        if (r == 0) return;
        int idx = g_thumb_current;
        g_thumb_pid = 0;
        g_thumb_current = -1;
        if (idx >= 0 && idx < g_count) {
            video_item_t * it = &g_items[idx];
            it->thumb_started = false;
            if (WIFEXITED(status) && WEXITSTATUS(status) == 0 &&
                thumb_file_exists(it->thumb_name)) {
                it->thumb_ready = true;
                it->thumb_failed = false;
                video_load_thumb(it);
            } else {
                it->thumb_failed = true;
            }
        }
        video_update_status();
    }
    for (int i = 0; i < g_count; i++) {
        video_item_t * it = &g_items[i];
        if (it->thumb_ready || it->thumb_failed || it->thumb_started) continue;
        int pid = shelf_video_thumb_start(it->path, it->thumb_path,
                                          VIDEO_THUMB_W, VIDEO_THUMB_H);
        if (pid > 0) {
            g_thumb_pid = pid;
            g_thumb_current = i;
            it->thumb_started = true;
            video_update_status();
            return;
        }
        it->thumb_failed = true;
        video_update_status();
    }
}

static void delete_thumb_dir_path(const char * dir_path)
{
    DIR * d = opendir(dir_path);
    if (!d) return;
    struct dirent * ent;
    while ((ent = readdir(d)) != NULL) {
        if (ent->d_name[0] == '.') continue;
        char path[VIDEO_PATH_MAX];
        if (snprintf(path, sizeof(path), "%s/%s", dir_path, ent->d_name) >=
            (int) sizeof(path))
            continue;
        unlink(path);
    }
    closedir(d);
}

static void delete_thumb_files(void)
{
    ensure_thumb_dirs();
    delete_thumb_dir_path(g_thumb_dir);
    unlink(g_thumb_db);
    /* Also clean up legacy pre-v565 BMP directory if present. */
    char old_dir[700], old_db[700];
    shelf_path(old_dir, sizeof(old_dir), "/.Firmware/shelf/video_thumbs");
    shelf_path(old_db, sizeof(old_db), "/.Firmware/shelf/video_thumbs.db");
    delete_thumb_dir_path(old_dir);
    unlink(old_db);
}

static void video_regenerate(void)
{
    video_stop_worker();
    video_free_thumbs();
    delete_thumb_files();
    thumb_db_free();
    video_scan();
    thumb_prepare();
    g_next_thumb = 0;
    video_update_status();
}

static void video_row_clicked_cb(lv_event_t * e)
{
    lv_event_stop_bubbling(e);
    int idx = (int) (intptr_t) lv_event_get_user_data(e);
    if (idx < 0 || idx >= g_count) return;
    video_stop_worker();
    shelf_ime_hide();
    lv_refr_now(NULL);
    shelf_video_launch(g_items[idx].path);
}

static void video_bar_clicked_cb(lv_event_t * e)
{
    lv_event_stop_bubbling(e);
    int view = (int) (intptr_t) lv_event_get_user_data(e);
    if (view < 0 || view > 1 || view == g_view) return;
    g_video_page_reverse = view < g_view;
    video_page_snapshot_begin();
    g_view = view;
    video_render();
    video_page_enter();
}

static void video_regen_cb(lv_event_t * e)
{
    lv_event_stop_bubbling(e);
    video_regenerate();
    video_render();
}

static void video_bar_refresh(void)
{
    if (!g_bar) return;
    int selected = g_view == VIDEO_VIEW_SETTINGS ? 1 : 0;
    for (int i = 0; i < 2; i++) {
        if (!g_bar_pills[i]) continue;
        lv_obj_set_style_bg_opa(g_bar_pills[i],
                                i == selected ? LV_OPA_COVER : LV_OPA_TRANSP, 0);
    }
    lv_obj_move_foreground(g_bar);
}

static void video_bar_build(lv_obj_t * parent)
{
    g_bar = v_obj(parent, VIDEO_BAR_X, VIDEO_BAR_Y, VIDEO_BAR_W, VIDEO_BAR_H);
    light_surface(g_bar, LIGHT_SURFACE, 40);
    lv_obj_set_style_shadow_width(g_bar, 16, 0);
    lv_obj_set_style_shadow_color(g_bar, lv_color_hex(LIGHT_INK), 0);
    lv_obj_set_style_shadow_opa(g_bar, 22, 0);
    lv_obj_set_style_shadow_ofs_y(g_bar, 4, 0);
    static const char * const icons[2] = {"video_library", "settings"};
    static const char * const labels[2] = {"视频", "设置"};
    for (int i = 0; i < 2; i++) {
        lv_obj_t * item = v_obj(g_bar, 8 + i * 112, 0, 112, 80);
        lv_obj_add_flag(item, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_clear_flag(item, LV_OBJ_FLAG_GESTURE_BUBBLE);
        lv_obj_add_event_cb(item, video_bar_clicked_cb, LV_EVENT_SHORT_CLICKED,
                            (void *) (intptr_t) i);
        lv_obj_t * pill = v_obj(item, 24, 12, 64, 32);
        lv_obj_clear_flag(pill, LV_OBJ_FLAG_CLICKABLE);
        light_surface(pill, LIGHT_SELECTED, 16);
        lv_obj_set_style_bg_opa(pill, i == 0 ? LV_OPA_COVER : LV_OPA_TRANSP, 0);
        light_icon(pill, icons[i], 20, 4, 24);
        g_bar_pills[i] = pill;
        lv_obj_t * label = lv_label_create(item);
        lv_label_set_text(label, TR(labels[i]));
        lv_obj_clear_flag(label, LV_OBJ_FLAG_CLICKABLE);
        set_font(label, g_font_12);
        lv_obj_set_style_text_color(label, lv_color_hex(LIGHT_INK), 0);
        lv_obj_set_style_text_align(label, LV_TEXT_ALIGN_CENTER, 0);
        lv_obj_set_pos(label, 0, 48);
        lv_obj_set_size(label, 112, 18);
    }
}

static void build_video_view(void)
{
    g_list = v_obj(g_content, 22, 0, VIDEO_CARD_W, SHELF_H);
    lv_obj_set_style_bg_opa(g_list, LV_OPA_TRANSP, 0);
    lv_obj_add_flag(g_list, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_clear_flag(g_list, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_set_scroll_dir(g_list, LV_DIR_VER);
    lv_obj_set_scrollbar_mode(g_list, LV_SCROLLBAR_MODE_OFF);
    lv_obj_set_scroll_blit(g_list, true);

    lv_obj_t * title = light_title(g_list, "视频", 77);
    lv_obj_set_x(title, 6);

    g_progress_card = v_obj(g_list, 0, VIDEO_PROGRESS_Y,
                            VIDEO_CARD_W, VIDEO_PROGRESS_H);
    light_surface(g_progress_card, 0xFAF9FC, 24);
    lv_obj_clear_flag(g_progress_card, LV_OBJ_FLAG_CLICKABLE);
    g_progress_label = lv_label_create(g_progress_card);
    lv_label_set_text(g_progress_label, "");
    set_font(g_progress_label, g_font_14);
    lv_obj_set_style_text_color(g_progress_label, lv_color_hex(LIGHT_INK), 0);
    lv_obj_set_pos(g_progress_label, 24, 23);
    lv_obj_set_size(g_progress_label, VIDEO_CARD_W - 48, 32);

    g_video_rows = v_obj(g_list, 0, VIDEO_LIST_TOP, VIDEO_CARD_W, 1);
    lv_obj_set_style_bg_opa(g_video_rows, LV_OPA_TRANSP, 0);
    lv_obj_clear_flag(g_video_rows, LV_OBJ_FLAG_CLICKABLE);

    for (int i = 0; i < g_count; i++) {
        video_item_t * it = &g_items[i];
        lv_obj_t * card = v_obj(g_video_rows, 0, i * (VIDEO_CARD_H + 12),
                                VIDEO_CARD_W, VIDEO_CARD_H);
        lv_obj_add_flag(card, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_clear_flag(card, LV_OBJ_FLAG_GESTURE_BUBBLE);
        lv_obj_add_event_cb(card, video_row_clicked_cb, LV_EVENT_SHORT_CLICKED,
                            (void *) (intptr_t) i);
        lv_obj_t * box = v_obj(card, 0, 0, VIDEO_PREVIEW_W, VIDEO_PREVIEW_H);
        light_surface(box, LIGHT_SURFACE, 20);
        lv_obj_set_style_clip_corner(box, true, 0);
        lv_obj_clear_flag(box, LV_OBJ_FLAG_CLICKABLE);
        video_bind_item(it, box);
        lv_obj_t * name = lv_label_create(card);
        lv_label_set_text(name, it->name);
        set_font(name, g_font_18 ? g_font_18 : g_font_14);
        lv_label_set_long_mode(name, LV_LABEL_LONG_MODE_DOTS);
        lv_obj_set_style_text_color(name, lv_color_hex(LIGHT_INK), 0);
        lv_obj_set_pos(name, 4, VIDEO_PREVIEW_H + 4);
        lv_obj_set_size(name, VIDEO_CARD_W - 8, 24);
        char sub_txt[64];
        format_video_sub(it, sub_txt, sizeof(sub_txt));
        lv_obj_t * sub = lv_label_create(card);
        lv_label_set_text(sub, sub_txt);
        set_font(sub, g_font_12);
        lv_obj_set_style_text_color(sub, lv_color_hex(LIGHT_MUTED), 0);
        lv_obj_set_pos(sub, 4, VIDEO_PREVIEW_H + 30);
        it->sub_label = sub;
    }
    if (g_count == 0) {
        g_empty = lv_label_create(g_list);
        lv_label_set_text(g_empty,
                          TR("还没有视频\n把 MPEG-1 (.mpg) 文件放到\n存储卡 Videos 文件夹"));
        set_font(g_empty, g_font_18 ? g_font_18 : g_font_14);
        lv_obj_set_style_text_color(g_empty, lv_color_hex(LIGHT_MUTED), 0);
        lv_obj_set_style_text_align(g_empty, LV_TEXT_ALIGN_CENTER, 0);
        lv_obj_set_pos(g_empty, 2, 360);
        lv_obj_set_size(g_empty, 432, 150);
    } else {
        lv_obj_t * spacer = v_obj(g_video_rows, 0,
                                  g_count * (VIDEO_CARD_H + 12) + 4, 1, 120);
        lv_obj_clear_flag(spacer, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_set_height(g_video_rows,
                          g_count * (VIDEO_CARD_H + 12) + 128);
    }
    video_update_status();
}

static void build_settings_view(void)
{
    light_title(g_content, "视频设置", 77);

    lv_obj_t * section = lv_label_create(g_content);
    lv_label_set_text(section, TR("预览"));
    set_font(section, g_font_30);
    lv_obj_set_style_text_color(section, lv_color_hex(LIGHT_INK), 0);
    lv_obj_set_pos(section, 28, 208);

    g_regen_card = v_obj(g_content, 22, 252, 436, 96);
    light_surface(g_regen_card, 0xFAF9FC, 24);
    lv_obj_add_flag(g_regen_card, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(g_regen_card, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_add_event_cb(g_regen_card, video_regen_cb, LV_EVENT_SHORT_CLICKED, NULL);
    lv_obj_t * label = lv_label_create(g_regen_card);
    lv_label_set_text(label, TR("重新生成全部预览"));
    set_font(label, g_font_24 ? g_font_24 : g_font_18);
    lv_obj_set_style_text_color(label, lv_color_hex(LIGHT_INK), 0);
    lv_obj_set_pos(label, 28, 20);
    lv_obj_t * sub = lv_label_create(g_regen_card);
    lv_label_set_text(sub, TR("删除旧预览并重新提取"));
    set_font(sub, g_font_14);
    lv_obj_set_style_text_color(sub, lv_color_hex(LIGHT_MUTED), 0);
    lv_obj_set_pos(sub, 28, 54);

    lv_obj_t * note = lv_label_create(g_content);
    lv_label_set_text(note,
        TR("首次进入视频时会为每个视频生成预览帧，取约 10% 位置的一帧。预览图片保存在隐藏目录中，不会出现在图库里。"));
    set_font(note, g_font_14);
    lv_label_set_long_mode(note, LV_LABEL_LONG_MODE_WRAP);
    lv_obj_set_style_text_color(note, lv_color_hex(LIGHT_MUTED), 0);
    lv_obj_set_pos(note, 28, 376);
    lv_obj_set_size(note, 424, 100);
}

static void video_page_snapshot_clear(void)
{
    if (g_page_snap_img) {
        lv_obj_delete(g_page_snap_img);
        g_page_snap_img = NULL;
    }
    if (g_page_snap_dsc) {
        lv_image_cache_drop(g_page_snap_dsc);
        free(g_page_snap_dsc);
        g_page_snap_dsc = NULL;
    }
    if (g_page_snap_buf) {
        lv_draw_buf_destroy(g_page_snap_buf);
        g_page_snap_buf = NULL;
    }
}

static bool video_page_snapshot_begin(void)
{
    video_page_snapshot_clear();
    if (shelf_ui_transition_style() != SHELF_UI_TRANSITION_HORIZONTAL_SMOOTH ||
        !g_content)
        return false;
    lv_obj_set_x(g_content, 0);
    lv_obj_set_y(g_content, 0);
    lv_obj_set_style_bg_color(g_content, lv_color_hex(LIGHT_BG), 0);
    lv_obj_set_style_bg_opa(g_content, LV_OPA_COVER, 0);
    lv_draw_buf_t * buf = lv_snapshot_take(g_content, LV_COLOR_FORMAT_RGB565);
    lv_obj_set_style_bg_opa(g_content, LV_OPA_TRANSP, 0);
    if (!buf) return false;
    lv_image_dsc_t * dsc = (lv_image_dsc_t *) calloc(1, sizeof(*dsc));
    if (!dsc) {
        lv_draw_buf_destroy(buf);
        return false;
    }
    dsc->header = buf->header;
    dsc->header.flags = 0;
    dsc->data_size = buf->data_size;
    dsc->data = buf->data;
    lv_obj_t * parent = lv_obj_get_parent(g_content);
    lv_obj_t * img = lv_image_create(parent);
    lv_obj_clear_flag(img, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_pos(img, 0, 0);
    lv_obj_set_size(img, buf->header.w, buf->header.h);
    lv_image_set_src(img, dsc);
    g_page_snap_img = img;
    g_page_snap_buf = buf;
    g_page_snap_dsc = dsc;
    return true;
}

static void video_page_x_exec(void * var, int32_t value)
{
    lv_obj_set_x((lv_obj_t *) var, value);
}

static void video_page_y_exec(void * var, int32_t value)
{
    lv_obj_set_y((lv_obj_t *) var, value);
}

static void video_page_done(lv_anim_t * a)
{
    (void) a;
    if (g_content) {
        lv_obj_set_x(g_content, 0);
        lv_obj_set_y(g_content, 0);
    }
    video_page_snapshot_clear();
}

static void video_page_enter(void)
{
    if (!g_content) return;
    lv_anim_delete(g_content, video_page_x_exec);
    lv_anim_delete(g_content, video_page_y_exec);
    lv_obj_set_x(g_content, 0);
    lv_obj_set_y(g_content, 0);
    int style = shelf_ui_transition_style();
    if (style == SHELF_UI_TRANSITION_HORIZONTAL_SMOOTH && g_page_snap_img) {
        int dir = g_video_page_reverse ? -1 : 1;
        lv_obj_set_x(g_content, dir * SHELF_W);
        lv_obj_set_x(g_page_snap_img, 0);
        lv_anim_t old;
        lv_anim_init(&old);
        lv_anim_set_var(&old, g_page_snap_img);
        lv_anim_set_values(&old, 0, -dir * SHELF_W);
        lv_anim_set_time(&old, 340);
        lv_anim_set_path_cb(&old, lv_anim_path_ease_in_out);
        lv_anim_set_exec_cb(&old, video_page_x_exec);
        lv_anim_start(&old);
        lv_anim_t a;
        lv_anim_init(&a);
        lv_anim_set_var(&a, g_content);
        lv_anim_set_values(&a, dir * SHELF_W, 0);
        lv_anim_set_time(&a, 340);
        lv_anim_set_path_cb(&a, lv_anim_path_ease_in_out);
        lv_anim_set_exec_cb(&a, video_page_x_exec);
        lv_anim_set_completed_cb(&a, video_page_done);
        lv_anim_start(&a);
    } else if (style == SHELF_UI_TRANSITION_VERTICAL) {
        lv_obj_set_y(g_content, 64);
        lv_anim_t a;
        lv_anim_init(&a);
        lv_anim_set_var(&a, g_content);
        lv_anim_set_values(&a, 64, 0);
        lv_anim_set_time(&a, 280);
        lv_anim_set_path_cb(&a, lv_anim_path_ease_out);
        lv_anim_set_exec_cb(&a, video_page_y_exec);
        lv_anim_set_completed_cb(&a, video_page_done);
        lv_anim_start(&a);
    } else {
        lv_obj_set_x(g_content, 64);
        lv_anim_t a;
        lv_anim_init(&a);
        lv_anim_set_var(&a, g_content);
        lv_anim_set_values(&a, 64, 0);
        lv_anim_set_time(&a, 280);
        lv_anim_set_path_cb(&a, lv_anim_path_ease_out);
        lv_anim_set_exec_cb(&a, video_page_x_exec);
        lv_anim_set_completed_cb(&a, video_page_done);
        lv_anim_start(&a);
    }
}

static void video_render(void)
{
    video_unbind_ui();
    lv_obj_clean(g_content);
    g_list = NULL;
    g_video_rows = NULL;
    g_progress_card = NULL;
    g_progress_label = NULL;
    g_empty = NULL;
    g_regen_card = NULL;
    g_next_thumb = 0;
    if (g_view == VIDEO_VIEW_HOME) build_video_view();
    else build_settings_view();
    video_bar_refresh();
    lv_obj_update_layout(g_content);
    video_update_status();
}

static void video_timer_cb(lv_timer_t * t)
{
    (void) t;
    video_thumb_poll();
    video_load_step();
    video_update_status();
}

static void app_create(lv_obj_t * parent, const shelf_app_t * app)
{
    (void) app;
    g_parent = parent;
    g_count = 0;
    g_next_thumb = 0;
    g_view = VIDEO_VIEW_HOME;
    g_video_page_reverse = false;
    g_thumb_pid = 0;
    g_thumb_current = -1;
    g_bar = NULL;
    g_timer = NULL;
    g_list = NULL;
    g_video_rows = NULL;
    g_progress_card = NULL;
    g_progress_label = NULL;
    g_empty = NULL;
    g_regen_card = NULL;
    memset(g_bar_pills, 0, sizeof(g_bar_pills));
    memset(g_items, 0, sizeof(g_items));
    ensure_thumb_dirs();
    thumb_db_load();
    video_scan();
    thumb_prepare();

    light_page(parent);
    g_content = v_obj(parent, 0, 0, SHELF_W, SHELF_H);
    lv_obj_clear_flag(g_content, LV_OBJ_FLAG_CLICKABLE);
    video_bar_build(parent);
    video_render();
    g_timer = lv_timer_create(video_timer_cb, 50, NULL);
    video_thumb_poll();
}

static void app_tick(void)
{
}

static void app_destroy(void)
{
    video_stop_worker();
    /* Reclaim the thumbnail helper's tmpfs copy too. */
    unlink("/tmp/shelf-video");
    if (g_timer) {
        lv_timer_delete(g_timer);
        g_timer = NULL;
    }
    video_page_snapshot_clear();
    video_free_thumbs();
    thumb_db_free();
    shelf_ime_hide();
    g_parent = NULL;
    g_content = NULL;
    g_list = NULL;
    g_video_rows = NULL;
    g_progress_card = NULL;
    g_progress_label = NULL;
    g_empty = NULL;
    g_bar = NULL;
    g_regen_card = NULL;
    memset(g_bar_pills, 0, sizeof(g_bar_pills));
    g_count = 0;
}

/* ---------------- Settings -> 应用与服务 cache integration ---------------- */

static bool video_persist_always_on(void)
{
    return true;
}

static void video_persist_get_stats(int * out_count, uint64_t * out_bytes)
{
    int cnt = 0;
    uint64_t bytes = 0;
    char dir[700], db[700];
    shelf_path(dir, sizeof(dir), "/cache/video_thumbs");
    shelf_path(db, sizeof(db), "/cache/video_thumbs.db");
    struct stat st;
    if (stat(db, &st) == 0 && S_ISREG(st.st_mode))
        bytes += (uint64_t) st.st_size;
    DIR * d = opendir(dir);
    if (d) {
        struct dirent * ent;
        while ((ent = readdir(d)) != NULL) {
            if (ent->d_name[0] == '.') continue;
            char full[VIDEO_PATH_MAX];
            if (snprintf(full, sizeof(full), "%s/%s", dir, ent->d_name) >= (int) sizeof(full))
                continue;
            if (stat(full, &st) == 0 && S_ISREG(st.st_mode)) {
                cnt++;
                bytes += (uint64_t) st.st_size;
            }
        }
        closedir(d);
    }
    if (out_count) *out_count = cnt;
    if (out_bytes) *out_bytes = bytes;
}

static void video_persist_clear(void)
{
    bool was_open = g_parent != NULL;
    if (was_open) {
        video_regenerate();
        video_render();
    } else {
        delete_thumb_files();
    }
}

static const shelf_persist_item_t g_video_persist_items[] = {
    {
        .id = "video_thumb_cache",
        .title = "视频预览帧缓存",
        .toggle_title = "启用预览缓存",
        .limit_title = NULL,
        .limit_unit = "个",
        .note = "仅在打开视频时按需提取 320×180 RGB565 预览帧并缓存时长与分辨率，零解码秒显且不占用开机时间。",
        .limit_min = 0,
        .limit_max = 0,
        .limit_step = 0,
        .get_enabled = video_persist_always_on,
        .set_enabled = NULL,
        .get_limit = NULL,
        .set_limit = NULL,
        .get_stats = video_persist_get_stats,
        .clear_cache = video_persist_clear,
    },
};

static const shelf_persist_app_t g_video_persist_app = {
    .app_id = "video",
    .app_name = "视频",
    .icon_fallback = "video_library",
    .items = g_video_persist_items,
    .item_count = (int) (sizeof(g_video_persist_items) / sizeof(g_video_persist_items[0])),
};
SHELF_PERSIST_REGISTER(g_video_persist_app);

static const shelf_app_ops_t g_video_ops = {
    .id = "video",
    .create = app_create,
    .tick = app_tick,
    .destroy = app_destroy,
};
SHELF_APP_REGISTER(g_video_ops);
