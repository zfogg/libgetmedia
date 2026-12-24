#pragma once

#include <string>
#include <string_view>

enum class oauth_store_result { ok, not_found, unavailable };

oauth_store_result oauth_store_get(std::string_view client_id,
                                   std::string &token);

oauth_store_result oauth_store_set(std::string_view client_id,
                                   std::string_view token);

oauth_store_result oauth_store_remove(std::string_view client_id);
