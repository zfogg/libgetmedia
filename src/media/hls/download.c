#include "download.h"
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <uv.h>

typedef struct segment {
  struct gm_hls_download *owner;
  char *url;
  gm_task *task;
  const unsigned char *bytes;
  size_t length;
  uint64_t range_offset, range_length;
  CURLcode result;
  int done;
} segment;

struct gm_hls_download {
  gm_runtime *runtime;
  uv_mutex_t mutex;
  uv_cond_t changed;
  segment *segments;
  size_t count, current, next, offset, active, parallelism, max_segment_bytes;
  long timeout_ms;
  int cancelled;
};

static void segment_done(gm_task *task, CURLcode result, long status,
                         const unsigned char *bytes, size_t length,
                         void *user) {
  (void)task;
  (void)status;
  segment *entry = user;
  gm_hls_download *download = entry->owner;
  uv_mutex_lock(&download->mutex);
  entry->result = result;
  entry->bytes = bytes;
  entry->length = length;
  entry->done = 1;
  --download->active;
  uv_cond_broadcast(&download->changed);
  uv_mutex_unlock(&download->mutex);
}

/* Must be called with the mutex held. A slot remains in the window until its
 * bytes are consumed, bounding both in-flight and completed response bodies. */
static void fill_window(gm_hls_download *download) {
  while (!download->cancelled && download->next < download->count &&
         download->next - download->current < download->parallelism) {
    segment *entry = &download->segments[download->next++];
    ++download->active;
    if (entry->range_length
            ? gm_runtime_get_range(
                  download->runtime, entry->url, download->timeout_ms,
                  download->max_segment_bytes, entry->range_offset,
                  entry->range_length, segment_done, entry, &entry->task)
            : gm_runtime_get(download->runtime, entry->url,
                             download->timeout_ms, download->max_segment_bytes,
                             segment_done, entry, &entry->task)) {
      --download->active;
      entry->result = CURLE_FAILED_INIT;
      entry->done = 1;
      uv_cond_broadcast(&download->changed);
    }
  }
}

getmedia_hls_status
gm_hls_download_create(gm_runtime *runtime, const char *playlist_url,
                       const getmedia_hls_playlist *playlist,
                       size_t parallelism, size_t max_segment_bytes,
                       long timeout_ms, gm_hls_download **out) {
  if (!out)
    return GETMEDIA_HLS_INVALID;
  *out = NULL;
  if (!runtime || !playlist_url || !playlist || !parallelism ||
      parallelism > 32 || !max_segment_bytes || timeout_ms < 0 ||
      max_segment_bytes > SIZE_MAX / parallelism ||
      playlist->count > SIZE_MAX / sizeof(segment))
    return GETMEDIA_HLS_INVALID;
  if (!playlist->end_list)
    return GETMEDIA_HLS_UNSUPPORTED;
  for (size_t i = 0; i < playlist->count; ++i)
    if (playlist->segments[i].discontinuity)
      return GETMEDIA_HLS_UNSUPPORTED;
    else if (playlist->segments[i].range_length > max_segment_bytes)
      return GETMEDIA_HLS_LIMIT;
  gm_hls_download *d = calloc(1, sizeof(*d));
  if (!d)
    return GETMEDIA_HLS_NOMEM;
  if (uv_mutex_init(&d->mutex)) {
    free(d);
    return GETMEDIA_HLS_NOMEM;
  }
  if (uv_cond_init(&d->changed)) {
    uv_mutex_destroy(&d->mutex);
    free(d);
    return GETMEDIA_HLS_NOMEM;
  }
  d->runtime = runtime;
  gm_runtime_retain(runtime);
  d->count = playlist->count;
  d->parallelism = parallelism;
  d->max_segment_bytes = max_segment_bytes;
  d->timeout_ms = timeout_ms;
  if (d->count && !(d->segments = calloc(d->count, sizeof(*d->segments)))) {
    gm_hls_download_close(d);
    return GETMEDIA_HLS_NOMEM;
  }
  for (size_t i = 0; i < d->count; ++i) {
    CURLU *url = curl_url();
    if (!url) {
      gm_hls_download_close(d);
      return GETMEDIA_HLS_NOMEM;
    }
    CURLUcode rc = curl_url_set(url, CURLUPART_URL, playlist_url, 0);
    if (!rc)
      rc = curl_url_set(url, CURLUPART_URL, playlist->segments[i].uri, 0);
    if (!rc)
      rc = curl_url_get(url, CURLUPART_URL, &d->segments[i].url, 0);
    curl_url_cleanup(url);
    if (rc) {
      gm_hls_download_close(d);
      return GETMEDIA_HLS_INVALID;
    }
    d->segments[i].owner = d;
    d->segments[i].range_offset = playlist->segments[i].range_offset;
    d->segments[i].range_length = playlist->segments[i].range_length;
  }
  uv_mutex_lock(&d->mutex);
  fill_window(d);
  uv_mutex_unlock(&d->mutex);
  *out = d;
  return GETMEDIA_HLS_OK;
}

int gm_hls_download_read(gm_hls_download *d, void *buffer, size_t size,
                         size_t *count, CURLcode *error) {
  if (!d || !buffer || !size || !count || !error ||
      gm_runtime_is_loop_thread(d->runtime))
    return -1;
  *count = 0;
  *error = CURLE_OK;
  uv_mutex_lock(&d->mutex);
  for (;;) {
    if (d->cancelled) {
      *error = CURLE_ABORTED_BY_CALLBACK;
      uv_mutex_unlock(&d->mutex);
      return -1;
    }
    if (d->current == d->count) {
      uv_mutex_unlock(&d->mutex);
      return 1;
    }
    segment *entry = &d->segments[d->current];
    while (!entry->done && !d->cancelled)
      uv_cond_wait(&d->changed, &d->mutex);
    if (d->cancelled)
      continue;
    if (entry->result != CURLE_OK) {
      *error = entry->result;
      uv_mutex_unlock(&d->mutex);
      return -1;
    }
    size_t available = entry->length - d->offset;
    if (available) {
      size_t n = available < size ? available : size;
      memcpy(buffer, entry->bytes + d->offset, n);
      d->offset += n;
      *count = n;
      uv_mutex_unlock(&d->mutex);
      return 0;
    }
    gm_task_release(entry->task);
    entry->task = NULL;
    ++d->current;
    d->offset = 0;
    fill_window(d);
  }
}

void gm_hls_download_cancel(gm_hls_download *d) {
  if (!d)
    return;
  uv_mutex_lock(&d->mutex);
  d->cancelled = 1;
  for (size_t i = d->current; i < d->next; ++i)
    if (d->segments[i].task && !d->segments[i].done)
      gm_task_cancel(d->segments[i].task);
  uv_cond_broadcast(&d->changed);
  uv_mutex_unlock(&d->mutex);
}

void gm_hls_download_close(gm_hls_download *d) {
  if (!d)
    return;
  gm_hls_download_cancel(d);
  uv_mutex_lock(&d->mutex);
  while (d->active)
    uv_cond_wait(&d->changed, &d->mutex);
  uv_mutex_unlock(&d->mutex);
  for (size_t i = 0; i < d->count; ++i) {
    if (d->segments) {
      gm_task_release(d->segments[i].task);
      curl_free(d->segments[i].url);
    }
  }
  free(d->segments);
  gm_runtime_release(d->runtime);
  uv_cond_destroy(&d->changed);
  uv_mutex_destroy(&d->mutex);
  free(d);
}
