#include "../extractors/extractor.h"
#include "context.h"
#include <getmedia/media.h>
#include <limits.h>
#include <stdlib.h>
#include <string.h>

typedef struct format {
  char *url, *id, *mime_type, *codecs;
  int transport, kind;
  uint32_t width, height;
  uint64_t bitrate;
} format;

struct getmedia_media {
  char *source, *title, *description;
  format *formats;
  size_t count;
  char **entries;
  size_t entry_count;
  int is_playlist;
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
  for (size_t i = 0; i < media->count; ++i) {
    free(media->formats[i].url);
    free(media->formats[i].id);
    free(media->formats[i].mime_type);
    free(media->formats[i].codecs);
  }
  free(media->formats);
  for (size_t i = 0; i < media->entry_count; ++i)
    free(media->entries[i]);
  free(media->entries);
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

int getmedia_media_is_playlist(const getmedia_media *m) {
  return m ? m->is_playlist : 0;
}

size_t getmedia_media_entry_count(const getmedia_media *m) {
  return m ? m->entry_count : 0;
}

const char *getmedia_media_entry_url(const getmedia_media *m, size_t i) {
  return m && i < m->entry_count ? m->entries[i] : NULL;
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

const char *getmedia_media_format_id(const getmedia_media *m, size_t i) {
  return m && i < m->count ? m->formats[i].id : NULL;
}

const char *getmedia_media_format_mime_type(const getmedia_media *m, size_t i) {
  return m && i < m->count ? m->formats[i].mime_type : NULL;
}

const char *getmedia_media_format_codecs(const getmedia_media *m, size_t i) {
  return m && i < m->count ? m->formats[i].codecs : NULL;
}

int getmedia_media_format_kind(const getmedia_media *m, size_t i) {
  return m && i < m->count ? m->formats[i].kind : GETMEDIA_FORMAT_KIND_UNKNOWN;
}

uint32_t getmedia_media_format_width(const getmedia_media *m, size_t i) {
  return m && i < m->count ? m->formats[i].width : 0;
}

uint32_t getmedia_media_format_height(const getmedia_media *m, size_t i) {
  return m && i < m->count ? m->formats[i].height : 0;
}

uint64_t getmedia_media_format_bitrate(const getmedia_media *m, size_t i) {
  return m && i < m->count ? m->formats[i].bitrate : 0;
}

static getmedia_stream_status
add_format_kind(getmedia_media *media, const char *candidate, int forced_kind,
                const gm_extractor_format *details) {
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
  format item = {0};
  item.url = url;
  item.transport = forced_kind >= 0
                       ? forced_kind
                       : (kind < 0 ? GETMEDIA_FORMAT_DIRECT : kind);
  if (details) {
    if ((details->id && strlen(details->id) > 128) ||
        (details->mime_type && strlen(details->mime_type) > 256) ||
        (details->codecs && strlen(details->codecs) > 1024) ||
        details->kind < GETMEDIA_FORMAT_KIND_UNKNOWN ||
        details->kind > GETMEDIA_FORMAT_KIND_AUDIO) {
      free(url);
      return GETMEDIA_STREAM_INVALID_ARGUMENT;
    }
    item.id = details->id ? copy_string(details->id) : NULL;
    item.mime_type =
        details->mime_type ? copy_string(details->mime_type) : NULL;
    item.codecs = details->codecs ? copy_string(details->codecs) : NULL;
    if ((details->id && !item.id) || (details->mime_type && !item.mime_type) ||
        (details->codecs && !item.codecs)) {
      free(item.url);
      free(item.id);
      free(item.mime_type);
      free(item.codecs);
      return GETMEDIA_STREAM_INTERNAL_ERROR;
    }
    item.kind = details->kind;
    item.width = details->width;
    item.height = details->height;
    item.bitrate = details->bitrate;
  }
  void *next =
      realloc(media->formats, (media->count + 1) * sizeof(*media->formats));
  if (!next) {
    free(item.url);
    free(item.id);
    free(item.mime_type);
    free(item.codecs);
    return GETMEDIA_STREAM_INTERNAL_ERROR;
  }
  media->formats = next;
  media->formats[media->count++] = item;
  return GETMEDIA_STREAM_OK;
}

static getmedia_stream_status add_format(getmedia_media *media,
                                         const char *candidate) {
  return add_format_kind(media, candidate, -1, NULL);
}

typedef struct extraction_call {
  getmedia_context *context;
  getmedia_media *media;
  uint32_t timeout_ms;
} extraction_call;

static getmedia_stream_status extractor_fetch(void *user, const char *url,
                                              unsigned char **data,
                                              size_t *length) {
  extraction_call *call = user;
  return gm_fetch_bounded(call->context, url, call->timeout_ms, data, length);
}

static getmedia_stream_status
extractor_fetch_limited(void *user, const char *url, size_t limit,
                        unsigned char **data, size_t *length) {
  extraction_call *call = user;
  return gm_fetch_with_limit(call->context, url, call->timeout_ms, limit, data,
                             length);
}

static getmedia_stream_status
extractor_youtube_post(void *user, const char *url, const char *body,
                       const char *visitor, size_t limit, unsigned char **data,
                       size_t *length) {
  extraction_call *call = user;
  if (strcmp(url,
             "https://www.youtube.com/youtubei/v1/player?prettyPrint=false") &&
      strcmp(url,
             "https://www.youtube.com/youtubei/v1/browse?prettyPrint=false"))
    return GETMEDIA_STREAM_INVALID_ARGUMENT;
  return gm_fetch_youtube_post(call->context, url, body, visitor,
                               call->timeout_ms, limit, data, length);
}

static getmedia_stream_status extractor_text(void *user, const char *value,
                                             int description) {
  extraction_call *call = user;
  if (!value || (description != 0 && description != 1))
    return GETMEDIA_STREAM_INVALID_ARGUMENT;
  char **target = description ? &call->media->description : &call->media->title;
  char *copy = copy_string(value);
  if (!copy)
    return GETMEDIA_STREAM_INTERNAL_ERROR;
  free(*target);
  *target = copy;
  return GETMEDIA_STREAM_OK;
}

static getmedia_stream_status extractor_format(void *user, const char *value,
                                               int transport) {
  extraction_call *call = user;
  if (!value ||
      (transport != -1 && transport != GETMEDIA_FORMAT_DIRECT &&
       transport != GETMEDIA_FORMAT_HLS && transport != GETMEDIA_FORMAT_DASH))
    return GETMEDIA_STREAM_INVALID_ARGUMENT;
  return add_format_kind(call->media, value, transport, NULL);
}

static getmedia_stream_status
extractor_format_detail(void *user, const char *value, int transport,
                        const gm_extractor_format *details) {
  extraction_call *call = user;
  if (!value || !details ||
      (transport != GETMEDIA_FORMAT_DIRECT &&
       transport != GETMEDIA_FORMAT_HLS && transport != GETMEDIA_FORMAT_DASH))
    return GETMEDIA_STREAM_INVALID_ARGUMENT;
  return add_format_kind(call->media, value, transport, details);
}

static getmedia_stream_status extractor_playlist_entry(void *user,
                                                       const char *url) {
  extraction_call *call = user;
  getmedia_media *media = call->media;
  if (!url) {
    media->is_playlist = 1;
    return GETMEDIA_STREAM_OK;
  }
  if (!media->is_playlist || media->entry_count >= 10000)
    return GETMEDIA_STREAM_LIMIT_EXCEEDED;
  char *copy = copy_string(url);
  if (!copy)
    return GETMEDIA_STREAM_INTERNAL_ERROR;
  void *next =
      realloc(media->entries, (media->entry_count + 1) * sizeof(char *));
  if (!next) {
    free(copy);
    return GETMEDIA_STREAM_INTERNAL_ERROR;
  }
  media->entries = next;
  media->entries[media->entry_count++] = copy;
  return GETMEDIA_STREAM_OK;
}

static const gm_extractor *const extractors[] = {
    &gm_youtube_extractor, &gm_peertube_extractor, &gm_generic_extractor};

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
    int recognized = 0;
    extraction_call call = {context, media, timeout_ms};
    gm_extractor_host host = {&call,
                              extractor_fetch,
                              extractor_fetch_limited,
                              extractor_youtube_post,
                              extractor_text,
                              extractor_format,
                              extractor_format_detail,
                              extractor_playlist_entry};
    status = GETMEDIA_STREAM_OK;
    for (size_t i = 0; i < sizeof(extractors) / sizeof(extractors[0]); ++i) {
      int matched = extractors[i]->match(media->source);
      if (matched < 0) {
        status = GETMEDIA_STREAM_INTERNAL_ERROR;
        break;
      }
      if (matched)
        status = extractors[i]->extract(&host, media->source, &recognized);
      if (status != GETMEDIA_STREAM_OK || recognized)
        break;
    }
    if (status == GETMEDIA_STREAM_OK && !recognized)
      status = GETMEDIA_STREAM_UNSUPPORTED;
  }
  if (status == GETMEDIA_STREAM_OK && !media->count && !media->is_playlist)
    status = GETMEDIA_STREAM_UNSUPPORTED;
  if (status != GETMEDIA_STREAM_OK) {
    getmedia_media_release(media);
    return status;
  }
  *out = media;
  return GETMEDIA_STREAM_OK;
}
