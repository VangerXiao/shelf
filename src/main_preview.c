/* Host preview: renders a few Shelf states to raw RGB565 frames so layout and
 * animations can be checked on a PC without touching a device. */
#include "shelf.h"
#include "shelf_music_style.h"
#include "shelf_music_ui.h"
#include "shelf_notify.h"
#include "shelf_notify_ui.h"
#include "shelf_drawer.h"
#include "shelf_ime.h"
#include "shelf_wifi.h"
#include "shelf_bt.h"
#include "shelf_otg.h"
#include "shelf_gallery.h"
#include "shelf_lockscreen.h"

void shelf_settings_preview_scroll(int y);

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#define W SHELF_W
#define H SHELF_H

static uint16_t frame[W * H];
static uint32_t fake_tick;
static int g_fake_ptr_x;
static int g_fake_ptr_y;
static int g_fake_ptr_stop_x;
static int g_fake_ptr_stop_y;
static int g_fake_ptr_auto_dx;
static int g_fake_ptr_auto_dy;
static bool g_fake_ptr_down;
static lv_indev_t * g_fake_ptr;

static void fake_ptr_read(lv_indev_t * indev, lv_indev_data_t * data)
{
    (void) indev;
    if (g_fake_ptr_down && g_fake_ptr_auto_dy) {
        g_fake_ptr_y += g_fake_ptr_auto_dy;
        if ((g_fake_ptr_auto_dy < 0 && g_fake_ptr_y <= g_fake_ptr_stop_y) ||
            (g_fake_ptr_auto_dy > 0 && g_fake_ptr_y >= g_fake_ptr_stop_y)) {
            g_fake_ptr_y = g_fake_ptr_stop_y;
            g_fake_ptr_auto_dy = 0;
        }
    }
    if (g_fake_ptr_down && g_fake_ptr_auto_dx) {
        g_fake_ptr_x += g_fake_ptr_auto_dx;
        if ((g_fake_ptr_auto_dx < 0 && g_fake_ptr_x <= g_fake_ptr_stop_x) ||
            (g_fake_ptr_auto_dx > 0 && g_fake_ptr_x >= g_fake_ptr_stop_x)) {
            g_fake_ptr_x = g_fake_ptr_stop_x;
            g_fake_ptr_auto_dx = 0;
        }
    }
    data->point.x = g_fake_ptr_x;
    data->point.y = g_fake_ptr_y;
    data->state = g_fake_ptr_down ? LV_INDEV_STATE_PRESSED : LV_INDEV_STATE_RELEASED;
}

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

static void fake_swipe_up(int x, int from_y, int to_y)
{
    if (!g_fake_ptr) {
        g_fake_ptr = lv_indev_create();
        lv_indev_set_type(g_fake_ptr, LV_INDEV_TYPE_POINTER);
        lv_indev_set_read_cb(g_fake_ptr, fake_ptr_read);
        lv_indev_set_display(g_fake_ptr, lv_display_get_default());
    }
    g_fake_ptr_x = x;
    g_fake_ptr_y = from_y;
    g_fake_ptr_stop_y = to_y;
    g_fake_ptr_auto_dx = 0;
    g_fake_ptr_auto_dy = from_y > to_y ? -8 : 8;
    g_fake_ptr_down = true;
    advance(400);
    g_fake_ptr_auto_dy = 0;
    g_fake_ptr_down = false;
    advance(50);
}

static void fake_drag(int x0, int y0, int x1, int y1)
{
    if (!g_fake_ptr) {
        g_fake_ptr = lv_indev_create();
        lv_indev_set_type(g_fake_ptr, LV_INDEV_TYPE_POINTER);
        lv_indev_set_read_cb(g_fake_ptr, fake_ptr_read);
        lv_indev_set_display(g_fake_ptr, lv_display_get_default());
    }
    g_fake_ptr_x = x0;
    g_fake_ptr_y = y0;
    g_fake_ptr_stop_x = x1;
    g_fake_ptr_stop_y = y1;
    g_fake_ptr_auto_dx = x0 < x1 ? 8 : -8;
    g_fake_ptr_auto_dy = y0 < y1 ? 8 : -8;
    g_fake_ptr_down = true;
    advance(500);
    g_fake_ptr_auto_dx = 0;
    g_fake_ptr_auto_dy = 0;
    g_fake_ptr_down = false;
    advance(400);
}

static void fake_drag_hold(int x0, int y0, int x1, int y1)
{
    if (!g_fake_ptr) {
        g_fake_ptr = lv_indev_create();
        lv_indev_set_type(g_fake_ptr, LV_INDEV_TYPE_POINTER);
        lv_indev_set_read_cb(g_fake_ptr, fake_ptr_read);
        lv_indev_set_display(g_fake_ptr, lv_display_get_default());
    }
    g_fake_ptr_x = x0;
    g_fake_ptr_y = y0;
    g_fake_ptr_stop_x = x1;
    g_fake_ptr_stop_y = y1;
    g_fake_ptr_auto_dx = x0 < x1 ? 8 : -8;
    g_fake_ptr_auto_dy = y0 < y1 ? 8 : -8;
    g_fake_ptr_down = true;
    advance(300);
    g_fake_ptr_auto_dx = 0;
    g_fake_ptr_auto_dy = 0;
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

static lv_obj_t * find_textarea(lv_obj_t * obj)
{
    uint32_t n = lv_obj_get_child_count(obj);
    for (uint32_t i = 0; i < n; i++) {
        lv_obj_t * child = lv_obj_get_child(obj, (int32_t) i);
        if (lv_obj_check_type(child, &lv_textarea_class)) return child;
        lv_obj_t * found = find_textarea(child);
        if (found) return found;
    }
    return NULL;
}

static bool click_label(const char * text)
{
    lv_obj_t * l = find_label(lv_screen_active(), text);
    if (!l && lv_layer_top()) l = find_label(lv_layer_top(), text);
    if (!l) return false;
    lv_obj_t * p = lv_obj_get_parent(l);
    lv_obj_send_event(p ? p : l, LV_EVENT_SHORT_CLICKED, NULL);
    return true;
}

static bool click_at(int x, int y)
{
    /* Respect clipping and z-order, including the floating navigation bar. */
    lv_point_t point = {x, y};
    lv_obj_t * best = lv_indev_search_obj(lv_layer_top(), &point);
    if (!best) best = lv_indev_search_obj(lv_screen_active(), &point);
    if (!best) return false;
    lv_obj_send_event(best, LV_EVENT_SHORT_CLICKED, NULL);
    if (lv_obj_is_valid(best)) lv_obj_send_event(best, LV_EVENT_CLICKED, NULL);
    return true;
}

static bool open_settings_item(const char * group, const char * item)
{
    if (!click_label(group)) return false;
    advance(600);
    if (!click_label(item)) return false;
    advance(600);
    return true;
}

static void write_fake_playing_state(void)
{
    FILE * f = fopen("/tmp/shelfd.state", "w");
    if (!f) return;
    fprintf(f, "state=playing\ntrack=1\ntotal=8\nscanning=0\n"
               "position_ms=72000\nduration_ms=245000\n"
               "title=test-heaac\nerror=\nmode=repeat_all\nrgain=off\n"
               "queue=4\nqpos=1\n");
    fclose(f);
    f = fopen("/tmp/shelfd.queue", "w");
    if (!f) return;
    fprintf(f, "1\n2\n3\n0\n");
    fclose(f);
}

static void write_fake_home_state(void)
{
    FILE * f = fopen("/tmp/shelfd.state", "w");
    if (!f) return;
    fprintf(f, "state=playing\ntrack=9\ntotal=18\nscanning=0\n"
               "position_ms=1200\nduration_ms=4048\n"
               "title=内嵌封面歌词 MP3\nerror=\nmode=repeat_all\nrgain=off\n"
               "queue=1\nqpos=0\n");
    fclose(f);
    f = fopen("/tmp/shelfd.queue", "w");
    if (!f) return;
    fprintf(f, "9\n");
    fclose(f);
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

    if (strcmp(only, "home-cc") == 0) {
        shelf_preview_show_page(0);
        advance(200);
        bool hit = click_at(248, 24);
        advance(400);
        shelf_log("preview: home control-center hit=%d open=%d", hit ? 1 : 0,
                  shelf_drawer_is_open() ? 1 : 0);
        save(dir, "home_control_center.raw");
        return 0;
    }

    if (strcmp(only, "app-swipe") == 0) {
        shelf_preview_show_page(0);
        advance(200);
        shelf_preview_open_app("settings");
        advance(1600);
        fake_swipe_up(240, 790, 650);
        advance(1000);
        lv_obj_t * still = find_label(lv_screen_active(), "音乐与界面");
        shelf_log("preview: swipe settings still_open=%d", still ? 1 : 0);
        save(dir, "app_swipe.raw");
        return 0;
    }

    if (strcmp(only, "app-swipe-nav") == 0) {
        shelf_preview_show_page(0);
        advance(200);
        shelf_preview_open_app("music");
        advance(2000);
        fake_swipe_up(240, 720, 580);
        advance(1000);
        save(dir, "app_swipe_nav.raw");
        return 0;
    }

    if (strcmp(only, "app-chrome") == 0) {
        shelf_preview_show_page(0);
        advance(200);
        shelf_preview_open_app("settings");
        advance(900);
        shelf_log("preview: app chrome before close");
        bool hit = click_at(240, 780);
        advance(900);
        shelf_log("preview: app close hit=%d", hit ? 1 : 0);
        save(dir, "app_chrome_closed.raw");
        return 0;
    }

    if (strcmp(only, "eq") == 0 || strcmp(only, "settings-eq") == 0) {
        shelf_preview_show_page(0);
        advance(200);
        shelf_preview_open_app("settings");
        advance(800);
        open_settings_item("音频", "音效");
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
        open_settings_item("音频", item);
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
        open_settings_item("音频", "音频输出");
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
        open_settings_item("音乐与界面", "音乐界面");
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

    if (strcmp(only, "music-browse") == 0) {
        shelf_preview_show_page(0);
        advance(200);
        shelf_preview_open_app("music");
        advance(1200);
        const char * pages[] = {"artists.raw", "library.raw", "folders.raw", "music.raw"};
        for (int i = 0; i < 4; i++) {
            if (!click_at(72 + ((i + 1) % 4) * 112, 720)) return 1;
            advance(300);
            save(dir, pages[i]);
        }
        return 0;
    }

    if (strcmp(only, "music-home-playing") == 0) {
        write_fake_home_state();
        shelf_preview_show_page(0);
        advance(200);
        shelf_preview_open_app("music");
        advance(1200);
        save(dir, "music_home_playing.raw");
        return 0;
    }

    if (strcmp(only, "music-home-scrolled") == 0) {
        write_fake_home_state();
        shelf_preview_show_page(0);
        advance(200);
        shelf_preview_open_app("music");
        advance(1200);
        shelf_music_ui_preview_home_scroll(368);
        advance(600);
        save(dir, "music_home_scrolled.raw");
        return 0;
    }

    if (strcmp(only, "music-home-scrollback") == 0) {
        write_fake_home_state();
        shelf_preview_show_page(0);
        advance(200);
        shelf_preview_open_app("music");
        advance(1200);
        shelf_music_ui_preview_home_scroll(368);
        advance(600);
        shelf_music_ui_preview_home_scroll(0);
        advance(600);
        save(dir, "music_home_scrollback.raw");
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
        open_settings_item("音乐与界面", "歌手");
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

    if (strcmp(only, "music-home-list") == 0) {
        shelf_preview_show_page(0);
        advance(200);
        shelf_preview_open_app("music");
        advance(1200);
        click_label("曲库");
        advance(700);
        save(dir, "music_home_list.raw");
        return 0;
    }

    if (strcmp(only, "music-list-home") == 0) {
        shelf_preview_show_page(0);
        advance(200);
        shelf_preview_open_app("music");
        advance(900);
        shelf_music_ui_preview_list();
        advance(400);
        bool hit = click_at(60, 22);
        advance(500);
        shelf_log("preview: music list home hit=%d", hit ? 1 : 0);
        save(dir, "music_list_home.raw");
        return 0;
    }

    if (strcmp(only, "music-wps-queue") == 0) {
        write_fake_playing_state();
        shelf_preview_show_page(0);
        advance(200);
        shelf_preview_open_app("music");
        advance(900);
        shelf_music_ui_preview_wps();
        advance(500);
        bool hit = click_at(436, 52);
        advance(500);
        shelf_log("preview: music WPS queue hit=%d", hit ? 1 : 0);
        save(dir, "music_wps_queue.raw");
        return 0;
    }

    if (strcmp(only, "wps-screenshot") == 0) {
        write_fake_playing_state();
        shelf_preview_show_page(0);
        advance(200);
        shelf_preview_open_app("music");
        advance(900);
        shelf_music_ui_preview_wps();
        advance(600);
        shelf_preview_screenshot();
        advance(200);
        return 0;
    }

    if (strcmp(only, "music-wps-xml-cycle") == 0) {
        write_fake_playing_state();
        shelf_preview_show_page(0);
        advance(200);
        shelf_preview_open_app("music");
        advance(900);
        shelf_music_ui_preview_wps();
        advance(500);
        save(dir, "cycle_open.raw");
        click_at(240, 300);
        advance(600);
        save(dir, "cycle_lyrics.raw");
        click_at(240, 300);
        advance(600);
        save(dir, "cycle_closed.raw");
        click_at(32, 80);
        advance(600);
        shelf_music_ui_preview_wps();
        advance(600);
        save(dir, "cycle_reopen.raw");
        return 0;
    }

    if (strcmp(only, "music-list") == 0 || strcmp(only, "music-wps") == 0 ||
        strcmp(only, "music-wps-lyrics") == 0 ||
        strcmp(only, "music-wps-compas") == 0 ||
        strcmp(only, "music-wps-minimal") == 0 ||
        strcmp(only, "music-queue") == 0) {
        write_fake_playing_state();
        shelf_preview_show_page(0);
        advance(200);
        shelf_preview_open_app("music");
        advance(900);
        if (strcmp(only, "music-wps") == 0 || strcmp(only, "music-wps-lyrics") == 0 ||
            strcmp(only, "music-wps-compas") == 0 ||
            strcmp(only, "music-wps-minimal") == 0) {
            shelf_music_ui_preview_wps();
            if (strcmp(only, "music-wps-compas") == 0)
                shelf_music_ui_preview_wps_layout(1);
            else if (strcmp(only, "music-wps-minimal") == 0)
                shelf_music_ui_preview_wps_layout(2);
            if (strcmp(only, "music-wps-lyrics") == 0)
                shelf_music_ui_preview_wps_lyrics();
            advance(500);
        } else if (strcmp(only, "music-queue") == 0) {
            shelf_music_ui_preview_list();
            advance(400);
            shelf_music_ui_preview_queue();
            advance(500);
        } else {
            shelf_music_ui_preview_list();
            advance(500);
        }
        save(dir, only);
        return 0;
    }

    if (strcmp(only, "calc-result") == 0) {
        shelf_preview_show_page(0);
        advance(200);
        shelf_preview_open_app("calculator");
        advance(800);
        static const char * const seq[] = {"1", "2", "×", "3", "+", "4"};
        for (size_t i = 0; i < sizeof(seq) / sizeof(seq[0]); i++) {
            click_label(seq[i]);
            advance(80);
        }
        click_label("=");
        advance(500);
        save(dir, "calc_result.raw");
        return 0;
    }

    if (strcmp(only, "ime-notes") == 0 || strcmp(only, "ime-cn") == 0) {
        shelf_preview_show_page(0);
        advance(200);
        shelf_preview_open_app("notes");
        advance(900);
        click_label("新建");
        advance(600);
        lv_obj_t * ta = find_textarea(lv_screen_active());
        if (ta) lv_obj_send_event(ta, LV_EVENT_CLICKED, NULL);
        advance(600);
        if (strcmp(only, "ime-cn") == 0) {
            shelf_ime_preview_set_cn(true);
            advance(200);
            shelf_ime_preview_type("ni");
            advance(400);
        }
        save(dir, strcmp(only, "ime-cn") == 0 ? "ime_cn.raw" : "ime_notes.raw");
        return 0;
    }

    if (strcmp(only, "settings-wifi") == 0 || strcmp(only, "settings-bt") == 0 ||
        strcmp(only, "settings-bt-dac") == 0 || strcmp(only, "settings-otg") == 0) {
        if (strcmp(only, "settings-wifi") == 0) {
            shelf_wifi_state_t ws;
            memset(&ws, 0, sizeof(ws));
            ws.enabled = true;
            ws.associated = true;
            snprintf(ws.ssid, sizeof(ws.ssid), "HomeWiFi");
            snprintf(ws.ip, sizeof(ws.ip), "192.168.1.23");
            ws.signal = 3;
            ws.ap_count = 3;
            snprintf(ws.aps[0].ssid, sizeof(ws.aps[0].ssid), "HomeWiFi");
            ws.aps[0].signal = 4; ws.aps[0].secured = true; ws.aps[0].saved = true;
            snprintf(ws.aps[1].ssid, sizeof(ws.aps[1].ssid), "ChinaNet-5G");
            ws.aps[1].signal = 3; ws.aps[1].secured = true;
            snprintf(ws.aps[2].ssid, sizeof(ws.aps[2].ssid), "Guest");
            ws.aps[2].signal = 1; ws.aps[2].secured = false;
            ws.saved_count = 1;
            snprintf(ws.saved[0].ssid, sizeof(ws.saved[0].ssid), "HomeWiFi");
            ws.saved[0].id = 0; ws.saved[0].current = true;
            shelf_wifi_preview_set(&ws);
        } else if (strcmp(only, "settings-bt") == 0) {
            shelf_bt_state_t bs;
            memset(&bs, 0, sizeof(bs));
            bs.enabled = true;
            bs.adapter_present = true;
            bs.connected = true;
            bs.audio_connected = true;
            snprintf(bs.conn_mac, sizeof(bs.conn_mac), "30:21:40:AA:BB:CC");
            snprintf(bs.conn_name, sizeof(bs.conn_name), "WH-1000XM5");
            bs.dev_count = 3;
            bs.transmit_enabled = true;
            bs.transmit_active = true;
            snprintf(bs.message, sizeof(bs.message), "蓝牙发射已开启");
            snprintf(bs.devs[0].mac, sizeof(bs.devs[0].mac), "30:21:40:AA:BB:CC");
            snprintf(bs.devs[0].name, sizeof(bs.devs[0].name), "WH-1000XM5");
            bs.devs[0].paired = true; bs.devs[0].connected = true; bs.devs[0].rssi = -45;
            snprintf(bs.devs[1].mac, sizeof(bs.devs[1].mac), "40:11:22:33:44:55");
            snprintf(bs.devs[1].name, sizeof(bs.devs[1].name), "Redmi Buds 5");
            bs.devs[1].rssi = -62;
            snprintf(bs.devs[2].mac, sizeof(bs.devs[2].mac), "50:66:77:88:99:AA");
            snprintf(bs.devs[2].name, sizeof(bs.devs[2].name), "JBL Flip 6");
            bs.devs[2].paired = true; bs.devs[2].rssi = -70;
            shelf_bt_preview_set(&bs);
        } else if (strcmp(only, "settings-bt-dac") == 0) {
            shelf_bt_state_t bs;
            memset(&bs, 0, sizeof(bs));
            bs.enabled = true;
            bs.adapter_present = true;
            bs.dac_mode = true;
            bs.dac_receiving = true;
            bs.connected = true;
            bs.dac_phone_control = true;
            snprintf(bs.conn_mac, sizeof(bs.conn_mac), "7C:11:22:33:44:55");
            snprintf(bs.conn_name, sizeof(bs.conn_name), "Xiaomi 14");
            snprintf(bs.dac_mac, sizeof(bs.dac_mac), "7C:11:22:33:44:55");
            snprintf(bs.dac_status, sizeof(bs.dac_status), "playing");
            snprintf(bs.dac_title, sizeof(bs.dac_title), "夜曲");
            snprintf(bs.dac_artist, sizeof(bs.dac_artist), "周杰伦");
            snprintf(bs.dac_album, sizeof(bs.dac_album), "十一月的萧邦");
            bs.dac_duration_ms = 225000;
            bs.dac_position_ms = 47000;
            if (access("/r1fw/work/shelf_preview/bt_cover.jpg", R_OK) == 0)
                snprintf(bs.dac_art_path, sizeof(bs.dac_art_path),
                         "/r1fw/work/shelf_preview/bt_cover.jpg");
            snprintf(bs.message, sizeof(bs.message), "蓝牙 DAC 正在接收：Xiaomi 14");
            shelf_bt_preview_set(&bs);
        } else {
            shelf_otg_state_t os;
            memset(&os, 0, sizeof(os));
            os.enabled = true;
            os.count = 1;
            snprintf(os.drives[0].device, sizeof(os.drives[0].device), "sda1");
            snprintf(os.drives[0].mount, sizeof(os.drives[0].mount), "/card/USB1");
            snprintf(os.drives[0].label, sizeof(os.drives[0].label), "SANDISK");
            snprintf(os.drives[0].fstype, sizeof(os.drives[0].fstype), "exfat");
            shelf_otg_preview_set(&os);
        }
        shelf_preview_show_page(0);
        advance(200);
        shelf_preview_open_app("settings");
        advance(800);
        click_label("连接");
        advance(600);
        click_label(strcmp(only, "settings-wifi") == 0 ? "无线网络" :
                    (strcmp(only, "settings-bt") == 0 || strcmp(only, "settings-bt-dac") == 0) ? "蓝牙" :
                    "USB OTG");
        advance(600);
        const char * name = strcmp(only, "settings-wifi") == 0 ? "settings_wifi.raw" :
                            strcmp(only, "settings-bt") == 0 ? "settings_bt.raw" :
                            strcmp(only, "settings-bt-dac") == 0 ? "settings_bt_dac.raw" :
                                                              "settings_otg.raw";
        save(dir, name);
        return 0;
    }

    if (strcmp(only, "settings-wps") == 0 || strcmp(only, "settings-keys") == 0 ||
        strcmp(only, "settings-search") == 0) {
        shelf_preview_show_page(0);
        advance(200);
        shelf_preview_open_app("settings");
        advance(800);
        if (strcmp(only, "settings-wps") == 0) {
            click_label("音乐与界面");
            advance(600);
            click_label("播放界面");
            advance(600);
            save(dir, "settings_wps.raw");
        } else if (strcmp(only, "settings-keys") == 0) {
            click_label("系统");
            advance(600);
            click_label("按键设置");
            advance(600);
            save(dir, "settings_keys.raw");
        } else {
            lv_obj_t * ta = find_textarea(lv_screen_active());
            if (ta) lv_textarea_set_text(ta, "按键");
            advance(400);
            save(dir, "settings_search.raw");
        }
        return 0;
    }

    if (strcmp(only, "gallery-view") == 0 || strcmp(only, "gallery-info") == 0 ||
        strcmp(only, "gallery-swipe") == 0 || strcmp(only, "gallery-hold") == 0 ||
        strcmp(only, "gallery-flick") == 0) {
        shelf_preview_show_page(0);
        advance(200);
        shelf_preview_open_app("photos");
        advance(1600);
        const char * env = getenv("SHELF_ROOT");
        if (!env || !env[0]) env = "/r1fw/work/shelf_card";
        char p1[640], p2[640], p3[640];
        snprintf(p1, sizeof(p1), "%s/Pictures/sample-sunset.jpg", env);
        snprintf(p2, sizeof(p2), "%s/Pictures/sample-ocean.jpg", env);
        snprintf(p3, sizeof(p3), "%s/Pictures/sample-portrait.png", env);
        const char * paths[3] = { p1, p2, p3 };
        shelf_gallery_open_viewer(paths, 3, 0);
        advance(500);
        if (strcmp(only, "gallery-info") == 0) {
            click_label("信息");
            advance(400);
            save(dir, "gallery_info.raw");
        } else if (strcmp(only, "gallery-swipe") == 0) {
            fake_drag(400, 400, 120, 400);
            save(dir, "gallery_swipe.raw");
        } else if (strcmp(only, "gallery-hold") == 0) {
            fake_drag_hold(400, 400, 120, 400);
            save(dir, "gallery_hold.raw");
        } else if (strcmp(only, "gallery-flick") == 0) {
            if (!g_fake_ptr) {
                g_fake_ptr = lv_indev_create();
                lv_indev_set_type(g_fake_ptr, LV_INDEV_TYPE_POINTER);
                lv_indev_set_read_cb(g_fake_ptr, fake_ptr_read);
                lv_indev_set_display(g_fake_ptr, lv_display_get_default());
            }
            g_fake_ptr_x = 400;
            g_fake_ptr_y = 400;
            g_fake_ptr_auto_dx = 0;
            g_fake_ptr_auto_dy = 0;
            g_fake_ptr_down = true;
            advance(32);
            g_fake_ptr_x = 160;
            advance(32);
            g_fake_ptr_down = false;
            advance(500);
            save(dir, "gallery_flick.raw");
        } else {
            save(dir, "gallery_view.raw");
        }
        return 0;
    }

    if (strcmp(only, "lock") == 0) {
        shelf_preview_show_page(0);
        advance(300);
        shelf_lockscreen_lock_now();
        advance(500);
        save(dir, "lock.raw");
        return 0;
    }

    if (strcmp(only, "lock-unlock") == 0) {
        shelf_preview_show_page(0);
        advance(300);
        shelf_lockscreen_lock_now();
        advance(300);
        click_label("上滑解锁");
        advance(500);
        save(dir, "lock_unlock.raw");
        return 0;
    }

    if (strcmp(only, "settings-lock") == 0) {
        shelf_preview_show_page(0);
        advance(200);
        shelf_preview_open_app("settings");
        advance(800);
        click_label("系统");
        advance(600);
        click_label("锁屏");
        advance(600);
        save(dir, "settings_lock.raw");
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

    if (strcmp(only, "drawer-notify") == 0) {
        shelf_preview_show_page(0);
        advance(300);
        shelf_drawer_open();
        advance(500);
        click_label("通知");
        advance(600);
        save(dir, "drawer_notify.raw");
        return 0;
    }

    if (strcmp(only, "drawer-notify-item") == 0) {
        shelf_preview_show_page(0);
        advance(300);
        shelf_notify_clear_all();
        shelf_notify_post("calculator", NULL, "计算器", "12 + 3 = 15", 1);
        advance(500);
        shelf_drawer_open_notifications();
        advance(700);
        save(dir, "drawer_notify_item.raw");
        click_label("计算器");
        advance(700);
        save(dir, "drawer_notify_opened.raw");
        return 0;
    }

    if (strcmp(only, "notify") == 0) {
        advance(500);
        shelf_drawer_open_notifications();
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
        shelf_drawer_open_notifications();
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

    if (strcmp(only, "ons") == 0 || strcmp(only, "pymo") == 0) {
        shelf_preview_show_page(0);
        advance(200);
        shelf_preview_open_app(only);
        advance(700);
        save(dir, only[0] == 'o' ? "ons.raw" : "pymo.raw");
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
