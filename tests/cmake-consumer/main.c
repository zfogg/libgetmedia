#include <libgetmedia/lib.h>
#include <stdint.h>

static int sum_prime(uint64_t prime, void *context) {
  *(uint64_t *)context += prime;
  return 1;
}

int main(void) {
  uint64_t value = 0;
  uint64_t sum = 0;
  return getmedia_nth(10, &value) != GETMEDIA_OK || value != 29 ||
         getmedia_for_each_prime(5, sum_prime, &sum) != GETMEDIA_OK ||
         sum != 28;
}
