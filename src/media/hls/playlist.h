#ifndef GETMEDIA_INTERNAL_HLS_PLAYLIST_H
#define GETMEDIA_INTERNAL_HLS_PLAYLIST_H

#include <stddef.h>

/* Internal parser. Strings are owned by the playlist and are UTF-8 byte
 * sequences; URIs are references and must be resolved by the transport. */
typedef struct getmedia_hls_segment {
  char *uri;
  double duration;
  unsigned discontinuity;
} getmedia_hls_segment;

typedef struct getmedia_hls_playlist {
  getmedia_hls_segment *segments;
  size_t count;
  unsigned long long media_sequence;
  double target_duration;
  int end_list;
} getmedia_hls_playlist;

typedef enum getmedia_hls_status {
  GETMEDIA_HLS_OK,
  GETMEDIA_HLS_INVALID,
  GETMEDIA_HLS_UNSUPPORTED,
  GETMEDIA_HLS_LIMIT,
  GETMEDIA_HLS_NOMEM
} getmedia_hls_status;

/* Parses a media playlist with explicit resource bounds. The input need not be
 * NUL-terminated. On failure *out is NULL. Release with playlist_free. */
getmedia_hls_status getmedia_hls_parse(const char *data, size_t length,
                                       size_t max_segments,
                                       getmedia_hls_playlist **out);
void getmedia_hls_playlist_free(getmedia_hls_playlist *playlist);

#endif
