#ifndef GETMEDIA_INTERNAL_PEERTUBE_H
#define GETMEDIA_INTERNAL_PEERTUBE_H

#include <getmedia/stream.h>
#include <stddef.h>

typedef getmedia_stream_status (*gm_peertube_text_fn)(void *user,
                                                      const char *value,
                                                      int description);
typedef getmedia_stream_status (*gm_peertube_format_fn)(void *user,
                                                        const char *url,
                                                        int transport);
/* Returns 1 for a matching watch URL, 0 for a non-match, and -1 on allocation
 * failure. On success *api_url is allocated by libcurl and must be curl_free'd.
 */
int gm_peertube_api_url(const char *source, char **api_url);
/* The callbacks borrow strings until they return. Unrecognized JSON leaves
 * *recognized zero and permits the generic extractor to try the page. */
getmedia_stream_status gm_peertube_parse(const unsigned char *data,
                                         size_t length, void *user,
                                         gm_peertube_text_fn text,
                                         gm_peertube_format_fn format,
                                         int *recognized);
#endif
