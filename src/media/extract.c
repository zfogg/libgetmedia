#include "context.h"
#include "peertube.h"
#include <getmedia/media.h>
#include <libxml/HTMLparser.h>
#include <libxml/tree.h>
#include <limits.h>
#include <stdlib.h>
#include <string.h>

typedef struct format {
  char *url;
  int transport;
} format;
struct getmedia_media {
  char *source, *title, *description;
  format *formats;
  size_t count;
  int og_title;
};

static char *copy_string(const char *value) {
  size_t n = strlen(value) + 1;
  char *copy = malloc(n);
  if (copy)
    memcpy(copy, value, n);
  return copy;
}

static int suffix(const char *value, const char *ending) {
  size_t n = strlen(value), m = strlen(ending);
  if (n < m)
    return 0;
  value += n - m;
  for (size_t i = 0; i < m; ++i) {
    unsigned char a = (unsigned char)value[i], b = (unsigned char)ending[i];
    if (a >= 'A' && a <= 'Z')
      a = (unsigned char)(a + ('a' - 'A'));
    if (a != b)
      return 0;
  }
  return 1;
}

/* Resolve and validate scheme/credentials before exposing a candidate. Network
 * destination policy is enforced again when a caller actually connects. */
static char *resolve_url(const char *base, const char *reference, int *kind) {
  CURLU *url = curl_url();
  if (!url)
    return NULL;
  char *scheme = NULL, *user = NULL, *path = NULL, *resolved = NULL;
  char *copy = NULL;
  if (curl_url_set(url, CURLUPART_URL, base, 0) ||
      (reference && curl_url_set(url, CURLUPART_URL, reference, 0)) ||
      curl_url_get(url, CURLUPART_SCHEME, &scheme, 0) ||
      (strcmp(scheme, "http") && strcmp(scheme, "https")) ||
      curl_url_get(url, CURLUPART_USER, &user, 0) == CURLUE_OK ||
      curl_url_get(url, CURLUPART_PATH, &path, 0) ||
      curl_url_get(url, CURLUPART_URL, &resolved, 0))
    goto done;
  *kind = -1;
  if (suffix(path, ".m3u8"))
    *kind = GETMEDIA_FORMAT_HLS;
  else if (suffix(path, ".mpd"))
    *kind = GETMEDIA_FORMAT_DASH;
  else if (suffix(path, ".mp4") || suffix(path, ".webm") ||
           suffix(path, ".m4a") || suffix(path, ".mp3") ||
           suffix(path, ".ogg") || suffix(path, ".opus") ||
           suffix(path, ".wav") || suffix(path, ".mov") ||
           suffix(path, ".m4v") || suffix(path, ".mkv"))
    *kind = GETMEDIA_FORMAT_DIRECT;
  copy = copy_string(resolved);
done:
  curl_free(scheme);
  curl_free(user);
  curl_free(path);
  curl_free(resolved);
  curl_url_cleanup(url);
  return copy;
}

void getmedia_media_release(getmedia_media *media) {
  if (!media)
    return;
  free(media->source);
  free(media->title);
  free(media->description);
  for (size_t i = 0; i < media->count; ++i)
    free(media->formats[i].url);
  free(media->formats);
  free(media);
}
const char *getmedia_media_source_url(const getmedia_media *m) {
  return m ? m->source : NULL;
}
const char *getmedia_media_title(const getmedia_media *m) {
  return m ? m->title : NULL;
}
const char *getmedia_media_description(const getmedia_media *m) {
  return m ? m->description : NULL;
}
size_t getmedia_media_format_count(const getmedia_media *m) {
  return m ? m->count : 0;
}
const char *getmedia_media_format_url(const getmedia_media *m, size_t i) {
  return m && i < m->count ? m->formats[i].url : NULL;
}
int getmedia_media_format_transport(const getmedia_media *m, size_t i) {
  return m && i < m->count ? m->formats[i].transport : -1;
}

static getmedia_stream_status
add_format_kind(getmedia_media *media, const char *candidate, int forced_kind) {
  int kind;
  char *url = resolve_url(media->source, candidate, &kind);
  if (!url)
    return GETMEDIA_STREAM_OK; /* Ignore non-HTTP or invalid candidates. */
  for (size_t i = 0; i < media->count; ++i)
    if (!strcmp(media->formats[i].url, url)) {
      free(url);
      return GETMEDIA_STREAM_OK;
    }
  if (media->count == 64) {
    free(url);
    return GETMEDIA_STREAM_LIMIT_EXCEEDED;
  }
  void *next =
      realloc(media->formats, (media->count + 1) * sizeof(*media->formats));
  if (!next) {
    free(url);
    return GETMEDIA_STREAM_INTERNAL_ERROR;
  }
  media->formats = next;
  media->formats[media->count++] = (format){
      url, forced_kind >= 0 ? forced_kind
                            : (kind < 0 ? GETMEDIA_FORMAT_DIRECT : kind)};
  return GETMEDIA_STREAM_OK;
}

static getmedia_stream_status add_format(getmedia_media *media,
                                         const char *candidate) {
  return add_format_kind(media, candidate, -1);
}

static getmedia_stream_status set_text(char **target, const xmlChar *value,
                                       int replace) {
  if (!value || (*target && !replace))
    return GETMEDIA_STREAM_OK;
  char *copy = copy_string((const char *)value);
  if (!copy)
    return GETMEDIA_STREAM_INTERNAL_ERROR;
  free(*target);
  *target = copy;
  return GETMEDIA_STREAM_OK;
}

static getmedia_stream_status peertube_text(void *user, const char *value,
                                            int description) {
  getmedia_media *media = user;
  return set_text(description ? &media->description : &media->title,
                  (const xmlChar *)value, 0);
}

static getmedia_stream_status peertube_format(void *user, const char *value,
                                              int transport) {
  return add_format_kind(user, value, transport);
}

static getmedia_stream_status walk(getmedia_media *media, xmlNode *node) {
  for (xmlNode *p = node; p; p = p->next) {
    if (p->type == XML_ELEMENT_NODE) {
      getmedia_stream_status status = GETMEDIA_STREAM_OK;
      if (xmlStrEqual(p->name, BAD_CAST "title") && !media->og_title) {
        xmlChar *value = xmlNodeGetContent(p);
        status = set_text(&media->title, value, 0);
        xmlFree(value);
      } else if (xmlStrEqual(p->name, BAD_CAST "meta")) {
        xmlChar *key = xmlGetProp(p, BAD_CAST "property");
        if (!key)
          key = xmlGetProp(p, BAD_CAST "name");
        xmlChar *value = xmlGetProp(p, BAD_CAST "content");
        if (key && value && !xmlStrcasecmp(key, BAD_CAST "og:title")) {
          status = set_text(&media->title, value, !media->og_title);
          media->og_title = 1;
        } else if (key && value &&
                   (!xmlStrcasecmp(key, BAD_CAST "og:description") ||
                    !xmlStrcasecmp(key, BAD_CAST "description"))) {
          status = set_text(&media->description, value, 0);
        } else if (key && value &&
                   (!xmlStrcasecmp(key, BAD_CAST "og:video") ||
                    !xmlStrcasecmp(key, BAD_CAST "og:video:url") ||
                    !xmlStrcasecmp(key, BAD_CAST "og:video:secure_url") ||
                    !xmlStrcasecmp(key, BAD_CAST "og:audio") ||
                    !xmlStrcasecmp(key, BAD_CAST "twitter:player:stream"))) {
          status = add_format(media, (const char *)value);
        }
        xmlFree(key);
        xmlFree(value);
      } else if (xmlStrEqual(p->name, BAD_CAST "video") ||
                 xmlStrEqual(p->name, BAD_CAST "audio") ||
                 (xmlStrEqual(p->name, BAD_CAST "source") && p->parent &&
                  (xmlStrEqual(p->parent->name, BAD_CAST "video") ||
                   xmlStrEqual(p->parent->name, BAD_CAST "audio")))) {
        xmlChar *value = xmlGetProp(p, BAD_CAST "src");
        if (value && *value)
          status = add_format(media, (const char *)value);
        xmlFree(value);
      }
      if (status != GETMEDIA_STREAM_OK)
        return status;
    }
    if (p->children) {
      getmedia_stream_status status = walk(media, p->children);
      if (status != GETMEDIA_STREAM_OK)
        return status;
    }
  }
  return GETMEDIA_STREAM_OK;
}

getmedia_stream_status getmedia_extract_url(getmedia_context *context,
                                            const char *url,
                                            uint32_t timeout_ms,
                                            getmedia_media **out) {
  if (!out)
    return GETMEDIA_STREAM_INVALID_ARGUMENT;
  *out = NULL;
  if (!context || !url || !*url || (uint64_t)timeout_ms > (uint64_t)LONG_MAX ||
      gm_runtime_is_loop_thread(context->runtime))
    return GETMEDIA_STREAM_INVALID_ARGUMENT;
  getmedia_media *media = calloc(1, sizeof(*media));
  if (!media)
    return GETMEDIA_STREAM_INTERNAL_ERROR;
  int kind;
  media->source = resolve_url(url, NULL, &kind);
  if (!media->source) {
    getmedia_media_release(media);
    return GETMEDIA_STREAM_INVALID_ARGUMENT;
  }
  getmedia_stream_status status;
  if (kind >= 0) {
    status = add_format(media, media->source);
  } else {
    unsigned char *bytes = NULL;
    size_t length = 0;
    char *api_url = NULL;
    int matched = gm_peertube_api_url(media->source, &api_url);
    int recognized = 0;
    status = matched < 0 ? GETMEDIA_STREAM_INTERNAL_ERROR : GETMEDIA_STREAM_OK;
    if (matched > 0) {
      status = gm_fetch_bounded(context, api_url, timeout_ms, &bytes, &length);
      curl_free(api_url);
      if (status == GETMEDIA_STREAM_OK)
        status = gm_peertube_parse(bytes, length, media, peertube_text,
                                   peertube_format, &recognized);
      free(bytes);
      bytes = NULL;
      length = 0;
      /* A matching path on an unrelated site can return 404. Preserve the
       * generic page extractor for that case, but propagate other errors. */
      if (status == GETMEDIA_STREAM_NETWORK_ERROR)
        status = GETMEDIA_STREAM_OK;
    }
    if (status == GETMEDIA_STREAM_OK && !recognized)
      status =
          gm_fetch_bounded(context, media->source, timeout_ms, &bytes, &length);
    if (status == GETMEDIA_STREAM_OK && !recognized) {
      htmlDocPtr doc = htmlReadMemory(
          (const char *)bytes, (int)length, media->source, "UTF-8",
          HTML_PARSE_NONET | HTML_PARSE_NODEFDTD | HTML_PARSE_NOERROR |
              HTML_PARSE_NOWARNING);
      if (!doc)
        status = GETMEDIA_STREAM_INVALID_ARGUMENT;
      else {
        status = walk(media, xmlDocGetRootElement(doc));
        xmlFreeDoc(doc);
      }
    }
    free(bytes);
  }
  if (status == GETMEDIA_STREAM_OK && !media->count)
    status = GETMEDIA_STREAM_UNSUPPORTED;
  if (status != GETMEDIA_STREAM_OK) {
    getmedia_media_release(media);
    return status;
  }
  *out = media;
  return GETMEDIA_STREAM_OK;
}
