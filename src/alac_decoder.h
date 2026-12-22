#ifndef ALAC_DECODER_H
#define ALAC_DECODER_H

#include <stdbool.h>
#include <stdint.h>

typedef struct alac_decoder alac_decoder_t;

alac_decoder_t * alac_open_file_mp4(const char * path);
unsigned int alac_get_channels(const alac_decoder_t * dec);
unsigned int alac_get_sample_rate(const alac_decoder_t * dec);
uint64_t alac_get_total_pcm_frame_count(const alac_decoder_t * dec);
uint32_t alac_read_pcm_frames_stereo(alac_decoder_t * dec, int16_t * out,
                                     uint32_t frames);
bool alac_seek_to_pcm_frame(alac_decoder_t * dec, uint64_t frame_index);
void alac_close(alac_decoder_t * dec);

#endif
