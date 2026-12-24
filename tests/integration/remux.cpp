#include "catch_fixture.h"
#include <getmedia/remux.h>
#include <stdio.h>
#include <string.h>

static FILE *open_file(const char *path, const char *mode) {
#ifdef _MSC_VER
  FILE *file = NULL;
  return fopen_s(&file, path, mode) == 0 ? file : NULL;
#else
  return fopen(path, mode);
#endif
}

static int put(const char *path, const char *value) {
  FILE *f = open_file(path, "wb");
  if (!f)
    return 0;
  size_t length = strlen(value);
  int ok = fwrite(value, 1, length, f) == length;
  return fclose(f) == 0 && ok;
}

static int equals(const char *path, const char *value) {
  FILE *f = open_file(path, "rb");
  if (!f)
    return 0;
  char buffer[32];
  size_t n = fread(buffer, 1, sizeof(buffer), f);
  int ok = !ferror(f) && n == strlen(value) && !memcmp(buffer, value, n);
  fclose(f);
  return ok;
}

static int cancel(uint64_t packets, void *user) {
  *(uint64_t *)user = packets;
  return 0;
}

TEST_CASE("Remux, merge and conversion preserve output safety",
          "[integration]") {
  const char *argv[] = {"",
                        fixture_argument(1),
                        fixture_argument(2),
                        fixture_argument(3),
                        fixture_argument(4),
                        fixture_argument(5),
                        fixture_argument(6)};
  REQUIRE(put(argv[2], "keep"));
  REQUIRE(getmedia_remux_file(argv[1], argv[2], "webm", NULL, NULL) ==
          GETMEDIA_STREAM_UNSUPPORTED);
  REQUIRE(equals(argv[2], "keep"));
  uint64_t packets = 0;
  REQUIRE(getmedia_remux_file(argv[1], argv[2], "mp4", cancel, &packets) ==
          GETMEDIA_STREAM_CANCELLED);
  REQUIRE(packets == 1);
  REQUIRE(equals(argv[2], "keep"));
  REQUIRE(getmedia_remux_file(argv[3], argv[2], "mp4", NULL, NULL) ==
          GETMEDIA_STREAM_UNSUPPORTED);
  REQUIRE(equals(argv[2], "keep"));
  REQUIRE(getmedia_remux_file(argv[1], argv[2], "bad-format", NULL, NULL) ==
          GETMEDIA_STREAM_INVALID_ARGUMENT);
  REQUIRE(getmedia_remux_file(argv[1], argv[2], "mp4", NULL, NULL) ==
          GETMEDIA_STREAM_OK);
  REQUIRE(put(argv[2], "keep"));
  packets = 0;
  REQUIRE(getmedia_merge_files(argv[4], argv[5], argv[2], "mp4", cancel,
                               &packets) == GETMEDIA_STREAM_CANCELLED);
  REQUIRE(packets == 1);
  REQUIRE(equals(argv[2], "keep"));
  REQUIRE(getmedia_merge_files(argv[3], argv[5], argv[2], "mp4", NULL, NULL) ==
          GETMEDIA_STREAM_UNSUPPORTED);
  REQUIRE(equals(argv[2], "keep"));
  REQUIRE(getmedia_merge_files(argv[4], argv[5], argv[2], "mp4", NULL, NULL) ==
          GETMEDIA_STREAM_OK);
  REQUIRE(put(argv[6], "keep"));
  packets = 0;
  REQUIRE(getmedia_convert_audio_to_wav(argv[5], argv[6], cancel, &packets) ==
          GETMEDIA_STREAM_CANCELLED);
  REQUIRE(packets == 1);
  REQUIRE(equals(argv[6], "keep"));
  REQUIRE(getmedia_convert_audio_to_wav(argv[3], argv[6], NULL, NULL) ==
          GETMEDIA_STREAM_UNSUPPORTED);
  REQUIRE(equals(argv[6], "keep"));
  REQUIRE(getmedia_convert_audio_to_wav(argv[5], argv[6], NULL, NULL) ==
          GETMEDIA_STREAM_OK);
}
