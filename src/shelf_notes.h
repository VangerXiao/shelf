#ifndef SHELF_NOTES_H
#define SHELF_NOTES_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define SHELF_NOTE_TITLE_MAX 128
#define SHELF_NOTE_BODY_MAX 32768
#define SHELF_NOTE_FILE_MAX 96
#define SHELF_NOTE_PREVIEW_MAX 160

typedef struct {
    char file[SHELF_NOTE_FILE_MAX];
    char title[SHELF_NOTE_TITLE_MAX];
    char preview[SHELF_NOTE_PREVIEW_MAX];
    int64_t updated;
} shelf_note_info_t;

void shelf_notes_init(void);
int shelf_notes_list(shelf_note_info_t * out, int max);
bool shelf_notes_load(const char * file, char * title, size_t title_size,
                      char * body, size_t body_size, int64_t * updated);
bool shelf_notes_save(const char * file, const char * title, const char * body,
                      char * out_file, size_t out_file_size);
bool shelf_notes_delete(const char * file);
bool shelf_notes_exists(const char * file);

#endif
