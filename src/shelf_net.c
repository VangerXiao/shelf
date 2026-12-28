#define _GNU_SOURCE
#include "shelf_net.h"
#include "shelf.h"

#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <pthread.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

static pthread_mutex_t g_radio_mu = PTHREAD_MUTEX_INITIALIZER;
static pthread_mutex_t g_prepare_mu = PTHREAD_MUTEX_INITIALIZER;

void shelf_net_radio_lock(void)
{
    pthread_mutex_lock(&g_radio_mu);
}

void shelf_net_radio_unlock(void)
{
    pthread_mutex_unlock(&g_radio_mu);
}

static uint64_t now_ms(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint64_t) ts.tv_sec * 1000ull + (uint64_t) ts.tv_nsec / 1000000ull;
}

bool shelf_net_exists(const char * path)
{
    return path && access(path, F_OK) == 0;
}

bool shelf_net_write_file(const char * path, const char * text)
{
    FILE * f = fopen(path, "w");
    if (!f) return false;
    bool ok = text ? fputs(text, f) >= 0 : true;
    if (ok) ok = fflush(f) == 0;
    if (fclose(f) != 0) ok = false;
    return ok;
}

bool shelf_net_read_text(const char * path, char * out, size_t cap)
{
    if (!out || cap == 0) return false;
    out[0] = '\0';
    FILE * f = fopen(path, "r");
    if (!f) return false;
    size_t n = fread(out, 1, cap - 1, f);
    fclose(f);
    out[n] = '\0';
    while (n > 0 && (out[n - 1] == '\n' || out[n - 1] == '\r' ||
                     out[n - 1] == ' ' || out[n - 1] == '\t'))
        out[--n] = '\0';
    return true;
}

void shelf_net_data_path(const char * rel, char * out, size_t cap)
{
    if (!out || cap == 0) return;
    const char * base = getenv("SHELF_NET_DATA_DIR");
    if (base && base[0]) {
        snprintf(out, cap, "%s/%s", base, rel ? rel : "");
        return;
    }
    if (access("/usr/data", F_OK) == 0) {
        snprintf(out, cap, "/usr/data/%s", rel ? rel : "");
        return;
    }
    const char * root = getenv("SHELF_ROOT");
    if (!root || !root[0]) root = "/opt/shelf";
    snprintf(out, cap, "%s/data/%s", root, rel ? rel : "");
}

static void ensure_std_path(void)
{
    const char * cur = getenv("PATH");
    if (!cur || !cur[0]) {
        setenv("PATH", "/sbin:/usr/sbin:/bin:/usr/bin", 1);
        return;
    }
    if (!strstr(cur, "/sbin") || !strstr(cur, "/usr/sbin")) {
        char buf[512];
        snprintf(buf, sizeof(buf), "%s:/sbin:/usr/sbin:/bin:/usr/bin", cur);
        setenv("PATH", buf, 1);
    }
}

bool shelf_net_run(char *const argv[], char * out, size_t out_cap, int timeout_ms)
{
    if (out && out_cap) out[0] = '\0';
    if (!argv || !argv[0]) return false;
    static unsigned run_serial;
    unsigned seq = __atomic_fetch_add(&run_serial, 1u, __ATOMIC_RELAXED);
    char path[96];
    snprintf(path, sizeof(path), "/tmp/shelf-net-run-%d-%u.log", (int) getpid(), seq);
    int logfd = open(path, O_RDWR | O_CREAT | O_TRUNC | O_CLOEXEC, 0600);
    if (logfd < 0) return false;
    pid_t pid = fork();
    if (pid < 0) {
        close(logfd);
        unlink(path);
        return false;
    }
    if (pid == 0) {
        setsid();
        int devnull = open("/dev/null", O_RDONLY);
        if (devnull >= 0) {
            dup2(devnull, STDIN_FILENO);
            if (devnull > 2) close(devnull);
        }
        int childfd = open(path, O_WRONLY | O_APPEND);
        if (childfd >= 0) {
            dup2(childfd, STDOUT_FILENO);
            dup2(childfd, STDERR_FILENO);
            if (childfd > 2) close(childfd);
        }
        close(logfd);
        ensure_std_path();
    execvp(argv[0], argv);
        _exit(127);
    }
    close(logfd);

    uint64_t deadline = now_ms() + (uint64_t) (timeout_ms > 0 ? timeout_ms : 5000);
    int status = 0;
    bool exited = false;
    for (;;) {
        pid_t w = waitpid(pid, &status, WNOHANG);
        if (w == pid) {
            exited = true;
            break;
        }
        if (w < 0 && errno != EINTR) break;
        if (now_ms() >= deadline) {
            kill(-pid, SIGTERM);
            kill(pid, SIGTERM);
            usleep(50000);
            kill(-pid, SIGKILL);
            kill(pid, SIGKILL);
            waitpid(pid, NULL, 0);
            break;
        }
        usleep(20000);
    }
    int rfd = open(path, O_RDONLY | O_CLOEXEC);
    if (rfd >= 0) {
        if (out && out_cap > 1) {
            ssize_t n = read(rfd, out, out_cap - 1);
            if (n > 0) {
                out[n] = '\0';
                while (n > 0 && (out[n - 1] == '\n' || out[n - 1] == '\r'))
                    out[--n] = '\0';
            } else {
                out[0] = '\0';
            }
        }
        close(rfd);
    }
    unlink(path);
    return exited && WIFEXITED(status) && WEXITSTATUS(status) == 0;
}

bool shelf_net_spawn_daemon(char *const argv[])
{
    if (!argv || !argv[0]) return false;
    pid_t pid = fork();
    if (pid < 0) return false;
    if (pid > 0) {
        int st = 0;
        while (waitpid(pid, &st, 0) < 0 && errno == EINTR) { }
        return true;
    }
    setsid();
    pid_t pid2 = fork();
    if (pid2 < 0) _exit(127);
    if (pid2 > 0) _exit(0);
    int in = open("/dev/null", O_RDONLY);
    char netlog[512];
    shelf_path(netlog, sizeof(netlog), "/data/shelf-net.log");
    int log = open(netlog, O_WRONLY | O_CREAT | O_APPEND, 0644);
    if (in >= 0) {
        dup2(in, STDIN_FILENO);
        if (in > 2) close(in);
    }
    if (log >= 0) {
        dup2(log, STDOUT_FILENO);
        dup2(log, STDERR_FILENO);
        if (log > 2) close(log);
    }
    ensure_std_path();
    execvp(argv[0], argv);
    _exit(127);
}

static bool proc_is_zombie(pid_t pid)
{
    char path[64], statbuf[128];
    snprintf(path, sizeof(path), "/proc/%d/stat", (int) pid);
    FILE * f = fopen(path, "r");
    if (!f) return true;
    bool ok = fgets(statbuf, sizeof(statbuf), f) != NULL;
    fclose(f);
    if (!ok) return true;
    /* Format: "pid (comm) state ..." — comm may contain spaces or ')', so use strrchr. */
    const char * rp = strrchr(statbuf, ')');
    if (!rp || rp[1] != ' ') return false;
    return rp[2] == 'Z' || rp[2] == 'X';
}

static bool comm_matches(pid_t pid, const char * name)
{
    char path[64], comm[64];
    snprintf(path, sizeof(path), "/proc/%d/comm", (int) pid);
    FILE * f = fopen(path, "r");
    if (!f) return false;
    bool ok = fgets(comm, sizeof(comm), f) != NULL;
    fclose(f);
    if (!ok) return false;
    char * nl = strpbrk(comm, "\r\n");
    if (nl) *nl = '\0';
    if (strcmp(comm, name) != 0) return false;
    return !proc_is_zombie(pid);
}

static int scan_proc(const char * name, pid_t * pids, int max)
{
    int count = 0;
    DIR * d = opendir("/proc");
    if (!d) return 0;
    struct dirent * ent;
    while ((ent = readdir(d)) != NULL) {
        if (ent->d_name[0] < '0' || ent->d_name[0] > '9') continue;
        pid_t pid = (pid_t) atoi(ent->d_name);
        if (pid <= 1 || pid == getpid()) continue;
        if (!comm_matches(pid, name)) continue;
        if (pids && count < max) pids[count] = pid;
        count++;
    }
    closedir(d);
    return count;
}

int shelf_proc_count(const char * comm_name)
{
    if (!comm_name) return 0;
    return scan_proc(comm_name, NULL, 0);
}

void shelf_proc_kill_all(const char * comm_name)
{
    if (!comm_name) return;
    pid_t pids[32];
    int n = scan_proc(comm_name, pids, 32);
    if (n > 32) n = 32;
    for (int i = 0; i < n; i++) kill(pids[i], SIGTERM);
    if (n == 0) return;
    for (int waited = 0; waited < 400; waited += 50) {
        usleep(50000);
        bool any = false;
        for (int i = 0; i < n; i++)
            if (kill(pids[i], 0) == 0 && !proc_is_zombie(pids[i])) any = true;
        if (!any) return;
    }
    for (int i = 0; i < n; i++)
        if (!proc_is_zombie(pids[i])) kill(pids[i], SIGKILL);
    usleep(50000);
}

bool shelf_net_variant_is_aic(void)
{
    if (access("/sys/module/aic8800_bsp", F_OK) == 0) return true;
    if (access("/sys/module/aic8800_btlpm", F_OK) == 0) return true;
    if (access("/sys/module/cywdhd", F_OK) == 0) return false;
    char buf[64] = "";
    if (shelf_net_read_text("/sys/module/axp2101/parameters/detected_soc_id", buf, sizeof(buf))) {
        long id = strtol(buf, NULL, 0);
        if (id == 0x4a00 || id == 0x4900 || id == 18944 || id == 18688) return true;
    }
    return false;
}

void shelf_net_prepare_wireless(void)
{
    if (access("/sys", F_OK) != 0) return;
    pthread_mutex_lock(&g_prepare_mu);
    mkdir("/run", 0755);
    mkdir("/run/wpa_supplicant", 0777);
    chmod("/run/wpa_supplicant", 0777);
    mkdir("/run/dbus", 0755);
    chmod("/run/dbus", 0755);
    mkdir("/var/run", 0755);
    mkdir("/var/run/wpa_supplicant", 0777);
    chmod("/var/run/wpa_supplicant", 0777);
    mkdir("/var/run/dbus", 0755);
    chmod("/var/run/dbus", 0755);

    /* Ensure loopback interface is up (stub/linuxrc skips S40network);
     * libupnp (dmrd) and local IPC services require 127.0.0.1 on lo. */
    {
        char * lo_up[] = { (char *) "/sbin/ifconfig", (char *) "lo",
                           (char *) "127.0.0.1", (char *) "up", NULL };
        shelf_net_run(lo_up, NULL, 0, 2000);
    }
    bool aic = shelf_net_variant_is_aic();
    shelf_net_write_file("/run/r1_wireless_type", aic ? "aic\n" : "bcm\n");
    if (aic) {
        shelf_net_write_file("/run/aic_combo_power_gate", "1\n");
        bool loaded = access("/sys/module/aic8800_bsp", F_OK) == 0 &&
                      access("/sys/module/aic8800_btlpm", F_OK) == 0;
        if (!loaded && access("/module_driver/aic8800_bsp.r1", R_OK) == 0) {
            /* Firmware download on AIC8800 takes ~7-10s; do not kill early. */
            char * argv[] = { (char *) "/bin/sh", (char *) "-c",
                              (char *) "cd /module_driver && sh ./aic8800_bsp.r1", NULL };
            shelf_net_run(argv, NULL, 0, 20000);
            for (int i = 0; i < 160; i++) {
                if (access("/sys/module/aic8800_bsp", F_OK) == 0 &&
                    access("/sys/module/aic8800_btlpm", F_OK) == 0) {
                    loaded = true;
                    break;
                }
                usleep(100000);
            }
        }
        if (loaded) {
            shelf_net_write_file("/run/r1_wireless_loaded", "ok\n");
        } else {
            /* Let the vendor loader keep its own state file. */
            char cur[32] = "";
            if (shelf_net_read_text("/run/r1_wireless_loaded", cur, sizeof(cur)) &&
                strcmp(cur, "ok") == 0)
                shelf_net_write_file("/run/r1_wireless_loaded", "ok\n");
            else
                shelf_net_write_file("/run/r1_wireless_loaded", "fail\n");
        }
        shelf_log("net: wifi=aic modules=%s", loaded ? "ok" : "missing");
    } else {
        if (access("/sys/class/net/wlan0", F_OK) != 0 &&
            access("/module_driver/cywdhd.r1", R_OK) == 0) {
            char * argv[] = { (char *) "/bin/sh", (char *) "-c",
                              (char *) "cd /module_driver && sh ./cywdhd.r1", NULL };
            char out[256] = "";
            bool ok = shelf_net_run(argv, out, sizeof(out), 15000);
            for (int i = 0; i < 100; i++) {
                if (access("/sys/class/net/wlan0", F_OK) == 0) break;
                usleep(100000);
            }
            shelf_log("net: cywdhd loader %s wlan0=%s [%s]", ok ? "ok" : "fail",
                      access("/sys/class/net/wlan0", F_OK) == 0 ? "yes" : "no", out);
        }
        shelf_log("net: bcm wlan0=%s",
                  access("/sys/class/net/wlan0", F_OK) == 0 ? "yes" : "no");
    }
    pthread_mutex_unlock(&g_prepare_mu);
}
