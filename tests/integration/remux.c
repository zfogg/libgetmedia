#include <getmedia/remux.h>
#include <stdio.h>
#include <string.h>

#define CHECK(c)                                                               \
  do {                                                                         \
    if (!(c)) {                                                                \
      fprintf(stderr, "failed line %d: %s\n", __LINE__, #c);                   \
      return 1;                                                                \
    }                                                                          \
  } while (0)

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

int main(int argc, char **argv) {
  CHECK(argc == 7);
  CHECK(put(argv[2], "keep"));
  CHECK(getmedia_remux_file(argv[1], argv[2], "webm", NULL, NULL) ==
        GETMEDIA_STREAM_UNSUPPORTED);
  CHECK(equals(argv[2], "keep"));
  uint64_t packets = 0;
  CHECK(getmedia_remux_file(argv[1], argv[2], "mp4", cancel, &packets) ==
        GETMEDIA_STREAM_CANCELLED);
  CHECK(packets == 1 && equals(argv[2], "keep"));
  CHECK(getmedia_remux_file(argv[3], argv[2], "mp4", NULL, NULL) ==
        GETMEDIA_STREAM_UNSUPPORTED);
  CHECK(equals(argv[2], "keep"));
  CHECK(getmedia_remux_file(argv[1], argv[2], "bad-format", NULL, NULL) ==
        GETMEDIA_STREAM_INVALID_ARGUMENT);
  CHECK(getmedia_remux_file(argv[1], argv[2], "mp4", NULL, NULL) ==
        GETMEDIA_STREAM_OK);
  CHECK(put(argv[2], "keep"));
  packets = 0;
  CHECK(getmedia_merge_files(argv[4], argv[5], argv[2], "mp4", cancel,
                             &packets) == GETMEDIA_STREAM_CANCELLED);
  CHECK(packets == 1 && equals(argv[2], "keep"));
  CHECK(getmedia_merge_files(argv[3], argv[5], argv[2], "mp4", NULL, NULL) ==
        GETMEDIA_STREAM_UNSUPPORTED);
  CHECK(equals(argv[2], "keep"));
  CHECK(getmedia_merge_files(argv[4], argv[5], argv[2], "mp4", NULL, NULL) ==
        GETMEDIA_STREAM_OK);
  CHECK(put(argv[6], "keep"));
  packets = 0;
  CHECK(getmedia_convert_audio_to_wav(argv[5], argv[6], cancel, &packets) ==
        GETMEDIA_STREAM_CANCELLED);
  CHECK(packets == 1 && equals(argv[6], "keep"));
  CHECK(getmedia_convert_audio_to_wav(argv[3], argv[6], NULL, NULL) ==
        GETMEDIA_STREAM_UNSUPPORTED);
  CHECK(equals(argv[6], "keep"));
  CHECK(getmedia_convert_audio_to_wav(argv[5], argv[6], NULL, NULL) ==
        GETMEDIA_STREAM_OK);
  return 0;
}
