#define _GNU_SOURCE
#include "shelf.h"
#include "shelf_crash.h"

#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <signal.h>
#include <stdarg.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <ucontext.h>
#include <unistd.h>

static char g_root[384];

const char * shelf_root(void)
{
    if (g_root[0] == '\0') {
        const char * env = getenv("SHELF_ROOT");
        snprintf(g_root, sizeof(g_root), "%s", (env && env[0]) ? env : "/opt/shelf");
        size_t n = strlen(g_root);
        while (n > 1 && g_root[n - 1] == '/') g_root[--n] = '\0';
    }
    return g_root;
}

void shelf_path(char * out, size_t size, const char * relative)
{
    if (relative[0] == '/')
        snprintf(out, size, "%s%s", shelf_root(), relative);
    else
        snprintf(out, size, "%s/%s", shelf_root(), relative);
}

bool shelf_debug_enabled(void)
{
    char path[512];
    shelf_path(path, sizeof(path), "/debug");
    return access(path, F_OK) == 0;
}

void shelf_log(const char * fmt, ...)
{
    time_t now = time(NULL);
    struct tm tm;
    localtime_r(&now, &tm);
    char stamp[32];
    strftime(stamp, sizeof(stamp), "%m-%d %H:%M:%S", &tm);

    va_list ap;
    va_start(ap, fmt);
    fprintf(stderr, "[%s] ", stamp);
    vfprintf(stderr, fmt, ap);
    fputc('\n', stderr);
    fflush(stderr);
    va_end(ap);
}

uint32_t shelf_color_for_id(const char * id)
{
    static const uint32_t palette[] = {
        0x4A7BF7, 0xE86A5A, 0x2FA37E, 0x6B7385, 0xE0A23C, 0x9B6BE8,
        0x39A0C8, 0xD95F8A, 0x6BA84C, 0x7D5BE0, 0xE0783C, 0xA35BD6,
        0x4E9A6A, 0x3C86C9, 0x2E9E8F, 0xE05A7A, 0x5C7C99, 0xB85C3C,
    };
    uint32_t h = 2166136261u;
    for (const char * p = id; p && *p; p++) {
        h ^= (unsigned char) *p;
        h *= 16777619u;
    }
    return palette[h % (sizeof(palette) / sizeof(palette[0]))];
}

/* ============================================================================
 * Crash Handler, Breadcrumb Ring Buffer, Watchdog & Unclean-Reboot Forensics
 * ============================================================================ */

#define CRASH_RING_SIZE 32
#define CRASH_LINE_LEN  128

static char g_proc_name[32] = "shelf";
static char g_crash_path[512];
static char g_alive_path[512];
static char g_ring[CRASH_RING_SIZE][CRASH_LINE_LEN];
static atomic_uint g_ring_seq;
static atomic_int g_in_crash;
static unsigned char g_alt_stack[16384];

static atomic_uint g_wd_last_ms;
static atomic_int g_wd_paused;
static atomic_uint g_wd_timeout_ms;
static const char * volatile g_wd_stage = "init";
static bool g_wd_started;

static uint32_t crash_mono_ms32(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint32_t) ((uint64_t) ts.tv_sec * 1000ull + (uint64_t) ts.tv_nsec / 1000000ull);
}

static uint64_t crash_mono_ms(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint64_t) ts.tv_sec * 1000ull + (uint64_t) ts.tv_nsec / 1000000ull;
}

static void crash_resolve_paths(void)
{
    if (!g_crash_path[0]) {
        if (access("/card/.Firmware/shelf", W_OK) == 0)
            snprintf(g_crash_path, sizeof(g_crash_path), "/card/.Firmware/shelf/crash.log");
        else
            shelf_path(g_crash_path, sizeof(g_crash_path), "/crash.log");
    }
    if (!g_alive_path[0]) {
        char data_dir[512];
        shelf_path(data_dir, sizeof(data_dir), "/data");
        mkdir(data_dir, 0755);
        shelf_path(g_alive_path, sizeof(g_alive_path), "/data/.alive_session");
    }
}

static void raw_write_str(int fd, const char * s)
{
    if (fd < 0 || !s) return;
    size_t len = strlen(s);
    while (len > 0) {
        ssize_t w = write(fd, s, len);
        if (w <= 0) break;
        s += w;
        len -= (size_t) w;
    }
}

static void raw_write_hex(int fd, uintptr_t v)
{
    static const char hex[] = "0123456789abcdef";
    char buf[20];
    int n = 0;
    buf[n++] = '0';
    buf[n++] = 'x';
    int nibbles = (int) (sizeof(uintptr_t) * 2);
    for (int i = nibbles - 1; i >= 0; i--)
        buf[n++] = hex[(v >> (i * 4)) & 0xFu];
    buf[n] = '\0';
    raw_write_str(fd, buf);
}

static void raw_write_uint(int fd, unsigned long long v)
{
    char buf[32];
    int n = 0;
    if (v == 0) {
        raw_write_str(fd, "0");
        return;
    }
    while (v > 0 && n < 30) {
        buf[n++] = (char) ('0' + (v % 10ull));
        v /= 10ull;
    }
    for (int i = 0; i < n / 2; i++) {
        char t = buf[i];
        buf[i] = buf[n - 1 - i];
        buf[n - 1 - i] = t;
    }
    buf[n] = '\0';
    raw_write_str(fd, buf);
}

static void raw_dump_file(int out_fd, const char * path, size_t max_bytes)
{
    int fd = open(path, O_RDONLY);
    if (fd < 0) return;
    char buf[512];
    size_t total = 0;
    while (total < max_bytes) {
        size_t want = max_bytes - total;
        if (want > sizeof(buf)) want = sizeof(buf);
        ssize_t r = read(fd, buf, want);
        if (r <= 0) break;
        ssize_t off = 0;
        while (off < r) {
            ssize_t w = write(out_fd, buf + off, (size_t) (r - off));
            if (w <= 0) break;
            off += w;
        }
        total += (size_t) r;
    }
    close(fd);
}

static void raw_dump_breadcrumbs(int fd)
{
    unsigned int seq = atomic_load(&g_ring_seq);
    unsigned int count = seq < CRASH_RING_SIZE ? seq : CRASH_RING_SIZE;
    unsigned int start = seq >= CRASH_RING_SIZE ? (seq - CRASH_RING_SIZE) : 0;
    raw_write_str(fd, "--- breadcrumbs ---\n");
    for (unsigned int i = 0; i < count; i++) {
        const char * line = g_ring[(start + i) % CRASH_RING_SIZE];
        if (line[0]) {
            raw_write_str(fd, "  ");
            raw_write_str(fd, line);
            raw_write_str(fd, "\n");
        }
    }
}

static const char * sig_name_str(int sig)
{
    switch (sig) {
    case SIGSEGV: return "SIGSEGV";
    case SIGABRT: return "SIGABRT";
    case SIGBUS:  return "SIGBUS";
    case SIGILL:  return "SIGILL";
    case SIGFPE:  return "SIGFPE";
    case SIGSYS:  return "SIGSYS";
    default:      return "SIGNAL";
    }
}

static void crash_signal_handler(int sig, siginfo_t * info, void * uctx)
{
    if (atomic_exchange(&g_in_crash, 1) != 0) _exit(128 + sig);

    int fd = open(g_crash_path[0] ? g_crash_path : "/tmp/shelf_crash.log",
                  O_WRONLY | O_CREAT | O_APPEND, 0644);
    if (fd >= 0) {
        raw_write_str(fd, "\n================ CRASH ================\n");
        raw_write_str(fd, "proc=");
        raw_write_str(fd, g_proc_name);
        raw_write_str(fd, " pid=");
        raw_write_uint(fd, (unsigned long long) getpid());
        raw_write_str(fd, " mono_ms=");
        raw_write_uint(fd, (unsigned long long) crash_mono_ms());
        raw_write_str(fd, " sig=");
        raw_write_str(fd, sig_name_str(sig));
        raw_write_str(fd, "(");
        raw_write_uint(fd, (unsigned long long) sig);
        raw_write_str(fd, ") code=");
        raw_write_uint(fd, info ? (unsigned long long) (unsigned int) info->si_code : 0ull);
        raw_write_str(fd, " addr=");
        raw_write_hex(fd, info ? (uintptr_t) info->si_addr : 0u);
        raw_write_str(fd, " stage=");
        raw_write_str(fd, g_wd_stage ? g_wd_stage : "none");
        raw_write_str(fd, "\n");

#if defined(__mips__)
        if (uctx) {
            const ucontext_t * uc = (const ucontext_t *) uctx;
            uintptr_t epc = (uintptr_t) uc->uc_mcontext.pc;
            uintptr_t ra  = (uintptr_t) uc->uc_mcontext.gregs[31];
            uintptr_t sp  = (uintptr_t) uc->uc_mcontext.gregs[29];
            uintptr_t fp  = (uintptr_t) uc->uc_mcontext.gregs[30];
            uintptr_t gp  = (uintptr_t) uc->uc_mcontext.gregs[28];
            raw_write_str(fd, "mips epc="); raw_write_hex(fd, epc);
            raw_write_str(fd, " ra=");      raw_write_hex(fd, ra);
            raw_write_str(fd, " sp=");      raw_write_hex(fd, sp);
            raw_write_str(fd, " fp=");      raw_write_hex(fd, fp);
            raw_write_str(fd, " gp=");      raw_write_hex(fd, gp);
            raw_write_str(fd, "\n");
            if (sp >= 0x10000u && (sp & 3u) == 0u) {
                raw_write_str(fd, "stack:");
                const uint32_t * p = (const uint32_t *) sp;
                for (int i = 0; i < 12; i++) {
                    raw_write_str(fd, " ");
                    raw_write_hex(fd, (uintptr_t) p[i]);
                }
                raw_write_str(fd, "\n");
            }
        }
#else
        (void) uctx;
#endif
        raw_dump_breadcrumbs(fd);
        raw_write_str(fd, "--- /proc/meminfo ---\n");
        raw_dump_file(fd, "/proc/meminfo", 384);
        raw_write_str(fd, "--- /proc/self/maps ---\n");
        raw_dump_file(fd, "/proc/self/maps", 1536);
        raw_write_str(fd, "=======================================\n");
        fsync(fd);
        close(fd);
    }

    signal(sig, SIG_DFL);
    raise(sig);
    _exit(128 + sig);
}

void shelf_crash_install(const char * proc_name)
{
    if (proc_name && proc_name[0])
        snprintf(g_proc_name, sizeof(g_proc_name), "%s", proc_name);
    crash_resolve_paths();

    /* Rotate crash.log if it exceeds 256 KB so TF card space stays bounded. */
    struct stat st;
    if (g_crash_path[0] && stat(g_crash_path, &st) == 0 && st.st_size > 256 * 1024) {
        char prev[540];
        snprintf(prev, sizeof(prev), "%s.prev", g_crash_path);
        rename(g_crash_path, prev);
    }

    stack_t ss;
    ss.ss_sp = g_alt_stack;
    ss.ss_size = sizeof(g_alt_stack);
    ss.ss_flags = 0;
    (void) sigaltstack(&ss, NULL);

    struct sigaction sa;
    memset(&sa, 0, sizeof(sa));
    sa.sa_sigaction = crash_signal_handler;
    sigemptyset(&sa.sa_mask);
    sa.sa_flags = SA_SIGINFO | SA_ONSTACK | SA_RESETHAND;

    static const int sigs[] = { SIGSEGV, SIGABRT, SIGBUS, SIGILL, SIGFPE, SIGSYS };
    for (size_t i = 0; i < sizeof(sigs) / sizeof(sigs[0]); i++)
        sigaction(sigs[i], &sa, NULL);
}

void shelf_crash_note(const char * tag, const char * detail)
{
    unsigned int idx = atomic_fetch_add(&g_ring_seq, 1u) % CRASH_RING_SIZE;
    snprintf(g_ring[idx], CRASH_LINE_LEN, "[%llu] %s: %s",
             (unsigned long long) crash_mono_ms(),
             tag ? tag : "-", detail ? detail : "");
}

void shelf_watchdog_kick(const char * stage)
{
    if (stage) g_wd_stage = stage;
    uint32_t now = crash_mono_ms32();
    if (now == 0) now = 1;
    atomic_store(&g_wd_last_ms, now);
}

void shelf_watchdog_set_paused(bool paused)
{
    atomic_store(&g_wd_paused, paused ? 1 : 0);
    if (!paused) shelf_watchdog_kick("resume");
}

static void * watchdog_thread(void * arg)
{
    (void) arg;
    uint32_t last_report = 0;
    for (;;) {
        sleep(1);
        if (atomic_load(&g_wd_paused) != 0) continue;
        uint32_t timeout = atomic_load(&g_wd_timeout_ms);
        if (timeout < 2000u) timeout = 6000u;
        uint32_t now = crash_mono_ms32();
        uint32_t last = atomic_load(&g_wd_last_ms);
        if (last == 0) continue;
        uint32_t stalled = now - last;
        if (stalled >= 0x80000000u) continue;
        if (stalled < timeout) {
            last_report = 0;
            continue;
        }
        if (last_report != 0 && (uint32_t) (now - last_report) < 30000u) continue;
        last_report = now ? now : 1u;

        int fd = open(g_crash_path[0] ? g_crash_path : "/tmp/shelf_crash.log",
                      O_WRONLY | O_CREAT | O_APPEND, 0644);
        if (fd >= 0) {
            raw_write_str(fd, "\n============ WATCHDOG HANG ============\n");
            raw_write_str(fd, "proc="); raw_write_str(fd, g_proc_name);
            raw_write_str(fd, " stalled_ms="); raw_write_uint(fd, (unsigned long long) stalled);
            raw_write_str(fd, " stage="); raw_write_str(fd, g_wd_stage ? g_wd_stage : "unknown");
            raw_write_str(fd, "\n");
            raw_dump_breadcrumbs(fd);
            raw_write_str(fd, "--- /proc/loadavg ---\n");
            raw_dump_file(fd, "/proc/loadavg", 128);
            raw_write_str(fd, "--- /proc/meminfo ---\n");
            raw_dump_file(fd, "/proc/meminfo", 384);
            raw_write_str(fd, "=======================================\n");
            fsync(fd);
            close(fd);
        }
    }
    return NULL;
}

void shelf_watchdog_start(uint32_t timeout_ms)
{
    if (g_wd_started) return;
    g_wd_started = true;
    crash_resolve_paths();
    atomic_store(&g_wd_timeout_ms, timeout_ms >= 2000u ? timeout_ms : 6000u);
    atomic_store(&g_wd_paused, 0);
    shelf_watchdog_kick("boot");

    pthread_t th;
    pthread_attr_t attr;
    pthread_attr_init(&attr);
    pthread_attr_setdetachstate(&attr, PTHREAD_CREATE_DETACHED);
    pthread_attr_setstacksize(&attr, 64u * 1024u);
    (void) pthread_create(&th, &attr, watchdog_thread, NULL);
    pthread_attr_destroy(&attr);
}

void shelf_crash_update_session(const char * event)
{
    crash_resolve_paths();
    shelf_crash_note("session", event);
    if (!g_alive_path[0]) return;
    time_t now = time(NULL);
    struct tm tm;
    localtime_r(&now, &tm);
    char stamp[32];
    strftime(stamp, sizeof(stamp), "%Y-%m-%d %H:%M:%S", &tm);

    FILE * f = fopen(g_alive_path, "w");
    if (!f) return;
    fprintf(f, "ts=%s\nmono_ms=%llu\nevent=%s\n",
            stamp, (unsigned long long) crash_mono_ms(), event ? event : "running");
    /* Capture MemAvailable for post-mortem OOM triage. */
    FILE * mf = fopen("/proc/meminfo", "r");
    if (mf) {
        char line[128];
        int kept = 0;
        while (fgets(line, sizeof(line), mf) && kept < 5) {
            if (strncmp(line, "MemFree:", 8) == 0 ||
                strncmp(line, "MemAvailable:", 13) == 0 ||
                strncmp(line, "SwapFree:", 9) == 0) {
                fputs(line, f);
                kept++;
            }
        }
        fclose(mf);
    }
    fflush(f);
    fsync(fileno(f));
    fclose(f);
}

void shelf_crash_mark_clean_exit(void)
{
    crash_resolve_paths();
    if (g_alive_path[0]) unlink(g_alive_path);
}

static bool dmesg_line_interesting(const char * line)
{
    static const char * const k_words[] = {
        "panic", "Oops", "BUG:", "watchdog", "WDT", "wdt", "Reset", "reset",
        "Out of memory", "Killed process", "oom", "OOM", "Call Trace",
        "bcmdhd", "dhdsdio", "mmc", "i2s", "codec", "pmic", "axp", "reboot"
    };
    for (size_t i = 0; i < sizeof(k_words) / sizeof(k_words[0]); i++) {
        if (strstr(line, k_words[i])) return true;
    }
    return false;
}

void shelf_crash_boot_check(void)
{
    crash_resolve_paths();
    bool had_unclean = (g_alive_path[0] && access(g_alive_path, F_OK) == 0);
    if (had_unclean) {
        FILE * out = fopen(g_crash_path, "a");
        if (out) {
            time_t now = time(NULL);
            struct tm tm;
            localtime_r(&now, &tm);
            char stamp[32];
            strftime(stamp, sizeof(stamp), "%Y-%m-%d %H:%M:%S", &tm);
            fprintf(out, "\n========= UNCLEAN REBOOT DETECTED (%s) =========\n", stamp);

            /* 1. Previous session snapshot right before sudden reboot */
            FILE * prev = fopen(g_alive_path, "r");
            if (prev) {
                fprintf(out, "--- previous session ---\n");
                char line[256];
                while (fgets(line, sizeof(line), prev)) fputs(line, out);
                fclose(prev);
            }

            /* 2. Kernel pstore / last_kmsg if available */
            DIR * pd = opendir("/sys/fs/pstore");
            if (pd) {
                struct dirent * pe;
                while ((pe = readdir(pd)) != NULL) {
                    if (pe->d_name[0] == '.') continue;
                    char ppath[320];
                    snprintf(ppath, sizeof(ppath), "/sys/fs/pstore/%s", pe->d_name);
                    FILE * pf = fopen(ppath, "r");
                    if (pf) {
                        fprintf(out, "--- pstore: %s ---\n", pe->d_name);
                        char buf[512];
                        size_t tot = 0, r;
                        while (tot < 4096 && (r = fread(buf, 1, sizeof(buf), pf)) > 0) {
                            fwrite(buf, 1, r, out);
                            tot += r;
                        }
                        fputc('\n', out);
                        fclose(pf);
                    }
                }
                closedir(pd);
            }
            FILE * lk = fopen("/proc/last_kmsg", "r");
            if (lk) {
                fprintf(out, "--- /proc/last_kmsg (tail) ---\n");
                fseek(lk, -4096, SEEK_END);
                char buf[512];
                size_t r;
                while ((r = fread(buf, 1, sizeof(buf), lk)) > 0) fwrite(buf, 1, r, out);
                fputc('\n', out);
                fclose(lk);
            }

            /* 3. Boot dmesg hardware reset / watchdog / OOM clues */
            FILE * dm = popen("dmesg 2>/dev/null", "r");
            if (dm) {
                fprintf(out, "--- boot dmesg clues ---\n");
                char line[256];
                int n = 0;
                while (fgets(line, sizeof(line), dm) && n < 35) {
                    if (dmesg_line_interesting(line)) {
                        fputs(line, out);
                        n++;
                    }
                }
                pclose(dm);
            }

            /* 4. Tail of shelf.log from before reboot */
            char slog[560];
            shelf_path(slog, sizeof(slog), "/shelf.log");
            FILE * lf = fopen(slog, "r");
            if (lf) {
                fprintf(out, "--- previous shelf.log tail ---\n");
                fseek(lf, 0, SEEK_END);
                long sz = ftell(lf);
                if (sz > 2048) fseek(lf, sz - 2048, SEEK_SET);
                else fseek(lf, 0, SEEK_SET);
                char buf[512];
                size_t r;
                while ((r = fread(buf, 1, sizeof(buf), lf)) > 0) fwrite(buf, 1, r, out);
                fputc('\n', out);
                fclose(lf);
            }

            fprintf(out, "===================================================\n");
            fflush(out);
            fsync(fileno(out));
            fclose(out);
            shelf_log("crash: detected unclean reboot; archived forensics to %s", g_crash_path);
        }
    }
    shelf_crash_update_session("boot");
}
