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
  long timeout_ms;
  unsigned char *bytes;
  size_t length, capacity, max_bytes;
  gm_task_done_fn done;
  void *user;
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

static void runtime_release(gm_runtime *runtime) {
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
    free(task->bytes);
    free(task);
    runtime_release(runtime);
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
  task->done(task, code, status, task->bytes, task->length, task->user);
  gm_task_release(task);
}

static void transport_done(CURLcode code, long status, void *user) {
  complete(user, code, status);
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
    } else if (gm_http_get(runtime->http, task->url, task->timeout_ms, collect,
                           transport_done, task, &task->request)) {
      complete(task, CURLE_FAILED_INIT, 0);
    }
  }
  gm_task *task = runtime->active;
  while (task) {
    gm_task *next = task->next;
    if (stopping ||
        atomic_load_explicit(&task->cancelled, memory_order_acquire))
      gm_http_cancel(task->request);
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
    runtime_release(runtime);
    return -1;
  }
  uv_mutex_lock(&runtime->mutex);
  while (!runtime->ready)
    uv_cond_wait(&runtime->ready_cond, &runtime->mutex);
  int failed = runtime->failed;
  uv_mutex_unlock(&runtime->mutex);
  if (failed) {
    uv_thread_join(&runtime->thread);
    runtime_release(runtime);
    return -1;
  }
  *out = runtime;
  return 0;
}

int gm_runtime_get(gm_runtime *runtime, const char *url, long timeout_ms,
                   size_t max_bytes, gm_task_done_fn done, void *user,
                   gm_task **out) {
  if (out)
    *out = NULL;
  if (!runtime || !url || !done || !out || timeout_ms < 0)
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
  atomic_init(&task->refs, 2);
  atomic_init(&task->cancelled, 0);
  atomic_fetch_add_explicit(&runtime->refs, 1, memory_order_relaxed);
  task->runtime = runtime;
  task->timeout_ms = timeout_ms;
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
  runtime_release(runtime);
  return 0;
}
