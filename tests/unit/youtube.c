#include "../../src/extractors/extractor.h"
#include <getmedia/media.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static const char *fixture;
static int emitted;
static getmedia_stream_status fetch_limited(void *user, const char *url,
                                            size_t limit, unsigned char **data,
                                            size_t *length) {
  (void)user;
  if (strcmp(url, "https://www.youtube.com/watch?v=abcDEF123_-") ||
      limit != 4 * 1024 * 1024)
    return GETMEDIA_STREAM_INTERNAL_ERROR;
  *length = strlen(fixture);
  *data = malloc(*length);
  if (!*data)
    return GETMEDIA_STREAM_INTERNAL_ERROR;
  memcpy(*data, fixture, *length);
  return GETMEDIA_STREAM_OK;
}
static getmedia_stream_status text(void *user, const char *value,
                                   int description) {
  (void)user;
  if (description != 0 || strcmp(value, "Sample"))
    return GETMEDIA_STREAM_INTERNAL_ERROR;
  return GETMEDIA_STREAM_OK;
}
static getmedia_stream_status format(void *user, const char *url,
                                     int transport) {
  (void)user;
  if (transport != GETMEDIA_FORMAT_DIRECT ||
      strcmp(url, "https://media.example/video.mp4"))
    return GETMEDIA_STREAM_INTERNAL_ERROR;
  ++emitted;
  return GETMEDIA_STREAM_OK;
}
int main(void) {
  const gm_extractor *e = &gm_youtube_extractor;
  if (!e->match("https://www.youtube.com/watch?v=abcDEF123_-") ||
      !e->match("https://youtu.be/abcDEF123_-?t=2") ||
      !e->match("https://m.youtube.com/shorts/abcDEF123_-") ||
      e->match("https://youtube.com.evil.example/watch?v=abcDEF123_-") ||
      e->match("https://www.youtube.com/watch?v=short"))
    return 1;
  gm_extractor_host host = {0};
  host.fetch_limited = fetch_limited;
  host.text = text;
  host.format = format;
  fixture =
      "<script>var ytInitialPlayerResponse = "
      "{\"playabilityStatus\":{\"status\":\"OK\"},\"videoDetails\":{"
      "\"videoId\":\"abcDEF123_-\",\"title\":\"Sample\"},\"streamingData\":{"
      "\"formats\":[{\"url\":\"https://media.example/video.mp4\"}]}};</script>";
  int handled = 0;
  if (e->extract(&host, "https://youtu.be/abcDEF123_-", &handled) !=
          GETMEDIA_STREAM_OK ||
      !handled || emitted != 1)
    return 2;
  fixture = "ytInitialPlayerResponse = "
            "{\"playabilityStatus\":{\"status\":\"LOGIN_REQUIRED\"}};";
  if (e->extract(&host, "https://youtu.be/abcDEF123_-", &handled) !=
      GETMEDIA_STREAM_UNSUPPORTED)
    return 3;
  fixture = "ytInitialPlayerResponse = {broken";
  if (e->extract(&host, "https://youtu.be/abcDEF123_-", &handled) !=
      GETMEDIA_STREAM_UNSUPPORTED)
    return 4;
  return 0;
}
