#include <catch2/benchmark/catch_benchmark.hpp>
#include <catch2/catch_test_macros.hpp>
#include <libgetmedia/lib.h>

TEST_CASE("prime sieve benchmark", "[benchmark]") {
  BENCHMARK("10,000th prime") {
    uint64_t result = 0;
    const auto status = getmedia_nth(10000, &result);
    return status == GETMEDIA_OK ? result : 0;
  };
}
