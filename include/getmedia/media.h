#ifndef GETMEDIA_EXPERIMENTAL_MEDIA_H
#define GETMEDIA_EXPERIMENTAL_MEDIA_H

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

/* Extract a direct media URL or a bounded HTML page synchronously. Direct URL
 * recognition is extension-based; HTML discovery supports Open Graph video or
 * audio and ordinary video/audio/source tags. Public PeerTube watch URLs use
 * the instance's video API for metadata and direct/HLS formats, with generic
 * HTML fallback for non-PeerTube pages. Public YouTube URLs use the player API
 * and may execute player JavaScript in the embedded restricted runtime when
 * enabled. On failure *out is NULL. Context close must be serialized with this
 * call. A snapshot survives context shutdown. */
GETMEDIA_EXPORT getmedia_stream_status
getmedia_extract_url(getmedia_context *context, const char *url,
                     uint32_t timeout_ms, getmedia_media **out);
/* Strings are borrowed UTF-8, NUL-terminated and valid until release. Missing
 * fields and invalid format indexes return NULL. Snapshots are immutable and
 * may be read concurrently when their lifetime is externally synchronized. */
GETMEDIA_EXPORT const char *
getmedia_media_source_url(const getmedia_media *media);
GETMEDIA_EXPORT const char *getmedia_media_title(const getmedia_media *media);
GETMEDIA_EXPORT const char *
getmedia_media_description(const getmedia_media *media);
GETMEDIA_EXPORT size_t getmedia_media_format_count(const getmedia_media *media);
GETMEDIA_EXPORT const char *
getmedia_media_format_url(const getmedia_media *media, size_t index);
/* For an invalid index returns -1; otherwise a getmedia_format_transport value.
 */
GETMEDIA_EXPORT int getmedia_media_format_transport(const getmedia_media *media,
                                                    size_t index);
GETMEDIA_EXPORT void getmedia_media_release(getmedia_media *media);

#ifdef __cplusplus
}
#endif
#endif
