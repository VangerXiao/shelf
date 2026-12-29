#define _GNU_SOURCE
#include "shelf_bt.h"
#include "shelf.h"
#include "shelf_audio.h"
#include "shelf_audioc.h"
#include "shelf_bt_avrcp.h"
#include "shelf_airplay.h"
#include "shelf_dlna.h"
#include "shelf_media.h"
#include "shelf_net.h"
#include "shelf_ui_config.h"

#include <ctype.h>
#include <errno.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

static pthread_mutex_t g_lock = PTHREAD_MUTEX_INITIALIZER;
static shelf_bt_state_t g_st;
static bool g_inited;
static bool g_profile_sink;
static bool g_bluealsa_managed;
static uint32_t g_bluealsa_codec_mask;
static uint32_t g_codec_sink_mask;
static uint32_t g_codec_source_mask;
static bool g_codec_cfg_loaded;
static char g_dac_softvol_pcm[256];
static pthread_t g_monitor;
static bool g_monitor_started;
static uint64_t g_dac_suspend_ms;
static bool g_dac_saw_nonplaying_since_suspend;
static bool g_dac_prev_receiving;
#ifdef HOST_PREVIEW
static bool g_preview_mode;
#endif

static uint64_t bt_mono_ms(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint64_t) ts.tv_sec * 1000ull + (uint64_t) ts.tv_nsec / 1000000ull;
}

static bool start_dac_aplay(void);
static void stop_dac_route(void);
static bool query_connected_device(bool * connected, char mac[18], char name[65]);
static bool ensure_bluealsa(bool sink_profile);
static void * bt_rehandshake_thread(void * arg);

static void set_message(const char * text)
{
    pthread_mutex_lock(&g_lock);
    snprintf(g_st.message, sizeof(g_st.message), "%s", text ? text : "");
    g_st.seq++;
    pthread_mutex_unlock(&g_lock);
}

static pthread_mutex_t g_codec_mu = PTHREAD_MUTEX_INITIALIZER;

static uint32_t bt_codec_normalize(uint32_t mask)
{
    return (mask | SHELF_BT_CODEC_SBC) & SHELF_BT_CODEC_ALL;
}

static void bt_codec_load_locked(void)
{
    if (g_codec_cfg_loaded) return;
    g_codec_cfg_loaded = true;
    g_codec_sink_mask = SHELF_BT_CODEC_SBC | SHELF_BT_CODEC_AAC |
                        SHELF_BT_CODEC_APTX | SHELF_BT_CODEC_APTX_HD;
    g_codec_source_mask = SHELF_BT_CODEC_SBC | SHELF_BT_CODEC_AAC |
                          SHELF_BT_CODEC_APTX | SHELF_BT_CODEC_APTX_HD |
                          SHELF_BT_CODEC_LDAC;
    char path[512];
    shelf_net_data_path("bt_codec.cfg", path, sizeof(path));
    FILE * f = fopen(path, "r");
    if (!f) return;
    char line[128];
    while (fgets(line, sizeof(line), f)) {
        char * nl = strpbrk(line, "\r\n");
        if (nl) *nl = '\0';
        if (strncmp(line, "sink_mask=", 10) == 0)
            g_codec_sink_mask = bt_codec_normalize((uint32_t) strtoul(line + 10, NULL, 0));
        else if (strncmp(line, "source_mask=", 12) == 0)
            g_codec_source_mask = bt_codec_normalize((uint32_t) strtoul(line + 12, NULL, 0));
    }
    fclose(f);
}

static void bt_codec_save_locked(void)
{
    char path[512], tmp[540];
    shelf_net_data_path("bt_codec.cfg", path, sizeof(path));
    snprintf(tmp, sizeof(tmp), "%s.tmp", path);
    FILE * f = fopen(tmp, "w");
    if (!f) {
        shelf_log("bt: cannot write %s: %s", path, strerror(errno));
        return;
    }
    fprintf(f, "# shelf bluetooth codec preferences\n");
    fprintf(f, "sink_mask=0x%x\n", g_codec_sink_mask);
    fprintf(f, "source_mask=0x%x\n", g_codec_source_mask);
    fclose(f);
    rename(tmp, path);
}

uint32_t shelf_bt_codec_mask(bool source)
{
    pthread_mutex_lock(&g_codec_mu);
    bt_codec_load_locked();
    uint32_t mask = source ? g_codec_source_mask : g_codec_sink_mask;
    pthread_mutex_unlock(&g_codec_mu);
    return mask;
}

void shelf_bt_codec_set_mask(bool source, uint32_t mask)
{
    mask = bt_codec_normalize(mask);
    bool changed = false;
    pthread_mutex_lock(&g_codec_mu);
    bt_codec_load_locked();
    if (source) {
        changed = (g_codec_source_mask != mask);
        g_codec_source_mask = mask;
    } else {
        changed = (g_codec_sink_mask != mask);
        g_codec_sink_mask = mask;
    }
    bt_codec_save_locked();
    pthread_mutex_unlock(&g_codec_mu);

    bool trigger = false;
    pthread_mutex_lock(&g_lock);
    if (changed && g_inited && g_st.enabled && !g_st.busy &&
        ((source && !g_st.dac_mode) || (!source && g_st.dac_mode))) {
        g_st.busy = true;
        snprintf(g_st.message, sizeof(g_st.message), "正在应用编解码器并重新握手…");
        g_st.seq++;
        trigger = true;
    }
    pthread_mutex_unlock(&g_lock);

    if (trigger) {
        pthread_t th;
        if (pthread_create(&th, NULL, bt_rehandshake_thread, NULL) == 0) {
            pthread_detach(th);
            return;
        }
        pthread_mutex_lock(&g_lock);
        g_st.busy = false;
        g_st.seq++;
        pthread_mutex_unlock(&g_lock);
    }
    set_message("编解码器设置已保存");
}

static void bt_store_pin_conf(void)
{
    char pin[512];
    shelf_net_data_path("pin.conf", pin, sizeof(pin));
    shelf_net_write_file(pin, "* 0000\n");
    chmod(pin, 0600);
}

static void bt_ensure_dirs(void)
{
    mkdir("/run", 0755);
    mkdir("/run/dbus", 0755);
    mkdir("/var/run", 0755);
    mkdir("/var/run/dbus", 0755);
    mkdir("/tmp", 0777);
    mkdir("/tmp/dbus", 0755);
    mkdir("/var/lib", 0755);
    mkdir("/var/lib/dbus", 0755);
    mkdir("/usr/data", 0755);
    mkdir("/usr/data/bluetooth", 0755);
    mkdir("/opt/shelf/data", 0755);
    mkdir("/opt/shelf/data/bluetooth", 0755);
}

static bool run_cmd(char *const argv[], char * out, size_t cap, int timeout_ms)
{
    return shelf_net_run(argv, out, cap, timeout_ms);
}

static bool ensure_single_dbus(void)
{
    int count = shelf_proc_count("dbus-daemon");
    if (count == 1 && shelf_bt_dbus_bus_reachable()) return false;
    if (count > 1 || (count == 1 && !shelf_bt_dbus_bus_reachable())) {
        shelf_log("bt: restarting dbus-daemon (count=%d)", count);
        shelf_proc_kill_all("dbus-daemon");
        usleep(200000);
    }
    unlink("/var/run/messagebus.pid");
    unlink("/run/messagebus.pid");
    unlink("/run/dbus/pid");
    unlink("/var/run/dbus/pid");
    char out[256] = "";
    char * argv[] = { (char *) "/usr/bin/dbus-daemon", (char *) "--system",
                      (char *) "--fork", NULL };
    bool ok = run_cmd(argv, out, sizeof(out), 3000);
    shelf_log("bt: dbus-daemon %s [%s]", ok ? "ok" : "fail", out);
    for (int i = 0; i < 15; i++) {
        if (shelf_bt_dbus_bus_reachable()) break;
        usleep(100000);
    }
    return true;
}

static void ensure_aux_daemons(void)
{
    if (shelf_proc_count("obexd") == 0 && access("/usr/libexec/bluetooth/obexd", X_OK) == 0) {
        mkdir("/tmp/compas-obexd", 0700);
        char * argv[] = { (char *) "/usr/libexec/bluetooth/obexd",
                          (char *) "--system-bus", (char *) "--nodetach",
                          (char *) "--root=/tmp/compas-obexd",
                          (char *) "--plugin=bluetooth,bip_avrcp", NULL };
        shelf_net_spawn_daemon(argv);
    }
    /* Prefer the built-in D-Bus Agent1 in shelf_bt_avrcp; only spawn external
     * bt-agent as a fallback if the built-in agent is not registered. */
    if (!shelf_bt_dbus_agent_registered() && shelf_proc_count("bt-agent") == 0 &&
        access("/usr/bin/bt-agent", X_OK) == 0) {
        char pin[512];
        shelf_net_data_path("pin.conf", pin, sizeof(pin));
        char * argv[] = { (char *) "/usr/bin/bt-agent", (char *) "-c",
                          (char *) "NoInputNoOutput", (char *) "-p", pin, NULL };
        shelf_net_spawn_daemon(argv);
    }
    shelf_log("bt: stack dbus=%d bluetoothd=%d obexd=%d builtin_agent=%d bt_agent=%d",
              shelf_proc_count("dbus-daemon"), shelf_proc_count("bluetoothd"),
              shelf_proc_count("obexd"), shelf_bt_dbus_agent_registered() ? 1 : 0,
              shelf_proc_count("bt-agent"));
}

/* BlueALSA registers its A2DP endpoints on the adapter's org.bluez.Media1
 * object, so it must only be started after hci0 exists and is powered on. */
static void bt_codec_append_args(char * argv[], int * argc,
                                 uint32_t mask, bool source)
{
    if (!(mask & SHELF_BT_CODEC_AAC)) {
        argv[(*argc)++] = (char *) "-c";
        argv[(*argc)++] = (char *) "-AAC";
    }
    struct {
        uint32_t bit;
        const char * name;
    } opt[] = {
        {SHELF_BT_CODEC_APTX, "aptX"},
        {SHELF_BT_CODEC_APTX_HD, "aptX-HD"},
        {SHELF_BT_CODEC_LDAC, "LDAC"},
    };
    for (size_t i = 0; i < sizeof(opt) / sizeof(opt[0]); i++) {
        if (mask & opt[i].bit) {
            argv[(*argc)++] = (char *) "-c";
            argv[(*argc)++] = (char *) opt[i].name;
        }
    }
    if (source && (mask & SHELF_BT_CODEC_SBC_XQ))
        argv[(*argc)++] = (char *) "--sbc-quality=xq";
    if (source && (mask & SHELF_BT_CODEC_LDAC))
        argv[(*argc)++] = (char *) "--ldac-abr";
}

static bool ensure_bluealsa(bool sink_profile)
{
    uint32_t codec_mask = shelf_bt_codec_mask(!sink_profile);
    bool restart = !g_bluealsa_managed || shelf_proc_count("bluealsad") == 0 ||
                   g_profile_sink != sink_profile ||
                   g_bluealsa_codec_mask != codec_mask;
    if (restart) {
        shelf_proc_kill_all("bluealsad");
        for (int i = 0; i < 20 && shelf_proc_count("bluealsad") > 0; i++)
            usleep(50000);
        char * argv[32];
        int argc = 0;
        argv[argc++] = (char *) "/usr/bin/bluealsad";
        argv[argc++] = (char *) "-p";
        argv[argc++] = (char *) (sink_profile ? "a2dp-sink" : "a2dp-source");
        bt_codec_append_args(argv, &argc, codec_mask, !sink_profile);
        argv[argc] = NULL;
        shelf_net_spawn_daemon(argv);
        g_profile_sink = sink_profile;
        g_bluealsa_codec_mask = codec_mask;
        g_bluealsa_managed = true;
        g_dac_softvol_pcm[0] = '\0';
        usleep(300000);
    }
    bool ready = false;
    for (int i = 0; i < 30; i++) {
        if (shelf_proc_count("bluealsad") > 0) {
            if (access("/usr/bin/bluealsactl", X_OK) == 0) {
                char * pargv[] = { (char *) "/usr/bin/bluealsactl", (char *) "list-pcms", NULL };
                if (run_cmd(pargv, NULL, 0, 800)) {
                    ready = true;
                    break;
                }
            } else {
                ready = true;
                break;
            }
        }
        usleep(100000);
    }
    shelf_log("bt: bluealsad %s profile=%s ready=%d", restart ? "started" : "running",
              sink_profile ? "sink" : "source", ready ? 1 : 0);
    return ready;
}

static bool bt_chip_up(void)
{
    bt_ensure_dirs();
    bt_store_pin_conf();
    shelf_net_prepare_wireless();
    bool dbus_restarted = ensure_single_dbus();

    if (access("/usr/sbin/rfkill", X_OK) == 0) {
        char * rf[] = { (char *) "/usr/sbin/rfkill", (char *) "unblock",
                        (char *) "bluetooth", NULL };
        run_cmd(rf, NULL, 0, 3000);
    }

    bool aic = shelf_net_variant_is_aic();
    if (access("/sys/class/bluetooth/hci0", F_OK) != 0) {
        if (aic) {
            char out[768] = "";
            char * argv[] = { (char *) "/bin/sh", (char *) "/usr/bin/bt_enable_aic.sh", NULL };
            bool ok = run_cmd(argv, out, sizeof(out), 30000);
            shelf_log("bt: aic chip script %s [%s]", ok ? "ok" : "fail", out);
            if (!ok) {
                char * dis[] = { (char *) "/bin/sh", (char *) "/usr/bin/bt_disable", NULL };
                run_cmd(dis, NULL, 0, 8000);
            }
        } else {
            char out[768] = "";
            char * argv[] = { (char *) "/bin/sh", (char *) "/usr/bin/bt_resume", NULL };
            bool ok = run_cmd(argv, out, sizeof(out), 30000);
            shelf_log("bt: bcm chip script %s [%s]", ok ? "ok" : "fail", out);
        }
        for (int i = 0; i < 80; i++) {
            if (access("/sys/class/bluetooth/hci0", F_OK) == 0) break;
            usleep(100000);
        }
    }
    if (access("/sys/class/bluetooth/hci0", F_OK) != 0) {
        shelf_log("bt: hci0 missing after chip bring-up");
        return false;
    }

    /* Ensure single D-Bus and running bluetoothd AFTER vendor bring-up scripts
     * (bt_resume/bt_enable_aic.sh may start or restart bluetoothd). */
    dbus_restarted = ensure_single_dbus() || dbus_restarted;
    if (dbus_restarted) {
        /* Existing daemons are bound to the old bus; restart them with the new
         * bus instead of leaving a stale bluetoothd/bluealsad behind. */
        shelf_proc_kill_all("bluetoothd");
        shelf_proc_kill_all("bluealsad");
        usleep(200000);
    }
    if (shelf_proc_count("bluetoothd") == 0) {
        char * argv[] = { (char *) "/usr/libexec/bluetooth/bluetoothd",
                          (char *) "-E", (char *) "-C", NULL };
        shelf_net_spawn_daemon(argv);
    }

    bool present = false, powered = false;
    for (int i = 0; i < 40; i++) {
        if (shelf_bt_dbus_adapter_state(&present, &powered) && present) break;
        usleep(100000);
    }

    if (!powered) {
        if (!shelf_bt_dbus_set_adapter_bool("Powered", true)) {
            char out[256] = "";
            if (access("/usr/bin/bt_enable", R_OK) == 0) {
                char * en[] = { (char *) "/bin/sh", (char *) "/usr/bin/bt_enable", NULL };
                run_cmd(en, out, sizeof(out), 6000);
            } else {
                char * on[] = { (char *) "/usr/bin/bt-adapter", (char *) "--set",
                                (char *) "Powered", (char *) "On", NULL };
                if (!run_cmd(on, out, sizeof(out), 4000)) {
                    char * alt[] = { (char *) "/usr/bin/bluetoothctl", (char *) "power",
                                     (char *) "on", NULL };
                    run_cmd(alt, out, sizeof(out), 4000);
                }
            }
            shelf_log("bt: fallback power on [%s]", out);
        }
        for (int i = 0; i < 20; i++) {
            if (shelf_bt_dbus_adapter_state(&present, &powered) && powered) break;
            usleep(100000);
        }
    }

    if (!shelf_bt_dbus_set_adapter_alias("Shelf")) {
        char * alias[] = { (char *) "/usr/bin/bt-adapter", (char *) "--set",
                           (char *) "Alias", (char *) "Shelf", NULL };
        run_cmd(alias, NULL, 0, 2000);
    }
    if (!shelf_bt_dbus_set_adapter_bool("Pairable", true)) {
        char * pair[] = { (char *) "/usr/bin/bt-adapter", (char *) "--set",
                          (char *) "Pairable", (char *) "On", NULL };
        run_cmd(pair, NULL, 0, 2000);
    }

    ensure_aux_daemons();
    shelf_log("bt: adapter present=%d powered=%d", present ? 1 : 0, powered ? 1 : 0);
    return access("/sys/class/bluetooth/hci0", F_OK) == 0 &&
           shelf_proc_count("bluetoothd") > 0 &&
           (!present || powered);
}

static void * bt_enable_thread(void * arg)
{
    (void) arg;
    bool want_dac = shelf_ui_bt_dac_pref();
    shelf_net_radio_lock();
    bool ok = bt_chip_up();
    bool audio_ok = ok && ensure_bluealsa(want_dac);
    bool dac_ok = false;
    if (ok && audio_ok && want_dac) {
        /* Register A2DP Sink ready for phone connections WITHOUT interrupting
         * any currently playing local music! bluealsa-aplay stays suspended
         * until a phone actually begins playback. */
        (void) shelf_bt_dbus_set_adapter_bool("Pairable", true);
        (void) shelf_bt_dbus_set_adapter_bool("Discoverable", true);
        (void) shelf_bt_dbus_set_adapter_alias("Shelf BT DAC");
        dac_ok = true;
    }
    shelf_net_radio_unlock();
    pthread_mutex_lock(&g_lock);
    g_st.busy = false;
    g_st.enabled = ok;
    g_st.dac_mode = dac_ok;
    g_st.dac_audio_suspended = dac_ok;
    if (dac_ok) {
        g_dac_suspend_ms = 0;
        g_dac_saw_nonplaying_since_suspend = true;
    }
    g_st.adapter_present = access("/sys/class/bluetooth/hci0", F_OK) == 0;
    if (ok) {
        shelf_net_write_file("/tmp/shelf-bt-enabled", "1\n");
        snprintf(g_st.message, sizeof(g_st.message), "%s",
                 dac_ok ? "蓝牙与蓝牙 DAC 已开启" :
                 audio_ok ? "蓝牙已开启" : "蓝牙已开启（音频服务异常）");
    } else {
        snprintf(g_st.message, sizeof(g_st.message), "蓝牙开启失败（检查射频/固件）");
    }
    g_st.seq++;
    pthread_mutex_unlock(&g_lock);
    shelf_log("bt: enable %s audio=%s dac=%s", ok ? "ok" : "failed",
              audio_ok ? "ok" : "fail", dac_ok ? "on" : "off");
    /* Auto-trigger initial device scan once Bluetooth is up. */
    if (ok) shelf_bt_scan();
    return NULL;
}

static bool start_dac_aplay(void)
{
    shelf_proc_kill_all("bluealsa-aplay");
    for (int i = 0; i < 15 && shelf_proc_count("bluealsa-aplay") > 0; i++)
        usleep(30000);
    /* BlueALSA 5 bluealsa-aplay has no --volume=software flag (passing it
     * exits immediately); soft-volume is applied via bluealsactl once the
     * sink PCM appears. */
    char * aplay[] = { (char *) "/usr/bin/bluealsa-aplay",
                       (char *) "--pcm-buffer-time=200000",
                       (char *) "--pcm-period-time=50000",
                       (char *) "00:00:00:00:00:00", NULL };
    bool ok = shelf_net_spawn_daemon(aplay);
    if (ok) {
        usleep(250000);
        ok = shelf_proc_count("bluealsa-aplay") > 0;
    }
    return ok;
}

static void stop_dac_route(void)
{
    shelf_proc_kill_all("bluealsa-aplay");
    for (int i = 0; i < 15 && shelf_proc_count("bluealsa-aplay") > 0; i++)
        usleep(25000);
}

static void bt_disconnect_mac(const char * mac)
{
    if (!mac || !mac[0]) return;
    if (!shelf_bt_dbus_device_disconnect(mac)) {
        char * argv[] = { (char *) "/usr/bin/bluetoothctl", (char *) "disconnect",
                          (char *) mac, NULL };
        run_cmd(argv, NULL, 0, 4000);
    }
    usleep(450000);
}

static void bt_reconnect_mac(const char * mac)
{
    if (!mac || !mac[0]) return;
    usleep(350000);
    if (!shelf_bt_dbus_device_pair_and_connect(mac, true)) {
        char * argv[] = { (char *) "/usr/bin/bluetoothctl", (char *) "connect",
                          (char *) mac, NULL };
        run_cmd(argv, NULL, 0, 12000);
    }
}

static void * bt_rehandshake_thread(void * arg)
{
    (void) arg;
    shelf_net_radio_lock();
    bool dac_mode = false;
    pthread_mutex_lock(&g_lock);
    dac_mode = g_st.dac_mode;
    pthread_mutex_unlock(&g_lock);

    bool had_conn = false;
    char prev_mac[18] = "", prev_name[65] = "";
    (void) query_connected_device(&had_conn, prev_mac, prev_name);
    if (had_conn && prev_mac[0]) {
        shelf_log("bt: codec re-handshake disconnecting %s", prev_mac);
        bt_disconnect_mac(prev_mac);
    }
    if (dac_mode) stop_dac_route();
    bool blue_ok = ensure_bluealsa(dac_mode);
    if (dac_mode && blue_ok && !g_st.dac_audio_suspended) {
        shelf_dlna_suspend_audio();
        shelf_airplay_suspend_audio();
        shelf_media_suspend_audio();
        shelf_audio_command("stop");
        usleep(250000);
        start_dac_aplay();
    }
    if (had_conn && prev_mac[0]) {
        shelf_log("bt: codec re-handshake reconnecting %s", prev_mac);
        bt_reconnect_mac(prev_mac);
    }
    shelf_net_radio_unlock();
    pthread_mutex_lock(&g_lock);
    g_st.busy = false;
    snprintf(g_st.message, sizeof(g_st.message),
             blue_ok ? "编解码器已更新并重新握手" : "编解码器更新失败");
    g_st.seq++;
    pthread_mutex_unlock(&g_lock);
    return NULL;
}

static void * bt_disable_thread(void * arg)
{
    (void) arg;
    shelf_net_radio_lock();
    stop_dac_route();
    shelf_audioc_state_t ast;
    if (shelf_audioc_read_state(&ast) && strcmp(ast.output, "bluetooth") == 0)
        shelf_audioc_command("set_output internal");
    shelf_bt_avrcp_set_dac_target("");
    (void) shelf_bt_dbus_set_adapter_bool("Discoverable", false);
    if (shelf_net_variant_is_aic()) {
        if (access("/usr/bin/bt_disable", R_OK) == 0) {
            char * off[] = { (char *) "/bin/sh", (char *) "/usr/bin/bt_disable", NULL };
            run_cmd(off, NULL, 0, 12000);
        }
        shelf_proc_kill_all("bluealsa-aplay");
        shelf_proc_kill_all("obexd");
        shelf_proc_kill_all("bluealsad");
        shelf_proc_kill_all("bt-agent");
        shelf_proc_kill_all("bluetoothd");
    } else {
        /* On Broadcom, keep bluetoothd alive and power down the adapter cleanly
         * via D-Bus / bt_disable so re-enabling works reliably without re-flashing. */
        bool pwr_off = shelf_bt_dbus_set_adapter_bool("Powered", false);
        if (!pwr_off && access("/usr/bin/bt_disable", R_OK) == 0) {
            char * off[] = { (char *) "/bin/sh", (char *) "/usr/bin/bt_disable", NULL };
            run_cmd(off, NULL, 0, 12000);
        }
        shelf_proc_kill_all("bluealsa-aplay");
        shelf_proc_kill_all("obexd");
        shelf_proc_kill_all("bluealsad");
    }
    unlink("/tmp/shelf-bt-enabled");
    g_profile_sink = false;
    g_bluealsa_managed = false;
    g_dac_softvol_pcm[0] = '\0';
    shelf_net_radio_unlock();

    pthread_mutex_lock(&g_lock);
    g_st.busy = false;
    g_st.enabled = false;
    g_st.dac_mode = false;
    g_st.dac_receiving = false;
    g_st.connected = false;
    g_st.audio_connected = false;
    g_st.transmit_active = false;
    g_st.conn_mac[0] = '\0';
    g_st.conn_name[0] = '\0';
    g_st.dac_mac[0] = '\0';
    g_st.message[0] = '\0';
    g_st.seq++;
    pthread_mutex_unlock(&g_lock);
    shelf_log("bt: disabled");
    return NULL;
}

static bool bt_mac_valid(const char * s)
{
    if (!s) return false;
    int count = 0;
    for (int i = 0; s[i]; i++) {
        if (s[i] == ':') count++;
        else if (!isxdigit((unsigned char) s[i])) return false;
    }
    return strlen(s) == 17 && count == 5;
}

static void mac_from_path(const char * path, char * out, size_t cap)
{
    out[0] = '\0';
    const char * p = strstr(path, "/dev_");
    if (!p) return;
    p += 5;
    char hex[13];
    int n = 0;
    while (*p && *p != '/' && n < 12 && isxdigit((unsigned char) *p)) hex[n++] = *p++;
    if (n != 12) return;
    snprintf(out, cap, "%c%c:%c%c:%c%c:%c%c:%c%c:%c%c",
             hex[0], hex[1], hex[2], hex[3], hex[4], hex[5],
             hex[6], hex[7], hex[8], hex[9], hex[10], hex[11]);
    for (char * q = out; *q; q++) *q = (char) toupper((unsigned char) *q);
}

static void strip_ansi(char * s)
{
    if (!s) return;
    char * r = s, * w = s;
    while (*r) {
        if (*r == '\x1b' && r[1] == '[') {
            r += 2;
            while (*r && !(*r >= '@' && *r <= '~')) r++;
            if (*r) r++;
        } else {
            *w++ = *r++;
        }
    }
    *w = '\0';
}

static void parse_connected(const char * text, bool * connected, char * mac, char * name)
{
    if (connected) *connected = false;
    if (mac) mac[0] = '\0';
    if (name) name[0] = '\0';
    if (!text) return;
    const char * line = text;
    while (line && *line) {
        const char * end = strchr(line, '\n');
        size_t len = end ? (size_t) (end - line) : strlen(line);
        char buf[256];
        if (len >= sizeof(buf)) len = sizeof(buf) - 1;
        memcpy(buf, line, len);
        buf[len] = '\0';
        strip_ansi(buf);
        char * p = strstr(buf, "Device ");
        if (p) {
            p += 7;
            char macbuf[18];
            if (strlen(p) >= 17) {
                memcpy(macbuf, p, 17);
                macbuf[17] = '\0';
                if (bt_mac_valid(macbuf)) {
                    if (connected) *connected = true;
                    if (mac) snprintf(mac, 18, "%s", macbuf);
                    if (name) {
                        const char * nm = p + 17;
                        while (*nm == ' ') nm++;
                        snprintf(name, 65, "%s", nm);
                    }
                    return;
                }
            }
        }
        line = end ? end + 1 : NULL;
    }
}

typedef struct {
    bool connected;
    char mac[18];
    char name[65];
} dbus_conn_probe_t;

static void dbus_conn_probe_cb(const char * mac, const char * name,
                               bool paired, bool connected, int rssi, void * user)
{
    (void) paired; (void) rssi;
    dbus_conn_probe_t * p = (dbus_conn_probe_t *) user;
    if (!connected) return;
    if (!p->connected) {
        p->connected = true;
        snprintf(p->mac, sizeof(p->mac), "%s", mac ? mac : "");
        snprintf(p->name, sizeof(p->name), "%s", name ? name : "");
    }
}

static bool query_connected_device(bool * connected, char mac[18], char name[65])
{
    if (connected) *connected = false;
    if (mac) mac[0] = '\0';
    if (name) name[0] = '\0';

    dbus_conn_probe_t probe;
    memset(&probe, 0, sizeof(probe));
    if (shelf_bt_dbus_list_devices(dbus_conn_probe_cb, &probe, true)) {
        if (connected) *connected = probe.connected;
        if (mac) snprintf(mac, 18, "%s", probe.mac);
        if (name) snprintf(name, 65, "%s", probe.name);
        return true;
    }

    char conn_out[512] = "";
    char * cargv[] = { (char *) "/usr/bin/bluetoothctl", (char *) "devices",
                       (char *) "Connected", NULL };
    if (run_cmd(cargv, conn_out, sizeof(conn_out), 800)) {
        parse_connected(conn_out, connected, mac, name);
        return true;
    }
    return false;
}

static void monitor_poll_once(void)
{
    bool enabled, dac_mode;
    pthread_mutex_lock(&g_lock);
    enabled = g_st.enabled;
    dac_mode = g_st.dac_mode;
    pthread_mutex_unlock(&g_lock);
    if (!enabled && !dac_mode) return;

    bool connected = false;
    char cmac[18] = "", cname[65] = "";
    (void) query_connected_device(&connected, cmac, cname);

    bool audio_connected = false;
    char audio_mac[18] = "";
    bool dac_receiving = false;
    char dac_mac[18] = "";
    char dac_pcm_path[256] = "";
    if (shelf_proc_count("bluealsad") > 0) {
        char pcm_out[2048] = "";
        char * pargv[] = { (char *) "/usr/bin/bluealsactl", (char *) "list-pcms", NULL };
        if (run_cmd(pargv, pcm_out, sizeof(pcm_out), 800)) {
            const char * line = pcm_out;
            while (line && *line) {
                const char * end = strchr(line, '\n');
                size_t len = end ? (size_t) (end - line) : strlen(line);
                char buf[256];
                if (len >= sizeof(buf)) len = sizeof(buf) - 1;
                memcpy(buf, line, len);
                buf[len] = '\0';
                while (len > 0 && (buf[len - 1] == '\r' || buf[len - 1] == ' '))
                    buf[--len] = '\0';
                if (strstr(buf, "/a2dpsrc/sink")) {
                    audio_connected = true;
                    if (!audio_mac[0]) mac_from_path(buf, audio_mac, sizeof(audio_mac));
                } else if (strstr(buf, "/a2dpsnk/source")) {
                    dac_receiving = true;
                    if (!dac_mac[0]) mac_from_path(buf, dac_mac, sizeof(dac_mac));
                    if (!dac_pcm_path[0]) snprintf(dac_pcm_path, sizeof(dac_pcm_path), "%s", buf);
                }
                line = end ? end + 1 : NULL;
            }
        }
    }
    if (dac_mode && dac_receiving && dac_pcm_path[0] &&
        strcmp(dac_pcm_path, g_dac_softvol_pcm) != 0) {
        /* Enable BlueALSA software volume on the sink PCM so phone volume
         * controls work on R1 (which lacks an ALSA "Master" control). */
        char * sv[] = { (char *) "/usr/bin/bluealsactl", (char *) "soft-volume",
                        dac_pcm_path, (char *) "on", NULL };
        if (run_cmd(sv, NULL, 0, 1200)) {
            snprintf(g_dac_softvol_pcm, sizeof(g_dac_softvol_pcm), "%s", dac_pcm_path);
            shelf_log("bt: enabled soft-volume on %s", dac_pcm_path);
        }
    } else if (!dac_receiving) {
        g_dac_softvol_pcm[0] = '\0';
    }
    if (dac_receiving && dac_mac[0] && cmac[0] && strcasecmp(cmac, dac_mac) == 0 && cname[0])
        snprintf(audio_mac, sizeof(audio_mac), "%s", dac_mac);
    if (audio_connected && audio_mac[0] && cmac[0] && strcasecmp(cmac, audio_mac) == 0 && cname[0])
        ;
    else if (audio_connected && audio_mac[0] && !cname[0]) {
        snprintf(cmac, sizeof(cmac), "%s", audio_mac);
    }

    char dac_target[18] = "";
    if (dac_mode) snprintf(dac_target, sizeof(dac_target), "%s", dac_mac[0] ? dac_mac : cmac);
    shelf_bt_avrcp_set_dac_target(dac_target);

    /* Zero-contention ALSA handoff & watchdog for Bluetooth DAC audio. */
    bool is_busy = false, suspended = false;
    pthread_mutex_lock(&g_lock);
    is_busy = g_st.busy;
    suspended = g_st.dac_audio_suspended;
    pthread_mutex_unlock(&g_lock);
    if (dac_mode && !is_busy) {
        shelf_bt_remote_t rem;
        shelf_bt_avrcp_get_remote(&rem);
        bool phone_playing = rem.available && strcmp(rem.status, "playing") == 0;
        if (suspended) {
            if (!phone_playing || (!dac_receiving && g_dac_prev_receiving))
                g_dac_saw_nonplaying_since_suspend = true;
            shelf_audio_state_t lst;
            bool local_stopped = !shelf_audio_read_state(&lst) ||
                                 lst.state == SHELF_AUDIO_STOPPED;
            uint64_t since = g_dac_suspend_ms ? (bt_mono_ms() - g_dac_suspend_ms) : 999999ull;
            bool bt_started = (phone_playing &&
                               (g_dac_saw_nonplaying_since_suspend || local_stopped ||
                                (dac_receiving && !g_dac_prev_receiving))) ||
                              (g_dac_suspend_ms == 0 && dac_receiving);
            if (since > 1800 && bt_started) {
                shelf_log("bt: phone started playback, reclaiming audio for BT DAC");
                shelf_dlna_suspend_audio();
                shelf_airplay_suspend_audio();
                shelf_media_suspend_audio();
                shelf_audio_command("stop");
                usleep(250000);
                start_dac_aplay();
                pthread_mutex_lock(&g_lock);
                g_st.dac_audio_suspended = false;
                g_st.seq++;
                pthread_mutex_unlock(&g_lock);
            }
        } else if (dac_receiving && shelf_proc_count("bluealsa-aplay") == 0) {
            /* Watchdog: respawn bluealsa-aplay if it exited unexpectedly. */
            shelf_audio_state_t lst;
            if (!shelf_audio_read_state(&lst) || lst.state != SHELF_AUDIO_PLAYING) {
                shelf_log("bt: watchdog respawning bluealsa-aplay");
                shelf_dlna_suspend_audio();
                shelf_airplay_suspend_audio();
                shelf_media_suspend_audio();
                shelf_audio_command("stop");
                usleep(200000);
                start_dac_aplay();
            }
        }
    }
    g_dac_prev_receiving = dac_receiving;

    shelf_audioc_state_t ast;
    bool aud_ok = shelf_audioc_read_state(&ast);
    bool tx_pref;
    pthread_mutex_lock(&g_lock);
    tx_pref = g_st.transmit_enabled;
    pthread_mutex_unlock(&g_lock);
    bool tx_active = !dac_mode && audio_connected && aud_ok &&
                     strcmp(ast.output, "bluetooth") == 0;
    if (tx_pref && !dac_mode && audio_connected && aud_ok && !tx_active)
        shelf_audioc_command("set_output bluetooth");

    pthread_mutex_lock(&g_lock);
    bool changed = g_st.connected != connected || g_st.audio_connected != audio_connected ||
                   g_st.dac_receiving != dac_receiving ||
                   g_st.transmit_active != tx_active ||
                   strcmp(g_st.conn_mac, cmac) != 0 || strcmp(g_st.conn_name, cname) != 0 ||
                   strcmp(g_st.dac_mac, dac_mac) != 0;
    g_st.adapter_present = access("/sys/class/bluetooth/hci0", F_OK) == 0;
    g_st.connected = connected;
    g_st.audio_connected = audio_connected;
    g_st.dac_receiving = dac_receiving;
    g_st.transmit_active = tx_active;
    snprintf(g_st.conn_mac, sizeof(g_st.conn_mac), "%s", audio_connected && audio_mac[0] ? audio_mac : cmac);
    snprintf(g_st.conn_name, sizeof(g_st.conn_name), "%s", cname);
    snprintf(g_st.dac_mac, sizeof(g_st.dac_mac), "%s", dac_mac);
    for (int i = 0; i < g_st.dev_count; i++) {
        bool c = connected && strcasecmp(g_st.devs[i].mac, cmac) == 0;
        if (g_st.devs[i].connected != c) {
            g_st.devs[i].connected = c;
            changed = true;
        }
    }
    if (changed) g_st.seq++;
    pthread_mutex_unlock(&g_lock);
}

static void * monitor_thread(void * arg)
{
    (void) arg;
    for (;;) {
        usleep(800000);
        if (!g_inited) continue;
#ifdef HOST_PREVIEW
        if (g_preview_mode) continue;
#endif
        monitor_poll_once();
    }
    return NULL;
}

void shelf_bt_init(void)
{
    bool first = false;
    pthread_mutex_lock(&g_lock);
    if (!g_inited) {
        memset(&g_st, 0, sizeof(g_st));
        g_inited = true;
        first = true;
    }
    pthread_mutex_unlock(&g_lock);
    if (first) {
#ifndef HOST_PREVIEW
        char path[512], txt[16] = "";
        shelf_net_data_path("bt_tx.cfg", path, sizeof(path));
        if (shelf_net_read_text(path, txt, sizeof(txt)))
            g_st.transmit_enabled = txt[0] == '1';
#endif
        shelf_bt_avrcp_init();
    }
    if (!g_monitor_started) {
        if (pthread_create(&g_monitor, NULL, monitor_thread, NULL) == 0) {
            pthread_detach(g_monitor);
            g_monitor_started = true;
        }
    }
#ifndef HOST_PREVIEW
    if (first && shelf_ui_bt_remember_state() && shelf_ui_bt_enabled_pref()) {
        shelf_bt_set_enabled(true);
    }
#endif
}

void shelf_bt_poll(void)
{
    if (!g_inited) return;
    /* Sysfs check is cheap and catches controller detach. */
    pthread_mutex_lock(&g_lock);
#ifdef HOST_PREVIEW
    if (g_preview_mode) {
        pthread_mutex_unlock(&g_lock);
        return;
    }
#endif
    bool adapter = access("/sys/class/bluetooth/hci0", F_OK) == 0;
    if (g_st.adapter_present != adapter) {
        g_st.adapter_present = adapter;
        g_st.seq++;
    }
    pthread_mutex_unlock(&g_lock);
}

void shelf_bt_get_state(shelf_bt_state_t * out)
{
    if (!out) return;
    pthread_mutex_lock(&g_lock);
    *out = g_st;
    pthread_mutex_unlock(&g_lock);
#ifndef HOST_PREVIEW
    shelf_bt_remote_t rem;
    shelf_bt_avrcp_get_remote(&rem);
    out->dac_phone_control = rem.available;
    snprintf(out->dac_status, sizeof(out->dac_status), "%s", rem.status);
    snprintf(out->dac_title, sizeof(out->dac_title), "%s", rem.title);
    snprintf(out->dac_artist, sizeof(out->dac_artist), "%s", rem.artist);
    snprintf(out->dac_album, sizeof(out->dac_album), "%s", rem.album);
    snprintf(out->dac_lyric, sizeof(out->dac_lyric), "%s", rem.lyric);
    out->dac_duration_ms = rem.duration_ms;
    out->dac_position_ms = rem.position_ms;
    snprintf(out->dac_art_path, sizeof(out->dac_art_path), "%s", rem.art_path);
#endif
}

void shelf_bt_dac_control(int direction)
{
    shelf_bt_avrcp_control_phone(direction);
}

void shelf_bt_dac_suspend_audio(void)
{
    bool was_dac = false;
    pthread_mutex_lock(&g_lock);
    was_dac = g_st.dac_mode;
    if (was_dac) {
        g_st.dac_audio_suspended = true;
        g_dac_suspend_ms = bt_mono_ms();
        g_dac_saw_nonplaying_since_suspend = false;
        g_st.seq++;
    }
    pthread_mutex_unlock(&g_lock);
    if (!was_dac) return;
    /* Explicitly send AVRCP Pause (2) and release ALSA hw:0,0 synchronously
     * so local shelf-audiod playback opens cleanly without contention. */
    shelf_bt_avrcp_control_phone(2);
#ifndef HOST_PREVIEW
    stop_dac_route();
#endif
    shelf_log("bt: suspended BT DAC audio for local playback");
}

static void * bt_dac_resume_audio_thread(void * arg)
{
    (void) arg;
    shelf_dlna_suspend_audio();
    shelf_airplay_suspend_audio();
    shelf_media_suspend_audio();
    shelf_audio_command("stop");
    usleep(250000);
    bool want = false;
    pthread_mutex_lock(&g_lock);
    want = g_st.dac_mode && g_st.enabled;
    pthread_mutex_unlock(&g_lock);
    if (want) {
#ifndef HOST_PREVIEW
        start_dac_aplay();
#endif
        pthread_mutex_lock(&g_lock);
        g_st.dac_audio_suspended = false;
        g_st.seq++;
        pthread_mutex_unlock(&g_lock);
        shelf_log("bt: resumed BT DAC audio");
    }
    return NULL;
}

void shelf_bt_dac_resume_audio(void)
{
    pthread_mutex_lock(&g_lock);
    bool need = g_st.dac_mode && g_st.enabled && g_st.dac_audio_suspended;
    pthread_mutex_unlock(&g_lock);
    if (!need) return;
    pthread_t th;
    if (pthread_create(&th, NULL, bt_dac_resume_audio_thread, NULL) == 0)
        pthread_detach(th);
}

void shelf_bt_post_avrcp_action(int action)
{
    shelf_bt_avrcp_post_action(action);
}

bool shelf_bt_take_avrcp_action(int * action)
{
    return shelf_bt_avrcp_take_action(action);
}

void shelf_bt_set_transmit(bool enabled)
{
    if (!g_inited) shelf_bt_init();
    pthread_mutex_lock(&g_lock);
    if (enabled && (!g_st.enabled || g_st.dac_mode || g_st.busy)) {
        snprintf(g_st.message, sizeof(g_st.message), "%s",
                 g_st.busy ? "请稍候…" :
                 g_st.dac_mode ? "蓝牙 DAC 模式中不可开启蓝牙发射" :
                                 "请先开启蓝牙");
        g_st.seq++;
        pthread_mutex_unlock(&g_lock);
        return;
    }
    g_st.transmit_enabled = enabled;
    snprintf(g_st.message, sizeof(g_st.message), "%s",
             enabled ? "蓝牙发射已开启" : "蓝牙发射已关闭");
    g_st.seq++;
    pthread_mutex_unlock(&g_lock);

    char path[512];
    shelf_net_data_path("bt_tx.cfg", path, sizeof(path));
    shelf_net_write_file(path, enabled ? "1\n" : "0\n");

    shelf_audioc_state_t ast;
    bool aud_ok = shelf_audioc_read_state(&ast);
    if (!enabled) {
        if (aud_ok && strcmp(ast.output, "bluetooth") == 0)
            shelf_audioc_command("set_output internal");
    } else {
        pthread_mutex_lock(&g_lock);
        bool connected = g_st.audio_connected;
        pthread_mutex_unlock(&g_lock);
        if (connected && !(aud_ok && strcmp(ast.output, "bluetooth") == 0))
            shelf_audioc_command("set_output bluetooth");
        else if (!connected) {
            pthread_mutex_lock(&g_lock);
            snprintf(g_st.message, sizeof(g_st.message), "蓝牙发射已开启 · 等待连接音频设备");
            g_st.seq++;
            pthread_mutex_unlock(&g_lock);
        }
    }
}

void shelf_bt_set_enabled(bool enabled)
{
    if (!g_inited) shelf_bt_init();
    shelf_ui_set_bt_enabled_pref(enabled);
    pthread_mutex_lock(&g_lock);
    if (g_st.busy) {
        pthread_mutex_unlock(&g_lock);
        return;
    }
    g_st.busy = true;
    snprintf(g_st.message, sizeof(g_st.message), "%s", enabled ? "正在开启蓝牙…" : "正在关闭蓝牙…");
    g_st.seq++;
    pthread_mutex_unlock(&g_lock);
    pthread_t th;
    if (pthread_create(&th, NULL, enabled ? bt_enable_thread : bt_disable_thread, NULL) == 0)
        pthread_detach(th);
    else {
        pthread_mutex_lock(&g_lock);
        g_st.busy = false;
        pthread_mutex_unlock(&g_lock);
    }
}

static int dev_index_by_mac(const char * mac)
{
    for (int i = 0; i < g_st.dev_count; i++)
        if (strcasecmp(g_st.devs[i].mac, mac) == 0) return i;
    return -1;
}

static void merge_device(const char * mac, const char * name, bool paired,
                         bool connected, int rssi)
{
    if (!bt_mac_valid(mac)) return;
    int idx = dev_index_by_mac(mac);
    if (idx < 0) {
        if (g_st.dev_count >= SHELF_BT_MAX_DEV) return;
        idx = g_st.dev_count++;
        memset(&g_st.devs[idx], 0, sizeof(g_st.devs[idx]));
        snprintf(g_st.devs[idx].mac, sizeof(g_st.devs[idx].mac), "%s", mac);
        g_st.devs[idx].rssi = -127;
    }
    shelf_bt_dev_t * d = &g_st.devs[idx];
    if (name && name[0] && (!d->name[0] || strcmp(d->name, mac) == 0))
        snprintf(d->name, sizeof(d->name), "%s", name);
    if (paired) d->paired = true;
    if (connected) d->connected = true;
    if (rssi > -127 && rssi > d->rssi) d->rssi = rssi;
}

static void parse_scan_output(const char * text)
{
    if (!text) return;
    const char * line = text;
    while (line && *line) {
        const char * end = strchr(line, '\n');
        size_t len = end ? (size_t) (end - line) : strlen(line);
        char buf[256];
        if (len >= sizeof(buf)) len = sizeof(buf) - 1;
        memcpy(buf, line, len);
        buf[len] = '\0';
        strip_ansi(buf);
        char * dev = strstr(buf, "Device ");
        if (dev) {
            dev += 7;
            if (strlen(dev) >= 17) {
                char mac[18];
                memcpy(mac, dev, 17);
                mac[17] = '\0';
                if (bt_mac_valid(mac)) {
                    const char * name = dev + 17;
                    while (*name == ' ') name++;
                    if (strncmp(name, "Name: ", 6) == 0) name += 6;
                    else if (strncmp(name, "RSSI: ", 6) == 0) name = "";
                    merge_device(mac, name, false, false, -127);
                }
            }
        }
        char * rssi = strstr(buf, "RSSI: ");
        if (rssi) {
            rssi += 6;
            char * devp = strstr(buf, "Device ");
            if (devp && strlen(devp + 7) >= 17) {
                char mac[18];
                memcpy(mac, devp + 7, 17);
                mac[17] = '\0';
                if (bt_mac_valid(mac)) merge_device(mac, "", false, false, atoi(rssi));
            }
        }
        line = end ? end + 1 : NULL;
    }
}

static void parse_paired_list(const char * text)
{
    if (!text) return;
    const char * line = text;
    while (line && *line) {
        const char * end = strchr(line, '\n');
        size_t len = end ? (size_t) (end - line) : strlen(line);
        char buf[256];
        if (len >= sizeof(buf)) len = sizeof(buf) - 1;
        memcpy(buf, line, len);
        buf[len] = '\0';
        strip_ansi(buf);
        /* bt-device -l lines look like "Name (AA:BB:CC:DD:EE:FF)" */
        for (const char * p = buf; *p; p++) {
            if (p > buf && p[-1] == '(' && strlen(p) >= 17) {
                char mac[18];
                memcpy(mac, p, 17);
                mac[17] = '\0';
                if (bt_mac_valid(mac)) {
                    char name[65] = "";
                    size_t n = (size_t) (p - buf - 1);
                    if (n >= sizeof(name)) n = sizeof(name) - 1;
                    if (n > 0 && buf[n - 1] == ' ') n--;
                    memcpy(name, buf, n);
                    name[n] = '\0';
                    merge_device(mac, name, true, false, -127);
                    break;
                }
            }
        }
        line = end ? end + 1 : NULL;
    }
}

static int dev_sort_cmp(const void * a, const void * b)
{
    const shelf_bt_dev_t * x = (const shelf_bt_dev_t *) a;
    const shelf_bt_dev_t * y = (const shelf_bt_dev_t *) b;
    if (x->connected != y->connected) return x->connected ? -1 : 1;
    if (x->paired != y->paired) return x->paired ? -1 : 1;
    if (x->rssi != y->rssi) return x->rssi > y->rssi ? -1 : 1;
    return strcasecmp(x->name[0] ? x->name : x->mac, y->name[0] ? y->name : y->mac);
}

static void dbus_scan_dev_cb(const char * mac, const char * name,
                             bool paired, bool connected, int rssi, void * user)
{
    (void) user;
    pthread_mutex_lock(&g_lock);
    merge_device(mac, name, paired, connected, rssi);
    pthread_mutex_unlock(&g_lock);
}

static void * bt_scan_thread(void * arg)
{
    (void) arg;
    pthread_mutex_lock(&g_lock);
    bool enabled = g_st.enabled;
    pthread_mutex_unlock(&g_lock);
    if (!enabled) {
        pthread_mutex_lock(&g_lock);
        g_st.busy = false;
        g_st.scanning = false;
        snprintf(g_st.message, sizeof(g_st.message), "请先开启蓝牙");
        g_st.seq++;
        pthread_mutex_unlock(&g_lock);
        return NULL;
    }
    shelf_net_radio_lock();
    shelf_bt_dev_t old[SHELF_BT_MAX_DEV];
    int old_count;
    pthread_mutex_lock(&g_lock);
    memcpy(old, g_st.devs, sizeof(old));
    old_count = g_st.dev_count;
    g_st.dev_count = 0;
    memset(g_st.devs, 0, sizeof(g_st.devs));
    pthread_mutex_unlock(&g_lock);

    bool dbus_ok = shelf_bt_avrcp_scan(6500, dbus_scan_dev_cb, NULL);
    char out[8192] = "";
    char paired[4096] = "";
    char conn[2048] = "";
    if (!dbus_ok) {
        char * scan[] = { (char *) "/bin/sh", (char *) "-c",
                          (char *) "(printf 'scan bredr\\n'; sleep 7; printf 'scan off\\nquit\\n') | /usr/bin/bluetoothctl",
                          NULL };
        run_cmd(scan, out, sizeof(out), 10000);
        char * pl[] = { (char *) "/usr/bin/bt-device", (char *) "-l", NULL };
        run_cmd(pl, paired, sizeof(paired), 3000);
        char * cl[] = { (char *) "/usr/bin/bluetoothctl", (char *) "devices",
                        (char *) "Connected", NULL };
        run_cmd(cl, conn, sizeof(conn), 2000);
    }

    pthread_mutex_lock(&g_lock);
    for (int i = 0; i < old_count; i++) {
        if (old[i].paired || old[i].connected)
            merge_device(old[i].mac, old[i].name, old[i].paired, old[i].connected, old[i].rssi);
    }
    if (!dbus_ok) {
        parse_scan_output(out);
        parse_paired_list(paired);
        bool conn_any = false;
        char cmac[18] = "", cname[65] = "";
        parse_connected(conn, &conn_any, cmac, cname);
        if (conn_any) merge_device(cmac, cname, true, true, -127);
    }
    qsort(g_st.devs, (size_t) g_st.dev_count, sizeof(g_st.devs[0]), dev_sort_cmp);
    g_st.scanning = false;
    g_st.busy = false;
    int found = g_st.dev_count;
    snprintf(g_st.message, sizeof(g_st.message), "扫到 %d 台设备", found);
    g_st.seq++;
    pthread_mutex_unlock(&g_lock);
    shelf_net_radio_unlock();
    shelf_log("bt: scan done (%s), %d devices", dbus_ok ? "dbus" : "cli", found);
    return NULL;
}

void shelf_bt_scan(void)
{
    if (!g_inited) shelf_bt_init();
    pthread_mutex_lock(&g_lock);
    if (g_st.busy) {
        pthread_mutex_unlock(&g_lock);
        return;
    }
    g_st.busy = true;
    g_st.scanning = true;
    snprintf(g_st.message, sizeof(g_st.message), "正在扫描蓝牙设备…");
    g_st.seq++;
    pthread_mutex_unlock(&g_lock);
    pthread_t th;
    if (pthread_create(&th, NULL, bt_scan_thread, NULL) == 0) pthread_detach(th);
    else {
        pthread_mutex_lock(&g_lock);
        g_st.busy = false;
        g_st.scanning = false;
        pthread_mutex_unlock(&g_lock);
    }
}

static void refresh_connected_from_cmd(void)
{
    bool connected = false;
    char mac[18] = "", name[65] = "";
    (void) query_connected_device(&connected, mac, name);
    pthread_mutex_lock(&g_lock);
    g_st.connected = connected;
    if (connected) {
        snprintf(g_st.conn_mac, sizeof(g_st.conn_mac), "%s", mac);
        snprintf(g_st.conn_name, sizeof(g_st.conn_name), "%s", name);
    } else {
        g_st.conn_mac[0] = '\0';
        g_st.conn_name[0] = '\0';
        g_st.audio_connected = false;
    }
    for (int i = 0; i < g_st.dev_count; i++) {
        bool c = connected && strcasecmp(g_st.devs[i].mac, mac) == 0;
        g_st.devs[i].connected = c;
        if (c) g_st.devs[i].paired = true;
    }
    pthread_mutex_unlock(&g_lock);
}

static void * bt_action_thread(void * arg)
{
    char * mac = (char *) arg;
    shelf_net_radio_lock();
    bool connected = false, paired = false, tx_pref = false, dac_mode = false;
    pthread_mutex_lock(&g_lock);
    int idx = dev_index_by_mac(mac);
    if (idx >= 0) {
        connected = g_st.devs[idx].connected;
        paired = g_st.devs[idx].paired;
    }
    tx_pref = g_st.transmit_enabled;
    dac_mode = g_st.dac_mode;
    pthread_mutex_unlock(&g_lock);

    char out[1024] = "";
    bool was_disconnect = connected;
    if (connected) {
        set_message("正在断开…");
        if (!shelf_bt_dbus_device_disconnect(mac)) {
            char * argv[] = { (char *) "/usr/bin/bluetoothctl", (char *) "disconnect", mac, NULL };
            run_cmd(argv, out, sizeof(out), 6000);
        }
    } else {
        /* Keep active profile (a2dp-sink in DAC mode, a2dp-source otherwise). */
        ensure_bluealsa(dac_mode);

        bool known_paired = false, known_conn = false;
        if (!shelf_bt_dbus_device_known(mac, &known_paired, &known_conn)) {
            set_message("正在搜索设备…");
            shelf_log("bt: %s missing from BlueZ cache, rediscovering via BR/EDR", mac);
            (void) shelf_bt_dbus_rediscover_device(mac, 8000);
        } else {
            paired = paired || known_paired;
        }

        set_message(paired ? "正在连接…" : "正在配对并连接…");
        bool ok = shelf_bt_dbus_device_pair_and_connect(mac, paired);
        if (!ok) {
            if (!paired) {
                char * pair[] = { (char *) "/usr/bin/bluetoothctl", (char *) "pair", mac, NULL };
                run_cmd(pair, out, sizeof(out), 25000);
            }
            char * trust[] = { (char *) "/usr/bin/bluetoothctl", (char *) "trust", mac, NULL };
            run_cmd(trust, out, sizeof(out), 3000);
            char * conn[] = { (char *) "/usr/bin/bluetoothctl", (char *) "connect", mac, NULL };
            ok = run_cmd(conn, out, sizeof(out), 20000);
            if (!ok && access("/usr/bin/bt-device", X_OK) == 0) {
                char * alt[] = { (char *) "/usr/bin/bt-device", (char *) "-c", mac, NULL };
                ok = run_cmd(alt, out, sizeof(out), 20000);
            }
        }
        (void) ok;
    }

    usleep(500000);
    bool real_paired = paired, real_conn = false;
    bool known_after = shelf_bt_dbus_device_known(mac, &real_paired, &real_conn);
    refresh_connected_from_cmd();

    if (!was_disconnect && (real_conn || (g_st.connected && strcasecmp(g_st.conn_mac, mac) == 0))) {
        /* Wait briefly for BlueALSA to expose /a2dpsrc/sink so output switch succeeds. */
        for (int w = 0; w < 10; w++) {
            monitor_poll_once();
            pthread_mutex_lock(&g_lock);
            bool audio_up = g_st.audio_connected;
            pthread_mutex_unlock(&g_lock);
            if (audio_up) break;
            usleep(200000);
        }
        if (tx_pref && !dac_mode) shelf_audioc_command("set_output bluetooth");
    }

    pthread_mutex_lock(&g_lock);
    bool now_connected = known_after ? real_conn
                                     : (g_st.connected && strcasecmp(g_st.conn_mac, mac) == 0);
    int i = dev_index_by_mac(mac);
    if (i >= 0) {
        if (known_after) g_st.devs[i].paired = real_paired;
        else if (now_connected) g_st.devs[i].paired = true;
        g_st.devs[i].connected = now_connected;
        if (was_disconnect) {
            snprintf(g_st.message, sizeof(g_st.message), "%s",
                     now_connected ? "断开失败" : "已断开连接");
        } else if (now_connected) {
            snprintf(g_st.message, sizeof(g_st.message), "已连接 %s",
                     g_st.devs[i].name[0] ? g_st.devs[i].name : mac);
        } else {
            snprintf(g_st.message, sizeof(g_st.message), "连接失败，请确认设备处于可配对/开机状态");
        }
    }
    g_st.busy = false;
    g_st.seq++;
    pthread_mutex_unlock(&g_lock);
    shelf_net_radio_unlock();
    free(mac);
    return NULL;
}

void shelf_bt_device_action(const char * mac)
{
    if (!mac || !bt_mac_valid(mac)) return;
    if (!g_inited) shelf_bt_init();
    pthread_mutex_lock(&g_lock);
    if (g_st.busy || !g_st.enabled) {
        snprintf(g_st.message, sizeof(g_st.message), "请先开启蓝牙");
        g_st.seq++;
        pthread_mutex_unlock(&g_lock);
        return;
    }
    g_st.busy = true;
    snprintf(g_st.message, sizeof(g_st.message), "正在处理…");
    g_st.seq++;
    pthread_mutex_unlock(&g_lock);
    pthread_t th;
    char * copy = strdup(mac);
    if (!copy) {
        pthread_mutex_lock(&g_lock);
        g_st.busy = false;
        pthread_mutex_unlock(&g_lock);
        return;
    }
    if (pthread_create(&th, NULL, bt_action_thread, copy) == 0) pthread_detach(th);
    else {
        free(copy);
        pthread_mutex_lock(&g_lock);
        g_st.busy = false;
        pthread_mutex_unlock(&g_lock);
    }
}

static void * bt_remove_thread(void * arg)
{
    char * mac = (char *) arg;
    if (!shelf_bt_dbus_device_remove(mac)) {
        char out[512] = "";
        char * argv[] = { (char *) "/usr/bin/bluetoothctl", (char *) "remove", mac, NULL };
        run_cmd(argv, out, sizeof(out), 5000);
    }
    pthread_mutex_lock(&g_lock);
    int idx = dev_index_by_mac(mac);
    if (idx >= 0) {
        for (int i = idx; i + 1 < g_st.dev_count; i++) g_st.devs[i] = g_st.devs[i + 1];
        g_st.dev_count--;
    }
    if (strcasecmp(g_st.conn_mac, mac) == 0) {
        g_st.connected = false;
        g_st.audio_connected = false;
        g_st.conn_mac[0] = '\0';
        g_st.conn_name[0] = '\0';
    }
    g_st.busy = false;
    snprintf(g_st.message, sizeof(g_st.message), "已移除设备");
    g_st.seq++;
    pthread_mutex_unlock(&g_lock);
    free(mac);
    return NULL;
}

void shelf_bt_remove_device(const char * mac)
{
    if (!mac || !bt_mac_valid(mac)) return;
    pthread_mutex_lock(&g_lock);
    if (g_st.busy) {
        pthread_mutex_unlock(&g_lock);
        return;
    }
    g_st.busy = true;
    pthread_mutex_unlock(&g_lock);
    char * copy = strdup(mac);
    pthread_t th;
    if (copy && pthread_create(&th, NULL, bt_remove_thread, copy) == 0) pthread_detach(th);
    else {
        free(copy);
        pthread_mutex_lock(&g_lock);
        g_st.busy = false;
        pthread_mutex_unlock(&g_lock);
    }
}

static void * bt_dac_thread(void * arg)
{
    bool enable = (int) (intptr_t) arg != 0;
    shelf_ui_set_bt_dac_pref(enable);
    shelf_net_radio_lock();

    /* Capture currently connected peer so we can trigger a clean A2DP re-handshake. */
    bool had_conn = false;
    char prev_mac[18] = "", prev_name[65] = "";
    (void) query_connected_device(&had_conn, prev_mac, prev_name);
    if (had_conn && prev_mac[0]) {
        shelf_log("bt: dac toggle disconnecting %s for re-handshake", prev_mac);
        bt_disconnect_mac(prev_mac);
    }

    if (enable) {
        /* Register A2DP Sink without stopping local playback; bluealsa-aplay
         * will be spawned automatically once a phone begins playing audio. */
        bool chip_ok = bt_chip_up();
        bool blue_ok = chip_ok && ensure_bluealsa(true);
        if (!shelf_bt_dbus_set_adapter_bool("Powered", true)) {
            char * pwr[] = { (char *) "/usr/bin/bluetoothctl", (char *) "power", (char *) "on", NULL };
            run_cmd(pwr, NULL, 0, 3000);
        }
        if (!shelf_bt_dbus_set_adapter_bool("Pairable", true)) {
            char * pair[] = { (char *) "/usr/bin/bluetoothctl", (char *) "pairable", (char *) "on", NULL };
            run_cmd(pair, NULL, 0, 3000);
        }
        if (!shelf_bt_dbus_set_adapter_bool("Discoverable", true)) {
            char * disc[] = { (char *) "/usr/bin/bluetoothctl", (char *) "discoverable", (char *) "on", NULL };
            run_cmd(disc, NULL, 0, 3000);
        }
        if (!shelf_bt_dbus_set_adapter_alias("Shelf BT DAC")) {
            char * alias[] = { (char *) "/usr/bin/bluetoothctl", (char *) "system-alias",
                               (char *) "Shelf BT DAC", NULL };
            run_cmd(alias, NULL, 0, 2000);
        }
        bool ok = chip_ok && blue_ok;
        if (!ok && chip_ok) {
            stop_dac_route();
            (void) shelf_bt_dbus_set_adapter_bool("Discoverable", false);
            (void) shelf_bt_dbus_set_adapter_alias("Shelf");
            (void) ensure_bluealsa(false);
        }
        if (ok && had_conn && prev_mac[0]) {
            shelf_log("bt: dac enabled, reconnecting %s for A2DP sink media handshake", prev_mac);
            bt_reconnect_mac(prev_mac);
        }
        char sdp[2048] = "";
        char * sdpargv[] = { (char *) "/usr/bin/sdptool", (char *) "browse", (char *) "local", NULL };
        bool sdp_ok = run_cmd(sdpargv, sdp, sizeof(sdp), 3000);
        shelf_log("bt: dac sdp ok=%d sink=%d source=%d avrcp=%d",
                  sdp_ok ? 1 : 0, strstr(sdp, "A2DP Sink") != NULL,
                  strstr(sdp, "A2DP Source") != NULL, strstr(sdp, "AVRCP") != NULL);
        shelf_net_radio_unlock();
        pthread_mutex_lock(&g_lock);
        g_st.dac_mode = ok;
        g_st.dac_audio_suspended = ok;
        if (ok) {
            g_dac_suspend_ms = 0;
            g_dac_saw_nonplaying_since_suspend = true;
        }
        g_st.dac_receiving = false;
        g_st.audio_connected = false;
        snprintf(g_st.message, sizeof(g_st.message),
                 ok ? "蓝牙 DAC 已开启 · 等待手机播放" : "蓝牙 DAC 启动失败（检查蓝牙音频服务）");
        g_st.busy = false;
        g_st.seq++;
        pthread_mutex_unlock(&g_lock);
        shelf_log("bt: dac mode %s chip=%s bluealsa=%s (standby until phone plays)",
                  ok ? "enabled" : "failed",
                  chip_ok ? "ok" : "fail", blue_ok ? "ok" : "fail");
    } else {
        stop_dac_route();
        bt_chip_up();
        ensure_bluealsa(false);
        if (!shelf_bt_dbus_set_adapter_bool("Discoverable", false)) {
            char * disc[] = { (char *) "/usr/bin/bluetoothctl", (char *) "discoverable", (char *) "off", NULL };
            run_cmd(disc, NULL, 0, 3000);
        }
        (void) shelf_bt_dbus_set_adapter_alias("Shelf");
        shelf_bt_avrcp_set_dac_target("");
        if (had_conn && prev_mac[0]) {
            shelf_log("bt: dac disabled, reconnecting %s in source mode", prev_mac);
            bt_reconnect_mac(prev_mac);
        }
        shelf_net_radio_unlock();
        pthread_mutex_lock(&g_lock);
        g_st.dac_mode = false;
        g_st.dac_audio_suspended = false;
        g_st.dac_receiving = false;
        g_st.dac_mac[0] = '\0';
        snprintf(g_st.message, sizeof(g_st.message), "已退出蓝牙 DAC 模式");
        g_st.busy = false;
        g_st.seq++;
        pthread_mutex_unlock(&g_lock);
        shelf_log("bt: dac mode disabled");
    }
    return NULL;
}

void shelf_bt_set_dac_mode(bool enabled)
{
    if (!g_inited) shelf_bt_init();
    pthread_mutex_lock(&g_lock);
    if (g_st.busy) {
        pthread_mutex_unlock(&g_lock);
        return;
    }
    if (enabled && !g_st.enabled) {
        snprintf(g_st.message, sizeof(g_st.message), "请先开启蓝牙");
        g_st.seq++;
        pthread_mutex_unlock(&g_lock);
        return;
    }
    g_st.busy = true;
    snprintf(g_st.message, sizeof(g_st.message), "%s",
             enabled ? "正在开启蓝牙 DAC…" : "正在退出蓝牙 DAC…");
    g_st.seq++;
    pthread_mutex_unlock(&g_lock);
    pthread_t th;
    if (pthread_create(&th, NULL, bt_dac_thread, (void *) (intptr_t) (enabled ? 1 : 0)) == 0)
        pthread_detach(th);
    else {
        pthread_mutex_lock(&g_lock);
        g_st.busy = false;
        pthread_mutex_unlock(&g_lock);
    }
}

#ifdef HOST_PREVIEW
void shelf_bt_preview_set(const shelf_bt_state_t * st)
{
    if (!st) return;
    pthread_mutex_lock(&g_lock);
    g_st = *st;
    g_inited = true;
    g_preview_mode = true;
    g_st.seq++;
    pthread_mutex_unlock(&g_lock);
}
#endif
