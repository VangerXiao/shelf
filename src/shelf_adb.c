#include "shelf_adb.h"
#include "shelf.h"
#include "shelf_net.h"
#include "shelf_otg.h"

#include <dirent.h>
#include <errno.h>
#include <pthread.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>

#ifdef HOST_PREVIEW
#include <stdint.h>
#else
#include <sys/mount.h>
#include <sys/stat.h>
#endif

#define ADB_GADGET_DIR "/sys/kernel/config/usb_gadget/adb_demo"
#define ADB_FFS_DIR "/dev/usb-ffs/adb"
#define ADB_CFG_PATH "/adb.cfg"
#define ADB_ROLE_PATH "/sys/devices/platform/tcs1421/tcs1421_cfg"

static pthread_mutex_t g_lock = PTHREAD_MUTEX_INITIALIZER;
static shelf_adb_state_t g_state;
static bool g_inited;
static bool g_desired;
#ifndef HOST_PREVIEW
static bool g_worker_active;
static uint64_t g_gen;
#endif

static void adb_path(char * out, size_t cap)
{
    shelf_path(out, cap, ADB_CFG_PATH);
}

static bool adb_load_enabled(void)
{
    char path[512], line[64];
    adb_path(path, sizeof(path));
    FILE * f = fopen(path, "r");
    if (!f) return false;
    bool enabled = false;
    while (fgets(line, sizeof(line), f)) {
        int v = 0;
        if (sscanf(line, "enabled=%d", &v) == 1) enabled = v != 0;
    }
    fclose(f);
    return enabled;
}

static void adb_save_enabled(bool enabled)
{
    char path[512], tmp[540];
    adb_path(path, sizeof(path));
    snprintf(tmp, sizeof(tmp), "%s.tmp", path);
    FILE * f = fopen(tmp, "w");
    if (!f) return;
    fprintf(f, "enabled=%d\n", enabled ? 1 : 0);
    if (fclose(f) != 0) {
        remove(tmp);
        return;
    }
    if (rename(tmp, path) != 0) remove(tmp);
}

#ifndef HOST_PREVIEW

static void state_set_message(const char * message)
{
    snprintf(g_state.message, sizeof(g_state.message), "%s", message ? message : "");
    g_state.seq++;
}

static bool adb_udc_bound(void)
{
    char value[64] = "";
    if (!shelf_net_read_text(ADB_GADGET_DIR "/UDC", value, sizeof(value))) return false;
    char * p = value;
    while (*p == ' ' || *p == '\t' || *p == '\r' || *p == '\n') p++;
    char * end = p + strlen(p);
    while (end > p && (end[-1] == ' ' || end[-1] == '\t' || end[-1] == '\r' || end[-1] == '\n'))
        end--;
    *end = '\0';
    return p[0] != '\0' && strcmp(p, "none") != 0;
}

static bool adb_is_active(void)
{
    return adb_udc_bound() && access(ADB_FFS_DIR, F_OK) == 0 &&
           shelf_proc_count("adbd") > 0;
}

static void adb_cleanup_gadget(void)
{
    if (access(ADB_GADGET_DIR, F_OK) == 0) {
        shelf_net_write_file(ADB_GADGET_DIR "/UDC", "\n");
        unlink(ADB_GADGET_DIR "/configs/c.1/ffs.adb");
        rmdir(ADB_GADGET_DIR "/functions/ffs.adb");
        rmdir(ADB_GADGET_DIR "/configs/c.1/strings/0x409");
        rmdir(ADB_GADGET_DIR "/configs/c.1");
        rmdir(ADB_GADGET_DIR "/strings/0x409");
        rmdir(ADB_GADGET_DIR);
    }
    if (access(ADB_FFS_DIR, F_OK) == 0) {
        umount2(ADB_FFS_DIR, MNT_DETACH);
        rmdir(ADB_FFS_DIR);
    }
}

/* Unbind whatever gadget currently owns the UDC.  Shelf only uses the port
 * for ADB or OTG, but a stale/different gadget (or a failed previous mode)
 * makes the kernel reject adb_demo with ENODEV. */
static void adb_unbind_bound_gadgets(void)
{
    DIR * d = opendir("/sys/kernel/config/usb_gadget");
    if (!d) return;
    struct dirent * ent;
    while ((ent = readdir(d)) != NULL) {
        if (ent->d_name[0] == '.') continue;
        char path[360], value[64] = "";
        snprintf(path, sizeof(path), "/sys/kernel/config/usb_gadget/%s/UDC", ent->d_name);
        if (!shelf_net_read_text(path, value, sizeof(value))) continue;
        char * p = value;
        while (*p == ' ' || *p == '\t' || *p == '\r' || *p == '\n') p++;
        if (!p[0] || strcmp(p, "none") == 0) continue;
        shelf_log("adb: unbinding gadget %s from UDC", ent->d_name);
        shelf_net_write_file(path, "\n");
        usleep(100000);
    }
    closedir(d);
}

/* The stock usb_adb_enable.sh takes `ls /sys/class/udc` blindly.  That breaks
 * when more than one UDC entry exists or the first entry is not bindable.
 * Try each UDC name and keep the one the kernel actually accepts. */
static bool adb_bind_udc(void)
{
    DIR * d = opendir("/sys/class/udc");
    if (!d) {
        shelf_log("adb: /sys/class/udc missing (%s)", strerror(errno));
        return false;
    }
    bool bound = false;
    struct dirent * ent;
    while ((ent = readdir(d)) != NULL) {
        if (ent->d_name[0] == '.') continue;
        char value[80];
        snprintf(value, sizeof(value), "%s\n", ent->d_name);
        bool wrote = shelf_net_write_file(ADB_GADGET_DIR "/UDC", value);
        for (int i = 0; i < 20 && !adb_udc_bound(); i++) usleep(50000);
        bool now = adb_udc_bound();
        shelf_log("adb: UDC '%s' write=%d bound=%d", ent->d_name, wrote ? 1 : 0, now ? 1 : 0);
        if (now) {
            bound = true;
            break;
        }
    }
    closedir(d);
    return bound;
}

static void adb_log_dmesg(void)
{
    char out[600] = "";
    char * argv[] = { (char *) "sh", (char *) "-c", (char *) "dmesg | tail -n 12", NULL };
    if (shelf_net_run(argv, out, sizeof(out), 3000) && out[0])
        shelf_log("adb: dmesg tail: %s", out);
}

static void adb_kill_users(void)
{
    shelf_proc_kill_all("adbd");
    char * kill_server[] = { (char *) "killall", (char *) "adbserver.sh", NULL };
    shelf_net_run(kill_server, NULL, 0, 3000);
    shelf_proc_kill_all("adbd");
}

static bool adb_stop_internal(void)
{
    char * stop[] = { (char *) "/etc/init.d/adb/S440adb", (char *) "stop", NULL };
    shelf_net_run(stop, NULL, 0, 8000);
    adb_kill_users();
    adb_cleanup_gadget();
    return !adb_udc_bound() && shelf_proc_count("adbd") == 0;
}

static bool adb_enable_internal(void)
{
    /* ADB is a USB peripheral gadget; pause OTG host storage first and unmount
     * any mounted USB drives so they do not disappear under live mounts. */
    shelf_otg_set_adb_active(true);
    if (adb_is_active()) return true;

    /* Clear any leftover gadget or helper from an interrupted run. */
    (void) adb_stop_internal();
    adb_unbind_bound_gadgets();
    /* Device mode needs the Type-C role to stay in the normal dual-role mode
     * (the same role OTG uses); never leave a previous Sink/Source override. */
    if (access(ADB_ROLE_PATH, F_OK) == 0) shelf_net_write_file(ADB_ROLE_PATH, "NormalDRP\n");

    char * start[] = { (char *) "/etc/init.d/adb/S440adb", (char *) "start", NULL };
    char out[240] = "";
    bool started = shelf_net_run(start, out, sizeof(out), 10000);
    shelf_log("adb: S440adb start=%d [%s]", started ? 1 : 0, out);
    for (int i = 0; i < 60 && access(ADB_FFS_DIR, F_OK) != 0; i++) usleep(50000);

    /* S440adb creates and starts the gadget but does not bind a UDC.  The
     * stock helper binds blindly; do it here so multiple/unbindable UDC
     * entries are handled and logged. */
    bool bound = adb_bind_udc();
    for (int i = 0; i < 40; i++) {
        if (adb_is_active()) {
            shelf_log("adb: enabled (udc bound=%d)", bound ? 1 : 0);
            return true;
        }
        usleep(50000);
    }

    shelf_log("adb: enable failed (start=%d bound=%d active=%d ffs=%d adbd=%d) [%s]",
              started ? 1 : 0, bound ? 1 : 0, adb_is_active() ? 1 : 0,
              access(ADB_FFS_DIR, F_OK) == 0 ? 1 : 0, shelf_proc_count("adbd"), out);
    adb_log_dmesg();
    (void) adb_stop_internal();
    shelf_otg_set_adb_active(false);
    return false;
}

static bool adb_disable_internal(void)
{
    bool ok = adb_stop_internal();
    if (ok || !adb_udc_bound()) shelf_otg_set_adb_active(false);
    return ok;
}

static void * adb_worker(void * arg)
{
    (void) arg;
    for (;;) {
        pthread_mutex_lock(&g_lock);
        bool want = g_desired;
        uint64_t gen = g_gen;
        pthread_mutex_unlock(&g_lock);

        bool ok = want ? adb_enable_internal() : adb_disable_internal();

        pthread_mutex_lock(&g_lock);
        if (gen != g_gen) {
            /* A newer toggle arrived while the slow ADB transition ran. */
            pthread_mutex_unlock(&g_lock);
            continue;
        }
        if (want) {
            if (ok) {
                g_state.enabled = true;
                g_state.active = true;
                g_desired = true;
                snprintf(g_state.message, sizeof(g_state.message),
                         "已开启，可通过 USB 使用 adb");
                adb_save_enabled(true);
            } else {
                g_state.enabled = false;
                g_state.active = false;
                g_desired = false;
                snprintf(g_state.message, sizeof(g_state.message),
                         "开启失败，请检查 USB 连接后重试");
                adb_save_enabled(false);
            }
        } else {
            if (ok) {
                g_state.enabled = false;
                g_state.active = false;
                g_desired = false;
                snprintf(g_state.message, sizeof(g_state.message), "未开启");
                adb_save_enabled(false);
            } else {
                g_state.enabled = true;
                g_state.active = adb_is_active();
                g_desired = true;
                snprintf(g_state.message, sizeof(g_state.message),
                         "关闭失败，请重试");
                adb_save_enabled(true);
            }
        }
        g_state.busy = false;
        g_state.seq++;
        g_worker_active = false;
        pthread_mutex_unlock(&g_lock);
        return NULL;
    }
}

static void adb_start_worker_locked(void)
{
    if (g_worker_active) return;
    g_worker_active = true;
    pthread_t th;
    if (pthread_create(&th, NULL, adb_worker, NULL) == 0) {
        pthread_detach(th);
    } else {
        g_worker_active = false;
        g_state.busy = false;
        state_set_message("无法启动 ADB 任务");
    }
}

void shelf_adb_init(void)
{
    pthread_mutex_lock(&g_lock);
    if (g_inited) {
        pthread_mutex_unlock(&g_lock);
        return;
    }
    g_inited = true;

    bool enabled = adb_load_enabled();
    bool active = adb_is_active();
    g_desired = enabled;
    g_state.enabled = enabled;
    g_state.active = active;
    g_state.busy = false;
    g_state.seq++;
    if (enabled && active) {
        snprintf(g_state.message, sizeof(g_state.message),
                 "已开启，可通过 USB 使用 adb");
    } else if (!enabled && !active) {
        snprintf(g_state.message, sizeof(g_state.message), "未开启");
    } else {
        g_state.busy = true;
        snprintf(g_state.message, sizeof(g_state.message),
                 enabled ? "正在开启 ADB…" : "正在关闭 ADB…");
        adb_start_worker_locked();
    }
    pthread_mutex_unlock(&g_lock);

    if (active) shelf_otg_set_adb_active(true);
}

void shelf_adb_set_enabled(bool enabled)
{
    if (!g_inited) shelf_adb_init();
    pthread_mutex_lock(&g_lock);
    g_desired = enabled;
    ++g_gen;
    g_state.enabled = enabled;
    g_state.busy = true;
    snprintf(g_state.message, sizeof(g_state.message),
             enabled ? "正在开启 ADB…" : "正在关闭 ADB…");
    g_state.seq++;
    adb_start_worker_locked();
    pthread_mutex_unlock(&g_lock);
}

#else /* HOST_PREVIEW */

void shelf_adb_init(void)
{
    pthread_mutex_lock(&g_lock);
    if (g_inited) {
        pthread_mutex_unlock(&g_lock);
        return;
    }
    g_inited = true;
    g_desired = false;
    g_state.enabled = false;
    g_state.active = false;
    g_state.busy = false;
    snprintf(g_state.message, sizeof(g_state.message), "未开启");
    g_state.seq++;
    pthread_mutex_unlock(&g_lock);
}

void shelf_adb_set_enabled(bool enabled)
{
    pthread_mutex_lock(&g_lock);
    g_desired = enabled;
    g_state.enabled = enabled;
    g_state.active = enabled;
    g_state.busy = false;
    snprintf(g_state.message, sizeof(g_state.message),
             enabled ? "已开启，可通过 USB 使用 adb" : "未开启");
    g_state.seq++;
    pthread_mutex_unlock(&g_lock);
}

void shelf_adb_preview_set(bool enabled, bool active, bool busy, const char * message)
{
    pthread_mutex_lock(&g_lock);
    g_inited = true;
    g_desired = enabled;
    g_state.enabled = enabled;
    g_state.active = active;
    g_state.busy = busy;
    snprintf(g_state.message, sizeof(g_state.message), "%s", message ? message : "");
    g_state.seq++;
    pthread_mutex_unlock(&g_lock);
}

#endif

void shelf_adb_get_state(shelf_adb_state_t * out)
{
    if (!out) return;
    pthread_mutex_lock(&g_lock);
    *out = g_state;
    pthread_mutex_unlock(&g_lock);
}
