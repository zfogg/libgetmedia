#pragma once

#include <optional>
#include <string>
#include <string_view>

struct youtube_metadata {
  std::string url;
  std::optional<std::string> title;
  std::optional<std::string> description;
};

youtube_metadata youtube_oauth_metadata(std::string_view client_file,
                                        std::string_view url);

void youtube_oauth_forget(std::string_view client_file);
