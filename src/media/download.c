#include "../network/http/curl_uv.h"
#include "context.h"
#include <fcntl.h>
#include <getmedia/download.h>
#include <limits.h>
#include <stdlib.h>
#include <string.h>
#include <uv.h>

void getmedia_download_options_init(getmedia_download_options *options) {
  if (!options)
    return;
  memset(options, 0, sizeof(*options));
  options->struct_size = sizeof(*options);
  options->transport = GETMEDIA_FORMAT_DIRECT;
  options->parallelism = 4;
  options->max_segment_bytes = 8 * 1024 * 1024;
}

static int valid_options(const getmedia_download_options *options) {
  return options && options->struct_size >= sizeof(*options) &&
         options->transport <= GETMEDIA_FORMAT_DASH &&
         (options->transport == GETMEDIA_FORMAT_DASH ||
          !options->representation_id);
}

static getmedia_stream_status
open_source(getmedia_context *context, const char *url,
            const getmedia_download_options *options, getmedia_stream **direct,
            getmedia_hls_stream **segmented) {
  if (options->transport == GETMEDIA_FORMAT_DIRECT)
    return getmedia_stream_open_url(context, url, options->timeout_ms, 65536,
                                    direct);
  if (options->transport == GETMEDIA_FORMAT_HLS)
    return getmedia_hls_stream_open_url(context, url, options->timeout_ms,
                                        options->parallelism,
                                        options->max_segment_bytes, segmented);
  return getmedia_dash_stream_open_url(
      context, url, options->representation_id, options->timeout_ms,
      options->parallelism, options->max_segment_bytes, segmented);
}

getmedia_stream_status
getmedia_download_to_sink(getmedia_context *context, const char *url,
                          const getmedia_download_options *options,
                          getmedia_download_sink_fn sink, void *sink_userdata) {
  if (!context || !url || !*url || !sink || !valid_options(options))
    return GETMEDIA_STREAM_INVALID_ARGUMENT;

  getmedia_stream *direct = NULL;
  getmedia_hls_stream *segmented = NULL;
  getmedia_stream_status status =
      open_source(context, url, options, &direct, &segmented);
  if (status != GETMEDIA_STREAM_OK)
    return status;

  unsigned char buffer[65536];
  uint64_t written = 0;
  for (;;) {
    size_t count = 0;
    status = direct
                 ? getmedia_stream_read(direct, buffer, sizeof(buffer), &count)
                 : getmedia_hls_stream_read(segmented, buffer, sizeof(buffer),
                                            &count);
    if (status == GETMEDIA_STREAM_EOF) {
      status = GETMEDIA_STREAM_OK;
      break;
    }
    if (status != GETMEDIA_STREAM_OK)
      break;
    if (!count || UINT64_MAX - written < count) {
      status = GETMEDIA_STREAM_INTERNAL_ERROR;
      break;
    }
    status = sink(buffer, count, sink_userdata);
    if (status != GETMEDIA_STREAM_OK) {
      if (status == GETMEDIA_STREAM_EOF)
        status = GETMEDIA_STREAM_INVALID_ARGUMENT;
      break;
    }
    written += count;
    if (options->progress && !options->progress(written, options->userdata)) {
      status = GETMEDIA_STREAM_CANCELLED;
      break;
    }
  }
  if (direct)
    getmedia_stream_close(direct);
  if (segmented)
    getmedia_hls_stream_close(segmented);
  return status;
}

getmedia_stream_status
getmedia_download_file(getmedia_context *context, const char *url,
                       const char *path,
                       const getmedia_download_options *options) {
  if (!context || !url || !*url || !path || !*path || !valid_options(options))
    return GETMEDIA_STREAM_INVALID_ARGUMENT;
  size_t path_length = strlen(path);
  static const char suffix[] = ".getmedia-XXXXXX";
  if (path_length > SIZE_MAX - sizeof(suffix))
    return GETMEDIA_STREAM_INVALID_ARGUMENT;
  char *pattern = malloc(path_length + sizeof(suffix));
  if (!pattern)
    return GETMEDIA_STREAM_INTERNAL_ERROR;
  memcpy(pattern, path, path_length);
  memcpy(pattern + path_length, suffix, sizeof(suffix));
  getmedia_stream *direct = NULL;
  getmedia_hls_stream *segmented = NULL;
  getmedia_stream_status status =
      open_source(context, url, options, &direct, &segmented);
  if (status != GETMEDIA_STREAM_OK) {
    free(pattern);
    return status;
  }

  uv_fs_t create;
  int fd = uv_fs_mkstemp(NULL, &create, pattern, NULL);
  free(pattern);
  if (fd < 0) {
    uv_fs_req_cleanup(&create);
    status = GETMEDIA_STREAM_IO_ERROR;
    goto close_stream;
  }
  /* The request owns its generated path until uv_fs_req_cleanup. */
  const char *temporary = create.path;
  unsigned char buffer[65536];
  uint64_t written_total = 0;
  for (;;) {
    size_t count = 0;
    status = direct
                 ? getmedia_stream_read(direct, buffer, sizeof(buffer), &count)
                 : getmedia_hls_stream_read(segmented, buffer, sizeof(buffer),
                                            &count);
    if (status == GETMEDIA_STREAM_EOF) {
      status = GETMEDIA_STREAM_OK;
      break;
    }
    if (status != GETMEDIA_STREAM_OK)
      break;
    if (!count || UINT64_MAX - written_total < count) {
      status = GETMEDIA_STREAM_INTERNAL_ERROR;
      break;
    }
    size_t offset = 0;
    while (offset < count) {
      uv_buf_t part =
          uv_buf_init((char *)buffer + offset, (unsigned int)(count - offset));
      uv_fs_t write_request;
      int n = uv_fs_write(NULL, &write_request, fd, &part, 1, -1, NULL);
      uv_fs_req_cleanup(&write_request);
      if (n <= 0) {
        status = GETMEDIA_STREAM_IO_ERROR;
        break;
      }
      offset += (size_t)n;
    }
    if (status != GETMEDIA_STREAM_OK)
      break;
    written_total += count;
    if (options->progress &&
        !options->progress(written_total, options->userdata)) {
      status = GETMEDIA_STREAM_CANCELLED;
      break;
    }
  }
  if (status == GETMEDIA_STREAM_OK) {
    uv_fs_t sync_request;
    int result = uv_fs_fsync(NULL, &sync_request, fd, NULL);
    uv_fs_req_cleanup(&sync_request);
    if (result < 0)
      status = GETMEDIA_STREAM_IO_ERROR;
  }
  uv_fs_t close_request;
  int close_result = uv_fs_close(NULL, &close_request, fd, NULL);
  uv_fs_req_cleanup(&close_request);
  if (close_result < 0 && status == GETMEDIA_STREAM_OK)
    status = GETMEDIA_STREAM_IO_ERROR;
  if (status == GETMEDIA_STREAM_OK) {
    uv_fs_t rename_request;
    int result = uv_fs_rename(NULL, &rename_request, temporary, path, NULL);
    uv_fs_req_cleanup(&rename_request);
    if (result < 0)
      status = GETMEDIA_STREAM_IO_ERROR;
  }
  if (status != GETMEDIA_STREAM_OK) {
    uv_fs_t unlink_request;
    (void)uv_fs_unlink(NULL, &unlink_request, temporary, NULL);
    uv_fs_req_cleanup(&unlink_request);
  }
  uv_fs_req_cleanup(&create);
close_stream:
  if (direct)
    getmedia_stream_close(direct);
  if (segmented)
    getmedia_hls_stream_close(segmented);
  return status;
}

static int write_all(uv_file fd, const unsigned char *data, size_t length) {
  size_t offset = 0;
  while (offset < length) {
    uv_buf_t part =
        uv_buf_init((char *)data + offset, (unsigned int)(length - offset));
    uv_fs_t request;
    int n = uv_fs_write(NULL, &request, fd, &part, 1, -1, NULL);
    uv_fs_req_cleanup(&request);
    if (n <= 0)
      return -1;
    offset += (size_t)n;
  }
  return 0;
}

getmedia_stream_status
getmedia_download_resume_file(getmedia_context *context, const char *url,
                              const char *partial_path, const char *output_path,
                              uint64_t total_bytes, const char *strong_etag,
                              const getmedia_download_options *options) {
  if (!context || !url || !*url || !partial_path || !*partial_path ||
      !output_path || !*output_path || !valid_options(options) ||
      options->transport != GETMEDIA_FORMAT_DIRECT ||
      (uint64_t)options->timeout_ms > (uint64_t)LONG_MAX ||
      !gm_http_strong_etag_valid(strong_etag) || !total_bytes ||
      total_bytes > INT64_MAX)
    return GETMEDIA_STREAM_INVALID_ARGUMENT;
  size_t path_length = strlen(output_path);
  static const char suffix[] = ".getmedia-XXXXXX";
  if (path_length > SIZE_MAX - sizeof(suffix))
    return GETMEDIA_STREAM_INVALID_ARGUMENT;
  char *pattern = malloc(path_length + sizeof(suffix));
  if (!pattern)
    return GETMEDIA_STREAM_INTERNAL_ERROR;
  memcpy(pattern, output_path, path_length);
  memcpy(pattern + path_length, suffix, sizeof(suffix));

  getmedia_stream_status status = GETMEDIA_STREAM_IO_ERROR;
  uv_fs_t request;
  int source = uv_fs_open(NULL, &request, partial_path, O_RDONLY, 0, NULL);
  uv_fs_req_cleanup(&request);
  if (source < 0) {
    free(pattern);
    return status;
  }
  int result = uv_fs_fstat(NULL, &request, source, NULL);
  uint64_t prefix = result < 0 ? UINT64_MAX : request.statbuf.st_size;
  uv_fs_req_cleanup(&request);
  if (result < 0)
    goto close_source;
  if (prefix >= total_bytes) {
    status = GETMEDIA_STREAM_INVALID_ARGUMENT;
    goto close_source;
  }
  gm_stream *stream = NULL;
  if (gm_runtime_open_validated_range(
          context->runtime, url, (long)options->timeout_ms, 65536, prefix,
          total_bytes - prefix, strong_etag, &stream)) {
    status = GETMEDIA_STREAM_INTERNAL_ERROR;
    goto close_source;
  }
  uv_fs_t temporary;
  int destination = uv_fs_mkstemp(NULL, &temporary, pattern, NULL);
  if (destination < 0) {
    uv_fs_req_cleanup(&temporary);
    gm_stream_close(stream);
    goto close_source;
  }
  unsigned char buffer[65536];
  uint64_t copied = 0;
  while (copied < prefix) {
    size_t remaining =
        (size_t)((prefix - copied) < sizeof(buffer) ? prefix - copied
                                                    : sizeof(buffer));
    uv_buf_t part = uv_buf_init((char *)buffer, (unsigned int)remaining);
    int n = uv_fs_read(NULL, &request, source, &part, 1, -1, NULL);
    uv_fs_req_cleanup(&request);
    if (n <= 0 || write_all(destination, buffer, (size_t)n))
      goto finish;
    copied += (size_t)n;
  }
  result = uv_fs_close(NULL, &request, source, NULL);
  uv_fs_req_cleanup(&request);
  source = -1;
  if (result < 0)
    goto finish;
  for (;;) {
    size_t count = 0;
    status = getmedia_stream_read((getmedia_stream *)stream, buffer,
                                  sizeof(buffer), &count);
    if (status == GETMEDIA_STREAM_EOF) {
      status = copied == total_bytes ? GETMEDIA_STREAM_OK
                                     : GETMEDIA_STREAM_NETWORK_ERROR;
      break;
    }
    if (status != GETMEDIA_STREAM_OK)
      break;
    if (!count || count > total_bytes - copied) {
      status = GETMEDIA_STREAM_NETWORK_ERROR;
      break;
    }
    if (write_all(destination, buffer, count)) {
      status = GETMEDIA_STREAM_IO_ERROR;
      break;
    }
    copied += count;
    if (options->progress && !options->progress(copied, options->userdata)) {
      status = GETMEDIA_STREAM_CANCELLED;
      break;
    }
  }
finish:
  gm_stream_close(stream);
  if (status == GETMEDIA_STREAM_OK) {
    result = uv_fs_fsync(NULL, &request, destination, NULL);
    uv_fs_req_cleanup(&request);
    if (result < 0)
      status = GETMEDIA_STREAM_IO_ERROR;
  }
  result = uv_fs_close(NULL, &request, destination, NULL);
  uv_fs_req_cleanup(&request);
  if (result < 0 && status == GETMEDIA_STREAM_OK)
    status = GETMEDIA_STREAM_IO_ERROR;
  if (status == GETMEDIA_STREAM_OK) {
    result = uv_fs_rename(NULL, &request, temporary.path, output_path, NULL);
    uv_fs_req_cleanup(&request);
    if (result < 0)
      status = GETMEDIA_STREAM_IO_ERROR;
  }
  if (status != GETMEDIA_STREAM_OK) {
    (void)uv_fs_unlink(NULL, &request, temporary.path, NULL);
    uv_fs_req_cleanup(&request);
  }
  uv_fs_req_cleanup(&temporary);
close_source:
  if (source >= 0) {
    (void)uv_fs_close(NULL, &request, source, NULL);
    uv_fs_req_cleanup(&request);
  }
  free(pattern);
  return status;
}
