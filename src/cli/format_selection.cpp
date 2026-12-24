#include "format_selection.h"
#include <charconv>
#include <getmedia/media.h>
#include <limits>

static constexpr size_t none = std::numeric_limits<size_t>::max();

static bool better(const cli_format &candidate, const cli_format &current) {
  if (candidate.height != current.height)
    return candidate.height > current.height;
  if (candidate.width != current.width)
    return candidate.width > current.width;
  return candidate.bitrate > current.bitrate;
}

static size_t select_one(const std::vector<cli_format> &formats,
                         std::string_view selector) {
  int kind = -1;
  if (selector == "best" || selector == "b")
    kind = GETMEDIA_FORMAT_KIND_MUXED;
  else if (selector == "bestvideo" || selector == "bv")
    kind = GETMEDIA_FORMAT_KIND_VIDEO;
  else if (selector == "bestaudio" || selector == "ba")
    kind = GETMEDIA_FORMAT_KIND_AUDIO;
  if (kind >= 0) {
    size_t best = none;
    for (size_t i = 0; i < formats.size(); ++i) {
      if (formats[i].kind != kind &&
          !(kind == GETMEDIA_FORMAT_KIND_MUXED &&
            formats[i].kind == GETMEDIA_FORMAT_KIND_UNKNOWN))
        continue;
      if (best == none || better(formats[i], formats[best]))
        best = i;
    }
    return best;
  }
  for (size_t i = 0; i < formats.size(); ++i)
    if (!formats[i].id.empty() && formats[i].id == selector)
      return i;
  size_t index = 0;
  auto parsed = std::from_chars(selector.data(),
                                selector.data() + selector.size(), index);
  if (parsed.ec == std::errc{} &&
      parsed.ptr == selector.data() + selector.size() && index &&
      index <= formats.size() && formats[index - 1].id.empty())
    return index - 1;
  return none;
}

bool cli_select_formats(const std::vector<cli_format> &formats,
                        std::string_view expression, cli_selection &out) {
  while (!expression.empty()) {
    size_t slash = expression.find('/');
    auto alt = expression.substr(0, slash);
    size_t plus = alt.find('+');
    if (plus == std::string_view::npos) {
      size_t selected = select_one(formats, alt);
      if (selected != none) {
        out = {selected, none, false};
        return true;
      }
    } else if (alt.find('+', plus + 1) == std::string_view::npos) {
      size_t a = select_one(formats, alt.substr(0, plus)),
             b = select_one(formats, alt.substr(plus + 1));
      if (a != none && (alt.substr(plus + 1) == "bestaudio" ||
                        alt.substr(plus + 1) == "ba")) {
        size_t compatible = none;
        for (size_t i = 0; i < formats.size(); ++i) {
          const auto &audio = formats[i];
          if (audio.kind != GETMEDIA_FORMAT_KIND_AUDIO)
            continue;
          bool supported =
              (formats[a].mime == "video/webm" && audio.mime == "audio/webm" &&
               (audio.codecs.find("opus") == 0 ||
                audio.codecs.find("vorbis") == 0)) ||
              (formats[a].mime == "video/mp4" && audio.mime == "audio/mp4" &&
               audio.codecs.find("mp4a") == 0);
          if (supported &&
              (compatible == none || better(audio, formats[compatible])))
            compatible = i;
        }
        if (compatible != none)
          b = compatible;
      }
      if (a != none && b != none &&
          formats[a].kind == GETMEDIA_FORMAT_KIND_AUDIO &&
          formats[b].kind == GETMEDIA_FORMAT_KIND_VIDEO) {
        size_t temp = a;
        a = b;
        b = temp;
      }
      if (a != none && b != none &&
          formats[a].kind == GETMEDIA_FORMAT_KIND_VIDEO &&
          formats[b].kind == GETMEDIA_FORMAT_KIND_AUDIO) {
        out = {a, b, true};
        return true;
      }
    }
    if (slash == std::string_view::npos)
      break;
    expression.remove_prefix(slash + 1);
  }
  return false;
}
