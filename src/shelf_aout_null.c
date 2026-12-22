/* Host preview sink: consumes frames at the nominal sample rate instead of
 * opening a real PCM device, so the daemon's decoding and state machine can be
 * tested on a PC. Set SHELFD_NULL_FAST=1 to skip the pacing. */
#include "shelf_aout.h"
#include "shelf.h"

#include <stdlib.h>
#include <string.h>
#include <unistd.h>

struct shelf_aout {
    unsigned int rate;
    int realtime;
};

shelf_aout_t * shelf_aout_open(unsigned int rate, unsigned int channels)
{
    shelf_aout_t * a = (shelf_aout_t *) calloc(1, sizeof(*a));
    if (!a) return NULL;
    a->rate = rate;
    a->realtime = getenv("SHELFD_NULL_FAST") == NULL;
    shelf_log("audio: null sink %uHz %u ch", rate, channels);
    return a;
}

int shelf_aout_write(shelf_aout_t * a, const int16_t * frames, unsigned int frame_count)
{
    (void) frames;
    if (!a) return -1;
    if (a->realtime && a->rate > 0) {
        unsigned long long usec = (unsigned long long) frame_count * 1000000ull / a->rate;
        if (usec > 0) usleep((useconds_t) usec);
    }
    return 0;
}

void shelf_aout_drain(shelf_aout_t * a)
{
    (void) a;
}

void shelf_aout_close(shelf_aout_t * a)
{
    free(a);
}

int shelf_aout_set_volume_raw(int raw)
{
    (void) raw;
    return 0;
}
