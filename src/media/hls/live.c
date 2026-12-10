#include "live.h"
#include "download.h"
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <uv.h>

enum { MAX_PLAYLIST_BYTES = 1024 * 1024, MAX_SEGMENTS = 10000 };

struct gm_hls_live {
  gm_runtime *runtime;
  uv_mutex_t mutex;
  uv_cond_t changed;
  gm_hls_download *download;
  gm_stream *fetch;
  char *url, *map_uri;
  uint64_t next_sequence, map_offset, map_length, reload_ns;
  uint32_t timeout_ms, parallelism;
  size_t max_segment_bytes;
  int cancelled, ended, have_map, initialized, sequence_initialized;
};

static getmedia_stream_status parse_status(getmedia_hls_status status) {
  switch (status) {
  case GETMEDIA_HLS_INVALID:
    return GETMEDIA_STREAM_INVALID_ARGUMENT;
  case GETMEDIA_HLS_UNSUPPORTED:
    return GETMEDIA_STREAM_UNSUPPORTED;
  case GETMEDIA_HLS_LIMIT:
    return GETMEDIA_STREAM_LIMIT_EXCEEDED;
  default:
    return GETMEDIA_STREAM_INTERNAL_ERROR;
  }
}

/* The playlist is borrowed only until the bounded scheduler copies its URLs. */
static getmedia_stream_status schedule(gm_hls_live *live,
                                       const getmedia_hls_playlist *playlist) {
  if (!playlist->has_media_sequence)
    return GETMEDIA_STREAM_UNSUPPORTED;
  size_t media_count = 0;
  const getmedia_hls_segment *map = NULL;
  for (size_t i = 0; i < playlist->count; ++i) {
    const getmedia_hls_segment *s = &playlist->segments[i];
    if (s->discontinuity)
      return GETMEDIA_STREAM_UNSUPPORTED;
    if (s->initialization) {
      if (media_count)
        return GETMEDIA_STREAM_UNSUPPORTED;
      if (map &&
          (strcmp(map->uri, s->uri) || map->range_offset != s->range_offset ||
           map->range_length != s->range_length))
        return GETMEDIA_STREAM_UNSUPPORTED;
      map = s;
    } else {
      ++media_count;
    }
  }
  if (playlist->media_sequence > UINT64_MAX - media_count)
    return GETMEDIA_STREAM_INVALID_ARGUMENT;
  uint64_t first = playlist->media_sequence;
  uint64_t end = first + media_count;
  if (!live->sequence_initialized) {
    live->next_sequence = first;
    live->sequence_initialized = 1;
  }
  if (first > live->next_sequence)
    return GETMEDIA_STREAM_NETWORK_ERROR; /* Playlist skipped unseen media. */
  if (playlist->end_list && end < live->next_sequence)
    return GETMEDIA_STREAM_NETWORK_ERROR;
  if (live->initialized && ((map != NULL) != live->have_map ||
                            (map && (strcmp(map->uri, live->map_uri) ||
                                     map->range_offset != live->map_offset ||
                                     map->range_length != live->map_length))))
    return GETMEDIA_STREAM_UNSUPPORTED;

  uint64_t difference =
      live->next_sequence > first ? live->next_sequence - first : 0;
  size_t skip = difference > media_count ? media_count : (size_t)difference;
  size_t new_count = media_count - skip;
  getmedia_hls_segment *selected = NULL;
  if (new_count) {
    selected = calloc(new_count + (!live->initialized && map ? 1 : 0),
                      sizeof(*selected));
    if (!selected)
      return GETMEDIA_STREAM_INTERNAL_ERROR;
    size_t used = 0, seen = 0;
    for (size_t i = 0; i < playlist->count; ++i) {
      const getmedia_hls_segment *s = &playlist->segments[i];
      if (s->initialization) {
        if (!live->initialized && !used)
          selected[used++] = *s;
      } else if (seen++ >= skip) {
        selected[used++] = *s;
      }
    }
    getmedia_hls_playlist batch = {
        .segments = selected, .count = used, .end_list = 1};
    gm_hls_download *download = NULL;
    getmedia_hls_status result = gm_hls_download_create(
        live->runtime, live->url, &batch, live->parallelism,
        live->max_segment_bytes, (long)live->timeout_ms, &download);
    free(selected);
    if (result != GETMEDIA_HLS_OK)
      return parse_status(result);
    uv_mutex_lock(&live->mutex);
    if (live->cancelled || gm_runtime_is_stopping(live->runtime)) {
      uv_mutex_unlock(&live->mutex);
      gm_hls_download_close(download);
      return GETMEDIA_STREAM_CANCELLED;
    }
    live->download = download;
    uv_mutex_unlock(&live->mutex);
    live->next_sequence = end;
    if (!live->initialized && map) {
      live->map_uri = malloc(strlen(map->uri) + 1);
      if (!live->map_uri)
        return GETMEDIA_STREAM_INTERNAL_ERROR;
      memcpy(live->map_uri, map->uri, strlen(map->uri) + 1);
      live->map_offset = map->range_offset;
      live->map_length = map->range_length;
      live->have_map = 1;
    }
    live->initialized = 1;
  }
  live->ended = playlist->end_list && end <= live->next_sequence;
  double delay = playlist->target_duration * 0.5;
  if (delay < 0.1)
    delay = 0.1;
  if (delay > 30)
    delay = 30;
  live->reload_ns = (uint64_t)(delay * 1000000000.0);
  return GETMEDIA_STREAM_OK;
}

static getmedia_stream_status
fetch_playlist(gm_hls_live *live, unsigned char **output, size_t *length) {
  unsigned char *data = malloc(MAX_PLAYLIST_BYTES + 1);
  if (!data)
    return GETMEDIA_STREAM_INTERNAL_ERROR;
  gm_stream *stream = NULL;
  if (gm_runtime_open_stream(live->runtime, live->url, (long)live->timeout_ms,
                             16384, &stream)) {
    free(data);
    return gm_runtime_is_stopping(live->runtime)
               ? GETMEDIA_STREAM_CANCELLED
               : GETMEDIA_STREAM_INTERNAL_ERROR;
  }
  uv_mutex_lock(&live->mutex);
  if (live->cancelled)
    gm_task_cancel((gm_task *)stream);
  live->fetch = stream;
  uv_mutex_unlock(&live->mutex);
  size_t used = 0, count = 0;
  CURLcode error = CURLE_OK;
  int result = 0;
  while (used <= MAX_PLAYLIST_BYTES &&
         (result =
              gm_stream_read(stream, data + used, MAX_PLAYLIST_BYTES + 1 - used,
                             &count, &error)) == 0)
    used += count;
  uv_mutex_lock(&live->mutex);
  live->fetch = NULL;
  int cancelled = live->cancelled;
  uv_mutex_unlock(&live->mutex);
  gm_stream_close(stream);
  if (cancelled || gm_runtime_is_stopping(live->runtime)) {
    free(data);
    return GETMEDIA_STREAM_CANCELLED;
  }
  if (used > MAX_PLAYLIST_BYTES) {
    free(data);
    return GETMEDIA_STREAM_LIMIT_EXCEEDED;
  }
  if (result != 1) {
    free(data);
    return error == CURLE_OPERATION_TIMEDOUT ? GETMEDIA_STREAM_TIMEOUT
                                             : GETMEDIA_STREAM_NETWORK_ERROR;
  }
  *output = data;
  *length = used;
  return GETMEDIA_STREAM_OK;
}

getmedia_stream_status gm_hls_live_create(gm_runtime *runtime, const char *url,
                                          const getmedia_hls_playlist *initial,
                                          uint32_t timeout_ms,
                                          uint32_t parallelism,
                                          size_t max_segment_bytes,
                                          gm_hls_live **out) {
  *out = NULL;
  gm_hls_live *live = calloc(1, sizeof(*live));
  if (!live)
    return GETMEDIA_STREAM_INTERNAL_ERROR;
  live->url = malloc(strlen(url) + 1);
  if (!live->url || uv_mutex_init(&live->mutex)) {
    free(live->url);
    free(live);
    return GETMEDIA_STREAM_INTERNAL_ERROR;
  }
  if (uv_cond_init(&live->changed)) {
    uv_mutex_destroy(&live->mutex);
    free(live->url);
    free(live);
    return GETMEDIA_STREAM_INTERNAL_ERROR;
  }
  memcpy(live->url, url, strlen(url) + 1);
  live->runtime = runtime;
  gm_runtime_retain(runtime);
  live->timeout_ms = timeout_ms;
  live->parallelism = parallelism;
  live->max_segment_bytes = max_segment_bytes;
  getmedia_stream_status status = schedule(live, initial);
  if (status != GETMEDIA_STREAM_OK) {
    gm_hls_live_close(live);
    return status;
  }
  *out = live;
  return GETMEDIA_STREAM_OK;
}

getmedia_stream_status gm_hls_live_read(gm_hls_live *live, void *buffer,
                                        size_t size, size_t *count) {
  *count = 0;
  for (;;) {
    uv_mutex_lock(&live->mutex);
    int cancelled = live->cancelled;
    gm_hls_download *download = live->download;
    uv_mutex_unlock(&live->mutex);
    if (cancelled || gm_runtime_is_stopping(live->runtime))
      return GETMEDIA_STREAM_CANCELLED;
    if (download) {
      CURLcode error = CURLE_OK;
      int result = gm_hls_download_read(download, buffer, size, count, &error);
      if (result == 0)
        return GETMEDIA_STREAM_OK;
      if (result < 0)
        return error == CURLE_ABORTED_BY_CALLBACK ? GETMEDIA_STREAM_CANCELLED
               : error == CURLE_OPERATION_TIMEDOUT
                   ? GETMEDIA_STREAM_TIMEOUT
                   : GETMEDIA_STREAM_NETWORK_ERROR;
      uv_mutex_lock(&live->mutex);
      live->download = NULL;
      uv_mutex_unlock(&live->mutex);
      gm_hls_download_close(download);
    }
    if (live->ended)
      return GETMEDIA_STREAM_EOF;
    uint64_t deadline = uv_hrtime() + live->reload_ns;
    uv_mutex_lock(&live->mutex);
    while (!live->cancelled && !gm_runtime_is_stopping(live->runtime)) {
      uint64_t now = uv_hrtime();
      if (now >= deadline)
        break;
      uint64_t interval = deadline - now;
      if (interval > 100000000)
        interval = 100000000;
      (void)uv_cond_timedwait(&live->changed, &live->mutex, interval);
    }
    cancelled = live->cancelled;
    uv_mutex_unlock(&live->mutex);
    if (cancelled || gm_runtime_is_stopping(live->runtime))
      return GETMEDIA_STREAM_CANCELLED;
    unsigned char *data = NULL;
    size_t length = 0;
    getmedia_stream_status status = fetch_playlist(live, &data, &length);
    if (status != GETMEDIA_STREAM_OK)
      return status;
    getmedia_hls_playlist *playlist = NULL;
    getmedia_hls_status parsed =
        getmedia_hls_parse((const char *)data, length, MAX_SEGMENTS, &playlist);
    free(data);
    if (parsed != GETMEDIA_HLS_OK)
      return parse_status(parsed);
    status = schedule(live, playlist);
    getmedia_hls_playlist_free(playlist);
    if (status != GETMEDIA_STREAM_OK)
      return status;
  }
}

void gm_hls_live_cancel(gm_hls_live *live) {
  if (!live)
    return;
  uv_mutex_lock(&live->mutex);
  live->cancelled = 1;
  if (live->fetch)
    gm_task_cancel((gm_task *)live->fetch);
  if (live->download)
    gm_hls_download_cancel(live->download);
  uv_cond_broadcast(&live->changed);
  uv_mutex_unlock(&live->mutex);
}

void gm_hls_live_close(gm_hls_live *live) {
  if (!live)
    return;
  gm_hls_live_cancel(live);
  gm_hls_download_close(live->download);
  gm_runtime_release(live->runtime);
  uv_cond_destroy(&live->changed);
  uv_mutex_destroy(&live->mutex);
  free(live->map_uri);
  free(live->url);
  free(live);
}
