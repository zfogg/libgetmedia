#include "peertube.h"
#include <curl/curl.h>
#include <getmedia/media.h>
#include <stdio.h>
#include <string.h>
#include <yyjson.h>

static int identifier_valid(const char *id) {
  size_t length = strlen(id);
  if (length != 22 && length != 36)
    return 0;
  for (size_t i = 0; i < length; ++i) {
    unsigned char c = (unsigned char)id[i];
    if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
          (c >= '0' && c <= '9') || (length == 36 && c == '-')))
      return 0;
  }
  return 1;
}

int gm_peertube_api_url(const char *source, char **api_url) {
  *api_url = NULL;
  CURLU *url = curl_url();
  if (!url)
    return -1;
  char *path = NULL;
  int result = 0;
  if (curl_url_set(url, CURLUPART_URL, source, 0) ||
      curl_url_get(url, CURLUPART_PATH, &path, 0))
    goto done;
  const char *id = NULL;
  if (!strncmp(path, "/w/", 3))
    id = path + 3;
  else if (!strncmp(path, "/videos/watch/", 14))
    id = path + 14;
  if (!id || !identifier_valid(id))
    goto done;
  char api_path[64];
  if (snprintf(api_path, sizeof(api_path), "/api/v1/videos/%s", id) < 0 ||
      curl_url_set(url, CURLUPART_PATH, api_path, 0) ||
      curl_url_set(url, CURLUPART_QUERY, NULL, 0) ||
      curl_url_set(url, CURLUPART_FRAGMENT, NULL, 0) ||
      curl_url_get(url, CURLUPART_URL, api_url, 0)) {
    result = -1;
    goto done;
  }
  result = 1;
done:
  curl_free(path);
  curl_url_cleanup(url);
  return result;
}

static const char *safe_string(yyjson_val *value) {
  const char *text = yyjson_get_str(value);
  return text && strlen(text) == yyjson_get_len(value) ? text : NULL;
}

getmedia_stream_status gm_peertube_parse(const unsigned char *data,
                                         size_t length, void *user,
                                         gm_peertube_text_fn text,
                                         gm_peertube_format_fn format,
                                         int *recognized) {
  *recognized = 0;
  yyjson_doc *doc = yyjson_read((const char *)data, length, 0);
  if (!doc)
    return GETMEDIA_STREAM_OK;
  yyjson_val *root = yyjson_doc_get_root(doc);
  const char *uuid = safe_string(yyjson_obj_get(root, "uuid"));
  const char *name = safe_string(yyjson_obj_get(root, "name"));
  if (!yyjson_is_obj(root) || !uuid || !name || !*uuid || !*name) {
    yyjson_doc_free(doc);
    return GETMEDIA_STREAM_OK;
  }
  *recognized = 1;
  getmedia_stream_status status = text(user, name, 0);
  const char *description = safe_string(yyjson_obj_get(root, "description"));
  if (status == GETMEDIA_STREAM_OK && description)
    status = text(user, description, 1);
  yyjson_val *entries = yyjson_obj_get(root, "files"), *entry;
  size_t index, maximum;
  yyjson_arr_foreach(entries, index, maximum, entry) {
    const char *value = safe_string(yyjson_obj_get(entry, "fileUrl"));
    if (status == GETMEDIA_STREAM_OK && value)
      status = format(user, value, GETMEDIA_FORMAT_DIRECT);
  }
  entries = yyjson_obj_get(root, "streamingPlaylists");
  yyjson_arr_foreach(entries, index, maximum, entry) {
    const char *value = safe_string(yyjson_obj_get(entry, "playlistUrl"));
    if (status == GETMEDIA_STREAM_OK && value)
      status = format(user, value, GETMEDIA_FORMAT_HLS);
  }
  yyjson_doc_free(doc);
  return status;
}
