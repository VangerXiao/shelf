#include "shelf_audio.h"
#include "shelf_sdb.h"

#include <errno.h>
#include <fcntl.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

int shelf_audio_command(const char * fmt, ...)
{
    char line[1024];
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
    out->rgain_clip = true;
    FILE * f = fopen(SHELFD_STATE, "r");
    if (!f) return false;

    char line[SHELF_AUDIO_PATH_LEN + 64];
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
        else if (strcmp(key, "scanning") == 0) out->scanning = atoi(val) != 0;
        else if (strcmp(key, "major_scan") == 0) out->major_scan = atoi(val) != 0;
        else if (strcmp(key, "scan_done") == 0) out->scan_done = atoi(val);
        else if (strcmp(key, "scan_total") == 0) out->scan_total = atoi(val);
        else if (strcmp(key, "db_rev") == 0) out->db_rev = (uint32_t) strtoul(val, NULL, 10);
        else if (strcmp(key, "position_ms") == 0) out->position_ms = strtoull(val, NULL, 10);
        else if (strcmp(key, "duration_ms") == 0) out->duration_ms = strtoull(val, NULL, 10);
        else if (strcmp(key, "title") == 0) copy_line(out->title, sizeof(out->title), val);
        else if (strcmp(key, "path") == 0) copy_line(out->path, sizeof(out->path), val);
        else if (strcmp(key, "artist") == 0) copy_line(out->artist, sizeof(out->artist), val);
        else if (strcmp(key, "album") == 0) copy_line(out->album, sizeof(out->album), val);
        else if (strcmp(key, "track_no") == 0) out->track_no = atoi(val);
        else if (strcmp(key, "error") == 0) copy_line(out->error, sizeof(out->error), val);
        else if (strcmp(key, "mode") == 0) copy_line(out->mode, sizeof(out->mode), val);
        else if (strcmp(key, "rgain") == 0) copy_line(out->rgain, sizeof(out->rgain), val);
        else if (strcmp(key, "rgain_preamp") == 0) out->rgain_preamp = strtof(val, NULL);
        else if (strcmp(key, "rgain_untagged") == 0) out->rgain_untagged = strtof(val, NULL);
        else if (strcmp(key, "rgain_clip") == 0) out->rgain_clip = atoi(val) != 0;
        else if (strcmp(key, "queue") == 0) out->queue = atoi(val);
        else if (strcmp(key, "qpos") == 0) out->qpos = atoi(val);
        else if (strcmp(key, "played") == 0) out->played = atoi(val) != 0;
    }
    fclose(f);
    if (!out->mode[0]) snprintf(out->mode, sizeof(out->mode), "repeat_all");
    if (!out->rgain[0]) snprintf(out->rgain, sizeof(out->rgain), "off");
    return have_state;
}

static bool parse_list_line(char * line, shelf_audio_track_t * t)
{
    char * nl = strpbrk(line, "\r\n");
    if (nl) *nl = '\0';
    if (line[0] == '\0') return false;

    char * field[11];
    int nf = 0;
    char * p = line;
    while (nf < 11) {
        field[nf++] = p;
        char * tab = strchr(p, '\t');
        if (!tab) break;
        *tab = '\0';
        p = tab + 1;
    }
    if (nf < 7) return false;

    memset(t, 0, sizeof(*t));
    if (snprintf(t->path, sizeof(t->path), "%s", field[0]) >= (int) sizeof(t->path))
        return false;
    snprintf(t->title, sizeof(t->title), "%s", field[1]);
    snprintf(t->artist, sizeof(t->artist), "%s", field[2]);
    snprintf(t->album, sizeof(t->album), "%s", field[3]);
    t->duration_ms = strtoull(field[4], NULL, 10);
    snprintf(t->format, sizeof(t->format), "%s", field[5]);
    t->track = atoi(field[6]);
    if (nf > 7) snprintf(t->album_artist, sizeof(t->album_artist), "%s", field[7]);
    if (nf > 8) t->disc = atoi(field[8]);
    if (nf > 9) t->sample_rate = (uint32_t) strtoul(field[9], NULL, 10);
    if (nf > 10) t->year = atoi(field[10]);
    t->cover_key = shelf_sdb_compute_cover_key(
        t->album_artist[0] ? t->album_artist : t->artist, t->album, t->path);
    return true;
}

bool shelf_audio_read_track(int index, shelf_audio_track_t * out)
{
    if (!out || index < 0) return false;
    char sdb_path[SHELF_PATH_LEN];
    shelf_sdb_default_path(sdb_path, sizeof(sdb_path));
    shelf_sdb_t db;
    if (shelf_sdb_open(&db, sdb_path)) {
        bool ok = shelf_sdb_get_audio_track(&db, index, out);
        shelf_sdb_close(&db);
        if (ok) return true;
    }

    FILE * f = fopen(SHELFD_LIST, "r");
    if (!f) return false;

    int n = 0;
    char line[4096];
    shelf_audio_track_t tmp;
    bool found = false;
    while (fgets(line, sizeof(line), f)) {
        if (!parse_list_line(line, &tmp)) continue;
        if (n == index) {
            *out = tmp;
            found = true;
            break;
        }
        n++;
    }
    fclose(f);
    return found;
}

int shelf_audio_read_list(shelf_audio_track_t ** tracks, int * count)
{
    if (tracks) *tracks = NULL;
    if (count) *count = 0;

    char sdb_path[SHELF_PATH_LEN];
    shelf_sdb_default_path(sdb_path, sizeof(sdb_path));
    shelf_sdb_t db;
    if (shelf_sdb_open(&db, sdb_path)) {
        int n = shelf_sdb_track_count(&db);
        if (n > 0) {
            shelf_audio_track_t * list = (shelf_audio_track_t *) calloc((size_t) n, sizeof(*list));
            if (list) {
                int out_n = 0;
                for (int i = 0; i < n; i++) {
                    if (shelf_sdb_get_audio_track(&db, i, &list[out_n])) out_n++;
                }
                shelf_sdb_close(&db);
                if (tracks) *tracks = list;
                else free(list);
                if (count) *count = out_n;
                return out_n;
            }
        }
        shelf_sdb_close(&db);
    }

    FILE * f = fopen(SHELFD_LIST, "r");
    if (!f) return 0;

    shelf_audio_track_t * list = NULL;
    int n = 0;
    int cap = 0;
    char line[4096];
    shelf_audio_track_t tmp;
    while (fgets(line, sizeof(line), f)) {
        if (!parse_list_line(line, &tmp)) continue;
        if (n == cap) {
            int ncap = cap ? cap * 2 : 64;
            shelf_audio_track_t * grown =
                (shelf_audio_track_t *) realloc(list, (size_t) ncap * sizeof(*grown));
            if (!grown) break;
            list = grown;
            cap = ncap;
        }
        list[n++] = tmp;
    }
    fclose(f);
    if (tracks) *tracks = list;
    else free(list);
    if (count) *count = n;
    return n;
}

void shelf_audio_free_list(shelf_audio_track_t * tracks, int count)
{
    (void) count;
    free(tracks);
}

int shelf_audio_write_queue(const int * indices, int count)
{
    if (count < 0) count = 0;
    FILE * f = fopen(SHELFD_QUEUE_REQ ".tmp", "w");
    if (!f) return -1;
    for (int i = 0; i < count; i++)
        fprintf(f, "%d\n", indices ? indices[i] : 0);
    fclose(f);
    if (rename(SHELFD_QUEUE_REQ ".tmp", SHELFD_QUEUE_REQ) != 0) {
        unlink(SHELFD_QUEUE_REQ ".tmp");
        return -1;
    }
    return 0;
}

int shelf_audio_read_queue(int * indices, int max, int * count)
{
    if (count) *count = 0;
    FILE * f = fopen(SHELFD_QUEUE, "r");
    if (!f) return 0;
    int n = 0;
    char line[64];
    while (fgets(line, sizeof(line), f)) {
        int v = atoi(line);
        if (v < 0) continue;
        if (indices && n < max) indices[n] = v;
        n++;
    }
    fclose(f);
    if (count) *count = n;
    return n;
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
