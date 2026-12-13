include_guard(GLOBAL)

# Keep the pinned JavaScript engine in the shared per-configuration dependency
# cache.
set(GETMEDIA_QUICKJS_REVISION d7215b0ad3fc2c562e8317fd9bca058fd4863804)
option(GETMEDIA_OFFLINE "Disallow fetching dependencies" OFF)
find_package(Git REQUIRED)
function(getmedia_prepare_quickjs out)
  set(root "${DEPENDENCY_CACHE_SRC_DIR}/quickjs")
  set(source "${root}/${GETMEDIA_QUICKJS_REVISION}")
  file(MAKE_DIRECTORY "${root}")
  file(LOCK "${root}/populate.lock" GUARD FUNCTION TIMEOUT 300)
  if(NOT EXISTS "${source}/.git")
    if(EXISTS "${source}" OR GETMEDIA_OFFLINE)
      message(
        FATAL_ERROR
          "Pinned quickjs source is unavailable or incomplete: ${source}")
    endif()
    string(RANDOM LENGTH 16 ALPHABET 0123456789abcdef nonce)
    set(staging "${root}/.populate-${nonce}")
    execute_process(
      COMMAND
        "${GIT_EXECUTABLE}" clone --quiet --no-checkout
        https://github.com/quickjs-ng/quickjs.git "${staging}"
      RESULT_VARIABLE result)
    if(NOT result EQUAL 0)
      message(FATAL_ERROR "Unable to download quickjs into ${staging}")
    endif()
    execute_process(
      COMMAND
        "${GIT_EXECUTABLE}"
        -C
        "${staging}"
        checkout
        --quiet
        --detach
        "${GETMEDIA_QUICKJS_REVISION}"
      RESULT_VARIABLE result)
    if(NOT result EQUAL 0)
      message(FATAL_ERROR "Unable to check out pinned quickjs in ${staging}")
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
    GETMEDIA_QUICKJS_REVISION
    OR
    changes)
    message(
      FATAL_ERROR
        "Pinned quickjs source is modified or has the wrong revision: ${source}"
    )
  endif()
  set(${out} "${source}" PARENT_SCOPE)
endfunction()
getmedia_prepare_quickjs(GETMEDIA_QUICKJS_SOURCE)
