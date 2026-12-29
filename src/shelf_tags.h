#ifndef SHELF_TAGS_H
#define SHELF_TAGS_H

#include <stdint.h>

#define SHELF_TITLE_LEN 256
#define SHELF_ARTIST_LEN 192
#define SHELF_ALBUM_LEN 192
#define SHELF_ALBUM_ARTIST_LEN 192
#define SHELF_GENRE_LEN 96

/* Metadata read from an audio file without decoding its audio payload.
 * Fields that the file does not carry are left empty/zero; the caller
 * supplies a filename-based title fallback. */
typedef struct {
    char title[SHELF_TITLE_LEN];
    char artist[SHELF_ARTIST_LEN];
    char album[SHELF_ALBUM_LEN];
    char album_artist[SHELF_ALBUM_ARTIST_LEN];
    char genre[SHELF_GENRE_LEN];
    int track;
    int disc;
    int year;
    uint64_t duration_ms;
    uint32_t sample_rate;
    uint32_t channels;
    /* ReplayGain gains in dB & linear peaks; flags tell whether the file carried them. */
    float rg_track_gain;
    float rg_album_gain;
    float rg_track_peak;
    float rg_album_peak;
    uint8_t has_rg_track;
    uint8_t has_rg_album;
    uint8_t has_rg_track_peak;
    uint8_t has_rg_album_peak;
} shelf_tags_t;

void shelf_tags_clear(shelf_tags_t * tags);
void shelf_tags_read(const char * path, shelf_tags_t * tags);

#endif
