#include <getmedia/stream.h>
#include <stdio.h>
#include <string.h>

#define CHECK(c)                                                               \
  do {                                                                         \
    if (!(c)) {                                                                \
      fprintf(stderr, "failed line %d: %s\n", __LINE__, #c);                   \
      return 1;                                                                \
    }                                                                          \
  } while (0)

int main(int argc, char **argv) {
  CHECK(argc == 3);
  getmedia_context_options options;
  getmedia_context_options_init(&options);
  getmedia_context *context = NULL;
  CHECK(getmedia_context_create(&options, &context) == GETMEDIA_STREAM_OK);
  getmedia_stream *stream = NULL;
  CHECK(getmedia_stream_open_url(context, argv[1], 5000, 16384, &stream) ==
        GETMEDIA_STREAM_OK);
  char bytes[32];
  size_t count = 0;
  CHECK(getmedia_stream_read(stream, bytes, sizeof(bytes), &count) ==
            GETMEDIA_STREAM_NETWORK_ERROR &&
        count == 0);
  getmedia_stream_close(stream);
  getmedia_context_close(context);

  options.allow_private_network = 1;
  CHECK(getmedia_context_create(&options, &context) == GETMEDIA_STREAM_OK);
  CHECK(getmedia_stream_open_url(context, argv[1], 5000, 16384, &stream) ==
        GETMEDIA_STREAM_OK);
  size_t total = 0;
  getmedia_stream_status status;
  while ((status = getmedia_stream_read(stream, bytes + total,
                                        sizeof(bytes) - total, &count)) ==
         GETMEDIA_STREAM_OK)
    total += count;
  CHECK(status == GETMEDIA_STREAM_EOF && count == 0 && total == 11 &&
        !memcmp(bytes, "hello media", 11));
  getmedia_stream_close(stream);
  char playlist[1024];
  CHECK(snprintf(playlist, sizeof(playlist), "%shls/list.m3u8", argv[1]) <
        (int)sizeof(playlist));
  getmedia_hls_stream *hls = NULL;
  CHECK(getmedia_hls_stream_open_url(context, playlist, 5000, 2, 1024, &hls) ==
        GETMEDIA_STREAM_OK);
  total = 0;
  while ((status = getmedia_hls_stream_read(hls, bytes + total,
                                            sizeof(bytes) - total, &count)) ==
         GETMEDIA_STREAM_OK)
    total += count;
  CHECK(status == GETMEDIA_STREAM_EOF && total == 18 &&
        !memcmp(bytes, "first-second-third", total));
  getmedia_hls_stream_close(hls);
  CHECK(snprintf(playlist, sizeof(playlist), "%shls/master.m3u8", argv[1]) <
        (int)sizeof(playlist));
  CHECK(getmedia_hls_stream_open_url(context, playlist, 5000, 2, 1024, &hls) ==
        GETMEDIA_STREAM_OK);
  total = 0;
  while ((status = getmedia_hls_stream_read(hls, bytes + total,
                                            sizeof(bytes) - total, &count)) ==
         GETMEDIA_STREAM_OK)
    total += count;
  CHECK(status == GETMEDIA_STREAM_EOF && total == 18 &&
        !memcmp(bytes, "first-second-third", total));
  getmedia_hls_stream_close(hls);
  CHECK(snprintf(playlist, sizeof(playlist), "%shls/separate.m3u8", argv[1]) <
        (int)sizeof(playlist));
  CHECK(getmedia_hls_stream_open_url(context, playlist, 5000, 2, 1024, &hls) ==
            GETMEDIA_STREAM_UNSUPPORTED &&
        !hls);
  CHECK(snprintf(playlist, sizeof(playlist), "%shls/live.m3u8", argv[1]) <
        (int)sizeof(playlist));
  CHECK(getmedia_hls_stream_open_url(context, playlist, 5000, 2, 1024, &hls) ==
            GETMEDIA_STREAM_UNSUPPORTED &&
        !hls);
  CHECK(snprintf(playlist, sizeof(playlist), "%shls/manifest.mpd", argv[1]) <
        (int)sizeof(playlist));
  getmedia_dash_stream *dash = NULL;
  CHECK(getmedia_dash_stream_open_url(context, playlist, "video", 5000, 2, 1024,
                                      &dash) == GETMEDIA_STREAM_OK);
  total = 0;
  while ((status = getmedia_dash_stream_read(dash, bytes + total,
                                             sizeof(bytes) - total, &count)) ==
         GETMEDIA_STREAM_OK)
    total += count;
  CHECK(status == GETMEDIA_STREAM_EOF && total == 18 &&
        !memcmp(bytes, "first-second-third", total));
  getmedia_dash_stream_close(dash);
  CHECK(getmedia_dash_stream_open_url(context, playlist, "missing", 5000, 2,
                                      1024, &dash) ==
            GETMEDIA_STREAM_INVALID_ARGUMENT &&
        !dash);
  char missing[1024];
  CHECK(snprintf(missing, sizeof(missing), "%smissing", argv[1]) <
        (int)sizeof(missing));
  CHECK(getmedia_stream_open_url(context, missing, 5000, 16384, &stream) ==
        GETMEDIA_STREAM_OK);
  CHECK(getmedia_stream_read(stream, bytes, sizeof(bytes), &count) ==
            GETMEDIA_STREAM_NETWORK_ERROR &&
        count == 0);
  getmedia_stream_close(stream);
  char redirect[1024];
  CHECK(snprintf(redirect, sizeof(redirect), "%sredirect", argv[1]) <
        (int)sizeof(redirect));
  CHECK(getmedia_stream_open_url(context, redirect, 5000, 16384, &stream) ==
        GETMEDIA_STREAM_OK);
  CHECK(getmedia_stream_read(stream, bytes, sizeof(bytes), &count) ==
            GETMEDIA_STREAM_NETWORK_ERROR &&
        count == 0);
  getmedia_stream_close(stream);
  char slow[1024];
  CHECK(snprintf(slow, sizeof(slow), "%sslow", argv[1]) < (int)sizeof(slow));
  CHECK(getmedia_stream_open_url(context, slow, 5000, 16384, &stream) ==
        GETMEDIA_STREAM_OK);
  getmedia_context_close(context);
  CHECK(getmedia_stream_read(stream, bytes, sizeof(bytes), &count) ==
            GETMEDIA_STREAM_CANCELLED &&
        count == 0);
  getmedia_stream_close(stream);
  return 0;
}
