#include <recast/recast.h>

static void increment(int *value) { ++*value; }

void gm_recast_cleanup_example(int *before, int *after) {
  int cleaned = 0;
  {
    defer(increment(&cleaned));
    closure(add, int, (int value), (ref(cleaned)), { return cleaned + value; });
    *before = add(2);
  }
  *after = cleaned;
}
