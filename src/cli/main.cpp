#include <libgetmedia/lib.h>

#include <charconv>
#include <csignal>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <memory>
#include <string_view>

static volatile std::sig_atomic_t interrupted = 0;
static void stop(int) { interrupted = 1; }

static int print_prime(uint64_t prime, void *context) {
  if (interrupted)
    return 0;
  auto *failed = static_cast<bool *>(context);
  if (std::printf("%llu\n", static_cast<unsigned long long>(prime)) < 0 ||
      std::ferror(stdout)) {
    *failed = true;
    return 0;
  }
  return !interrupted;
}

int main(int argc, char **argv) {
  bool nth = false;
  uint64_t count = 0;
  if (argc == 2 && std::strcmp(argv[1], "--help") == 0) {
    std::puts(
        "Usage: getmedia [--nth N | --to-nth N | --version | --help]");
    return 0;
  }
  if (argc == 2 && std::strcmp(argv[1], "--version") == 0) {
    std::puts(getmedia_version());
    return 0;
  }
  if (argc != 1) {
    if (argc != 3 || (std::strcmp(argv[1], "--nth") != 0 &&
                      std::strcmp(argv[1], "--to-nth") != 0)) {
      std::fputs("Invalid arguments; use --help.\n", stderr);
      return 2;
    }
    nth = std::strcmp(argv[1], "--nth") == 0;
    std::string_view text(argv[2]);
    auto [end, error] =
        std::from_chars(text.data(), text.data() + text.size(), count);
    if (error != std::errc{} || end != text.data() + text.size() ||
        count == 0) {
      std::fputs("N must be a positive 64-bit integer.\n", stderr);
      return 2;
    }
  }
  std::signal(SIGINT, stop);
#ifdef SIGPIPE
  std::signal(SIGPIPE, SIG_DFL);
#endif
  if (count && !nth) {
    bool failed = false;
    const auto status =
        getmedia_for_each_prime(count, print_prime, &failed);
    if (failed)
      return 1;
    if (status != GETMEDIA_OK &&
        !(status == GETMEDIA_STOPPED && interrupted)) {
      std::fputs("Prime generation failed.\n", stderr);
      return 1;
    }
    return std::fflush(stdout) == 0 ? 0 : 1;
  }
  getmedia_iterator *raw = nullptr;
  if (getmedia_iterator_create(&raw) != GETMEDIA_OK)
    return 1;
  std::unique_ptr<getmedia_iterator,
                  decltype(&getmedia_iterator_destroy)>
      it(raw, getmedia_iterator_destroy);
  for (uint64_t i = 0; !interrupted && (count == 0 || i < count); ++i) {
    uint64_t prime = 0;
    if (getmedia_iterator_next(it.get(), &prime) != GETMEDIA_OK) {
      std::fputs("Prime generation failed.\n", stderr);
      return 1;
    }
    if (!nth || i + 1 == count) {
      if (std::printf("%llu\n", static_cast<unsigned long long>(prime)) < 0 ||
          std::ferror(stdout))
        return 1;
    }
  }
  return std::fflush(stdout) == 0 ? 0 : 1;
}
