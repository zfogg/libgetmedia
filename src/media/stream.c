#include "../runtime/runtime.h"
#include <getmedia/stream.h>
#include <limits.h>
#include <stddef.h>
#include <stdlib.h>

struct getmedia_context {
  gm_runtime *runtime;
};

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

void getmedia_stream_retain(getmedia_stream *stream) {
  gm_task_retain((gm_task *)stream);
}

void getmedia_stream_release(getmedia_stream *stream) {
  gm_task_release((gm_task *)stream);
}

void getmedia_stream_close(getmedia_stream *stream) {
  gm_stream_close((gm_stream *)stream);
}
