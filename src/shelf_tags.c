/*
 * Metadata scanning for the Shelf music library.
 *
 * The parsers here intentionally read only headers/tag frames: the library
 * scanner visits ~1,700 files on the device at boot, so opening each file
 * with a full decoder (and scanning the whole payload for MP3 duration) is
 * not acceptable.  Tags are decoded to UTF-8 and normalised to a single line.
 */
#include "shelf_tags.h"
#include "shelf_aiff.h"

#include <ctype.h>
#include <errno.h>
#include <limits.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <unistd.h>

#define TAG_BLOCK_MAX (8u * 1024u * 1024u)
#define TAG_TEXT_MAX 4096u
#define OGG_PACKET_MAX (8u * 1024u * 1024u)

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

static uint32_t le32(const uint8_t * p)
{
    return (uint32_t) p[0] | ((uint32_t) p[1] << 8) |
           ((uint32_t) p[2] << 16) | ((uint32_t) p[3] << 24);
}

static uint64_t le64(const uint8_t * p)
{
    uint64_t v = 0;
    for (int i = 7; i >= 0; i--) v = (v << 8) | p[i];
    return v;
}

static uint32_t synchsafe32(const uint8_t * p)
{
    return ((uint32_t) (p[0] & 0x7f) << 21) | ((uint32_t) (p[1] & 0x7f) << 14) |
           ((uint32_t) (p[2] & 0x7f) << 7) | (uint32_t) (p[3] & 0x7f);
}

static void tag_copy(char * dst, size_t cap, const char * src, size_t len)
{
    if (!dst || cap == 0) return;
    if (!src) { dst[0] = '\0'; return; }
    size_t i = 0;
    while (i < len && (src[i] == ' ' || src[i] == '\t' || src[i] == '\r' ||
                       src[i] == '\n')) i++;
    size_t o = 0;
    for (; i < len && o + 1 < cap; i++) {
        unsigned char c = (unsigned char) src[i];
        if (c == 0) break;
        if (c == '\r' || c == '\n' || c == '\t' || c < 0x20) c = ' ';
        if (c == ' ' && o > 0 && dst[o - 1] == ' ') continue;
        dst[o++] = (char) c;
    }
    while (o > 0 && dst[o - 1] == ' ') o--;
    dst[o] = '\0';
}

static void tag_set(char * dst, size_t cap, const char * src)
{
    tag_copy(dst, cap, src, src ? strlen(src) : 0);
}

static void tag_set_len(char * dst, size_t cap, const char * src, size_t len)
{
    tag_copy(dst, cap, src, len);
}

static void tag_append(char * dst, size_t cap, const char * src, size_t len)
{
    if (!dst || cap == 0) return;
    size_t have = strlen(dst);
    if (have >= cap - 1) return;
    char piece[512];
    tag_copy(piece, sizeof(piece), src, len);
    if (!piece[0]) return;
    if (have > 0) {
        if (have + 2 >= cap) return;
        dst[have++] = ';';
        dst[have++] = ' ';
        dst[have] = '\0';
    }
    size_t n = strlen(piece);
    if (have + n >= cap) n = cap - have - 1;
    memcpy(dst + have, piece, n);
    dst[have + n] = '\0';
}

static int leading_int(const char * s)
{
    if (!s) return 0;
    while (*s && !isdigit((unsigned char) *s)) s++;
    if (!*s) return 0;
    long v = strtol(s, NULL, 10);
    if (v < 0) v = 0;
    if (v > INT_MAX) v = INT_MAX;
    return (int) v;
}

static int leading_year(const char * s)
{
    if (!s) return 0;
    for (const char * p = s; *p; p++) {
        if (!isdigit((unsigned char) *p)) continue;
        int v = 0, n = 0;
        while (n < 4 && p[n] && isdigit((unsigned char) p[n])) {
            v = v * 10 + (p[n] - '0');
            n++;
        }
        if (n == 4 && v >= 1000 && v <= 3000) return v;
        p += n ? n - 1 : 0;
    }
    return 0;
}

static size_t utf8_put(char * out, size_t have, size_t cap, uint32_t cp)
{
    if (cp < 0x80) {
        if (have + 1 < cap) out[have++] = (char) cp;
    } else if (cp < 0x800) {
        if (have + 2 < cap) {
            out[have++] = (char) (0xc0 | (cp >> 6));
            out[have++] = (char) (0x80 | (cp & 0x3f));
        }
    } else if (cp < 0x10000) {
        if (have + 3 < cap) {
            out[have++] = (char) (0xe0 | (cp >> 12));
            out[have++] = (char) (0x80 | ((cp >> 6) & 0x3f));
            out[have++] = (char) (0x80 | (cp & 0x3f));
        }
    } else if (cp <= 0x10ffff) {
        if (have + 4 < cap) {
            out[have++] = (char) (0xf0 | (cp >> 18));
            out[have++] = (char) (0x80 | ((cp >> 12) & 0x3f));
            out[have++] = (char) (0x80 | ((cp >> 6) & 0x3f));
            out[have++] = (char) (0x80 | (cp & 0x3f));
        }
    }
    return have;
}

static void latin1_to_utf8(const uint8_t * src, size_t len, char * out, size_t cap)
{
    if (!out || cap == 0) return;
    if (!src) { out[0] = '\0'; return; }
    size_t o = 0;
    for (size_t i = 0; i < len; i++) {
        uint8_t c = src[i];
        if (c == 0) break;
        o = utf8_put(out, o, cap, c);
    }
    out[o] = '\0';
}

static void utf16_to_utf8(const uint8_t * src, size_t len, bool big, char * out, size_t cap)
{
    if (!out || cap == 0) return;
    if (!src) { out[0] = '\0'; return; }
    size_t i = 0, o = 0;
    while (i + 1 < len) {
        uint16_t u = big ? (uint16_t) ((src[i] << 8) | src[i + 1])
                         : (uint16_t) (src[i] | (src[i + 1] << 8));
        i += 2;
        if (u == 0) break;
        uint32_t cp = u;
        if (u >= 0xd800 && u <= 0xdbff) {
            if (i + 1 < len) {
                uint16_t u2 = big ? (uint16_t) ((src[i] << 8) | src[i + 1])
                                  : (uint16_t) (src[i] | (src[i + 1] << 8));
                if (u2 >= 0xdc00 && u2 <= 0xdfff) {
                    cp = 0x10000u + (((uint32_t) (u - 0xd800)) << 10) + (u2 - 0xdc00);
                    i += 2;
                } else {
                    cp = 0xfffd;
                }
            } else {
                cp = 0xfffd;
            }
        } else if (u >= 0xdc00 && u <= 0xdfff) {
            cp = 0xfffd;
        }
        o = utf8_put(out, o, cap, cp);
    }
    out[o] = '\0';
}

static void decode_text_value(uint8_t encoding, const uint8_t * body, size_t len,
                              char * out, size_t cap)
{
    if (!out || cap == 0) return;
    if (!body || len == 0) { out[0] = '\0'; return; }
    char tmp[TAG_TEXT_MAX];
    if (encoding == 0) {
        latin1_to_utf8(body, len, tmp, sizeof(tmp));
    } else if (encoding == 1) {
        size_t skip = 0;
        bool big = false;
        if (len >= 2 && body[0] == 0xff && body[1] == 0xfe) { skip = 2; big = false; }
        else if (len >= 2 && body[0] == 0xfe && body[1] == 0xff) { skip = 2; big = true; }
        else big = true;
        utf16_to_utf8(body + skip, len - skip, big, tmp, sizeof(tmp));
    } else if (encoding == 2) {
        utf16_to_utf8(body, len, true, tmp, sizeof(tmp));
    } else if (encoding == 3) {
        size_t n = 0;
        while (n < len && body[n] != 0 && n + 1 < sizeof(tmp)) {
            tmp[n] = (char) body[n];
            n++;
        }
        tmp[n] = '\0';
    } else {
        latin1_to_utf8(body, len, tmp, sizeof(tmp));
    }
    tag_set(out, cap, tmp);
}

static bool parse_gain_db(const char * s, size_t len, float * out)
{
    if (!s || len == 0 || !out) return false;
    char tmp[32];
    size_t n = len < sizeof(tmp) - 1 ? len : sizeof(tmp) - 1;
    size_t o = 0;
    for (size_t i = 0; i < n; i++) {
        char c = s[i];
        if (c == ' ' || c == '\t' || c == '\r' || c == '\n' || c == 0) {
            if (o > 0) break;
            continue;
        }
        tmp[o++] = c;
    }
    tmp[o] = '\0';
    if (o == 0) return false;
    char * end = NULL;
    errno = 0;
    float db = strtof(tmp, &end);
    if (end == tmp || errno == ERANGE) return false;
    if (!(db >= -60.0f && db <= 60.0f)) return false;
    *out = db;
    return true;
}

/* ------------------------------------------------------------- ID3 tags */

static void id3_txxx(const uint8_t * data, size_t n, shelf_tags_t * out)
{
    if (!data || n < 2) return;
    uint8_t enc = data[0];
    const uint8_t * p = data + 1;
    size_t len = n - 1;
    char desc[64];
    size_t dlen = 0;
    if (enc == 0 || enc == 3) {
        while (dlen < len && p[dlen]) dlen++;
        if (dlen >= len) return;
        size_t copy = dlen < sizeof(desc) - 1 ? dlen : sizeof(desc) - 1;
        memcpy(desc, p, copy);
        desc[copy] = '\0';
        p += dlen + 1;
        len -= dlen + 1;
    } else {
        /* UTF-16 description: match the ASCII characters in the low bytes. */
        size_t i = 0;
        while (i + 1 < len && (p[i] || p[i + 1])) {
            uint16_t u = enc == 1 ? (uint16_t) (p[i] | (p[i + 1] << 8))
                                  : (uint16_t) ((p[i] << 8) | p[i + 1]);
            if (u == 0xfeff && i == 0) { i += 2; continue; }
            if (u >= 0x20 && u < 0x7f && dlen < sizeof(desc) - 1)
                desc[dlen++] = (char) u;
            else
                dlen = sizeof(desc);
            i += 2;
        }
        if (i + 1 >= len) return;
        desc[dlen] = '\0';
        p += i + 2;
        len -= i + 2;
    }
    char value[64];
    decode_text_value(enc, p, len, value, sizeof(value));
    if (strcasecmp(desc, "REPLAYGAIN_TRACK_GAIN") == 0 ||
        strcasecmp(desc, "REPLAYGAIN_ALBUM_GAIN") == 0 ||
        strcasecmp(desc, "REPLAYGAIN_TRACK_PEAK") == 0 ||
        strcasecmp(desc, "REPLAYGAIN_ALBUM_PEAK") == 0) {
        float v = 0.0f;
        if (strcasecmp(desc, "REPLAYGAIN_TRACK_GAIN") == 0) {
            if (parse_gain_db(value, strlen(value), &v)) {
                out->rg_track_gain = v; out->has_rg_track = 1;
            }
        } else if (strcasecmp(desc, "REPLAYGAIN_ALBUM_GAIN") == 0) {
            if (parse_gain_db(value, strlen(value), &v)) {
                out->rg_album_gain = v; out->has_rg_album = 1;
            }
        } else if (strcasecmp(desc, "REPLAYGAIN_TRACK_PEAK") == 0) {
            char * end = NULL;
            float pk = strtof(value, &end);
            if (end != value && pk > 0.0f && pk <= 10.0f) {
                out->rg_track_peak = pk; out->has_rg_track_peak = 1;
            }
        } else {
            char * end = NULL;
            float pk = strtof(value, &end);
            if (end != value && pk > 0.0f && pk <= 10.0f) {
                out->rg_album_peak = pk; out->has_rg_album_peak = 1;
            }
        }
    }
}

static bool parse_peak_val(const char * s, size_t len, float * out)
{
    if (!s || !len || !out) return false;
    char buf[48];
    size_t n = len < sizeof(buf) - 1 ? len : sizeof(buf) - 1;
    memcpy(buf, s, n);
    buf[n] = '\0';
    char * end = NULL;
    float v = strtof(buf, &end);
    if (end == buf || v <= 0.0f || v > 10.0f) return false;
    *out = v;
    return true;
}

static bool parse_r128_gain_db(const char * s, size_t len, float * out)
{
    if (!s || !len || !out) return false;
    char buf[32];
    size_t n = len < sizeof(buf) - 1 ? len : sizeof(buf) - 1;
    memcpy(buf, s, n);
    buf[n] = '\0';
    char * end = NULL;
    long q78 = strtol(buf, &end, 10);
    if (end == buf || q78 < -32768 || q78 > 32767) return false;
    /* RFC 7845 R128_*_GAIN is Q7.8 dB relative to -23 LUFS; +5 dB aligns to -18 LUFS RG target. */
    *out = (float) q78 / 256.0f + 5.0f;
    return true;
}

static void apply_rg_kv(const char * key, const char * value, size_t vlen, shelf_tags_t * out)
{
    if (!key || !value || !vlen || !out) return;
    float v = 0.0f;
    if (strcasecmp(key, "REPLAYGAIN_TRACK_GAIN") == 0) {
        if (parse_gain_db(value, vlen, &v)) { out->rg_track_gain = v; out->has_rg_track = 1; }
    } else if (strcasecmp(key, "REPLAYGAIN_ALBUM_GAIN") == 0) {
        if (parse_gain_db(value, vlen, &v)) { out->rg_album_gain = v; out->has_rg_album = 1; }
    } else if (strcasecmp(key, "REPLAYGAIN_TRACK_PEAK") == 0) {
        if (parse_peak_val(value, vlen, &v)) { out->rg_track_peak = v; out->has_rg_track_peak = 1; }
    } else if (strcasecmp(key, "REPLAYGAIN_ALBUM_PEAK") == 0) {
        if (parse_peak_val(value, vlen, &v)) { out->rg_album_peak = v; out->has_rg_album_peak = 1; }
    } else if (strcasecmp(key, "R128_TRACK_GAIN") == 0) {
        if (!out->has_rg_track && parse_r128_gain_db(value, vlen, &v)) {
            out->rg_track_gain = v; out->has_rg_track = 1;
        }
    } else if (strcasecmp(key, "R128_ALBUM_GAIN") == 0) {
        if (!out->has_rg_album && parse_r128_gain_db(value, vlen, &v)) {
            out->rg_album_gain = v; out->has_rg_album = 1;
        }
    }
}

static bool id3_parse_v2(FILE * f, shelf_tags_t * out)
{
    if (fseeko(f, 0, SEEK_SET) != 0) return false;
    uint8_t h[10];
    if (fread(h, 1, sizeof(h), f) != sizeof(h)) return false;
    if (memcmp(h, "ID3", 3) != 0) return false;
    unsigned version = h[3];
    if (version < 2 || version > 4) return false;
    uint32_t tag_size = synchsafe32(h + 6);
    bool footer = version == 4 && (h[5] & 0x10) != 0;
    uint64_t tag_end = 10ull + tag_size + (footer ? 10ull : 0ull);
    off_t pos = 10;

    if (h[5] & 0x40) {
        if (version == 2) return false; /* compressed tag */
        uint8_t ext[4];
        if (fseeko(f, (off_t) pos, SEEK_SET) != 0 || fread(ext, 1, 4, f) != 4)
            return false;
        uint32_t ext_size = version == 4 ? synchsafe32(ext) : be32(ext);
        if (version == 3) pos += 4 + (off_t) ext_size;
        else pos += (off_t) ext_size;
        if (pos < 10 || (uint64_t) pos > tag_end) return false;
    }

    while ((uint64_t) pos + 6 <= tag_end) {
        if (fseeko(f, pos, SEEK_SET) != 0) break;
        char id[5] = {0};
        uint32_t size = 0;
        uint32_t header = 0;
        if (version == 2) {
            uint8_t fh[6];
            if (fread(fh, 1, 6, f) != 6) break;
            if (fh[0] == 0) break;
            memcpy(id, fh, 3);
            size = ((uint32_t) fh[3] << 16) | ((uint32_t) fh[4] << 8) | fh[5];
            header = 6;
        } else {
            uint8_t fh[10];
            if (fread(fh, 1, 10, f) != 10) break;
            if (fh[0] == 0) break;
            memcpy(id, fh, 4);
            size = version == 4 ? synchsafe32(fh + 4) : be32(fh + 4);
            header = 10;
        }
        if (size == 0 || (uint64_t) pos + header + size > tag_end) break;

        bool want = strcmp(id, "TIT2") == 0 || strcmp(id, "TPE1") == 0 ||
                    strcmp(id, "TALB") == 0 || strcmp(id, "TPE2") == 0 ||
                    strcmp(id, "TCON") == 0 || strcmp(id, "TRCK") == 0 ||
                    strcmp(id, "TPOS") == 0 || strcmp(id, "TYER") == 0 ||
                    strcmp(id, "TDRC") == 0 || strcmp(id, "TXXX") == 0 ||
                    strcmp(id, "TT2") == 0 || strcmp(id, "TP1") == 0 ||
                    strcmp(id, "TAL") == 0 || strcmp(id, "TP2") == 0 ||
                    strcmp(id, "TCO") == 0 || strcmp(id, "TRK") == 0 ||
                    strcmp(id, "TPA") == 0 || strcmp(id, "TYE") == 0;
        if (want) {
            uint8_t data[TAG_TEXT_MAX];
            size_t n = size < sizeof(data) ? size : sizeof(data);
            if (fread(data, 1, n, f) != n) break;
            if (strcmp(id, "TXXX") == 0) {
                id3_txxx(data, n, out);
                pos += header + (off_t) size;
                continue;
            }
            char value[256];
            decode_text_value(data[0], data + 1, n > 0 ? n - 1 : 0,
                              value, sizeof(value));
            if (strcmp(id, "TIT2") == 0 || strcmp(id, "TT2") == 0)
                tag_set(out->title, sizeof(out->title), value);
            else if (strcmp(id, "TPE1") == 0 || strcmp(id, "TP1") == 0)
                tag_append(out->artist, sizeof(out->artist), value, strlen(value));
            else if (strcmp(id, "TALB") == 0 || strcmp(id, "TAL") == 0)
                tag_set(out->album, sizeof(out->album), value);
            else if (strcmp(id, "TPE2") == 0 || strcmp(id, "TP2") == 0)
                tag_set(out->album_artist, sizeof(out->album_artist), value);
            else if (strcmp(id, "TCON") == 0 || strcmp(id, "TCO") == 0)
                tag_set(out->genre, sizeof(out->genre), value);
            else if (strcmp(id, "TRCK") == 0 || strcmp(id, "TRK") == 0)
                out->track = leading_int(value);
            else if (strcmp(id, "TPOS") == 0 || strcmp(id, "TPA") == 0)
                out->disc = leading_int(value);
            else if (strcmp(id, "TYER") == 0 || strcmp(id, "TDRC") == 0 ||
                     strcmp(id, "TYE") == 0)
                out->year = leading_year(value);
        }
        pos += header + (off_t) size;
    }
    return true;
}

static bool id3_parse_v1(FILE * f, shelf_tags_t * out)
{
    if (fseeko(f, -128, SEEK_END) != 0) return false;
    uint8_t b[128];
    if (fread(b, 1, sizeof(b), f) != sizeof(b)) return false;
    if (memcmp(b, "TAG", 3) != 0) return false;
    char tmp[64];
    if (!out->title[0]) {
        latin1_to_utf8(b + 3, 30, tmp, sizeof(tmp));
        tag_set(out->title, sizeof(out->title), tmp);
    }
    if (!out->artist[0]) {
        latin1_to_utf8(b + 33, 30, tmp, sizeof(tmp));
        tag_set(out->artist, sizeof(out->artist), tmp);
    }
    if (!out->album[0]) {
        latin1_to_utf8(b + 63, 30, tmp, sizeof(tmp));
        tag_set(out->album, sizeof(out->album), tmp);
    }
    if (!out->year) {
        latin1_to_utf8(b + 93, 4, tmp, sizeof(tmp));
        out->year = leading_year(tmp);
    }
    return true;
}

/* --------------------------------------------------------- MP3 duration */

typedef struct {
    int bitrate_kbps;
    int rate;
    int channels;
    int samples;
    int side_info;
    size_t frame_len;
} mp3_frame_t;

static bool mp3_frame_info(const uint8_t * p, size_t avail, mp3_frame_t * out)
{
    if (!p || !out || avail < 4) return false;
    if (p[0] != 0xff || (p[1] & 0xe0) != 0xe0) return false;
    int version_bits = (p[1] >> 3) & 3;
    int layer_bits = (p[1] >> 1) & 3;
    if (version_bits == 1 || layer_bits != 1) return false; /* MPEG1/2/2.5 Layer III */
    int bitrate_index = (p[2] >> 4) & 0x0f;
    int rate_index = (p[2] >> 2) & 3;
    if (bitrate_index == 0 || bitrate_index == 15 || rate_index == 3) return false;

    static const int br_mpeg1[16] = {
        0, 32, 40, 48, 56, 64, 80, 96, 112, 128, 160, 192, 224, 256, 320, 0
    };
    static const int br_mpeg2[16] = {
        0, 8, 16, 24, 32, 40, 48, 56, 64, 80, 96, 112, 128, 144, 160, 0
    };
    static const int sr_mpeg1[3] = { 44100, 48000, 32000 };
    static const int sr_mpeg2[3] = { 22050, 24000, 16000 };
    static const int sr_mpeg25[3] = { 11025, 12000, 8000 };

    int rate;
    if (version_bits == 3) rate = sr_mpeg1[rate_index];
    else if (version_bits == 2) rate = sr_mpeg2[rate_index];
    else rate = sr_mpeg25[rate_index];
    int bitrate = version_bits == 3 ? br_mpeg1[bitrate_index] : br_mpeg2[bitrate_index];
    if (rate <= 0 || bitrate <= 0) return false;
    int channels = ((p[3] >> 6) == 3) ? 1 : 2;
    int padding = (p[2] >> 1) & 1;
    size_t frame_len;
    int samples;
    int side_info;
    if (version_bits == 3) {
        frame_len = (size_t) (144 * bitrate * 1000 / rate + padding);
        samples = 1152;
        side_info = channels == 1 ? 17 : 32;
    } else {
        frame_len = (size_t) (72 * bitrate * 1000 / rate + padding);
        samples = 576;
        side_info = channels == 1 ? 9 : 17;
    }
    if (frame_len < 4 || frame_len > 4096) return false;
    out->bitrate_kbps = bitrate;
    out->rate = rate;
    out->channels = channels;
    out->samples = samples;
    out->side_info = side_info;
    out->frame_len = frame_len;
    return true;
}

static uint64_t id3v2_skip_size(FILE * f)
{
    if (fseeko(f, 0, SEEK_SET) != 0) return 0;
    uint8_t h[10];
    if (fread(h, 1, sizeof(h), f) != sizeof(h)) return 0;
    if (memcmp(h, "ID3", 3) != 0) return 0;
    unsigned version = h[3];
    if (version < 2 || version > 4) return 0;
    uint32_t size = synchsafe32(h + 6);
    bool footer = version == 4 && (h[5] & 0x10) != 0;
    return 10ull + size + (footer ? 10ull : 0ull);
}

static void mp3_parse_duration(FILE * f, shelf_tags_t * out)
{
    if (!f || !out) return;
    if (fseeko(f, 0, SEEK_END) != 0) return;
    off_t end_off = ftello(f);
    if (end_off <= 0) return;
    uint64_t file_end = (uint64_t) end_off;
    uint64_t audio_start = id3v2_skip_size(f);
    if (audio_start >= file_end) return;

    bool has_v1 = false;
    if (file_end >= 128) {
        if (fseeko(f, -(off_t) 128, SEEK_END) == 0) {
            uint8_t tag[3];
            if (fread(tag, 1, 3, f) == 3 && memcmp(tag, "TAG", 3) == 0)
                has_v1 = true;
        }
    }

    uint64_t remain = file_end - audio_start;
    size_t want = remain > 65536 ? 65536 : (size_t) remain;
    uint8_t * buf = (uint8_t *) malloc(want);
    if (!buf) return;
    if (fseeko(f, (off_t) audio_start, SEEK_SET) != 0 ||
        fread(buf, 1, want, f) != want) {
        free(buf);
        return;
    }

    size_t found = 0;
    bool have_frame = false;
    mp3_frame_t frame;
    memset(&frame, 0, sizeof(frame));
    for (size_t i = 0; i + 4 <= want; i++) {
        if (!mp3_frame_info(buf + i, want - i, &frame)) continue;
        if (i + frame.frame_len + 4 <= want) {
            mp3_frame_t next;
            if (!mp3_frame_info(buf + i + frame.frame_len,
                                want - i - frame.frame_len, &next))
                continue;
        }
        found = i;
        have_frame = true;
        break;
    }
    if (!have_frame) {
        free(buf);
        return;
    }

    out->sample_rate = (uint32_t) frame.rate;
    out->channels = (uint32_t) frame.channels;

    uint64_t duration_ms = 0;
    bool have_duration = false;
    size_t xing = found + 4 + (size_t) frame.side_info;
    if (xing + 12 <= want &&
        (memcmp(buf + xing, "Xing", 4) == 0 || memcmp(buf + xing, "Info", 4) == 0)) {
        uint32_t flags = be32(buf + xing + 4);
        if ((flags & 1u) != 0) {
            uint32_t frames = be32(buf + xing + 8);
            if (frames > 0 && frames < 100000000u) {
                duration_ms = (uint64_t) frames * (uint64_t) frame.samples * 1000ull /
                              (uint64_t) frame.rate;
                have_duration = true;
            }
        }
    }
    if (!have_duration) {
        uint64_t audio_bytes = file_end - audio_start;
        if (found < audio_bytes) audio_bytes -= found;
        else audio_bytes = 0;
        if (has_v1 && audio_bytes >= 128) audio_bytes -= 128;
        else if (has_v1) audio_bytes = 0;
        if (audio_bytes > 0)
            duration_ms = audio_bytes * 8ull / (uint64_t) frame.bitrate_kbps;
    }
    out->duration_ms = duration_ms;
    free(buf);
}

/* ------------------------------------------------------------- FLAC tags */

static void parse_vorbis_comments(const uint8_t * data, size_t len, size_t off,
                                  shelf_tags_t * out)
{
    if (!data || off > len) return;
    if (len - off < 8) return;
    uint32_t vendor_len = le32(data + off);
    off += 4;
    if (vendor_len > len - off) return;
    off += vendor_len;
    if (len - off < 4) return;
    uint32_t count = le32(data + off);
    off += 4;
    if (count > 100000) count = 100000;

    for (uint32_t i = 0; i < count; i++) {
        if (len - off < 4) break;
        uint32_t n = le32(data + off);
        off += 4;
        if (n > len - off) break;
        const uint8_t * s = data + off;
        off += n;
        const uint8_t * eq = memchr(s, '=', n);
        if (!eq) continue;
        size_t klen = (size_t) (eq - s);
        const char * value = (const char *) (eq + 1);
        size_t vlen = n - klen - 1;
        if (klen == 5 && strncasecmp((const char *) s, "TITLE", 5) == 0)
            tag_set_len(out->title, sizeof(out->title), value, vlen);
        else if (klen == 6 && strncasecmp((const char *) s, "ARTIST", 6) == 0)
            tag_append(out->artist, sizeof(out->artist), value, vlen);
        else if (klen == 5 && strncasecmp((const char *) s, "ALBUM", 5) == 0)
            tag_set_len(out->album, sizeof(out->album), value, vlen);
        else if ((klen == 11 && strncasecmp((const char *) s, "ALBUMARTIST", 11) == 0) ||
                 (klen == 12 && strncasecmp((const char *) s, "ALBUM ARTIST", 12) == 0) ||
                 (klen == 12 && strncasecmp((const char *) s, "ALBUM_ARTIST", 12) == 0))
            tag_set_len(out->album_artist, sizeof(out->album_artist), value, vlen);
        else if (klen == 5 && strncasecmp((const char *) s, "GENRE", 5) == 0)
            tag_set_len(out->genre, sizeof(out->genre), value, vlen);
        else if (klen == 11 && strncasecmp((const char *) s, "TRACKNUMBER", 11) == 0) {
            char tmp[32];
            tag_set_len(tmp, sizeof(tmp), value, vlen);
            out->track = leading_int(tmp);
        } else if (klen == 5 && strncasecmp((const char *) s, "TRACK", 5) == 0) {
            char tmp[32];
            tag_set_len(tmp, sizeof(tmp), value, vlen);
            if (!out->track) out->track = leading_int(tmp);
        } else if (klen == 10 && strncasecmp((const char *) s, "DISCNUMBER", 10) == 0) {
            char tmp[32];
            tag_set_len(tmp, sizeof(tmp), value, vlen);
            out->disc = leading_int(tmp);
        } else if (klen == 4 && strncasecmp((const char *) s, "DATE", 4) == 0) {
            char tmp[32];
            tag_set_len(tmp, sizeof(tmp), value, vlen);
            out->year = leading_year(tmp);
        } else if (klen == 4 && strncasecmp((const char *) s, "YEAR", 4) == 0) {
            char tmp[32];
            tag_set_len(tmp, sizeof(tmp), value, vlen);
            if (!out->year) out->year = leading_year(tmp);
        } else if (klen <= 31) {
            char keybuf[32];
            memcpy(keybuf, s, klen);
            keybuf[klen] = '\0';
            apply_rg_kv(keybuf, value, vlen, out);
        }
    }
}

static bool flac_parse(FILE * f, shelf_tags_t * out)
{
    if (fseeko(f, 0, SEEK_SET) != 0) return false;
    uint8_t h[4];
    if (fread(h, 1, 4, f) != 4) return false;
    if (memcmp(h, "fLaC", 4) != 0) return false;

    for (;;) {
        uint8_t bh[4];
        if (fread(bh, 1, 4, f) != 4) break;
        bool last = (bh[0] & 0x80) != 0;
        unsigned type = bh[0] & 0x7f;
        uint32_t len = ((uint32_t) bh[1] << 16) | ((uint32_t) bh[2] << 8) | bh[3];
        if (type == 0 && len >= 34) {
            uint8_t b[34];
            if (fread(b, 1, sizeof(b), f) != sizeof(b)) break;
            uint32_t rate = ((uint32_t) b[10] << 12) | ((uint32_t) b[11] << 4) | (b[12] >> 4);
            uint32_t channels = ((b[12] >> 1) & 0x07) + 1;
            uint64_t total = ((uint64_t) (b[13] & 0x0f) << 32) |
                             ((uint64_t) b[14] << 24) | ((uint64_t) b[15] << 16) |
                             ((uint64_t) b[16] << 8) | b[17];
            if (rate) {
                out->sample_rate = rate;
                out->channels = channels;
                out->duration_ms = total * 1000ull / rate;
            }
            if (len > 34) fseeko(f, len - 34, SEEK_CUR);
        } else if (type == 4 && len > 0 && len <= TAG_BLOCK_MAX) {
            uint8_t * b = (uint8_t *) malloc(len);
            if (!b) break;
            if (fread(b, 1, len, f) != len) { free(b); break; }
            parse_vorbis_comments(b, len, 0, out);
            free(b);
        } else {
            if (fseeko(f, len, SEEK_CUR) != 0) break;
        }
        if (last) break;
    }
    return true;
}

/* ------------------------------------------------------------- MP4 tags */

typedef struct {
    uint64_t data_start;
    uint64_t data_end;
    char type[5];
} mp4_box_t;

static bool mp4_next_box(FILE * f, uint64_t * pos, uint64_t end, mp4_box_t * out)
{
    if (!pos || !out || *pos + 8 > end) return false;
    if (fseeko(f, (off_t) *pos, SEEK_SET) != 0) return false;
    uint8_t h[16];
    if (fread(h, 1, 8, f) != 8) return false;
    uint64_t size = be32(h);
    memcpy(out->type, h + 4, 4);
    out->type[4] = '\0';
    unsigned header = 8;
    if (size == 1) {
        if (fread(h + 8, 1, 8, f) != 8) return false;
        size = be64(h + 8);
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

static bool mp4_find_child(FILE * f, uint64_t start, uint64_t end,
                           const char * type, mp4_box_t * out)
{
    uint64_t pos = start;
    while (pos + 8 <= end) {
        mp4_box_t b;
        uint64_t next = pos;
        if (!mp4_next_box(f, &next, end, &b)) break;
        if (memcmp(b.type, type, 4) == 0) {
            *out = b;
            return true;
        }
        pos = next;
    }
    return false;
}

static void mp4_parse_ilst(FILE * f, mp4_box_t ilst, shelf_tags_t * out)
{
    uint64_t pos = ilst.data_start;
    while (pos + 8 <= ilst.data_end) {
        mp4_box_t item;
        uint64_t next = pos;
        if (!mp4_next_box(f, &next, ilst.data_end, &item)) break;
        bool is_text = memcmp(item.type, "\xa9" "nam", 4) == 0 ||
                       memcmp(item.type, "\xa9" "ART", 4) == 0 ||
                       memcmp(item.type, "\xa9" "alb", 4) == 0 ||
                       memcmp(item.type, "aART", 4) == 0 ||
                       memcmp(item.type, "\xa9" "gen", 4) == 0 ||
                       memcmp(item.type, "\xa9" "day", 4) == 0;
        bool is_trkn = memcmp(item.type, "trkn", 4) == 0;
        bool is_disk = memcmp(item.type, "disk", 4) == 0;
        bool is_free = memcmp(item.type, "----", 4) == 0;
        if (is_free) {
            char fname[64] = "";
            char fval[64] = "";
            uint64_t dpos = item.data_start;
            while (dpos + 8 <= item.data_end) {
                mp4_box_t sub;
                uint64_t next_sub = dpos;
                if (!mp4_next_box(f, &next_sub, item.data_end, &sub)) break;
                uint64_t plen = sub.data_end - sub.data_start;
                if (memcmp(sub.type, "name", 4) == 0 && plen > 4 && plen <= 68) {
                    uint8_t b[68];
                    if (fseeko(f, (off_t) sub.data_start, SEEK_SET) == 0 &&
                        fread(b, 1, (size_t) plen, f) == (size_t) plen) {
                        size_t nl = (size_t) (plen - 4);
                        if (nl >= sizeof(fname)) nl = sizeof(fname) - 1;
                        memcpy(fname, b + 4, nl);
                        fname[nl] = '\0';
                    }
                } else if (memcmp(sub.type, "data", 4) == 0 && plen > 8 && plen <= 72) {
                    uint8_t b[72];
                    if (fseeko(f, (off_t) sub.data_start, SEEK_SET) == 0 &&
                        fread(b, 1, (size_t) plen, f) == (size_t) plen) {
                        size_t vl = (size_t) (plen - 8);
                        if (vl >= sizeof(fval)) vl = sizeof(fval) - 1;
                        memcpy(fval, b + 8, vl);
                        fval[vl] = '\0';
                    }
                }
                dpos = next_sub;
            }
            if (fname[0] && fval[0]) apply_rg_kv(fname, fval, strlen(fval), out);
        } else if (is_text || is_trkn || is_disk) {
            uint64_t dpos = item.data_start;
            while (dpos + 8 <= item.data_end) {
                mp4_box_t data;
                uint64_t next_data = dpos;
                if (!mp4_next_box(f, &next_data, item.data_end, &data)) break;
                if (memcmp(data.type, "data", 4) == 0) {
                    uint64_t plen = data.data_end - data.data_start;
                    if (plen >= 8) {
                        uint8_t head[8];
                        if (fseeko(f, (off_t) data.data_start, SEEK_SET) == 0 &&
                            fread(head, 1, 8, f) == 8) {
                            uint32_t dtype = be32(head);
                            uint64_t clen = plen - 8;
                            uint8_t * buf = NULL;
                            if (is_text && (dtype == 0 || dtype == 1) && clen <= TAG_TEXT_MAX) {
                                buf = (uint8_t *) malloc((size_t) clen + 1);
                                if (buf) {
                                    if (clen == 0 ||
                                        fread(buf, 1, (size_t) clen, f) == (size_t) clen) {
                                        buf[clen] = 0;
                                        const char * val = (const char *) buf;
                                        if (memcmp(item.type, "\xa9" "nam", 4) == 0)
                                            tag_set(out->title, sizeof(out->title), val);
                                        else if (memcmp(item.type, "\xa9" "ART", 4) == 0)
                                            tag_append(out->artist, sizeof(out->artist), val, strlen(val));
                                        else if (memcmp(item.type, "\xa9" "alb", 4) == 0)
                                            tag_set(out->album, sizeof(out->album), val);
                                        else if (memcmp(item.type, "aART", 4) == 0)
                                            tag_set(out->album_artist, sizeof(out->album_artist), val);
                                        else if (memcmp(item.type, "\xa9" "gen", 4) == 0)
                                            tag_set(out->genre, sizeof(out->genre), val);
                                        else if (memcmp(item.type, "\xa9" "day", 4) == 0)
                                            out->year = leading_year(val);
                                    }
                                    free(buf);
                                }
                            } else if ((is_trkn || is_disk) && clen >= 6 && clen <= 64) {
                                uint8_t b[64];
                                if (fread(b, 1, (size_t) clen, f) == (size_t) clen) {
                                    if (is_trkn) out->track = be16(b + 2);
                                    else out->disc = be16(b + 2);
                                }
                            } else if (is_text && clen > 0) {
                                /* Oversized text tag: skip rather than allocate. */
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

static bool mp4_parse(FILE * f, shelf_tags_t * out)
{
    if (fseeko(f, 0, SEEK_END) != 0) return false;
    off_t file_end_off = ftello(f);
    if (file_end_off <= 0) return false;
    uint64_t file_end = (uint64_t) file_end_off;
    if (fseeko(f, 0, SEEK_SET) != 0) return false;

    mp4_box_t moov;
    bool found_moov = false;
    uint64_t pos = 0;
    while (pos + 8 <= file_end) {
        mp4_box_t b;
        uint64_t next = pos;
        if (!mp4_next_box(f, &next, file_end, &b)) break;
        if (memcmp(b.type, "moov", 4) == 0) { moov = b; found_moov = true; break; }
        pos = next;
    }
    if (!found_moov) return false;

    mp4_box_t b;
    if (mp4_find_child(f, moov.data_start, moov.data_end, "mvhd", &b)) {
        uint64_t plen = b.data_end - b.data_start;
        uint8_t h[32];
        size_t n = plen < sizeof(h) ? (size_t) plen : sizeof(h);
        if (n >= 20 && fseeko(f, (off_t) b.data_start, SEEK_SET) == 0 &&
            fread(h, 1, n, f) == n) {
            uint32_t timescale;
            uint64_t duration;
            if (h[0] == 1) {
                if (n < 32) { timescale = 0; duration = 0; }
                else {
                    timescale = be32(h + 20);
                    duration = be64(h + 24);
                }
            } else {
                timescale = be32(h + 12);
                duration = be32(h + 16);
            }
            if (timescale) {
                uint64_t sec = duration / timescale;
                uint64_t rem = duration % timescale;
                out->duration_ms = sec * 1000ull + rem * 1000ull / timescale;
            }
        }
    }

    mp4_box_t udta, meta, ilst;
    bool have_meta = false;
    if (mp4_find_child(f, moov.data_start, moov.data_end, "udta", &udta) &&
        mp4_find_child(f, udta.data_start, udta.data_end, "meta", &meta)) {
        have_meta = true;
    } else if (mp4_find_child(f, moov.data_start, moov.data_end, "meta", &meta)) {
        have_meta = true;
    }
    if (have_meta) {
        uint64_t child_start = meta.data_start + 4;
        if (child_start <= meta.data_end &&
            mp4_find_child(f, child_start, meta.data_end, "ilst", &ilst))
            mp4_parse_ilst(f, ilst, out);
    }
    return true;
}

/* ----------------------------------------------------- Ogg (Opus/Vorbis) */

typedef struct {
    uint8_t * data;
    size_t len;
    size_t cap;
} ogg_packet_t;

static bool ogg_packet_append(ogg_packet_t * p, const uint8_t * src, size_t n)
{
    if (!p || n == 0) return true;
    if (p->len + n > OGG_PACKET_MAX) return false;
    if (p->len + n > p->cap) {
        size_t cap = p->cap ? p->cap : 512;
        while (cap < p->len + n) cap *= 2;
        if (cap > OGG_PACKET_MAX) cap = OGG_PACKET_MAX;
        uint8_t * grown = (uint8_t *) realloc(p->data, cap);
        if (!grown) return false;
        p->data = grown;
        p->cap = cap;
    }
    memcpy(p->data + p->len, src, n);
    p->len += n;
    return true;
}

static bool ogg_parse(FILE * f, bool opus, shelf_tags_t * out)
{
    if (fseeko(f, 0, SEEK_SET) != 0) return false;
    ogg_packet_t pkt[2];
    memset(pkt, 0, sizeof(pkt));
    int want = 2;
    int packet_index = 0;
    uint64_t last_granule = 0;
    bool have_granule = false;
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
        uint64_t granule = le64(h + 6);
        if (granule != UINT64_MAX) {
            last_granule = granule;
            have_granule = true;
        }
        bool collecting = packet_index < want;
        uint8_t * page = NULL;
        if (collecting) {
            page = (uint8_t *) malloc(payload ? payload : 1);
            if (!page) break;
            if (payload && fread(page, 1, payload, f) != payload) { free(page); break; }
            size_t page_off = 0;
            for (unsigned i = 0; i < nseg; i++) {
                size_t n = seg[i];
                if (packet_index >= want) break;
                if (!ogg_packet_append(&pkt[packet_index], page + page_off, n)) {
                    free(page);
                    goto done;
                }
                page_off += n;
                if (seg[i] < 255) packet_index++;
            }
            free(page);
        } else {
            if (payload && fseeko(f, (off_t) payload, SEEK_CUR) != 0) break;
        }
    }

done:
    if (packet_index >= want) {
        if (opus) {
            if (pkt[0].len >= 19 && memcmp(pkt[0].data, "OpusHead", 8) == 0) {
                out->channels = pkt[0].data[9];
                uint16_t pre_skip = (uint16_t) pkt[0].data[10] |
                                    ((uint16_t) pkt[0].data[11] << 8);
                out->sample_rate = 48000;
                if (have_granule && last_granule > pre_skip)
                    out->duration_ms = (last_granule - pre_skip) * 1000ull / 48000ull;
                if (pkt[1].len >= 8 && memcmp(pkt[1].data, "OpusTags", 8) == 0)
                    parse_vorbis_comments(pkt[1].data, pkt[1].len, 8, out);
                ok = true;
            }
        } else {
            if (pkt[0].len >= 30 && pkt[0].data[0] == 1 &&
                memcmp(pkt[0].data + 1, "vorbis", 6) == 0) {
                out->channels = pkt[0].data[11];
                out->sample_rate = le32(pkt[0].data + 12);
                if (have_granule && out->sample_rate)
                    out->duration_ms = last_granule * 1000ull / out->sample_rate;
                if (pkt[1].len >= 7 && pkt[1].data[0] == 3 &&
                    memcmp(pkt[1].data + 1, "vorbis", 6) == 0)
                    parse_vorbis_comments(pkt[1].data, pkt[1].len, 7, out);
                ok = true;
            }
        }
    }
    free(pkt[0].data);
    free(pkt[1].data);
    return ok;
}

/* --------------------------------------------------------------- WAV */

static bool wav_parse(FILE * f, shelf_tags_t * out)
{
    if (fseeko(f, 0, SEEK_SET) != 0) return false;
    uint8_t h[12];
    if (fread(h, 1, sizeof(h), f) != sizeof(h)) return false;
    if (memcmp(h, "RIFF", 4) != 0 || memcmp(h + 8, "WAVE", 4) != 0) return false;
    uint32_t byte_rate = 0;
    uint16_t channels = 0;
    uint32_t rate = 0;
    uint64_t data_size = 0;
    for (;;) {
        uint8_t ch[8];
        if (fread(ch, 1, sizeof(ch), f) != sizeof(ch)) break;
        uint32_t size = le32(ch + 4);
        if (memcmp(ch, "fmt ", 4) == 0) {
            uint8_t fmt[16];
            if (size < 16 || fread(fmt, 1, 16, f) != 16) break;
            channels = (uint16_t) (fmt[2] | (fmt[3] << 8));
            rate = le32(fmt + 4);
            byte_rate = le32(fmt + 8);
            if (size > 16)
                fseeko(f, (off_t) (size - 16 + (size & 1)), SEEK_CUR);
        } else if (memcmp(ch, "data", 4) == 0) {
            data_size = size;
            break;
        } else {
            uint32_t skip = size + (size & 1);
            if (fseeko(f, skip, SEEK_CUR) != 0) break;
        }
    }
    if (channels && rate) {
        out->channels = channels;
        out->sample_rate = rate;
        if (byte_rate)
            out->duration_ms = data_size * 1000ull / byte_rate;
    }
    return true;
}

/* --------------------------------------------------------------- API */

void shelf_tags_clear(shelf_tags_t * tags)
{
    if (tags) memset(tags, 0, sizeof(*tags));
}

void shelf_tags_read(const char * path, shelf_tags_t * tags)
{
    if (!tags) return;
    shelf_tags_clear(tags);
    if (!path) return;
    const char * dot = strrchr(path, '.');
    if (!dot) return;

    if (strcasecmp(dot, ".flac") == 0) {
        FILE * f = fopen(path, "rb");
        if (!f) return;
        flac_parse(f, tags);
        fclose(f);
    } else if (strcasecmp(dot, ".mp3") == 0) {
        FILE * f = fopen(path, "rb");
        if (!f) return;
        id3_parse_v2(f, tags);
        id3_parse_v1(f, tags);
        mp3_parse_duration(f, tags);
        fclose(f);
    } else if (strcasecmp(dot, ".aac") == 0) {
        FILE * f = fopen(path, "rb");
        if (!f) return;
        id3_parse_v2(f, tags);
        id3_parse_v1(f, tags);
        fclose(f);
    } else if (strcasecmp(dot, ".m4a") == 0) {
        FILE * f = fopen(path, "rb");
        if (!f) return;
        mp4_parse(f, tags);
        fclose(f);
    } else if (strcasecmp(dot, ".opus") == 0 || strcasecmp(dot, ".ogg") == 0 ||
               strcasecmp(dot, ".oga") == 0) {
        FILE * f = fopen(path, "rb");
        if (!f) return;
        ogg_parse(f, strcasecmp(dot, ".opus") == 0, tags);
        fclose(f);
    } else if (strcasecmp(dot, ".wav") == 0) {
        FILE * f = fopen(path, "rb");
        if (!f) return;
        wav_parse(f, tags);
        fclose(f);
    } else if (strcasecmp(dot, ".aif") == 0 || strcasecmp(dot, ".aiff") == 0) {
        FILE * f = fopen(path, "rb");
        if (!f) return;
        shelf_aiff_info_t info;
        if (shelf_aiff_read_info(f, &info)) {
            tags->channels = (uint32_t) info.channels;
            tags->sample_rate = info.sample_rate;
            if (info.sample_rate)
                tags->duration_ms = info.frames * 1000ull / info.sample_rate;
        }
        fclose(f);
    }
}
