#include "manifest.h"
#include <curl/curl.h>
#include <libxml/parser.h>
#include <libxml/tree.h>
#include <limits.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

static int node_is(const xmlNode *node, const char *name) {
  return node && node->type == XML_ELEMENT_NODE &&
         xmlStrEqual(node->name, BAD_CAST name) && node->ns &&
         xmlStrEqual(node->ns->href, BAD_CAST "urn:mpeg:dash:schema:mpd:2011");
}

static int protected_content(const xmlNode *node) {
  for (const xmlNode *p = node->children; p; p = p->next)
    if (node_is(p, "ContentProtection"))
      return 1;
  return 0;
}

/* Resolve through curl's URL API, without ever fetching a resource. */
static char *resolve(const char *base, const char *reference) {
  CURLU *url = curl_url();
  if (!url)
    return NULL;
  char *result = NULL;
  CURLUcode rc = curl_url_set(url, CURLUPART_URL, base, 0);
  if (!rc)
    rc = curl_url_set(url, CURLUPART_URL, reference, 0);
  if (!rc)
    rc = curl_url_get(url, CURLUPART_URL, &result, 0);
  curl_url_cleanup(url);
  return rc ? NULL : result;
}

/* An ambiguous BaseURL list requires selection policy we do not have yet. */
static int apply_base(const xmlNode *node, char **base) {
  const xmlNode *found = NULL;
  for (const xmlNode *p = node->children; p; p = p->next) {
    if (node_is(p, "BaseURL")) {
      if (found)
        return 0;
      found = p;
    }
  }
  if (!found)
    return 1;
  xmlChar *text = xmlNodeGetContent(found);
  if (!text || !*text) {
    xmlFree(text);
    return 0;
  }
  char *next = resolve(*base, (const char *)text);
  xmlFree(text);
  if (!next)
    return 0;
  curl_free(*base);
  *base = next;
  return 1;
}

static int has_addressing(const xmlNode *node) {
  for (const xmlNode *p = node->children; p; p = p->next)
    if (node_is(p, "SegmentList") || node_is(p, "SegmentTemplate") ||
        node_is(p, "SegmentBase"))
      return 1;
  return 0;
}

static getmedia_hls_status append_url(getmedia_hls_playlist *plan,
                                      size_t max_segments, const char *base,
                                      const xmlChar *reference) {
  if (!reference || !*reference)
    return GETMEDIA_HLS_INVALID;
  if (plan->count == max_segments ||
      plan->count == SIZE_MAX / sizeof(*plan->segments))
    return GETMEDIA_HLS_LIMIT;
  char *resolved = resolve(base, (const char *)reference);
  if (!resolved)
    return GETMEDIA_HLS_INVALID;
  /* Store using malloc, as the shared plan destructor uses free. */
  size_t size = strlen(resolved) + 1;
  char *copy = malloc(size);
  if (!copy) {
    curl_free(resolved);
    return GETMEDIA_HLS_NOMEM;
  }
  memcpy(copy, resolved, size);
  curl_free(resolved);
  void *next =
      realloc(plan->segments, (plan->count + 1) * sizeof(*plan->segments));
  if (!next) {
    free(copy);
    return GETMEDIA_HLS_NOMEM;
  }
  plan->segments = next;
  plan->segments[plan->count++] = (getmedia_hls_segment){copy, 0, 0};
  return GETMEDIA_HLS_OK;
}

getmedia_hls_status gm_dash_parse(const char *xml, size_t length,
                                  const char *manifest_url,
                                  const char *representation_id,
                                  size_t max_segments,
                                  getmedia_hls_playlist **out) {
  if (!out)
    return GETMEDIA_HLS_INVALID;
  *out = NULL;
  if (!xml || !length || !manifest_url)
    return GETMEDIA_HLS_INVALID;
  if (length > 1024 * 1024 || length > INT_MAX)
    return GETMEDIA_HLS_LIMIT;
  if (memchr(xml, '\0', length))
    return GETMEDIA_HLS_INVALID;
  /* Refuse DTDs before invoking libxml. This also prevents a host process's
   * global libxml settings from causing an external DTD or entity fetch. XML
   * markup is forced to UTF-8 below, so this byte sequence is unambiguous. */
  static const char doctype[] = "<!DOCTYPE";
  for (size_t i = 0; i + sizeof(doctype) - 1 <= length; ++i)
    if (!memcmp(xml + i, doctype, sizeof(doctype) - 1))
      return GETMEDIA_HLS_INVALID;
  int flags = XML_PARSE_NONET | XML_PARSE_NOERROR | XML_PARSE_NOWARNING;
#if LIBXML_VERSION >= 21300
  flags |= XML_PARSE_NO_XXE;
#endif
  xmlDoc *doc = xmlReadMemory(xml, (int)length, NULL, "UTF-8", flags);
  if (!doc)
    return GETMEDIA_HLS_INVALID;
  getmedia_hls_status status = GETMEDIA_HLS_INVALID;
  getmedia_hls_playlist *plan = NULL;
  char *base = NULL;
  xmlNode *root = xmlDocGetRootElement(doc);
  if (doc->intSubset || doc->extSubset || !node_is(root, "MPD"))
    goto done;
  xmlChar *type = xmlGetProp(root, BAD_CAST "type");
  int dynamic = type && !xmlStrEqual(type, BAD_CAST "static");
  xmlFree(type);
  if (dynamic || protected_content(root)) {
    status = GETMEDIA_HLS_UNSUPPORTED;
    goto done;
  }
  xmlNode *period = NULL, *adaptation = NULL, *representation = NULL;
  for (xmlNode *p = root->children; p; p = p->next) {
    if (node_is(p, "Period")) {
      if (period) {
        status = GETMEDIA_HLS_UNSUPPORTED;
        goto done;
      }
      period = p;
    }
  }
  if (!period)
    goto done;
  if (protected_content(period) || has_addressing(root) ||
      has_addressing(period)) {
    status = GETMEDIA_HLS_UNSUPPORTED;
    goto done;
  }
  for (xmlNode *a = period->children; a && !representation; a = a->next) {
    if (!node_is(a, "AdaptationSet"))
      continue;
    for (xmlNode *r = a->children; r; r = r->next) {
      if (!node_is(r, "Representation"))
        continue;
      xmlChar *id = xmlGetProp(r, BAD_CAST "id");
      int match = !representation_id ||
                  (id && xmlStrEqual(id, BAD_CAST representation_id));
      xmlFree(id);
      if (match) {
        adaptation = a;
        representation = r;
        break;
      }
    }
  }
  if (!representation)
    goto done;
  if (protected_content(adaptation) || protected_content(representation) ||
      has_addressing(adaptation)) {
    status = GETMEDIA_HLS_UNSUPPORTED;
    goto done;
  }
  xmlNode *list = NULL;
  for (xmlNode *p = representation->children; p; p = p->next) {
    if (node_is(p, "SegmentTemplate") || node_is(p, "SegmentBase")) {
      status = GETMEDIA_HLS_UNSUPPORTED;
      goto done;
    }
    if (node_is(p, "SegmentList")) {
      if (list) {
        status = GETMEDIA_HLS_UNSUPPORTED;
        goto done;
      }
      list = p;
    }
  }
  if (!list) {
    status = GETMEDIA_HLS_UNSUPPORTED;
    goto done;
  }
  base = resolve(manifest_url, manifest_url);
  if (!base || !apply_base(root, &base) || !apply_base(period, &base) ||
      !apply_base(adaptation, &base) || !apply_base(representation, &base))
    goto done;
  plan = calloc(1, sizeof(*plan));
  if (!plan) {
    status = GETMEDIA_HLS_NOMEM;
    goto done;
  }
  plan->end_list = 1;
  int initialization_seen = 0, media_seen = 0;
  for (xmlNode *p = list->children; p; p = p->next) {
    if (node_is(p, "Initialization")) {
      if (initialization_seen || media_seen ||
          xmlHasProp(p, BAD_CAST "range")) {
        status = GETMEDIA_HLS_UNSUPPORTED;
        goto done;
      }
      initialization_seen = 1;
      xmlChar *src = xmlGetProp(p, BAD_CAST "sourceURL");
      status = append_url(plan, max_segments, base, src);
      xmlFree(src);
      if (status != GETMEDIA_HLS_OK)
        goto done;
    } else if (node_is(p, "SegmentURL")) {
      if (xmlHasProp(p, BAD_CAST "mediaRange") ||
          xmlHasProp(p, BAD_CAST "index") ||
          xmlHasProp(p, BAD_CAST "indexRange")) {
        status = GETMEDIA_HLS_UNSUPPORTED;
        goto done;
      }
      media_seen = 1;
      xmlChar *src = xmlGetProp(p, BAD_CAST "media");
      status = append_url(plan, max_segments, base, src);
      xmlFree(src);
      if (status != GETMEDIA_HLS_OK)
        goto done;
    }
  }
  if (!media_seen) {
    status = GETMEDIA_HLS_INVALID;
    goto done;
  }
  *out = plan;
  plan = NULL;
  status = GETMEDIA_HLS_OK;
done:
  curl_free(base);
  getmedia_hls_playlist_free(plan);
  xmlFreeDoc(doc);
  return status;
}
