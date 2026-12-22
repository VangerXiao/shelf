/* /linuxrc for the Shelf card image.
 *
 * The multi-boot hook mounts this system's squashfs, binds the app directory
 * over /opt/shelf and then chroots here. The UI binary itself lives on the card
 * so it can be replaced without rebuilding the image; this stub copies it into
 * RAM (the card is FAT and cannot be executed reliably) and starts it. Keeping
 * the stub minimal makes the image small and stable while the app iterates.
 */
#define _GNU_SOURCE
#include <errno.h>
#include <fcntl.h>
#include <stdarg.h>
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
#define DAEMON_SRC "/opt/shelf/shelfd"
#define DAEMON_RUN "/tmp/shelfd"
#define BOOT_LOG "/opt/shelf/boot.log"
#define APP_LOG "/opt/shelf/shelf.log"
#define DAEMON_LOG "/opt/shelf/shelfd.log"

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

int main(void)
{
    mkdir("/tmp", 0755);
    if (mount("tmpfs", "/tmp", "tmpfs", 0, "mode=1777") != 0)
        log_line("tmpfs mount failed: %d", errno);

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

    /* The audio service outlives the foreground app: start it first, logging
     * to its own file, and never wait for it here. */
    if (access(DAEMON_SRC, R_OK) == 0) {
        if (copy_file(DAEMON_SRC, DAEMON_RUN) == 0) {
            pid_t dpid = fork();
            if (dpid == 0) {
                int dlog = open(DAEMON_LOG, O_WRONLY | O_CREAT | O_TRUNC, 0644);
                if (dlog >= 0) {
                    dup2(dlog, STDOUT_FILENO);
                    dup2(dlog, STDERR_FILENO);
                    if (dlog > STDERR_FILENO) close(dlog);
                }
                chdir("/opt/shelf");
                setenv("SHELF_ROOT", "/opt/shelf", 1);
                setenv("HOME", "/opt/shelf", 1);
                execl(DAEMON_RUN, "shelfd", (char *) NULL);
                _exit(127);
            }
            if (dpid > 0) log_line("started audio daemon");
            else log_line("audio daemon fork failed: %d", errno);
        } else {
            log_line("cannot copy %s: %d", DAEMON_SRC, errno);
        }
    } else {
        log_line("no audio daemon installed");
    }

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
        execl(APP_RUN, "shelf", (char *) NULL);
        fprintf(stderr, "exec %s failed: %s\n", APP_RUN, strerror(errno));
        _exit(127);
    }
    if (out >= 0) close(out);
    if (pid < 0) {
        log_line("fork failed: %d", errno);
        for (;;) pause();
    }

    int status = 0;
    if (waitpid(pid, &status, 0) > 0)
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
