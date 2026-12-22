#ifndef SHELF_AIFF_H
#define SHELF_AIFF_H

#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>

typedef struct {
    int channels;
    uint32_t sample_rate;
    uint64_t frames;
    int bits;
    bool little_endian;   /* AIFC 'sowt' */
    uint64_t data_offset; /* absolute offset of the first sample */
    uint64_t data_bytes;  /* bytes available in the SSND data area */
} shelf_aiff_info_t;

/* Parses an AIFF/AIFC header. Supports uncompressed PCM (NONE/twos/sowt,
 * 8/16/24/32-bit); returns false for other compression types or bad files. */
bool shelf_aiff_read_info(FILE * f, shelf_aiff_info_t * out);

#endif
