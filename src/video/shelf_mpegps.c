#include "shelf_mpegps.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/types.h>

struct shelf_mpegps {
    FILE * f;
    uint8_t * buf;
    size_t cap;
    off_t size;
    int64_t last_pts;
};

static bool read_exact(FILE * f, void * out, size_t len)
{
    return fread(out, 1, len, f) == len;
}

static bool skip_bytes(FILE * f, size_t len)
{
    if (len == 0) return true;
    return fseeko(f, (off_t) len, SEEK_CUR) == 0;
}

static bool read_u16(FILE * f, uint16_t * out)
{
    uint8_t b[2];
    if (!read_exact(f, b, sizeof(b))) return false;
    *out = (uint16_t) ((b[0] << 8) | b[1]);
    return true;
}

/* Scan forward for the next 00 00 01 xx start code. */
static bool read_start_code(FILE * f, uint8_t * code)
{
    uint32_t window = 0;
    int c;
    while ((c = getc(f)) != EOF) {
        window = ((window << 8) | (uint32_t) (uint8_t) c) & 0xffffffu;
        if (window == 0x000001u) {
            int next = getc(f);
            if (next == EOF) return false;
            *code = (uint8_t) next;
            return true;
        }
    }
    return false;
}

static bool ensure_cap(shelf_mpegps_t * ps, size_t need)
{
    if (ps->cap >= need) return true;
    uint8_t * n = (uint8_t *) realloc(ps->buf, need);
    if (!n) return false;
    ps->buf = n;
    ps->cap = need;
    return true;
}

/* Determine how many bytes after the PES length field belong to the PES
 * header. The caller then knows where the elementary payload starts.
 * MPEG-1 system streams use the marker-based PTS/DTS layout; MPEG-2 PES
 * ('10' marker + flags + header length) is handled too. */
static bool pes_header_len(const uint8_t * body, size_t len, size_t * hdr_len)
{
    if (!body || !hdr_len || len == 0) return false;

    if ((body[0] & 0xc0) == 0x80) {
        /* MPEG-2 PES: [0x80][flags][header_len][optional ...] */
        if (len < 3) return false;
        size_t h = 3u + body[2];
        if (h > len) return false;
        *hdr_len = h;
        return true;
    }

    static const int skip[16] = { 0, 0, 4, 9, 0, 0, 0, 0,
                                  0, 0, 0, 0, 0, 0, 0, 0 };
    size_t total = 7;   /* start code + length + first PES header byte */
    size_t last = 6;    /* index, from start code, of the last byte read */

    while (last - 6 < len && body[last - 6] == 0xff && total < 23) {
        total++;
        last++;
    }
    if (last - 6 >= len) return false;

    if ((body[last - 6] & 0xc0) == 0x40) {
        total += 2;
        last += 2;
        if (last - 6 >= len) return false;
    }

    total += (size_t) skip[body[last - 6] >> 4];
    if (total < 6) return false;
    size_t h = total - 6;
    if (h > len) return false;
    *hdr_len = h;
    return true;
}

/* Extract the 33-bit PTS from an MPEG-1 PES header. The packet body starts
 * with the optional PTS/DTS field; '0010' means PTS only and '0011' means
 * PTS followed by DTS, so the first five bytes are the PTS in both cases. */
static int64_t pes_pts(const uint8_t * body, size_t len)
{
    if (!body || len < 5) return -1;
    uint8_t b0 = body[0];
    if ((b0 & 0xf0u) != 0x20u && (b0 & 0xf0u) != 0x30u) return -1;
    uint64_t pts = ((uint64_t) ((b0 >> 1) & 0x07u) << 30) |
                   ((uint64_t) body[1] << 22) |
                   ((uint64_t) ((body[2] >> 1) & 0x7fu) << 15) |
                   ((uint64_t) body[3] << 7) |
                   ((uint64_t) ((body[4] >> 1) & 0x7fu));
    return (int64_t) pts;
}

int64_t shelf_mpegps_last_pts(const shelf_mpegps_t * ps)
{
    return ps ? ps->last_pts : -1;
}

shelf_mpegps_t * shelf_mpegps_open(const char * path)
{
    if (!path) return NULL;
    FILE * f = fopen(path, "rb");
    if (!f) return NULL;
    shelf_mpegps_t * ps = (shelf_mpegps_t *) calloc(1, sizeof(*ps));
    if (!ps) {
        fclose(f);
        return NULL;
    }
    ps->f = f;
    ps->last_pts = -1;
    if (fseeko(f, 0, SEEK_END) == 0) {
        off_t end = ftello(f);
        if (end > 0) ps->size = end;
    }
    fseeko(f, 0, SEEK_SET);
    return ps;
}

void shelf_mpegps_close(shelf_mpegps_t * ps)
{
    if (!ps) return;
    if (ps->f) fclose(ps->f);
    free(ps->buf);
    free(ps);
}

double shelf_mpegps_progress(const shelf_mpegps_t * ps)
{
    if (!ps || !ps->f || ps->size <= 0) return 0.0;
    off_t pos = ftello(ps->f);
    if (pos <= 0) return 0.0;
    if (pos >= ps->size) return 1.0;
    return (double) pos / (double) ps->size;
}

bool shelf_mpegps_seek_fraction(shelf_mpegps_t * ps, double fraction)
{
    if (!ps || !ps->f || ps->size <= 0) return false;
    if (fraction < 0.0) fraction = 0.0;
    if (fraction > 1.0) fraction = 1.0;
    off_t target = (off_t) ((double) ps->size * fraction);
    if (target < 0) target = 0;
    if (target >= ps->size) target = ps->size - 1;
    if (fseeko(ps->f, target, SEEK_SET) != 0) return false;
    off_t pos = target;
    uint32_t window = 0;
    int c;
    while ((c = getc(ps->f)) != EOF) {
        window = ((window << 8) | (uint32_t) (uint8_t) c) & 0xffffffu;
        pos++;
        if (window != 0x000001u) continue;
        int code = getc(ps->f);
        if (code == EOF) break;
        pos++;
        if (code == 0xb3) {
            off_t start = pos - 4;
            if (fseeko(ps->f, start, SEEK_SET) == 0) return true;
            break;
        }
        window = 0;
    }
    return fseeko(ps->f, target, SEEK_SET) == 0;
}

bool shelf_mpegps_seek_tail(shelf_mpegps_t * ps, size_t tail_bytes)
{
    if (!ps || !ps->f || ps->size <= 0) return false;
    off_t target = 0;
    if ((off_t) tail_bytes < ps->size) target = ps->size - (off_t) tail_bytes;
    if (fseeko(ps->f, target, SEEK_SET) != 0) return false;
    off_t pos = target;
    uint32_t window = 0;
    int c;
    while ((c = getc(ps->f)) != EOF) {
        window = ((window << 8) | (uint32_t) (uint8_t) c) & 0xffffffu;
        pos++;
        if (window != 0x000001u) continue;
        int code = getc(ps->f);
        if (code == EOF) break;
        pos++;
        if (code == 0xb3) {
            off_t start = pos - 4;
            if (fseeko(ps->f, start, SEEK_SET) == 0) return true;
            break;
        }
        window = 0;
    }
    return fseeko(ps->f, target, SEEK_SET) == 0;
}

bool shelf_mpegps_next(shelf_mpegps_t * ps, shelf_mpegps_type_t * type,
                       const uint8_t ** data, size_t * len)
{
    if (!ps || !ps->f || !type || !data || !len) return false;

    for (;;) {
        uint8_t code;
        if (!read_start_code(ps->f, &code))
            return false;

        if (code == 0xb9)                       /* program end */
            return false;

        if (code == 0xba) {                     /* pack header */
            int b = getc(ps->f);
            if (b == EOF) return false;
            if (((unsigned) b & 0xc0u) == 0x40u) {
                uint8_t rest[9];
                if (!read_exact(ps->f, rest, sizeof(rest))) return false;
                if (!skip_bytes(ps->f, (size_t) (rest[8] & 7))) return false;
            } else if (((unsigned) b & 0xf0u) == 0x20u) {
                if (!skip_bytes(ps->f, 7)) return false;
            }
            continue;
        }

        if (code == 0xbb || code == 0xbc || code == 0xbd ||
            code == 0xbe || code == 0xbf) {
            uint16_t skip;
            if (!read_u16(ps->f, &skip)) return false;
            if (!skip_bytes(ps->f, skip)) return false;
            continue;
        }

        if (!((code >= 0xc0 && code <= 0xef)))
            continue;

        uint16_t pes_len;
        if (!read_u16(ps->f, &pes_len)) return false;
        if (pes_len == 0) {
            /* Unbounded MPEG-2 video PES is not used by the R1 profile. */
            return false;
        }
        if (!ensure_cap(ps, pes_len)) return false;
        if (!read_exact(ps->f, ps->buf, pes_len)) return false;

        shelf_mpegps_type_t t = (code >= 0xe0) ? SHELF_MPEGPS_VIDEO
                                               : SHELF_MPEGPS_AUDIO;
        size_t hdr = 0;
        if (!pes_header_len(ps->buf, pes_len, &hdr)) continue;
        size_t payload = (size_t) pes_len - hdr;
        if (payload == 0) continue;
        int64_t pts = pes_pts(ps->buf, pes_len);
        if (pts >= 0) ps->last_pts = pts;

        *type = t;
        *data = ps->buf + hdr;
        *len = payload;
        return true;
    }
}
