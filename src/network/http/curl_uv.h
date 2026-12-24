#ifndef GETMEDIA_INTERNAL_CURL_UV_H
#define GETMEDIA_INTERNAL_CURL_UV_H

#include <curl/curl.h>
#include <stddef.h>
#include <stdint.h>
#include <uv.h>

/* Internal loop-affine transport. All calls and callbacks occur on the loop
 * thread. Callbacks must not call transport functions. Request handles expire
 * on completion, including cancellation. The caller owns the loop and must
 * keep driving it until the close callback. Redirects and environment proxies
 * are disabled. Socket destinations are checked after DNS resolution. */
typedef struct gm_http gm_http;

typedef struct gm_http_request gm_http_request;

typedef size_t (*gm_http_write_fn)(const void *data, size_t length, void *user);

typedef void (*gm_http_done_fn)(CURLcode result, long http_status, void *user);

/* ETag is borrowed and valid only during this callback. */
typedef void (*gm_http_probe_done_fn)(CURLcode result, long http_status,
                                      uint64_t total, const char *etag,
                                      void *user);

typedef void (*gm_http_closed_fn)(void *user);

/* Returns whether an IPv4/IPv6 destination is globally routable under the
 * conservative default policy. Other address families are denied. */
int gm_http_destination_allowed(const struct sockaddr *address);

/* allow_private is for trusted applications and test fixtures only. */
int gm_http_create(uv_loop_t *loop, int allow_private, gm_http **out);

int gm_http_get(gm_http *http, const char *url, long timeout_ms,
                gm_http_write_fn write, gm_http_done_fn done, void *user,
                gm_http_request **out);

int gm_http_post_youtube(gm_http *http, const char *url, const char *body,
                         const char *visitor, long timeout_ms,
                         gm_http_write_fn write, gm_http_done_fn done,
                         void *user, gm_http_request **out);

/* Fetch exactly [offset, offset+length). A successful response must have a
 * matching Content-Range, status 206 and exactly length bytes. */
int gm_http_get_range(gm_http *http, const char *url, long timeout_ms,
                      uint64_t offset, uint64_t length, gm_http_write_fn write,
                      gm_http_done_fn done, void *user, gm_http_request **out);

/* Additionally require the same strong ETag and a total equal to offset +
 * length; sends If-Range so changed resources cannot be appended silently. */
int gm_http_get_range_validated(gm_http *http, const char *url, long timeout_ms,
                                uint64_t offset, uint64_t length,
                                const char *strong_etag, gm_http_write_fn write,
                                gm_http_done_fn done, void *user,
                                gm_http_request **out);

int gm_http_strong_etag_valid(const char *etag);

/* Request the first byte and capture a strong ETag and complete size. */
int gm_http_probe(gm_http *http, const char *url, long timeout_ms,
                  gm_http_probe_done_fn done, void *user,
                  gm_http_request **out);

void gm_http_cancel(gm_http_request *request);

/* Resume a write callback which returned CURL_WRITEFUNC_PAUSE. */
int gm_http_resume(gm_http_request *request);

void gm_http_close(gm_http *http, gm_http_closed_fn closed, void *user);

#endif
