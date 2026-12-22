#ifndef SHELF_AOUT_H
#define SHELF_AOUT_H

#include <stdint.h>

typedef struct shelf_aout shelf_aout_t;

shelf_aout_t * shelf_aout_open(unsigned int rate, unsigned int channels);
int shelf_aout_write(shelf_aout_t * a, const int16_t * frames, unsigned int frame_count);
void shelf_aout_drain(shelf_aout_t * a);
void shelf_aout_close(shelf_aout_t * a);

/* Sets the codec's Left/Right Playback Volume raw value. Returns 1 when the
 * hardware volume controls were written, 0 when unavailable. Raw 0 is the
 * loudest setting; higher values attenuate. */
int shelf_aout_set_volume_raw(int raw);

#endif
