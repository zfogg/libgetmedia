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

typedef struct merge_input {
  file_io file;
  AVIOContext *io;
  AVFormatContext *format;
  AVPacket *packet;
  AVStream *output_stream;
  int selected;
  int eof;
} merge_input;

static void merge_input_close(merge_input *input) {
  av_packet_free(&input->packet);
  if (input->format)
    avformat_close_input(&input->format);
  free_io(&input->io);
  if (input->file.fd >= 0)
    close_file(input->file.fd);
}

static getmedia_stream_status
merge_input_open(merge_input *input, const char *path, enum AVMediaType type) {
  uv_fs_t request;
  input->file.fd = uv_fs_open(NULL, &request, path, O_RDONLY, 0, NULL);
  uv_fs_req_cleanup(&request);
  if (input->file.fd < 0)
    return GETMEDIA_STREAM_IO_ERROR;
  uint8_t *buffer = av_malloc(32768);
  if (!buffer)
    return GETMEDIA_STREAM_INTERNAL_ERROR;
  input->io = avio_alloc_context(buffer, 32768, 0, &input->file, read_packet,
                                 NULL, seek_file);
  if (!input->io) {
    av_free(buffer);
    return GETMEDIA_STREAM_INTERNAL_ERROR;
  }
  input->format = avformat_alloc_context();
  if (!input->format)
    return GETMEDIA_STREAM_INTERNAL_ERROR;
  input->format->pb = input->io;
  input->format->flags |= AVFMT_FLAG_CUSTOM_IO;
  input->format->io_open = deny_external;
  input->format->format_whitelist =
      av_strdup("mov,matroska,webm,mpegts,mp3,ogg,wav,flac");
  input->format->probesize = 1024 * 1024;
  input->format->max_analyze_duration = 3 * AV_TIME_BASE;
  input->format->max_streams = 64;
  if (!input->format->format_whitelist)
    return GETMEDIA_STREAM_INTERNAL_ERROR;
  if (avformat_open_input(&input->format, NULL, NULL, NULL) < 0 ||
      avformat_find_stream_info(input->format, NULL) < 0)
    return GETMEDIA_STREAM_UNSUPPORTED;
  input->selected = av_find_best_stream(input->format, type, -1, -1, NULL, 0);
  if (input->selected < 0)
    return GETMEDIA_STREAM_UNSUPPORTED;
  input->packet = av_packet_alloc();
  return input->packet ? GETMEDIA_STREAM_OK : GETMEDIA_STREAM_INTERNAL_ERROR;
}

static getmedia_stream_status merge_next(merge_input *input) {
  int result;
  while ((result = av_read_frame(input->format, input->packet)) >= 0) {
    if (input->packet->stream_index != input->selected) {
      av_packet_unref(input->packet);
      continue;
    }
    if (input->packet->size < 0 || input->packet->size > 64 * 1024 * 1024 ||
        (input->packet->dts == AV_NOPTS_VALUE &&
         input->packet->pts == AV_NOPTS_VALUE)) {
      av_packet_unref(input->packet);
      return GETMEDIA_STREAM_UNSUPPORTED;
    }
    return GETMEDIA_STREAM_OK;
  }
  if (result != AVERROR_EOF)
    return GETMEDIA_STREAM_IO_ERROR;
  input->eof = 1;
  return GETMEDIA_STREAM_OK;
}

getmedia_stream_status
getmedia_merge_files(const char *video_input, const char *audio_input,
                     const char *output, const char *container,
                     getmedia_remux_progress_fn progress, void *userdata) {
  if (!video_input || !*video_input || !audio_input || !*audio_input ||
      !output || !*output || !container ||
      (strcmp(container, "mp4") && strcmp(container, "matroska") &&
       strcmp(container, "webm")))
    return GETMEDIA_STREAM_INVALID_ARGUMENT;
  size_t length = strlen(output);
  static const char suffix[] = ".getmedia-XXXXXX";
  if (length > SIZE_MAX - sizeof(suffix))
    return GETMEDIA_STREAM_INVALID_ARGUMENT;
  char *pattern = malloc(length + sizeof(suffix));
  if (!pattern)
    return GETMEDIA_STREAM_INTERNAL_ERROR;
  memcpy(pattern, output, length);
  memcpy(pattern + length, suffix, sizeof(suffix));
  merge_input inputs[2] = {{.file = {.fd = -1}}, {.file = {.fd = -1}}};
  AVFormatContext *out = NULL;
  AVIOContext *output_io = NULL;
  uv_fs_t temporary;
  int temporary_created = 0, output_fd = -1;
  getmedia_stream_status status =
      merge_input_open(&inputs[0], video_input, AVMEDIA_TYPE_VIDEO);
  if (status != GETMEDIA_STREAM_OK)
    goto cleanup_merge;
  status = merge_input_open(&inputs[1], audio_input, AVMEDIA_TYPE_AUDIO);
  if (status != GETMEDIA_STREAM_OK)
    goto cleanup_merge;
  if (avformat_alloc_output_context2(&out, NULL, container, NULL) < 0 || !out) {
    status = GETMEDIA_STREAM_UNSUPPORTED;
    goto cleanup_merge;
  }
  out->io_open = deny_external;
  for (int i = 0; i < 2; ++i) {
    AVStream *source = inputs[i].format->streams[inputs[i].selected];
    if (source->time_base.num <= 0 || source->time_base.den <= 0 ||
        avformat_query_codec(out->oformat, source->codecpar->codec_id,
                             FF_COMPLIANCE_NORMAL) <= 0) {
      status = GETMEDIA_STREAM_UNSUPPORTED;
      goto cleanup_merge;
    }
    inputs[i].output_stream = avformat_new_stream(out, NULL);
    if (!inputs[i].output_stream ||
        avcodec_parameters_copy(inputs[i].output_stream->codecpar,
                                source->codecpar) < 0) {
      status = GETMEDIA_STREAM_INTERNAL_ERROR;
      goto cleanup_merge;
    }
    inputs[i].output_stream->codecpar->codec_tag = 0;
    inputs[i].output_stream->time_base = source->time_base;
  }
  output_fd = uv_fs_mkstemp(NULL, &temporary, pattern, NULL);
  temporary_created = 1;
  if (output_fd < 0) {
    status = GETMEDIA_STREAM_IO_ERROR;
    goto cleanup_merge;
  }
  file_io destination = {output_fd, 0};
  uint8_t *buffer = av_malloc(32768);
  if (!buffer) {
    status = GETMEDIA_STREAM_INTERNAL_ERROR;
    goto cleanup_merge;
  }
  output_io = avio_alloc_context(buffer, 32768, 1, &destination, NULL,
                                 write_packet, seek_file);
  if (!output_io) {
    av_free(buffer);
    status = GETMEDIA_STREAM_INTERNAL_ERROR;
    goto cleanup_merge;
  }
  out->pb = output_io;
  out->flags |= AVFMT_FLAG_CUSTOM_IO;
  if (avformat_write_header(out, NULL) < 0) {
    status = GETMEDIA_STREAM_UNSUPPORTED;
    goto cleanup_merge;
  }
  for (int i = 0; i < 2; ++i) {
    status = merge_next(&inputs[i]);
    if (status != GETMEDIA_STREAM_OK)
      goto cleanup_merge;
    if (inputs[i].eof) {
      status = GETMEDIA_STREAM_UNSUPPORTED;
      goto cleanup_merge;
    }
  }
  uint64_t packets = 0;
  while (!inputs[0].eof || !inputs[1].eof) {
    int index = inputs[0].eof ? 1 : 0;
    if (!inputs[0].eof && !inputs[1].eof) {
      int64_t a = inputs[0].packet->dts != AV_NOPTS_VALUE
                      ? inputs[0].packet->dts
                      : inputs[0].packet->pts;
      int64_t b = inputs[1].packet->dts != AV_NOPTS_VALUE
                      ? inputs[1].packet->dts
                      : inputs[1].packet->pts;
      AVRational at = inputs[0].format->streams[inputs[0].selected]->time_base;
      AVRational bt = inputs[1].format->streams[inputs[1].selected]->time_base;
      index = av_compare_ts(a, at, b, bt) <= 0 ? 0 : 1;
    }
    merge_input *input = &inputs[index];
    AVStream *source = input->format->streams[input->selected];
    av_packet_rescale_ts(input->packet, source->time_base,
                         input->output_stream->time_base);
    input->packet->stream_index = input->output_stream->index;
    input->packet->pos = -1;
    int result = av_write_frame(out, input->packet);
    av_packet_unref(input->packet);
    if (result < 0) {
      status = GETMEDIA_STREAM_IO_ERROR;
      goto cleanup_merge;
    }
    if (packets == UINT64_MAX) {
      status = GETMEDIA_STREAM_LIMIT_EXCEEDED;
      goto cleanup_merge;
    }
    ++packets;
    if (progress && !progress(packets, userdata)) {
      status = GETMEDIA_STREAM_CANCELLED;
      goto cleanup_merge;
    }
    status = merge_next(input);
    if (status != GETMEDIA_STREAM_OK)
      goto cleanup_merge;
  }
  if (av_write_trailer(out) < 0) {
    status = GETMEDIA_STREAM_IO_ERROR;
    goto cleanup_merge;
  }
  avio_flush(output_io);
  if (output_io->error < 0) {
    status = GETMEDIA_STREAM_IO_ERROR;
    goto cleanup_merge;
  }
  uv_fs_t request;
  int sync_result = uv_fs_fsync(NULL, &request, output_fd, NULL);
  uv_fs_req_cleanup(&request);
  int close_result = close_file(output_fd);
  output_fd = -1;
  if (sync_result < 0 || close_result < 0) {
    status = GETMEDIA_STREAM_IO_ERROR;
    goto cleanup_merge;
  }
  int result = uv_fs_rename(NULL, &request, temporary.path, output, NULL);
  uv_fs_req_cleanup(&request);
  status = result < 0 ? GETMEDIA_STREAM_IO_ERROR : GETMEDIA_STREAM_OK;
cleanup_merge:
  if (out)
    avformat_free_context(out);
  free_io(&output_io);
  if (output_fd >= 0)
    close_file(output_fd);
  if (temporary_created) {
    if (temporary.result >= 0 && status != GETMEDIA_STREAM_OK) {
      uv_fs_t request;
      (void)uv_fs_unlink(NULL, &request, temporary.path, NULL);
      uv_fs_req_cleanup(&request);
    }
    uv_fs_req_cleanup(&temporary);
  }
  for (int i = 0; i < 2; ++i)
    merge_input_close(&inputs[i]);
  free(pattern);
  return status;
}
