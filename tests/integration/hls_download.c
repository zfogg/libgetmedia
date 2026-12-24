#include "../../src/media/dash/manifest.h"
#include "../../src/media/hls/download.h"
#include <stdio.h>
#include <string.h>
#include <uv.h>

#define CHECK(c)                                                               \
  do {                                                                         \
    if (!(c)) {                                                                \
      fprintf(stderr, "failed line %d: %s\n", __LINE__, #c);                   \
      return 1;                                                                \
    }                                                                          \
  } while (0)

typedef struct reader {
  gm_hls_download *download;
  int result;
  CURLcode error;
} reader;

static void read_wait(void *arg) {
  reader *r = arg;
  char byte;
  size_t count;
  r->result = gm_hls_download_read(r->download, &byte, 1, &count, &r->error);
}

int main(int argc, char **argv) {
  CHECK(argc == 3);
  gm_runtime *runtime = NULL;
  CHECK(!gm_runtime_create(1, &runtime));
  const char *text = "#EXTM3U\n#EXT-X-TARGETDURATION:2\n"
                     "#EXTINF:1,\nfirst\n#EXTINF:1,\nsecond\n"
                     "#EXTINF:1,\nthird\n#EXT-X-ENDLIST\n";
  getmedia_hls_playlist *playlist = NULL;
  CHECK(getmedia_hls_parse(text, strlen(text), 10, &playlist) ==
        GETMEDIA_HLS_OK);
  char base[1024];
  CHECK(snprintf(base, sizeof(base), "%shls/list.m3u8", argv[1]) <
        (int)sizeof(base));
  gm_hls_download *download = NULL;
  CHECK(gm_hls_download_create(runtime, base, playlist, 2, 1024, 5000,
                               &download) == GETMEDIA_HLS_OK);
  getmedia_hls_playlist_free(playlist);
  char output[32];
  size_t total = 0, count = 0;
  CURLcode error;
  int status;
  while ((status = gm_hls_download_read(download, output + total, 2, &count,
                                        &error)) == 0)
    total += count;
  CHECK(status == 1 && error == CURLE_OK && total == 18 &&
        !memcmp(output, "first-second-third", total));
  gm_hls_download_close(download);

  const char *mpd =
      "<MPD "
      "xmlns='urn:mpeg:dash:schema:mpd:2011'><BaseURL>hls/</"
      "BaseURL><Period><AdaptationSet><Representation "
      "id='video'><SegmentList><Initialization sourceURL='first'/><SegmentURL "
      "media='second'/><SegmentURL "
      "media='third'/></SegmentList></Representation></AdaptationSet></"
      "Period></MPD>";
  CHECK(gm_dash_parse(mpd, strlen(mpd), argv[1], "video", 10, &playlist) ==
        GETMEDIA_HLS_OK);
  CHECK(gm_hls_download_create(runtime, argv[1], playlist, 2, 1024, 5000,
                               &download) == GETMEDIA_HLS_OK);
  getmedia_hls_playlist_free(playlist);
  total = 0;
  while ((status = gm_hls_download_read(download, output + total, 2, &count,
                                        &error)) == 0)
    total += count;
  CHECK(status == 1 && total == 18 &&
        !memcmp(output, "first-second-third", total));
  gm_hls_download_close(download);

  const char *large =
      "#EXTM3U\n#EXT-X-TARGETDURATION:2\n#EXTINF:1,\nlarge\n#EXT-X-ENDLIST\n";
  CHECK(getmedia_hls_parse(large, strlen(large), 10, &playlist) ==
        GETMEDIA_HLS_OK);
  CHECK(gm_hls_download_create(runtime, base, playlist, 1, 100, 5000,
                               &download) == GETMEDIA_HLS_OK);
  getmedia_hls_playlist_free(playlist);
  CHECK(gm_hls_download_read(download, output, sizeof(output), &count,
                             &error) == -1 &&
        error == CURLE_WRITE_ERROR);
  gm_hls_download_close(download);

  const char *live = "#EXTM3U\n#EXT-X-TARGETDURATION:2\n#EXTINF:1,\nwait\n";
  CHECK(getmedia_hls_parse(live, strlen(live), 10, &playlist) ==
        GETMEDIA_HLS_OK);
  CHECK(gm_hls_download_create(runtime, base, playlist, 1, 1024, 5000,
                               &download) == GETMEDIA_HLS_UNSUPPORTED &&
        !download);
  getmedia_hls_playlist_free(playlist);

  const char *slow =
      "#EXTM3U\n#EXT-X-TARGETDURATION:2\n#EXTINF:1,\nwait\n#EXT-X-ENDLIST\n";
  CHECK(getmedia_hls_parse(slow, strlen(slow), 10, &playlist) ==
        GETMEDIA_HLS_OK);
  CHECK(gm_hls_download_create(runtime, base, playlist, 1, 1024, 5000,
                               &download) == GETMEDIA_HLS_OK);
  getmedia_hls_playlist_free(playlist);
  reader blocked = {download, 0, CURLE_OK};
  uv_thread_t thread;
  CHECK(!uv_thread_create(&thread, read_wait, &blocked));
  uv_sleep(30);
  gm_hls_download_cancel(download);
  CHECK(!uv_thread_join(&thread));
  CHECK(blocked.result == -1 && blocked.error == CURLE_ABORTED_BY_CALLBACK);
  gm_hls_download_close(download);
  CHECK(getmedia_hls_parse(slow, strlen(slow), 10, &playlist) ==
        GETMEDIA_HLS_OK);
  CHECK(gm_hls_download_create(runtime, base, playlist, 1, 1024, 5000,
                               &download) == GETMEDIA_HLS_OK);
  getmedia_hls_playlist_free(playlist);
  CHECK(!gm_runtime_close(runtime));
  CHECK(gm_hls_download_read(download, output, sizeof(output), &count,
                             &error) == -1 &&
        error == CURLE_ABORTED_BY_CALLBACK);
  gm_hls_download_close(download);
  return 0;
}
