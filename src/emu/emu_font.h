#ifndef SHELF_EMU_FONT_H
#define SHELF_EMU_FONT_H

#include <stdbool.h>
#include <stddef.h>

#include "../../third_party/cpymo/stb/stb_truetype.h"

/* Shared stb_truetype fallback chain for the foreground helpers (PyMO, ONS,
 * video OSD). Font files stay mmap()ed and are shared across all pixel sizes;
 * each face only holds a stbtt_fontinfo view into the mapped file. */

#define EMU_FONT_MAX_FACES 12
#define EMU_FONT_PATH_MAX 768

typedef struct emu_font_file emu_font_file_t;

typedef struct {
    stbtt_fontinfo info;
    emu_font_file_t * file;
} emu_font_face_t;

typedef struct {
    emu_font_face_t faces[EMU_FONT_MAX_FACES];
    int count;
} emu_font_set_t;

/* Adds one TTF/OTF face (mmap shared by path/dev/ino; OpenType CFF/OTTO
 * payloads are supported by the vendored stb_truetype). Returns true when
 * usable. */
bool emu_font_add(emu_font_set_t * set, const char * path);

/* Adds the first matching <name> found in the standard font asset dirs. */
bool emu_font_add_named(emu_font_set_t * set, const char * name);

/* Appends the standard fallback chain (ui.ttf, cjk.ttf, korean.ttf,
 * thai.ttf, hebrew.ttf, arabic.ttf, emoji.ttf, latin.ttf). Duplicate files
 * are skipped automatically. Returns the number of faces appended. */
int emu_font_add_fallbacks(emu_font_set_t * set);

/* Releases the set's references. */
void emu_font_clear(emu_font_set_t * set);

/* Returns the first face index containing codepoint, or -1. */
int emu_font_find(const emu_font_set_t * set, int codepoint);

/* Like emu_font_find(), but falls back to face 0 when nothing matches. */
int emu_font_primary(const emu_font_set_t * set, int codepoint);

const char * emu_font_face_path(const emu_font_set_t * set, int index);

#endif
