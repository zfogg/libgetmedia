#include "context.h"
#include "reader_internal.h"
#include <errno.h>
#include <getmedia/download.h>
#include <getmedia/reader.h>
#include <libavcodec/avcodec.h>
#include <libavformat/avformat.h>
#include <libavutil/imgutils.h>
#include <libavutil/pixdesc.h>
#include <libavutil/samplefmt.h>
#include <limits.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <uv.h>

typedef struct reader_track {
  int index;
  int mode;
  int kind;
  int announced;
  int flushed;
  int format;
  int width, height, rate, channels;
  AVChannelLayout layout;
  AVCodecContext *decoder;
} reader_track;

struct getmedia_item {
  getmedia_item_info info;
  AVPacket *packet;
  AVFrame *frame;
  char *codec, *format, *layout;
  uint8_t *extra;
};

struct getmedia_reader {
  uv_mutex_t mutex;
  atomic_int cancelled;
  getmedia_stream *direct;
  getmedia_hls_stream *segmented;
  int transport;
  gm_runtime *runtime;
  char *seek_url;
  char seek_etag[1025];
  uint64_t seek_size, position;
  uint32_t timeout_ms;
  int seek_eof;
  getmedia_stream_status input_status;
  AVIOContext *io;
  AVFormatContext *format;
  AVPacket *packet;
  reader_track tracks[2];
  int track_count, announce_index, active_track, eof;
  getmedia_item *pending;
  struct getmedia_reader *children[2];
  getmedia_item *ready[2];
  int child_eof[2];
  int combined;
};

static char *copy_text(const char *s) {
  if (!s)
    return NULL;
  size_t n = strlen(s) + 1;
  char *p = malloc(n);
  if (p)
    memcpy(p, s, n);
  return p;
}

static int read_input(void *user, uint8_t *buffer, int size) {
  getmedia_reader *r = user;
  size_t count = 0;
  getmedia_stream_status status;
  uv_mutex_lock(&r->mutex);
  if (atomic_load(&r->cancelled)) {
    uv_mutex_unlock(&r->mutex);
    return AVERROR_EXIT;
  }
  getmedia_stream *direct = r->direct;
  getmedia_hls_stream *segmented = r->segmented;
  int seek_eof = r->seek_eof;
  if (direct)
    getmedia_stream_retain(direct);
  if (segmented)
    getmedia_hls_stream_retain(segmented);
  uv_mutex_unlock(&r->mutex);
  if (direct) {
    status = getmedia_stream_read(direct, buffer, (size_t)size, &count);
    getmedia_stream_release(direct);
  } else if (segmented) {
    status = getmedia_hls_stream_read(segmented, buffer, (size_t)size, &count);
    getmedia_hls_stream_release(segmented);
  } else
    return seek_eof ? AVERROR_EOF : AVERROR_EXIT;
  if (atomic_load(&r->cancelled))
    return AVERROR_EXIT;
  if (status == GETMEDIA_STREAM_OK && count) {
    if (count > UINT64_MAX - r->position)
      return AVERROR(EOVERFLOW);
    r->position += count;
    return (int)count;
  }
  if (status == GETMEDIA_STREAM_EOF)
    return AVERROR_EOF;
  r->input_status = status;
  return status == GETMEDIA_STREAM_CANCELLED ? AVERROR_EXIT : AVERROR(EIO);
}

static int deny_nested(AVFormatContext *format, AVIOContext **io,
                       const char *url, int flags, AVDictionary **options) {
  (void)format;
  (void)io;
  (void)url;
  (void)flags;
  (void)options;
  return AVERROR(EACCES);
}

static int64_t seek_input(void *user, int64_t offset, int whence) {
  getmedia_reader *r = user;
  if (atomic_load(&r->cancelled))
    return AVERROR_EXIT;
  int mode = whence & ~AVSEEK_FORCE;
  if (mode == AVSEEK_SIZE)
    return (int64_t)r->seek_size;
  int64_t base = mode == SEEK_SET   ? 0
                 : mode == SEEK_CUR ? (int64_t)r->position
                 : mode == SEEK_END ? (int64_t)r->seek_size
                                    : -1;
  if (base < 0 || (offset < 0 && offset < -base) ||
      (offset > 0 && base > INT64_MAX - offset))
    return AVERROR(EINVAL);
  uint64_t target = (uint64_t)(base + offset);
  if (target > r->seek_size)
    return AVERROR(EINVAL);
  if (target == r->position)
    return (int64_t)target;
  gm_stream *next = NULL;
  if (target < r->seek_size &&
      gm_runtime_open_validated_range(
          r->runtime, r->seek_url, (long)r->timeout_ms, 65536, target,
          r->seek_size - target, r->seek_etag, &next))
    return AVERROR(EIO);
  uv_mutex_lock(&r->mutex);
  if (atomic_load(&r->cancelled)) {
    uv_mutex_unlock(&r->mutex);
    gm_stream_close(next);
    return AVERROR_EXIT;
  }
  getmedia_stream *old = r->direct;
  r->direct = (getmedia_stream *)next;
  r->seek_eof = target == r->seek_size;
  r->position = target;
  uv_mutex_unlock(&r->mutex);
  if (old)
    getmedia_stream_close(old);
  return (int64_t)target;
}

void getmedia_reader_cancel(getmedia_reader *r) {
  if (!r)
    return;
  uv_mutex_lock(&r->mutex);
  atomic_store(&r->cancelled, 1);
  getmedia_stream *direct = r->direct;
  getmedia_hls_stream *segmented = r->segmented;
  r->direct = NULL;
  r->segmented = NULL;
  uv_mutex_unlock(&r->mutex);
  if (r->combined) {
    getmedia_reader_cancel(r->children[0]);
    getmedia_reader_cancel(r->children[1]);
  }
  if (direct)
    getmedia_stream_close(direct);
  if (segmented)
    getmedia_hls_stream_close(segmented);
}

void getmedia_item_release(getmedia_item *item) {
  if (!item)
    return;
  av_packet_free(&item->packet);
  av_frame_free(&item->frame);
  free(item->codec);
  free(item->format);
  free(item->layout);
  free(item->extra);
  free(item);
}

void getmedia_reader_close(getmedia_reader *r) {
  if (!r)
    return;
  getmedia_reader_cancel(r);
  for (int i = 0; i < 2; ++i) {
    getmedia_item_release(r->ready[i]);
    getmedia_reader_close(r->children[i]);
  }
  getmedia_item_release(r->pending);
  for (int i = 0; i < r->track_count; ++i) {
    avcodec_free_context(&r->tracks[i].decoder);
    av_channel_layout_uninit(&r->tracks[i].layout);
  }
  av_packet_free(&r->packet);
  if (r->format)
    avformat_close_input(&r->format);
  if (r->io) {
    av_freep(&r->io->buffer);
    avio_context_free(&r->io);
  }
  if (r->runtime)
    gm_runtime_release(r->runtime);
  free(r->seek_url);
  uv_mutex_destroy(&r->mutex);
  free(r);
}

static getmedia_stream_status reader_error(getmedia_reader *r) {
  if (atomic_load(&r->cancelled))
    return GETMEDIA_STREAM_CANCELLED;
  return r->input_status != GETMEDIA_STREAM_OK ? r->input_status
                                               : GETMEDIA_STREAM_UNSUPPORTED;
}

getmedia_stream_status
getmedia_reader_open(getmedia_context *ctx, const char *url,
                     const getmedia_reader_options *options,
                     getmedia_reader **out) {
  if (!out)
    return GETMEDIA_STREAM_INVALID_ARGUMENT;
  *out = NULL;
  if (!ctx || !url || !*url || !gm_reader_options_valid(options))
    return GETMEDIA_STREAM_INVALID_ARGUMENT;
  getmedia_reader *r = calloc(1, sizeof(*r));
  if (!r)
    return GETMEDIA_STREAM_INTERNAL_ERROR;
  if (uv_mutex_init(&r->mutex)) {
    free(r);
    return GETMEDIA_STREAM_INTERNAL_ERROR;
  }
  atomic_init(&r->cancelled, 0);
  if (options->audio_url) {
    r->combined = 1;
    getmedia_reader_options video = *options, audio = *options;
    video.audio_url = NULL;
    video.audio = GETMEDIA_READER_DISABLED;
    video.audio_representation_id = NULL;
    audio.audio_url = NULL;
    audio.video = GETMEDIA_READER_DISABLED;
    audio.transport = options->audio_transport;
    audio.representation_id = options->audio_representation_id;
    audio.audio_representation_id = NULL;
    getmedia_stream_status status =
        getmedia_reader_open(ctx, url, &video, &r->children[0]);
    if (status == GETMEDIA_STREAM_OK)
      status = getmedia_reader_open(ctx, options->audio_url, &audio,
                                    &r->children[1]);
    if (status != GETMEDIA_STREAM_OK) {
      getmedia_reader_close(r);
      return status;
    }
    *out = r;
    return GETMEDIA_STREAM_OK;
  }
  r->transport = (int)options->transport;
  r->active_track = -1;
  getmedia_stream_status status;
  if (r->transport == GETMEDIA_FORMAT_DIRECT) {
    getmedia_download_metadata metadata;
    getmedia_download_metadata_init(&metadata);
    status = getmedia_download_probe(ctx, url, options->timeout_ms, &metadata);
    if (status == GETMEDIA_STREAM_OK) {
      r->runtime = ctx->runtime;
      gm_runtime_retain(r->runtime);
      r->seek_url = copy_text(url);
      if (!r->seek_url) {
        getmedia_reader_close(r);
        return GETMEDIA_STREAM_INTERNAL_ERROR;
      }
      memcpy(r->seek_etag, metadata.strong_etag,
             strlen(metadata.strong_etag) + 1);
      r->seek_size = metadata.total_bytes;
      r->timeout_ms = options->timeout_ms;
      gm_stream *stream = NULL;
      if (gm_runtime_open_validated_range(r->runtime, r->seek_url,
                                          (long)r->timeout_ms, 65536, 0,
                                          r->seek_size, r->seek_etag, &stream))
        status = GETMEDIA_STREAM_INTERNAL_ERROR;
      else
        r->direct = (getmedia_stream *)stream;
    } else if (status == GETMEDIA_STREAM_UNSUPPORTED ||
               status == GETMEDIA_STREAM_NETWORK_ERROR) {
      status = getmedia_stream_open_url(ctx, url, options->timeout_ms, 65536,
                                        &r->direct);
    }
  } else if (r->transport == GETMEDIA_FORMAT_HLS)
    status = getmedia_hls_stream_open_url(
        ctx, url, options->timeout_ms, options->parallelism,
        options->max_segment_bytes, &r->segmented);
  else
    status = getmedia_dash_stream_open_url(
        ctx, url, options->representation_id, options->timeout_ms,
        options->parallelism, options->max_segment_bytes, &r->segmented);
  if (status != GETMEDIA_STREAM_OK) {
    getmedia_reader_close(r);
    return status;
  }
  unsigned char *buffer = av_malloc(32768);
  if (!buffer) {
    getmedia_reader_close(r);
    return GETMEDIA_STREAM_INTERNAL_ERROR;
  }
  r->io = avio_alloc_context(buffer, 32768, 0, r, read_input, NULL,
                             r->seek_url ? seek_input : NULL);
  if (!r->io) {
    av_free(buffer);
    getmedia_reader_close(r);
    return GETMEDIA_STREAM_INTERNAL_ERROR;
  }
  r->format = avformat_alloc_context();
  if (!r->format) {
    getmedia_reader_close(r);
    return GETMEDIA_STREAM_INTERNAL_ERROR;
  }
  r->format->pb = r->io;
  r->format->flags |= AVFMT_FLAG_CUSTOM_IO;
  r->format->io_open = deny_nested;
  r->format->probesize = 1024 * 1024;
  r->format->max_streams = 32;
  r->format->max_analyze_duration = 5 * AV_TIME_BASE;
  if (avformat_open_input(&r->format, NULL, NULL, NULL) < 0 ||
      avformat_find_stream_info(r->format, NULL) < 0) {
    status = reader_error(r);
    getmedia_reader_close(r);
    return status;
  }

  const enum AVMediaType types[2] = {AVMEDIA_TYPE_VIDEO, AVMEDIA_TYPE_AUDIO};

  const unsigned modes[2] = {options->video, options->audio};
  const int selected[2] = {options->video_track, options->audio_track};
  for (int i = 0; i < 2; ++i) {
    if (!modes[i])
      continue;
    int index = selected[i] >= 0
                    ? selected[i]
                    : av_find_best_stream(r->format, types[i], -1, -1, NULL, 0);
    if (selected[i] >= 0 &&
        ((unsigned)index >= r->format->nb_streams ||
         r->format->streams[index]->codecpar->codec_type != types[i])) {
      getmedia_reader_close(r);
      return GETMEDIA_STREAM_INVALID_ARGUMENT;
    }
    if (index < 0)
      continue;
    reader_track *t = &r->tracks[r->track_count++];
    t->index = index;
    t->mode = (int)modes[i];
    t->kind = i ? GETMEDIA_FORMAT_KIND_AUDIO : GETMEDIA_FORMAT_KIND_VIDEO;
    t->format = -1;
    if (t->mode == GETMEDIA_READER_DECODED) {
      AVCodecParameters *params = r->format->streams[index]->codecpar;
      const AVCodec *codec = avcodec_find_decoder(params->codec_id);
      if (!codec || !(t->decoder = avcodec_alloc_context3(codec)) ||
          avcodec_parameters_to_context(t->decoder, params) < 0) {
        getmedia_reader_close(r);
        return GETMEDIA_STREAM_UNSUPPORTED;
      }
      t->decoder->thread_count = 1;
      t->decoder->max_pixels = 33554432;
      if (avcodec_open2(t->decoder, codec, NULL) < 0) {
        getmedia_reader_close(r);
        return GETMEDIA_STREAM_UNSUPPORTED;
      }
    }
  }
  if (!r->track_count || !(r->packet = av_packet_alloc())) {
    getmedia_reader_close(r);
    return GETMEDIA_STREAM_UNSUPPORTED;
  }
  *out = r;
  return GETMEDIA_STREAM_OK;
}

static getmedia_item *new_item(reader_track *t, unsigned kind) {
  getmedia_item *item = calloc(1, sizeof(*item));
  if (item) {
    item->info.struct_size = sizeof(item->info);
    item->info.kind = kind;
    item->info.media_kind = (uint32_t)t->kind;
    item->info.track_index = (uint32_t)t->index;
  }
  return item;
}

static getmedia_item *format_item(getmedia_reader *r, reader_track *t,
                                  const AVFrame *frame) {
  getmedia_item *item = new_item(t, GETMEDIA_ITEM_FORMAT);
  if (!item)
    return NULL;
  AVCodecParameters *p = r->format->streams[t->index]->codecpar;
  const AVCodecDescriptor *desc = avcodec_descriptor_get(p->codec_id);
  item->codec = copy_text(desc ? desc->name : "unknown");
  if (frame) {
    const char *name =
        t->kind == GETMEDIA_FORMAT_KIND_AUDIO
            ? av_get_sample_fmt_name((enum AVSampleFormat)frame->format)
            : av_get_pix_fmt_name((enum AVPixelFormat)frame->format);
    item->format = copy_text(name ? name : "unknown");
    item->info.width = (uint32_t)frame->width;
    item->info.height = (uint32_t)frame->height;
    item->info.sample_rate = (uint32_t)frame->sample_rate;
    item->info.channels = (uint32_t)frame->ch_layout.nb_channels;
    if (t->kind == GETMEDIA_FORMAT_KIND_AUDIO) {
      char layout[128];
      if (av_channel_layout_describe(&frame->ch_layout, layout,
                                     sizeof(layout)) >= 0)
        item->layout = copy_text(layout);
    }
  } else {
    item->info.width = (uint32_t)p->width;
    item->info.height = (uint32_t)p->height;
    item->info.sample_rate = (uint32_t)p->sample_rate;
    item->info.channels = (uint32_t)p->ch_layout.nb_channels;
    if (t->kind == GETMEDIA_FORMAT_KIND_AUDIO && p->ch_layout.nb_channels > 0) {
      char layout[128];
      if (av_channel_layout_describe(&p->ch_layout, layout, sizeof(layout)) >=
          0)
        item->layout = copy_text(layout);
    }
    if (p->extradata_size > 0) {
      item->extra = malloc((size_t)p->extradata_size);
      if (item->extra)
        memcpy(item->extra, p->extradata, (size_t)p->extradata_size);
      item->info.codec_extra_size = (size_t)p->extradata_size;
    }
  }
  if (!item->codec || (frame && !item->format) ||
      (item->info.codec_extra_size && !item->extra)) {
    getmedia_item_release(item);
    return NULL;
  }
  item->info.codec = item->codec;
  item->info.format = item->format;
  item->info.channel_layout = item->layout;
  item->info.codec_extra = item->extra;
  return item;
}

static void set_time(getmedia_item *item, int64_t pts, int64_t duration,
                     AVRational tb) {
  if (pts != AV_NOPTS_VALUE) {
    item->info.has_pts = 1;
    item->info.pts_us = av_rescale_q(pts, tb, AV_TIME_BASE_Q);
  }
  if (duration > 0) {
    item->info.has_duration = 1;
    item->info.duration_us = av_rescale_q(duration, tb, AV_TIME_BASE_Q);
  }
}

static int frame_changed(reader_track *t, AVFrame *f) {
  return !t->announced || t->format != f->format || t->width != f->width ||
         t->height != f->height || t->rate != f->sample_rate ||
         t->channels != f->ch_layout.nb_channels ||
         (t->kind == GETMEDIA_FORMAT_KIND_AUDIO && t->announced &&
          av_channel_layout_compare(&t->layout, &f->ch_layout) != 0);
}

static getmedia_stream_status receive_frame(getmedia_reader *r, int index,
                                            getmedia_item **out) {
  reader_track *t = &r->tracks[index];
  AVFrame *f = av_frame_alloc();
  if (!f)
    return GETMEDIA_STREAM_INTERNAL_ERROR;
  int result = avcodec_receive_frame(t->decoder, f);
  if (result < 0) {
    av_frame_free(&f);
    return result == AVERROR(EAGAIN) || result == AVERROR_EOF
               ? GETMEDIA_STREAM_EOF
               : GETMEDIA_STREAM_DECODE_ERROR;
  }
  if ((t->kind == GETMEDIA_FORMAT_KIND_VIDEO &&
       (f->width <= 0 || f->height <= 0 ||
        (uint64_t)f->width * (uint64_t)f->height > 33554432)) ||
      (t->kind == GETMEDIA_FORMAT_KIND_AUDIO &&
       (f->sample_rate <= 0 || f->sample_rate > 384000 ||
        f->ch_layout.nb_channels <= 0 || f->ch_layout.nb_channels > 64 ||
        f->nb_samples <= 0 || f->nb_samples > 1048576))) {
    av_frame_free(&f);
    return GETMEDIA_STREAM_LIMIT_EXCEEDED;
  }
  if (t->kind == GETMEDIA_FORMAT_KIND_VIDEO) {
    const AVPixFmtDescriptor *desc =
        av_pix_fmt_desc_get((enum AVPixelFormat)f->format);
    if (!desc || (desc->flags & AV_PIX_FMT_FLAG_HWACCEL)) {
      av_frame_free(&f);
      return GETMEDIA_STREAM_UNSUPPORTED;
    }
  } else if (av_get_bytes_per_sample((enum AVSampleFormat)f->format) <= 0) {
    av_frame_free(&f);
    return GETMEDIA_STREAM_UNSUPPORTED;
  }
  getmedia_item *item = new_item(t, t->kind == GETMEDIA_FORMAT_KIND_AUDIO
                                        ? GETMEDIA_ITEM_AUDIO_FRAME
                                        : GETMEDIA_ITEM_VIDEO_FRAME);
  if (!item) {
    av_frame_free(&f);
    return GETMEDIA_STREAM_INTERNAL_ERROR;
  }
  item->frame = f;
  item->info.width = (uint32_t)f->width;
  item->info.height = (uint32_t)f->height;
  item->info.sample_rate = (uint32_t)f->sample_rate;
  item->info.channels = (uint32_t)f->ch_layout.nb_channels;
  item->info.samples = (uint32_t)f->nb_samples;
  item->info.plane_count =
      t->kind == GETMEDIA_FORMAT_KIND_AUDIO
          ? (av_sample_fmt_is_planar((enum AVSampleFormat)f->format)
                 ? item->info.channels
                 : 1)
          : 0;
  if (t->kind == GETMEDIA_FORMAT_KIND_VIDEO)
    for (int i = 0; i < AV_NUM_DATA_POINTERS && f->data[i]; ++i)
      ++item->info.plane_count;
  set_time(item, f->best_effort_timestamp, f->duration,
           r->format->streams[t->index]->time_base);
  if (frame_changed(t, f)) {
    getmedia_item *event = format_item(r, t, f);
    if (!event) {
      getmedia_item_release(item);
      return GETMEDIA_STREAM_INTERNAL_ERROR;
    }
    t->announced = 1;
    t->format = f->format;
    t->width = f->width;
    t->height = f->height;
    t->rate = f->sample_rate;
    t->channels = f->ch_layout.nb_channels;
    if (t->kind == GETMEDIA_FORMAT_KIND_AUDIO) {
      av_channel_layout_uninit(&t->layout);
      if (av_channel_layout_copy(&t->layout, &f->ch_layout) < 0) {
        getmedia_item_release(event);
        getmedia_item_release(item);
        return GETMEDIA_STREAM_INTERNAL_ERROR;
      }
    }
    r->pending = item;
    *out = event;
  } else
    *out = item;
  return GETMEDIA_STREAM_OK;
}

getmedia_stream_status getmedia_reader_next(getmedia_reader *r,
                                            getmedia_item **out) {
  if (!out)
    return GETMEDIA_STREAM_INVALID_ARGUMENT;
  *out = NULL;
  if (!r)
    return GETMEDIA_STREAM_INVALID_ARGUMENT;
  if (atomic_load(&r->cancelled))
    return GETMEDIA_STREAM_CANCELLED;
  if (r->combined) {
    for (int i = 0; i < 2; ++i) {
      if (!r->ready[i] && !r->child_eof[i]) {
        getmedia_stream_status status =
            getmedia_reader_next(r->children[i], &r->ready[i]);
        if (status == GETMEDIA_STREAM_EOF)
          r->child_eof[i] = 1;
        else if (status != GETMEDIA_STREAM_OK)
          return status;
        if (r->ready[i])
          r->ready[i]->info.source_index = (uint32_t)i;
      }
    }
    int index = r->ready[0] ? 0 : 1;
    if (!r->ready[index])
      return GETMEDIA_STREAM_EOF;
    if (r->ready[0] && r->ready[1]) {
      getmedia_item_info *a = &r->ready[0]->info, *b = &r->ready[1]->info;
      if (a->kind == GETMEDIA_ITEM_FORMAT)
        index = 0;
      else if (b->kind == GETMEDIA_ITEM_FORMAT)
        index = 1;
      else {
        int has_a = a->has_dts || a->has_pts, has_b = b->has_dts || b->has_pts;
        if (!has_a || !has_b)
          return GETMEDIA_STREAM_UNSUPPORTED;
        int64_t time_a = a->has_dts ? a->dts_us : a->pts_us;
        int64_t time_b = b->has_dts ? b->dts_us : b->pts_us;
        index = time_b < time_a ? 1 : 0;
      }
    }
    *out = r->ready[index];
    r->ready[index] = NULL;
    return GETMEDIA_STREAM_OK;
  }
  if (r->pending) {
    *out = r->pending;
    r->pending = NULL;
    return GETMEDIA_STREAM_OK;
  }
  while (r->announce_index < r->track_count) {
    reader_track *t = &r->tracks[r->announce_index++];
    if (t->mode == GETMEDIA_READER_ENCODED) {
      *out = format_item(r, t, NULL);
      return *out ? GETMEDIA_STREAM_OK : GETMEDIA_STREAM_INTERNAL_ERROR;
    }
  }
  for (;;) {
    if (r->active_track >= 0) {
      getmedia_stream_status status = receive_frame(r, r->active_track, out);
      if (status != GETMEDIA_STREAM_EOF)
        return status;
      r->active_track = -1;
    }
    if (r->eof) {
      for (int i = 0; i < r->track_count; ++i) {
        reader_track *t = &r->tracks[i];
        if (!t->decoder || t->flushed == 2)
          continue;
        if (!t->flushed) {
          if (avcodec_send_packet(t->decoder, NULL) < 0) {
            t->flushed = 2;
            continue;
          }
          t->flushed = 1;
        }
        getmedia_stream_status status = receive_frame(r, i, out);
        if (status == GETMEDIA_STREAM_OK)
          return status;
        if (status != GETMEDIA_STREAM_EOF)
          return status;
        t->flushed = 2;
      }
      return GETMEDIA_STREAM_EOF;
    }
    int result = av_read_frame(r->format, r->packet);
    if (result < 0) {
      if (result != AVERROR_EOF || (r->input_status != GETMEDIA_STREAM_OK &&
                                    r->input_status != GETMEDIA_STREAM_EOF))
        return reader_error(r);
      r->eof = 1;
      continue;
    }
    reader_track *t = NULL;
    int index = -1;
    for (int i = 0; i < r->track_count; ++i)
      if (r->tracks[i].index == r->packet->stream_index) {
        t = &r->tracks[i];
        index = i;
        break;
      }
    if (!t) {
      av_packet_unref(r->packet);
      continue;
    }
    if (t->mode == GETMEDIA_READER_ENCODED) {
      getmedia_item *item = new_item(t, GETMEDIA_ITEM_PACKET);
      if (!item || !(item->packet = av_packet_clone(r->packet))) {
        getmedia_item_release(item);
        av_packet_unref(r->packet);
        return GETMEDIA_STREAM_INTERNAL_ERROR;
      }
      item->info.plane_count = 1;
      item->info.keyframe = !!(r->packet->flags & AV_PKT_FLAG_KEY);
      set_time(item, r->packet->pts, r->packet->duration,
               r->format->streams[t->index]->time_base);
      if (r->packet->dts != AV_NOPTS_VALUE) {
        item->info.has_dts = 1;
        item->info.dts_us = av_rescale_q(
            r->packet->dts, r->format->streams[t->index]->time_base,
            AV_TIME_BASE_Q);
      }
      av_packet_unref(r->packet);
      *out = item;
      return GETMEDIA_STREAM_OK;
    }
    result = avcodec_send_packet(t->decoder, r->packet);
    av_packet_unref(r->packet);
    if (result < 0)
      return GETMEDIA_STREAM_DECODE_ERROR;
    r->active_track = index;
  }
}

getmedia_stream_status getmedia_item_get_info(const getmedia_item *item,
                                              getmedia_item_info *info) {
  if (!item || !info || info->struct_size < sizeof(*info))
    return GETMEDIA_STREAM_INVALID_ARGUMENT;
  *info = item->info;
  return GETMEDIA_STREAM_OK;
}

const uint8_t *getmedia_item_plane(const getmedia_item *item, uint32_t index,
                                   size_t *size, int *stride) {
  if (size)
    *size = 0;
  if (stride)
    *stride = 0;
  if (!item || !size || !stride || index >= item->info.plane_count)
    return NULL;
  if (item->packet) {
    *size = (size_t)item->packet->size;
    return item->packet->data;
  }
  AVFrame *f = item->frame;
  if (!f)
    return NULL;
  if (item->info.kind == GETMEDIA_ITEM_AUDIO_FRAME) {
    int b = av_get_bytes_per_sample((enum AVSampleFormat)f->format);
    if (b <= 0)
      return NULL;
    *size = (size_t)b * (size_t)f->nb_samples *
            (av_sample_fmt_is_planar((enum AVSampleFormat)f->format)
                 ? 1
                 : (size_t)f->ch_layout.nb_channels);
    *stride = b * (av_sample_fmt_is_planar((enum AVSampleFormat)f->format)
                       ? 1
                       : f->ch_layout.nb_channels);
    return f->extended_data[index];
  }
  const AVPixFmtDescriptor *desc =
      av_pix_fmt_desc_get((enum AVPixelFormat)f->format);
  if (!desc || index >= AV_NUM_DATA_POINTERS)
    return NULL;
  if (desc->flags & AV_PIX_FMT_FLAG_HWACCEL)
    return NULL;
  ptrdiff_t linesizes[4] = {0};
  size_t sizes[4] = {0};
  for (int i = 0; i < 4; ++i)
    linesizes[i] =
        f->linesize[i] < 0 ? -(ptrdiff_t)f->linesize[i] : f->linesize[i];
  if (index >= 4 ||
      av_image_fill_plane_sizes(sizes, (enum AVPixelFormat)f->format, f->height,
                                linesizes) < 0)
    return NULL;
  *stride = f->linesize[index];
  *size = sizes[index];
  return f->data[index];
}
