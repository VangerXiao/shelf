/* Compile-time test for the Compas AAC/Opus/Vorbis decoders used by shelfd.
 * This is a development tool, not part of the Shelf image. */
#include "aac_decoder.h"
#include "opus_decoder.h"
#include "vorbis_decoder.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

static int test_aac(const char * path, int mp4)
{
    aac_decoder_t * d = mp4 ? aac_open_file_mp4(path) : aac_open_file(path);
    if (!d) { printf("AAC open failed: %s\n", path); return 1; }
    unsigned ch = aac_get_channels(d);
    unsigned rate = aac_get_sample_rate(d);
    unsigned long long total = (unsigned long long) aac_get_total_pcm_frame_count(d);
    printf("AAC %s: ch=%u rate=%u total_frames=%llu\n", path, ch, rate, total);
    int16_t buf[4096 * 8];
    unsigned long long frames = 0;
    int iterations = 0;
    for (;;) {
        decoder_read_result_t r = aac_read_pcm_frames_s16(d, 4096, buf);
        if (r.frames == 0) {
            printf("  read end: status=%d after %llu frames, %d calls\n",
                   (int) r.status, frames, iterations);
            break;
        }
        frames += r.frames;
        iterations++;
        if (!(iterations % 50))
            printf("  progress: %llu frames\n", frames);
        if (r.status != DECODER_READ_OK && r.status != DECODER_READ_RECOVERABLE_ERROR) {
            printf("  read status=%d after %llu frames\n", (int) r.status, frames);
            break;
        }
    }
    if (frames == 0) { aac_close(d); return 1; }
    aac_close(d);
    printf("  decoded %llu frames from %llu\n", frames, total);
    return 0;
}

static int test_opus(const char * path)
{
    opus_decoder_wrap_t * d = opus_open_file(path);
    if (!d) { printf("Opus open failed: %s\n", path); return 1; }
    unsigned ch = opus_get_channels(d);
    unsigned rate = opus_get_sample_rate(d);
    unsigned long long total = (unsigned long long) opus_get_total_pcm_frame_count(d);
    printf("Opus %s: ch=%u rate=%u total_frames=%llu\n", path, ch, rate, total);
    int16_t buf[4096 * 8];
    unsigned long long frames = 0;
    for (;;) {
        decoder_read_result_t r = opus_read_pcm_frames_s16(d, 4096, buf);
        if (r.frames == 0) {
            printf("  read end: status=%d after %llu frames\n", (int) r.status, frames);
            break;
        }
        frames += r.frames;
    }
    if (frames == 0) { opus_close(d); return 1; }
    opus_close(d);
    printf("  decoded %llu frames from %llu\n", frames, total);
    return 0;
}

static int test_vorbis(const char * path)
{
    vorbis_decoder_wrap_t * d = vorbis_open_file(path);
    if (!d) { printf("Vorbis open failed: %s\n", path); return 1; }
    unsigned ch = vorbis_get_channels(d);
    unsigned rate = vorbis_get_sample_rate(d);
    unsigned long long total = (unsigned long long) vorbis_get_total_pcm_frame_count(d);
    printf("Vorbis %s: ch=%u rate=%u total_frames=%llu\n", path, ch, rate, total);
    int16_t buf[4096 * 8];
    unsigned long long frames = 0;
    for (;;) {
        decoder_read_result_t r = vorbis_read_pcm_frames_s16(d, 4096, buf);
        if (r.frames == 0) {
            printf("  read end: status=%d after %llu frames\n", (int) r.status, frames);
            break;
        }
        frames += r.frames;
    }
    if (frames == 0) { vorbis_close(d); return 1; }
    vorbis_close(d);
    printf("  decoded %llu frames from %llu\n", frames, total);
    return 0;
}

int main(int argc, char ** argv)
{
    if (argc < 2) { fprintf(stderr, "usage: %s FILE...\n", argv[0]); return 2; }
    int failures = 0;
    for (int i = 1; i < argc; i++) {
        const char * p = argv[i];
        const char * dot = strrchr(p, '.');
        if (!dot) { failures++; continue; }
        if (strcasecmp(dot, ".aac") == 0) failures += test_aac(p, 0);
        else if (strcasecmp(dot, ".m4a") == 0) failures += test_aac(p, 1);
        else if (strcasecmp(dot, ".opus") == 0) failures += test_opus(p);
        else if (strcasecmp(dot, ".ogg") == 0) failures += test_vorbis(p);
        else { printf("skip %s\n", p); }
    }
    return failures ? 1 : 0;
}
