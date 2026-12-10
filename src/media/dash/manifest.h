#ifndef GETMEDIA_INTERNAL_DASH_MANIFEST_H
#define GETMEDIA_INTERNAL_DASH_MANIFEST_H

#include "../hls/playlist.h"

/* Parse a static DASH MPD with explicit SegmentList URLs or bounded template
 * timelines. Returns an
 * ordered segment plan (initialization first) compatible with the bounded
 * segment scheduler. representation_id may be NULL to select the first
 * representation. DTDs, dynamic MPDs, encryption, byte ranges, multiple
 * periods and unsupported addressing modes are rejected. */
getmedia_hls_status gm_dash_parse(const char *xml, size_t length,
                                  const char *manifest_url,
                                  const char *representation_id,
                                  size_t max_segments,
                                  getmedia_hls_playlist **out);

#endif
