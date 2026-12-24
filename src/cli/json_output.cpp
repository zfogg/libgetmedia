#include "json_output.h"
#include <cpp_yyjson_schema.hpp>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

enum class json_format_kind { unknown, muxed, video, audio };

enum class json_transport { direct, hls, dash };

template <>
inline constexpr auto yyjson::annotations<json_format_kind> =
    yyjson::annotate(yyjson::schema_name("FormatKind"));

template <>
inline constexpr auto yyjson::annotations<json_transport> =
    yyjson::annotate(yyjson::schema_name("Transport"));

struct json_format {
  std::string format_id;
  std::string url;
  json_format_kind kind;
  json_transport protocol;
  std::optional<std::string> mime_type;
  std::optional<std::string> codecs;
  std::optional<uint32_t> width;
  std::optional<uint32_t> height;
  std::optional<uint64_t> bitrate;
};

struct json_media {
  std::string url;
  std::optional<std::string> title;
  std::optional<std::string> description;
  std::optional<std::vector<json_format>> formats;
};

template <>
inline constexpr auto yyjson::annotations<json_format> = yyjson::annotate(
    yyjson::schema_name("MediaFormat"),
    yyjson::description("One available media format or track."),
    yyjson::additional_properties(false),
    yyjson::field("format_id", yyjson::min_length(1),
                  yyjson::description("Format identifier for -f.")),
    yyjson::field("url", yyjson::min_length(1), yyjson::format("uri")),
    yyjson::field(
        "kind", yyjson::description("Whether the format contains audio, video, "
                                    "both, or an unknown combination.")),
    yyjson::field("protocol", yyjson::description(
                                  "Transport used to retrieve the format.")),
    yyjson::field("mime_type", yyjson::min_length(1)),
    yyjson::field("codecs", yyjson::min_length(1)),
    yyjson::field("width", yyjson::minimum(1),
                  yyjson::description("Video width in pixels.")),
    yyjson::field("height", yyjson::minimum(1),
                  yyjson::description("Video height in pixels.")),
    yyjson::field("bitrate", yyjson::minimum(1),
                  yyjson::description("Bitrate in bits per second.")));

template <>
inline constexpr auto yyjson::annotations<json_media> = yyjson::annotate(
    yyjson::schema_name("Media"),
    yyjson::description("Metadata and formats returned by getmedia --json."),
    yyjson::additional_properties(false),
    yyjson::field("url", yyjson::min_length(1), yyjson::format("uri")),
    yyjson::field("title", yyjson::description("Media title, when available.")),
    yyjson::field("description",
                  yyjson::description("Media description, when available.")),
    yyjson::field(
        "formats", yyjson::min_items(1), yyjson::max_items(64),
        yyjson::description(
            "Available formats; omitted for metadata-only API results.")));

static std::optional<std::string> optional_text(const char *value) {
  return value && *value ? std::optional<std::string>(value) : std::nullopt;
}

std::string cli_media_json(const getmedia_media *media,
                           const std::vector<cli_format> &formats) {
  json_media result;
  result.url = getmedia_media_source_url(media);
  result.title = optional_text(getmedia_media_title(media));
  result.description = optional_text(getmedia_media_description(media));
  result.formats.emplace();
  result.formats->reserve(formats.size());
  for (size_t i = 0; i < formats.size(); ++i) {
    const auto &format = formats[i];
    json_format item;
    item.format_id = format.id.empty() ? std::to_string(i + 1) : format.id;
    item.url = getmedia_media_format_url(media, i);
    item.kind = static_cast<json_format_kind>(format.kind);
    item.protocol =
        static_cast<json_transport>(getmedia_media_format_transport(media, i));
    item.mime_type = optional_text(format.mime.c_str());
    item.codecs = optional_text(format.codecs.c_str());
    if (format.width)
      item.width = format.width;
    if (format.height)
      item.height = format.height;
    if (format.bitrate)
      item.bitrate = format.bitrate;
    result.formats->push_back(std::move(item));
  }
  return yyjson::write(result, yyjson::WriteFlag::PrettyTwoSpaces,
                       yyjson::emit_defaults);
}

std::string cli_youtube_metadata_json(const youtube_metadata &metadata) {
  json_media result;
  result.url = metadata.url;
  result.title = metadata.title;
  result.description = metadata.description;
  return yyjson::write(result, yyjson::WriteFlag::PrettyTwoSpaces,
                       yyjson::emit_defaults);
}

std::string cli_media_json_schema() {
  return std::string(yyjson::json_schema<json_media>(yyjson::write_direction,
                                                     yyjson::emit_defaults)
                         .write(yyjson::WriteFlag::PrettyTwoSpaces));
}
