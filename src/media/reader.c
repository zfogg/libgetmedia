#include "reader_internal.h"
#include <string.h>

void getmedia_reader_options_init(getmedia_reader_options *o) {
  if (o) {
    memset(o, 0, sizeof(*o));
    o->struct_size = sizeof(*o);
    o->transport = GETMEDIA_FORMAT_DIRECT;
    o->video = GETMEDIA_READER_ENCODED;
    o->audio = GETMEDIA_READER_ENCODED;
    o->timeout_ms = 30000;
    o->parallelism = 2;
    o->max_segment_bytes = 4 * 1024 * 1024;
    o->video_track = -1;
    o->audio_track = -1;
  }
}

int gm_reader_options_valid(const getmedia_reader_options *o) {
  return o && o->struct_size >= sizeof(*o) &&
         o->transport <= GETMEDIA_FORMAT_DASH &&
         o->video <= GETMEDIA_READER_DECODED &&
         o->audio <= GETMEDIA_READER_DECODED && (o->video || o->audio) &&
         o->video_track >= -1 && o->audio_track >= -1 &&
         (!o->representation_id || o->transport == GETMEDIA_FORMAT_DASH) &&
         (!o->audio_url || (*o->audio_url && o->audio && o->video &&
                            o->audio_transport <= GETMEDIA_FORMAT_DASH)) &&
         (!o->audio_representation_id ||
          (o->audio_url && o->audio_transport == GETMEDIA_FORMAT_DASH));
}

getmedia_stream_status getmedia_reader_open_media(
    getmedia_context *context, const getmedia_media *media, size_t video_index,
    size_t audio_index, const getmedia_reader_options *options,
    getmedia_reader **out) {
  if (!out)
    return GETMEDIA_STREAM_INVALID_ARGUMENT;
  *out = NULL;
  if (!context || !media || !options ||
      options->struct_size < sizeof(*options) || options->audio_url ||
      (video_index == GETMEDIA_READER_NO_TRACK &&
       audio_index == GETMEDIA_READER_NO_TRACK))
    return GETMEDIA_STREAM_INVALID_ARGUMENT;
  size_t count = getmedia_media_format_count(media);
  if ((video_index != GETMEDIA_READER_NO_TRACK && video_index >= count) ||
      (audio_index != GETMEDIA_READER_NO_TRACK && audio_index >= count))
    return GETMEDIA_STREAM_INVALID_ARGUMENT;
  int video_kind = video_index == GETMEDIA_READER_NO_TRACK
                       ? -1
                       : getmedia_media_format_kind(media, video_index);
  int audio_kind = audio_index == GETMEDIA_READER_NO_TRACK
                       ? -1
                       : getmedia_media_format_kind(media, audio_index);
  if ((video_index != GETMEDIA_READER_NO_TRACK &&
       (video_kind != GETMEDIA_FORMAT_KIND_UNKNOWN &&
        video_kind != GETMEDIA_FORMAT_KIND_VIDEO &&
        video_kind != GETMEDIA_FORMAT_KIND_MUXED)) ||
      (audio_index != GETMEDIA_READER_NO_TRACK &&
       (audio_kind != GETMEDIA_FORMAT_KIND_UNKNOWN &&
        audio_kind != GETMEDIA_FORMAT_KIND_AUDIO &&
        audio_kind != GETMEDIA_FORMAT_KIND_MUXED)))
    return GETMEDIA_STREAM_INVALID_ARGUMENT;
  getmedia_reader_options copy = *options;
  size_t primary =
      video_index != GETMEDIA_READER_NO_TRACK ? video_index : audio_index;
  const char *url = getmedia_media_format_url(media, primary);
  int transport = getmedia_media_format_transport(media, primary);
  if (!url || transport < 0)
    return GETMEDIA_STREAM_INVALID_ARGUMENT;
  copy.transport = (uint32_t)transport;
  if (video_index == GETMEDIA_READER_NO_TRACK)
    copy.video = GETMEDIA_READER_DISABLED;
  if (audio_index == GETMEDIA_READER_NO_TRACK)
    copy.audio = GETMEDIA_READER_DISABLED;
  if (video_index != GETMEDIA_READER_NO_TRACK &&
      audio_index != GETMEDIA_READER_NO_TRACK && video_index != audio_index) {
    copy.audio_url = getmedia_media_format_url(media, audio_index);
    int audio_transport = getmedia_media_format_transport(media, audio_index);
    if (!copy.audio_url || audio_transport < 0)
      return GETMEDIA_STREAM_INVALID_ARGUMENT;
    copy.audio_transport = (uint32_t)audio_transport;
  }
  return getmedia_reader_open(context, url, &copy, out);
}

#ifndef GETMEDIA_READER_FFMPEG
getmedia_stream_status
getmedia_reader_open(getmedia_context *context, const char *url,
                     const getmedia_reader_options *options,
                     getmedia_reader **out) {
  if (!out)
    return GETMEDIA_STREAM_INVALID_ARGUMENT;
  *out = NULL;
  if (!context || !url || !*url || !gm_reader_options_valid(options))
    return GETMEDIA_STREAM_INVALID_ARGUMENT;
  return GETMEDIA_STREAM_UNSUPPORTED;
}

getmedia_stream_status getmedia_reader_next(getmedia_reader *reader,
                                            getmedia_item **out) {
  if (!out)
    return GETMEDIA_STREAM_INVALID_ARGUMENT;
  *out = NULL;
  if (!reader)
    return GETMEDIA_STREAM_INVALID_ARGUMENT;
  return GETMEDIA_STREAM_UNSUPPORTED;
}

void getmedia_reader_cancel(getmedia_reader *reader) { (void)reader; }

void getmedia_reader_close(getmedia_reader *reader) { (void)reader; }

getmedia_stream_status getmedia_item_get_info(const getmedia_item *item,
                                              getmedia_item_info *info) {
  (void)item;
  (void)info;
  return GETMEDIA_STREAM_INVALID_ARGUMENT;
}

const uint8_t *getmedia_item_plane(const getmedia_item *item, uint32_t index,
                                   size_t *size, int *stride) {
  (void)item;
  (void)index;
  if (size)
    *size = 0;
  if (stride)
    *stride = 0;
  return NULL;
}

void getmedia_item_release(getmedia_item *item) { (void)item; }
#endif
