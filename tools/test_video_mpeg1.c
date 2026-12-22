/* P0 video probe: demux an MPEG-1 program stream and decode it with libmpeg2.
 * No display or audio yet; this verifies the decode path and gives a frame
 * count/runtime baseline on both host and the R1 target. */
#include "src/video/shelf_mpegps.h"
#include "third_party/libmpeg2/mpeg2.h"

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/resource.h>
#include <time.h>

static double now_seconds(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (double) ts.tv_sec + (double) ts.tv_nsec / 1e9;
}

static bool write_yuv_frame(const char * path, const mpeg2_sequence_t * seq,
                            const mpeg2_fbuf_t * fbuf)
{
    if (!path || !seq || !fbuf || !fbuf->buf[0] || !fbuf->buf[1] || !fbuf->buf[2])
        return false;
    FILE * f = fopen(path, "wb");
    if (!f) return false;
    size_t y = (size_t) seq->width * seq->height;
    size_t u = (size_t) seq->chroma_width * seq->chroma_height;
    bool ok = fwrite(fbuf->buf[0], 1, y, f) == y &&
              fwrite(fbuf->buf[1], 1, u, f) == u &&
              fwrite(fbuf->buf[2], 1, u, f) == u;
    fclose(f);
    return ok;
}

typedef struct {
    const mpeg2_info_t * info;
    const mpeg2_sequence_t * sequence;
    const mpeg2_fbuf_t * last_fbuf;
    const char * yuv_out;
    unsigned raw_frames;
    unsigned frames;
    unsigned max_frames;
    bool saved;
} probe_t;

/* Returns true when max_frames has been reached. */
static bool handle_state(probe_t * p, mpeg2_state_t state)
{
    if (state == STATE_SEQUENCE || state == STATE_SEQUENCE_REPEATED ||
        state == STATE_SEQUENCE_MODIFIED) {
        const mpeg2_sequence_t * s = p->info->sequence;
        if (s && (!p->sequence || p->sequence->width != s->width ||
                  p->sequence->height != s->height)) {
            fprintf(stderr,
                    "video: coded %ux%u display %ux%u (chroma %ux%u) fps=%.3f\n",
                    s->width, s->height, s->display_width, s->display_height,
                    s->chroma_width, s->chroma_height,
                    s->frame_period ? 27000000.0 / s->frame_period : 0.0);
        }
        p->sequence = s;
    }

    if ((state == STATE_SLICE || state == STATE_END ||
         state == STATE_INVALID_END) && p->info->display_fbuf) {
        p->raw_frames++;
        if (p->info->display_fbuf != p->last_fbuf) {
            p->last_fbuf = p->info->display_fbuf;
            p->frames++;
            if (!p->saved && p->yuv_out && p->info->sequence) {
                if (write_yuv_frame(p->yuv_out, p->info->sequence, p->info->display_fbuf))
                    p->saved = true;
            }
            if (p->max_frames && p->frames >= p->max_frames)
                return true;
        }
    }
    return false;
}

int main(int argc, char ** argv)
{
    if (argc < 2) {
        fprintf(stderr, "usage: %s <file.mpg> [max_frames] [first_frame.yuv]\n", argv[0]);
        return 2;
    }
    const char * path = argv[1];
    unsigned max_frames = argc > 2 ? (unsigned) strtoul(argv[2], NULL, 10) : 0;
    const char * yuv_out = argc > 3 ? argv[3] : NULL;

    shelf_mpegps_t * ps = shelf_mpegps_open(path);
    if (!ps) {
        fprintf(stderr, "video: cannot open %s\n", path);
        return 1;
    }
    mpeg2dec_t * dec = mpeg2_init();
    if (!dec) {
        fprintf(stderr, "video: mpeg2_init failed\n");
        shelf_mpegps_close(ps);
        return 1;
    }

    probe_t probe = {
        .info = mpeg2_info(dec),
        .yuv_out = yuv_out,
        .max_frames = max_frames,
    };
    unsigned video_packets = 0, audio_packets = 0;
    uint64_t video_bytes = 0, audio_bytes = 0;
    bool reached_max = false;
    double start = now_seconds();

    for (;;) {
        shelf_mpegps_type_t type;
        const uint8_t * data;
        size_t len;
        if (!shelf_mpegps_next(ps, &type, &data, &len))
            break;
        if (type == SHELF_MPEGPS_AUDIO) {
            audio_packets++;
            audio_bytes += len;
            continue;
        }
        video_packets++;
        video_bytes += len;

        mpeg2_buffer(dec, (uint8_t *) data, (uint8_t *) data + len);
        for (;;) {
            mpeg2_state_t state = mpeg2_parse(dec);
            if (state == STATE_BUFFER)
                break;
            if (handle_state(&probe, state)) {
                reached_max = true;
                break;
            }
        }
        if (reached_max) break;
    }

    /* The R1 test clips have no sequence_end code. Feed one so libmpeg2 can
     * release pictures still held for display reordering at end of stream. */
    if (!reached_max) {
        static uint8_t seq_end[4] = { 0x00, 0x00, 0x01, 0xb7 };
        mpeg2_buffer(dec, seq_end, seq_end + sizeof(seq_end));
        for (;;) {
            mpeg2_state_t state = mpeg2_parse(dec);
            if (state == STATE_BUFFER)
                break;
            if (handle_state(&probe, state))
                break;
        }
    }

    {
        double elapsed = now_seconds() - start;
        if (elapsed <= 0) elapsed = 1e-9;
        fprintf(stderr,
                "video: packets video=%u audio=%u, bytes video=%llu audio=%llu\n",
                video_packets, audio_packets,
                (unsigned long long) video_bytes, (unsigned long long) audio_bytes);
        fprintf(stderr,
                "video: output events=%u frames=%u, %.3f s, %.2f fps (%.2f ms/frame)\n",
                probe.raw_frames, probe.frames, elapsed,
                (double) probe.frames / elapsed,
                probe.frames ? elapsed * 1000.0 / probe.frames : 0.0);
        struct rusage ru;
        if (getrusage(RUSAGE_SELF, &ru) == 0)
            fprintf(stderr, "video: maxrss=%ld KB\n", (long) ru.ru_maxrss);
        if (yuv_out)
            fprintf(stderr, "video: first frame %s\n", probe.saved ? yuv_out : "not written");
    }

    mpeg2_close(dec);
    shelf_mpegps_close(ps);
    return probe.frames ? 0 : 1;
}
