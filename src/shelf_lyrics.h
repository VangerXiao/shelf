#ifndef SHELF_LYRICS_H
#define SHELF_LYRICS_H

#include <stdbool.h>
#include <stdint.h>

#define SHELF_LYRIC_MAX_SUB 4

typedef struct {
    bool split_trans;     /* Separate translations / multi-lang entries onto lines */
    bool smart_split;     /* Run inline smart language splitting (EN/JP/KR <-> ZH) */
    bool sys_lang_first;  /* Promote current system language (Chinese) to sub[0] */
} shelf_lyrics_opts_t;

typedef struct {
    uint64_t time_ms;
    char * text;                      /* Primary line (always == sub[0]) */
    char * sub[SHELF_LYRIC_MAX_SUB];  /* sub[0] = primary, sub[1..3] = translations */
    int sub_count;
} shelf_lyric_line_t;

typedef struct {
    shelf_lyric_line_t * lines;
    int count;
    bool synced;
    char * arena;
    char source[800];
} shelf_lyrics_t;

/* Finds lyrics for a track using current shelf_ui_config lyrics options. */
bool shelf_lyrics_load(const char * track_path, const char * title, shelf_lyrics_t * out);
bool shelf_lyrics_parse_string(const char * utf8_text, shelf_lyrics_t * out);
bool shelf_lyrics_parse_string_opts(const char * utf8_text,
                                    const shelf_lyrics_opts_t * opts,
                                    shelf_lyrics_t * out);
void shelf_lyrics_free(shelf_lyrics_t * lyrics);
int shelf_lyrics_line_at(const shelf_lyrics_t * lyrics, uint64_t pos_ms);

/* Splits an inline bilingual/trilingual string in-place into sub-lines.
 * Uses current smart-split setting when called directly for live streams. */
int shelf_lyrics_split_inline(char * text, char * out_parts[], int max_parts);

/* Reorder sub[0..sub_count-1] in place so Chinese comes first when sys_lang_first is enabled. */
void shelf_lyrics_apply_lang_order(char * sub[], int sub_count, bool sys_lang_first);

#endif
