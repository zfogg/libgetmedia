#include "extractor.h"
#include <curl/curl.h>
#include <getmedia/media.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <yyjson.h>

/* Reference: yt-dlp's YouTube extractor at
 * 95d5e79d220e0dfcdedca60c2750b25dc63e7233. This first stage accepts only
 * canonical public video IDs and player data. */
static int video_id(const char *source, char id[12]) {
  CURLU *u = curl_url();
  if (!u)
    return -1;
  char *host = NULL, *path = NULL, *query = NULL;
  int matched = 0;
  if (curl_url_set(u, CURLUPART_URL, source, 0) ||
      curl_url_get(u, CURLUPART_HOST, &host, 0) ||
      curl_url_get(u, CURLUPART_PATH, &path, 0))
    goto done;
  const char *value = NULL;
  if (!strcmp(host, "youtu.be"))
    value = path[0] == '/' ? path + 1 : NULL;
  else if (!strcmp(host, "youtube.com") || !strcmp(host, "www.youtube.com") ||
           !strcmp(host, "m.youtube.com")) {
    if (!strncmp(path, "/shorts/", 8))
      value = path + 8;
    else if (!strncmp(path, "/embed/", 7))
      value = path + 7;
    else if (!strcmp(path, "/watch") &&
             !curl_url_get(u, CURLUPART_QUERY, &query, 0)) {
      const char *p = query;
      while (*p) {
        if (p[0] == 'v' && p[1] == '=') {
          value = p + 2;
          break;
        }
        p = strchr(p, '&');
        if (!p)
          break;
        ++p;
      }
    }
  }
  if (!value)
    goto done;
  size_t len = strcspn(value, "&#/");
  if (len != 11 ||
      strspn(
          value,
          "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789_-") <
          11)
    goto done;
  memcpy(id, value, 11);
  id[11] = '\0';
  matched = 1;
done:
  curl_free(query);
  curl_free(path);
  curl_free(host);
  curl_url_cleanup(u);
  return matched;
}

static int youtube_match(const char *source) {
  char id[12];
  return video_id(source, id);
}

static const char *safe_string(yyjson_val *value) {
  const char *s = yyjson_get_str(value);
  return s && strlen(s) == yyjson_get_len(value) ? s : NULL;
}

static yyjson_doc *player_response(const unsigned char *data, size_t size) {
  static const char marker[] = "ytInitialPlayerResponse";
  size_t n = sizeof(marker) - 1;
  for (size_t i = 0; i + n < size; ++i) {
    if (memcmp(data + i, marker, n))
      continue;
    size_t p = i + n;
    while (p < size && (data[p] == ' ' || data[p] == '\t' || data[p] == '\r' ||
                        data[p] == '\n'))
      ++p;
    if (p >= size || data[p++] != '=')
      continue;
    while (p < size && (data[p] == ' ' || data[p] == '\t' || data[p] == '\r' ||
                        data[p] == '\n'))
      ++p;
    if (p >= size || data[p] != '{')
      continue;
    yyjson_doc *doc = yyjson_read((const char *)data + p, size - p,
                                  YYJSON_READ_STOP_WHEN_DONE);
    if (doc)
      return doc;
  }
  return NULL;
}

static getmedia_stream_status youtube_extract(const gm_extractor_host *host,
                                              const char *source,
                                              int *handled) {
  *handled = 1;
  char id[12];
  if (video_id(source, id) != 1)
    return GETMEDIA_STREAM_INVALID_ARGUMENT;
  char url[96];
  if (snprintf(url, sizeof(url), "https://www.youtube.com/watch?v=%s", id) < 0)
    return GETMEDIA_STREAM_INTERNAL_ERROR;
  unsigned char *bytes = NULL;
  size_t length = 0;
  getmedia_stream_status status =
      host->fetch_limited(host->user, url, 4 * 1024 * 1024, &bytes, &length);
  if (status != GETMEDIA_STREAM_OK)
    return status;
  yyjson_doc *doc = player_response(bytes, length);
  free(bytes);
  if (!doc)
    return GETMEDIA_STREAM_UNSUPPORTED;
  yyjson_val *root = yyjson_doc_get_root(doc);
  yyjson_val *playability = yyjson_obj_get(root, "playabilityStatus");
  const char *state = safe_string(yyjson_obj_get(playability, "status"));
  yyjson_val *details = yyjson_obj_get(root, "videoDetails");
  const char *actual_id = safe_string(yyjson_obj_get(details, "videoId"));
  const char *title = safe_string(yyjson_obj_get(details, "title"));
  if (!state || strcmp(state, "OK") || !actual_id || strcmp(actual_id, id) ||
      !title) {
    yyjson_doc_free(doc);
    return GETMEDIA_STREAM_UNSUPPORTED;
  }
  status = host->text(host->user, title, 0);
  const char *description =
      safe_string(yyjson_obj_get(details, "shortDescription"));
  if (status == GETMEDIA_STREAM_OK && description)
    status = host->text(host->user, description, 1);
  yyjson_val *streaming = yyjson_obj_get(root, "streamingData");
  yyjson_val *formats = yyjson_obj_get(streaming, "formats"), *entry;
  size_t i, max;
  yyjson_arr_foreach(formats, i, max, entry) {
    const char *direct = safe_string(yyjson_obj_get(entry, "url"));
    if (status == GETMEDIA_STREAM_OK && direct)
      status = host->format(host->user, direct, GETMEDIA_FORMAT_DIRECT);
  }
  const char *hls = safe_string(yyjson_obj_get(streaming, "hlsManifestUrl"));
  if (status == GETMEDIA_STREAM_OK && hls)
    status = host->format(host->user, hls, GETMEDIA_FORMAT_HLS);
  yyjson_doc_free(doc);
  return status;
}

const gm_extractor gm_youtube_extractor = {"youtube", youtube_match,
                                           youtube_extract};
