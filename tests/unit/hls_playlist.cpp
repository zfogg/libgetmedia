#include <catch_amalgamated.hpp>
extern "C" {
#include "../../src/media/hls/playlist.h"
}
#include <string>

#include <stdlib.h>
#include <string.h>

static getmedia_hls_status parse(const char *text, size_t max,
                                 getmedia_hls_playlist **out) {
  return getmedia_hls_parse(text, strlen(text), max, out);
}

static const char *vod =
    "#EXTM3U\r\n#EXT-X-TARGETDURATION:10\r\n"
    "#EXT-X-MEDIA-SEQUENCE:42\r\n#EXTINF:9.5,first\r\n"
    "one.ts\r\n#EXT-X-DISCONTINUITY\r\n"
    "#EXTINF:2.25,\r\ntwo.ts?token=x\r\n#EXT-X-ENDLIST\r\n";

TEST_CASE("HLS VOD playlist preserves segment metadata", "[hls]") {
  getmedia_hls_playlist *p = nullptr;
  REQUIRE(parse(vod, 2, &p) == GETMEDIA_HLS_OK);
  REQUIRE(p != nullptr);
  REQUIRE(p->count == 2);
  CHECK(p->media_sequence == 42);
  CHECK(p->end_list);
  CHECK(p->target_duration == 10);
  CHECK(p->segments[0].duration == 9.5);
  REQUIRE(p->segments[1].uri != nullptr);
  CHECK(std::string(p->segments[1].uri) == "two.ts?token=x");
  CHECK(p->segments[0].discontinuity == 0);
  CHECK(p->segments[1].discontinuity == 1);
  getmedia_hls_playlist_free(p);
  p = NULL;
}

TEST_CASE("HLS parses CMAF initialization and enforces limits", "[hls]") {
  getmedia_hls_playlist *p = nullptr;
  const char *cmaf = "#EXTM3U\n#EXT-X-TARGETDURATION:2\n"
                     "#EXT-X-MAP:URI=\"init.mp4\"\n"
                     "#EXT-X-MEDIA-SEQUENCE:9\n"
                     "#EXTINF:1,\nsegment.m4s\n#EXT-X-ENDLIST\n";
  REQUIRE(parse(cmaf, 2, &p) == GETMEDIA_HLS_OK);
  REQUIRE(p != nullptr);
  REQUIRE(p->count == 2);
  CHECK(p->media_sequence == 9);
  REQUIRE(p->segments[0].uri != nullptr);
  CHECK(std::string(p->segments[0].uri) == "init.mp4");
  REQUIRE(p->segments[1].uri != nullptr);
  CHECK(std::string(p->segments[1].uri) == "segment.m4s");
  getmedia_hls_playlist_free(p);
  p = NULL;
  CHECK(parse(cmaf, 1, &p) == GETMEDIA_HLS_LIMIT);
  CHECK(!p);
}

TEST_CASE("HLS validates byte ranges", "[hls]") {
  getmedia_hls_playlist *p = nullptr;
  const char *ranges = "#EXTM3U\n#EXT-X-TARGETDURATION:2\n"
                       "#EXT-X-MAP:URI=\"file.mp4\",BYTERANGE=\"4@0\"\n"
                       "#EXTINF:1,\n#EXT-X-BYTERANGE:3@4\nfile.mp4\n"
                       "#EXTINF:1,\n#EXT-X-BYTERANGE:2\nfile.mp4\n"
                       "#EXT-X-ENDLIST\n";
  REQUIRE(parse(ranges, 3, &p) == GETMEDIA_HLS_OK);
  REQUIRE(p != nullptr);
  REQUIRE(p->count == 3);
  CHECK(p->segments[0].range_length == 4);
  CHECK(p->segments[1].range_offset == 4);
  CHECK(p->segments[1].range_length == 3);
  CHECK(p->segments[2].range_offset == 7);
  CHECK(p->segments[2].range_length == 2);
  getmedia_hls_playlist_free(p);
  p = NULL;
  CHECK(parse("#EXTM3U\n#EXT-X-TARGETDURATION:2\n"
              "#EXT-X-MAP:URI=\"a\",BYTERANGE=\"3@0\"\n"
              "#EXTINF:1,\n#EXT-X-BYTERANGE:3\na\n",
              2, &p) == GETMEDIA_HLS_INVALID);
  CHECK(!p);
  CHECK(parse("#EXTM3U\n#EXT-X-TARGETDURATION:2\n#EXTINF:1,\n"
              "#EXT-X-BYTERANGE:3\na\n",
              2, &p) == GETMEDIA_HLS_INVALID);
  CHECK(!p);
  CHECK(parse("#EXTM3U\n#EXT-X-TARGETDURATION:2\n"
              "#EXTINF:1,\n#EXT-X-BYTERANGE:3@0\na\n"
              "#EXTINF:1,\n#EXT-X-BYTERANGE:3\nb\n",
              2, &p) == GETMEDIA_HLS_INVALID);
  CHECK(!p);
  CHECK(parse("#EXTM3U\n#EXT-X-TARGETDURATION:2\n#EXTINF:1,\n"
              "#EXT-X-BYTERANGE:3@18446744073709551615\na\n",
              2, &p) == GETMEDIA_HLS_INVALID);
  CHECK(!p);
  CHECK(parse("#EXTM3U\n#EXT-X-TARGETDURATION:2\n"
              "#EXT-X-MAP:URI=\"\"\n",
              2, &p) == GETMEDIA_HLS_INVALID);
  CHECK(!p);
}

TEST_CASE("HLS validates live and unsupported playlists", "[hls]") {
  getmedia_hls_playlist *p = nullptr;
  CHECK(parse(vod, 1, &p) == GETMEDIA_HLS_LIMIT);
  CHECK(!p);
  REQUIRE(parse("#EXTM3U\n#EXT-X-TARGETDURATION:2\n#EXTINF:2,\na.ts\n", 2,
                &p) == GETMEDIA_HLS_OK);
  REQUIRE(p != nullptr);
  CHECK(!p->end_list);
  REQUIRE(p->count == 1);
  getmedia_hls_playlist_free(p);
  p = NULL;
  CHECK(parse("#EXTM3U\n#EXT-X-TARGETDURATION:2\n#EXT-X-KEY:METHOD=AES-128\n",
              2, &p) == GETMEDIA_HLS_UNSUPPORTED);
  CHECK(!p);
  CHECK(parse("#EXTM3U\n#EXT-X-TARGETDURATION:2\n#EXT-X-BYTERANGE:10\n", 2,
              &p) == GETMEDIA_HLS_INVALID);
  CHECK(!p);
  CHECK(parse("#EXTM3U\n#EXT-X-STREAM-INF:BANDWIDTH=1\nx.m3u8\n", 2, &p) ==
        GETMEDIA_HLS_UNSUPPORTED);
  CHECK(!p);
  CHECK(parse("#EXTM3U\n#EXT-X-TARGETDURATION:2\n#EXTINF:1,\n", 2, &p) ==
        GETMEDIA_HLS_INVALID);
  CHECK(!p);
  CHECK(parse("#EXTM3U\n#EXT-X-TARGETDURATION:2\n#EXT-X-MEDIA-SEQUENCE:"
              "18446744073709551616\n",
              2, &p) == GETMEDIA_HLS_INVALID);
  CHECK(!p);
  CHECK(getmedia_hls_parse("#EXTM3U\0", 8, 2, &p) == GETMEDIA_HLS_INVALID);
  CHECK(!p);
}

TEST_CASE("HLS selects supported master variants", "[hls]") {
  const char *master =
      "#EXTM3U\n#EXT-X-STREAM-INF:BANDWIDTH=100,CODECS=\"avc1,mp4a\"\nlow."
      "m3u8\n"
      "#EXT-X-STREAM-INF:BANDWIDTH=900,AUDIO=\"group\"\nseparate.m3u8\n"
      "#EXT-X-STREAM-INF:BANDWIDTH=300\nhigh.m3u8\n";
  int is_master = 0;
  char *uri = NULL;
  CHECK(gm_hls_select_master(master, strlen(master), &is_master, &uri) ==
        GETMEDIA_HLS_OK);
  CHECK(is_master);
  REQUIRE(uri != nullptr);
  CHECK(std::string(uri) == "high.m3u8");
  free(uri);
  const char *separate =
      "#EXTM3U\n#EXT-X-STREAM-INF:BANDWIDTH=1,AUDIO=\"a\"\na.m3u8\n";
  CHECK(gm_hls_select_master(separate, strlen(separate), &is_master, &uri) ==
        GETMEDIA_HLS_UNSUPPORTED);
  CHECK(is_master);
  CHECK(!uri);
  const char *bad =
      "#EXTM3U\n#EXT-X-STREAM-INF:BANDWIDTH=99999999999999999999999\na\n";
  CHECK(gm_hls_select_master(bad, strlen(bad), &is_master, &uri) ==
        GETMEDIA_HLS_INVALID);
  CHECK(is_master);
  CHECK(!uri);
}
