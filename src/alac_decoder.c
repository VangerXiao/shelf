#include "alac_decoder.h"
#include "mp4_demux.h"
#include "alacdec.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define ALAC_AU_START (256u * 1024u)
#define ALAC_AU_MAX   (4u * 1024u * 1024u)

struct alac_decoder {
    mp4_demux_t * demux;
    alacdec_t * alac;
    unsigned int channels;
    unsigned int sample_rate;
    uint32_t frame_samples;
    uint64_t total_frames;
    uint64_t pcm_pos;

    uint8_t * au;
    size_t au_cap;
    int32_t * pcm32;
    int16_t * carry;
    uint32_t carry_frames;
    uint32_t carry_read;
};

static bool alac_load_sample(alac_decoder_t * dec, uint32_t sample_index, uint64_t discard)
{
    uint32_t size = 0;
    for (;;) {
        if (mp4_demux_read_sample(dec->demux, sample_index, dec->au,
                                  (uint32_t) dec->au_cap, &size))
            break;
        if (dec->au_cap >= ALAC_AU_MAX) return false;
        size_t ncap = dec->au_cap * 2;
        if (ncap > ALAC_AU_MAX) ncap = ALAC_AU_MAX;
        uint8_t * grown = (uint8_t *) realloc(dec->au, ncap);
        if (!grown) return false;
        dec->au = grown;
        dec->au_cap = ncap;
    }
    int frames = alacdec_decode(dec->alac, dec->au, (int) size,
                                dec->pcm32, (int) dec->frame_samples);
    if (frames <= 0) return false;
    uint32_t n = (uint32_t) frames;
    if (n > dec->frame_samples) n = dec->frame_samples;
    if (dec->channels == 1) {
        for (uint32_t i = 0; i < n; i++) {
            int16_t s = (int16_t) (dec->pcm32[i] >> 16);
            dec->carry[i * 2] = s;
            dec->carry[i * 2 + 1] = s;
        }
    } else {
        for (uint32_t i = 0; i < n; i++) {
            dec->carry[i * 2] = (int16_t) (dec->pcm32[i * 2] >> 16);
            dec->carry[i * 2 + 1] = (int16_t) (dec->pcm32[i * 2 + 1] >> 16);
        }
    }
    dec->carry_frames = n;
    dec->carry_read = discard < n ? (uint32_t) discard : n;
    return true;
}

alac_decoder_t * alac_open_file_mp4(const char * path)
{
    mp4_demux_t * demux = mp4_demux_open(path);
    if (!demux) return NULL;
    char fourcc[5];
    mp4_demux_get_codec_fourcc(demux, fourcc);
    if (strcmp(fourcc, "alac") != 0) {
        mp4_demux_close(demux);
        return NULL;
    }
    uint32_t cfg_size = 0;
    const uint8_t * cfg = mp4_demux_get_codec_config(demux, &cfg_size);
    const uint8_t * cookie = NULL;
    uint32_t cookie_len = 0;
    if (cfg && cfg_size >= 36 && memcmp(cfg + 4, "alac", 4) == 0) {
        /* Nested 'alac' box: size(4) + type(4) + version/flags(4) + config(24+) */
        cookie = cfg + 12;
        cookie_len = cfg_size - 12;
    } else if (cfg && cfg_size >= 24) {
        cookie = cfg;
        cookie_len = cfg_size;
    }
    if (!cookie || cookie_len < 24) {
        mp4_demux_close(demux);
        return NULL;
    }
    alacdec_t * alac = alacdec_open(cookie, (int) cookie_len);
    if (!alac) {
        mp4_demux_close(demux);
        return NULL;
    }
    alac_decoder_t * dec = (alac_decoder_t *) calloc(1, sizeof(*dec));
    if (!dec) {
        alacdec_close(alac);
        mp4_demux_close(demux);
        return NULL;
    }
    dec->demux = demux;
    dec->alac = alac;
    dec->channels = (unsigned int) alacdec_channels(alac);
    dec->sample_rate = (unsigned int) alacdec_sample_rate(alac);
    dec->frame_samples = (uint32_t) alacdec_frame_samples(alac);
    if (dec->channels == 0 || dec->sample_rate == 0 || dec->frame_samples == 0) {
        alac_close(dec);
        return NULL;
    }
    mp4_demux_set_pcm_sample_rate(demux, dec->sample_rate);
    uint64_t total = mp4_demux_get_total_pcm_frame_count(demux);
    if (total == 0)
        total = (uint64_t) mp4_demux_get_sample_count(demux) * dec->frame_samples;
    dec->total_frames = total;
    dec->au_cap = ALAC_AU_START;
    dec->au = (uint8_t *) malloc(dec->au_cap);
    dec->pcm32 = (int32_t *) malloc((size_t) dec->frame_samples * dec->channels * sizeof(int32_t));
    dec->carry = (int16_t *) malloc((size_t) dec->frame_samples * 2 * sizeof(int16_t));
    if (!dec->au || !dec->pcm32 || !dec->carry) {
        alac_close(dec);
        return NULL;
    }
    return dec;
}

unsigned int alac_get_channels(const alac_decoder_t * dec)
{
    return dec ? dec->channels : 0;
}

unsigned int alac_get_sample_rate(const alac_decoder_t * dec)
{
    return dec ? dec->sample_rate : 0;
}

uint64_t alac_get_total_pcm_frame_count(const alac_decoder_t * dec)
{
    return dec ? dec->total_frames : 0;
}

uint32_t alac_read_pcm_frames_stereo(alac_decoder_t * dec, int16_t * out,
                                     uint32_t frames)
{
    if (!dec || !out || frames == 0) return 0;
    uint32_t done = 0;
    while (done < frames && dec->pcm_pos < dec->total_frames) {
        if (dec->carry_read < dec->carry_frames) {
            uint32_t take = frames - done;
            uint32_t avail = dec->carry_frames - dec->carry_read;
            if (take > avail) take = avail;
            uint64_t remain = dec->total_frames - dec->pcm_pos;
            if ((uint64_t) take > remain) take = (uint32_t) remain;
            memcpy(out + (size_t) done * 2,
                   dec->carry + (size_t) dec->carry_read * 2,
                   (size_t) take * 2 * sizeof(int16_t));
            dec->carry_read += take;
            dec->pcm_pos += take;
            done += take;
            continue;
        }
        uint32_t sample = 0;
        uint64_t discard = 0;
        if (!mp4_demux_map_pcm_frame(dec->demux, dec->pcm_pos, &sample, &discard))
            break;
        if (!alac_load_sample(dec, sample, discard)) {
            dec->pcm_pos = dec->total_frames;
            break;
        }
    }
    return done;
}

bool alac_seek_to_pcm_frame(alac_decoder_t * dec, uint64_t frame_index)
{
    if (!dec) return false;
    if (frame_index > dec->total_frames) frame_index = dec->total_frames;
    dec->pcm_pos = frame_index;
    dec->carry_frames = 0;
    dec->carry_read = 0;
    return true;
}

void alac_close(alac_decoder_t * dec)
{
    if (!dec) return;
    if (dec->alac) alacdec_close(dec->alac);
    if (dec->demux) mp4_demux_close(dec->demux);
    free(dec->au);
    free(dec->pcm32);
    free(dec->carry);
    free(dec);
}
