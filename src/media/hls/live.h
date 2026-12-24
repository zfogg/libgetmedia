#ifndef GETMEDIA_INTERNAL_HLS_LIVE_H
#define GETMEDIA_INTERNAL_HLS_LIVE_H

#include "../../runtime/runtime.h"
#include "playlist.h"
#include <getmedia/stream.h>

typedef struct gm_hls_live gm_hls_live;

getmedia_stream_status gm_hls_live_create(gm_runtime *runtime, const char *url,
                                          const getmedia_hls_playlist *initial,
                                          uint32_t timeout_ms,
                                          uint32_t parallelism,
                                          size_t max_segment_bytes,
                                          gm_hls_live **out);

getmedia_stream_status gm_hls_live_read(gm_hls_live *live, void *buffer,
                                        size_t size, size_t *count);

void gm_hls_live_cancel(gm_hls_live *live);

void gm_hls_live_close(gm_hls_live *live);

#endif
