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

getmedia_stream_status getmedia_remux_file(const char *input,
                                           const char *output,
                                           const char *container,
                                           getmedia_remux_progress_fn progress,
                                           void *userdata) {
  if (!input || !*input || !output || !*output || !container ||
      (strcmp(container, "mp4") && strcmp(container, "matroska") &&
       strcmp(container, "webm")))
    return GETMEDIA_STREAM_INVALID_ARGUMENT;
  size_t n = strlen(output);
  static const char suffix[] = ".getmedia-XXXXXX";
  if (n > SIZE_MAX - sizeof(suffix))
    return GETMEDIA_STREAM_INVALID_ARGUMENT;
  char *pattern = malloc(n + sizeof(suffix));
  if (!pattern)
    return GETMEDIA_STREAM_INTERNAL_ERROR;
  memcpy(pattern, output, n);
  memcpy(pattern + n, suffix, sizeof(suffix));

  getmedia_stream_status status = GETMEDIA_STREAM_IO_ERROR;
  uv_fs_t input_request;
  int input_fd = uv_fs_open(NULL, &input_request, input, O_RDONLY, 0, NULL);
  uv_fs_req_cleanup(&input_request);
  if (input_fd < 0) {
    free(pattern);
    return status;
  }
  file_io source = {input_fd, 0};
  AVFormatContext *in = NULL, *out = NULL;
  AVIOContext *input_io = NULL, *output_io = NULL;
  AVPacket *packet = NULL;
  int *map = NULL;
  uv_fs_t temporary_request;
  int temporary_created = 0;
  int output_fd = -1;
  uint8_t *buffer = av_malloc(32768);
  if (!buffer) {
    status = GETMEDIA_STREAM_INTERNAL_ERROR;
    goto cleanup;
  }
  input_io = avio_alloc_context(buffer, 32768, 0, &source, read_packet, NULL,
                                seek_file);
  if (!input_io) {
    av_free(buffer);
    status = GETMEDIA_STREAM_INTERNAL_ERROR;
    goto cleanup;
  }
  in = avformat_alloc_context();
  if (!in) {
    status = GETMEDIA_STREAM_INTERNAL_ERROR;
    goto cleanup;
  }
  in->pb = input_io;
  in->flags |= AVFMT_FLAG_CUSTOM_IO;
  in->io_open = deny_external;
  in->format_whitelist = av_strdup("mov,matroska,webm,mpegts,mp3,ogg,wav,flac");
  in->probesize = 1024 * 1024;
  in->max_analyze_duration = 3 * AV_TIME_BASE;
  in->max_streams = 64;
  if (!in->format_whitelist) {
    status = GETMEDIA_STREAM_INTERNAL_ERROR;
    goto cleanup;
  }
  if (avformat_open_input(&in, NULL, NULL, NULL) < 0 ||
      avformat_find_stream_info(in, NULL) < 0) {
    status = GETMEDIA_STREAM_UNSUPPORTED;
    goto cleanup;
  }
  if (avformat_alloc_output_context2(&out, NULL, container, NULL) < 0 || !out) {
    status = GETMEDIA_STREAM_UNSUPPORTED;
    goto cleanup;
  }
  out->io_open = deny_external;
  map = calloc(in->nb_streams, sizeof(*map));
  if (!map && in->nb_streams) {
    status = GETMEDIA_STREAM_INTERNAL_ERROR;
    goto cleanup;
  }
  for (unsigned i = 0; i < in->nb_streams; ++i) {
    AVCodecParameters *codec = in->streams[i]->codecpar;
    if ((codec->codec_type != AVMEDIA_TYPE_VIDEO &&
         codec->codec_type != AVMEDIA_TYPE_AUDIO &&
         codec->codec_type != AVMEDIA_TYPE_SUBTITLE) ||
        avformat_query_codec(out->oformat, codec->codec_id,
                             FF_COMPLIANCE_NORMAL) <= 0) {
      status = GETMEDIA_STREAM_UNSUPPORTED;
      goto cleanup;
    }
    AVStream *stream = avformat_new_stream(out, NULL);
    if (!stream || avcodec_parameters_copy(stream->codecpar, codec) < 0) {
      status = GETMEDIA_STREAM_INTERNAL_ERROR;
      goto cleanup;
    }
    stream->codecpar->codec_tag = 0;
    stream->time_base = in->streams[i]->time_base;
    map[i] = stream->index;
  }
  if (!in->nb_streams) {
    status = GETMEDIA_STREAM_UNSUPPORTED;
    goto cleanup;
  }
  output_fd = uv_fs_mkstemp(NULL, &temporary_request, pattern, NULL);
  temporary_created = 1;
  if (output_fd < 0)
    goto cleanup;
  file_io destination = {output_fd, 0};
  buffer = av_malloc(32768);
  if (!buffer) {
    status = GETMEDIA_STREAM_INTERNAL_ERROR;
    goto cleanup;
  }
  output_io = avio_alloc_context(buffer, 32768, 1, &destination, NULL,
                                 write_packet, seek_file);
  if (!output_io) {
    av_free(buffer);
    status = GETMEDIA_STREAM_INTERNAL_ERROR;
    goto cleanup;
  }
  out->pb = output_io;
  out->flags |= AVFMT_FLAG_CUSTOM_IO;
  if (avformat_write_header(out, NULL) < 0) {
    status = GETMEDIA_STREAM_UNSUPPORTED;
    goto cleanup;
  }
  packet = av_packet_alloc();
  if (!packet) {
    status = GETMEDIA_STREAM_INTERNAL_ERROR;
    goto cleanup;
  }
  uint64_t packets = 0;
  int result;
  while ((result = av_read_frame(in, packet)) >= 0) {
    if (packet->stream_index < 0 ||
        (unsigned)packet->stream_index >= in->nb_streams) {
      status = GETMEDIA_STREAM_INTERNAL_ERROR;
      goto cleanup;
    }
    AVStream *source_stream = in->streams[packet->stream_index];
    AVStream *dest_stream = out->streams[map[packet->stream_index]];
    av_packet_rescale_ts(packet, source_stream->time_base,
                         dest_stream->time_base);
    packet->stream_index = dest_stream->index;
    packet->pos = -1;
    /* Input packets are already in demux order. Avoid libavformat's unbounded
     * interleaving queue; write the packet immediately in that same order. */
    int write_result = av_write_frame(out, packet);
    av_packet_unref(packet);
    if (write_result < 0) {
      status = GETMEDIA_STREAM_IO_ERROR;
      goto cleanup;
    }
    if (packets == UINT64_MAX) {
      status = GETMEDIA_STREAM_LIMIT_EXCEEDED;
      goto cleanup;
    }
    ++packets;
    if (progress && !progress(packets, userdata)) {
      status = GETMEDIA_STREAM_CANCELLED;
      goto cleanup;
    }
  }
  if (result != AVERROR_EOF) {
    status = GETMEDIA_STREAM_IO_ERROR;
    goto cleanup;
  }
  if (av_write_trailer(out) < 0) {
    status = GETMEDIA_STREAM_IO_ERROR;
    goto cleanup;
  }
  avio_flush(output_io);
  if (output_io->error < 0) {
    status = GETMEDIA_STREAM_IO_ERROR;
    goto cleanup;
  }
  uv_fs_t sync_request;
  result = uv_fs_fsync(NULL, &sync_request, output_fd, NULL);
  uv_fs_req_cleanup(&sync_request);
  if (result < 0) {
    status = GETMEDIA_STREAM_IO_ERROR;
    goto cleanup;
  }
  result = close_file(output_fd);
  output_fd = -1;
  if (result < 0) {
    status = GETMEDIA_STREAM_IO_ERROR;
    goto cleanup;
  }
  uv_fs_t rename_request;
  result =
      uv_fs_rename(NULL, &rename_request, temporary_request.path, output, NULL);
  uv_fs_req_cleanup(&rename_request);
  status = result < 0 ? GETMEDIA_STREAM_IO_ERROR : GETMEDIA_STREAM_OK;
cleanup:
  av_packet_free(&packet);
  if (in)
    avformat_close_input(&in);
  if (out)
    avformat_free_context(out);
  free_io(&input_io);
  free_io(&output_io);
  if (output_fd >= 0)
    close_file(output_fd);
  if (temporary_created) {
    if (temporary_request.result >= 0 && status != GETMEDIA_STREAM_OK) {
      uv_fs_t req;
      (void)uv_fs_unlink(NULL, &req, temporary_request.path, NULL);
      uv_fs_req_cleanup(&req);
    }
    uv_fs_req_cleanup(&temporary_request);
  }
  close_file(input_fd);
  free(map);
  free(pattern);
  return status;
}
