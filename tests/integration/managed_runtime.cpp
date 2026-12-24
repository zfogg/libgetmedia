#include "catch_fixture.h"
#include <algorithm>
#include <array>
extern "C" {
#include "../../src/runtime/runtime.h"
}
#include <stdio.h>
#include <string.h>
#include <uv.h>

typedef struct result {
  uv_sem_t sem;
  int calls;
  CURLcode code;
  long status;
  char body[32];
} result;

static void done(gm_task *task, CURLcode code, long status,
                 const unsigned char *bytes, size_t length, void *user) {
  (void)task;
  result *r = static_cast<result *>(user);
  ++r->calls;
  r->code = code;
  r->status = status;
  if (length < sizeof(r->body)) {
    if (length)
      memcpy(r->body, bytes, length);
    r->body[length] = 0;
  }
  uv_sem_post(&r->sem);
}

static void cancel_many(void *user) {
  gm_task **tasks = static_cast<gm_task **>(user);
  for (size_t i = 0; i < 32; ++i)
    gm_task_cancel(tasks[i]);
}

typedef struct reader {
  gm_stream *stream;
  int result;
  CURLcode code;
  size_t count;
} reader;

static void read_one(void *user) {
  reader *r = static_cast<reader *>(user);
  char byte;
  r->result = gm_stream_read(r->stream, &byte, 1, &r->count, &r->code);
  gm_task_release(r->stream);
}

TEST_CASE("Managed runtime handles requests and cancellation",
          "[integration]") {
  const char *argv[] = {"", fixture_argument(1), fixture_argument(2)};
  gm_runtime *runtime = NULL;
  REQUIRE(gm_runtime_create(1, &runtime) == 0);
  result one = {}, two = {}, limited = {}, cancel = {}, shutdown = {};
  REQUIRE(!uv_sem_init(&one.sem, 0));
  REQUIRE(!uv_sem_init(&two.sem, 0));
  REQUIRE(!uv_sem_init(&limited.sem, 0));
  REQUIRE(!uv_sem_init(&cancel.sem, 0));
  REQUIRE(!uv_sem_init(&shutdown.sem, 0));
  gm_task *a = NULL, *b = NULL, *c = NULL, *d = NULL, *e = NULL;
  REQUIRE(!gm_runtime_get(runtime, argv[1], 5000, 64, done, &one, &a));
  REQUIRE(!gm_runtime_get(runtime, argv[1], 5000, 64, done, &two, &b));
  REQUIRE(!gm_runtime_get(runtime, argv[1], 5000, 4, done, &limited, &c));
  char slow[1024];
  REQUIRE(snprintf(slow, sizeof(slow), "%sslow", argv[1]) < (int)sizeof(slow));
  REQUIRE(!gm_runtime_get(runtime, slow, 5000, 64, done, &cancel, &d));
  gm_task_cancel(d);
  uv_sem_wait(&one.sem);
  uv_sem_wait(&two.sem);
  uv_sem_wait(&limited.sem);
  uv_sem_wait(&cancel.sem);
  REQUIRE(one.calls == 1);
  REQUIRE(one.code == CURLE_OK);
  REQUIRE(one.status == 200);
  REQUIRE(!strcmp(one.body, "hello media"));
  REQUIRE(two.calls == 1);
  REQUIRE(two.code == CURLE_OK);
  REQUIRE(!strcmp(two.body, "hello media"));
  REQUIRE(limited.calls == 1);
  REQUIRE(limited.code == CURLE_WRITE_ERROR);
  REQUIRE(cancel.calls == 1);
  REQUIRE(cancel.code == CURLE_ABORTED_BY_CALLBACK);
  char post_url[1024];
  REQUIRE(snprintf(post_url, sizeof(post_url), "%splayer", argv[1]) <
          (int)sizeof(post_url));
  char body[] = "{\"videoId\":\"fixture\"}", visitor[] = "visitor-123";
  gm_stream *post_stream = NULL;
  REQUIRE(!gm_runtime_open_youtube_post(runtime, post_url, body, visitor, 5000,
                                        CURL_MAX_WRITE_SIZE, &post_stream));
  memset(body, 'x', sizeof(body) - 1);
  memset(visitor, 'x', sizeof(visitor) - 1);
  char post_result[32] = {};
  size_t post_count = 0;
  CURLcode post_error = CURLE_OK;
  REQUIRE(gm_stream_read(post_stream, post_result, sizeof(post_result) - 1,
                         &post_count, &post_error) == 0);
  REQUIRE(post_count == strlen("player response"));
  REQUIRE(!strcmp(post_result, "player response"));
  REQUIRE(gm_stream_read(post_stream, post_result, sizeof(post_result) - 1,
                         &post_count, &post_error) == 1);
  gm_stream_close(post_stream);
  REQUIRE(!gm_runtime_open_youtube_post(runtime, post_url, "{}",
                                        "bad\r\nheader", 5000,
                                        CURL_MAX_WRITE_SIZE, &post_stream));
  REQUIRE(gm_stream_read(post_stream, post_result, sizeof(post_result) - 1,
                         &post_count, &post_error) == -1);
  gm_stream_close(post_stream);
  gm_runtime *restricted = NULL;
  REQUIRE(!gm_runtime_create(0, &restricted));
  REQUIRE(!gm_runtime_open_youtube_post(restricted, post_url, "{}",
                                        "visitor-123", 5000,
                                        CURL_MAX_WRITE_SIZE, &post_stream));
  REQUIRE(gm_stream_read(post_stream, post_result, sizeof(post_result) - 1,
                         &post_count, &post_error) == -1);
  gm_stream_close(post_stream);
  REQUIRE(!gm_runtime_close(restricted));
  char large[1024];
  REQUIRE(snprintf(large, sizeof(large), "%slarge", argv[1]) <
          (int)sizeof(large));
  gm_stream *stream = NULL;
  REQUIRE(!gm_runtime_open_stream(runtime, large, 5000, CURL_MAX_WRITE_SIZE,
                                  &stream));
  /* Leave the reader idle long enough to fill the bounded buffer. Another
   * request must still complete while this transfer is paused. */
  uv_sleep(100);
  result parallel = {};
  REQUIRE(!uv_sem_init(&parallel.sem, 0));
  gm_task *parallel_task = NULL;
  REQUIRE(!gm_runtime_get(runtime, argv[1], 5000, 64, done, &parallel,
                          &parallel_task));
  uv_sem_wait(&parallel.sem);
  REQUIRE(parallel.calls == 1);
  REQUIRE(parallel.code == CURLE_OK);
  gm_task_release(parallel_task);
  uv_sem_destroy(&parallel.sem);
  unsigned char chunk[777];
  size_t total = 0, count = 0;
  CURLcode stream_error = CURLE_OK;
  int read_result;
  while ((read_result = gm_stream_read(stream, chunk, sizeof(chunk), &count,
                                       &stream_error)) == 0) {
    REQUIRE(count > 0);
    REQUIRE(count <= sizeof(chunk));
    std::array<unsigned char, sizeof(chunk)> expected{};
    for (size_t j = 0; j < count; ++j)
      expected[j] = (unsigned char)((total + j) % 251);
    CAPTURE(total, count);
    REQUIRE(std::equal(chunk, chunk + count, expected.begin()));
    total += count;
  }
  REQUIRE(read_result == 1);
  REQUIRE(stream_error == CURLE_OK);
  REQUIRE(total == 251 * 9000);
  gm_stream_close(stream);
  char blocked_url[1024];
  REQUIRE(snprintf(blocked_url, sizeof(blocked_url), "%sblocked", argv[1]) <
          (int)sizeof(blocked_url));
  gm_stream *waiting = NULL;
  REQUIRE(!gm_runtime_open_stream(runtime, blocked_url, 0, CURL_MAX_WRITE_SIZE,
                                  &waiting));
  reader blocked = {};
  blocked.stream = waiting;
  uv_thread_t read_thread;
  gm_task_retain(waiting);
  REQUIRE(!uv_thread_create(&read_thread, read_one, &blocked));
  uv_sleep(30);
  gm_stream_close(waiting);
  REQUIRE(!uv_thread_join(&read_thread));
  REQUIRE(blocked.result == -1);
  REQUIRE(blocked.code == CURLE_ABORTED_BY_CALLBACK);
  REQUIRE(!blocked.count);
  gm_task *raced_tasks[32] = {};
  result raced[32] = {};
  for (size_t i = 0; i < 32; ++i) {
    REQUIRE(!uv_sem_init(&raced[i].sem, 0));
    REQUIRE(!gm_runtime_get(runtime, slow, 5000, 64, done, &raced[i],
                            &raced_tasks[i]));
  }
  uv_thread_t canceller;
  REQUIRE(!uv_thread_create(&canceller, cancel_many, raced_tasks));
  REQUIRE(!uv_thread_join(&canceller));
  for (size_t i = 0; i < 32; ++i) {
    uv_sem_wait(&raced[i].sem);
    /* A request may finish before the cancellation thread reaches it. */
    REQUIRE(raced[i].calls == 1);
    REQUIRE((raced[i].code == CURLE_ABORTED_BY_CALLBACK ||
             raced[i].code == CURLE_OK));
    gm_task_release(raced_tasks[i]);
    uv_sem_destroy(&raced[i].sem);
  }
  REQUIRE(!gm_runtime_get(runtime, slow, 5000, 64, done, &shutdown, &e));
  REQUIRE(!gm_runtime_close(runtime));
  uv_sem_wait(&shutdown.sem);
  REQUIRE(shutdown.calls == 1);
  REQUIRE(shutdown.code == CURLE_ABORTED_BY_CALLBACK);
  /* Retained task handles can be cancelled and released after shutdown. */
  gm_task_cancel(e);
  gm_task_release(a);
  gm_task_release(b);
  gm_task_release(c);
  gm_task_release(d);
  gm_task_release(e);
  uv_sem_destroy(&one.sem);
  uv_sem_destroy(&two.sem);
  uv_sem_destroy(&limited.sem);
  uv_sem_destroy(&cancel.sem);
  uv_sem_destroy(&shutdown.sem);
}
