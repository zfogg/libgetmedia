#include <getmedia/download.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define CHECK(c)                                                               \
  do {                                                                         \
    if (!(c)) {                                                                \
      fprintf(stderr, "failed line %d: %s\n", __LINE__, #c);                   \
      return 1;                                                                \
    }                                                                          \
  } while (0)
typedef struct progress {
  uint64_t last;
  unsigned calls;
  int cancel;
} progress;
static int report(uint64_t written, void *user) {
  progress *p = user;
  if (written <= p->last)
    return 0;
  p->last = written;
  ++p->calls;
  return !p->cancel;
}
static int put(const char *path, const char *text) {
  FILE *f = fopen(path, "wb");
  if (!f)
    return 0;
  size_t size = strlen(text);
  int ok = fwrite(text, 1, size, f) == size;
  return fclose(f) == 0 && ok;
}
static int equals(const char *path, const char *text) {
  FILE *f = fopen(path, "rb");
  if (!f)
    return 0;
  char buffer[128];
  size_t n = fread(buffer, 1, sizeof(buffer), f);
  int ok = !ferror(f) && n == strlen(text) && !memcmp(buffer, text, n);
  fclose(f);
  return ok;
}
int main(int argc, char **argv) {
  CHECK(argc == 3);
  getmedia_context_options context_options;
  getmedia_context_options_init(&context_options);
  context_options.allow_private_network = 1;
  getmedia_context *context = NULL;
  CHECK(getmedia_context_create(&context_options, &context) ==
        GETMEDIA_STREAM_OK);
  getmedia_download_options options;
  getmedia_download_options_init(&options);
  progress p = {0};
  options.progress = report;
  options.userdata = &p;
  char url[1024];
  CHECK(snprintf(url, sizeof(url), "%sdirect", argv[1]) < (int)sizeof(url));
  CHECK(put(argv[2], "old"));
  CHECK(getmedia_download_file(context, url, argv[2], &options) ==
        GETMEDIA_STREAM_OK);
  CHECK(equals(argv[2], "direct media payload") && p.calls && p.last == 20);
  CHECK(put(argv[2], "keep"));
  p = (progress){.cancel = 1};
  CHECK(getmedia_download_file(context, url, argv[2], &options) ==
        GETMEDIA_STREAM_CANCELLED);
  CHECK(equals(argv[2], "keep") && p.calls == 1);
  CHECK(snprintf(url, sizeof(url), "%smissing", argv[1]) < (int)sizeof(url));
  p = (progress){0};
  CHECK(getmedia_download_file(context, url, argv[2], &options) ==
        GETMEDIA_STREAM_NETWORK_ERROR);
  CHECK(equals(argv[2], "keep"));
  CHECK(snprintf(url, sizeof(url), "%slist.m3u8", argv[1]) < (int)sizeof(url));
  options.transport = GETMEDIA_FORMAT_HLS;
  CHECK(getmedia_download_file(context, url, argv[2], &options) ==
        GETMEDIA_STREAM_OK);
  CHECK(equals(argv[2], "first-second-third"));
  CHECK(snprintf(url, sizeof(url), "%smanifest.mpd", argv[1]) <
        (int)sizeof(url));
  options.transport = GETMEDIA_FORMAT_DASH;
  options.representation_id = "video";
  p = (progress){0};
  CHECK(getmedia_download_file(context, url, argv[2], &options) ==
        GETMEDIA_STREAM_OK);
  CHECK(equals(argv[2], "first-second-third"));
  char bad_path[2048];
  CHECK(snprintf(bad_path, sizeof(bad_path), "%s/not-a-directory", argv[2]) <
        (int)sizeof(bad_path));
  CHECK(getmedia_download_file(context, url, bad_path, &options) ==
        GETMEDIA_STREAM_IO_ERROR);
  CHECK(equals(argv[2], "first-second-third"));
  getmedia_context_close(context);
  return 0;
}
