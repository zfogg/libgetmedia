#include <catch_amalgamated.hpp>

extern "C" {
int gm_test_hls_playlist(void);
int gm_test_dash_manifest(void);
int gm_test_recast_cleanup(void);
int gm_test_version(void);
int gm_test_youtube_extractor(void);
int gm_test_youtube_playlist(void);
int gm_test_youtube_js(void);
}

TEST_CASE("HLS playlists are parsed and validated", "[hls]") {
  REQUIRE(gm_test_hls_playlist() == 0);
}

TEST_CASE("DASH manifests are parsed and validated", "[dash]") {
  REQUIRE(gm_test_dash_manifest() == 0);
}

TEST_CASE("Recast scope cleanup executes", "[recast]") {
  REQUIRE(gm_test_recast_cleanup() == 0);
}

TEST_CASE("Library version is available", "[native]") {
  REQUIRE(gm_test_version() == 0);
}

TEST_CASE("YouTube extraction handles player responses", "[youtube]") {
  REQUIRE(gm_test_youtube_extractor() == 0);
}

TEST_CASE("YouTube playlists preserve entries across continuation pages",
          "[youtube][playlist]") {
  REQUIRE(gm_test_youtube_playlist() == 0);
}

TEST_CASE("YouTube JavaScript solver enforces inputs",
          "[youtube][javascript]") {
  REQUIRE(gm_test_youtube_js() == 0);
}
