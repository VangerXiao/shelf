#ifndef SHELF_HTTP_H
#define SHELF_HTTP_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* Small reusable HTTP/1.1 client for Shelf.
 *
 * Plain HTTP is implemented here without external dependencies. TLS is
 * intentionally behind a future mbedTLS backend; https:// requests currently
 * return SHELF_HTTP_ERR_TLS. Keep this API stable so DLNA, firmware downloads,
 * LLM APIs, weather and music services can share the same client. */

typedef enum {
    SHELF_HTTP_OK = 0,
    SHELF_HTTP_ERR_INVALID,
    SHELF_HTTP_ERR_TLS,
    SHELF_HTTP_ERR_DNS,
    SHELF_HTTP_ERR_CONNECT,
    SHELF_HTTP_ERR_TIMEOUT,
    SHELF_HTTP_ERR_IO,
    SHELF_HTTP_ERR_TOO_LARGE,
    SHELF_HTTP_ERR_CANCELLED,
    SHELF_HTTP_ERR_BAD_RESPONSE,
    SHELF_HTTP_ERR_REDIRECT,
} shelf_http_err_t;

typedef size_t (*shelf_http_data_cb_t)(const uint8_t * data, size_t len,
                                       void * user);
typedef void (*shelf_http_progress_cb_t)(size_t received, size_t total,
                                         void * user);

typedef struct {
    const char * method;          /* "GET" if NULL */
    const char * url;             /* http://... */
    const char * content_type;    /* optional */
    const void * body;
    size_t body_len;
    const char * const * headers; /* "Name: value", NULL-terminated */
    int timeout_ms;
    int max_redirects;
    size_t max_body;              /* 0 = default 32 MiB */
    shelf_http_data_cb_t on_data; /* streaming sink; when NULL body stays in resp */
    void * user;
    volatile bool * cancel;
} shelf_http_request_t;

typedef struct {
    int status;
    char content_type[64];
    uint8_t * body;               /* caller frees; NULL when on_data was used */
    size_t body_len;
    size_t content_length;        /* SIZE_MAX when unknown */
} shelf_http_response_t;

bool shelf_http_request(const shelf_http_request_t * req,
                        shelf_http_response_t * resp);
void shelf_http_response_free(shelf_http_response_t * resp);
const char * shelf_http_error_string(int err);

/* Download an HTTP/HTTPS URL to a local file. The caller is responsible for
 * using a temporary path and renaming atomically after success. Returns false
 * and removes dest on error. content_type may be NULL. */
bool shelf_http_download(const char * url, const char * dest_path,
                         size_t max_bytes, char * content_type,
                         size_t content_type_size,
                         shelf_http_progress_cb_t progress, void * user,
                         volatile bool * cancel);

/* Progressive HTTP/HTTPS stream download to dest_path.
 * Invokes on_ready once ready_threshold bytes (or full EOF if smaller) have
 * been flushed to dest_path, passing detected Content-Type, Content-Length
 * (0 if unknown), and the first up to 16 header bytes for magic sniffing.
 * Continues downloading the remainder in the same call until EOF or cancel. */
typedef void (*shelf_http_stream_ready_cb_t)(const char * content_type,
                                             uint64_t content_length,
                                             const uint8_t * magic,
                                             size_t magic_len,
                                             void * user);

bool shelf_http_stream_to_file(const char * url, const char * dest_path,
                               size_t max_bytes,
                               size_t ready_threshold,
                               shelf_http_stream_ready_cb_t on_ready,
                               void * user,
                               volatile bool * cancel);

/* General-purpose HTTP/HTTPS request (GET/POST/PUT/DELETE) using libcurl +
 * mbedTLS. headers is a NULL-terminated array of "Name: value" strings.
 * Caller frees *out_body. If out_cookies != NULL, concatenated "name=val; "
 * from Set-Cookie response headers is written there. */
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
                     size_t out_cookies_cap);

#endif
