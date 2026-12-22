/* Host preview: renders a few Shelf states to raw RGB565 frames so layout and
 * animations can be checked on a PC without touching a device. */
#include "shelf.h"
#include "shelf_music_style.h"
#include "shelf_music_ui.h"
#include "shelf_notify.h"
#include "shelf_notify_ui.h"
#include "shelf_drawer.h"

void shelf_settings_preview_scroll(int y);

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#define W SHELF_W
#define H SHELF_H

static uint16_t frame[W * H];
static uint32_t fake_tick;

static uint32_t tick_cb(void)
{
    return fake_tick;
}

static void flush_noop(lv_display_t * disp, const lv_area_t * area, uint8_t * px_map)
{
    (void) area;
    (void) px_map;
    lv_display_flush_ready(disp);
}

static void advance(int ms)
{
    for (int t = 0; t < ms; t += 16) {
        fake_tick += 16;
        lv_timer_handler();
    }
    lv_refr_now(NULL);
}

static lv_obj_t * find_label(lv_obj_t * obj, const char * text)
{
    uint32_t n = lv_obj_get_child_count(obj);
    for (uint32_t i = 0; i < n; i++) {
        lv_obj_t * child = lv_obj_get_child(obj, (int32_t) i);
        if (lv_obj_check_type(child, &lv_label_class) &&
            strcmp(lv_label_get_text(child), text) == 0)
            return child;
        lv_obj_t * found = find_label(child, text);
        if (found) return found;
    }
    return NULL;
}

static void save(const char * dir, const char * name)
{
    char path[512];
    snprintf(path, sizeof(path), "%s/%s", dir, name);
    FILE * fp = fopen(path, "wb");
    if (!fp) {
        perror(path);
        return;
    }
    fwrite(frame, 1, sizeof(frame), fp);
    fclose(fp);
    fprintf(stderr, "wrote %s\n", path);
}

int main(int argc, char ** argv)
{
    const char * dir = argc > 1 ? argv[1] : "/tmp";
    const char * only = argc > 2 ? argv[2] : "all";

    lv_init();
    lv_tick_set_cb(tick_cb);

    lv_display_t * disp = lv_display_create(W, H);
    lv_display_set_color_format(disp, LV_COLOR_FORMAT_RGB565);
    lv_display_set_buffers(disp, frame, NULL, sizeof(frame), LV_DISPLAY_RENDER_MODE_DIRECT);
    lv_display_set_flush_cb(disp, flush_noop);

    shelf_ui_init(disp);

    if (strcmp(only, "eq") == 0 || strcmp(only, "settings-eq") == 0) {
        shelf_preview_show_page(0);
        advance(200);
        shelf_preview_open_app("settings");
        advance(800);
        lv_obj_t * label = find_label(lv_screen_active(), "音效");
        if (label)
            lv_obj_send_event(lv_obj_get_parent(label), LV_EVENT_SHORT_CLICKED, NULL);
        advance(800);
        save(dir, strcmp(only, "eq") == 0 ? "eq.raw" : "settings_eq.raw");
        return 0;
    }

    if (strcmp(only, "settings-peq") == 0 ||
        strcmp(only, "settings-mseb") == 0 ||
        strcmp(only, "settings-fx") == 0) {
        const char * item = strcmp(only, "settings-peq") == 0 ? "参数均衡" :
                            strcmp(only, "settings-mseb") == 0 ? "MSEB" : "音质增强";
        shelf_preview_show_page(0);
        advance(200);
        shelf_preview_open_app("settings");
        advance(800);
        lv_obj_t * label = find_label(lv_screen_active(), item);
        if (label)
            lv_obj_send_event(lv_obj_get_parent(label), LV_EVENT_SHORT_CLICKED, NULL);
        advance(800);
        save(dir, strcmp(only, "settings-peq") == 0 ? "settings_peq.raw" :
                   strcmp(only, "settings-mseb") == 0 ? "settings_mseb.raw" :
                                                        "settings_fx.raw");
        return 0;
    }

    if (strcmp(only, "settings-audio") == 0) {
        shelf_preview_show_page(0);
        advance(200);
        shelf_preview_open_app("settings");
        advance(800);
        lv_obj_t * label = find_label(lv_screen_active(), "音频输出");
        if (label)
            lv_obj_send_event(lv_obj_get_parent(label), LV_EVENT_SHORT_CLICKED, NULL);
        advance(800);
        save(dir, "settings_audio.raw");
        return 0;
    }

    if (strcmp(only, "settings-scrolled") == 0) {
        shelf_preview_show_page(0);
        advance(200);
        shelf_preview_open_app("settings");
        advance(1000);
        shelf_settings_preview_scroll(140);
        advance(400);
        save(dir, "settings_scrolled.raw");
        return 0;
    }

    if (strcmp(only, "settings-music-ui") == 0 ||
        strcmp(only, "settings-music-ui-qq") == 0) {
        shelf_preview_show_page(0);
        advance(200);
        shelf_preview_open_app("settings");
        advance(800);
        lv_obj_t * label = find_label(lv_screen_active(), "音乐界面");
        if (label)
            lv_obj_send_event(lv_obj_get_parent(label), LV_EVENT_SHORT_CLICKED, NULL);
        advance(800);
        if (strcmp(only, "settings-music-ui-qq") == 0) {
            lv_obj_t * row = find_label(lv_screen_active(), "QQ 音乐风格");
            if (row)
                lv_obj_send_event(lv_obj_get_parent(row), LV_EVENT_SHORT_CLICKED, NULL);
            advance(400);
            save(dir, "settings_music_ui_qq.raw");
        } else {
            save(dir, "settings_music_ui.raw");
        }
        return 0;
    }

    if (strcmp(only, "music-qq") == 0 || strcmp(only, "music-classic") == 0 ||
        strcmp(only, "music-apple-scrolled") == 0) {
        if (strcmp(only, "music-qq") == 0)
            shelf_music_ui_preview_style(SHELF_MUSIC_STYLE_QQ);
        else if (strcmp(only, "music-classic") == 0)
            shelf_music_ui_preview_style(SHELF_MUSIC_STYLE_CLASSIC);
        else
            shelf_music_ui_preview_style(SHELF_MUSIC_STYLE_APPLE);
        shelf_preview_show_page(0);
        advance(200);
        shelf_preview_open_app("music");
        advance(1200);
        if (strcmp(only, "music-apple-scrolled") == 0) {
            shelf_music_ui_preview_scroll(140);
            advance(400);
            save(dir, "music_apple_scrolled.raw");
        } else {
            save(dir, strcmp(only, "music-qq") == 0 ? "music_qq.raw" : "music_classic.raw");
        }
        return 0;
    }

    if (strcmp(only, "settings-artist") == 0 ||
        strcmp(only, "settings-artist-toggle") == 0) {
        shelf_preview_show_page(0);
        advance(200);
        shelf_preview_open_app("settings");
        advance(800);
        lv_obj_t * label = find_label(lv_screen_active(), "歌手");
        if (label)
            lv_obj_send_event(lv_obj_get_parent(label), LV_EVENT_SHORT_CLICKED, NULL);
        advance(800);
        if (strcmp(only, "settings-artist-toggle") == 0) {
            lv_obj_t * row = find_label(lv_screen_active(), "拆分专辑艺术家");
            if (row)
                lv_obj_send_event(lv_obj_get_parent(row), LV_EVENT_SHORT_CLICKED, NULL);
            advance(300);
            lv_obj_t * xpill = find_label(lv_screen_active(), "x");
            if (xpill)
                lv_obj_send_event(lv_obj_get_parent(xpill), LV_EVENT_SHORT_CLICKED, NULL);
            advance(300);
            save(dir, "settings_artist_toggled.raw");
        } else {
            save(dir, "settings_artist.raw");
        }
        return 0;
    }

    if (strcmp(only, "music-albums") == 0 || strcmp(only, "music-lyrics") == 0 ||
        strcmp(only, "music-album-detail") == 0 ||
        strcmp(only, "music-singers") == 0 ||
        strcmp(only, "music-singer-detail") == 0) {
        shelf_preview_show_page(0);
        advance(200);
        shelf_preview_open_app("music");
        advance(1200);
        if (strcmp(only, "music-albums") == 0) {
            lv_obj_t * label = find_label(lv_screen_active(), "专辑");
            if (label)
                lv_obj_send_event(lv_obj_get_parent(label), LV_EVENT_SHORT_CLICKED, NULL);
            advance(500);
            save(dir, "music_albums.raw");
        } else if (strcmp(only, "music-album-detail") == 0) {
            lv_obj_t * tab = find_label(lv_screen_active(), "专辑");
            if (tab)
                lv_obj_send_event(lv_obj_get_parent(tab), LV_EVENT_SHORT_CLICKED, NULL);
            advance(400);
            lv_obj_t * album = find_label(lv_screen_active(), "First Album");
            if (album)
                lv_obj_send_event(lv_obj_get_parent(album), LV_EVENT_SHORT_CLICKED, NULL);
            advance(500);
            save(dir, "music_album_detail.raw");
        } else if (strcmp(only, "music-singers") == 0 ||
                   strcmp(only, "music-singer-detail") == 0) {
            lv_obj_t * tab = find_label(lv_screen_active(), "歌手");
            if (tab)
                lv_obj_send_event(lv_obj_get_parent(tab), LV_EVENT_SHORT_CLICKED, NULL);
            advance(400);
            if (strcmp(only, "music-singer-detail") == 0) {
                lv_obj_t * singer = find_label(lv_screen_active(), "Beta");
                if (singer)
                    lv_obj_send_event(lv_obj_get_parent(singer), LV_EVENT_SHORT_CLICKED, NULL);
                advance(500);
                save(dir, "music_singer_detail.raw");
            } else {
                advance(500);
                save(dir, "music_singers.raw");
            }
        } else {
            lv_obj_t * label = find_label(lv_screen_active(), "歌词");
            if (label)
                lv_obj_send_event(lv_obj_get_parent(label), LV_EVENT_SHORT_CLICKED, NULL);
            advance(500);
            save(dir, "music_lyrics.raw");
        }
        return 0;
    }

    if (strncmp(only, "open:", 5) == 0) {
        char name[96];
        shelf_preview_show_page(0);
        advance(200);
        shelf_preview_open_app(only + 5);
        advance(1500);
        snprintf(name, sizeof(name), "%s.raw", only + 5);
        save(dir, name);
        return 0;
    }

    if (strcmp(only, "drawer") == 0 || strcmp(only, "drawer-music") == 0) {
        shelf_preview_show_page(0);
        advance(300);
        if (strcmp(only, "drawer-music") == 0) {
            shelf_preview_open_app("music");
            advance(1000);
        }
        shelf_drawer_open();
        advance(500);
        save(dir, strcmp(only, "drawer-music") == 0 ? "drawer_music.raw" : "drawer.raw");
        return 0;
    }

    if (strcmp(only, "notify") == 0) {
        advance(500);
        shelf_notify_ui_open_shade();
        advance(500);
        save(dir, "notify.raw");
        return 0;
    }

    if (strcmp(only, "notes-save") == 0) {
        shelf_preview_show_page(0);
        advance(200);
        shelf_preview_open_app("notes");
        advance(1200);
        lv_obj_t * label = find_label(lv_screen_active(), "保存");
        if (label) {
            lv_obj_send_event(lv_obj_get_parent(label), LV_EVENT_SHORT_CLICKED, NULL);
            shelf_log("preview: notes save clicked");
        } else {
            shelf_log("preview: notes save button not found");
        }
        advance(800);
        shelf_notify_ui_open_shade();
        advance(500);
        save(dir, "notes_notify.raw");
        return 0;
    }

    if (strcmp(only, "banner") == 0) {
        advance(300);
        shelf_notify_post("calculator", NULL, "计算器", "12 + 3 = 15", 1);
        advance(600);
        save(dir, "banner.raw");
        return 0;
    }

    if (strcmp(only, "app") == 0) {
        shelf_preview_show_page(0);
        advance(200);
        shelf_preview_open_app("music");
        advance(700);
        save(dir, "app.raw");
        return 0;
    }

    advance(400);
    save(dir, "home.raw");

    shelf_preview_show_page(1);
    advance(250);
    save(dir, "page2.raw");

    shelf_preview_show_page(0);
    advance(250);
    shelf_preview_open_app("music");
    advance(700);
    save(dir, "app.raw");

    return 0;
}
