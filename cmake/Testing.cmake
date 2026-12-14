include(FetchContent)
set(GETMEDIA_CATCH2_REVISION 2b60af89e23d28eefc081bc930831ee9d45ea58b)
option(GETMEDIA_OFFLINE "Disallow fetching dependencies" OFF)
set(FETCHCONTENT_FULLY_DISCONNECTED ${GETMEDIA_OFFLINE})
set(catch_source
    "${DEPENDENCY_CACHE_SRC_DIR}/catch2/${GETMEDIA_CATCH2_REVISION}")
string(
  SHA256 build_key
  "${CMAKE_BINARY_DIR};${CMAKE_CXX_COMPILER};${CMAKE_CXX_COMPILER_VERSION};${CMAKE_CXX_FLAGS};${CMAKE_BUILD_TYPE};${CMAKE_SYSTEM_PROCESSOR};${CMAKE_CXX_COMPILER_TARGET};${CMAKE_TOOLCHAIN_FILE};${CMAKE_LINKER_TYPE};${CMAKE_MSVC_RUNTIME_LIBRARY};${CMAKE_POSITION_INDEPENDENT_CODE};${GETMEDIA_ENABLE_ASAN};${GETMEDIA_ENABLE_UBSAN};${GETMEDIA_ENABLE_TSAN};${GETMEDIA_ENABLE_COVERAGE};${GETMEDIA_CATCH2_REVISION}"
)
set(catch_build "${DEPENDENCY_CACHE_BUILD_DIR}/catch2/${build_key}")
file(MAKE_DIRECTORY "${DEPENDENCY_CACHE_SRC_DIR}/catch2")
file(LOCK "${DEPENDENCY_CACHE_SRC_DIR}/catch2/populate.lock" GUARD FILE TIMEOUT
     300)
find_package(Git REQUIRED)
if(NOT EXISTS "${catch_source}/.git")
  if(EXISTS "${catch_source}")
    message(
      FATAL_ERROR
        "Catch2 cache entry is incomplete: ${catch_source}. Remove that entry explicitly before retrying."
    )
  endif()
  if(GETMEDIA_OFFLINE)
    message(
      FATAL_ERROR
        "Offline mode requires the pinned Catch2 source at ${catch_source}")
  endif()
  string(RANDOM LENGTH 16 ALPHABET 0123456789abcdef nonce)
  set(catch_temporary "${DEPENDENCY_CACHE_SRC_DIR}/catch2/.populate-${nonce}")
  execute_process(
    COMMAND
      "${GIT_EXECUTABLE}" clone --no-checkout
      https://github.com/catchorg/Catch2.git "${catch_temporary}"
    RESULT_VARIABLE clone_result)
  if(NOT clone_result STREQUAL "0")
    file(REMOVE_RECURSE "${catch_temporary}")
    message(FATAL_ERROR "Unable to download Catch2")
  endif()
  execute_process(
    COMMAND
      "${GIT_EXECUTABLE}" -C "${catch_temporary}" checkout --detach
      "${GETMEDIA_CATCH2_REVISION}"
    RESULT_VARIABLE checkout_result)
  if(NOT checkout_result STREQUAL "0")
    file(REMOVE_RECURSE "${catch_temporary}")
    message(FATAL_ERROR "Unable to check out the pinned Catch2 revision")
  endif()
  file(RENAME "${catch_temporary}" "${catch_source}")
endif()
execute_process(
  COMMAND "${GIT_EXECUTABLE}" -C "${catch_source}" rev-parse HEAD
  RESULT_VARIABLE revision_result
  OUTPUT_VARIABLE actual_revision OUTPUT_STRIP_TRAILING_WHITESPACE)
execute_process(
  COMMAND
    "${GIT_EXECUTABLE}" -C "${catch_source}" status --porcelain
    --untracked-files=no
  RESULT_VARIABLE status_result
  OUTPUT_VARIABLE source_changes OUTPUT_STRIP_TRAILING_WHITESPACE)
if(
  NOT
  revision_result
  STREQUAL
  "0"
  OR
  NOT
  "${actual_revision}"
  STREQUAL
  "${GETMEDIA_CATCH2_REVISION}"
  OR
  NOT
  status_result
  STREQUAL
  "0"
  OR
  source_changes)
  message(
    FATAL_ERROR
      "Catch2 cache entry is modified or does not match its pin: ${catch_source}"
  )
endif()
# Build Catch2's supported amalgamation as one translation unit to keep
# single-worker builds responsive. Test dependencies remain in the cache.
add_library(
  getmedia-catch2
  STATIC "${catch_source}/extras/catch_amalgamated.cpp")
target_include_directories(getmedia-catch2 PUBLIC "${catch_source}/extras")
if((MSVC OR CMAKE_CXX_SIMULATE_ID STREQUAL "MSVC")
   AND NOT DEFINED CMAKE_MSVC_RUNTIME_LIBRARY)
  set_target_properties(
    getmedia-catch2
    PROPERTIES MSVC_RUNTIME_LIBRARY MultiThreadedDLL)
endif()
if(MSVC)
  target_compile_options(getmedia-catch2 PRIVATE /w)
else()
  target_compile_options(getmedia-catch2 PRIVATE -w)
endif()
list(APPEND CMAKE_MODULE_PATH "${catch_source}/extras")
include(Catch)
function(getmedia_configure_catch target)
  getmedia_configure_target(${target})
  target_link_libraries(${target} PRIVATE ${default_library} getmedia-catch2)
  if(CMAKE_CXX_COMPILER_ID MATCHES "Clang"
     AND CMAKE_CXX_COMPILER_VERSION VERSION_GREATER_EQUAL 22)
    target_compile_options(${target} PRIVATE -Wno-c2y-extensions)
  endif()
endfunction()
