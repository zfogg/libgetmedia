#include "../../src/cli/oauth_crypto.h"
#include "../../src/cli/oauth_loopback.h"
#include "../../src/cli/oauth_store.h"
#include <atomic>
#include <catch_amalgamated.hpp>
#include <curl/curl.h>
#include <string>
#include <thread>

TEST_CASE("OAuth PKCE uses SHA-256 and random state", "[oauth]") {
  CHECK(oauth_pkce_challenge("dBjftJeZ4CVP-mB92K27uhbUJU1p1r_wW1gFWFOEjXk") ==
        "E9Melhoa2OwvFrEMTJguCHaoeK1t8URWbuGJSstw-cM");
  auto state = oauth_random_token(32);
  CHECK(state.size() == 43);
  CHECK(
      state.find_first_not_of(
          "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789-_") ==
      std::string::npos);
  CHECK(state != oauth_random_token(32));
}

TEST_CASE("OAuth callback rejects the wrong state", "[oauth]") {
  REQUIRE(curl_global_init(CURL_GLOBAL_DEFAULT) == CURLE_OK);
  oauth_loopback listener(0, "/callback", "expected-state");
  std::atomic<long> bad_status{0}, good_status{0};
  std::thread client([&] {
    CURL *curl = curl_easy_init();
    if (!curl)
      return;
    std::string base =
        "http://127.0.0.1:" + std::to_string(listener.port()) + "/callback?";
    curl_easy_setopt(curl, CURLOPT_PROXY, "");
    curl_easy_setopt(curl, CURLOPT_TIMEOUT_MS, 3000L);
    curl_easy_setopt(
        curl, CURLOPT_WRITEFUNCTION,
        +[](char *, size_t size, size_t count, void *) {
          return size * count;
        });
    std::string bad = base + "state=wrong&code=bad";
    curl_easy_setopt(curl, CURLOPT_URL, bad.c_str());
    if (curl_easy_perform(curl) == CURLE_OK) {
      long code = 0;
      curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &code);
      bad_status = code;
    }
    std::string good = base + "state=expected-state&code=correct";
    curl_easy_setopt(curl, CURLOPT_URL, good.c_str());
    if (curl_easy_perform(curl) == CURLE_OK) {
      long code = 0;
      curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &code);
      good_status = code;
    }
    curl_easy_cleanup(curl);
  });

  struct join_thread {
    std::thread &thread;

    ~join_thread() {
      if (thread.joinable())
        thread.join();
    }
  } joiner{client};

  auto code = listener.wait_for_code(5000);
  client.join();
  CHECK(code == "correct");
  CHECK(bad_status == 400);
  CHECK(good_status == 200);
}

TEST_CASE("OAuth secure storage round-trips without a prompt", "[oauth]") {
  std::string id = "test-" + oauth_random_token(12);

  struct cleanup {
    std::string &id;

    ~cleanup() { (void)oauth_store_remove(id); }
  } guard{id};

  auto status = oauth_store_set(id, "test-refresh-token");
  if (status == oauth_store_result::unavailable) {
    SUCCEED("Credential storage is unavailable or locked; session-only is "
            "supported");
    return;
  }
  REQUIRE(status == oauth_store_result::ok);
  std::string token;
  REQUIRE(oauth_store_get(id, token) == oauth_store_result::ok);
  CHECK(token == "test-refresh-token");
  REQUIRE(oauth_store_remove(id) == oauth_store_result::ok);
  CHECK(oauth_store_get(id, token) == oauth_store_result::not_found);
}
