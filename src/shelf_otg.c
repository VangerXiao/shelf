#define _GNU_SOURCE
#include "shelf_otg.h"
#include "shelf.h"
#include "shelf_net.h"

#include <ctype.h>
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/mount.h>
#include <sys/stat.h>
#include <sys/sysmacros.h>
#include <time.h>
#include <unistd.h>

#define OTG_ROLE_PATH "/sys/devices/platform/tcs1421/tcs1421_cfg"
#define OTG_POLL_MS 800

typedef struct {
    bool active;
    shelf_otg_drive_t drive;
    unsigned mount_attempts;
} otg_slot_t;

static pthread_mutex_t g_lock = PTHREAD_MUTEX_INITIALIZER;
static pthread_mutex_t g_pub_lock = PTHREAD_MUTEX_INITIALIZER;
static shelf_otg_state_t g_st;
static shelf_otg_state_t g_pub;
static otg_slot_t g_slots[SHELF_OTG_MAX_DRIVES];
static bool g_inited;
static uint64_t g_last_poll;
static bool g_poll_thread_started;
#ifdef HOST_PREVIEW
static bool g_preview_mode;
#endif
static const char * const g_mounts[SHELF_OTG_MAX_DRIVES] = {
    "/card/USB1", "/card/USB2", "/card/USB3", "/card/USB4"
};
static const char * const g_mounts_fallback[SHELF_OTG_MAX_DRIVES] = {
    "/tmp/mnt/usb0", "/tmp/mnt/usb1", "/tmp/mnt/usb2", "/tmp/mnt/usb3"
};

static void otg_publish_locked(void)
{
    pthread_mutex_lock(&g_pub_lock);
    g_pub = g_st;
    pthread_mutex_unlock(&g_pub_lock);
}

static void otg_publish(void)
{
    pthread_mutex_lock(&g_lock);
    otg_publish_locked();
    pthread_mutex_unlock(&g_lock);
}

static void otg_poll_tick(void);
static void * otg_poll_thread(void * arg);

static uint64_t now_ms(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint64_t) ts.tv_sec * 1000ull + (uint64_t) ts.tv_nsec / 1000000ull;
}

static void set_msg(const char * msg)
{
    pthread_mutex_lock(&g_lock);
    snprintf(g_st.message, sizeof(g_st.message), "%s", msg ? msg : "");
    g_st.seq++;
    pthread_mutex_unlock(&g_lock);
}

static bool read_boot_sector(const char * dev, unsigned char * buf, size_t len)
{
    int fd = open(dev, O_RDONLY | O_CLOEXEC);
    if (fd < 0) return false;
    ssize_t n = read(fd, buf, len);
    close(fd);
    return n == (ssize_t) len;
}

static const char * detect_fstype(const unsigned char * s)
{
    if (memcmp(s + 3, "EXFAT   ", 8) == 0) return "exfat";
    if (memcmp(s + 3, "NTFS    ", 8) == 0) return "ntfs";
    if (s[510] == 0x55 && s[511] == 0xAA) return "vfat";
    return NULL;
}

static void fat_label(const unsigned char * s, char * out, size_t cap)
{
    out[0] = '\0';
    bool fat32 = memcmp(s + 82, "FAT32", 5) == 0;
    size_t off = fat32 ? 71 : 43;
    if (s[off - 5] != 0x29) return;
    char raw[12];
    memcpy(raw, s + off, 11);
    raw[11] = '\0';
    if (memcmp(raw, "NO NAME", 7) == 0) return;
    size_t n = 11;
    while (n > 0 && raw[n - 1] == ' ') raw[--n] = '\0';
    if (n == 0) return;
    snprintf(out, cap, "%s", raw);
}

static bool ensure_dev_node(const char * name)
{
    char devpath[64], sysdev[160];
    snprintf(devpath, sizeof(devpath), "/dev/%s", name);
    if (access(devpath, F_OK) == 0) return true;
    snprintf(sysdev, sizeof(sysdev), "/sys/class/block/%s/dev", name);
    FILE * f = fopen(sysdev, "r");
    if (!f) {
        /* Older kernels expose partitions only below the disk directory. */
        char disk[16];
        snprintf(disk, sizeof(disk), "%s", name);
        size_t n = strlen(disk);
        while (n > 0 && isdigit((unsigned char) disk[n - 1])) disk[--n] = '\0';
        snprintf(sysdev, sizeof(sysdev), "/sys/block/%s/%s/dev", disk, name);
        f = fopen(sysdev, "r");
    }
    if (!f) return false;
    unsigned maj = 0, min = 0;
    bool ok = fscanf(f, "%u:%u", &maj, &min) == 2;
    fclose(f);
    if (!ok) return false;
    if (mknod(devpath, S_IFBLK | 0660, makedev(maj, min)) != 0 && errno != EEXIST)
        return false;
    return true;
}

static int g_mount_errno;

static bool try_mount(const char * dev, const char * mnt, const char * fstype,
                      const char * opts)
{
    g_mount_errno = 0;
    if (mount(dev, mnt, fstype, 0, opts) == 0) return true;
    g_mount_errno = errno;
    return false;
}

static bool try_ntfs3g(const char * dev, const char * mnt, const char * opts)
{
    if (access("/usr/bin/ntfs-3g", X_OK) != 0) return false;
    char * argv[] = { (char *) "/usr/bin/ntfs-3g", (char *) dev, (char *) mnt,
                      (char *) "-o", (char *) opts, NULL };
    return shelf_net_run(argv, NULL, 0, 8000);
}

static void detach_existing_mounts(const char * devname)
{
    char want[64];
    snprintf(want, sizeof(want), "/dev/%s", devname);
    FILE * f = fopen("/proc/mounts", "r");
    if (!f) return;
    char line[512];
    while (fgets(line, sizeof(line), f)) {
        char dev[128] = "", mnt[256] = "";
        if (sscanf(line, "%127s %255s", dev, mnt) != 2) continue;
        if (strcmp(dev, want) != 0) continue;
        if (strstr(mnt, "/card/USB") != NULL) continue;
        if (umount2(mnt, MNT_DETACH) == 0)
            shelf_log("otg: detached existing mount %s of %s", mnt, dev);
    }
    fclose(f);
}

static bool mount_drive(const char * devname, shelf_otg_drive_t * out)
{
    char dev[64];
    snprintf(dev, sizeof(dev), "/dev/%s", devname);
    if (!ensure_dev_node(devname)) {
        shelf_log("otg: cannot create /dev/%s", devname);
        return false;
    }
    detach_existing_mounts(devname);
    unsigned char sector[512];
    if (!read_boot_sector(dev, sector, sizeof(sector))) {
        shelf_log("otg: cannot read boot sector /dev/%s: %s", devname, strerror(errno));
        return false;
    }
    const char * kind = detect_fstype(sector);
    if (!kind) {
        shelf_log("otg: /dev/%s has unsupported filesystem", devname);
        return false;
    }
    int slot = -1;
    for (int i = 0; i < SHELF_OTG_MAX_DRIVES; i++)
        if (!g_slots[i].active) { slot = i; break; }
    if (slot < 0) return false;

    const char * mnt = g_mounts[slot];
    mkdir("/card", 0755);
    if (mkdir(mnt, 0755) != 0 && errno != EEXIST) {
        mnt = g_mounts_fallback[slot];
        char dir[128];
        snprintf(dir, sizeof(dir), "%s", mnt);
        strrchr(dir, '/')[0] = '\0';
        mkdir(dir, 0755);
        mkdir(mnt, 0755);
    }

    bool mounted = false;
    const char * used_fs = kind;
    if (strcmp(kind, "vfat") == 0) {
        mounted = try_mount(dev, mnt, "vfat", "rw,noatime,iocharset=utf8,shortname=mixed") ||
                  try_mount(dev, mnt, "vfat", "rw,noatime") ||
                  try_mount(dev, mnt, "exfat", "rw,noatime");
        if (mounted && strstr(mnt, "/card/")) used_fs = "vfat";
    } else if (strcmp(kind, "exfat") == 0) {
        mounted = try_mount(dev, mnt, "exfat", "rw,noatime,iocharset=utf8") ||
                  try_mount(dev, mnt, "exfat", "rw,noatime") ||
                  try_mount(dev, mnt, "vfat", "rw,noatime");
    } else if (strcmp(kind, "ntfs") == 0) {
        mounted = try_ntfs3g(dev, mnt, "rw,noatime,nls=utf8,umask=0022") ||
                  try_mount(dev, mnt, "ntfs", "rw,noatime,nls=utf8,umask=0022") ||
                  try_mount(dev, mnt, "ntfs", "ro,noatime,nls=utf8,umask=0022") ||
                  try_mount(dev, mnt, "ntfs3", "rw,noatime");
    }
    if (!mounted) {
        static uint64_t last_fail_ms;
        static char last_fail_dev[24];
        uint64_t now = now_ms();
        if (strcmp(last_fail_dev, devname) != 0 || now - last_fail_ms > 5000) {
            shelf_log("otg: mount /dev/%s (%s) on %s failed errno=%d (%s)",
                      devname, kind, mnt, g_mount_errno, strerror(g_mount_errno));
            snprintf(last_fail_dev, sizeof(last_fail_dev), "%s", devname);
            last_fail_ms = now;
        }
        /* Leave directory cleanup to a later successful path; do not keep
         * an empty USB folder on the card when mounting fails. */
        if (strncmp(mnt, "/card/", 6) == 0) rmdir(mnt);
        return false;
    }
    memset(out, 0, sizeof(*out));
    snprintf(out->device, sizeof(out->device), "%s", devname);
    snprintf(out->mount, sizeof(out->mount), "%s", mnt);
    snprintf(out->fstype, sizeof(out->fstype), "%s", used_fs);
    if (strcmp(kind, "vfat") == 0) fat_label(sector, out->label, sizeof(out->label));
    if (!out->label[0]) snprintf(out->label, sizeof(out->label), "USB 存储");
    shelf_log("otg: mounted /dev/%s on %s (%s)", devname, mnt, used_fs);
    return true;
}

static void unmount_slot(int i)
{
    if (!g_slots[i].active) return;
    shelf_log("otg: unmount %s (%s)", g_slots[i].drive.mount, g_slots[i].drive.device);
    umount2(g_slots[i].drive.mount, MNT_DETACH);
    if (strncmp(g_slots[i].drive.mount, "/card/", 6) == 0)
        rmdir(g_slots[i].drive.mount);
    memset(&g_slots[i], 0, sizeof(g_slots[i]));
}

static bool disk_is_usb(const char * disk)
{
    char path[300], target[256];
    snprintf(path, sizeof(path), "/sys/block/%s", disk);
    ssize_t n = readlink(path, target, sizeof(target) - 1);
    if (n <= 0) return false;
    target[n] = '\0';
    return strstr(target, "/usb") != NULL;
}

static int scan_usb_partitions(char out[][24], int max)
{
    int count = 0;
    DIR * d = opendir("/sys/block");
    if (!d) return 0;
    struct dirent * ent;
    while ((ent = readdir(d)) != NULL && count < max) {
        const char * disk = ent->d_name;
        if (!(disk[0] == 's' && disk[1] == 'd' && disk[2] >= 'a' && disk[2] <= 'z' &&
              disk[3] == '\0'))
            continue;
        if (!disk_is_usb(disk)) continue;
        int found_part = 0;
        char diskdir[160];
        snprintf(diskdir, sizeof(diskdir), "/sys/block/%s", disk);
        DIR * blk = opendir(diskdir);
        if (blk) {
            size_t dl = strlen(disk);
            struct dirent * pe;
            while ((pe = readdir(blk)) != NULL && count < max) {
                if (strncmp(pe->d_name, disk, dl) != 0) continue;
                if (!isdigit((unsigned char) pe->d_name[dl])) continue;
                snprintf(out[count], 24, "%s", pe->d_name);
                count++;
                found_part = 1;
            }
            closedir(blk);
        }
        if (!found_part && count < max) {
            snprintf(out[count], 24, "%s", disk);
            count++;
        }
    }
    closedir(d);
    return count;
}

static bool slot_has_device(const char * dev)
{
    for (int i = 0; i < SHELF_OTG_MAX_DRIVES; i++)
        if (g_slots[i].active && strcmp(g_slots[i].drive.device, dev) == 0) return true;
    return false;
}

static void rebuild_state_locked(void)
{
    shelf_otg_state_t old;
    memcpy(&old, &g_st, sizeof(old));
    g_st.count = 0;
    for (int i = 0; i < SHELF_OTG_MAX_DRIVES; i++) {
        if (!g_slots[i].active) continue;
        if (g_st.count < SHELF_OTG_MAX_DRIVES)
            g_st.drives[g_st.count++] = g_slots[i].drive;
    }
    bool changed = g_st.count != old.count;
    for (int i = 0; !changed && i < g_st.count; i++)
        if (strcmp(g_st.drives[i].device, old.drives[i].device) != 0 ||
            strcmp(g_st.drives[i].mount, old.drives[i].mount) != 0)
            changed = true;
    if (changed) g_st.seq++;
}

static void otg_poll_once(void)
{
    bool enabled;
    pthread_mutex_lock(&g_lock);
    enabled = g_st.enabled;
    pthread_mutex_unlock(&g_lock);
    if (!enabled) return;

    static int last_scan_count = -1;
    char present[SHELF_OTG_MAX_DRIVES][24];
    int pcount = scan_usb_partitions(present, SHELF_OTG_MAX_DRIVES);
    if (pcount != last_scan_count) {
        last_scan_count = pcount;
        shelf_log("otg: scan found %d usb partitions", pcount);
    }

    pthread_mutex_lock(&g_lock);
    for (int i = 0; i < SHELF_OTG_MAX_DRIVES; i++) {
        if (!g_slots[i].active) continue;
        bool found = false;
        for (int j = 0; j < pcount; j++)
            if (strcmp(present[j], g_slots[i].drive.device) == 0) { found = true; break; }
        if (!found) unmount_slot(i);
    }
    for (int j = 0; j < pcount; j++) {
        if (slot_has_device(present[j])) continue;
        int free_slot = -1;
        for (int i = 0; i < SHELF_OTG_MAX_DRIVES; i++)
            if (!g_slots[i].active) { free_slot = i; break; }
        if (free_slot < 0) break;
        shelf_otg_drive_t drive;
        if (mount_drive(present[j], &drive)) {
            g_slots[free_slot].active = true;
            g_slots[free_slot].drive = drive;
            g_slots[free_slot].mount_attempts = 0;
        }
    }
    rebuild_state_locked();
    char msg[96];
    if (g_st.count > 0) snprintf(msg, sizeof(msg), "已挂载 %d 个 USB 存储", g_st.count);
    else snprintf(msg, sizeof(msg), "%s", "未检测到 USB 存储");
    snprintf(g_st.message, sizeof(g_st.message), "%s", msg);
    otg_publish_locked();
    pthread_mutex_unlock(&g_lock);
}

static void otg_configure_role(void)
{
    /* NormalDRP is the role under which the R1 port can act as an OTG host;
     * leave it untouched when the sysfs knob is absent. */
    if (access(OTG_ROLE_PATH, F_OK) != 0 &&
        access("/module_driver/tcs1421.sh", R_OK) == 0) {
        char out[256] = "";
        char * load[] = { (char *) "/bin/sh", (char *) "-c",
                          (char *) "cd /module_driver && sh ./tcs1421.sh", NULL };
        bool ok = shelf_net_run(load, out, sizeof(out), 4000);
        shelf_log("otg: load tcs1421 %s [%s]", ok ? "ok" : "fail", out);
        usleep(200000);
    }
    char role[32] = "";
    if (access(OTG_ROLE_PATH, F_OK) == 0) {
        bool read_ok = shelf_net_read_text(OTG_ROLE_PATH, role, sizeof(role));
        shelf_log("otg: role before=[%s]", read_ok ? role : "?");
        if (!read_ok || strcmp(role, "NormalDRP") != 0) {
            bool w = shelf_net_write_file(OTG_ROLE_PATH, "NormalDRP\n");
            char after[32] = "";
            bool r2 = shelf_net_read_text(OTG_ROLE_PATH, after, sizeof(after));
            shelf_log("otg: role write %s readback=[%s]", w ? "ok" : "fail",
                      r2 ? after : "?");
        }
    } else {
        shelf_log("otg: role sysfs %s missing", OTG_ROLE_PATH);
    }
}

void shelf_otg_init(void)
{
    pthread_mutex_lock(&g_lock);
    if (g_inited) {
        pthread_mutex_unlock(&g_lock);
        return;
    }
    memset(&g_st, 0, sizeof(g_st));
    memset(g_slots, 0, sizeof(g_slots));
    g_st.enabled = true;
    char cfg[512], text[64] = "";
    shelf_net_data_path("otg.cfg", cfg, sizeof(cfg));
    if (shelf_net_read_text(cfg, text, sizeof(text)) && strncmp(text, "enabled=", 8) == 0)
        g_st.enabled = atoi(text + 8) != 0;
    snprintf(g_st.message, sizeof(g_st.message), "%s",
             g_st.enabled ? "等待 USB 存储设备" : "OTG 外接存储已关闭");
    g_inited = true;
    otg_publish_locked();
    pthread_mutex_unlock(&g_lock);

#ifndef HOST_PREVIEW
    pthread_mutex_lock(&g_lock);
    if (!g_poll_thread_started) {
        pthread_t th;
        if (pthread_create(&th, NULL, otg_poll_thread, NULL) == 0) {
            pthread_detach(th);
            g_poll_thread_started = true;
        } else {
            shelf_log("otg: cannot start poll worker: %s", strerror(errno));
        }
    }
    pthread_mutex_unlock(&g_lock);
#endif
}

static void otg_set_enabled_sync(bool enabled)
{
    if (!g_inited) shelf_otg_init();
    pthread_mutex_lock(&g_lock);
    g_st.enabled = enabled;
    if (!enabled) {
        for (int i = 0; i < SHELF_OTG_MAX_DRIVES; i++) unmount_slot(i);
        g_st.count = 0;
        snprintf(g_st.message, sizeof(g_st.message), "OTG 外接存储已关闭");
    } else {
        snprintf(g_st.message, sizeof(g_st.message), "等待 USB 存储设备");
        if (access(OTG_ROLE_PATH, F_OK) == 0)
            shelf_net_write_file(OTG_ROLE_PATH, "NormalDRP\n");
    }
    g_st.seq++;
    otg_publish_locked();
    pthread_mutex_unlock(&g_lock);
    char cfg[512];
    shelf_net_data_path("otg.cfg", cfg, sizeof(cfg));
    shelf_net_write_file(cfg, enabled ? "enabled=1\n" : "enabled=0\n");
    if (enabled) {
        g_last_poll = 0;
        otg_poll_tick();
    }
}

static void otg_rescan_sync(void)
{
    if (!g_inited) shelf_otg_init();
    g_last_poll = 0;
    shelf_log("otg: manual rescan");
    DIR * d = opendir("/sys/block");
    if (d) {
        struct dirent * ent;
        while ((ent = readdir(d)) != NULL) {
            if (ent->d_name[0] != 's' && ent->d_name[0] != 'm') continue;
            char path[96], target[160];
            snprintf(path, sizeof(path), "/sys/block/%s", ent->d_name);
            ssize_t n = readlink(path, target, sizeof(target) - 1);
            if (n > 0) {
                target[n] = '\0';
                shelf_log("otg: block %s -> %s", ent->d_name, target);
            }
        }
        closedir(d);
    }
    otg_poll_tick();
}

static void otg_poll_tick(void)
{
    if (!g_inited) return;
#ifdef HOST_PREVIEW
    if (g_preview_mode) return;
#endif
    uint64_t now = now_ms();
    if (now - g_last_poll < OTG_POLL_MS) return;
    g_last_poll = now;
    otg_poll_once();
}

static void * otg_poll_thread(void * arg)
{
    (void) arg;
    otg_configure_role();
    for (;;) {
        usleep(250000);
        otg_poll_tick();
    }
    return NULL;
}

static bool otg_spawn_action(void * (*fn)(void *), void * arg, const char * name)
{
    pthread_t th;
    if (pthread_create(&th, NULL, fn, arg) == 0) {
        pthread_detach(th);
        return true;
    }
    shelf_log("otg: cannot start %s: %s", name, strerror(errno));
    return false;
}

static void * otg_set_enabled_thread(void * arg)
{
    otg_set_enabled_sync(arg != NULL);
    return NULL;
}

static void * otg_rescan_thread(void * arg)
{
    (void) arg;
    otg_rescan_sync();
    return NULL;
}

void shelf_otg_set_enabled(bool enabled)
{
    otg_spawn_action(otg_set_enabled_thread, enabled ? (void *) 1 : NULL,
                     "otg toggle");
}

void shelf_otg_rescan(void)
{
    otg_spawn_action(otg_rescan_thread, NULL, "otg rescan");
}

void shelf_otg_get_state(shelf_otg_state_t * out)
{
    if (!out) return;
    pthread_mutex_lock(&g_pub_lock);
    *out = g_pub;
    pthread_mutex_unlock(&g_pub_lock);
}

#ifdef HOST_PREVIEW
void shelf_otg_preview_set(const shelf_otg_state_t * st)
{
    if (!st) return;
    pthread_mutex_lock(&g_lock);
    g_st = *st;
    g_inited = true;
    g_preview_mode = true;
    g_st.seq++;
    pthread_mutex_unlock(&g_lock);
    otg_publish();
}
#endif
