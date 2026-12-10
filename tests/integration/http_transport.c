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
  CHECK(argc == 3);
  struct sockaddr_in v4;
  struct sockaddr_in6 v6;
  CHECK(uv_ip4_addr("8.8.8.8", 80, &v4) == 0 &&
        gm_http_destination_allowed((struct sockaddr *)&v4));
  const char *blocked4[] = {"127.0.0.1",       "10.1.2.3",   "100.64.0.1",
                            "169.254.169.254", "172.31.1.1", "192.168.1.1",
                            "192.0.2.1",       "198.18.1.1", "224.0.0.1"};
  for (size_t i = 0; i < sizeof(blocked4) / sizeof(blocked4[0]); ++i) {
    CHECK(uv_ip4_addr(blocked4[i], 80, &v4) == 0);
    CHECK(!gm_http_destination_allowed((struct sockaddr *)&v4));
  }
  CHECK(uv_ip6_addr("2606:4700:4700::1111", 80, &v6) == 0 &&
        gm_http_destination_allowed((struct sockaddr *)&v6));
  const char *blocked6[] = {
      "::1",         "fe80::1",        "fc00::1", "::ffff:127.0.0.1",
      "2001:db8::1", "2002:7f00:1::1", "2001::1"};
  for (size_t i = 0; i < sizeof(blocked6) / sizeof(blocked6[0]); ++i) {
    CHECK(uv_ip6_addr(blocked6[i], 80, &v6) == 0);
    CHECK(!gm_http_destination_allowed((struct sockaddr *)&v6));
  }
  uv_loop_t loop;
  CHECK(uv_loop_init(&loop) == 0);
  gm_http *http = NULL;
  CHECK(gm_http_create(&loop, 0, &http) == 0);
  result blocked = {0};
  gm_http_request *blocked_request = NULL;
  CHECK(gm_http_get(http, argv[1], 5000, collect, done, &blocked,
                    &blocked_request) == 0);
  uv_run(&loop, UV_RUN_DEFAULT);
  CHECK(blocked.calls == 1 && blocked.code != CURLE_OK && blocked.length == 0);
  result blocked_dns = {0};
  CHECK(gm_http_get(http, argv[2], 5000, collect, done, &blocked_dns,
                    &blocked_request) == 0);
  uv_run(&loop, UV_RUN_DEFAULT);
  CHECK(blocked_dns.calls == 1 && blocked_dns.code != CURLE_OK &&
        blocked_dns.length == 0);
  int policy_closed = 0;
  gm_http_close(http, closed, &policy_closed);
  uv_run(&loop, UV_RUN_DEFAULT);
  CHECK(policy_closed);
  CHECK(gm_http_create(&loop, 1, &http) == 0);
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
  const char *range_paths[] = {"range-good",  "range-ignore",  "range-wrong",
                               "range-short", "range-missing", "range-encoded"};
  for (size_t i = 0; i < sizeof(range_paths) / sizeof(range_paths[0]); ++i) {
    char range_url[1024];
    CHECK(snprintf(range_url, sizeof(range_url), "%s%s", argv[1],
                   range_paths[i]) < (int)sizeof(range_url));
    result ranged = {0};
    gm_http_request *request = NULL;
    CHECK(gm_http_get_range(http, range_url, 5000, 6, 5, collect, done, &ranged,
                            &request) == 0);
    uv_run(&loop, UV_RUN_DEFAULT);
    CHECK(ranged.calls == 1);
    if (i == 0)
      CHECK(ranged.code == CURLE_OK && !strcmp(ranged.body, "media"));
    else
      CHECK(ranged.code != CURLE_OK);
    if (i == 1 || i == 2 || i == 4 || i == 5)
      CHECK(ranged.length == 0);
  }
  result invalid_range = {0};
  gm_http_request *invalid_request = NULL;
  CHECK(gm_http_get_range(http, argv[1], 5000, UINT64_MAX, 2, collect, done,
                          &invalid_range, &invalid_request) != 0);
  CHECK(!gm_http_strong_etag_valid("W/\"weak\"") &&
        !gm_http_strong_etag_valid("\"bad\r\nheader\"") &&
        gm_http_strong_etag_valid("\"version1\""));
  const char *validated_paths[] = {"validated-good", "validated-changed",
                                   "validated-noetag", "validated-ignore",
                                   "validated-total"};
  for (size_t i = 0; i < sizeof(validated_paths) / sizeof(validated_paths[0]);
       ++i) {
    char url[1024];
    CHECK(snprintf(url, sizeof(url), "%s%s", argv[1], validated_paths[i]) <
          (int)sizeof(url));
    result response = {0};
    gm_http_request *request = NULL;
    CHECK(gm_http_get_range_validated(http, url, 5000, 6, 5, "\"version1\"",
                                      collect, done, &response, &request) == 0);
    uv_run(&loop, UV_RUN_DEFAULT);
    CHECK(response.calls == 1);
    if (i == 0)
      CHECK(response.code == CURLE_OK && !strcmp(response.body, "media"));
    else
      CHECK(response.code != CURLE_OK && response.length == 0);
  }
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
