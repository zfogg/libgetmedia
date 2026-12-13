#ifndef GETMEDIA_EXPERIMENTAL_DOWNLOAD_H
#define GETMEDIA_EXPERIMENTAL_DOWNLOAD_H

#include <getmedia/media.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Called on the thread executing getmedia_download_file after bytes are
 * written. Return nonzero to continue, zero to cancel. No total size is
 * promised. The callback and userdata are borrowed for the call. Exceptions
 * and foreign-language panics must not unwind through this callback. */
typedef int (*getmedia_download_progress_fn)(uint64_t written, void *userdata);

/* Consume the entire borrowed buffer before returning. Return OK to continue,
 * or a stream error to stop. The buffer is valid only during the call.
 * Exceptions and foreign-language panics must not unwind through the callback.
 */
typedef getmedia_stream_status (*getmedia_download_sink_fn)(const void *data,
                                                            size_t size,
                                                            void *userdata);

typedef struct getmedia_download_options {
  uint32_t struct_size;
  uint32_t transport; /* getmedia_format_transport */
  uint32_t timeout_ms;
  uint32_t parallelism;
  size_t max_segment_bytes;
  const char *representation_id; /* optional, DASH only */
  getmedia_download_progress_fn progress;
  void *userdata;
} getmedia_download_options;

/* Metadata suitable for recording alongside a partial direct download. */
typedef struct getmedia_download_metadata {
  uint32_t struct_size;
  uint64_t total_bytes;
  char strong_etag[1025];
} getmedia_download_metadata;

GETMEDIA_EXPORT void
getmedia_download_options_init(getmedia_download_options *options);
GETMEDIA_EXPORT void
getmedia_download_metadata_init(getmedia_download_metadata *metadata);
/* Fetch one byte to discover a strong ETag and complete representation size.
 * The server must support byte ranges and return both headers. On failure the
 * output fields are cleared. Capture this before creating the partial file and
 * retain it with that file; probing again later does not prove old bytes match.
 * Context close must be serialized with this synchronous call. */
GETMEDIA_EXPORT getmedia_stream_status getmedia_download_probe(
    getmedia_context *context, const char *url, uint32_t timeout_ms,
    getmedia_download_metadata *metadata);
/* Deliver ordered direct, HLS or DASH bytes to a caller-owned sink without a
 * temporary file. Sink and progress callbacks execute synchronously on the
 * calling thread and must not destroy the context. The caller must serialize
 * context close with opening the operation. The sink owns any rollback of data
 * already accepted. */
GETMEDIA_EXPORT getmedia_stream_status
getmedia_download_to_sink(getmedia_context *context, const char *url,
                          const getmedia_download_options *options,
                          getmedia_download_sink_fn sink, void *sink_userdata);
/* Synchronous bounded download. Path and URL are UTF-8. Writes to a unique
 * temporary file in the destination directory, then renames it over path on
 * success. Errors and callback cancellation remove the partial file and leave
 * any existing destination intact. A context close must be serialized with
 * opening the operation; callbacks must not destroy the context. HTTP
 * This entry point does not resume, mux or transcode. */
GETMEDIA_EXPORT getmedia_stream_status getmedia_download_file(
    getmedia_context *context, const char *url, const char *path,
    const getmedia_download_options *options);

/* Resume a direct HTTP(S) download from a caller-owned partial file. The caller
 * must supply the complete representation length and its strong ETag, and must
 * ensure the partial bytes came from that exact representation and remain
 * unchanged during the call. Weak ETags are rejected. The server must return
 * the same ETag and a matching complete Content-Range. The partial file is
 * never modified; output is replaced atomically only on success. The two paths
 * may be the same. Progress counts the partial prefix plus newly written bytes.
 * Only GETMEDIA_FORMAT_DIRECT is supported. */
GETMEDIA_EXPORT getmedia_stream_status getmedia_download_resume_file(
    getmedia_context *context, const char *url, const char *partial_path,
    const char *output_path, uint64_t total_bytes, const char *strong_etag,
    const getmedia_download_options *options);

/* Automatically checkpoint a direct download at output_path.getmedia-part
 * and output_path.getmedia-meta. Retains validated partial bytes on failure or
 * cancellation and resumes them on the next call for the same URL. The caller
 * must serialize operations on a given output and must not modify checkpoint
 * files. Existing unrelated or malformed checkpoint files are never replaced.
 * A successful download atomically replaces output_path. */
GETMEDIA_EXPORT getmedia_stream_status getmedia_download_checkpoint_file(
    getmedia_context *context, const char *url, const char *output_path,
    const getmedia_download_options *options);

#ifdef __cplusplus
}
#endif
#endif
