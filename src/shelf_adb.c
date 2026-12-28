#include "shelf_adb.h"
#include "shelf.h"
#include "shelf_net.h"
#include "shelf_otg.h"
#include "shelf_mass_storage.h"
#include "shelf_mtp.h"

#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>
#include <sys/wait.h>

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

static void adb_start_worker_locked(void);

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
        usleep(100000);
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

static void adb_file_tail(const char * path, const char * tag)
{
    FILE * f = fopen(path, "r");
    if (!f) return;
    char line[300], last[600] = "";
    while (fgets(line, sizeof(line), f)) {
        size_t n = strlen(line);
        while (n > 0 && (line[n - 1] == '\n' || line[n - 1] == '\r')) line[--n] = '\0';
        if (line[0]) snprintf(last, sizeof(last), "%s", line);
    }
    fclose(f);
    if (last[0]) shelf_log("adb: %s last: %s", tag, last);
}

static void adb_log_failure(void)
{
    char out[900] = "";
    char * dmesg[] = { (char *) "sh", (char *) "-c",
        (char *) "dmesg | grep -E 'adb|gadget|dwc2|ffs|udc' | tail -n 15", NULL };
    if (shelf_net_run(dmesg, out, sizeof(out), 3000) && out[0])
        shelf_log("adb: dmesg: %s", out);
    char path[512];
    shelf_path(path, sizeof(path), "/data/adb.log");
    adb_file_tail(path, "adbd log");
    adb_file_tail("/tmp/adb.log", "tmp adb log");
}

/* Unbind whatever gadget currently owns the UDC.  Shelf only uses the port
 * for ADB or OTG, but a stale/different gadget makes the kernel reject
 * adb_demo with ENODEV. */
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

/* adbd's local smartsocket listener binds tcp:5037 on loopback.  Shelf only
 * brings up wlan0, so make sure lo is actually up before starting adbd. */
static void adb_prepare_loopback(void)
{
    char out[240] = "";
    char * show[] = { (char *) "ifconfig", (char *) "lo", NULL };
    if (shelf_net_run(show, out, sizeof(out), 2000)) {
        char * nl = strchr(out, '\n');
        if (nl) *nl = '\0';
        shelf_log("adb: lo before: %s", out);
    } else {
        shelf_log("adb: lo before: (ifconfig lo failed)");
    }
    char * up[] = { (char *) "ifconfig", (char *) "lo", (char *) "127.0.0.1", (char *) "up", NULL };
    bool ok = shelf_net_run(up, out, sizeof(out), 3000);
    shelf_log("adb: lo up=%d [%s]", ok ? 1 : 0, out);
    if (!ok) {
        char * link[] = { (char *) "ip", (char *) "link", (char *) "set", (char *) "lo", (char *) "up", NULL };
        bool iok = shelf_net_run(link, out, sizeof(out), 3000);
        shelf_log("adb: ip lo up=%d [%s]", iok ? 1 : 0, out);
    }
    /* Surface a stale listener on 5037 (hex 13A9) if something already owns it. */
    char * tcp[] = { (char *) "sh", (char *) "-c",
        (char *) "grep -i ':13A9 ' /proc/net/tcp /proc/net/tcp6 2>/dev/null | head -n 3", NULL };
    out[0] = '\0';
    if (shelf_net_run(tcp, out, sizeof(out), 2000) && out[0])
        shelf_log("adb: tcp 5037 already in use: %s", out);
}

/* Build the same configfs ADB gadget as the stock S440adb script, but without
 * relying on its "configfs already mounted" guard or on adbserver.sh.  This is
 * the sequence used by the working Sonix player: create the gadget, mount
 * functionfs, start adbd so it publishes its descriptors, then bind the UDC. */
static bool adb_setup_gadget(void)
{
    char cmd[2300];
    snprintf(cmd, sizeof(cmd),
        "[ -d /sys/kernel/config/usb_gadget ] || mount -t configfs none /sys/kernel/config; "
        "if [ ! -d " ADB_GADGET_DIR " ]; then "
        "mkdir " ADB_GADGET_DIR " && cd " ADB_GADGET_DIR " && "
        "echo 0x18d1 > idVendor; echo 0xd002 > idProduct; "
        "echo 0x200 > bcdUSB; echo 0x100 > bcdDevice; "
        "mkdir strings/0x409; echo ingenic > strings/0x409/manufacturer; "
        "echo composite-adb > strings/0x409/product; echo dev > strings/0x409/serialnumber; "
        "mkdir configs/c.1; echo 120 > configs/c.1/MaxPower; "
        "mkdir configs/c.1/strings/0x409; echo adb > configs/c.1/strings/0x409/configuration; "
        "fi; "
        "cd " ADB_GADGET_DIR " && "
        "[ -d functions/ffs.adb ] || mkdir functions/ffs.adb; "
        "[ -e configs/c.1/ffs.adb ] || ln -s functions/ffs.adb configs/c.1; "
        "mkdir -p " ADB_FFS_DIR "; "
        "grep -q ' " ADB_FFS_DIR " ' /proc/mounts || mount -t functionfs adb " ADB_FFS_DIR);
    char out[240] = "";
    bool ok = shelf_net_run((char * const[]){ (char *) "sh", (char *) "-c", cmd, NULL },
                            out, sizeof(out), 8000);
    shelf_log("adb: gadget setup=%d [%s]", ok ? 1 : 0, out);
    return ok && access(ADB_FFS_DIR, F_OK) == 0;
}

/* Start adbd directly (double fork so init reaps it, like the Sonix player).
 * adbd writes the functionfs descriptors and only then can the UDC be bound. */
static bool adb_spawn_adbd(void)
{
    char log_path[512];
    shelf_path(log_path, sizeof(log_path), "/data/adb.log");
    int logfd = open(log_path, O_WRONLY | O_CREAT | O_APPEND, 0644);
    pid_t pid = fork();
    if (pid < 0) {
        if (logfd >= 0) close(logfd);
        return false;
    }
    if (pid == 0) {
        setsid();
        pid_t grand = fork();
        if (grand == 0) {
            int in = open("/dev/null", O_RDONLY);
            if (in >= 0) { dup2(in, STDIN_FILENO); if (in > 2) close(in); }
            if (logfd >= 0) {
                dup2(logfd, STDOUT_FILENO);
                dup2(logfd, STDERR_FILENO);
                if (logfd > 2) close(logfd);
            }
            execl("/usr/bin/adbd", "adbd", (char *) NULL);
            execlp("adbd", "adbd", (char *) NULL);
            _exit(127);
        }
        _exit(0);
    }
    if (logfd >= 0) close(logfd);
    while (waitpid(pid, NULL, 0) < 0 && errno == EINTR) { }
    return true;
}

/* Bind one of the available UDCs.  Retry a few times because adbd may still be
 * writing functionfs descriptors when the first write arrives. */
static bool adb_bind_udc(void)
{
    for (int attempt = 0; attempt < 15; attempt++) {
        DIR * d = opendir("/sys/class/udc");
        if (!d) {
            shelf_log("adb: /sys/class/udc missing (%s)", strerror(errno));
            return false;
        }
        struct dirent * ent;
        while ((ent = readdir(d)) != NULL) {
            if (ent->d_name[0] == '.') continue;
            char value[80];
            snprintf(value, sizeof(value), "%s\n", ent->d_name);
            bool wrote = shelf_net_write_file(ADB_GADGET_DIR "/UDC", value);
            for (int i = 0; i < 4 && !adb_udc_bound(); i++) usleep(50000);
            bool now = adb_udc_bound();
            if (now) {
                shelf_log("adb: UDC '%s' write=%d bound=1 (attempt %d)",
                          ent->d_name, wrote ? 1 : 0, attempt + 1);
                closedir(d);
                return true;
            }
            if (attempt == 0)
                shelf_log("adb: UDC '%s' write=%d bound=0", ent->d_name, wrote ? 1 : 0);
        }
        closedir(d);
        usleep(100000);
    }
    return false;
}

static void adb_kill_users(void)
{
    char * kill_server[] = { (char *) "killall", (char *) "adbserver.sh", NULL };
    shelf_net_run(kill_server, NULL, 0, 3000);
    shelf_proc_kill_all("adbd");
    shelf_net_run(kill_server, NULL, 0, 3000);
    shelf_proc_kill_all("adbd");
}

static bool adb_stop_internal(void)
{
    /* Unbind first so nothing is carried over USB, then stop adbd and only
     * afterwards take functionfs apart (the reverse order wedges adbd). */
    if (access(ADB_GADGET_DIR, F_OK) == 0) {
        shelf_net_write_file(ADB_GADGET_DIR "/UDC", "\n");
        usleep(100000);
    }
    adb_kill_users();
    for (int i = 0; i < 40 && shelf_proc_count("adbd") > 0; i++) usleep(50000);
    adb_cleanup_gadget();
    return !adb_udc_bound() && shelf_proc_count("adbd") == 0;
}

static bool adb_enable_internal(void)
{
    /* One USB controller: hand the card and file-transfer mode back before
     * ADB takes the port. */
    shelf_mtp_stop_for_other_mode();
    shelf_mass_storage_stop_for_other_mode();
    /* ADB is a USB peripheral gadget; pause OTG host storage first and unmount
     * any mounted USB drives so they do not disappear under live mounts. */
    shelf_otg_set_adb_active(true);
    if (adb_is_active()) return true;

    (void) adb_stop_internal();
    adb_unbind_bound_gadgets();
    if (access(ADB_ROLE_PATH, F_OK) == 0) shelf_net_write_file(ADB_ROLE_PATH, "NormalDRP\n");

    adb_prepare_loopback();
    bool setup = adb_setup_gadget();
    bool spawned = setup && adb_spawn_adbd();
    int adbd = 0;
    for (int i = 0; i < 60; i++) {
        adbd = shelf_proc_count("adbd");
        if (adbd > 0) break;
        usleep(50000);
    }
    bool bound = adbd > 0 && adb_bind_udc();
    for (int i = 0; i < 40; i++) {
        if (adb_is_active()) {
            shelf_log("adb: enabled (setup=%d adbd=%d bound=%d)",
                      setup ? 1 : 0, adbd, bound ? 1 : 0);
            return true;
        }
        usleep(50000);
    }

    shelf_log("adb: enable failed (setup=%d spawned=%d adbd=%d bound=%d active=%d ffs=%d)",
              setup ? 1 : 0, spawned ? 1 : 0, adbd, bound ? 1 : 0,
              adb_is_active() ? 1 : 0, access(ADB_FFS_DIR, F_OK) == 0 ? 1 : 0);
    adb_log_failure();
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

void shelf_adb_stop_for_other_mode(void)
{
    if (!g_inited) shelf_adb_init();
    pthread_mutex_lock(&g_lock);
    bool need = g_desired || g_state.enabled || g_state.active || g_worker_active;
    if (need) {
        g_desired = false;
        ++g_gen;
        g_state.enabled = false;
        g_state.busy = true;
        snprintf(g_state.message, sizeof(g_state.message), "正在关闭 ADB…");
        g_state.seq++;
        adb_start_worker_locked();
    }
    pthread_mutex_unlock(&g_lock);
    if (!need) return;

    for (int i = 0; i < 100; i++) {
        shelf_adb_state_t st;
        shelf_adb_get_state(&st);
        if (!st.busy && !st.active) return;
        usleep(100000);
    }
    if (adb_is_active()) {
        (void) adb_disable_internal();
        pthread_mutex_lock(&g_lock);
        g_desired = false;
        g_state.enabled = false;
        g_state.active = false;
        g_state.busy = false;
        snprintf(g_state.message, sizeof(g_state.message), "未开启");
        g_state.seq++;
        pthread_mutex_unlock(&g_lock);
    }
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

void shelf_adb_stop_for_other_mode(void)
{
    shelf_adb_set_enabled(false);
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
