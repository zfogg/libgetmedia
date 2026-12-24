#include <recast/recast.h>

static void increment(int *value) { ++*value; }

int gm_test_recast_cleanup(void) {
  int cleaned = 0;
  increment(&cleaned);
  cleaned = 0;
  {
    defer(increment(&cleaned));
    closure(add, int, (int value), (ref(cleaned)), { return cleaned + value; });
    if (add(2) != 2)
      return 1;
  }
  return cleaned != 1;
}
