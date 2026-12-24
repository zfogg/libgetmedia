#pragma once

#include <getmedia/stream.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct getmedia_media getmedia_media;

typedef enum getmedia_format_transport {
  GETMEDIA_FORMAT_DIRECT = 0,
  GETMEDIA_FORMAT_HLS = 1,
  GETMEDIA_FORMAT_DASH = 2
} getmedia_format_transport;

typedef enum getmedia_format_kind {
  GETMEDIA_FORMAT_KIND_UNKNOWN = 0,
  GETMEDIA_FORMAT_KIND_MUXED = 1,
  GETMEDIA_FORMAT_KIND_VIDEO = 2,
  GETMEDIA_FORMAT_KIND_AUDIO = 3
} getmedia_format_kind;

/* Extract a direct media URL or a bounded HTML page synchronously. Direct URL
 * recognition is extension-based; HTML discovery supports Open Graph video or
 * audio and ordinary video/audio/source tags. Public PeerTube watch URLs use
 * the instance's video API for metadata and direct/HLS formats, with generic
 * HTML fallback for non-PeerTube pages. Public YouTube URLs use the player API
 * and may execute player JavaScript in the embedded restricted runtime. On
 * failure *out is NULL. Context close must be serialized with this call. A
 * snapshot survives context shutdown. */
GETMEDIA_API getmedia_stream_status
getmedia_extract_url(getmedia_context *context, const char *url,
                     uint32_t timeout_ms, getmedia_media **out);

/* Strings are borrowed UTF-8, NUL-terminated and valid until release. Missing
 * fields and invalid format indexes return NULL. Snapshots are immutable and
 * may be read concurrently when their lifetime is externally synchronized. */
GETMEDIA_API const char *getmedia_media_source_url(const getmedia_media *media);

GETMEDIA_API const char *getmedia_media_title(const getmedia_media *media);

GETMEDIA_API const char *
getmedia_media_description(const getmedia_media *media);

/* A playlist snapshot owns its ordered entry URLs, including repeated entries.
 * Extract each entry separately. Empty playlists have zero entries. */
GETMEDIA_API int getmedia_media_is_playlist(const getmedia_media *media);

GETMEDIA_API size_t getmedia_media_entry_count(const getmedia_media *media);

GETMEDIA_API const char *getmedia_media_entry_url(const getmedia_media *media,
                                                  size_t index);

GETMEDIA_API size_t getmedia_media_format_count(const getmedia_media *media);

GETMEDIA_API const char *getmedia_media_format_url(const getmedia_media *media,
                                                   size_t index);

/* For an invalid index returns -1; otherwise a getmedia_format_transport value.
 */
GETMEDIA_API int getmedia_media_format_transport(const getmedia_media *media,
                                                 size_t index);

/* Format metadata is borrowed from the immutable snapshot. Missing strings are
 * NULL; unknown numeric values are zero and unknown kinds return UNKNOWN. */
GETMEDIA_API const char *getmedia_media_format_id(const getmedia_media *media,
                                                  size_t index);

GETMEDIA_API const char *
getmedia_media_format_mime_type(const getmedia_media *media, size_t index);

GETMEDIA_API const char *
getmedia_media_format_codecs(const getmedia_media *media, size_t index);

GETMEDIA_API int getmedia_media_format_kind(const getmedia_media *media,
                                            size_t index);

GETMEDIA_API uint32_t getmedia_media_format_width(const getmedia_media *media,
                                                  size_t index);

GETMEDIA_API uint32_t getmedia_media_format_height(const getmedia_media *media,
                                                   size_t index);

GETMEDIA_API uint64_t getmedia_media_format_bitrate(const getmedia_media *media,
                                                    size_t index);

GETMEDIA_API void getmedia_media_release(getmedia_media *media);

#ifdef __cplusplus
}
#endif
