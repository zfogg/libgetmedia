#include "../../src/media/dash/manifest.h"
#include <stdio.h>
#include <string.h>

#define CHECK(c)                                                               \
  do {                                                                         \
    if (!(c)) {                                                                \
      fprintf(stderr, "failed line %d: %s\n", __LINE__, #c);                   \
      return 1;                                                                \
    }                                                                          \
  } while (0)

static getmedia_hls_status parse(const char *xml, const char *id, size_t max,
                                 getmedia_hls_playlist **out) {
  return gm_dash_parse(xml, strlen(xml), "https://example.com/a/manifest.mpd",
                       id, max, out);
}

int gm_test_dash_manifest(void) {
  const char *xml =
      "<MPD xmlns='urn:mpeg:dash:schema:mpd:2011' type='static'>"
      "<BaseURL>media/</BaseURL><Period><AdaptationSet>"
      "<Representation id='low'><SegmentList><SegmentURL "
      "media='low.m4s'/></SegmentList></Representation>"
      "<Representation id='hi'><BaseURL>video/</BaseURL><SegmentList>"
      "<Initialization sourceURL='init.mp4'/><SegmentURL media='1.m4s'/>"
      "<SegmentURL media='../2.m4s?x=1'/></SegmentList></Representation>"
      "</AdaptationSet></Period></MPD>";
  getmedia_hls_playlist *plan = NULL;
  CHECK(parse(xml, "hi", 3, &plan) == GETMEDIA_HLS_OK);
  CHECK(plan->count == 3 && plan->end_list);
  CHECK(!strcmp(plan->segments[0].uri,
                "https://example.com/a/media/video/init.mp4"));
  CHECK(!strcmp(plan->segments[1].uri,
                "https://example.com/a/media/video/1.m4s"));
  CHECK(
      !strcmp(plan->segments[2].uri, "https://example.com/a/media/2.m4s?x=1"));
  getmedia_hls_playlist_free(plan);
  plan = NULL;
  CHECK(parse(xml, "hi", 2, &plan) == GETMEDIA_HLS_LIMIT && !plan);
  CHECK(parse(xml, "missing", 3, &plan) == GETMEDIA_HLS_INVALID && !plan);
  CHECK(parse("<!DOCTYPE MPD [<!ENTITY x SYSTEM 'file:///etc/passwd'>]><MPD "
              "xmlns='urn:mpeg:dash:schema:mpd:2011'>&x;</MPD>",
              NULL, 3, &plan) == GETMEDIA_HLS_INVALID &&
        !plan);
  CHECK(parse("<MPD xmlns='urn:mpeg:dash:schema:mpd:2011' type='dynamic'/>",
              NULL, 3, &plan) == GETMEDIA_HLS_UNSUPPORTED &&
        !plan);
  CHECK(parse("<MPD><Period/></MPD>", NULL, 3, &plan) == GETMEDIA_HLS_INVALID &&
        !plan);
  const char *range =
      "<MPD "
      "xmlns='urn:mpeg:dash:schema:mpd:2011'><Period><AdaptationSet><"
      "Representation><SegmentList><SegmentURL media='a' "
      "mediaRange='0-10'/></SegmentList></Representation></AdaptationSet></"
      "Period></MPD>";
  CHECK(parse(range, NULL, 3, &plan) == GETMEDIA_HLS_UNSUPPORTED && !plan);
  const char *encrypted =
      "<MPD "
      "xmlns='urn:mpeg:dash:schema:mpd:2011'><Period><AdaptationSet><"
      "ContentProtection/><Representation><SegmentList><SegmentURL "
      "media='a'/></SegmentList></Representation></AdaptationSet></Period></"
      "MPD>";
  CHECK(parse(encrypted, NULL, 3, &plan) == GETMEDIA_HLS_UNSUPPORTED && !plan);
  const char *timeline =
      "<MPD xmlns='urn:mpeg:dash:schema:mpd:2011'><Period><AdaptationSet>"
      "<SegmentTemplate "
      "initialization='$RepresentationID$/init-$Bandwidth$.mp4' "
      "media='$RepresentationID$/seg-$Number%03d$-$Time$.m4s' startNumber='7'>"
      "<SegmentTimeline><S t='100' d='10' "
      "r='1'/></SegmentTimeline></SegmentTemplate>"
      "<Representation id='vid' "
      "bandwidth='1200'/></AdaptationSet></Period></MPD>";
  /* Number and Time together are invalid. */
  CHECK(parse(timeline, "vid", 3, &plan) == GETMEDIA_HLS_INVALID && !plan);
  const char *numbered =
      "<MPD xmlns='urn:mpeg:dash:schema:mpd:2011'><Period><AdaptationSet>"
      "<SegmentTemplate "
      "initialization='$RepresentationID$/init-$Bandwidth$.mp4' "
      "media='$RepresentationID$/seg-$Number%03d$.m4s' startNumber='7'>"
      "<SegmentTimeline><S t='100' d='10' "
      "r='1'/></SegmentTimeline></SegmentTemplate>"
      "<Representation id='vid' "
      "bandwidth='1200'/></AdaptationSet></Period></MPD>";
  CHECK(parse(numbered, "vid", 3, &plan) == GETMEDIA_HLS_OK);
  CHECK(
      plan->count == 3 &&
      !strcmp(plan->segments[0].uri,
              "https://example.com/a/vid/init-1200.mp4") &&
      !strcmp(plan->segments[1].uri, "https://example.com/a/vid/seg-007.m4s") &&
      !strcmp(plan->segments[2].uri, "https://example.com/a/vid/seg-008.m4s"));
  getmedia_hls_playlist_free(plan);
  plan = NULL;
  CHECK(parse(numbered, "vid", 2, &plan) == GETMEDIA_HLS_LIMIT && !plan);
  const char *timed =
      "<MPD "
      "xmlns='urn:mpeg:dash:schema:mpd:2011'><Period><AdaptationSet><"
      "Representation id='v'>"
      "<SegmentTemplate media='s-$Time$.m4s'><SegmentTimeline><S t='10' d='5' "
      "r='1'/><S d='3'/></SegmentTimeline></SegmentTemplate>"
      "</Representation></AdaptationSet></Period></MPD>";
  CHECK(parse(timed, "v", 3, &plan) == GETMEDIA_HLS_OK);
  CHECK(plan->count == 3 &&
        !strcmp(plan->segments[0].uri, "https://example.com/a/s-10.m4s") &&
        !strcmp(plan->segments[1].uri, "https://example.com/a/s-15.m4s") &&
        !strcmp(plan->segments[2].uri, "https://example.com/a/s-20.m4s"));
  getmedia_hls_playlist_free(plan);
  plan = NULL;
  const char *negative =
      "<MPD "
      "xmlns='urn:mpeg:dash:schema:mpd:2011'><Period><AdaptationSet><"
      "Representation id='v'>"
      "<SegmentTemplate media='$Number$'><SegmentTimeline><S d='1' "
      "r='-1'/></SegmentTimeline></SegmentTemplate>"
      "</Representation></AdaptationSet></Period></MPD>";
  CHECK(parse(negative, "v", 3, &plan) == GETMEDIA_HLS_UNSUPPORTED && !plan);
  const char *escaped =
      "<MPD "
      "xmlns='urn:mpeg:dash:schema:mpd:2011'><Period><AdaptationSet><"
      "Representation id='v'>"
      "<SegmentTemplate media='s-$$-$Number$.m4s'><SegmentTimeline><S "
      "d='1'/></SegmentTimeline></SegmentTemplate>"
      "</Representation></AdaptationSet></Period></MPD>";
  CHECK(parse(escaped, "v", 3, &plan) == GETMEDIA_HLS_OK);
  CHECK(plan->count == 1 &&
        !strcmp(plan->segments[0].uri, "https://example.com/a/s-$-1.m4s"));
  getmedia_hls_playlist_free(plan);
  plan = NULL;
  const char *overflow =
      "<MPD "
      "xmlns='urn:mpeg:dash:schema:mpd:2011'><Period><AdaptationSet><"
      "Representation id='v'>"
      "<SegmentTemplate media='$Time$'><SegmentTimeline><S "
      "t='18446744073709551615' d='1'/></SegmentTimeline></SegmentTemplate>"
      "</Representation></AdaptationSet></Period></MPD>";
  CHECK(parse(overflow, "v", 3, &plan) == GETMEDIA_HLS_LIMIT && !plan);
  return 0;
}
