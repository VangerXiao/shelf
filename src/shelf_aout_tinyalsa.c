/* tinyalsa output for the R1: stereo S16_LE. The internal codec is card 0,
 * device 0; external USB Audio class cards are discovered from
 * /proc/asound/cards. The period size and count mirror the settings the Compas
 * player validated on this hardware (period_count 4 is required; 1024 frames
 * keeps pause/resume responsive). */
#include "shelf_aout.h"
#include "shelf.h"

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

#include <tinyalsa/asoundlib.h>

#define AOUT_INTERNAL_CARD 0
#define AOUT_DEVICE 0
#define AOUT_PERIOD_SIZE 1024
#define AOUT_PERIOD_COUNT 4

struct shelf_aout {
    struct pcm * pcm;
    unsigned int rate;
    int card;
};

static char * trim(char * s)
{
    while (*s == ' ' || *s == '\t') s++;
    size_t n = strlen(s);
    while (n > 0 && (s[n - 1] == ' ' || s[n - 1] == '\t' ||
                     s[n - 1] == '\r' || s[n - 1] == '\n'))
        s[--n] = '\0';
    return s;
}

/* /proc/asound/cards lines:
 *  1 [KTUSBAudio     ]: USB-Audio - KT USB Audio
 *                       KT USB Audio at usb-...
 */
static int usb_dac_from_cards(int * card_out, char * label, size_t label_size)
{
    FILE * f = fopen("/proc/asound/cards", "r");
    if (!f) return 0;
    char line[256];
    int found = 0;
    while (fgets(line, sizeof(line), f)) {
        char * lb = strchr(line, '[');
        if (!lb) continue;
        int card = -1;
        if (sscanf(line, " %d", &card) != 1 || card < 0) continue;
        if (card == AOUT_INTERNAL_CARD) continue;
        char * rb = strchr(lb, ']');
        if (!rb) continue;
        *rb = '\0';
        char * id = trim(lb + 1);
        int usb = strncasecmp(id, "USB", 3) == 0 ||
                  strstr(line, "USB-Audio") != NULL;
        if (!usb) {
            /* Driver/description follows "]:"; check it too. */
            char * desc = rb + 1;
            if (*desc == ':') desc++;
            if (strstr(desc, "USB-Audio") || strstr(desc, "USB Audio"))
                usb = 1;
        }
        if (!usb) continue;
        char * desc = rb + 1;
        if (*desc == ':') desc++;
        desc = trim(desc);
        char * dash = strstr(desc, " - ");
        if (dash) desc = dash + 3;
        snprintf(label, label_size, "%s", trim(desc));
        if (!label[0]) snprintf(label, label_size, "%s", id);
        *card_out = card;
        found = 1;
        break;
    }
    fclose(f);
    return found;
}

int shelf_aout_list_devices(shelf_aout_device_t * out, int max)
{
    if (!out || max <= 0) return 0;
    int n = 0;
    memset(&out[n], 0, sizeof(out[n]));
    snprintf(out[n].id, sizeof(out[n].id), "internal");
    snprintf(out[n].label, sizeof(out[n].label), "内置音频");
    out[n].card = AOUT_INTERNAL_CARD;
    out[n].device = AOUT_DEVICE;
    out[n].usb = 0;
    n++;

    int card = -1;
    char label[64] = "";
    if (n < max && usb_dac_from_cards(&card, label, sizeof(label))) {
        memset(&out[n], 0, sizeof(out[n]));
        snprintf(out[n].id, sizeof(out[n].id), "usb_dac");
        snprintf(out[n].label, sizeof(out[n].label), "%s", label);
        out[n].card = card;
        out[n].device = AOUT_DEVICE;
        out[n].usb = 1;
        n++;
    }
    return n;
}

shelf_aout_t * shelf_aout_open(int card, int device, unsigned int rate, unsigned int channels)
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

    struct pcm * pcm = pcm_open((unsigned int) card, (unsigned int) device,
                                PCM_OUT, &config);
    if (!pcm || !pcm_is_ready(pcm)) {
        shelf_log("audio: pcm_open card %d device %d %uHz %u ch failed: %s",
                  card, device, rate, channels,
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
    a->card = card;
    shelf_log("audio: pcm card %d device %d %uHz %u ch, period %dx%d",
              card, device, rate, channels, AOUT_PERIOD_SIZE, AOUT_PERIOD_COUNT);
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

int shelf_aout_set_volume_raw(int card, int raw)
{
    if (card != AOUT_INTERNAL_CARD) return 0;
    struct mixer * mixer = mixer_open((unsigned int) card);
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
