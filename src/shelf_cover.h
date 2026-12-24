#ifndef SHELF_COVER_H
#define SHELF_COVER_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* Finds the best cover image for a track (embedded picture first, then sidecar
 * cover/folder/album/front files next to it). Returns malloc'ed encoded bytes. */
bool shelf_cover_load_source(const char * track_path, uint8_t ** data, size_t * size,
                             bool * is_jpeg);

bool shelf_cover_is_jpeg_file(const char * path);

/* Find a sidecar cover image next to a track (cover/folder/album/front).
 * Embedded covers have no file path and return false. */
bool shelf_cover_find_file(const char * track_path, char * out, size_t cap);

/* Decodes a baseline JPEG (memory or file) into an RGB565 image of side x side. */
bool shelf_cover_decode_jpeg_mem(const uint8_t * data, size_t size, int side,
                                 uint16_t * out);
bool shelf_cover_decode_jpeg_file(const char * path, int side, uint16_t * out);

#endif
