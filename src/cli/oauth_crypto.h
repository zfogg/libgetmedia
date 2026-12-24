#pragma once

#include <array>
#include <string>
#include <string_view>

std::string oauth_random_token(size_t bytes);

std::string oauth_pkce_challenge(std::string_view verifier);
