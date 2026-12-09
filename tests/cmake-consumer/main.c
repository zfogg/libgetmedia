#include <cxx-template/lib.h>
#include <stdint.h>

static int sum_prime(uint64_t prime, void *context) {
  *(uint64_t *)context += prime;
  return 1;
}

int main(void) {
  uint64_t value = 0;
  uint64_t sum = 0;
  return cxx_template_nth(10, &value) != CXX_TEMPLATE_OK || value != 29 ||
         cxx_template_for_each_prime(5, sum_prime, &sum) != CXX_TEMPLATE_OK ||
         sum != 28;
}
