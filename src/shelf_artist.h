#ifndef SHELF_ARTIST_H
#define SHELF_ARTIST_H

#include <stdbool.h>

#define SHELF_ARTIST_NAME_MAX 192
#define SHELF_ARTIST_PARTS_MAX 16

enum {
    SHELF_ARTIST_SEP_SEMICOLON  = 1u << 0, /* ; and full-width ； */
    SHELF_ARTIST_SEP_SLASH      = 1u << 1, /* / and full-width ／ */
    SHELF_ARTIST_SEP_AMPERSAND  = 1u << 2, /* & and full-width ＆ */
    SHELF_ARTIST_SEP_COMMA      = 1u << 3, /* , and full-width ， */
    SHELF_ARTIST_SEP_FEAT       = 1u << 4, /* feat. ft. featuring */
    SHELF_ARTIST_SEP_IDEO_COMMA = 1u << 5, /* 、 ideographic comma */
    SHELF_ARTIST_SEP_X          = 1u << 6, /* x (lowercase), × */
    SHELF_ARTIST_SEP_PLUS       = 1u << 7, /* + and full-width ＋ */
    SHELF_ARTIST_SEP_WITH       = 1u << 8, /* with (outside brackets) */
    SHELF_ARTIST_SEP_AND        = 1u << 9, /* and (outside brackets) */
};

#define SHELF_ARTIST_SEP_DEFAULT \
    (SHELF_ARTIST_SEP_SEMICOLON | SHELF_ARTIST_SEP_SLASH | \
     SHELF_ARTIST_SEP_AMPERSAND | SHELF_ARTIST_SEP_COMMA | \
     SHELF_ARTIST_SEP_IDEO_COMMA | SHELF_ARTIST_SEP_FEAT)

void shelf_artist_config_load(void);
bool shelf_artist_split_artists(void);
void shelf_artist_set_split_artists(bool on);
bool shelf_artist_split_album_artists(void);
void shelf_artist_set_split_album_artists(bool on);
unsigned shelf_artist_separators(void);
void shelf_artist_set_separators(unsigned separators);

/* Splits a multi-artist tag such as "A & B" or "A feat. B" into the names
 * configured by the separator bits. Names listed in artist_exceptions.txt
 * (default AC/DC) are kept whole. Returns the number of names (>1 when split),
 * or 0 when the text is a single name and should be used unchanged. */
int shelf_artist_split_names(const char * text, unsigned separators,
                             char out[][SHELF_ARTIST_NAME_MAX], int max);

#endif
