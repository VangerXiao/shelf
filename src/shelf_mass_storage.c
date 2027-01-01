#include "shelf_mass_storage.h"
#include "shelf_audio.h"
#include "shelf.h"
#include "shelf_net.h"
#include "shelf_otg.h"
#include "shelf_adb.h"
#include "shelf_mtp.h"
#include "shelf_audio.h"
#include "shelf_airplay.h"
#include "shelf_dlna.h"

#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>

#ifndef HOST_PREVIEW
#include <sys/mount.h>
#include <sys/stat.h>
#include <sys/types.h>
#endif

#define STORAGE_GADGET_DIR "/sys/kernel/config/usb_gadget/android0"
#define STORAGE_UDC_FILE STORAGE_GADGET_DIR "/UDC"
#define STORAGE_CONFIG_DIR STORAGE_GADGET_DIR "/configs/c.1"
#define STORAGE_CARD_MOUNT "/card"
#define STORAGE_SHELF_DIR "/card/.Firmware/shelf"
#define STORAGE_OPT_DIR "/opt/shelf"
#define STORAGE_USR_DATA "/usr/data"
#define STORAGE_DATA_DIR "/data"
#define STORAGE_DEVICE_PARTITION "/dev/mmcblk0p1"
#define STORAGE_DEVICE_DISK "/dev/mmcblk0"

static pthread_mutex_t g_lock = PTHREAD_MUTEX_INITIALIZER;
static shelf_mass_storage_state_t g_state;
static bool g_inited;
static bool g_desired;
#ifndef HOST_PREVIEW
static bool g_worker_active;
static uint64_t g_gen;
#endif

#ifndef HOST_PREVIEW

static void state_set_message(const char * message)
{
    snprintf(g_state.message, sizeof(g_state.message), "%s", message ? message : "");
    g_state.seq++;
}

static const char * storage_device(void)
{
    return access(STORAGE_DEVICE_PARTITION, F_OK) == 0 ? STORAGE_DEVICE_PARTITION : STORAGE_DEVICE_DISK;
}

static bool storage_udc_bound(void)
{
    char value[64] = "";
    if (!shelf_net_read_text(STORAGE_UDC_FILE, value, sizeof(value))) return false;
    char * p = value;
    while (*p == ' ' || *p == '\t' || *p == '\r' || *p == '\n') p++;
    char * end = p + strlen(p);
    while (end > p && (end[-1] == ' ' || end[-1] == '\t' || end[-1] == '\r' || end[-1] == '\n')) end--;
    *end = '\0';
    return p[0] != '\0' && strcmp(p, "none") != 0;
}

static bool storage_function_linked(void)
{
    DIR * d = opendir(STORAGE_CONFIG_DIR);
    if (!d) return false;
    bool found = false;
    struct dirent * ent;
    while ((ent = readdir(d)) != NULL) {
        if (strncmp(ent->d_name, "mass_storage.", 13) == 0) {
            found = true;
            break;
        }
    }
    closedir(d);
    return found;
}

static bool storage_is_exported(void)
{
    return storage_udc_bound() && storage_function_linked();
}

/* Stop audio/receiver writers, then detach every user-visible mount of the TF
 * card before exporting the raw partition.  The squashfs rootfs loop stays on
 * the card, so this is a lazy detach: the running system keeps its read-only
 * image while the PC gets the card.  We do not touch /tmp/sd or the rootfs. */
static void storage_unmount_user_mounts(void)
{
    char out[320] = "";
    char * argv[] = { (char *) "sh", (char *) "-c",
        (char *) "sync; "
        "umount -l /data 2>/dev/null; "
        "for d in /usr/data/*; do [ -e \"$d\" ] && umount -l \"$d\" 2>/dev/null; done; "
        "umount -l /usr/data 2>/dev/null; "
        "umount -l /opt/shelf 2>/dev/null; "
        "umount -l /card 2>/dev/null; "
        "sync; true", NULL };
    bool ok = shelf_net_run(argv, out, sizeof(out), 8000);
    shelf_log("storage: detach card mounts=%d [%s]", ok ? 1 : 0, out);
}

/* Rebuild the mount stack the multiboot stub set up: card -> /card, bind
 * /card/.Firmware/shelf -> /opt/shelf, tmpfs /usr/data with bind entries from
 * /opt/shelf/data, then bind /usr/data -> /data. */
static bool storage_remount(void)
{
    mkdir(STORAGE_CARD_MOUNT, 0755);
    mkdir(STORAGE_OPT_DIR, 0755);
    mkdir(STORAGE_USR_DATA, 0755);
    mkdir(STORAGE_DATA_DIR, 0755);

    bool card_ok = false;
    for (int i = 0; i < 15 && !card_ok; i++) {
        if (mount(storage_device(), STORAGE_CARD_MOUNT, "exfat", 0, NULL) == 0 ||
            mount(storage_device(), STORAGE_CARD_MOUNT, "vfat", 0, NULL) == 0 ||
            mount(storage_device(), STORAGE_CARD_MOUNT, NULL, 0, NULL) == 0) {
            card_ok = true;
            break;
        }
        if (access(STORAGE_CARD_MOUNT "/.Firmware/shelf/shelf", F_OK) == 0) {
            card_ok = true;
            break;
        }
        usleep(200000);
    }
    if (!card_ok) {
        shelf_log("storage: remount card failed: %s", strerror(errno));
        return false;
    }

    if (mount(STORAGE_SHELF_DIR, STORAGE_OPT_DIR, NULL, MS_BIND, NULL) != 0 &&
        access(STORAGE_OPT_DIR "/shelf", F_OK) != 0) {
        shelf_log("storage: bind /opt/shelf failed: %s", strerror(errno));
        return false;
    }

    if (mount("tmpfs", STORAGE_USR_DATA, "tmpfs", 0, "mode=0755,size=32m") != 0) {
        shelf_log("storage: mount /usr/data tmpfs failed: %s", strerror(errno));
        return false;
    }
    DIR * dir = opendir(STORAGE_OPT_DIR "/data");
    if (dir) {
        struct dirent * ent;
        while ((ent = readdir(dir)) != NULL) {
            if (ent->d_name[0] == '.') continue;
            char src[512], dst[512];
            snprintf(src, sizeof(src), STORAGE_OPT_DIR "/data/%s", ent->d_name);
            snprintf(dst, sizeof(dst), STORAGE_USR_DATA "/%s", ent->d_name);
            struct stat st;
            if (stat(src, &st) != 0) continue;
            if (S_ISDIR(st.st_mode)) {
                mkdir(dst, 0755);
            } else {
                int fd = open(dst, O_WRONLY | O_CREAT, 0644);
                if (fd >= 0) close(fd);
            }
            mount(src, dst, NULL, MS_BIND, NULL);
        }
        closedir(dir);
    }
    if (mount(STORAGE_USR_DATA, STORAGE_DATA_DIR, NULL, MS_BIND, NULL) != 0)
        shelf_log("storage: bind /data failed: %s", strerror(errno));

    bool ok = access(STORAGE_CARD_MOUNT "/.Firmware/shelf/shelf", F_OK) == 0 &&
              access(STORAGE_OPT_DIR "/shelf", F_OK) == 0;
    shelf_log("storage: remount card=%d", ok ? 1 : 0);
    return ok;
}

static bool storage_bind_udc(void)
{
    for (int attempt = 0; attempt < 10; attempt++) {
        DIR * d = opendir("/sys/class/udc");
        if (!d) return false;
        struct dirent * ent;
        while ((ent = readdir(d)) != NULL) {
            if (ent->d_name[0] == '.') continue;
            char value[80];
            snprintf(value, sizeof(value), "%s\n", ent->d_name);
            shelf_net_write_file(STORAGE_UDC_FILE, value);
            for (int i = 0; i < 4 && !storage_udc_bound(); i++) usleep(50000);
            if (storage_udc_bound()) {
                shelf_log("storage: bound UDC '%s' (attempt %d)", ent->d_name, attempt + 1);
                closedir(d);
                return true;
            }
        }
        closedir(d);
        usleep(100000);
    }
    return false;
}

static void storage_cleanup_gadget(void)
{
    if (access(STORAGE_GADGET_DIR, F_OK) == 0) {
        shelf_net_write_file(STORAGE_UDC_FILE, "\n");
        usleep(100000);
        DIR * d = opendir(STORAGE_CONFIG_DIR);
        if (d) {
            struct dirent * ent;
            while ((ent = readdir(d)) != NULL) {
                if (strncmp(ent->d_name, "mass_storage.", 13) == 0) {
                    char path[512];
                    snprintf(path, sizeof(path), STORAGE_CONFIG_DIR "/%s", ent->d_name);
                    unlink(path);
                }
            }
            closedir(d);
        }
        DIR * f = opendir(STORAGE_GADGET_DIR "/functions");
        if (f) {
            struct dirent * ent;
            while ((ent = readdir(f)) != NULL) {
                if (strncmp(ent->d_name, "mass_storage.", 13) == 0) {
                    char path[512];
                    snprintf(path, sizeof(path), STORAGE_GADGET_DIR "/functions/%s", ent->d_name);
                    rmdir(path);
                }
            }
            closedir(f);
        }
        rmdir(STORAGE_CONFIG_DIR "/strings/0x409");
        rmdir(STORAGE_CONFIG_DIR);
        rmdir(STORAGE_GADGET_DIR "/strings/0x409");
        rmdir(STORAGE_GADGET_DIR);
    }
}

static bool storage_start_gadget(void)
{
    char out[240] = "";
    char * start[] = { (char *) "/usr/bin/usb_dev_mass_storage.sh", (char *) "start",
                       (char *) storage_device(), NULL };
    bool ran = shelf_net_run(start, out, sizeof(out), 10000);
    shelf_log("storage: gadget start=%d [%s]", ran ? 1 : 0, out);
    for (int i = 0; i < 40 && !storage_is_exported(); i++) usleep(50000);
    if (!storage_is_exported() && !storage_udc_bound()) storage_bind_udc();
    for (int i = 0; i < 20 && !storage_is_exported(); i++) usleep(50000);
    bool ok = storage_is_exported();
    shelf_log("storage: gadget exported=%d udc=%d function=%d device=%s",
              ok ? 1 : 0, storage_udc_bound() ? 1 : 0, storage_function_linked() ? 1 : 0,
              storage_device());
    return ok;
}

static bool storage_stop_gadget(void)
{
    char out[240] = "";
    char * stop[] = { (char *) "/usr/bin/usb_dev_mass_storage.sh", (char *) "stop",
                      (char *) storage_device(), NULL };
    bool ran = shelf_net_run(stop, out, sizeof(out), 8000);
    if (storage_udc_bound() || access(STORAGE_GADGET_DIR, F_OK) == 0) {
        shelf_log("storage: stock stop left state, force cleaning [%s]", out);
        storage_cleanup_gadget();
    }
    shelf_log("storage: gadget stop=%d [%s]", ran ? 1 : 0, out);
    return !storage_udc_bound();
}

static bool storage_enable_internal(void)
{
    /* One USB controller and one card: ADB, MTP and OTG host must let go first. */
    shelf_adb_stop_for_other_mode();
    shelf_mtp_stop_for_other_mode();
    shelf_otg_set_usb_claim(true, "大容量存储占用 USB 端口");
    if (shelf_airplay_is_active()) shelf_airplay_stop();
    if (shelf_dlna_is_active()) shelf_dlna_stop();
    (void) shelf_audio_command("stop");
    usleep(250000);
    sync();

    storage_unmount_user_mounts();
    if (storage_start_gadget()) {
        shelf_log("storage: enabled");
        return true;
    }

    shelf_log("storage: enable failed; restoring card");
    (void) storage_stop_gadget();
    bool restored = storage_remount();
    shelf_log("storage: restore after failure=%d", restored ? 1 : 0);
    shelf_otg_set_usb_claim(false, NULL);
    return false;
}

static bool storage_disable_internal(void)
{
    bool stopped = storage_stop_gadget();
    bool remounted = storage_remount();
    shelf_otg_set_usb_claim(false, NULL);
    shelf_log("storage: disabled stopped=%d remounted=%d", stopped ? 1 : 0, remounted ? 1 : 0);
    if (remounted) shelf_audio_command("rescan");
    return remounted;
}

static void * storage_worker(void * arg)
{
    (void) arg;
    for (;;) {
        pthread_mutex_lock(&g_lock);
        bool want = g_desired;
        uint64_t gen = g_gen;
        pthread_mutex_unlock(&g_lock);

        bool ok = want ? storage_enable_internal() : storage_disable_internal();

        pthread_mutex_lock(&g_lock);
        if (gen != g_gen) {
            pthread_mutex_unlock(&g_lock);
            continue;
        }
        if (want) {
            g_state.enabled = ok;
            g_state.exported = ok;
            g_desired = ok;
            snprintf(g_state.message, sizeof(g_state.message),
                     ok ? "已开启，可在电脑上访问存储卡" : "开启失败：存储卡或 USB 不可用");
        } else {
            g_state.enabled = false;
            g_state.exported = false;
            g_desired = false;
            snprintf(g_state.message, sizeof(g_state.message),
                     ok ? "未开启" : "存储卡重新挂载失败，请重启设备");
        }
        g_state.busy = false;
        g_state.seq++;
        g_worker_active = false;
        pthread_mutex_unlock(&g_lock);
        return NULL;
    }
}

static void storage_start_worker_locked(void)
{
    if (g_worker_active) return;
    g_worker_active = true;
    pthread_t th;
    if (pthread_create(&th, NULL, storage_worker, NULL) == 0) {
        pthread_detach(th);
    } else {
        g_worker_active = false;
        g_state.busy = false;
        state_set_message("无法启动大容量存储任务");
    }
}

void shelf_mass_storage_init(void)
{
    pthread_mutex_lock(&g_lock);
    if (g_inited) {
        pthread_mutex_unlock(&g_lock);
        return;
    }
    g_inited = true;
    g_desired = false;
    memset(&g_state, 0, sizeof(g_state));
    snprintf(g_state.message, sizeof(g_state.message), "未开启");
    g_state.seq++;
    pthread_mutex_unlock(&g_lock);
}

void shelf_mass_storage_set_enabled(bool enabled)
{
    if (!g_inited) shelf_mass_storage_init();
    pthread_mutex_lock(&g_lock);
    g_desired = enabled;
    ++g_gen;
    g_state.enabled = enabled;
    g_state.busy = true;
    snprintf(g_state.message, sizeof(g_state.message),
             enabled ? "正在准备存储卡…" : "正在恢复存储卡…");
    g_state.seq++;
    storage_start_worker_locked();
    pthread_mutex_unlock(&g_lock);
}

void shelf_mass_storage_stop_for_other_mode(void)
{
    if (!g_inited) shelf_mass_storage_init();
    pthread_mutex_lock(&g_lock);
    bool need = g_desired || g_state.exported || g_worker_active;
    if (need) {
        g_desired = false;
        ++g_gen;
        g_state.enabled = false;
        g_state.busy = true;
        snprintf(g_state.message, sizeof(g_state.message), "正在恢复存储卡…");
        g_state.seq++;
        storage_start_worker_locked();
    }
    pthread_mutex_unlock(&g_lock);
    if (!need) return;

    for (int i = 0; i < 120; i++) {
        shelf_mass_storage_state_t st;
        shelf_mass_storage_get_state(&st);
        if (!st.busy && !st.exported) return;
        usleep(100000);
    }
    /* Worker did not settle; make one synchronous attempt so ADB can bind. */
    if (storage_is_exported()) {
        (void) storage_disable_internal();
        pthread_mutex_lock(&g_lock);
        g_desired = false;
        g_state.enabled = false;
        g_state.exported = false;
        g_state.busy = false;
        snprintf(g_state.message, sizeof(g_state.message), "未开启");
        g_state.seq++;
        pthread_mutex_unlock(&g_lock);
    }
}

#else /* HOST_PREVIEW */

void shelf_mass_storage_init(void)
{
    pthread_mutex_lock(&g_lock);
    if (g_inited) {
        pthread_mutex_unlock(&g_lock);
        return;
    }
    g_inited = true;
    g_desired = false;
    memset(&g_state, 0, sizeof(g_state));
    snprintf(g_state.message, sizeof(g_state.message), "未开启");
    g_state.seq++;
    pthread_mutex_unlock(&g_lock);
}

void shelf_mass_storage_set_enabled(bool enabled)
{
    pthread_mutex_lock(&g_lock);
    g_desired = enabled;
    g_state.enabled = enabled;
    g_state.exported = enabled;
    g_state.busy = false;
    snprintf(g_state.message, sizeof(g_state.message),
             enabled ? "已开启，可在电脑上访问存储卡" : "未开启");
    g_state.seq++;
    pthread_mutex_unlock(&g_lock);
}

void shelf_mass_storage_stop_for_other_mode(void)
{
    shelf_mass_storage_set_enabled(false);
}

void shelf_mass_storage_preview_set(bool enabled, bool exported, bool busy, const char * message)
{
    pthread_mutex_lock(&g_lock);
    g_inited = true;
    g_desired = enabled;
    g_state.enabled = enabled;
    g_state.exported = exported;
    g_state.busy = busy;
    snprintf(g_state.message, sizeof(g_state.message), "%s", message ? message : "");
    g_state.seq++;
    pthread_mutex_unlock(&g_lock);
}

#endif

void shelf_mass_storage_get_state(shelf_mass_storage_state_t * out)
{
    if (!out) return;
    pthread_mutex_lock(&g_lock);
    *out = g_state;
    pthread_mutex_unlock(&g_lock);
}
