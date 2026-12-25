#define _GNU_SOURCE
#include "emu_font.h"

#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <unistd.h>

#define EMU_FONT_FILE_MAX 16
#define EMU_FONT_DIR_MAX 12

struct emu_font_file {
    bool in_use;
    int refs;
    dev_t dev;
    ino_t ino;
    unsigned char * data;
    size_t size;
    bool mapped;
    char path[EMU_FONT_PATH_MAX];
};

static emu_font_file_t g_font_files[EMU_FONT_FILE_MAX];

static const char * const g_fallback_names[] = {
    "ui.ttf",
    "cjk.ttf",
    "korean.ttf",
    "thai.ttf",
    "hebrew.ttf",
    "arabic.ttf",
    "emoji.ttf",
    "latin.ttf",
};

static bool font_payload_valid(const unsigned char * data, size_t size)
{
    if (!data || size < 12) return false;
    /* OpenType/CFF outlines cannot be rasterized by stb_truetype. */
    if (data[0] == 'O' && data[1] == 'T' && data[2] == 'T' && data[3] == 'O')
        return false;
    return true;
}

static emu_font_file_t * open_font_file(const char * path, const struct stat * st)
{
    int fd = open(path, O_RDONLY | O_CLOEXEC);
    if (fd < 0) return NULL;
    unsigned char * data = NULL;
    size_t size = 0;
    bool mapped = false;
    void * map = mmap(NULL, (size_t) st->st_size, PROT_READ, MAP_PRIVATE, fd, 0);
    if (map != MAP_FAILED) {
        data = (unsigned char *) map;
        size = (size_t) st->st_size;
        mapped = true;
    } else {
        data = (unsigned char *) malloc((size_t) st->st_size);
        if (data) {
            size_t got = 0;
            while (got < (size_t) st->st_size) {
                ssize_t n = read(fd, data + got, (size_t) st->st_size - got);
                if (n < 0) {
                    if (errno == EINTR) continue;
                    break;
                }
                if (n == 0) break;
                got += (size_t) n;
            }
            if (got != (size_t) st->st_size) {
                free(data);
                data = NULL;
            }
            size = got;
        }
    }
    close(fd);
    if (!data || !font_payload_valid(data, size)) {
        if (data) {
            if (mapped) munmap(data, size);
            else free(data);
        }
        return NULL;
    }

    emu_font_file_t * file = NULL;
    for (int i = 0; i < EMU_FONT_FILE_MAX; i++) {
        if (!g_font_files[i].in_use) {
            file = &g_font_files[i];
            break;
        }
    }
    if (!file) {
        if (mapped) munmap(data, size);
        else free(data);
        return NULL;
    }
    memset(file, 0, sizeof(*file));
    file->in_use = true;
    file->refs = 0;
    file->dev = st->st_dev;
    file->ino = st->st_ino;
    file->data = data;
    file->size = size;
    file->mapped = mapped;
    snprintf(file->path, sizeof(file->path), "%s", path);
    return file;
}

bool emu_font_add(emu_font_set_t * set, const char * path)
{
    if (!set || !path || !path[0]) return false;
    if (set->count >= EMU_FONT_MAX_FACES) return false;

    struct stat st;
    if (stat(path, &st) != 0 || !S_ISREG(st.st_mode) || st.st_size < 12)
        return false;

    emu_font_file_t * file = NULL;
    bool created = false;
    for (int i = 0; i < EMU_FONT_FILE_MAX; i++) {
        emu_font_file_t * f = &g_font_files[i];
        if (f->in_use && f->dev == st.st_dev && f->ino == st.st_ino) {
            file = f;
            break;
        }
    }
    if (!file) {
        file = open_font_file(path, &st);
        created = file != NULL;
    }
    if (!file) return false;
    for (int i = 0; i < set->count; i++) {
        if (set->faces[i].file == file) {
            if (created) {
                if (file->mapped) munmap(file->data, file->size);
                else free(file->data);
                memset(file, 0, sizeof(*file));
            }
            return true;
        }
    }

    emu_font_face_t * face = &set->faces[set->count];
    memset(face, 0, sizeof(*face));
    int offset = stbtt_GetFontOffsetForIndex(file->data, 0);
    if (offset < 0 || !stbtt_InitFont(&face->info, file->data, offset)) {
        if (created) {
            if (file->mapped) munmap(file->data, file->size);
            else free(file->data);
            memset(file, 0, sizeof(*file));
        }
        return false;
    }
    face->file = file;
    file->refs++;
    set->count++;
    return true;
}

bool emu_font_add_named(emu_font_set_t * set, const char * name)
{
    if (!set || !name || !name[0]) return false;
    char dirs[EMU_FONT_DIR_MAX][EMU_FONT_PATH_MAX];
    int dir_count = 0;

    const char * explicit_dir = getenv("SHELF_FONT_DIR");
    if (explicit_dir && explicit_dir[0] && dir_count < EMU_FONT_DIR_MAX)
        snprintf(dirs[dir_count++], EMU_FONT_PATH_MAX, "%s", explicit_dir);

    const char * emu_font = getenv("SHELF_EMU_FONT");
    if (emu_font && emu_font[0] && dir_count < EMU_FONT_DIR_MAX) {
        const char * slash = strrchr(emu_font, '/');
        if (slash) {
            size_t n = (size_t) (slash - emu_font);
            if (n >= EMU_FONT_PATH_MAX) n = EMU_FONT_PATH_MAX - 1;
            memcpy(dirs[dir_count], emu_font, n);
            dirs[dir_count][n] = '\0';
            dir_count++;
        }
    }

    const char * root = getenv("SHELF_ROOT");
    if (root && root[0] && dir_count < EMU_FONT_DIR_MAX)
        snprintf(dirs[dir_count++], EMU_FONT_PATH_MAX, "%s/assets/fonts", root);

    static const char * const fixed_dirs[] = {
        "/opt/shelf/assets/fonts",
        "/card/assets/fonts",
        "/card/.Firmware/shelf/assets/fonts",
        "/r1fw/work/shelf_card/assets/fonts",
        "/r1fw/work/shelf_emu_card/assets/fonts",
        "assets/fonts",
        "fonts",
    };
    for (size_t i = 0; i < sizeof(fixed_dirs) / sizeof(fixed_dirs[0]) &&
                       dir_count < EMU_FONT_DIR_MAX; i++)
        snprintf(dirs[dir_count++], EMU_FONT_PATH_MAX, "%s", fixed_dirs[i]);

    for (int i = 0; i < dir_count; i++) {
        char path[EMU_FONT_PATH_MAX * 2];
        if (snprintf(path, sizeof(path), "%s/%s", dirs[i], name) >= (int) sizeof(path))
            continue;
        if (access(path, R_OK) != 0) continue;
        if (emu_font_add(set, path)) return true;
    }
    return false;
}

int emu_font_add_fallbacks(emu_font_set_t * set)
{
    int before = set ? set->count : 0;
    if (!set) return 0;
    for (size_t i = 0; i < sizeof(g_fallback_names) / sizeof(g_fallback_names[0]); i++)
        emu_font_add_named(set, g_fallback_names[i]);
    return set->count - before;
}

void emu_font_clear(emu_font_set_t * set)
{
    if (!set) return;
    for (int i = 0; i < set->count; i++) {
        emu_font_file_t * file = set->faces[i].file;
        if (!file) continue;
        file->refs--;
        if (file->refs <= 0) {
            if (file->mapped) munmap(file->data, file->size);
            else free(file->data);
            memset(file, 0, sizeof(*file));
        }
    }
    memset(set, 0, sizeof(*set));
}

int emu_font_find(const emu_font_set_t * set, int codepoint)
{
    if (!set) return -1;
    for (int i = 0; i < set->count; i++) {
        if (stbtt_FindGlyphIndex(&set->faces[i].info, codepoint) != 0)
            return i;
    }
    return -1;
}

int emu_font_primary(const emu_font_set_t * set, int codepoint)
{
    if (!set || set->count <= 0) return -1;
    int idx = emu_font_find(set, codepoint);
    return idx >= 0 ? idx : 0;
}

const char * emu_font_face_path(const emu_font_set_t * set, int index)
{
    if (!set || index < 0 || index >= set->count || !set->faces[index].file)
        return "";
    return set->faces[index].file->path;
}
