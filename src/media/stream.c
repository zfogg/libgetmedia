#include "../runtime/runtime.h"
#include "context.h"
#include "dash/manifest.h"
#include "hls/download.h"
#include "hls/live.h"
#include <getmedia/stream.h>
#include <limits.h>
#include <stdatomic.h>
#include <stddef.h>
#include <stdlib.h>

struct getmedia_hls_stream {
  atomic_uint refs;
  gm_hls_download *download;
  gm_hls_live *live;
};

static getmedia_stream_status transport_status(CURLcode error) {
  switch (error) {
  case CURLE_ABORTED_BY_CALLBACK:
    return GETMEDIA_STREAM_CANCELLED;
  case CURLE_OPERATION_TIMEDOUT:
    return GETMEDIA_STREAM_TIMEOUT;
  case CURLE_OK:
    return GETMEDIA_STREAM_INTERNAL_ERROR;
  default:
    return GETMEDIA_STREAM_NETWORK_ERROR;
  }
}

void getmedia_context_options_init(getmedia_context_options *options) {
  if (options) {
    options->struct_size = sizeof(*options);
    options->allow_private_network = 0;
  }
}

getmedia_stream_status
getmedia_context_create(const getmedia_context_options *options,
                        getmedia_context **out) {
  if (!out)
    return GETMEDIA_STREAM_INVALID_ARGUMENT;
  *out = NULL;
  if (!options || options->struct_size < sizeof(*options) ||
      options->allow_private_network > 1)
    return GETMEDIA_STREAM_INVALID_ARGUMENT;
  getmedia_context *context = calloc(1, sizeof(*context));
  if (!context)
    return GETMEDIA_STREAM_INTERNAL_ERROR;
  if (gm_runtime_create((int)options->allow_private_network,
                        &context->runtime)) {
    free(context);
    return GETMEDIA_STREAM_INTERNAL_ERROR;
  }
  *out = context;
  return GETMEDIA_STREAM_OK;
}

void getmedia_context_close(getmedia_context *context) {
  if (context && !gm_runtime_close(context->runtime))
    free(context);
}

getmedia_stream_status getmedia_stream_open_url(getmedia_context *context,
                                                const char *url,
                                                uint32_t timeout_ms,
                                                size_t capacity,
                                                getmedia_stream **out) {
  if (!out)
    return GETMEDIA_STREAM_INVALID_ARGUMENT;
  *out = NULL;
  if (!context || !url || !*url || capacity < 16384 ||
      (uint64_t)timeout_ms > (uint64_t)LONG_MAX)
    return GETMEDIA_STREAM_INVALID_ARGUMENT;
  gm_stream *stream = NULL;
  if (gm_runtime_open_stream(context->runtime, url, (long)timeout_ms, capacity,
                             &stream))
    return GETMEDIA_STREAM_INTERNAL_ERROR;
  *out = (getmedia_stream *)stream;
  return GETMEDIA_STREAM_OK;
}

getmedia_stream_status getmedia_stream_read(getmedia_stream *stream,
                                            void *buffer, size_t capacity,
                                            size_t *read_count) {
  if (!stream || !buffer || !capacity || !read_count)
    return GETMEDIA_STREAM_INVALID_ARGUMENT;
  CURLcode error = CURLE_OK;
  int result =
      gm_stream_read((gm_stream *)stream, buffer, capacity, read_count, &error);
  if (result == 0)
    return GETMEDIA_STREAM_OK;
  if (result == 1)
    return GETMEDIA_STREAM_EOF;
  return transport_status(error);
}

void getmedia_stream_retain(getmedia_stream *stream) {
  gm_task_retain((gm_task *)stream);
}

void getmedia_stream_release(getmedia_stream *stream) {
  gm_task_release((gm_task *)stream);
}

void getmedia_stream_close(getmedia_stream *stream) {
  gm_stream_close((gm_stream *)stream);
}

enum { MAX_PLAYLIST_BYTES = 1024 * 1024, MAX_SEGMENTS = 10000 };

static getmedia_stream_status
fetch_with_limit(getmedia_context *context, const char *url,
                 uint32_t timeout_ms, size_t limit, const char *post_body,
                 const char *visitor, unsigned char **output, size_t *size) {
  if (!output || !size)
    return GETMEDIA_STREAM_INVALID_ARGUMENT;
  *output = NULL;
  *size = 0;
  if (!limit || limit > 8 * 1024 * 1024)
    return GETMEDIA_STREAM_INVALID_ARGUMENT;
  unsigned char *data = malloc(limit + 1);
  if (!data)
    return GETMEDIA_STREAM_INTERNAL_ERROR;
  gm_stream *input = NULL;
  if (post_body ? gm_runtime_open_youtube_post(context->runtime, url, post_body,
                                               visitor, (long)timeout_ms, 16384,
                                               &input)
                : gm_runtime_open_stream(context->runtime, url,
                                         (long)timeout_ms, 16384, &input)) {
    free(data);
    return GETMEDIA_STREAM_INTERNAL_ERROR;
  }
  size_t length = 0, count = 0;
  CURLcode error = CURLE_OK;
  int result = 0;
  while (length <= limit &&
         (result = gm_stream_read(input, data + length, limit + 1 - length,
                                  &count, &error)) == 0)
    length += count;
  gm_stream_close(input);
  if (length > limit) {
    free(data);
    return GETMEDIA_STREAM_LIMIT_EXCEEDED;
  }
  if (result != 1) {
    free(data);
    return transport_status(error);
  }
  *output = data;
  *size = length;
  return GETMEDIA_STREAM_OK;
}

getmedia_stream_status gm_fetch_with_limit(getmedia_context *context,
                                           const char *url, uint32_t timeout_ms,
                                           size_t limit, unsigned char **output,
                                           size_t *size) {
  return fetch_with_limit(context, url, timeout_ms, limit, NULL, NULL, output,
                          size);
}

getmedia_stream_status gm_fetch_youtube_post(getmedia_context *context,
                                             const char *url, const char *body,
                                             const char *visitor,
                                             uint32_t timeout_ms, size_t limit,
                                             unsigned char **output,
                                             size_t *size) {
  return fetch_with_limit(context, url, timeout_ms, limit, body, visitor,
                          output, size);
}

getmedia_stream_status gm_fetch_bounded(getmedia_context *context,
                                        const char *url, uint32_t timeout_ms,
                                        unsigned char **output, size_t *size) {
  return gm_fetch_with_limit(context, url, timeout_ms, MAX_PLAYLIST_BYTES,
                             output, size);
}

static getmedia_stream_status
segmented_stream_open(getmedia_context *context, const char *url,
                      uint32_t timeout_ms, uint32_t parallelism,
                      size_t max_segment_bytes, const char *representation_id,
                      int dash, getmedia_hls_stream **out) {
  if (!out)
    return GETMEDIA_STREAM_INVALID_ARGUMENT;
  *out = NULL;
  if (!context || !url || !*url || !parallelism || parallelism > 32 ||
      !max_segment_bytes || max_segment_bytes > SIZE_MAX / parallelism ||
      (uint64_t)timeout_ms > (uint64_t)LONG_MAX ||
      gm_runtime_is_loop_thread(context->runtime))
    return GETMEDIA_STREAM_INVALID_ARGUMENT;
  unsigned char *data = NULL;
  size_t length = 0;
  getmedia_stream_status fetched =
      gm_fetch_bounded(context, url, timeout_ms, &data, &length);
  if (fetched != GETMEDIA_STREAM_OK)
    return fetched;
  char *variant_url = NULL;
  const char *base_url = url;
  getmedia_hls_playlist *playlist = NULL;
  getmedia_hls_status parsed =
      dash ? gm_dash_parse((const char *)data, length, url, representation_id,
                           MAX_SEGMENTS, &playlist)
           : getmedia_hls_parse((const char *)data, length, MAX_SEGMENTS,
                                &playlist);
  if (!dash && parsed == GETMEDIA_HLS_UNSUPPORTED) {
    int is_master = 0;
    char *variant = NULL;
    getmedia_hls_status master =
        gm_hls_select_master((const char *)data, length, &is_master, &variant);
    if (is_master && master == GETMEDIA_HLS_OK) {
      CURLU *parsed_url = curl_url();
      if (!parsed_url || curl_url_set(parsed_url, CURLUPART_URL, url, 0) ||
          curl_url_set(parsed_url, CURLUPART_URL, variant, 0) ||
          curl_url_get(parsed_url, CURLUPART_URL, &variant_url, 0)) {
        curl_url_cleanup(parsed_url);
        free(variant);
        free(data);
        return GETMEDIA_STREAM_INVALID_ARGUMENT;
      }
      curl_url_cleanup(parsed_url);
      free(variant);
      free(data);
      data = NULL;
      base_url = variant_url;
      fetched = gm_fetch_bounded(context, base_url, timeout_ms, &data, &length);
      if (fetched != GETMEDIA_STREAM_OK) {
        curl_free(variant_url);
        return fetched;
      }
      parsed = getmedia_hls_parse((const char *)data, length, MAX_SEGMENTS,
                                  &playlist);
    } else if (is_master) {
      parsed = master;
    }
  }
  free(data);
  if (parsed != GETMEDIA_HLS_OK) {
    curl_free(variant_url);
    if (parsed == GETMEDIA_HLS_UNSUPPORTED)
      return GETMEDIA_STREAM_UNSUPPORTED;
    if (parsed == GETMEDIA_HLS_LIMIT)
      return GETMEDIA_STREAM_LIMIT_EXCEEDED;
    if (parsed == GETMEDIA_HLS_INVALID)
      return GETMEDIA_STREAM_INVALID_ARGUMENT;
    return GETMEDIA_STREAM_INTERNAL_ERROR;
  }
  getmedia_hls_stream *stream = calloc(1, sizeof(*stream));
  if (!stream) {
    getmedia_hls_playlist_free(playlist);
    curl_free(variant_url);
    return GETMEDIA_STREAM_INTERNAL_ERROR;
  }
  getmedia_stream_status live_status = GETMEDIA_STREAM_OK;
  if (!dash && !playlist->end_list)
    live_status =
        gm_hls_live_create(context->runtime, base_url, playlist, timeout_ms,
                           parallelism, max_segment_bytes, &stream->live);
  else
    parsed = gm_hls_download_create(context->runtime, base_url, playlist,
                                    parallelism, max_segment_bytes,
                                    (long)timeout_ms, &stream->download);
  curl_free(variant_url);
  getmedia_hls_playlist_free(playlist);
  if (live_status != GETMEDIA_STREAM_OK) {
    free(stream);
    return live_status;
  }
  if (parsed != GETMEDIA_HLS_OK) {
    free(stream);
    if (parsed == GETMEDIA_HLS_UNSUPPORTED)
      return GETMEDIA_STREAM_UNSUPPORTED;
    if (parsed == GETMEDIA_HLS_LIMIT)
      return GETMEDIA_STREAM_LIMIT_EXCEEDED;
    if (parsed == GETMEDIA_HLS_INVALID)
      return GETMEDIA_STREAM_INVALID_ARGUMENT;
    return GETMEDIA_STREAM_INTERNAL_ERROR;
  }
  atomic_init(&stream->refs, 1);
  *out = stream;
  return GETMEDIA_STREAM_OK;
}

getmedia_stream_status getmedia_hls_stream_open_url(
    getmedia_context *context, const char *url, uint32_t timeout_ms,
    uint32_t parallelism, size_t max_segment_bytes, getmedia_hls_stream **out) {
  return segmented_stream_open(context, url, timeout_ms, parallelism,
                               max_segment_bytes, NULL, 0, out);
}

getmedia_stream_status getmedia_dash_stream_open_url(
    getmedia_context *context, const char *url, const char *representation_id,
    uint32_t timeout_ms, uint32_t parallelism, size_t max_segment_bytes,
    getmedia_dash_stream **out) {
  return segmented_stream_open(context, url, timeout_ms, parallelism,
                               max_segment_bytes, representation_id, 1, out);
}

getmedia_stream_status getmedia_hls_stream_read(getmedia_hls_stream *stream,
                                                void *buffer, size_t capacity,
                                                size_t *read_count) {
  if (!stream || !buffer || !capacity || !read_count)
    return GETMEDIA_STREAM_INVALID_ARGUMENT;
  getmedia_hls_stream_retain(stream);
  if (stream->live) {
    getmedia_stream_status status =
        gm_hls_live_read(stream->live, buffer, capacity, read_count);
    getmedia_hls_stream_release(stream);
    return status;
  }
  CURLcode error = CURLE_OK;
  int result = gm_hls_download_read(stream->download, buffer, capacity,
                                    read_count, &error);
  getmedia_hls_stream_release(stream);
  if (result == 0)
    return GETMEDIA_STREAM_OK;
  if (result == 1)
    return GETMEDIA_STREAM_EOF;
  return transport_status(error);
}

void getmedia_hls_stream_retain(getmedia_hls_stream *stream) {
  if (stream)
    atomic_fetch_add_explicit(&stream->refs, 1, memory_order_relaxed);
}

void getmedia_hls_stream_release(getmedia_hls_stream *stream) {
  if (stream &&
      atomic_fetch_sub_explicit(&stream->refs, 1, memory_order_acq_rel) == 1) {
    if (stream->live)
      gm_hls_live_close(stream->live);
    else
      gm_hls_download_close(stream->download);
    free(stream);
  }
}

void getmedia_hls_stream_close(getmedia_hls_stream *stream) {
  if (stream) {
    if (stream->live)
      gm_hls_live_cancel(stream->live);
    else
      gm_hls_download_cancel(stream->download);
    getmedia_hls_stream_release(stream);
  }
}

getmedia_stream_status getmedia_dash_stream_read(getmedia_dash_stream *stream,
                                                 void *buffer, size_t capacity,
                                                 size_t *read_count) {
  return getmedia_hls_stream_read(stream, buffer, capacity, read_count);
}

void getmedia_dash_stream_retain(getmedia_dash_stream *stream) {
  getmedia_hls_stream_retain(stream);
}

void getmedia_dash_stream_release(getmedia_dash_stream *stream) {
  getmedia_hls_stream_release(stream);
}

void getmedia_dash_stream_close(getmedia_dash_stream *stream) {
  getmedia_hls_stream_close(stream);
}
