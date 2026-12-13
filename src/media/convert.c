#include "ffmpeg_io.h"
#include <libswresample/swresample.h>

enum {
  MAX_AUDIO_CHANNELS = 8,
  MAX_AUDIO_RATE = 192000,
  MAX_AUDIO_SAMPLES = 131072
};

typedef struct audio_conversion {
  AVCodecContext *decoder;
  AVCodecContext *encoder;
  AVFormatContext *output;
  AVStream *track;
  SwrContext *resampler;
  AVPacket *encoded;
  int64_t next_sample;
  uint64_t packets;
  getmedia_remux_progress_fn progress;
  void *userdata;
} audio_conversion;

static getmedia_stream_status encode_audio(audio_conversion *state,
                                           AVFrame *frame) {
  int result = avcodec_send_frame(state->encoder, frame);
  if (result < 0 && result != AVERROR_EOF)
    return GETMEDIA_STREAM_IO_ERROR;
  while ((result = avcodec_receive_packet(state->encoder, state->encoded)) >=
         0) {
    av_packet_rescale_ts(state->encoded, state->encoder->time_base,
                         state->track->time_base);
    state->encoded->stream_index = state->track->index;
    state->encoded->pos = -1;
    int written = av_write_frame(state->output, state->encoded);
    av_packet_unref(state->encoded);
    if (written < 0)
      return GETMEDIA_STREAM_IO_ERROR;
    if (state->packets == UINT64_MAX)
      return GETMEDIA_STREAM_LIMIT_EXCEEDED;
    ++state->packets;
    if (state->progress && !state->progress(state->packets, state->userdata))
      return GETMEDIA_STREAM_CANCELLED;
  }
  return result == AVERROR(EAGAIN) || result == AVERROR_EOF
             ? GETMEDIA_STREAM_OK
             : GETMEDIA_STREAM_IO_ERROR;
}

static getmedia_stream_status
convert_frame(audio_conversion *state, const AVFrame *input, int *produced) {
  *produced = 0;
  int samples = input ? input->nb_samples : 0;
  if (input &&
      (samples < 0 || samples > MAX_AUDIO_SAMPLES ||
       input->format != state->decoder->sample_fmt ||
       input->sample_rate != state->decoder->sample_rate ||
       input->ch_layout.nb_channels != state->decoder->ch_layout.nb_channels ||
       (input->ch_layout.order != AV_CHANNEL_ORDER_UNSPEC &&
        av_channel_layout_compare(&input->ch_layout,
                                  &state->decoder->ch_layout) != 0)))
    return GETMEDIA_STREAM_UNSUPPORTED;
  int capacity = swr_get_out_samples(state->resampler, samples);
  if (capacity < 0 || capacity > MAX_AUDIO_SAMPLES)
    return GETMEDIA_STREAM_LIMIT_EXCEEDED;
  if (!capacity)
    return GETMEDIA_STREAM_OK;
  AVFrame *frame = av_frame_alloc();
  if (!frame)
    return GETMEDIA_STREAM_INTERNAL_ERROR;
  frame->format = state->encoder->sample_fmt;
  frame->sample_rate = state->encoder->sample_rate;
  frame->nb_samples = capacity;
  if (av_channel_layout_copy(&frame->ch_layout, &state->encoder->ch_layout) <
          0 ||
      av_frame_get_buffer(frame, 0) < 0) {
    av_frame_free(&frame);
    return GETMEDIA_STREAM_INTERNAL_ERROR;
  }
  int count = swr_convert(state->resampler, frame->extended_data, capacity,
                          input ? (const uint8_t **)input->extended_data : NULL,
                          samples);
  if (count < 0 || state->next_sample > INT64_MAX - count) {
    av_frame_free(&frame);
    return GETMEDIA_STREAM_IO_ERROR;
  }
  *produced = count;
  getmedia_stream_status status = GETMEDIA_STREAM_OK;
  if (count) {
    frame->nb_samples = count;
    frame->pts = state->next_sample;
    state->next_sample += count;
    status = encode_audio(state, frame);
  }
  av_frame_free(&frame);
  return status;
}

static getmedia_stream_status drain_decoder(audio_conversion *state,
                                            AVFrame *frame) {
  int result;
  while ((result = avcodec_receive_frame(state->decoder, frame)) >= 0) {
    int produced = 0;
    getmedia_stream_status status = convert_frame(state, frame, &produced);
    av_frame_unref(frame);
    if (status != GETMEDIA_STREAM_OK)
      return status;
  }
  return result == AVERROR(EAGAIN) || result == AVERROR_EOF
             ? GETMEDIA_STREAM_OK
             : GETMEDIA_STREAM_IO_ERROR;
}

getmedia_stream_status
getmedia_convert_audio_to_wav(const char *input, const char *output,
                              getmedia_remux_progress_fn progress,
                              void *userdata) {
  if (!input || !*input || !output || !*output)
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

  getmedia_stream_status status = GETMEDIA_STREAM_IO_ERROR;
  uv_fs_t request, temporary;
  int input_fd = uv_fs_open(NULL, &request, input, O_RDONLY, 0, NULL);
  uv_fs_req_cleanup(&request);
  int output_fd = -1, temporary_created = 0;
  file_io source = {input_fd, 0}, destination = {-1, 0};
  AVIOContext *input_io = NULL, *output_io = NULL;
  AVFormatContext *in = NULL;
  AVPacket *packet = NULL;
  AVFrame *frame = NULL;
  audio_conversion state = {.progress = progress, .userdata = userdata};
  if (input_fd < 0)
    goto cleanup_conversion;
  uint8_t *buffer = av_malloc(32768);
  if (!buffer) {
    status = GETMEDIA_STREAM_INTERNAL_ERROR;
    goto cleanup_conversion;
  }
  input_io = avio_alloc_context(buffer, 32768, 0, &source, read_packet, NULL,
                                seek_file);
  if (!input_io) {
    av_free(buffer);
    status = GETMEDIA_STREAM_INTERNAL_ERROR;
    goto cleanup_conversion;
  }
  in = avformat_alloc_context();
  if (!in) {
    status = GETMEDIA_STREAM_INTERNAL_ERROR;
    goto cleanup_conversion;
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
    goto cleanup_conversion;
  }
  if (avformat_open_input(&in, NULL, NULL, NULL) < 0 ||
      avformat_find_stream_info(in, NULL) < 0) {
    status = GETMEDIA_STREAM_UNSUPPORTED;
    goto cleanup_conversion;
  }
  int selected = av_find_best_stream(in, AVMEDIA_TYPE_AUDIO, -1, -1, NULL, 0);
  if (selected < 0) {
    status = GETMEDIA_STREAM_UNSUPPORTED;
    goto cleanup_conversion;
  }
  const AVCodec *decoder =
      avcodec_find_decoder(in->streams[selected]->codecpar->codec_id);
  const AVCodec *encoder = avcodec_find_encoder(AV_CODEC_ID_PCM_S16LE);
  if (!decoder || !encoder) {
    status = GETMEDIA_STREAM_UNSUPPORTED;
    goto cleanup_conversion;
  }
  state.decoder = avcodec_alloc_context3(decoder);
  state.encoder = avcodec_alloc_context3(encoder);
  if (!state.decoder || !state.encoder) {
    status = GETMEDIA_STREAM_INTERNAL_ERROR;
    goto cleanup_conversion;
  }
  if (avcodec_parameters_to_context(state.decoder,
                                    in->streams[selected]->codecpar) < 0 ||
      avcodec_open2(state.decoder, decoder, NULL) < 0 ||
      state.decoder->sample_fmt == AV_SAMPLE_FMT_NONE ||
      state.decoder->sample_rate <= 0 ||
      state.decoder->sample_rate > MAX_AUDIO_RATE ||
      state.decoder->ch_layout.nb_channels <= 0 ||
      state.decoder->ch_layout.nb_channels > MAX_AUDIO_CHANNELS) {
    status = GETMEDIA_STREAM_UNSUPPORTED;
    goto cleanup_conversion;
  }
  if (state.decoder->ch_layout.order == AV_CHANNEL_ORDER_UNSPEC) {
    int channels = state.decoder->ch_layout.nb_channels;
    av_channel_layout_uninit(&state.decoder->ch_layout);
    av_channel_layout_default(&state.decoder->ch_layout, channels);
  }
  state.encoder->sample_fmt = AV_SAMPLE_FMT_S16;
  state.encoder->sample_rate = state.decoder->sample_rate;
  state.encoder->time_base = (AVRational){1, state.encoder->sample_rate};
  if (av_channel_layout_copy(&state.encoder->ch_layout,
                             &state.decoder->ch_layout) < 0 ||
      avcodec_open2(state.encoder, encoder, NULL) < 0 ||
      swr_alloc_set_opts2(&state.resampler, &state.encoder->ch_layout,
                          state.encoder->sample_fmt, state.encoder->sample_rate,
                          &state.decoder->ch_layout, state.decoder->sample_fmt,
                          state.decoder->sample_rate, 0, NULL) < 0 ||
      swr_init(state.resampler) < 0) {
    status = GETMEDIA_STREAM_UNSUPPORTED;
    goto cleanup_conversion;
  }
  if (avformat_alloc_output_context2(&state.output, NULL, "wav", NULL) < 0 ||
      !state.output) {
    status = GETMEDIA_STREAM_UNSUPPORTED;
    goto cleanup_conversion;
  }
  state.output->io_open = deny_external;
  state.track = avformat_new_stream(state.output, NULL);
  if (!state.track || avcodec_parameters_from_context(state.track->codecpar,
                                                      state.encoder) < 0) {
    status = GETMEDIA_STREAM_INTERNAL_ERROR;
    goto cleanup_conversion;
  }
  state.track->time_base = state.encoder->time_base;
  output_fd = uv_fs_mkstemp(NULL, &temporary, pattern, NULL);
  temporary_created = 1;
  if (output_fd < 0)
    goto cleanup_conversion;
  destination.fd = output_fd;
  buffer = av_malloc(32768);
  if (!buffer) {
    status = GETMEDIA_STREAM_INTERNAL_ERROR;
    goto cleanup_conversion;
  }
  output_io = avio_alloc_context(buffer, 32768, 1, &destination, NULL,
                                 write_packet, seek_file);
  if (!output_io) {
    av_free(buffer);
    status = GETMEDIA_STREAM_INTERNAL_ERROR;
    goto cleanup_conversion;
  }
  state.output->pb = output_io;
  state.output->flags |= AVFMT_FLAG_CUSTOM_IO;
  if (avformat_write_header(state.output, NULL) < 0) {
    status = GETMEDIA_STREAM_UNSUPPORTED;
    goto cleanup_conversion;
  }
  packet = av_packet_alloc();
  state.encoded = av_packet_alloc();
  frame = av_frame_alloc();
  if (!packet || !state.encoded || !frame) {
    status = GETMEDIA_STREAM_INTERNAL_ERROR;
    goto cleanup_conversion;
  }
  int result;
  while ((result = av_read_frame(in, packet)) >= 0) {
    if (packet->stream_index != selected) {
      av_packet_unref(packet);
      continue;
    }
    if (packet->size < 0 || packet->size > 64 * 1024 * 1024) {
      status = GETMEDIA_STREAM_LIMIT_EXCEEDED;
      goto cleanup_conversion;
    }
    result = avcodec_send_packet(state.decoder, packet);
    av_packet_unref(packet);
    if (result < 0) {
      status = GETMEDIA_STREAM_IO_ERROR;
      goto cleanup_conversion;
    }
    status = drain_decoder(&state, frame);
    if (status != GETMEDIA_STREAM_OK)
      goto cleanup_conversion;
  }
  if (result != AVERROR_EOF || avcodec_send_packet(state.decoder, NULL) < 0) {
    status = GETMEDIA_STREAM_IO_ERROR;
    goto cleanup_conversion;
  }
  status = drain_decoder(&state, frame);
  if (status != GETMEDIA_STREAM_OK)
    goto cleanup_conversion;
  int produced;
  do {
    status = convert_frame(&state, NULL, &produced);
    if (status != GETMEDIA_STREAM_OK)
      goto cleanup_conversion;
  } while (produced);
  status = encode_audio(&state, NULL);
  if (status != GETMEDIA_STREAM_OK)
    goto cleanup_conversion;
  if (!state.packets || av_write_trailer(state.output) < 0) {
    status = GETMEDIA_STREAM_IO_ERROR;
    goto cleanup_conversion;
  }
  avio_flush(output_io);
  if (output_io->error < 0) {
    status = GETMEDIA_STREAM_IO_ERROR;
    goto cleanup_conversion;
  }
  int synced = uv_fs_fsync(NULL, &request, output_fd, NULL);
  uv_fs_req_cleanup(&request);
  int closed = close_file(output_fd);
  output_fd = -1;
  if (synced < 0 || closed < 0) {
    status = GETMEDIA_STREAM_IO_ERROR;
    goto cleanup_conversion;
  }
  result = uv_fs_rename(NULL, &request, temporary.path, output, NULL);
  uv_fs_req_cleanup(&request);
  status = result < 0 ? GETMEDIA_STREAM_IO_ERROR : GETMEDIA_STREAM_OK;
cleanup_conversion:
  av_packet_free(&packet);
  av_packet_free(&state.encoded);
  av_frame_free(&frame);
  swr_free(&state.resampler);
  avcodec_free_context(&state.decoder);
  avcodec_free_context(&state.encoder);
  if (in)
    avformat_close_input(&in);
  if (state.output)
    avformat_free_context(state.output);
  free_io(&input_io);
  free_io(&output_io);
  if (input_fd >= 0)
    close_file(input_fd);
  if (output_fd >= 0)
    close_file(output_fd);
  if (temporary_created) {
    if (temporary.result >= 0 && status != GETMEDIA_STREAM_OK) {
      (void)uv_fs_unlink(NULL, &request, temporary.path, NULL);
      uv_fs_req_cleanup(&request);
    }
    uv_fs_req_cleanup(&temporary);
  }
  free(pattern);
  return status;
}
