#include "extractor.h"
#include <getmedia/media.h>
#include <libxml/HTMLparser.h>
#include <libxml/tree.h>
#include <stdlib.h>
#include <string.h>

typedef struct generic_state {
  const gm_extractor_host *host;
  char *title;
  char *description;
  int og_title;
} generic_state;

static getmedia_stream_status set_text(char **target, const xmlChar *value,
                                       int replace) {
  if (!value || (*target && !replace))
    return GETMEDIA_STREAM_OK;
  size_t length = strlen((const char *)value) + 1;
  char *copy = malloc(length);
  if (!copy)
    return GETMEDIA_STREAM_INTERNAL_ERROR;
  memcpy(copy, value, length);
  free(*target);
  *target = copy;
  return GETMEDIA_STREAM_OK;
}

static getmedia_stream_status walk(generic_state *state, xmlNode *node) {
  for (xmlNode *p = node; p; p = p->next) {
    if (p->type == XML_ELEMENT_NODE) {
      getmedia_stream_status status = GETMEDIA_STREAM_OK;
      if (xmlStrEqual(p->name, BAD_CAST "title") && !state->og_title) {
        xmlChar *value = xmlNodeGetContent(p);
        status = set_text(&state->title, value, 0);
        xmlFree(value);
      } else if (xmlStrEqual(p->name, BAD_CAST "meta")) {
        xmlChar *key = xmlGetProp(p, BAD_CAST "property");
        if (!key)
          key = xmlGetProp(p, BAD_CAST "name");
        xmlChar *value = xmlGetProp(p, BAD_CAST "content");
        if (key && value && !xmlStrcasecmp(key, BAD_CAST "og:title")) {
          status = set_text(&state->title, value, !state->og_title);
          state->og_title = 1;
        } else if (key && value &&
                   (!xmlStrcasecmp(key, BAD_CAST "og:description") ||
                    !xmlStrcasecmp(key, BAD_CAST "description"))) {
          status = set_text(&state->description, value, 0);
        } else if (key && value &&
                   (!xmlStrcasecmp(key, BAD_CAST "og:video") ||
                    !xmlStrcasecmp(key, BAD_CAST "og:video:url") ||
                    !xmlStrcasecmp(key, BAD_CAST "og:video:secure_url") ||
                    !xmlStrcasecmp(key, BAD_CAST "og:audio") ||
                    !xmlStrcasecmp(key, BAD_CAST "twitter:player:stream"))) {
          status =
              state->host->format(state->host->user, (const char *)value, -1);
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
          status =
              state->host->format(state->host->user, (const char *)value, -1);
        xmlFree(value);
      }
      if (status != GETMEDIA_STREAM_OK)
        return status;
    }
    if (p->children) {
      getmedia_stream_status status = walk(state, p->children);
      if (status != GETMEDIA_STREAM_OK)
        return status;
    }
  }
  return GETMEDIA_STREAM_OK;
}

static int generic_match(const char *source) {
  (void)source;
  return 1;
}

static getmedia_stream_status generic_extract(const gm_extractor_host *host,
                                              const char *source,
                                              int *handled) {
  *handled = 0;
  unsigned char *bytes = NULL;
  size_t length = 0;
  getmedia_stream_status status =
      host->fetch(host->user, source, &bytes, &length);
  if (status != GETMEDIA_STREAM_OK)
    return status;
  htmlDocPtr doc =
      htmlReadMemory((const char *)bytes, (int)length, source, "UTF-8",
                     HTML_PARSE_NONET | HTML_PARSE_NODEFDTD |
                         HTML_PARSE_NOERROR | HTML_PARSE_NOWARNING);
  free(bytes);
  if (!doc)
    return GETMEDIA_STREAM_INVALID_ARGUMENT;
  *handled = 1;
  generic_state state = {host, NULL, NULL, 0};
  status = walk(&state, xmlDocGetRootElement(doc));
  if (status == GETMEDIA_STREAM_OK && state.title)
    status = host->text(host->user, state.title, 0);
  if (status == GETMEDIA_STREAM_OK && state.description)
    status = host->text(host->user, state.description, 1);
  free(state.title);
  free(state.description);
  xmlFreeDoc(doc);
  return status;
}

const gm_extractor gm_generic_extractor = {"generic", generic_match,
                                           generic_extract};
