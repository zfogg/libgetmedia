#include "format_selection.h"
#include "json_output.h"
#include "youtube_oauth.h"
#include <getmedia/download.h>
#ifdef GETMEDIA_CLI_FFMPEG
#include <getmedia/remux.h>
#endif
#include <getmedia/media.h>
#include <libgetmedia/lib.h>
#include <uv.h>

#include <array>
#include <charconv>
#include <cstdio>
#include <cstring>
#include <exception>
#include <fcntl.h>
#include <filesystem>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

static void help() {
  std::puts(
      "Usage: getmedia [OPTIONS] URL [URL ...]\n"
      "Download supported media URLs.\n\n"
      "  -F, --list-formats       List available formats\n"
      "  -f, --format SELECTOR    Select IDs, best, bestvideo+bestaudio, or "
      "fallbacks\n"
      "  -o, --output PATH        Output path; %(title)s and %(ext)s "
      "supported\n"
      "  -j, --json               Print metadata as JSON; do not download\n"
      "  -J, --json-schema        Print the JSON output schema\n"
      "  --oauth-client FILE      Use your Google OAuth client for YouTube "
      "metadata\n"
      "  --oauth-forget           Remove the locally stored OAuth refresh "
      "token\n"
      "  -g, --get-url            Print the selected media URL\n"
      "  --skip-download          Extract metadata without downloading\n"
      "  --allow-private-network  Allow trusted local/private destinations\n"
      "  --force-overwrites       Replace an existing output file\n"
      "  --version                Print version\n"
      "  -h, --help               Show this help");
}

static const char *transport_name(int transport) {
  return transport == GETMEDIA_FORMAT_HLS    ? "hls"
         : transport == GETMEDIA_FORMAT_DASH ? "dash"
                                             : "direct";
}

static void replace_all(std::string &text, std::string_view key,
                        std::string_view value) {
  size_t pos = 0;
  while ((pos = text.find(key, pos)) != std::string::npos) {
    text.replace(pos, key.size(), value);
    pos += value.size();
  }
}

static std::string safe_title(const char *title) {
  std::string result = title && *title ? title : "media";
  for (char &c : result)
    if (static_cast<unsigned char>(c) < 32 || std::strchr("<>:\"/\\|?*", c))
      c = '_';
  while (!result.empty() && (result.back() == '.' || result.back() == ' '))
    result.pop_back();
  if (result.empty() || result == "." || result == "..")
    result = "media";
  return result;
}

static std::string extension(const char *url, int transport) {
  if (transport == GETMEDIA_FORMAT_HLS)
    return "bin";
  if (transport == GETMEDIA_FORMAT_DASH)
    return "mp4";
  std::string_view path(url);
  path = path.substr(0, path.find_first_of("?#"));
  auto slash = path.find_last_of('/');
  auto dot = path.find_last_of('.');
  if (dot != path.npos && (slash == path.npos || dot > slash) &&
      path.size() - dot <= 9) {
    auto ext = path.substr(dot + 1);
    if (!ext.empty() &&
        ext.find_first_not_of(
            "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789") ==
            ext.npos)
      return std::string(ext);
  }
  return "bin";
}

/* Segmented manifests and extensionless URLs do not identify the container. */
static std::string downloaded_extension(const std::string &path) {
  uv_fs_t request;
  int fd = uv_fs_open(nullptr, &request, path.c_str(), O_RDONLY, 0, nullptr);
  uv_fs_req_cleanup(&request);
  if (fd < 0)
    return "bin";
  std::array<char, 564> bytes{};
  uv_buf_t buffer =
      uv_buf_init(bytes.data(), static_cast<unsigned>(bytes.size()));
  int count = uv_fs_read(nullptr, &request, fd, &buffer, 1, 0, nullptr);
  uv_fs_req_cleanup(&request);
  uv_fs_close(nullptr, &request, fd, nullptr);
  uv_fs_req_cleanup(&request);
  if (count >= 8 && (!std::memcmp(bytes.data() + 4, "ftyp", 4) ||
                     !std::memcmp(bytes.data() + 4, "styp", 4)))
    return "mp4";
  if (count >= 377 && bytes[0] == 0x47 && bytes[188] == 0x47 &&
      bytes[376] == 0x47)
    return "ts";
  return "bin";
}

static void remove_temporary(const std::string &path) {
  uv_fs_t request;
  uv_fs_unlink(nullptr, &request, path.c_str(), nullptr);
  uv_fs_req_cleanup(&request);
}

int main(int argc, char **argv) {
  bool list = false, json = false, get_url = false, skip = false,
       private_network = false, force = false, oauth_forget = false,
       selection_set = false, output_set = false;
  std::string oauth_client;
  std::string output = "%(title)s.%(ext)s";
#ifdef GETMEDIA_CLI_FFMPEG
  std::string selected = "bestvideo+bestaudio/best";
#else
  std::string selected = "best";
#endif
  std::vector<std::string> urls;
  for (int i = 1; i < argc; ++i) {
    std::string_view arg(argv[i]);
    if (arg == "--") {
      while (++i < argc)
        urls.push_back(argv[i]);
      break;
    }
    if (arg == "-h" || arg == "--help") {
      help();
      return 0;
    }
    if (arg == "--version") {
      std::puts(getmedia_version());
      return 0;
    }
    if (arg == "-J" || arg == "--json-schema") {
      try {
        std::puts(cli_media_json_schema().c_str());
        return 0;
      } catch (const std::exception &error) {
        std::fprintf(stderr, "ERROR: cannot generate JSON schema: %s\n",
                     error.what());
        return 1;
      }
    }
    if (arg == "-F" || arg == "--list-formats")
      list = true;
    else if (arg == "-j" || arg == "--json")
      json = true;
    else if (arg == "-g" || arg == "--get-url")
      get_url = true;
    else if (arg == "--skip-download")
      skip = true;
    else if (arg == "--allow-private-network")
      private_network = true;
    else if (arg == "--force-overwrites")
      force = true;
    else if (arg == "--oauth-forget")
      oauth_forget = true;
    else if (arg == "--oauth-client") {
      if (++i == argc || !*argv[i]) {
        std::fputs("ERROR: --oauth-client requires a file path\n", stderr);
        return 2;
      }
      oauth_client = argv[i];
    } else if (arg == "-o" || arg == "--output" || arg == "-f" ||
               arg == "--format") {
      if (++i == argc) {
        std::fprintf(stderr, "ERROR: %s requires an argument\n", argv[i - 1]);
        return 2;
      }
      if (arg == "-o" || arg == "--output") {
        output = argv[i];
        output_set = true;
      } else {
        selection_set = true;
        selected = argv[i];
        if (selected.empty()) {
          std::fputs("ERROR: format selector must not be empty\n", stderr);
          return 2;
        }
      }
    } else if (!arg.empty() && arg[0] == '-') {
      std::fprintf(stderr, "ERROR: unknown option: %s\n", argv[i]);
      return 2;
    } else
      urls.push_back(argv[i]);
  }
  if (json && (list || get_url)) {
    std::fputs("ERROR: --json cannot be combined with "
               "--list-formats or --get-url\n",
               stderr);
    return 2;
  }
  if (oauth_forget) {
    if (oauth_client.empty() || !urls.empty() || list || json || get_url ||
        skip || selection_set || output_set || force || private_network) {
      std::fputs("ERROR: --oauth-forget requires only --oauth-client FILE\n",
                 stderr);
      return 2;
    }
    try {
      youtube_oauth_forget(oauth_client);
      std::puts("Removed any locally stored OAuth refresh token.");
      return 0;
    } catch (const std::exception &error) {
      std::fprintf(stderr, "ERROR: %s\n", error.what());
      return 1;
    }
  }
  if (!oauth_client.empty()) {
    if (urls.size() != 1 || list || get_url || selection_set || output_set ||
        force || private_network) {
      std::fputs("ERROR: --oauth-client accepts one YouTube URL and returns "
                 "metadata only\n",
                 stderr);
      return 2;
    }
    try {
      auto metadata = youtube_oauth_metadata(oauth_client, urls.front());
      std::puts(cli_youtube_metadata_json(metadata).c_str());
      return 0;
    } catch (const std::exception &error) {
      std::fprintf(stderr, "ERROR: %s\n", error.what());
      return 1;
    }
  }
  if (urls.empty()) {
    help();
    return argc == 1 ? 0 : 2;
  }
  getmedia_context_options options;
  getmedia_context_options_init(&options);
  options.allow_private_network = private_network ? 1U : 0U;
  getmedia_context *raw = nullptr;
  auto status = getmedia_context_create(&options, &raw);
  if (status != GETMEDIA_STREAM_OK) {
    std::fprintf(stderr, "ERROR: cannot create context (%d)\n", status);
    return 1;
  }
  std::unique_ptr<getmedia_context, decltype(&getmedia_context_close)> context(
      raw, getmedia_context_close);
  int result = 0;
  for (size_t url_index = 0; url_index < urls.size(); ++url_index) {
    const std::string current_url = urls[url_index];
    const char *url = current_url.c_str();
    getmedia_media *snapshot = nullptr;
    status = getmedia_extract_url(context.get(), url, 30000, &snapshot);
    if (status != GETMEDIA_STREAM_OK) {
      std::fprintf(stderr, "ERROR: extraction failed for %s (status %d)\n", url,
                   status);
      result = 1;
      continue;
    }
    std::unique_ptr<getmedia_media, decltype(&getmedia_media_release)> media(
        snapshot, getmedia_media_release);
    if (getmedia_media_is_playlist(media.get())) {
      size_t entries = getmedia_media_entry_count(media.get());
      std::fprintf(stderr, "[playlist] %s: %zu entries\n",
                   getmedia_media_title(media.get())
                       ? getmedia_media_title(media.get())
                       : url,
                   entries);
      std::vector<std::string> playlist_urls;
      playlist_urls.reserve(entries);
      for (size_t i = 0; i < entries; ++i)
        playlist_urls.emplace_back(getmedia_media_entry_url(media.get(), i));
      urls.insert(urls.begin() + static_cast<std::ptrdiff_t>(url_index + 1),
                  playlist_urls.begin(), playlist_urls.end());
      continue;
    }
    size_t count = getmedia_media_format_count(media.get());
    std::vector<cli_format> formats;
    formats.reserve(count);
    for (size_t i = 0; i < count; ++i) {
      const char *id = getmedia_media_format_id(media.get(), i);
      const char *mime = getmedia_media_format_mime_type(media.get(), i);
      const char *codecs = getmedia_media_format_codecs(media.get(), i);
      formats.push_back({id ? id : "", mime ? mime : "", codecs ? codecs : "",
                         getmedia_media_format_kind(media.get(), i),
                         getmedia_media_format_width(media.get(), i),
                         getmedia_media_format_height(media.get(), i),
                         getmedia_media_format_bitrate(media.get(), i)});
    }
    if (json) {
      try {
        std::puts(cli_media_json(media.get(), formats).c_str());
      } catch (const std::exception &error) {
        std::fprintf(stderr, "ERROR: cannot encode JSON: %s\n", error.what());
        result = 1;
        continue;
      }
    }
    if (list) {
      std::puts("ID  KIND  RESOLUTION  BITRATE  PROTOCOL");
      for (size_t i = 0; i < count; ++i) {
        std::string id =
            formats[i].id.empty() ? std::to_string(i + 1) : formats[i].id;
        const char *role =
            formats[i].kind == GETMEDIA_FORMAT_KIND_VIDEO   ? "video"
            : formats[i].kind == GETMEDIA_FORMAT_KIND_AUDIO ? "audio"
            : formats[i].kind == GETMEDIA_FORMAT_KIND_MUXED ? "muxed"
                                                            : "unknown";
        std::printf(
            "%s  %s  %ux%u  %llu  %s\n", id.c_str(), role, formats[i].width,
            formats[i].height,
            static_cast<unsigned long long>(formats[i].bitrate),
            transport_name(getmedia_media_format_transport(media.get(), i)));
      }
    }
    if ((list || json || skip) && !get_url)
      continue;
    cli_selection selection{};
    if (!cli_select_formats(formats, selected, selection)) {
      std::fprintf(stderr,
                   "ERROR: format selector '%s' is unavailable for %s\n",
                   selected.c_str(), url);
      result = 1;
      continue;
    }
#ifndef GETMEDIA_CLI_FFMPEG
    if (selection.merge) {
      auto slash = selected.find('/');
      if (slash == std::string::npos ||
          !cli_select_formats(formats,
                              std::string_view(selected).substr(slash + 1),
                              selection) ||
          selection.merge) {
        std::fputs(
            "ERROR: merging separate tracks requires GETMEDIA_ENABLE_FFMPEG\n",
            stderr);
        result = 1;
        continue;
      }
    }
#endif
    size_t index = selection.first;
    const char *media_url = getmedia_media_format_url(media.get(), index);
    int transport = getmedia_media_format_transport(media.get(), index);
    if (get_url) {
      std::puts(media_url);
      if (selection.merge)
        std::puts(getmedia_media_format_url(media.get(), selection.second));
    }
    if (list || json || get_url || skip)
      continue;
#ifdef GETMEDIA_CLI_FFMPEG
    if (selection.merge) {
      const auto &video = formats[selection.first];
      const auto &audio = formats[selection.second];
      const char *container =
          video.mime == "video/mp4" && audio.mime == "audio/mp4" ? "mp4"
          : video.mime == "video/webm" && audio.mime == "audio/webm"
              ? "webm"
              : "matroska";
      std::string path = output;
      replace_all(path, "%(title)s",
                  safe_title(getmedia_media_title(media.get())));
      replace_all(path, "%(ext)s",
                  !std::strcmp(container, "matroska") ? "mkv" : container);
      std::error_code ec;
      std::u8string utf8_path(path.begin(), path.end());
      if (std::filesystem::exists(std::filesystem::path(utf8_path), ec) &&
          !force) {
        std::fprintf(stderr, "ERROR: output already exists: %s\n",
                     path.c_str());
        result = 1;
        continue;
      }
      if (ec) {
        std::fprintf(stderr, "ERROR: cannot check output: %s\n", path.c_str());
        result = 1;
        continue;
      }
      std::string temporary[2];
      bool ok = true;
      for (int track = 0; track < 2; ++track) {
        std::string pattern = path + ".getmedia-track-XXXXXX";
        uv_fs_t request;
        int fd = uv_fs_mkstemp(nullptr, &request, pattern.c_str(), nullptr);
        if (fd < 0) {
          uv_fs_req_cleanup(&request);
          ok = false;
          break;
        }
        temporary[track] = request.path;
        uv_fs_req_cleanup(&request);
        int closed = uv_fs_close(nullptr, &request, fd, nullptr);
        uv_fs_req_cleanup(&request);
        if (closed < 0) {
          ok = false;
          break;
        }
        size_t item = track ? selection.second : selection.first;
        getmedia_download_options download;
        getmedia_download_options_init(&download);
        download.transport = static_cast<uint32_t>(
            getmedia_media_format_transport(media.get(), item));
        download.timeout_ms = 300000;
        std::fprintf(stderr, "[download] Downloading %s track...\n",
                     track ? "audio" : "video");
        status = getmedia_download_file(
            context.get(), getmedia_media_format_url(media.get(), item),
            temporary[track].c_str(), &download);
        if (status != GETMEDIA_STREAM_OK) {
          ok = false;
          break;
        }
      }
      if (ok) {
        std::fprintf(stderr, "[merge] Destination: %s\n", path.c_str());
        status =
            getmedia_merge_files(temporary[0].c_str(), temporary[1].c_str(),
                                 path.c_str(), container, nullptr, nullptr);
        ok = status == GETMEDIA_STREAM_OK;
      }
      for (const auto &item : temporary)
        if (!item.empty())
          remove_temporary(item);
      if (!ok) {
        std::fprintf(stderr,
                     "ERROR: track download or merge failed (status %d)\n",
                     status);
        result = 1;
      }
      continue;
    }
#endif
    std::string path = output;
    replace_all(path, "%(title)s",
                safe_title(getmedia_media_title(media.get())));
    bool detect_container = path.find("%(ext)s") != std::string::npos &&
                            (transport == GETMEDIA_FORMAT_HLS ||
                             transport == GETMEDIA_FORMAT_DASH ||
                             extension(media_url, transport) == "bin");
    auto last_separator = path.find_last_of("/\\");
    if (detect_container && last_separator != std::string::npos &&
        path.substr(0, last_separator).find("%(ext)s") != std::string::npos) {
      std::fputs("ERROR: %(ext)s cannot appear in an output directory when "
                 "container detection is needed\n",
                 stderr);
      result = 1;
      continue;
    }
    if (detect_container) {
      std::string pattern = path;
      replace_all(pattern, "%(ext)s", "download");
      pattern += ".getmedia-XXXXXX";
      uv_fs_t request;
      int fd = uv_fs_mkstemp(nullptr, &request, pattern.c_str(), nullptr);
      if (fd < 0) {
        uv_fs_req_cleanup(&request);
        std::fprintf(stderr, "ERROR: cannot create a temporary output file\n");
        result = 1;
        continue;
      }
      std::string temporary(request.path);
      uv_fs_req_cleanup(&request);
      int closed = uv_fs_close(nullptr, &request, fd, nullptr);
      uv_fs_req_cleanup(&request);
      if (closed < 0) {
        remove_temporary(temporary);
        std::fputs("ERROR: cannot close temporary output file\n", stderr);
        result = 1;
        continue;
      }
      getmedia_download_options download;
      getmedia_download_options_init(&download);
      download.transport = static_cast<uint32_t>(transport);
      download.timeout_ms = 30000;
      std::fputs("[download] Downloading and detecting container...\n", stderr);
      status = getmedia_download_file(context.get(), media_url,
                                      temporary.c_str(), &download);
      if (status != GETMEDIA_STREAM_OK) {
        remove_temporary(temporary);
        std::fprintf(stderr, "ERROR: download failed (status %d)\n", status);
        result = 1;
        continue;
      }
      replace_all(path, "%(ext)s", downloaded_extension(temporary));
      std::error_code ec;
      std::u8string utf8_path(path.begin(), path.end());
      bool exists =
          std::filesystem::exists(std::filesystem::path(utf8_path), ec);
      if (ec || (exists && !force)) {
        remove_temporary(temporary);
        std::fprintf(stderr, "ERROR: output exists or cannot be checked: %s\n",
                     path.c_str());
        result = 1;
        continue;
      }
      int renamed = uv_fs_rename(nullptr, &request, temporary.c_str(),
                                 path.c_str(), nullptr);
      uv_fs_req_cleanup(&request);
      if (renamed < 0) {
        remove_temporary(temporary);
        std::fprintf(stderr, "ERROR: cannot move downloaded file to %s\n",
                     path.c_str());
        result = 1;
        continue;
      }
      std::fprintf(stderr, "[download] Destination: %s\n", path.c_str());
      continue;
    }
    replace_all(path, "%(ext)s", extension(media_url, transport));
    std::error_code ec;
    std::u8string utf8_path(path.begin(), path.end());
    bool exists = std::filesystem::exists(std::filesystem::path(utf8_path), ec);
    if (ec || (exists && !force)) {
      std::fprintf(stderr, "ERROR: output exists or cannot be checked: %s\n",
                   path.c_str());
      result = 1;
      continue;
    }
    getmedia_download_options download;
    getmedia_download_options_init(&download);
    download.transport = static_cast<uint32_t>(transport);
    download.timeout_ms = 30000;
    std::fprintf(stderr, "[download] Destination: %s\n", path.c_str());
    status = getmedia_download_file(context.get(), media_url, path.c_str(),
                                    &download);
    if (status != GETMEDIA_STREAM_OK) {
      std::fprintf(stderr, "ERROR: download failed (status %d)\n", status);
      result = 1;
    }
  }
  return result;
}
