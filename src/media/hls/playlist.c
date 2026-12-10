#include "playlist.h"

#include <limits.h>
#include <math.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

typedef struct line {
  const char *ptr;
  size_t len;
} line;

static int equals(line value, const char *text) {
  size_t len = strlen(text);
  return value.len == len && memcmp(value.ptr, text, len) == 0;
}

static int starts(line value, const char *text) {
  size_t len = strlen(text);
  return value.len >= len && memcmp(value.ptr, text, len) == 0;
}

static int number(line value, double *out) {
  /* HLS decimal-floating-point is ASCII decimal, never locale-dependent. */
  double result = 0, factor = 0.1;
  size_t i = 0;
  int digits = 0;
  while (i < value.len && value.ptr[i] >= '0' && value.ptr[i] <= '9') {
    result = result * 10 + (value.ptr[i++] - '0');
    digits = 1;
  }
  if (i < value.len && value.ptr[i] == '.') {
    ++i;
    while (i < value.len && value.ptr[i] >= '0' && value.ptr[i] <= '9') {
      result += (value.ptr[i++] - '0') * factor;
      factor *= 0.1;
      digits = 1;
    }
  }
  if (!digits || i != value.len || !isfinite(result))
    return 0;
  *out = result;
  return 1;
}

static int integer(line value, unsigned long long *out) {
  unsigned long long result = 0;
  if (!value.len)
    return 0;
  for (size_t i = 0; i < value.len; ++i) {
    unsigned digit = (unsigned)(value.ptr[i] - '0');
    if (digit > 9 || result > (ULLONG_MAX - digit) / 10)
      return 0;
    result = result * 10 + digit;
  }
  *out = result;
  return 1;
}

static getmedia_hls_status append_segment(getmedia_hls_playlist *playlist,
                                          size_t *capacity, size_t maximum,
                                          line uri, double duration,
                                          unsigned discontinuity,
                                          uint64_t offset, uint64_t length,
                                          int initialization) {
  if (playlist->count == maximum)
    return GETMEDIA_HLS_LIMIT;
  if (playlist->count == *capacity) {
    size_t next = *capacity ? *capacity * 2 : 8;
    if (next < *capacity || next > maximum)
      next = maximum;
    if (next > SIZE_MAX / sizeof(*playlist->segments))
      return GETMEDIA_HLS_LIMIT;
    void *memory =
        realloc(playlist->segments, next * sizeof(*playlist->segments));
    if (!memory)
      return GETMEDIA_HLS_NOMEM;
    playlist->segments = memory;
    *capacity = next;
  }
  if (uri.len == SIZE_MAX)
    return GETMEDIA_HLS_LIMIT;
  char *copy = malloc(uri.len + 1);
  if (!copy)
    return GETMEDIA_HLS_NOMEM;
  memcpy(copy, uri.ptr, uri.len);
  copy[uri.len] = '\0';
  playlist->segments[playlist->count++] =
      (getmedia_hls_segment){.uri = copy,
                             .duration = duration,
                             .discontinuity = discontinuity,
                             .initialization = initialization,
                             .range_offset = offset,
                             .range_length = length};
  return GETMEDIA_HLS_OK;
}

static int byte_range(line value, uint64_t *length, uint64_t *offset,
                      int *explicit_offset) {
  const char *at = memchr(value.ptr, '@', value.len);
  line size = {value.ptr, at ? (size_t)(at - value.ptr) : value.len};
  unsigned long long n, start = 0;
  if (!integer(size, &n) || !n)
    return 0;
  *explicit_offset = at != NULL;
  if (at) {
    line position = {at + 1, value.len - (size_t)(at + 1 - value.ptr)};
    if (!integer(position, &start))
      return 0;
  }
  if (start > UINT64_MAX - n)
    return 0;
  *length = (uint64_t)n;
  *offset = (uint64_t)start;
  return 1;
}

static getmedia_hls_status
master_attributes(line attrs, unsigned long long *bandwidth, int *separate) {
  size_t i = 0;
  int have_bandwidth = 0;
  *separate = 0;
  while (i < attrs.len) {
    size_t start = i;
    while (i < attrs.len && attrs.ptr[i] != '=' && attrs.ptr[i] != ',')
      ++i;
    if (i == start || i == attrs.len || attrs.ptr[i] != '=')
      return GETMEDIA_HLS_INVALID;
    line name = {attrs.ptr + start, i - start};
    ++i;
    start = i;
    int quoted = i < attrs.len && attrs.ptr[i] == '"';
    if (quoted) {
      start = ++i;
      while (i < attrs.len && attrs.ptr[i] != '"')
        ++i;
      if (i == attrs.len)
        return GETMEDIA_HLS_INVALID;
    } else {
      while (i < attrs.len && attrs.ptr[i] != ',')
        ++i;
    }
    line value = {attrs.ptr + start, i - start};
    if (!value.len)
      return GETMEDIA_HLS_INVALID;
    if (quoted)
      ++i;
    if (i < attrs.len && attrs.ptr[i] != ',')
      return GETMEDIA_HLS_INVALID;
    if (equals(name, "BANDWIDTH")) {
      if (quoted || have_bandwidth || !integer(value, bandwidth) || !*bandwidth)
        return GETMEDIA_HLS_INVALID;
      have_bandwidth = 1;
    } else if (equals(name, "AUDIO") || equals(name, "VIDEO")) {
      *separate = 1;
    }
    if (i < attrs.len && ++i == attrs.len)
      return GETMEDIA_HLS_INVALID;
  }
  return have_bandwidth ? GETMEDIA_HLS_OK : GETMEDIA_HLS_INVALID;
}

getmedia_hls_status gm_hls_select_master(const char *data, size_t length,
                                         int *is_master, char **uri) {
  if (!is_master || !uri)
    return GETMEDIA_HLS_INVALID;
  *is_master = 0;
  *uri = NULL;
  if (!data || !length || memchr(data, '\0', length))
    return GETMEDIA_HLS_INVALID;
  size_t offset = 0, line_number = 0;
  unsigned long long bandwidth = 0, best = 0;
  int pending = 0, separate = 0;
  char *selected = NULL;
  getmedia_hls_status status = GETMEDIA_HLS_INVALID;
  while (offset < length) {
    size_t start = offset;
    while (offset < length && data[offset] != '\n')
      ++offset;
    line l = {data + start, offset - start};
    if (offset < length)
      ++offset;
    if (l.len && l.ptr[l.len - 1] == '\r')
      --l.len;
    if (++line_number == 1) {
      if (!equals(l, "#EXTM3U"))
        goto done;
      continue;
    }
    if (!l.len)
      continue;
    if (starts(l, "#EXT-X-STREAM-INF:")) {
      *is_master = 1;
      if (pending)
        goto done;
      size_t prefix = strlen("#EXT-X-STREAM-INF:");
      line attrs = {l.ptr + prefix, l.len - prefix};
      if (master_attributes(attrs, &bandwidth, &separate) != GETMEDIA_HLS_OK)
        goto done;
      pending = 1;
    } else if (starts(l, "#EXT-X-SESSION-KEY:") ||
               starts(l, "#EXT-X-DEFINE:")) {
      *is_master = 1;
      status = GETMEDIA_HLS_UNSUPPORTED;
      goto done;
    } else if (l.ptr[0] != '#') {
      if (!pending)
        goto done;
      if (!separate && bandwidth > best) {
        char *next = malloc(l.len + 1);
        if (!next) {
          status = GETMEDIA_HLS_NOMEM;
          goto done;
        }
        memcpy(next, l.ptr, l.len);
        next[l.len] = '\0';
        free(selected);
        selected = next;
        best = bandwidth;
      }
      pending = 0;
    }
  }
  if (pending || !*is_master)
    goto done;
  if (!selected) {
    status = GETMEDIA_HLS_UNSUPPORTED;
    goto done;
  }
  *uri = selected;
  selected = NULL;
  status = GETMEDIA_HLS_OK;
done:
  free(selected);
  return status;
}

void getmedia_hls_playlist_free(getmedia_hls_playlist *playlist) {
  if (!playlist)
    return;
  for (size_t i = 0; i < playlist->count; ++i)
    free(playlist->segments[i].uri);
  free(playlist->segments);
  free(playlist);
}

getmedia_hls_status getmedia_hls_parse(const char *data, size_t length,
                                       size_t max_segments,
                                       getmedia_hls_playlist **out) {
  if (!out)
    return GETMEDIA_HLS_INVALID;
  *out = NULL;
  if (!data || !length || memchr(data, '\0', length))
    return GETMEDIA_HLS_INVALID;
  getmedia_hls_playlist *p = calloc(1, sizeof(*p));
  if (!p)
    return GETMEDIA_HLS_NOMEM;
  getmedia_hls_status status = GETMEDIA_HLS_INVALID;
  size_t offset = 0, line_number = 0, capacity = 0;
  double duration = 0;
  int pending = 0, sequence_seen = 0, target_seen = 0, ended = 0;
  int media_seen = 0;
  int range_pending = 0, range_explicit = 0;
  uint64_t range_length = 0, range_offset = 0;
  unsigned discontinuity = 0;
  while (offset < length) {
    size_t start = offset;
    while (offset < length && data[offset] != '\n')
      ++offset;
    line l = {data + start, offset - start};
    if (offset < length)
      ++offset;
    if (l.len && l.ptr[l.len - 1] == '\r')
      --l.len;
    if (++line_number == 1) {
      if (!equals(l, "#EXTM3U"))
        goto fail;
      continue;
    }
    if (!l.len)
      continue;
    if (ended)
      goto fail;
    if (starts(l, "#EXTINF:")) {
      if (pending)
        goto fail;
      line n = {l.ptr + 8, l.len - 8};
      const char *comma = memchr(n.ptr, ',', n.len);
      if (!comma)
        goto fail;
      n.len = (size_t)(comma - n.ptr);
      if (!number(n, &duration))
        goto fail;
      pending = 1;
    } else if (starts(l, "#EXT-X-MEDIA-SEQUENCE:")) {
      line n = {l.ptr + 22, l.len - 22};
      if (sequence_seen || media_seen || !integer(n, &p->media_sequence))
        goto fail;
      sequence_seen = 1;
      p->has_media_sequence = 1;
    } else if (starts(l, "#EXT-X-TARGETDURATION:")) {
      line n = {l.ptr + 22, l.len - 22};
      unsigned long long value;
      if (target_seen || !integer(n, &value) || !value)
        goto fail;
      p->target_duration = (double)value;
      target_seen = 1;
    } else if (equals(l, "#EXT-X-DISCONTINUITY")) {
      if (discontinuity == UINT_MAX)
        goto fail;
      ++discontinuity;
    } else if (equals(l, "#EXT-X-ENDLIST")) {
      if (pending)
        goto fail;
      p->end_list = ended = 1;
    } else if (starts(l, "#EXT-X-BYTERANGE:")) {
      line value = {l.ptr + 17, l.len - 17};
      if (range_pending ||
          !byte_range(value, &range_length, &range_offset, &range_explicit))
        goto fail;
      range_pending = 1;
    } else if (starts(l, "#EXT-X-MAP:")) {
      line attrs = {l.ptr + 11, l.len - 11};
      if (pending || range_pending || !starts(attrs, "URI=\"") || attrs.len < 7)
        goto fail;
      const char *end = memchr(attrs.ptr + 5, '"', attrs.len - 5);
      if (!end || end == attrs.ptr + 5)
        goto fail;
      uint64_t map_offset = 0, map_length = 0;
      if (end != attrs.ptr + attrs.len - 1) {
        line tail = {end + 1, (size_t)(attrs.ptr + attrs.len - end - 1)};
        if (!starts(tail, ",BYTERANGE=\"") || tail.len < 14 ||
            tail.ptr[tail.len - 1] != '"') {
          status = GETMEDIA_HLS_UNSUPPORTED;
          goto fail;
        }
        line value = {tail.ptr + 12, tail.len - 13};
        int explicit_offset = 0;
        if (!byte_range(value, &map_length, &map_offset, &explicit_offset) ||
            !explicit_offset)
          goto fail;
      }
      line uri = {attrs.ptr + 5, (size_t)(end - attrs.ptr - 5)};
      status = append_segment(p, &capacity, max_segments, uri, 0, discontinuity,
                              map_offset, map_length, 1);
      if (status != GETMEDIA_HLS_OK)
        goto fail;
      status = GETMEDIA_HLS_INVALID;
    } else if (starts(l, "#EXT-X-KEY:") || starts(l, "#EXT-X-STREAM-INF:") ||
               starts(l, "#EXT-X-I-FRAME-STREAM-INF:") ||
               starts(l, "#EXT-X-PART:") || starts(l, "#EXT-X-SKIP:") ||
               starts(l, "#EXT-X-DEFINE:") || equals(l, "#EXT-X-GAP")) {
      status = GETMEDIA_HLS_UNSUPPORTED;
      goto fail;
    } else if (l.ptr[0] != '#') {
      if (!pending)
        goto fail;
      if (range_pending && !range_explicit) {
        if (!p->count || p->segments[p->count - 1].initialization ||
            !p->segments[p->count - 1].range_length ||
            strlen(p->segments[p->count - 1].uri) != l.len ||
            memcmp(p->segments[p->count - 1].uri, l.ptr, l.len))
          goto fail;
        const getmedia_hls_segment *previous = &p->segments[p->count - 1];
        range_offset = previous->range_offset + previous->range_length;
        if (range_offset > UINT64_MAX - range_length)
          goto fail;
      }
      status = append_segment(p, &capacity, max_segments, l, duration,
                              discontinuity, range_offset, range_length, 0);
      if (status != GETMEDIA_HLS_OK)
        goto fail;
      status = GETMEDIA_HLS_INVALID;
      media_seen = 1;
      pending = 0;
      range_pending = range_explicit = 0;
      range_offset = range_length = 0;
    }
  }
  if (pending || range_pending || !target_seen)
    goto fail;
  *out = p;
  return GETMEDIA_HLS_OK;
fail:
  getmedia_hls_playlist_free(p);
  return status;
}
