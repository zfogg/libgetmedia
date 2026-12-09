#include <catch2/catch_test_macros.hpp>
#include <cxx-template/lib.h>

#include <array>
#include <cstdint>
#include <memory>

namespace {
struct VisitState {
  std::array<uint64_t, 5> values{};
  size_t visited = 0;
  size_t stop_after = 0;
};

int record_prime(uint64_t prime, void *context) {
  auto &state = *static_cast<VisitState *>(context);
  state.values[state.visited++] = prime;
  return state.visited < state.stop_after;
}

int count_prime(uint64_t, void *context) {
  ++*static_cast<unsigned *>(context);
  return 1;
}
} // namespace

TEST_CASE("callback visits primes incrementally and can stop early", "[unit]") {
  VisitState state{{}, 0, 5};
  CHECK(cxx_template_for_each_prime(4, record_prime, &state) ==
        CXX_TEMPLATE_OK);
  CHECK(state.visited == 4);
  CHECK(state.values == std::array<uint64_t, 5>{2, 3, 5, 7, 0});
  state = {{}, 0, 3};
  CHECK(cxx_template_for_each_prime(UINT64_MAX, record_prime, &state) ==
        CXX_TEMPLATE_STOPPED);
  CHECK(state.visited == 3);
  CHECK(state.values == std::array<uint64_t, 5>{2, 3, 5, 0, 0});
  unsigned calls = 0;
  CHECK(cxx_template_for_each_prime(0, count_prime, &calls) == CXX_TEMPLATE_OK);
  CHECK(calls == 0);
  CHECK(cxx_template_for_each_prime(1, nullptr, nullptr) ==
        CXX_TEMPLATE_INVALID_ARGUMENT);
  CHECK(cxx_template_for_each_prime(0, nullptr, nullptr) ==
        CXX_TEMPLATE_INVALID_ARGUMENT);
}

TEST_CASE("known one-based prime values", "[unit]") {
  for (const auto [index, expected] :
       std::array<std::array<uint64_t, 2>, 7>{{{1, 2},
                                               {2, 3},
                                               {3, 5},
                                               {10, 29},
                                               {100, 541},
                                               {1000, 7919},
                                               {10000, 104729}}}) {
    uint64_t value = 0;
    REQUIRE(cxx_template_nth(index, &value) == CXX_TEMPLATE_OK);
    CHECK(value == expected);
  }
}

TEST_CASE("independent iterators and invalid inputs", "[unit]") {
  cxx_template_iterator *first = nullptr, *second = nullptr;
  REQUIRE(cxx_template_iterator_create(&first) == CXX_TEMPLATE_OK);
  const std::unique_ptr<cxx_template_iterator,
                        decltype(&cxx_template_iterator_destroy)>
      a(first, cxx_template_iterator_destroy);
  REQUIRE(cxx_template_iterator_create(&second) == CXX_TEMPLATE_OK);
  const std::unique_ptr<cxx_template_iterator,
                        decltype(&cxx_template_iterator_destroy)>
      b(second, cxx_template_iterator_destroy);
  uint64_t value = 0;
  REQUIRE(cxx_template_iterator_next(a.get(), &value) == CXX_TEMPLATE_OK);
  CHECK(value == 2);
  REQUIRE(cxx_template_iterator_next(a.get(), &value) == CXX_TEMPLATE_OK);
  CHECK(value == 3);
  REQUIRE(cxx_template_iterator_next(b.get(), &value) == CXX_TEMPLATE_OK);
  CHECK(value == 2);
  CHECK(cxx_template_iterator_create(nullptr) == CXX_TEMPLATE_INVALID_ARGUMENT);
  CHECK(cxx_template_iterator_next(nullptr, &value) ==
        CXX_TEMPLATE_INVALID_ARGUMENT);
  CHECK(cxx_template_iterator_next(a.get(), nullptr) ==
        CXX_TEMPLATE_INVALID_ARGUMENT);
  CHECK(cxx_template_nth(0, &value) == CXX_TEMPLATE_INVALID_ARGUMENT);
  CHECK(cxx_template_first(1, nullptr) == CXX_TEMPLATE_INVALID_ARGUMENT);
}

TEST_CASE("first hundred primes and segment boundaries", "[unit]") {
  constexpr std::array<uint64_t, 100> expected = {
      2,   3,   5,   7,   11,  13,  17,  19,  23,  29,  31,  37,  41,  43,  47,
      53,  59,  61,  67,  71,  73,  79,  83,  89,  97,  101, 103, 107, 109, 113,
      127, 131, 137, 139, 149, 151, 157, 163, 167, 173, 179, 181, 191, 193, 197,
      199, 211, 223, 227, 229, 233, 239, 241, 251, 257, 263, 269, 271, 277, 281,
      283, 293, 307, 311, 313, 317, 331, 337, 347, 349, 353, 359, 367, 373, 379,
      383, 389, 397, 401, 409, 419, 421, 431, 433, 439, 443, 449, 457, 461, 463,
      467, 479, 487, 491, 499, 503, 509, 521, 523, 541};
  std::array<uint64_t, 100> actual{};
  REQUIRE(cxx_template_first(actual.size(), actual.data()) == CXX_TEMPLATE_OK);
  CHECK(actual == expected);

  cxx_template_iterator *raw = nullptr;
  REQUIRE(cxx_template_iterator_create(&raw) == CXX_TEMPLATE_OK);
  const std::unique_ptr<cxx_template_iterator,
                        decltype(&cxx_template_iterator_destroy)>
      it(raw, cxx_template_iterator_destroy);
  uint64_t value = 0, previous = 0;
  do {
    previous = value;
    REQUIRE(cxx_template_iterator_next(it.get(), &value) == CXX_TEMPLATE_OK);
  } while (value < 32771);
  CHECK(previous == 32749);
  CHECK(value == 32771);
  do {
    previous = value;
    REQUIRE(cxx_template_iterator_next(it.get(), &value) == CXX_TEMPLATE_OK);
  } while (value < 65537);
  CHECK(previous == 65521);
  CHECK(value == 65537);
}
