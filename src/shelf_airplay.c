#include "shelf_airplay.h"
#include "shelf.h"
#include "shelf_audioc.h"
#include "shelf_audio.h"
#include "shelf_dlna.h"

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
    if (g_pid <= 0) return;
    kill(g_pid, SIGTERM);
    for (int i = 0; i < 20; i++) {
        int st = 0;
        pid_t r = waitpid(g_pid, &st, WNOHANG);
        if (r == g_pid) { g_pid = -1; return; }
        usleep(20000);
    }
    kill(g_pid, SIGKILL);
    waitpid(g_pid, NULL, 0);
    g_pid = -1;
}

bool shelf_airplay_start(const char * device_name)
{
    if (atomic_load(&g_active)) return true;
    if (shelf_dlna_is_active()) shelf_dlna_stop();
    if (atomic_load(&g_stop) && g_thread_started) {
        pthread_join(g_thread, NULL);
        g_thread_started = false;
    }

    unlink(AIRPLAY_FIFO);
    if (mkfifo(AIRPLAY_FIFO, 0666) != 0) {
        shelf_log("airplay: mkfifo failed: %s", strerror(errno));
        return false;
    }
    const char * name = device_name && device_name[0] ? device_name : "Shelf";
    const char * spath = getenv("SHELF_SHAIRPORT_PATH");
    if (!spath || !spath[0]) spath = "/usr/bin/shairport";

    pid_t pid = fork();
    if (pid < 0) {
        shelf_log("airplay: fork failed: %s", strerror(errno));
        unlink(AIRPLAY_FIFO);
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
        execl(spath, "shairport", "-a", name,
              "-M", "/tmp", "-b", "160", "-l", AIRPLAY_LOG,
              "-o", "pipe", "--", AIRPLAY_FIFO, (char *) NULL);
        _exit(127);
    }
    g_pid = pid;
    atomic_store(&g_stop, false);
    atomic_store(&g_streaming, false);
    if (pthread_create(&g_thread, NULL, airplay_bridge_thread, NULL) != 0) {
        shelf_log("airplay: bridge thread failed: %s", strerror(errno));
        airplay_kill_pid();
        unlink(AIRPLAY_FIFO);
        return false;
    }
    g_thread_started = true;
    atomic_store(&g_active, true);
    shelf_log("airplay: started (%s, pid=%d)", name, (int) pid);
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

bool shelf_airplay_is_streaming(void)
{
    return atomic_load(&g_streaming);
}
