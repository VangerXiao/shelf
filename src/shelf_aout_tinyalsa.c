/* tinyalsa output for the R1: card 0, device 0, stereo S16_LE. The period size
 * and count mirror the settings the Compas player validated on this hardware
 * (period_count 4 is required; 1024 frames keeps pause/resume responsive). */
#include "shelf_aout.h"
#include "shelf.h"

#include <errno.h>
#include <stdlib.h>
#include <string.h>

#include <tinyalsa/asoundlib.h>

#define AOUT_CARD 0
#define AOUT_DEVICE 0
#define AOUT_PERIOD_SIZE 1024
#define AOUT_PERIOD_COUNT 4

struct shelf_aout {
    struct pcm * pcm;
    unsigned int rate;
};

shelf_aout_t * shelf_aout_open(unsigned int rate, unsigned int channels)
{
    struct pcm_config config;
    memset(&config, 0, sizeof(config));
    config.channels = channels;
    config.rate = rate;
    config.format = PCM_FORMAT_S16_LE;
    config.period_size = AOUT_PERIOD_SIZE;
    config.period_count = AOUT_PERIOD_COUNT;
    config.start_threshold = (unsigned long) config.period_size * config.period_count;
    config.stop_threshold = (unsigned long) config.period_size * config.period_count;

    struct pcm * pcm = pcm_open(AOUT_CARD, AOUT_DEVICE, PCM_OUT, &config);
    if (!pcm || !pcm_is_ready(pcm)) {
        shelf_log("audio: pcm_open %uHz %u ch failed: %s", rate, channels,
                  pcm ? pcm_get_error(pcm) : "out of memory");
        if (pcm) pcm_close(pcm);
        return NULL;
    }

    shelf_aout_t * a = (shelf_aout_t *) calloc(1, sizeof(*a));
    if (!a) {
        pcm_close(pcm);
        return NULL;
    }
    a->pcm = pcm;
    a->rate = rate;
    shelf_log("audio: pcm card %d device %d %uHz %u ch, period %dx%d",
              AOUT_CARD, AOUT_DEVICE, rate, channels, AOUT_PERIOD_SIZE, AOUT_PERIOD_COUNT);
    return a;
}

int shelf_aout_write(shelf_aout_t * a, const int16_t * frames, unsigned int frame_count)
{
    if (!a || !a->pcm) return -1;
    int r = pcm_writei(a->pcm, frames, frame_count);
    if (r == -EPIPE) {
        shelf_log("audio: xrun, preparing PCM again");
        if (pcm_prepare(a->pcm) == 0)
            r = pcm_writei(a->pcm, frames, frame_count);
    }
    if (r < 0) {
        shelf_log("audio: pcm_writei failed: %d (%s)", r, pcm_get_error(a->pcm));
        return -1;
    }
    return 0;
}

void shelf_aout_drain(shelf_aout_t * a)
{
    if (a && a->pcm) pcm_drain(a->pcm);
}

void shelf_aout_close(shelf_aout_t * a)
{
    if (!a) return;
    if (a->pcm) pcm_close(a->pcm);
    free(a);
}

int shelf_aout_set_volume_raw(int raw)
{
    struct mixer * mixer = mixer_open(AOUT_CARD);
    if (!mixer) return 0;
    struct mixer_ctl * left = mixer_get_ctl_by_name(mixer, "Left Playback Volume");
    struct mixer_ctl * right = mixer_get_ctl_by_name(mixer, "Right Playback Volume");
    int ok = 0;
    if (left && right) {
        int a = mixer_ctl_set_value(left, 0, raw);
        int b = mixer_ctl_set_value(right, 0, raw);
        if (a == 0 && b == 0) ok = 1;
    }
    if (mixer) mixer_close(mixer);
    return ok;
}
