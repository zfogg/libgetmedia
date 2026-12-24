#include "../../src/extractors/extractor.h"
#include <stdlib.h>
#include <string.h>
#include <yyjson.h>

extern const gm_extractor gm_youtube_test_extractor;

static int count;
static int invalid_continuation;

static getmedia_stream_status playlist_fetch(void *user, const char *url,
                                             size_t limit, unsigned char **data,
                                             size_t *length) {
  (void)user;
  const char *fixture =
      "{\"INNERTUBE_CLIENT_VERSION\":\"2.20260701\",\"VISITOR_DATA\":\"v\"} "
      "ytInitialData = "
      "{\"metadata\":{\"playlistMetadataRenderer\":{\"title\":\"Album\"}},"
      "\"contents\":{\"twoColumnBrowseResultsRenderer\":{\"tabs\":[{"
      "\"tabRenderer\":{"
      "\"selected\":true,\"content\":{\"sectionListRenderer\":{\"contents\":[{"
      "\"itemSectionRenderer\":{\"contents\":[{\"playlistVideoRenderer\":{"
      "\"videoId\":\"abcDEF123_-\"}},{\"continuationItemViewModel\":{"
      "\"continuationCommand\":{\"innertubeCommand\":{\"continuationCommand\":{"
      "\"token\":\"next\"}}}}}]}},{\"continuationItemViewModel\":{}}]}}}}]}}};";
  if (invalid_continuation)
    fixture =
        "ytInitialData = {\"metadata\":{\"playlistMetadataRenderer\":"
        "{\"title\":\"Album\"}},\"contents\":{"
        "\"twoColumnBrowseResultsRenderer\":{"
        "\"tabs\":[{\"tabRenderer\":{\"selected\":true,\"content\":{"
        "\"sectionListRenderer\":{\"contents\":[{\"itemSectionRenderer\":{"
        "\"contents\":[{\"continuationItemRenderer\":{}}]}}]}}}}]}}};";
  if (strcmp(url, "https://www.youtube.com/playlist?list=PLtest") ||
      limit != 4 * 1024 * 1024)
    return GETMEDIA_STREAM_INTERNAL_ERROR;
  *length = strlen(fixture);
  *data = malloc(*length);
  if (!*data)
    return GETMEDIA_STREAM_INTERNAL_ERROR;
  memcpy(*data, fixture, *length);
  return GETMEDIA_STREAM_OK;
}

static getmedia_stream_status playlist_post(void *user, const char *url,
                                            const char *body,
                                            const char *visitor, size_t limit,
                                            unsigned char **data,
                                            size_t *length) {
  (void)user;
  yyjson_doc *doc = yyjson_read(body, strlen(body), 0);
  const char *token =
      yyjson_get_str(yyjson_obj_get(yyjson_doc_get_root(doc), "continuation"));
  int ok =
      token && !strcmp(token, "next") && visitor && !strcmp(visitor, "v") &&
      !strcmp(url,
              "https://www.youtube.com/youtubei/v1/browse?prettyPrint=false") &&
      limit == 4 * 1024 * 1024;
  yyjson_doc_free(doc);
  if (!ok)
    return GETMEDIA_STREAM_INTERNAL_ERROR;
  const char *fixture =
      "{\"onResponseReceivedActions\":[{\"appendContinuationItemsAction\":{"
      "\"continuationItems\":[{\"lockupViewModel\":{\"contentType\":\"LOCKUP_"
      "CONTENT_TYPE_VIDEO\",\"contentId\":\"abcDEF123_-\"}}]}}]}";
  *length = strlen(fixture);
  *data = malloc(*length);
  if (!*data)
    return GETMEDIA_STREAM_INTERNAL_ERROR;
  memcpy(*data, fixture, *length);
  return GETMEDIA_STREAM_OK;
}

static getmedia_stream_status playlist_text(void *user, const char *value,
                                            int description) {
  (void)user;
  return !description && !strcmp(value, "Album")
             ? GETMEDIA_STREAM_OK
             : GETMEDIA_STREAM_INTERNAL_ERROR;
}

static getmedia_stream_status playlist_entry(void *user, const char *url) {
  (void)user;
  if (!url)
    return count == 0 ? GETMEDIA_STREAM_OK : GETMEDIA_STREAM_INTERNAL_ERROR;
  if (strcmp(url, "https://www.youtube.com/watch?v=abcDEF123_-"))
    return GETMEDIA_STREAM_INTERNAL_ERROR;
  ++count;
  return GETMEDIA_STREAM_OK;
}

int gm_test_youtube_playlist(void) {
  const gm_extractor *extractor = &gm_youtube_test_extractor;
  if (!extractor->match("https://music.youtube.com/playlist?list=PLtest") ||
      !extractor->match("https://music.youtube.com/watch?v=abcDEF123_-") ||
      extractor->match("https://music.youtube.com.evil/playlist?list=PLtest"))
    return 1;
  gm_extractor_host host = {0};
  host.fetch_limited = playlist_fetch;
  host.youtube_post = playlist_post;
  host.text = playlist_text;
  host.playlist_entry = playlist_entry;
  int handled = 0;
  count = 0;
  if (extractor->extract(&host,
                         "https://music.youtube.com/playlist?list=PLtest",
                         &handled) != GETMEDIA_STREAM_OK ||
      !handled || count != 2)
    return 2;
  count = 0;
  invalid_continuation = 1;
  if (extractor->extract(&host,
                         "https://music.youtube.com/playlist?list=PLtest",
                         &handled) != GETMEDIA_STREAM_UNSUPPORTED)
    return 3;
  return 0;
}
