#pragma once

#include <memory>
#include <string>
#include <string_view>

class oauth_loopback {
public:
  struct impl;
  oauth_loopback(unsigned port, std::string_view path, std::string_view state);
  ~oauth_loopback();
  oauth_loopback(const oauth_loopback &) = delete;
  oauth_loopback &operator=(const oauth_loopback &) = delete;
  unsigned port() const;
  void open_browser(std::string_view url);
  std::string wait_for_code(unsigned timeout_ms = 180000);

private:
  std::unique_ptr<impl> state_;
};
