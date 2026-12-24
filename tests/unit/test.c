#include <libgetmedia/lib.h>

int gm_test_version(void) {
  const char *version = getmedia_version();
  return !version || !*version;
}
