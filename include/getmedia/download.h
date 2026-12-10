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

GETMEDIA_EXPORT void
getmedia_download_options_init(getmedia_download_options *options);
/* Synchronous bounded download. Path and URL are UTF-8. Writes to a unique
 * temporary file in the destination directory, then renames it over path on
 * success. Errors and callback cancellation remove the partial file and leave
 * any existing destination intact. A context close must be serialized with
 * opening the operation; callbacks must not destroy the context. HTTP
 * resume, muxing and transcoding are not implemented. */
GETMEDIA_EXPORT getmedia_stream_status getmedia_download_file(
    getmedia_context *context, const char *url, const char *path,
    const getmedia_download_options *options);

#ifdef __cplusplus
}
#endif
#endif
