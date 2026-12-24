#include "../network/http/curl_uv.h"
#include "context.h"
#include <fcntl.h>
#include <getmedia/download.h>
#include <limits.h>
#include <stdlib.h>
#include <string.h>
#include <uv.h>

enum { HEADER_SIZE = 32, MAX_URL = 8192, MAX_ETAG = 1024 };

static const unsigned char magic[8] = {'G', 'M', 'C', 'P', '0', '0', '0', '1'};

typedef struct checkpoint {
  uint64_t total, committed;
  char *url;
  char etag[MAX_ETAG + 1];
} checkpoint;

static void put64(unsigned char *p, uint64_t value) {
  for (int i = 7; i >= 0; --i) {
    p[i] = (unsigned char)value;
    value >>= 8;
  }
}

static uint64_t get64(const unsigned char *p) {
  uint64_t value = 0;
  for (int i = 0; i < 8; ++i)
    value = (value << 8) | p[i];
  return value;
}

static void put32(unsigned char *p, uint32_t value) {
  for (int i = 3; i >= 0; --i) {
    p[i] = (unsigned char)value;
    value >>= 8;
  }
}

static uint32_t get32(const unsigned char *p) {
  uint32_t value = 0;
  for (int i = 0; i < 4; ++i)
    value = (value << 8) | p[i];
  return value;
}

static int close_fd(int fd) {
  uv_fs_t request;
  int result = uv_fs_close(NULL, &request, fd, NULL);
  uv_fs_req_cleanup(&request);
  return result;
}

static int sync_fd(int fd) {
  uv_fs_t request;
  int result = uv_fs_fsync(NULL, &request, fd, NULL);
  uv_fs_req_cleanup(&request);
  return result;
}

static int write_at(int fd, const unsigned char *data, size_t size,
                    int64_t at) {
  size_t written = 0;
  while (written < size) {
    uv_buf_t part =
        uv_buf_init((char *)data + written, (unsigned int)(size - written));
    uv_fs_t request;
    int n =
        uv_fs_write(NULL, &request, fd, &part, 1, at + (int64_t)written, NULL);
    uv_fs_req_cleanup(&request);
    if (n <= 0)
      return -1;
    written += (size_t)n;
  }
  return 0;
}

static void unlink_path(const char *path) {
  uv_fs_t request;
  (void)uv_fs_unlink(NULL, &request, path, NULL);
  uv_fs_req_cleanup(&request);
}

static char *suffix_path(const char *path, const char *suffix) {
  size_t a = strlen(path), b = strlen(suffix);
  if (a > SIZE_MAX - b - 1)
    return NULL;
  char *result = malloc(a + b + 1);
  if (result) {
    memcpy(result, path, a);
    memcpy(result + a, suffix, b + 1);
  }
  return result;
}

static unsigned char *serialize(const checkpoint *state, size_t *size) {
  size_t url_length = strlen(state->url), etag_length = strlen(state->etag);
  if (!url_length || url_length > MAX_URL || !etag_length ||
      etag_length > MAX_ETAG)
    return NULL;
  *size = HEADER_SIZE + url_length + etag_length;
  unsigned char *data = malloc(*size);
  if (!data)
    return NULL;
  memcpy(data, magic, sizeof(magic));
  put64(data + 8, state->total);
  put64(data + 16, state->committed);
  put32(data + 24, (uint32_t)url_length);
  put32(data + 28, (uint32_t)etag_length);
  memcpy(data + HEADER_SIZE, state->url, url_length);
  memcpy(data + HEADER_SIZE + url_length, state->etag, etag_length);
  return data;
}

/* initial creates the metadata exclusively; later writes replace it atomically.
 */
static int save_metadata(const char *path, const checkpoint *state,
                         int initial) {
  size_t size = 0;
  unsigned char *data = serialize(state, &size);
  if (!data)
    return -1;
  uv_fs_t create;
  char *pattern = NULL;
  int fd;
  if (initial) {
    fd = uv_fs_open(NULL, &create, path, O_WRONLY | O_CREAT | O_EXCL, 0600,
                    NULL);
  } else {
    pattern = suffix_path(path, ".XXXXXX");
    if (!pattern) {
      free(data);
      return -1;
    }
    fd = uv_fs_mkstemp(NULL, &create, pattern, NULL);
  }
  free(pattern);
  if (fd < 0) {
    uv_fs_req_cleanup(&create);
    free(data);
    return -1;
  }
  int ok = !write_at(fd, data, size, 0) && !sync_fd(fd);
  if (close_fd(fd) < 0)
    ok = 0;
  if (ok && !initial) {
    uv_fs_t rename_request;
    ok = uv_fs_rename(NULL, &rename_request, create.path, path, NULL) == 0;
    uv_fs_req_cleanup(&rename_request);
  }
  if (!ok)
    unlink_path(initial ? path : create.path);
  uv_fs_req_cleanup(&create);
  free(data);
  return ok ? 0 : -1;
}

/* Returns 1 when absent, 0 on success, -1 on invalid or inaccessible data. */
static int load_metadata(const char *path, checkpoint *state) {
  uv_fs_t request;
  int fd = uv_fs_open(NULL, &request, path, O_RDONLY, 0, NULL);
  uv_fs_req_cleanup(&request);
  if (fd == UV_ENOENT)
    return 1;
  if (fd < 0)
    return -1;
  int result = uv_fs_fstat(NULL, &request, fd, NULL);
  uint64_t size = result < 0 ? 0 : request.statbuf.st_size;
  uv_fs_req_cleanup(&request);
  if (size < HEADER_SIZE || size > HEADER_SIZE + MAX_URL + MAX_ETAG) {
    close_fd(fd);
    return -1;
  }
  unsigned char *data = malloc((size_t)size);
  if (!data) {
    close_fd(fd);
    return -1;
  }
  size_t read = 0;
  while (read < size) {
    uv_buf_t part =
        uv_buf_init((char *)data + read, (unsigned int)(size - read));
    int n = uv_fs_read(NULL, &request, fd, &part, 1, (int64_t)read, NULL);
    uv_fs_req_cleanup(&request);
    if (n <= 0)
      break;
    read += (size_t)n;
  }
  close_fd(fd);
  uint32_t url_length = read >= HEADER_SIZE ? get32(data + 24) : 0;
  uint32_t etag_length = read >= HEADER_SIZE ? get32(data + 28) : 0;
  int ok = read == size && !memcmp(data, magic, sizeof(magic)) && url_length &&
           url_length <= MAX_URL && etag_length && etag_length <= MAX_ETAG &&
           HEADER_SIZE + (uint64_t)url_length + etag_length == size &&
           !memchr(data + HEADER_SIZE, 0, url_length + etag_length);
  if (ok) {
    state->url = malloc((size_t)url_length + 1);
    if (!state->url)
      ok = 0;
    else {
      memcpy(state->url, data + HEADER_SIZE, url_length);
      state->url[url_length] = 0;
      memcpy(state->etag, data + HEADER_SIZE + url_length, etag_length);
      state->etag[etag_length] = 0;
      state->total = get64(data + 8);
      state->committed = get64(data + 16);
      ok = state->total && state->total <= INT64_MAX &&
           state->committed <= state->total &&
           gm_http_strong_etag_valid(state->etag);
    }
  }
  free(data);
  if (!ok) {
    free(state->url);
    state->url = NULL;
    return -1;
  }
  return 0;
}

static getmedia_stream_status read_range(gm_runtime *runtime, const char *url,
                                         const checkpoint *state,
                                         uint64_t start, uint64_t length,
                                         uint32_t timeout, gm_stream **stream) {
  if (gm_runtime_open_validated_range(runtime, url, (long)timeout, 65536, start,
                                      length, state->etag, stream))
    return GETMEDIA_STREAM_INTERNAL_ERROR;
  return GETMEDIA_STREAM_OK;
}

getmedia_stream_status
getmedia_download_checkpoint_file(getmedia_context *context, const char *url,
                                  const char *output_path,
                                  const getmedia_download_options *options) {
  if (!context || !url || !*url || strlen(url) > MAX_URL || !output_path ||
      !*output_path || !options || options->struct_size < sizeof(*options) ||
      options->transport != GETMEDIA_FORMAT_DIRECT ||
      options->representation_id ||
      (uint64_t)options->timeout_ms > (uint64_t)LONG_MAX ||
      gm_runtime_is_loop_thread(context->runtime))
    return GETMEDIA_STREAM_INVALID_ARGUMENT;
  char *part = suffix_path(output_path, ".getmedia-part");
  char *meta = suffix_path(output_path, ".getmedia-meta");
  if (!part || !meta) {
    free(part);
    free(meta);
    return GETMEDIA_STREAM_INTERNAL_ERROR;
  }
  checkpoint state = {0};
  getmedia_stream_status status = GETMEDIA_STREAM_IO_ERROR;
  int loaded = load_metadata(meta, &state);
  int fd = -1;
  uv_fs_t request;
  if (loaded < 0)
    goto done;
  if (loaded == 1) {
    getmedia_download_metadata found;
    getmedia_download_metadata_init(&found);
    status = getmedia_download_probe(context, url, options->timeout_ms, &found);
    if (status != GETMEDIA_STREAM_OK)
      goto done;
    if (found.total_bytes > INT64_MAX) {
      status = GETMEDIA_STREAM_UNSUPPORTED;
      goto done;
    }
    state.url = malloc(strlen(url) + 1);
    if (!state.url) {
      status = GETMEDIA_STREAM_INTERNAL_ERROR;
      goto done;
    }
    memcpy(state.url, url, strlen(url) + 1);
    memcpy(state.etag, found.strong_etag, strlen(found.strong_etag) + 1);
    state.total = found.total_bytes;
    fd =
        uv_fs_open(NULL, &request, part, O_RDWR | O_CREAT | O_EXCL, 0600, NULL);
    uv_fs_req_cleanup(&request);
    if (fd < 0) {
      status = GETMEDIA_STREAM_IO_ERROR;
      goto done;
    }
    if (save_metadata(meta, &state, 1)) {
      close_fd(fd);
      fd = -1;
      unlink_path(part);
      status = GETMEDIA_STREAM_IO_ERROR;
      goto done;
    }
  } else {
    if (strcmp(state.url, url)) {
      status = GETMEDIA_STREAM_INVALID_ARGUMENT;
      goto done;
    }
    fd = uv_fs_open(NULL, &request, part, O_RDWR, 0, NULL);
    uv_fs_req_cleanup(&request);
    if (fd < 0)
      goto done;
    int result = uv_fs_fstat(NULL, &request, fd, NULL);
    uint64_t size = result < 0 ? 0 : request.statbuf.st_size;
    uv_fs_req_cleanup(&request);
    if (result < 0 || size < state.committed)
      goto done;
    if (size > state.committed) {
      result =
          uv_fs_ftruncate(NULL, &request, fd, (int64_t)state.committed, NULL);
      uv_fs_req_cleanup(&request);
      if (result < 0 || sync_fd(fd))
        goto done;
    }
  }
  if (state.committed == state.total) {
    unsigned char expected, actual;
    uv_buf_t data = uv_buf_init((char *)&expected, 1);
    int n = uv_fs_read(NULL, &request, fd, &data, 1, (int64_t)(state.total - 1),
                       NULL);
    uv_fs_req_cleanup(&request);
    if (n != 1)
      goto done;
    gm_stream *stream = NULL;
    status = read_range(context->runtime, url, &state, state.total - 1, 1,
                        options->timeout_ms, &stream);
    if (status != GETMEDIA_STREAM_OK)
      goto done;
    size_t count = 0;
    status =
        getmedia_stream_read((getmedia_stream *)stream, &actual, 1, &count);
    if (status == GETMEDIA_STREAM_OK && count == 1 && actual == expected)
      status =
          getmedia_stream_read((getmedia_stream *)stream, &actual, 1, &count);
    gm_stream_close(stream);
    if (status != GETMEDIA_STREAM_EOF) {
      if (status == GETMEDIA_STREAM_OK)
        status = GETMEDIA_STREAM_NETWORK_ERROR;
      goto done;
    }
    status = GETMEDIA_STREAM_OK;
  } else {
    gm_stream *stream = NULL;
    status =
        read_range(context->runtime, url, &state, state.committed,
                   state.total - state.committed, options->timeout_ms, &stream);
    if (status != GETMEDIA_STREAM_OK)
      goto done;
    unsigned char data[65536];
    for (;;) {
      size_t count = 0;
      status = getmedia_stream_read((getmedia_stream *)stream, data,
                                    sizeof(data), &count);
      if (status == GETMEDIA_STREAM_EOF) {
        status = state.committed == state.total ? GETMEDIA_STREAM_OK
                                                : GETMEDIA_STREAM_NETWORK_ERROR;
        break;
      }
      if (status != GETMEDIA_STREAM_OK)
        break;
      if (!count || count > state.total - state.committed) {
        status = GETMEDIA_STREAM_NETWORK_ERROR;
        break;
      }
      if (write_at(fd, data, count, (int64_t)state.committed) || sync_fd(fd)) {
        status = GETMEDIA_STREAM_IO_ERROR;
        break;
      }
      state.committed += count;
      if (save_metadata(meta, &state, 0)) {
        status = GETMEDIA_STREAM_IO_ERROR;
        break;
      }
      if (options->progress &&
          !options->progress(state.committed, options->userdata)) {
        status = GETMEDIA_STREAM_CANCELLED;
        break;
      }
    }
    gm_stream_close(stream);
  }
  if (status == GETMEDIA_STREAM_OK) {
    int sync_result = sync_fd(fd);
    int close_result = close_fd(fd);
    fd = -1;
    if (sync_result || close_result) {
      status = GETMEDIA_STREAM_IO_ERROR;
      goto done;
    }
    int result = uv_fs_rename(NULL, &request, part, output_path, NULL);
    uv_fs_req_cleanup(&request);
    if (result < 0)
      status = GETMEDIA_STREAM_IO_ERROR;
    else
      unlink_path(meta);
  }
done:
  if (fd >= 0)
    close_fd(fd);
  free(state.url);
  free(part);
  free(meta);
  return status;
}
