#define _GNU_SOURCE
#include "shelf_http.h"
#include "shelf.h"

#ifdef SHELF_HAVE_CURL
#include <curl/curl.h>
#endif

#include <arpa/inet.h>
#include <ctype.h>
#include <errno.h>
#include <fcntl.h>
#include <netdb.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <poll.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <time.h>
#include <unistd.h>

#define HTTP_DEFAULT_TIMEOUT_MS 15000
#define HTTP_DEFAULT_MAX_BODY (32u * 1024u * 1024u)
#define HTTP_DEFAULT_REDIRECTS 3
#define HTTP_MAX_HEADER_LINE 2048
#define HTTP_MAX_HEADERS 96

typedef struct {
    char host[256];
    char port[8];
    char path[2048];
    bool tls;
} http_url_t;

static int64_t http_now_ms(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (int64_t) ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}

static bool http_parse_url(const char * url, http_url_t * out)
{
    if (!url || !out) return false;
    memset(out, 0, sizeof(*out));
    const char * p = strstr(url, "://");
    if (!p) return false;
    if ((size_t) (p - url) == 5 && strncasecmp(url, "https", 5) == 0)
        out->tls = true;
    else if (!((size_t) (p - url) == 4 && strncasecmp(url, "http", 4) == 0))
        return false;
    p += 3;
    const char * slash = strchr(p, '/');
    const char * end = slash ? slash : p + strlen(p);
    const char * at = memchr(p, '@', (size_t) (end - p));
    if (at) p = at + 1;
    const char * colon = NULL;
    for (const char * q = p; q < end; q++) {
        if (*q == ':') { colon = q; break; }
    }
    size_t hlen = (size_t) ((colon ? colon : end) - p);
    if (hlen == 0 || hlen >= sizeof(out->host)) return false;
    memcpy(out->host, p, hlen);
    out->host[hlen] = '\0';
    if (colon) {
        size_t plen = (size_t) (end - colon - 1);
        if (plen == 0 || plen >= sizeof(out->port)) return false;
        memcpy(out->port, colon + 1, plen);
        out->port[plen] = '\0';
    } else {
        snprintf(out->port, sizeof(out->port), "%s", out->tls ? "443" : "80");
    }
    if (slash) {
        if (strlen(slash) >= sizeof(out->path)) return false;
        snprintf(out->path, sizeof(out->path), "%s", slash);
    } else {
        snprintf(out->path, sizeof(out->path), "/");
    }
    return true;
}

const char * shelf_http_error_string(int err)
{
    switch (err) {
    case SHELF_HTTP_OK: return "ok";
    case SHELF_HTTP_ERR_INVALID: return "invalid request";
    case SHELF_HTTP_ERR_TLS: return "HTTPS is not enabled yet";
    case SHELF_HTTP_ERR_DNS: return "DNS lookup failed";
    case SHELF_HTTP_ERR_CONNECT: return "connect failed";
    case SHELF_HTTP_ERR_TIMEOUT: return "timeout";
    case SHELF_HTTP_ERR_IO: return "I/O error";
    case SHELF_HTTP_ERR_TOO_LARGE: return "response too large";
    case SHELF_HTTP_ERR_CANCELLED: return "cancelled";
    case SHELF_HTTP_ERR_BAD_RESPONSE: return "bad HTTP response";
    case SHELF_HTTP_ERR_REDIRECT: return "too many redirects";
    default: return "unknown error";
    }
}

typedef struct {
    int fd;
    uint8_t buf[4096];
    size_t pos;
    size_t len;
    int timeout_ms;
    volatile bool * cancel;
} http_reader_t;

static int http_wait_fd(int fd, short events, int timeout_ms, volatile bool * cancel)
{
    int64_t deadline = http_now_ms() + (timeout_ms > 0 ? timeout_ms : HTTP_DEFAULT_TIMEOUT_MS);
    for (;;) {
        if (cancel && *cancel) return -2;
        int64_t left = deadline - http_now_ms();
        if (left <= 0) return -1;
        int slice = left > 150 ? 150 : (int) left;
        struct pollfd pfd = { .fd = fd, .events = events, .revents = 0 };
        int rc = poll(&pfd, 1, slice);
        if (rc < 0) {
            if (errno == EINTR) continue;
            return -3;
        }
        if (rc == 0) continue;
        if (pfd.revents & (POLLERR | POLLHUP | POLLNVAL)) {
            if (!(pfd.revents & events)) return -1;
        }
        return 0;
    }
}

static int http_connect(const http_url_t * u, int timeout_ms, volatile bool * cancel)
{
    struct addrinfo hints;
    memset(&hints, 0, sizeof(hints));
    hints.ai_family = AF_UNSPEC;
    hints.ai_socktype = SOCK_STREAM;
    struct addrinfo * res = NULL;
    if (getaddrinfo(u->host, u->port, &hints, &res) != 0 || !res)
        return -1;
    int fd = -1;
    for (struct addrinfo * ai = res; ai; ai = ai->ai_next) {
        int s = socket(ai->ai_family, ai->ai_socktype | SOCK_CLOEXEC, ai->ai_protocol);
        if (s < 0) continue;
        int flags = fcntl(s, F_GETFL, 0);
        if (flags >= 0) fcntl(s, F_SETFL, flags | O_NONBLOCK);
        int rc = connect(s, ai->ai_addr, ai->ai_addrlen);
        if (rc == 0) {
            fd = s;
            break;
        }
        if (errno == EINPROGRESS) {
            int wr = http_wait_fd(s, POLLOUT, timeout_ms, cancel);
            if (wr == 0) {
                int soerr = 0;
                socklen_t sl = sizeof(soerr);
                if (getsockopt(s, SOL_SOCKET, SO_ERROR, &soerr, &sl) == 0 && soerr == 0) {
                    fd = s;
                    break;
                }
            }
        }
        close(s);
    }
    freeaddrinfo(res);
    if (fd < 0) return -1;
    int flags = fcntl(fd, F_GETFL, 0);
    if (flags >= 0) fcntl(fd, F_SETFL, flags & ~O_NONBLOCK);
    int one = 1;
    setsockopt(fd, IPPROTO_TCP, TCP_NODELAY, &one, sizeof(one));
    return fd;
}

static int http_send_all(int fd, const void * data, size_t len, int timeout_ms,
                         volatile bool * cancel)
{
    const uint8_t * p = (const uint8_t *) data;
    while (len > 0) {
        int wr = http_wait_fd(fd, POLLOUT, timeout_ms, cancel);
        if (wr == -2) return SHELF_HTTP_ERR_CANCELLED;
        if (wr != 0) return SHELF_HTTP_ERR_TIMEOUT;
        ssize_t n = send(fd, p, len, MSG_NOSIGNAL);
        if (n < 0) {
            if (errno == EINTR) continue;
            if (errno == EAGAIN || errno == EWOULDBLOCK) continue;
            return SHELF_HTTP_ERR_IO;
        }
        if (n == 0) return SHELF_HTTP_ERR_IO;
        p += n;
        len -= (size_t) n;
    }
    return SHELF_HTTP_OK;
}

static int http_reader_fill(http_reader_t * r)
{
    if (r->pos < r->len) return SHELF_HTTP_OK;
    r->pos = 0;
    r->len = 0;
    for (;;) {
        int wr = http_wait_fd(r->fd, POLLIN, r->timeout_ms, r->cancel);
        if (wr == -2) return SHELF_HTTP_ERR_CANCELLED;
        if (wr != 0) return SHELF_HTTP_ERR_TIMEOUT;
        ssize_t n = recv(r->fd, r->buf, sizeof(r->buf), 0);
        if (n < 0) {
            if (errno == EINTR) continue;
            if (errno == EAGAIN || errno == EWOULDBLOCK) continue;
            return SHELF_HTTP_ERR_IO;
        }
        if (n == 0) return SHELF_HTTP_ERR_IO;
        r->len = (size_t) n;
        return SHELF_HTTP_OK;
    }
}

static int http_reader_read(http_reader_t * r, uint8_t * out, size_t len)
{
    while (len > 0) {
        if (r->pos >= r->len) {
            int rc = http_reader_fill(r);
            if (rc != SHELF_HTTP_OK) return rc;
        }
        size_t avail = r->len - r->pos;
        size_t take = avail < len ? avail : len;
        memcpy(out, r->buf + r->pos, take);
        r->pos += take;
        out += take;
        len -= take;
    }
    return SHELF_HTTP_OK;
}

static int http_reader_line(http_reader_t * r, char * line, size_t cap)
{
    size_t n = 0;
    for (;;) {
        uint8_t c;
        int rc = http_reader_read(r, &c, 1);
        if (rc != SHELF_HTTP_OK) return rc;
        if (c == '\n') {
            if (n > 0 && line[n - 1] == '\r') n--;
            line[n] = '\0';
            return SHELF_HTTP_OK;
        }
        if (n + 1 >= cap) return SHELF_HTTP_ERR_BAD_RESPONSE;
        line[n++] = (char) c;
    }
}

static size_t http_append_body(uint8_t ** body, size_t * len, size_t max_body,
                               const uint8_t * data, size_t n)
{
    if (n == 0) return SIZE_MAX;
    if (n > max_body || *len > max_body - n) return SIZE_MAX;
    uint8_t * grown = (uint8_t *) realloc(*body, *len + n + 1);
    if (!grown) return SIZE_MAX;
    memcpy(grown + *len, data, n);
    *len += n;
    grown[*len] = 0;
    *body = grown;
    return n;
}

static int http_consume_body(http_reader_t * rd, const shelf_http_request_t * req,
                             bool chunked, size_t content_length,
                             size_t max_body, uint8_t ** body, size_t * body_len,
                             size_t * received)
{
    size_t total = 0;
    int rc = SHELF_HTTP_OK;
    if (chunked) {
        for (;;) {
            char line[256];
            rc = http_reader_line(rd, line, sizeof(line));
            if (rc != SHELF_HTTP_OK) break;
            char * semi = strchr(line, ';');
            if (semi) *semi = '\0';
            char * end = NULL;
            unsigned long long sz = strtoull(line, &end, 16);
            if (end == line) { rc = SHELF_HTTP_ERR_BAD_RESPONSE; break; }
            if (sz == 0) {
                /* Trailer headers until the empty line. */
                for (int i = 0; i < 32; i++) {
                    rc = http_reader_line(rd, line, sizeof(line));
                    if (rc != SHELF_HTTP_OK) break;
                    if (line[0] == '\0') break;
                }
                break;
            }
            if (sz > max_body || total > max_body - (size_t) sz) {
                rc = SHELF_HTTP_ERR_TOO_LARGE;
                break;
            }
            size_t left = (size_t) sz;
            uint8_t chunk[4096];
            while (left > 0) {
                size_t take = left < sizeof(chunk) ? left : sizeof(chunk);
                rc = http_reader_read(rd, chunk, take);
                if (rc != SHELF_HTTP_OK) break;
                if (req->on_data) {
                    if (req->on_data(chunk, take, req->user) != take) {
                        rc = SHELF_HTTP_ERR_IO;
                        break;
                    }
                } else if (http_append_body(body, body_len, max_body, chunk, take) == SIZE_MAX) {
                    rc = SHELF_HTTP_ERR_TOO_LARGE;
                    break;
                }
                total += take;
                left -= take;
            }
            if (rc != SHELF_HTTP_OK) break;
            uint8_t crlf[2];
            rc = http_reader_read(rd, crlf, 2);
            if (rc != SHELF_HTTP_OK) break;
        }
    } else if (content_length != SIZE_MAX) {
        if (content_length > max_body) return SHELF_HTTP_ERR_TOO_LARGE;
        size_t left = content_length;
        uint8_t chunk[4096];
        while (left > 0) {
            size_t take = left < sizeof(chunk) ? left : sizeof(chunk);
            rc = http_reader_read(rd, chunk, take);
            if (rc != SHELF_HTTP_OK) break;
            if (req->on_data) {
                if (req->on_data(chunk, take, req->user) != take) {
                    rc = SHELF_HTTP_ERR_IO;
                    break;
                }
            } else if (http_append_body(body, body_len, max_body, chunk, take) == SIZE_MAX) {
                rc = SHELF_HTTP_ERR_TOO_LARGE;
                break;
            }
            total += take;
            left -= take;
        }
    } else {
        uint8_t chunk[4096];
        for (;;) {
            if (rd->pos >= rd->len) {
                rd->pos = 0;
                rd->len = 0;
                int wr = http_wait_fd(rd->fd, POLLIN, rd->timeout_ms, rd->cancel);
                if (wr == -2) { rc = SHELF_HTTP_ERR_CANCELLED; break; }
                if (wr != 0) { rc = SHELF_HTTP_ERR_TIMEOUT; break; }
                ssize_t n = recv(rd->fd, rd->buf, sizeof(rd->buf), 0);
                if (n < 0) {
                    if (errno == EINTR || errno == EAGAIN || errno == EWOULDBLOCK) continue;
                    rc = SHELF_HTTP_ERR_IO;
                    break;
                }
                if (n == 0) break; /* connection-close body */
                rd->len = (size_t) n;
            }
            size_t avail = rd->len - rd->pos;
            if (avail == 0) break;
            size_t take = avail < sizeof(chunk) ? avail : sizeof(chunk);
            memcpy(chunk, rd->buf + rd->pos, take);
            rd->pos += take;
            if (req->on_data) {
                if (req->on_data(chunk, take, req->user) != take) {
                    rc = SHELF_HTTP_ERR_IO;
                    break;
                }
            } else if (http_append_body(body, body_len, max_body, chunk, take) == SIZE_MAX) {
                rc = SHELF_HTTP_ERR_TOO_LARGE;
                break;
            }
            total += take;
        }
    }
    if (rc == SHELF_HTTP_OK) *received = total;
    return rc;
}

static bool http_header_value(const char * headers, const char * name,
                              char * out, size_t cap)
{
    size_t nlen = strlen(name);
    const char * p = headers;
    while (p && *p) {
        const char * eol = strstr(p, "\r\n");
        size_t len = eol ? (size_t) (eol - p) : strlen(p);
        if (len > nlen && strncasecmp(p, name, nlen) == 0 && p[nlen] == ':') {
            const char * v = p + nlen + 1;
            while (v < p + len && (*v == ' ' || *v == '\t')) v++;
            size_t vl = (size_t) (p + len - v);
            if (vl >= cap) vl = cap - 1;
            memcpy(out, v, vl);
            out[vl] = '\0';
            return true;
        }
        if (!eol) break;
        p = eol + 2;
    }
    return false;
}

static int http_request_once(const char * method, const http_url_t * u,
                             const shelf_http_request_t * req,
                             shelf_http_response_t * resp,
                             size_t max_body)
{
    int timeout_ms = req->timeout_ms > 0 ? req->timeout_ms : HTTP_DEFAULT_TIMEOUT_MS;
    int fd = http_connect(u, timeout_ms, req->cancel);
    if (fd < 0) return req->cancel && *req->cancel ? SHELF_HTTP_ERR_CANCELLED
                                                   : SHELF_HTTP_ERR_CONNECT;
    size_t cap = 1024 + strlen(u->path) + (req->body_len ? req->body_len + 128 : 0);
    if (req->headers) {
        for (int i = 0; req->headers[i]; i++) cap += strlen(req->headers[i]) + 4;
    }
    char * head = (char *) malloc(cap);
    if (!head) { close(fd); return SHELF_HTTP_ERR_IO; }
    int n = snprintf(head, cap, "%s %s HTTP/1.1\r\nHost: %s", method, u->path, u->host);
    bool default_port = strcmp(u->port, "80") == 0;
    if (!default_port) n += snprintf(head + n, cap - (size_t) n, ":%s", u->port);
    n += snprintf(head + n, cap - (size_t) n,
                  "\r\nUser-Agent: Shelf/1.0\r\nAccept: */*\r\nConnection: close\r\n");
    if (req->headers) {
        for (int i = 0; req->headers[i]; i++)
            n += snprintf(head + n, cap - (size_t) n, "%s\r\n", req->headers[i]);
    }
    if (req->body_len > 0) {
        if (req->content_type)
            n += snprintf(head + n, cap - (size_t) n, "Content-Type: %s\r\n", req->content_type);
        n += snprintf(head + n, cap - (size_t) n, "Content-Length: %zu\r\n", req->body_len);
    }
    n += snprintf(head + n, cap - (size_t) n, "\r\n");
    int rc = http_send_all(fd, head, (size_t) n, timeout_ms, req->cancel);
    free(head);
    if (rc == SHELF_HTTP_OK && req->body_len > 0)
        rc = http_send_all(fd, req->body, req->body_len, timeout_ms, req->cancel);
    if (rc != SHELF_HTTP_OK) { close(fd); return rc; }

    http_reader_t rd;
    memset(&rd, 0, sizeof(rd));
    rd.fd = fd;
    rd.timeout_ms = timeout_ms;
    rd.cancel = req->cancel;

    char line[HTTP_MAX_HEADER_LINE];
    rc = http_reader_line(&rd, line, sizeof(line));
    if (rc != SHELF_HTTP_OK) { close(fd); return SHELF_HTTP_ERR_BAD_RESPONSE; }
    int status = 0;
    if (sscanf(line, "HTTP/%*s %d", &status) != 1 || status < 100) {
        close(fd);
        return SHELF_HTTP_ERR_BAD_RESPONSE;
    }
    resp->status = status;
    char headers[8192];
    headers[0] = '\0';
    size_t hused = 0;
    for (int i = 0; i < HTTP_MAX_HEADERS; i++) {
        rc = http_reader_line(&rd, line, sizeof(line));
        if (rc != SHELF_HTTP_OK) { close(fd); return SHELF_HTTP_ERR_BAD_RESPONSE; }
        if (line[0] == '\0') break;
        size_t ll = strlen(line);
        if (hused + ll + 2 < sizeof(headers)) {
            memcpy(headers + hused, line, ll);
            hused += ll;
            headers[hused++] = '\r';
            headers[hused++] = '\n';
            headers[hused] = '\0';
        }
    }
    char val[512];
    if (http_header_value(headers, "Content-Type", val, sizeof(val)))
        snprintf(resp->content_type, sizeof(resp->content_type), "%s", val);
    else
        resp->content_type[0] = '\0';
    size_t content_length = SIZE_MAX;
    if (http_header_value(headers, "Content-Length", val, sizeof(val)))
        content_length = (size_t) strtoull(val, NULL, 10);
    resp->content_length = content_length;
    bool chunked = false;
    if (http_header_value(headers, "Transfer-Encoding", val, sizeof(val)) &&
        strcasestr(val, "chunked"))
        chunked = true;

    if (status >= 300 && status < 400 && status != 304) {
        if (http_header_value(headers, "Location", val, sizeof(val)) && val[0]) {
            close(fd);
            resp->body = NULL;
            resp->body_len = 0;
            /* Store Location in content_type temporarily? No: caller handles
             * redirects by re-parsing; resp->body is unused for redirects. */
            snprintf(resp->content_type, sizeof(resp->content_type), "%s", val);
            return 1000 + status;
        }
    }
    size_t received = 0;
    rc = http_consume_body(&rd, req, chunked, content_length, max_body,
                           &resp->body, &resp->body_len, &received);
    close(fd);
    return rc;
}

bool shelf_http_request(const shelf_http_request_t * req,
                        shelf_http_response_t * resp)
{
    if (!req || !req->url || !req->url[0] || !resp) return false;
    memset(resp, 0, sizeof(*resp));
    resp->content_length = SIZE_MAX;
    size_t max_body = req->max_body ? req->max_body : HTTP_DEFAULT_MAX_BODY;
    const char * method = req->method && req->method[0] ? req->method : "GET";
    int redirects = req->max_redirects > 0 ? req->max_redirects : HTTP_DEFAULT_REDIRECTS;
    char current[2048];
    if (strlen(req->url) >= sizeof(current)) return false;
    snprintf(current, sizeof(current), "%s", req->url);
    for (int hop = 0; hop <= redirects; hop++) {
        http_url_t u;
        if (!http_parse_url(current, &u)) {
            shelf_log("http: invalid URL %s", current);
            return false;
        }
        if (u.tls) {
            shelf_log("http: HTTPS not enabled yet for %s", u.host);
            return false;
        }
        shelf_http_request_t r = *req;
        int rc = http_request_once(method, &u, &r, resp, max_body);
        if (rc >= 1000 && rc < 1400) {
            char next[2048];
            snprintf(next, sizeof(next), "%s", resp->content_type);
            resp->content_type[0] = '\0';
            free(resp->body);
            resp->body = NULL;
            resp->body_len = 0;
            if (hop == redirects || !next[0]) return false;
            if (strncasecmp(next, "http://", 7) != 0) {
                if (next[0] == '/') {
                    char base[1024];
                    snprintf(base, sizeof(base), "http://%s%s%s", u.host,
                             u.port[0] && strcmp(u.port, "80") != 0 ? ":" : "",
                             strcmp(u.port, "80") != 0 ? u.port : "");
                    if (snprintf(current, sizeof(current), "%s%s", base, next) >=
                        (int) sizeof(current)) return false;
                } else {
                    return false;
                }
            } else {
                snprintf(current, sizeof(current), "%s", next);
            }
            continue;
        }
        if (rc != SHELF_HTTP_OK) {
            shelf_log("http: %s %s failed: %s", method, current,
                      rc == SHELF_HTTP_ERR_TIMEOUT ? "timeout" : "error");
            return false;
        }
        return true;
    }
    return false;
}

void shelf_http_response_free(shelf_http_response_t * resp)
{
    if (!resp) return;
    free(resp->body);
    memset(resp, 0, sizeof(*resp));
    resp->content_length = SIZE_MAX;
}

typedef struct {
    FILE * f;
    shelf_http_progress_cb_t progress;
    void * user;
    size_t received;
    bool io_error;
} download_sink_t;

#ifndef SHELF_HAVE_CURL
static size_t download_write(const uint8_t * data, size_t len, void * user)
{
    download_sink_t * s = (download_sink_t *) user;
    if (fwrite(data, 1, len, s->f) != len) {
        s->io_error = true;
        return 0;
    }
    s->received += len;
    return len;
}
#endif

#ifdef SHELF_HAVE_CURL
static pthread_once_t g_curl_once = PTHREAD_ONCE_INIT;

static void curl_do_init(void)
{
    curl_global_init(CURL_GLOBAL_DEFAULT);
}

static void curl_ensure_init(void)
{
    pthread_once(&g_curl_once, curl_do_init);
}

static void curl_apply_tls_opts(CURL * c, const char * url)
{
    if (!url || strncasecmp(url, "https://", 8) != 0) return;
    char ca[512];
    shelf_path(ca, sizeof(ca), "/assets/cacert.pem");
    if (access(ca, R_OK) == 0) {
        curl_easy_setopt(c, CURLOPT_CAINFO, ca);
    } else if (access("/etc/ssl/certs/ca-certificates.crt", R_OK) == 0) {
        curl_easy_setopt(c, CURLOPT_CAINFO, "/etc/ssl/certs/ca-certificates.crt");
    } else {
        curl_easy_setopt(c, CURLOPT_SSL_VERIFYPEER, 0L);
        curl_easy_setopt(c, CURLOPT_SSL_VERIFYHOST, 0L);
    }
}

typedef struct {
    FILE * f;
    size_t max_bytes;
    size_t received;
    size_t last_flush;
    size_t ready_threshold;
    bool ready_fired;
    bool speed_paced;
    bool io_error;
    bool too_large;
    uint8_t magic[16];
    size_t magic_len;
    char content_type[64];
    uint64_t content_length;
    CURL * curl;
    shelf_http_stream_ready_cb_t on_ready;
    shelf_http_progress_cb_t progress;
    void * user;
    volatile bool * cancel;
} curl_stream_ctx_t;

static void curl_stream_fire_ready(curl_stream_ctx_t * s)
{
    if (s->ready_fired || !s->on_ready) return;
    s->ready_fired = true;
    fflush(s->f);
    char * ct = NULL;
    if (s->curl && curl_easy_getinfo(s->curl, CURLINFO_CONTENT_TYPE, &ct) == CURLE_OK && ct) {
        snprintf(s->content_type, sizeof(s->content_type), "%s", ct);
    }
    curl_off_t cl = -1;
    if (s->curl && curl_easy_getinfo(s->curl, CURLINFO_CONTENT_LENGTH_DOWNLOAD_T, &cl) == CURLE_OK && cl > 0) {
        s->content_length = (uint64_t) cl;
    }
    s->on_ready(s->content_type, s->content_length, s->magic, s->magic_len, s->user);
}

static size_t curl_stream_write_cb(char * ptr, size_t size, size_t nmemb, void * ud)
{
    curl_stream_ctx_t * s = (curl_stream_ctx_t *) ud;
    if (s->cancel && *s->cancel) return 0;
    size_t n = size * nmemb;
    if (n == 0) return 0;
    if (s->max_bytes > 0 && s->received + n > s->max_bytes) {
        s->too_large = true;
        return 0;
    }
    if (s->magic_len < sizeof(s->magic)) {
        size_t take = sizeof(s->magic) - s->magic_len;
        if (take > n) take = n;
        memcpy(s->magic + s->magic_len, ptr, take);
        s->magic_len += take;
    }
    if (fwrite(ptr, 1, n, s->f) != n) {
        s->io_error = true;
        return 0;
    }
    s->received += n;
    /* Batch flushes to 128 KB once playback has started so SD card writes stay
     * sequential instead of hammering mmcqd/1 on every 16 KB TCP packet. */
    if (!s->ready_fired && s->on_ready && s->received >= s->ready_threshold) {
        s->last_flush = s->received;
        curl_stream_fire_ready(s);
    } else if (s->ready_fired && s->on_ready) {
        if (s->received - s->last_flush >= 131072u) {
            fflush(s->f);
            s->last_flush = s->received;
        }
        /* After a 512 KB burst (instant <0.3s start + cushion), pace background
         * download to ~850 KB/s (>2x 24bit/96kHz FLAC bitrate) so Wi-Fi SDIO &
         * SD card kernel sys CPU drops from ~70% to ~12%, keeping UI animations smooth. */
        if (!s->speed_paced && s->received >= 512u * 1024u && s->curl) {
            s->speed_paced = true;
            curl_easy_setopt(s->curl, CURLOPT_MAX_RECV_SPEED_LARGE, (curl_off_t) (850u * 1024u));
        }
    }
    return n;
}

static int curl_stream_xfer_cb(void * ud, curl_off_t dltotal, curl_off_t dlnow,
                               curl_off_t ultotal, curl_off_t ulnow)
{
    (void) ultotal; (void) ulnow;
    curl_stream_ctx_t * s = (curl_stream_ctx_t *) ud;
    if (s->cancel && *s->cancel) return 1;
    if (dltotal > 0 && s->content_length == 0) s->content_length = (uint64_t) dltotal;
    if (s->progress) s->progress((size_t) dlnow, dltotal > 0 ? (size_t) dltotal : 0, s->user);
    return 0;
}

bool shelf_http_stream_to_file(const char * url, const char * dest_path,
                               size_t max_bytes,
                               size_t ready_threshold,
                               shelf_http_stream_ready_cb_t on_ready,
                               void * user,
                               volatile bool * cancel)
{
    if (!url || !url[0] || !dest_path || !dest_path[0]) return false;
    curl_ensure_init();
    FILE * f = fopen(dest_path, "wb");
    if (!f) {
        shelf_log("http: cannot create %s: %s", dest_path, strerror(errno));
        return false;
    }
    setvbuf(f, NULL, _IOFBF, 65536);
    CURL * curl = curl_easy_init();
    if (!curl) {
        fclose(f);
        unlink(dest_path);
        return false;
    }
    curl_stream_ctx_t s;
    memset(&s, 0, sizeof(s));
    s.f = f;
    s.max_bytes = max_bytes ? max_bytes : (512u * 1024u * 1024u);
    s.ready_threshold = ready_threshold ? ready_threshold : (128u * 1024u);
    s.curl = curl;
    s.on_ready = on_ready;
    s.user = user;
    s.cancel = cancel;

    curl_easy_setopt(curl, CURLOPT_URL, url);
    curl_easy_setopt(curl, CURLOPT_USERAGENT, "HiBy-R1-Shelf/1.0");
    curl_easy_setopt(curl, CURLOPT_FOLLOWLOCATION, 1L);
    curl_easy_setopt(curl, CURLOPT_MAXREDIRS, 8L);
    curl_easy_setopt(curl, CURLOPT_CONNECTTIMEOUT, 12L);
    curl_easy_setopt(curl, CURLOPT_LOW_SPEED_LIMIT, 1024L);
    curl_easy_setopt(curl, CURLOPT_LOW_SPEED_TIME, 20L);
    curl_easy_setopt(curl, CURLOPT_BUFFERSIZE, 32768L);
    curl_easy_setopt(curl, CURLOPT_NOSIGNAL, 1L);
    curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, curl_stream_write_cb);
    curl_easy_setopt(curl, CURLOPT_WRITEDATA, &s);
    curl_easy_setopt(curl, CURLOPT_NOPROGRESS, 0L);
    curl_easy_setopt(curl, CURLOPT_XFERINFOFUNCTION, curl_stream_xfer_cb);
    curl_easy_setopt(curl, CURLOPT_XFERINFODATA, &s);
    curl_apply_tls_opts(curl, url);

    CURLcode rc = curl_easy_perform(curl);
    long status = 0;
    curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &status);
    bool write_ok = !s.io_error && !s.too_large && fflush(f) == 0;
    bool cancelled = (cancel && *cancel);

    if (rc == CURLE_OK && write_ok && s.received > 0 && (status == 200 || status == 206)) {
        /* For small files (< ready_threshold), fire ready callback now before closing. */
        if (!s.ready_fired && s.on_ready) curl_stream_fire_ready(&s);
        fclose(f);
        curl_easy_cleanup(curl);
        shelf_log("http: streamed %zu bytes (status=%ld, ct=%s)",
                  s.received, status, s.content_type[0] ? s.content_type : "?");
        return true;
    }

    fclose(f);
    curl_easy_cleanup(curl);
    if (!cancelled) {
        shelf_log("http: stream failed rc=%d (%s) status=%ld bytes=%zu url=%.120s",
                  (int) rc, curl_easy_strerror(rc), status, s.received, url);
    }
    if (!s.ready_fired) unlink(dest_path);
    return false;
}

typedef struct {
    char * data;
    size_t len;
    size_t cap;
    size_t max_bytes;
    bool overflow;
} curl_mem_buf_t;

static size_t curl_mem_write_cb(char * ptr, size_t size, size_t nmemb, void * ud)
{
    curl_mem_buf_t * b = (curl_mem_buf_t *) ud;
    size_t n = size * nmemb;
    if (n == 0) return 0;
    if (b->len + n > b->max_bytes) {
        b->overflow = true;
        return 0;
    }
    if (b->len + n + 1 > b->cap) {
        size_t ncap = b->cap ? b->cap * 2 : 8192;
        while (ncap < b->len + n + 1) ncap *= 2;
        if (ncap > b->max_bytes + 1) ncap = b->max_bytes + 1;
        char * grown = (char *) realloc(b->data, ncap);
        if (!grown) { b->overflow = true; return 0; }
        b->data = grown;
        b->cap = ncap;
    }
    memcpy(b->data + b->len, ptr, n);
    b->len += n;
    b->data[b->len] = '\0';
    return n;
}

typedef struct {
    char * out;
    size_t cap;
} curl_cookie_ctx_t;

static size_t curl_cookie_hdr_cb(char * buf, size_t size, size_t nitems, void * ud)
{
    size_t n = size * nitems;
    curl_cookie_ctx_t * cc = (curl_cookie_ctx_t *) ud;
    if (!cc || !cc->out || cc->cap < 4) return n;
    if (n > 11 && strncasecmp(buf, "Set-Cookie:", 11) == 0) {
        const char * p = buf + 11;
        const char * end = buf + n;
        while (p < end && (*p == ' ' || *p == '\t')) p++;
        const char * semi = p;
        while (semi < end && *semi != ';' && *semi != '\r' && *semi != '\n') semi++;
        size_t kvlen = (size_t) (semi - p);
        if (kvlen > 0) {
            size_t cur = strlen(cc->out);
            size_t sep = cur > 0 ? 2u : 0u;
            if (cur + sep + kvlen < cc->cap) {
                if (sep) {
                    cc->out[cur++] = ';';
                    cc->out[cur++] = ' ';
                }
                memcpy(cc->out + cur, p, kvlen);
                cc->out[cur + kvlen] = '\0';
            }
        }
    }
    return n;
}

bool shelf_http_call(const char * method,
                     const char * url,
                     const char * const * headers,
                     const void * body,
                     size_t body_len,
                     int timeout_ms,
                     size_t max_resp_bytes,
                     int * out_status,
                     char ** out_body,
                     size_t * out_body_len,
                     char * out_cookies,
                     size_t out_cookies_cap)
{
    if (out_status) *out_status = 0;
    if (out_body) *out_body = NULL;
    if (out_body_len) *out_body_len = 0;
    if (out_cookies && out_cookies_cap) out_cookies[0] = '\0';
    if (!url || !url[0]) return false;

    curl_ensure_init();
    CURL * curl = curl_easy_init();
    if (!curl) return false;

    curl_mem_buf_t mb;
    memset(&mb, 0, sizeof(mb));
    mb.max_bytes = max_resp_bytes ? max_resp_bytes : (2u * 1024u * 1024u);

    curl_cookie_ctx_t cc = { .out = out_cookies, .cap = out_cookies_cap };
    struct curl_slist * hdrs = NULL;
    if (headers) {
        for (size_t i = 0; headers[i]; i++)
            hdrs = curl_slist_append(hdrs, headers[i]);
    }

    curl_easy_setopt(curl, CURLOPT_URL, url);
    curl_easy_setopt(curl, CURLOPT_USERAGENT,
        "Mozilla/5.0 (Windows NT 10.0; Win64; x64) AppleWebKit/537.36 "
        "(KHTML, like Gecko) Chrome/124.0.0.0 Safari/537.36");
    curl_easy_setopt(curl, CURLOPT_FOLLOWLOCATION, 1L);
    curl_easy_setopt(curl, CURLOPT_MAXREDIRS, 6L);
    curl_easy_setopt(curl, CURLOPT_ACCEPT_ENCODING, "");
    curl_easy_setopt(curl, CURLOPT_NOSIGNAL, 1L);
    long to_sec = timeout_ms > 0 ? (long) ((timeout_ms + 999) / 1000) : 15L;
    curl_easy_setopt(curl, CURLOPT_CONNECTTIMEOUT, to_sec < 10 ? to_sec : 10L);
    curl_easy_setopt(curl, CURLOPT_TIMEOUT, to_sec);
    curl_easy_setopt(curl, CURLOPT_BUFFERSIZE, 32768L);
    curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, curl_mem_write_cb);
    curl_easy_setopt(curl, CURLOPT_WRITEDATA, &mb);
    if (out_cookies && out_cookies_cap > 0) {
        curl_easy_setopt(curl, CURLOPT_HEADERFUNCTION, curl_cookie_hdr_cb);
        curl_easy_setopt(curl, CURLOPT_HEADERDATA, &cc);
    }
    if (hdrs) curl_easy_setopt(curl, CURLOPT_HTTPHEADER, hdrs);

    if (method && strcasecmp(method, "POST") == 0) {
        curl_easy_setopt(curl, CURLOPT_POST, 1L);
        curl_easy_setopt(curl, CURLOPT_POSTFIELDS, body ? (const char *) body : "");
        curl_easy_setopt(curl, CURLOPT_POSTFIELDSIZE, (long) body_len);
    } else if (method && strcasecmp(method, "GET") != 0) {
        curl_easy_setopt(curl, CURLOPT_CUSTOMREQUEST, method);
        if (body && body_len > 0) {
            curl_easy_setopt(curl, CURLOPT_POSTFIELDS, (const char *) body);
            curl_easy_setopt(curl, CURLOPT_POSTFIELDSIZE, (long) body_len);
        }
    }
    curl_apply_tls_opts(curl, url);

    CURLcode rc = curl_easy_perform(curl);
    long status = 0;
    curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &status);
    if (hdrs) curl_slist_free_all(hdrs);
    curl_easy_cleanup(curl);

    if (rc != CURLE_OK || mb.overflow) {
        free(mb.data);
        shelf_log("http_call: failed rc=%d (%s) url=%.100s",
                  (int) rc, curl_easy_strerror(rc), url);
        return false;
    }
    if (!mb.data) {
        mb.data = (char *) calloc(1, 1);
    }
    if (out_status) *out_status = (int) status;
    if (out_body) *out_body = mb.data;
    else free(mb.data);
    if (out_body_len) *out_body_len = mb.len;
    return true;
}
#endif

bool shelf_http_download(const char * url, const char * dest_path,
                         size_t max_bytes, char * content_type,
                         size_t content_type_size,
                         shelf_http_progress_cb_t progress, void * user,
                         volatile bool * cancel)
{
    if (content_type && content_type_size) content_type[0] = '\0';
    if (!url || !dest_path || !dest_path[0]) return false;
#ifdef SHELF_HAVE_CURL
    curl_ensure_init();
    FILE * f = fopen(dest_path, "wb");
    if (!f) {
        shelf_log("http: cannot create %s: %s", dest_path, strerror(errno));
        return false;
    }
    setvbuf(f, NULL, _IOFBF, 65536);
    CURL * curl = curl_easy_init();
    if (!curl) { fclose(f); unlink(dest_path); return false; }
    curl_stream_ctx_t s;
    memset(&s, 0, sizeof(s));
    s.f = f;
    s.max_bytes = max_bytes ? max_bytes : (512u * 1024u * 1024u);
    s.curl = curl;
    s.progress = progress;
    s.user = user;
    s.cancel = cancel;

    curl_easy_setopt(curl, CURLOPT_URL, url);
    curl_easy_setopt(curl, CURLOPT_USERAGENT, "HiBy-R1-Shelf/1.0");
    curl_easy_setopt(curl, CURLOPT_FOLLOWLOCATION, 1L);
    curl_easy_setopt(curl, CURLOPT_MAXREDIRS, 8L);
    curl_easy_setopt(curl, CURLOPT_CONNECTTIMEOUT, 10L);
    curl_easy_setopt(curl, CURLOPT_LOW_SPEED_LIMIT, 1024L);
    curl_easy_setopt(curl, CURLOPT_LOW_SPEED_TIME, 20L);
    curl_easy_setopt(curl, CURLOPT_BUFFERSIZE, 32768L);
    curl_easy_setopt(curl, CURLOPT_NOSIGNAL, 1L);
    curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, curl_stream_write_cb);
    curl_easy_setopt(curl, CURLOPT_WRITEDATA, &s);
    curl_easy_setopt(curl, CURLOPT_NOPROGRESS, 0L);
    curl_easy_setopt(curl, CURLOPT_XFERINFOFUNCTION, curl_stream_xfer_cb);
    curl_easy_setopt(curl, CURLOPT_XFERINFODATA, &s);
    curl_apply_tls_opts(curl, url);

    CURLcode rc = curl_easy_perform(curl);
    long status = 0;
    curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &status);
    char * ct = NULL;
    if (rc == CURLE_OK && curl_easy_getinfo(curl, CURLINFO_CONTENT_TYPE, &ct) == CURLE_OK && ct &&
        content_type && content_type_size) {
        snprintf(content_type, content_type_size, "%s", ct);
    }
    bool write_ok = !s.io_error && !s.too_large && fflush(f) == 0;
    if (fclose(f) != 0) write_ok = false;
    curl_easy_cleanup(curl);
    if (rc != CURLE_OK || !write_ok || s.received == 0 || (status != 200 && status != 206)) {
        shelf_log("http: curl download failed rc=%d (%s) status=%ld bytes=%zu",
                  (int) rc, curl_easy_strerror(rc), status, s.received);
        unlink(dest_path);
        return false;
    }
    if (progress) progress(s.received, s.received, user);
    shelf_log("http: downloaded %zu bytes from %.120s", s.received, url);
    return true;
#else
    FILE * f = fopen(dest_path, "wb");
    if (!f) {
        shelf_log("http: cannot create %s: %s", dest_path, strerror(errno));
        return false;
    }
    setvbuf(f, NULL, _IOFBF, 65536);
    download_sink_t sink;
    memset(&sink, 0, sizeof(sink));
    sink.f = f;
    sink.progress = progress;
    sink.user = user;
    shelf_http_request_t req;
    memset(&req, 0, sizeof(req));
    req.method = "GET";
    req.url = url;
    req.on_data = download_write;
    req.user = &sink;
    req.max_body = max_bytes ? max_bytes : (512u * 1024u * 1024u);
    req.timeout_ms = 30000;
    req.cancel = cancel;
    shelf_http_response_t resp;
    bool ok = shelf_http_request(&req, &resp);
    bool write_ok = !sink.io_error && fflush(f) == 0;
    if (fclose(f) != 0) write_ok = false;
    if (!ok || !write_ok || sink.received == 0 ||
        (resp.status != 200 && resp.status != 206)) {
        shelf_log("http: download failed (%s, status=%d, bytes=%zu)",
                  ok ? "write/status" : "request", resp.status, sink.received);
        unlink(dest_path);
        shelf_http_response_free(&resp);
        return false;
    }
    if (content_type && content_type_size)
        snprintf(content_type, content_type_size, "%s", resp.content_type);
    if (progress) progress(sink.received, sink.received, user);
    shelf_log("http: downloaded %zu bytes from %s", sink.received, url);
    shelf_http_response_free(&resp);
    return true;
#endif
}

#ifndef SHELF_HAVE_CURL
bool shelf_http_stream_to_file(const char * url, const char * dest_path,
                               size_t max_bytes, size_t ready_threshold,
                               shelf_http_stream_ready_cb_t on_ready,
                               void * user, volatile bool * cancel)
{
    (void) ready_threshold;
    char ct[64] = "";
    if (!shelf_http_download(url, dest_path, max_bytes, ct, sizeof(ct), NULL, NULL, cancel))
        return false;
    uint8_t magic[16];
    size_t mlen = 0;
    uint64_t total = 0;
    FILE * f = fopen(dest_path, "rb");
    if (f) {
        mlen = fread(magic, 1, sizeof(magic), f);
        fseek(f, 0, SEEK_END);
        long sz = ftell(f);
        if (sz > 0) total = (uint64_t) sz;
        fclose(f);
    }
    if (on_ready) on_ready(ct, total, magic, mlen, user);
    return true;
}
#endif
