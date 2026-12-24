#ifndef GETMEDIA_INTERNAL_CONTEXT_H
#define GETMEDIA_INTERNAL_CONTEXT_H

#include "../runtime/runtime.h"
#include <getmedia/stream.h>

struct getmedia_context {
  gm_runtime *runtime;
};

/* Fetch at most one MiB; on success caller owns *data. */
getmedia_stream_status gm_fetch_bounded(getmedia_context *context,
                                        const char *url, uint32_t timeout_ms,
                                        unsigned char **data, size_t *length);

getmedia_stream_status gm_fetch_with_limit(getmedia_context *context,
                                           const char *url, uint32_t timeout_ms,
                                           size_t limit, unsigned char **data,
                                           size_t *length);

getmedia_stream_status gm_fetch_youtube_post(getmedia_context *context,
                                             const char *url, const char *body,
                                             const char *visitor,
                                             uint32_t timeout_ms, size_t limit,
                                             unsigned char **data,
                                             size_t *length);

#endif
