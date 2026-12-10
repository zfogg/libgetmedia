#include "../../src/media/hls/playlist.h"
#ifdef NDEBUG
#undef NDEBUG
#endif
#include <assert.h>
#include <stdlib.h>
#include <string.h>

static getmedia_hls_status parse(const char *text, size_t max,
                                 getmedia_hls_playlist **out) {
  return getmedia_hls_parse(text, strlen(text), max, out);
}

int main(void) {
  getmedia_hls_playlist *p = NULL;
  const char *vod = "#EXTM3U\r\n#EXT-X-TARGETDURATION:10\r\n"
                    "#EXT-X-MEDIA-SEQUENCE:42\r\n#EXTINF:9.5,first\r\n"
                    "one.ts\r\n#EXT-X-DISCONTINUITY\r\n"
                    "#EXTINF:2.25,\r\ntwo.ts?token=x\r\n#EXT-X-ENDLIST\r\n";
  assert(parse(vod, 2, &p) == GETMEDIA_HLS_OK);
  assert(p && p->count == 2 && p->media_sequence == 42 && p->end_list);
  assert(p->target_duration == 10 && p->segments[0].duration == 9.5);
  assert(!strcmp(p->segments[1].uri, "two.ts?token=x"));
  assert(p->segments[0].discontinuity == 0 &&
         p->segments[1].discontinuity == 1);
  getmedia_hls_playlist_free(p);
  p = NULL;
  assert(parse(vod, 1, &p) == GETMEDIA_HLS_LIMIT && !p);
  assert(parse("#EXTM3U\n#EXT-X-TARGETDURATION:2\n#EXTINF:2,\na.ts\n", 2, &p) ==
         GETMEDIA_HLS_OK);
  assert(!p->end_list && p->count == 1);
  getmedia_hls_playlist_free(p);
  p = NULL;
  assert(parse("#EXTM3U\n#EXT-X-TARGETDURATION:2\n#EXT-X-KEY:METHOD=AES-128\n",
               2, &p) == GETMEDIA_HLS_UNSUPPORTED &&
         !p);
  assert(parse("#EXTM3U\n#EXT-X-TARGETDURATION:2\n#EXT-X-BYTERANGE:10\n", 2,
               &p) == GETMEDIA_HLS_UNSUPPORTED &&
         !p);
  assert(parse("#EXTM3U\n#EXT-X-STREAM-INF:BANDWIDTH=1\nx.m3u8\n", 2, &p) ==
             GETMEDIA_HLS_UNSUPPORTED &&
         !p);
  assert(parse("#EXTM3U\n#EXT-X-TARGETDURATION:2\n#EXTINF:1,\n", 2, &p) ==
             GETMEDIA_HLS_INVALID &&
         !p);
  assert(parse("#EXTM3U\n#EXT-X-TARGETDURATION:2\n#EXT-X-MEDIA-SEQUENCE:"
               "18446744073709551616\n",
               2, &p) == GETMEDIA_HLS_INVALID &&
         !p);
  assert(getmedia_hls_parse("#EXTM3U\0", 8, 2, &p) == GETMEDIA_HLS_INVALID &&
         !p);
  const char *master =
      "#EXTM3U\n#EXT-X-STREAM-INF:BANDWIDTH=100,CODECS=\"avc1,mp4a\"\nlow."
      "m3u8\n"
      "#EXT-X-STREAM-INF:BANDWIDTH=900,AUDIO=\"group\"\nseparate.m3u8\n"
      "#EXT-X-STREAM-INF:BANDWIDTH=300\nhigh.m3u8\n";
  int is_master = 0;
  char *uri = NULL;
  assert(gm_hls_select_master(master, strlen(master), &is_master, &uri) ==
         GETMEDIA_HLS_OK);
  assert(is_master && !strcmp(uri, "high.m3u8"));
  free(uri);
  const char *separate =
      "#EXTM3U\n#EXT-X-STREAM-INF:BANDWIDTH=1,AUDIO=\"a\"\na.m3u8\n";
  assert(gm_hls_select_master(separate, strlen(separate), &is_master, &uri) ==
             GETMEDIA_HLS_UNSUPPORTED &&
         is_master && !uri);
  const char *bad =
      "#EXTM3U\n#EXT-X-STREAM-INF:BANDWIDTH=99999999999999999999999\na\n";
  assert(gm_hls_select_master(bad, strlen(bad), &is_master, &uri) ==
             GETMEDIA_HLS_INVALID &&
         is_master && !uri);
  return 0;
}
