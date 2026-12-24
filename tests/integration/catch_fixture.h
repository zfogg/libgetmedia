#pragma once
#include <catch_amalgamated.hpp>
#include <cstdlib>
#include <string>

inline const char *fixture_argument(unsigned index) {
  const std::string name = "GETMEDIA_TEST_ARGUMENT_" + std::to_string(index);
  const char *value = std::getenv(name.c_str());
  INFO("Missing fixture argument " << index);
  REQUIRE(value != nullptr);
  return value;
}
