#include "oauth_crypto.h"
#include <array>
#include <cstdint>
#include <stdexcept>
#include <uv.h>
#include <vector>

#if defined(_WIN32)
#include <bcrypt.h>
#include <windows.h>
#elif defined(__APPLE__)
#include <CommonCrypto/CommonDigest.h>
#else
#include <openssl/evp.h>
#endif

static std::string base64url(const unsigned char *data, size_t size) {
  static constexpr char alphabet[] =
      "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789-_";
  std::string out;
  out.reserve((size * 4 + 2) / 3);
  uint32_t bits = 0;
  unsigned count = 0;
  for (size_t i = 0; i < size; ++i) {
    bits = (bits << 8) | data[i];
    count += 8;
    while (count >= 6) {
      count -= 6;
      out.push_back(alphabet[(bits >> count) & 63]);
    }
  }
  if (count)
    out.push_back(alphabet[(bits << (6 - count)) & 63]);
  return out;
}

std::string oauth_random_token(size_t bytes) {
  if (!bytes || bytes > 96)
    throw std::runtime_error("invalid random token size");
  std::vector<unsigned char> data(bytes);
  if (uv_random(nullptr, nullptr, data.data(), data.size(), 0, nullptr))
    throw std::runtime_error("secure random generation failed");
  return base64url(data.data(), data.size());
}

std::string oauth_pkce_challenge(std::string_view verifier) {
  std::array<unsigned char, 32> digest{};
#if defined(_WIN32)
  BCRYPT_ALG_HANDLE algorithm = nullptr;
  if (BCryptOpenAlgorithmProvider(&algorithm, BCRYPT_SHA256_ALGORITHM, nullptr,
                                  0) < 0)
    throw std::runtime_error("SHA-256 initialization failed");
  NTSTATUS status =
      BCryptHash(algorithm, nullptr, 0,
                 reinterpret_cast<PUCHAR>(const_cast<char *>(verifier.data())),
                 static_cast<ULONG>(verifier.size()), digest.data(),
                 static_cast<ULONG>(digest.size()));
  BCryptCloseAlgorithmProvider(algorithm, 0);
  if (status < 0)
    throw std::runtime_error("SHA-256 failed");
#elif defined(__APPLE__)
  if (!CC_SHA256(verifier.data(), static_cast<CC_LONG>(verifier.size()),
                 digest.data()))
    throw std::runtime_error("SHA-256 failed");
#else
  unsigned length = 0;
  if (!EVP_Digest(verifier.data(), verifier.size(), digest.data(), &length,
                  EVP_sha256(), nullptr) ||
      length != digest.size())
    throw std::runtime_error("SHA-256 failed");
#endif
  return base64url(digest.data(), digest.size());
}
