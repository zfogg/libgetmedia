#include "reinclude.h"
#include <getmedia/media.h>
#include <libgetmedia/lib.h>
#ifndef GETMEDIA_API
#error GETMEDIA_API must be defined by the installed export header
#endif
int main(void) {
  const char *version = getmedia_version();
  return !version || !*version;
}
