#ifndef GETMEDIA_INTERNAL_FFMPEG_IO_H
#define GETMEDIA_INTERNAL_FFMPEG_IO_H

#include <errno.h>
#include <fcntl.h>
#include <getmedia/remux.h>
#include <libavcodec/avcodec.h>
#include <libavformat/avformat.h>
#include <libavutil/error.h>
#include <libavutil/mem.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <uv.h>

typedef struct file_io {
  uv_file fd;
  int64_t offset;
} file_io;

static int read_packet(void *user, uint8_t *buffer, int size) {
  file_io *file = user;
  uv_buf_t data = uv_buf_init((char *)buffer, (unsigned int)size);
  uv_fs_t req;
  int n = uv_fs_read(NULL, &req, file->fd, &data, 1, file->offset, NULL);
  uv_fs_req_cleanup(&req);
  if (n < 0)
    return AVERROR(EIO);
  if (!n)
    return AVERROR_EOF;
  if (file->offset > INT64_MAX - n)
    return AVERROR(EOVERFLOW);
  file->offset += n;
  return n;
}

#if LIBAVFORMAT_VERSION_MAJOR < 61
static int write_packet(void *user, uint8_t *buffer, int size) {
#else
static int write_packet(void *user, const uint8_t *buffer, int size) {
#endif
  file_io *file = user;
  int total = 0;
  while (total < size) {
    uv_buf_t data =
        uv_buf_init((char *)buffer + total, (unsigned int)(size - total));
    uv_fs_t req;
    int n = uv_fs_write(NULL, &req, file->fd, &data, 1, file->offset, NULL);
    uv_fs_req_cleanup(&req);
    if (n <= 0)
      return AVERROR(EIO);
    if (file->offset > INT64_MAX - n)
      return AVERROR(EOVERFLOW);
    file->offset += n;
    total += n;
  }
  return total;
}

static int64_t seek_file(void *user, int64_t offset, int whence) {
  file_io *file = user;
  int mode = whence & ~AVSEEK_FORCE;
  if (mode == AVSEEK_SIZE || mode == SEEK_END) {
    uv_fs_t req;
    int result = uv_fs_fstat(NULL, &req, file->fd, NULL);
    int64_t size = result < 0 || req.statbuf.st_size > INT64_MAX
                       ? -1
                       : (int64_t)req.statbuf.st_size;
    uv_fs_req_cleanup(&req);
    if (size < 0)
      return AVERROR(EIO);
    if (mode == AVSEEK_SIZE)
      return size;
    if ((offset < 0 && offset < -size) ||
        (offset > 0 && size > INT64_MAX - offset))
      return AVERROR(EINVAL);
    file->offset = size + offset;
    return file->offset;
  }
  int64_t base = mode == SEEK_SET ? 0 : mode == SEEK_CUR ? file->offset : -1;
  if (base < 0 || (offset < 0 && offset < -base) ||
      (offset > 0 && base > INT64_MAX - offset))
    return AVERROR(EINVAL);
  file->offset = base + offset;
  return file->offset;
}

static int deny_external(AVFormatContext *ctx, AVIOContext **io,
                         const char *url, int flags, AVDictionary **options) {
  (void)ctx;
  (void)io;
  (void)url;
  (void)flags;
  (void)options;
  return AVERROR(EACCES);
}

static int close_file(uv_file fd) {
  uv_fs_t req;
  int result = uv_fs_close(NULL, &req, fd, NULL);
  uv_fs_req_cleanup(&req);
  return result;
}

static void free_io(AVIOContext **io) {
  if (*io) {
    av_freep(&(*io)->buffer);
    avio_context_free(io);
  }
}

#endif
