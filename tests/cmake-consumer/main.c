#include "reinclude.h"
#include <getmedia/media.h>
#include <getmedia/reader.h>
#include <libgetmedia/lib.h>
#ifndef GETMEDIA_API
#error GETMEDIA_API must be defined by the installed export header
#endif
int main(void) {
  const char *version = getmedia_version();
  getmedia_reader_options options;
  getmedia_reader_options_init(&options);
  getmedia_reader *reader = NULL;
  getmedia_item *item = NULL;
  getmedia_item_info info = {0};
  info.struct_size = sizeof(info);
  getmedia_reader_cancel(NULL);
  getmedia_reader_close(NULL);
  getmedia_item_release(NULL);
  size_t plane_size = 0;
  int stride = 0;
  return !version || !*version || getmedia_media_is_playlist(NULL) ||
         getmedia_media_entry_count(NULL) ||
         getmedia_media_entry_url(NULL, 0) ||
         options.struct_size != sizeof(options) ||
         getmedia_reader_open(NULL, "x", &options, &reader) !=
             GETMEDIA_STREAM_INVALID_ARGUMENT ||
         getmedia_reader_open_media(NULL, NULL, 0, 0, &options, &reader) !=
             GETMEDIA_STREAM_INVALID_ARGUMENT ||
         getmedia_reader_next(NULL, &item) !=
             GETMEDIA_STREAM_INVALID_ARGUMENT ||
         getmedia_item_get_info(NULL, &info) !=
             GETMEDIA_STREAM_INVALID_ARGUMENT ||
         getmedia_item_plane(NULL, 0, &plane_size, &stride) != NULL;
}
