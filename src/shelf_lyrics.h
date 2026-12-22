#ifndef SHELF_LYRICS_H
#define SHELF_LYRICS_H

#include <stdbool.h>
#include <stdint.h>

typedef struct {
    uint64_t time_ms;
    char * text;
} shelf_lyric_line_t;

typedef struct {
    shelf_lyric_line_t * lines;
    int count;
    bool synced;
    char * arena;
    char source[800];
} shelf_lyrics_t;

/* Finds lyrics for a track: <name>.lrc, <title>.lrc, the lyrics embedded in
 * the file's tags, then <name>.txt / <title>.txt. Supports UTF-8 (with or
 * without BOM), UTF-16 BOM and Latin-1; parses LRC timestamps, multiple
 * timestamps per line, [offset:] and strips enhanced-LRC word stamps. */
bool shelf_lyrics_load(const char * track_path, const char * title, shelf_lyrics_t * out);
void shelf_lyrics_free(shelf_lyrics_t * lyrics);
int shelf_lyrics_line_at(const shelf_lyrics_t * lyrics, uint64_t pos_ms);

#endif
