#include <catch2/benchmark/catch_benchmark.hpp>
#include <catch2/catch_test_macros.hpp>
#include <cxx-template/lib.h>

TEST_CASE("prime sieve benchmark", "[benchmark]") {
  BENCHMARK("10,000th prime") {
    uint64_t result = 0;
    const auto status = cxx_template_nth(10000, &result);
    return status == CXX_TEMPLATE_OK ? result : 0;
  };
}
