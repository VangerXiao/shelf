#include "shelf_audio.h"

#include <errno.h>
#include <fcntl.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

int shelf_audio_command(const char * fmt, ...)
{
    char line[256];
    va_list ap;
    va_start(ap, fmt);
    int n = vsnprintf(line, sizeof(line) - 2, fmt, ap);
    va_end(ap);
    if (n < 0) return -1;
    if (n > (int) sizeof(line) - 2) n = (int) sizeof(line) - 2;
    line[n++] = '\n';
    line[n] = '\0';

    int fd = open(SHELFD_FIFO, O_WRONLY | O_NONBLOCK | O_CLOEXEC);
    if (fd < 0) return -1;
    ssize_t done = 0;
    while (done < n) {
        ssize_t w = write(fd, line + done, (size_t) (n - done));
        if (w < 0) {
            if (errno == EINTR) continue;
            close(fd);
            return -1;
        }
        done += w;
    }
    close(fd);
    return 0;
}

static void copy_line(char * dst, size_t size, const char * src)
{
    if (size == 0) return;
    snprintf(dst, size, "%s", src);
    size_t n = strlen(dst);
    while (n > 0 && (dst[n - 1] == '\n' || dst[n - 1] == '\r')) dst[--n] = '\0';
}

bool shelf_audio_read_state(shelf_audio_state_t * out)
{
    if (!out) return false;
    memset(out, 0, sizeof(*out));
    FILE * f = fopen(SHELFD_STATE, "r");
    if (!f) return false;

    char line[512];
    bool have_state = false;
    while (fgets(line, sizeof(line), f)) {
        char * nl = strpbrk(line, "\r\n");
        if (nl) *nl = '\0';
        char * eq = strchr(line, '=');
        if (!eq) continue;
        *eq = '\0';
        const char * key = line;
        const char * val = eq + 1;
        if (strcmp(key, "state") == 0) {
            if (strcmp(val, "playing") == 0) out->state = SHELF_AUDIO_PLAYING;
            else if (strcmp(val, "paused") == 0) out->state = SHELF_AUDIO_PAUSED;
            else out->state = SHELF_AUDIO_STOPPED;
            have_state = true;
        } else if (strcmp(key, "track") == 0) out->track = atoi(val);
        else if (strcmp(key, "total") == 0) out->total = atoi(val);
        else if (strcmp(key, "volume") == 0) out->volume = atoi(val);
        else if (strcmp(key, "position_ms") == 0) out->position_ms = strtoull(val, NULL, 10);
        else if (strcmp(key, "duration_ms") == 0) out->duration_ms = strtoull(val, NULL, 10);
        else if (strcmp(key, "title") == 0) copy_line(out->title, sizeof(out->title), val);
        else if (strcmp(key, "error") == 0) copy_line(out->error, sizeof(out->error), val);
    }
    fclose(f);
    return have_state;
}

int shelf_audio_read_list(char *** paths, int * count)
{
    if (paths) *paths = NULL;
    if (count) *count = 0;

    FILE * f = fopen(SHELFD_LIST, "r");
    if (!f) return 0;

    char ** list = NULL;
    int n = 0;
    int cap = 0;
    char line[1024];
    while (fgets(line, sizeof(line), f)) {
        char * nl = strpbrk(line, "\r\n");
        if (nl) *nl = '\0';
        if (line[0] == '\0') continue;
        if (n == cap) {
            int ncap = cap ? cap * 2 : 32;
            char ** grown = (char **) realloc(list, (size_t) ncap * sizeof(*list));
            if (!grown) break;
            list = grown;
            cap = ncap;
        }
        list[n] = strdup(line);
        if (!list[n]) break;
        n++;
    }
    fclose(f);
    if (paths) *paths = list;
    else {
        for (int i = 0; i < n; i++) free(list[i]);
        free(list);
    }
    if (count) *count = n;
    return n;
}

void shelf_audio_free_list(char ** paths, int count)
{
    for (int i = 0; i < count; i++) free(paths[i]);
    free(paths);
}

void shelf_audio_track_title(const char * path, char * out, size_t size)
{
    if (!out || size == 0) return;
    out[0] = '\0';
    if (!path) return;
    const char * base = strrchr(path, '/');
    base = base ? base + 1 : path;
    snprintf(out, size, "%s", base);
    char * dot = strrchr(out, '.');
    if (dot && dot != out) *dot = '\0';
}

void shelf_audio_format_time(uint64_t ms, char * out, size_t size)
{
    if (!out || size == 0) return;
    unsigned long long total_seconds = ms / 1000ull;
    unsigned long long minutes = total_seconds / 60ull;
    unsigned long long seconds = total_seconds % 60ull;
    snprintf(out, size, "%llu:%02llu", minutes, seconds);
}
