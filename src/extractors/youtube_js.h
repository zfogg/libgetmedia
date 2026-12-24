#ifndef GETMEDIA_YOUTUBE_JS_H
#define GETMEDIA_YOUTUBE_JS_H

#include <stddef.h>
/* The caller owns *result. Only a bounded yt-dlp solver runs; no host
 * filesystem, network, module loader, clock, or process capabilities exist. */
int gm_youtube_js_solve(const char *player, size_t player_size,
                        const char *requests_json, char **result);
#endif
