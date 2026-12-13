#include <getmedia/media.h>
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
  char blocked_page[1024];
  CHECK(snprintf(blocked_page, sizeof(blocked_page), "%spage", argv[1]) <
        (int)sizeof(blocked_page));
  getmedia_media *blocked_media = NULL;
  CHECK(getmedia_extract_url(context, blocked_page, 5000, &blocked_media) ==
            GETMEDIA_STREAM_NETWORK_ERROR &&
        !blocked_media);
  CHECK(snprintf(blocked_page, sizeof(blocked_page),
                 "%sw/12345678-1234-1234-1234-123456789abc",
                 argv[1]) < (int)sizeof(blocked_page));
  CHECK(getmedia_extract_url(context, blocked_page, 5000, &blocked_media) ==
            GETMEDIA_STREAM_NETWORK_ERROR &&
        !blocked_media);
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
  char page[1024];
  CHECK(snprintf(page, sizeof(page), "%spage", argv[1]) < (int)sizeof(page));
  getmedia_media *media = NULL;
  CHECK(getmedia_extract_url(context, page, 5000, &media) ==
        GETMEDIA_STREAM_OK);
  CHECK(!strcmp(getmedia_media_title(media), "Sample & more"));
  CHECK(!strcmp(getmedia_media_description(media), "A description"));
  CHECK(getmedia_media_format_count(media) == 2);
  CHECK(getmedia_media_format_transport(media, 0) == GETMEDIA_FORMAT_HLS);
  CHECK(getmedia_media_format_transport(media, 1) == GETMEDIA_FORMAT_DIRECT);
  CHECK(strstr(getmedia_media_format_url(media, 0), "/hls/list.m3u8") != NULL);
  CHECK(getmedia_media_format_url(media, 2) == NULL &&
        getmedia_media_format_transport(media, 2) == -1);
  CHECK(snprintf(page, sizeof(page), "%snomedia", argv[1]) < (int)sizeof(page));
  getmedia_media *missing_media = NULL;
  CHECK(getmedia_extract_url(context, page, 5000, &missing_media) ==
            GETMEDIA_STREAM_UNSUPPORTED &&
        !missing_media);
  CHECK(snprintf(page, sizeof(page), "%smovie.MP4?token=abc", argv[1]) <
        (int)sizeof(page));
  getmedia_media *direct = NULL;
  CHECK(getmedia_extract_url(context, page, 5000, &direct) ==
        GETMEDIA_STREAM_OK);
  CHECK(getmedia_media_title(direct) == NULL &&
        getmedia_media_format_count(direct) == 1);
  getmedia_media_release(direct);
  CHECK(snprintf(page, sizeof(page),
                 "%svideos/watch/12345678-1234-1234-1234-123456789abc?x=1",
                 argv[1]) < (int)sizeof(page));
  getmedia_media *peer = NULL;
  CHECK(getmedia_extract_url(context, page, 5000, &peer) == GETMEDIA_STREAM_OK);
  CHECK(!strcmp(getmedia_media_title(peer), "PeerTube \xe2\x98\x83"));
  CHECK(!strcmp(getmedia_media_description(peer), "A video"));
  CHECK(getmedia_media_format_count(peer) == 2);
  CHECK(getmedia_media_format_transport(peer, 0) == GETMEDIA_FORMAT_DIRECT);
  CHECK(getmedia_media_format_transport(peer, 1) == GETMEDIA_FORMAT_HLS);
  CHECK(strstr(getmedia_media_format_url(peer, 1), "/hls/list") != NULL);
  getmedia_media_release(peer);
  CHECK(snprintf(page, sizeof(page), "%sw/23456789ABCDEFGHJKLMNP", argv[1]) <
        (int)sizeof(page));
  CHECK(getmedia_extract_url(context, page, 5000, &peer) == GETMEDIA_STREAM_OK);
  CHECK(getmedia_media_format_count(peer) == 2);
  getmedia_media_release(peer);
  CHECK(snprintf(page, sizeof(page), "%sw/gggggggg-gggg-gggg-gggg-gggggggggggg",
                 argv[1]) < (int)sizeof(page));
  CHECK(getmedia_extract_url(context, page, 5000, &peer) == GETMEDIA_STREAM_OK);
  CHECK(!strcmp(getmedia_media_title(peer), "Non-PeerTube path"));
  getmedia_media_release(peer);
  CHECK(snprintf(page, sizeof(page), "%sw/aaaaaaaa-aaaa-aaaa-aaaa-aaaaaaaaaaaa",
                 argv[1]) < (int)sizeof(page));
  CHECK(getmedia_extract_url(context, page, 5000, &peer) == GETMEDIA_STREAM_OK);
  CHECK(!strcmp(getmedia_media_title(peer), "Fallback page"));
  CHECK(getmedia_media_format_count(peer) == 1);
  getmedia_media_release(peer);
  CHECK(snprintf(page, sizeof(page), "%sw/bbbbbbbb-bbbb-bbbb-bbbb-bbbbbbbbbbbb",
                 argv[1]) < (int)sizeof(page));
  CHECK(getmedia_extract_url(context, page, 5000, &peer) == GETMEDIA_STREAM_OK);
  CHECK(!strcmp(getmedia_media_title(peer), "Malformed API fallback"));
  getmedia_media_release(peer);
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
        GETMEDIA_STREAM_OK);
  total = 0;
  while ((status = getmedia_hls_stream_read(hls, bytes + total,
                                            sizeof(bytes) - total, &count)) ==
         GETMEDIA_STREAM_OK)
    total += count;
  CHECK(status == GETMEDIA_STREAM_EOF && total == 12 &&
        !memcmp(bytes, "first-second", total));
  getmedia_hls_stream_close(hls);
  CHECK(snprintf(playlist, sizeof(playlist), "%shls/no-seq-live.m3u8",
                 argv[1]) < (int)sizeof(playlist));
  CHECK(getmedia_hls_stream_open_url(context, playlist, 5000, 2, 1024, &hls) ==
            GETMEDIA_STREAM_UNSUPPORTED &&
        !hls);
  CHECK(snprintf(playlist, sizeof(playlist), "%shls/gap.m3u8", argv[1]) <
        (int)sizeof(playlist));
  CHECK(getmedia_hls_stream_open_url(context, playlist, 5000, 2, 1024, &hls) ==
        GETMEDIA_STREAM_OK);
  total = 0;
  while ((status = getmedia_hls_stream_read(hls, bytes + total,
                                            sizeof(bytes) - total, &count)) ==
         GETMEDIA_STREAM_OK)
    total += count;
  CHECK(status == GETMEDIA_STREAM_NETWORK_ERROR && total == 6 &&
        !memcmp(bytes, "first-", total));
  getmedia_hls_stream_close(hls);
  CHECK(snprintf(playlist, sizeof(playlist), "%shls/stale.m3u8", argv[1]) <
        (int)sizeof(playlist));
  CHECK(getmedia_hls_stream_open_url(context, playlist, 5000, 2, 1024, &hls) ==
        GETMEDIA_STREAM_OK);
  total = 0;
  while ((status = getmedia_hls_stream_read(hls, bytes + total,
                                            sizeof(bytes) - total, &count)) ==
         GETMEDIA_STREAM_OK)
    total += count;
  CHECK(status == GETMEDIA_STREAM_EOF && total == 12 &&
        !memcmp(bytes, "first-second", total));
  getmedia_hls_stream_close(hls);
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
  CHECK(snprintf(playlist, sizeof(playlist), "%shls/template.mpd", argv[1]) <
        (int)sizeof(playlist));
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
  CHECK(snprintf(playlist, sizeof(playlist), "%shls/manifest.mpd", argv[1]) <
        (int)sizeof(playlist));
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
  CHECK(!strcmp(getmedia_media_title(media), "Sample & more"));
  getmedia_media_release(media);
  CHECK(getmedia_stream_read(stream, bytes, sizeof(bytes), &count) ==
            GETMEDIA_STREAM_CANCELLED &&
        count == 0);
  getmedia_stream_close(stream);
  return 0;
}
