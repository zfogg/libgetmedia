#include "extractor.h"
#include "youtube_js.h"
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
           !strcmp(host, "m.youtube.com") ||
           !strcmp(host, "music.youtube.com")) {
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

/* Parse only YouTube-owned playlist URLs, never arbitrary redirect targets. */
static int playlist_id(const char *source, char id[129]) {
  CURLU *u = curl_url();
  char *host = NULL, *path = NULL, *query = NULL;
  int matched = 0;
  if (!u)
    return -1;
  if (curl_url_set(u, CURLUPART_URL, source, 0) ||
      curl_url_get(u, CURLUPART_HOST, &host, 0) ||
      curl_url_get(u, CURLUPART_PATH, &path, 0) ||
      curl_url_get(u, CURLUPART_QUERY, &query, 0))
    goto done;
  if (strcmp(host, "youtube.com") && strcmp(host, "www.youtube.com") &&
      strcmp(host, "m.youtube.com") && strcmp(host, "music.youtube.com") &&
      strcmp(host, "youtu.be"))
    goto done;
  if (strcmp(path, "/playlist") && strcmp(path, "/watch") &&
      strcmp(host, "youtu.be"))
    goto done;
  const char *p = query;
  while (p && *p) {
    if (!strncmp(p, "list=", 5)) {
      p += 5;
      size_t n = strcspn(p, "&#");
      if (n && n <= 128 &&
          strspn(p, "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz"
                    "0123456789_-") >= n) {
        memcpy(id, p, n);
        id[n] = 0;
        matched = 1;
      }
      break;
    }
    p = strchr(p, '&');
    if (p)
      ++p;
  }
done:
  curl_free(host);
  curl_free(path);
  curl_free(query);
  curl_url_cleanup(u);
  return matched;
}

static int youtube_match(const char *source) {
  char id[12];
  char list[129];
  int playlist = playlist_id(source, list);
  return playlist ? playlist : video_id(source, id);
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

static const unsigned char *find_bytes(const unsigned char *data, size_t size,
                                       const char *needle) {
  size_t n = strlen(needle);
  for (size_t i = 0; i + n <= size; ++i)
    if (!memcmp(data + i, needle, n))
      return data + i;
  return NULL;
}

/* Read one JSON string from a page configuration field without evaluating JS.
 */
static char *page_string(const unsigned char *data, size_t size,
                         const char *key) {
  const unsigned char *found = find_bytes(data, size, key);
  if (!found)
    return NULL;
  size_t pos = (size_t)(found - data) + strlen(key);
  while (pos < size && (data[pos] == ' ' || data[pos] == '\t' ||
                        data[pos] == '\r' || data[pos] == '\n'))
    ++pos;
  if (pos >= size || data[pos++] != ':')
    return NULL;
  while (pos < size && (data[pos] == ' ' || data[pos] == '\t' ||
                        data[pos] == '\r' || data[pos] == '\n'))
    ++pos;
  yyjson_doc *doc = yyjson_read((const char *)data + pos, size - pos,
                                YYJSON_READ_STOP_WHEN_DONE);
  if (!doc)
    return NULL;
  const char *value = safe_string(yyjson_doc_get_root(doc));
  char *copy = NULL;
  if (value && strlen(value) <= 1024) {
    copy = malloc(strlen(value) + 1);
    if (copy)
      memcpy(copy, value, strlen(value) + 1);
  }
  yyjson_doc_free(doc);
  return copy;
}

static unsigned player_timestamp(const unsigned char *data, size_t size) {
  const unsigned char *found = find_bytes(data, size, "signatureTimestamp");
  if (!found)
    return 0;
  size_t p = (size_t)(found - data) + strlen("signatureTimestamp");
  while (p < size && (data[p] == ' ' || data[p] == '\t'))
    ++p;
  if (p >= size || data[p++] != ':')
    return 0;
  while (p < size && (data[p] == ' ' || data[p] == '\t'))
    ++p;
  unsigned value = 0, digits = 0;
  while (p < size && data[p] >= '0' && data[p] <= '9' && digits < 8) {
    value = value * 10 + (unsigned)(data[p++] - '0');
    ++digits;
  }
  return digits >= 5 ? value : 0;
}

static char *cipher_param(const char *cipher, const char *key) {
  size_t keylen = strlen(key);
  const char *p = cipher;
  while (p && *p) {
    if (!strncmp(p, key, keylen) && p[keylen] == '=') {
      p += keylen + 1;
      size_t len = strcspn(p, "&");
      if (len > 16384)
        return NULL;
      int decoded_len = 0;
      char *value = curl_easy_unescape(NULL, p, (int)len, &decoded_len);
      if (value && (size_t)decoded_len != strlen(value)) {
        curl_free(value);
        return NULL;
      }
      return value;
    }
    p = strchr(p, '&');
    if (p)
      ++p;
  }
  return NULL;
}

static const char *url_challenge(const char *url, size_t *length) {
  const char *query = strchr(url, '?'), *n = query ? query + 1 : NULL;
  while (n && *n) {
    if (n[0] == 'n' && n[1] == '=') {
      n += 2;
      *length = strcspn(n, "&#");
      return *length ? n : NULL;
    }
    n = strchr(n, '&');
    if (n)
      ++n;
  }
  *length = 0;
  return NULL;
}

typedef struct challenge_set {
  char n[64][257], sig[64][257];
  size_t n_count, sig_count;
} challenge_set;

static void add_challenge(char values[64][257], size_t *count,
                          const char *value, size_t len, const char *alphabet) {
  if (!value || !len || len > 256 || *count >= 64 ||
      strspn(value, alphabet) < len)
    return;
  for (size_t i = 0; i < *count; ++i)
    if (strlen(values[i]) == len && !memcmp(values[i], value, len))
      return;
  memcpy(values[*count], value, len);
  values[*count][len] = 0;
  ++*count;
}

static void collect_challenges(yyjson_val *formats, challenge_set *set) {
  static const char alpha_n[] =
      "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789_-";
  static const char alpha_s[] =
      "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789_-.~";
  yyjson_val *entry;
  size_t i, max;
  yyjson_arr_foreach(formats, i, max, entry) {
    if (yyjson_obj_get(entry, "drmFamilies") ||
        yyjson_obj_get(entry, "licenseInfos"))
      continue;
    const char *url = safe_string(yyjson_obj_get(entry, "url"));
    const char *cipher = safe_string(yyjson_obj_get(entry, "signatureCipher"));
    if (!cipher)
      cipher = safe_string(yyjson_obj_get(entry, "cipher"));
    char *decoded = NULL, *signature = NULL;
    if (!url && cipher && strlen(cipher) <= 32768) {
      decoded = cipher_param(cipher, "url");
      signature = cipher_param(cipher, "s");
      url = decoded;
      if (signature)
        add_challenge(set->sig, &set->sig_count, signature, strlen(signature),
                      alpha_s);
    }
    if (url) {
      size_t len = 0;
      const char *n = url_challenge(url, &len);
      add_challenge(set->n, &set->n_count, n, len, alpha_n);
    }
    curl_free(decoded);
    curl_free(signature);
  }
}

static char *challenge_requests(const challenge_set *set) {
  yyjson_mut_doc *doc = yyjson_mut_doc_new(NULL);
  if (!doc)
    return NULL;
  yyjson_mut_val *root = yyjson_mut_arr(doc);
  yyjson_mut_doc_set_root(doc, root);
  int ok = root != NULL;
  for (size_t type = 0; ok && type < 2; ++type) {
    yyjson_mut_val *entry = yyjson_mut_obj(doc);
    yyjson_mut_val *values =
        entry ? yyjson_mut_obj_add_arr(doc, entry, "challenges") : NULL;
    ok = entry && values &&
         yyjson_mut_obj_add_str(doc, entry, "type", type ? "sig" : "n") &&
         yyjson_mut_arr_add_val(root, entry);
    size_t count = type ? set->sig_count : set->n_count;
    for (size_t i = 0; ok && i < count; ++i)
      ok = yyjson_mut_arr_add_str(doc, values, type ? set->sig[i] : set->n[i]);
  }
  size_t length = 0;
  char *json = ok ? yyjson_mut_write(doc, 0, &length) : NULL;
  yyjson_mut_doc_free(doc);
  if (length >= 64 * 1024) {
    free(json);
    return NULL;
  }
  return json;
}

static char *player_request(const char *id, unsigned timestamp) {
  yyjson_mut_doc *doc = yyjson_mut_doc_new(NULL);
  if (!doc)
    return NULL;
  yyjson_mut_val *root = yyjson_mut_obj(doc);
  yyjson_mut_doc_set_root(doc, root);
  yyjson_mut_val *context =
      root ? yyjson_mut_obj_add_obj(doc, root, "context") : NULL;
  yyjson_mut_val *client =
      context ? yyjson_mut_obj_add_obj(doc, context, "client") : NULL;
  yyjson_mut_val *playback =
      root ? yyjson_mut_obj_add_obj(doc, root, "playbackContext") : NULL;
  yyjson_mut_val *content =
      playback ? yyjson_mut_obj_add_obj(doc, playback, "contentPlaybackContext")
               : NULL;
  int ok =
      client && content &&
      yyjson_mut_obj_add_str(doc, client, "clientName", "TVHTML5") &&
      yyjson_mut_obj_add_str(doc, client, "clientVersion", "5.20260707") &&
      yyjson_mut_obj_add_str(doc, client, "deviceMake", "Samsung") &&
      yyjson_mut_obj_add_str(doc, client, "deviceModel", "UKS9800") &&
      yyjson_mut_obj_add_str(doc, client, "osName", "Tizen") &&
      yyjson_mut_obj_add_str(doc, client, "osVersion", "2.4.0") &&
      yyjson_mut_obj_add_str(
          doc, client, "userAgent",
          "Mozilla/5.0 (SMART-TV; Linux; Tizen 2.4.0) AppleWebKit/538.1 "
          "(KHTML, like Gecko) Version/2.4.0 TV Safari/538.1") &&
      yyjson_mut_obj_add_str(doc, root, "videoId", id) &&
      yyjson_mut_obj_add_str(doc, content, "html5Preference",
                             "HTML5_PREF_WANTS") &&
      yyjson_mut_obj_add_uint(doc, content, "signatureTimestamp", timestamp) &&
      yyjson_mut_obj_add_bool(doc, root, "contentCheckOk", true) &&
      yyjson_mut_obj_add_bool(doc, root, "racyCheckOk", true);
  size_t length = 0;
  char *json = ok ? yyjson_mut_write(doc, 0, &length) : NULL;
  yyjson_mut_doc_free(doc);
  if (length >= 1400) {
    free(json);
    return NULL;
  }
  return json;
}

static yyjson_doc *solve_challenges(yyjson_val *streaming,
                                    const unsigned char *player,
                                    size_t player_size) {
  if (!player)
    return NULL;
  challenge_set *set = calloc(1, sizeof(*set));
  if (!set)
    return NULL;
  collect_challenges(yyjson_obj_get(streaming, "formats"), set);
  collect_challenges(yyjson_obj_get(streaming, "adaptiveFormats"), set);
  if (!set->n_count && !set->sig_count) {
    free(set);
    return NULL;
  }
  char *requests = challenge_requests(set);
  if (!requests) {
    free(set);
    return NULL;
  }
  char *result = NULL;
  yyjson_doc *doc = NULL;
  if (!gm_youtube_js_solve((const char *)player, player_size, requests,
                           &result))
    doc = yyjson_read(result, strlen(result), 0);
  free(result);
  free(requests);
  free(set);
  return doc;
}

static const char *solution(yyjson_doc *doc, size_t index,
                            const char *challenge) {
  if (!doc)
    return NULL;
  yyjson_val *entry = yyjson_arr_get(
      yyjson_obj_get(yyjson_doc_get_root(doc), "responses"), index);
  return safe_string(yyjson_obj_get(yyjson_obj_get(entry, "data"), challenge));
}

static char *resolve_n(const char *url, yyjson_doc *solutions) {
  size_t nlen = 0;
  const char *n = url_challenge(url, &nlen);
  if (!n) {
    char *copy = malloc(strlen(url) + 1);
    if (copy)
      memcpy(copy, url, strlen(url) + 1);
    return copy;
  }
  if (!nlen || nlen > 256 ||
      strspn(
          n,
          "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789_-") <
          nlen)
    return NULL;
  char challenge[257];
  memcpy(challenge, n, nlen);
  challenge[nlen] = 0;
  const char *solved = solution(solutions, 0, challenge);
  char *encoded = solved ? curl_easy_escape(NULL, solved, 0) : NULL,
       *output = NULL;
  if (encoded && strlen(encoded) <= 512) {
    size_t prefix = (size_t)(n - url), suffix = strlen(n + nlen),
           repl = strlen(encoded);
    if (prefix + repl + suffix < 16384) {
      output = malloc(prefix + repl + suffix + 1);
      if (output) {
        memcpy(output, url, prefix);
        memcpy(output + prefix, encoded, repl);
        memcpy(output + prefix + repl, n + nlen, suffix + 1);
      }
    }
  }
  curl_free(encoded);
  return output;
}

static char *resolve_cipher(const char *cipher, yyjson_doc *solutions) {
  if (strlen(cipher) > 32768)
    return NULL;
  char *url = cipher_param(cipher, "url"),
       *signature = cipher_param(cipher, "s"),
       *parameter = cipher_param(cipher, "sp");
  char *encoded = NULL, *combined = NULL, *output = NULL;
  if (!url || strchr(url, '#') || !signature || !*signature ||
      strlen(signature) > 256 ||
      strspn(signature, "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz01"
                        "23456789_-.~") != strlen(signature))
    goto done;
  if (parameter &&
      (!*parameter || strlen(parameter) > 32 ||
       strspn(
           parameter,
           "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789_") !=
           strlen(parameter)))
    goto done;
  const char *name = parameter ? parameter : "signature",
             *solved = solution(solutions, 1, signature);
  encoded = solved ? curl_easy_escape(NULL, solved, 0) : NULL;
  if (!encoded || strlen(url) + strlen(name) + strlen(encoded) + 3 > 16384)
    goto done;
  size_t length = strlen(url) + strlen(name) + strlen(encoded) + 3;
  combined = malloc(length);
  if (!combined)
    goto done;
  snprintf(combined, length, "%s%c%s=%s", url, strchr(url, '?') ? '&' : '?',
           name, encoded);
  output = resolve_n(combined, solutions);
done:
  free(combined);
  curl_free(encoded);
  curl_free(url);
  curl_free(signature);
  curl_free(parameter);
  return output;
}

typedef struct playlist_walk {
  const gm_extractor_host *host;
  char *continuation;
  size_t entries;
} playlist_walk;

static getmedia_stream_status
playlist_nodes(yyjson_val *node, playlist_walk *walk, unsigned depth) {
  if (depth > 48)
    return GETMEDIA_STREAM_LIMIT_EXCEEDED;
  if (yyjson_is_arr(node)) {
    size_t i, max;
    yyjson_val *item;
    yyjson_arr_foreach(node, i, max, item) {
      getmedia_stream_status status = playlist_nodes(item, walk, depth + 1);
      if (status != GETMEDIA_STREAM_OK)
        return status;
    }
  } else if (yyjson_is_obj(node)) {
    yyjson_val *renderer = yyjson_obj_get(node, "playlistVideoRenderer");
    if (!renderer) {
      yyjson_val *lockup = yyjson_obj_get(node, "lockupViewModel");
      const char *type = safe_string(yyjson_obj_get(lockup, "contentType"));
      if (type && !strcmp(type, "LOCKUP_CONTENT_TYPE_VIDEO"))
        renderer = lockup;
    }
    if (renderer) {
      const char *id = safe_string(yyjson_obj_get(renderer, "videoId"));
      if (!id)
        id = safe_string(yyjson_obj_get(renderer, "contentId"));
      if (id && strlen(id) == 11 &&
          strspn(id, "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz"
                     "0123456789_-") == 11) {
        if (++walk->entries > 10000)
          return GETMEDIA_STREAM_LIMIT_EXCEEDED;
        char url[64];
        snprintf(url, sizeof(url), "https://www.youtube.com/watch?v=%s", id);
        return walk->host->playlist_entry(walk->host->user, url);
      }
      return GETMEDIA_STREAM_OK;
    }
    yyjson_val *continuation = yyjson_obj_get(node, "continuationItemRenderer");
    int view_model = 0;
    if (!continuation) {
      continuation = yyjson_obj_get(node, "continuationItemViewModel");
      view_model = continuation != NULL;
    }
    if (continuation) {
      yyjson_val *endpoint =
          yyjson_obj_get(continuation, view_model ? "continuationCommand"
                                                  : "continuationEndpoint");
      if (view_model)
        endpoint = yyjson_obj_get(endpoint, "innertubeCommand");
      yyjson_val *command = yyjson_obj_get(endpoint, "continuationCommand");
      const char *token = safe_string(yyjson_obj_get(command, "token"));
      if (!token || !*token || walk->continuation)
        return GETMEDIA_STREAM_UNSUPPORTED;
      size_t length = strlen(token);
      if (length > 8192)
        return GETMEDIA_STREAM_LIMIT_EXCEEDED;
      walk->continuation = malloc(length + 1);
      if (!walk->continuation)
        return GETMEDIA_STREAM_INTERNAL_ERROR;
      memcpy(walk->continuation, token, length + 1);
      return GETMEDIA_STREAM_OK;
    }
    yyjson_obj_iter iter = yyjson_obj_iter_with(node);
    yyjson_val *key;
    while ((key = yyjson_obj_iter_next(&iter))) {
      getmedia_stream_status status =
          playlist_nodes(yyjson_obj_iter_get_val(key), walk, depth + 1);
      if (status != GETMEDIA_STREAM_OK)
        return status;
    }
  }
  return GETMEDIA_STREAM_OK;
}

static yyjson_doc *initial_data(const unsigned char *data, size_t size) {
  const unsigned char *p = find_bytes(data, size, "ytInitialData");
  if (!p)
    return NULL;
  size_t pos = (size_t)(p - data) + strlen("ytInitialData");
  while (pos < size && (data[pos] == ' ' || data[pos] == '\t' ||
                        data[pos] == '\r' || data[pos] == '\n'))
    ++pos;
  if (pos >= size || data[pos++] != '=')
    return NULL;
  while (pos < size && (data[pos] == ' ' || data[pos] == '\t' ||
                        data[pos] == '\r' || data[pos] == '\n'))
    ++pos;
  return yyjson_read((const char *)data + pos, size - pos,
                     YYJSON_READ_STOP_WHEN_DONE);
}

static char *playlist_request(const char *token, const char *version) {
  yyjson_mut_doc *doc = yyjson_mut_doc_new(NULL);
  if (!doc)
    return NULL;
  yyjson_mut_val *root = yyjson_mut_obj(doc);
  yyjson_mut_val *context = yyjson_mut_obj(doc);
  yyjson_mut_val *client = yyjson_mut_obj(doc);
  if (!root || !context || !client ||
      !yyjson_mut_obj_add_str(doc, client, "clientName", "WEB") ||
      !yyjson_mut_obj_add_str(doc, client, "clientVersion", version) ||
      !yyjson_mut_obj_add_val(doc, context, "client", client) ||
      !yyjson_mut_obj_add_val(doc, root, "context", context) ||
      !yyjson_mut_obj_add_str(doc, root, "continuation", token)) {
    yyjson_mut_doc_free(doc);
    return NULL;
  }
  yyjson_mut_doc_set_root(doc, root);
  char *body = yyjson_mut_write(doc, 0, NULL);
  yyjson_mut_doc_free(doc);
  return body;
}

/* Restrict traversal to playlist entries, not adjacent recommendation shelves.
 */
static yyjson_val *playlist_contents(yyjson_val *root) {
  yyjson_val *contents = yyjson_obj_get(root, "contents");
  yyjson_val *browse =
      yyjson_obj_get(contents, "twoColumnBrowseResultsRenderer");
  yyjson_val *tabs = yyjson_obj_get(browse, "tabs");
  size_t i, count;
  yyjson_val *tab;
  yyjson_arr_foreach(tabs, i, count, tab) {
    yyjson_val *renderer = yyjson_obj_get(tab, "tabRenderer");
    if (!yyjson_is_true(yyjson_obj_get(renderer, "selected")))
      continue;
    yyjson_val *content = yyjson_obj_get(renderer, "content");
    yyjson_val *sections = yyjson_obj_get(
        yyjson_obj_get(content, "sectionListRenderer"), "contents");
    yyjson_val *section = yyjson_arr_get(sections, 0);
    return yyjson_obj_get(yyjson_obj_get(section, "itemSectionRenderer"),
                          "contents");
  }
  return NULL;
}

static getmedia_stream_status youtube_playlist(const gm_extractor_host *host,
                                               const char *id) {
  if (!host->playlist_entry || !host->fetch_limited)
    return GETMEDIA_STREAM_UNSUPPORTED;
  char url[192];
  snprintf(url, sizeof(url), "https://www.youtube.com/playlist?list=%s", id);
  unsigned char *data = NULL;
  size_t length = 0;
  getmedia_stream_status status =
      host->fetch_limited(host->user, url, 4 * 1024 * 1024, &data, &length);
  if (status != GETMEDIA_STREAM_OK)
    return status;
  yyjson_doc *doc = initial_data(data, length);
  char *visitor = page_string(data, length, "\"VISITOR_DATA\"");
  char *version = page_string(data, length, "\"INNERTUBE_CLIENT_VERSION\"");
  free(data);
  if (!doc) {
    free(visitor);
    free(version);
    return GETMEDIA_STREAM_UNSUPPORTED;
  }
  yyjson_val *root = yyjson_doc_get_root(doc);
  yyjson_val *metadata = yyjson_obj_get(root, "metadata");
  const char *title = safe_string(yyjson_obj_get(
      yyjson_obj_get(metadata, "playlistMetadataRenderer"), "title"));
  yyjson_val *contents = playlist_contents(root);
  if (!title || !contents) {
    status = GETMEDIA_STREAM_UNSUPPORTED;
    goto done;
  }
  status = host->playlist_entry(host->user, NULL);
  if (status == GETMEDIA_STREAM_OK)
    status = host->text(host->user, title, 0);
  playlist_walk walk = {host, NULL, 0};
  if (status == GETMEDIA_STREAM_OK)
    status = playlist_nodes(contents, &walk, 0);
  for (unsigned page = 0; status == GETMEDIA_STREAM_OK && walk.continuation;
       ++page) {
    if (page >= 100 || !host->youtube_post || !version) {
      status = GETMEDIA_STREAM_LIMIT_EXCEEDED;
      break;
    }
    char *token = walk.continuation;
    walk.continuation = NULL;
    char *body = playlist_request(token, version);
    free(token);
    if (!body) {
      status = GETMEDIA_STREAM_INTERNAL_ERROR;
      break;
    }
    data = NULL;
    length = 0;
    status = host->youtube_post(
        host->user,
        "https://www.youtube.com/youtubei/v1/browse?prettyPrint=false", body,
        visitor, 4 * 1024 * 1024, &data, &length);
    free(body);
    if (status != GETMEDIA_STREAM_OK)
      break;
    yyjson_doc *next = yyjson_read((const char *)data, length, 0);
    free(data);
    if (!next) {
      status = GETMEDIA_STREAM_UNSUPPORTED;
      break;
    }
    yyjson_val *next_root = yyjson_doc_get_root(next);
    yyjson_val *actions =
        yyjson_obj_get(next_root, "onResponseReceivedActions");
    if (!actions)
      actions = yyjson_obj_get(next_root, "onResponseReceivedEndpoints");
    status = actions ? playlist_nodes(actions, &walk, 0)
                     : GETMEDIA_STREAM_UNSUPPORTED;
    yyjson_doc_free(next);
  }
  free(walk.continuation);
done:
  yyjson_doc_free(doc);
  free(visitor);
  free(version);
  return status;
}

static getmedia_stream_status youtube_extract(const gm_extractor_host *host,
                                              const char *source,
                                              int *handled) {
  *handled = 1;
  char list[129];
  int playlist = playlist_id(source, list);
  if (playlist < 0)
    return GETMEDIA_STREAM_INTERNAL_ERROR;
  if (playlist)
    return youtube_playlist(host, list);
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
  char *visitor = page_string(bytes, length, "\"VISITOR_DATA\"");
  char *js_path = page_string(bytes, length, "\"jsUrl\"");
  free(bytes);
  if (!doc) {
    free(visitor);
    free(js_path);
    return GETMEDIA_STREAM_UNSUPPORTED;
  }
  yyjson_val *root = yyjson_doc_get_root(doc);
  const char *state = safe_string(
      yyjson_obj_get(yyjson_obj_get(root, "playabilityStatus"), "status"));
  yyjson_val *details = yyjson_obj_get(root, "videoDetails");
  const char *actual_id = safe_string(yyjson_obj_get(details, "videoId"));
  const char *title = safe_string(yyjson_obj_get(details, "title"));
  if (!state || strcmp(state, "OK") || !actual_id || strcmp(actual_id, id) ||
      !title) {
    yyjson_doc_free(doc);
    free(visitor);
    free(js_path);
    return GETMEDIA_STREAM_UNSUPPORTED;
  }
  status = host->text(host->user, title, 0);
  const char *description =
      safe_string(yyjson_obj_get(details, "shortDescription"));
  if (status == GETMEDIA_STREAM_OK && description)
    status = host->text(host->user, description, 1);
  unsigned char *player = NULL;
  size_t player_size = 0;
  yyjson_doc *api_doc = NULL;
  if (status == GETMEDIA_STREAM_OK && visitor && js_path &&
      host->youtube_post && !strncmp(js_path, "/s/player/", 10) &&
      !strstr(js_path, "..") &&
      strspn(js_path,
             "/.abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_"
             "-") == strlen(js_path)) {
    char player_url[1200];
    const char *player_id_end = strchr(js_path + strlen("/s/player/"), '/');
    if (player_id_end && player_id_end > js_path + strlen("/s/player/") &&
        snprintf(
            player_url, sizeof(player_url),
            "https://www.youtube.com%.*s/tv-player-ias.vflset/tv-player-ias.js",
            (int)(player_id_end - js_path), js_path) > 0 &&
        host->fetch_limited(host->user, player_url, 8 * 1024 * 1024, &player,
                            &player_size) == GETMEDIA_STREAM_OK) {
      unsigned timestamp = player_timestamp(player, player_size);
      if (timestamp) {
        char *body = player_request(id, timestamp);
        unsigned char *api_bytes = NULL;
        size_t api_len = 0;
        if (body &&
            host->youtube_post(
                host->user,
                "https://www.youtube.com/youtubei/v1/player?prettyPrint=false",
                body, visitor, 4 * 1024 * 1024, &api_bytes,
                &api_len) == GETMEDIA_STREAM_OK)
          api_doc = yyjson_read((const char *)api_bytes, api_len, 0);
        free(api_bytes);
        free(body);
      }
    }
  }
  yyjson_val *api_root = api_doc ? yyjson_doc_get_root(api_doc) : NULL;
  const char *api_state = safe_string(
      yyjson_obj_get(yyjson_obj_get(api_root, "playabilityStatus"), "status"));
  const char *api_id = safe_string(
      yyjson_obj_get(yyjson_obj_get(api_root, "videoDetails"), "videoId"));
  if (api_state && !strcmp(api_state, "OK") && api_id && !strcmp(api_id, id))
    root = api_root;
  yyjson_val *streaming = yyjson_obj_get(root, "streamingData");
  yyjson_doc *solutions = solve_challenges(streaming, player, player_size);

  size_t exposed = 0;
  char seen_ids[64][32] = {{0}};
  for (int adaptive = 0; adaptive < 2 && exposed < 64; ++adaptive) {
    yyjson_val *formats = yyjson_obj_get(streaming, adaptive ? "adaptiveFormats"
                                                             : "formats"),
               *entry;
    size_t i, max;
    yyjson_arr_foreach(formats, i, max, entry) {
      if (exposed == 64)
        break;
      const char *direct = safe_string(yyjson_obj_get(entry, "url"));
      if (status != GETMEDIA_STREAM_OK ||
          yyjson_obj_get(entry, "drmFamilies") ||
          yyjson_obj_get(entry, "licenseInfos"))
        continue;
      const char *cipher =
          safe_string(yyjson_obj_get(entry, "signatureCipher"));
      if (!cipher)
        cipher = safe_string(yyjson_obj_get(entry, "cipher"));
      char *resolved = direct   ? resolve_n(direct, solutions)
                       : cipher ? resolve_cipher(cipher, solutions)
                                : NULL;
      if (!resolved)
        continue;
      const char *mime = safe_string(yyjson_obj_get(entry, "mimeType"));
      int role = GETMEDIA_FORMAT_KIND_MUXED;
      if (adaptive) {
        if (mime && !strncmp(mime, "video/", 6))
          role = GETMEDIA_FORMAT_KIND_VIDEO;
        else if (mime && !strncmp(mime, "audio/", 6))
          role = GETMEDIA_FORMAT_KIND_AUDIO;
        else {
          free(resolved);
          continue;
        }
      }
      char id[32], media_type[257], codecs[1025];
      const char *id_value = NULL, *mime_value = NULL, *codec_value = NULL;
      yyjson_val *itag = yyjson_obj_get(entry, "itag");
      if (yyjson_is_uint(itag)) {
        char base[24];
        snprintf(base, sizeof(base), "%llu",
                 (unsigned long long)yyjson_get_uint(itag));
        snprintf(id, sizeof(id), "%s%s", base,
                 yyjson_is_true(yyjson_obj_get(entry, "isDrc")) ? "-drc" : "");
        unsigned suffix = 2;
        for (;;) {
          int exists = 0;
          for (size_t j = 0; j < exposed; ++j)
            if (!strcmp(seen_ids[j], id)) {
              exists = 1;
              break;
            }
          if (!exists)
            break;
          snprintf(id, sizeof(id), "%s-%u", base, suffix++);
        }
        id_value = id;
      }
      if (mime) {
        size_t len = strcspn(mime, ";");
        if (len && len < sizeof(media_type)) {
          memcpy(media_type, mime, len);
          media_type[len] = 0;
          mime_value = media_type;
        }
        const char *start = strstr(mime, "codecs=\"");
        if (start) {
          start += strlen("codecs=\"");
          const char *end = strchr(start, '\"');
          if (end && (size_t)(end - start) < sizeof(codecs)) {
            memcpy(codecs, start, (size_t)(end - start));
            codecs[end - start] = 0;
            codec_value = codecs;
          }
        }
      }
      uint64_t width = yyjson_get_uint(yyjson_obj_get(entry, "width"));
      uint64_t height = yyjson_get_uint(yyjson_obj_get(entry, "height"));
      gm_extractor_format details = {
          id_value,
          mime_value,
          codec_value,
          role,
          width <= UINT32_MAX ? (uint32_t)width : 0,
          height <= UINT32_MAX ? (uint32_t)height : 0,
          yyjson_get_uint(yyjson_obj_get(entry, "bitrate"))};
      if (host->format_detail)
        status = host->format_detail(host->user, resolved,
                                     GETMEDIA_FORMAT_DIRECT, &details);
      else
        status = host->format(host->user, resolved, GETMEDIA_FORMAT_DIRECT);
      if (status == GETMEDIA_STREAM_OK) {
        if (id_value)
          memcpy(seen_ids[exposed], id_value, strlen(id_value) + 1);
        ++exposed;
      }
      free(resolved);
    }
  }
  yyjson_doc_free(solutions);
  free(player);
  free(visitor);
  free(js_path);
  yyjson_doc_free(api_doc);
  yyjson_doc_free(doc);
  return status;
}

const gm_extractor gm_youtube_extractor = {"youtube", youtube_match,
                                           youtube_extract};
