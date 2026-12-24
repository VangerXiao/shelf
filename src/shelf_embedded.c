#include "shelf_embedded.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

#define EMB_COVER_MAX   (8u * 1024u * 1024u)
#define EMB_TAG_MAX     (8u * 1024u * 1024u)
#define EMB_LYRICS_MAX  (256u * 1024u)
#define EMB_PACKET_MAX  (12u * 1024u * 1024u)
#define PIC_FRONT_COVER 3u

static uint32_t be32(const uint8_t * p)
{
    return ((uint32_t) p[0] << 24) | ((uint32_t) p[1] << 16) |
           ((uint32_t) p[2] << 8) | p[3];
}

static uint32_t le32(const uint8_t * p)
{
    return (uint32_t) p[0] | ((uint32_t) p[1] << 8) |
           ((uint32_t) p[2] << 16) | ((uint32_t) p[3] << 24);
}

static uint32_t syncsafe32(const uint8_t * p)
{
    return ((uint32_t) (p[0] & 0x7f) << 21) | ((uint32_t) (p[1] & 0x7f) << 14) |
           ((uint32_t) (p[2] & 0x7f) << 7) | (uint32_t) (p[3] & 0x7f);
}

static bool is_jpeg(const uint8_t * d, size_t n)
{
    return d && n >= 3 && d[0] == 0xFF && d[1] == 0xD8 && d[2] == 0xFF;
}

static bool is_png(const uint8_t * d, size_t n)
{
    static const uint8_t sig[8] = {0x89, 'P', 'N', 'G', 0x0D, 0x0A, 0x1A, 0x0A};
    return d && n >= 8 && memcmp(d, sig, sizeof(sig)) == 0;
}

static bool is_image(const uint8_t * d, size_t n)
{
    return is_jpeg(d, n) || is_png(d, n);
}

static bool set_cover(shelf_embedded_t * e, const uint8_t * data, size_t size, uint32_t type)
{
    if (!e || !data || size == 0 || size > EMB_COVER_MAX || !is_image(data, size))
        return false;
    bool front = type == PIC_FRONT_COVER;
    if (e->cover && e->cover_front && !front)
        return false;
    uint8_t * copy = (uint8_t *) malloc(size);
    if (!copy) return false;
    memcpy(copy, data, size);
    free(e->cover);
    e->cover = copy;
    e->cover_size = size;
    e->cover_front = front;
    return true;
}

static bool has_lrc_times(const char * s)
{
    if (!s) return false;
    for (const char * p = s; *p; p++) {
        if (*p != '[') continue;
        const char * q = p + 1;
        if (!isdigit((unsigned char) *q)) continue;
        while (isdigit((unsigned char) *q)) q++;
        if (*q != ':') continue;
        q++;
        if (!isdigit((unsigned char) *q)) continue;
        while (isdigit((unsigned char) *q)) q++;
        if (*q == ']' || *q == '.' || *q == ':') return true;
    }
    return false;
}

static void set_lyrics(shelf_embedded_t * e, const char * text, size_t len)
{
    if (!e || !text || len == 0) return;
    while (len > 0 && (*text == '\r' || *text == '\n' || *text == ' ')) {
        text++;
        len--;
    }
    if (len == 0) return;
    if (len > EMB_LYRICS_MAX) len = EMB_LYRICS_MAX;
    if (e->lyrics && has_lrc_times(e->lyrics) && !has_lrc_times(text))
        return;
    char * copy = (char *) malloc(len + 1);
    if (!copy) return;
    memcpy(copy, text, len);
    copy[len] = '\0';
    if ((unsigned char) copy[0] == 0xEF && (unsigned char) copy[1] == 0xBB &&
        (unsigned char) copy[2] == 0xBF) {
        memmove(copy, copy + 3, strlen(copy + 3) + 1);
    }
    free(e->lyrics);
    e->lyrics = copy;
}

void shelf_embedded_free(shelf_embedded_t * e)
{
    if (!e) return;
    free(e->cover);
    free(e->lyrics);
    memset(e, 0, sizeof(*e));
}

/* ------------------------------------------------------------- text */

static size_t put_utf8(char * out, uint32_t cp)
{
    if (cp < 0x80) { out[0] = (char) cp; return 1; }
    if (cp < 0x800) {
        out[0] = (char) (0xC0 | (cp >> 6));
        out[1] = (char) (0x80 | (cp & 0x3F));
        return 2;
    }
    if (cp < 0x10000) {
        out[0] = (char) (0xE0 | (cp >> 12));
        out[1] = (char) (0x80 | ((cp >> 6) & 0x3F));
        out[2] = (char) (0x80 | (cp & 0x3F));
        return 3;
    }
    out[0] = (char) (0xF0 | (cp >> 18));
    out[1] = (char) (0x80 | ((cp >> 12) & 0x3F));
    out[2] = (char) (0x80 | ((cp >> 6) & 0x3F));
    out[3] = (char) (0x80 | (cp & 0x3F));
    return 4;
}

static char * decode_text(unsigned char enc, const uint8_t * p, size_t len)
{
    if (!p || len == 0) return NULL;
    if (enc == 3) {
        char * s = (char *) malloc(len + 1);
        if (!s) return NULL;
        memcpy(s, p, len);
        s[len] = '\0';
        return s;
    }
    if (enc == 0) {
        char * s = (char *) malloc(len * 2 + 1);
        if (!s) return NULL;
        size_t o = 0;
        for (size_t i = 0; i < len && p[i]; i++)
            o += put_utf8(s + o, p[i]);
        s[o] = '\0';
        return s;
    }
    bool big = enc == 2;
    size_t start = 0;
    if (enc == 1 && len >= 2) {
        if (p[0] == 0xFF && p[1] == 0xFE) { big = false; start = 2; }
        else if (p[0] == 0xFE && p[1] == 0xFF) { big = true; start = 2; }
    }
    char * s = (char *) malloc(len * 2 + 1);
    if (!s) return NULL;
    size_t o = 0;
    for (size_t i = start; i + 1 < len; i += 2) {
        uint32_t u = big ? ((uint32_t) p[i] << 8 | p[i + 1])
                         : ((uint32_t) p[i + 1] << 8 | p[i]);
        if (u == 0) break;
        if (u >= 0xD800 && u < 0xDC00 && i + 3 < len) {
            uint32_t lo = big ? ((uint32_t) p[i + 2] << 8 | p[i + 3])
                              : ((uint32_t) p[i + 3] << 8 | p[i + 2]);
            if (lo >= 0xDC00 && lo < 0xE000) {
                u = 0x10000 + ((u - 0xD800) << 10) + (lo - 0xDC00);
                i += 2;
            }
        }
        o += put_utf8(s + o, u);
    }
    s[o] = '\0';
    return s;
}

static size_t skip_encoded_string(const uint8_t * data, size_t size, size_t pos, unsigned char enc)
{
    if (enc == 1 || enc == 2) {
        while (pos + 1 < size) {
            if (data[pos] == 0 && data[pos + 1] == 0) return pos + 2;
            pos += 2;
        }
        return size;
    }
    while (pos < size) {
        if (data[pos] == 0) return pos + 1;
        pos++;
    }
    return size;
}

/* ------------------------------------------------------------- ID3v2 */

static size_t de_unsync(uint8_t * data, size_t size)
{
    size_t w = 0;
    for (size_t r = 0; r < size; r++) {
        data[w++] = data[r];
        if (data[r] == 0xFF && r + 1 < size && data[r + 1] == 0x00)
            r++;
    }
    return w;
}

static bool parse_apic(const uint8_t * body, size_t size, bool v22,
                       uint32_t * out_type, const uint8_t ** img, size_t * img_len)
{
    if (size < 4) return false;
    unsigned char enc = body[0];
    size_t pos = 1;
    if (v22) {
        pos += 3;
    } else {
        while (pos < size && body[pos]) pos++;
        if (pos >= size) return false;
        pos++;
    }
    if (pos >= size) return false;
    *out_type = body[pos++];
    pos = skip_encoded_string(body, size, pos, enc);
    if (pos >= size) return false;
    *img = body + pos;
    *img_len = size - pos;
    return true;
}

static void parse_uslt(const uint8_t * body, size_t size, shelf_embedded_t * out, unsigned want)
{
    if (!(want & SHELF_EMBED_LYRICS) || size < 5) return;
    unsigned char enc = body[0];
    size_t pos = 4; /* encoding + language */
    pos = skip_encoded_string(body, size, pos, enc);
    if (pos >= size) return;
    char * text = decode_text(enc, body + pos, size - pos);
    if (text) {
        set_lyrics(out, text, strlen(text));
        free(text);
    }
}

static void parse_txxx_lyrics(const uint8_t * body, size_t size, shelf_embedded_t * out,
                              unsigned want)
{
    if (!(want & SHELF_EMBED_LYRICS) || size < 2) return;
    unsigned char enc = body[0];
    size_t pos = skip_encoded_string(body, size, 1, enc);
    if (pos >= size) return;
    size_t desc_len = pos - 1;
    if (enc == 1 || enc == 2) desc_len = desc_len >= 2 ? desc_len - 2 : 0;
    else desc_len = desc_len >= 1 ? desc_len - 1 : 0;
    char * desc = decode_text(enc, body + 1, desc_len);
    if (!desc) return;
    if (strcasecmp(desc, "USLT") == 0 || strcasecmp(desc, "LYRICS") == 0 ||
        strcasecmp(desc, "UNSYNCEDLYRICS") == 0 ||
        strcasecmp(desc, "UNSYNCED LYRICS") == 0 ||
        strcasecmp(desc, "SYNCEDLYRICS") == 0) {
        char * text = decode_text(enc, body + pos, size - pos);
        if (text) {
            set_lyrics(out, text, strlen(text));
            free(text);
        }
    }
    free(desc);
}

static void parse_sylt(const uint8_t * body, size_t size, shelf_embedded_t * out, unsigned want)
{
    if (!(want & SHELF_EMBED_LYRICS) || size < 7) return;
    unsigned char enc = body[0];
    unsigned char ts_format = body[4];
    if (ts_format != 2) return; /* milliseconds only */
    size_t pos = 6;
    pos = skip_encoded_string(body, size, pos, enc);
    if (pos >= size) return;
    char * lrc = (char *) malloc(EMB_LYRICS_MAX);
    if (!lrc) return;
    size_t used = 0;
    while (pos + 5 <= size && used + 32 < EMB_LYRICS_MAX) {
        size_t start = pos;
        size_t next = pos;
        if (enc == 1 || enc == 2) {
            next = skip_encoded_string(body, size, pos, enc);
            if (next <= pos || next > size) break;
            size_t text_end = next - 2;
            if (text_end < pos) break;
            char * text = decode_text(enc, body + start, text_end - start);
            if (!text) break;
            pos = next;
            if (pos + 4 > size) { free(text); break; }
            uint32_t ms = be32(body + pos);
            pos += 4;
            char * nl = strpbrk(text, "\r\n");
            if (nl) *nl = '\0';
            int n = snprintf(lrc + used, EMB_LYRICS_MAX - used, "[%02u:%02u.%02u]%s\n",
                             ms / 60000u, (ms / 1000u) % 60u, (ms % 1000u) / 10u, text);
            if (n > 0 && used + (size_t) n < EMB_LYRICS_MAX) used += (size_t) n;
            free(text);
        } else {
            while (pos < size && body[pos]) pos++;
            if (pos >= size) break;
            char * text = decode_text(enc, body + start, pos - start);
            pos++; /* NUL */
            if (!text) break;
            if (pos + 4 > size) { free(text); break; }
            uint32_t ms = be32(body + pos);
            pos += 4;
            char * nl = strpbrk(text, "\r\n");
            if (nl) *nl = '\0';
            int n = snprintf(lrc + used, EMB_LYRICS_MAX - used, "[%02u:%02u.%02u]%s\n",
                             ms / 60000u, (ms / 1000u) % 60u, (ms % 1000u) / 10u, text);
            if (n > 0 && used + (size_t) n < EMB_LYRICS_MAX) used += (size_t) n;
            free(text);
        }
    }
    if (used > 0) {
        lrc[used] = '\0';
        set_lyrics(out, lrc, used);
    }
    free(lrc);
}

static bool parse_id3_at(FILE * f, uint64_t tag_at, shelf_embedded_t * out, unsigned want)
{
    if (fseeko(f, (off_t) tag_at, SEEK_SET) != 0) return false;
    uint8_t h[10];
    if (fread(h, 1, sizeof(h), f) != sizeof(h) || memcmp(h, "ID3", 3) != 0)
        return false;
    unsigned major = h[3];
    if (major < 2 || major > 4) return false;
    uint32_t tag_size = syncsafe32(h + 6);
    if (tag_size < 10 || tag_size > EMB_TAG_MAX) return false;
    uint8_t * tag = (uint8_t *) malloc(tag_size);
    if (!tag) return false;
    size_t got = fread(tag, 1, tag_size, f);
    if (!got) { free(tag); return false; }
    size_t size = got;
    if (major < 4 && (h[5] & 0x80)) size = de_unsync(tag, size);

    size_t pos = 0;
    if ((h[5] & 0x40) && major >= 3) {
        if (major >= 4) {
            if (pos + 4 > size) { free(tag); return false; }
            pos += syncsafe32(tag + pos);
        } else {
            if (pos + 4 > size) { free(tag); return false; }
            pos += 4 + be32(tag + pos);
        }
    }
    size_t header_len = major < 3 ? 6 : 10;
    while (pos + header_len <= size) {
        uint8_t * fh = tag + pos;
        if (fh[0] == 0) break;
        char id[5] = {0};
        size_t frame_size;
        uint16_t flags = 0;
        if (major < 3) {
            memcpy(id, fh, 3);
            frame_size = ((size_t) fh[3] << 16) | ((size_t) fh[4] << 8) | fh[5];
        } else {
            memcpy(id, fh, 4);
            frame_size = major >= 4 ? syncsafe32(fh + 4) : be32(fh + 4);
            flags = (uint16_t) (((uint16_t) fh[8] << 8) | fh[9]);
            if (major >= 4) {
                size_t plain = be32(fh + 4);
                size_t after_plain = pos + header_len + plain;
                if (plain != frame_size && plain <= size - pos - header_len &&
                    after_plain == size)
                    frame_size = plain;
                else if (plain != frame_size && plain <= size - pos - header_len &&
                         after_plain + 10 <= size &&
                         isupper((unsigned char) tag[after_plain]) &&
                         isupper((unsigned char) tag[after_plain + 1]))
                    frame_size = plain;
            }
        }
        size_t body = pos + header_len;
        if (frame_size == 0 || frame_size > size - body) break;
        bool opaque = (major == 3 && (flags & 0x00C0)) ||
                      (major >= 4 && (flags & 0x000C));
        bool unsync = major >= 4 && (flags & 0x0002);
        size_t data_at = body;
        size_t data_size = frame_size;
        if (major >= 4 && (flags & 0x0001) && data_size > 4) {
            data_at += 4;
            data_size -= 4;
        }
        uint8_t * frame_copy = NULL;
        const uint8_t * data = tag + data_at;
        if (!opaque && unsync) {
            frame_copy = (uint8_t *) malloc(data_size);
            if (frame_copy) {
                memcpy(frame_copy, data, data_size);
                data_size = de_unsync(frame_copy, data_size);
                data = frame_copy;
            }
        }
        if (!opaque) {
            if ((want & SHELF_EMBED_COVER) &&
                (strcmp(id, "APIC") == 0 || strcmp(id, "PIC") == 0)) {
                uint32_t ptype = 0;
                const uint8_t * img = NULL;
                size_t img_len = 0;
                if (parse_apic(data, data_size, strcmp(id, "PIC") == 0,
                               &ptype, &img, &img_len)) {
                    set_cover(out, img, img_len, ptype);
                }
            } else if (strcmp(id, "USLT") == 0 || strcmp(id, "ULT") == 0) {
                parse_uslt(data, data_size, out, want);
            } else if (strcmp(id, "SYLT") == 0 || strcmp(id, "SLT") == 0) {
                parse_sylt(data, data_size, out, want);
            } else if (strcmp(id, "TXXX") == 0) {
                parse_txxx_lyrics(data, data_size, out, want);
            }
        }
        free(frame_copy);
        pos = body + frame_size;
    }
    free(tag);
    return out->cover != NULL || out->lyrics != NULL;
}

/* ------------------------------------------------------------- FLAC / Ogg */

static bool parse_flac_picture(const uint8_t * b, size_t n, shelf_embedded_t * out)
{
    if (n < 32) return false;
    size_t pos = 0;
    uint32_t type = be32(b);
    uint32_t mime_len = be32(b + 4);
    pos += 8;
    if (mime_len > n - pos) return false;
    pos += mime_len;
    if (n - pos < 4) return false;
    uint32_t desc_len = be32(b + pos);
    pos += 4;
    if (desc_len > n - pos) return false;
    pos += desc_len;
    if (n - pos < 20) return false;
    pos += 16;
    uint32_t data_len = be32(b + pos);
    pos += 4;
    if (data_len > n - pos) return false;
    return set_cover(out, b + pos, data_len, type);
}

static void parse_vorbis_comments(const uint8_t * data, size_t len, shelf_embedded_t * out,
                                  unsigned want)
{
    if (!data || len < 8) return;
    size_t pos = 0;
    uint32_t vendor = le32(data + pos);
    pos += 4;
    if (vendor > len - pos) return;
    pos += vendor;
    if (len - pos < 4) return;
    uint32_t count = le32(data + pos);
    pos += 4;
    if (count > 100000) count = 100000;
    for (uint32_t i = 0; i < count; i++) {
        if (len - pos < 4) break;
        uint32_t n = le32(data + pos);
        pos += 4;
        if (n > len - pos) break;
        const uint8_t * s = data + pos;
        pos += n;
        const uint8_t * eq = memchr(s, '=', n);
        if (!eq) continue;
        size_t klen = (size_t) (eq - s);
        const char * val = (const char *) (eq + 1);
        size_t vlen = n - klen - 1;
        if ((want & SHELF_EMBED_LYRICS) &&
            ((klen == 6 && strncasecmp((const char *) s, "LYRICS", 6) == 0) ||
             (klen == 14 && strncasecmp((const char *) s, "UNSYNCEDLYRICS", 14) == 0) ||
             (klen == 15 && strncasecmp((const char *) s, "UNSYNCED LYRICS", 15) == 0) ||
             (klen == 12 && strncasecmp((const char *) s, "SYNCEDLYRICS", 12) == 0))) {
            set_lyrics(out, val, vlen);
        }
        (void) want;
    }
}

static bool parse_flac(FILE * f, shelf_embedded_t * out, unsigned want)
{
    uint64_t pos = 0;
    uint8_t h[10];
    if (fseeko(f, 0, SEEK_SET) == 0 && fread(h, 1, sizeof(h), f) == sizeof(h) &&
        memcmp(h, "ID3", 3) == 0) {
        parse_id3_at(f, 0, out, want);
        pos = 10ull + syncsafe32(h + 6) + ((h[5] & 0x10) ? 10ull : 0ull);
    }
    uint8_t magic[4];
    if (fseeko(f, (off_t) pos, SEEK_SET) != 0 ||
        fread(magic, 1, 4, f) != 4 || memcmp(magic, "fLaC", 4) != 0)
        return out->cover != NULL || out->lyrics != NULL;
    pos += 4;
    for (int i = 0; i < 2048; i++) {
        uint8_t bh[4];
        if (fseeko(f, (off_t) pos, SEEK_SET) != 0 ||
            fread(bh, 1, 4, f) != 4)
            break;
        bool last = (bh[0] & 0x80) != 0;
        unsigned type = bh[0] & 0x7f;
        uint32_t len = ((uint32_t) bh[1] << 16) | ((uint32_t) bh[2] << 8) | bh[3];
        uint64_t body = pos + 4;
        if ((type == 6 && (want & SHELF_EMBED_COVER) && len >= 32 && len <= EMB_COVER_MAX + 64) ||
            (type == 4 && (want & SHELF_EMBED_LYRICS) && len >= 8 && len <= EMB_LYRICS_MAX + 4096)) {
            uint8_t * block = (uint8_t *) malloc(len);
            if (!block) break;
            if (fseeko(f, (off_t) body, SEEK_SET) == 0 &&
                fread(block, 1, len, f) == len) {
                if (type == 6)
                    parse_flac_picture(block, len, out);
                else
                    parse_vorbis_comments(block, len, out, want);
            }
            free(block);
        }
        pos = body + len;
        if (last) break;
    }
    return out->cover != NULL || out->lyrics != NULL;
}

typedef struct {
    uint8_t * data;
    size_t len;
    size_t cap;
} packet_t;

static bool packet_append(packet_t * p, const uint8_t * src, size_t n)
{
    if (n == 0) return true;
    if (p->len + n > EMB_PACKET_MAX) return false;
    if (p->len + n > p->cap) {
        size_t cap = p->cap ? p->cap : 1024;
        while (cap < p->len + n) cap *= 2;
        if (cap > EMB_PACKET_MAX) cap = EMB_PACKET_MAX;
        uint8_t * grown = (uint8_t *) realloc(p->data, cap);
        if (!grown) return false;
        p->data = grown;
        p->cap = cap;
    }
    memcpy(p->data + p->len, src, n);
    p->len += n;
    return true;
}

static bool parse_ogg(FILE * f, shelf_embedded_t * out, unsigned want)
{
    if (fseeko(f, 0, SEEK_SET) != 0) return false;
    packet_t pkt[2];
    memset(pkt, 0, sizeof(pkt));
    int packet_index = 0;
    bool ok = false;
    for (;;) {
        uint8_t h[27];
        if (fread(h, 1, sizeof(h), f) != sizeof(h)) break;
        if (memcmp(h, "OggS", 4) != 0) break;
        uint8_t nseg = h[26];
        uint8_t seg[255];
        if (fread(seg, 1, nseg, f) != nseg) break;
        size_t payload = 0;
        for (unsigned i = 0; i < nseg; i++) payload += seg[i];
        uint8_t * page = NULL;
        if (payload) {
            page = (uint8_t *) malloc(payload);
            if (!page || fread(page, 1, payload, f) != payload) {
                free(page);
                break;
            }
        }
        size_t off = 0;
        for (unsigned i = 0; i < nseg && packet_index < 2; i++) {
            size_t n = seg[i];
            if (!packet_append(&pkt[packet_index], page ? page + off : NULL, n)) {
                free(page);
                goto done;
            }
            off += n;
            if (seg[i] < 255) {
                packet_index++;
                if (packet_index >= 2) break;
            }
        }
        free(page);
        if (packet_index >= 2) break;
    }

done:
    if (packet_index >= 2) {
        const uint8_t * p0 = pkt[0].data;
        const uint8_t * p1 = pkt[1].data;
        size_t off = 0;
        bool vorbis = pkt[0].len >= 7 && p0[0] == 1 && memcmp(p0 + 1, "vorbis", 6) == 0;
        bool opus = pkt[0].len >= 8 && memcmp(p0, "OpusHead", 8) == 0;
        if (vorbis && pkt[1].len >= 7 && p1[0] == 3 && memcmp(p1 + 1, "vorbis", 6) == 0)
            off = 7;
        else if (opus && pkt[1].len >= 8 && memcmp(p1, "OpusTags", 8) == 0)
            off = 8;
        if (off > 0) {
            const uint8_t * cdata = p1 + off;
            size_t clen = pkt[1].len - off;
            if (want & SHELF_EMBED_LYRICS)
                parse_vorbis_comments(cdata, clen, out, want);
            if (want & SHELF_EMBED_COVER) {
                size_t pos = 0;
                bool valid = false;
                uint32_t count = 0;
                if (clen >= 8) {
                    uint32_t vendor = le32(cdata);
                    pos = 4;
                    if (vendor <= clen - pos) {
                        pos += vendor;
                        if (clen - pos >= 4) {
                            count = le32(cdata + pos);
                            pos += 4;
                            valid = true;
                        }
                    }
                }
                if (count > 10000) count = 10000;
                for (uint32_t i = 0; valid && i < count; i++) {
                    if (clen - pos < 4) break;
                    uint32_t n = le32(cdata + pos);
                    pos += 4;
                    if (n > clen - pos) break;
                    const uint8_t * s = cdata + pos;
                    pos += n;
                    const uint8_t * eq = memchr(s, '=', n);
                    if (!eq) continue;
                    size_t klen = (size_t) (eq - s);
                    const char * val = (const char *) (eq + 1);
                    size_t vlen = n - klen - 1;
                    bool is_block = klen == 22 &&
                        strncasecmp((const char *) s, "METADATA_BLOCK_PICTURE", 22) == 0;
                    bool is_cover = klen == 8 &&
                        strncasecmp((const char *) s, "COVERART", 8) == 0;
                    if (!is_block && !is_cover) continue;
                    size_t cap = (vlen / 4 + 1) * 3;
                    if (cap > EMB_COVER_MAX + 64) continue;
                    uint8_t * decoded = (uint8_t *) malloc(cap);
                    if (!decoded) continue;
                    size_t dlen = 0;
                    uint32_t acc = 0;
                    int bits = 0;
                    for (size_t k = 0; k < vlen; k++) {
                        unsigned char c = (unsigned char) val[k];
                        int v = -1;
                        if (c >= 'A' && c <= 'Z') v = c - 'A';
                        else if (c >= 'a' && c <= 'z') v = c - 'a' + 26;
                        else if (c >= '0' && c <= '9') v = c - '0' + 52;
                        else if (c == '+') v = 62;
                        else if (c == '/') v = 63;
                        if (v < 0) continue;
                        acc = (acc << 6) | (uint32_t) v;
                        bits += 6;
                        if (bits >= 8) {
                            bits -= 8;
                            if (dlen < cap) decoded[dlen++] = (uint8_t) (acc >> bits);
                        }
                    }
                    if (is_block) {
                        parse_flac_picture(decoded, dlen, out);
                    } else {
                        set_cover(out, decoded, dlen, 0xFF);
                    }
                    free(decoded);
                    if (out->cover_front) break;
                }
            }
        }
        ok = out->cover != NULL || out->lyrics != NULL;
    }
    free(pkt[0].data);
    free(pkt[1].data);
    return ok;
}

/* ------------------------------------------------------------- MP4 */

typedef struct {
    uint64_t data_start;
    uint64_t data_end;
    char type[5];
} mp4_box_t;

static bool mp4_next(FILE * f, uint64_t * pos, uint64_t end, mp4_box_t * out)
{
    if (!pos || !out || *pos + 8 > end) return false;
    if (fseeko(f, (off_t) *pos, SEEK_SET) != 0) return false;
    uint8_t h[16];
    if (fread(h, 1, 8, f) != 8) return false;
    uint64_t size = be32(h);
    memcpy(out->type, h + 4, 4);
    out->type[4] = '\0';
    uint64_t header = 8;
    if (size == 1) {
        if (fread(h + 8, 1, 8, f) != 8) return false;
        size = ((uint64_t) be32(h + 8) << 32) | be32(h + 12);
        header = 16;
    } else if (size == 0) {
        size = end - *pos;
    }
    if (size < header || *pos + size > end) return false;
    out->data_start = *pos + header;
    out->data_end = *pos + size;
    *pos += size;
    return true;
}

static bool mp4_find(FILE * f, uint64_t start, uint64_t end, const char * type, mp4_box_t * out)
{
    uint64_t pos = start;
    while (pos + 8 <= end) {
        mp4_box_t b;
        uint64_t next = pos;
        if (!mp4_next(f, &next, end, &b)) break;
        if (memcmp(b.type, type, 4) == 0) {
            *out = b;
            return true;
        }
        pos = next;
    }
    return false;
}

static void mp4_parse_ilst(FILE * f, mp4_box_t ilst, shelf_embedded_t * out, unsigned want)
{
    uint64_t pos = ilst.data_start;
    while (pos + 8 <= ilst.data_end) {
        mp4_box_t item;
        uint64_t next = pos;
        if (!mp4_next(f, &next, ilst.data_end, &item)) break;
        bool covr = memcmp(item.type, "covr", 4) == 0;
        bool lyr = memcmp(item.type, "\xa9" "lyr", 4) == 0;
        if ((covr && (want & SHELF_EMBED_COVER)) ||
            (lyr && (want & SHELF_EMBED_LYRICS))) {
            uint64_t dpos = item.data_start;
            while (dpos + 8 <= item.data_end) {
                mp4_box_t data;
                uint64_t next_data = dpos;
                if (!mp4_next(f, &next_data, item.data_end, &data)) break;
                if (memcmp(data.type, "data", 4) == 0) {
                    uint64_t len = data.data_end - data.data_start;
                    if (len >= 8) {
                        uint8_t head[8];
                        if (fseeko(f, (off_t) data.data_start, SEEK_SET) == 0 &&
                            fread(head, 1, 8, f) == 8) {
                            uint64_t clen = len - 8;
                            size_t cap = covr ? EMB_COVER_MAX : EMB_LYRICS_MAX;
                            if (clen > 0 && clen <= cap) {
                                uint8_t * buf = (uint8_t *) malloc((size_t) clen);
                                if (buf) {
                                    if (fread(buf, 1, (size_t) clen, f) == (size_t) clen) {
                                        if (covr)
                                            set_cover(out, buf, (size_t) clen, PIC_FRONT_COVER);
                                        else
                                            set_lyrics(out, (const char *) buf, (size_t) clen);
                                    }
                                    free(buf);
                                }
                            }
                        }
                    }
                }
                dpos = next_data;
            }
        }
        pos = next;
    }
}

static bool parse_mp4(FILE * f, shelf_embedded_t * out, unsigned want)
{
    if (fseeko(f, 0, SEEK_END) != 0) return false;
    off_t end_off = ftello(f);
    if (end_off <= 0) return false;
    uint64_t file_end = (uint64_t) end_off;
    mp4_box_t moov;
    bool found = false;
    uint64_t pos = 0;
    while (pos + 8 <= file_end) {
        mp4_box_t b;
        uint64_t next = pos;
        if (!mp4_next(f, &next, file_end, &b)) break;
        if (memcmp(b.type, "moov", 4) == 0) { moov = b; found = true; break; }
        pos = next;
    }
    if (!found) return false;
    mp4_box_t udta, meta, ilst;
    bool have_meta = false;
    if (mp4_find(f, moov.data_start, moov.data_end, "udta", &udta) &&
        mp4_find(f, udta.data_start, udta.data_end, "meta", &meta))
        have_meta = true;
    else if (mp4_find(f, moov.data_start, moov.data_end, "meta", &meta))
        have_meta = true;
    if (have_meta && meta.data_start + 4 <= meta.data_end &&
        mp4_find(f, meta.data_start + 4, meta.data_end, "ilst", &ilst))
        mp4_parse_ilst(f, ilst, out, want);
    return out->cover != NULL || out->lyrics != NULL;
}

/* ------------------------------------------------------------- RIFF/FORM */

static bool parse_iff_id3(FILE * f, shelf_embedded_t * out, unsigned want)
{
    uint8_t h[12];
    if (fseeko(f, 0, SEEK_SET) != 0 || fread(h, 1, 12, f) != 12) return false;
    bool wav = memcmp(h, "RIFF", 4) == 0 && memcmp(h + 8, "WAVE", 4) == 0;
    bool aiff = memcmp(h, "FORM", 4) == 0 &&
                (memcmp(h + 8, "AIFF", 4) == 0 || memcmp(h + 8, "AIFC", 4) == 0);
    if (!wav && !aiff) return false;
    if (fseeko(f, 0, SEEK_END) != 0) return false;
    off_t end_off = ftello(f);
    if (end_off <= 0) return false;
    uint64_t file_end = (uint64_t) end_off;
    uint64_t pos = 12;
    for (int guard = 0; guard < 256 && pos + 8 <= file_end; guard++) {
        uint8_t ch[8];
        if (fseeko(f, (off_t) pos, SEEK_SET) != 0 ||
            fread(ch, 1, 8, f) != 8) break;
        uint32_t size = aiff ? be32(ch + 4) : le32(ch + 4);
        if (memcmp(ch, "ID3 ", 4) == 0 || memcmp(ch, "id3 ", 4) == 0) {
            if (parse_id3_at(f, pos + 8, out, want)) return true;
            break;
        }
        pos += 8 + (uint64_t) size + (size & 1u);
    }
    return out->cover != NULL || out->lyrics != NULL;
}

bool shelf_embedded_read(const char * path, unsigned want, shelf_embedded_t * out)
{
    if (!out) return false;
    memset(out, 0, sizeof(*out));
    if (!path || !want) return false;
    const char * dot = strrchr(path, '.');
    if (!dot) return false;
    FILE * f = fopen(path, "rb");
    if (!f) return false;
    bool ok = false;
    if (strcasecmp(dot, ".mp3") == 0 || strcasecmp(dot, ".aac") == 0) {
        ok = parse_id3_at(f, 0, out, want);
    } else if (strcasecmp(dot, ".flac") == 0) {
        ok = parse_flac(f, out, want);
    } else if (strcasecmp(dot, ".ogg") == 0 || strcasecmp(dot, ".oga") == 0 ||
               strcasecmp(dot, ".opus") == 0) {
        ok = parse_ogg(f, out, want);
    } else if (strcasecmp(dot, ".m4a") == 0 || strcasecmp(dot, ".mp4") == 0) {
        ok = parse_mp4(f, out, want);
    } else if (strcasecmp(dot, ".wav") == 0 || strcasecmp(dot, ".aif") == 0 ||
               strcasecmp(dot, ".aiff") == 0 || strcasecmp(dot, ".aifc") == 0) {
        ok = parse_iff_id3(f, out, want);
    }
    fclose(f);
    if (!ok) shelf_embedded_free(out);
    return ok;
}
