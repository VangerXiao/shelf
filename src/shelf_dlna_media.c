#include "shelf_dlna_media.h"
#include "shelf.h"
#include "shelf_http.h"

#include <ctype.h>
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <unistd.h>

#define MEDIA_TEXT_MAX   400
#define MEDIA_COVER_MAX  (4u * 1024u * 1024u)

static void trim_copy(char * dst, size_t cap, const char * src)
{
    if (!dst || cap == 0) return;
    while (src && (*src == ' ' || *src == '\t' || *src == '\r' || *src == '\n')) src++;
    size_t n = src ? strlen(src) : 0;
    while (n > 0 && (src[n - 1] == ' ' || src[n - 1] == '\t' || src[n - 1] == '\r' || src[n - 1] == '\n')) n--;
    if (n >= cap) n = cap - 1;
    if (n) memcpy(dst, src, n);
    dst[n] = '\0';
}

static bool download_cover(const char * url, const char * cover_path)
{
    if (!cover_path || !cover_path[0]) return false;
    if (!url || !url[0]) {
        unlink(cover_path);
        return false;
    }
    char http_url[1300];
    if (strncasecmp(url, "https://", 8) == 0) {
        /* Shelf has no TLS backend; most image CDNs answer on plain HTTP. */
        snprintf(http_url, sizeof(http_url), "http://%s", url + 8);
        url = http_url;
    }
    if (strncasecmp(url, "http://", 7) != 0) {
        unlink(cover_path);
        return false;
    }
    char tmp[600];
    snprintf(tmp, sizeof(tmp), "%s.tmp", cover_path);
    unlink(tmp);
    char ct[64] = "";
    bool ok = shelf_http_download(url, tmp, MEDIA_COVER_MAX, ct, sizeof(ct), NULL, NULL, NULL);
    if (!ok) {
        unlink(tmp);
        shelf_log("dlna: cover download failed: %s", url);
        return false;
    }
    if (rename(tmp, cover_path) != 0) {
        unlink(tmp);
        return false;
    }
    shelf_log("dlna: cover saved (%s)", ct[0] ? ct : "image");
    return true;
}

/* ---------------------------------------------------------------- ID3v2.3 */

static void buf_append(uint8_t ** buf, size_t * len, size_t * cap, const void * data, size_t n)
{
    if (*len + n > *cap) {
        size_t want = *cap ? *cap : 256;
        while (want < *len + n) want *= 2;
        uint8_t * p = (uint8_t *) realloc(*buf, want);
        if (!p) return;
        *buf = p;
        *cap = want;
    }
    if (data && n) memcpy(*buf + *len, data, n);
    *len += n;
}

static void tag_frame(uint8_t ** tag, size_t * tlen, size_t * tcap,
                      const char * id, const uint8_t * body, size_t body_len)
{
    if (body_len > 0x7fffffffu) return;
    uint8_t h[10];
    memcpy(h, id, 4);
    h[4] = (uint8_t) (body_len >> 24);
    h[5] = (uint8_t) (body_len >> 16);
    h[6] = (uint8_t) (body_len >> 8);
    h[7] = (uint8_t) body_len;
    h[8] = h[9] = 0;
    buf_append(tag, tlen, tcap, h, sizeof(h));
    buf_append(tag, tlen, tcap, body, body_len);
}

static void tag_text(uint8_t ** tag, size_t * tlen, size_t * tcap,
                     const char * id, const char * text)
{
    if (!text || !text[0]) return;
    size_t n = strlen(text);
    if (n > MEDIA_TEXT_MAX) n = MEDIA_TEXT_MAX;
    uint8_t body[MEDIA_TEXT_MAX + 1];
    body[0] = 3; /* UTF-8: Shelf's ID3 reader accepts encoding 3 */
    memcpy(body + 1, text, n);
    tag_frame(tag, tlen, tcap, id, body, n + 1);
}

static void tag_apic(uint8_t ** tag, size_t * tlen, size_t * tcap,
                     const uint8_t * img, size_t img_len, bool png)
{
    if (!img || img_len == 0 || img_len > MEDIA_COVER_MAX) return;
    const char * mime = png ? "image/png" : "image/jpeg";
    size_t mlen = strlen(mime) + 1;
    size_t blen = 1 + mlen + 1 + 1 + img_len; /* enc + mime NUL + type + desc NUL + image */
    uint8_t * body = (uint8_t *) malloc(blen);
    if (!body) return;
    size_t o = 0;
    body[o++] = 3;
    memcpy(body + o, mime, mlen);
    o += mlen;
    body[o++] = 3; /* front cover */
    body[o++] = 0; /* empty description */
    memcpy(body + o, img, img_len);
    tag_frame(tag, tlen, tcap, "APIC", body, blen);
    free(body);
}

static bool write_id3_mp3(const char * path, const char * title, const char * artist,
                          const char * album, const uint8_t * cover, size_t cover_len)
{
    if (!path || strcasecmp(path + (strlen(path) > 4 ? strlen(path) - 4 : 0), ".mp3") != 0)
        return false;
    if (!(title && title[0]) && !(artist && artist[0]) && !(album && album[0]) && !cover)
        return false;

    uint8_t * tag = NULL;
    size_t tlen = 0, tcap = 0;
    tag_text(&tag, &tlen, &tcap, "TIT2", title);
    tag_text(&tag, &tlen, &tcap, "TPE1", artist);
    tag_text(&tag, &tlen, &tcap, "TALB", album);
    if (cover && cover_len) {
        bool png = cover_len >= 8 && cover[0] == 0x89 && cover[1] == 'P' && cover[2] == 'N' && cover[3] == 'G';
        tag_apic(&tag, &tlen, &tcap, cover, cover_len, png);
    }
    if (!tag || tlen == 0 || tlen > 0x0fffffffu) {
        free(tag);
        return false;
    }
    uint8_t header[10];
    memcpy(header, "ID3", 3);
    header[3] = 3;
    header[4] = 0;
    header[5] = 0;
    header[6] = (uint8_t) ((tlen >> 21) & 0x7f);
    header[7] = (uint8_t) ((tlen >> 14) & 0x7f);
    header[8] = (uint8_t) ((tlen >> 7) & 0x7f);
    header[9] = (uint8_t) (tlen & 0x7f);

    FILE * in = fopen(path, "rb");
    if (!in) { free(tag); return false; }
    uint8_t h[10];
    size_t skip = 0;
    if (fread(h, 1, 10, in) == 10 && memcmp(h, "ID3", 3) == 0 && h[3] >= 2 && h[3] <= 4) {
        size_t old = ((size_t) (h[6] & 0x7f) << 21) | ((size_t) (h[7] & 0x7f) << 14) |
                     ((size_t) (h[8] & 0x7f) << 7) | (size_t) (h[9] & 0x7f);
        skip = 10 + old + ((h[5] & 0x10) ? 10 : 0);
    }
    fseek(in, (long) skip, SEEK_SET);
    char tmp[600];
    snprintf(tmp, sizeof(tmp), "%s.tagtmp", path);
    FILE * out = fopen(tmp, "wb");
    if (!out) { fclose(in); free(tag); return false; }
    bool ok = fwrite(header, 1, 10, out) == 10 && fwrite(tag, 1, tlen, out) == tlen;
    uint8_t buf[65536];
    size_t n;
    while (ok && (n = fread(buf, 1, sizeof(buf), in)) > 0) {
        if (fwrite(buf, 1, n, out) != n) ok = false;
    }
    if (fclose(out) != 0) ok = false;
    fclose(in);
    free(tag);
    if (!ok) {
        unlink(tmp);
        return false;
    }
    chmod(tmp, 0644);
    if (rename(tmp, path) != 0) {
        unlink(tmp);
        return false;
    }
    return true;
}

bool shelf_dlna_media_prepare(const char * audio_path,
                              const char * title,
                              const char * artist,
                              const char * album,
                              const char * art_uri,
                              const char * cover_path)
{
    if (!audio_path || !audio_path[0]) return false;
    char t[300], a[300], al[300];
    trim_copy(t, sizeof(t), title);
    trim_copy(a, sizeof(a), artist);
    trim_copy(al, sizeof(al), album);

    uint8_t * cover = NULL;
    size_t cover_len = 0;
    bool cover_ok = false;
    if (cover_path && cover_path[0]) {
        unlink(cover_path);
        if (art_uri && art_uri[0] && download_cover(art_uri, cover_path)) {
            FILE * f = fopen(cover_path, "rb");
            if (f) {
                fseek(f, 0, SEEK_END);
                long n = ftell(f);
                fseek(f, 0, SEEK_SET);
                if (n > 0 && (size_t) n <= MEDIA_COVER_MAX) {
                    cover = (uint8_t *) malloc((size_t) n);
                    if (cover && fread(cover, 1, (size_t) n, f) == (size_t) n) {
                        cover_len = (size_t) n;
                        cover_ok = true;
                    } else {
                        free(cover);
                        cover = NULL;
                    }
                }
                fclose(f);
            }
            if (!cover_ok) unlink(cover_path);
        }
    }

    bool tagged = write_id3_mp3(audio_path, t[0] ? t : NULL, a[0] ? a : NULL,
                                al[0] ? al : NULL, cover, cover_len);
    shelf_log("dlna: media prepared cover=%d id3=%d title='%s' artist='%s'",
              cover_ok ? 1 : 0, tagged ? 1 : 0, t, a);
    free(cover);
    return cover_ok || tagged;
}
