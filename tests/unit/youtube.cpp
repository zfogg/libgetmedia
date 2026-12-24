#define gm_youtube_extractor gm_youtube_test_extractor

#define gm_youtube_js_solve gm_mock_youtube_js_solve

#include <catch_amalgamated.hpp>
extern "C" {
#include "../../src/extractors/extractor.h"
#include <getmedia/media.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <yyjson.h>
}

static const char *fixture;
static int emitted;
static int posted;
static int use_cipher;
static int use_adaptive;
static int solver_calls;
static int detailed;
static const char *expected_url = "https://media.example/video.mp4";
static int malicious_player;

static int string_is(yyjson_val *value, const char *expected) {
  const char *actual = yyjson_get_str(value);
  return actual && !strcmp(actual, expected);
}

extern "C" int gm_youtube_js_solve(const char *player, size_t player_size,
                                   const char *requests, char **result) {
  (void)player;
  (void)player_size;
  ++solver_calls;
  yyjson_doc *doc = yyjson_read(requests, strlen(requests), 0);
  yyjson_val *root = yyjson_doc_get_root(doc);
  yyjson_val *n = yyjson_arr_get(root, 0), *sig = yyjson_arr_get(root, 1);
  yyjson_val *n_values = yyjson_obj_get(n, "challenges");
  yyjson_val *sig_values = yyjson_obj_get(sig, "challenges");
  int valid =
      yyjson_arr_size(root) == 2 && string_is(yyjson_obj_get(n, "type"), "n") &&
      string_is(yyjson_obj_get(sig, "type"), "sig") &&
      (use_cipher ? yyjson_arr_size(n_values) == 0 &&
                        yyjson_arr_size(sig_values) == 1 &&
                        string_is(yyjson_arr_get(sig_values, 0), "secret")
                  : yyjson_arr_size(n_values) == 1 &&
                        string_is(yyjson_arr_get(n_values, 0), "challenge") &&
                        yyjson_arr_size(sig_values) == 0);
  CHECK(yyjson_arr_size(root) == 2);
  CHECK(string_is(yyjson_obj_get(n, "type"), "n"));
  CHECK(string_is(yyjson_obj_get(sig, "type"), "sig"));
  if (use_cipher) {
    CHECK(yyjson_arr_size(n_values) == 0);
    CHECK(yyjson_arr_size(sig_values) == 1);
    CHECK(string_is(yyjson_arr_get(sig_values, 0), "secret"));
  } else {
    CHECK(yyjson_arr_size(n_values) == 1);
    CHECK(string_is(yyjson_arr_get(n_values, 0), "challenge"));
    CHECK(yyjson_arr_size(sig_values) == 0);
  }
  yyjson_doc_free(doc);
  if (!valid)
    return -1;
  const char *value = "{\"responses\":[{\"data\":{\"challenge\":\"solved\"}},{"
                      "\"data\":{\"secret\":\"signed\"}}]}";
  *result = static_cast<char *>(malloc(strlen(value) + 1));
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
  if (!strcmp(url, "https://www.youtube.com/s/player/test/tv-player-ias.vflset/"
                   "tv-player-ias.js")) {
    if (limit != 8 * 1024 * 1024)
      return GETMEDIA_STREAM_INTERNAL_ERROR;
    value = "signatureTimestamp:12345";
  } else if (strcmp(url, "https://www.youtube.com/watch?v=abcDEF123_-") ||
             limit != 4 * 1024 * 1024) {
    malicious_player = 1;
    return GETMEDIA_STREAM_INTERNAL_ERROR;
  }
  *length = strlen(value);
  *data = static_cast<unsigned char *>(malloc(*length));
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

static getmedia_stream_status
format_detail(void *user, const char *url, int transport,
              const gm_extractor_format *details) {
  (void)user;
  if (transport != GETMEDIA_FORMAT_DIRECT || !strstr(url, "n=solved") ||
      !details->id || !details->mime_type)
    return GETMEDIA_STREAM_INTERNAL_ERROR;
  if (!strcmp(details->id, "18") && details->kind != GETMEDIA_FORMAT_KIND_MUXED)
    return GETMEDIA_STREAM_INTERNAL_ERROR;
  if (!strcmp(details->id, "137") &&
      (details->kind != GETMEDIA_FORMAT_KIND_VIDEO || details->height != 1080 ||
       strcmp(details->codecs, "avc1.640028")))
    return GETMEDIA_STREAM_INTERNAL_ERROR;
  if (!strcmp(details->id, "140") &&
      details->kind != GETMEDIA_FORMAT_KIND_AUDIO)
    return GETMEDIA_STREAM_INTERNAL_ERROR;
  if (detailed == 3 && strcmp(details->id, "140-drc"))
    return GETMEDIA_STREAM_INTERNAL_ERROR;
  ++detailed;
  return GETMEDIA_STREAM_OK;
}

static getmedia_stream_status post(void *user, const char *url,
                                   const char *body, const char *visitor,
                                   size_t limit, unsigned char **data,
                                   size_t *length) {
  (void)user;
  yyjson_doc *doc = yyjson_read(body, strlen(body), 0);
  yyjson_val *root = yyjson_doc_get_root(doc);
  yyjson_val *client =
      yyjson_obj_get(yyjson_obj_get(root, "context"), "client");
  yyjson_val *content = yyjson_obj_get(yyjson_obj_get(root, "playbackContext"),
                                       "contentPlaybackContext");
  int valid =
      string_is(yyjson_obj_get(root, "videoId"), "abcDEF123_-") &&
      string_is(yyjson_obj_get(client, "clientName"), "TVHTML5") &&
      string_is(yyjson_obj_get(client, "clientVersion"), "5.20260707") &&
      string_is(yyjson_obj_get(content, "html5Preference"),
                "HTML5_PREF_WANTS") &&
      yyjson_get_uint(yyjson_obj_get(content, "signatureTimestamp")) == 12345 &&
      yyjson_is_true(yyjson_obj_get(root, "contentCheckOk")) &&
      yyjson_is_true(yyjson_obj_get(root, "racyCheckOk"));
  CHECK(string_is(yyjson_obj_get(root, "videoId"), "abcDEF123_-"));
  CHECK(string_is(yyjson_obj_get(client, "clientName"), "TVHTML5"));
  CHECK(string_is(yyjson_obj_get(client, "clientVersion"), "5.20260707"));
  CHECK(string_is(yyjson_obj_get(content, "html5Preference"),
                  "HTML5_PREF_WANTS"));
  CHECK(yyjson_get_uint(yyjson_obj_get(content, "signatureTimestamp")) ==
        12345);
  CHECK(yyjson_is_true(yyjson_obj_get(root, "contentCheckOk")));
  CHECK(yyjson_is_true(yyjson_obj_get(root, "racyCheckOk")));
  yyjson_doc_free(doc);
  if (!valid ||
      strcmp(url,
             "https://www.youtube.com/youtubei/v1/player?prettyPrint=false") ||
      strcmp(visitor, "visitor-123") || limit != 4 * 1024 * 1024)
    return GETMEDIA_STREAM_INTERNAL_ERROR;
  const char *response =
      use_adaptive
          ? "{\"playabilityStatus\":{\"status\":\"OK\"},\"videoDetails\":{"
            "\"videoId\":\"abcDEF123_-\"},\"streamingData\":{\"formats\":[{"
            "\"itag\":18,\"url\":\"https://media.example/"
            "a?n=challenge\",\"mimeType\":\"video/"
            "mp4\"}],\"adaptiveFormats\":[{\"itag\":137,\"url\":\"https://"
            "media.example/v?n=challenge\",\"mimeType\":\"video/mp4; "
            "codecs=\\\"avc1.640028\\\"\",\"width\":1920,\"height\":1080,"
            "\"bitrate\":2000000},{\"itag\":140,\"url\":\"https://"
            "media.example/b?n=challenge\",\"mimeType\":\"audio/mp4\"},{"
            "\"itag\":140,\"isDrc\":true,\"url\":\"https://media.example/"
            "c?n=challenge\",\"mimeType\":\"audio/mp4\"}]}}"
      : use_cipher
          ? "{\"playabilityStatus\":{\"status\":\"OK\"},\"videoDetails\":{"
            "\"videoId\":\"abcDEF123_-\"},\"streamingData\":{\"formats\":[{"
            "\"signatureCipher\":\"url=https%3A%2F%2Fmedia.example%2Fvideo.mp4&"
            "sp=sig&s=secret\"}]}}"
          : "{\"playabilityStatus\":{\"status\":\"OK\"},\"videoDetails\":{"
            "\"videoId\":\"abcDEF123_-\"},\"streamingData\":{\"formats\":[{"
            "\"url\":"
            "\"https://media.example/video.mp4?n=challenge\"}]}}";
  *length = strlen(response);
  *data = static_cast<unsigned char *>(malloc(*length));
  if (!*data)
    return GETMEDIA_STREAM_INTERNAL_ERROR;
  memcpy(*data, response, *length);
  ++posted;
  return GETMEDIA_STREAM_OK;
}

TEST_CASE("YouTube video URLs match only supported hosts and IDs",
          "[youtube]") {
  const gm_extractor *e = &gm_youtube_extractor;
  CHECK(e->match("https://www.youtube.com/watch?v=abcDEF123_-"));
  CHECK(e->match("https://youtu.be/abcDEF123_-?t=2"));
  CHECK(e->match("https://m.youtube.com/shorts/abcDEF123_-"));
  CHECK_FALSE(e->match("https://youtube.com.evil.example/watch?v=abcDEF123_-"));
  CHECK_FALSE(e->match("https://www.youtube.com/watch?v=short"));
}

TEST_CASE("YouTube player responses expose supported formats", "[youtube]") {
  const gm_extractor *e = &gm_youtube_extractor;
  gm_extractor_host host{};
  host.fetch_limited = fetch_limited;
  host.youtube_post = post;
  host.text = text;
  host.format = format;
  int handled = 0;
  emitted = posted = use_cipher = use_adaptive = solver_calls = detailed =
      malicious_player = 0;
  expected_url = "https://media.example/video.mp4";

  SECTION("progressive player response") {
    fixture =
        "<script>var ytInitialPlayerResponse = "
        "{\"playabilityStatus\":{\"status\":\"OK\"},\"videoDetails\":{"
        "\"videoId\":\"abcDEF123_-\",\"title\":\"Sample\"},\"streamingData\":{"
        "\"formats\":[{\"url\":\"https://media.example/video.mp4\"}]}};</"
        "script>";
    REQUIRE(e->extract(&host, "https://youtu.be/abcDEF123_-", &handled) ==
            GETMEDIA_STREAM_OK);
    CHECK(handled == 1);
    CHECK(emitted == 1);
  }

  SECTION("player API resolves throttling challenges") {
    fixture =
        "{\"VISITOR_DATA\":\"visitor-123\",\"jsUrl\":\"/s/player/test/"
        "base.js\"} "
        "ytInitialPlayerResponse = {\"playabilityStatus\":{\"status\":\"OK\"},"
        "\"videoDetails\":{\"videoId\":\"abcDEF123_-\",\"title\":\"Sample\"}};";
    SECTION("direct URL") {
      expected_url = "https://media.example/video.mp4?n=solved";
    }
    SECTION("signature cipher") {
      use_cipher = 1;
      expected_url = "https://media.example/video.mp4?sig=signed";
    }
    SECTION("adaptive formats") {
      use_adaptive = 1;
      host.format_detail = format_detail;
    }
    REQUIRE(e->extract(&host, "https://youtu.be/abcDEF123_-", &handled) ==
            GETMEDIA_STREAM_OK);
    CHECK(posted == 1);
    CHECK_FALSE(malicious_player);
    if (use_adaptive) {
      CHECK(detailed == 4);
      CHECK(solver_calls == 1);
    } else {
      CHECK(emitted == 1);
    }
  }

  SECTION("untrusted player URL is not fetched") {
    fixture =
        "{\"VISITOR_DATA\":\"visitor-123\",\"jsUrl\":\"https://evil.example/"
        "base.js\"} ytInitialPlayerResponse = "
        "{\"playabilityStatus\":{\"status\":\"OK\"},"
        "\"videoDetails\":{\"videoId\":\"abcDEF123_-\",\"title\":\"Sample\"},"
        "\"streamingData\":{\"formats\":[{\"url\":\"https://media.example/"
        "video.mp4\"}]}};";
    REQUIRE(e->extract(&host, "https://youtu.be/abcDEF123_-", &handled) ==
            GETMEDIA_STREAM_OK);
    CHECK(posted == 0);
    CHECK(emitted == 1);
    CHECK_FALSE(malicious_player);
  }

  SECTION("DRM formats are omitted") {
    fixture =
        "ytInitialPlayerResponse = {\"playabilityStatus\":{\"status\":\"OK\"},"
        "\"videoDetails\":{\"videoId\":\"abcDEF123_-\",\"title\":\"Sample\"},"
        "\"streamingData\":{\"formats\":[{\"url\":\"https://media.example/"
        "video.mp4\","
        "\"drmFamilies\":[\"widevine\"]}]}};";
    REQUIRE(e->extract(&host, "https://youtu.be/abcDEF123_-", &handled) ==
            GETMEDIA_STREAM_OK);
    CHECK(emitted == 0);
  }

  SECTION("login required is unsupported") {
    fixture = "ytInitialPlayerResponse = "
              "{\"playabilityStatus\":{\"status\":\"LOGIN_REQUIRED\"}};";
    CHECK(e->extract(&host, "https://youtu.be/abcDEF123_-", &handled) ==
          GETMEDIA_STREAM_UNSUPPORTED);
  }

  SECTION("malformed player response is unsupported") {
    fixture = "ytInitialPlayerResponse = {broken";
    CHECK(e->extract(&host, "https://youtu.be/abcDEF123_-", &handled) ==
          GETMEDIA_STREAM_UNSUPPORTED);
  }
}
