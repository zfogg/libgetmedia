#include "catch_fixture.h"
#include <cstdint>
#include <getmedia/reader.h>
#include <string>

TEST_CASE("Reader delivers owned encoded packets and decoded frames",
          "[reader]") {
  const char *url = fixture_argument(1);
  getmedia_context_options context_options;
  getmedia_context_options_init(&context_options);
  context_options.allow_private_network = 1;
  getmedia_context *context = nullptr;
  REQUIRE(getmedia_context_create(&context_options, &context) ==
          GETMEDIA_STREAM_OK);
  getmedia_reader_options options;
  getmedia_reader_options_init(&options);
  SECTION("encoded tracks") {
    options.video = GETMEDIA_READER_ENCODED;
    options.audio = GETMEDIA_READER_ENCODED;
  }
  SECTION("decoded tracks") {
    options.video = GETMEDIA_READER_DECODED;
    options.audio = GETMEDIA_READER_DECODED;
  }
  SECTION("decoded video and encoded audio") {
    options.video = GETMEDIA_READER_DECODED;
    options.audio = GETMEDIA_READER_ENCODED;
  }
  SECTION("explicit track indexes") {
    options.video_track = 0;
    options.audio_track = 1;
  }
  getmedia_reader *reader = nullptr;
  REQUIRE(getmedia_reader_open(context, url, &options, &reader) ==
          GETMEDIA_STREAM_OK);
  REQUIRE(reader != nullptr);
  unsigned format_video = 0, format_audio = 0, video = 0, audio = 0;
  getmedia_item *kept = nullptr;
  getmedia_item *item = nullptr;
  getmedia_stream_status status;
  while ((status = getmedia_reader_next(reader, &item)) == GETMEDIA_STREAM_OK) {
    REQUIRE(item != nullptr);
    getmedia_item_info info{};
    info.struct_size = sizeof(info);
    REQUIRE(getmedia_item_get_info(item, &info) == GETMEDIA_STREAM_OK);
    if (info.kind == GETMEDIA_ITEM_FORMAT) {
      REQUIRE(info.codec != nullptr);
      if (info.media_kind == GETMEDIA_FORMAT_KIND_VIDEO) {
        ++format_video;
        CHECK(info.width == 32);
        CHECK(info.height == 32);
        if (options.video == GETMEDIA_READER_DECODED)
          CHECK(info.format != nullptr);
      }
      if (info.media_kind == GETMEDIA_FORMAT_KIND_AUDIO) {
        ++format_audio;
        CHECK(info.sample_rate == 8000);
        CHECK(info.channels == 1);
        if (options.audio == GETMEDIA_READER_DECODED)
          CHECK(info.format != nullptr);
      }
    } else {
      REQUIRE(info.plane_count > 0);
      CHECK(info.has_pts);
      if (info.media_kind == GETMEDIA_FORMAT_KIND_VIDEO)
        CHECK(info.kind == (options.video == GETMEDIA_READER_DECODED
                                ? GETMEDIA_ITEM_VIDEO_FRAME
                                : GETMEDIA_ITEM_PACKET));
      if (info.media_kind == GETMEDIA_FORMAT_KIND_AUDIO) {
        CHECK(info.kind == (options.audio == GETMEDIA_READER_DECODED
                                ? GETMEDIA_ITEM_AUDIO_FRAME
                                : GETMEDIA_ITEM_PACKET));
        if (info.kind == GETMEDIA_ITEM_AUDIO_FRAME)
          CHECK(info.samples > 0);
      }
      size_t size = 0;
      int stride = 0;
      REQUIRE(getmedia_item_plane(item, 0, &size, &stride) != nullptr);
      REQUIRE(size > 0);
      if (info.media_kind == GETMEDIA_FORMAT_KIND_VIDEO)
        ++video;
      if (info.media_kind == GETMEDIA_FORMAT_KIND_AUDIO)
        ++audio;
      if (!kept) {
        kept = item;
        item = nullptr;
      }
    }
    getmedia_item_release(item);
    item = nullptr;
  }
  CHECK(status == GETMEDIA_STREAM_EOF);
  CHECK(item == nullptr);
  CHECK(format_video >= 1);
  CHECK(format_audio >= 1);
  CHECK(video > 0);
  CHECK(audio > 0);
  REQUIRE(kept != nullptr);
  getmedia_reader_close(reader);
  getmedia_context_close(context);
  getmedia_item_info retained{};
  retained.struct_size = sizeof(retained);
  CHECK(getmedia_item_get_info(kept, &retained) == GETMEDIA_STREAM_OK);
  size_t size = 0;
  int stride = 0;
  CHECK(getmedia_item_plane(kept, 0, &size, &stride) != nullptr);
  CHECK(size > 0);
  getmedia_item_release(kept);
}

TEST_CASE("Reader rejects invalid options and supports cancellation",
          "[reader]") {
  getmedia_context_options context_options;
  getmedia_context_options_init(&context_options);
  context_options.allow_private_network = 1;
  getmedia_context *context = nullptr;
  REQUIRE(getmedia_context_create(&context_options, &context) ==
          GETMEDIA_STREAM_OK);
  getmedia_reader_options options;
  getmedia_reader_options_init(&options);
  options.video = 0;
  options.audio = 0;
  getmedia_reader *reader = nullptr;
  CHECK(getmedia_reader_open(context, fixture_argument(1), &options, &reader) ==
        GETMEDIA_STREAM_INVALID_ARGUMENT);
  CHECK(reader == nullptr);
  getmedia_reader_options_init(&options);
  options.video_track = 1;
  CHECK(getmedia_reader_open(context, fixture_argument(1), &options, &reader) ==
        GETMEDIA_STREAM_INVALID_ARGUMENT);
  CHECK(reader == nullptr);
  getmedia_reader_options_init(&options);
  const std::string source = fixture_argument(1);
  const std::string bad_url =
      source.substr(0, source.rfind('/') + 1) + "bad.mp4";
  CHECK(getmedia_reader_open(context, bad_url.c_str(), &options, &reader) ==
        GETMEDIA_STREAM_UNSUPPORTED);
  CHECK(reader == nullptr);
  REQUIRE(getmedia_reader_open(context, fixture_argument(1), &options,
                               &reader) == GETMEDIA_STREAM_OK);
  getmedia_reader_cancel(reader);
  getmedia_item *item = nullptr;
  CHECK(getmedia_reader_next(reader, &item) == GETMEDIA_STREAM_CANCELLED);
  CHECK(item == nullptr);
  getmedia_reader_close(reader);
  getmedia_context_close(context);
}

TEST_CASE("Reader handles HLS, DASH and separately sourced tracks",
          "[reader]") {
  const std::string base =
      std::string(fixture_argument(1))
          .substr(0, std::string(fixture_argument(1)).rfind('/') + 1);
  getmedia_context_options context_options;
  getmedia_context_options_init(&context_options);
  context_options.allow_private_network = 1;
  getmedia_context *context = nullptr;
  REQUIRE(getmedia_context_create(&context_options, &context) ==
          GETMEDIA_STREAM_OK);
  getmedia_reader_options options;
  getmedia_reader_options_init(&options);
  std::string url;
  std::string audio;
  SECTION("HLS") {
    options.transport = GETMEDIA_FORMAT_HLS;
    url = base + "list.m3u8";
  }
  SECTION("DASH") {
    options.transport = GETMEDIA_FORMAT_DASH;
    url = base + "manifest.mpd";
    options.representation_id = "sample";
  }
  SECTION("separate tracks") {
    url = base + "video.mp4";
    audio = base + "audio.mp4";
    options.audio_url = audio.c_str();
  }
  getmedia_reader *reader = nullptr;
  REQUIRE(getmedia_reader_open(context, url.c_str(), &options, &reader) ==
          GETMEDIA_STREAM_OK);
  unsigned video = 0, audio_count = 0;
  bool separate = options.audio_url != nullptr;
  int64_t previous_time = INT64_MIN;
  getmedia_item *item = nullptr;
  getmedia_stream_status status;
  while ((status = getmedia_reader_next(reader, &item)) == GETMEDIA_STREAM_OK) {
    getmedia_item_info info{};
    info.struct_size = sizeof(info);
    REQUIRE(getmedia_item_get_info(item, &info) == GETMEDIA_STREAM_OK);
    if (info.kind == GETMEDIA_ITEM_PACKET) {
      if (separate) {
        REQUIRE((info.has_dts || info.has_pts));
        const int64_t time = info.has_dts ? info.dts_us : info.pts_us;
        CHECK(time >= previous_time);
        previous_time = time;
      }
      if (info.media_kind == GETMEDIA_FORMAT_KIND_VIDEO) {
        ++video;
        CHECK(info.source_index == 0);
      }
      if (info.media_kind == GETMEDIA_FORMAT_KIND_AUDIO) {
        ++audio_count;
        CHECK(info.source_index == (separate ? 1U : 0U));
      }
    }
    getmedia_item_release(item);
    item = nullptr;
  }
  CHECK(status == GETMEDIA_STREAM_EOF);
  CHECK(video > 0);
  CHECK(audio_count > 0);
  getmedia_reader_close(reader);
  getmedia_context_close(context);
}

TEST_CASE("Reader emits a format event when video dimensions change",
          "[reader]") {
  const std::string source = fixture_argument(1);
  const std::string url =
      source.substr(0, source.rfind('/') + 1) + "changes.ts";
  getmedia_context_options context_options;
  getmedia_context_options_init(&context_options);
  context_options.allow_private_network = 1;
  getmedia_context *context = nullptr;
  REQUIRE(getmedia_context_create(&context_options, &context) ==
          GETMEDIA_STREAM_OK);
  getmedia_reader_options options;
  getmedia_reader_options_init(&options);
  options.video = GETMEDIA_READER_DECODED;
  options.audio = GETMEDIA_READER_DISABLED;
  getmedia_reader *reader = nullptr;
  REQUIRE(getmedia_reader_open(context, url.c_str(), &options, &reader) ==
          GETMEDIA_STREAM_OK);
  unsigned formats = 0;
  bool saw_32 = false, saw_64 = false;
  getmedia_item *item = nullptr;
  getmedia_stream_status status;
  while ((status = getmedia_reader_next(reader, &item)) == GETMEDIA_STREAM_OK) {
    getmedia_item_info info{};
    info.struct_size = sizeof(info);
    REQUIRE(getmedia_item_get_info(item, &info) == GETMEDIA_STREAM_OK);
    if (info.kind == GETMEDIA_ITEM_FORMAT) {
      ++formats;
      saw_32 |= info.width == 32;
      saw_64 |= info.width == 64;
    }
    getmedia_item_release(item);
    item = nullptr;
  }
  CHECK(status == GETMEDIA_STREAM_EOF);
  CHECK(formats >= 2);
  CHECK(saw_32);
  CHECK(saw_64);
  getmedia_reader_close(reader);
  getmedia_context_close(context);
}

TEST_CASE("Reader opens formats from an extraction snapshot", "[reader]") {
  getmedia_context_options context_options;
  getmedia_context_options_init(&context_options);
  context_options.allow_private_network = 1;
  getmedia_context *context = nullptr;
  REQUIRE(getmedia_context_create(&context_options, &context) ==
          GETMEDIA_STREAM_OK);
  getmedia_media *media = nullptr;
  REQUIRE(getmedia_extract_url(context, fixture_argument(1), 5000, &media) ==
          GETMEDIA_STREAM_OK);
  REQUIRE(getmedia_media_format_count(media) == 1);
  getmedia_reader_options options;
  getmedia_reader_options_init(&options);
  getmedia_reader *reader = nullptr;
  CHECK(getmedia_reader_open_media(context, media, 1, 1, &options, &reader) ==
        GETMEDIA_STREAM_INVALID_ARGUMENT);
  CHECK(reader == nullptr);
  REQUIRE(getmedia_reader_open_media(context, media, 0, 0, &options, &reader) ==
          GETMEDIA_STREAM_OK);
  getmedia_media_release(media);
  getmedia_item *item = nullptr;
  REQUIRE(getmedia_reader_next(reader, &item) == GETMEDIA_STREAM_OK);
  REQUIRE(item != nullptr);
  getmedia_item_release(item);
  getmedia_reader_close(reader);
  getmedia_context_close(context);
}

TEST_CASE("Reader seeks a tail-indexed MP4 through validated ranges",
          "[reader]") {
  const std::string source = fixture_argument(1);
  const std::string url = source.substr(0, source.rfind('/') + 1) + "seek.mp4";
  getmedia_context_options context_options;
  getmedia_context_options_init(&context_options);
  context_options.allow_private_network = 1;
  getmedia_context *context = nullptr;
  REQUIRE(getmedia_context_create(&context_options, &context) ==
          GETMEDIA_STREAM_OK);
  getmedia_reader_options options;
  getmedia_reader_options_init(&options);
  options.audio = GETMEDIA_READER_DISABLED;
  options.video = GETMEDIA_READER_DECODED;
  getmedia_reader *reader = nullptr;
  REQUIRE(getmedia_reader_open(context, url.c_str(), &options, &reader) ==
          GETMEDIA_STREAM_OK);
  unsigned frames = 0;
  getmedia_item *item = nullptr;
  getmedia_stream_status status;
  while ((status = getmedia_reader_next(reader, &item)) == GETMEDIA_STREAM_OK) {
    getmedia_item_info info{};
    info.struct_size = sizeof(info);
    REQUIRE(getmedia_item_get_info(item, &info) == GETMEDIA_STREAM_OK);
    if (info.kind == GETMEDIA_ITEM_VIDEO_FRAME)
      ++frames;
    getmedia_item_release(item);
    item = nullptr;
  }
  CHECK(status == GETMEDIA_STREAM_EOF);
  CHECK(frames == 20);
  getmedia_reader_close(reader);
  getmedia_context_close(context);
}
