include_guard(GLOBAL)

# Keep the pinned JSON reader in the shared per-configuration dependency cache.
set(GETMEDIA_YYJSON_REVISION 6447536015f3d600f3d65323b10976103b337ca7)
option(GETMEDIA_OFFLINE "Disallow fetching dependencies" OFF)
find_package(Git REQUIRED)
function(getmedia_prepare_yyjson out)
  set(root "${DEPENDENCY_CACHE_SRC_DIR}/yyjson")
  set(source "${root}/${GETMEDIA_YYJSON_REVISION}")
  file(MAKE_DIRECTORY "${root}")
  file(LOCK "${root}/populate.lock" GUARD FUNCTION TIMEOUT 300)
  if(NOT EXISTS "${source}/.git")
    if(EXISTS "${source}" OR GETMEDIA_OFFLINE)
      message(
        FATAL_ERROR
          "Pinned yyjson source is unavailable or incomplete: ${source}")
    endif()
    string(RANDOM LENGTH 16 ALPHABET 0123456789abcdef nonce)
    set(staging "${root}/.populate-${nonce}")
    execute_process(
      COMMAND
        "${GIT_EXECUTABLE}" clone --quiet --no-checkout
        https://github.com/ibireme/yyjson.git "${staging}"
      RESULT_VARIABLE result)
    if(NOT result EQUAL 0)
      message(FATAL_ERROR "Unable to download yyjson into ${staging}")
    endif()
    execute_process(
      COMMAND
        "${GIT_EXECUTABLE}"
        -C
        "${staging}"
        checkout
        --quiet
        --detach
        "${GETMEDIA_YYJSON_REVISION}"
      RESULT_VARIABLE result)
    if(NOT result EQUAL 0)
      message(FATAL_ERROR "Unable to check out pinned yyjson in ${staging}")
    endif()
    file(RENAME "${staging}" "${source}")
  endif()
  execute_process(
    COMMAND "${GIT_EXECUTABLE}" -C "${source}" rev-parse HEAD
    OUTPUT_VARIABLE revision OUTPUT_STRIP_TRAILING_WHITESPACE
    RESULT_VARIABLE result)
  execute_process(
    COMMAND
      "${GIT_EXECUTABLE}" -C "${source}" status --porcelain --untracked-files=no
    OUTPUT_VARIABLE changes OUTPUT_STRIP_TRAILING_WHITESPACE
    RESULT_VARIABLE status_result)
  if(
    NOT
    result
    EQUAL
    0
    OR
    NOT
    status_result
    EQUAL
    0
    OR
    NOT
    revision
    STREQUAL
    GETMEDIA_YYJSON_REVISION
    OR
    changes)
    message(
      FATAL_ERROR
        "Pinned yyjson source is modified or has the wrong revision: ${source}")
  endif()
  set(${out} "${source}" PARENT_SCOPE)
endfunction()
getmedia_prepare_yyjson(GETMEDIA_YYJSON_SOURCE)
