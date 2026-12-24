#include "catch_fixture.h"
extern "C" {
#include "../../src/network/http/curl_uv.h"
}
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
  result *r = static_cast<result *>(user);
  if (length > sizeof(r->body) - r->length - 1)
    return 0;
  memcpy(r->body + r->length, data, length);
  r->length += length;
  r->body[r->length] = 0;
  return length;
}

static void done(CURLcode code, long status, void *user) {
  result *r = static_cast<result *>(user);
  ++r->calls;
  r->code = code;
  r->status = status;
}

static void closed(void *user) { *(int *)user = 1; }

TEST_CASE("HTTP transport enforces destination policy and lifecycle",
          "[integration]") {
  const char *argv[] = {"", fixture_argument(1), fixture_argument(2)};
  struct sockaddr_in v4;
  struct sockaddr_in6 v6;
  REQUIRE(uv_ip4_addr("8.8.8.8", 80, &v4) == 0);
  REQUIRE(gm_http_destination_allowed((struct sockaddr *)&v4));
  const char *blocked4[] = {"127.0.0.1",       "10.1.2.3",   "100.64.0.1",
                            "169.254.169.254", "172.31.1.1", "192.168.1.1",
                            "192.0.2.1",       "198.18.1.1", "224.0.0.1"};
  for (size_t i = 0; i < sizeof(blocked4) / sizeof(blocked4[0]); ++i) {
    REQUIRE(uv_ip4_addr(blocked4[i], 80, &v4) == 0);
    REQUIRE(!gm_http_destination_allowed((struct sockaddr *)&v4));
  }
  REQUIRE(uv_ip6_addr("2606:4700:4700::1111", 80, &v6) == 0);
  REQUIRE(gm_http_destination_allowed((struct sockaddr *)&v6));
  const char *blocked6[] = {
      "::1",         "fe80::1",        "fc00::1", "::ffff:127.0.0.1",
      "2001:db8::1", "2002:7f00:1::1", "2001::1"};
  for (size_t i = 0; i < sizeof(blocked6) / sizeof(blocked6[0]); ++i) {
    REQUIRE(uv_ip6_addr(blocked6[i], 80, &v6) == 0);
    REQUIRE(!gm_http_destination_allowed((struct sockaddr *)&v6));
  }
  uv_loop_t loop;
  REQUIRE(uv_loop_init(&loop) == 0);
  gm_http *http = NULL;
  REQUIRE(gm_http_create(&loop, 0, &http) == 0);
  result blocked = {};
  gm_http_request *blocked_request = NULL;
  REQUIRE(gm_http_get(http, argv[1], 5000, collect, done, &blocked,
                      &blocked_request) == 0);
  uv_run(&loop, UV_RUN_DEFAULT);
  REQUIRE(blocked.calls == 1);
  REQUIRE(blocked.code != CURLE_OK);
  REQUIRE(blocked.length == 0);
  result blocked_dns = {};
  REQUIRE(gm_http_get(http, argv[2], 5000, collect, done, &blocked_dns,
                      &blocked_request) == 0);
  uv_run(&loop, UV_RUN_DEFAULT);
  REQUIRE(blocked_dns.calls == 1);
  REQUIRE(blocked_dns.code != CURLE_OK);
  REQUIRE(blocked_dns.length == 0);
  int policy_closed = 0;
  gm_http_close(http, closed, &policy_closed);
  uv_run(&loop, UV_RUN_DEFAULT);
  REQUIRE(policy_closed);
  REQUIRE(gm_http_create(&loop, 1, &http) == 0);
  result one = {}, two = {}, cancelled = {};
  gm_http_request *a = NULL, *b = NULL, *c = NULL;
  REQUIRE(gm_http_get(http, argv[1], 5000, collect, done, &one, &a) == 0);
  REQUIRE(gm_http_get(http, argv[1], 5000, collect, done, &two, &b) == 0);
  REQUIRE(gm_http_get(http, argv[1], 5000, collect, done, &cancelled, &c) == 0);
  gm_http_cancel(c);
  REQUIRE(cancelled.calls == 1);
  REQUIRE(cancelled.code == CURLE_ABORTED_BY_CALLBACK);
  uv_run(&loop, UV_RUN_DEFAULT);
  REQUIRE(one.calls == 1);
  REQUIRE(two.calls == 1);
  REQUIRE(one.code == CURLE_OK);
  REQUIRE(two.code == CURLE_OK);
  REQUIRE(one.status == 200);
  REQUIRE(two.status == 200);
  REQUIRE(!strcmp(one.body, "hello media"));
  REQUIRE(!strcmp(two.body, "hello media"));
  const char *range_paths[] = {"range-good",  "range-ignore",  "range-wrong",
                               "range-short", "range-missing", "range-encoded"};
  for (size_t i = 0; i < sizeof(range_paths) / sizeof(range_paths[0]); ++i) {
    char range_url[1024];
    REQUIRE(snprintf(range_url, sizeof(range_url), "%s%s", argv[1],
                     range_paths[i]) < (int)sizeof(range_url));
    result ranged = {};
    gm_http_request *request = NULL;
    REQUIRE(gm_http_get_range(http, range_url, 5000, 6, 5, collect, done,
                              &ranged, &request) == 0);
    uv_run(&loop, UV_RUN_DEFAULT);
    REQUIRE(ranged.calls == 1);
    if (i == 0) {
      REQUIRE(ranged.code == CURLE_OK);
      REQUIRE(!strcmp(ranged.body, "media"));
    } else {
      REQUIRE(ranged.code != CURLE_OK);
    }
    if (i == 1 || i == 2 || i == 4 || i == 5)
      REQUIRE(ranged.length == 0);
  }
  result invalid_range = {};
  gm_http_request *invalid_request = NULL;
  REQUIRE(gm_http_get_range(http, argv[1], 5000, UINT64_MAX, 2, collect, done,
                            &invalid_range, &invalid_request) != 0);
  REQUIRE(!gm_http_strong_etag_valid("W/\"weak\""));
  REQUIRE(!gm_http_strong_etag_valid("\"bad\r\nheader\""));
  REQUIRE(gm_http_strong_etag_valid("\"version1\""));
  const char *validated_paths[] = {"validated-good", "validated-changed",
                                   "validated-noetag", "validated-ignore",
                                   "validated-total"};
  for (size_t i = 0; i < sizeof(validated_paths) / sizeof(validated_paths[0]);
       ++i) {
    char url[1024];
    REQUIRE(snprintf(url, sizeof(url), "%s%s", argv[1], validated_paths[i]) <
            (int)sizeof(url));
    result response = {};
    gm_http_request *request = NULL;
    REQUIRE(gm_http_get_range_validated(http, url, 5000, 6, 5, "\"version1\"",
                                        collect, done, &response,
                                        &request) == 0);
    uv_run(&loop, UV_RUN_DEFAULT);
    REQUIRE(response.calls == 1);
    if (i == 0) {
      REQUIRE(response.code == CURLE_OK);
      REQUIRE(!strcmp(response.body, "media"));
    } else {
      REQUIRE(response.code != CURLE_OK);
      REQUIRE(response.length == 0);
    }
  }
  char slow_url[1024];
  REQUIRE(snprintf(slow_url, sizeof(slow_url), "%sslow", argv[1]) <
          (int)sizeof(slow_url));
  result timed = {};
  gm_http_request *timed_request = NULL;
  REQUIRE(gm_http_get(http, slow_url, 30, collect, done, &timed,
                      &timed_request) == 0);
  uv_run(&loop, UV_RUN_DEFAULT);
  REQUIRE(timed.calls == 1);
  REQUIRE(timed.code == CURLE_OPERATION_TIMEDOUT);
  result shutdown = {};
  gm_http_request *pending = NULL;
  REQUIRE(gm_http_get(http, slow_url, 5000, collect, done, &shutdown,
                      &pending) == 0);
  uv_run(&loop, UV_RUN_NOWAIT);
  int did_close = 0;
  gm_http_close(http, closed, &did_close);
  REQUIRE(shutdown.calls == 1);
  REQUIRE(shutdown.code == CURLE_ABORTED_BY_CALLBACK);
  uv_run(&loop, UV_RUN_DEFAULT);
  REQUIRE(did_close);
  REQUIRE(uv_loop_close(&loop) == 0);
}
