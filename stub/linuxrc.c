/* /linuxrc for the Shelf card image.
 *
 * The multi-boot hook mounts this system's squashfs, binds the app directory
 * over /opt/shelf and then chroots here. The UI binary itself lives on the card
 * so it can be replaced without rebuilding the image; this stub copies it into
 * RAM (the card is FAT and cannot be executed reliably) and starts it. Keeping
 * the stub minimal makes the image small and stable while the app iterates.
 */
#define _GNU_SOURCE
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <stdarg.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mount.h>
#include <sys/reboot.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

#define APP_SRC "/opt/shelf/shelf"
#define APP_RUN "/tmp/shelf"
#define BOOT_LOG "/opt/shelf/boot.log"
#define APP_LOG "/opt/shelf/shelf.log"

static void log_line(const char * fmt, ...)
{
    int fd = open(BOOT_LOG, O_WRONLY | O_CREAT | O_APPEND, 0644);
    if (fd < 0) return;
    char buf[512];
    int n = snprintf(buf, sizeof(buf), "[linuxrc] ");
    va_list ap;
    va_start(ap, fmt);
    n += vsnprintf(buf + n, sizeof(buf) - (size_t) n, fmt, ap);
    va_end(ap);
    if (n > (int) sizeof(buf) - 2) n = (int) sizeof(buf) - 2;
    buf[n++] = '\n';
    (void) write(fd, buf, (size_t) n);
    close(fd);
}

static int copy_file(const char * src, const char * dst)
{
    int in = open(src, O_RDONLY);
    if (in < 0) return -1;
    int out = open(dst, O_WRONLY | O_CREAT | O_TRUNC, 0755);
    if (out < 0) { close(in); return -1; }
    char buf[65536];
    ssize_t n;
    while ((n = read(in, buf, sizeof(buf))) > 0) {
        const char * p = buf;
        while (n > 0) {
            ssize_t w = write(out, p, (size_t) n);
            if (w < 0) { if (errno == EINTR) continue; close(in); close(out); return -1; }
            p += w;
            n -= w;
        }
    }
    close(in);
    fchmod(out, 0755);
    close(out);
    return n < 0 ? -1 : 0;
}

/* The daemons outlive the foreground app: start each first, logging to its
 * own file, and never wait for them here. */
static void start_daemon(const char * name)
{
    char src[128], run[128], log[160];
    snprintf(src, sizeof(src), "/opt/shelf/%s", name);
    snprintf(run, sizeof(run), "/tmp/%s", name);
    snprintf(log, sizeof(log), "/opt/shelf/%s.log", name);
    if (access(src, R_OK) != 0) {
        log_line("no %s installed", name);
        return;
    }
    if (copy_file(src, run) != 0) {
        log_line("cannot copy %s: %d", src, errno);
        return;
    }
    pid_t dpid = fork();
    if (dpid == 0) {
        int dlog = open(log, O_WRONLY | O_CREAT | O_TRUNC, 0644);
        if (dlog >= 0) {
            dup2(dlog, STDOUT_FILENO);
            dup2(dlog, STDERR_FILENO);
            if (dlog > STDERR_FILENO) close(dlog);
        }
        chdir("/opt/shelf");
        setenv("SHELF_ROOT", "/opt/shelf", 1);
        setenv("HOME", "/opt/shelf", 1);
        setenv("PATH", "/usr/sbin:/usr/bin:/sbin:/bin", 1);
        execl(run, name, (char *) NULL);
        _exit(127);
    }
    if (dpid > 0) log_line("started %s", name);
    else log_line("%s fork failed: %d", name, errno);
}

/* Put /usr/data (and therefore /data) on a Unix-socket-capable tmpfs while
 * still persisting the card's existing files and directories.  The multiboot
 * hook binds the app directory from the TF card (exFAT), and exFAT cannot hold
 * Unix domain sockets; DLNA's /data/dmr_streamer and /data/dmr_control fail
 * with EPERM when /usr/data is the raw card bind. */
static void bind_data_entries(void)
{
    DIR * dir = opendir("/opt/shelf/data");
    if (!dir) {
        log_line("open /opt/shelf/data failed: %d", errno);
        return;
    }
    struct dirent * de;
    while ((de = readdir(dir)) != NULL) {
        if (strcmp(de->d_name, ".") == 0 || strcmp(de->d_name, "..") == 0)
            continue;
        char src[512], dst[512];
        snprintf(src, sizeof(src), "/opt/shelf/data/%s", de->d_name);
        snprintf(dst, sizeof(dst), "/usr/data/%s", de->d_name);
        struct stat st;
        if (stat(src, &st) != 0) continue;
        if (S_ISDIR(st.st_mode)) {
            mkdir(dst, 0755);
        } else {
            int fd = open(dst, O_WRONLY | O_CREAT, 0644);
            if (fd >= 0) close(fd);
        }
        if (mount(src, dst, NULL, MS_BIND, NULL) != 0)
            log_line("data bind %s failed: %d", de->d_name, errno);
    }
    closedir(dir);
}

int main(void)
{
    mkdir("/tmp", 0755);
    if (mount("tmpfs", "/tmp", "tmpfs", 0, "mode=1777") != 0)
        log_line("tmpfs mount failed: %d", errno);

    /* Runtime state (dbus, wpa_supplicant, tmp mounts) must be writable even
     * when the rootfs squashfs is read-only. */
    mkdir("/run", 0755);
    if (mount("tmpfs", "/run", "tmpfs", 0, "mode=0755") != 0)
        log_line("run tmpfs mount failed: %d", errno);
    mkdir("/run/dbus", 0755);
    mkdir("/run/wpa_supplicant", 0777);
    chmod("/run/wpa_supplicant", 0777);
    mkdir("/tmp/dbus", 0755);
    mkdir("/tmp/mnt", 0755);
    mkdir("/tmp/wpa_supplicant", 0777);
    chmod("/tmp/wpa_supplicant", 0777);

    /* Keep /var/run and /run pointing at the same writable tmpfs so tools
     * using /var/run/dbus or /var/run/wpa_supplicant share sockets with Shelf. */
    {
        struct stat st_run, st_vrun;
        bool same = stat("/run", &st_run) == 0 && stat("/var/run", &st_vrun) == 0 &&
                    st_run.st_dev == st_vrun.st_dev && st_run.st_ino == st_vrun.st_ino;
        if (!same) {
            mkdir("/var", 0755);
            mkdir("/var/run", 0755);
            if (mount("/run", "/var/run", NULL, MS_BIND, NULL) == 0)
                log_line("/var/run bound to /run");
            else
                log_line("/var/run bind failed: %d", errno);
        }
        mkdir("/var/run/dbus", 0755);
        mkdir("/var/run/wpa_supplicant", 0777);
        chmod("/var/run/wpa_supplicant", 0777);
    }

    /* Stable machine-id for the system D-Bus (not security sensitive). */
    const char * mid = "/tmp/dbus/machine-id";
    if (access(mid, R_OK) != 0) {
        int fd = open(mid, O_WRONLY | O_CREAT | O_TRUNC, 0644);
        if (fd >= 0) {
            (void) write(fd, "0123456789abcdef0123456789abcdef\n", 33);
            close(fd);
        }
    }
    if (access("/var/lib/dbus/machine-id", R_OK) != 0) {
        mkdir("/var/lib", 0755);
        mkdir("/var/lib/dbus", 0755);
        int fd = open("/var/lib/dbus/machine-id", O_WRONLY | O_CREAT | O_TRUNC, 0644);
        if (fd >= 0) {
            (void) write(fd, "0123456789abcdef0123456789abcdef\n", 33);
            close(fd);
        }
    }

    /* Keep WiFi/Bluetooth settings and BlueZ pairings on the card instead of
     * writing the internal NAND.  Do not bind the exFAT card directory over
     * /usr/data directly: exFAT cannot hold Unix sockets, which breaks DLNA
     * (/data/dmr_streamer) and any other local IPC under /data.  Instead use a
     * socket-capable tmpfs and bind the existing card entries into it. */
    mkdir("/opt/shelf/data", 0755);
    mkdir("/opt/shelf/data/bluetooth", 0755);
    mkdir("/opt/shelf/data/dbus", 0755);
    mkdir("/opt/shelf/data/wifi", 0755);
    mkdir("/usr/data", 0755);
    if (mount("tmpfs", "/usr/data", "tmpfs", 0, "mode=0755,size=32m") == 0) {
        log_line("data tmpfs mounted; card data bound into it");
        bind_data_entries();
    } else {
        log_line("data tmpfs failed: %d; falling back to card bind", errno);
        if (mount("/opt/shelf/data", "/usr/data", NULL, MS_BIND, NULL) == 0)
            log_line("data bound to card (fallback)");
        else
            log_line("data bind failed: %d", errno);
    }
    {
        struct stat st_ud, st_d;
        bool same = stat("/usr/data", &st_ud) == 0 && stat("/data", &st_d) == 0 &&
                    st_ud.st_dev == st_d.st_dev && st_ud.st_ino == st_d.st_ino;
        if (!same) {
            mkdir("/data", 0755);
            if (mount("/usr/data", "/data", NULL, MS_BIND, NULL) == 0)
                log_line("/data bound to tmpfs");
        }
    }
    mkdir("/usr/data/bluetooth", 0755);
    mkdir("/usr/data/dbus", 0755);
    mkdir("/usr/data/wifi", 0755);

    /* Expose the whole card inside the chroot. The hook already mounts it on
     * the HiByOS side; this second mount (same device) gives Shelf a reliable
     * writable path for the next-boot marker and, later, the user's Music
     * folder. Failure is not fatal: the hook's boot-target bind stays as a
     * fallback. */
    mkdir("/card", 0755);
    if (mount("/dev/mmcblk0p1", "/card", "exfat", 0, NULL) == 0)
        log_line("card mounted at /card");
    else if (mount("/dev/mmcblk0p1", "/card", "vfat", 0, NULL) == 0)
        log_line("card mounted at /card (vfat)");
    else
        log_line("card mount at /card failed: %d", errno);

    log_line("=== shelf boot %ld", (long) time(NULL));

    if (copy_file(APP_SRC, APP_RUN) != 0) {
        log_line("cannot copy %s: %d", APP_SRC, errno);
        for (;;) pause();
    }

    start_daemon("shelf-audiod");
    start_daemon("shelf-musicd");

    int out = open(APP_LOG, O_WRONLY | O_CREAT | O_TRUNC, 0644);
    log_line("starting %s", APP_RUN);

    pid_t pid = fork();
    if (pid == 0) {
        if (out >= 0) {
            dup2(out, STDOUT_FILENO);
            dup2(out, STDERR_FILENO);
            if (out > STDERR_FILENO) close(out);
        }
        chdir("/opt/shelf");
        setenv("SHELF_ROOT", "/opt/shelf", 1);
        setenv("HOME", "/opt/shelf", 1);
        setenv("PATH", "/usr/sbin:/usr/bin:/sbin:/bin", 1);
        execl(APP_RUN, "shelf", (char *) NULL);
        fprintf(stderr, "exec %s failed: %s\n", APP_RUN, strerror(errno));
        _exit(127);
    }
    if (out >= 0) close(out);
    if (pid < 0) {
        log_line("fork failed: %d", errno);
        for (;;) pause();
    }

    /* Reap all exited children (including reparented daemons such as
     * wpa_supplicant, udhcpc, bluetoothd, bluealsad) while waiting for the UI
     * process so killed daemons never linger as zombies in /proc. */
    int status = 0;
    bool ui_exited = false;
    for (;;) {
        int wstatus = 0;
        pid_t w = waitpid(-1, &wstatus, 0);
        if (w == pid) {
            status = wstatus;
            ui_exited = true;
            break;
        }
        if (w < 0) {
            if (errno == EINTR) continue;
            break;
        }
    }
    if (ui_exited)
        log_line("shelf exited: status=0x%x", status);
    else
        log_line("waitpid failed: %d", errno);

    /* A dead UI must not leave the device stuck on the last frame. Hand the
     * next boot back to HiByOS (the marker is bound into this root by the
     * hook) and reboot; the logs on the card explain what happened. */
    int marker = open("/boot_target.txt", O_WRONLY | O_TRUNC);
    if (marker >= 0) {
        (void) write(marker, "stock\n", 6);
        close(marker);
    }
    sync();
    log_line("returning to HiByOS");
    reboot(RB_AUTOBOOT);

    for (;;) pause();
    return 0;
}
