#include <recast/recast.h>

void gm_recast_cleanup_increment(int *value) { ++*value; }

void gm_recast_cleanup_example(int *before, int *after) {
  int cleaned = 0;
  {
    defer(gm_recast_cleanup_increment(&cleaned));
    closure(add, int, (int value), (ref(cleaned)), { return cleaned + value; });
    *before = add(2);
  }
  *after = cleaned;
}
