include_guard(GLOBAL)
# Official yt-dlp-ejs wheel; its bundle contains third-party license notices.
set(_ejs_root "${DEPENDENCY_CACHE_SRC_DIR}/yt-dlp-ejs/0.9.0")
set(_ejs_wheel "${_ejs_root}/yt-dlp-ejs-0.9.0.zip")
set(_ejs_hash "26645e3c6ef8cf9fe1ecd99fbbc56c4e2571ee00d0e405bf042b8ceeed55659b"
)
file(MAKE_DIRECTORY "${_ejs_root}")
file(LOCK "${_ejs_root}/populate.lock" GUARD FILE TIMEOUT 300)
if(NOT EXISTS "${_ejs_wheel}")
  if(GETMEDIA_OFFLINE)
    message(
      FATAL_ERROR "Pinned yt-dlp-ejs package is unavailable in offline mode")
  endif()
  file(
    DOWNLOAD
    "https://files.pythonhosted.org/packages/96/5b/283da7401a1450e3da44781dc95c6877ffb66769094e4cccf2a3f5443a66/yt_dlp_ejs-0.9.0-py3-none-any.whl"
    "${_ejs_wheel}"
    EXPECTED_HASH
    "SHA256=${_ejs_hash}"
    TLS_VERIFY
    ON
    STATUS
    _ejs_status)
  list(GET _ejs_status 0 _ejs_result)
  if(NOT _ejs_result EQUAL 0)
    message(
      FATAL_ERROR "Could not fetch pinned yt-dlp-ejs package: ${_ejs_status}")
  endif()
endif()
file(SHA256 "${_ejs_wheel}" _ejs_actual)
if(NOT _ejs_actual STREQUAL _ejs_hash)
  message(FATAL_ERROR "yt-dlp-ejs package checksum mismatch")
endif()
if(NOT EXISTS "${_ejs_root}/package/.complete")
  file(ARCHIVE_EXTRACT INPUT "${_ejs_wheel}" DESTINATION "${_ejs_root}/package")
  file(WRITE "${_ejs_root}/package/.complete" "yt-dlp-ejs 0.9.0\n")
endif()
set(GETMEDIA_EJS_ROOT "${_ejs_root}/package")
foreach(
  _entry IN ITEMS
  "core.min.js;0d53402acfb7633a0cef0f7721a4c6afcaf535e69b9929b3735cd91d86b4d304"
  "lib.min.js;e6fe4b2737342acc9d89fa5f92d396327f70e4eb440502559dd10698db4eeb92")
  list(GET _entry 0 _name)
  list(GET _entry 1 _expected)
  file(SHA256 "${GETMEDIA_EJS_ROOT}/yt_dlp_ejs/yt/solver/${_name}" _actual)
  if(NOT _actual STREQUAL _expected)
    message(FATAL_ERROR "Pinned yt-dlp-ejs bundle is modified: ${_name}")
  endif()
endforeach()
