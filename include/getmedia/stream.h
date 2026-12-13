#ifndef GETMEDIA_EXPERIMENTAL_STREAM_H
#define GETMEDIA_EXPERIMENTAL_STREAM_H

#include <libgetmedia/export.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Experimental direct-URL API. This surface is subject to change while V2 is
 * developed; it is installed only when GETMEDIA_EXPERIMENTAL_HTTP is enabled.
 */
typedef struct getmedia_context getmedia_context;
typedef struct getmedia_stream getmedia_stream;
typedef struct getmedia_seekable_stream getmedia_seekable_stream;
typedef struct getmedia_hls_stream getmedia_hls_stream;
typedef struct getmedia_hls_stream getmedia_dash_stream;

typedef enum getmedia_stream_status {
  GETMEDIA_STREAM_OK = 0,
  GETMEDIA_STREAM_EOF = 1,
  GETMEDIA_STREAM_INVALID_ARGUMENT = 2,
  GETMEDIA_STREAM_CANCELLED = 3,
  GETMEDIA_STREAM_TIMEOUT = 4,
  GETMEDIA_STREAM_NETWORK_ERROR = 5,
  GETMEDIA_STREAM_INTERNAL_ERROR = 6,
  GETMEDIA_STREAM_UNSUPPORTED = 7,
  GETMEDIA_STREAM_LIMIT_EXCEEDED = 8,
  GETMEDIA_STREAM_IO_ERROR = 9
} getmedia_stream_status;

typedef struct getmedia_context_options {
  uint32_t struct_size;
  /* Zero by default. Set to 1 only for trusted local/private destinations. */
  uint32_t allow_private_network;
} getmedia_context_options;

GETMEDIA_EXPORT void
getmedia_context_options_init(getmedia_context_options *options);
/* options must be initialized; unknown trailing bytes are ignored. On failure
 * *out is NULL. Closing is synchronous and cannot be called on the loop thread.
 */
GETMEDIA_EXPORT getmedia_stream_status getmedia_context_create(
    const getmedia_context_options *options, getmedia_context **out);
/* Cancels and drains active work. Existing stream handles remain valid and
 * report cancellation after any already-buffered bytes. NULL is accepted.
 * Callers must serialize context close with new operations. */
GETMEDIA_EXPORT void getmedia_context_close(getmedia_context *context);
/* Copies the UTF-8 HTTP(S) URL. capacity is the bounded prefetch budget in
 * bytes, at least 16384. timeout_ms=0 means no timeout. HTTP redirects are
 * currently unsupported. On failure *out is NULL. */
GETMEDIA_EXPORT getmedia_stream_status getmedia_stream_open_url(
    getmedia_context *context, const char *url, uint32_t timeout_ms,
    size_t capacity, getmedia_stream **out);
/* Blocking partial read. Returns OK with a positive count, EOF with count 0,
 * or an error with count 0. One reader at a time; hold a reference in each
 * thread using the stream. No seeking is currently supported. */
GETMEDIA_EXPORT getmedia_stream_status getmedia_stream_read(
    getmedia_stream *stream, void *buffer, size_t capacity, size_t *read_count);
GETMEDIA_EXPORT void getmedia_stream_retain(getmedia_stream *stream);
/* Release a retained reference without cancelling. Close abandoned streams. */
GETMEDIA_EXPORT void getmedia_stream_release(getmedia_stream *stream);
/* Cancels outstanding work, wakes blocked readers and releases one reference.
 * NULL is accepted. Synchronize use of a particular reference with its close.
 */
GETMEDIA_EXPORT void getmedia_stream_close(getmedia_stream *stream);

/* A direct HTTP resource with a strong validator and known length. Each seek
 * starts a validated range request; a changed resource fails on read rather
 * than silently returning bytes from a different version. Calls on a handle
 * must be serialized, including close. Serialize context close with open.
 * The context may be closed after open, even while a seek is in progress;
 * seeks then fail with cancellation, while reads may drain buffered bytes
 * before cancellation. Absolute byte offsets
 * from zero through size (EOF) are accepted. */
GETMEDIA_EXPORT getmedia_stream_status getmedia_seekable_stream_open_url(
    getmedia_context *context, const char *url, uint32_t timeout_ms,
    size_t capacity, getmedia_seekable_stream **out);
GETMEDIA_EXPORT uint64_t
getmedia_seekable_stream_size(const getmedia_seekable_stream *stream);
GETMEDIA_EXPORT getmedia_stream_status getmedia_seekable_stream_seek(
    getmedia_seekable_stream *stream, uint64_t offset);
GETMEDIA_EXPORT getmedia_stream_status
getmedia_seekable_stream_read(getmedia_seekable_stream *stream, void *buffer,
                              size_t capacity, size_t *read_count);
GETMEDIA_EXPORT void
getmedia_seekable_stream_close(getmedia_seekable_stream *stream);

/* Fetch and parse a media playlist synchronously (maximum 1 MiB and 10000
 * segments), then schedule bounded parallel segment downloads. Currently only
 * unencrypted media playlists without discontinuities are supported,
 * including initialization maps and byte-range segments;
 * one-level masters select the highest bandwidth variant that does not use
 * separate audio/video groups. Live playlists require MEDIA-SEQUENCE and a
 * stable initialization map, and refresh until ENDLIST; falling behind the
 * available media sequence is an error. Segment
 * response memory is bounded by parallelism * max_segment_bytes. The caller
 * must serialize context close with this call; timeout_ms applies to each HTTP
 * request. */
GETMEDIA_EXPORT getmedia_stream_status getmedia_hls_stream_open_url(
    getmedia_context *context, const char *url, uint32_t timeout_ms,
    uint32_t parallelism, size_t max_segment_bytes, getmedia_hls_stream **out);
/* Blocking ordered bytes, with the same EOF and error rules as stream_read.
 * One reader at a time; each concurrent user holds its own reference. */
GETMEDIA_EXPORT getmedia_stream_status
getmedia_hls_stream_read(getmedia_hls_stream *stream, void *buffer,
                         size_t capacity, size_t *read_count);
GETMEDIA_EXPORT void getmedia_hls_stream_retain(getmedia_hls_stream *stream);
GETMEDIA_EXPORT void getmedia_hls_stream_release(getmedia_hls_stream *stream);
/* Cancel and release one reference; blocked readers wake with CANCELLED. */
GETMEDIA_EXPORT void getmedia_hls_stream_close(getmedia_hls_stream *stream);

/* Opens one representation from a static DASH MPD with explicit SegmentList
 * URLs or bounded SegmentTemplate timelines. representation_id=NULL selects
 * the first representation. This is one track, not a mux of separate audio and
 * video. Open-ended timelines, byte ranges, encryption, dynamic MPDs and
 * multiple periods are currently unsupported.
 * The same manifest and bounded segment limits as HLS apply. */
GETMEDIA_EXPORT getmedia_stream_status getmedia_dash_stream_open_url(
    getmedia_context *context, const char *url, const char *representation_id,
    uint32_t timeout_ms, uint32_t parallelism, size_t max_segment_bytes,
    getmedia_dash_stream **out);
GETMEDIA_EXPORT getmedia_stream_status
getmedia_dash_stream_read(getmedia_dash_stream *stream, void *buffer,
                          size_t capacity, size_t *read_count);
GETMEDIA_EXPORT void getmedia_dash_stream_retain(getmedia_dash_stream *stream);
GETMEDIA_EXPORT void getmedia_dash_stream_release(getmedia_dash_stream *stream);
GETMEDIA_EXPORT void getmedia_dash_stream_close(getmedia_dash_stream *stream);

#ifdef __cplusplus
}
#endif
#endif
