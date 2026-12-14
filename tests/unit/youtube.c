#define gm_youtube_extractor gm_youtube_test_extractor
#define gm_youtube_js_solve gm_mock_youtube_js_solve
#include "../../src/extractors/extractor.h"
#include <getmedia/media.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static const char *fixture;
static int emitted;
static int posted;
static int use_cipher;
static const char *expected_url = "https://media.example/video.mp4";
static int malicious_player;
int gm_youtube_js_solve(const char *player, size_t player_size,
                        const char *requests, char **result) {
  (void)player;
  (void)player_size;
  if (!strstr(requests, "challenge") && !strstr(requests, "secret"))
    return -1;
  const char *value =
      strstr(requests, "secret")
          ? "{\"responses\":[{\"data\":{\"secret\":\"signed\"}}]}"
          : "{\"responses\":[{\"data\":{\"challenge\":\"solved\"}}]}";
  *result = malloc(strlen(value) + 1);
  if (!*result)
    return -1;
  memcpy(*result, value, strlen(value) + 1);
  return 0;
}
static getmedia_stream_status fetch_limited(void *user, const char *url,
                                            size_t limit, unsigned char **data,
                                            size_t *length) {
  (void)user;
  const char *value = fixture;
  if (!strcmp(url, "https://www.youtube.com/s/player/test/base.js")) {
    if (limit != 8 * 1024 * 1024)
      return GETMEDIA_STREAM_INTERNAL_ERROR;
    value = "signatureTimestamp:12345";
  } else if (strcmp(url, "https://www.youtube.com/watch?v=abcDEF123_-") ||
             limit != 4 * 1024 * 1024) {
    malicious_player = 1;
    return GETMEDIA_STREAM_INTERNAL_ERROR;
  }
  *length = strlen(value);
  *data = malloc(*length);
  if (!*data)
    return GETMEDIA_STREAM_INTERNAL_ERROR;
  memcpy(*data, value, *length);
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
  if (transport != GETMEDIA_FORMAT_DIRECT || strcmp(url, expected_url))
    return GETMEDIA_STREAM_INTERNAL_ERROR;
  ++emitted;
  return GETMEDIA_STREAM_OK;
}
static getmedia_stream_status post(void *user, const char *url,
                                   const char *body, const char *visitor,
                                   size_t limit, unsigned char **data,
                                   size_t *length) {
  (void)user;
  if (strcmp(url,
             "https://www.youtube.com/youtubei/v1/player?prettyPrint=false") ||
      strcmp(visitor, "visitor-123") || !strstr(body, "12345") ||
      limit != 4 * 1024 * 1024)
    return GETMEDIA_STREAM_INTERNAL_ERROR;
  const char *response =
      use_cipher
          ? "{\"playabilityStatus\":{\"status\":\"OK\"},\"videoDetails\":{"
            "\"videoId\":\"abcDEF123_-\"},\"streamingData\":{\"formats\":[{"
            "\"signatureCipher\":\"url=https%3A%2F%2Fmedia.example%2Fvideo.mp4&"
            "sp=sig&s=secret\"}]}}"
          : "{\"playabilityStatus\":{\"status\":\"OK\"},\"videoDetails\":{"
            "\"videoId\":\"abcDEF123_-\"},\"streamingData\":{\"formats\":[{"
            "\"url\":"
            "\"https://media.example/video.mp4?n=challenge\"}]}}";
  *length = strlen(response);
  *data = malloc(*length);
  if (!*data)
    return GETMEDIA_STREAM_INTERNAL_ERROR;
  memcpy(*data, response, *length);
  ++posted;
  return GETMEDIA_STREAM_OK;
}
int gm_test_youtube_extractor(void) {
  const gm_extractor *e = &gm_youtube_extractor;
  if (!e->match("https://www.youtube.com/watch?v=abcDEF123_-") ||
      !e->match("https://youtu.be/abcDEF123_-?t=2") ||
      !e->match("https://m.youtube.com/shorts/abcDEF123_-") ||
      e->match("https://youtube.com.evil.example/watch?v=abcDEF123_-") ||
      e->match("https://www.youtube.com/watch?v=short"))
    return 1;
  gm_extractor_host host = {0};
  host.fetch_limited = fetch_limited;
  host.youtube_post = post;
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
  fixture =
      "{\"VISITOR_DATA\":\"visitor-123\",\"jsUrl\":\"/s/player/test/base.js\"} "
      "ytInitialPlayerResponse = "
      "{\"playabilityStatus\":{\"status\":\"OK\"},\"videoDetails\":{"
      "\"videoId\":\"abcDEF123_-\",\"title\":\"Sample\"}};";
  expected_url = "https://media.example/video.mp4?n=solved";
  if (e->extract(&host, "https://youtu.be/abcDEF123_-", &handled) !=
          GETMEDIA_STREAM_OK ||
      posted != 1 || emitted != 2 || malicious_player)
    return 5;
  use_cipher = 1;
  expected_url = "https://media.example/video.mp4?sig=signed";
  if (e->extract(&host, "https://youtu.be/abcDEF123_-", &handled) !=
          GETMEDIA_STREAM_OK ||
      posted != 2 || emitted != 3)
    return 6;
  fixture =
      "{\"VISITOR_DATA\":\"visitor-123\",\"jsUrl\":\"https://evil.example/"
      "base.js\"} "
      "ytInitialPlayerResponse = {\"playabilityStatus\":{\"status\":\"OK\"},"
      "\"videoDetails\":{\"videoId\":\"abcDEF123_-\",\"title\":\"Sample\"},"
      "\"streamingData\":{\"formats\":[{\"url\":\"https://media.example/"
      "video.mp4\"}]}};";
  expected_url = "https://media.example/video.mp4";
  if (e->extract(&host, "https://youtu.be/abcDEF123_-", &handled) !=
          GETMEDIA_STREAM_OK ||
      posted != 2 || emitted != 4 || malicious_player)
    return 7;
  fixture =
      "ytInitialPlayerResponse = {\"playabilityStatus\":{\"status\":\"OK\"},"
      "\"videoDetails\":{\"videoId\":\"abcDEF123_-\",\"title\":\"Sample\"},"
      "\"streamingData\":{\"formats\":[{\"url\":\"https://media.example/"
      "video.mp4\",\"drmFamilies\":[\"widevine\"]}]}};";
  if (e->extract(&host, "https://youtu.be/abcDEF123_-", &handled) !=
          GETMEDIA_STREAM_OK ||
      emitted != 4)
    return 8;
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
