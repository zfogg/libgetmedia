#include "context.h"
#include <getmedia/download.h>
#include <limits.h>
#include <stdlib.h>
#include <string.h>

struct getmedia_seekable_stream {
  gm_runtime *runtime;
  gm_stream *current;
  char *url;
  char etag[1025];
  uint64_t size;
  uint64_t position;
  uint32_t timeout_ms;
  size_t capacity;
};

getmedia_stream_status
getmedia_seekable_stream_open_url(getmedia_context *context, const char *url,
                                  uint32_t timeout_ms, size_t capacity,
                                  getmedia_seekable_stream **out) {
  if (!out)
    return GETMEDIA_STREAM_INVALID_ARGUMENT;
  *out = NULL;
  if (!context || !url || !*url || capacity < 16384 ||
      (uint64_t)timeout_ms > (uint64_t)LONG_MAX ||
      gm_runtime_is_loop_thread(context->runtime))
    return GETMEDIA_STREAM_INVALID_ARGUMENT;
  getmedia_download_metadata metadata;
  getmedia_download_metadata_init(&metadata);
  getmedia_stream_status status =
      getmedia_download_probe(context, url, timeout_ms, &metadata);
  if (status != GETMEDIA_STREAM_OK)
    return status;
  getmedia_seekable_stream *stream = calloc(1, sizeof(*stream));
  if (!stream)
    return GETMEDIA_STREAM_INTERNAL_ERROR;
  stream->url = malloc(strlen(url) + 1);
  if (!stream->url) {
    free(stream);
    return GETMEDIA_STREAM_INTERNAL_ERROR;
  }
  memcpy(stream->url, url, strlen(url) + 1);
  memcpy(stream->etag, metadata.strong_etag, strlen(metadata.strong_etag) + 1);
  stream->size = metadata.total_bytes;
  stream->timeout_ms = timeout_ms;
  stream->capacity = capacity;
  stream->runtime = context->runtime;
  gm_runtime_retain(stream->runtime);
  status = getmedia_seekable_stream_seek(stream, 0);
  if (status != GETMEDIA_STREAM_OK) {
    getmedia_seekable_stream_close(stream);
    return status;
  }
  *out = stream;
  return GETMEDIA_STREAM_OK;
}

uint64_t getmedia_seekable_stream_size(const getmedia_seekable_stream *stream) {
  return stream ? stream->size : 0;
}

getmedia_stream_status
getmedia_seekable_stream_seek(getmedia_seekable_stream *stream,
                              uint64_t offset) {
  if (!stream || offset > stream->size ||
      gm_runtime_is_loop_thread(stream->runtime))
    return GETMEDIA_STREAM_INVALID_ARGUMENT;
  if (gm_runtime_is_stopping(stream->runtime))
    return GETMEDIA_STREAM_CANCELLED;
  gm_stream *next = NULL;
  if (offset < stream->size &&
      gm_runtime_open_validated_range(
          stream->runtime, stream->url, (long)stream->timeout_ms,
          stream->capacity, offset, stream->size - offset, stream->etag, &next))
    return gm_runtime_is_stopping(stream->runtime)
               ? GETMEDIA_STREAM_CANCELLED
               : GETMEDIA_STREAM_INTERNAL_ERROR;
  gm_stream_close(stream->current);
  stream->current = next;
  stream->position = offset;
  return GETMEDIA_STREAM_OK;
}

getmedia_stream_status
getmedia_seekable_stream_read(getmedia_seekable_stream *stream, void *buffer,
                              size_t capacity, size_t *read_count) {
  if (!stream || !buffer || !capacity || !read_count)
    return GETMEDIA_STREAM_INVALID_ARGUMENT;
  *read_count = 0;
  if (!stream->current)
    return gm_runtime_is_stopping(stream->runtime) ? GETMEDIA_STREAM_CANCELLED
                                                   : GETMEDIA_STREAM_EOF;
  getmedia_stream_status status = getmedia_stream_read(
      (getmedia_stream *)stream->current, buffer, capacity, read_count);
  if (status == GETMEDIA_STREAM_OK)
    stream->position += *read_count;
  return status;
}

void getmedia_seekable_stream_close(getmedia_seekable_stream *stream) {
  if (stream) {
    gm_stream_close(stream->current);
    gm_runtime_release(stream->runtime);
    free(stream->url);
    free(stream);
  }
}
