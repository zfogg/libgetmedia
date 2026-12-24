#include "../../src/cli/format_selection.h"
#include <catch_amalgamated.hpp>
#include <getmedia/media.h>

TEST_CASE("Format selectors choose compatible audio and video tracks",
          "[formats]") {
  std::vector<cli_format> formats = {
      {"18", "video/mp4", "avc1, mp4a", GETMEDIA_FORMAT_KIND_MUXED, 640, 360,
       800000},
      {"137", "video/mp4", "avc1", GETMEDIA_FORMAT_KIND_VIDEO, 1920, 1080,
       3000000},
      {"140", "audio/mp4", "mp4a.40.2", GETMEDIA_FORMAT_KIND_AUDIO, 0, 0,
       128000},
      {"773", "audio/mp4", "iamf", GETMEDIA_FORMAT_KIND_AUDIO, 0, 0, 500000}};
  cli_selection selection{};
  REQUIRE(cli_select_formats(formats, "bestvideo+bestaudio/best", selection));
  CHECK(selection.merge);
  CHECK(selection.first == 1);
  CHECK(selection.second == 2);
  REQUIRE(cli_select_formats(formats, "137+140", selection));
  CHECK(selection.merge);
  REQUIRE(cli_select_formats(formats, "999/best", selection));
  CHECK_FALSE(selection.merge);
  CHECK(selection.first == 0);
  CHECK_FALSE(cli_select_formats(formats, "18+140", selection));
  CHECK_FALSE(cli_select_formats(formats, "invalid", selection));
}
