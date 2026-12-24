#include "../../src/extractors/youtube_js.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

int gm_test_youtube_js(void) {
  char *result = NULL;
  if (gm_youtube_js_solve("x", 8 * 1024 * 1024 + 1, "[]", &result) == 0 ||
      result)
    return 1;
  if (gm_youtube_js_solve("bad", 3, "not-json", &result) == 0 || result)
    return 1;
  const char *fixture = getenv("GETMEDIA_YOUTUBE_PLAYER_FIXTURE");
  if (!fixture || !*fixture)
    return 0;
  FILE *f = fopen(fixture, "rb");
  if (!f || fseek(f, 0, SEEK_END))
    return 2;
  long size = ftell(f);
  if (size <= 0 || fseek(f, 0, SEEK_SET))
    return 3;
  char *player = malloc((size_t)size);
  if (!player || fread(player, 1, (size_t)size, f) != (size_t)size)
    return 4;
  fclose(f);
  int status = gm_youtube_js_solve(
      player, (size_t)size,
      "[{\"type\":\"n\",\"challenges\":[\"rYKKd90cGmViBQaX\"]}]", &result);
  free(player);
  if (status || !result)
    return 5;
  int ok = strstr(result, "Lh0g5nDTae8J_d6") != NULL;
  if (!ok)
    fprintf(stderr, "%s\n", result);
  free(result);
  return ok ? 0 : 6;
}
