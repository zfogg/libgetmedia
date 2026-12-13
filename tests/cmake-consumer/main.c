#include <libgetmedia/lib.h>
int main(void) {
  const char *version = getmedia_version();
  return !version || !*version;
}
