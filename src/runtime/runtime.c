#include "runtime.h"
#include "../network/http/curl_uv.h"
#include <stdatomic.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

struct gm_task {
  atomic_uint refs;
  atomic_int cancelled;
  struct gm_task *next;
  gm_runtime *runtime;
  gm_http_request *request;
  char *url;
  char *etag;
  char *post_body;
  char *visitor;
  long timeout_ms;
  uint64_t range_offset, range_length;
  int ranged;
  int probe;
  uint64_t probe_total;
  char probe_etag[1025];
  unsigned char *bytes;
  size_t length, capacity, max_bytes;
  gm_task_done_fn done;
  void *user;
  int stream, finished, paused;
  size_t read_pos, paused_needed;
  CURLcode stream_result;
  uv_mutex_t stream_mutex;
  uv_cond_t stream_cond;
};

struct gm_runtime {
  atomic_uint refs;
  uv_mutex_t mutex;
  uv_cond_t ready_cond;
  uv_thread_t thread;
  uv_loop_t loop;
  uv_async_t wake;
  gm_http *http;
  gm_task *pending, *active;
  int ready, failed, stopping, allow_private;
};

void gm_runtime_retain(gm_runtime *runtime) {
  if (runtime)
    atomic_fetch_add_explicit(&runtime->refs, 1, memory_order_relaxed);
}

int gm_runtime_is_stopping(gm_runtime *runtime) {
  if (!runtime)
    return 1;
  uv_mutex_lock(&runtime->mutex);
  int stopping = runtime->stopping;
  uv_mutex_unlock(&runtime->mutex);
  return stopping;
}

void gm_runtime_release(gm_runtime *runtime) {
  if (!runtime)
    return;
  if (atomic_fetch_sub_explicit(&runtime->refs, 1, memory_order_acq_rel) == 1) {
    uv_cond_destroy(&runtime->ready_cond);
    uv_mutex_destroy(&runtime->mutex);
    free(runtime);
  }
}

void gm_task_retain(gm_task *task) {
  if (task)
    atomic_fetch_add_explicit(&task->refs, 1, memory_order_relaxed);
}

void gm_task_release(gm_task *task) {
  if (task &&
      atomic_fetch_sub_explicit(&task->refs, 1, memory_order_acq_rel) == 1) {
    gm_runtime *runtime = task->runtime;
    free(task->url);
    free(task->etag);
    free(task->post_body);
    free(task->visitor);
    free(task->bytes);
    if (task->stream) {
      uv_cond_destroy(&task->stream_cond);
      uv_mutex_destroy(&task->stream_mutex);
    }
    free(task);
    gm_runtime_release(runtime);
  }
}

void gm_task_cancel(gm_task *task) {
  if (!task)
    return;
  atomic_store_explicit(&task->cancelled, 1, memory_order_release);
  gm_runtime *runtime = task->runtime;
  uv_mutex_lock(&runtime->mutex);
  if (!runtime->stopping)
    uv_async_send(&runtime->wake);
  uv_mutex_unlock(&runtime->mutex);
}

static size_t collect(const void *bytes, size_t length, void *user) {
  gm_task *task = user;
  if (task->stream) {
    uv_mutex_lock(&task->stream_mutex);
    if (length > task->capacity - task->length) {
      task->paused = 1;
      task->paused_needed = length;
      uv_mutex_unlock(&task->stream_mutex);
      return CURL_WRITEFUNC_PAUSE;
    }
    size_t write_pos = (task->read_pos + task->length) % task->capacity;
    size_t first = task->capacity - write_pos;
    if (first > length)
      first = length;
    memcpy(task->bytes + write_pos, bytes, first);
    if (length > first)
      memcpy(task->bytes, (const unsigned char *)bytes + first, length - first);
    task->length += length;
    uv_cond_signal(&task->stream_cond);
    uv_mutex_unlock(&task->stream_mutex);
    return length;
  }
  if (length > task->max_bytes - task->length)
    return 0;
  size_t needed = task->length + length;
  if (needed > task->capacity) {
    size_t capacity = task->capacity ? task->capacity : 4096;
    if (capacity > task->max_bytes)
      capacity = task->max_bytes;
    while (capacity < needed) {
      if (capacity > task->max_bytes / 2) {
        capacity = task->max_bytes;
        break;
      }
      capacity *= 2;
    }
    void *buffer = realloc(task->bytes, capacity);
    if (!buffer)
      return 0;
    task->bytes = buffer;
    task->capacity = capacity;
  }
  if (length)
    memcpy(task->bytes + task->length, bytes, length);
  task->length += length;
  return length;
}

static void complete(gm_task *task, CURLcode code, long status) {
  gm_runtime *runtime = task->runtime;
  gm_task **p = &runtime->active;
  while (*p && *p != task)
    p = &(*p)->next;
  if (*p)
    *p = task->next;
  task->request = NULL;
  if (task->stream) {
    uv_mutex_lock(&task->stream_mutex);
    task->stream_result = code;
    task->finished = 1;
    uv_cond_broadcast(&task->stream_cond);
    uv_mutex_unlock(&task->stream_mutex);
  } else {
    task->done(task, code, status, task->bytes, task->length, task->user);
  }
  gm_task_release(task);
}

static void transport_done(CURLcode code, long status, void *user) {
  complete(user, code, status);
}

static void probe_done(CURLcode code, long status, uint64_t total,
                       const char *etag, void *user) {
  gm_task *task = user;
  task->probe_total = total;
  size_t length = strlen(etag);
  if (length >= sizeof(task->probe_etag))
    length = sizeof(task->probe_etag) - 1;
  memcpy(task->probe_etag, etag, length);
  task->probe_etag[length] = 0;
  complete(task, code, status);
}

void gm_task_probe_metadata(gm_task *task, uint64_t *total, const char **etag) {
  if (total)
    *total = task ? task->probe_total : 0;
  if (etag)
    *etag = task ? task->probe_etag : NULL;
}

static void wake_cb(uv_async_t *wake) {
  gm_runtime *runtime = wake->data;
  uv_mutex_lock(&runtime->mutex);
  gm_task *pending = runtime->pending;
  runtime->pending = NULL;
  int stopping = runtime->stopping;
  uv_mutex_unlock(&runtime->mutex);
  while (pending) {
    gm_task *task = pending;
    pending = pending->next;
    task->next = runtime->active;
    runtime->active = task;
    if (stopping ||
        atomic_load_explicit(&task->cancelled, memory_order_acquire)) {
      complete(task, CURLE_ABORTED_BY_CALLBACK, 0);
    } else if (task->post_body ? gm_http_post_youtube(
                                     runtime->http, task->url, task->post_body,
                                     task->visitor, task->timeout_ms, collect,
                                     transport_done, task, &task->request)
               : task->probe
                   ? gm_http_probe(runtime->http, task->url, task->timeout_ms,
                                   probe_done, task, &task->request)
               : task->etag
                   ? gm_http_get_range_validated(
                         runtime->http, task->url, task->timeout_ms,
                         task->range_offset, task->range_length, task->etag,
                         collect, transport_done, task, &task->request)
               : task->ranged
                   ? gm_http_get_range(runtime->http, task->url,
                                       task->timeout_ms, task->range_offset,
                                       task->range_length, collect,
                                       transport_done, task, &task->request)
                   : gm_http_get(runtime->http, task->url, task->timeout_ms,
                                 collect, transport_done, task,
                                 &task->request)) {
      complete(task, CURLE_FAILED_INIT, 0);
    }
  }
  gm_task *task = runtime->active;
  while (task) {
    gm_task *next = task->next;
    if (stopping ||
        atomic_load_explicit(&task->cancelled, memory_order_acquire))
      gm_http_cancel(task->request);
    else if (task->stream) {
      uv_mutex_lock(&task->stream_mutex);
      int resume =
          task->paused && task->paused_needed <= task->capacity - task->length;
      if (resume)
        task->paused = 0;
      uv_mutex_unlock(&task->stream_mutex);
      if (resume && gm_http_resume(task->request))
        gm_http_cancel(task->request);
    }
    task = next;
  }
  if (stopping) {
    gm_http_close(runtime->http, NULL, NULL);
    uv_close((uv_handle_t *)&runtime->wake, NULL);
  }
}

static void thread_main(void *arg) {
  gm_runtime *runtime = arg;
  int loop_ready = uv_loop_init(&runtime->loop) == 0;
  int async_ready = 0;
  if (loop_ready &&
      uv_async_init(&runtime->loop, &runtime->wake, wake_cb) == 0) {
    async_ready = 1;
    runtime->wake.data = runtime;
    if (gm_http_create(&runtime->loop, runtime->allow_private, &runtime->http))
      runtime->failed = 1;
  } else {
    runtime->failed = 1;
  }
  uv_mutex_lock(&runtime->mutex);
  runtime->ready = 1;
  uv_cond_signal(&runtime->ready_cond);
  uv_mutex_unlock(&runtime->mutex);
  if (runtime->failed && async_ready)
    uv_close((uv_handle_t *)&runtime->wake, NULL);
  if (loop_ready) {
    uv_run(&runtime->loop, UV_RUN_DEFAULT);
    uv_loop_close(&runtime->loop);
  }
}

int gm_runtime_create(int allow_private, gm_runtime **out) {
  if (!out)
    return -1;
  *out = NULL;
  gm_runtime *runtime = calloc(1, sizeof(*runtime));
  if (!runtime)
    return -1;
  atomic_init(&runtime->refs, 1);
  runtime->allow_private = allow_private;
  if (uv_mutex_init(&runtime->mutex)) {
    free(runtime);
    return -1;
  }
  if (uv_cond_init(&runtime->ready_cond)) {
    uv_mutex_destroy(&runtime->mutex);
    free(runtime);
    return -1;
  }
  if (uv_thread_create(&runtime->thread, thread_main, runtime)) {
    gm_runtime_release(runtime);
    return -1;
  }
  uv_mutex_lock(&runtime->mutex);
  while (!runtime->ready)
    uv_cond_wait(&runtime->ready_cond, &runtime->mutex);
  int failed = runtime->failed;
  uv_mutex_unlock(&runtime->mutex);
  if (failed) {
    uv_thread_join(&runtime->thread);
    gm_runtime_release(runtime);
    return -1;
  }
  *out = runtime;
  return 0;
}

static int submit(gm_runtime *runtime, const char *url, long timeout_ms,
                  size_t max_bytes, gm_task_done_fn done, void *user,
                  int stream, int ranged, uint64_t offset, uint64_t length,
                  const char *etag, int probe, const char *post_body,
                  const char *visitor, gm_task **out) {
  if (out)
    *out = NULL;
  if (!runtime || !url || (!stream && !done) || !out || timeout_ms < 0 ||
      (stream && max_bytes < CURL_MAX_WRITE_SIZE) ||
      (ranged && (!length || offset > UINT64_MAX - length ||
                  (!stream && length > max_bytes))) ||
      (etag && (!ranged || !gm_http_strong_etag_valid(etag))))
    return -1;
  size_t len = strlen(url);
  if (len == SIZE_MAX)
    return -1;
  gm_task *task = calloc(1, sizeof(*task));
  if (!task)
    return -1;
  task->url = malloc(len + 1);
  if (!task->url) {
    free(task);
    return -1;
  }
  memcpy(task->url, url, len + 1);
  if (etag) {
    size_t etag_length = strlen(etag);
    task->etag = malloc(etag_length + 1);
    if (!task->etag) {
      free(task->url);
      free(task);
      return -1;
    }
    memcpy(task->etag, etag, etag_length + 1);
  }
  if (stream) {
    task->bytes = malloc(max_bytes);
    if (!task->bytes || uv_mutex_init(&task->stream_mutex)) {
      free(task->bytes);
      free(task->url);
      free(task->etag);
      free(task);
      return -1;
    }
    if (uv_cond_init(&task->stream_cond)) {
      uv_mutex_destroy(&task->stream_mutex);
      free(task->bytes);
      free(task->url);
      free(task->etag);
      free(task);
      return -1;
    }
    task->stream = 1;
    task->capacity = max_bytes;
  }
  if (post_body) {
    size_t body_len = strlen(post_body),
           visitor_len = visitor ? strlen(visitor) : 0;
    if (body_len > 16384 || visitor_len > 512)
      goto post_failed;
    task->post_body = malloc(body_len + 1);
    task->visitor = malloc(visitor_len + 1);
    if (!task->post_body || !task->visitor)
      goto post_failed;
    memcpy(task->post_body, post_body, body_len + 1);
    if (visitor)
      memcpy(task->visitor, visitor, visitor_len + 1);
    else
      task->visitor[0] = '\0';
  }
  atomic_init(&task->refs, 2);
  atomic_init(&task->cancelled, 0);
  atomic_fetch_add_explicit(&runtime->refs, 1, memory_order_relaxed);
  task->runtime = runtime;
  task->timeout_ms = timeout_ms;
  task->ranged = ranged;
  task->probe = probe;
  task->range_offset = offset;
  task->range_length = length;
  task->max_bytes = max_bytes;
  task->done = done;
  task->user = user;
  uv_mutex_lock(&runtime->mutex);
  if (runtime->stopping) {
    uv_mutex_unlock(&runtime->mutex);
    gm_task_release(task);
    gm_task_release(task);
    return -1;
  }
  task->next = runtime->pending;
  runtime->pending = task;
  *out = task;
  uv_async_send(&runtime->wake);
  uv_mutex_unlock(&runtime->mutex);
  return 0;
post_failed:
  if (task->stream) {
    uv_cond_destroy(&task->stream_cond);
    uv_mutex_destroy(&task->stream_mutex);
  }
  free(task->bytes);
  free(task->url);
  free(task->etag);
  free(task->post_body);
  free(task->visitor);
  free(task);
  return -1;
}

int gm_runtime_get(gm_runtime *runtime, const char *url, long timeout_ms,
                   size_t max_bytes, gm_task_done_fn done, void *user,
                   gm_task **out) {
  return submit(runtime, url, timeout_ms, max_bytes, done, user, 0, 0, 0, 0,
                NULL, 0, NULL, NULL, out);
}

int gm_runtime_get_range(gm_runtime *runtime, const char *url, long timeout_ms,
                         size_t max_bytes, uint64_t offset, uint64_t length,
                         gm_task_done_fn done, void *user, gm_task **out) {
  return submit(runtime, url, timeout_ms, max_bytes, done, user, 0, 1, offset,
                length, NULL, 0, NULL, NULL, out);
}

int gm_runtime_probe(gm_runtime *runtime, const char *url, long timeout_ms,
                     gm_task_done_fn done, void *user, gm_task **out) {
  return submit(runtime, url, timeout_ms, 1, done, user, 0, 0, 0, 0, NULL, 1,
                NULL, NULL, out);
}

int gm_runtime_open_stream(gm_runtime *runtime, const char *url,
                           long timeout_ms, size_t capacity, gm_stream **out) {
  return submit(runtime, url, timeout_ms, capacity, NULL, NULL, 1, 0, 0, 0,
                NULL, 0, NULL, NULL, out);
}

int gm_runtime_open_youtube_post(gm_runtime *runtime, const char *url,
                                 const char *body, const char *visitor,
                                 long timeout_ms, size_t capacity,
                                 gm_stream **out) {
  if (!body)
    return -1;
  return submit(runtime, url, timeout_ms, capacity, NULL, NULL, 1, 0, 0, 0,
                NULL, 0, body, visitor, out);
}

int gm_runtime_open_validated_range(gm_runtime *runtime, const char *url,
                                    long timeout_ms, size_t capacity,
                                    uint64_t offset, uint64_t length,
                                    const char *strong_etag, gm_stream **out) {
  if (!strong_etag) {
    if (out)
      *out = NULL;
    return -1;
  }
  return submit(runtime, url, timeout_ms, capacity, NULL, NULL, 1, 1, offset,
                length, strong_etag, 0, NULL, NULL, out);
}

int gm_stream_read(gm_stream *stream, void *buffer, size_t capacity,
                   size_t *read_count, CURLcode *error) {
  if (!stream || !stream->stream || !buffer || !capacity || !read_count ||
      !error)
    return -1;
  *read_count = 0;
  *error = CURLE_OK;
  uv_thread_t self = uv_thread_self();
  if (uv_thread_equal(&self, &stream->runtime->thread))
    return -1;
  gm_task_retain(stream);
  uv_mutex_lock(&stream->stream_mutex);
  while (!stream->length && !stream->finished)
    uv_cond_wait(&stream->stream_cond, &stream->stream_mutex);
  if (!stream->length) {
    *error = stream->stream_result;
    uv_mutex_unlock(&stream->stream_mutex);
    int result = *error == CURLE_OK ? 1 : -1;
    gm_task_release(stream);
    return result;
  }
  size_t count = stream->length < capacity ? stream->length : capacity;
  size_t first = stream->capacity - stream->read_pos;
  if (first > count)
    first = count;
  memcpy(buffer, stream->bytes + stream->read_pos, first);
  if (count > first)
    memcpy((unsigned char *)buffer + first, stream->bytes, count - first);
  stream->read_pos = (stream->read_pos + count) % stream->capacity;
  stream->length -= count;
  int wake = stream->paused &&
             stream->paused_needed <= stream->capacity - stream->length;
  uv_mutex_unlock(&stream->stream_mutex);
  *read_count = count;
  if (wake) {
    gm_runtime *runtime = stream->runtime;
    uv_mutex_lock(&runtime->mutex);
    if (!runtime->stopping)
      uv_async_send(&runtime->wake);
    uv_mutex_unlock(&runtime->mutex);
  }
  gm_task_release(stream);
  return 0;
}

void gm_stream_close(gm_stream *stream) {
  if (stream) {
    gm_task_cancel(stream);
    gm_task_release(stream);
  }
}

int gm_runtime_close(gm_runtime *runtime) {
  if (!runtime)
    return -1;
  uv_thread_t self = uv_thread_self();
  if (uv_thread_equal(&self, &runtime->thread))
    return -1;
  uv_mutex_lock(&runtime->mutex);
  if (runtime->stopping) {
    uv_mutex_unlock(&runtime->mutex);
    return -1;
  }
  runtime->stopping = 1;
  uv_async_send(&runtime->wake);
  uv_mutex_unlock(&runtime->mutex);
  uv_thread_join(&runtime->thread);
  gm_runtime_release(runtime);
  return 0;
}

int gm_runtime_is_loop_thread(gm_runtime *runtime) {
  if (!runtime)
    return 0;
  uv_thread_t self = uv_thread_self();
  return uv_thread_equal(&self, &runtime->thread);
}
