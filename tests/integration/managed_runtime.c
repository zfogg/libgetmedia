#include "../../src/runtime/runtime.h"
#include <stdio.h>
#include <string.h>
#include <uv.h>

#define CHECK(c)                                                               \
  do {                                                                         \
    if (!(c)) {                                                                \
      fprintf(stderr, "failed line %d: %s\n", __LINE__, #c);                   \
      return 1;                                                                \
    }                                                                          \
  } while (0)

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
  result *r = user;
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
  gm_task **tasks = user;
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
  reader *r = user;
  char byte;
  r->result = gm_stream_read(r->stream, &byte, 1, &r->count, &r->code);
  gm_task_release(r->stream);
}

int main(int argc, char **argv) {
  CHECK(argc == 3);
  gm_runtime *runtime = NULL;
  CHECK(gm_runtime_create(1, &runtime) == 0);
  result one = {0}, two = {0}, limited = {0}, cancel = {0}, shutdown = {0};
  CHECK(!uv_sem_init(&one.sem, 0) && !uv_sem_init(&two.sem, 0) &&
        !uv_sem_init(&limited.sem, 0) && !uv_sem_init(&cancel.sem, 0) &&
        !uv_sem_init(&shutdown.sem, 0));
  gm_task *a = NULL, *b = NULL, *c = NULL, *d = NULL, *e = NULL;
  CHECK(!gm_runtime_get(runtime, argv[1], 5000, 64, done, &one, &a));
  CHECK(!gm_runtime_get(runtime, argv[1], 5000, 64, done, &two, &b));
  CHECK(!gm_runtime_get(runtime, argv[1], 5000, 4, done, &limited, &c));
  char slow[1024];
  CHECK(snprintf(slow, sizeof(slow), "%sslow", argv[1]) < (int)sizeof(slow));
  CHECK(!gm_runtime_get(runtime, slow, 5000, 64, done, &cancel, &d));
  gm_task_cancel(d);
  uv_sem_wait(&one.sem);
  uv_sem_wait(&two.sem);
  uv_sem_wait(&limited.sem);
  uv_sem_wait(&cancel.sem);
  CHECK(one.calls == 1 && one.code == CURLE_OK && one.status == 200 &&
        !strcmp(one.body, "hello media"));
  CHECK(two.calls == 1 && two.code == CURLE_OK &&
        !strcmp(two.body, "hello media"));
  CHECK(limited.calls == 1 && limited.code == CURLE_WRITE_ERROR);
  CHECK(cancel.calls == 1 && cancel.code == CURLE_ABORTED_BY_CALLBACK);
  char post_url[1024];
  CHECK(snprintf(post_url, sizeof(post_url), "%splayer", argv[1]) <
        (int)sizeof(post_url));
  char body[] = "{\"videoId\":\"fixture\"}", visitor[] = "visitor-123";
  gm_stream *post_stream = NULL;
  CHECK(!gm_runtime_open_youtube_post(runtime, post_url, body, visitor, 5000,
                                      CURL_MAX_WRITE_SIZE, &post_stream));
  memset(body, 'x', sizeof(body) - 1);
  memset(visitor, 'x', sizeof(visitor) - 1);
  char post_result[32] = {0};
  size_t post_count = 0;
  CURLcode post_error = CURLE_OK;
  CHECK(gm_stream_read(post_stream, post_result, sizeof(post_result) - 1,
                       &post_count, &post_error) == 0);
  CHECK(post_count == strlen("player response") &&
        !strcmp(post_result, "player response"));
  CHECK(gm_stream_read(post_stream, post_result, sizeof(post_result) - 1,
                       &post_count, &post_error) == 1);
  gm_stream_close(post_stream);
  CHECK(!gm_runtime_open_youtube_post(runtime, post_url, "{}", "bad\r\nheader",
                                      5000, CURL_MAX_WRITE_SIZE, &post_stream));
  CHECK(gm_stream_read(post_stream, post_result, sizeof(post_result) - 1,
                       &post_count, &post_error) == -1);
  gm_stream_close(post_stream);
  gm_runtime *restricted = NULL;
  CHECK(!gm_runtime_create(0, &restricted));
  CHECK(!gm_runtime_open_youtube_post(restricted, post_url, "{}", "visitor-123",
                                      5000, CURL_MAX_WRITE_SIZE, &post_stream));
  CHECK(gm_stream_read(post_stream, post_result, sizeof(post_result) - 1,
                       &post_count, &post_error) == -1);
  gm_stream_close(post_stream);
  CHECK(!gm_runtime_close(restricted));
  char large[1024];
  CHECK(snprintf(large, sizeof(large), "%slarge", argv[1]) <
        (int)sizeof(large));
  gm_stream *stream = NULL;
  CHECK(!gm_runtime_open_stream(runtime, large, 5000, CURL_MAX_WRITE_SIZE,
                                &stream));
  /* Leave the reader idle long enough to fill the bounded buffer. Another
   * request must still complete while this transfer is paused. */
  uv_sleep(100);
  result parallel = {0};
  CHECK(!uv_sem_init(&parallel.sem, 0));
  gm_task *parallel_task = NULL;
  CHECK(!gm_runtime_get(runtime, argv[1], 5000, 64, done, &parallel,
                        &parallel_task));
  uv_sem_wait(&parallel.sem);
  CHECK(parallel.calls == 1 && parallel.code == CURLE_OK);
  gm_task_release(parallel_task);
  uv_sem_destroy(&parallel.sem);
  unsigned char chunk[777];
  size_t total = 0, count = 0;
  CURLcode stream_error = CURLE_OK;
  int read_result;
  while ((read_result = gm_stream_read(stream, chunk, sizeof(chunk), &count,
                                       &stream_error)) == 0) {
    CHECK(count > 0 && count <= sizeof(chunk));
    for (size_t j = 0; j < count; ++j)
      CHECK(chunk[j] == (unsigned char)((total + j) % 251));
    total += count;
  }
  CHECK(read_result == 1 && stream_error == CURLE_OK && total == 251 * 9000);
  gm_stream_close(stream);
  char blocked_url[1024];
  CHECK(snprintf(blocked_url, sizeof(blocked_url), "%sblocked", argv[1]) <
        (int)sizeof(blocked_url));
  gm_stream *waiting = NULL;
  CHECK(!gm_runtime_open_stream(runtime, blocked_url, 0, CURL_MAX_WRITE_SIZE,
                                &waiting));
  reader blocked = {0};
  blocked.stream = waiting;
  uv_thread_t read_thread;
  gm_task_retain(waiting);
  CHECK(!uv_thread_create(&read_thread, read_one, &blocked));
  uv_sleep(30);
  gm_stream_close(waiting);
  CHECK(!uv_thread_join(&read_thread));
  CHECK(blocked.result == -1 && blocked.code == CURLE_ABORTED_BY_CALLBACK &&
        !blocked.count);
  gm_task *raced_tasks[32] = {0};
  result raced[32] = {0};
  for (size_t i = 0; i < 32; ++i) {
    CHECK(!uv_sem_init(&raced[i].sem, 0));
    CHECK(!gm_runtime_get(runtime, slow, 5000, 64, done, &raced[i],
                          &raced_tasks[i]));
  }
  uv_thread_t canceller;
  CHECK(!uv_thread_create(&canceller, cancel_many, raced_tasks));
  CHECK(!uv_thread_join(&canceller));
  for (size_t i = 0; i < 32; ++i) {
    uv_sem_wait(&raced[i].sem);
    /* A request may finish before the cancellation thread reaches it. */
    CHECK(raced[i].calls == 1 && (raced[i].code == CURLE_ABORTED_BY_CALLBACK ||
                                  raced[i].code == CURLE_OK));
    gm_task_release(raced_tasks[i]);
    uv_sem_destroy(&raced[i].sem);
  }
  CHECK(!gm_runtime_get(runtime, slow, 5000, 64, done, &shutdown, &e));
  CHECK(!gm_runtime_close(runtime));
  uv_sem_wait(&shutdown.sem);
  CHECK(shutdown.calls == 1 && shutdown.code == CURLE_ABORTED_BY_CALLBACK);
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
  return 0;
}
