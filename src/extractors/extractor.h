#pragma once

#include <getmedia/stream.h>
#include <stddef.h>
#include <stdint.h>

typedef struct gm_extractor_format {
  const char *id;
  const char *mime_type;
  const char *codecs;
  int kind;
  uint32_t width, height;
  uint64_t bitrate;
} gm_extractor_format;

/* All callbacks run synchronously. The host owns user; returned fetch buffers
 * belong to the caller and must be freed. Text and format strings are borrowed
 * only for the callback. Fetch applies the context's network policy, timeout,
 * cancellation and response limits (one MiB by default, up to eight MiB
 * through fetch_limited). */
typedef struct gm_extractor_host {
  void *user;
  getmedia_stream_status (*fetch)(void *user, const char *url,
                                  unsigned char **data, size_t *length);
  getmedia_stream_status (*fetch_limited)(void *user, const char *url,
                                          size_t limit, unsigned char **data,
                                          size_t *length);
  getmedia_stream_status (*youtube_post)(void *user, const char *url,
                                         const char *body, const char *visitor,
                                         size_t limit, unsigned char **data,
                                         size_t *length);
  getmedia_stream_status (*text)(void *user, const char *value,
                                 int description);
  getmedia_stream_status (*format)(void *user, const char *url, int transport);
  getmedia_stream_status (*format_detail)(void *user, const char *url,
                                          int transport,
                                          const gm_extractor_format *details);
  /* NULL starts a playlist; subsequent calls append borrowed entry URLs. */
  getmedia_stream_status (*playlist_entry)(void *user, const char *url);
} gm_extractor_host;

typedef struct gm_extractor {
  const char *name;
  /* Match is side-effect free: 1 matches, 0 declines, -1 signals failure. */
  int (*match)(const char *source);
  /* Set handled only after recognizing a response. An unhandled extractor must
   * not emit metadata or formats. Errors abort extraction; the host discards
   * partial output. All inputs and the host are borrowed for this call. */
  getmedia_stream_status (*extract)(const gm_extractor_host *host,
                                    const char *source, int *handled);
} gm_extractor;

extern const gm_extractor gm_peertube_extractor;

extern const gm_extractor gm_youtube_extractor;

extern const gm_extractor gm_generic_extractor;
