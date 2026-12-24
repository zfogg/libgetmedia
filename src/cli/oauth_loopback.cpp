#include "oauth_loopback.h"
#include <algorithm>
#include <cstdlib>
#include <curl/curl.h>
#include <new>
#include <stdexcept>
#include <string>
#include <string_view>
#include <uv.h>
#if defined(_WIN32)
#include <shellapi.h>
#include <windows.h>
#endif

struct oauth_loopback::impl {
  uv_loop_t loop{};
  uv_tcp_t server{};
  std::string path, state, code;
  unsigned bound_port = 0;
  size_t active = 0;
  bool loop_ready = false, server_ready = false, complete = false,
       denied = false;
};

namespace {
struct connection {
  uv_tcp_t tcp{};
  uv_write_t write{};
  oauth_loopback::impl *owner = nullptr;
  std::string data;
  bool valid = false;
};

void close_connection(uv_handle_t *handle) {
  auto *client = static_cast<connection *>(handle->data);
  --client->owner->active;
  delete client;
}

std::string decode(std::string_view input) {
  int length = 0;
  char *value = curl_easy_unescape(nullptr, input.data(),
                                   static_cast<int>(input.size()), &length);
  if (!value)
    return {};
  std::string result(value, static_cast<size_t>(length));
  curl_free(value);
  if (result.find('\0') != std::string::npos)
    return {};
  return result;
}

bool validate_request(oauth_loopback::impl &owner, std::string_view data) {
  size_t line_end = data.find("\r\n");
  if (line_end == std::string_view::npos || !data.starts_with("GET "))
    return false;
  auto line = data.substr(4, line_end - 4);
  size_t space = line.find(' ');
  if (space == std::string_view::npos || line.substr(space) != " HTTP/1.1")
    return false;
  auto target = line.substr(0, space);
  size_t question = target.find('?');
  if (question == std::string_view::npos ||
      target.substr(0, question) != owner.path)
    return false;
  auto query = target.substr(question + 1);
  std::string state, code, error;
  bool seen_state = false, seen_code = false, seen_error = false;
  while (!query.empty()) {
    size_t amp = query.find('&');
    auto item = query.substr(0, amp);
    size_t equal = item.find('=');
    if (equal != std::string_view::npos) {
      auto key = decode(item.substr(0, equal));
      auto value = decode(item.substr(equal + 1));
      if (key == "state") {
        if (seen_state)
          return false;
        seen_state = true;
        state = std::move(value);
      } else if (key == "code") {
        if (seen_code)
          return false;
        seen_code = true;
        code = std::move(value);
      } else if (key == "error") {
        if (seen_error)
          return false;
        seen_error = true;
        error = std::move(value);
      }
    }
    if (amp == std::string_view::npos)
      break;
    query.remove_prefix(amp + 1);
  }
  if (!seen_state || state != owner.state || (code.empty() == error.empty()) ||
      code.size() > 4096)
    return false;
  owner.code = std::move(code);
  owner.denied = !error.empty();
  return true;
}

void allocate(uv_handle_t *, size_t suggested, uv_buf_t *buffer) {
  size_t size = std::min<size_t>(suggested, 4096);
  buffer->base = static_cast<char *>(std::malloc(size));
  buffer->len = buffer->base ? size : 0;
}

void on_write(uv_write_t *request, int) {
  auto *client = static_cast<connection *>(request->data);
  if (client->valid)
    client->owner->complete = true;
  auto *handle = reinterpret_cast<uv_handle_t *>(&client->tcp);
  if (!uv_is_closing(handle))
    uv_close(handle, close_connection);
}

void on_read(uv_stream_t *stream, ssize_t count, const uv_buf_t *buffer) {
  auto *client = static_cast<connection *>(stream->data);
  try {
    if (count > 0)
      client->data.append(buffer->base, static_cast<size_t>(count));
  } catch (...) {
    std::free(buffer->base);
    uv_close(reinterpret_cast<uv_handle_t *>(&client->tcp), close_connection);
    return;
  }
  std::free(buffer->base);
  if (count < 0 || client->data.size() > 16384) {
    uv_close(reinterpret_cast<uv_handle_t *>(&client->tcp), close_connection);
    return;
  }
  if (!count || client->data.find("\r\n\r\n") == std::string::npos)
    return;
  uv_read_stop(stream);
  try {
    client->valid = validate_request(*client->owner, client->data);
  } catch (...) {
    uv_close(reinterpret_cast<uv_handle_t *>(&client->tcp), close_connection);
    return;
  }
  static char ok[] =
      "HTTP/1.1 200 OK\r\nContent-Type: text/plain; "
      "charset=utf-8\r\nCache-Control: no-store\r\nConnection: "
      "close\r\n\r\nAuthorization received. You may close this tab.";
  static char bad[] =
      "HTTP/1.1 400 Bad Request\r\nContent-Type: text/plain\r\nConnection: "
      "close\r\n\r\nInvalid authorization response.";
  uv_buf_t reply = client->valid ? uv_buf_init(ok, sizeof(ok) - 1)
                                 : uv_buf_init(bad, sizeof(bad) - 1);
  client->write.data = client;
  if (uv_write(&client->write, stream, &reply, 1, on_write)) {
    if (client->valid)
      client->owner->complete = true;
    uv_close(reinterpret_cast<uv_handle_t *>(&client->tcp), close_connection);
  }
}

void on_connection(uv_stream_t *server, int status) {
  if (status < 0)
    return;
  auto *owner = static_cast<oauth_loopback::impl *>(server->data);
  auto *client = new (std::nothrow) connection;
  if (!client)
    return;
  client->owner = owner;
  if (uv_tcp_init(&owner->loop, &client->tcp)) {
    delete client;
    return;
  }
  ++owner->active;
  client->tcp.data = client;
  if (uv_accept(server, reinterpret_cast<uv_stream_t *>(&client->tcp)) ||
      owner->active > 8 ||
      uv_read_start(reinterpret_cast<uv_stream_t *>(&client->tcp), allocate,
                    on_read))
    uv_close(reinterpret_cast<uv_handle_t *>(&client->tcp), close_connection);
}
} // namespace

static void fail_listener(oauth_loopback::impl &state, const char *message) {
  if (state.server_ready) {
    uv_close(reinterpret_cast<uv_handle_t *>(&state.server), nullptr);
    uv_run(&state.loop, UV_RUN_DEFAULT);
  }
  if (state.loop_ready)
    uv_loop_close(&state.loop);
  state.loop_ready = false;
  throw std::runtime_error(message);
}

oauth_loopback::oauth_loopback(unsigned port, std::string_view path,
                               std::string_view state)
    : state_(std::make_unique<impl>()) {
  if (port > 65535 || path.empty() || path.front() != '/' || state.empty())
    throw std::invalid_argument("invalid OAuth callback configuration");
  state_->path = path;
  state_->state = state;
  if (uv_loop_init(&state_->loop))
    throw std::runtime_error("cannot initialize OAuth callback loop");
  state_->loop_ready = true;
  if (uv_tcp_init(&state_->loop, &state_->server))
    fail_listener(*state_, "cannot initialize OAuth callback listener");
  state_->server_ready = true;
  state_->server.data = state_.get();
  sockaddr_in address{};
  if (uv_ip4_addr("127.0.0.1", static_cast<int>(port), &address) ||
      uv_tcp_bind(&state_->server, reinterpret_cast<const sockaddr *>(&address),
                  0) ||
      uv_listen(reinterpret_cast<uv_stream_t *>(&state_->server), 16,
                on_connection))
    fail_listener(*state_, "cannot bind OAuth callback to localhost");
  sockaddr_storage actual{};
  int length = sizeof(actual);
  if (uv_tcp_getsockname(&state_->server, reinterpret_cast<sockaddr *>(&actual),
                         &length))
    fail_listener(*state_, "cannot read OAuth callback port");
  state_->bound_port =
      ntohs(reinterpret_cast<sockaddr_in *>(&actual)->sin_port);
}

oauth_loopback::~oauth_loopback() {
  if (!state_ || !state_->loop_ready)
    return;
  uv_walk(
      &state_->loop,
      [](uv_handle_t *handle, void *context) {
        if (uv_is_closing(handle))
          return;
        auto *owner = static_cast<impl *>(context);
        if (handle == reinterpret_cast<uv_handle_t *>(&owner->server))
          uv_close(handle, nullptr);
        else if (handle->type == UV_PROCESS)
          uv_close(handle, [](uv_handle_t *p) {
            delete reinterpret_cast<uv_process_t *>(p);
          });
        else
          uv_close(handle, close_connection);
      },
      state_.get());
  uv_run(&state_->loop, UV_RUN_DEFAULT);
  uv_loop_close(&state_->loop);
}

unsigned oauth_loopback::port() const { return state_->bound_port; }

void oauth_loopback::open_browser(std::string_view url) {
#if defined(_WIN32)
  std::wstring wide(url.begin(), url.end());
  (void)ShellExecuteW(nullptr, L"open", wide.c_str(), nullptr, nullptr,
                      SW_SHOWNORMAL);
#else
  auto process = std::make_unique<uv_process_t>();
  std::string destination(url);
#if defined(__APPLE__)
  char executable[] = "open";
#else
  char executable[] = "xdg-open";
#endif
  char *args[] = {executable, destination.data(), nullptr};
  uv_process_options_t options{};
  options.file = executable;
  options.args = args;
  options.flags = UV_PROCESS_DETACHED;
  options.exit_cb = [](uv_process_t *child, int64_t, int) {
    uv_close(reinterpret_cast<uv_handle_t *>(child), [](uv_handle_t *handle) {
      delete reinterpret_cast<uv_process_t *>(handle);
    });
  };
  if (!uv_spawn(&state_->loop, process.get(), &options)) {
    uv_unref(reinterpret_cast<uv_handle_t *>(process.get()));
    (void)process.release();
  }
#endif
}

std::string oauth_loopback::wait_for_code(unsigned timeout_ms) {
  uint64_t deadline = uv_hrtime() + static_cast<uint64_t>(timeout_ms) * 1000000;
  while (!state_->complete && uv_hrtime() < deadline) {
    uv_run(&state_->loop, UV_RUN_NOWAIT);
    if (!state_->complete)
      uv_sleep(20);
  }
  if (!state_->complete)
    throw std::runtime_error("Google authorization timed out");
  if (state_->denied)
    throw std::runtime_error("Google authorization was declined");
  return state_->code;
}
