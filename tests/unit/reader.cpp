#include <catch_amalgamated.hpp>
#include <getmedia/reader.h>

TEST_CASE("Reader options initialize and invalid calls clear outputs",
          "[reader]") {
  getmedia_reader_options options;
  getmedia_reader_options_init(&options);
  CHECK(options.struct_size == sizeof(options));
  CHECK(options.audio == GETMEDIA_READER_ENCODED);
  CHECK(options.video == GETMEDIA_READER_ENCODED);
  CHECK(options.transport == GETMEDIA_FORMAT_DIRECT);
  getmedia_reader *reader = reinterpret_cast<getmedia_reader *>(1);
  CHECK(getmedia_reader_open(nullptr, "https://example.com/media", &options,
                             &reader) == GETMEDIA_STREAM_INVALID_ARGUMENT);
  CHECK(reader == nullptr);
  getmedia_item *item = reinterpret_cast<getmedia_item *>(1);
  CHECK(getmedia_reader_next(nullptr, &item) ==
        GETMEDIA_STREAM_INVALID_ARGUMENT);
  CHECK(item == nullptr);
  getmedia_context_options context_options;
  getmedia_context_options_init(&context_options);
  getmedia_context *context = nullptr;
  REQUIRE(getmedia_context_create(&context_options, &context) ==
          GETMEDIA_STREAM_OK);
  options.representation_id = "invalid-for-direct";
  CHECK(getmedia_reader_open(context, "https://example.com/media", &options,
                             &reader) == GETMEDIA_STREAM_INVALID_ARGUMENT);
  CHECK(reader == nullptr);
  getmedia_context_close(context);
}

#ifndef GETMEDIA_TEST_READER_ENABLED
TEST_CASE("Reader reports unavailable without FFmpeg", "[reader]") {
  getmedia_context_options context_options;
  getmedia_context_options_init(&context_options);
  getmedia_context *context = nullptr;
  REQUIRE(getmedia_context_create(&context_options, &context) ==
          GETMEDIA_STREAM_OK);
  getmedia_reader_options options;
  getmedia_reader_options_init(&options);
  getmedia_reader *reader = nullptr;
  CHECK(getmedia_reader_open(context, "https://example.com/media", &options,
                             &reader) == GETMEDIA_STREAM_UNSUPPORTED);
  CHECK(reader == nullptr);
  getmedia_context_close(context);
}
#endif
