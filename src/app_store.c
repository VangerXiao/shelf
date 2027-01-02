/* R1 Shelf App Store (应用市场)
 * 3-Bar Material 3 Store:
 *   Tab 0 (应用):   Browse/filter/install/update/open/uninstall Mini-Apps & Native ELF apps
 *                   (NetEase Cloud Music, NetSurf, PyMO, ONS, ...).
 *   Tab 1 (个性化): Browse/preview/install/apply/update/uninstall Icon Packs
 *                   (MacTahoe, Delta Icons, ...).
 *   Tab 2 (选项):   Update manager (Check / Update All), Auto-check updates toggle,
 *                   GitHub Proxy shortcut, and Unified Uninstall manager (Apps + Icon Packs).
 */

#define _GNU_SOURCE
#include "shelf.h"
#include "shelf_app_api.h"
#include "shelf_http.h"
#include "shelf_icon.h"
#include "shelf_image.h"
#include "shelf_persist.h"
#include "shelf_services.h"
#include "shelf_light.h"
#include "shelf_tab_transition.h"
#include "src/core/lv_refr.h"
#include "shelf_ui_config.h"
#include "shelf_notify.h"
#include "cjson/cJSON.h"
#include "misc/cache/instance/lv_image_cache.h"

#include <ctype.h>
#include <dirent.h>
#include <errno.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <unistd.h>


#define ST_BG()        LIGHT_BG
#define ST_CARD()      LIGHT_CARD
#define ST_CARD_ACT()  (shelf_ui_dark_mode() ? 0x262038 : 0xF3EDFA)
#define ST_NAV_BG()    (shelf_ui_dark_mode() ? 0x1D1A26 : 0xF4F0FA)
#define ST_NAV_BRD()   (shelf_ui_dark_mode() ? 0x332D42 : 0xE6DEF2)
#define ST_SURF()      LIGHT_SURFACE
#define ST_SEL()       LIGHT_SELECTED
#define ST_INK()       LIGHT_INK
#define ST_MUTED()     LIGHT_MUTED
#define ST_SUB()       (shelf_ui_dark_mode() ? 0xC2BACF : 0x49454F)
#define ST_PRI()       LIGHT_PRIMARY
#define ST_ACC()       LIGHT_ACCENT
#define ST_ERR_BG()    (shelf_ui_dark_mode() ? 0x3C2024 : 0xFCE8E6)
#define ST_ERR_FG()    (shelf_ui_dark_mode() ? 0xFF9E96 : 0xB3261E)
#define ST_MINI_BG()   (shelf_ui_dark_mode() ? 0x362C4E : 0xEADDFF)
#define ST_MINI_FG()   (shelf_ui_dark_mode() ? 0xD4C2FF : 0x4F378B)
#define ST_NAT_BG()    (shelf_ui_dark_mode() ? 0x193A32 : 0xD2F4EA)
#define ST_NAT_FG()    (shelf_ui_dark_mode() ? 0x7CE3CA : 0x0B5D4B)

#define STORE_INDEX_URL      "https://raw.githubusercontent.com/VangerXiao/AriaOS/master/store/index.json"
#define STORE_MAX_APPS       32
#define STORE_MAX_FILES      24
#define STORE_MAX_PACK_ICONS 4
#define STORE_MAX_PACKS      16
#define STORE_MAX_COMPONENTS 8
#define STORE_TAB_APPS       0
#define STORE_TAB_PERS       1
#define STORE_TAB_OPTS       2

typedef struct {
    char rel_path[128];
    char url[512];
    bool is_exec;
    uint64_t size_bytes;
} store_file_t;

typedef struct {
    char pack[32];
    char url[512];
} store_pack_icon_t;

#define STORE_I18N_LANGS 8

typedef struct {
    char id[33];
    char name[65];
    char name_i18n[STORE_I18N_LANGS][65];
    char version[24];
    char type[16];      /* "miniapp" or "external" */
    char author[64];
    char category[32];
    char category_i18n[STORE_I18N_LANGS][32];
    char summary[256];
    char summary_i18n[STORE_I18N_LANGS][192];
    char icon_url[512];
    uint32_t color;
    int size_kb;
    store_file_t files[STORE_MAX_FILES];
    int file_count;
    store_pack_icon_t pack_icons[STORE_MAX_PACK_ICONS];
    int pack_icon_count;
    char icon_local[640];
} store_entry_t;

typedef struct {
    char id[33];
    char name[65];
    char version[24];
    char author[64];
    char license[32];
    char summary[256];
    char summary_i18n[STORE_I18N_LANGS][192];
    int size_kb;
    char preview_urls[4][512];
    char preview_local[4][640];
    int preview_count;
    store_file_t files[STORE_MAX_FILES];
    int file_count;
} store_pack_entry_t;

typedef struct {
    char id[33];
    char name[65];
    char version[24];
    store_file_t files[STORE_MAX_FILES];
    int file_count;
} store_component_t;

typedef struct {
    lv_obj_t * img_obj;
    uint16_t * px;
    lv_image_dsc_t dsc;
} store_img_slot_t;

static pthread_mutex_t g_lock = PTHREAD_MUTEX_INITIALIZER;
static atomic_uint g_gen;
static bool g_open;
static bool g_persist_registered;
static char g_cache_dir[560];

/* Shared catalog & worker state (protected by g_lock) */
static store_entry_t g_entries[STORE_MAX_APPS];
static int g_entry_count;
static store_pack_entry_t g_packs[STORE_MAX_PACKS];
static int g_pack_count;
static store_component_t g_components[STORE_MAX_COMPONENTS];
static int g_component_count;
static bool g_catalog_loading;
static bool g_catalog_loaded;
static char g_catalog_err[192];

static bool g_busy_install;
static bool g_install_is_pack;
static char g_install_id[33];
static uint64_t g_install_done_bytes;
static uint64_t g_install_total_bytes;
static char g_install_status[96];
static bool g_install_done_flag;
static bool g_install_ok_flag;
static bool g_install_done_was_pack;
static char g_install_toast[128];
static bool g_batch_updating;
static int g_update_success_count;
static unsigned int g_state_seq;
static unsigned int g_ui_rendered_seq;
static unsigned int g_progress_seq;
static unsigned int g_ui_progress_seq;
static char g_expanded_app_id[33];
static lv_obj_t * g_prog_fill;
static lv_obj_t * g_prog_lbl;

/* UI widgets (UI thread only) */
static int g_cur_tab = STORE_TAB_APPS;
static int g_filter_idx; /* 0=全部 1=已安装 2=Mini-App 3=原生应用 */
static lv_obj_t * g_root;
static lv_obj_t * g_page;
static shelf_tab_transition_t g_tab_trans;
static lv_obj_t * g_title_lbl;
static lv_obj_t * g_refresh_wrap;
static lv_obj_t * g_filter_row;
static lv_obj_t * g_filter_btns[4];
static lv_obj_t * g_list;
static lv_obj_t * g_nav_bar;
static lv_obj_t * g_nav_pills[3];
static lv_obj_t * g_nav_icons[3];
static lv_obj_t * g_nav_labels[3];
static lv_obj_t * g_nav_opt_badge;
static lv_obj_t * g_confirm_modal;
static bool g_confirm_is_pack;
static char g_confirm_uninst_id[33];

#define STORE_MAX_IMG_SLOTS (STORE_MAX_APPS + STORE_MAX_PACKS * 4)
static store_img_slot_t g_img_slots[STORE_MAX_IMG_SLOTS];
static int g_img_slot_count;

/* ---------------- Helpers ---------------- */

static uint64_t fnv1a_64(const char * s)
{
    uint64_t h = 14695981039346656037ull;
    for (const unsigned char * p = (const unsigned char *) s; p && *p; p++) {
        h ^= (uint64_t) *p;
        h *= 1099511628211ull;
    }
    return h;
}

static void mkdir_p(const char * path)
{
    char tmp[640];
    snprintf(tmp, sizeof(tmp), "%s", path);
    for (char * p = tmp + 1; *p; p++) {
        if (*p == '/') {
            *p = '\0';
            mkdir(tmp, 0755);
            *p = '/';
        }
    }
    mkdir(tmp, 0755);
}

static void rm_rf(const char * dir)
{
    if (!dir || !dir[0] || strcmp(dir, "/") == 0) return;
    DIR * d = opendir(dir);
    if (!d) {
        unlink(dir);
        return;
    }
    struct dirent * e;
    while ((e = readdir(d)) != NULL) {
        if (strcmp(e->d_name, ".") == 0 || strcmp(e->d_name, "..") == 0) continue;
        char full[700];
        snprintf(full, sizeof(full), "%s/%s", dir, e->d_name);
        struct stat st;
        if (lstat(full, &st) == 0 && S_ISDIR(st.st_mode))
            rm_rf(full);
        else
            unlink(full);
    }
    closedir(d);
    rmdir(dir);
}

static bool safe_id(const char * s)
{
    if (!s || !s[0] || strlen(s) > 32) return false;
    for (const char * p = s; *p; p++) {
        if (!(isalnum((unsigned char) *p) || *p == '_' || *p == '-')) return false;
    }
    return strcmp(s, ".") != 0 && strcmp(s, "..") != 0;
}

static bool safe_rel_path(const char * s)
{
    if (!s || !s[0] || s[0] == '/' || strstr(s, "..") || strchr(s, '\\')) return false;
    return strlen(s) < 120;
}

static uint32_t parse_color_hex(const char * s, uint32_t fallback)
{
    if (!s || !s[0]) return fallback;
    if (s[0] == '#') s++;
    char * end = NULL;
    unsigned long v = strtoul(s, &end, 16);
    if (!end || *end != '\0') return fallback;
    return (uint32_t) (v & 0xFFFFFFul);
}

static bool is_core_protected_app(const char * id)
{
    if (!id || !id[0]) return true;
    static const char * const k_core[] = {
        "music", "photos", "video", "clock", "settings",
        "files", "calculator", "notes", "web", "store",
    };
    for (size_t i = 0; i < sizeof(k_core) / sizeof(k_core[0]); i++) {
        if (strcmp(id, k_core[i]) == 0) return true;
    }
    return false;
}

static bool is_builtin_icon_pack(const char * id)
{
    if (!id || !id[0]) return true;
    return strcmp(id, "m3_tonal") == 0 || strcmp(id, "m3_vibrant") == 0;
}

static bool read_installed_pack_meta(const char * id, char * name_out, size_t name_cap,
                                     char * ver_out, size_t ver_cap)
{
    if (name_out && name_cap) snprintf(name_out, name_cap, "%s", id ? id : "");
    if (ver_out && ver_cap) ver_out[0] = '\0';
    if (!safe_id(id)) return false;

    char rel[128], dir[600], pj[640];
    snprintf(rel, sizeof(rel), "/icon_packs/%s", id);
    shelf_path(dir, sizeof(dir), rel);
    struct stat st;
    if (stat(dir, &st) != 0 || !S_ISDIR(st.st_mode)) return false;

    snprintf(pj, sizeof(pj), "%s/pack.json", dir);
    FILE * f = fopen(pj, "rb");
    if (!f) return true;
    char buf[2048];
    size_t n = fread(buf, 1, sizeof(buf) - 1, f);
    fclose(f);
    buf[n] = '\0';
    cJSON * root = cJSON_ParseWithLength(buf, n);
    if (root) {
        cJSON * jn = cJSON_GetObjectItemCaseSensitive(root, "name");
        cJSON * jv = cJSON_GetObjectItemCaseSensitive(root, "version");
        if (cJSON_IsString(jn) && jn->valuestring[0] && name_out && name_cap)
            snprintf(name_out, name_cap, "%s", jn->valuestring);
        if (cJSON_IsString(jv) && jv->valuestring[0] && ver_out && ver_cap)
            snprintf(ver_out, ver_cap, "%s", jv->valuestring);
        cJSON_Delete(root);
    }
    return true;
}

static const char * store_catalog_url(char * out, size_t cap)
{
    char cfg[640];
    shelf_path(cfg, sizeof(cfg), "/store_url.cfg");
    FILE * f = fopen(cfg, "r");
    if (f) {
        char line[512] = "";
        if (fgets(line, sizeof(line), f)) {
            char * nl = strpbrk(line, "\r\n");
            if (nl) *nl = '\0';
            if (strncmp(line, "http://", 7) == 0 || strncmp(line, "https://", 8) == 0) {
                fclose(f);
                snprintf(out, cap, "%s", line);
                return out;
            }
        }
        fclose(f);
    }
    snprintf(out, cap, "%s", STORE_INDEX_URL);
    return out;
}

static void free_img_slots(void)
{
    for (int i = 0; i < g_img_slot_count; i++) {
        if (g_img_slots[i].px) {
            lv_image_cache_drop(&g_img_slots[i].dsc);
            free(g_img_slots[i].px);
            g_img_slots[i].px = NULL;
        }
        g_img_slots[i].img_obj = NULL;
    }
    g_img_slot_count = 0;
}

static bool place_decoded_img(lv_obj_t * parent, const char * path, int w, int h)
{
    if (!parent || !path || !path[0] || access(path, R_OK) != 0) return false;
    /* Read PNG header (width/height) so we can display via LVGL's native
     * libpng ARGB8888 decoder with full alpha transparency and exact scale. */
    FILE * f = fopen(path, "rb");
    if (f) {
        uint8_t hdr[24];
        size_t got = fread(hdr, 1, sizeof(hdr), f);
        fclose(f);
        if (got == 24 && hdr[0] == 0x89 && hdr[1] == 'P' && hdr[2] == 'N' && hdr[3] == 'G') {
            uint32_t pw = ((uint32_t) hdr[16] << 24) | ((uint32_t) hdr[17] << 16) |
                          ((uint32_t) hdr[18] << 8)  | (uint32_t) hdr[19];
            uint32_t ph = ((uint32_t) hdr[20] << 24) | ((uint32_t) hdr[21] << 16) |
                          ((uint32_t) hdr[22] << 8)  | (uint32_t) hdr[23];
            if (pw > 0 && ph > 0 && pw <= 512 && ph <= 512) {
                char src[660];
                snprintf(src, sizeof(src), "S:%s", path);
                lv_obj_t * img = lv_image_create(parent);
                lv_image_set_src(img, src);
                lv_obj_set_size(img, w, h);
                lv_image_set_inner_align(img, LV_IMAGE_ALIGN_CENTER);
                uint32_t dim = pw > ph ? pw : ph;
                uint32_t tdim = (uint32_t) (w < h ? w : h);
                uint32_t sc = (tdim * 256u) / dim;
                if (sc < 32u) sc = 32u;
                if (sc > 512u) sc = 512u;
                lv_image_set_scale(img, sc);
                lv_obj_clear_flag(img, LV_OBJ_FLAG_CLICKABLE);
                return true;
            }
        }
    }

    if (g_img_slot_count >= STORE_MAX_IMG_SLOTS) return false;
    uint16_t * px = NULL;
    int iw = 0, ih = 0;
    if (!shelf_image_decode_fit(path, w + 4, h + 4, &px, &iw, &ih) || !px || iw <= 0) {
        free(px);
        return false;
    }
    store_img_slot_t * sl = &g_img_slots[g_img_slot_count++];
    sl->px = px;
    memset(&sl->dsc, 0, sizeof(sl->dsc));
    sl->dsc.header.magic = LV_IMAGE_HEADER_MAGIC;
    sl->dsc.header.cf = LV_COLOR_FORMAT_RGB565;
    sl->dsc.header.w = (uint32_t) iw;
    sl->dsc.header.h = (uint32_t) ih;
    sl->dsc.header.stride = (uint32_t) iw * 2u;
    sl->dsc.data_size = (uint32_t) iw * (uint32_t) ih * 2u;
    sl->dsc.data = (const uint8_t *) px;
    lv_obj_t * img = lv_image_create(parent);
    lv_obj_set_size(img, w, h);
    lv_image_set_src(img, &sl->dsc);
    lv_image_set_inner_align(img, LV_IMAGE_ALIGN_COVER);
    lv_obj_clear_flag(img, LV_OBJ_FLAG_CLICKABLE);
    sl->img_obj = img;
    return true;
}

/* ---------------- Catalog JSON Parsing ---------------- */

static const char * const k_lang_codes[STORE_I18N_LANGS] = {
    "zh-CN", "zh-TW", "en", "ja", "ko", "fr", "de", "ru"
};

static void parse_i18n_obj(cJSON * obj, char * dst_flat, size_t stride)
{
    if (!cJSON_IsObject(obj) || !dst_flat || stride == 0) return;
    for (int i = 0; i < STORE_I18N_LANGS; i++) {
        cJSON * v = cJSON_GetObjectItemCaseSensitive(obj, k_lang_codes[i]);
        if (cJSON_IsString(v) && v->valuestring[0])
            snprintf(dst_flat + (size_t) i * stride, stride, "%s", v->valuestring);
    }
}

static const char * pick_i18n_field(const char * flat, size_t stride, const char * fallback)
{
    int idx = shelf_i18n_lang_index();
    if (idx >= 0 && idx < STORE_I18N_LANGS) {
        const char * s = flat + (size_t) idx * stride;
        if (s[0]) return s;
    }
    /* Non-Chinese languages fall back to English if available */
    if (idx > 1) {
        const char * en = flat + 2u * stride;
        if (en[0]) return en;
    }
    return fallback ? fallback : "";
}

static bool parse_catalog_json(const char * body, size_t len)
{
    cJSON * root = cJSON_ParseWithLength(body, len);
    if (!root) return false;
    cJSON * apps = cJSON_GetObjectItemCaseSensitive(root, "apps");
    cJSON * packs = cJSON_GetObjectItemCaseSensitive(root, "icon_packs");
    cJSON * comps = cJSON_GetObjectItemCaseSensitive(root, "components");
    if (!cJSON_IsArray(apps) && !cJSON_IsArray(packs) && !cJSON_IsArray(comps)) {
        cJSON_Delete(root);
        return false;
    }

    store_entry_t * parsed_apps = (store_entry_t *) calloc(STORE_MAX_APPS, sizeof(*parsed_apps));
    store_pack_entry_t * parsed_packs = (store_pack_entry_t *) calloc(STORE_MAX_PACKS, sizeof(*parsed_packs));
    store_component_t * parsed_comps = (store_component_t *) calloc(STORE_MAX_COMPONENTS, sizeof(*parsed_comps));
    if (!parsed_apps || !parsed_packs || !parsed_comps) {
        free(parsed_apps);
        free(parsed_packs);
        free(parsed_comps);
        cJSON_Delete(root);
        return false;
    }

    int app_count = 0;
    if (cJSON_IsArray(apps)) {
        cJSON * item = NULL;
        cJSON_ArrayForEach(item, apps) {
            if (app_count >= STORE_MAX_APPS) break;
            if (!cJSON_IsObject(item)) continue;
            cJSON * jid = cJSON_GetObjectItemCaseSensitive(item, "id");
            cJSON * jname = cJSON_GetObjectItemCaseSensitive(item, "name");
            if (!cJSON_IsString(jid) || !safe_id(jid->valuestring)) continue;
            if (!cJSON_IsString(jname) || !jname->valuestring[0]) continue;

            store_entry_t * e = &parsed_apps[app_count];
            snprintf(e->id, sizeof(e->id), "%s", jid->valuestring);
            snprintf(e->name, sizeof(e->name), "%s", jname->valuestring);

            cJSON * v;
            if ((v = cJSON_GetObjectItemCaseSensitive(item, "version")) && cJSON_IsString(v))
                snprintf(e->version, sizeof(e->version), "%s", v->valuestring);
            else
                snprintf(e->version, sizeof(e->version), "1.0");
            if ((v = cJSON_GetObjectItemCaseSensitive(item, "type")) && cJSON_IsString(v))
                snprintf(e->type, sizeof(e->type), "%s", v->valuestring);
            else
                snprintf(e->type, sizeof(e->type), "miniapp");
            if ((v = cJSON_GetObjectItemCaseSensitive(item, "author")) && cJSON_IsString(v))
                snprintf(e->author, sizeof(e->author), "%s", v->valuestring);
            if ((v = cJSON_GetObjectItemCaseSensitive(item, "category")) && cJSON_IsString(v))
                snprintf(e->category, sizeof(e->category), "%s", v->valuestring);
            if ((v = cJSON_GetObjectItemCaseSensitive(item, "summary")) && cJSON_IsString(v))
                snprintf(e->summary, sizeof(e->summary), "%s", v->valuestring);
            parse_i18n_obj(cJSON_GetObjectItemCaseSensitive(item, "name_i18n"),
                           &e->name_i18n[0][0], sizeof(e->name_i18n[0]));
            parse_i18n_obj(cJSON_GetObjectItemCaseSensitive(item, "category_i18n"),
                           &e->category_i18n[0][0], sizeof(e->category_i18n[0]));
            parse_i18n_obj(cJSON_GetObjectItemCaseSensitive(item, "summary_i18n"),
                           &e->summary_i18n[0][0], sizeof(e->summary_i18n[0]));
            if ((v = cJSON_GetObjectItemCaseSensitive(item, "icon_url")) && cJSON_IsString(v))
                snprintf(e->icon_url, sizeof(e->icon_url), "%s", v->valuestring);
            if ((v = cJSON_GetObjectItemCaseSensitive(item, "color")) && cJSON_IsString(v))
                e->color = parse_color_hex(v->valuestring, 0x6750A4);
            else
                e->color = 0x6750A4;
            if ((v = cJSON_GetObjectItemCaseSensitive(item, "size_kb")) && cJSON_IsNumber(v))
                e->size_kb = (int) v->valuedouble;

            cJSON * files = cJSON_GetObjectItemCaseSensitive(item, "files");
            if (cJSON_IsArray(files)) {
                cJSON * f = NULL;
                cJSON_ArrayForEach(f, files) {
                    if (e->file_count >= STORE_MAX_FILES) break;
                    cJSON * fp = cJSON_GetObjectItemCaseSensitive(f, "path");
                    cJSON * fu = cJSON_GetObjectItemCaseSensitive(f, "url");
                    cJSON * fx = cJSON_GetObjectItemCaseSensitive(f, "exec");
                    cJSON * fs = cJSON_GetObjectItemCaseSensitive(f, "size");
                    if (cJSON_IsString(fp) && safe_rel_path(fp->valuestring) &&
                        cJSON_IsString(fu) && fu->valuestring[0]) {
                        store_file_t * sf = &e->files[e->file_count++];
                        snprintf(sf->rel_path, sizeof(sf->rel_path), "%s", fp->valuestring);
                        snprintf(sf->url, sizeof(sf->url), "%s", fu->valuestring);
                        sf->is_exec = cJSON_IsTrue(fx);
                        sf->size_bytes = (cJSON_IsNumber(fs) && fs->valuedouble > 0)
                                         ? (uint64_t) fs->valuedouble : 0;
                    }
                }
            }

            cJSON * ipacks = cJSON_GetObjectItemCaseSensitive(item, "icon_packs");
            if (cJSON_IsArray(ipacks)) {
                cJSON * pk = NULL;
                cJSON_ArrayForEach(pk, ipacks) {
                    if (e->pack_icon_count >= STORE_MAX_PACK_ICONS) break;
                    cJSON * pn = cJSON_GetObjectItemCaseSensitive(pk, "pack");
                    cJSON * pu = cJSON_GetObjectItemCaseSensitive(pk, "url");
                    if (cJSON_IsString(pn) && safe_id(pn->valuestring) &&
                        cJSON_IsString(pu) && pu->valuestring[0]) {
                        store_pack_icon_t * sp = &e->pack_icons[e->pack_icon_count++];
                        snprintf(sp->pack, sizeof(sp->pack), "%s", pn->valuestring);
                        snprintf(sp->url, sizeof(sp->url), "%s", pu->valuestring);
                    }
                }
            }

            if (e->icon_url[0]) {
                char cp[640];
                snprintf(cp, sizeof(cp), "%s/ic_%016llx.png",
                         g_cache_dir, (unsigned long long) fnv1a_64(e->icon_url));
                if (access(cp, R_OK) == 0)
                    snprintf(e->icon_local, sizeof(e->icon_local), "%s", cp);
            }
            if (e->file_count > 0) app_count++;
        }
    }

    int pack_count = 0;
    if (cJSON_IsArray(packs)) {
        cJSON * item = NULL;
        cJSON_ArrayForEach(item, packs) {
            if (pack_count >= STORE_MAX_PACKS) break;
            if (!cJSON_IsObject(item)) continue;
            cJSON * jid = cJSON_GetObjectItemCaseSensitive(item, "id");
            cJSON * jname = cJSON_GetObjectItemCaseSensitive(item, "name");
            if (!cJSON_IsString(jid) || !safe_id(jid->valuestring)) continue;
            if (!cJSON_IsString(jname) || !jname->valuestring[0]) continue;

            store_pack_entry_t * p = &parsed_packs[pack_count];
            snprintf(p->id, sizeof(p->id), "%s", jid->valuestring);
            snprintf(p->name, sizeof(p->name), "%s", jname->valuestring);

            cJSON * v;
            if ((v = cJSON_GetObjectItemCaseSensitive(item, "version")) && cJSON_IsString(v))
                snprintf(p->version, sizeof(p->version), "%s", v->valuestring);
            else
                snprintf(p->version, sizeof(p->version), "1.0");
            if ((v = cJSON_GetObjectItemCaseSensitive(item, "author")) && cJSON_IsString(v))
                snprintf(p->author, sizeof(p->author), "%s", v->valuestring);
            if ((v = cJSON_GetObjectItemCaseSensitive(item, "license")) && cJSON_IsString(v))
                snprintf(p->license, sizeof(p->license), "%s", v->valuestring);
            if ((v = cJSON_GetObjectItemCaseSensitive(item, "summary")) && cJSON_IsString(v))
                snprintf(p->summary, sizeof(p->summary), "%s", v->valuestring);
            parse_i18n_obj(cJSON_GetObjectItemCaseSensitive(item, "summary_i18n"),
                           &p->summary_i18n[0][0], sizeof(p->summary_i18n[0]));
            if ((v = cJSON_GetObjectItemCaseSensitive(item, "size_kb")) && cJSON_IsNumber(v))
                p->size_kb = (int) v->valuedouble;

            cJSON * prevs = cJSON_GetObjectItemCaseSensitive(item, "previews");
            if (cJSON_IsArray(prevs)) {
                cJSON * pu = NULL;
                cJSON_ArrayForEach(pu, prevs) {
                    if (p->preview_count >= 4) break;
                    if (cJSON_IsString(pu) && pu->valuestring[0]) {
                        int k = p->preview_count++;
                        snprintf(p->preview_urls[k], sizeof(p->preview_urls[k]), "%s", pu->valuestring);
                        char cp[640];
                        snprintf(cp, sizeof(cp), "%s/ic_%016llx.png",
                                 g_cache_dir, (unsigned long long) fnv1a_64(pu->valuestring));
                        if (access(cp, R_OK) == 0)
                            snprintf(p->preview_local[k], sizeof(p->preview_local[k]), "%s", cp);
                    }
                }
            }

            cJSON * files = cJSON_GetObjectItemCaseSensitive(item, "files");
            if (cJSON_IsArray(files)) {
                cJSON * f = NULL;
                cJSON_ArrayForEach(f, files) {
                    if (p->file_count >= STORE_MAX_FILES) break;
                    cJSON * fp = cJSON_GetObjectItemCaseSensitive(f, "path");
                    cJSON * fu = cJSON_GetObjectItemCaseSensitive(f, "url");
                    cJSON * fs = cJSON_GetObjectItemCaseSensitive(f, "size");
                    if (cJSON_IsString(fp) && safe_rel_path(fp->valuestring) &&
                        cJSON_IsString(fu) && fu->valuestring[0]) {
                        store_file_t * sf = &p->files[p->file_count++];
                        snprintf(sf->rel_path, sizeof(sf->rel_path), "%s", fp->valuestring);
                        snprintf(sf->url, sizeof(sf->url), "%s", fu->valuestring);
                        sf->is_exec = false;
                        sf->size_bytes = (cJSON_IsNumber(fs) && fs->valuedouble > 0)
                                         ? (uint64_t) fs->valuedouble : 0;
                    }
                }
            }
            if (p->file_count > 0) pack_count++;
        }
    }

    int comp_count = 0;
    if (cJSON_IsArray(comps)) {
        cJSON * item = NULL;
        cJSON_ArrayForEach(item, comps) {
            if (comp_count >= STORE_MAX_COMPONENTS) break;
            if (!cJSON_IsObject(item)) continue;
            cJSON * jid = cJSON_GetObjectItemCaseSensitive(item, "id");
            cJSON * jname = cJSON_GetObjectItemCaseSensitive(item, "name");
            if (!cJSON_IsString(jid) || !safe_id(jid->valuestring)) continue;
            if (!cJSON_IsString(jname) || !jname->valuestring[0]) continue;
            store_component_t * c = &parsed_comps[comp_count];
            snprintf(c->id, sizeof(c->id), "%s", jid->valuestring);
            snprintf(c->name, sizeof(c->name), "%s", jname->valuestring);
            cJSON * v;
            if ((v = cJSON_GetObjectItemCaseSensitive(item, "version")) && cJSON_IsString(v))
                snprintf(c->version, sizeof(c->version), "%s", v->valuestring);
            else
                snprintf(c->version, sizeof(c->version), "1.0");
            cJSON * files = cJSON_GetObjectItemCaseSensitive(item, "files");
            if (cJSON_IsArray(files)) {
                cJSON * f = NULL;
                cJSON_ArrayForEach(f, files) {
                    if (c->file_count >= STORE_MAX_FILES) break;
                    cJSON * fp = cJSON_GetObjectItemCaseSensitive(f, "path");
                    cJSON * fu = cJSON_GetObjectItemCaseSensitive(f, "url");
                    cJSON * fx = cJSON_GetObjectItemCaseSensitive(f, "exec");
                    cJSON * fs = cJSON_GetObjectItemCaseSensitive(f, "size");
                    if (cJSON_IsString(fp) && safe_rel_path(fp->valuestring) &&
                        cJSON_IsString(fu) && fu->valuestring[0]) {
                        store_file_t * sf = &c->files[c->file_count++];
                        snprintf(sf->rel_path, sizeof(sf->rel_path), "%s", fp->valuestring);
                        snprintf(sf->url, sizeof(sf->url), "%s", fu->valuestring);
                        sf->is_exec = cJSON_IsTrue(fx);
                        sf->size_bytes = (cJSON_IsNumber(fs) && fs->valuedouble > 0)
                                         ? (uint64_t) fs->valuedouble : 0;
                    }
                }
            }
            if (c->file_count > 0) comp_count++;
        }
    }

    cJSON_Delete(root);

    pthread_mutex_lock(&g_lock);
    memcpy(g_entries, parsed_apps, (size_t) app_count * sizeof(*parsed_apps));
    g_entry_count = app_count;
    memcpy(g_packs, parsed_packs, (size_t) pack_count * sizeof(*parsed_packs));
    g_pack_count = pack_count;
    memcpy(g_components, parsed_comps, (size_t) comp_count * sizeof(*parsed_comps));
    g_component_count = comp_count;
    g_catalog_loaded = true;
    g_catalog_err[0] = '\0';
    g_state_seq++;
    pthread_mutex_unlock(&g_lock);

    free(parsed_apps);
    free(parsed_packs);
    free(parsed_comps);
    return true;
}

static bool load_catalog_file(const char * path)
{
    FILE * f = fopen(path, "rb");
    if (!f) return false;
    if (fseek(f, 0, SEEK_END) != 0) { fclose(f); return false; }
    long sz = ftell(f);
    if (sz <= 0 || sz > 512 * 1024) { fclose(f); return false; }
    if (fseek(f, 0, SEEK_SET) != 0) { fclose(f); return false; }
    char * buf = (char *) malloc((size_t) sz + 1);
    if (!buf) { fclose(f); return false; }
    size_t got = fread(buf, 1, (size_t) sz, f);
    fclose(f);
    buf[got] = '\0';
    bool ok = parse_catalog_json(buf, got);
    free(buf);
    return ok;
}

static bool store_download_with_fallback_ex(const char * raw_url, const char * dst,
                                            size_t max_bytes, bool prefer_fresh,
                                            shelf_http_progress_cb_t progress, void * user)
{
    char cands[6][768];
    int nc = prefer_fresh ? shelf_ui_github_fresh_candidates(raw_url, cands, 6)
                          : shelf_ui_github_url_candidates(raw_url, cands, 6);
    for (int i = 0; i < nc; i++) {
        shelf_log("store: download try %d/%d %s", i + 1, nc, cands[i]);
        if (shelf_http_download(cands[i], dst, max_bytes, NULL, 0, progress, user, NULL))
            return true;
        unlink(dst);
    }
    return false;
}

static bool store_download_with_fallback(const char * raw_url, const char * dst,
                                         size_t max_bytes,
                                         shelf_http_progress_cb_t progress, void * user)
{
    return store_download_with_fallback_ex(raw_url, dst, max_bytes, true, progress, user);
}

static void cache_download_icon(const char * url, char * local_out, size_t cap)
{
    if (!url || !url[0]) return;
    char cp[640], tmp[660];
    snprintf(cp, sizeof(cp), "%s/ic_%016llx.png",
             g_cache_dir, (unsigned long long) fnv1a_64(url));
    if (access(cp, R_OK) != 0) {
        snprintf(tmp, sizeof(tmp), "%s.raw", cp);
        if (store_download_with_fallback_ex(url, tmp, 512u * 1024u, false, NULL, NULL)) {
            /* Keep PNG with alpha intact when already PNG; downscale otherwise. */
            FILE * f = fopen(tmp, "rb");
            uint8_t sig[8] = {0};
            bool is_png = f && fread(sig, 1, 8, f) == 8 &&
                          sig[0] == 0x89 && sig[1] == 'P' && sig[2] == 'N' && sig[3] == 'G';
            if (f) fclose(f);
            if (is_png) {
                if (rename(tmp, cp) != 0)
                    (void) shelf_image_downscale_to_png(tmp, cp, 84);
            } else {
                (void) shelf_image_downscale_to_png(tmp, cp, 84);
            }
        }
        unlink(tmp);
    }
    if (access(cp, R_OK) == 0 && local_out && cap)
        snprintf(local_out, cap, "%s", cp);
}

/* ---------------- Background Worker: Catalog + Icons ---------------- */

static void * store_fetch_catalog_thread(void * arg)
{
    unsigned int my_gen = (unsigned int) (uintptr_t) arg;
    (void) nice(5);

    char raw_url[512];
    store_catalog_url(raw_url, sizeof(raw_url));

    char cands[6][768];
    int nc = shelf_ui_github_fresh_candidates(raw_url, cands, 6);

    int status = 0;
    char * body = NULL;
    size_t blen = 0;
    bool parsed_ok = false;

    for (int i = 0; i < nc && my_gen == atomic_load(&g_gen); i++) {
        free(body); body = NULL; blen = 0; status = 0;
        shelf_log("store: fetching catalog (%d/%d) %s", i + 1, nc, cands[i]);
        bool ok = shelf_http_call("GET", cands[i], NULL, NULL, 0, 8000, 512u * 1024u,
                                  &status, &body, &blen, NULL, 0);
        if (ok && status == 200 && body && blen > 0) {
            if (parse_catalog_json(body, blen)) {
                parsed_ok = true;
                mkdir_p(g_cache_dir);
                char cpath[640], ctmp[660];
                snprintf(cpath, sizeof(cpath), "%s/catalog.json", g_cache_dir);
                snprintf(ctmp, sizeof(ctmp), "%s.tmp", cpath);
                FILE * cf = fopen(ctmp, "wb");
                if (cf) {
                    fwrite(body, 1, blen, cf);
                    fclose(cf);
                    rename(ctmp, cpath);
                }
                break;
            }
        }
        shelf_log("store: candidate %d/%d failed (status=%d), trying next", i + 1, nc, status);
    }
    free(body);

    /* Fallback to cached catalog or bundled store/index.json when offline */
    if (!parsed_ok) {
        char cpath[640];
        snprintf(cpath, sizeof(cpath), "%s/catalog.json", g_cache_dir);
        if (load_catalog_file(cpath)) {
            parsed_ok = true;
        } else {
            char bundled[640];
            shelf_path(bundled, sizeof(bundled), "/store/index.json");
            if (load_catalog_file(bundled)) parsed_ok = true;
        }
    }

    pthread_mutex_lock(&g_lock);
    g_catalog_loading = false;
    if (!parsed_ok) {
        if (status == 404) {
            snprintf(g_catalog_err, sizeof(g_catalog_err),
                     "商店目录返回 404\n请确认 GitHub 仓库已设为公开，或检查代理设置");
        } else if (status > 0) {
            snprintf(g_catalog_err, sizeof(g_catalog_err),
                     "拉取失败 (HTTP %d)\n可在 设置 > WLAN > WLAN 设置 中切换 GitHub 代理", status);
        } else {
            snprintf(g_catalog_err, sizeof(g_catalog_err),
                     "无法连接到 GitHub\n请检查 WLAN 连接，或在 WLAN 设置中开启 GitHub 代理");
        }
    }
    g_state_seq++;
    int n_apps = parsed_ok ? g_entry_count : 0;
    int n_packs = parsed_ok ? g_pack_count : 0;
    pthread_mutex_unlock(&g_lock);

    mkdir_p(g_cache_dir);
    /* Fetch missing app icons sequentially */
    for (int i = 0; i < n_apps && my_gen == atomic_load(&g_gen); i++) {
        char icon_url[512] = "", local_has[640] = "";
        pthread_mutex_lock(&g_lock);
        if (i < g_entry_count) {
            snprintf(icon_url, sizeof(icon_url), "%s", g_entries[i].icon_url);
            snprintf(local_has, sizeof(local_has), "%s", g_entries[i].icon_local);
        }
        pthread_mutex_unlock(&g_lock);
        if (!icon_url[0] || local_has[0]) continue;
        char got[640] = "";
        cache_download_icon(icon_url, got, sizeof(got));
        if (got[0] && my_gen == atomic_load(&g_gen)) {
            pthread_mutex_lock(&g_lock);
            if (i < g_entry_count) {
                snprintf(g_entries[i].icon_local, sizeof(g_entries[i].icon_local), "%s", got);
                g_state_seq++;
            }
            pthread_mutex_unlock(&g_lock);
        }
    }

    /* Fetch missing icon-pack preview icons sequentially */
    for (int i = 0; i < n_packs && my_gen == atomic_load(&g_gen); i++) {
        for (int k = 0; k < 4 && my_gen == atomic_load(&g_gen); k++) {
            char purl[512] = "", local_has[640] = "";
            pthread_mutex_lock(&g_lock);
            if (i < g_pack_count && k < g_packs[i].preview_count) {
                snprintf(purl, sizeof(purl), "%s", g_packs[i].preview_urls[k]);
                snprintf(local_has, sizeof(local_has), "%s", g_packs[i].preview_local[k]);
            }
            pthread_mutex_unlock(&g_lock);
            if (!purl[0] || local_has[0]) continue;
            char got[640] = "";
            cache_download_icon(purl, got, sizeof(got));
            if (got[0] && my_gen == atomic_load(&g_gen)) {
                pthread_mutex_lock(&g_lock);
                if (i < g_pack_count && k < g_packs[i].preview_count) {
                    snprintf(g_packs[i].preview_local[k], sizeof(g_packs[i].preview_local[k]), "%s", got);
                    g_state_seq++;
                }
                pthread_mutex_unlock(&g_lock);
            }
        }
    }
    return NULL;
}

static void store_start_fetch(void)
{
    pthread_mutex_lock(&g_lock);
    if (g_catalog_loading) {
        pthread_mutex_unlock(&g_lock);
        return;
    }
    g_catalog_loading = true;
    g_catalog_err[0] = '\0';
    g_state_seq++;
    pthread_mutex_unlock(&g_lock);

    unsigned int gen = atomic_load(&g_gen);
    pthread_t th;
    pthread_attr_t attr;
    pthread_attr_init(&attr);
    pthread_attr_setdetachstate(&attr, PTHREAD_CREATE_DETACHED);
    pthread_attr_setstacksize(&attr, 256u * 1024u);
    if (pthread_create(&th, &attr, store_fetch_catalog_thread, (void *) (uintptr_t) gen) != 0) {
        pthread_mutex_lock(&g_lock);
        g_catalog_loading = false;
        g_state_seq++;
        pthread_mutex_unlock(&g_lock);
    }
    pthread_attr_destroy(&attr);
}

/* ---------------- Background Worker: Atomic App & Icon-Pack Installer ---------------- */

typedef struct {
    unsigned int gen;
    bool is_pack;
    bool is_component;
    store_entry_t app;
    store_pack_entry_t pack;
    store_component_t component;
} store_install_job_t;

typedef struct {
    uint64_t base_bytes;
    uint64_t est_total;
    uint64_t last_emit_bytes;
} store_dl_prog_ctx_t;

static void format_byte_progress(char * buf, size_t cap, uint64_t done, uint64_t total)
{
    if (total < 1) total = 1;
    if (done > total) done = total;
    int pct = (int) ((done * 100ull) / total);
    if (total >= 1024ull * 1024ull) {
        snprintf(buf, cap, "%.1f / %.1f MB (%d%%)",
                 (double) done / (1024.0 * 1024.0),
                 (double) total / (1024.0 * 1024.0), pct);
    } else {
        uint64_t dk = (done + 512ull) / 1024ull;
        uint64_t tk = (total + 512ull) / 1024ull;
        if (tk < 1) tk = 1;
        snprintf(buf, cap, "%llu / %llu KB (%d%%)",
                 (unsigned long long) dk, (unsigned long long) tk, pct);
    }
}

static void store_dl_progress_cb(size_t received, size_t file_total, void * user)
{
    store_dl_prog_ctx_t * ctx = (store_dl_prog_ctx_t *) user;
    if (!ctx) return;
    uint64_t cur = ctx->base_bytes + (uint64_t) received;
    uint64_t tot = ctx->est_total;
    if (file_total > 0 && ctx->base_bytes + (uint64_t) file_total > tot)
        tot = ctx->base_bytes + (uint64_t) file_total;
    if (cur > tot) tot = cur;
    /* Throttle UI refreshes to every ~24 KB or file completion */
    if (received < file_total && cur >= ctx->last_emit_bytes &&
        cur - ctx->last_emit_bytes < 24576ull)
        return;
    ctx->last_emit_bytes = cur;

    pthread_mutex_lock(&g_lock);
    g_install_done_bytes = cur;
    if (tot > g_install_total_bytes) g_install_total_bytes = tot;
    format_byte_progress(g_install_status, sizeof(g_install_status),
                         g_install_done_bytes, g_install_total_bytes);
    g_progress_seq++;
    pthread_mutex_unlock(&g_lock);
}

static uint64_t file_actual_bytes(const char * path)
{
    struct stat st;
    if (path && stat(path, &st) == 0 && st.st_size > 0) return (uint64_t) st.st_size;
    return 0;
}

static bool component_path_allowed(const char * id, const char * rel)
{
    if (!id || !rel) return false;
    if (strcmp(id, "video") == 0 && strcmp(rel, "shelf-video") == 0) return true;
    if (strcmp(id, "web") == 0 && strcmp(rel, "shelf-web") == 0) return true;
    return false;
}

static void component_version_path(const char * id, char * out, size_t cap)
{
    char rel[128];
    snprintf(rel, sizeof(rel), "/data/store_components/%s.version", id);
    shelf_path(out, cap, rel);
}

static bool component_version_read(const char * id, char * out, size_t cap)
{
    if (!out || cap == 0) return false;
    out[0] = '\0';
    char path[640];
    component_version_path(id, path, sizeof(path));
    FILE * f = fopen(path, "r");
    if (!f) return false;
    char line[64] = "";
    bool ok = fgets(line, sizeof(line), f) != NULL;
    fclose(f);
    if (!ok) return false;
    char * nl = strpbrk(line, "\r\n");
    if (nl) *nl = '\0';
    if (!line[0]) return false;
    snprintf(out, cap, "%s", line);
    return true;
}

static bool component_version_write(const char * id, const char * ver)
{
    char dir[640], path[640], tmp[660];
    shelf_path(dir, sizeof(dir), "/data/store_components");
    mkdir_p(dir);
    component_version_path(id, path, sizeof(path));
    snprintf(tmp, sizeof(tmp), "%s.tmp", path);
    FILE * f = fopen(tmp, "w");
    if (!f) return false;
    bool ok = fprintf(f, "%s\n", ver) > 0 && fflush(f) == 0;
    int fd = fileno(f);
    if (ok && fd >= 0) fsync(fd);
    if (fclose(f) != 0) ok = false;
    if (!ok || rename(tmp, path) != 0) {
        unlink(tmp);
        return false;
    }
    return true;
}

static void component_current_version(const char * id, char * out, size_t cap)
{
    if (!out || cap == 0) return;
    if (!component_version_read(id, out, cap)) snprintf(out, cap, "1.0");
}

static int store_ver_cmp(const char * a, const char * b)
{
    if (!a) a = "";
    if (!b) b = "";
    if (*a == 'v' || *a == 'V') a++;
    if (*b == 'v' || *b == 'V') b++;
    while (*a || *b) {
        long na = 0, nb = 0;
        while (*a >= '0' && *a <= '9') { na = na * 10 + (*a - '0'); a++; }
        while (*b >= '0' && *b <= '9') { nb = nb * 10 + (*b - '0'); b++; }
        if (na != nb) return na > nb ? 1 : -1;
        while (*a && *a != '.' && !(*a >= '0' && *a <= '9')) a++;
        while (*b && *b != '.' && !(*b >= '0' && *b <= '9')) b++;
        if (*a == '.') a++;
        if (*b == '.') b++;
    }
    return 0;
}

static bool store_ver_gt(const char * remote, const char * installed)
{
    if (!remote || !remote[0] || !installed || !installed[0]) return false;
    return store_ver_cmp(remote, installed) > 0;
}

static bool component_has_update(const store_component_t * c)
{
    if (!c) return false;
    char cur[32] = "";
    component_current_version(c->id, cur, sizeof(cur));
    return store_ver_gt(c->version, cur);
}

static void * store_install_thread(void * arg)
{
    store_install_job_t * job = (store_install_job_t *) arg;
    (void) nice(5);

    bool ok = true;

    if (job->is_component) {
        const store_component_t * c = &job->component;
        uint64_t est_total = 0;
        for (int i = 0; i < c->file_count; i++) est_total += c->files[i].size_bytes;
        if (est_total == 0) est_total = 1024;

        pthread_mutex_lock(&g_lock);
        g_install_done_bytes = 0;
        g_install_total_bytes = est_total;
        format_byte_progress(g_install_status, sizeof(g_install_status), 0, est_total);
        g_progress_seq++;
        pthread_mutex_unlock(&g_lock);

        char tmp_paths[STORE_MAX_FILES][720];
        char dst_paths[STORE_MAX_FILES][720];
        memset(tmp_paths, 0, sizeof(tmp_paths));
        memset(dst_paths, 0, sizeof(dst_paths));
        int prepared = 0;
        uint64_t done_bytes = 0;
        for (int i = 0; i < c->file_count && ok; i++) {
            const store_file_t * f = &c->files[i];
            if (!component_path_allowed(c->id, f->rel_path)) { ok = false; break; }
            char rel[160];
            snprintf(rel, sizeof(rel), "/%s", f->rel_path);
            shelf_path(dst_paths[i], sizeof(dst_paths[i]), rel);
            if (snprintf(tmp_paths[i], sizeof(tmp_paths[i]), "%s.new", dst_paths[i]) >=
                (int) sizeof(tmp_paths[i])) {
                tmp_paths[i][0] = '\0';
                ok = false;
                break;
            }
            unlink(tmp_paths[i]);
            char * slash = strrchr(dst_paths[i], '/');
            if (slash) {
                char dir[720];
                size_t dn = (size_t) (slash - dst_paths[i]);
                if (dn >= sizeof(dir)) { ok = false; break; }
                memcpy(dir, dst_paths[i], dn);
                dir[dn] = '\0';
                mkdir_p(dir);
            }
            store_dl_prog_ctx_t pctx = { done_bytes, est_total, done_bytes };
            bool dl = store_download_with_fallback(f->url, tmp_paths[i],
                                                   32u * 1024u * 1024u,
                                                   store_dl_progress_cb, &pctx);
            if (!dl) { unlink(tmp_paths[i]); ok = false; break; }
            uint64_t got = file_actual_bytes(tmp_paths[i]);
            if (f->size_bytes > 0 && got != f->size_bytes) {
                unlink(tmp_paths[i]);
                ok = false;
                break;
            }
            if (f->is_exec) chmod(tmp_paths[i], 0755);
            done_bytes += got;
            if (done_bytes > est_total) est_total = done_bytes;
            prepared = i + 1;
            pthread_mutex_lock(&g_lock);
            g_install_done_bytes = done_bytes;
            if (est_total > g_install_total_bytes) g_install_total_bytes = est_total;
            format_byte_progress(g_install_status, sizeof(g_install_status),
                                 g_install_done_bytes, g_install_total_bytes);
            g_progress_seq++;
            pthread_mutex_unlock(&g_lock);
        }
        if (ok) {
            for (int i = 0; i < prepared; i++) {
                if (rename(tmp_paths[i], dst_paths[i]) != 0) { ok = false; break; }
            }
            if (ok) ok = component_version_write(c->id, c->version);
            if (ok) sync();
        }
        if (!ok) {
            for (int i = 0; i < c->file_count && tmp_paths[i][0]; i++) unlink(tmp_paths[i]);
        }

        pthread_mutex_lock(&g_lock);
        g_busy_install = false;
        g_install_is_pack = false;
        g_install_id[0] = '\0';
        g_install_status[0] = '\0';
        g_install_done_flag = true;
        g_install_ok_flag = ok;
        g_install_done_was_pack = false;
        snprintf(g_install_toast, sizeof(g_install_toast),
                 ok ? TR("已更新 %s") : TR("安装 %s 失败，请检查网络或代理"), c->name);
        g_state_seq++;
        pthread_mutex_unlock(&g_lock);
    } else if (!job->is_pack) {
        const store_entry_t * e = &job->app;
        uint64_t est_total = 0;
        for (int i = 0; i < e->file_count; i++) est_total += e->files[i].size_bytes;
        if (est_total == 0)
            est_total = (uint64_t) (e->size_kb > 0 ? e->size_kb : 64) * 1024ull;
        est_total += (uint64_t) e->pack_icon_count * 5120ull;

        pthread_mutex_lock(&g_lock);
        g_install_done_bytes = 0;
        g_install_total_bytes = est_total;
        format_byte_progress(g_install_status, sizeof(g_install_status), 0, est_total);
        g_progress_seq++;
        pthread_mutex_unlock(&g_lock);

        char app_rel[96], app_dir[560], stage_dir[600];
        snprintf(app_rel, sizeof(app_rel), "/apps/%s", e->id);
        shelf_path(app_dir, sizeof(app_dir), app_rel);
        snprintf(stage_dir, sizeof(stage_dir), "%s/.staging", app_dir);
        rm_rf(stage_dir);
        mkdir_p(stage_dir);

        uint64_t done_bytes = 0;
        for (int i = 0; i < e->file_count && ok; i++) {
            char dst[700];
            snprintf(dst, sizeof(dst), "%s/%s", stage_dir, e->files[i].rel_path);
            char * slash = strrchr(dst, '/');
            if (slash) { *slash = '\0'; mkdir_p(dst); *slash = '/'; }

            store_dl_prog_ctx_t pctx = { done_bytes, est_total, done_bytes };
            bool dl = store_download_with_fallback(e->files[i].url, dst,
                                                   32u * 1024u * 1024u,
                                                   store_dl_progress_cb, &pctx);
            if (!dl) { ok = false; break; }
            if (e->files[i].is_exec) chmod(dst, 0755);
            done_bytes += file_actual_bytes(dst);
            if (done_bytes > est_total) est_total = done_bytes;
            pthread_mutex_lock(&g_lock);
            g_install_done_bytes = done_bytes;
            if (est_total > g_install_total_bytes) g_install_total_bytes = est_total;
            format_byte_progress(g_install_status, sizeof(g_install_status),
                                 g_install_done_bytes, g_install_total_bytes);
            g_progress_seq++;
            pthread_mutex_unlock(&g_lock);
        }

        if (ok) {
            for (int i = 0; i < e->file_count && ok; i++) {
                char src[700], dst[700];
                snprintf(src, sizeof(src), "%s/%s", stage_dir, e->files[i].rel_path);
                snprintf(dst, sizeof(dst), "%s/%s", app_dir, e->files[i].rel_path);
                char * slash = strrchr(dst, '/');
                if (slash) { *slash = '\0'; mkdir_p(dst); *slash = '/'; }
                if (rename(src, dst) != 0) ok = false;
            }
        }
        rm_rf(stage_dir);

        if (ok) {
            for (int i = 0; i < e->pack_icon_count; i++) {
                char pk_rel[128], pk_dir[560], dst[640], tmp[650];
                snprintf(pk_rel, sizeof(pk_rel), "/icon_packs/%s", e->pack_icons[i].pack);
                shelf_path(pk_dir, sizeof(pk_dir), pk_rel);
                mkdir_p(pk_dir);
                snprintf(dst, sizeof(dst), "%s/%s.png", pk_dir, e->id);
                snprintf(tmp, sizeof(tmp), "%s.tmp", dst);
                store_dl_prog_ctx_t pctx = { done_bytes, est_total, done_bytes };
                bool dl = store_download_with_fallback(e->pack_icons[i].url, tmp,
                                                       512u * 1024u,
                                                       store_dl_progress_cb, &pctx);
                if (dl) {
                    done_bytes += file_actual_bytes(tmp);
                    rename(tmp, dst);
                } else {
                    unlink(tmp);
                }
            }
            sync();
        }

        pthread_mutex_lock(&g_lock);
        g_busy_install = false;
        g_install_is_pack = false;
        g_install_id[0] = '\0';
        g_install_status[0] = '\0';
        g_install_done_flag = true;
        g_install_ok_flag = ok;
        g_install_done_was_pack = false;
        snprintf(g_install_toast, sizeof(g_install_toast),
                 ok ? TR("已安装 %s，桌面图标已更新") : TR("安装 %s 失败，请检查网络或代理"),
                 e->name);
        g_state_seq++;
        pthread_mutex_unlock(&g_lock);
    } else {
        const store_pack_entry_t * p = &job->pack;
        uint64_t est_total = 0;
        for (int i = 0; i < p->file_count; i++) est_total += p->files[i].size_bytes;
        if (est_total == 0)
            est_total = (uint64_t) (p->size_kb > 0 ? p->size_kb : 64) * 1024ull;

        pthread_mutex_lock(&g_lock);
        g_install_done_bytes = 0;
        g_install_total_bytes = est_total;
        format_byte_progress(g_install_status, sizeof(g_install_status), 0, est_total);
        g_progress_seq++;
        pthread_mutex_unlock(&g_lock);

        char pk_rel[96], pk_dir[560], stage_dir[600];
        snprintf(pk_rel, sizeof(pk_rel), "/icon_packs/%s", p->id);
        shelf_path(pk_dir, sizeof(pk_dir), pk_rel);
        snprintf(stage_dir, sizeof(stage_dir), "%s/.staging", pk_dir);
        rm_rf(stage_dir);
        mkdir_p(stage_dir);

        uint64_t done_bytes = 0;
        for (int i = 0; i < p->file_count && ok; i++) {
            char dst[700];
            snprintf(dst, sizeof(dst), "%s/%s", stage_dir, p->files[i].rel_path);
            char * slash = strrchr(dst, '/');
            if (slash) { *slash = '\0'; mkdir_p(dst); *slash = '/'; }

            store_dl_prog_ctx_t pctx = { done_bytes, est_total, done_bytes };
            bool dl = store_download_with_fallback(p->files[i].url, dst,
                                                   2u * 1024u * 1024u,
                                                   store_dl_progress_cb, &pctx);
            if (!dl) { ok = false; break; }
            done_bytes += file_actual_bytes(dst);
            if (done_bytes > est_total) est_total = done_bytes;
            pthread_mutex_lock(&g_lock);
            g_install_done_bytes = done_bytes;
            if (est_total > g_install_total_bytes) g_install_total_bytes = est_total;
            format_byte_progress(g_install_status, sizeof(g_install_status),
                                 g_install_done_bytes, g_install_total_bytes);
            g_progress_seq++;
            pthread_mutex_unlock(&g_lock);
        }

        if (ok) {
            for (int i = 0; i < p->file_count && ok; i++) {
                char src[700], dst[700];
                snprintf(src, sizeof(src), "%s/%s", stage_dir, p->files[i].rel_path);
                snprintf(dst, sizeof(dst), "%s/%s", pk_dir, p->files[i].rel_path);
                if (rename(src, dst) != 0) ok = false;
            }
            sync();
        }
        rm_rf(stage_dir);

        pthread_mutex_lock(&g_lock);
        g_busy_install = false;
        g_install_is_pack = false;
        g_install_id[0] = '\0';
        g_install_status[0] = '\0';
        g_install_done_flag = true;
        g_install_ok_flag = ok;
        g_install_done_was_pack = true;
        snprintf(g_install_toast, sizeof(g_install_toast),
                 ok ? TR("图标包「%s」已安装，可点击立即应用") : TR("下载图标包「%s」失败"),
                 p->name);
        g_state_seq++;
        pthread_mutex_unlock(&g_lock);
    }

    free(job);
    return NULL;
}

static bool store_start_install_app(int idx)
{
    pthread_mutex_lock(&g_lock);
    if (g_busy_install || idx < 0 || idx >= g_entry_count) {
        pthread_mutex_unlock(&g_lock);
        return false;
    }
    store_install_job_t * job = (store_install_job_t *) calloc(1, sizeof(*job));
    if (!job) { pthread_mutex_unlock(&g_lock); return false; }
    job->gen = atomic_load(&g_gen);
    job->is_pack = false;
    job->app = g_entries[idx];
    g_busy_install = true;
    g_install_is_pack = false;
    snprintf(g_install_id, sizeof(g_install_id), "%s", job->app.id);
    g_install_done_bytes = 0;
    g_install_total_bytes = (uint64_t) (job->app.size_kb > 0 ? job->app.size_kb : 64) * 1024ull;
    snprintf(g_install_status, sizeof(g_install_status), "%s", TR("准备下载…"));
    g_state_seq++;
    pthread_mutex_unlock(&g_lock);

    pthread_t th;
    pthread_attr_t attr;
    pthread_attr_init(&attr);
    pthread_attr_setdetachstate(&attr, PTHREAD_CREATE_DETACHED);
    pthread_attr_setstacksize(&attr, 256u * 1024u);
    if (pthread_create(&th, &attr, store_install_thread, job) != 0) {
        free(job);
        pthread_mutex_lock(&g_lock);
        g_busy_install = false;
        g_install_id[0] = '\0';
        g_state_seq++;
        pthread_mutex_unlock(&g_lock);
        pthread_attr_destroy(&attr);
        return false;
    }
    pthread_attr_destroy(&attr);
    return true;
}

static bool store_start_install_pack(int idx)
{
    pthread_mutex_lock(&g_lock);
    if (g_busy_install || idx < 0 || idx >= g_pack_count) {
        pthread_mutex_unlock(&g_lock);
        return false;
    }
    store_install_job_t * job = (store_install_job_t *) calloc(1, sizeof(*job));
    if (!job) { pthread_mutex_unlock(&g_lock); return false; }
    job->gen = atomic_load(&g_gen);
    job->is_pack = true;
    job->pack = g_packs[idx];
    g_busy_install = true;
    g_install_is_pack = true;
    snprintf(g_install_id, sizeof(g_install_id), "%s", job->pack.id);
    g_install_done_bytes = 0;
    g_install_total_bytes = (uint64_t) (job->pack.size_kb > 0 ? job->pack.size_kb : 64) * 1024ull;
    snprintf(g_install_status, sizeof(g_install_status), "%s", TR("准备下载图标包…"));
    g_state_seq++;
    pthread_mutex_unlock(&g_lock);

    pthread_t th;
    pthread_attr_t attr;
    pthread_attr_init(&attr);
    pthread_attr_setdetachstate(&attr, PTHREAD_CREATE_DETACHED);
    pthread_attr_setstacksize(&attr, 256u * 1024u);
    if (pthread_create(&th, &attr, store_install_thread, job) != 0) {
        free(job);
        pthread_mutex_lock(&g_lock);
        g_busy_install = false;
        g_install_id[0] = '\0';
        g_state_seq++;
        pthread_mutex_unlock(&g_lock);
        pthread_attr_destroy(&attr);
        return false;
    }
    pthread_attr_destroy(&attr);
    return true;
}

static bool store_start_install_component(int idx)
{
    pthread_mutex_lock(&g_lock);
    if (g_busy_install || idx < 0 || idx >= g_component_count) {
        pthread_mutex_unlock(&g_lock);
        return false;
    }
    store_install_job_t * job = (store_install_job_t *) calloc(1, sizeof(*job));
    if (!job) { pthread_mutex_unlock(&g_lock); return false; }
    job->gen = atomic_load(&g_gen);
    job->is_pack = false;
    job->is_component = true;
    job->component = g_components[idx];
    uint64_t total = 0;
    for (int i = 0; i < job->component.file_count; i++)
        total += job->component.files[i].size_bytes;
    if (total == 0) total = 1024;
    g_busy_install = true;
    g_install_is_pack = false;
    snprintf(g_install_id, sizeof(g_install_id), "%s", job->component.id);
    g_install_done_bytes = 0;
    g_install_total_bytes = total;
    snprintf(g_install_status, sizeof(g_install_status), "%s", TR("准备下载…"));
    g_state_seq++;
    pthread_mutex_unlock(&g_lock);

    pthread_t th;
    pthread_attr_t attr;
    pthread_attr_init(&attr);
    pthread_attr_setdetachstate(&attr, PTHREAD_CREATE_DETACHED);
    pthread_attr_setstacksize(&attr, 256u * 1024u);
    if (pthread_create(&th, &attr, store_install_thread, job) != 0) {
        free(job);
        pthread_mutex_lock(&g_lock);
        g_busy_install = false;
        g_install_id[0] = '\0';
        g_state_seq++;
        pthread_mutex_unlock(&g_lock);
        pthread_attr_destroy(&attr);
        return false;
    }
    pthread_attr_destroy(&attr);
    return true;
}

/* ---------------- Update Count & Batch Update Helper ---------------- */

static int count_available_updates(const store_entry_t * apps, int n_apps,
                                   const store_pack_entry_t * packs, int n_packs,
                                   const store_component_t * comps, int n_comps)
{
    int u = 0;
    for (int i = 0; i < n_apps; i++) {
        int idx = shelf_app_find(apps[i].id);
        if (idx >= 0 && store_ver_gt(apps[i].version, g_apps[idx].version))
            u++;
    }
    for (int i = 0; i < n_packs; i++) {
        char nm[64], ver[32];
        if (read_installed_pack_meta(packs[i].id, nm, sizeof(nm), ver, sizeof(ver)) &&
            store_ver_gt(packs[i].version, ver))
            u++;
    }
    for (int i = 0; i < n_comps; i++)
        if (component_has_update(&comps[i])) u++;
    return u;
}

static bool kick_next_batch_update(void)
{
    int app_idx = -1, pack_idx = -1, comp_idx = -1;
    pthread_mutex_lock(&g_lock);
    if (!g_busy_install) {
        for (int i = 0; i < g_entry_count; i++) {
            int idx = shelf_app_find(g_entries[i].id);
            if (idx >= 0 && store_ver_gt(g_entries[i].version, g_apps[idx].version)) {
                app_idx = i;
                break;
            }
        }
        if (app_idx < 0) {
            for (int i = 0; i < g_pack_count; i++) {
                char nm[64], ver[32];
                if (read_installed_pack_meta(g_packs[i].id, nm, sizeof(nm), ver, sizeof(ver)) &&
                    store_ver_gt(g_packs[i].version, ver)) {
                    pack_idx = i;
                    break;
                }
            }
        }
        if (app_idx < 0 && pack_idx < 0) {
            for (int i = 0; i < g_component_count; i++) {
                if (component_has_update(&g_components[i])) {
                    comp_idx = i;
                    break;
                }
            }
        }
    }
    pthread_mutex_unlock(&g_lock);
    if (app_idx >= 0) return store_start_install_app(app_idx);
    if (pack_idx >= 0) return store_start_install_pack(pack_idx);
    if (comp_idx >= 0) return store_start_install_component(comp_idx);
    return false;
}

/* ---------------- UI Helpers & Callbacks ---------------- */

static void render_store_ui(void);

static lv_obj_t * make_obj(lv_obj_t * p, int x, int y, int w, int h)
{
    lv_obj_t * o = lv_obj_create(p);
    lv_obj_remove_style_all(o);
    lv_obj_set_pos(o, x, y);
    lv_obj_set_size(o, w, h);
    lv_obj_clear_flag(o, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_clear_flag(o, LV_OBJ_FLAG_CLICKABLE);
    return o;
}

static void nav_tab_cb(lv_event_t * e)
{
    lv_event_stop_bubbling(e);
    int tab = (int) (intptr_t) lv_event_get_user_data(e);
    if (tab < 0 || tab > 2 || tab == g_cur_tab) return;
    int old = g_cur_tab;
    g_cur_tab = tab;
    if (g_list) lv_obj_scroll_to_y(g_list, 0, LV_ANIM_OFF);
    shelf_tab_transition_prepare(&g_tab_trans, g_page);
    render_store_ui();
    shelf_tab_transition_enter(&g_tab_trans, g_page, tab > old ? 1 : -1);
}

static void refresh_btn_cb(lv_event_t * e)
{
    lv_event_stop_bubbling(e);
    store_start_fetch();
    render_store_ui();
}

static void filter_btn_cb(lv_event_t * e)
{
    lv_event_stop_bubbling(e);
    int idx = (int) (intptr_t) lv_event_get_user_data(e);
    if (idx < 0 || idx > 3) return;
    g_filter_idx = idx;
    render_store_ui();
}

static void open_app_async_cb(void * ud)
{
    char * id = (char *) ud;
    if (id) {
        shelf_ui_switch_app(id);
        free(id);
    }
}

static void open_wifi_settings_async_cb(void * ud)
{
    (void) ud;
    shelf_settings_open_page("wifi-settings");
    shelf_ui_switch_app("settings");
}

static void proxy_row_cb(lv_event_t * e)
{
    lv_event_stop_bubbling(e);
    lv_async_call(open_wifi_settings_async_cb, NULL);
}

static void card_app_toggle_cb(lv_event_t * e)
{
    lv_event_stop_bubbling(e);
    int idx = (int) (intptr_t) lv_event_get_user_data(e);
    char id[33] = "";
    pthread_mutex_lock(&g_lock);
    if (idx >= 0 && idx < g_entry_count)
        snprintf(id, sizeof(id), "%s", g_entries[idx].id);
    pthread_mutex_unlock(&g_lock);
    if (!id[0]) return;
    if (strcmp(g_expanded_app_id, id) == 0) g_expanded_app_id[0] = '\0';
    else snprintf(g_expanded_app_id, sizeof(g_expanded_app_id), "%s", id);
    render_store_ui();
}

static void card_install_app_cb(lv_event_t * e)
{
    lv_event_stop_bubbling(e);
    int idx = (int) (intptr_t) lv_event_get_user_data(e);
    g_batch_updating = false;
    g_update_success_count = 0;
    store_start_install_app(idx);
    render_store_ui();
}

static void card_open_app_cb(lv_event_t * e)
{
    lv_event_stop_bubbling(e);
    int idx = (int) (intptr_t) lv_event_get_user_data(e);
    char id[33] = "";
    pthread_mutex_lock(&g_lock);
    if (idx >= 0 && idx < g_entry_count) snprintf(id, sizeof(id), "%s", g_entries[idx].id);
    pthread_mutex_unlock(&g_lock);
    if (id[0]) lv_async_call(open_app_async_cb, strdup(id));
}

static void card_install_pack_cb(lv_event_t * e)
{
    lv_event_stop_bubbling(e);
    int idx = (int) (intptr_t) lv_event_get_user_data(e);
    g_batch_updating = false;
    g_update_success_count = 0;
    store_start_install_pack(idx);
    render_store_ui();
}

static void card_install_component_cb(lv_event_t * e)
{
    lv_event_stop_bubbling(e);
    int idx = (int) (intptr_t) lv_event_get_user_data(e);
    g_batch_updating = false;
    g_update_success_count = 0;
    store_start_install_component(idx);
    render_store_ui();
}

static void card_apply_pack_cb(lv_event_t * e)
{
    lv_event_stop_bubbling(e);
    int idx = (int) (intptr_t) lv_event_get_user_data(e);
    char id[33] = "", name[65] = "";
    pthread_mutex_lock(&g_lock);
    if (idx >= 0 && idx < g_pack_count) {
        snprintf(id, sizeof(id), "%s", g_packs[idx].id);
        snprintf(name, sizeof(name), "%s", g_packs[idx].name);
    }
    pthread_mutex_unlock(&g_lock);
    if (!id[0]) return;
    shelf_ui_set_icon_pack(id);
    shelf_ui_refresh_icons();
    char msg[96];
    snprintf(msg, sizeof(msg), TR("已应用图标主题「%s」"), name);
    shelf_ui_toast(msg, 1800);
    render_store_ui();
}

static void update_all_cb(lv_event_t * e)
{
    lv_event_stop_bubbling(e);
    g_batch_updating = true;
    g_update_success_count = 0;
    if (!kick_next_batch_update()) {
        g_batch_updating = false;
        shelf_ui_toast(TR("所有项目均已是最新版本"), 1600);
    }
    render_store_ui();
}

static void auto_check_toggle_cb(lv_event_t * e)
{
    lv_event_stop_bubbling(e);
    shelf_ui_set_store_auto_check(!shelf_ui_store_auto_check());
    render_store_ui();
}

/* ---------------- Uninstall Confirmation Modal ---------------- */

static void confirm_cancel_cb(lv_event_t * e)
{
    lv_event_stop_bubbling(e);
    if (g_confirm_modal) {
        lv_obj_delete(g_confirm_modal);
        g_confirm_modal = NULL;
    }
    g_confirm_uninst_id[0] = '\0';
}

static void confirm_uninstall_cb(lv_event_t * e)
{
    lv_event_stop_bubbling(e);
    char id[33];
    bool is_pack = g_confirm_is_pack;
    snprintf(id, sizeof(id), "%s", g_confirm_uninst_id);
    if (g_confirm_modal) {
        lv_obj_delete(g_confirm_modal);
        g_confirm_modal = NULL;
    }
    g_confirm_uninst_id[0] = '\0';
    if (!safe_id(id)) return;

    if (is_pack) {
        if (is_builtin_icon_pack(id)) return;
        const char * cur = shelf_ui_icon_pack();
        bool was_active = cur && strcmp(cur, id) == 0;
        if (was_active) shelf_ui_set_icon_pack("m3_tonal");
        char rel[96], dir[560];
        snprintf(rel, sizeof(rel), "/icon_packs/%s", id);
        shelf_path(dir, sizeof(dir), rel);
        rm_rf(dir);
        sync();
        if (was_active) shelf_ui_refresh_icons();
        shelf_ui_toast(TR("图标包已卸载"), 1600);
    } else {
        if (!shelf_app_uninstall(id)) return;
        shelf_ui_toast(TR("应用已卸载"), 1600);
    }
    render_store_ui();
}

static void show_uninstall_modal(const char * id, const char * name, bool is_pack)
{
    if (!id || !id[0] || !g_root) return;
    if (g_confirm_modal) lv_obj_delete(g_confirm_modal);
    g_confirm_is_pack = is_pack;
    snprintf(g_confirm_uninst_id, sizeof(g_confirm_uninst_id), "%s", id);

    g_confirm_modal = make_obj(g_root, 0, 0, SHELF_W, SHELF_H);
    lv_obj_add_flag(g_confirm_modal, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(g_confirm_modal, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_set_style_bg_color(g_confirm_modal, lv_color_hex(0x000000), 0);
    lv_obj_set_style_bg_opa(g_confirm_modal, 120, 0);
    lv_obj_add_event_cb(g_confirm_modal, confirm_cancel_cb, LV_EVENT_SHORT_CLICKED, NULL);

    lv_obj_t * dlg = make_obj(g_confirm_modal, 44, 276, 392, 224);
    lv_obj_add_flag(dlg, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_bg_color(dlg, lv_color_hex(shelf_ui_dark_mode() ? 0x24202E : 0xFFFFFF), 0);
    lv_obj_set_style_bg_opa(dlg, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(dlg, 28, 0);

    lv_obj_t * tl = lv_label_create(dlg);
    lv_label_set_text_fmt(tl, TR("卸载「%s」？"), name && name[0] ? name : id);
    lv_obj_set_style_text_font(tl, g_font_24 ? g_font_24 : g_font_18, 0);
    lv_obj_set_style_text_color(tl, lv_color_hex(ST_INK()), 0);
    lv_obj_set_pos(tl, 24, 26);

    lv_obj_t * sub = lv_label_create(dlg);
    lv_label_set_text(sub, is_pack
        ? TR("将删除该图标包文件；若当前正在使用，将自动切换回系统默认图标包。")
        : TR("将删除该应用并从桌面移除图标，已保存的本地存档与账号数据不会丢失。"));
    lv_obj_set_style_text_font(sub, g_font_14, 0);
    lv_label_set_long_mode(sub, LV_LABEL_LONG_MODE_WRAP);
    lv_obj_set_style_text_color(sub, lv_color_hex(ST_MUTED()), 0);
    lv_obj_set_pos(sub, 24, 68);
    lv_obj_set_width(sub, 344);

    lv_obj_t * cancel = make_obj(dlg, 24, 156, 164, 46);
    lv_obj_add_flag(cancel, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_bg_color(cancel, lv_color_hex(ST_SURF()), 0);
    lv_obj_set_style_bg_opa(cancel, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(cancel, 23, 0);
    lv_obj_add_event_cb(cancel, confirm_cancel_cb, LV_EVENT_SHORT_CLICKED, NULL);
    lv_obj_t * cl = lv_label_create(cancel);
    lv_label_set_text(cl, TR("取消"));
    lv_obj_set_style_text_font(cl, g_font_18 ? g_font_18 : g_font_14, 0);
    lv_obj_set_style_text_color(cl, lv_color_hex(ST_SUB()), 0);
    lv_obj_center(cl);

    lv_obj_t * ok = make_obj(dlg, 204, 156, 164, 46);
    lv_obj_add_flag(ok, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_bg_color(ok, lv_color_hex(0xDC362E), 0);
    lv_obj_set_style_bg_opa(ok, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(ok, 23, 0);
    lv_obj_add_event_cb(ok, confirm_uninstall_cb, LV_EVENT_SHORT_CLICKED, NULL);
    lv_obj_t * ol = lv_label_create(ok);
    lv_label_set_text(ol, TR("卸载"));
    lv_obj_set_style_text_font(ol, g_font_18 ? g_font_18 : g_font_14, 0);
    lv_obj_set_style_text_color(ol, lv_color_white(), 0);
    lv_obj_center(ol);

    shelf_ui_raise_home_bar();
}

static void card_uninstall_app_cb(lv_event_t * e)
{
    lv_event_stop_bubbling(e);
    int idx = (int) (intptr_t) lv_event_get_user_data(e);
    char id[33] = "", name[65] = "";
    pthread_mutex_lock(&g_lock);
    if (idx >= 0 && idx < g_entry_count) {
        snprintf(id, sizeof(id), "%s", g_entries[idx].id);
        snprintf(name, sizeof(name), "%s", g_entries[idx].name);
    }
    pthread_mutex_unlock(&g_lock);
    show_uninstall_modal(id, name, false);
}

static void card_uninstall_pack_cb(lv_event_t * e)
{
    lv_event_stop_bubbling(e);
    int idx = (int) (intptr_t) lv_event_get_user_data(e);
    char id[33] = "", name[65] = "";
    pthread_mutex_lock(&g_lock);
    if (idx >= 0 && idx < g_pack_count) {
        snprintf(id, sizeof(id), "%s", g_packs[idx].id);
        snprintf(name, sizeof(name), "%s", g_packs[idx].name);
    }
    pthread_mutex_unlock(&g_lock);
    show_uninstall_modal(id, name, true);
}

static void opt_uninstall_app_cb(lv_event_t * e)
{
    lv_event_stop_bubbling(e);
    int idx = (int) (intptr_t) lv_event_get_user_data(e);
    if (idx < 0 || idx >= g_app_count) return;
    show_uninstall_modal(g_apps[idx].id, g_apps[idx].name, false);
}

static char g_opt_pack_ids[STORE_MAX_PACKS][33];
static char g_opt_pack_names[STORE_MAX_PACKS][65];
static int g_opt_pack_count;

static void opt_uninstall_pack_cb(lv_event_t * e)
{
    lv_event_stop_bubbling(e);
    int idx = (int) (intptr_t) lv_event_get_user_data(e);
    if (idx < 0 || idx >= g_opt_pack_count) return;
    show_uninstall_modal(g_opt_pack_ids[idx], g_opt_pack_names[idx], true);
}

/* ---------------- Tab Renderers ---------------- */

static void render_loading_or_error(bool loading, const char * err)
{
    if (loading) {
        lv_obj_t * sp = lv_spinner_create(g_list);
        lv_spinner_set_anim_params(sp, 900, 240);
        lv_obj_set_size(sp, 44, 44);
        lv_obj_set_style_arc_width(sp, 4, LV_PART_MAIN);
        lv_obj_set_style_arc_width(sp, 4, LV_PART_INDICATOR);
        lv_obj_set_style_arc_color(sp, lv_color_hex(ST_SEL()), LV_PART_MAIN);
        lv_obj_set_style_arc_color(sp, lv_color_hex(ST_PRI()), LV_PART_INDICATOR);
        lv_obj_set_pos(sp, 218, 150);
        lv_obj_t * lb = lv_label_create(g_list);
        lv_label_set_text(lb, TR("正在从 GitHub 获取商店目录…"));
        lv_obj_set_style_text_font(lb, g_font_18 ? g_font_18 : g_font_14, 0);
        lv_obj_set_style_text_color(lb, lv_color_hex(ST_MUTED()), 0);
        lv_obj_set_style_text_align(lb, LV_TEXT_ALIGN_CENTER, 0);
        lv_obj_set_pos(lb, 24, 212);
        lv_obj_set_width(lb, 432);
        return;
    }

    lv_obj_t * card = make_obj(g_list, 22, 60, 436, 220);
    lv_obj_set_style_bg_color(card, lv_color_hex(ST_CARD()), 0);
    lv_obj_set_style_bg_opa(card, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(card, 24, 0);
    lv_obj_t * msg = lv_label_create(card);
    lv_label_set_text(msg, err && err[0] ? err : TR("尚未加载商店目录，点击下方按钮获取"));
    lv_obj_set_style_text_font(msg, g_font_14, 0);
    lv_label_set_long_mode(msg, LV_LABEL_LONG_MODE_WRAP);
    lv_obj_set_style_text_align(msg, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_style_text_color(msg, lv_color_hex(ST_MUTED()), 0);
    lv_obj_set_pos(msg, 22, 36);
    lv_obj_set_width(msg, 392);

    lv_obj_t * retry = make_obj(card, 138, 144, 160, 46);
    lv_obj_add_flag(retry, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_bg_color(retry, lv_color_hex(ST_PRI()), 0);
    lv_obj_set_style_bg_opa(retry, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(retry, 23, 0);
    lv_obj_add_event_cb(retry, refresh_btn_cb, LV_EVENT_SHORT_CLICKED, NULL);
    lv_obj_t * rl = lv_label_create(retry);
    lv_label_set_text(rl, TR("刷新目录"));
    lv_obj_set_style_text_font(rl, g_font_18 ? g_font_18 : g_font_14, 0);
    lv_obj_set_style_text_color(rl, lv_color_white(), 0);
    lv_obj_center(rl);
}

static void render_progress_bar(lv_obj_t * card, int y,
                                uint64_t done_bytes, uint64_t total_bytes,
                                const char * status)
{
    lv_obj_t * track = make_obj(card, 18, y, 250, 8);
    lv_obj_set_style_bg_color(track, lv_color_hex(ST_SEL()), 0);
    lv_obj_set_style_bg_opa(track, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(track, 4, 0);
    uint64_t denom = total_bytes > 0 ? total_bytes : 1;
    uint64_t num = done_bytes > denom ? denom : done_bytes;
    int pct_w = (int) ((num * 250ull) / denom);
    if (pct_w < 16) pct_w = 16;
    if (pct_w > 250) pct_w = 250;
    lv_obj_t * fill = make_obj(track, 0, 0, pct_w, 8);
    lv_obj_set_style_bg_color(fill, lv_color_hex(ST_PRI()), 0);
    lv_obj_set_style_bg_opa(fill, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(fill, 4, 0);
    g_prog_fill = fill;

    lv_obj_t * sl = lv_label_create(card);
    g_prog_lbl = sl;
    lv_label_set_text(sl, status && status[0] ? status : TR("正在安装…"));
    lv_obj_set_style_text_font(sl, g_font_12 ? g_font_12 : g_font_14, 0);
    lv_obj_set_style_text_color(sl, lv_color_hex(ST_PRI()), 0);
    lv_obj_set_pos(sl, 18, y + 14);

    lv_obj_t * sp = lv_spinner_create(card);
    lv_spinner_set_anim_params(sp, 900, 240);
    lv_obj_set_size(sp, 30, 30);
    lv_obj_set_style_arc_width(sp, 3, LV_PART_MAIN);
    lv_obj_set_style_arc_width(sp, 3, LV_PART_INDICATOR);
    lv_obj_set_style_arc_color(sp, lv_color_hex(ST_SEL()), LV_PART_MAIN);
    lv_obj_set_style_arc_color(sp, lv_color_hex(ST_PRI()), LV_PART_INDICATOR);
    lv_obj_set_pos(sp, 384, y - 2);
}

static void update_progress_widgets_inplace(void)
{
    if (!g_open || !g_list) return;
    uint64_t done = 0, total = 1;
    char status[96] = "";
    pthread_mutex_lock(&g_lock);
    done = g_install_done_bytes;
    total = g_install_total_bytes > 0 ? g_install_total_bytes : 1;
    snprintf(status, sizeof(status), "%s", g_install_status);
    g_ui_progress_seq = g_progress_seq;
    pthread_mutex_unlock(&g_lock);
    if (done > total) done = total;
    int pct_w = (int) ((done * 250ull) / total);
    if (pct_w < 16) pct_w = 16;
    if (pct_w > 250) pct_w = 250;
    if (g_prog_fill) lv_obj_set_width(g_prog_fill, pct_w);
    if (g_prog_lbl) lv_label_set_text(g_prog_lbl, status[0] ? status : TR("正在安装…"));
}

static void render_apps_tab(const store_entry_t * snap, int count,
                            bool loading, const char * err,
                            bool busy_inst, bool inst_is_pack, const char * inst_id,
                            uint64_t inst_done_b, uint64_t inst_total_b, const char * inst_status)
{
    if (count == 0) {
        render_loading_or_error(loading, err);
        return;
    }

    int y = 6;
    int shown = 0;
    for (int i = 0; i < count; i++) {
        const store_entry_t * e = &snap[i];
        int installed_idx = shelf_app_find(e->id);
        bool installed = (installed_idx >= 0);
        bool is_mini = (strcmp(e->type, "miniapp") == 0);
        bool has_update = installed && store_ver_gt(e->version, g_apps[installed_idx].version);

        if (g_filter_idx == 1 && !installed) continue;
        if (g_filter_idx == 2 && !is_mini) continue;
        if (g_filter_idx == 3 && is_mini) continue;

        bool installing_me = busy_inst && !inst_is_pack && strcmp(inst_id, e->id) == 0;
        bool expanded = g_expanded_app_id[0] && strcmp(g_expanded_app_id, e->id) == 0;
        lv_obj_t * card = make_obj(g_list, 22, y, 436, 174);
        lv_obj_set_style_bg_color(card, lv_color_hex(ST_CARD()), 0);
        lv_obj_set_style_bg_opa(card, LV_OPA_COVER, 0);
        lv_obj_set_style_radius(card, 24, 0);
        lv_obj_add_flag(card, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_add_event_cb(card, card_app_toggle_cb, LV_EVENT_SHORT_CLICKED,
                            (void *) (intptr_t) i);

        lv_obj_t * icon_box = make_obj(card, 18, 18, 62, 62);
        lv_obj_set_style_bg_color(icon_box, lv_color_hex(e->color), 0);
        lv_obj_set_style_bg_opa(icon_box, LV_OPA_COVER, 0);
        lv_obj_set_style_radius(icon_box, 16, 0);
        lv_obj_set_style_clip_corner(icon_box, true, 0);
        if (!place_decoded_img(icon_box, e->icon_local, 62, 62)) {
            lv_obj_t * gl = lv_label_create(icon_box);
            char first[8] = "A";
            if (e->name[0]) {
                unsigned char c = (unsigned char) e->name[0];
                int n = (c & 0xE0) == 0xC0 ? 2 : ((c & 0xF0) == 0xE0 ? 3 : ((c & 0xF8) == 0xF0 ? 4 : 1));
                memcpy(first, e->name, (size_t) n);
                first[n] = '\0';
            }
            lv_label_set_text(gl, first);
            lv_obj_set_style_text_font(gl, g_font_24 ? g_font_24 : g_font_18, 0);
            lv_obj_set_style_text_color(gl, lv_color_white(), 0);
            lv_obj_center(gl);
        }

        const char * disp_name = pick_i18n_field(&e->name_i18n[0][0], sizeof(e->name_i18n[0]),
                                                 shelf_i18n_app_name(e->id, e->name));
        const char * disp_cat = pick_i18n_field(&e->category_i18n[0][0], sizeof(e->category_i18n[0]),
                                                e->category[0] ? TR(e->category) : TR("第三方应用"));
        const char * disp_sum = pick_i18n_field(&e->summary_i18n[0][0], sizeof(e->summary_i18n[0]),
                                                e->summary[0] ? e->summary : TR("R1 Shelf 扩展应用"));

        lv_obj_t * tl = lv_label_create(card);
        lv_label_set_text(tl, disp_name);
        lv_obj_set_style_text_font(tl, g_font_24 ? g_font_24 : g_font_18, 0);
        lv_label_set_long_mode(tl, LV_LABEL_LONG_MODE_DOTS);
        lv_obj_set_style_text_color(tl, lv_color_hex(ST_INK()), 0);
        lv_obj_set_pos(tl, 94, 18);
        lv_obj_set_size(tl, 230, 30);

        lv_obj_t * badge = make_obj(card, 330, 20, 88, 26);
        lv_obj_set_style_bg_color(badge, lv_color_hex(is_mini ? ST_MINI_BG() : ST_NAT_BG()), 0);
        lv_obj_set_style_bg_opa(badge, LV_OPA_COVER, 0);
        lv_obj_set_style_radius(badge, 13, 0);
        lv_obj_t * bl = lv_label_create(badge);
        lv_label_set_text(bl, is_mini ? "Mini-App" : TR("原生 ELF"));
        lv_obj_set_style_text_font(bl, g_font_12 ? g_font_12 : g_font_14, 0);
        lv_obj_set_style_text_color(bl, lv_color_hex(is_mini ? ST_MINI_FG() : ST_NAT_FG()), 0);
        lv_obj_center(bl);

        lv_obj_t * ml = lv_label_create(card);
        char mbuf[96];
        if (e->size_kb >= 1024)
            snprintf(mbuf, sizeof(mbuf), "v%s  %.1f MB  %s",
                     e->version, (double) e->size_kb / 1024.0, disp_cat);
        else
            snprintf(mbuf, sizeof(mbuf), "v%s  %d KB  %s",
                     e->version, e->size_kb > 0 ? e->size_kb : 16, disp_cat);
        lv_label_set_text(ml, mbuf);
        lv_obj_set_style_text_font(ml, g_font_14, 0);
        lv_obj_set_style_text_color(ml, lv_color_hex(ST_MUTED()), 0);
        lv_obj_set_pos(ml, 94, 52);

        lv_obj_t * sum = lv_label_create(card);
        lv_label_set_text(sum, disp_sum);
        lv_obj_set_style_text_font(sum, g_font_14, 0);
        lv_obj_set_style_text_color(sum, lv_color_hex(ST_SUB()), 0);
        lv_obj_set_pos(sum, 18, 86);
        int sum_h = 30;
        if (expanded) {
            lv_label_set_long_mode(sum, LV_LABEL_LONG_MODE_WRAP);
            lv_obj_set_width(sum, 400);
            lv_obj_set_height(sum, LV_SIZE_CONTENT);
            lv_obj_update_layout(sum);
            sum_h = (int) lv_obj_get_height(sum);
            if (sum_h < 30) sum_h = 30;
        } else {
            lv_label_set_long_mode(sum, LV_LABEL_LONG_MODE_DOTS);
            lv_obj_set_size(sum, 400, 30);
        }
        int action_y = expanded ? (86 + sum_h + 10) : 120;
        int card_h = action_y + 54;
        lv_obj_set_height(card, card_h);

        if (installing_me) {
            render_progress_bar(card, action_y + 8, inst_done_b, inst_total_b, inst_status);
        } else {
            lv_obj_t * au = lv_label_create(card);
            lv_label_set_text(au, e->author[0] ? e->author : "Shelf Community");
            lv_obj_set_style_text_font(au, g_font_12 ? g_font_12 : g_font_14, 0);
            lv_obj_set_style_text_color(au, lv_color_hex(ST_MUTED()), 0);
            lv_obj_set_pos(au, 18, action_y + 14);

            if (installed) {
                lv_obj_t * un = make_obj(card, 220, action_y, 96, 40);
                lv_obj_add_flag(un, LV_OBJ_FLAG_CLICKABLE);
                lv_obj_clear_flag(un, LV_OBJ_FLAG_GESTURE_BUBBLE);
                lv_obj_set_style_bg_color(un, lv_color_hex(ST_ERR_BG()), 0);
                lv_obj_set_style_bg_opa(un, LV_OPA_COVER, 0);
                lv_obj_set_style_radius(un, 20, 0);
                lv_obj_add_event_cb(un, card_uninstall_app_cb, LV_EVENT_SHORT_CLICKED,
                                    (void *) (intptr_t) i);
                lv_obj_t * ul = lv_label_create(un);
                lv_label_set_text(ul, TR("卸载"));
                lv_obj_set_style_text_font(ul, g_font_18 ? g_font_18 : g_font_14, 0);
                lv_obj_set_style_text_color(ul, lv_color_hex(ST_ERR_FG()), 0);
                lv_obj_center(ul);

                lv_obj_t * act = make_obj(card, 326, action_y, 92, 40);
                lv_obj_add_flag(act, LV_OBJ_FLAG_CLICKABLE);
                lv_obj_clear_flag(act, LV_OBJ_FLAG_GESTURE_BUBBLE);
                lv_obj_set_style_bg_color(act, lv_color_hex(ST_PRI()), 0);
                lv_obj_set_style_bg_opa(act, LV_OPA_COVER, 0);
                lv_obj_set_style_radius(act, 20, 0);
                lv_obj_add_event_cb(act, has_update ? card_install_app_cb : card_open_app_cb,
                                    LV_EVENT_SHORT_CLICKED, (void *) (intptr_t) i);
                lv_obj_t * al = lv_label_create(act);
                lv_label_set_text(al, TR(has_update ? "更新" : "打开"));
                lv_obj_set_style_text_font(al, g_font_18 ? g_font_18 : g_font_14, 0);
                lv_obj_set_style_text_color(al, lv_color_white(), 0);
                lv_obj_center(al);
            } else {
                lv_obj_t * ins = make_obj(card, 316, action_y, 102, 40);
                lv_obj_add_flag(ins, LV_OBJ_FLAG_CLICKABLE);
                lv_obj_clear_flag(ins, LV_OBJ_FLAG_GESTURE_BUBBLE);
                lv_obj_set_style_bg_color(ins, lv_color_hex(ST_PRI()), 0);
                lv_obj_set_style_bg_opa(ins, LV_OPA_COVER, 0);
                lv_obj_set_style_radius(ins, 20, 0);
                lv_obj_add_event_cb(ins, card_install_app_cb, LV_EVENT_SHORT_CLICKED,
                                    (void *) (intptr_t) i);
                lv_obj_t * il = lv_label_create(ins);
                lv_label_set_text(il, TR("安装"));
                lv_obj_set_style_text_font(il, g_font_18 ? g_font_18 : g_font_14, 0);
                lv_obj_set_style_text_color(il, lv_color_white(), 0);
                lv_obj_center(il);
            }
        }
        y += card_h + 12;
        shown++;
    }

    if (shown == 0) {
        lv_obj_t * empty = lv_label_create(g_list);
        lv_label_set_text(empty, g_filter_idx == 1 ? TR("暂无已安装的商店应用") : TR("该分类下暂无应用"));
        lv_obj_set_style_text_font(empty, g_font_18 ? g_font_18 : g_font_14, 0);
        lv_obj_set_style_text_color(empty, lv_color_hex(ST_MUTED()), 0);
        lv_obj_set_style_text_align(empty, LV_TEXT_ALIGN_CENTER, 0);
        lv_obj_set_pos(empty, 24, 140);
        lv_obj_set_width(empty, 432);
    } else {
        make_obj(g_list, 0, y, 1, 130);
    }
}

static void render_personalize_tab(const store_pack_entry_t * packs, int count,
                                   bool loading, const char * err,
                                   bool busy_inst, bool inst_is_pack, const char * inst_id,
                                   uint64_t inst_done_b, uint64_t inst_total_b, const char * inst_status)
{
    if (count == 0) {
        render_loading_or_error(loading, err);
        return;
    }

    lv_obj_t * sec = lv_label_create(g_list);
    lv_label_set_text(sec, TR("图标主题包"));
    lv_obj_set_style_text_font(sec, g_font_14, 0);
    lv_obj_set_style_text_color(sec, lv_color_hex(ST_MUTED()), 0);
    lv_obj_set_pos(sec, 28, 6);

    const char * cur_pack = shelf_ui_icon_pack();
    int y = 34;

    for (int i = 0; i < count; i++) {
        const store_pack_entry_t * p = &packs[i];
        char inst_name[64], inst_ver[32];
        bool installed = read_installed_pack_meta(p->id, inst_name, sizeof(inst_name),
                                                  inst_ver, sizeof(inst_ver));
        bool active = installed && cur_pack && strcmp(cur_pack, p->id) == 0;
        bool has_update = installed && store_ver_gt(p->version, inst_ver);
        bool installing_me = busy_inst && inst_is_pack && strcmp(inst_id, p->id) == 0;

        lv_obj_t * card = make_obj(g_list, 22, y, 436, 196);
        lv_obj_set_style_bg_color(card, lv_color_hex(active ? ST_CARD_ACT() : ST_CARD()), 0);
        lv_obj_set_style_bg_opa(card, LV_OPA_COVER, 0);
        lv_obj_set_style_radius(card, 24, 0);
        if (active) {
            lv_obj_set_style_border_width(card, 2, 0);
            lv_obj_set_style_border_color(card, lv_color_hex(ST_PRI()), 0);
        }

        /* 2x2 Miniature 4-Icon Preview Container (84 x 84) */
        lv_obj_t * prev_box = make_obj(card, 18, 18, 84, 84);
        lv_obj_set_style_bg_color(prev_box, lv_color_hex(ST_SURF()), 0);
        lv_obj_set_style_bg_opa(prev_box, LV_OPA_COVER, 0);
        lv_obj_set_style_radius(prev_box, 18, 0);

        static const char * const k_fallback_names[4] = {"music.png", "photos.png", "settings.png", "files.png"};
        for (int k = 0; k < 4; k++) {
            int cx = 7 + (k % 2) * 37;
            int cy = 7 + (k / 2) * 37;
            lv_obj_t * cell = make_obj(prev_box, cx, cy, 33, 33);
            lv_obj_set_style_radius(cell, 8, 0);
            lv_obj_set_style_clip_corner(cell, true, 0);
            const char * img_p = (k < p->preview_count && p->preview_local[k][0]) ? p->preview_local[k] : NULL;
            char inst_p[640] = "";
            if (!img_p && installed) {
                char rel[128];
                snprintf(rel, sizeof(rel), "/icon_packs/%s/%s", p->id, k_fallback_names[k]);
                shelf_path(inst_p, sizeof(inst_p), rel);
                if (access(inst_p, R_OK) == 0) img_p = inst_p;
            }
            if (!place_decoded_img(cell, img_p, 33, 33)) {
                static const uint32_t k_ph[4] = {0xD9CEF0, 0xF3D4DC, 0xDCE3F2, 0xF2E5C7};
                lv_obj_set_style_bg_color(cell, lv_color_hex(k_ph[k]), 0);
                lv_obj_set_style_bg_opa(cell, LV_OPA_COVER, 0);
            }
        }

        /* Name + License Pill + Meta */
        lv_obj_t * tl = lv_label_create(card);
        lv_label_set_text(tl, p->name);
        lv_obj_set_style_text_font(tl, g_font_24 ? g_font_24 : g_font_18, 0);
        lv_label_set_long_mode(tl, LV_LABEL_LONG_MODE_DOTS);
        lv_obj_set_style_text_color(tl, lv_color_hex(ST_INK()), 0);
        lv_obj_set_pos(tl, 116, 18);
        lv_obj_set_size(tl, 220, 30);

        if (p->license[0]) {
            lv_obj_t * lic = make_obj(card, 0, 21, LV_SIZE_CONTENT, 24);
            lv_obj_set_style_bg_color(lic, lv_color_hex(ST_SURF()), 0);
            lv_obj_set_style_bg_opa(lic, LV_OPA_COVER, 0);
            lv_obj_set_style_radius(lic, 12, 0);
            lv_obj_set_style_pad_hor(lic, 10, 0);
            lv_obj_set_style_pad_ver(lic, 4, 0);
            lv_obj_align(lic, LV_ALIGN_TOP_RIGHT, -18, 21);
            lv_obj_t * ll = lv_label_create(lic);
            lv_label_set_text(ll, p->license);
            lv_obj_set_style_text_font(ll, g_font_12 ? g_font_12 : g_font_14, 0);
            lv_obj_set_style_text_color(ll, lv_color_hex(ST_ACC()), 0);
        }

        lv_obj_t * ml = lv_label_create(card);
        char mbuf[96];
        snprintf(mbuf, sizeof(mbuf), "v%s  %d KB  %s",
                 p->version, p->size_kb > 0 ? p->size_kb : 64,
                 p->author[0] ? p->author : "Community");
        lv_label_set_text(ml, mbuf);
        lv_obj_set_style_text_font(ml, g_font_14, 0);
        lv_obj_set_style_text_color(ml, lv_color_hex(ST_MUTED()), 0);
        lv_obj_set_pos(ml, 116, 52);

        const char * disp_psum = pick_i18n_field(&p->summary_i18n[0][0], sizeof(p->summary_i18n[0]),
                                                 p->summary[0] ? p->summary : TR("第三方桌面图标主题包"));
        lv_obj_t * sum = lv_label_create(card);
        lv_label_set_text(sum, disp_psum);
        lv_obj_set_style_text_font(sum, g_font_12 ? g_font_12 : g_font_14, 0);
        lv_label_set_long_mode(sum, LV_LABEL_LONG_MODE_WRAP);
        lv_obj_set_style_text_color(sum, lv_color_hex(ST_SUB()), 0);
        lv_obj_set_pos(sum, 116, 78);
        lv_obj_set_size(sum, 302, 48);

        /* Bottom Action Row */
        if (installing_me) {
            render_progress_bar(card, 146, inst_done_b, inst_total_b, inst_status);
        } else if (installed) {
            lv_obj_t * st_lbl = lv_label_create(card);
            lv_label_set_text(st_lbl, TR(active ? "当前正在使用" : "已安装到本地"));
            lv_obj_set_style_text_font(st_lbl, g_font_14, 0);
            lv_obj_set_style_text_color(st_lbl, lv_color_hex(active ? ST_ACC() : ST_MUTED()), 0);
            lv_obj_set_pos(st_lbl, 18, 150);

            if (!active) {
                lv_obj_t * un = make_obj(card, 220, 140, 96, 40);
                lv_obj_add_flag(un, LV_OBJ_FLAG_CLICKABLE);
                lv_obj_clear_flag(un, LV_OBJ_FLAG_GESTURE_BUBBLE);
                lv_obj_set_style_bg_color(un, lv_color_hex(ST_ERR_BG()), 0);
                lv_obj_set_style_bg_opa(un, LV_OPA_COVER, 0);
                lv_obj_set_style_radius(un, 20, 0);
                lv_obj_add_event_cb(un, card_uninstall_pack_cb, LV_EVENT_SHORT_CLICKED,
                                    (void *) (intptr_t) i);
                lv_obj_t * ul = lv_label_create(un);
                lv_label_set_text(ul, TR("卸载"));
                lv_obj_set_style_text_font(ul, g_font_18 ? g_font_18 : g_font_14, 0);
                lv_obj_set_style_text_color(ul, lv_color_hex(ST_ERR_FG()), 0);
                lv_obj_center(ul);

                lv_obj_t * ap = make_obj(card, 326, 140, 92, 40);
                lv_obj_add_flag(ap, LV_OBJ_FLAG_CLICKABLE);
                lv_obj_clear_flag(ap, LV_OBJ_FLAG_GESTURE_BUBBLE);
                lv_obj_set_style_bg_color(ap, lv_color_hex(ST_PRI()), 0);
                lv_obj_set_style_bg_opa(ap, LV_OPA_COVER, 0);
                lv_obj_set_style_radius(ap, 20, 0);
                lv_obj_add_event_cb(ap, has_update ? card_install_pack_cb : card_apply_pack_cb,
                                    LV_EVENT_SHORT_CLICKED, (void *) (intptr_t) i);
                lv_obj_t * al = lv_label_create(ap);
                lv_label_set_text(al, TR(has_update ? "更新" : "应用主题"));
                lv_obj_set_style_text_font(al, g_font_18 ? g_font_18 : g_font_14, 0);
                lv_obj_set_style_text_color(al, lv_color_white(), 0);
                lv_obj_center(al);
            } else if (has_update) {
                lv_obj_t * up = make_obj(card, 326, 140, 92, 40);
                lv_obj_add_flag(up, LV_OBJ_FLAG_CLICKABLE);
                lv_obj_clear_flag(up, LV_OBJ_FLAG_GESTURE_BUBBLE);
                lv_obj_set_style_bg_color(up, lv_color_hex(ST_PRI()), 0);
                lv_obj_set_style_bg_opa(up, LV_OPA_COVER, 0);
                lv_obj_set_style_radius(up, 20, 0);
                lv_obj_add_event_cb(up, card_install_pack_cb, LV_EVENT_SHORT_CLICKED,
                                    (void *) (intptr_t) i);
                lv_obj_t * al = lv_label_create(up);
                lv_label_set_text(al, TR("更新"));
                lv_obj_set_style_text_font(al, g_font_18 ? g_font_18 : g_font_14, 0);
                lv_obj_set_style_text_color(al, lv_color_white(), 0);
                lv_obj_center(al);
            } else {
                lv_obj_t * pill = make_obj(card, 326, 140, 92, 40);
                lv_obj_set_style_bg_color(pill, lv_color_hex(ST_SEL()), 0);
                lv_obj_set_style_bg_opa(pill, LV_OPA_COVER, 0);
                lv_obj_set_style_radius(pill, 20, 0);
                lv_obj_t * pl = lv_label_create(pill);
                lv_label_set_text(pl, TR("使用中"));
                lv_obj_set_style_text_font(pl, g_font_18 ? g_font_18 : g_font_14, 0);
                lv_obj_set_style_text_color(pl, lv_color_hex(ST_ACC()), 0);
                lv_obj_center(pl);
            }
        } else {
            lv_obj_t * ins = make_obj(card, 316, 140, 102, 40);
            lv_obj_add_flag(ins, LV_OBJ_FLAG_CLICKABLE);
            lv_obj_clear_flag(ins, LV_OBJ_FLAG_GESTURE_BUBBLE);
            lv_obj_set_style_bg_color(ins, lv_color_hex(ST_PRI()), 0);
            lv_obj_set_style_bg_opa(ins, LV_OPA_COVER, 0);
            lv_obj_set_style_radius(ins, 20, 0);
            lv_obj_add_event_cb(ins, card_install_pack_cb, LV_EVENT_SHORT_CLICKED,
                                (void *) (intptr_t) i);
            lv_obj_t * il = lv_label_create(ins);
            lv_label_set_text(il, TR("安装"));
            lv_obj_set_style_text_font(il, g_font_18 ? g_font_18 : g_font_14, 0);
            lv_obj_set_style_text_color(il, lv_color_white(), 0);
            lv_obj_center(il);
        }

        y += 208;
    }

    make_obj(g_list, 0, y, 1, 130);
}

static void render_options_tab(const store_entry_t * apps, int n_apps,
                               const store_pack_entry_t * packs, int n_packs,
                               const store_component_t * comps, int n_comps,
                               bool busy_inst, uint64_t inst_done_b, uint64_t inst_total_b,
                               const char * inst_status)
{
    int y = 6;
    int upd_cnt = count_available_updates(apps, n_apps, packs, n_packs, comps, n_comps);

    /* ---- Section 1: 更新管理 ---- */
    lv_obj_t * s1 = lv_label_create(g_list);
    lv_label_set_text(s1, TR("更新管理"));
    lv_obj_set_style_text_font(s1, g_font_14, 0);
    lv_obj_set_style_text_color(s1, lv_color_hex(ST_MUTED()), 0);
    lv_obj_set_pos(s1, 28, y);
    y += 28;

    lv_obj_t * ucard = make_obj(g_list, 22, y, 436, busy_inst ? 114 : 92);
    lv_obj_set_style_bg_color(ucard, lv_color_hex(ST_CARD()), 0);
    lv_obj_set_style_bg_opa(ucard, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(ucard, 24, 0);

    lv_obj_t * ut = lv_label_create(ucard);
    if (upd_cnt > 0)
        lv_label_set_text_fmt(ut, TR("发现 %d 项可用更新"), upd_cnt);
    else
        lv_label_set_text(ut, TR("所有内容均为最新"));
    lv_obj_set_style_text_font(ut, g_font_24 ? g_font_24 : g_font_18, 0);
    lv_obj_set_style_text_color(ut, lv_color_hex(upd_cnt > 0 ? ST_ACC() : ST_INK()), 0);
    lv_obj_set_pos(ut, 20, 18);

    lv_obj_t * us = lv_label_create(ucard);
    lv_label_set_text(us, upd_cnt > 0 ? TR("点击右侧按钮可一键更新") : TR("已检查商店应用与图标主题包"));
    lv_obj_set_style_text_font(us, g_font_12 ? g_font_12 : g_font_14, 0);
    lv_obj_set_style_text_color(us, lv_color_hex(ST_MUTED()), 0);
    lv_obj_set_pos(us, 20, 54);

    if (busy_inst) {
        render_progress_bar(ucard, 76, inst_done_b, inst_total_b, inst_status);
    } else {
        lv_obj_t * ubtn = make_obj(ucard, 314, 26, 104, 40);
        lv_obj_add_flag(ubtn, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_clear_flag(ubtn, LV_OBJ_FLAG_GESTURE_BUBBLE);
        lv_obj_set_style_bg_color(ubtn, lv_color_hex(upd_cnt > 0 ? ST_PRI() : ST_SURF()), 0);
        lv_obj_set_style_bg_opa(ubtn, LV_OPA_COVER, 0);
        lv_obj_set_style_radius(ubtn, 20, 0);
        lv_obj_add_event_cb(ubtn, upd_cnt > 0 ? update_all_cb : refresh_btn_cb,
                            LV_EVENT_SHORT_CLICKED, NULL);
        lv_obj_t * ubl = lv_label_create(ubtn);
        lv_label_set_text(ubl, TR(upd_cnt > 0 ? "全部更新" : "检查更新"));
        lv_obj_set_style_text_font(ubl, g_font_14, 0);
        lv_obj_set_style_text_color(ubl, lv_color_hex(upd_cnt > 0 ? 0xFFFFFF : ST_ACC()), 0);
        lv_obj_center(ubl);
    }
    y += (busy_inst ? 126 : 104);

    /* List individual updatable apps & packs when present */
    for (int i = 0; i < n_apps; i++) {
        int idx = shelf_app_find(apps[i].id);
        if (idx < 0 || !store_ver_gt(apps[i].version, g_apps[idx].version)) continue;
        lv_obj_t * row = make_obj(g_list, 22, y, 436, 68);
        lv_obj_set_style_bg_color(row, lv_color_hex(ST_CARD_ACT()), 0);
        lv_obj_set_style_bg_opa(row, LV_OPA_COVER, 0);
        lv_obj_set_style_radius(row, 20, 0);
        lv_obj_t * nm = lv_label_create(row);
        lv_label_set_text(nm, pick_i18n_field(&apps[i].name_i18n[0][0], sizeof(apps[i].name_i18n[0]),
                                              shelf_i18n_app_name(apps[i].id, apps[i].name)));
        lv_obj_set_style_text_font(nm, g_font_18 ? g_font_18 : g_font_14, 0);
        lv_obj_set_style_text_color(nm, lv_color_hex(ST_INK()), 0);
        lv_obj_set_pos(nm, 20, 12);
        lv_obj_t * vl = lv_label_create(row);
        lv_label_set_text_fmt(vl, "v%s → v%s", g_apps[idx].version, apps[i].version);
        lv_obj_set_style_text_font(vl, g_font_12 ? g_font_12 : g_font_14, 0);
        lv_obj_set_style_text_color(vl, lv_color_hex(ST_ACC()), 0);
        lv_obj_set_pos(vl, 20, 40);

        lv_obj_t * btn = make_obj(row, 336, 15, 82, 38);
        lv_obj_add_flag(btn, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_set_style_bg_color(btn, lv_color_hex(ST_PRI()), 0);
        lv_obj_set_style_bg_opa(btn, LV_OPA_COVER, 0);
        lv_obj_set_style_radius(btn, 19, 0);
        lv_obj_add_event_cb(btn, card_install_app_cb, LV_EVENT_SHORT_CLICKED, (void *) (intptr_t) i);
        lv_obj_t * bl = lv_label_create(btn);
        lv_label_set_text(bl, TR("更新"));
        lv_obj_set_style_text_font(bl, g_font_14, 0);
        lv_obj_set_style_text_color(bl, lv_color_white(), 0);
        lv_obj_center(bl);
        y += 78;
    }

    for (int i = 0; i < n_packs; i++) {
        char pnm[64], pver[32];
        if (!read_installed_pack_meta(packs[i].id, pnm, sizeof(pnm), pver, sizeof(pver)) ||
            !store_ver_gt(packs[i].version, pver)) continue;
        lv_obj_t * row = make_obj(g_list, 22, y, 436, 68);
        lv_obj_set_style_bg_color(row, lv_color_hex(ST_CARD_ACT()), 0);
        lv_obj_set_style_bg_opa(row, LV_OPA_COVER, 0);
        lv_obj_set_style_radius(row, 20, 0);
        lv_obj_t * nm = lv_label_create(row);
        lv_label_set_text(nm, packs[i].name);
        lv_obj_set_style_text_font(nm, g_font_18 ? g_font_18 : g_font_14, 0);
        lv_obj_set_style_text_color(nm, lv_color_hex(ST_INK()), 0);
        lv_obj_set_pos(nm, 20, 12);
        lv_obj_t * vl = lv_label_create(row);
        lv_label_set_text_fmt(vl, "%s  v%s → v%s", TR("图标包"), pver, packs[i].version);
        lv_obj_set_style_text_font(vl, g_font_12 ? g_font_12 : g_font_14, 0);
        lv_obj_set_style_text_color(vl, lv_color_hex(ST_ACC()), 0);
        lv_obj_set_pos(vl, 20, 40);

        lv_obj_t * btn = make_obj(row, 336, 15, 82, 38);
        lv_obj_add_flag(btn, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_set_style_bg_color(btn, lv_color_hex(ST_PRI()), 0);
        lv_obj_set_style_bg_opa(btn, LV_OPA_COVER, 0);
        lv_obj_set_style_radius(btn, 19, 0);
        lv_obj_add_event_cb(btn, card_install_pack_cb, LV_EVENT_SHORT_CLICKED, (void *) (intptr_t) i);
        lv_obj_t * bl = lv_label_create(btn);
        lv_label_set_text(bl, TR("更新"));
        lv_obj_set_style_text_font(bl, g_font_14, 0);
        lv_obj_set_style_text_color(bl, lv_color_white(), 0);
        lv_obj_center(bl);
        y += 78;
    }

    for (int i = 0; i < n_comps; i++) {
        if (!component_has_update(&comps[i])) continue;
        char cur[32] = "";
        component_current_version(comps[i].id, cur, sizeof(cur));
        lv_obj_t * row = make_obj(g_list, 22, y, 436, 68);
        lv_obj_set_style_bg_color(row, lv_color_hex(ST_CARD_ACT()), 0);
        lv_obj_set_style_bg_opa(row, LV_OPA_COVER, 0);
        lv_obj_set_style_radius(row, 20, 0);
        lv_obj_t * nm = lv_label_create(row);
        lv_label_set_text(nm, shelf_i18n_app_name(comps[i].id, comps[i].name));
        lv_obj_set_style_text_font(nm, g_font_18 ? g_font_18 : g_font_14, 0);
        lv_obj_set_style_text_color(nm, lv_color_hex(ST_INK()), 0);
        lv_obj_set_pos(nm, 20, 12);
        lv_obj_t * vl = lv_label_create(row);
        lv_label_set_text_fmt(vl, "v%s → v%s", cur, comps[i].version);
        lv_obj_set_style_text_font(vl, g_font_12 ? g_font_12 : g_font_14, 0);
        lv_obj_set_style_text_color(vl, lv_color_hex(ST_ACC()), 0);
        lv_obj_set_pos(vl, 20, 40);

        lv_obj_t * btn = make_obj(row, 336, 15, 82, 38);
        lv_obj_add_flag(btn, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_set_style_bg_color(btn, lv_color_hex(ST_PRI()), 0);
        lv_obj_set_style_bg_opa(btn, LV_OPA_COVER, 0);
        lv_obj_set_style_radius(btn, 19, 0);
        lv_obj_add_event_cb(btn, card_install_component_cb, LV_EVENT_SHORT_CLICKED,
                            (void *) (intptr_t) i);
        lv_obj_t * bl = lv_label_create(btn);
        lv_label_set_text(bl, TR("更新"));
        lv_obj_set_style_text_font(bl, g_font_14, 0);
        lv_obj_set_style_text_color(bl, lv_color_white(), 0);
        lv_obj_center(bl);
        y += 78;
    }

    /* ---- Section 2: 自动更新与下载源 ---- */
    y += 6;
    lv_obj_t * s2 = lv_label_create(g_list);
    lv_label_set_text(s2, TR("检查与网络"));
    lv_obj_set_style_text_font(s2, g_font_14, 0);
    lv_obj_set_style_text_color(s2, lv_color_hex(ST_MUTED()), 0);
    lv_obj_set_pos(s2, 28, y);
    y += 28;

    bool auto_chk = shelf_ui_store_auto_check();
    lv_obj_t * sw_card = make_obj(g_list, 22, y, 436, 74);
    lv_obj_set_style_bg_color(sw_card, lv_color_hex(ST_CARD()), 0);
    lv_obj_set_style_bg_opa(sw_card, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(sw_card, 24, 0);
    lv_obj_add_flag(sw_card, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(sw_card, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_add_event_cb(sw_card, auto_check_toggle_cb, LV_EVENT_SHORT_CLICKED, NULL);

    lv_obj_t * sw_t = lv_label_create(sw_card);
    lv_label_set_text(sw_t, TR("自动检查更新"));
    lv_obj_set_style_text_font(sw_t, g_font_24 ? g_font_24 : g_font_18, 0);
    lv_obj_set_style_text_color(sw_t, lv_color_hex(ST_INK()), 0);
    lv_obj_set_pos(sw_t, 22, 21);

    lv_obj_t * track = make_obj(sw_card, 362, 21, 52, 32);
    lv_obj_set_style_bg_color(track, lv_color_hex(auto_chk ? ST_PRI() : LIGHT_SWITCH_OFF), 0);
    lv_obj_set_style_bg_opa(track, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(track, 16, 0);
    lv_obj_set_style_border_width(track, auto_chk ? 0 : 2, 0);
    lv_obj_set_style_border_color(track, lv_color_hex(0x79747E), 0);
    lv_obj_t * knob = make_obj(track, auto_chk ? 24 : 5, auto_chk ? 4 : 6,
                               auto_chk ? 24 : 18, auto_chk ? 24 : 18);
    lv_obj_set_style_bg_color(knob, lv_color_hex(auto_chk ? 0xFFFFFF : 0x79747E), 0);
    lv_obj_set_style_bg_opa(knob, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(knob, 12, 0);
    y += 82;

    lv_obj_t * sw_note = lv_label_create(g_list);
    lv_label_set_text(sw_note, TR("开启后，每次进入 AriaStore 时自动联网检查应用与图标包更新。"));
    lv_obj_set_style_text_font(sw_note, g_font_12 ? g_font_12 : g_font_14, 0);
    lv_label_set_long_mode(sw_note, LV_LABEL_LONG_MODE_WRAP);
    lv_obj_set_style_text_color(sw_note, lv_color_hex(ST_MUTED()), 0);
    lv_obj_set_pos(sw_note, 28, y);
    lv_obj_set_width(sw_note, 424);
    y += 46;

    /* ---- Section 3: 卸载管理 ---- */
    lv_obj_t * s3 = lv_label_create(g_list);
    lv_label_set_text(s3, TR("卸载管理"));
    lv_obj_set_style_text_font(s3, g_font_14, 0);
    lv_obj_set_style_text_color(s3, lv_color_hex(ST_MUTED()), 0);
    lv_obj_set_pos(s3, 28, y);
    y += 28;

    int removable_shown = 0;
    for (int i = 0; i < g_app_count; i++) {
        if (is_core_protected_app(g_apps[i].id)) continue;
        bool is_mini = (g_apps[i].type == SHELF_APP_TYPE_MINIAPP);

        lv_obj_t * row = make_obj(g_list, 22, y, 436, 72);
        lv_obj_set_style_bg_color(row, lv_color_hex(ST_CARD()), 0);
        lv_obj_set_style_bg_opa(row, LV_OPA_COVER, 0);
        lv_obj_set_style_radius(row, 22, 0);

        lv_obj_t * ic = make_obj(row, 16, 14, 44, 44);
        lv_obj_set_style_bg_color(ic, lv_color_hex(g_apps[i].color), 0);
        lv_obj_set_style_bg_opa(ic, LV_OPA_COVER, 0);
        lv_obj_set_style_radius(ic, 12, 0);
        lv_obj_set_style_clip_corner(ic, true, 0);
        if (!place_decoded_img(ic, g_apps[i].icon, 44, 44)) {
            lv_obj_t * gl = lv_label_create(ic);
            lv_label_set_text_fmt(gl, "%.1s", g_apps[i].name);
            lv_obj_set_style_text_font(gl, g_font_18 ? g_font_18 : g_font_14, 0);
            lv_obj_set_style_text_color(gl, lv_color_white(), 0);
            lv_obj_center(gl);
        }

        lv_obj_t * nm = lv_label_create(row);
        lv_label_set_text(nm, shelf_i18n_app_name(g_apps[i].id, g_apps[i].name));
        lv_obj_set_style_text_font(nm, g_font_18 ? g_font_18 : g_font_14, 0);
        lv_obj_set_style_text_color(nm, lv_color_hex(ST_INK()), 0);
        lv_obj_set_pos(nm, 72, 13);

        lv_obj_t * meta = lv_label_create(row);
        char mb[64];
        snprintf(mb, sizeof(mb), "%s  %s%s",
                 is_mini ? "Mini-App" : TR("原生应用"),
                 g_apps[i].version[0] ? "v" : "",
                 g_apps[i].version[0] ? g_apps[i].version : "");
        lv_label_set_text(meta, mb);
        lv_obj_set_style_text_font(meta, g_font_12 ? g_font_12 : g_font_14, 0);
        lv_obj_set_style_text_color(meta, lv_color_hex(ST_MUTED()), 0);
        lv_obj_set_pos(meta, 72, 41);

        lv_obj_t * un = make_obj(row, 338, 17, 82, 38);
        lv_obj_add_flag(un, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_set_style_bg_color(un, lv_color_hex(ST_ERR_BG()), 0);
        lv_obj_set_style_bg_opa(un, LV_OPA_COVER, 0);
        lv_obj_set_style_radius(un, 19, 0);
        lv_obj_add_event_cb(un, opt_uninstall_app_cb, LV_EVENT_SHORT_CLICKED, (void *) (intptr_t) i);
        lv_obj_t * ul = lv_label_create(un);
        lv_label_set_text(ul, TR("卸载"));
        lv_obj_set_style_text_font(ul, g_font_14, 0);
        lv_obj_set_style_text_color(ul, lv_color_hex(ST_ERR_FG()), 0);
        lv_obj_center(ul);

        y += 82;
        removable_shown++;
    }

    /* Scan installed removable icon packs */
    g_opt_pack_count = 0;
    char pk_root[560];
    shelf_path(pk_root, sizeof(pk_root), "/icon_packs");
    DIR * pd = opendir(pk_root);
    if (pd) {
        struct dirent * ent;
        while ((ent = readdir(pd)) != NULL && g_opt_pack_count < STORE_MAX_PACKS) {
            if (!safe_id(ent->d_name) || is_builtin_icon_pack(ent->d_name)) continue;
            char pnm[65], pver[32];
            if (!read_installed_pack_meta(ent->d_name, pnm, sizeof(pnm), pver, sizeof(pver)))
                continue;
            int idx = g_opt_pack_count++;
            snprintf(g_opt_pack_ids[idx], sizeof(g_opt_pack_ids[idx]), "%s", ent->d_name);
            snprintf(g_opt_pack_names[idx], sizeof(g_opt_pack_names[idx]), "%s", pnm);

            lv_obj_t * row = make_obj(g_list, 22, y, 436, 72);
            lv_obj_set_style_bg_color(row, lv_color_hex(ST_CARD()), 0);
            lv_obj_set_style_bg_opa(row, LV_OPA_COVER, 0);
            lv_obj_set_style_radius(row, 22, 0);

            lv_obj_t * ic = make_obj(row, 16, 14, 44, 44);
            lv_obj_set_style_bg_color(ic, lv_color_hex(ST_SEL()), 0);
            lv_obj_set_style_bg_opa(ic, LV_OPA_COVER, 0);
            lv_obj_set_style_radius(ic, 12, 0);
            lv_obj_t * pic = shelf_icon_create(ic, "palette", 10, 10, 24);
            if (pic) {
                lv_obj_set_style_image_recolor(pic, lv_color_hex(ST_PRI()), 0);
                lv_obj_set_style_image_recolor_opa(pic, LV_OPA_COVER, 0);
            }

            lv_obj_t * nm = lv_label_create(row);
            lv_label_set_text(nm, pnm);
            lv_obj_set_style_text_font(nm, g_font_18 ? g_font_18 : g_font_14, 0);
            lv_obj_set_style_text_color(nm, lv_color_hex(ST_INK()), 0);
            lv_obj_set_pos(nm, 72, 13);

            lv_obj_t * meta = lv_label_create(row);
            char mb[64];
            snprintf(mb, sizeof(mb), "%s  %s%s", TR("图标包"), pver[0] ? "v" : "", pver);
            lv_label_set_text(meta, mb);
            lv_obj_set_style_text_font(meta, g_font_12 ? g_font_12 : g_font_14, 0);
            lv_obj_set_style_text_color(meta, lv_color_hex(ST_MUTED()), 0);
            lv_obj_set_pos(meta, 72, 41);

            lv_obj_t * un = make_obj(row, 338, 17, 82, 38);
            lv_obj_add_flag(un, LV_OBJ_FLAG_CLICKABLE);
            lv_obj_set_style_bg_color(un, lv_color_hex(ST_ERR_BG()), 0);
            lv_obj_set_style_bg_opa(un, LV_OPA_COVER, 0);
            lv_obj_set_style_radius(un, 19, 0);
            lv_obj_add_event_cb(un, opt_uninstall_pack_cb, LV_EVENT_SHORT_CLICKED,
                                (void *) (intptr_t) idx);
            lv_obj_t * ul = lv_label_create(un);
            lv_label_set_text(ul, TR("卸载"));
            lv_obj_set_style_text_font(ul, g_font_14, 0);
            lv_obj_set_style_text_color(ul, lv_color_hex(ST_ERR_FG()), 0);
            lv_obj_center(ul);

            y += 82;
            removable_shown++;
        }
        closedir(pd);
    }

    if (removable_shown == 0) {
        lv_obj_t * emp = lv_label_create(g_list);
        lv_label_set_text(emp, TR("暂无可卸载的扩展应用或图标包"));
        lv_obj_set_style_text_font(emp, g_font_14, 0);
        lv_obj_set_style_text_color(emp, lv_color_hex(ST_MUTED()), 0);
        lv_obj_set_style_text_align(emp, LV_TEXT_ALIGN_CENTER, 0);
        lv_obj_set_pos(emp, 24, y + 18);
        lv_obj_set_width(emp, 432);
        y += 64;
    }

    make_obj(g_list, 0, y, 1, 130);
}

/* ---------------- Master UI Render ---------------- */

static void render_store_ui(void)
{
    if (!g_open || !g_list) return;

    store_entry_t app_snap[STORE_MAX_APPS];
    store_pack_entry_t pack_snap[STORE_MAX_PACKS];
    store_component_t comp_snap[STORE_MAX_COMPONENTS];
    int app_cnt = 0, pack_cnt = 0, comp_cnt = 0;
    bool loading = false;
    char err[192] = "";
    bool busy_inst = false, inst_is_pack = false;
    char inst_id[33] = "";
    uint64_t inst_done_b = 0, inst_total_b = 1;
    char inst_status[96] = "";
    int saved_scroll_y = g_list ? (int) lv_obj_get_scroll_y(g_list) : 0;

    pthread_mutex_lock(&g_lock);
    app_cnt = g_entry_count > STORE_MAX_APPS ? STORE_MAX_APPS : g_entry_count;
    if (app_cnt > 0) memcpy(app_snap, g_entries, (size_t) app_cnt * sizeof(*app_snap));
    pack_cnt = g_pack_count > STORE_MAX_PACKS ? STORE_MAX_PACKS : g_pack_count;
    if (pack_cnt > 0) memcpy(pack_snap, g_packs, (size_t) pack_cnt * sizeof(*pack_snap));
    comp_cnt = g_component_count > STORE_MAX_COMPONENTS ? STORE_MAX_COMPONENTS : g_component_count;
    if (comp_cnt > 0) memcpy(comp_snap, g_components, (size_t) comp_cnt * sizeof(*comp_snap));
    loading = g_catalog_loading;
    snprintf(err, sizeof(err), "%s", g_catalog_err);
    busy_inst = g_busy_install;
    inst_is_pack = g_install_is_pack;
    snprintf(inst_id, sizeof(inst_id), "%s", g_install_id);
    inst_done_b = g_install_done_bytes;
    inst_total_b = g_install_total_bytes > 0 ? g_install_total_bytes : 1;
    snprintf(inst_status, sizeof(inst_status), "%s", g_install_status);
    g_ui_rendered_seq = g_state_seq;
    g_ui_progress_seq = g_progress_seq;
    pthread_mutex_unlock(&g_lock);

    /* Big title per tab — clean whitespace below, matching Gallery/Video/PyMO */
    if (g_title_lbl) {
        static const char * const k_titles[3] = { "AriaStore", "个性化", "选项" };
        lv_label_set_text(g_title_lbl, TR(k_titles[g_cur_tab]));
    }

    /* Top-right circular Refresh button (Wi-Fi Settings gear style) */
    if (g_refresh_wrap) {
        lv_obj_clean(g_refresh_wrap);
        if (loading) {
            lv_obj_t * sp = lv_spinner_create(g_refresh_wrap);
            lv_spinner_set_anim_params(sp, 900, 240);
            lv_obj_set_size(sp, 28, 28);
            lv_obj_set_style_arc_width(sp, 3, LV_PART_MAIN);
            lv_obj_set_style_arc_width(sp, 3, LV_PART_INDICATOR);
            lv_obj_set_style_arc_color(sp, lv_color_hex(ST_SEL()), LV_PART_MAIN);
            lv_obj_set_style_arc_color(sp, lv_color_hex(ST_PRI()), LV_PART_INDICATOR);
            lv_obj_center(sp);
        } else {
            lv_obj_t * btn = make_obj(g_refresh_wrap, 0, 0, 48, 48);
            lv_obj_add_flag(btn, LV_OBJ_FLAG_CLICKABLE);
            lv_obj_clear_flag(btn, LV_OBJ_FLAG_GESTURE_BUBBLE);
            light_surface(btn, LIGHT_SURFACE, 24);
            lv_obj_set_style_bg_color(btn, lv_color_hex(LIGHT_SELECTED), LV_STATE_PRESSED);
            lv_obj_add_event_cb(btn, refresh_btn_cb, LV_EVENT_SHORT_CLICKED, NULL);
            light_icon(btn, "refresh", 12, 12, 24);
        }
    }

    /* Filter chips visible only on Apps tab */
    if (g_filter_row) {
        if (g_cur_tab == STORE_TAB_APPS) {
            lv_obj_remove_flag(g_filter_row, LV_OBJ_FLAG_HIDDEN);
            lv_obj_set_pos(g_list, 0, 204);
            lv_obj_set_size(g_list, SHELF_W, SHELF_H - 204);
        } else {
            lv_obj_add_flag(g_filter_row, LV_OBJ_FLAG_HIDDEN);
            lv_obj_set_pos(g_list, 0, 154);
            lv_obj_set_size(g_list, SHELF_W, SHELF_H - 154);
        }
    }
    for (int i = 0; i < 4; i++) {
        if (!g_filter_btns[i]) continue;
        bool act = (i == g_filter_idx);
        lv_obj_set_style_bg_color(g_filter_btns[i],
            lv_color_hex(act ? ST_PRI() : ST_SURF()), 0);
        lv_obj_t * l = lv_obj_get_child(g_filter_btns[i], 0);
        if (l) lv_obj_set_style_text_color(l, lv_color_hex(act ? 0xFFFFFF : ST_SUB()), 0);
    }

    /* Bottom 3-Bar Navigation Pill Active States (Gallery/Music M3 style) */
    int upd_cnt = count_available_updates(app_snap, app_cnt, pack_snap, pack_cnt, comp_snap, comp_cnt);
    for (int i = 0; i < 3; i++) {
        bool act = (i == g_cur_tab);
        if (g_nav_pills[i]) {
            lv_obj_set_style_bg_color(g_nav_pills[i], lv_color_hex(LIGHT_SELECTED), 0);
            lv_obj_set_style_bg_opa(g_nav_pills[i], act ? LV_OPA_COVER : LV_OPA_TRANSP, 0);
        }
        if (g_nav_icons[i]) {
            lv_obj_set_style_image_recolor(g_nav_icons[i], lv_color_hex(LIGHT_INK), 0);
            lv_obj_set_style_image_recolor_opa(g_nav_icons[i], LV_OPA_COVER, 0);
        }
        if (g_nav_labels[i]) {
            lv_obj_set_style_text_color(g_nav_labels[i], lv_color_hex(LIGHT_INK), 0);
        }
    }
    if (g_nav_opt_badge) {
        if (upd_cnt > 0) lv_obj_remove_flag(g_nav_opt_badge, LV_OBJ_FLAG_HIDDEN);
        else lv_obj_add_flag(g_nav_opt_badge, LV_OBJ_FLAG_HIDDEN);
    }

    /* Rebuild main list */
    lv_obj_clean(g_list);
    free_img_slots();
    g_prog_fill = NULL;
    g_prog_lbl = NULL;

    if (g_cur_tab == STORE_TAB_APPS) {
        render_apps_tab(app_snap, app_cnt, loading, err,
                        busy_inst, inst_is_pack, inst_id,
                        inst_done_b, inst_total_b, inst_status);
    } else if (g_cur_tab == STORE_TAB_PERS) {
        render_personalize_tab(pack_snap, pack_cnt, loading, err,
                               busy_inst, inst_is_pack, inst_id,
                               inst_done_b, inst_total_b, inst_status);
    } else {
        render_options_tab(app_snap, app_cnt, pack_snap, pack_cnt, comp_snap, comp_cnt,
                           busy_inst, inst_done_b, inst_total_b, inst_status);
    }

    if (g_nav_bar) lv_obj_move_foreground(g_nav_bar);
    if (g_confirm_modal) lv_obj_move_foreground(g_confirm_modal);
    shelf_ui_raise_home_bar();
    if (g_list) {
        lv_obj_update_layout(g_list);
        if (saved_scroll_y > 0)
            lv_obj_scroll_to_y(g_list, saved_scroll_y, LV_ANIM_OFF);
    }
}

/* ---------------- App Lifecycle ---------------- */

static void store_create(lv_obj_t * parent, const shelf_app_t * app)
{
    (void) app;
    shelf_path(g_cache_dir, sizeof(g_cache_dir), "/data/store_cache");
    mkdir_p(g_cache_dir);
    if (!g_persist_registered) {
        shelf_persist_register_dir_cache("store", "AriaStore", "store_icons",
                                         "商店图标缓存", g_cache_dir,
                                         20, 200, 80, "张",
                                         "缓存 AriaStore 中展示的应用与图标包预览图。");
        g_persist_registered = true;
    }

    atomic_fetch_add(&g_gen, 1u);
    g_open = true;
    g_cur_tab = STORE_TAB_APPS;
    g_filter_idx = 0;
    g_confirm_modal = NULL;
    g_confirm_uninst_id[0] = '\0';
    g_batch_updating = false;
    g_update_success_count = 0;
    g_expanded_app_id[0] = '\0';

    g_root = make_obj(parent, 0, 0, SHELF_W, SHELF_H);
    lv_obj_add_flag(g_root, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(g_root, LV_OBJ_FLAG_GESTURE_BUBBLE);
    light_page(g_root);

    g_page = make_obj(g_root, 0, 0, SHELF_W, SHELF_H);
    memset(&g_tab_trans, 0, sizeof(g_tab_trans));
    g_title_lbl = light_title(g_page, "AriaStore", 77);
    g_refresh_wrap = make_obj(g_page, 414, 84, 48, 48);

    g_filter_row = make_obj(g_page, 0, 150, SHELF_W, 44);
    static const char * const k_filters[4] = {"全部", "已安装", "Mini-App", "原生应用"};
    static const int k_fw[4] = {78, 92, 112, 112};
    int fx = 22;
    for (int i = 0; i < 4; i++) {
        lv_obj_t * b = make_obj(g_filter_row, fx, 2, k_fw[i], 38);
        lv_obj_add_flag(b, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_clear_flag(b, LV_OBJ_FLAG_GESTURE_BUBBLE);
        lv_obj_set_style_bg_opa(b, LV_OPA_COVER, 0);
        lv_obj_set_style_radius(b, 19, 0);
        lv_obj_add_event_cb(b, filter_btn_cb, LV_EVENT_SHORT_CLICKED, (void *) (intptr_t) i);
        lv_obj_t * bl = lv_label_create(b);
        lv_label_set_text(bl, TR(k_filters[i]));
        lv_obj_set_style_text_font(bl, g_font_14, 0);
        lv_obj_center(bl);
        g_filter_btns[i] = b;
        fx += k_fw[i] + 10;
    }

    /* IMPORTANT: g_list MUST keep LV_OBJ_FLAG_CLICKABLE so LVGL dispatches
     * vertical drag gestures to scroll it cleanly! */
    g_list = lv_obj_create(g_page);
    lv_obj_remove_style_all(g_list);
    lv_obj_set_pos(g_list, 0, 204);
    lv_obj_set_size(g_list, SHELF_W, SHELF_H - 204);
    lv_obj_set_style_bg_opa(g_list, LV_OPA_TRANSP, 0);
    lv_obj_add_flag(g_list, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_clear_flag(g_list, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_set_scroll_dir(g_list, LV_DIR_VER);
    lv_obj_set_scrollbar_mode(g_list, LV_SCROLLBAR_MODE_OFF);
    lv_obj_set_scroll_blit(g_list, true);

    /* Floating M3 3-Bar Bottom Navigation Pill matching Gallery/Video/Music */
    g_nav_bar = make_obj(g_root, 64, 676, 352, 80);
    lv_obj_add_flag(g_nav_bar, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(g_nav_bar, LV_OBJ_FLAG_GESTURE_BUBBLE);
    light_surface(g_nav_bar, LIGHT_SURFACE, 40);
    lv_obj_set_style_shadow_width(g_nav_bar, 16, 0);
    lv_obj_set_style_shadow_color(g_nav_bar, lv_color_hex(LIGHT_INK), 0);
    lv_obj_set_style_shadow_opa(g_nav_bar, 22, 0);
    lv_obj_set_style_shadow_ofs_y(g_nav_bar, 4, 0);

    static const char * const k_nav_lbls[3] = { "应用", "个性化", "选项" };
    static const char * const k_nav_ics[3]  = { "explore", "palette", "tune" };
    for (int i = 0; i < 3; i++) {
        int tx = 8 + i * 112;
        lv_obj_t * tab = make_obj(g_nav_bar, tx, 0, 112, 80);
        lv_obj_add_flag(tab, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_clear_flag(tab, LV_OBJ_FLAG_GESTURE_BUBBLE);
        lv_obj_add_event_cb(tab, nav_tab_cb, LV_EVENT_SHORT_CLICKED, (void *) (intptr_t) i);

        lv_obj_t * pill = make_obj(tab, 24, 12, 64, 32);
        lv_obj_set_style_radius(pill, 16, 0);
        g_nav_pills[i] = pill;

        lv_obj_t * ic = shelf_icon_create(pill, k_nav_ics[i], 20, 4, 24);
        g_nav_icons[i] = ic;

        lv_obj_t * lb = lv_label_create(tab);
        lv_label_set_text(lb, TR(k_nav_lbls[i]));
        lv_obj_set_style_text_font(lb, g_font_12 ? g_font_12 : g_font_14, 0);
        lv_obj_set_style_text_align(lb, LV_TEXT_ALIGN_CENTER, 0);
        lv_obj_set_pos(lb, 0, 48);
        lv_obj_set_size(lb, 112, 18);
        g_nav_labels[i] = lb;

        if (i == STORE_TAB_OPTS) {
            g_nav_opt_badge = make_obj(pill, 46, 3, 8, 8);
            lv_obj_set_style_bg_color(g_nav_opt_badge, lv_color_hex(0xDC362E), 0);
            lv_obj_set_style_bg_opa(g_nav_opt_badge, LV_OPA_COVER, 0);
            lv_obj_set_style_radius(g_nav_opt_badge, 4, 0);
            lv_obj_add_flag(g_nav_opt_badge, LV_OBJ_FLAG_HIDDEN);
        }
    }

    /* Respect "自动检查更新" setting */
    char cpath[640];
    snprintf(cpath, sizeof(cpath), "%s/catalog.json", g_cache_dir);
    bool have_cache = load_catalog_file(cpath);
    if (!have_cache) {
        char bundled[640];
        shelf_path(bundled, sizeof(bundled), "/store/index.json");
        have_cache = load_catalog_file(bundled);
    }
    if (shelf_ui_store_auto_check() || !have_cache)
        store_start_fetch();

    render_store_ui();
}

static void store_post_update_notification(void)
{
    if (g_update_success_count <= 0) {
        g_update_success_count = 0;
        return;
    }
    char body[160];
    snprintf(body, sizeof(body), TR("已成功安装%d个应用的更新。"), g_update_success_count);
    shelf_notify_post("store", "update", TR("更新"), body, 1);
    g_update_success_count = 0;
}

static void store_tick(void)
{
    if (!g_open) return;
    bool need_reload_apps = false;
    bool was_pack = false;
    bool ok_done = false;
    bool finished = false;
    char toast_msg[128] = "";
    unsigned int seq = 0;
    unsigned int pseq = 0;

    pthread_mutex_lock(&g_lock);
    seq = g_state_seq;
    pseq = g_progress_seq;
    if (g_install_done_flag) {
        g_install_done_flag = false;
        finished = true;
        ok_done = g_install_ok_flag;
        was_pack = g_install_done_was_pack;
        need_reload_apps = ok_done && !was_pack;
        snprintf(toast_msg, sizeof(toast_msg), "%s", g_install_toast);
    }
    pthread_mutex_unlock(&g_lock);

    if (finished && ok_done) g_update_success_count++;
    if (need_reload_apps) shelf_ui_reload_apps();
    if (finished && g_batch_updating) {
        if (!ok_done || !kick_next_batch_update()) {
            g_batch_updating = false;
            if (ok_done) snprintf(toast_msg, sizeof(toast_msg), "%s", TR("全部更新已完成"));
            store_post_update_notification();
        } else {
            toast_msg[0] = '\0';
        }
    } else if (finished) {
        store_post_update_notification();
    }
    if (toast_msg[0]) shelf_ui_toast(toast_msg, 2200);
    if (seq != g_ui_rendered_seq || need_reload_apps || finished)
        render_store_ui();
    else if (pseq != g_ui_progress_seq)
        update_progress_widgets_inplace();
}

static void store_destroy(void)
{
    g_open = false;
    atomic_fetch_add(&g_gen, 1u);
    shelf_tab_transition_cancel(&g_tab_trans, g_page);
    free_img_slots();
    g_root = NULL;
    g_page = NULL;
    g_title_lbl = NULL;
    g_refresh_wrap = NULL;
    g_filter_row = NULL;
    g_list = NULL;
    g_nav_bar = NULL;
    g_nav_opt_badge = NULL;
    g_confirm_modal = NULL;
    memset(g_filter_btns, 0, sizeof(g_filter_btns));
    memset(g_nav_pills, 0, sizeof(g_nav_pills));
    memset(g_nav_icons, 0, sizeof(g_nav_icons));
    memset(g_nav_labels, 0, sizeof(g_nav_labels));
}

static const shelf_app_ops_t g_store_app_ops = {
    .id = "store",
    .create = store_create,
    .tick = store_tick,
    .destroy = store_destroy,
};
SHELF_APP_REGISTER(g_store_app_ops);

#ifdef HOST_PREVIEW
void shelf_store_preview_load_local(const char * json_path)
{
    if (!load_catalog_file(json_path)) return;
    pthread_mutex_lock(&g_lock);
    g_catalog_loading = false;
    for (int i = 0; i < g_entry_count; i++) {
        char p[640];
        snprintf(p, sizeof(p), "%s/apps/%s/icon.png", shelf_root(), g_entries[i].id);
        if (access(p, R_OK) == 0)
            snprintf(g_entries[i].icon_local, sizeof(g_entries[i].icon_local), "%s", p);
    }
    for (int i = 0; i < g_pack_count; i++) {
        static const char * const k_pnames[4] = {"music.png", "photos.png", "settings.png", "files.png"};
        for (int k = 0; k < 4; k++) {
            char p[640];
            snprintf(p, sizeof(p), "%s/store/icon_packs/%s/%s",
                     shelf_root(), g_packs[i].id, k_pnames[k]);
            if (access(p, R_OK) != 0)
                snprintf(p, sizeof(p), "%s/icon_packs/%s/%s",
                         shelf_root(), g_packs[i].id, k_pnames[k]);
            if (access(p, R_OK) == 0)
                snprintf(g_packs[i].preview_local[k], sizeof(g_packs[i].preview_local[k]), "%s", p);
        }
    }
    g_state_seq++;
    pthread_mutex_unlock(&g_lock);
    if (g_open) render_store_ui();
}

void shelf_store_preview_tab(int tab)
{
    if (tab < 0 || tab > 2) return;
    g_cur_tab = tab;
    if (g_open) render_store_ui();
}

void shelf_store_preview_scroll(int y)
{
    if (g_list) lv_obj_scroll_to_y(g_list, y, LV_ANIM_OFF);
}
#endif
