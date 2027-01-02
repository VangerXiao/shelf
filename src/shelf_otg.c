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
#define OTG_MAX_MOUNT_ATTEMPTS 3

typedef struct {
    bool active;
    shelf_otg_drive_t drive;
    unsigned mount_attempts;
} otg_slot_t;

typedef struct {
    char device[24];
    unsigned fail_count;
} otg_fail_entry_t;

static pthread_mutex_t g_lock = PTHREAD_MUTEX_INITIALIZER;
static pthread_mutex_t g_pub_lock = PTHREAD_MUTEX_INITIALIZER;
static shelf_otg_state_t g_st;
static shelf_otg_state_t g_pub;
static otg_slot_t g_slots[SHELF_OTG_MAX_DRIVES];
static otg_fail_entry_t g_fails[SHELF_OTG_MAX_DRIVES * 2];
static char g_settling[SHELF_OTG_MAX_DRIVES][24];
static int g_settling_count;
static bool g_inited;
static bool g_adb_active;
static bool g_mtp_drp_active;
static uint64_t g_last_poll;
static bool g_poll_thread_started;
#ifdef HOST_PREVIEW
static bool g_preview_mode;
#endif
static const char * const g_mounts[SHELF_OTG_MAX_DRIVES] = {
    "/tmp/mnt/usb1", "/tmp/mnt/usb2", "/tmp/mnt/usb3", "/tmp/mnt/usb4"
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

#ifdef HOST_PREVIEW
static void otg_publish(void)
{
    pthread_mutex_lock(&g_lock);
    otg_publish_locked();
    pthread_mutex_unlock(&g_lock);
}
#endif

static void otg_poll_tick(void);
static void * otg_poll_thread(void * arg);

static uint64_t now_ms(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint64_t) ts.tv_sec * 1000ull + (uint64_t) ts.tv_nsec / 1000000ull;
}

static bool read_boot_sector(const char * dev, unsigned char * buf, size_t len)
{
    int fd = open(dev, O_RDONLY | O_CLOEXEC);
    if (fd < 0) return false;
    ssize_t n = read(fd, buf, len);
    close(fd);
    return n == (ssize_t) len;
}

static bool has_ext_superblock(const char * dev)
{
    int fd = open(dev, O_RDONLY | O_CLOEXEC);
    if (fd < 0) return false;
    unsigned char sb[64];
    ssize_t n = pread(fd, sb, sizeof(sb), 1024);
    close(fd);
    return n == (ssize_t) sizeof(sb) && sb[56] == 0x53 && sb[57] == 0xEF;
}

static bool looks_like_fat_bpb(const unsigned char * s)
{
    if (s[510] != 0x55 || s[511] != 0xAA) return false;
    unsigned bps = (unsigned) s[11] | ((unsigned) s[12] << 8);
    if (bps != 512 && bps != 1024 && bps != 2048 && bps != 4096) return false;
    unsigned spc = s[13];
    if (spc == 0 || (spc & (spc - 1)) != 0) return false;
    unsigned rsvd = (unsigned) s[14] | ((unsigned) s[15] << 8);
    if (rsvd == 0) return false;
    unsigned nfats = s[16];
    if (nfats == 0 || nfats > 2) return false;
    unsigned tot16 = (unsigned) s[19] | ((unsigned) s[20] << 8);
    unsigned tot32 = (unsigned) s[32] | ((unsigned) s[33] << 8) |
                     ((unsigned) s[34] << 16) | ((unsigned) s[35] << 24);
    if (tot16 == 0 && tot32 == 0) return false;
    return true;
}

static const char * detect_fstype(const char * dev, const unsigned char * s)
{
    if (memcmp(s + 3, "EXFAT   ", 8) == 0) return "exfat";
    if (memcmp(s + 3, "NTFS    ", 8) == 0) return "ntfs";
    if (looks_like_fat_bpb(s)) return "vfat";
    if (has_ext_superblock(dev)) return "ext4";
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

/* mount(2) takes VFS flags (MS_NOATIME, MS_RDONLY, MS_NODEV, ...) in the flags
 * bitmask and ONLY filesystem-specific options in data; passing "rw,noatime"
 * in data causes vfat/exfat/ntfs drivers to reject the mount with EINVAL. */
static bool try_mount(const char * dev, const char * mnt, const char * fstype,
                      unsigned long flags, const char * opts)
{
    g_mount_errno = 0;
    if (mount(dev, mnt, fstype, flags, opts) == 0) return true;
    g_mount_errno = errno;
    return false;
}

static bool mount_point_busy(const char * mnt)
{
    char parent[128];
    snprintf(parent, sizeof(parent), "%s", mnt);
    char * slash = strrchr(parent, '/');
    if (!slash) return false;
    if (slash == parent) parent[1] = '\0';
    else *slash = '\0';
    struct stat st_m, st_p;
    return stat(mnt, &st_m) == 0 && stat(parent, &st_p) == 0 &&
           st_m.st_dev != st_p.st_dev;
}

static bool try_mount_cmd(const char * dev, const char * mnt, const char * fstype,
                          const char * opts)
{
    const char * bin = access("/bin/mount", X_OK) == 0 ? "/bin/mount" :
                       access("/sbin/mount", X_OK) == 0 ? "/sbin/mount" : NULL;
    if (!bin) return false;
    char * argv[8];
    int n = 0;
    argv[n++] = (char *) bin;
    if (fstype && fstype[0]) {
        argv[n++] = (char *) "-t";
        argv[n++] = (char *) fstype;
    }
    if (opts && opts[0]) {
        argv[n++] = (char *) "-o";
        argv[n++] = (char *) opts;
    }
    argv[n++] = (char *) dev;
    argv[n++] = (char *) mnt;
    argv[n] = NULL;
    if (!shelf_net_run(argv, NULL, 0, 8000)) return false;
    return mount_point_busy(mnt);
}

static bool try_ntfs3g(const char * dev, const char * mnt, const char * opts)
{
    if (access("/usr/bin/ntfs-3g", X_OK) != 0) return false;
    char * argv[] = { (char *) "/usr/bin/ntfs-3g", (char *) dev, (char *) mnt,
                      (char *) "-o", (char *) opts, NULL };
    return shelf_net_run(argv, NULL, 0, 8000) && mount_point_busy(mnt);
}

static bool mount_owned_by_active_slot(const char * mnt)
{
    for (int i = 0; i < SHELF_OTG_MAX_DRIVES; i++)
        if (g_slots[i].active && strcmp(g_slots[i].drive.mount, mnt) == 0) return true;
    return false;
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
        if (mount_owned_by_active_slot(mnt)) continue;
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
    const char * kind = detect_fstype(dev, sector);
    if (!kind) {
        shelf_log("otg: /dev/%s has unsupported filesystem", devname);
        return false;
    }
    int slot = -1;
    for (int i = 0; i < SHELF_OTG_MAX_DRIVES; i++)
        if (!g_slots[i].active) { slot = i; break; }
    if (slot < 0) return false;

    const char * mnt = g_mounts[slot];
    mkdir("/tmp", 0777);
    mkdir("/tmp/mnt", 0755);
    if (mkdir(mnt, 0755) != 0 && errno != EEXIST) {
        mnt = g_mounts_fallback[slot];
        mkdir(mnt, 0755);
    }
    if (mount_point_busy(mnt)) {
        umount2(mnt, MNT_DETACH);
    }

    const unsigned long rw_flags = MS_NOATIME | MS_NODEV | MS_NOSUID | MS_NOEXEC;
    const unsigned long ro_flags = rw_flags | MS_RDONLY;
    bool mounted = false;
    const char * used_fs = kind;
    if (strcmp(kind, "vfat") == 0) {
        if (try_mount(dev, mnt, "vfat", rw_flags, "iocharset=utf8,shortname=mixed") ||
            try_mount(dev, mnt, "vfat", rw_flags, "shortname=mixed") ||
            try_mount(dev, mnt, "vfat", rw_flags, NULL) ||
            try_mount_cmd(dev, mnt, "vfat", "rw,noatime,iocharset=utf8,shortname=mixed") ||
            try_mount_cmd(dev, mnt, "vfat", "rw,noatime")) {
            mounted = true;
            used_fs = "vfat";
        } else if (try_mount(dev, mnt, "exfat", rw_flags, "iocharset=utf8") ||
                   try_mount(dev, mnt, "exfat", rw_flags, NULL) ||
                   try_mount_cmd(dev, mnt, "exfat", "rw,noatime")) {
            mounted = true;
            used_fs = "exfat";
        }
    } else if (strcmp(kind, "exfat") == 0) {
        if (try_mount(dev, mnt, "exfat", rw_flags, "iocharset=utf8") ||
            try_mount(dev, mnt, "exfat", rw_flags, NULL) ||
            try_mount_cmd(dev, mnt, "exfat", "rw,noatime,iocharset=utf8") ||
            try_mount_cmd(dev, mnt, "exfat", "rw,noatime")) {
            mounted = true;
            used_fs = "exfat";
        } else if (try_mount(dev, mnt, "vfat", rw_flags, NULL)) {
            mounted = true;
            used_fs = "vfat";
        }
    } else if (strcmp(kind, "ntfs") == 0) {
        if (try_ntfs3g(dev, mnt, "rw,noatime,big_writes,umask=0022") ||
            try_ntfs3g(dev, mnt, "ro,noatime,umask=0022") ||
            try_mount(dev, mnt, "ntfs", rw_flags, "nls=utf8,umask=0022") ||
            try_mount(dev, mnt, "ntfs", ro_flags, "nls=utf8,umask=0022") ||
            try_mount(dev, mnt, "ntfs", ro_flags, NULL) ||
            try_mount(dev, mnt, "ntfs3", rw_flags, NULL) ||
            try_mount_cmd(dev, mnt, "ntfs", "ro,noatime")) {
            mounted = true;
            used_fs = "ntfs";
        }
    } else if (strcmp(kind, "ext4") == 0) {
        if (try_mount(dev, mnt, "ext4", rw_flags, NULL) ||
            try_mount(dev, mnt, "ext4", ro_flags, NULL) ||
            try_mount(dev, mnt, "ext3", ro_flags, NULL) ||
            try_mount(dev, mnt, "ext2", ro_flags, NULL)) {
            mounted = true;
            used_fs = "ext4";
        }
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
    if (strcmp(used_fs, "vfat") == 0) fat_label(sector, out->label, sizeof(out->label));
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

static long read_sysfs_long(const char * path)
{
    FILE * f = fopen(path, "r");
    if (!f) return -1;
    long v = -1;
    if (fscanf(f, "%ld", &v) != 1) v = -1;
    fclose(f);
    return v;
}

static bool is_usb_disk_name(const char * disk)
{
    if (disk[0] != 's' || disk[1] != 'd') return false;
    if (disk[2] < 'a' || disk[2] > 'z') return false;
    if (disk[3] == '\0') return true;
    return disk[3] >= 'a' && disk[3] <= 'z' && disk[4] == '\0';
}

static bool disk_is_usb(const char * disk)
{
    char path[300], target[256];
    snprintf(path, sizeof(path), "/sys/block/%s", disk);
    ssize_t n = readlink(path, target, sizeof(target) - 1);
    if (n <= 0) return false;
    target[n] = '\0';
    if (strstr(target, "/usb") == NULL) return false;
    snprintf(path, sizeof(path), "/sys/block/%s/size", disk);
    return read_sysfs_long(path) > 0;
}

static int scan_usb_partitions(char out[][24], int max)
{
    int count = 0;
    DIR * d = opendir("/sys/block");
    if (!d) return 0;
    struct dirent * ent;
    while ((ent = readdir(d)) != NULL && count < max) {
        const char * disk = ent->d_name;
        if (!is_usb_disk_name(disk)) continue;
        if (!disk_is_usb(disk)) continue;
        int found_part = 0;
        char diskdir[300];
        snprintf(diskdir, sizeof(diskdir), "/sys/block/%s", disk);
        DIR * blk = opendir(diskdir);
        if (blk) {
            size_t dl = strlen(disk);
            struct dirent * pe;
            while ((pe = readdir(blk)) != NULL && count < max) {
                if (strncmp(pe->d_name, disk, dl) != 0) continue;
                if (!isdigit((unsigned char) pe->d_name[dl])) continue;
                if (strlen(pe->d_name) >= 24) continue;
                char psize[576];
                snprintf(psize, sizeof(psize), "%s/%s/size", diskdir, pe->d_name);
                if (read_sysfs_long(psize) <= 0) continue;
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

static bool dev_in_list(const char list[][24], int count, const char * dev)
{
    for (int i = 0; i < count; i++)
        if (strcmp(list[i], dev) == 0) return true;
    return false;
}

static unsigned fail_count_get_locked(const char * dev)
{
    for (size_t i = 0; i < sizeof(g_fails) / sizeof(g_fails[0]); i++)
        if (strcmp(g_fails[i].device, dev) == 0) return g_fails[i].fail_count;
    return 0;
}

static void fail_count_bump_locked(const char * dev)
{
    int empty = -1;
    for (size_t i = 0; i < sizeof(g_fails) / sizeof(g_fails[0]); i++) {
        if (strcmp(g_fails[i].device, dev) == 0) {
            g_fails[i].fail_count++;
            return;
        }
        if (empty < 0 && g_fails[i].device[0] == '\0') empty = (int) i;
    }
    if (empty >= 0) {
        snprintf(g_fails[empty].device, sizeof(g_fails[empty].device), "%s", dev);
        g_fails[empty].fail_count = 1;
    }
}

static void fail_count_prune_locked(const char present[][24], int pcount)
{
    for (size_t i = 0; i < sizeof(g_fails) / sizeof(g_fails[0]); i++) {
        if (g_fails[i].device[0] && !dev_in_list(present, pcount, g_fails[i].device))
            memset(&g_fails[i], 0, sizeof(g_fails[i]));
    }
}

static void fail_count_clear_all_locked(void)
{
    memset(g_fails, 0, sizeof(g_fails));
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

static bool otg_udc_pc_attached(void)
{
    DIR * d = opendir("/sys/class/udc");
    if (!d) return false;
    bool attached = false;
    struct dirent * ent;
    while ((ent = readdir(d)) != NULL) {
        if (ent->d_name[0] == '.') continue;
        char p[160], st[32] = "";
        snprintf(p, sizeof(p), "/sys/class/udc/%s/state", ent->d_name);
        if (shelf_net_read_text(p, st, sizeof(st)) &&
            (strcmp(st, "configured") == 0 || strcmp(st, "addressed") == 0)) {
            attached = true;
            break;
        }
    }
    closedir(d);
    return attached;
}

static void otg_poll_once(void)
{
    bool enabled, adb_active, mtp_drp;
    pthread_mutex_lock(&g_lock);
    enabled = g_st.enabled;
    adb_active = g_adb_active;
    mtp_drp = g_mtp_drp_active;
    pthread_mutex_unlock(&g_lock);
    if (!enabled || adb_active) return;
    if (mtp_drp && otg_udc_pc_attached()) return;

    static int last_scan_count = -1;
    char present[SHELF_OTG_MAX_DRIVES][24];
    int pcount = scan_usb_partitions(present, SHELF_OTG_MAX_DRIVES);
    if (pcount != last_scan_count) {
        last_scan_count = pcount;
        shelf_log("otg: scan found %d usb partitions", pcount);
    }

    pthread_mutex_lock(&g_lock);
    fail_count_prune_locked(present, pcount);
    for (int i = 0; i < SHELF_OTG_MAX_DRIVES; i++) {
        if (!g_slots[i].active) continue;
        if (!dev_in_list(present, pcount, g_slots[i].drive.device)) unmount_slot(i);
    }
    char next_settling[SHELF_OTG_MAX_DRIVES][24];
    int next_settling_count = 0;
    for (int j = 0; j < pcount; j++) {
        if (slot_has_device(present[j])) continue;
        if (fail_count_get_locked(present[j]) >= OTG_MAX_MOUNT_ATTEMPTS) continue;
        /* Wait one poll cycle for partition table discovery to settle before
         * mounting a newly enumerated whole disk (e.g. sda before sda1). */
        if (!dev_in_list(g_settling, g_settling_count, present[j])) {
            if (next_settling_count < SHELF_OTG_MAX_DRIVES)
                snprintf(next_settling[next_settling_count++], 24, "%s", present[j]);
            continue;
        }
        int free_slot = -1;
        for (int i = 0; i < SHELF_OTG_MAX_DRIVES; i++)
            if (!g_slots[i].active) { free_slot = i; break; }
        if (free_slot < 0) break;
        shelf_otg_drive_t drive;
        if (mount_drive(present[j], &drive)) {
            g_slots[free_slot].active = true;
            g_slots[free_slot].drive = drive;
            g_slots[free_slot].mount_attempts = 0;
        } else {
            fail_count_bump_locked(present[j]);
        }
    }
    memcpy(g_settling, next_settling, sizeof(g_settling));
    g_settling_count = next_settling_count;
    rebuild_state_locked();
    char msg[96];
    if (g_st.count > 0) snprintf(msg, sizeof(msg), "已挂载 %d 个 USB 存储", g_st.count);
    else snprintf(msg, sizeof(msg), "%s", "未检测到 USB 存储");
    if (strcmp(g_st.message, msg) != 0) {
        snprintf(g_st.message, sizeof(g_st.message), "%s", msg);
        g_st.seq++;
    }
    otg_publish_locked();
    pthread_mutex_unlock(&g_lock);
}

static void otg_unbind_gadgets(void)
{
    DIR * d = opendir("/sys/kernel/config/usb_gadget");
    if (!d) return;
    struct dirent * ent;
    while ((ent = readdir(d)) != NULL) {
        if (ent->d_name[0] == '.') continue;
        /* A device-mode gadget (ADB / mass storage) owns the UDC while claimed. */
        if (g_adb_active) continue;
        char udc[320], cur[64] = "";
        snprintf(udc, sizeof(udc), "/sys/kernel/config/usb_gadget/%s/UDC", ent->d_name);
        if (shelf_net_read_text(udc, cur, sizeof(cur)) &&
            cur[0] && strcmp(cur, "none") != 0) {
            shelf_log("otg: unbinding stale usb gadget %s (%s)", ent->d_name, cur);
            shelf_net_write_file(udc, "\n");
        }
    }
    closedir(d);
}

static void otg_configure_role(void)
{
    /* Release any stale USB gadget bound to the UDC before entering host/DRP,
     * EXCEPT when MTP DRP sharing is active (MTP stays ready for PC attach
     * while TCS1421 NormalDRP automatically switches to Host for USB drives). */
    if (!g_mtp_drp_active) otg_unbind_gadgets();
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
    shelf_path(cfg, sizeof(cfg), "/otg.cfg");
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
    if (enabled && !g_adb_active) otg_configure_role();
    pthread_mutex_lock(&g_lock);
    g_st.enabled = enabled;
    fail_count_clear_all_locked();
    g_settling_count = 0;
    if (!enabled) {
        for (int i = 0; i < SHELF_OTG_MAX_DRIVES; i++) unmount_slot(i);
        g_st.count = 0;
        snprintf(g_st.message, sizeof(g_st.message), "OTG 外接存储已关闭");
    } else if (g_adb_active) {
        snprintf(g_st.message, sizeof(g_st.message), "USB 设备模式占用端口");
    } else {
        snprintf(g_st.message, sizeof(g_st.message), "等待 USB 存储设备");
    }
    g_st.seq++;
    g_last_poll = 0;
    otg_publish_locked();
    pthread_mutex_unlock(&g_lock);
    char cfg[512];
    shelf_path(cfg, sizeof(cfg), "/otg.cfg");
    shelf_net_write_file(cfg, enabled ? "enabled=1\n" : "enabled=0\n");
    if (enabled && !g_adb_active) {
        otg_poll_tick();
    }
}

static void otg_rescan_sync(void)
{
    if (!g_inited) shelf_otg_init();
    if (g_adb_active) {
        pthread_mutex_lock(&g_lock);
        snprintf(g_st.message, sizeof(g_st.message), "USB 设备模式占用端口");
        g_st.seq++;
        otg_publish_locked();
        pthread_mutex_unlock(&g_lock);
        return;
    }
    otg_configure_role();
    pthread_mutex_lock(&g_lock);
    fail_count_clear_all_locked();
    g_last_poll = 0;
    pthread_mutex_unlock(&g_lock);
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
    /* Manual rescan skips the initial settling delay by running two passes. */
    otg_poll_once();
    usleep(150000);
    otg_poll_once();
}

static void otg_poll_tick(void)
{
    if (!g_inited) return;
#ifdef HOST_PREVIEW
    if (g_preview_mode) return;
#endif
    if (g_adb_active) return;
    uint64_t now = now_ms();
    pthread_mutex_lock(&g_lock);
    bool due = (now - g_last_poll >= OTG_POLL_MS);
    if (due) g_last_poll = now;
    pthread_mutex_unlock(&g_lock);
    if (!due) return;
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

/* ADB / mass storage are USB device-mode gadgets on the same port as OTG host
 * storage.  Pause host polling, unmount present drives and leave the UDC to
 * the device gadget while claimed; releasing restores host/DRP behavior. */
void shelf_otg_set_usb_claim(bool active, const char * reason)
{
    if (!g_inited) shelf_otg_init();
    bool was = false;
    pthread_mutex_lock(&g_lock);
    was = g_adb_active;
    g_adb_active = active;
    if (active) {
        for (int i = 0; i < SHELF_OTG_MAX_DRIVES; i++) unmount_slot(i);
        g_st.count = 0;
        snprintf(g_st.message, sizeof(g_st.message), "%s",
                 reason && reason[0] ? reason : "USB 设备模式占用端口");
        g_st.seq++;
        otg_publish_locked();
    } else if (was) {
        g_last_poll = 0;
        snprintf(g_st.message, sizeof(g_st.message),
                 g_st.enabled ? "等待 USB 存储设备" : "OTG 外接存储已关闭");
        g_st.seq++;
        otg_publish_locked();
    }
    pthread_mutex_unlock(&g_lock);
    if (!active && was) {
        otg_configure_role();
        otg_poll_tick();
    }
}

void shelf_otg_set_mtp_drp(bool active)
{
    if (!g_inited) shelf_otg_init();
    pthread_mutex_lock(&g_lock);
    g_mtp_drp_active = active;
    if (active && g_adb_active) {
        g_adb_active = false;
        g_last_poll = 0;
        snprintf(g_st.message, sizeof(g_st.message),
                 g_st.enabled ? "等待 USB 存储设备" : "OTG 外接存储已关闭");
        g_st.seq++;
        otg_publish_locked();
    }
    pthread_mutex_unlock(&g_lock);
}

void shelf_otg_set_adb_active(bool active)
{
    shelf_otg_set_usb_claim(active, "ADB 调试占用 USB 端口");
}

bool shelf_otg_usb_claimed(void)
{
    bool active;
    pthread_mutex_lock(&g_lock);
    active = g_adb_active;
    pthread_mutex_unlock(&g_lock);
    return active;
}

bool shelf_otg_adb_active(void)
{
    return shelf_otg_usb_claimed();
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
