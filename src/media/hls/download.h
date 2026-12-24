#ifndef GETMEDIA_INTERNAL_HLS_DOWNLOAD_H
#define GETMEDIA_INTERNAL_HLS_DOWNLOAD_H

#include "../../runtime/runtime.h"
#include "playlist.h"

typedef struct gm_hls_download gm_hls_download;

/* Create a bounded ordered VOD reader from an already parsed media playlist.
 * The playlist is borrowed only during this call. Live and discontinuous
 * playlists are rejected until their delivery semantics are implemented.
 * At most parallelism * max_segment_bytes of response data is retained. */
getmedia_hls_status
gm_hls_download_create(gm_runtime *runtime, const char *playlist_url,
                       const getmedia_hls_playlist *playlist,
                       size_t parallelism, size_t max_segment_bytes,
                       long timeout_ms, gm_hls_download **out);

/* Single-reader blocking API; 0=data, 1=EOF, -1=error. On failure error
 * contains the transport status. Buffered bytes precede any later error. */
int gm_hls_download_read(gm_hls_download *download, void *buffer, size_t size,
                         size_t *count, CURLcode *error);

/* Cancellation is cross-thread safe and wakes a blocked reader. close drains
 * callbacks; callers must join readers before close, and not close on the
 * runtime thread. */
void gm_hls_download_cancel(gm_hls_download *download);

void gm_hls_download_close(gm_hls_download *download);

#endif
