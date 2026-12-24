#include <catch_amalgamated.hpp>
#include <libgetmedia/lib.h>

TEST_CASE("Library version is available", "[native]") {
  const char *version = getmedia_version();
  REQUIRE(version != nullptr);
  CHECK(*version != '\0');
}
