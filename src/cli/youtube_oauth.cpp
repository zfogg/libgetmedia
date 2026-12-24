#include "youtube_oauth.h"
#include "oauth_crypto.h"
#include "oauth_loopback.h"
#include "oauth_store.h"
#include <cpp_yyjson.hpp>
#include <cstdio>
#include <curl/curl.h>
#include <fstream>
#include <memory>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

struct google_client {
  std::string client_id;
  std::optional<std::string> client_secret;
  std::optional<std::vector<std::string>> redirect_uris;
};

struct google_client_file {
  std::optional<google_client> installed;
  std::optional<google_client> web;
};

struct google_token {
  std::optional<std::string> access_token;
  std::optional<std::string> refresh_token;
  std::optional<std::string> error;
};

struct google_snippet {
  std::optional<std::string> title;
  std::optional<std::string> description;
};

struct google_video {
  std::string id;
  std::optional<google_snippet> snippet;
};

struct google_video_list {
  std::vector<google_video> items;
};

struct client_config {
  google_client client;
  bool web;
  unsigned port;
  std::string path, redirect;
};

using curl_handle = std::unique_ptr<CURL, decltype(&curl_easy_cleanup)>;
using curl_url_handle = std::unique_ptr<CURLU, decltype(&curl_url_cleanup)>;
using curl_string = std::unique_ptr<char, decltype(&curl_free)>;

static std::string url_part(CURLU *url, CURLUPart part, unsigned flags = 0) {
  char *raw = nullptr;
  if (curl_url_get(url, part, &raw, flags))
    return {};
  curl_string owned(raw, curl_free);
  return raw;
}

static curl_url_handle parse_url(std::string_view text) {
  curl_url_handle url(curl_url(), curl_url_cleanup);
  std::string input(text);
  if (!url || curl_url_set(url.get(), CURLUPART_URL, input.c_str(), 0))
    throw std::invalid_argument("invalid URL");
  return url;
}

static std::string parse_video_id(std::string_view text) {
  auto url = parse_url(text);
  auto host = url_part(url.get(), CURLUPART_HOST);
  auto path = url_part(url.get(), CURLUPART_PATH);
  auto port = url_part(url.get(), CURLUPART_PORT, CURLU_NO_DEFAULT_PORT);
  if (url_part(url.get(), CURLUPART_SCHEME) != "https" || !port.empty() ||
      !url_part(url.get(), CURLUPART_USER).empty() ||
      !url_part(url.get(), CURLUPART_PASSWORD).empty())
    throw std::invalid_argument("expected an HTTPS YouTube URL");
  std::string id;
  if (host == "youtu.be" && path.size() > 1)
    id = path.substr(1);
  else if (host == "youtube.com" || host == "www.youtube.com" ||
           host == "m.youtube.com") {
    if (path.starts_with("/shorts/"))
      id = path.substr(8);
    else if (path.starts_with("/embed/"))
      id = path.substr(7);
    else if (path == "/watch") {
      std::string query = url_part(url.get(), CURLUPART_QUERY);
      for (size_t start = 0; start < query.size();) {
        size_t end = query.find('&', start);
        auto field = std::string_view(query).substr(
            start, end == std::string::npos ? end : end - start);
        if (field.starts_with("v=")) {
          if (!id.empty())
            throw std::invalid_argument("multiple video IDs");
          id = field.substr(2);
        }
        if (end == std::string::npos)
          break;
        start = end + 1;
      }
    }
  }
  static constexpr std::string_view allowed =
      "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789_-";
  if (id.size() != 11 || id.find_first_not_of(allowed) != std::string::npos)
    throw std::invalid_argument("invalid YouTube video URL");
  return id;
}

static client_config read_client(std::string_view filename) {
  std::ifstream input(std::string(filename), std::ios::binary);
  if (!input)
    throw std::runtime_error("cannot open OAuth client file");
  input.seekg(0, std::ios::end);
  auto length = input.tellg();
  if (length < 0 || length > 1024 * 1024)
    throw std::runtime_error("OAuth client file is too large");
  input.seekg(0, std::ios::beg);
  std::string text(static_cast<size_t>(length), '\0');
  if (!input.read(text.data(), length))
    throw std::runtime_error("cannot read OAuth client file");
  if (text.size() >= 3 && text.substr(0, 3) == "\xef\xbb\xbf")
    text.erase(0, 3);
  auto first = text.find_first_not_of(" \t\r\n");
  if (first == std::string::npos)
    throw std::runtime_error("OAuth client file is empty");
  if (text[first] != '{') {
    auto marker = text.find("JSON:");
    if (marker == std::string::npos)
      throw std::runtime_error("expected Google OAuth client JSON");
    marker += 5;
    auto end = text.find_first_of("\r\n", marker);
    text = text.substr(marker, end == std::string::npos ? end : end - marker);
  }
  google_client_file file = yyjson::read<google_client_file>(text);
  if (file.installed.has_value() == file.web.has_value())
    throw std::runtime_error("expected one Google desktop or web OAuth client");
  client_config result{file.installed ? *file.installed : *file.web,
                       file.web.has_value(),
                       0,
                       "/",
                       {}};
  if (result.client.client_id.empty() || result.client.client_id.size() > 512 ||
      result.client.client_id.find_first_not_of(
          "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789-_"
          ".") != std::string::npos)
    throw std::runtime_error("invalid Google OAuth client ID");
  if (result.web) {
    if (!result.client.redirect_uris)
      throw std::runtime_error(
          "web OAuth client needs a localhost redirect URI");
    for (const auto &candidate : *result.client.redirect_uris) {
      try {
        auto url = parse_url(candidate);
        auto port = url_part(url.get(), CURLUPART_PORT);
        auto path = url_part(url.get(), CURLUPART_PATH);
        if (url_part(url.get(), CURLUPART_SCHEME) != "http" ||
            url_part(url.get(), CURLUPART_HOST) != "localhost" ||
            !url_part(url.get(), CURLUPART_USER).empty() ||
            !url_part(url.get(), CURLUPART_PASSWORD).empty() ||
            !url_part(url.get(), CURLUPART_QUERY).empty() ||
            !url_part(url.get(), CURLUPART_FRAGMENT).empty() || port.empty() ||
            path.empty() ||
            path.find_first_not_of("/ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnop"
                                   "qrstuvwxyz0123456789-._~") !=
                std::string::npos)
          continue;
        unsigned long number = std::stoul(port);
        if (!number || number > 65535)
          continue;
        result.port = static_cast<unsigned>(number);
        result.path = path;
        result.redirect = candidate;
        break;
      } catch (const std::exception &) {
        continue;
      }
    }
    if (result.redirect.empty())
      throw std::runtime_error("web OAuth client needs a registered "
                               "http://localhost:PORT redirect URI");
  }
  return result;
}

static std::string encode(CURL *curl, std::string_view value) {
  char *raw =
      curl_easy_escape(curl, value.data(), static_cast<int>(value.size()));
  if (!raw)
    throw std::runtime_error("cannot encode OAuth request");
  curl_string result(raw, curl_free);
  return raw;
}

static std::string
form(CURL *curl,
     const std::vector<std::pair<std::string, std::string>> &fields) {
  std::string result;
  for (const auto &[key, value] : fields) {
    if (!result.empty())
      result += '&';
    result += encode(curl, key) + '=' + encode(curl, value);
  }
  return result;
}

static size_t append_response(char *data, size_t size, size_t count,
                              void *opaque) {
  auto &body = *static_cast<std::string *>(opaque);
  if (size && count > (1024 * 1024 - body.size()) / size)
    return 0;
  size_t bytes = size * count;
  try {
    body.append(data, bytes);
  } catch (const std::exception &) {
    return 0;
  }
  return bytes;
}

struct http_result {
  long status;
  std::string body;
};

static http_result request(std::string_view endpoint, const std::string *post,
                           std::string_view token = {}) {
  curl_handle curl(curl_easy_init(), curl_easy_cleanup);
  if (!curl)
    throw std::runtime_error("cannot initialize HTTPS request");
  std::string url(endpoint), body, authorization;
  curl_slist *headers = nullptr;
  if (post)
    headers = curl_slist_append(
        headers, "Content-Type: application/x-www-form-urlencoded");
  if (!token.empty()) {
    authorization = "Authorization: Bearer ";
    authorization += token;
    headers = curl_slist_append(headers, authorization.c_str());
  }
  std::unique_ptr<curl_slist, decltype(&curl_slist_free_all)> owned(
      headers, curl_slist_free_all);
  if ((post || !token.empty()) && !headers)
    throw std::runtime_error("cannot allocate HTTPS headers");
  if (curl_easy_setopt(curl.get(), CURLOPT_URL, url.c_str()) ||
      curl_easy_setopt(curl.get(), CURLOPT_PROTOCOLS_STR, "https") ||
      curl_easy_setopt(curl.get(), CURLOPT_FOLLOWLOCATION, 0L) ||
      curl_easy_setopt(curl.get(), CURLOPT_PROXY, "") ||
      curl_easy_setopt(curl.get(), CURLOPT_TIMEOUT_MS, 30000L) ||
      curl_easy_setopt(curl.get(), CURLOPT_NOSIGNAL, 1L) ||
      curl_easy_setopt(curl.get(), CURLOPT_WRITEFUNCTION, append_response) ||
      curl_easy_setopt(curl.get(), CURLOPT_WRITEDATA, &body) ||
      (headers && curl_easy_setopt(curl.get(), CURLOPT_HTTPHEADER, headers)) ||
      (post &&
       (curl_easy_setopt(curl.get(), CURLOPT_POST, 1L) ||
        curl_easy_setopt(curl.get(), CURLOPT_POSTFIELDS, post->c_str()) ||
        curl_easy_setopt(curl.get(), CURLOPT_POSTFIELDSIZE,
                         static_cast<long>(post->size())))))
    throw std::runtime_error("cannot configure HTTPS request");
  if (curl_easy_perform(curl.get()) != CURLE_OK)
    throw std::runtime_error("Google HTTPS request failed");
  long status = 0;
  if (curl_easy_getinfo(curl.get(), CURLINFO_RESPONSE_CODE, &status))
    throw std::runtime_error("cannot read Google HTTP status");
  return {status, std::move(body)};
}

static google_token
token_request(CURL *encoder,
              const std::vector<std::pair<std::string, std::string>> &fields) {
  std::string body = form(encoder, fields);
  auto response = request("https://oauth2.googleapis.com/token", &body);
  google_token result = yyjson::read<google_token>(response.body);
  if ((response.status < 200 || response.status >= 300) &&
      result.error != "invalid_grant")
    throw std::runtime_error("Google token request failed");
  return result;
}

static std::string acquire_token(client_config &config) {
  curl_handle encoder(curl_easy_init(), curl_easy_cleanup);
  if (!encoder)
    throw std::runtime_error("cannot initialize OAuth");
  std::string refresh;
  oauth_store_result stored = oauth_store_get(config.client.client_id, refresh);
  if (stored == oauth_store_result::ok && !refresh.empty()) {
    std::vector<std::pair<std::string, std::string>> fields = {
        {"client_id", config.client.client_id},
        {"grant_type", "refresh_token"},
        {"refresh_token", refresh}};
    if (config.client.client_secret)
      fields.emplace_back("client_secret", *config.client.client_secret);
    auto result = token_request(encoder.get(), fields);
    if (result.access_token && !result.access_token->empty()) {
      if (result.refresh_token && !result.refresh_token->empty() &&
          oauth_store_set(config.client.client_id, *result.refresh_token) !=
              oauth_store_result::ok)
        std::fputs(
            "WARNING: could not save the rotated refresh token securely\n",
            stderr);
      return *result.access_token;
    }
    if (result.error != "invalid_grant")
      throw std::runtime_error("Google did not return an access token");
    (void)oauth_store_remove(config.client.client_id);
  }
  std::string state = oauth_random_token(32), verifier = oauth_random_token(64);
  oauth_loopback listener(config.port, config.path, state);
  if (!config.web)
    config.redirect =
        "http://127.0.0.1:" + std::to_string(listener.port()) + "/";
  auto query =
      form(encoder.get(),
           {{"client_id", config.client.client_id},
            {"redirect_uri", config.redirect},
            {"response_type", "code"},
            {"scope", "https://www.googleapis.com/auth/youtube.readonly"},
            {"state", state},
            {"code_challenge", oauth_pkce_challenge(verifier)},
            {"code_challenge_method", "S256"},
            {"access_type", "offline"},
            {"prompt", "consent"}});
  std::string authorization_url =
      "https://accounts.google.com/o/oauth2/v2/auth?" + query;
  std::fprintf(stderr,
               "Open this URL to authorize read-only YouTube access:\n%s\n",
               authorization_url.c_str());
  listener.open_browser(authorization_url);
  std::string code = listener.wait_for_code();
  std::vector<std::pair<std::string, std::string>> fields = {
      {"code", code},
      {"client_id", config.client.client_id},
      {"redirect_uri", config.redirect},
      {"grant_type", "authorization_code"},
      {"code_verifier", verifier}};
  if (config.client.client_secret)
    fields.emplace_back("client_secret", *config.client.client_secret);
  auto result = token_request(encoder.get(), fields);
  if (!result.access_token || result.access_token->empty())
    throw std::runtime_error("Google did not return an access token");
  if (result.refresh_token && !result.refresh_token->empty()) {
    if (oauth_store_set(config.client.client_id, *result.refresh_token) !=
        oauth_store_result::ok)
      std::fputs("WARNING: secure token storage is unavailable; authorization "
                 "is valid for this session only\n",
                 stderr);
  } else
    std::fputs("WARNING: Google did not return a refresh token; authorization "
               "is valid for this session only\n",
               stderr);
  return *result.access_token;
}

youtube_metadata youtube_oauth_metadata(std::string_view client_file,
                                        std::string_view url) {
  if (curl_global_init(CURL_GLOBAL_DEFAULT))
    throw std::runtime_error("cannot initialize curl");
  std::string id = parse_video_id(url);
  auto config = read_client(client_file);
  std::string access_token = acquire_token(config);
  auto response = request(
      "https://www.googleapis.com/youtube/v3/videos?part=snippet&id=" + id,
      nullptr, access_token);
  if (response.status < 200 || response.status >= 300)
    throw std::runtime_error("YouTube Data API request failed");
  auto result = yyjson::read<google_video_list>(response.body);
  if (result.items.size() != 1 || result.items[0].id != id)
    throw std::runtime_error(
        "video is inaccessible to this Google API account");
  youtube_metadata metadata{std::string(url), std::nullopt, std::nullopt};
  if (result.items[0].snippet) {
    metadata.title = result.items[0].snippet->title;
    metadata.description = result.items[0].snippet->description;
  }
  return metadata;
}

void youtube_oauth_forget(std::string_view client_file) {
  if (curl_global_init(CURL_GLOBAL_DEFAULT))
    throw std::runtime_error("cannot initialize curl");
  auto client = read_client(client_file);
  auto result = oauth_store_remove(client.client.client_id);
  if (result == oauth_store_result::unavailable)
    throw std::runtime_error("secure token storage is unavailable or locked");
}
