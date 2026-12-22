#include "shelf_aiff.h"

#include <math.h>
#include <string.h>

static uint16_t be16(const uint8_t * p)
{
    return (uint16_t) (((uint16_t) p[0] << 8) | p[1]);
}

static uint32_t be32(const uint8_t * p)
{
    return ((uint32_t) p[0] << 24) | ((uint32_t) p[1] << 16) |
           ((uint32_t) p[2] << 8) | p[3];
}

static uint64_t be64(const uint8_t * p)
{
    uint64_t v = 0;
    for (int i = 0; i < 8; i++) v = (v << 8) | p[i];
    return v;
}

static double extended80_to_double(const uint8_t * p)
{
    int sign = (p[0] & 0x80) ? -1 : 1;
    int exp = ((p[0] & 0x7f) << 8) | p[1];
    uint64_t mant = be64(p + 2);
    if ((exp == 0 && mant == 0) || exp == 0x7fff) return 0.0;
    double v = ldexp((double) mant, exp - 16383 - 63);
    return sign < 0 ? -v : v;
}

bool shelf_aiff_read_info(FILE * f, shelf_aiff_info_t * out)
{
    if (!f || !out) return false;
    memset(out, 0, sizeof(*out));
    if (fseeko(f, 0, SEEK_SET) != 0) return false;
    uint8_t h[12];
    if (fread(h, 1, sizeof(h), f) != sizeof(h)) return false;
    if (memcmp(h, "FORM", 4) != 0) return false;
    bool aifc = memcmp(h + 8, "AIFC", 4) == 0;
    if (!aifc && memcmp(h + 8, "AIFF", 4) != 0) return false;

    bool have_comm = false;
    bool have_ssnd = false;
    uint16_t channels = 0;
    uint32_t rate = 0;
    uint64_t frames = 0;
    int bits = 0;
    bool little = false;
    bool bad_comp = false;

    uint64_t pos = 12;
    uint64_t file_end = (uint64_t) be32(h + 4) + 8ull;
    if (file_end < 20) return false;

    while (pos + 8 <= file_end) {
        if (fseeko(f, (off_t) pos, SEEK_SET) != 0) break;
        uint8_t ch[8];
        if (fread(ch, 1, sizeof(ch), f) != sizeof(ch)) break;
        uint32_t size = be32(ch + 4);
        uint64_t body = pos + 8;
        if (body + size > file_end) size = (uint32_t) (file_end - body);

        if (memcmp(ch, "COMM", 4) == 0 && size >= 18) {
            uint8_t b[22];
            size_t want = size < sizeof(b) ? size : sizeof(b);
            if (fread(b, 1, want, f) != want) break;
            channels = be16(b);
            frames = be32(b + 2);
            bits = be16(b + 6);
            double sr = extended80_to_double(b + 8);
            rate = sr > 0.0 ? (uint32_t) (sr + 0.5) : 0;
            if (aifc && size >= 22) {
                if (memcmp(b + 18, "sowt", 4) == 0) {
                    little = true;
                } else if (memcmp(b + 18, "NONE", 4) == 0 ||
                           memcmp(b + 18, "twos", 4) == 0 ||
                           memcmp(b + 18, "in24", 4) == 0 ||
                           memcmp(b + 18, "in32", 4) == 0) {
                    little = false;
                } else {
                    bad_comp = true;
                }
            }
            have_comm = true;
        } else if (memcmp(ch, "SSND", 4) == 0 && size >= 8) {
            uint8_t b[8];
            if (fread(b, 1, sizeof(b), f) != sizeof(b)) break;
            uint32_t offset = be32(b);
            if (offset <= size - 8) {
                out->data_offset = body + 8 + offset;
                out->data_bytes = size - 8 - offset;
            }
            have_ssnd = true;
        }
        if (have_comm && have_ssnd) break;
        pos = body + size + (size & 1u);
    }

    if (!have_comm || !have_ssnd || bad_comp) return false;
    if (channels == 0 || rate == 0) return false;
    if (bits != 8 && bits != 16 && bits != 24 && bits != 32) return false;
    uint64_t frame_bytes = (uint64_t) channels * (uint64_t) (bits / 8);
    if (frame_bytes == 0) return false;
    uint64_t avail_frames = out->data_bytes / frame_bytes;
    if (frames == 0 || frames > avail_frames) frames = avail_frames;
    if (frames == 0) return false;

    out->channels = channels;
    out->sample_rate = rate;
    out->frames = frames;
    out->bits = bits;
    out->little_endian = little;
    return true;
}
