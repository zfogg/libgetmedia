#include <catch_amalgamated.hpp>
extern "C" {
#include "../../src/extractors/youtube_js.h"
}
#include <cstdlib>
#include <fstream>
#include <iterator>
#include <memory>
#include <string>

TEST_CASE("YouTube JavaScript solver rejects invalid inputs",
          "[youtube][javascript]") {
  char *result = nullptr;
  CHECK(gm_youtube_js_solve("x", 8 * 1024 * 1024 + 1, "[]", &result) != 0);
  CHECK(result == nullptr);
  CHECK(gm_youtube_js_solve("bad", 3, "not-json", &result) != 0);
  CHECK(result == nullptr);
}

TEST_CASE("YouTube JavaScript solver handles the optional player fixture",
          "[youtube][javascript]") {
  const char *fixture = std::getenv("GETMEDIA_YOUTUBE_PLAYER_FIXTURE");
  if (!fixture || !*fixture)
    SKIP("GETMEDIA_YOUTUBE_PLAYER_FIXTURE is not configured");
  std::ifstream file(fixture, std::ios::binary);
  REQUIRE(file.is_open());
  std::string player((std::istreambuf_iterator<char>(file)),
                     std::istreambuf_iterator<char>());
  REQUIRE_FALSE(player.empty());
  char *raw = nullptr;
  int status = gm_youtube_js_solve(
      player.data(), player.size(),
      "[{\"type\":\"n\",\"challenges\":[\"rYKKd90cGmViBQaX\"]}]", &raw);
  std::unique_ptr<char, decltype(&std::free)> result(raw, std::free);
  REQUIRE(status == 0);
  REQUIRE(result != nullptr);
  CHECK(std::string(result.get()).find("Lh0g5nDTae8J_d6") != std::string::npos);
}
