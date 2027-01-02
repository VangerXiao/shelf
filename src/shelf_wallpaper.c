#include "shelf_wallpaper.h"
#include "shelf_image.h"
#include "shelf.h"
#include "misc/cache/instance/lv_image_cache.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

static const shelf_wallpaper_preset_t k_presets[] = {
    { "aria_obsidian", "黑曜流光",     "aria_obsidian.jpg", "AriaOS (GPL v3)",          true  },
    { "aria_aurora",   "深海极光",     "aria_aurora.jpg",   "AriaOS (GPL v3)",          true  },
    { "aria_silk",     "柔雾薰衣草",   "aria_silk.jpg",     "AriaOS (GPL v3)",          false },
    { "nasa_pillars",  "创生之柱",     "nasa_pillars.jpg",  "NASA / ESA (Public Domain)", true },
    { "nasa_aurora",   "轨外南极光",   "nasa_aurora.jpg",   "NASA ISS (Public Domain)", true  },
    { "yosemite_mist", "优胜美地晨光", "yosemite_mist.jpg", "Diliff (CC BY-SA 3.0)",    false },
};

static uint16_t * g_wp_pixels[2];
static lv_image_dsc_t g_wp_dsc[2];
static bool g_wp_loaded[2];
static bool g_meta_loaded;
static char g_wp_source[2][64] = { "preset:aria_obsidian", "preset:aria_obsidian" };

int shelf_wallpaper_preset_count(void)
{
    return (int) (sizeof(k_presets) / sizeof(k_presets[0]));
}

const shelf_wallpaper_preset_t * shelf_wallpaper_preset_at(int index)
{
    if (index < 0 || index >= shelf_wallpaper_preset_count()) return NULL;
    return &k_presets[index];
}

static const shelf_wallpaper_preset_t * find_preset(const char * id)
{
    if (!id || !id[0]) return NULL;
    for (int i = 0; i < shelf_wallpaper_preset_count(); i++) {
        if (strcmp(k_presets[i].id, id) == 0) return &k_presets[i];
    }
    return NULL;
}

bool shelf_wallpaper_preset_path(const char * preset_id, char * out, size_t cap)
{
    if (!out || cap == 0) return false;
    out[0] = '\0';
    const shelf_wallpaper_preset_t * p = find_preset(preset_id);
    if (!p) return false;
    char rel[128];
    snprintf(rel, sizeof(rel), "/assets/wallpapers/%s", p->file);
    shelf_path(out, cap, rel);
    return access(out, R_OK) == 0;
}

static void wallpaper_meta_load(void)
{
    if (g_meta_loaded) return;
    g_meta_loaded = true;
    snprintf(g_wp_source[0], sizeof(g_wp_source[0]), "preset:aria_obsidian");
    snprintf(g_wp_source[1], sizeof(g_wp_source[1]), "preset:aria_obsidian");
    char path[640];
    shelf_path(path, sizeof(path), "/wallpaper.cfg");
    FILE * f = fopen(path, "r");
    if (!f) {
        /* If user already had a custom raw wallpaper before wallpaper.cfg existed,
         * report it as gallery-sourced. */
        char raw_p[640];
        shelf_path(raw_p, sizeof(raw_p), "/wallpaper_home.raw");
        if (access(raw_p, R_OK) == 0) snprintf(g_wp_source[0], sizeof(g_wp_source[0]), "gallery");
        shelf_path(raw_p, sizeof(raw_p), "/wallpaper_lock.raw");
        if (access(raw_p, R_OK) == 0) snprintf(g_wp_source[1], sizeof(g_wp_source[1]), "gallery");
        return;
    }
    char line[128];
    while (fgets(line, sizeof(line), f)) {
        char * nl = strpbrk(line, "\r\n");
        if (nl) *nl = '\0';
        if (strncmp(line, "home=", 5) == 0 && line[5])
            snprintf(g_wp_source[0], sizeof(g_wp_source[0]), "%s", line + 5);
        else if (strncmp(line, "lock=", 5) == 0 && line[5])
            snprintf(g_wp_source[1], sizeof(g_wp_source[1]), "%s", line + 5);
    }
    fclose(f);
}

static void wallpaper_meta_save(void)
{
    char path[640], tmp[656];
    shelf_path(path, sizeof(path), "/wallpaper.cfg");
    snprintf(tmp, sizeof(tmp), "%s.tmp", path);
    FILE * f = fopen(tmp, "w");
    if (!f) return;
    fprintf(f, "# AriaOS wallpaper metadata\nhome=%s\nlock=%s\n",
            g_wp_source[0], g_wp_source[1]);
    fflush(f);
    int fd = fileno(f);
    if (fd >= 0) (void) fsync(fd);
    fclose(f);
    if (rename(tmp, path) != 0) unlink(tmp);
}

const char * shelf_wallpaper_source(int kind)
{
    if (kind < 0 || kind > 1) return "";
    wallpaper_meta_load();
    return g_wp_source[kind];
}

static const char * wallpaper_rel(int kind)
{
    return kind == SHELF_WALLPAPER_LOCK ? "/wallpaper_lock.raw"
                                        : "/wallpaper_home.raw";
}

static void wallpaper_drop(int kind)
{
    if (kind < 0 || kind > 1) return;
    if (g_wp_pixels[kind]) {
        lv_image_cache_drop(&g_wp_dsc[kind]);
        free(g_wp_pixels[kind]);
        g_wp_pixels[kind] = NULL;
    }
    memset(&g_wp_dsc[kind], 0, sizeof(g_wp_dsc[kind]));
    g_wp_loaded[kind] = false;
}

static bool wallpaper_install(int kind, uint16_t * pixels)
{
    wallpaper_drop(kind);
    g_wp_pixels[kind] = pixels;
    memset(&g_wp_dsc[kind], 0, sizeof(g_wp_dsc[kind]));
    g_wp_dsc[kind].header.magic = LV_IMAGE_HEADER_MAGIC;
    g_wp_dsc[kind].header.cf = LV_COLOR_FORMAT_RGB565;
    g_wp_dsc[kind].header.w = SHELF_W;
    g_wp_dsc[kind].header.h = SHELF_H;
    g_wp_dsc[kind].header.stride = SHELF_W * 2;
    g_wp_dsc[kind].data_size = SHELF_W * SHELF_H * 2;
    g_wp_dsc[kind].data = (const uint8_t *) pixels;
    g_wp_loaded[kind] = true;
    return true;
}

static bool wallpaper_cover(const uint16_t * src, int sw, int sh,
                            uint16_t * dst)
{
    if (!src || !dst || sw <= 0 || sh <= 0) return false;
    int crop_w, crop_h;
    if ((int64_t) sw * SHELF_H > (int64_t) sh * SHELF_W) {
        crop_h = sh;
        crop_w = (int) ((int64_t) sh * SHELF_W / SHELF_H);
    } else {
        crop_w = sw;
        crop_h = (int) ((int64_t) sw * SHELF_H / SHELF_W);
    }
    if (crop_w <= 0 || crop_h <= 0) return false;
    int ox = (sw - crop_w) / 2;
    int oy = (sh - crop_h) / 2;
    for (int y = 0; y < SHELF_H; y++) {
        int sy = oy + (int) ((int64_t) y * crop_h / SHELF_H);
        if (sy < 0) sy = 0;
        if (sy >= sh) sy = sh - 1;
        for (int x = 0; x < SHELF_W; x++) {
            int sx = ox + (int) ((int64_t) x * crop_w / SHELF_W);
            if (sx < 0) sx = 0;
            if (sx >= sw) sx = sw - 1;
            dst[(size_t) y * SHELF_W + x] = src[(size_t) sy * sw + sx];
        }
    }
    return true;
}

static bool wallpaper_decode_to_mem(int kind, const char * img_path)
{
    uint16_t * decoded = NULL;
    int sw = 0, sh = 0;
    if (!shelf_image_decode_fit(img_path, 1200, 1200, &decoded, &sw, &sh) || !decoded)
        return false;
    uint16_t * pixels = (uint16_t *) malloc((size_t) SHELF_W * SHELF_H * sizeof(*pixels));
    bool ok = pixels && wallpaper_cover(decoded, sw, sh, pixels);
    free(decoded);
    if (!ok) {
        free(pixels);
        return false;
    }
    return wallpaper_install(kind, pixels);
}

static bool wallpaper_load(int kind)
{
    if (kind < 0 || kind > 1) return false;
    if (g_wp_loaded[kind]) return g_wp_pixels[kind] != NULL;
    wallpaper_meta_load();
    char path[640];
    shelf_path(path, sizeof(path), wallpaper_rel(kind));
    FILE * f = fopen(path, "rb");
    if (f) {
        size_t count = (size_t) SHELF_W * SHELF_H;
        uint16_t * pixels = (uint16_t *) malloc(count * sizeof(*pixels));
        if (!pixels) {
            fclose(f);
            return false;
        }
        bool ok = fread(pixels, sizeof(*pixels), count, f) == count;
        fclose(f);
        if (ok) return wallpaper_install(kind, pixels);
        free(pixels);
    }
    /* Default built-in preset fallback (out-of-box & after Reset AriaOS). */
    const char * src = g_wp_source[kind];
    const char * pid = (strncmp(src, "preset:", 7) == 0 && src[7]) ? (src + 7) : "aria_obsidian";
    char preset_p[640];
    if (!shelf_wallpaper_preset_path(pid, preset_p, sizeof(preset_p))) {
        if (!shelf_wallpaper_preset_path("aria_obsidian", preset_p, sizeof(preset_p)))
            return false;
    }
    return wallpaper_decode_to_mem(kind, preset_p);
}

const lv_image_dsc_t * shelf_wallpaper_get(int kind)
{
    if (kind < 0 || kind > 1) return NULL;
    if (!g_wp_loaded[kind] && !wallpaper_load(kind)) return NULL;
    return g_wp_pixels[kind] ? &g_wp_dsc[kind] : NULL;
}

static bool wallpaper_set_internal(int kind, const char * path, const char * source_tag)
{
    if (kind < 0 || kind > 1 || !path || !path[0]) return false;
    wallpaper_meta_load();
    uint16_t * decoded = NULL;
    int sw = 0, sh = 0;
    if (!shelf_image_decode_fit(path, 1200, 1200, &decoded, &sw, &sh) ||
        !decoded)
        return false;
    uint16_t * pixels = (uint16_t *) malloc(
        (size_t) SHELF_W * SHELF_H * sizeof(*pixels));
    bool ok = pixels && wallpaper_cover(decoded, sw, sh, pixels);
    free(decoded);
    if (!ok) {
        free(pixels);
        return false;
    }

    char out[640], tmp[660];
    shelf_path(out, sizeof(out), wallpaper_rel(kind));
    snprintf(tmp, sizeof(tmp), "%s.tmp", out);
    FILE * f = fopen(tmp, "wb");
    if (f) {
        size_t count = (size_t) SHELF_W * SHELF_H;
        ok = fwrite(pixels, sizeof(*pixels), count, f) == count;
        fclose(f);
        if (ok) ok = rename(tmp, out) == 0;
        if (!ok) unlink(tmp);
    }
    if (!ok) {
        shelf_log("wallpaper: failed to save %s", out);
        free(pixels);
        return false;
    }
    wallpaper_install(kind, pixels);
    snprintf(g_wp_source[kind], sizeof(g_wp_source[kind]), "%s",
             source_tag && source_tag[0] ? source_tag : "gallery");
    wallpaper_meta_save();
    shelf_log("wallpaper: set %s from %s (%s)", out, path, g_wp_source[kind]);
    return true;
}

bool shelf_wallpaper_set(int kind, const char * path)
{
    return wallpaper_set_internal(kind, path, "gallery");
}

bool shelf_wallpaper_apply_preset(int kind, const char * preset_id)
{
    char p[640];
    if (!shelf_wallpaper_preset_path(preset_id, p, sizeof(p))) return false;
    char tag[64];
    snprintf(tag, sizeof(tag), "preset:%s", preset_id);
    return wallpaper_set_internal(kind, p, tag);
}

uint16_t * shelf_wallpaper_prepare_preset(int kind, const char * preset_id)
{
    if (kind < 0 || kind > 1 || !preset_id || !preset_id[0]) return NULL;
    char path[640];
    if (!shelf_wallpaper_preset_path(preset_id, path, sizeof(path))) return NULL;
    uint16_t * decoded = NULL;
    int sw = 0, sh = 0;
    if (!shelf_image_decode_fit(path, 1200, 1200, &decoded, &sw, &sh) || !decoded)
        return NULL;
    uint16_t * pixels = (uint16_t *) malloc((size_t) SHELF_W * SHELF_H * sizeof(*pixels));
    bool ok = pixels && wallpaper_cover(decoded, sw, sh, pixels);
    free(decoded);
    if (!ok) {
        free(pixels);
        return NULL;
    }

    char out[640], tmp[660];
    shelf_path(out, sizeof(out), wallpaper_rel(kind));
    snprintf(tmp, sizeof(tmp), "%s.tmp", out);
    FILE * f = fopen(tmp, "wb");
    if (f) {
        size_t count = (size_t) SHELF_W * SHELF_H;
        ok = fwrite(pixels, sizeof(*pixels), count, f) == count;
        fflush(f);
        fclose(f);
        if (ok) ok = rename(tmp, out) == 0;
        if (!ok) unlink(tmp);
    } else {
        ok = false;
    }
    if (!ok) {
        shelf_log("wallpaper: async failed to save %s", out);
        free(pixels);
        return NULL;
    }
    return pixels;
}

void shelf_wallpaper_commit_preset(int kind, const char * preset_id, uint16_t * pixels)
{
    if (kind < 0 || kind > 1 || !pixels) {
        free(pixels);
        return;
    }
    wallpaper_meta_load();
    wallpaper_install(kind, pixels);
    snprintf(g_wp_source[kind], sizeof(g_wp_source[kind]), "preset:%s",
             (preset_id && preset_id[0]) ? preset_id : "aria_obsidian");
    wallpaper_meta_save();
    shelf_log("wallpaper: committed %s (%s)", wallpaper_rel(kind), g_wp_source[kind]);
}
