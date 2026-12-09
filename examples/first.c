#include <cxx-template/lib.h>
#include <inttypes.h>
#include <stdio.h>

int main(void) {
  uint64_t values[5];
  if (cxx_template_first(5, values) != CXX_TEMPLATE_OK)
    return 1;
  for (size_t i = 0; i < 5; ++i)
    printf("%" PRIu64 "\n", values[i]);
  return 0;
}
