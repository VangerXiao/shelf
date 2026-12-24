#include "shelf_wallpaper.h"
#include "shelf_image.h"
#include "shelf.h"
#include "misc/cache/instance/lv_image_cache.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

static uint16_t * g_wp_pixels[2];
static lv_image_dsc_t g_wp_dsc[2];
static bool g_wp_loaded[2];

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

static bool wallpaper_load(int kind)
{
    if (kind < 0 || kind > 1) return false;
    if (g_wp_loaded[kind]) return g_wp_pixels[kind] != NULL;
    char path[640];
    shelf_path(path, sizeof(path), wallpaper_rel(kind));
    FILE * f = fopen(path, "rb");
    if (!f) return false;
    size_t count = (size_t) SHELF_W * SHELF_H;
    uint16_t * pixels = (uint16_t *) malloc(count * sizeof(*pixels));
    if (!pixels) {
        fclose(f);
        return false;
    }
    bool ok = fread(pixels, sizeof(*pixels), count, f) == count;
    fclose(f);
    if (!ok) {
        free(pixels);
        return false;
    }
    return wallpaper_install(kind, pixels);
}

const lv_image_dsc_t * shelf_wallpaper_get(int kind)
{
    if (kind < 0 || kind > 1) return NULL;
    if (!g_wp_loaded[kind] && !wallpaper_load(kind)) return NULL;
    return g_wp_pixels[kind] ? &g_wp_dsc[kind] : NULL;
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

bool shelf_wallpaper_set(int kind, const char * path)
{
    if (kind < 0 || kind > 1 || !path || !path[0]) return false;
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
    shelf_log("wallpaper: set %s from %s", out, path);
    return true;
}
