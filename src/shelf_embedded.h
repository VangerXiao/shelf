#ifndef SHELF_EMBEDDED_H
#define SHELF_EMBEDDED_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define SHELF_EMBED_COVER  1u
#define SHELF_EMBED_LYRICS 2u

typedef struct {
    uint8_t * cover;
    size_t cover_size;
    char * lyrics;
    bool cover_front;
} shelf_embedded_t;

/* Reads the cover picture and/or lyrics stored inside an audio file's tags
 * (ID3v2 APIC/PIC/USLT/SYLT for MP3/AAC/WAV/AIFF, FLAC PICTURE and Vorbis
 * comments, Ogg/Opus METADATA_BLOCK_PICTURE/COVERART/LYRICS, MP4 covr/lyr).
 * Fields not requested are left NULL. */
bool shelf_embedded_read(const char * path, unsigned want, shelf_embedded_t * out);
void shelf_embedded_free(shelf_embedded_t * e);

#endif
