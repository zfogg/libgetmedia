#include <cxx-template/lib.h>
#include <stdio.h>
#include <string.h>

int main(void) {
  const uint64_t indexes[] = {1, 2, 3, 10, 100, 1000, 10000};
  const uint64_t expected[] = {2, 3, 5, 29, 541, 7919, 104729};
  for (size_t i = 0; i < sizeof(indexes) / sizeof(indexes[0]); ++i) {
    uint64_t value = 0;
    if (cxx_template_nth(indexes[i], &value) != CXX_TEMPLATE_OK ||
        value != expected[i]) {
      fprintf(stderr, "nth prime failed at index %llu: %llu\n",
              (unsigned long long)indexes[i], (unsigned long long)value);
      return 1;
    }
  }
  if (cxx_template_nth(0, NULL) != CXX_TEMPLATE_INVALID_ARGUMENT ||
      !strlen(cxx_template_version()))
    return 1;
  uint64_t primes[5];
  if (cxx_template_first(5, primes) != CXX_TEMPLATE_OK || primes[4] != 11)
    return 1;
  return 0;
}
