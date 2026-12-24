#include "catch_fixture.h"
#include <getmedia/download.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct progress {
  uint64_t last;
  unsigned calls;
  int cancel;
  uint64_t cancel_after;
} progress;

typedef struct sink_buffer {
  char data[128];
  size_t length;
  int fail;
} sink_buffer;

static FILE *open_file(const char *path, const char *mode) {
#ifdef _MSC_VER
  FILE *file = NULL;
  return fopen_s(&file, path, mode) == 0 ? file : NULL;
#else
  return fopen(path, mode);
#endif
}

static getmedia_stream_status collect(const void *data, size_t size,
                                      void *user) {
  sink_buffer *sink = static_cast<sink_buffer *>(user);
  if (sink->fail || size > sizeof(sink->data) - sink->length)
    return GETMEDIA_STREAM_IO_ERROR;
  memcpy(sink->data + sink->length, data, size);
  sink->length += size;
  return GETMEDIA_STREAM_OK;
}

static int sink_equals(const sink_buffer *sink, const char *expected) {
  return sink->length == strlen(expected) &&
         !memcmp(sink->data, expected, sink->length);
}

static int report(uint64_t written, void *user) {
  progress *p = static_cast<progress *>(user);
  if (written <= p->last)
    return 0;
  p->last = written;
  ++p->calls;
  return !p->cancel && (!p->cancel_after || written < p->cancel_after);
}

static int put(const char *path, const char *text) {
  FILE *f = open_file(path, "wb");
  if (!f)
    return 0;
  size_t size = strlen(text);
  int ok = fwrite(text, 1, size, f) == size;
  return fclose(f) == 0 && ok;
}

static int equals(const char *path, const char *text) {
  FILE *f = open_file(path, "rb");
  if (!f)
    return 0;
  char buffer[128];
  size_t n = fread(buffer, 1, sizeof(buffer), f);
  int ok = !ferror(f) && n == strlen(text) && !memcmp(buffer, text, n);
  fclose(f);
  return ok;
}

static int file_size(const char *path, long expected) {
  FILE *f = open_file(path, "rb");
  if (!f)
    return 0;
  int ok = !fseek(f, 0, SEEK_END) && ftell(f) == expected;
  fclose(f);
  return ok;
}

TEST_CASE("Download API writes and resumes files", "[integration]") {
  const char *argv[] = {"", fixture_argument(1), fixture_argument(2)};
  getmedia_context_options context_options;
  getmedia_context_options_init(&context_options);
  context_options.allow_private_network = 1;
  getmedia_context *context = NULL;
  REQUIRE(getmedia_context_create(&context_options, &context) ==
          GETMEDIA_STREAM_OK);
  getmedia_download_options options;
  getmedia_download_options_init(&options);
  progress p = {};
  options.progress = report;
  options.userdata = &p;
  char url[1024];
  getmedia_download_metadata metadata;
  getmedia_download_metadata_init(&metadata);
  REQUIRE(snprintf(url, sizeof(url), "%sprobe-good", argv[1]) <
          (int)sizeof(url));
  REQUIRE(getmedia_download_probe(context, url, 5000, &metadata) ==
          GETMEDIA_STREAM_OK);
  REQUIRE(metadata.total_bytes == 20);
  REQUIRE(!strcmp(metadata.strong_etag, "\"version1\""));
  const char *bad_probes[] = {"probe-weak", "probe-missing", "probe-ignore",
                              "probe-unknown"};
  for (size_t i = 0; i < sizeof(bad_probes) / sizeof(bad_probes[0]); ++i) {
    REQUIRE(snprintf(url, sizeof(url), "%s%s", argv[1], bad_probes[i]) <
            (int)sizeof(url));
    REQUIRE(getmedia_download_probe(context, url, 5000, &metadata) ==
            GETMEDIA_STREAM_UNSUPPORTED);
    REQUIRE(!metadata.total_bytes);
    REQUIRE(!metadata.strong_etag[0]);
  }
  REQUIRE(snprintf(url, sizeof(url), "%sdirect", argv[1]) < (int)sizeof(url));
  REQUIRE(put(argv[2], "old"));
  REQUIRE(getmedia_download_file(context, url, argv[2], &options) ==
          GETMEDIA_STREAM_OK);
  REQUIRE(equals(argv[2], "direct media payload"));
  REQUIRE(p.calls);
  REQUIRE(p.last == 20);
  REQUIRE(snprintf(url, sizeof(url), "%sresume-good", argv[1]) <
          (int)sizeof(url));
  REQUIRE(put(argv[2], "direct"));
  p = (progress){0};
  REQUIRE(getmedia_download_resume_file(context, url, argv[2], argv[2], 20,
                                        "\"version1\"",
                                        &options) == GETMEDIA_STREAM_OK);
  REQUIRE(equals(argv[2], "direct media payload"));
  REQUIRE(p.calls);
  REQUIRE(p.last == 20);
  const char *bad_resume[] = {"resume-changed", "resume-ignore",
                              "resume-short"};
  for (size_t i = 0; i < sizeof(bad_resume) / sizeof(bad_resume[0]); ++i) {
    REQUIRE(snprintf(url, sizeof(url), "%s%s", argv[1], bad_resume[i]) <
            (int)sizeof(url));
    REQUIRE(put(argv[2], "direct"));
    p = (progress){0};
    REQUIRE(getmedia_download_resume_file(context, url, argv[2], argv[2], 20,
                                          "\"version1\"", &options) ==
            GETMEDIA_STREAM_NETWORK_ERROR);
    REQUIRE(equals(argv[2], "direct"));
  }
  REQUIRE(snprintf(url, sizeof(url), "%sresume-good", argv[1]) <
          (int)sizeof(url));
  p = (progress){.cancel = 1};
  REQUIRE(getmedia_download_resume_file(context, url, argv[2], argv[2], 20,
                                        "\"version1\"",
                                        &options) == GETMEDIA_STREAM_CANCELLED);
  REQUIRE(equals(argv[2], "direct"));
  REQUIRE(getmedia_download_resume_file(context, url, argv[2], argv[2], 20,
                                        "W/\"weak\"", &options) ==
          GETMEDIA_STREAM_INVALID_ARGUMENT);
  REQUIRE(snprintf(url, sizeof(url), "%sdirect", argv[1]) < (int)sizeof(url));
  sink_buffer sink = {};
  p = (progress){0};
  REQUIRE(getmedia_download_to_sink(context, url, &options, collect, &sink) ==
          GETMEDIA_STREAM_OK);
  REQUIRE(sink_equals(&sink, "direct media payload"));
  REQUIRE(p.last == sink.length);
  sink = (sink_buffer){.fail = 1};
  p = (progress){0};
  REQUIRE(getmedia_download_to_sink(context, url, &options, collect, &sink) ==
          GETMEDIA_STREAM_IO_ERROR);
  REQUIRE(!p.calls);
  REQUIRE(!sink.length);
  sink = (sink_buffer){0};
  p = (progress){.cancel = 1};
  REQUIRE(getmedia_download_to_sink(context, url, &options, collect, &sink) ==
          GETMEDIA_STREAM_CANCELLED);
  REQUIRE(p.calls == 1);
  REQUIRE(sink.length == p.last);
  REQUIRE(getmedia_download_to_sink(context, url, &options, NULL, &sink) ==
          GETMEDIA_STREAM_INVALID_ARGUMENT);
  REQUIRE(put(argv[2], "keep"));
  p = (progress){.cancel = 1};
  REQUIRE(getmedia_download_file(context, url, argv[2], &options) ==
          GETMEDIA_STREAM_CANCELLED);
  REQUIRE(equals(argv[2], "keep"));
  REQUIRE(p.calls == 1);
  REQUIRE(snprintf(url, sizeof(url), "%smissing", argv[1]) < (int)sizeof(url));
  p = (progress){0};
  sink = (sink_buffer){0};
  REQUIRE(getmedia_download_to_sink(context, url, &options, collect, &sink) ==
          GETMEDIA_STREAM_NETWORK_ERROR);
  REQUIRE(!sink.length);
  REQUIRE(!p.calls);
  REQUIRE(getmedia_download_file(context, url, argv[2], &options) ==
          GETMEDIA_STREAM_NETWORK_ERROR);
  REQUIRE(equals(argv[2], "keep"));
  REQUIRE(snprintf(url, sizeof(url), "%slist.m3u8", argv[1]) <
          (int)sizeof(url));
  options.transport = GETMEDIA_FORMAT_HLS;
  sink = (sink_buffer){0};
  p = (progress){0};
  REQUIRE(getmedia_download_to_sink(context, url, &options, collect, &sink) ==
          GETMEDIA_STREAM_OK);
  REQUIRE(sink_equals(&sink, "first-second-third"));
  p = (progress){0};
  REQUIRE(getmedia_download_file(context, url, argv[2], &options) ==
          GETMEDIA_STREAM_OK);
  REQUIRE(equals(argv[2], "first-second-third"));
  REQUIRE(snprintf(url, sizeof(url), "%scheckpoint", argv[1]) <
          (int)sizeof(url));
  options.transport = GETMEDIA_FORMAT_DIRECT;
  options.representation_id = NULL;
  p = (progress){.cancel = 1};
  REQUIRE(getmedia_download_checkpoint_file(context, url, argv[2], &options) ==
          GETMEDIA_STREAM_CANCELLED);
  REQUIRE(p.last > 0);
  REQUIRE(p.last < 150000);
  REQUIRE(equals(argv[2], "first-second-third"));
  p = (progress){0};
  REQUIRE(getmedia_download_checkpoint_file(context, url, argv[2], &options) ==
          GETMEDIA_STREAM_OK);
  REQUIRE(file_size(argv[2], 150000));
  REQUIRE(p.last == 150000);
  REQUIRE(put(argv[2], "keep"));
  REQUIRE(snprintf(url, sizeof(url), "%scheckpoint-full", argv[1]) <
          (int)sizeof(url));
  p = (progress){.cancel_after = 150000};
  REQUIRE(getmedia_download_checkpoint_file(context, url, argv[2], &options) ==
          GETMEDIA_STREAM_CANCELLED);
  REQUIRE(equals(argv[2], "keep"));
  p = (progress){0};
  REQUIRE(getmedia_download_checkpoint_file(context, url, argv[2], &options) ==
          GETMEDIA_STREAM_OK);
  REQUIRE(file_size(argv[2], 150000));
  char part[2048], meta[2048];
  REQUIRE(snprintf(part, sizeof(part), "%s.getmedia-part", argv[2]) <
          (int)sizeof(part));
  REQUIRE(snprintf(meta, sizeof(meta), "%s.getmedia-meta", argv[2]) <
          (int)sizeof(meta));
  REQUIRE(put(argv[2], "keep"));
  REQUIRE(snprintf(url, sizeof(url), "%scheckpoint-changing", argv[1]) <
          (int)sizeof(url));
  p = (progress){.cancel = 1};
  REQUIRE(getmedia_download_checkpoint_file(context, url, argv[2], &options) ==
          GETMEDIA_STREAM_CANCELLED);
  long checkpoint_size = (long)p.last;
  REQUIRE(checkpoint_size > 0);
  p = (progress){0};
  REQUIRE(getmedia_download_checkpoint_file(context, url, argv[2], &options) ==
          GETMEDIA_STREAM_NETWORK_ERROR);
  REQUIRE(equals(argv[2], "keep"));
  REQUIRE(file_size(part, checkpoint_size));
  REQUIRE(remove(part) == 0);
  REQUIRE(remove(meta) == 0);
  REQUIRE(put(part, "unrelated"));
  REQUIRE(snprintf(url, sizeof(url), "%scheckpoint", argv[1]) <
          (int)sizeof(url));
  REQUIRE(getmedia_download_checkpoint_file(context, url, argv[2], &options) ==
          GETMEDIA_STREAM_IO_ERROR);
  REQUIRE(equals(part, "unrelated"));
  REQUIRE(equals(argv[2], "keep"));
  REQUIRE(remove(part) == 0);
  REQUIRE(snprintf(url, sizeof(url), "%scheckpoint-seek-stable", argv[1]) <
          (int)sizeof(url));
  getmedia_seekable_stream *seekable = NULL;
  REQUIRE(getmedia_seekable_stream_open_url(context, url, 5000, 16384,
                                            &seekable) == GETMEDIA_STREAM_OK);
  REQUIRE(getmedia_seekable_stream_size(seekable) == 150000);
  unsigned char seek_buffer[16];
  size_t seek_count = 0;
  REQUIRE(getmedia_seekable_stream_read(seekable, seek_buffer,
                                        sizeof(seek_buffer),
                                        &seek_count) == GETMEDIA_STREAM_OK);
  REQUIRE(seek_count);
  REQUIRE(seek_buffer[0] == 0);
  REQUIRE(getmedia_seekable_stream_seek(seekable, 149999) ==
          GETMEDIA_STREAM_OK);
  REQUIRE(getmedia_seekable_stream_read(seekable, seek_buffer,
                                        sizeof(seek_buffer),
                                        &seek_count) == GETMEDIA_STREAM_OK);
  REQUIRE(seek_count == 1);
  REQUIRE(seek_buffer[0] == 149999 % 251);
  REQUIRE(getmedia_seekable_stream_read(seekable, seek_buffer,
                                        sizeof(seek_buffer),
                                        &seek_count) == GETMEDIA_STREAM_EOF);
  REQUIRE(getmedia_seekable_stream_seek(seekable, 150001) ==
          GETMEDIA_STREAM_INVALID_ARGUMENT);
  REQUIRE(getmedia_seekable_stream_seek(seekable, 150000) ==
          GETMEDIA_STREAM_OK);
  REQUIRE(getmedia_seekable_stream_read(seekable, seek_buffer,
                                        sizeof(seek_buffer),
                                        &seek_count) == GETMEDIA_STREAM_EOF);
  getmedia_seekable_stream_close(seekable);
  REQUIRE(snprintf(url, sizeof(url), "%scheckpoint-seek-changing", argv[1]) <
          (int)sizeof(url));
  REQUIRE(getmedia_seekable_stream_open_url(context, url, 5000, 16384,
                                            &seekable) == GETMEDIA_STREAM_OK);
  REQUIRE(getmedia_seekable_stream_read(seekable, seek_buffer,
                                        sizeof(seek_buffer),
                                        &seek_count) == GETMEDIA_STREAM_OK);
  REQUIRE(getmedia_seekable_stream_seek(seekable, 5) == GETMEDIA_STREAM_OK);
  REQUIRE(getmedia_seekable_stream_read(seekable, seek_buffer,
                                        sizeof(seek_buffer), &seek_count) ==
          GETMEDIA_STREAM_NETWORK_ERROR);
  getmedia_seekable_stream_close(seekable);
  getmedia_context *closing_context = NULL;
  REQUIRE(getmedia_context_create(&context_options, &closing_context) ==
          GETMEDIA_STREAM_OK);
  REQUIRE(snprintf(url, sizeof(url), "%scheckpoint", argv[1]) <
          (int)sizeof(url));
  REQUIRE(getmedia_seekable_stream_open_url(closing_context, url, 5000, 16384,
                                            &seekable) == GETMEDIA_STREAM_OK);
  getmedia_context_close(closing_context);
  REQUIRE(getmedia_seekable_stream_seek(seekable, 0) ==
          GETMEDIA_STREAM_CANCELLED);
  getmedia_seekable_stream_close(seekable);
  options.transport = GETMEDIA_FORMAT_HLS;
  REQUIRE(snprintf(url, sizeof(url), "%scmaf.m3u8", argv[1]) <
          (int)sizeof(url));
  p = (progress){0};
  REQUIRE(getmedia_download_file(context, url, argv[2], &options) ==
          GETMEDIA_STREAM_OK);
  REQUIRE(equals(argv[2], "first-second-third"));
  REQUIRE(snprintf(url, sizeof(url), "%sranges.m3u8", argv[1]) <
          (int)sizeof(url));
  p = (progress){0};
  REQUIRE(getmedia_download_file(context, url, argv[2], &options) ==
          GETMEDIA_STREAM_OK);
  REQUIRE(equals(argv[2], "first-second-third"));
  REQUIRE(snprintf(url, sizeof(url), "%sbad-range.m3u8", argv[1]) <
          (int)sizeof(url));
  p = (progress){0};
  REQUIRE(getmedia_download_file(context, url, argv[2], &options) ==
          GETMEDIA_STREAM_NETWORK_ERROR);
  REQUIRE(equals(argv[2], "first-second-third"));
  REQUIRE(snprintf(url, sizeof(url), "%smanifest.mpd", argv[1]) <
          (int)sizeof(url));
  options.transport = GETMEDIA_FORMAT_DASH;
  options.representation_id = "video";
  sink = (sink_buffer){0};
  p = (progress){0};
  REQUIRE(getmedia_download_to_sink(context, url, &options, collect, &sink) ==
          GETMEDIA_STREAM_OK);
  REQUIRE(sink_equals(&sink, "first-second-third"));
  p = (progress){0};
  REQUIRE(getmedia_download_file(context, url, argv[2], &options) ==
          GETMEDIA_STREAM_OK);
  REQUIRE(equals(argv[2], "first-second-third"));
  char bad_path[2048];
  REQUIRE(snprintf(bad_path, sizeof(bad_path), "%s/not-a-directory", argv[2]) <
          (int)sizeof(bad_path));
  REQUIRE(getmedia_download_file(context, url, bad_path, &options) ==
          GETMEDIA_STREAM_IO_ERROR);
  REQUIRE(equals(argv[2], "first-second-third"));
  getmedia_context_close(context);
}
