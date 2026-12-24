#pragma once

#include <getmedia/media.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct getmedia_reader getmedia_reader;

typedef struct getmedia_item getmedia_item;

#define GETMEDIA_READER_NO_TRACK SIZE_MAX

typedef enum getmedia_reader_mode {
  GETMEDIA_READER_DISABLED = 0,
  GETMEDIA_READER_ENCODED = 1,
  GETMEDIA_READER_DECODED = 2
} getmedia_reader_mode;

typedef enum getmedia_item_kind {
  GETMEDIA_ITEM_FORMAT = 1,
  GETMEDIA_ITEM_PACKET = 2,
  GETMEDIA_ITEM_VIDEO_FRAME = 3,
  GETMEDIA_ITEM_AUDIO_FRAME = 4
} getmedia_item_kind;

typedef struct getmedia_reader_options {
  uint32_t struct_size;
  uint32_t transport;
  uint32_t video;
  uint32_t audio;
  uint32_t timeout_ms;
  uint32_t parallelism;
  size_t max_segment_bytes;
  const char *representation_id;
  /* Optional separate audio source; the primary source supplies video. The
   * next available item from each is ordered by DTS, or PTS if DTS is absent.
   * Missing timestamps in either source return UNSUPPORTED. */
  const char *audio_url;
  uint32_t audio_transport;
  const char *audio_representation_id;
  /* Demuxed stream indexes; -1 selects the best available track. */
  int32_t video_track;
  int32_t audio_track;
} getmedia_reader_options;

/* Item-owned views remain valid until getmedia_item_release, independently of
 * the reader and context. Times are in microseconds; has_* indicates validity.
 * Frame planes and packet data are immutable. For planar audio plane_count
 * equals the number of channels; packed audio has one plane. */
typedef struct getmedia_item_info {
  uint32_t struct_size;
  uint32_t kind;
  uint32_t media_kind;
  uint32_t track_index;
  /* Zero for the primary source, one for an optional separate audio source. */
  uint32_t source_index;
  int64_t pts_us;
  int64_t dts_us;
  int64_t duration_us;
  uint32_t has_pts;
  uint32_t has_dts;
  uint32_t has_duration;
  uint32_t keyframe;
  uint32_t width;
  uint32_t height;
  uint32_t sample_rate;
  uint32_t channels;
  uint32_t samples;
  uint32_t plane_count;
  const char *codec;
  const char *format;
  const char *channel_layout;
  const uint8_t *codec_extra;
  size_t codec_extra_size;
} getmedia_item_info;

GETMEDIA_API void
getmedia_reader_options_init(getmedia_reader_options *options);

/* URL is a selected direct, HLS, or DASH transport URL, not a watch page.
 * Opening may block; context close must be serialized with open. Each reader
 * has one consumer. The caller must serialize close with next and cancel;
 * cancel may run concurrently with next and wakes a blocked read. Builds
 * without FFmpeg return UNSUPPORTED. Non-seekable inputs that require a seek
 * to open return UNSUPPORTED. Outputs are cleared on failure. */
GETMEDIA_API getmedia_stream_status getmedia_reader_open(
    getmedia_context *context, const char *url,
    const getmedia_reader_options *options, getmedia_reader **out);

/* Open selected format indexes from an extraction snapshot. Use the same index
 * for both tracks when selecting a muxed format, or NO_TRACK to omit a track.
 * The snapshot is borrowed for this synchronous call; an audio_url override
 * in options is invalid. */
GETMEDIA_API getmedia_stream_status getmedia_reader_open_media(
    getmedia_context *context, const getmedia_media *media, size_t video_index,
    size_t audio_index, const getmedia_reader_options *options,
    getmedia_reader **out);

/* Returns OK with one owned item, EOF after decoder drain, or a distinct error.
 * Format items precede packets/frames and are emitted again when format
 * changes. Output is NULL on EOF or failure. */
GETMEDIA_API getmedia_stream_status
getmedia_reader_next(getmedia_reader *reader, getmedia_item **out);

GETMEDIA_API void getmedia_reader_cancel(getmedia_reader *reader);

GETMEDIA_API void getmedia_reader_close(getmedia_reader *reader);

/* Copy metadata into an initialized struct; strings and bytes are borrowed from
 * item. The caller sets struct_size to sizeof(getmedia_item_info). */
GETMEDIA_API getmedia_stream_status
getmedia_item_get_info(const getmedia_item *item, getmedia_item_info *info);

/* Returns NULL for an invalid plane. For packets plane zero contains the
 * encoded packet. For frames stride is in bytes and can be negative for video;
 * then the pointer addresses the first logical row, not the lowest address.
 * Packed audio stride spans one sample across all channels; planar audio
 * stride spans one channel sample. */
GETMEDIA_API const uint8_t *getmedia_item_plane(const getmedia_item *item,
                                                uint32_t index, size_t *size,
                                                int *stride);

GETMEDIA_API void getmedia_item_release(getmedia_item *item);

#ifdef __cplusplus
}
#endif
