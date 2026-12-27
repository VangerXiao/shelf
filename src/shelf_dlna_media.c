#include "shelf_dlna_media.h"
#include "shelf.h"
#include "shelf_http.h"

#include "cjson/cJSON.h"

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
#define MEDIA_LYRIC_MAX  (256u * 1024u)
#define MEDIA_BODY_MAX   (2u * 1024u * 1024u)

static bool http_get(const char * url, char ** out, size_t * out_len, size_t max)
{
    if (out) *out = NULL;
    if (out_len) *out_len = 0;
    if (!url || !out || !out_len) return false;
    shelf_http_response_t resp;
    memset(&resp, 0, sizeof(resp));
    shelf_http_request_t req;
    memset(&req, 0, sizeof(req));
    req.method = "GET";
    req.url = url;
    req.timeout_ms = 12000;
    req.max_redirects = 3;
    req.max_body = max;
    if (!shelf_http_request(&req, &resp)) return false;
    bool ok = resp.status == 200 && resp.body && resp.body_len > 0;
    if (ok) {
        *out = (char *) resp.body;
        *out_len = resp.body_len;
        resp.body = NULL;
    }
    shelf_http_response_free(&resp);
    return ok;
}

static void url_encode(const char * src, char * dst, size_t cap)
{
    static const char hex[] = "0123456789ABCDEF";
    size_t o = 0;
    if (!dst || cap == 0) return;
    for (const unsigned char * p = (const unsigned char *) (src ? src : ""); *p && o + 4 < cap; p++) {
        if (isalnum(*p) || *p == '-' || *p == '_' || *p == '.' || *p == '~') {
            dst[o++] = (char) *p;
        } else {
            dst[o++] = '%';
            dst[o++] = hex[*p >> 4];
            dst[o++] = hex[*p & 15];
        }
    }
    dst[o] = '\0';
}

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

static char * json_string(cJSON * obj, const char * key)
{
    cJSON * it = cJSON_GetObjectItemCaseSensitive(obj, key);
    if (!cJSON_IsString(it) || !it->valuestring || !it->valuestring[0]) return NULL;
    return strdup(it->valuestring);
}

/* NetEase's public search + lyric endpoints are reachable over plain HTTP,
 * which Shelf's small HTTP client supports without TLS.  Match the cast
 * title and artist, then prefer the first exact-title result that carries a
 * non-empty synced LRC. */
static char * fetch_netease_lyric(const char * title, const char * artist)
{
    if (!title || !title[0]) return NULL;
    char et[900], ea[900];
    url_encode(title, et, sizeof(et));
    url_encode(artist ? artist : "", ea, sizeof(ea));
    char url[2200];
    snprintf(url, sizeof(url),
             "http://music.163.com/api/search/get?s=%s%%20%s&type=1&limit=5", et, ea);
    char * body = NULL;
    size_t len = 0;
    if (!http_get(url, &body, &len, MEDIA_BODY_MAX)) {
        shelf_log("dlna: lyric search failed for '%s'", title);
        return NULL;
    }
    cJSON * root = cJSON_ParseWithLength(body, len);
    free(body);
    if (!root) return NULL;
    cJSON * result = cJSON_GetObjectItemCaseSensitive(root, "result");
    cJSON * songs = result ? cJSON_GetObjectItemCaseSensitive(result, "songs") : NULL;
    long best_id = 0;
    char best_name[300] = "";
    if (cJSON_IsArray(songs)) {
        cJSON * song = NULL;
        cJSON_ArrayForEach(song, songs) {
            cJSON * id = cJSON_GetObjectItemCaseSensitive(song, "id");
            cJSON * name = cJSON_GetObjectItemCaseSensitive(song, "name");
            if (!cJSON_IsNumber(id) || id->valuedouble <= 0) continue;
            if (!cJSON_IsString(name) || !name->valuestring) continue;
            if (!best_id || strcasecmp(name->valuestring, title) == 0) {
                best_id = (long) id->valuedouble;
                snprintf(best_name, sizeof(best_name), "%s", name->valuestring);
                if (strcasecmp(name->valuestring, title) == 0) break;
            }
        }
    }
    cJSON_Delete(root);
    if (best_id <= 0) {
        shelf_log("dlna: lyric not found (no NetEase match for '%s')", title);
        return NULL;
    }
    snprintf(url, sizeof(url),
             "http://music.163.com/api/song/lyric?id=%ld&lv=1&kv=1&tv=-1", best_id);
    if (!http_get(url, &body, &len, MEDIA_BODY_MAX)) {
        shelf_log("dlna: lyric fetch failed for id=%ld", best_id);
        return NULL;
    }
    root = cJSON_ParseWithLength(body, len);
    free(body);
    if (!root) return NULL;
    cJSON * lrc = cJSON_GetObjectItemCaseSensitive(root, "lrc");
    char * lyric = lrc ? json_string(lrc, "lyric") : NULL;
    cJSON_Delete(root);
    if (!lyric || !strchr(lyric, '[')) {
        free(lyric);
        shelf_log("dlna: lyric empty for '%s' (%s)", title, best_name);
        return NULL;
    }
    shelf_log("dlna: lyric found for '%s' (%s, id=%ld)", title, best_name, best_id);
    return lyric;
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

static void path_with_ext(const char * path, const char * ext, char * out, size_t cap)
{
    snprintf(out, cap, "%s", path ? path : "");
    char * slash = strrchr(out, '/');
    char * dot = strrchr(slash ? slash + 1 : out, '.');
    if (dot) *dot = '\0';
    size_t n = strlen(out);
    snprintf(out + n, cap > n ? cap - n : 0, ".%s", ext);
}

static bool write_text_file(const char * path, const char * text)
{
    FILE * f = fopen(path, "wb");
    if (!f) return false;
    size_t n = text ? strlen(text) : 0;
    bool ok = n == 0 || fwrite(text, 1, n, f) == n;
    if (fclose(f) != 0) ok = false;
    return ok;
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

static void tag_uslt(uint8_t ** tag, size_t * tlen, size_t * tcap, const char * lyric)
{
    if (!lyric || !lyric[0]) return;
    size_t n = strlen(lyric);
    if (n > MEDIA_LYRIC_MAX) n = MEDIA_LYRIC_MAX;
    uint8_t * body = (uint8_t *) malloc(n + 6);
    if (!body) return;
    body[0] = 3; /* UTF-8 */
    body[1] = 'e'; body[2] = 'n'; body[3] = 'g';
    body[4] = 0; /* empty descriptor */
    memcpy(body + 5, lyric, n);
    tag_frame(tag, tlen, tcap, "USLT", body, n + 5);
    free(body);
}

static bool write_id3_mp3(const char * path, const char * title, const char * artist,
                          const char * album, const uint8_t * cover, size_t cover_len,
                          const char * lyric)
{
    if (!path || strcasecmp(path + (strlen(path) > 4 ? strlen(path) - 4 : 0), ".mp3") != 0)
        return false;
    if (!(title && title[0]) && !(artist && artist[0]) && !(album && album[0]) &&
        !cover && !(lyric && lyric[0]))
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
    tag_uslt(&tag, &tlen, &tcap, lyric);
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

    char * lyric = NULL;
    if (t[0]) lyric = fetch_netease_lyric(t, a);
    if (lyric) {
        char lrc_path[600];
        path_with_ext(audio_path, "lrc", lrc_path, sizeof(lrc_path));
        if (write_text_file(lrc_path, lyric))
            shelf_log("dlna: lyric sidecar %s", lrc_path);
    }

    bool tagged = write_id3_mp3(audio_path, t[0] ? t : NULL, a[0] ? a : NULL,
                                al[0] ? al : NULL, cover, cover_len, lyric);
    shelf_log("dlna: media prepared cover=%d lyric=%d id3=%d title='%s' artist='%s'",
              cover_ok ? 1 : 0, lyric ? 1 : 0, tagged ? 1 : 0, t, a);
    free(lyric);
    free(cover);
    return cover_ok || tagged;
}
