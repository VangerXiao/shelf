#include "shelf_airplay.h"
#include "shelf.h"
#include "shelf_audioc.h"
#include "shelf_audio.h"
#include "shelf_bt.h"
#include "shelf_dlna.h"
#include "shelf_net.h"

#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <pthread.h>
#include <signal.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

#define AIRPLAY_FIFO "/tmp/airplay_audio.fifo"
#define AIRPLAY_LOG  "/tmp/shairport.log"

static pthread_t g_thread;
static bool g_thread_started;
static atomic_bool g_active = false;
static atomic_bool g_streaming = false;
static atomic_bool g_stop = false;
static pid_t g_pid = -1;
static int g_audio_fd = -1;
static char g_device_name[64] = "Shelf";
static int64_t g_last_try_ms;
static bool g_wait_logged;

static int64_t airplay_now_ms(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (int64_t) ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}

static const char * shairport_path(void)
{
    const char * spath = getenv("SHELF_SHAIRPORT_PATH");
    return (spath && spath[0]) ? spath : "/usr/bin/shairport";
}

static void airplay_close_audio(void)
{
    if (g_audio_fd >= 0) {
        close(g_audio_fd);
        g_audio_fd = -1;
        shelf_audioc_stream_abort();
    }
    atomic_store(&g_streaming, false);
}

static void * airplay_bridge_thread(void * arg)
{
    (void) arg;
    while (!atomic_load(&g_stop)) {
        int fifo = open(AIRPLAY_FIFO, O_RDONLY | O_NONBLOCK | O_CLOEXEC);
        if (fifo < 0) {
            usleep(100000);
            continue;
        }
        while (!atomic_load(&g_stop)) {
            struct pollfd pfd = { .fd = fifo, .events = POLLIN, .revents = 0 };
            int pr = poll(&pfd, 1, 100);
            if (pr <= 0) continue;
            uint8_t buf[4096];
            ssize_t n = read(fifo, buf, sizeof(buf));
            if (n < 0) {
                if (errno == EINTR || errno == EAGAIN || errno == EWOULDBLOCK) continue;
                break;
            }
            if (n == 0) {
                /* shairport closed this session; wait for the next writer. */
                airplay_close_audio();
                break;
            }
            if (g_audio_fd < 0) {
                /* Take over the output from local playback / Bluetooth DAC. */
                shelf_bt_dac_suspend_audio();
                shelf_audio_command("stop");
                usleep(120000);
                g_audio_fd = shelf_audioc_stream_open(44100, 2, "s16le", "airplay", 2);
                if (g_audio_fd < 0) {
                    shelf_log("airplay: audio stream open failed: %s", strerror(errno));
                    continue;
                }
                atomic_store(&g_streaming, true);
                shelf_log("airplay: streaming started");
            }
            size_t frames = (size_t) n / 4;
            if (frames > 0) {
                if (shelf_audioc_stream_write(g_audio_fd, (const int16_t *) buf,
                                              (uint32_t) frames, 2) != 0) {
                    shelf_log("airplay: audio write failed");
                    airplay_close_audio();
                }
            }
        }
        close(fifo);
    }
    airplay_close_audio();
    return NULL;
}

static void airplay_kill_pid(void)
{
    if (g_pid > 0) {
        kill(g_pid, SIGTERM);
        for (int i = 0; i < 20; i++) {
            int st = 0;
            pid_t r = waitpid(g_pid, &st, WNOHANG);
            if (r == g_pid) { g_pid = -1; break; }
            usleep(20000);
        }
        if (g_pid > 0) {
            kill(g_pid, SIGKILL);
            waitpid(g_pid, NULL, 0);
            g_pid = -1;
        }
    }
    shelf_proc_kill_all("shairport");
}

static bool airplay_spawn_shairport(void)
{
    const char * spath = shairport_path();
    if (access(spath, X_OK) != 0) {
        shelf_log("airplay: shairport not found at %s", spath);
        return false;
    }
    shelf_proc_kill_all("shairport");
    pid_t pid = fork();
    if (pid < 0) {
        shelf_log("airplay: fork failed: %s", strerror(errno));
        return false;
    }
    if (pid == 0) {
        setsid();
        int logfd = open(AIRPLAY_LOG, O_WRONLY | O_CREAT | O_APPEND, 0644);
        if (logfd >= 0) {
            dup2(logfd, STDOUT_FILENO);
            dup2(logfd, STDERR_FILENO);
            if (logfd > 2) close(logfd);
        }
        execl(spath, "shairport", "-a", g_device_name,
              "-M", "/tmp", "-b", "160", "-l", AIRPLAY_LOG,
              "-o", "pipe", "--", AIRPLAY_FIFO, (char *) NULL);
        _exit(127);
    }
    g_pid = pid;
    g_last_try_ms = airplay_now_ms();
    shelf_log("airplay: shairport started (%s, pid=%d)", g_device_name, (int) pid);
    return true;
}

void shelf_airplay_poll(void)
{
    if (!atomic_load(&g_active)) return;
    bool net = shelf_dlna_network_ready();
    int64_t now = airplay_now_ms();

    if (g_pid > 0) {
        int st = 0;
        pid_t r = waitpid(g_pid, &st, WNOHANG);
        if (r == g_pid) {
            shelf_log("airplay: shairport exited (status=%d)", st);
            g_pid = -1;
        } else {
            if (!net && !atomic_load(&g_streaming)) {
                shelf_log("airplay: network lost; stopping shairport to retry later");
                airplay_kill_pid();
                g_last_try_ms = now;
                g_wait_logged = false;
            }
            return;
        }
    }

    if (!net) {
        if (!g_wait_logged) {
            shelf_log("airplay: waiting for Wi-Fi IP to launch shairport");
            g_wait_logged = true;
        }
        return;
    }
    if (now - g_last_try_ms < 3000) return;
    g_wait_logged = false;
    (void) airplay_spawn_shairport();
}

bool shelf_airplay_start(const char * device_name)
{
    if (atomic_load(&g_active)) return true;
    if (shelf_dlna_is_active()) shelf_dlna_stop();
    if (access(shairport_path(), X_OK) != 0) {
        shelf_log("airplay: shairport not found at %s", shairport_path());
        return false;
    }
    if (atomic_load(&g_stop) && g_thread_started) {
        pthread_join(g_thread, NULL);
        g_thread_started = false;
    }

    unlink(AIRPLAY_FIFO);
    if (mkfifo(AIRPLAY_FIFO, 0666) != 0) {
        shelf_log("airplay: mkfifo failed: %s", strerror(errno));
        return false;
    }
    snprintf(g_device_name, sizeof(g_device_name), "%s",
             device_name && device_name[0] ? device_name : "Shelf");

    g_pid = -1;
    g_last_try_ms = 0;
    g_wait_logged = false;
    atomic_store(&g_stop, false);
    atomic_store(&g_streaming, false);
    if (pthread_create(&g_thread, NULL, airplay_bridge_thread, NULL) != 0) {
        shelf_log("airplay: bridge thread failed: %s", strerror(errno));
        unlink(AIRPLAY_FIFO);
        return false;
    }
    g_thread_started = true;
    atomic_store(&g_active, true);
    shelf_log("airplay: enabled (%s)", g_device_name);
    shelf_airplay_poll();
    return true;
}

void shelf_airplay_stop(void)
{
    if (!atomic_load(&g_active) && !g_thread_started) return;
    atomic_store(&g_stop, true);
    if (g_thread_started) {
        pthread_join(g_thread, NULL);
        g_thread_started = false;
    }
    airplay_close_audio();
    airplay_kill_pid();
    unlink(AIRPLAY_FIFO);
    atomic_store(&g_active, false);
    shelf_log("airplay: stopped");
}

bool shelf_airplay_is_active(void)
{
    return atomic_load(&g_active);
}

bool shelf_airplay_is_ready(void)
{
    return atomic_load(&g_active) && g_pid > 0 && shelf_dlna_network_ready();
}

bool shelf_airplay_is_streaming(void)
{
    return atomic_load(&g_streaming);
}

#ifdef HOST_PREVIEW
void shelf_airplay_preview_set(bool active, bool ready, bool streaming)
{
    atomic_store(&g_active, active);
    g_pid = ready ? 1 : -1;
    atomic_store(&g_streaming, streaming);
}
#endif
