#include <catch_amalgamated.hpp>

extern "C" void gm_recast_cleanup_example(int *before, int *after);

TEST_CASE("Recast scope cleanup executes", "[recast]") {
  int before = 0;
  int after = 0;
  gm_recast_cleanup_example(&before, &after);
  CHECK(before == 2);
  CHECK(after == 1);
}
