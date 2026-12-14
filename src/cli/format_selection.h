#ifndef GETMEDIA_CLI_FORMAT_SELECTION_H
#define GETMEDIA_CLI_FORMAT_SELECTION_H
#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

struct cli_format {
  std::string id;
  std::string mime;
  std::string codecs;
  int kind;
  uint32_t width, height;
  uint64_t bitrate;
};
struct cli_selection {
  size_t first;
  size_t second;
  bool merge;
};
/* Select the first satisfiable slash-separated alternative. A pair requires
 * exactly one video-only and one audio-only format. */
bool cli_select_formats(const std::vector<cli_format> &formats,
                        std::string_view expression, cli_selection &out);
#endif
