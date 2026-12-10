#include "curl_uv.h"
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

typedef struct gm_poll {
  uv_poll_t handle;
  struct gm_http *http;
  curl_socket_t socket;
} gm_poll;

struct gm_http_request {
  struct gm_http_request *next;
  struct gm_http *http;
  CURL *easy;
  gm_http_write_fn write;
  gm_http_done_fn done;
  void *user;
};

struct gm_http {
  uv_loop_t *loop;
  CURLM *multi;
  uv_timer_t timer;
  gm_http_request *requests;
  size_t handles;
  int closing;
  int allow_private;
  gm_http_closed_fn closed;
  void *closed_user;
};

static uv_once_t curl_once = UV_ONCE_INIT;
static CURLcode curl_init_result;
static void init_curl(void) {
  curl_init_result = curl_global_init(CURL_GLOBAL_DEFAULT);
}

static void closed_handle(uv_handle_t *handle) {
  gm_http *http = handle->data;
  if (handle != (uv_handle_t *)&http->timer)
    free(handle);
  if (--http->handles == 0 && http->closing) {
    gm_http_closed_fn callback = http->closed;
    void *user = http->closed_user;
    free(http);
    if (callback)
      callback(user);
  }
}

static void finish(gm_http_request *request, CURLcode result) {
  gm_http *http = request->http;
  long status = 0;
  curl_easy_getinfo(request->easy, CURLINFO_RESPONSE_CODE, &status);
  if (result == CURLE_OK && (status < 200 || status >= 300))
    result = CURLE_HTTP_RETURNED_ERROR;
  curl_multi_remove_handle(http->multi, request->easy);
  gm_http_request **link = &http->requests;
  while (*link && *link != request)
    link = &(*link)->next;
  if (*link)
    *link = request->next;
  curl_easy_cleanup(request->easy);
  gm_http_done_fn callback = request->done;
  void *user = request->user;
  free(request);
  callback(result, status, user);
}

static void drain(gm_http *http) {
  int remaining;
  CURLMsg *message;
  while ((message = curl_multi_info_read(http->multi, &remaining))) {
    if (message->msg == CURLMSG_DONE) {
      gm_http_request *request = NULL;
      curl_easy_getinfo(message->easy_handle, CURLINFO_PRIVATE, &request);
      if (request)
        finish(request, message->data.result);
    }
  }
}

static void action(gm_http *http, curl_socket_t socket, int flags) {
  int running;
  CURLMcode rc = curl_multi_socket_action(http->multi, socket, flags, &running);
  if (rc != CURLM_OK) {
    while (http->requests)
      finish(http->requests, CURLE_RECV_ERROR);
  } else {
    drain(http);
  }
}

static void poll_cb(uv_poll_t *handle, int status, int events) {
  gm_poll *watch = (gm_poll *)handle;
  int flags = status < 0 ? CURL_CSELECT_ERR : 0;
  if (events & UV_READABLE)
    flags |= CURL_CSELECT_IN;
  if (events & UV_WRITABLE)
    flags |= CURL_CSELECT_OUT;
  action(watch->http, watch->socket, flags);
}

static int socket_cb(CURL *easy, curl_socket_t socket, int what, void *user,
                     void *socket_user) {
  (void)easy;
  gm_http *http = user;
  gm_poll *watch = socket_user;
  if (what == CURL_POLL_REMOVE) {
    if (watch) {
      curl_multi_assign(http->multi, socket, NULL);
      uv_poll_stop(&watch->handle);
      uv_close((uv_handle_t *)&watch->handle, closed_handle);
    }
    return 0;
  }
  if (!watch) {
    watch = calloc(1, sizeof(*watch));
    if (!watch)
      return -1;
    watch->http = http;
    watch->socket = socket;
    if (uv_poll_init_socket(http->loop, &watch->handle, socket)) {
      free(watch);
      return -1;
    }
    watch->handle.data = http;
    ++http->handles;
    if (curl_multi_assign(http->multi, socket, watch) != CURLM_OK) {
      uv_close((uv_handle_t *)&watch->handle, closed_handle);
      return -1;
    }
  }
  int events = 0;
  if (what & CURL_POLL_IN)
    events |= UV_READABLE;
  if (what & CURL_POLL_OUT)
    events |= UV_WRITABLE;
  if (!events)
    return uv_poll_stop(&watch->handle) ? -1 : 0;
  return uv_poll_start(&watch->handle, events, poll_cb) ? -1 : 0;
}

static void timer_cb(uv_timer_t *timer) {
  action(timer->data, CURL_SOCKET_TIMEOUT, 0);
}

static int set_timer(CURLM *multi, long timeout_ms, void *user) {
  (void)multi;
  gm_http *http = user;
  if (timeout_ms < 0)
    return uv_timer_stop(&http->timer);
  return uv_timer_start(&http->timer, timer_cb, (uint64_t)timeout_ms, 0);
}

static size_t write_cb(char *data, size_t size, size_t count, void *user) {
  gm_http_request *request = user;
  long status = 0;
  if (curl_easy_getinfo(request->easy, CURLINFO_RESPONSE_CODE, &status) !=
          CURLE_OK ||
      status < 200 || status >= 300)
    return 0;
  if (size && count > SIZE_MAX / size)
    return 0;
  size_t length = size * count;
  return request->write(data, length, request->user);
}

int gm_http_destination_allowed(const struct sockaddr *address) {
  if (!address)
    return 0;
  if (address->sa_family == AF_INET) {
    const struct sockaddr_in *in = (const struct sockaddr_in *)address;
    const unsigned char *b = (const unsigned char *)&in->sin_addr;
    if (b[0] == 0 || b[0] == 10 || b[0] == 127 || b[0] >= 224 ||
        (b[0] == 100 && b[1] >= 64 && b[1] <= 127) ||
        (b[0] == 169 && b[1] == 254) ||
        (b[0] == 172 && b[1] >= 16 && b[1] <= 31) ||
        (b[0] == 192 && b[1] == 0) || (b[0] == 192 && b[1] == 168) ||
        (b[0] == 192 && b[1] == 88 && b[2] == 99) ||
        (b[0] == 198 && (b[1] == 18 || b[1] == 19)) ||
        (b[0] == 198 && b[1] == 51 && b[2] == 100) ||
        (b[0] == 203 && b[1] == 0 && b[2] == 113))
      return 0;
    return 1;
  }
  if (address->sa_family == AF_INET6) {
    const struct sockaddr_in6 *in = (const struct sockaddr_in6 *)address;
    const unsigned char *b = (const unsigned char *)&in->sin6_addr;
    /* Restrict to global unicast and exclude protocol-assignment, 6to4,
     * documentation and other tunnelling ranges. IPv4-mapped addresses are
     * denied by the global-unicast check. */
    if ((b[0] & 0xe0) != 0x20 ||
        (b[0] == 0x20 && b[1] == 0x01 && b[2] < 0x02) ||
        (b[0] == 0x20 && b[1] == 0x01 && b[2] == 0x0d && b[3] == 0xb8) ||
        (b[0] == 0x20 && b[1] == 0x02) || (b[0] == 0x3f && b[1] == 0xff))
      return 0;
    return 1;
  }
  return 0;
}

static curl_socket_t open_socket(void *user, curlsocktype purpose,
                                 struct curl_sockaddr *address) {
  gm_http_request *request = user;
  if (purpose != CURLSOCKTYPE_IPCXN ||
      (!request->http->allow_private &&
       !gm_http_destination_allowed(&address->addr)))
    return CURL_SOCKET_BAD;
  return socket(address->family, address->socktype, address->protocol);
}

int gm_http_create(uv_loop_t *loop, int allow_private, gm_http **out) {
  if (!loop || !out)
    return -1;
  *out = NULL;
  uv_once(&curl_once, init_curl);
  if (curl_init_result != CURLE_OK)
    return -1;
  gm_http *http = calloc(1, sizeof(*http));
  if (!http)
    return -1;
  http->loop = loop;
  http->allow_private = allow_private != 0;
  http->multi = curl_multi_init();
  if (!http->multi ||
      curl_multi_setopt(http->multi, CURLMOPT_SOCKETFUNCTION, socket_cb) ||
      curl_multi_setopt(http->multi, CURLMOPT_SOCKETDATA, http) ||
      curl_multi_setopt(http->multi, CURLMOPT_TIMERFUNCTION, set_timer) ||
      curl_multi_setopt(http->multi, CURLMOPT_TIMERDATA, http) ||
      uv_timer_init(loop, &http->timer)) {
    if (http->multi)
      curl_multi_cleanup(http->multi);
    free(http);
    return -1;
  }
  http->timer.data = http;
  http->handles = 1;
  *out = http;
  return 0;
}

int gm_http_get(gm_http *http, const char *url, long timeout_ms,
                gm_http_write_fn write, gm_http_done_fn done, void *user,
                gm_http_request **out) {
  if (out)
    *out = NULL;
  if (!http || http->closing || !url || !write || !done || !out ||
      timeout_ms < 0)
    return -1;
  gm_http_request *request = calloc(1, sizeof(*request));
  if (!request)
    return -1;
  request->http = http;
  request->write = write;
  request->done = done;
  request->user = user;
  request->easy = curl_easy_init();
  if (!request->easy)
    goto fail;
  if (curl_easy_setopt(request->easy, CURLOPT_URL, url) ||
      curl_easy_setopt(request->easy, CURLOPT_PROTOCOLS_STR, "http,https") ||
      curl_easy_setopt(request->easy, CURLOPT_FOLLOWLOCATION, 0L) ||
      curl_easy_setopt(request->easy, CURLOPT_FAILONERROR, 1L) ||
      curl_easy_setopt(request->easy, CURLOPT_PROXY, "") ||
      curl_easy_setopt(request->easy, CURLOPT_OPENSOCKETFUNCTION,
                       open_socket) ||
      curl_easy_setopt(request->easy, CURLOPT_OPENSOCKETDATA, request) ||
      curl_easy_setopt(request->easy, CURLOPT_NOSIGNAL, 1L) ||
      curl_easy_setopt(request->easy, CURLOPT_TIMEOUT_MS, timeout_ms) ||
      curl_easy_setopt(request->easy, CURLOPT_WRITEFUNCTION, write_cb) ||
      curl_easy_setopt(request->easy, CURLOPT_WRITEDATA, request) ||
      curl_easy_setopt(request->easy, CURLOPT_PRIVATE, request))
    goto fail;
  request->next = http->requests;
  http->requests = request;
  if (curl_multi_add_handle(http->multi, request->easy) != CURLM_OK) {
    http->requests = request->next;
    goto fail;
  }
  *out = request;
  return 0;
fail:
  if (request->easy)
    curl_easy_cleanup(request->easy);
  free(request);
  return -1;
}

void gm_http_cancel(gm_http_request *request) {
  if (request)
    finish(request, CURLE_ABORTED_BY_CALLBACK);
}

int gm_http_resume(gm_http_request *request) {
  return request && curl_easy_pause(request->easy, CURLPAUSE_CONT) == CURLE_OK
             ? 0
             : -1;
}

void gm_http_close(gm_http *http, gm_http_closed_fn closed, void *user) {
  if (!http || http->closing)
    return;
  http->closing = 1;
  http->closed = closed;
  http->closed_user = user;
  while (http->requests)
    finish(http->requests, CURLE_ABORTED_BY_CALLBACK);
  curl_multi_cleanup(http->multi);
  uv_timer_stop(&http->timer);
  uv_close((uv_handle_t *)&http->timer, closed_handle);
}
