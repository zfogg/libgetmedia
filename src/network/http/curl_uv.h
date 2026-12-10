#ifndef GETMEDIA_INTERNAL_CURL_UV_H
#define GETMEDIA_INTERNAL_CURL_UV_H

#include <curl/curl.h>
#include <stddef.h>
#include <uv.h>

/* Internal loop-affine transport. All calls and callbacks occur on the loop
 * thread. Callbacks must not call transport functions. Request handles expire
 * on completion, including cancellation. The caller owns the loop and must
 * keep driving it until the close callback. Redirects are disabled. This layer
 * does not enforce a network policy; callers must not expose it to untrusted
 * URLs without validating destinations and DNS results. */
typedef struct gm_http gm_http;
typedef struct gm_http_request gm_http_request;
typedef size_t (*gm_http_write_fn)(const void *data, size_t length, void *user);
typedef void (*gm_http_done_fn)(CURLcode result, long http_status, void *user);
typedef void (*gm_http_closed_fn)(void *user);

int gm_http_create(uv_loop_t *loop, gm_http **out);
int gm_http_get(gm_http *http, const char *url, long timeout_ms,
                gm_http_write_fn write, gm_http_done_fn done, void *user,
                gm_http_request **out);
void gm_http_cancel(gm_http_request *request);
void gm_http_close(gm_http *http, gm_http_closed_fn closed, void *user);

#endif
