/* Host preview: renders a few Shelf states to raw RGB565 frames so layout and
 * animations can be checked on a PC without touching a device. */
#include "shelf.h"
#include "shelf_music_style.h"
#include "shelf_music_ui.h"
#include "shelf_notify.h"
#include "shelf_notify_ui.h"
#include "shelf_drawer.h"
#include "shelf_ime.h"
#include "shelf_lyrics.h"
#include "shelf_oobe.h"
#include "shelf_wps_xml.h"
#include "shelf_adb.h"
#include "shelf_airplay.h"
#include "shelf_dlna.h"
#include "shelf_mass_storage.h"
#include "shelf_mtp.h"
#include "shelf_wifi.h"
#include "shelf_bt.h"
#include "shelf_otg.h"
#include "shelf_gallery.h"
#include "shelf_lockscreen.h"
#include "shelf_ui_config.h"
#include "shelf_i18n.h"
#include "shelf_vol_hud.h"

void shelf_settings_preview_scroll(int y);
void shelf_settings_preview_page(const char * name);
void shelf_settings_preview_multiboot_progress(int target, const char * label,
                                               uint64_t received, uint64_t total,
                                               const char * stage);
void shelf_preview_edit_mode(bool on);
void shelf_preview_widget_picker(bool show);
void shelf_preview_add_demo_widgets(void);
void shelf_preview_add_r23_widgets(void);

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

    if (strcmp(only, "oobe-sdb-verify") == 0) {
        /* 1. OOBE Step 0 (Language) */
        shelf_ui_set_dark_mode(false);
        shelf_ui_apply_theme();
        shelf_i18n_set_lang("zh-CN");
        shelf_oobe_launch();
        advance(200);
        save(dir, "oobe_0_lang.raw");

        /* 2. OOBE Step 1 (Wi-Fi with realistic mock scan results) */
        shelf_wifi_state_t wst;
        memset(&wst, 0, sizeof(wst));
        wst.enabled = true;
        wst.associated = true;
        snprintf(wst.ssid, sizeof(wst.ssid), "Studio_5G");
        wst.ap_count = 3;
        snprintf(wst.aps[0].ssid, sizeof(wst.aps[0].ssid), "Studio_5G");
        wst.aps[0].secured = true; wst.aps[0].signal = 4;
        snprintf(wst.aps[1].ssid, sizeof(wst.aps[1].ssid), "Home_Fiber");
        wst.aps[1].secured = true; wst.aps[1].signal = 3;
        snprintf(wst.aps[2].ssid, sizeof(wst.aps[2].ssid), "Cafe_Guest");
        wst.aps[2].secured = false; wst.aps[2].signal = 2;
        wst.seq = 10;
        shelf_wifi_preview_set(&wst);
        shelf_oobe_preview_step(1);
        advance(200);
        save(dir, "oobe_1_wifi.raw");

        /* 3. OOBE Step 2 (Timezone) */
        shelf_oobe_preview_step(2);
        advance(200);
        save(dir, "oobe_2_tz.raw");

        /* 4. OOBE Step 3 (Personalization) */
        shelf_oobe_preview_step(3);
        advance(200);
        save(dir, "oobe_3_theme.raw");

        /* 5. OOBE Step 4 — Scanning state (50,000 tracks in progress, button locked) */
        FILE * sf = fopen("/tmp/shelfd.state", "w");
        if (sf) {
            fprintf(sf, "state=stopped\ntrack=0\ntotal=0\nscanning=1\nmajor_scan=1\n"
                        "scan_done=18420\nscan_total=50000\ndb_rev=0\n"
                        "position_ms=0\nduration_ms=0\ntitle=\npath=\nartist=\nalbum=\n"
                        "track_no=0\nerror=\nmode=repeat_all\nrgain=off\nrgain_preamp=0.0\n"
                        "rgain_untagged=0.0\nrgain_clip=1\nqueue=0\nqpos=0\nplayed=0\n");
            fclose(sf);
        }
        shelf_oobe_preview_step(4);
        advance(300);
        save(dir, "oobe_4_scanning.raw");

        /* 6. OOBE Step 4 — Completed state (instant Ready!) */
        sf = fopen("/tmp/shelfd.state", "w");
        if (sf) {
            fprintf(sf, "state=stopped\ntrack=0\ntotal=1760\nscanning=0\nmajor_scan=0\n"
                        "scan_done=1760\nscan_total=1760\ndb_rev=1\n"
                        "position_ms=0\nduration_ms=0\ntitle=\npath=\nartist=\nalbum=\n"
                        "track_no=0\nerror=\nmode=repeat_all\nrgain=off\nrgain_preamp=0.0\n"
                        "rgain_untagged=0.0\nrgain_clip=1\nqueue=0\nqpos=0\nplayed=0\n");
            fclose(sf);
        }
        advance(350);
        save(dir, "oobe_4_ready.raw");

        /* Finish OOBE by clicking "开始使用" (x=360, y=739) */
        click_at(360, 739);
        advance(250);

        /* 7. Open Music App during a Major Incremental Scan (in-app progress page) */
        sf = fopen("/tmp/shelfd.state", "w");
        if (sf) {
            fprintf(sf, "state=stopped\ntrack=0\ntotal=1760\nscanning=1\nmajor_scan=1\n"
                        "scan_done=1420\nscan_total=3200\ndb_rev=1\n"
                        "position_ms=0\nduration_ms=0\ntitle=\npath=\nartist=\nalbum=\n"
                        "track_no=0\nerror=\nmode=repeat_all\nrgain=off\nrgain_preamp=0.0\n"
                        "rgain_untagged=0.0\nrgain_clip=1\nqueue=0\nqpos=0\nplayed=0\n");
            fclose(sf);
        }
        shelf_preview_open_app("music");
        advance(700);
        save(dir, "music_major_scan.raw");
        return 0;
    }

    if (strcmp(only, "music-fav-mode-verify") == 0) {
        /* Seed realistic Hi-Res FLAC track + state + queue for host preview */
        FILE * lf = fopen("/tmp/shelfd.list", "w");
        if (lf) {
            fprintf(lf, "/card/Music/demo_hires.flac\tA Centimetre Apart\tTensions\tMidnight Echo\t234000\tflac\t1\tTensions\t1\t96000\t2025\n");
            fprintf(lf, "/card/Music/demo_sq.flac\t3秒ルール\tTensions\t3秒ルール\t216000\tflac\t2\tTensions\t1\t44100\t2025\n");
            fclose(lf);
        }
        FILE * qf = fopen("/tmp/shelfd.queue", "w");
        if (qf) { fprintf(qf, "0\n1\n"); fclose(qf); }
        FILE * sf = fopen("/tmp/shelfd.state", "w");
        if (sf) {
            fprintf(sf, "state=playing\ntrack=0\ntotal=2\nscanning=0\nposition_ms=72000\nduration_ms=234000\n"
                        "title=A Centimetre Apart\npath=/card/Music/demo_hires.flac\nartist=Tensions\nalbum=Midnight Echo\n"
                        "track_no=1\nerror=\nmode=repeat_all\nrgain=off\nrgain_preamp=0.0\nrgain_untagged=0.0\nrgain_clip=1\n"
                        "queue=2\nqpos=0\nplayed=1\n");
            fclose(sf);
        }

        shelf_wps_xml_select("");
        shelf_preview_show_page(0);
        advance(200);
        shelf_preview_open_app("music");
        advance(800);
        save(dir, "m_home_initial.raw");

        /* Tap Home card mode 3x (repeat_all -> sequential -> repeat_one -> shuffle) & Heart 1x */
        click_at(58, 395); advance(80);
        click_at(58, 395); advance(80);
        click_at(58, 395); advance(80);
        click_at(100, 395); advance(120);
        /* Simulate shelf-musicd persisting mode=shuffle to /tmp/shelfd.state */
        sf = fopen("/tmp/shelfd.state", "w");
        if (sf) {
            fprintf(sf, "state=playing\ntrack=0\ntotal=2\nscanning=0\nposition_ms=72000\nduration_ms=234000\n"
                        "title=A Centimetre Apart\npath=/card/Music/demo_hires.flac\nartist=Tensions\nalbum=Midnight Echo\n"
                        "track_no=1\nerror=\nmode=shuffle\nrgain=off\nrgain_preamp=0.0\nrgain_untagged=0.0\nrgain_clip=1\n"
                        "queue=2\nqpos=0\nplayed=1\n");
            fclose(sf);
        }
        advance(120);
        save(dir, "m_home_shuffle_fav.raw");

        /* Open built-in WPS by tapping hero card text area */
        click_at(200, 340);
        advance(600);
        save(dir, "m_wps_builtin.raw");

        /* Open Play Queue from built-in WPS top-right button */
        click_at(440, 52);
        advance(450);
        save(dir, "m_queue.raw");

        /* Close queue & WPS, then switch to Compas XML default_waveform.xml */
        click_at(240, 80); advance(350);
        click_at(40, 52); advance(450);
        shelf_wps_xml_select("/build/card166/usr/resource/litegui/theme2/player_layouts/default_waveform.xml");
        click_at(200, 340);
        advance(600);
        save(dir, "m_wps_xml_waveform.raw");

        /* Tap order_btn on default_waveform.xml (x=57, y=696) -> shuffle -> repeat_all */
        click_at(57, 696);
        sf = fopen("/tmp/shelfd.state", "w");
        if (sf) {
            fprintf(sf, "state=playing\ntrack=0\ntotal=2\nscanning=0\nposition_ms=72000\nduration_ms=234000\n"
                        "title=A Centimetre Apart\npath=/card/Music/demo_hires.flac\nartist=Tensions\nalbum=Midnight Echo\n"
                        "track_no=1\nerror=\nmode=repeat_all\nrgain=off\nrgain_preamp=0.0\nrgain_untagged=0.0\nrgain_clip=1\n"
                        "queue=2\nqpos=0\nplayed=1\n");
            fclose(sf);
        }
        advance(250);
        save(dir, "m_wps_xml_waveform_repeat.raw");

        /* Close WPS and switch to orbit.xml with 1760 total tracks + sequential mode + arc drag */
        click_at(32, 80); advance(450);
        sf = fopen("/tmp/shelfd.state", "w");
        if (sf) {
            fprintf(sf, "state=playing\ntrack=0\ntotal=1760\nscanning=0\nposition_ms=72000\nduration_ms=234000\n"
                        "title=A Centimetre Apart\npath=/card/Music/demo_hires.flac\nartist=Tensions\nalbum=Midnight Echo\n"
                        "track_no=5\nerror=\nmode=sequential\nrgain=off\nrgain_preamp=0.0\nrgain_untagged=0.0\nrgain_clip=1\n"
                        "queue=1760\nqpos=5\nplayed=1\n");
            fclose(sf);
        }
        shelf_wps_xml_select("/build/card166/usr/resource/litegui/theme2/player_layouts/orbit.xml");
        click_at(200, 340);
        advance(600);
        save(dir, "m_wps_xml_orbit.raw");

        /* Drag along the Orbit circular progress ring from ~3 o'clock (464, 280) to 6 o'clock (240, 504) */
        fake_drag(464, 280, 240, 504);
        advance(250);
        save(dir, "m_wps_xml_orbit_dragged.raw");

        /* Close Orbit & reopen Built-in WPS in sequential mode to verify 30px list + heart */
        click_at(32, 80); advance(450);
        shelf_wps_xml_select("");
        click_at(200, 340);
        advance(600);
        save(dir, "m_wps_builtin_seq.raw");
        return 0;
    }

    if (strcmp(only, "home-status-dock") == 0) {
        shelf_preview_show_page(0);
        advance(300);
        save(dir, "home_status_dock.raw");
        return 0;
    }

    if (strcmp(only, "home-edit-mode") == 0) {
        shelf_preview_show_page(0);
        advance(200);
        shelf_preview_edit_mode(true);
        advance(200);
        save(dir, "home_edit_mode.raw");
        return 0;
    }

    if (strcmp(only, "home-widget-picker") == 0) {
        shelf_preview_show_page(0);
        advance(200);
        shelf_preview_edit_mode(true);
        shelf_preview_widget_picker(true);
        advance(400);
        save(dir, "home_widget_picker.raw");
        return 0;
    }

    if (strcmp(only, "store-drag-test") == 0) {
        extern void shelf_store_preview_load_local(const char * json_path);
        shelf_preview_show_page(0);
        advance(200);
        shelf_preview_open_app("store");
        advance(800);
        shelf_store_preview_load_local("/build/shelf/store/index.json");
        advance(300);
        fake_drag(240, 500, 240, 220);
        advance(500);
        save(dir, "store_dragged.raw");
        return 0;
    }

    if (strcmp(only, "store-components-test") == 0) {
        extern void shelf_store_preview_load_local(const char * json_path);
        extern void shelf_store_preview_tab(int tab);
        shelf_preview_show_page(0);
        advance(200);
        shelf_preview_open_app("store");
        advance(800);
        shelf_store_preview_load_local("/build/shelf_uninstall/store/index.json");
        advance(300);
        shelf_store_preview_tab(2);
        advance(400);
        save(dir, "store_components_options.raw");
        return 0;
    }

    if (strcmp(only, "store-expand-test") == 0) {
        extern void shelf_store_preview_load_local(const char * json_path);
        extern void shelf_store_preview_scroll(int y);
        shelf_preview_show_page(0);
        advance(200);
        shelf_preview_open_app("store");
        advance(800);
        shelf_store_preview_load_local("/build/shelf/store/index.json");
        advance(300);
        save(dir, "store_before.raw");
        click_at(70, 250);
        advance(400);
        save(dir, "store_expanded.raw");
        shelf_store_preview_scroll(420);
        advance(200);
        save(dir, "store_scrolled.raw");
        shelf_store_preview_load_local("/build/shelf/store/index.json");
        advance(250);
        save(dir, "store_scrolled_after.raw");
        return 0;
    }

    if (strcmp(only, "store3-verify") == 0) {
        extern void shelf_store_preview_load_local(const char * json_path);
        extern void shelf_store_preview_tab(int tab);
        shelf_ui_set_hide_app_labels(false);
        shelf_ui_set_desktop_opa_enabled(false);
        shelf_ui_refresh_app_labels();
        shelf_ui_refresh_wallpaper();

        /* 1 & 2. Desktop with MacTahoe & Delta Icons */
        shelf_ui_set_icon_pack("mactahoe");
        shelf_ui_refresh_icons();
        shelf_preview_show_page(0);
        advance(300);
        save(dir, "s3_home_mactahoe.raw");

        shelf_ui_set_icon_pack("delta");
        shelf_ui_refresh_icons();
        shelf_preview_show_page(0);
        advance(300);
        save(dir, "s3_home_delta.raw");

        shelf_ui_set_icon_pack("m3_tonal");
        shelf_ui_refresh_icons();

        /* 3, 4, 5. Open App Store -> Tab 0 (应用), Tab 1 (个性化), Tab 2 (选项) */
        shelf_preview_open_app("store");
        advance(800);
        shelf_store_preview_load_local("/build/shelf/store/index.json");
        advance(250);
        save(dir, "s3_apps.raw");

        shelf_store_preview_tab(1);
        advance(250);
        save(dir, "s3_pers.raw");

        shelf_store_preview_tab(2);
        advance(250);
        save(dir, "s3_opts.raw");
        return 0;
    }

    if (strcmp(only, "polish8-verify") == 0) {
        /* 1. Home with hide_app_labels=ON & desktop blur=ON */
        shelf_ui_set_hide_app_labels(true);
        shelf_ui_set_desktop_opa_enabled(true);
        shelf_ui_set_desktop_blur(60);
        shelf_ui_refresh_app_labels();
        shelf_ui_refresh_wallpaper();
        shelf_preview_show_page(0);
        advance(300);
        save(dir, "p8_home_hide_labels.raw");

        /* 2. Open Settings -> Personalize scrolled to bottom ("更多" without icon) */
        shelf_preview_open_app("settings");
        advance(800);
        shelf_settings_preview_page("personalize");
        advance(650);
        fake_drag(240, 680, 240, 220);
        advance(450);
        save(dir, "p8_personalize.raw");

        /* 3. Personalize -> More ("桌面添加不透明效果" + slider + "隐藏应用名称") */
        shelf_settings_preview_page("personalize-more");
        advance(650);
        save(dir, "p8_pers_more.raw");

        /* 4. EQ Menu with PEQ active badge + mutual-exclusion note */
        {
            FILE * f = fopen("/tmp/shelf-audiod.state", "w");
            if (f) {
                fprintf(f, "version=1\nvolume=50\nmax_volume=100\n"
                           "tone_mode=1\neq_enabled=0\npeq_enabled=1\nmseb_enabled=0\n");
                fclose(f);
            }
        }
        shelf_settings_preview_page("eq-menu");
        advance(650);
        save(dir, "p8_eq_menu.raw");

        /* 5. Mass Storage entry page (chevron arrow instead of switch) */
        shelf_settings_preview_page("storage");
        advance(650);
        save(dir, "p8_storage_entry.raw");

        /* 6. Fullscreen Gaussian-blurred Mass Storage overlay */
        shelf_preview_mass_storage_overlay();
        advance(200);
        save(dir, "p8_storage_overlay.raw");
        return 0;
    }

    if (strcmp(only, "round3-settings") == 0) {
        shelf_preview_show_page(0);
        advance(200);
        shelf_preview_open_app("settings");
        advance(800);

        shelf_settings_preview_page("region");
        advance(650);
        save(dir, "r3_time_main.raw");

        shelf_settings_preview_page("time-manual");
        advance(650);
        save(dir, "r3_time_manual.raw");

        shelf_settings_preview_page("timezones");
        advance(650);
        save(dir, "r3_timezones.raw");

        shelf_ui_set_desktop_opa_enabled(true);
        shelf_settings_preview_page("personalize-more");
        advance(650);
        save(dir, "r3_personalize_more.raw");
        return 0;
    }

    if (strcmp(only, "desktop-widgets") == 0) {
        write_fake_playing_state();
        shelf_preview_add_r23_widgets();
        shelf_preview_show_page(1);
        advance(600);
        save(dir, "r23_widgets_p1.raw");
        shelf_preview_show_page(2);
        advance(400);
        save(dir, "r23_widgets_p2.raw");
        shelf_preview_show_page(3);
        advance(400);
        save(dir, "r23_widgets_p3.raw");

        shelf_preview_edit_mode(true);
        advance(300);
        shelf_preview_show_page(-1);
        advance(300);
        save(dir, "r23_edit_ghost_left.raw");

        shelf_preview_show_page(4);
        advance(300);
        save(dir, "r23_edit_empty_del.raw");

        shelf_preview_widget_picker(true);
        advance(400);
        save(dir, "r23_widget_picker.raw");
        return 0;
    }

    if (strcmp(only, "home-widgets-page") == 0) {
        shelf_preview_add_demo_widgets();
        shelf_preview_show_page(1);
        advance(400);
        save(dir, "home_widgets_p1.raw");
        shelf_preview_show_page(2);
        advance(400);
        save(dir, "home_widgets_p2.raw");
        return 0;
    }

    if (strcmp(only, "vol-hud-mid") == 0) {
        shelf_preview_show_page(0);
        advance(200);
        shelf_vol_hud_preview(3, 68);
        advance(200);
        save(dir, "vol_hud_mid.raw");
        return 0;
    }

    if (strcmp(only, "home-m3-tonal") == 0 || strcmp(only, "home-m3-vibrant") == 0) {
        bool vibrant = strcmp(only, "home-m3-vibrant") == 0;
        shelf_ui_set_icon_pack(vibrant ? "m3_vibrant" : "m3_tonal");
        shelf_ui_refresh_icons();
        shelf_preview_show_page(0);
        advance(300);
        save(dir, vibrant ? "home_m3_vibrant.raw" : "home_m3_tonal.raw");
        return 0;
    }

    if (strcmp(only, "settings-icon-packs") == 0) {
        shelf_preview_show_page(0);
        advance(200);
        shelf_preview_open_app("settings");
        advance(800);
        click_label("图标包");
        advance(600);
        save(dir, "settings_icon_packs.raw");
        return 0;
    }

    if (strcmp(only, "settings-wifi-busy") == 0 || strcmp(only, "settings-bt-busy") == 0) {
        if (strcmp(only, "settings-wifi-busy") == 0) {
            shelf_wifi_state_t ws;
            memset(&ws, 0, sizeof(ws));
            ws.enabled = true;
            ws.busy = true;
            snprintf(ws.message, sizeof(ws.message), "正在启用 WLAN…");
            shelf_wifi_preview_set(&ws);
            shelf_preview_show_page(0);
            advance(200);
            shelf_preview_open_app("settings");
            advance(800);
            click_label("WLAN");
            advance(500);
            save(dir, "settings_wifi_busy.raw");
        } else {
            shelf_bt_state_t bs;
            memset(&bs, 0, sizeof(bs));
            bs.enabled = true;
            bs.adapter_present = true;
            bs.busy = true;
            snprintf(bs.message, sizeof(bs.message), "正在开启蓝牙…");
            shelf_bt_preview_set(&bs);
            shelf_preview_show_page(0);
            advance(200);
            shelf_preview_open_app("settings");
            advance(800);
            click_label("蓝牙");
            advance(500);
            save(dir, "settings_bt_busy.raw");
        }
        return 0;
    }

    if (strcmp(only, "drawer-m3") == 0 || strcmp(only, "drawer-m3-reorder") == 0) {
        shelf_preview_show_page(0);
        advance(200);
        shelf_drawer_open();
        advance(400);
        if (strcmp(only, "drawer-m3-reorder") == 0) {
            shelf_drawer_preview_reorder(0);
            advance(200);
            save(dir, "drawer_m3_reorder.raw");
        } else {
            save(dir, "drawer_m3.raw");
        }
        return 0;
    }

    if (strcmp(only, "vol-hud-wide") == 0 || strcmp(only, "vol-hud-thin") == 0) {
        shelf_preview_show_page(0);
        advance(200);
        bool thin = strcmp(only, "vol-hud-thin") == 0;
        shelf_vol_hud_preview(thin ? 2 : 1, thin ? 42 : 68);
        advance(200);
        save(dir, thin ? "vol_hud_thin.raw" : "vol_hud_wide.raw");
        return 0;
    }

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
        write_fake_playing_state();
        shelf_preview_show_page(0);
        advance(200);
        for (int iter = 0; iter < 3; iter++) {
            shelf_preview_open_app("music");
            advance(1000);
            shelf_music_ui_preview_wps();
            advance(500);
            click_at(240, 300);
            if (iter == 0) {
                /* Mid-animation close while lyrics open is in flight */
                advance(80);
                shelf_ui_app_gesture(LV_DIR_TOP);
                advance(700);
            } else if (iter == 1) {
                /* Dismiss WPS back to Music home, then real swipe-up to desktop */
                advance(400);
                click_at(240, 300);
                advance(400);
                click_at(32, 72);
                advance(400);
                fake_swipe_up(240, 720, 560);
                advance(700);
            } else {
                /* Tap again to close lyrics, then mid-animation swipe-up */
                advance(400);
                click_at(240, 300);
                advance(80);
                shelf_ui_app_gesture(LV_DIR_TOP);
                advance(700);
            }
        }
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

    if (strcmp(only, "settings-volume") == 0 ||
        strcmp(only, "settings-volume-scrolled") == 0 ||
        strcmp(only, "settings-gain") == 0 ||
        strcmp(only, "settings-gain-ultra") == 0 ||
        strcmp(only, "settings-display") == 0 ||
        strcmp(only, "settings-display-scrolled") == 0 ||
        strcmp(only, "settings-display-smooth") == 0) {
        bool display = strncmp(only, "settings-display", 16) == 0;
        shelf_preview_show_page(0);
        advance(200);
        shelf_preview_open_app("settings");
        advance(800);
        if (display) {
            click_label("显示和亮度");
        } else {
            open_settings_item("声音", "音频输出");
            click_label("系统音量");
            advance(600);
            if (strncmp(only, "settings-gain", 13) == 0) {
                click_label("增益模式");
                advance(600);
                if (strcmp(only, "settings-gain-ultra") == 0) click_label("超低");
            }
        }
        advance(800);
        if (strcmp(only, "settings-volume-scrolled") == 0)
            shelf_settings_preview_scroll(520);
        else if (strcmp(only, "settings-display-scrolled") == 0)
            shelf_settings_preview_scroll(420);
        else if (strcmp(only, "settings-display-smooth") == 0) {
            click_label("平滑熄屏");
            advance(500);
            shelf_settings_preview_scroll(420);
        }
        advance(500);
        save(dir, strcmp(only, "settings-volume") == 0 ? "settings_volume.raw" :
                   strcmp(only, "settings-volume-scrolled") == 0 ? "settings_volume_scrolled.raw" :
                   strcmp(only, "settings-gain") == 0 ? "settings_gain.raw" :
                   strcmp(only, "settings-gain-ultra") == 0 ? "settings_gain_ultra.raw" :
                   strcmp(only, "settings-display") == 0 ? "settings_display.raw" :
                   strcmp(only, "settings-display-scrolled") == 0 ? "settings_display_scrolled.raw" :
                                                                    "settings_display_smooth.raw");
        return 0;
    }

    if (strcmp(only, "settings-multiboot-progress") == 0) {
        shelf_preview_show_page(0);
        advance(200);
        shelf_preview_open_app("settings");
        advance(800);
        shelf_settings_preview_multiboot_progress(1, "1.6.6 Mutiboot", 11300000, 41848832, "download");
        advance(700);
        save(dir, "settings_multiboot_progress.raw");
        return 0;
    }

    if (strcmp(only, "settings-multiboot") == 0 ||
        strcmp(only, "settings-multiboot-compas") == 0 ||
        strcmp(only, "settings-multiboot-compas-check") == 0 ||
        strcmp(only, "settings-multiboot-compas-avail-check") == 0 ||
        strcmp(only, "settings-multiboot-compas-download") == 0 ||
        strcmp(only, "settings-multiboot-rockbox-avail-check") == 0) {
        shelf_preview_show_page(0);
        advance(200);
        shelf_preview_open_app("settings");
        advance(800);
        const char * outname = "settings_multiboot.raw";
        if (strcmp(only, "settings-multiboot") == 0) {
            shelf_settings_preview_page("multiboot");
            advance(700);
            outname = "settings_multiboot.raw";
        } else if (strcmp(only, "settings-multiboot-compas") == 0) {
            shelf_settings_preview_page("multiboot-detail-compas");
            advance(700);
            outname = "settings_multiboot_compas.raw";
        } else if (strcmp(only, "settings-multiboot-compas-check") == 0) {
            shelf_settings_preview_page("multiboot-detail-compas");
            advance(600);
            click_label("检查更新");
            for (int i = 0; i < 40; i++) { usleep(100000); advance(50); }
            outname = "settings_multiboot_compas_check.raw";
        } else if (strcmp(only, "settings-multiboot-compas-avail-check") == 0) {
            shelf_settings_preview_page("multiboot-detail-compas");
            advance(600);
            click_label("安装");
            for (int i = 0; i < 40; i++) { usleep(100000); advance(50); }
            outname = "settings_multiboot_compas_avail.raw";
        } else if (strcmp(only, "settings-multiboot-compas-download") == 0) {
            shelf_settings_preview_page("multiboot-detail-compas");
            advance(600);
            click_label("检查更新");
            for (int i = 0; i < 25; i++) { usleep(100000); advance(50); }
            click_label("1.6.6 Mutiboot可用");
            for (int i = 0; i < 40; i++) { usleep(100000); advance(50); }
            save(dir, "settings_multiboot_compas_download.raw");
            for (int i = 0; i < 80; i++) { usleep(100000); advance(50); }
            save(dir, "settings_multiboot_compas_done.raw");
            return 0;
        } else {
            shelf_settings_preview_page("multiboot-detail-rockbox");
            advance(600);
            click_label("安装");
            for (int i = 0; i < 40; i++) { usleep(100000); advance(50); }
            outname = "settings_multiboot_rockbox_avail.raw";
        }
        save(dir, outname);
        return 0;
    }

    if (strcmp(only, "settings-license") == 0) {
        shelf_preview_show_page(0);
        advance(200);
        shelf_preview_open_app("settings");
        advance(800);
        shelf_settings_preview_page("about");
        advance(650);
        save(dir, "settings_about.raw");
        shelf_settings_preview_page("license");
        advance(650);
        save(dir, "settings_license.raw");
        shelf_settings_preview_page("license-compas");
        advance(650);
        save(dir, "settings_license_compas.raw");
        shelf_settings_preview_page("license-cpymo");
        advance(650);
        save(dir, "settings_license_cpymo.raw");
        shelf_settings_preview_page("license-sponsor-cpymo");
        advance(650);
        save(dir, "settings_license_sponsor_cpymo.raw");
        shelf_settings_preview_page("license-sponsor-sonix");
        advance(650);
        save(dir, "settings_license_sponsor_sonix.raw");
        shelf_settings_preview_page("license-readme-cpymo");
        advance(100);
        save(dir, "settings_license_readme_cpymo.raw");
        shelf_settings_preview_page("license-text-cpymo");
        advance(100);
        save(dir, "settings_license_text_cpymo.raw");
        return 0;
    }

    if (strcmp(only, "settings-system-menu") == 0) {
        shelf_preview_show_page(0);
        advance(200);
        shelf_preview_open_app("settings");
        advance(800);
        shelf_settings_preview_page("system");
        advance(800);
        save(dir, "settings_system_menu.raw");
        return 0;
    }

    if (strcmp(only, "settings-uninstall") == 0 ||
        strcmp(only, "settings-uninstall-prepare") == 0 ||
        strcmp(only, "settings-uninstall-denied") == 0 ||
        strcmp(only, "settings-uninstall-progress") == 0) {
        shelf_preview_show_page(0);
        advance(200);
        shelf_preview_open_app("settings");
        advance(800);
        if (strcmp(only, "settings-uninstall") == 0) {
            shelf_settings_preview_page("uninstall");
        } else if (strcmp(only, "settings-uninstall-prepare") == 0) {
            shelf_settings_preview_page("uninstall-prepare-hiby");
        } else if (strcmp(only, "settings-uninstall-denied") == 0) {
            shelf_settings_preview_page("uninstall-denied");
        } else {
            shelf_settings_preview_page("uninstall-progress");
        }
        advance(800);
        if (strcmp(only, "settings-uninstall-prepare") == 0) {
            for (int i = 0; i < 40; i++) {
                usleep(100000);
                advance(50);
            }
        }
        save(dir, strcmp(only, "settings-uninstall") == 0 ? "settings_uninstall.raw" :
                   strcmp(only, "settings-uninstall-prepare") == 0 ? "settings_uninstall_prepare.raw" :
                   strcmp(only, "settings-uninstall-denied") == 0 ? "settings_uninstall_denied.raw" :
                                                                   "settings_uninstall_progress.raw");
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

    if (strcmp(only, "settings-developer") == 0 ||
        strcmp(only, "settings-developer-scrolled") == 0) {
        shelf_preview_show_page(0);
        advance(200);
        shelf_preview_open_app("settings");
        advance(800);
        click_label("开发者选项");
        advance(800);
        if (strcmp(only, "settings-developer-scrolled") == 0) {
            shelf_settings_preview_scroll(260);
            advance(400);
            save(dir, "settings_developer_scrolled.raw");
        } else {
            save(dir, "settings_developer.raw");
        }
        return 0;
    }

    if (strcmp(only, "settings-storage") == 0 || strcmp(only, "settings-storage-on") == 0) {
        bool on = strcmp(only, "settings-storage-on") == 0;
        shelf_preview_show_page(0);
        advance(200);
        shelf_preview_open_app("settings");
        advance(800);
        click_label("开发者选项");
        advance(800);
        click_label("大容量存储");
        advance(800);
        shelf_mass_storage_preview_set(on, on, false, on ? "已开启，可在电脑上访问存储卡" : "未开启");
        advance(100);
        shelf_settings_preview_page("storage");
        advance(650);
        save(dir, on ? "settings_storage_on.raw" : "settings_storage.raw");
        return 0;
    }

    if (strcmp(only, "settings-mtp") == 0 || strcmp(only, "settings-mtp-on") == 0) {
        bool on = strcmp(only, "settings-mtp-on") == 0;
        shelf_preview_show_page(0);
        advance(200);
        shelf_preview_open_app("settings");
        advance(800);
        click_label("USB 声卡 / 文件传输");
        advance(800);
        shelf_mtp_preview_set(on, on, false, on ? "已开启：USB 声卡 + 文件传输" : "未开启");
        advance(100);
        shelf_settings_preview_page("mtp");
        advance(650);
        save(dir, on ? "settings_mtp_on.raw" : "settings_mtp.raw");
        return 0;
    }

    if (strcmp(only, "settings-adb") == 0 || strcmp(only, "settings-adb-on") == 0) {
        bool on = strcmp(only, "settings-adb-on") == 0;
        shelf_preview_show_page(0);
        advance(200);
        shelf_preview_open_app("settings");
        advance(800);
        shelf_adb_preview_set(on, on, false, on ? "已开启，可通过 USB 使用 adb" : "未开启");
        shelf_settings_preview_page("dev-adb");
        advance(800);
        save(dir, on ? "settings_adb_on.raw" : "settings_adb.raw");
        return 0;
    }

    if (strcmp(only, "settings-music-ui") == 0 ||
        strcmp(only, "settings-music-ui-qq") == 0 ||
        strcmp(only, "settings-music-ui-scrolled") == 0) {
        shelf_preview_show_page(0);
        advance(200);
        shelf_preview_open_app("settings");
        advance(800);
        click_label("音乐界面");
        advance(800);
        if (strcmp(only, "settings-music-ui-qq") == 0) {
            lv_obj_t * row = find_label(lv_screen_active(), "QQ 音乐风格");
            if (row)
                lv_obj_send_event(lv_obj_get_parent(row), LV_EVENT_SHORT_CLICKED, NULL);
            advance(400);
            save(dir, "settings_music_ui_qq.raw");
        } else if (strcmp(only, "settings-music-ui-scrolled") == 0) {
            shelf_settings_preview_scroll(260);
            advance(400);
            save(dir, "settings_music_ui_scrolled.raw");
        } else {
            save(dir, "settings_music_ui.raw");
        }
        return 0;
    }

    if (strcmp(only, "app-gallery-exit") == 0) {
        shelf_preview_show_page(0);
        advance(200);
        for (int iter = 0; iter < 3; iter++) {
            shelf_preview_open_app("photos");
            advance(500);
            shelf_ui_app_gesture(LV_DIR_TOP);
            advance(600);
        }
        save(dir, "app_gallery_exit.raw");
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

    if (strcmp(only, "wps-anim-frames") == 0) {
        write_fake_playing_state();
        shelf_preview_show_page(0);
        advance(200);
        shelf_preview_open_app("music");
        advance(900);
        shelf_music_ui_preview_wps();
        advance(500);
        save(dir, "open_000.raw");
        click_at(240, 300);
        advance(16);
        save(dir, "open_016.raw");
        advance(112);
        save(dir, "open_128.raw");
        advance(256);
        save(dir, "open_384.raw");
        click_at(64, 96);
        advance(16);
        save(dir, "close_016.raw");
        advance(112);
        save(dir, "close_128.raw");
        advance(256);
        save(dir, "close_384.raw");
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
        click_label(strcmp(only, "settings-wifi") == 0 ? "WLAN" :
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
        strcmp(only, "settings-search") == 0 || strcmp(only, "settings-database") == 0) {
        shelf_preview_show_page(0);
        advance(200);
        shelf_preview_open_app("settings");
        advance(800);
        if (strcmp(only, "settings-wps") == 0) {
            click_label("播放界面");
            advance(600);
            save(dir, "settings_wps.raw");
        } else if (strcmp(only, "settings-keys") == 0) {
            click_label("按键设置");
            advance(600);
            save(dir, "settings_keys.raw");
        } else if (strcmp(only, "settings-database") == 0) {
            click_label("数据库");
            advance(600);
            save(dir, "settings_database.raw");
        } else {
            lv_obj_t * ta = find_textarea(lv_screen_active());
            if (ta) lv_textarea_set_text(ta, "按键");
            advance(400);
            save(dir, "settings_search.raw");
        }
        return 0;
    }

    if (strcmp(only, "gallery-rapid-swipe") == 0) {
        shelf_preview_show_page(0);
        advance(200);
        shelf_preview_open_app("photos");
        advance(1000);
        char p[8][64];
        const char * paths[8];
        for (int i = 0; i < 8; i++) {
            snprintf(p[i], sizeof(p[i]), "/tmp/gswipe/img_%d.png", i + 1);
            paths[i] = p[i];
        }
        shelf_gallery_open_viewer(paths, 8, 0);
        advance(300);
        if (!g_fake_ptr) {
            g_fake_ptr = lv_indev_create();
            lv_indev_set_type(g_fake_ptr, LV_INDEV_TYPE_POINTER);
            lv_indev_set_read_cb(g_fake_ptr, fake_ptr_read);
            lv_indev_set_display(g_fake_ptr, lv_display_get_default());
        }
        /* 6 rapid consecutive left swipes back-to-back without waiting for full decode/settle */
        for (int rep = 0; rep < 6; rep++) {
            g_fake_ptr_x = 380;
            g_fake_ptr_y = 400;
            g_fake_ptr_auto_dx = 0;
            g_fake_ptr_auto_dy = 0;
            g_fake_ptr_down = true;
            advance(16);
            g_fake_ptr_x = 240;
            advance(16);
            g_fake_ptr_x = 120;
            advance(16);
            g_fake_ptr_down = false;
            advance(48);
            if (rep == 2) save(dir, "gswipe_mid.raw");
        }
        advance(900);
        save(dir, "gswipe_end.raw");
        click_at(40, 56);
        advance(400);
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
            /* Rapid multi-flick: left -> left -> right (interrupting settle) */
            for (int rep = 0; rep < 3; rep++) {
                int x0 = (rep == 2) ? 100 : 400;
                int x1 = (rep == 2) ? 380 : 120;
                g_fake_ptr_x = x0;
                g_fake_ptr_y = 400;
                g_fake_ptr_auto_dx = 0;
                g_fake_ptr_auto_dy = 0;
                g_fake_ptr_down = true;
                advance(32);
                g_fake_ptr_x = x1;
                advance(32);
                g_fake_ptr_down = false;
                advance(rep < 2 ? 80 : 500);
            }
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

    if (strcmp(only, "settings-wifi-off") == 0 || strcmp(only, "settings-bt-off") == 0) {
        if (strcmp(only, "settings-wifi-off") == 0) {
            shelf_wifi_state_t ws;
            memset(&ws, 0, sizeof(ws));
            ws.enabled = false;
            shelf_wifi_preview_set(&ws);
        } else {
            shelf_bt_state_t bs;
            memset(&bs, 0, sizeof(bs));
            bs.enabled = false;
            shelf_bt_preview_set(&bs);
        }
        shelf_preview_show_page(0);
        advance(200);
        shelf_preview_open_app("settings");
        advance(800);
        click_label(strcmp(only, "settings-wifi-off") == 0 ? "WLAN" : "蓝牙");
        advance(600);
        save(dir, strcmp(only, "settings-wifi-off") == 0 ? "settings_wifi_off.raw" : "settings_bt_off.raw");
        return 0;
    }

    if (strcmp(only, "settings-lock") == 0) {
        shelf_preview_show_page(0);
        advance(200);
        shelf_preview_open_app("settings");
        advance(800);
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

    if (strcmp(only, "round10-all") == 0) {
        extern void shelf_settings_preview_page(const char * name);
        shelf_bt_state_t bs;
        memset(&bs, 0, sizeof(bs));
        bs.enabled = true;
        bs.adapter_present = true;
        bs.dac_mode = true;
        bs.dac_receiving = true;
        bs.dac_phone_control = true;
        bs.connected = true;
        snprintf(bs.conn_name, sizeof(bs.conn_name), "OPPO A5");
        snprintf(bs.dac_status, sizeof(bs.dac_status), "playing");
        snprintf(bs.dac_title, sizeof(bs.dac_title), "夜曲");
        snprintf(bs.dac_artist, sizeof(bs.dac_artist), "周杰伦");
        snprintf(bs.dac_album, sizeof(bs.dac_album), "十一月的萧邦");
        bs.dac_duration_ms = 225000;
        bs.dac_position_ms = 64000;
        shelf_bt_preview_set(&bs);

        shelf_preview_show_page(0);
        advance(200);
        shelf_preview_open_app("settings");
        advance(500);

        /* 1 & 2. Gboard English + Chinese */
        lv_obj_t * ta = find_textarea(lv_screen_active());
        if (ta) {
            shelf_ime_show(ta);
            shelf_ime_preview_set_cn(false);
            advance(250);
            save(dir, "r10_gboard_en.raw");
            shelf_ime_preview_set_cn(true);
            advance(200);
            save(dir, "r10_gboard_zh.raw");
            shelf_ime_hide();
            advance(150);
        }

        /* 3..7. Settings pages */
        static const char * const pages[][2] = {
            { "bt-dac",      "r10_bt_dac_on.raw" },
            { "bt-settings", "r10_bt_settings.raw" },
            { "bt-codec",    "r10_bt_codec.raw" },
            { "personalize", "r10_personalize.raw" },
            { "lock",        "r10_lock_settings.raw" },
        };
        for (size_t i = 0; i < sizeof(pages) / sizeof(pages[0]); i++) {
            shelf_settings_preview_page(pages[i][0]);
            advance(450);
            save(dir, pages[i][1]);
        }

        /* 8 & 9. Live Lockscreen (Center Bold + Cover card; Bottom-Left + Blur Cover card) */
        shelf_lockscreen_clock_style_set(SHELF_LS_CLOCK_CENTER_BOLD);
        shelf_lockscreen_music_enabled_set(true);
        shelf_lockscreen_music_style_set(SHELF_LS_MUSIC_COVER);
        shelf_lockscreen_lock_now();
        advance(300);
        save(dir, "r10_lockscreen_cover.raw");

        shelf_lockscreen_clock_style_set(SHELF_LS_CLOCK_BOTTOM_LEFT);
        shelf_lockscreen_music_style_set(SHELF_LS_MUSIC_BLUR_COVER);
        advance(250);
        save(dir, "r10_lockscreen_bl.raw");
        return 0;
    }

    if (strcmp(only, "bt-dac-wps") == 0) {
        extern void shelf_settings_preview_page(const char * name);
        shelf_bt_state_t bs;
        memset(&bs, 0, sizeof(bs));
        bs.enabled = true;
        bs.adapter_present = true;
        bs.dac_mode = true;
        bs.dac_receiving = true;
        bs.dac_phone_control = true;
        bs.connected = true;
        snprintf(bs.conn_name, sizeof(bs.conn_name), "OPPO A5");
        snprintf(bs.dac_status, sizeof(bs.dac_status), "playing");
        snprintf(bs.dac_title, sizeof(bs.dac_title), "夜曲");
        snprintf(bs.dac_artist, sizeof(bs.dac_artist), "周杰伦");
        snprintf(bs.dac_album, sizeof(bs.dac_album), "十一月的萧邦");
        snprintf(bs.dac_lyric, sizeof(bs.dac_lyric), "一群嗜血的蚂蚁 被腐肉所吸引");
        bs.dac_duration_ms = 225000;
        bs.dac_position_ms = 52000;
        shelf_bt_preview_set(&bs);

        /* 1. Music Home with BT DAC active */
        shelf_preview_show_page(0);
        advance(200);
        shelf_preview_open_app("music");
        advance(600);
        save(dir, "bt_music_home.raw");

        /* 2. Open WPS -> must show BT DAC track, NOT 未播放 */
        click_at(240, 290);
        advance(500);
        save(dir, "bt_music_wps.raw");

        /* 3. Push a second lyric line and open lyrics view */
        snprintf(bs.dac_lyric, sizeof(bs.dac_lyric), "我面无表情 看孤独的风景");
        bs.dac_position_ms = 57000;
        shelf_bt_preview_set(&bs);
        advance(250);
        click_at(240, 260);
        advance(450);
        save(dir, "bt_music_wps_lrc.raw");

        /* 4. BT DAC Settings page with busy spinner active */
        bs.busy = true;
        shelf_bt_preview_set(&bs);
        shelf_preview_open_app("settings");
        advance(400);
        shelf_settings_preview_page("bt-dac");
        advance(400);
        save(dir, "bt_dac_busy.raw");
        return 0;
    }

    if (strcmp(only, "round9-all") == 0) {
        extern void shelf_settings_preview_page(const char * name);
        extern void shelf_preview_edit_mode(bool on);

        /* 1. Home Edit Mode with blurred backdrop */
        shelf_preview_show_page(0);
        advance(250);
        shelf_preview_edit_mode(true);
        advance(300);
        save(dir, "r9_home_edit.raw");
        shelf_preview_edit_mode(false);
        advance(200);

        /* Set up rich mock BT & WiFi states */
        shelf_bt_state_t bs;
        memset(&bs, 0, sizeof(bs));
        bs.enabled = true;
        bs.adapter_present = true;
        bs.dac_mode = true;
        bs.connected = true;
        snprintf(bs.conn_name, sizeof(bs.conn_name), "OPPO A5");
        bs.dev_count = 4;
        snprintf(bs.devs[0].mac, sizeof(bs.devs[0].mac), "11:22:33:44:55:01");
        snprintf(bs.devs[0].name, sizeof(bs.devs[0].name), "OPPO A5");
        bs.devs[0].paired = true; bs.devs[0].connected = true;
        snprintf(bs.devs[1].mac, sizeof(bs.devs[1].mac), "11:22:33:44:55:02");
        snprintf(bs.devs[1].name, sizeof(bs.devs[1].name), "杂牌耳机");
        bs.devs[1].paired = true;
        snprintf(bs.devs[2].mac, sizeof(bs.devs[2].mac), "11:22:33:44:55:03");
        snprintf(bs.devs[2].name, sizeof(bs.devs[2].name), "HUAWEI Freeclip");
        bs.devs[2].paired = true;
        snprintf(bs.devs[3].mac, sizeof(bs.devs[3].mac), "11:22:33:44:55:04");
        snprintf(bs.devs[3].name, sizeof(bs.devs[3].name), "Mijia Washer");
        shelf_bt_preview_set(&bs);

        shelf_wifi_state_t ws;
        memset(&ws, 0, sizeof(ws));
        ws.enabled = true;
        ws.associated = true;
        snprintf(ws.ssid, sizeof(ws.ssid), "Home-5G");
        snprintf(ws.ip, sizeof(ws.ip), "192.168.1.42");
        ws.signal = 4;
        ws.ap_count = 3;
        snprintf(ws.aps[0].ssid, sizeof(ws.aps[0].ssid), "Home-5G");
        ws.aps[0].signal = 4; ws.aps[0].secured = true; ws.aps[0].saved = true; ws.aps[0].saved_id = 0;
        snprintf(ws.aps[1].ssid, sizeof(ws.aps[1].ssid), "Studio-WiFi");
        ws.aps[1].signal = 3; ws.aps[1].secured = true; ws.aps[1].saved = true; ws.aps[1].saved_id = 1;
        snprintf(ws.aps[2].ssid, sizeof(ws.aps[2].ssid), "Guest-Net");
        ws.aps[2].signal = 2; ws.aps[2].secured = false;
        shelf_wifi_preview_set(&ws);

        /* 2. Settings Root + M3 IME */
        shelf_preview_open_app("settings");
        advance(600);
        save(dir, "r9_settings_root.raw");

        lv_obj_t * ta = find_textarea(lv_screen_active());
        if (ta) {
            shelf_ime_show(ta);
            advance(300);
            save(dir, "r9_ime.raw");
            shelf_ime_hide();
            advance(150);
        }

        /* 3. Personalize, Dev Cover, FX Crossfeed, BT, BT DAC, BT Settings, BT Codec, WiFi */
        static const char * const pages[][2] = {
            { "personalize", "r9_personalize.raw" },
            { "dev-cover",   "r9_dev_cover.raw" },
            { "fx-cf",       "r9_fx_cf.raw" },
            { "bt",          "r9_bt.raw" },
            { "bt-dac",      "r9_bt_dac.raw" },
            { "bt-settings", "r9_bt_settings.raw" },
            { "bt-codec",    "r9_bt_codec.raw" },
            { "wifi",        "r9_wifi.raw" },
        };
        for (size_t i = 0; i < sizeof(pages) / sizeof(pages[0]); i++) {
            shelf_settings_preview_page(pages[i][0]);
            advance(500);
            save(dir, pages[i][1]);
        }
        return 0;
    }

    if (strcmp(only, "round16-verify") == 0) {
        extern void shelf_settings_preview_page(const char * name);
        extern void shelf_settings_preview_scroll(int y);

        /* 1. Settings -> WPS sectioned gallery ("内置主题" + "Compás 主题" + footnote) */
        shelf_wps_xml_select("");
        shelf_preview_show_page(0);
        advance(200);
        shelf_preview_open_app("settings");
        advance(500);
        shelf_settings_preview_page("wps");
        advance(450);
        shelf_settings_preview_scroll(240);
        advance(150);
        save(dir, "r16_wps_sections.raw");
        shelf_settings_preview_scroll(1150);
        advance(150);
        save(dir, "r16_wps_footnote.raw");

        /* 2. Settings -> 数据持久化 -> 音乐 -> 蓝牙 DAC 歌词缓存 */
        shelf_settings_preview_page("persist");
        advance(400);
        save(dir, "r16_persist_root.raw");
        shelf_settings_preview_page("persist-item");
        advance(400);
        save(dir, "r16_persist_item.raw");

        /* 3. Built-in WPS BT DAC coverless -> Blue Aurora, NO cover box */
        shelf_bt_state_t bs;
        memset(&bs, 0, sizeof(bs));
        bs.enabled = true;
        bs.adapter_present = true;
        bs.dac_mode = true;
        bs.dac_receiving = true;
        bs.connected = true;
        bs.dac_phone_control = true;
        snprintf(bs.conn_name, sizeof(bs.conn_name), "OPPO A5");
        snprintf(bs.dac_status, sizeof(bs.dac_status), "playing");
        snprintf(bs.dac_title, sizeof(bs.dac_title), "アスノヨゾラ哨戒班");
        snprintf(bs.dac_artist, sizeof(bs.dac_artist), "Orangestar");
        snprintf(bs.dac_album, sizeof(bs.dac_album), "未完成エイトビーツ");
        bs.dac_duration_ms = 178000;
        bs.dac_position_ms = 2000; /* Intro (before [00:12.00] cached line 0!) */
        shelf_bt_preview_set(&bs);

        shelf_preview_open_app("music");
        advance(750);
        shelf_music_ui_preview_wps();
        advance(450);
        save(dir, "r16_bt_nocover_aurora.raw");

        /* 4. Intro check on cached BT lyrics (pos=2000ms < 12000ms -> NO line highlighted!) */
        shelf_music_ui_preview_wps_lyrics();
        advance(500);
        save(dir, "r16_bt_intro_dim.raw");

        /* 5. Built-in WPS local coverless track -> Green Aurora, NO cover box */
        bs.dac_mode = false;
        bs.dac_receiving = false;
        bs.dac_phone_control = false;
        bs.dac_title[0] = '\0';
        shelf_bt_preview_set(&bs);
        advance(300);
        /* Also directly preview Green Aurora rendered into 480x800 via helper */
        {
            uint16_t * gbuf = (uint16_t *) malloc(480u * 800u * 2u);
            if (gbuf && shelf_wps_make_green_aurora_backdrop(gbuf)) {
                char p[256];
                snprintf(p, sizeof(p), "%s/r16_green_aurora.raw", dir);
                FILE * f = fopen(p, "wb");
                if (f) { fwrite(gbuf, 2, 480u * 800u, f); fclose(f); }
                fprintf(stderr, "wrote %s\n", p);
            }
            free(gbuf);
        }
        return 0;
    }

    if (strcmp(only, "round15-verify") == 0) {
        /* 1. Built-in WPS fullscreen lyrics with native A8 bitmap_mask_src FadeEdge
         *    over 16-bit Bayer-dithered Gaussian-blurred album art */
        shelf_wps_xml_select("");
        shelf_ui_set_cover_placeholder(SHELF_COVER_PLACEHOLDER_GRAY_MINIMAL);
        shelf_preview_show_page(0);
        advance(200);
        shelf_preview_open_app("music");
        advance(800);
        shelf_music_ui_preview_wps();
        advance(450);
        shelf_music_ui_preview_wps_lyrics();
        advance(650);
        save(dir, "r15_builtin_fade_blur.raw");

        /* 2. BT DAC Cover View: Gaussian-blurred Aurora backdrop + crisp GRAY_MINIMAL cover */
        shelf_bt_state_t bs;
        memset(&bs, 0, sizeof(bs));
        bs.enabled = true;
        bs.adapter_present = true;
        bs.dac_mode = true;
        bs.dac_receiving = true;
        bs.connected = true;
        bs.dac_phone_control = true;
        snprintf(bs.conn_name, sizeof(bs.conn_name), "OPPO A5");
        snprintf(bs.dac_status, sizeof(bs.dac_status), "playing");
        snprintf(bs.dac_title, sizeof(bs.dac_title), "アスノヨゾラ哨戒班");
        snprintf(bs.dac_artist, sizeof(bs.dac_artist), "Orangestar");
        snprintf(bs.dac_album, sizeof(bs.dac_album), "未完成エイトビーツ");
        bs.dac_duration_ms = 178000;
        bs.dac_position_ms = 12000;
        snprintf(bs.dac_lyric, sizeof(bs.dac_lyric), "気分次第です僕は 随心所欲的我");
        shelf_bt_preview_set(&bs);
        advance(400);
        shelf_music_ui_preview_wps();
        advance(450);
        save(dir, "r15_bt_aurora_cover.raw");

        /* 3. Stream 5 BT lines over Aurora backdrop + verify A8 FadeEdge */
        static const char * const bt_lines[5] = {
            "気分次第です僕は 随心所欲的我",
            "敵を選んで戦う少年 选择敌人而战的少年",
            "叶えたい未来も無くて 也没有想要实现的未来",
            "夢に描かれるのを待ってた 只是等待着被描绘在梦中",
            "君と僕もさ、また明日へ 你与我啊，再次走向明天",
        };
        shelf_music_ui_preview_wps_lyrics();
        advance(450);
        for (int i = 0; i < 5; i++) {
            snprintf(bs.dac_lyric, sizeof(bs.dac_lyric), "%s", bt_lines[i]);
            bs.dac_position_ms = (uint32_t) (12000 + i * 6000);
            shelf_bt_preview_set(&bs);
            advance(350);
        }
        advance(400);
        save(dir, "r15_bt_aurora_lyrics.raw");

        /* 4. Return to Home (destroys Music app), switch to another track & BACK
         *    to verify BOTH in-RAM persistence and on-disk per-song .lrc cache reload! */
        shelf_preview_show_page(0);
        advance(300);
        snprintf(bs.dac_title, sizeof(bs.dac_title), "Other Song");
        snprintf(bs.dac_lyric, sizeof(bs.dac_lyric), "");
        bs.dac_position_ms = 2000;
        shelf_bt_preview_set(&bs);
        advance(500);
        /* Play original song again with empty live lyric -> must instantly load all 5 cached lines! */
        snprintf(bs.dac_title, sizeof(bs.dac_title), "アスノヨゾラ哨戒班");
        snprintf(bs.dac_artist, sizeof(bs.dac_artist), "Orangestar");
        snprintf(bs.dac_lyric, sizeof(bs.dac_lyric), "");
        bs.dac_position_ms = 25000;
        shelf_bt_preview_set(&bs);
        advance(500);
        shelf_preview_open_app("music");
        advance(650);
        shelf_music_ui_preview_wps();
        advance(400);
        shelf_music_ui_preview_wps_lyrics();
        advance(600);
        save(dir, "r15_bt_cache_reloaded.raw");

        /* 5. Compas XML OrbitPlayer under BT DAC with Aurora backdrop */
        for (int i = 0; i < shelf_wps_xml_count(); i++) {
            if (strstr(shelf_wps_xml_layout_title(i), "Orbit")) {
                shelf_wps_xml_select(shelf_wps_xml_layout_path(i));
                break;
            }
        }
        shelf_music_ui_preview_wps();
        advance(500);
        save(dir, "r15_compas_aurora.raw");
        return 0;
    }

    if (strcmp(only, "round14-verify") == 0) {
        extern void shelf_settings_preview_page(const char * name);
        extern void shelf_settings_preview_scroll(int y);

        /* 1. Hybrid JP<->ZH + Config-aware Lyrics Parser Unit Tests */
        const char * jp_bilingual =
            "[00:10.00]闇を照らす 魁星 照遍黑暗的魁星\n"
            "[00:20.00]君と僕もさ、また明日へ 你与我啊，再次走向明天\n"
            "[00:30.00]大丈夫 没关系\n"
            "[00:40.00]夢で終わってしまうのならば 若然一切只能以夢作結\n"
            "[00:50.00]笑わせて 一同嬉闹欢笑\n";
        const char * jp_mono =
            "[00:10.00]空を見上げて 未来\n"
            "[00:20.00]夢を追いかけ 希望の光\n"
            "[00:30.00]君と歩く 青春\n";

        shelf_lyrics_opts_t opts_default = { true, true, true };
        shelf_lyrics_opts_t opts_orig_order = { true, true, false };
        shelf_lyrics_opts_t opts_flat = { false, true, true };
        shelf_lyrics_opts_t opts_no_smart = { true, false, true };

        shelf_lyrics_t tl;
        fprintf(stderr, "=== R14 TEST 1: JP+ZH Bilingual (sys_lang_first=ON) ===\n");
        if (shelf_lyrics_parse_string_opts(jp_bilingual, &opts_default, &tl)) {
            for (int i = 0; i < tl.count; i++) {
                fprintf(stderr, "  L%d sub=%d:", i, tl.lines[i].sub_count);
                for (int s = 0; s < tl.lines[i].sub_count; s++)
                    fprintf(stderr, " {%s}", tl.lines[i].sub[s]);
                fprintf(stderr, "\n");
            }
            shelf_lyrics_free(&tl);
        }
        fprintf(stderr, "=== R14 TEST 2: JP+ZH Bilingual (sys_lang_first=OFF) ===\n");
        if (shelf_lyrics_parse_string_opts(jp_bilingual, &opts_orig_order, &tl)) {
            for (int i = 0; i < tl.count; i++) {
                fprintf(stderr, "  L%d sub=%d:", i, tl.lines[i].sub_count);
                for (int s = 0; s < tl.lines[i].sub_count; s++)
                    fprintf(stderr, " {%s}", tl.lines[i].sub[s]);
                fprintf(stderr, "\n");
            }
            shelf_lyrics_free(&tl);
        }
        fprintf(stderr, "=== R14 TEST 3: Pure Monolingual JP (must NOT split!) ===\n");
        if (shelf_lyrics_parse_string_opts(jp_mono, &opts_default, &tl)) {
            for (int i = 0; i < tl.count; i++) {
                fprintf(stderr, "  L%d sub=%d:", i, tl.lines[i].sub_count);
                for (int s = 0; s < tl.lines[i].sub_count; s++)
                    fprintf(stderr, " {%s}", tl.lines[i].sub[s]);
                fprintf(stderr, "\n");
            }
            shelf_lyrics_free(&tl);
        }
        fprintf(stderr, "=== R14 TEST 4: split_trans=OFF (Flat / 大杂烩) ===\n");
        const char * multi_ts = "[00:15.00]I'm on a sugar crash [00:15.00]我血糖低了\n";
        if (shelf_lyrics_parse_string_opts(multi_ts, &opts_flat, &tl)) {
            fprintf(stderr, "  L0 sub=%d: {%s}\n", tl.lines[0].sub_count, tl.lines[0].sub[0]);
            shelf_lyrics_free(&tl);
        }
        fprintf(stderr, "=== R14 TEST 5: split_trans=ON, smart_split=OFF ===\n");
        if (shelf_lyrics_parse_string_opts(jp_bilingual, &opts_no_smart, &tl)) {
            fprintf(stderr, "  L0 sub=%d: {%s}\n", tl.lines[0].sub_count, tl.lines[0].sub[0]);
            shelf_lyrics_free(&tl);
        }

        /* 2. Settings > Personalize (scrolled down to show new 歌词 card) */
        shelf_ui_set_lyrics_size(2);
        shelf_ui_set_lyrics_split_trans(true);
        shelf_ui_set_lyrics_smart_split(true);
        shelf_ui_set_lyrics_sys_lang_first(true);
        shelf_ui_set_lyrics_sub_smaller(true);
        shelf_preview_show_page(0);
        advance(200);
        shelf_preview_open_app("settings");
        advance(500);
        shelf_settings_preview_page("personalize");
        advance(450);
        shelf_settings_preview_scroll(200);
        advance(200);
        save(dir, "r14_personalize.raw");

        /* 3. Settings > Personalize > 歌词 (top + scrolled bottom) */
        shelf_settings_preview_page("lyrics");
        advance(450);
        save(dir, "r14_lyrics_settings.raw");
        shelf_settings_preview_scroll(320);
        advance(200);
        save(dir, "r14_lyrics_settings_bot.raw");

        /* 4. Built-in WPS Fullscreen Lyrics with Top & Bottom FadeEdge */
        shelf_wps_xml_select("");
        shelf_preview_open_app("music");
        advance(800);
        shelf_music_ui_preview_wps();
        advance(450);
        shelf_music_ui_preview_wps_lyrics();
        advance(650);
        save(dir, "r14_builtin_lyrics_fade.raw");

        /* 5. Built-in WPS BT DAC Default Cover (GRAY_MINIMAL crisp high-res emblem) */
        shelf_ui_set_cover_placeholder(SHELF_COVER_PLACEHOLDER_GRAY_MINIMAL);
        shelf_bt_state_t bs;
        memset(&bs, 0, sizeof(bs));
        bs.enabled = true;
        bs.adapter_present = true;
        bs.dac_mode = true;
        bs.dac_receiving = true;
        bs.connected = true;
        bs.dac_phone_control = true;
        snprintf(bs.conn_name, sizeof(bs.conn_name), "OPPO A5");
        snprintf(bs.dac_status, sizeof(bs.dac_status), "playing");
        snprintf(bs.dac_title, sizeof(bs.dac_title), "アスノヨゾラ哨戒班");
        snprintf(bs.dac_artist, sizeof(bs.dac_artist), "Orangestar / IA");
        snprintf(bs.dac_album, sizeof(bs.dac_album), "未完成エイトビーツ");
        bs.dac_duration_ms = 178000;
        bs.dac_position_ms = 32000;
        snprintf(bs.dac_lyric, sizeof(bs.dac_lyric), "君と僕もさ、また明日へ 你与我啊，再次走向明天");
        shelf_bt_preview_set(&bs);
        advance(400);
        shelf_music_ui_preview_wps();
        advance(450);
        save(dir, "r14_bt_cover_gray.raw");

        /* 6. BT DAC Fullscreen Lyrics incremental streaming (5 lines without jumping) */
        static const char * const bt_lines[5] = {
            "気分次第です僕は 随心所欲的我",
            "敵を選んで戦う少年 选择敌人而战的少年",
            "叶えたい未来も無くて 也没有想要实现的未来",
            "夢に描かれるのを待ってた 只是等待着被描绘在梦中",
            "君と僕もさ、また明日へ 你与我啊，再次走向明天",
        };
        shelf_music_ui_preview_wps_lyrics();
        advance(500);
        for (int i = 0; i < 5; i++) {
            snprintf(bs.dac_lyric, sizeof(bs.dac_lyric), "%s", bt_lines[i]);
            bs.dac_position_ms = (uint32_t) (20000 + i * 5000);
            shelf_bt_preview_set(&bs);
            advance(380);
        }
        advance(450);
        save(dir, "r14_bt_lyrics_stream.raw");
        return 0;
    }

    if (strcmp(only, "round13-verify") == 0) {
        extern void shelf_settings_preview_page(const char * name);
        /* 1. Lyrics parser unit test covering all user-specified cases */
        const char * sample_lrc =
            "[00:15 ] I'm  on  a sugar crash   我血糖低了\n"
            "[00:25 ] I'm  on  a sugar crash，I have got no cash  我血糖低了,我却没有任何钱\n"
            "[00:35-00:45]I'm  on  a sugar crash   [00:35-00:45]我血糖低了  [00:35-00:45]低血糖になっちゃった\n"
            "[00:50.00]Line A English\n"
            "[01:00.00]Line B English\n"
            "[00:50.00]第一句中文翻译\n"
            "[01:00.00]第二句中文翻译\n"
            "[00:50.00]一行目日本語\n"
            "[01:00.00]二行目日本語\n";
        shelf_lyrics_t tl;
        if (shelf_lyrics_parse_string(sample_lrc, &tl)) {
            fprintf(stderr, "R13 LYRICS PARSED %d LINES:\n", tl.count);
            for (int i = 0; i < tl.count; i++) {
                fprintf(stderr, "  [%llu ms] sub=%d:",
                        (unsigned long long) tl.lines[i].time_ms, tl.lines[i].sub_count);
                for (int s = 0; s < tl.lines[i].sub_count; s++)
                    fprintf(stderr, " {%s}", tl.lines[i].sub[s]);
                fprintf(stderr, "\n");
            }
            shelf_lyrics_free(&tl);
        } else {
            fprintf(stderr, "R13 LYRICS PARSE FAILED!\n");
        }

        /* 2. Settings WPS Gallery (Built-in + Compas previews) */
        shelf_wps_xml_select("");
        shelf_preview_show_page(0);
        advance(200);
        shelf_preview_open_app("settings");
        advance(500);
        shelf_settings_preview_page("wps");
        advance(450);
        save(dir, "r13_wps_gallery.raw");

        /* 3. New Built-in WPS Cover View + Fullscreen Lyrics View */
        shelf_preview_open_app("music");
        advance(800);
        shelf_music_ui_preview_wps();
        advance(450);
        save(dir, "r13_builtin_cover.raw");
        shelf_music_ui_preview_wps_lyrics();
        advance(650);
        save(dir, "r13_builtin_lyrics.raw");

        /* 4. Compas XML OrbitPlayer Lyrics View (with new shelf_lyrics_view) */
        for (int i = 0; i < shelf_wps_xml_count(); i++) {
            if (strstr(shelf_wps_xml_layout_title(i), "Orbit")) {
                shelf_wps_xml_select(shelf_wps_xml_layout_path(i));
                break;
            }
        }
        shelf_music_ui_preview_wps();
        advance(500);
        shelf_music_ui_preview_wps_lyrics();
        advance(750);
        save(dir, "r13_compas_lyrics.raw");
        return 0;
    }

    if (strcmp(only, "round12-verify") == 0) {
        extern void shelf_settings_preview_page(const char * name);
        shelf_preview_show_page(0);
        advance(250);
        shelf_preview_edit_mode(true);
        advance(250);
        save(dir, "r12_home_edit.raw");
        shelf_preview_edit_mode(false);
        advance(200);

        shelf_preview_open_app("settings");
        advance(500);
        if (shelf_wps_xml_count() > 0)
            shelf_wps_xml_select(shelf_wps_xml_layout_path(0));
        shelf_settings_preview_page("personalize");
        advance(400);
        save(dir, "r12_personalize.raw");
        shelf_settings_preview_page("wps");
        advance(500);
        save(dir, "r12_wps_gallery.raw");
        return 0;
    }

    if (strcmp(only, "round11-verify") == 0) {
        shelf_preview_show_page(0);
        advance(250);
        shelf_preview_open_app("settings");
        advance(600);
        lv_obj_t * ta = find_textarea(lv_screen_active());
        if (ta) {
            shelf_ime_show(ta);
            advance(300);
            /* Test EN 1# -> abc does NOT clobber EN map into ZH */
            shelf_ime_preview_press_key("1#");
            advance(100);
            shelf_ime_preview_press_key("abc");
            advance(100);
            save(dir, "r11_ime_en.raw");

            /* Switch via real EN/中 key, type ni, backspace, retype i, commit via Space, type hao */
            shelf_ime_preview_press_key("EN/中");
            advance(150);
            shelf_ime_preview_type("ni");
            advance(150);
            shelf_ime_preview_press_key("←");
            advance(100);
            shelf_ime_preview_type("i");
            advance(150);
            shelf_ime_preview_press_key("中文拼音");
            advance(150);
            shelf_ime_preview_type("hao");
            advance(200);
            fprintf(stderr, "R11 IME TA TEXT: [%s]\n", lv_textarea_get_text(ta));
            save(dir, "r11_ime_cn.raw");
            shelf_ime_hide();
            advance(200);
        }
        return 0;
    }

    if (strcmp(only, "round17-verify") == 0) {
        extern void shelf_settings_preview_page(const char * name);
        shelf_wifi_state_t ws;
        memset(&ws, 0, sizeof(ws));
        ws.enabled = true;
        ws.associated = true;
        snprintf(ws.ssid, sizeof(ws.ssid), "Home-5G");
        snprintf(ws.ip, sizeof(ws.ip), "192.168.1.105");
        ws.signal = 4;
        ws.ap_count = 3;
        snprintf(ws.aps[0].ssid, sizeof(ws.aps[0].ssid), "Home-5G");
        ws.aps[0].signal = 4; ws.aps[0].secured = true; ws.aps[0].saved = true;
        snprintf(ws.aps[1].ssid, sizeof(ws.aps[1].ssid), "iPhone_Hotspot");
        ws.aps[1].signal = 3; ws.aps[1].secured = true;
        snprintf(ws.aps[2].ssid, sizeof(ws.aps[2].ssid), "Cafe_Free");
        ws.aps[2].signal = 2; ws.aps[2].secured = false;
        ws.saved_count = 1;
        snprintf(ws.saved[0].ssid, sizeof(ws.saved[0].ssid), "Home-5G");
        ws.saved[0].id = 0; ws.saved[0].current = true;
        shelf_wifi_preview_set(&ws);

        shelf_otg_state_t os;
        memset(&os, 0, sizeof(os));
        os.enabled = true;
        os.count = 1;
        snprintf(os.drives[0].device, sizeof(os.drives[0].device), "sda1");
        snprintf(os.drives[0].mount, sizeof(os.drives[0].mount), "/card/USB1");
        snprintf(os.drives[0].label, sizeof(os.drives[0].label), "SANDISK");
        snprintf(os.drives[0].fstype, sizeof(os.drives[0].fstype), "exfat");
        shelf_otg_preview_set(&os);

        shelf_preview_show_page(0);
        advance(200);
        shelf_preview_open_app("settings");
        advance(500);
        save(dir, "r17_settings_root.raw");

        /* More Connections: Wi-Fi IP ready + AirPlay active */
        shelf_airplay_preview_set(true, true, false);
        shelf_dlna_preview_set(false, false, false);
        shelf_settings_preview_page("more-conn");
        advance(650);
        save(dir, "r17_more_conn_airplay.raw");

        /* More Connections: DLNA playing */
        shelf_airplay_preview_set(false, false, false);
        shelf_dlna_preview_set(true, true, true);
        advance(650);
        save(dir, "r17_more_conn_dlna.raw");

        /* More Connections: Wi-Fi offline + DLNA waiting for IP */
        memset(&ws, 0, sizeof(ws));
        ws.enabled = true;
        ws.associated = false;
        shelf_wifi_preview_set(&ws);
        shelf_dlna_preview_set(true, false, false);
        os.count = 0;
        os.enabled = false;
        shelf_otg_preview_set(&os);
        advance(650);
        save(dir, "r17_more_conn_offline.raw");

        /* Wi-Fi page with IPv4 acquired */
        memset(&ws, 0, sizeof(ws));
        ws.enabled = true;
        ws.associated = true;
        snprintf(ws.ssid, sizeof(ws.ssid), "Home-5G");
        snprintf(ws.ip, sizeof(ws.ip), "192.168.1.105");
        ws.signal = 4;
        ws.ap_count = 3;
        snprintf(ws.aps[0].ssid, sizeof(ws.aps[0].ssid), "Home-5G");
        ws.aps[0].signal = 4; ws.aps[0].secured = true; ws.aps[0].saved = true;
        snprintf(ws.aps[1].ssid, sizeof(ws.aps[1].ssid), "iPhone_Hotspot");
        ws.aps[1].signal = 3; ws.aps[1].secured = true;
        snprintf(ws.aps[2].ssid, sizeof(ws.aps[2].ssid), "Cafe_Free");
        ws.aps[2].signal = 2; ws.aps[2].secured = false;
        ws.saved_count = 1;
        snprintf(ws.saved[0].ssid, sizeof(ws.saved[0].ssid), "Home-5G");
        ws.saved[0].id = 0; ws.saved[0].current = true;
        shelf_wifi_preview_set(&ws);
        shelf_settings_preview_page("wifi");
        advance(650);
        save(dir, "r17_wifi_ip.raw");
        return 0;
    }

    if (strcmp(only, "dlna-airplay") == 0) {
        extern void shelf_settings_preview_page(const char * name);
        const char * art = getenv("SHELF_PREVIEW_ART");
        shelf_wifi_state_t ws;
        memset(&ws, 0, sizeof(ws));
        ws.enabled = true;
        ws.associated = true;
        snprintf(ws.ssid, sizeof(ws.ssid), "Home-5G");
        snprintf(ws.ip, sizeof(ws.ip), "192.168.1.105");
        shelf_wifi_preview_set(&ws);

        /* 1. More Connections with BOTH AirPlay and DLNA active */
        shelf_airplay_preview_set(true, true, false);
        shelf_dlna_preview_set(true, true, true);
        shelf_dlna_preview_set_meta("晴天 (24bit Hi-Res)", "周杰伦", "叶惠美",
                                    "FLAC", art ? art : "", 68000, 269000);
        shelf_preview_show_page(0);
        advance(200);
        shelf_preview_open_app("settings");
        advance(450);
        shelf_settings_preview_page("more-conn");
        advance(650);
        save(dir, "r18_more_conn_both.raw");

        /* 2. Music Home & Built-in WPS showing DLNA FLAC with cover + artist */
        shelf_preview_open_app("music");
        advance(700);
        save(dir, "r18_dlna_home.raw");

        shelf_music_ui_preview_wps();
        advance(650);
        save(dir, "r18_dlna_wps.raw");

        /* 3. Built-in WPS showing AirPlay streaming with cover + artist */
        shelf_dlna_preview_set(true, true, false);
        shelf_airplay_preview_set(true, true, true);
        shelf_airplay_preview_set_meta("夜に駆ける", "YOASOBI", "THE BOOK",
                                       art ? art : "", 92000, 261000);
        advance(750);
        save(dir, "r18_airplay_wps.raw");
        return 0;
    }

    if (strcmp(only, "music-polish") == 0) {
        extern void shelf_music_ui_preview_col(int mode, int scroll_y);
        extern void shelf_music_ui_preview_locate(void);

        /* Write a 12-track list + playing state on track #0 so we can inspect
         * active playing badge, search top-left button, and morphing locator! */
        FILE * lf = fopen("/tmp/shelfd.list", "w");
        if (lf) {
            for (int i = 0; i < 12; i++) {
                fprintf(lf, "/music/track_%02d.flac\t曲目 %02d - 夜空下的旋律\t歌手 %c\t专辑 %c\t240000\tflac\t%d\t歌手 %c\t1\t96000\t2024\n",
                        i + 1, i + 1, 'A' + (i / 3), 'A' + (i / 3), i + 1, 'A' + (i / 3));
            }
            fclose(lf);
        }
        FILE * sf = fopen("/tmp/shelfd.state", "w");
        if (sf) {
            fprintf(sf, "state=playing\ntrack=0\ntotal=12\nscanning=0\nposition_ms=42000\nduration_ms=240000\ntitle=曲目 01 - 夜空下的旋律\nerror=\nmode=shuffle\nrgain=off\nqueue=12\nqpos=0\nplayed=1\n");
            fclose(sf);
        }

        shelf_preview_show_page(0);
        advance(200);
        shelf_preview_open_app("music");
        advance(450);

        /* 1. Song list at y=0 (active track #0 in view -> locator morphs to purple EQ pill) */
        shelf_music_ui_preview_col(2, 0);
        advance(250);
        save(dir, "r22_music_library_playing.raw");

        /* 2. Song list scrolled down (active track #0 off screen -> locator shows my_location) */
        shelf_music_ui_preview_col(2, 620);
        advance(250);
        save(dir, "r22_music_library_scrolled.raw");

        /* 3. Albums grid (active album shows purple EQ pill on cover bottom-right) */
        shelf_music_ui_preview_col(3, 0);
        advance(250);
        save(dir, "r22_music_albums_playing.raw");
        return 0;
    }

    if (strcmp(only, "cc-verify") == 0) {
        extern void shelf_settings_preview_page(const char * name);

        /* Seed playing state so the Control Center Music card displays rich info */
        write_fake_home_state();

        /* 1. Merged Half-Expanded (4 tiles + brightness + Music card + notifications) */
        shelf_preview_show_page(0);
        advance(250);
        shelf_drawer_preview_mode(0, 0);
        advance(300);
        save(dir, "cc_half.raw");

        /* 2. Peek brightness IN-PLACE from Half mode (mid-upper position!) */
        shelf_drawer_preview_bright_peek(true);
        advance(200);
        save(dir, "cc_bright_peek_half.raw");
        shelf_drawer_preview_bright_peek(false);
        advance(200);

        /* 3. Full Control Center Page 1 (8 same-size tiles + dots + Music card + bottom brightness + pencil) */
        shelf_drawer_preview_mode(1, 0);
        advance(300);
        save(dir, "cc_full_p1.raw");

        /* 4. Peek brightness IN-PLACE from Full mode (bottom position!) */
        shelf_drawer_preview_bright_peek(true);
        advance(200);
        save(dir, "cc_bright_peek_full.raw");
        shelf_drawer_preview_bright_peek(false);
        advance(200);

        /* 5. Full Control Center Page 2 */
        shelf_drawer_preview_mode(1, 1);
        advance(300);
        save(dir, "cc_full_p2.raw");

        /* 6. Edit Mode (active grid with '-' + bottom Hidden Pool with '+') */
        shelf_drawer_preview_mode(3, 0);
        advance(300);
        save(dir, "cc_edit.raw");

        /* 7. Split mode Notifications-only view (single clean header) */
        shelf_drawer_preview_mode(2, 0);
        advance(300);
        save(dir, "cc_split_notif.raw");
        shelf_drawer_close();
        advance(300);

        /* 8. Decoupled WPS Overlay opened directly from Desktop / Control Center
         * WITHOUT opening Music App (must show real local track, quality badge & cover!) */
        shelf_ui_open_wps_overlay();
        advance(500);
        save(dir, "cc_wps_overlay.raw");
        return 0;
    }

    if (strcmp(only, "polish7-verify") == 0) {
        extern void shelf_settings_preview_page(const char * name);
        write_fake_home_state();

        /* 1. Bottom Android M3 Toast with fade-in */
        shelf_preview_show_page(0);
        advance(250);
        shelf_ui_toast("已添加 12 首歌曲到播放队列", 3000);
        advance(260);
        save(dir, "p7_toast.raw");

        /* 2. Settings > Developer > 后台界面保留 (0..4) */
        shelf_preview_open_app("settings");
        advance(500);
        shelf_settings_preview_page("dev-bg-apps");
        advance(450);
        save(dir, "p7_dev_bg_apps.raw");

        /* 3. Music App -> Light M3 Queue Bottom Sheet */
        shelf_preview_open_app("music");
        advance(800);
        shelf_music_ui_preview_queue();
        advance(360);
        save(dir, "p7_queue_light.raw");

        /* 4. WPS -> Dark Frosted M3 Queue Bottom Sheet */
        shelf_music_ui_preview_wps();
        advance(500);
        shelf_music_ui_preview_queue();
        advance(360);
        save(dir, "p7_queue_dark.raw");

        /* 5. Direct Artist Detail page (Play All / Shuffle buttons) */
        shelf_preview_open_app("settings");
        advance(400);
        shelf_music_ui_request_open_artist("歌手 D");
        shelf_preview_open_app("music");
        advance(500);
        save(dir, "p7_artist_direct.raw");
        return 0;
    }

    if (strcmp(only, "settings-v2") == 0) {
        extern void shelf_settings_preview_page(const char * name);
        extern void shelf_settings_preview_scroll(int y);

        shelf_preview_show_page(0);
        advance(200);
        shelf_preview_open_app("settings");
        advance(500);
        save(dir, "sv2_root.raw");

        shelf_settings_preview_scroll(500);
        advance(200);
        save(dir, "sv2_root_bot.raw");

        shelf_settings_preview_page("personalize");
        advance(450);
        save(dir, "sv2_personalize.raw");

        shelf_settings_preview_page("dev-cover");
        advance(450);
        shelf_settings_preview_scroll(460);
        advance(200);
        save(dir, "sv2_dev_cover.raw");

        shelf_settings_preview_page("sound");
        advance(450);
        shelf_settings_preview_scroll(460);
        advance(200);
        save(dir, "sv2_sound_bot.raw");

        shelf_settings_preview_page("output");
        advance(450);
        save(dir, "sv2_output.raw");

        {
            FILE * sf = fopen("/tmp/shelfd.state", "w");
            if (sf) {
                fprintf(sf, "state=paused\ntrack=0\ntotal=4\nrgain=track\n"
                            "rgain_preamp=2\nrgain_untagged=-3\nrgain_clip=1\n");
                fclose(sf);
            }
        }
        shelf_settings_preview_page("play");
        advance(450);
        save(dir, "sv2_rgain.raw");

        shelf_settings_preview_page("more-conn");
        advance(450);
        save(dir, "sv2_more_conn.raw");

        shelf_adb_preview_set(false, false, false, "未开启");
        shelf_mtp_preview_set(true, true, false, "已开启");
        shelf_settings_preview_page("usb");
        advance(450);
        save(dir, "sv2_usb.raw");

        shelf_settings_preview_page("usb-dac-rate");
        advance(450);
        save(dir, "sv2_usb_rate.raw");

        shelf_adb_preview_set(true, true, false, "已开启");
        shelf_settings_preview_page("usb");
        advance(450);
        save(dir, "sv2_usb_adb.raw");

        shelf_adb_preview_set(false, false, false, "未开启");
        shelf_settings_preview_page("storage");
        advance(450);
        save(dir, "sv2_storage.raw");
        return 0;
    }

    if (strcmp(only, "part2-verify") == 0) {
        extern void shelf_settings_preview_page(const char * name);

        /* 1. Settings Root (new 4-block IA) */
        shelf_preview_show_page(0);
        advance(200);
        shelf_preview_open_app("settings");
        advance(500);
        save(dir, "p2_settings_root.raw");

        shelf_settings_preview_scroll(460);
        advance(250);
        save(dir, "p2_settings_root_bot.raw");

        /* 2. Unified 音效与调音 */
        shelf_settings_preview_page("eq-menu");
        advance(450);
        save(dir, "p2_settings_eq.raw");

        /* 3. Expanded 回放增益 DSP page */
        {
            FILE * sf = fopen("/tmp/shelfd.state", "w");
            if (sf) {
                fprintf(sf, "state=paused\ntrack=0\ntotal=4\nrgain=track\n"
                            "rgain_preamp=3\nrgain_untagged=-4\nrgain_clip=1\n");
                fclose(sf);
            }
        }
        shelf_settings_preview_page("play");
        advance(450);
        save(dir, "p2_settings_rgain.raw");

        /* 4. Clean USB 声卡 / 文件传输 */
        shelf_mtp_preview_set(false, false, false, "未开启");
        shelf_settings_preview_page("mtp");
        advance(450);
        save(dir, "p2_settings_mtp.raw");

        /* 5. WLAN scanning spinner + clean Connected text (no middot IP) */
        shelf_wifi_state_t ws;
        memset(&ws, 0, sizeof(ws));
        ws.enabled = true;
        ws.associated = true;
        ws.scanning = true;
        snprintf(ws.ssid, sizeof(ws.ssid), "Home-5G");
        snprintf(ws.ip, sizeof(ws.ip), "192.168.1.105");
        ws.signal = 4;
        ws.ap_count = 2;
        snprintf(ws.aps[0].ssid, sizeof(ws.aps[0].ssid), "Home-5G");
        ws.aps[0].signal = 4; ws.aps[0].secured = true; ws.aps[0].saved = true;
        snprintf(ws.aps[1].ssid, sizeof(ws.aps[1].ssid), "Studio-WiFi");
        ws.aps[1].signal = 3; ws.aps[1].secured = true;
        shelf_wifi_preview_set(&ws);
        shelf_settings_preview_page("wifi");
        advance(450);
        save(dir, "p2_settings_wifi.raw");

        /* 6. Data Persistence app page (two-tone 已开启 + translucent 上限) */
        shelf_settings_preview_page("persist-app");
        advance(450);
        save(dir, "p2_settings_persist.raw");

        /* 7. Music App: search history, active search, artist/album detail & sheets */
        write_fake_home_state();
        shelf_preview_open_app("music");
        advance(1000);

        shelf_music_ui_preview_search("", true);
        advance(250);
        save(dir, "p2_music_search_hist.raw");

        shelf_music_ui_preview_search("夜空 A", false);
        advance(250);
        save(dir, "p2_music_search_active.raw");

        shelf_music_ui_preview_artist_detail();
        advance(350);
        save(dir, "p2_music_artist_detail.raw");

        shelf_music_ui_preview_action_sheet(false);
        advance(250);
        save(dir, "p2_music_sheet_batch.raw");

        shelf_music_ui_preview_album_detail();
        advance(350);
        save(dir, "p2_music_album_detail.raw");

        shelf_music_ui_preview_action_sheet(true);
        advance(250);
        save(dir, "p2_music_sheet_song.raw");
        return 0;
    }

    if (strcmp(only, "store-wifi") == 0) {
        extern void shelf_settings_preview_page(const char * name);
        extern void shelf_store_preview_load_local(const char * json_path);

        /* 1. Wi-Fi page with top-right gear button */
        shelf_wifi_state_t ws;
        memset(&ws, 0, sizeof(ws));
        ws.enabled = true;
        ws.associated = true;
        snprintf(ws.ssid, sizeof(ws.ssid), "Home-5G");
        snprintf(ws.ip, sizeof(ws.ip), "192.168.1.105");
        ws.signal = 4;
        ws.ap_count = 2;
        snprintf(ws.aps[0].ssid, sizeof(ws.aps[0].ssid), "Home-5G");
        ws.aps[0].signal = 4; ws.aps[0].secured = true; ws.aps[0].saved = true;
        snprintf(ws.aps[1].ssid, sizeof(ws.aps[1].ssid), "iPhone_Hotspot");
        ws.aps[1].signal = 3; ws.aps[1].secured = true;
        shelf_wifi_preview_set(&ws);

        shelf_preview_show_page(0);
        advance(200);
        shelf_preview_open_app("settings");
        advance(400);
        shelf_settings_preview_page("wifi");
        advance(500);
        save(dir, "r21_wifi_page.raw");

        /* 2. WLAN Settings (GitHub Proxy OFF -> collapsed) */
        shelf_ui_set_gh_proxy_enabled(false);
        shelf_settings_preview_page("wifi-settings");
        advance(500);
        save(dir, "r21_wifi_settings_off.raw");

        /* 3. WLAN Settings (GitHub Proxy ON -> expanded) */
        shelf_ui_set_gh_proxy_enabled(true);
        shelf_ui_set_gh_proxy_mode(SHELF_GH_PROXY_GHPROXY_COM);
        shelf_settings_preview_page("wifi-settings");
        advance(500);
        save(dir, "r21_wifi_settings_on.raw");

        /* 4. App Store showing NetEase card (installed state) */
        shelf_preview_open_app("store");
        advance(350);
        shelf_store_preview_load_local("/build/shelf/store/index.json");
        advance(350);
        save(dir, "r21_store.raw");
        return 0;
    }

    if (strcmp(only, "netease") == 0) {
        extern void shelf_settings_preview_page(const char * name);
        shelf_preview_show_page(0);
        advance(200);
        shelf_preview_open_app("netease");
        /* Let live HTTP worker thread fetch hot chart + thumbnails */
        for (int i = 0; i < 65; i++) {
            usleep(60000);
            advance(48);
        }
        save(dir, "r19_netease_discover.raw");

        /* Switch to Search tab and tap hot keyword */
        click_label("搜索");
        advance(250);
        click_label("周杰伦");
        for (int i = 0; i < 55; i++) {
            usleep(60000);
            advance(48);
        }
        save(dir, "r19_netease_search.raw");

        /* Switch to Mine tab and open live QR code login */
        click_label("我的");
        advance(250);
        click_label("生成扫码登录二维码");
        for (int i = 0; i < 35; i++) {
            usleep(60000);
            advance(48);
        }
        save(dir, "r19_netease_qr.raw");

        /* Tap track #2 right in the middle of its card (has synced lyrics!) */
        click_label("发现");
        advance(250);
        if (!click_at(220, 345)) click_label("全部播放");
        for (int i = 0; i < 65; i++) {
            usleep(60000);
            advance(48);
        }
        save(dir, "r19_netease_minibar.raw");

        /* Test clicking Pause right on miniPlayBtn (must NOT crash!) */
        click_at(386, 683);
        advance(450);
        save(dir, "r19_netease_paused.raw");

        /* Resume, then click miniOpenZone on bottom bar to open decoupled WPS overlay! */
        click_at(386, 683);
        advance(250);
        click_at(170, 683);
        advance(800);
        save(dir, "r20_wps_overlay.raw");

        /* Open Queue sheet inside WPS overlay (shows NetEase queue!) */
        click_at(438, 52);
        advance(350);
        save(dir, "r20_wps_queue.raw");

        /* Close Queue sheet and tap Back arrow in WPS -> returns directly to NetEase! */
        click_at(308, 184);
        advance(200);
        click_at(40, 52);
        advance(500);
        save(dir, "r20_back_to_netease.raw");

        /* Check Settings > 数据持久化 shows 网易云音乐 */
        shelf_preview_open_app("settings");
        advance(450);
        shelf_settings_preview_page("persist");
        advance(500);
        save(dir, "r19_persist.raw");
        return 0;
    }

    if (strcmp(only, "polish-r26-verify") == 0) {
        extern void shelf_settings_preview_page(const char * name);
        /* 1. Home with Perf HUD ON + status bar icons (Wi-Fi/BT OFF by default -> hidden!) */
        shelf_ui_set_perf_overlay(true);
        shelf_ui_set_dark_mode(true);
        shelf_ui_apply_theme();
        advance(1200);
        save(dir, "p26_home_hud_clean.raw");

        /* 2. Open Settings -> Language (clean cards without subtitle) */
        shelf_preview_open_app("settings");
        advance(450);
        shelf_settings_preview_page("language");
        advance(450);
        save(dir, "p26_lang_page.raw");

        /* 3. Click 日本語 directly inside Language page -> verify IMMEDIATE refresh! */
        click_label("日本語");
        advance(350);
        save(dir, "p26_lang_ja_instant.raw");

        /* 4. Check Settings Root Block 4 in Japanese -> must show "言語 / Language" */
        shelf_settings_preview_page("root");
        advance(450);
        shelf_settings_preview_scroll(560);
        advance(200);
        save(dir, "p26_root_ja_b4.raw");

        /* 5. Check Display page & toggle Dark Mode -> verify IMMEDIATE Light switch! */
        shelf_i18n_set_lang("zh-CN");
        shelf_ui_apply_language();
        shelf_settings_preview_page("display");
        advance(450);
        click_label("深色模式");
        advance(350);
        save(dir, "p26_display_instant_light.raw");

        /* Toggle back to Dark Mode */
        click_label("深色模式");
        advance(350);

        /* 6. Keys page (no power key) & 2nd-level key action page */
        shelf_settings_preview_page("keys");
        advance(450);
        save(dir, "p26_keys_list.raw");
        shelf_settings_preview_page("key-action");
        advance(450);
        save(dir, "p26_keys_action.raw");

        /* 7. Wi-Fi Settings in zh-CN (proxy ON, clean nodes, dark dividers, no ghfast.top) */
        shelf_ui_set_gh_proxy_enabled(true);
        shelf_settings_preview_page("wifi-settings");
        advance(450);
        save(dir, "p26_wifi_proxy_zh.raw");

        /* 8. Wi-Fi Settings in English (proxy completely hidden!) + Sound in English */
        shelf_i18n_set_lang("en");
        shelf_ui_apply_language();
        shelf_settings_preview_page("wifi-settings");
        advance(450);
        save(dir, "p26_wifi_proxy_en.raw");
        shelf_settings_preview_page("sound");
        advance(450);
        save(dir, "p26_sound_en.raw");

        /* 9. Restore zh-CN & check App Store */
        shelf_i18n_set_lang("zh-CN");
        shelf_ui_apply_language();
        shelf_preview_open_app("store");
        advance(550);
        save(dir, "p26_store_dark.raw");

        shelf_ui_set_perf_overlay(false);
        shelf_ui_set_dark_mode(false);
        return 0;
    }

    if (strcmp(only, "polish-r28-verify") == 0) {
        extern void shelf_settings_preview_page(const char * name);
        extern void shelf_store_preview_load_local(const char * json_path);
        extern void shelf_store_preview_tab(int tab);
        extern void shelf_store_preview_scroll(int y);
        extern void shelf_files_preview_open_pkg(const char * path);

        /* 1. Database Artist Split pills (zh-CN Light: comma & ideographic comma split, vs. removed) */
        shelf_i18n_set_lang("zh-CN");
        shelf_ui_set_dark_mode(false);
        shelf_ui_apply_theme();
        shelf_ui_apply_language();
        advance(200);
        shelf_preview_open_app("settings");
        advance(450);
        shelf_settings_preview_page("database");
        advance(450);
        shelf_settings_preview_scroll(520);
        advance(200);
        save(dir, "p28_db_sep_zh.raw");

        /* 2. Gain Mode (EN Dark: pure Ultra Low / Standard / High with no notes) */
        shelf_i18n_set_lang("en");
        shelf_ui_set_dark_mode(true);
        shelf_ui_apply_theme();
        shelf_ui_apply_language();
        advance(150);
        shelf_settings_preview_page("gain");
        advance(450);
        save(dir, "p28_gain_en_dark.raw");

        /* 3. App Store: Apps tab, scrolled, Personalize tab (4 packs), Options tab in EN Dark */
        shelf_preview_open_app("store");
        advance(450);
        shelf_store_preview_load_local("/build/shelf/store/index.json");
        advance(350);
        save(dir, "p28_store_apps_en_dark.raw");
        shelf_store_preview_scroll(260);
        advance(200);
        save(dir, "p28_store_apps_scrolled.raw");
        shelf_store_preview_tab(1);
        advance(350);
        save(dir, "p28_store_packs_top.raw");
        shelf_store_preview_scroll(420);
        advance(200);
        save(dir, "p28_store_packs_new.raw");
        shelf_store_preview_tab(2);
        advance(350);
        save(dir, "p28_store_opts_en_dark.raw");

        /* 4. File Manager local package install modals (.spkg & .sipk) */
        shelf_preview_open_app("files");
        advance(450);
        shelf_files_preview_open_pkg("/tmp/prev_pkgs/netsurf.spkg");
        advance(250);
        save(dir, "p28_files_spkg_modal.raw");
        shelf_files_preview_open_pkg("/tmp/prev_pkgs/mcmojave-circle.sipk");
        advance(250);
        save(dir, "p28_files_sipk_modal.raw");

        shelf_i18n_set_lang("zh-CN");
        shelf_ui_set_dark_mode(false);
        return 0;
    }

    if (strcmp(only, "polish-r27-verify") == 0) {
        extern void shelf_settings_preview_page(const char * name);
        extern void shelf_settings_preview_wifi_detail(void);

        /* English + Dark Mode comprehensive verification */
        shelf_i18n_set_lang("en");
        shelf_ui_set_dark_mode(true);
        shelf_ui_apply_theme();
        shelf_ui_apply_language();
        advance(200);

        /* 1. Redesigned Wi-Fi Detail Modal (Security & IP blocks above Auto-Reconnect) */
        shelf_preview_open_app("settings");
        advance(450);
        shelf_settings_preview_page("wifi");
        advance(350);
        shelf_settings_preview_wifi_detail();
        advance(250);
        save(dir, "p27_wifi_detail_en_dark.raw");

        /* 2. Date & Time + Manual Date/Time in EN Dark Mode */
        shelf_settings_preview_page("time");
        advance(450);
        save(dir, "p27_time_en_dark.raw");
        shelf_settings_preview_page("time-manual");
        advance(450);
        save(dir, "p27_time_manual_en_dark.raw");

        /* 3. Developer Keep-Alive (fixed pill Dark Mode!) + Cover Load + Transition */
        shelf_settings_preview_page("dev-bg-apps");
        advance(450);
        save(dir, "p27_dev_bg_en_dark.raw");
        shelf_settings_preview_page("dev-cover");
        advance(450);
        save(dir, "p27_dev_cover_en_dark.raw");
        shelf_settings_preview_page("dev-trans");
        advance(450);
        save(dir, "p27_dev_trans_en_dark.raw");

        /* 4. Audio FX 2nd-level (Crossfeed & PEQ) in EN Dark Mode */
        shelf_settings_preview_page("fx-cf");
        advance(450);
        save(dir, "p27_fx_cf_en_dark.raw");
        shelf_settings_preview_page("peq");
        advance(450);
        save(dir, "p27_peq_en_dark.raw");

        /* 5. Gallery, Video, PyMO, ONS in EN Dark Mode */
        shelf_preview_open_app("photos");
        advance(500);
        save(dir, "p27_photos_en_dark.raw");
        shelf_preview_open_app("video");
        advance(500);
        save(dir, "p27_video_en_dark.raw");
        shelf_preview_open_app("pymo");
        advance(500);
        save(dir, "p27_pymo_en_dark.raw");
        shelf_preview_open_app("ons");
        advance(500);
        save(dir, "p27_ons_en_dark.raw");

        shelf_i18n_set_lang("zh-CN");
        shelf_ui_set_dark_mode(false);
        return 0;
    }

    if (strcmp(only, "dark-i18n-verify") == 0) {
        extern void shelf_settings_preview_page(const char * name);
        /* 1. Turn on Dark Mode live */
        shelf_ui_set_dark_mode(true);
        shelf_ui_apply_theme();
        advance(200);

        /* Settings Root in Dark Mode (zh-CN) */
        shelf_preview_open_app("settings");
        advance(500);
        save(dir, "di_settings_dark.raw");

        /* Scroll down to Block 4 so Language row is visible */
        shelf_settings_preview_scroll(420);
        advance(200);
        save(dir, "di_settings_b4_dark.raw");

        /* Display & Brightness page showing Dark Mode switch ON */
        shelf_settings_preview_page("display");
        advance(450);
        save(dir, "di_display_dark.raw");

        /* Language page showing all 8 Sonix languages */
        shelf_settings_preview_page("language");
        advance(450);
        save(dir, "di_language_dark.raw");

        /* Control Center drawer in Dark Mode showing active Dark Mode tile */
        shelf_drawer_open();
        advance(450);
        save(dir, "di_drawer_dark.raw");
        shelf_drawer_close();
        advance(350);

        /* Music Home in Dark Mode */
        shelf_preview_open_app("music");
        advance(650);
        save(dir, "di_music_dark.raw");

        /* App Store in Dark Mode */
        shelf_preview_open_app("store");
        advance(650);
        save(dir, "di_store_dark.raw");

        /* Switch to English live and open Settings Root */
        shelf_i18n_set_lang("en");
        shelf_ui_apply_language();
        shelf_preview_open_app("settings");
        advance(500);
        save(dir, "di_settings_en.raw");

        /* Switch to Japanese live and rebuild Settings Root cleanly */
        shelf_i18n_set_lang("ja");
        shelf_ui_apply_language();
        shelf_settings_preview_page("language");
        advance(250);
        shelf_settings_preview_page("root");
        advance(450);
        save(dir, "di_settings_ja.raw");

        /* Also verify Korean on Settings Root! */
        shelf_i18n_set_lang("ko");
        shelf_ui_apply_language();
        shelf_settings_preview_page("language");
        advance(250);
        shelf_settings_preview_page("root");
        advance(450);
        save(dir, "di_settings_ko.raw");

        /* Restore defaults */
        shelf_i18n_set_lang("zh-CN");
        shelf_ui_set_dark_mode(false);
        return 0;
    }

    if (strcmp(only, "polish-r29-verify") == 0) {
        extern void shelf_settings_preview_page(const char * name);
        extern void shelf_music_ui_preview_library(void);
        extern void shelf_music_ui_preview_album_detail(void);

        shelf_ui_set_dark_mode(true);
        shelf_ui_apply_theme();
        shelf_i18n_set_lang("en");
        shelf_ui_apply_language();
        advance(200);

        /* 1. Dark Mode Music Library (single track cards dark) */
        shelf_preview_open_app("music");
        advance(500);
        shelf_music_ui_preview_library();
        advance(350);
        save(dir, "p29_lib_dark.raw");

        /* 2. Dark Mode Album Detail (square cover, dark rows, playing bars, FAB) */
        shelf_music_ui_preview_album_detail();
        advance(350);
        save(dir, "p29_album_dark.raw");

        /* 3. English ReplayGain Gain Mode */
        shelf_preview_open_app("settings");
        advance(450);
        shelf_settings_preview_page("play");
        advance(350);
        save(dir, "p29_rgain_en_dark.raw");

        /* 4. English Database page (no Pinyin initial search) */
        shelf_settings_preview_page("database");
        advance(300);
        shelf_settings_preview_scroll(260);
        advance(200);
        save(dir, "p29_db_en_dark.raw");

        /* 5. English Personalize (Shelf Default) */
        shelf_settings_preview_page("personalize");
        advance(350);
        save(dir, "p29_pers_en_dark.raw");

        /* 6. English Widget Picker Previews */
        shelf_ui_app_gesture(LV_DIR_TOP);
        advance(450);
        shelf_preview_widget_picker(true);
        advance(350);
        save(dir, "p29_wpicker_en_dark.raw");
        shelf_preview_widget_picker(false);

        shelf_i18n_set_lang("zh-CN");
        shelf_ui_set_dark_mode(false);
        return 0;
    }

    if (strcmp(only, "polish-r30-verify") == 0) {
        extern void shelf_settings_preview_page(const char * name);
        extern void shelf_music_ui_preview_queue_r30(bool show_clear_modal);

        shelf_ui_set_dark_mode(true);
        shelf_ui_apply_theme();
        shelf_i18n_set_lang("en");
        shelf_ui_apply_language();
        advance(200);

        /* 1. New Play Queue Sheet (no subtitle, wider cards, larger text, drag handle, pure-icon mode btn) */
        shelf_preview_open_app("music");
        advance(500);
        shelf_music_ui_preview_queue_r30(false);
        advance(350);
        save(dir, "p30_queue_en_dark.raw");

        /* 2. Clear Queue Confirmation Modal (English wrap check) */
        shelf_music_ui_preview_queue_r30(true);
        advance(250);
        save(dir, "p30_queue_clear_en.raw");

        /* 3. Developer -> Background Keep-Alive (7 pills up to 8 + ZRAM note) */
        shelf_preview_open_app("settings");
        advance(450);
        shelf_settings_preview_page("dev_bg_apps");
        advance(350);
        save(dir, "p30_bg_apps_en_dark.raw");

        shelf_i18n_set_lang("zh-CN");
        shelf_ui_set_dark_mode(false);
        return 0;
    }

    if (strcmp(only, "polish-r31-verify") == 0) {
        extern void shelf_settings_preview_page(const char * name);

        shelf_ui_set_dark_mode(false);
        shelf_ui_apply_theme();
        shelf_i18n_set_lang("zh-CN");
        shelf_ui_apply_language();
        advance(150);

        shelf_preview_open_app("settings");
        advance(450);

        /* 1. Lyrics preview (zh-CN) */
        shelf_settings_preview_page("lyrics");
        advance(350);
        save(dir, "p31_lyrics_zh.raw");

        /* 2. Lyrics preview (en: Chinese as original, English as translation) */
        shelf_i18n_set_lang("en");
        shelf_ui_apply_language();
        shelf_settings_preview_page("lyrics");
        advance(350);
        save(dir, "p31_lyrics_en.raw");

        /* 3. Input Method Settings (zh-CN) */
        shelf_i18n_set_lang("zh-CN");
        shelf_ui_apply_language();
        shelf_settings_preview_page("ime");
        advance(350);
        save(dir, "p31_ime_page.raw");

        /* 4. System Update page */
        shelf_settings_preview_page("system-update");
        advance(350);
        save(dir, "p31_sys_update.raw");

        /* 5-8. Keyboards: ZH (expanded dict 'bang'), FR, DE, RU */
        lv_obj_t * ta = lv_textarea_create(lv_screen_active());
        lv_obj_set_pos(ta, 24, 140);
        lv_obj_set_size(ta, 432, 56);
        lv_textarea_set_one_line(ta, true);
        shelf_ime_show(ta);
        advance(250);

        shelf_ime_preview_set_lang(SHELF_IME_ZH);
        advance(80);
        shelf_ime_preview_type("bang");
        advance(120);
        save(dir, "p31_kb_zh.raw");

        shelf_ime_preview_set_lang(SHELF_IME_FR);
        advance(120);
        save(dir, "p31_kb_fr.raw");

        shelf_ime_preview_set_lang(SHELF_IME_DE);
        advance(120);
        save(dir, "p31_kb_de.raw");

        shelf_ime_preview_set_lang(SHELF_IME_RU);
        advance(120);
        save(dir, "p31_kb_ru.raw");

        shelf_ime_hide();
        lv_obj_delete(ta);
        return 0;
    }

    if (strcmp(only, "files-redesign") == 0) {
        extern void shelf_files_preview_browse(const char * dir);
        extern void shelf_files_preview_tab(int tab);
        extern void shelf_files_preview_action_sheet(int idx);
        extern void shelf_ui_set_dark_mode(bool dark);
        extern void shelf_ui_apply_theme(void);
        extern bool shelf_app_uninstall(const char * app_id);
        extern void shelf_ui_reload_apps(void);

        /* Prepare mock /tmp/files_demo folder (including hidden & .Firmware) */
        system("rm -rf /tmp/files_demo /tmp/usb_demo && mkdir -p /tmp/files_demo/Music /tmp/files_demo/Books /tmp/files_demo/.hidden_dir /tmp/files_demo/.Firmware /tmp/usb_demo/FLAC");
        system("printf 'Hello AriaOS Reader' > /tmp/files_demo/novel.txt");
        system("printf 'Chapter 1' > /tmp/files_demo/manual.epub");
        system("printf 'fake' > /tmp/files_demo/song.flac");

        /* 1. Minimalist Browse Home (no USB attached -> External Storage hidden!) */
        shelf_otg_state_t os;
        memset(&os, 0, sizeof(os));
        os.enabled = true;
        os.count = 0;
        os.seq = 1;
        shelf_otg_preview_set(&os);

        shelf_ui_set_dark_mode(false);
        shelf_ui_apply_theme();
        shelf_preview_open_app("files");
        advance(500);
        save(dir, "files_v2_home_clean.raw");

        /* 2. Settings tab */
        shelf_files_preview_tab(1);
        advance(300);
        save(dir, "files_v2_settings.raw");

        /* 3. Browse folder + Music-style long-press action sheet */
        shelf_files_preview_browse("/tmp/files_demo");
        advance(300);
        save(dir, "files_v2_browse.raw");
        shelf_files_preview_action_sheet(2);
        advance(300);
        save(dir, "files_v2_sheet.raw");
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
