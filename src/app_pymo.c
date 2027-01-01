#define _GNU_SOURCE
#include "shelf_light.h"
#include "shelf_app_api.h"
#include "shelf_ime.h"
#include "shelf_pymo.h"
#include "shelf_icon.h"
#include "shelf_tab_transition.h"

#include <dirent.h>
#include <limits.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <unistd.h>

#define PYMO_MAX_ITEMS 64
#define PYMO_NAME_MAX 192
#define PYMO_PATH_MAX 768
#define PYMO_VIEW_GAMES 0
#define PYMO_VIEW_SETTINGS 1

typedef struct {
    char name[PYMO_NAME_MAX];
    char path[PYMO_PATH_MAX];
    dev_t dev;
    ino_t ino;
} pymo_item_t;

static lv_obj_t * g_parent;
static lv_obj_t * g_content;
static lv_obj_t * g_list;
static lv_obj_t * g_rows;
static lv_obj_t * g_status;
static lv_obj_t * g_empty;
static lv_obj_t * g_bar;
static lv_obj_t * g_bar_pills[2];
static lv_obj_t * g_play_btn;
static shelf_tab_transition_t g_page_trans;
static int g_view = PYMO_VIEW_GAMES;
static pymo_item_t g_items[PYMO_MAX_ITEMS];
static int g_count;
static pymo_item_t g_cached_items[PYMO_MAX_ITEMS];
static int g_cached_count;
static bool g_cached_valid;

typedef struct {
    pymo_item_t items[PYMO_MAX_ITEMS];
    int count;
    char root_env[512];
    int cancel;
    int done;
    int abandoned;
} pymo_scan_job_t;

static pthread_mutex_t g_scan_mu = PTHREAD_MUTEX_INITIALIZER;
static pymo_scan_job_t * g_scan_job;
static lv_timer_t * g_scan_timer;
static bool g_scanning;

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

static void set_status(const char * text)
{
    if (g_status) lv_label_set_text(g_status, text ? text : "");
}

static void pymo_last_file(char * out, size_t cap)
{
    shelf_path(out, cap, "/data/pymo/last.txt");
}

static bool pymo_read_last(char * out, size_t cap)
{
    char file[768];
    pymo_last_file(file, sizeof(file));
    FILE * f = fopen(file, "r");
    if (!f) return false;
    if (!fgets(out, (int) cap, f)) {
        fclose(f);
        return false;
    }
    fclose(f);
    char * nl = strpbrk(out, "\r\n");
    if (nl) *nl = '\0';
    if (!out[0] || !shelf_pymo_is_game_dir(out)) return false;
    return true;
}

static void pymo_remember(const char * path)
{
    if (!path || !path[0]) return;
    char dir[768], file[800];
    shelf_path(dir, sizeof(dir), "/data/pymo");
    mkdir(dir, 0777);
    pymo_last_file(file, sizeof(file));
    FILE * f = fopen(file, "w");
    if (!f) return;
    fprintf(f, "%s\n", path);
    fclose(f);
}

static void pymo_forget(void)
{
    char file[768];
    pymo_last_file(file, sizeof(file));
    unlink(file);
}

static void pymo_render(void);
static void pymo_update_play_btn(void);

static void clean_name(const char * dir, char * out, size_t cap)
{
    const char * base = strrchr(dir, '/');
    base = base ? base + 1 : dir;
    snprintf(out, cap, "%s", base);
    size_t n = strlen(out);
    if (n > 5 && strcasecmp(out + n - 5, ".pymo") == 0)
        out[n - 5] = '\0';
}

static bool job_try_add_game(pymo_scan_job_t * job, const char * dir)
{
    if (!dir || !dir[0] || job->count >= PYMO_MAX_ITEMS) return false;
    if (__atomic_load_n(&job->cancel, __ATOMIC_ACQUIRE)) return false;
    if (!shelf_pymo_is_game_dir(dir)) return false;
    char canon[PATH_MAX];
    const char * use = dir;
    if (realpath(dir, canon)) use = canon;
    struct stat st;
    if (stat(use, &st) != 0) return false;
    for (int i = 0; i < job->count; i++) {
        if (job->items[i].dev == st.st_dev && job->items[i].ino == st.st_ino)
            return true;
        if (strcasecmp(job->items[i].path, use) == 0) return true;
    }
    pymo_item_t * it = &job->items[job->count];
    memset(it, 0, sizeof(*it));
    clean_name(use, it->name, sizeof(it->name));
    if (!it->name[0]) snprintf(it->name, sizeof(it->name), "PyMO 游戏");
    snprintf(it->path, sizeof(it->path), "%s", use);
    it->dev = st.st_dev;
    it->ino = st.st_ino;
    job->count++;
    return true;
}

static bool skip_scan_dir(const char * name)
{
    if (!name || name[0] == '.') return true;
    static const char * const skip[] = {
        "apps", "assets", "data", "music", "Music", "Videos", "videos",
        "Pictures", "Android", "System Volume Information", "$RECYCLE.BIN",
    };
    for (size_t i = 0; i < sizeof(skip) / sizeof(skip[0]); i++)
        if (strcasecmp(name, skip[i]) == 0) return true;
    return false;
}

static void job_scan_dir(pymo_scan_job_t * job, const char * dir, int depth)
{
    if (job->count >= PYMO_MAX_ITEMS || depth > 2) return;
    if (__atomic_load_n(&job->cancel, __ATOMIC_ACQUIRE)) return;
    DIR * d = opendir(dir);
    if (!d) return;
    struct dirent * ent;
    while ((ent = readdir(d)) != NULL && job->count < PYMO_MAX_ITEMS &&
           !__atomic_load_n(&job->cancel, __ATOMIC_ACQUIRE)) {
        if (ent->d_name[0] == '.') continue;
        char full[PYMO_PATH_MAX];
        if (snprintf(full, sizeof(full), "%s/%s", dir, ent->d_name) >= (int) sizeof(full))
            continue;
        struct stat st;
        if (stat(full, &st) != 0 || !S_ISDIR(st.st_mode)) continue;
        if (job_try_add_game(job, full)) continue;
        if (depth < 1 && !skip_scan_dir(ent->d_name))
            job_scan_dir(job, full, depth + 1);
    }
    closedir(d);
}

static void job_scan_root_pymo(pymo_scan_job_t * job, const char * root)
{
    if (job->count >= PYMO_MAX_ITEMS) return;
    if (__atomic_load_n(&job->cancel, __ATOMIC_ACQUIRE)) return;
    DIR * d = opendir(root);
    if (!d) return;
    struct dirent * ent;
    while ((ent = readdir(d)) != NULL && job->count < PYMO_MAX_ITEMS &&
           !__atomic_load_n(&job->cancel, __ATOMIC_ACQUIRE)) {
        if (ent->d_name[0] == '.') continue;
        size_t n = strlen(ent->d_name);
        bool pymo_ext = n > 5 && strcasecmp(ent->d_name + n - 5, ".pymo") == 0;
        if (!pymo_ext) continue;
        char full[PYMO_PATH_MAX];
        if (snprintf(full, sizeof(full), "%s/%s", root, ent->d_name) >= (int) sizeof(full))
            continue;
        job_try_add_game(job, full);
    }
    closedir(d);
}

static void job_scan_base(pymo_scan_job_t * job, const char * base)
{
    static const char * const dirs[] = {
        "Games", "games", "Game", "PyMO", "pymo", "Galgame", "galgame"
    };
    for (size_t i = 0; i < sizeof(dirs) / sizeof(dirs[0]); i++) {
        if (__atomic_load_n(&job->cancel, __ATOMIC_ACQUIRE)) return;
        char full[PYMO_PATH_MAX];
        if (snprintf(full, sizeof(full), "%s/%s", base, dirs[i]) >= (int) sizeof(full))
            continue;
        job_scan_dir(job, full, 0);
    }
    job_scan_root_pymo(job, base);
}

static int item_cmp(const void * a, const void * b)
{
    const pymo_item_t * x = (const pymo_item_t *) a;
    const pymo_item_t * y = (const pymo_item_t *) b;
    return strcasecmp(x->name, y->name);
}

static void * pymo_scan_thread(void * arg)
{
    pymo_scan_job_t * job = (pymo_scan_job_t *) arg;
    job->count = 0;
    if (access("/card", F_OK) == 0) job_scan_base(job, "/card");
    if (job->root_env[0]) job_scan_base(job, job->root_env);
    else if (access("/opt/shelf", F_OK) == 0) job_scan_base(job, "/opt/shelf");
    if (!__atomic_load_n(&job->cancel, __ATOMIC_ACQUIRE) && job->count > 1)
        qsort(job->items, (size_t) job->count, sizeof(job->items[0]), item_cmp);
    pthread_mutex_lock(&g_scan_mu);
    job->done = 1;
    bool abandon = job->abandoned != 0;
    pthread_mutex_unlock(&g_scan_mu);
    if (abandon) free(job);
    return NULL;
}

static void pymo_scan_stop(void)
{
    pymo_scan_job_t * to_free = NULL;
    pthread_mutex_lock(&g_scan_mu);
    if (g_scan_job) {
        __atomic_store_n(&g_scan_job->cancel, 1, __ATOMIC_RELEASE);
        g_scan_job->abandoned = 1;
        if (g_scan_job->done) to_free = g_scan_job;
        g_scan_job = NULL;
    }
    pthread_mutex_unlock(&g_scan_mu);
    free(to_free);
    g_scanning = false;
}

static void populate_rows(void);

static void pymo_scan_timer_cb(lv_timer_t * t)
{
    (void) t;
    if (shelf_ui_is_closing()) return;
    pymo_scan_job_t * ready = NULL;
    pthread_mutex_lock(&g_scan_mu);
    if (g_scan_job && g_scan_job->done) {
        ready = g_scan_job;
        g_scan_job = NULL;
    }
    pthread_mutex_unlock(&g_scan_mu);
    if (!ready) return;
    memcpy(g_items, ready->items, sizeof(g_items));
    g_count = ready->count;
    memcpy(g_cached_items, ready->items, sizeof(g_cached_items));
    g_cached_count = ready->count;
    g_cached_valid = true;
    free(ready);
    g_scanning = false;
    if (g_view == PYMO_VIEW_GAMES && g_rows) populate_rows();
    if (g_scan_timer) {
        lv_timer_delete(g_scan_timer);
        g_scan_timer = NULL;
    }
}

static void pymo_scan_start(void)
{
    pymo_scan_stop();
    pymo_scan_job_t * job = (pymo_scan_job_t *) calloc(1, sizeof(*job));
    if (!job) return;
    const char * env = getenv("SHELF_ROOT");
    if (env && env[0]) snprintf(job->root_env, sizeof(job->root_env), "%s", env);
    g_scanning = true;
    pthread_mutex_lock(&g_scan_mu);
    g_scan_job = job;
    pthread_mutex_unlock(&g_scan_mu);
    pthread_attr_t attr;
    pthread_attr_init(&attr);
    pthread_attr_setdetachstate(&attr, PTHREAD_CREATE_DETACHED);
    pthread_t tid;
    if (pthread_create(&tid, &attr, pymo_scan_thread, job) != 0) {
        pthread_attr_destroy(&attr);
        pymo_scan_thread(job);
        memcpy(g_items, job->items, sizeof(g_items));
        g_count = job->count;
        memcpy(g_cached_items, job->items, sizeof(g_cached_items));
        g_cached_count = job->count;
        g_cached_valid = true;
        pthread_mutex_lock(&g_scan_mu);
        if (g_scan_job == job) g_scan_job = NULL;
        pthread_mutex_unlock(&g_scan_mu);
        free(job);
        g_scanning = false;
        if (g_view == PYMO_VIEW_GAMES && g_rows) populate_rows();
        return;
    }
    pthread_attr_destroy(&attr);
    if (!g_scan_timer)
        g_scan_timer = lv_timer_create(pymo_scan_timer_cb, 50, NULL);
}

static void row_clicked_cb(lv_event_t * e)
{
    lv_event_stop_bubbling(e);
    int idx = (int) (intptr_t) lv_event_get_user_data(e);
    if (idx < 0 || idx >= g_count) return;
    shelf_ime_hide();
    char msg[256];
    snprintf(msg, sizeof(msg), "%s %s", TR("正在启动："), g_items[idx].name);
    set_status(msg);
    pymo_remember(g_items[idx].path);
    pymo_update_play_btn();
    lv_refr_now(NULL);
    bool ok = shelf_pymo_launch(g_items[idx].path);
    set_status(ok ? TR("游戏已退出") : TR("无法启动 PyMO 模拟器（请确认已安装 shelf-pymo）"));
    pymo_update_play_btn();
}

static void populate_rows(void)
{
    if (!g_list || !g_rows) return;
    lv_obj_clean(g_rows);
    for (int i = 0; i < g_count; i++) {
        pymo_item_t * it = &g_items[i];
        int y = i * 78;
        lv_obj_t * row = v_obj(g_rows, 0, y, 436, 70);
        lv_obj_add_flag(row, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_clear_flag(row, LV_OBJ_FLAG_GESTURE_BUBBLE);
        lv_obj_set_style_bg_color(row, lv_color_hex(LIGHT_SURFACE), 0);
        lv_obj_set_style_bg_opa(row, LV_OPA_COVER, 0);
        lv_obj_set_style_radius(row, 18, 0);
        lv_obj_add_event_cb(row, row_clicked_cb, LV_EVENT_SHORT_CLICKED,
                            (void *) (intptr_t) i);

        lv_obj_t * icon = v_obj(row, 12, 14, 42, 42);
        lv_obj_clear_flag(icon, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_set_style_bg_color(icon, lv_color_hex(0x7A5CFF), 0);
        lv_obj_set_style_bg_opa(icon, 235, 0);
        lv_obj_set_style_radius(icon, 12, 0);
        lv_obj_t * il = lv_label_create(icon);
        lv_label_set_text(il, "P");
        set_font(il, g_font_24 ? g_font_24 : g_font_14);
        lv_obj_set_style_text_color(il, lv_color_white(), 0);
        lv_obj_center(il);

        lv_obj_t * name = lv_label_create(row);
        lv_label_set_text(name, it->name);
        set_font(name, g_font_18 ? g_font_18 : g_font_14);
        lv_obj_set_style_text_color(name, lv_color_hex(LIGHT_INK), 0);
        lv_label_set_long_mode(name, LV_LABEL_LONG_MODE_DOTS);
        lv_obj_set_pos(name, 68, 10);
        lv_obj_set_size(name, 356, 24);

        lv_obj_t * sub = lv_label_create(row);
        lv_label_set_text(sub, TR("PyMO 视觉小说 · 点击启动"));
        set_font(sub, g_font_12);
        lv_obj_set_style_text_color(sub, lv_color_hex(LIGHT_MUTED), 0);
        lv_obj_set_pos(sub, 68, 38);
    }
    if (g_count == 0 && g_empty) {
        lv_label_set_text(g_empty, g_scanning
            ? TR("正在扫描游戏…")
            : TR("还没有 PyMO 游戏\n把 .pymo 游戏文件夹放到存储卡\nGames 文件夹，再在设置里重新扫描"));
        lv_obj_remove_flag(g_empty, LV_OBJ_FLAG_HIDDEN);
        lv_obj_move_foreground(g_empty);
    } else if (g_empty) {
        lv_obj_add_flag(g_empty, LV_OBJ_FLAG_HIDDEN);
    }
    lv_obj_t * spacer = v_obj(g_rows, 0, g_count * 78 + 24, 1, 40);
    lv_obj_clear_flag(spacer, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_height(g_rows, g_count * 78 + 80);
}

static void pymo_update_play_btn(void)
{
    if (!g_play_btn) return;
    char last[PYMO_PATH_MAX];
    bool show = g_view == PYMO_VIEW_GAMES && pymo_read_last(last, sizeof(last));
    if (show) lv_obj_remove_flag(g_play_btn, LV_OBJ_FLAG_HIDDEN);
    else lv_obj_add_flag(g_play_btn, LV_OBJ_FLAG_HIDDEN);
}

static void pymo_play_cb(lv_event_t * e)
{
    lv_event_stop_bubbling(e);
    char last[PYMO_PATH_MAX];
    if (!pymo_read_last(last, sizeof(last))) {
        pymo_update_play_btn();
        return;
    }
    lv_refr_now(NULL);
    shelf_pymo_launch(last);
    pymo_update_play_btn();
}

static void pymo_bar_refresh(void)
{
    if (!g_bar) return;
    int selected = g_view == PYMO_VIEW_SETTINGS ? 1 : 0;
    for (int i = 0; i < 2; i++) {
        if (g_bar_pills[i])
            lv_obj_set_style_bg_opa(g_bar_pills[i],
                                    i == selected ? LV_OPA_COVER : LV_OPA_TRANSP, 0);
    }
    lv_obj_move_foreground(g_bar);
}

static void pymo_bar_clicked_cb(lv_event_t * e)
{
    lv_event_stop_bubbling(e);
    int view = (int) (intptr_t) lv_event_get_user_data(e);
    if (view < 0 || view > 1 || view == g_view) return;
    int old_view = g_view;
    g_view = view;
    shelf_tab_transition_prepare(&g_page_trans, g_content);
    pymo_render();
    shelf_tab_transition_enter(&g_page_trans, g_content, view > old_view ? 1 : -1);
}

static void pymo_bar_build(lv_obj_t * parent)
{
    g_bar = v_obj(parent, 120, 676, 240, 80);
    light_surface(g_bar, LIGHT_SURFACE, 40);
    lv_obj_set_style_shadow_width(g_bar, 16, 0);
    lv_obj_set_style_shadow_color(g_bar, lv_color_hex(LIGHT_INK), 0);
    lv_obj_set_style_shadow_opa(g_bar, 22, 0);
    lv_obj_set_style_shadow_ofs_y(g_bar, 4, 0);
    static const char * const icons[2] = {"play_arrow_fill", "settings"};
    static const char * const labels[2] = {"游戏", "设置"};
    for (int i = 0; i < 2; i++) {
        lv_obj_t * item = v_obj(g_bar, 8 + i * 112, 0, 112, 80);
        lv_obj_add_flag(item, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_clear_flag(item, LV_OBJ_FLAG_GESTURE_BUBBLE);
        lv_obj_add_event_cb(item, pymo_bar_clicked_cb, LV_EVENT_SHORT_CLICKED,
                            (void *) (intptr_t) i);
        lv_obj_t * pill = v_obj(item, 24, 12, 64, 32);
        lv_obj_clear_flag(pill, LV_OBJ_FLAG_CLICKABLE);
        light_surface(pill, LIGHT_SELECTED, 16);
        lv_obj_set_style_bg_opa(pill, i == 0 ? LV_OPA_COVER : LV_OPA_TRANSP, 0);
        light_icon(pill, icons[i], 20, 4, 24);
        g_bar_pills[i] = pill;
        lv_obj_t * label = lv_label_create(item);
        lv_label_set_text(label, TR(labels[i]));
        set_font(label, g_font_12);
        lv_obj_set_style_text_color(label, lv_color_hex(LIGHT_INK), 0);
        lv_obj_set_style_text_align(label, LV_TEXT_ALIGN_CENTER, 0);
        lv_obj_set_pos(label, 0, 48);
        lv_obj_set_size(label, 112, 18);
    }
}

static void pymo_play_build(lv_obj_t * parent)
{
    g_play_btn = v_obj(parent, 400, 596, 64, 64);
    lv_obj_add_flag(g_play_btn, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(g_play_btn, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_set_style_bg_color(g_play_btn, lv_color_hex(0x7A5CFF), 0);
    lv_obj_set_style_bg_opa(g_play_btn, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(g_play_btn, 32, 0);
    lv_obj_set_style_shadow_width(g_play_btn, 14, 0);
    lv_obj_set_style_shadow_color(g_play_btn, lv_color_hex(0x7A5CFF), 0);
    lv_obj_set_style_shadow_opa(g_play_btn, 90, 0);
    lv_obj_add_event_cb(g_play_btn, pymo_play_cb, LV_EVENT_SHORT_CLICKED, NULL);
    lv_obj_t * icon = shelf_icon_create(g_play_btn, "play_arrow_fill", 20, 20, 24);
    lv_obj_set_style_image_recolor(icon, lv_color_white(), 0);
    lv_obj_set_style_image_recolor_opa(icon, LV_OPA_COVER, 0);
    lv_obj_add_flag(g_play_btn, LV_OBJ_FLAG_HIDDEN);
}

static void pymo_rescan_cb(lv_event_t * e)
{
    lv_event_stop_bubbling(e);
    shelf_tab_transition_cancel(&g_page_trans, g_content);
    g_view = PYMO_VIEW_GAMES;
    pymo_scan_start();
    pymo_render();
}

static void pymo_clear_last_cb(lv_event_t * e)
{
    lv_event_stop_bubbling(e);
    shelf_tab_transition_cancel(&g_page_trans, g_content);
    pymo_forget();
    pymo_update_play_btn();
    pymo_render();
}

static void pymo_render(void)
{
    if (!g_content) return;
    lv_obj_clean(g_content);
    g_list = NULL;
    g_rows = NULL;
    g_empty = NULL;
    if (g_view == PYMO_VIEW_SETTINGS) {
        g_list = v_obj(g_content, 0, 0, SHELF_W, SHELF_H);
        lv_obj_set_style_bg_opa(g_list, LV_OPA_TRANSP, 0);
        lv_obj_add_flag(g_list, LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_set_scroll_dir(g_list, LV_DIR_VER);
        lv_obj_set_scrollbar_mode(g_list, LV_SCROLLBAR_MODE_OFF);
        light_title(g_list, "PyMO 设置", 77);

        lv_obj_t * rescan = v_obj(g_list, 22, 227, 436, 77);
        light_surface(rescan, 0xFAF9FC, 24);
        lv_obj_add_flag(rescan, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_clear_flag(rescan, LV_OBJ_FLAG_GESTURE_BUBBLE);
        lv_obj_add_event_cb(rescan, pymo_rescan_cb, LV_EVENT_SHORT_CLICKED, NULL);
        lv_obj_t * rl = lv_label_create(rescan);
        lv_label_set_text(rl, TR("重新扫描游戏"));
        set_font(rl, g_font_24 ? g_font_24 : g_font_18);
        lv_obj_set_style_text_color(rl, lv_color_hex(LIGHT_INK), 0);
        lv_obj_set_pos(rl, 18, 20);

        char last[PYMO_PATH_MAX];
        bool has_last = pymo_read_last(last, sizeof(last));
        if (has_last) {
            lv_obj_t * clear = v_obj(g_list, 22, 320, 436, 77);
            light_surface(clear, 0xFAF9FC, 24);
            lv_obj_add_flag(clear, LV_OBJ_FLAG_CLICKABLE);
            lv_obj_clear_flag(clear, LV_OBJ_FLAG_GESTURE_BUBBLE);
            lv_obj_add_event_cb(clear, pymo_clear_last_cb, LV_EVENT_SHORT_CLICKED, NULL);
            lv_obj_t * cl = lv_label_create(clear);
            lv_label_set_text(cl, TR("清除上次游戏"));
            set_font(cl, g_font_24 ? g_font_24 : g_font_18);
            lv_obj_set_style_text_color(cl, lv_color_hex(LIGHT_INK), 0);
            lv_obj_set_pos(cl, 18, 20);
        }

        lv_obj_t * note = lv_label_create(g_list);
        lv_label_set_text(note, TR("重新扫描会按 Games 目录刷新游戏列表。\n清除上次游戏后，游戏页右侧的快速恢复按钮会隐藏。"));
        set_font(note, g_font_14);
        lv_label_set_long_mode(note, LV_LABEL_LONG_MODE_WRAP);
        lv_obj_set_style_text_color(note, lv_color_hex(LIGHT_MUTED), 0);
        lv_obj_set_pos(note, 30, has_last ? 426 : 330);
        lv_obj_set_size(note, 420, 90);
        lv_obj_t * spacer = v_obj(g_list, 0, 560, 1, 80);
        lv_obj_clear_flag(spacer, LV_OBJ_FLAG_CLICKABLE);
    } else {
        g_list = v_obj(g_content, 22, 0, 436, SHELF_H);
        lv_obj_set_style_bg_opa(g_list, LV_OPA_TRANSP, 0);
        lv_obj_add_flag(g_list, LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_clear_flag(g_list, LV_OBJ_FLAG_GESTURE_BUBBLE);
        lv_obj_set_scroll_dir(g_list, LV_DIR_VER);
        lv_obj_set_scrollbar_mode(g_list, LV_SCROLLBAR_MODE_OFF);
        lv_obj_t * title = light_title(g_list, "PyMO", 77);
        lv_obj_set_x(title, 6);
        g_rows = v_obj(g_list, 0, 150, 436, 1);
        lv_obj_set_style_bg_opa(g_rows, LV_OPA_TRANSP, 0);
        lv_obj_clear_flag(g_rows, LV_OBJ_FLAG_CLICKABLE);
        g_empty = lv_label_create(g_list);
        set_font(g_empty, g_font_18 ? g_font_18 : g_font_14);
        lv_obj_set_style_text_color(g_empty, lv_color_hex(LIGHT_MUTED), 0);
        lv_obj_set_style_text_align(g_empty, LV_TEXT_ALIGN_CENTER, 0);
        lv_obj_set_pos(g_empty, 0, 360);
        lv_obj_set_size(g_empty, 436, 140);
        lv_obj_add_flag(g_empty, LV_OBJ_FLAG_HIDDEN);
        populate_rows();
    }
    pymo_bar_refresh();
    pymo_update_play_btn();
}

static void app_create(lv_obj_t * parent, const shelf_app_t * app)
{
    (void) app;
    g_parent = parent;
    g_content = NULL;
    g_list = NULL;
    g_rows = NULL;
    g_status = NULL;
    g_empty = NULL;
    g_bar = NULL;
    g_play_btn = NULL;
    g_view = PYMO_VIEW_GAMES;
    memset(&g_page_trans, 0, sizeof(g_page_trans));
    memset(g_bar_pills, 0, sizeof(g_bar_pills));
    if (g_cached_valid) {
        memcpy(g_items, g_cached_items, sizeof(g_items));
        g_count = g_cached_count;
    } else {
        g_count = 0;
    }

    light_page(parent);
    g_content = v_obj(parent, 0, 0, SHELF_W, SHELF_H);
    lv_obj_clear_flag(g_content, LV_OBJ_FLAG_CLICKABLE);
    pymo_play_build(parent);
    pymo_scan_start();
    pymo_render();
    pymo_bar_build(parent);
    pymo_bar_refresh();
    pymo_update_play_btn();
}

static void app_tick(void)
{
}

static void app_destroy(void)
{
    shelf_tab_transition_cancel(&g_page_trans, g_content);
    if (g_scan_timer) {
        lv_timer_delete(g_scan_timer);
        g_scan_timer = NULL;
    }
    pymo_scan_stop();
    shelf_ime_hide();
    g_parent = NULL;
    g_content = NULL;
    g_list = NULL;
    g_rows = NULL;
    g_status = NULL;
    g_empty = NULL;
    g_bar = NULL;
    g_play_btn = NULL;
    memset(g_bar_pills, 0, sizeof(g_bar_pills));
    g_count = 0;
}

static const shelf_app_ops_t g_pymo_ops = {
    .id = "pymo",
    .create = app_create,
    .tick = app_tick,
    .destroy = app_destroy,
};
SHELF_APP_REGISTER(g_pymo_ops);
