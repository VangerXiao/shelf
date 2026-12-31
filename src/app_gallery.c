#define _GNU_SOURCE
#include "shelf_light.h"
#include "shelf_app_api.h"
#include "shelf_gallery.h"
#include "shelf_image.h"
#include "shelf_ui_config.h"
#include "shelf.h"
#include "shelf_icon.h"

#include "misc/cache/instance/lv_image_cache.h"

#include <ctype.h>
#include <dirent.h>
#include <errno.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <unistd.h>

#define GALLERY_MAX_ITEMS 240
#define GALLERY_MAX_DIRS 96
#define GALLERY_MAX_FOLDERS 96
#define GALLERY_PATH_MAX 768
#define GALLERY_NAME_MAX 192
#define GALLERY_VIEW_HOME 0
#define GALLERY_VIEW_LIBRARY 1
#define GALLERY_VIEW_FOLDER 2
#define GALLERY_VIEW_SETTINGS 3

/* Home folder cards: two columns, square artwork, title below. */
#define HOME_COLS 2
#define HOME_CARD_W 210
#define HOME_CARD_H 244
#define HOME_IMG 210
#define HOME_GAP_X 16
#define HOME_GAP_Y 14
#define HOME_X 22
#define HOME_Y 217

/* The all-photos wall: three square columns like the Photos app. */
#define WALL_COLS 3
#define WALL_TILE 160
#define WALL_GAP 0
#define WALL_X 0
#define WALL_Y 180

#define SETTINGS_CARD_X 22
#define SETTINGS_CARD_Y 280
#define SETTINGS_CARD_W 436
#define SETTINGS_CARD_H 77

#define GALLERY_BAR_X 64
#define GALLERY_BAR_Y 676
#define GALLERY_BAR_W 352
#define GALLERY_BAR_H 80

typedef struct {
    char name[GALLERY_NAME_MAX];
    char path[GALLERY_PATH_MAX];
    int64_t mtime;
    shelf_image_info_t info;
    bool probed;
    bool thumb_ok;
    bool thumb_failed;
    uint16_t * thumb;
    int tw;
    int th;
    lv_image_dsc_t dsc;
    lv_obj_t * img;
    lv_obj_t * ph;
    int box_w;
    int box_h;
    int folder;
} gallery_item_t;

typedef struct {
    char name[GALLERY_NAME_MAX];
    char path[GALLERY_PATH_MAX];
    int64_t mtime;
    int count;
    int sample[4];
    int sample_count;
} gallery_folder_t;

typedef struct {
    char dir[GALLERY_PATH_MAX];
    bool has_audio;
    int count;
    char (*bases)[GALLERY_NAME_MAX];
} gallery_audio_cache_t;

static gallery_item_t g_items[GALLERY_MAX_ITEMS];
static int g_count;
static gallery_folder_t g_folders[GALLERY_MAX_FOLDERS];
static int g_folder_count;
static gallery_audio_cache_t g_audio_cache[GALLERY_MAX_FOLDERS];
static int g_audio_cache_count;
static int g_visited_dirs;
static int g_next_thumb;
static int g_wall_indices[GALLERY_MAX_ITEMS];
static int g_wall_count;
static int g_view = GALLERY_VIEW_HOME;
static int g_view_folder = -1;
static int g_scroll_home;
static int g_scroll_library;
static int g_scroll_folder[GALLERY_MAX_FOLDERS];
static char g_root[512];

static lv_obj_t * g_parent;
static lv_obj_t * g_content;
static lv_obj_t * g_title;
static lv_obj_t * g_page_snap_img;
static lv_draw_buf_t * g_page_snap_buf;
static lv_image_dsc_t * g_page_snap_dsc;
static bool gallery_page_reverse;
static lv_obj_t * g_grid;
static lv_obj_t * g_empty;
static lv_obj_t * g_bar;
static lv_obj_t * g_bar_pills[3];
static lv_obj_t * g_settings_switch;
static lv_obj_t * g_settings_knob;
static lv_obj_t * g_settings_switch2;
static lv_obj_t * g_settings_knob2;
static lv_timer_t * g_timer;
typedef struct {
    gallery_item_t items[GALLERY_MAX_ITEMS];
    int count;
    gallery_folder_t folders[GALLERY_MAX_FOLDERS];
    int folder_count;
    gallery_audio_cache_t audio_cache[GALLERY_MAX_FOLDERS];
    int audio_cache_count;
    int visited_dirs;
    char root[512];
    bool exclude_album_covers;
    bool show_unparseable;
    int cancel;
    int done;
    int abandoned;
} gallery_scan_job_t;

static pthread_mutex_t g_scan_mu = PTHREAD_MUTEX_INITIALIZER;
static gallery_scan_job_t * g_scan_job;
static bool g_scan_ready;

/* Persistent background thumbnail decoder (zero LVGL calls in worker). */
static pthread_mutex_t g_thumb_mu = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t g_thumb_cv = PTHREAD_COND_INITIALIZER;
static bool g_thumb_worker_started;
static uint32_t g_thumb_epoch = 1;
static bool g_thumb_req_pending;
static bool g_thumb_busy;
static int g_thumb_req_idx;
static uint32_t g_thumb_req_epoch;
static char g_thumb_req_path[GALLERY_PATH_MAX];
static int g_thumb_req_w;
static int g_thumb_req_h;
static bool g_thumb_res_ready;
static int g_thumb_res_idx;
static uint32_t g_thumb_res_epoch;
static bool g_thumb_res_ok;
static shelf_image_info_t g_thumb_res_info;
static uint16_t * g_thumb_res_px;
static int g_thumb_res_w;
static int g_thumb_res_h;

static uint32_t g_gallery_scroll_ms;
static int g_gallery_last_scroll_y;
static int g_gallery_scroll_dir = 1;

static bool g_exclude_album_covers = true;
static bool g_show_unparseable;
static bool g_config_loaded;

static struct {
    lv_obj_t * obj;
    lv_obj_t * backdrop;
    int sx, sy, sw, sh;
    int ex, ey, ew, eh;
} g_zoom;
static bool g_zoom_active;

static void gallery_render_view(void);
static void gallery_bar_slide(bool show, bool animate);

static lv_obj_t * g_obj(lv_obj_t * parent, int x, int y, int w, int h)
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

static void gallery_config_load(void)
{
    if (g_config_loaded) return;
    g_config_loaded = true;
    char path[640];
    shelf_path(path, sizeof(path), "/gallery.cfg");
    FILE * f = fopen(path, "r");
    if (!f) return;
    char line[128];
    while (fgets(line, sizeof(line), f)) {
        char * nl = strpbrk(line, "\r\n");
        if (nl) *nl = '\0';
        if (strncmp(line, "exclude_album_covers=", 21) == 0)
            g_exclude_album_covers = atoi(line + 21) != 0;
        else if (strncmp(line, "show_unparseable=", 17) == 0)
            g_show_unparseable = atoi(line + 17) != 0;
    }
    fclose(f);
}

static void gallery_config_save(void)
{
    char path[640], tmp[650];
    shelf_path(path, sizeof(path), "/gallery.cfg");
    snprintf(tmp, sizeof(tmp), "%s.tmp", path);
    FILE * f = fopen(tmp, "w");
    if (!f) {
        shelf_log("gallery: cannot write %s: %s", path, strerror(errno));
        return;
    }
    fprintf(f, "# shelf gallery\n");
    fprintf(f, "exclude_album_covers=%d\n", g_exclude_album_covers ? 1 : 0);
    fprintf(f, "show_unparseable=%d\n", g_show_unparseable ? 1 : 0);
    if (fflush(f) != 0) {
        fclose(f);
        unlink(tmp);
        return;
    }
    int fd = fileno(f);
    if (fd >= 0) fsync(fd);
    fclose(f);
    if (rename(tmp, path) != 0) unlink(tmp);
}

static bool skip_dir_name(const char * name)
{
    if (!name || name[0] == '.') return true;
    static const char * const skip[] = {
        "apps", "assets", "data", "Videos", "videos",
        "video_thumbs", "System Volume Information", "$RECYCLE.BIN",
        "Android", "LOST.DIR",
    };
    for (size_t i = 0; i < sizeof(skip) / sizeof(skip[0]); i++)
        if (strcasecmp(name, skip[i]) == 0) return true;
    return false;
}

static void dir_of_path(const char * path, char * out, size_t cap)
{
    const char * slash = strrchr(path, '/');
    if (!slash) {
        snprintf(out, cap, ".");
        return;
    }
    size_t n = (size_t) (slash - path);
    if (n >= cap) n = cap - 1;
    memcpy(out, path, n);
    out[n] = '\0';
}

static const char * base_of_path(const char * path)
{
    const char * slash = strrchr(path, '/');
    return slash ? slash + 1 : path;
}

static bool is_audio_ext(const char * name)
{
    const char * dot = strrchr(name, '.');
    if (!dot) return false;
    return strcasecmp(dot, ".mp3") == 0 || strcasecmp(dot, ".flac") == 0 ||
           strcasecmp(dot, ".wav") == 0 || strcasecmp(dot, ".ogg") == 0 ||
           strcasecmp(dot, ".oga") == 0 || strcasecmp(dot, ".aac") == 0 ||
           strcasecmp(dot, ".m4a") == 0 || strcasecmp(dot, ".opus") == 0 ||
           strcasecmp(dot, ".aif") == 0 || strcasecmp(dot, ".aiff") == 0;
}

static bool is_cover_name(const char * name)
{
    static const char * const names[] = {
        "cover.jpg", "cover.jpeg", "cover.png",
        "folder.jpg", "folder.jpeg", "folder.png",
        "album.jpg", "album.png", "front.jpg", "front.png",
    };
    for (size_t i = 0; i < sizeof(names) / sizeof(names[0]); i++)
        if (strcasecmp(name, names[i]) == 0) return true;
    return false;
}

static void job_audio_cache_reset(gallery_scan_job_t * job)
{
    if (!job) return;
    for (int i = 0; i < job->audio_cache_count; i++) {
        free(job->audio_cache[i].bases);
        memset(&job->audio_cache[i], 0, sizeof(job->audio_cache[i]));
    }
    job->audio_cache_count = 0;
}

static void audio_cache_reset(void)
{
    for (int i = 0; i < g_audio_cache_count; i++) {
        free(g_audio_cache[i].bases);
        memset(&g_audio_cache[i], 0, sizeof(g_audio_cache[i]));
    }
    g_audio_cache_count = 0;
}

static gallery_audio_cache_t * job_audio_cache_for(gallery_scan_job_t * job, const char * dir)
{
    if (!job || !dir || !dir[0]) return NULL;
    for (int i = 0; i < job->audio_cache_count; i++)
        if (strcmp(job->audio_cache[i].dir, dir) == 0) return &job->audio_cache[i];
    if (job->audio_cache_count >= GALLERY_MAX_FOLDERS) return NULL;
    gallery_audio_cache_t * c = &job->audio_cache[job->audio_cache_count++];
    memset(c, 0, sizeof(*c));
    snprintf(c->dir, sizeof(c->dir), "%s", dir);
    DIR * d = opendir(dir);
    if (!d) return c;
    struct dirent * ent;
    while ((ent = readdir(d)) != NULL && !__atomic_load_n(&job->cancel, __ATOMIC_ACQUIRE)) {
        if (ent->d_name[0] == '.' || !is_audio_ext(ent->d_name)) continue;
        c->has_audio = true;
        char (*grown)[GALLERY_NAME_MAX] = realloc(
            c->bases, (size_t) (c->count + 1) * sizeof(*grown));
        if (!grown) break;
        c->bases = grown;
        char * name = c->bases[c->count++];
        snprintf(name, GALLERY_NAME_MAX, "%s", ent->d_name);
        char * dot = strrchr(name, '.');
        if (dot) *dot = '\0';
    }
    closedir(d);
    return c;
}

static bool job_is_album_cover(gallery_scan_job_t * job, const char * path)
{
    if (!job->exclude_album_covers) return false;
    const char * name = base_of_path(path);
    char dir[GALLERY_PATH_MAX];
    dir_of_path(path, dir, sizeof(dir));
    gallery_audio_cache_t * c = job_audio_cache_for(job, dir);
    if (!c) return false;
    if (is_cover_name(name) && c->has_audio) return true;
    char base[GALLERY_NAME_MAX];
    snprintf(base, sizeof(base), "%s", name);
    char * dot = strrchr(base, '.');
    if (dot) *dot = '\0';
    for (int i = 0; i < c->count; i++)
        if (strcasecmp(base, c->bases[i]) == 0) return true;
    return false;
}

static void job_add_image(gallery_scan_job_t * job, const char * path,
                          const char * name, const struct stat * st)
{
    if (job->count >= GALLERY_MAX_ITEMS) return;
    if (job_is_album_cover(job, path)) return;
    if (!job->show_unparseable) {
        shelf_image_info_t info;
        if (!shelf_image_probe(path, &info) || !info.supported) return;
    }
    gallery_item_t * it = &job->items[job->count];
    memset(it, 0, sizeof(*it));
    if (snprintf(it->name, sizeof(it->name), "%s", name) >= (int) sizeof(it->name)) return;
    if (snprintf(it->path, sizeof(it->path), "%s", path) >= (int) sizeof(it->path)) return;
    it->mtime = (int64_t) st->st_mtime;
    it->folder = -1;
    job->count++;
}

static void job_scan_dir(gallery_scan_job_t * job, const char * dir, int depth)
{
    if (job->count >= GALLERY_MAX_ITEMS || job->visited_dirs >= GALLERY_MAX_DIRS) return;
    if (__atomic_load_n(&job->cancel, __ATOMIC_ACQUIRE)) return;
    DIR * d = opendir(dir);
    if (!d) return;
    job->visited_dirs++;
    struct dirent * ent;
    while ((ent = readdir(d)) != NULL && job->count < GALLERY_MAX_ITEMS &&
           !__atomic_load_n(&job->cancel, __ATOMIC_ACQUIRE)) {
        if (ent->d_name[0] == '.') continue;
        char full[GALLERY_PATH_MAX];
        if (snprintf(full, sizeof(full), "%s/%s", dir, ent->d_name) >= (int) sizeof(full))
            continue;
        struct stat st;
        if (stat(full, &st) != 0) continue;
        if (S_ISDIR(st.st_mode)) {
            if (depth < 3 && !skip_dir_name(ent->d_name))
                job_scan_dir(job, full, depth + 1);
        } else if (S_ISREG(st.st_mode) && shelf_image_ext_supported(ent->d_name)) {
            job_add_image(job, full, ent->d_name, &st);
        }
    }
    closedir(d);
}

static int item_cmp(const void * a, const void * b)
{
    const gallery_item_t * x = (const gallery_item_t *) a;
    const gallery_item_t * y = (const gallery_item_t *) b;
    if (x->mtime != y->mtime) return x->mtime > y->mtime ? -1 : 1;
    return strcasecmp(x->path, y->path);
}

static int job_find_or_add_folder(gallery_scan_job_t * job, const char * dir)
{
    for (int i = 0; i < job->folder_count; i++)
        if (strcmp(job->folders[i].path, dir) == 0) return i;
    if (job->folder_count >= GALLERY_MAX_FOLDERS) return -1;
    int idx = job->folder_count++;
    gallery_folder_t * f = &job->folders[idx];
    memset(f, 0, sizeof(*f));
    if (snprintf(f->path, sizeof(f->path), "%s", dir) >= (int) sizeof(f->path))
        return -1;
    if (strcmp(dir, job->root) == 0)
        snprintf(f->name, sizeof(f->name), "存储卡");
    else
        snprintf(f->name, sizeof(f->name), "%s", base_of_path(dir));
    return idx;
}

static void job_build_folders(gallery_scan_job_t * job)
{
    job->folder_count = 0;
    for (int i = 0; i < job->count && !__atomic_load_n(&job->cancel, __ATOMIC_ACQUIRE); i++) {
        gallery_item_t * it = &job->items[i];
        char dir[GALLERY_PATH_MAX];
        dir_of_path(it->path, dir, sizeof(dir));
        int folder = job_find_or_add_folder(job, dir);
        it->folder = folder;
        if (folder < 0) continue;
        gallery_folder_t * f = &job->folders[folder];
        f->count++;
        if (i > 0 && it->mtime > f->mtime) f->mtime = it->mtime;
        else if (i == 0) f->mtime = it->mtime;
        if (f->sample_count < 4) f->sample[f->sample_count++] = i;
    }
}

static void job_run_scan(gallery_scan_job_t * job)
{
    job->count = 0;
    job->visited_dirs = 0;
    job->folder_count = 0;
    job_audio_cache_reset(job);
    if (access("/card", F_OK) == 0) {
        snprintf(job->root, sizeof(job->root), "/card");
    } else {
        const char * env = getenv("SHELF_ROOT");
        snprintf(job->root, sizeof(job->root), "%s", (env && env[0]) ? env : "/");
    }
    job_scan_dir(job, job->root, 0);
    if (!__atomic_load_n(&job->cancel, __ATOMIC_ACQUIRE)) {
        if (job->count > 1)
            qsort(job->items, (size_t) job->count, sizeof(job->items[0]), item_cmp);
        job_build_folders(job);
    }
    job_audio_cache_reset(job);
}

static void * gallery_scan_thread(void * arg)
{
    gallery_scan_job_t * job = (gallery_scan_job_t *) arg;
    job_run_scan(job);
    pthread_mutex_lock(&g_scan_mu);
    job->done = 1;
    bool abandon = job->abandoned != 0;
    pthread_mutex_unlock(&g_scan_mu);
    if (abandon) {
        free(job);
        return NULL;
    }
    return NULL;
}

static void gallery_scan_stop(void)
{
    gallery_scan_job_t * to_free = NULL;
    pthread_mutex_lock(&g_scan_mu);
    if (g_scan_job) {
        __atomic_store_n(&g_scan_job->cancel, 1, __ATOMIC_RELEASE);
        g_scan_job->abandoned = 1;
        if (g_scan_job->done) to_free = g_scan_job;
        g_scan_job = NULL;
    }
    pthread_mutex_unlock(&g_scan_mu);
    free(to_free);
}

static void gallery_scan_start(void)
{
    gallery_scan_stop();
    g_scan_ready = false;
    gallery_scan_job_t * job = (gallery_scan_job_t *) calloc(1, sizeof(*job));
    if (!job) {
        g_scan_ready = true;
        gallery_render_view();
        return;
    }
    job->exclude_album_covers = g_exclude_album_covers;
    job->show_unparseable = g_show_unparseable;
    pthread_mutex_lock(&g_scan_mu);
    g_scan_job = job;
    pthread_mutex_unlock(&g_scan_mu);

    pthread_attr_t attr;
    pthread_attr_init(&attr);
    pthread_attr_setdetachstate(&attr, PTHREAD_CREATE_DETACHED);
    pthread_t tid;
    if (pthread_create(&tid, &attr, gallery_scan_thread, job) != 0) {
        pthread_attr_destroy(&attr);
        job_run_scan(job);
        memcpy(g_items, job->items, sizeof(g_items));
        g_count = job->count;
        memcpy(g_folders, job->folders, sizeof(g_folders));
        g_folder_count = job->folder_count;
        snprintf(g_root, sizeof(g_root), "%s", job->root);
        pthread_mutex_lock(&g_scan_mu);
        if (g_scan_job == job) g_scan_job = NULL;
        pthread_mutex_unlock(&g_scan_mu);
        free(job);
        g_scan_ready = true;
        shelf_log("gallery: scanned %d images, %d folders under %s",
                  g_count, g_folder_count, g_root);
        gallery_render_view();
        return;
    }
    pthread_attr_destroy(&attr);
}

static bool gallery_scan_poll(void)
{
    gallery_scan_job_t * ready = NULL;
    pthread_mutex_lock(&g_scan_mu);
    if (g_scan_job && g_scan_job->done) {
        ready = g_scan_job;
        g_scan_job = NULL;
    }
    pthread_mutex_unlock(&g_scan_mu);
    if (!ready) return false;
    memcpy(g_items, ready->items, sizeof(g_items));
    g_count = ready->count;
    memcpy(g_folders, ready->folders, sizeof(g_folders));
    g_folder_count = ready->folder_count;
    g_visited_dirs = ready->visited_dirs;
    snprintf(g_root, sizeof(g_root), "%s", ready->root);
    free(ready);
    g_scan_ready = true;
    shelf_log("gallery: scanned %d images, %d folders under %s",
              g_count, g_folder_count, g_root);
    return true;
}

static void gallery_thumb_invalidate(void)
{
    uint16_t * drop = NULL;
    pthread_mutex_lock(&g_thumb_mu);
    g_thumb_epoch++;
    g_thumb_req_pending = false;
    if (g_thumb_res_ready) {
        drop = g_thumb_res_px;
        g_thumb_res_px = NULL;
        g_thumb_res_ready = false;
    }
    pthread_mutex_unlock(&g_thumb_mu);
    free(drop);
}

static void * gallery_thumb_worker(void * arg)
{
    (void) arg;
    for (;;) {
        char path[GALLERY_PATH_MAX];
        int req_idx = -1, req_w = 0, req_h = 0;
        uint32_t req_epoch = 0;

        pthread_mutex_lock(&g_thumb_mu);
        while (!g_thumb_req_pending)
            pthread_cond_wait(&g_thumb_cv, &g_thumb_mu);
        g_thumb_req_pending = false;
        g_thumb_busy = true;
        req_idx = g_thumb_req_idx;
        req_epoch = g_thumb_req_epoch;
        req_w = g_thumb_req_w;
        req_h = g_thumb_req_h;
        snprintf(path, sizeof(path), "%s", g_thumb_req_path);
        pthread_mutex_unlock(&g_thumb_mu);

        shelf_image_info_t info;
        memset(&info, 0, sizeof(info));
        uint16_t * px = NULL;
        int w = 0, h = 0;
        bool ok = false;
        if (req_w > 0 && req_h > 0 &&
            shelf_image_probe(path, &info) && info.supported) {
            ok = shelf_image_decode_fit(path, req_w, req_h, &px, &w, &h) && px != NULL;
            if (!ok) {
                free(px);
                px = NULL;
            }
        }

        pthread_mutex_lock(&g_thumb_mu);
        g_thumb_busy = false;
        if (req_epoch != g_thumb_epoch) {
            free(px);
        } else {
            free(g_thumb_res_px);
            g_thumb_res_px = px;
            g_thumb_res_w = w;
            g_thumb_res_h = h;
            g_thumb_res_idx = req_idx;
            g_thumb_res_epoch = req_epoch;
            g_thumb_res_ok = ok;
            g_thumb_res_info = info;
            g_thumb_res_ready = true;
        }
        pthread_mutex_unlock(&g_thumb_mu);
    }
    return NULL;
}

static void gallery_thumb_ensure_worker(void)
{
    pthread_mutex_lock(&g_thumb_mu);
    if (!g_thumb_worker_started) {
        pthread_attr_t attr;
        pthread_attr_init(&attr);
        pthread_attr_setdetachstate(&attr, PTHREAD_CREATE_DETACHED);
        pthread_t tid;
        if (pthread_create(&tid, &attr, gallery_thumb_worker, NULL) == 0)
            g_thumb_worker_started = true;
        pthread_attr_destroy(&attr);
    }
    pthread_mutex_unlock(&g_thumb_mu);
}

static void free_thumbs(void)
{
    gallery_thumb_invalidate();
    for (int i = 0; i < g_count; i++) {
        gallery_item_t * it = &g_items[i];
        if (it->img) lv_image_set_src(it->img, NULL);
        if (it->thumb) {
            lv_image_cache_drop(&it->dsc);
            free(it->thumb);
            it->thumb = NULL;
        }
        it->img = NULL;
        it->ph = NULL;
        it->thumb_ok = false;
        it->thumb_failed = false;
        it->probed = false;
        it->box_w = 0;
        it->box_h = 0;
        memset(&it->dsc, 0, sizeof(it->dsc));
    }
}

static void gallery_unbind_ui(void)
{
    gallery_thumb_invalidate();
    for (int i = 0; i < g_count; i++) {
        gallery_item_t * it = &g_items[i];
        if (it->img) {
            lv_image_set_src(it->img, NULL);
            it->img = NULL;
        }
        it->ph = NULL;
    }
}

static void gallery_bind_item(gallery_item_t * it, lv_obj_t * parent,
                              int x, int y, int w, int h)
{
    it->box_w = w;
    it->box_h = h;
    it->img = lv_image_create(parent);
    lv_obj_clear_flag(it->img, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_pos(it->img, x, y);
    lv_obj_set_size(it->img, w, h);
    lv_image_set_inner_align(it->img, LV_IMAGE_ALIGN_COVER);
    lv_obj_add_flag(it->img, LV_OBJ_FLAG_HIDDEN);
    it->ph = shelf_icon_create(parent, "image", 0, 0, 30);
    lv_obj_clear_flag(it->ph, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_opa(it->ph, 150, 0);
    lv_obj_center(it->ph);
    if (it->thumb_ok && it->thumb) {
        lv_image_set_src(it->img, &it->dsc);
        lv_image_set_inner_align(it->img, LV_IMAGE_ALIGN_COVER);
        lv_obj_set_pos(it->img, 0, 0);
        lv_obj_set_size(it->img, w, h);
        lv_obj_remove_flag(it->img, LV_OBJ_FLAG_HIDDEN);
        if (it->ph) lv_obj_add_flag(it->ph, LV_OBJ_FLAG_HIDDEN);
    } else if (it->thumb_failed) {
        shelf_icon_set(it->ph, "broken_image");
        lv_obj_set_style_image_recolor(it->ph, lv_color_hex(0xB07777), 0);
        lv_obj_set_style_image_recolor_opa(it->ph, LV_OPA_COVER, 0);
    }
}

static void gallery_collect_thumb(void)
{
    bool have = false, ok = false;
    int idx = -1, w = 0, h = 0;
    uint32_t epoch = 0;
    uint16_t * px = NULL;
    shelf_image_info_t info;
    memset(&info, 0, sizeof(info));

    pthread_mutex_lock(&g_thumb_mu);
    if (g_thumb_res_ready) {
        have = true;
        ok = g_thumb_res_ok;
        idx = g_thumb_res_idx;
        epoch = g_thumb_res_epoch;
        w = g_thumb_res_w;
        h = g_thumb_res_h;
        px = g_thumb_res_px;
        info = g_thumb_res_info;
        g_thumb_res_px = NULL;
        g_thumb_res_ready = false;
    }
    uint32_t cur_epoch = g_thumb_epoch;
    pthread_mutex_unlock(&g_thumb_mu);

    if (!have) return;
    if (epoch != cur_epoch || idx < 0 || idx >= g_count || !g_items[idx].img) {
        free(px);
        return;
    }
    gallery_item_t * it = &g_items[idx];
    it->info = info;
    it->probed = true;
    if (!ok || !px || w <= 0 || h <= 0) {
        free(px);
        it->thumb_failed = true;
        if (it->ph) {
            shelf_icon_set(it->ph, "broken_image");
            lv_obj_set_style_image_recolor(it->ph, lv_color_hex(0xB07777), 0);
            lv_obj_set_style_image_recolor_opa(it->ph, LV_OPA_COVER, 0);
        }
        return;
    }
    free(it->thumb);
    it->thumb = px;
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
    lv_image_set_inner_align(it->img, LV_IMAGE_ALIGN_COVER);
    lv_obj_set_pos(it->img, 0, 0);
    lv_obj_set_size(it->img, it->box_w, it->box_h);
    lv_obj_remove_flag(it->img, LV_OBJ_FLAG_HIDDEN);
    if (it->ph) lv_obj_add_flag(it->ph, LV_OBJ_FLAG_HIDDEN);
}

static int gallery_pick_next_thumb(void)
{
    int mode = shelf_ui_cover_prefetch_mode();
    int rows = shelf_ui_cover_prefetch_rows();
    int look_px = rows * (g_view == GALLERY_VIEW_HOME ? (HOME_CARD_H + HOME_GAP_Y) : WALL_TILE);
    int vis_idx = -1;
    int ahead_idx = -1;
    int best_ahead_dist = 0x7fffffff;

    for (int i = 0; i < g_count; i++) {
        gallery_item_t * it = &g_items[i];
        if (!it->img || it->probed || it->thumb_ok || it->thumb_failed) continue;
        lv_area_t area;
        lv_obj_get_coords(it->img, &area);
        bool visible = !(area.x2 < 0 || area.y2 < 0 || area.x1 >= SHELF_W || area.y1 >= SHELF_H);
        if (visible) {
            if (vis_idx < 0) vis_idx = i;
            if (mode != SHELF_COVER_PREFETCH_LOOKAHEAD_FIRST) return i;
            continue;
        }
        if (mode == SHELF_COVER_PREFETCH_OFF || look_px <= 0) continue;
        int dist = -1;
        if (g_gallery_scroll_dir >= 0 && area.y1 >= SHELF_H && area.y1 < SHELF_H + look_px)
            dist = area.y1 - SHELF_H;
        else if (g_gallery_scroll_dir < 0 && area.y2 <= 0 && area.y2 > -look_px)
            dist = -area.y2;
        if (dist >= 0 && dist < best_ahead_dist) {
            best_ahead_dist = dist;
            ahead_idx = i;
        }
    }
    if (mode == SHELF_COVER_PREFETCH_LOOKAHEAD_FIRST)
        return ahead_idx >= 0 ? ahead_idx : vis_idx;
    return vis_idx >= 0 ? vis_idx : ahead_idx;
}

static void gallery_step(void)
{
    if (shelf_ui_is_closing()) return;
    if (g_count <= 0) return;

    gallery_collect_thumb();

    uint32_t lazy_ms = (uint32_t) shelf_ui_cover_lazy_ms();
    if (g_gallery_scroll_ms && lv_tick_get() - g_gallery_scroll_ms < lazy_ms)
        return;

    pthread_mutex_lock(&g_thumb_mu);
    bool busy = g_thumb_busy || g_thumb_req_pending;
    pthread_mutex_unlock(&g_thumb_mu);
    if (busy) return;

    int idx = gallery_pick_next_thumb();
    if (idx < 0) return;

    gallery_item_t * it = &g_items[idx];
    if (!it->img || it->box_w <= 0 || it->box_h <= 0) return;
    gallery_thumb_ensure_worker();

    pthread_mutex_lock(&g_thumb_mu);
    if (!g_thumb_busy && !g_thumb_req_pending && g_thumb_worker_started) {
        g_thumb_req_idx = idx;
        g_thumb_req_epoch = g_thumb_epoch;
        g_thumb_req_w = it->box_w;
        g_thumb_req_h = it->box_h;
        snprintf(g_thumb_req_path, sizeof(g_thumb_req_path), "%s", it->path);
        g_thumb_req_pending = true;
        pthread_cond_signal(&g_thumb_cv);
    }
    pthread_mutex_unlock(&g_thumb_mu);
}

static void gallery_timer_cb(lv_timer_t * t)
{
    (void) t;
    /* Highest priority: immediately yield CPU to the app-close zoom animation. */
    if (shelf_ui_is_closing()) return;
    if (gallery_scan_poll()) gallery_render_view();
    if (!g_scan_ready) return;
    if (shelf_gallery_viewer_is_open()) return;
    gallery_step();
}

static void gallery_zoom_exec(void * var, int32_t v)
{
    (void) var;
    if (!g_zoom.obj) return;
    int x = g_zoom.sx + (g_zoom.ex - g_zoom.sx) * v / 1000;
    int y = g_zoom.sy + (g_zoom.ey - g_zoom.sy) * v / 1000;
    int w = g_zoom.sw + (g_zoom.ew - g_zoom.sw) * v / 1000;
    int h = g_zoom.sh + (g_zoom.eh - g_zoom.sh) * v / 1000;
    lv_obj_set_pos(g_zoom.obj, x, y);
    lv_obj_set_size(g_zoom.obj, w, h);
}

static void gallery_zoom_done(lv_anim_t * a)
{
    (void) a;
    if (g_zoom.obj) lv_obj_delete(g_zoom.obj);
    if (g_zoom.backdrop) lv_obj_delete(g_zoom.backdrop);
    memset(&g_zoom, 0, sizeof(g_zoom));
    g_zoom_active = false;
}

static void gallery_zoom_cancel(void)
{
    if (!g_zoom_active) return;
    lv_anim_delete(&g_zoom, gallery_zoom_exec);
    if (g_zoom.obj) lv_obj_delete(g_zoom.obj);
    if (g_zoom.backdrop) lv_obj_delete(g_zoom.backdrop);
    memset(&g_zoom, 0, sizeof(g_zoom));
    g_zoom_active = false;
}

static void gallery_zoom_start(gallery_item_t * it)
{
    if (!it || !it->img || !it->thumb_ok || it->tw <= 0 || it->th <= 0) return;
    lv_area_t area;
    lv_obj_get_coords(it->img, &area);
    int sw = lv_area_get_width(&area);
    int sh = lv_area_get_height(&area);
    if (sw <= 0 || sh <= 0) return;
    int ew, eh;
    if ((int64_t) it->tw * SHELF_H >= (int64_t) it->th * SHELF_W) {
        ew = SHELF_W;
        eh = (int) ((int64_t) it->th * SHELF_W / it->tw);
    } else {
        eh = SHELF_H;
        ew = (int) ((int64_t) it->tw * SHELF_H / it->th);
    }
    if (ew < 1) ew = 1;
    if (eh < 1) eh = 1;
    gallery_zoom_cancel();
    lv_obj_t * backdrop = g_obj(lv_layer_top(), 0, 0, SHELF_W, SHELF_H);
    lv_obj_clear_flag(backdrop, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_bg_color(backdrop, lv_color_hex(0x000000), 0);
    lv_obj_set_style_bg_opa(backdrop, LV_OPA_COVER, 0);
    lv_obj_t * img = lv_image_create(lv_layer_top());
    lv_obj_clear_flag(img, LV_OBJ_FLAG_CLICKABLE);
    lv_image_set_inner_align(img, LV_IMAGE_ALIGN_COVER);
    lv_image_set_src(img, &it->dsc);
    lv_obj_set_pos(img, area.x1, area.y1);
    lv_obj_set_size(img, sw, sh);
    g_zoom.obj = img;
    g_zoom.backdrop = backdrop;
    g_zoom.sx = area.x1;
    g_zoom.sy = area.y1;
    g_zoom.sw = sw;
    g_zoom.sh = sh;
    g_zoom.ex = (SHELF_W - ew) / 2;
    g_zoom.ey = (SHELF_H - eh) / 2;
    g_zoom.ew = ew;
    g_zoom.eh = eh;
    g_zoom_active = true;
    lv_anim_t a;
    lv_anim_init(&a);
    lv_anim_set_var(&a, &g_zoom);
    lv_anim_set_values(&a, 0, 1000);
    lv_anim_set_time(&a, 240);
    lv_anim_set_path_cb(&a, lv_anim_path_ease_out);
    lv_anim_set_exec_cb(&a, gallery_zoom_exec);
    lv_anim_set_completed_cb(&a, gallery_zoom_done);
    lv_anim_start(&a);
}

static bool gallery_return_rect(int index, int * x, int * y,
                                int * width, int * height, void * user)
{
    (void) user;
    if (index < 0 || index >= g_wall_count) return false;
    int item_index = g_wall_indices[index];
    if (item_index < 0 || item_index >= g_count) return false;
    gallery_item_t * it = &g_items[item_index];
    if (!it->img) return false;
    if (g_grid) {
        lv_obj_scroll_to_view(it->img, LV_ANIM_OFF);
        lv_obj_update_layout(g_grid);
    }
    lv_area_t area;
    lv_obj_get_coords(it->img, &area);
    int aw = lv_area_get_width(&area);
    int ah = lv_area_get_height(&area);
    if (aw <= 0 || ah <= 0) return false;
    *x = area.x1;
    *y = area.y1;
    *width = aw;
    *height = ah;
    return true;
}

static bool gallery_thumb_cb(int index, const uint16_t ** pixels,
                             int * w, int * h, void * user)
{
    (void) user;
    if (index < 0 || index >= g_wall_count) return false;
    int item_index = g_wall_indices[index];
    if (item_index < 0 || item_index >= g_count) return false;
    gallery_item_t * it = &g_items[item_index];
    if (!it->thumb_ok || !it->thumb || it->tw <= 0 || it->th <= 0)
        return false;
    *pixels = it->thumb;
    *w = it->tw;
    *h = it->th;
    return true;
}

static void gallery_open_item(int display_index)
{
    if (display_index < 0 || display_index >= g_wall_count) return;
    const char * paths[GALLERY_MAX_ITEMS];
    int n = 0;
    for (int i = 0; i < g_wall_count && n < GALLERY_MAX_ITEMS; i++) {
        int idx = g_wall_indices[i];
        if (idx < 0 || idx >= g_count) continue;
        paths[n++] = g_items[idx].path;
    }
    if (n <= 0) return;
    int index = display_index < n ? display_index : n - 1;
    gallery_item_t * it = &g_items[g_wall_indices[index]];
    if (!it->img) {
        shelf_gallery_open_viewer(paths, n, index);
        return;
    }
    shelf_gallery_set_return_rect_cb(gallery_return_rect, NULL);
    shelf_gallery_set_thumb_cb(gallery_thumb_cb, NULL);
    lv_area_t area;
    lv_obj_get_coords(it->img, &area);
    int aw = lv_area_get_width(&area);
    int ah = lv_area_get_height(&area);
    if (aw > 0 && ah > 0)
        shelf_gallery_open_viewer_zoom(paths, n, index,
                                       area.x1, area.y1, aw, ah);
    else
        shelf_gallery_open_viewer(paths, n, index);
    gallery_zoom_start(it);
}

static void tile_clicked_cb(lv_event_t * e)
{
    lv_event_stop_bubbling(e);
    int idx = (int) (intptr_t) lv_event_get_user_data(e);
    gallery_open_item(idx);
}

static void gallery_bar_slide_exec(void * var, int32_t value)
{
    lv_obj_set_y((lv_obj_t *) var, value);
}

static void gallery_bar_hide_done(lv_anim_t * a)
{
    (void) a;
    if (g_bar) lv_obj_add_flag(g_bar, LV_OBJ_FLAG_HIDDEN);
}

static void gallery_bar_slide(bool show, bool animate)
{
    if (!g_bar) return;
    lv_anim_delete(g_bar, gallery_bar_slide_exec);
    if (show) {
        bool was_hidden = lv_obj_has_flag(g_bar, LV_OBJ_FLAG_HIDDEN);
        lv_obj_remove_flag(g_bar, LV_OBJ_FLAG_HIDDEN);
        lv_obj_move_foreground(g_bar);
        if (!animate) {
            lv_obj_set_y(g_bar, GALLERY_BAR_Y);
            return;
        }
        if (was_hidden) lv_obj_set_y(g_bar, SHELF_H);
        lv_anim_t a;
        lv_anim_init(&a);
        lv_anim_set_var(&a, g_bar);
        lv_anim_set_values(&a, (int32_t) lv_obj_get_y(g_bar), GALLERY_BAR_Y);
        lv_anim_set_time(&a, 280);
        lv_anim_set_path_cb(&a, lv_anim_path_ease_out);
        lv_anim_set_exec_cb(&a, gallery_bar_slide_exec);
        lv_anim_start(&a);
    } else {
        if (lv_obj_has_flag(g_bar, LV_OBJ_FLAG_HIDDEN)) return;
        if (!animate) {
            lv_obj_set_y(g_bar, SHELF_H);
            lv_obj_add_flag(g_bar, LV_OBJ_FLAG_HIDDEN);
            return;
        }
        lv_anim_t a;
        lv_anim_init(&a);
        lv_anim_set_var(&a, g_bar);
        lv_anim_set_values(&a, (int32_t) lv_obj_get_y(g_bar), SHELF_H);
        lv_anim_set_time(&a, 280);
        lv_anim_set_path_cb(&a, lv_anim_path_ease_in);
        lv_anim_set_exec_cb(&a, gallery_bar_slide_exec);
        lv_anim_set_completed_cb(&a, gallery_bar_hide_done);
        lv_anim_start(&a);
    }
}

static void gallery_page_snapshot_clear(void)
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

static bool gallery_page_snapshot_begin(void)
{
    gallery_page_snapshot_clear();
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

static void gallery_page_snap_x_exec(void * var, int32_t value)
{
    lv_obj_set_x((lv_obj_t *) var, value);
}

static void gallery_page_x_exec(void * var, int32_t value)
{
    lv_obj_set_x((lv_obj_t *) var, value);
}

static void gallery_page_y_exec(void * var, int32_t value)
{
    lv_obj_set_y((lv_obj_t *) var, value);
}

static void gallery_title_x_exec(void * var, int32_t value)
{
    lv_obj_set_style_translate_x((lv_obj_t *) var, value, 0);
}

static void gallery_title_y_exec(void * var, int32_t value)
{
    lv_obj_set_style_translate_y((lv_obj_t *) var, value, 0);
}

static void gallery_page_done(lv_anim_t * a)
{
    (void) a;
    if (g_content) {
        lv_obj_set_x(g_content, 0);
        lv_obj_set_y(g_content, 0);
    }
    if (g_title) {
        lv_obj_set_style_translate_x(g_title, 0, 0);
        lv_obj_set_style_translate_y(g_title, 0, 0);
    }
    gallery_page_snapshot_clear();
}

static void gallery_page_enter(void)
{
    if (!g_content) return;
    lv_anim_delete(g_content, gallery_page_x_exec);
    lv_anim_delete(g_content, gallery_page_y_exec);
    if (g_title) {
        lv_anim_delete(g_title, gallery_title_x_exec);
        lv_anim_delete(g_title, gallery_title_y_exec);
        lv_obj_set_style_translate_x(g_title, 0, 0);
        lv_obj_set_style_translate_y(g_title, 0, 0);
    }
    lv_obj_set_x(g_content, 0);
    lv_obj_set_y(g_content, 0);
    int style = shelf_ui_transition_style();
    if (style == SHELF_UI_TRANSITION_HORIZONTAL_SMOOTH &&
        g_page_snap_img) {
        int dir = gallery_page_reverse ? -1 : 1;
        int title_extra = -dir * 36;
        lv_obj_set_x(g_content, dir * SHELF_W);
        lv_obj_set_x(g_page_snap_img, 0);
        lv_anim_t old;
        lv_anim_init(&old);
        lv_anim_set_var(&old, g_page_snap_img);
        lv_anim_set_values(&old, 0, -dir * SHELF_W);
        lv_anim_set_time(&old, 340);
        lv_anim_set_path_cb(&old, lv_anim_path_ease_in_out);
        lv_anim_set_exec_cb(&old, gallery_page_snap_x_exec);
        lv_anim_start(&old);
        lv_anim_t a;
        lv_anim_init(&a);
        lv_anim_set_var(&a, g_content);
        lv_anim_set_values(&a, dir * SHELF_W, 0);
        lv_anim_set_time(&a, 340);
        lv_anim_set_path_cb(&a, lv_anim_path_ease_in_out);
        lv_anim_set_exec_cb(&a, gallery_page_x_exec);
        lv_anim_set_completed_cb(&a, gallery_page_done);
        lv_anim_start(&a);
        if (g_title) {
            lv_obj_set_style_translate_x(g_title, title_extra, 0);
            lv_anim_t t;
            lv_anim_init(&t);
            lv_anim_set_var(&t, g_title);
            lv_anim_set_values(&t, title_extra, 0);
            lv_anim_set_time(&t, 340);
            lv_anim_set_path_cb(&t, lv_anim_path_ease_in_out);
            lv_anim_set_exec_cb(&t, gallery_title_x_exec);
            lv_anim_start(&t);
        }
    } else if (style == SHELF_UI_TRANSITION_VERTICAL) {
        lv_obj_set_y(g_content, 64);
        lv_anim_t a;
        lv_anim_init(&a);
        lv_anim_set_var(&a, g_content);
        lv_anim_set_values(&a, 64, 0);
        lv_anim_set_time(&a, 280);
        lv_anim_set_path_cb(&a, lv_anim_path_ease_out);
        lv_anim_set_exec_cb(&a, gallery_page_y_exec);
        lv_anim_set_completed_cb(&a, gallery_page_done);
        lv_anim_start(&a);
        if (g_title) {
            lv_obj_set_style_translate_y(g_title, -28, 0);
            lv_anim_t t;
            lv_anim_init(&t);
            lv_anim_set_var(&t, g_title);
            lv_anim_set_values(&t, -28, 0);
            lv_anim_set_time(&t, 280);
            lv_anim_set_path_cb(&t, lv_anim_path_ease_out);
            lv_anim_set_exec_cb(&t, gallery_title_y_exec);
            lv_anim_start(&t);
        }
    } else {
        lv_obj_set_x(g_content, 64);
        lv_anim_t a;
        lv_anim_init(&a);
        lv_anim_set_var(&a, g_content);
        lv_anim_set_values(&a, 64, 0);
        lv_anim_set_time(&a, 280);
        lv_anim_set_path_cb(&a, lv_anim_path_ease_out);
        lv_anim_set_exec_cb(&a, gallery_page_x_exec);
        lv_anim_set_completed_cb(&a, gallery_page_done);
        lv_anim_start(&a);
        if (g_title) {
            lv_obj_set_style_translate_x(g_title, -28, 0);
            lv_anim_t t;
            lv_anim_init(&t);
            lv_anim_set_var(&t, g_title);
            lv_anim_set_values(&t, -28, 0);
            lv_anim_set_time(&t, 280);
            lv_anim_set_path_cb(&t, lv_anim_path_ease_out);
            lv_anim_set_exec_cb(&t, gallery_title_x_exec);
            lv_anim_start(&t);
        }
    }
}

static void gallery_save_scroll(void)
{
    if (!g_grid) return;
    int sy = (int) lv_obj_get_scroll_y(g_grid);
    if (sy < 0) sy = 0;
    if (g_view == GALLERY_VIEW_HOME) g_scroll_home = sy;
    else if (g_view == GALLERY_VIEW_LIBRARY) g_scroll_library = sy;
    else if (g_view == GALLERY_VIEW_FOLDER &&
             g_view_folder >= 0 && g_view_folder < GALLERY_MAX_FOLDERS)
        g_scroll_folder[g_view_folder] = sy;
}

static void gallery_restore_scroll(void)
{
    if (!g_grid) return;
    int sy = 0;
    if (g_view == GALLERY_VIEW_HOME) sy = g_scroll_home;
    else if (g_view == GALLERY_VIEW_LIBRARY) sy = g_scroll_library;
    else if (g_view == GALLERY_VIEW_FOLDER &&
             g_view_folder >= 0 && g_view_folder < GALLERY_MAX_FOLDERS)
        sy = g_scroll_folder[g_view_folder];
    if (sy > 0) {
        lv_obj_update_layout(g_grid);
        lv_obj_scroll_to_y(g_grid, sy, LV_ANIM_OFF);
    }
}

static void folder_clicked_cb(lv_event_t * e)
{
    lv_event_stop_bubbling(e);
    int idx = (int) (intptr_t) lv_event_get_user_data(e);
    if (idx < 0 || idx >= g_folder_count) return;
    gallery_save_scroll();
    g_view_folder = idx;
    g_view = GALLERY_VIEW_FOLDER;
    gallery_page_reverse = false;
    gallery_page_snapshot_begin();
    gallery_render_view();
    gallery_page_enter();
    gallery_bar_slide(false, true);
}

static void gallery_back_cb(lv_event_t * e)
{
    lv_event_stop_bubbling(e);
    gallery_save_scroll();
    g_view = GALLERY_VIEW_HOME;
    g_view_folder = -1;
    gallery_page_reverse = true;
    gallery_page_snapshot_begin();
    gallery_render_view();
    gallery_page_enter();
    gallery_bar_slide(true, true);
}

static void gallery_bar_clicked_cb(lv_event_t * e)
{
    lv_event_stop_bubbling(e);
    int tab = (int) (intptr_t) lv_event_get_user_data(e);
    if (tab < 0 || tab > 2) return;
    int view = tab == 2 ? GALLERY_VIEW_SETTINGS : tab;
    if (view == g_view) return;
    gallery_save_scroll();
    int old_tab = g_view == GALLERY_VIEW_SETTINGS ? 2 : g_view;
    shelf_log("gallery: tab view=%d", view);
    gallery_page_reverse = tab < old_tab;
    gallery_page_snapshot_begin();
    g_view = view;
    g_view_folder = -1;
    gallery_render_view();
    gallery_page_enter();
    if (g_view != GALLERY_VIEW_FOLDER) gallery_bar_slide(true, false);
}

static void settings_switch_refresh(void)
{
    bool do_not_exclude = !g_exclude_album_covers;
    if (g_settings_switch) {
        lv_obj_set_style_bg_color(g_settings_switch,
            lv_color_hex(do_not_exclude ? LIGHT_PRIMARY : 0xDAD4E2), 0);
        lv_obj_set_style_bg_opa(g_settings_switch, LV_OPA_COVER, 0);
    }
    if (g_settings_knob) lv_obj_set_x(g_settings_knob, do_not_exclude ? 23 : 3);
    if (g_settings_switch2) {
        lv_obj_set_style_bg_color(g_settings_switch2,
            lv_color_hex(g_show_unparseable ? LIGHT_PRIMARY : 0xDAD4E2), 0);
        lv_obj_set_style_bg_opa(g_settings_switch2, LV_OPA_COVER, 0);
    }
    if (g_settings_knob2) lv_obj_set_x(g_settings_knob2, g_show_unparseable ? 23 : 3);
}

static void settings_toggle_cb(lv_event_t * e)
{
    lv_event_stop_bubbling(e);
    gallery_scan_stop();
    free_thumbs();
    g_exclude_album_covers = !g_exclude_album_covers;
    gallery_config_save();
    settings_switch_refresh();
    gallery_scan_start();
    gallery_render_view();
}

static void settings_toggle_unparseable_cb(lv_event_t * e)
{
    lv_event_stop_bubbling(e);
    gallery_scan_stop();
    free_thumbs();
    g_show_unparseable = !g_show_unparseable;
    gallery_config_save();
    settings_switch_refresh();
    gallery_scan_start();
    gallery_render_view();
}

static void gallery_bar_refresh(void)
{
    if (!g_bar) return;
    lv_obj_move_foreground(g_bar);
    int selected = 0;
    if (g_view == GALLERY_VIEW_LIBRARY) selected = 1;
    else if (g_view == GALLERY_VIEW_SETTINGS) selected = 2;
    for (int i = 0; i < 3; i++) {
        if (!g_bar_pills[i]) continue;
        lv_obj_set_style_bg_opa(g_bar_pills[i],
                                i == selected ? LV_OPA_COVER : LV_OPA_TRANSP, 0);
    }
}

static void gallery_bar_build(lv_obj_t * parent)
{
    g_bar = g_obj(parent, GALLERY_BAR_X, GALLERY_BAR_Y,
                  GALLERY_BAR_W, GALLERY_BAR_H);
    light_surface(g_bar, LIGHT_SURFACE, 40);
    lv_obj_set_style_shadow_width(g_bar, 16, 0);
    lv_obj_set_style_shadow_color(g_bar, lv_color_hex(LIGHT_INK), 0);
    lv_obj_set_style_shadow_opa(g_bar, 22, 0);
    lv_obj_set_style_shadow_ofs_y(g_bar, 4, 0);
    static const char * const icons[3] = {"photo_library", "image", "settings"};
    static const char * const labels[3] = {"图库", "照片墙", "设置"};
    for (int i = 0; i < 3; i++) {
        lv_obj_t * item = g_obj(g_bar, 8 + i * 112, 0, 112, 80);
        lv_obj_add_flag(item, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_clear_flag(item, LV_OBJ_FLAG_GESTURE_BUBBLE);
        lv_obj_add_event_cb(item, gallery_bar_clicked_cb, LV_EVENT_SHORT_CLICKED,
                            (void *) (intptr_t) i);
        lv_obj_t * pill = g_obj(item, 24, 12, 64, 32);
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

static void gallery_scroll_cb(lv_event_t * e)
{
    (void) e;
    if (!g_grid) return;
    int sy = (int) lv_obj_get_scroll_y(g_grid);
    if (sy > g_gallery_last_scroll_y + 2) g_gallery_scroll_dir = 1;
    else if (sy < g_gallery_last_scroll_y - 2) g_gallery_scroll_dir = -1;
    g_gallery_last_scroll_y = sy;
    g_gallery_scroll_ms = lv_tick_get();
}

static void gallery_create_grid(int y)
{
    g_grid = g_obj(g_content, 0, y, SHELF_W, SHELF_H - y);
    lv_obj_set_style_bg_opa(g_grid, LV_OPA_TRANSP, 0);
    lv_obj_add_flag(g_grid, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_clear_flag(g_grid, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_set_scroll_dir(g_grid, LV_DIR_VER);
    lv_obj_set_scrollbar_mode(g_grid, LV_SCROLLBAR_MODE_OFF);
    lv_obj_add_event_cb(g_grid, gallery_scroll_cb, LV_EVENT_SCROLL, NULL);
}

static void gallery_add_empty(const char * text)
{
    g_empty = lv_label_create(g_content);
    lv_label_set_text(g_empty, TR(text));
    set_font(g_empty, g_font_14);
    lv_label_set_long_mode(g_empty, LV_LABEL_LONG_MODE_WRAP);
    lv_obj_set_style_text_color(g_empty, lv_color_hex(LIGHT_MUTED), 0);
    lv_obj_set_style_text_align(g_empty, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_pos(g_empty, 24, 320);
    lv_obj_set_size(g_empty, 432, 150);
}

static void gallery_build_loading(void)
{
    g_title = NULL;
    if (g_view == GALLERY_VIEW_HOME) g_title = light_title(g_content, "图库", 77);
    lv_obj_t * l = lv_label_create(g_content);
    lv_label_set_text(l, TR("正在加载图库…"));
    set_font(l, g_font_18 ? g_font_18 : g_font_14);
    lv_obj_set_style_text_color(l, lv_color_hex(LIGHT_INK), 0);
    lv_obj_set_style_text_align(l, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_pos(l, 0, 340);
    lv_obj_set_size(l, SHELF_W, 32);
    lv_obj_t * sub = lv_label_create(g_content);
    lv_label_set_text(sub, TR("正在扫描存储卡中的图片和专辑封面"));
    set_font(sub, g_font_14);
    lv_obj_set_style_text_color(sub, lv_color_hex(LIGHT_MUTED), 0);
    lv_obj_set_style_text_align(sub, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_pos(sub, 0, 378);
    lv_obj_set_size(sub, SHELF_W, 24);
}

static void gallery_build_home(void)
{
    gallery_create_grid(0);
    g_title = light_title(g_grid, "图库", 77);
    if (g_folder_count == 0) {
        gallery_add_empty("还没有图片\n把 JPG / PNG / BMP 放到存储卡的 Pictures 文件夹");
        return;
    }
    for (int i = 0; i < g_folder_count; i++) {
        const gallery_folder_t * f = &g_folders[i];
        int col = i % HOME_COLS;
        int row = i / HOME_COLS;
        lv_obj_t * card = g_obj(g_grid, HOME_X + col * (HOME_CARD_W + HOME_GAP_X),
                                HOME_Y + row * (HOME_CARD_H + HOME_GAP_Y),
                                HOME_CARD_W, HOME_CARD_H);
        lv_obj_add_flag(card, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_clear_flag(card, LV_OBJ_FLAG_GESTURE_BUBBLE);
        lv_obj_add_event_cb(card, folder_clicked_cb, LV_EVENT_SHORT_CLICKED,
                            (void *) (intptr_t) i);
        lv_obj_t * box = g_obj(card, 0, 0, HOME_IMG, HOME_IMG);
        light_surface(box, LIGHT_SURFACE, 0);
        lv_obj_clear_flag(box, LV_OBJ_FLAG_CLICKABLE);
        if (f->sample_count >= 4) {
            int slot = (HOME_IMG - 2) / 2;
            for (int j = 0; j < 4; j++) {
                int sx = (j % 2) * (slot + 2);
                int sy = (j / 2) * (slot + 2);
                lv_obj_t * cell = g_obj(box, sx, sy, slot, slot);
                lv_obj_clear_flag(cell, LV_OBJ_FLAG_CLICKABLE);
                lv_obj_clear_flag(cell, LV_OBJ_FLAG_GESTURE_BUBBLE);
                int idx = f->sample[j];
                if (idx >= 0 && idx < g_count)
                    gallery_bind_item(&g_items[idx], cell, 0, 0, slot, slot);
            }
        } else if (f->sample_count > 0) {
            int idx = f->sample[0];
            if (idx >= 0 && idx < g_count)
                gallery_bind_item(&g_items[idx], box, 0, 0, HOME_IMG, HOME_IMG);
        }
        lv_obj_t * name = lv_label_create(card);
        lv_label_set_text(name, f->name);
        set_font(name, g_font_18 ? g_font_18 : g_font_14);
        lv_label_set_long_mode(name, LV_LABEL_LONG_MODE_DOTS);
        lv_obj_set_style_text_color(name, lv_color_hex(LIGHT_INK), 0);
        lv_obj_set_pos(name, 4, HOME_IMG + 4);
        lv_obj_set_size(name, HOME_CARD_W - 8, 24);
    }
    int rows = (g_folder_count + HOME_COLS - 1) / HOME_COLS;
    lv_obj_t * spacer = g_obj(g_grid, 0,
                              HOME_Y + rows * (HOME_CARD_H + HOME_GAP_Y) + 4, 1, 120);
    lv_obj_clear_flag(spacer, LV_OBJ_FLAG_CLICKABLE);
}

static void gallery_fill_wall_indices(void)
{
    g_wall_count = 0;
    if (g_view == GALLERY_VIEW_LIBRARY) {
        for (int i = 0; i < g_count; i++)
            g_wall_indices[g_wall_count++] = i;
    } else if (g_view == GALLERY_VIEW_FOLDER) {
        for (int i = 0; i < g_count; i++)
            if (g_items[i].folder == g_view_folder)
                g_wall_indices[g_wall_count++] = i;
    }
}

static void gallery_build_wall(void)
{
    g_title = NULL;
    int grid_y = 0;
    if (g_view == GALLERY_VIEW_FOLDER) {
        lv_obj_t * back = g_obj(g_content, 8, 84, 48, 48);
        lv_obj_add_flag(back, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_clear_flag(back, LV_OBJ_FLAG_GESTURE_BUBBLE);
        light_surface(back, LIGHT_SURFACE, 24);
        lv_obj_add_event_cb(back, gallery_back_cb, LV_EVENT_SHORT_CLICKED, NULL);
        light_icon(back, "arrow_back", 12, 12, 24);
        lv_obj_t * t = lv_label_create(g_content);
        const char * name = (g_view_folder >= 0 && g_view_folder < g_folder_count)
                                ? g_folders[g_view_folder].name : "";
        lv_label_set_text(t, name);
        set_font(t, g_font_40 ? g_font_40 : g_font_30);
        lv_label_set_long_mode(t, LV_LABEL_LONG_MODE_DOTS);
        lv_obj_set_style_text_color(t, lv_color_hex(LIGHT_INK), 0);
        lv_obj_set_pos(t, 72, 78);
        lv_obj_set_size(t, 392, 64);
        g_title = t;
        grid_y = 180;
    }
    gallery_fill_wall_indices();
    gallery_create_grid(grid_y);
    if (g_wall_count == 0) {
        gallery_add_empty("这里还没有图片");
        return;
    }
    for (int i = 0; i < g_wall_count; i++) {
        int item_index = g_wall_indices[i];
        gallery_item_t * it = &g_items[item_index];
        int col = i % WALL_COLS;
        int row = i / WALL_COLS;
        lv_obj_t * tile = g_obj(g_grid, WALL_X + col * (WALL_TILE + WALL_GAP),
                                row * (WALL_TILE + WALL_GAP),
                                WALL_TILE, WALL_TILE);
        lv_obj_add_flag(tile, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_clear_flag(tile, LV_OBJ_FLAG_GESTURE_BUBBLE);
        light_surface(tile, LIGHT_SURFACE, 0);
        lv_obj_add_event_cb(tile, tile_clicked_cb, LV_EVENT_SHORT_CLICKED,
                            (void *) (intptr_t) i);
        gallery_bind_item(it, tile, 0, 0, WALL_TILE, WALL_TILE);
    }
    int rows = (g_wall_count + WALL_COLS - 1) / WALL_COLS;
    lv_obj_t * spacer = g_obj(g_grid, 0,
                              rows * (WALL_TILE + WALL_GAP) + 4, 1, 120);
    lv_obj_clear_flag(spacer, LV_OBJ_FLAG_CLICKABLE);
}

static void gallery_build_settings(void)
{
    g_title = light_title(g_content, "图库设置", 77);
    lv_obj_t * section = lv_label_create(g_content);
    lv_label_set_text(section, TR("扫描"));
    set_font(section, g_font_30);
    lv_obj_set_style_text_color(section, lv_color_hex(LIGHT_INK), 0);
    lv_obj_set_pos(section, 28, 233);

    lv_obj_t * card = g_obj(g_content, SETTINGS_CARD_X, SETTINGS_CARD_Y,
                            SETTINGS_CARD_W, SETTINGS_CARD_H);
    light_surface(card, 0xFAF9FC, 24);
    lv_obj_add_flag(card, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(card, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_add_event_cb(card, settings_toggle_cb, LV_EVENT_SHORT_CLICKED, NULL);

    lv_obj_t * label = lv_label_create(card);
    lv_label_set_text(label, TR("不排除歌曲专辑图片"));
    set_font(label, g_font_24 ? g_font_24 : g_font_18);
    lv_label_set_long_mode(label, LV_LABEL_LONG_MODE_SCROLL_CIRCULAR);
    lv_obj_set_style_text_color(label, lv_color_hex(LIGHT_INK), 0);
    lv_obj_set_pos(label, 24, 22);
    lv_obj_set_size(label, 320, 34);

    g_settings_switch = g_obj(card, 360, 22, 52, 32);
    lv_obj_clear_flag(g_settings_switch, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_radius(g_settings_switch, 16, 0);
    lv_obj_set_style_bg_opa(g_settings_switch, LV_OPA_COVER, 0);
    g_settings_knob = g_obj(g_settings_switch, 3, 3, 26, 26);
    lv_obj_clear_flag(g_settings_knob, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_radius(g_settings_knob, 13, 0);
    lv_obj_set_style_bg_color(g_settings_knob, lv_color_white(), 0);
    lv_obj_set_style_bg_opa(g_settings_knob, LV_OPA_COVER, 0);
    lv_obj_set_style_shadow_width(g_settings_knob, 6, 0);
    lv_obj_set_style_shadow_color(g_settings_knob, lv_color_hex(LIGHT_INK), 0);
    lv_obj_set_style_shadow_opa(g_settings_knob, 30, 0);
    settings_switch_refresh();

    lv_obj_t * note = lv_label_create(g_content);
    lv_label_set_text(note,
        TR("关闭时，会排除歌曲同名的图片以及同目录的标准专辑封面；开启后，这些图片会显示在图库里。"));
    set_font(note, g_font_14);
    lv_label_set_long_mode(note, LV_LABEL_LONG_MODE_WRAP);
    lv_obj_set_style_text_color(note, lv_color_hex(LIGHT_MUTED), 0);
    lv_obj_set_pos(note, 34, 369);
    lv_obj_set_size(note, 412, 76);

    lv_obj_t * section2 = lv_label_create(g_content);
    lv_label_set_text(section2, TR("显示"));
    set_font(section2, g_font_30);
    lv_obj_set_style_text_color(section2, lv_color_hex(LIGHT_INK), 0);
    lv_obj_set_pos(section2, 28, 460);

    lv_obj_t * card2 = g_obj(g_content, SETTINGS_CARD_X, 507,
                             SETTINGS_CARD_W, SETTINGS_CARD_H);
    light_surface(card2, 0xFAF9FC, 24);
    lv_obj_add_flag(card2, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(card2, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_add_event_cb(card2, settings_toggle_unparseable_cb,
                        LV_EVENT_SHORT_CLICKED, NULL);

    lv_obj_t * label2 = lv_label_create(card2);
    lv_label_set_text(label2, TR("显示无法解析的照片"));
    set_font(label2, g_font_24 ? g_font_24 : g_font_18);
    lv_label_set_long_mode(label2, LV_LABEL_LONG_MODE_SCROLL_CIRCULAR);
    lv_obj_set_style_text_color(label2, lv_color_hex(LIGHT_INK), 0);
    lv_obj_set_pos(label2, 24, 22);
    lv_obj_set_size(label2, 320, 34);

    g_settings_switch2 = g_obj(card2, 360, 22, 52, 32);
    lv_obj_clear_flag(g_settings_switch2, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_radius(g_settings_switch2, 16, 0);
    lv_obj_set_style_bg_opa(g_settings_switch2, LV_OPA_COVER, 0);
    g_settings_knob2 = g_obj(g_settings_switch2, 3, 3, 26, 26);
    lv_obj_clear_flag(g_settings_knob2, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_radius(g_settings_knob2, 13, 0);
    lv_obj_set_style_bg_color(g_settings_knob2, lv_color_white(), 0);
    lv_obj_set_style_bg_opa(g_settings_knob2, LV_OPA_COVER, 0);
    lv_obj_set_style_shadow_width(g_settings_knob2, 6, 0);
    lv_obj_set_style_shadow_color(g_settings_knob2, lv_color_hex(LIGHT_INK), 0);
    lv_obj_set_style_shadow_opa(g_settings_knob2, 30, 0);
    settings_switch_refresh();

    lv_obj_t * note2 = lv_label_create(g_content);
    lv_label_set_text(note2, TR("关闭时会隐藏无法解析的照片；打开后仍然显示。"));
    set_font(note2, g_font_14);
    lv_label_set_long_mode(note2, LV_LABEL_LONG_MODE_WRAP);
    lv_obj_set_style_text_color(note2, lv_color_hex(LIGHT_MUTED), 0);
    lv_obj_set_pos(note2, 34, 596);
    lv_obj_set_size(note2, 412, 50);
}

static void gallery_render_view(void)
{
    if (g_scan_ready) gallery_unbind_ui();
    lv_obj_clean(g_content);
    g_grid = NULL;
    g_title = NULL;
    g_empty = NULL;
    g_settings_switch = NULL;
    g_settings_knob = NULL;
    g_settings_switch2 = NULL;
    g_settings_knob2 = NULL;
    g_wall_count = 0;
    g_next_thumb = 0;
    if (g_view == GALLERY_VIEW_FOLDER &&
        (!g_scan_ready || g_view_folder < 0 ||
         g_view_folder >= g_folder_count))
        g_view = GALLERY_VIEW_HOME;
    if (!g_scan_ready && g_view != GALLERY_VIEW_SETTINGS) {
        gallery_build_loading();
    } else if (!g_scan_ready) {
        gallery_build_settings();
    } else if (g_view == GALLERY_VIEW_HOME) {
        gallery_build_home();
    } else if (g_view == GALLERY_VIEW_LIBRARY) {
        gallery_build_wall();
    } else if (g_view == GALLERY_VIEW_FOLDER) {
        gallery_build_wall();
    } else {
        gallery_build_settings();
    }
    gallery_bar_refresh();
    lv_obj_update_layout(g_content);
    gallery_restore_scroll();
}

static void app_create(lv_obj_t * parent, const shelf_app_t * app)
{
    (void) app;
    g_parent = parent;
    g_count = 0;
    g_folder_count = 0;
    g_visited_dirs = 0;
    g_next_thumb = 0;
    g_wall_count = 0;
    g_view = GALLERY_VIEW_HOME;
    g_view_folder = -1;
    gallery_page_reverse = false;
    g_bar = NULL;
    g_timer = NULL;
    g_scan_ready = false;
    g_empty = NULL;
    g_grid = NULL;
    g_settings_switch = NULL;
    g_settings_knob = NULL;
    g_settings_switch2 = NULL;
    g_settings_knob2 = NULL;
    memset(g_bar_pills, 0, sizeof(g_bar_pills));
    memset(g_items, 0, sizeof(g_items));
    memset(g_folders, 0, sizeof(g_folders));

    light_page(parent);
    shelf_ui_config_load();
    gallery_config_load();
    g_content = g_obj(parent, 0, 0, SHELF_W, SHELF_H);
    lv_obj_clear_flag(g_content, LV_OBJ_FLAG_CLICKABLE);
    gallery_bar_build(parent);
    gallery_render_view();
    g_next_thumb = 0;
    g_gallery_scroll_ms = 0;
    g_gallery_last_scroll_y = 0;
    g_gallery_scroll_dir = 1;
    gallery_scan_start();
    g_timer = lv_timer_create(gallery_timer_cb, 25, NULL);
}

static void app_tick(void)
{
}

static void app_destroy(void)
{
    gallery_save_scroll();
    if (g_timer) {
        lv_timer_delete(g_timer);
        g_timer = NULL;
    }
    gallery_scan_stop();
    gallery_zoom_cancel();
    if (g_content) {
        lv_anim_delete(g_content, gallery_page_x_exec);
        lv_anim_delete(g_content, gallery_page_y_exec);
    }
    if (g_title) {
        lv_anim_delete(g_title, gallery_title_x_exec);
        lv_anim_delete(g_title, gallery_title_y_exec);
    }
    if (g_bar) lv_anim_delete(g_bar, gallery_bar_slide_exec);
    gallery_page_snapshot_clear();
    audio_cache_reset();
    free_thumbs();
    g_parent = NULL;
    g_content = NULL;
    g_grid = NULL;
    g_empty = NULL;
    g_bar = NULL;
    g_settings_switch = NULL;
    g_settings_knob = NULL;
    g_settings_switch2 = NULL;
    g_settings_knob2 = NULL;
    memset(g_bar_pills, 0, sizeof(g_bar_pills));
    g_count = 0;
    g_folder_count = 0;
    g_wall_count = 0;
}

static const shelf_app_ops_t g_gallery_ops = {
    .id = "photos",
    .create = app_create,
    .tick = app_tick,
    .destroy = app_destroy,
};
SHELF_APP_REGISTER(g_gallery_ops);
