#include "../../src/network/http/curl_uv.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct result {
  char body[128];
  size_t length;
  int calls;
  CURLcode code;
  long status;
} result;

static size_t collect(const void *data, size_t length, void *user) {
  result *r = user;
  if (length > sizeof(r->body) - r->length - 1)
    return 0;
  memcpy(r->body + r->length, data, length);
  r->length += length;
  r->body[r->length] = 0;
  return length;
}

static void done(CURLcode code, long status, void *user) {
  result *r = user;
  ++r->calls;
  r->code = code;
  r->status = status;
}

static void closed(void *user) { *(int *)user = 1; }

#define CHECK(c)                                                               \
  do {                                                                         \
    if (!(c)) {                                                                \
      fprintf(stderr, "failed line %d: %s\n", __LINE__, #c);                   \
      return 1;                                                                \
    }                                                                          \
  } while (0)

int main(int argc, char **argv) {
  CHECK(argc == 2);
  uv_loop_t loop;
  CHECK(uv_loop_init(&loop) == 0);
  gm_http *http = NULL;
  CHECK(gm_http_create(&loop, &http) == 0);
  result one = {0}, two = {0}, cancelled = {0};
  gm_http_request *a = NULL, *b = NULL, *c = NULL;
  CHECK(gm_http_get(http, argv[1], 5000, collect, done, &one, &a) == 0);
  CHECK(gm_http_get(http, argv[1], 5000, collect, done, &two, &b) == 0);
  CHECK(gm_http_get(http, argv[1], 5000, collect, done, &cancelled, &c) == 0);
  gm_http_cancel(c);
  CHECK(cancelled.calls == 1 && cancelled.code == CURLE_ABORTED_BY_CALLBACK);
  uv_run(&loop, UV_RUN_DEFAULT);
  CHECK(one.calls == 1 && two.calls == 1);
  CHECK(one.code == CURLE_OK && two.code == CURLE_OK);
  CHECK(one.status == 200 && two.status == 200);
  CHECK(!strcmp(one.body, "hello media") && !strcmp(two.body, "hello media"));
  char slow_url[1024];
  CHECK(snprintf(slow_url, sizeof(slow_url), "%sslow", argv[1]) <
        (int)sizeof(slow_url));
  result timed = {0};
  gm_http_request *timed_request = NULL;
  CHECK(gm_http_get(http, slow_url, 30, collect, done, &timed,
                    &timed_request) == 0);
  uv_run(&loop, UV_RUN_DEFAULT);
  CHECK(timed.calls == 1 && timed.code == CURLE_OPERATION_TIMEDOUT);
  result shutdown = {0};
  gm_http_request *pending = NULL;
  CHECK(gm_http_get(http, slow_url, 5000, collect, done, &shutdown, &pending) ==
        0);
  uv_run(&loop, UV_RUN_NOWAIT);
  int did_close = 0;
  gm_http_close(http, closed, &did_close);
  CHECK(shutdown.calls == 1 && shutdown.code == CURLE_ABORTED_BY_CALLBACK);
  uv_run(&loop, UV_RUN_DEFAULT);
  CHECK(did_close && uv_loop_close(&loop) == 0);
  return 0;
}
